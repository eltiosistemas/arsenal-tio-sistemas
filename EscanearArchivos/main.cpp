// =====================================================================
//  EscanearArchivos - Monitor en tiempo real de archivos abiertos (Windows)
//  Muestra qué archivos abre, crea, elimina o renombra cada programa.
//
//  Cómo funciona: se suscribe a los eventos ETW del kernel de Windows
//  (la misma tecnología que usa Process Monitor):
//    - Windows 8 / 8.1 / 10 / 11 -> proveedor "Microsoft-Windows-Kernel-File"
//    - Windows Vista / 7         -> "NT Kernel Logger" (eventos FileIo)
//  Requiere permisos de administrador (el manifiesto los pide al abrir).
//
//  C++17 + Win32 API, sin dependencias externas. MSVC o MinGW-w64.
// =====================================================================

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#ifndef WINVER
#define WINVER _WIN32_WINNT
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <uxtheme.h>
#include <evntrace.h>
#include <evntcons.h>
#include <tdh.h>

#include <string>
#include <vector>
#include <ole2.h>
#include <olectl.h>

// Firma de autor (título, barra de estado y propiedades del .exe)
static const wchar_t* kCredit = L"Created by @tio.sistemas (TikTok)";
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>

#ifdef _MSC_VER
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "tdh.lib")
#endif

#ifndef INVALID_PROCESSTRACE_HANDLE
#define INVALID_PROCESSTRACE_HANDLE ((TRACEHANDLE)INVALID_HANDLE_VALUE)
#endif

// ---------------------------------------------------------------------
//  Identificadores
// ---------------------------------------------------------------------
enum {
    IDC_FILTER = 100, IDC_LBLFILTER, IDC_OPS, IDC_HIDEDIRS, IDC_HIDENOISE, IDC_AUTOSCROLL,
    IDC_PAUSE, IDC_CLEAR, IDC_EXPORT, IDC_STATUS, IDC_GRAPH, IDC_TAB, IDC_INFO,
    IDC_LIVE, IDC_FILES, IDC_PROCS,

    IDM_OPENLOC = 200, IDM_COPYPATH, IDM_COPYROW, IDM_FILTERPROC, IDM_EXCLUDEPROC, IDM_FILTERFOLDER,
    IDM_KILL, IDM_SHOWLIVE, IDM_FOCUSFILTER, IDM_CLEARFILTER, IDM_EXPORT, IDM_PAUSE, IDM_CLEAR,
    IDM_TAB1, IDM_TAB2, IDM_TAB3
};

enum { TIMER_DRAIN = 1, TIMER_SEC = 2 };
enum { TAB_LIVE = 0, TAB_FILES, TAB_PROCS, NTABS };

// Columnas
enum { L_TIME = 0, L_PROC, L_PID, L_OP, L_NAME, L_FOLDER, L_EXT, NLCOLS };
enum { F_NAME = 0, F_FOLDER, F_COUNT, F_LAST, F_LASTOP, F_PROCS, NFCOLS };
enum { P_PROC = 0, P_RATE, P_TOTAL, P_FILES, P_LASTFILE, P_PIDS, NPCOLS };

// Operaciones (0..5 = "CreateDisposition" de NtCreateFile)
enum { OP_SUPERSEDE = 0, OP_OPEN, OP_CREATE, OP_OPENIF, OP_OVERWRITE, OP_OVERWRITEIF, OP_DELETE, OP_RENAME };

static const size_t MAX_EVENTS  = 30000;    // eventos guardados en la pestaña "En vivo"
static const size_t MAX_QUEUE   = 200000;   // cola máxima entre el hilo ETW y la interfaz
static const size_t MAX_FILES   = 150000;   // archivos distintos en "Por archivo"
static const int    GRAPH_N     = 120;

// GUIDs de ETW
static const GUID kKernelFileGuid = { 0xEDD08927, 0x9CC4, 0x4E65, { 0xB9, 0x70, 0xC2, 0x56, 0x0F, 0xB5, 0xC2, 0x89 } };
static const GUID kSystemTraceGuid = { 0x9e814aad, 0x3204, 0x11d2, { 0x9a, 0x82, 0x00, 0x60, 0x08, 0xa8, 0x69, 0x39 } };
static const GUID kFileIoGuid = { 0x90cbdc39, 0x4a3e, 0x11d1, { 0x84, 0xf4, 0x00, 0x00, 0xf8, 0x04, 0x64, 0xe3 } };
static const ULONGLONG KW_CREATE = 0x80, KW_DELETE_PATH = 0x400, KW_RENAME_PATH = 0x800;
static const wchar_t* kSessionName = L"EscanearArchivos Trace";

// ---------------------------------------------------------------------
//  Modelo de datos
// ---------------------------------------------------------------------
struct RawEv {                 // lo que produce el hilo ETW
    ULONG64 time = 0;          // FILETIME UTC
    DWORD   pid = 0;
    int     op = OP_OPEN;
    bool    dirFlag = false;
    std::wstring path;         // ruta NT (\Device\HarddiskVolumeX\...)
    std::wstring proc;         // nombre del proceso, resuelto al momento del evento
};

struct FEv {                   // evento ya preparado para mostrar
    ULONG64 seq = 0, time = 0;
    DWORD   pid = 0;
    int     op = OP_OPEN;
    bool    dir = false, noise = false;
    std::wstring path, name, folder, ext, proc, timeText, hay;
};

struct FileAgg {
    std::wstring path, name, folder, key;
    ULONG64 count = 0, last = 0;
    int lastOp = OP_OPEN;
    bool dir = false, noise = false;
    std::vector<std::wstring> procs;
    std::wstring procText, hay;
};

struct ProcAgg {
    std::wstring name, key, lastFile, pidText;
    ULONG64 total = 0;
    int secCount = 0, rate = 0;
    std::unordered_set<size_t> files;
    std::vector<DWORD> pids;
    bool noise = false;
};

// ---------------------------------------------------------------------
//  Estado global
// ---------------------------------------------------------------------
static HINSTANCE g_hInst;
static HWND  g_hWnd, g_hFilter, g_hLblFilter, g_hOps, g_hHideDirs, g_hHideNoise, g_hAutoScroll,
             g_hPause, g_hClear, g_hExport, g_hStatus, g_hGraph, g_hTab, g_hInfo;
static HWND  g_lists[NTABS];
static HFONT g_hFont, g_hFontBold;
static HACCEL g_hAccel;
static double g_scale = 1.0;
static int   g_tab = TAB_LIVE;

// ETW
static TRACEHANDLE g_session = 0, g_trace = INVALID_PROCESSTRACE_HANDLE;
static HANDLE g_traceThread = nullptr;
static bool   g_legacy = false, g_forceLegacy = false, g_etwOk = false;
static std::wstring g_etwError;
static DWORD  g_selfPid = 0;
static volatile LONG g_paused = 0;
static CRITICAL_SECTION g_qLock;
static std::vector<RawEv> g_queue;
static volatile LONG g_lost = 0;

// Datos
static std::deque<FEv> g_events;
static ULONG64 g_firstSeq = 1, g_nextSeq = 1;
static std::vector<ULONG64> g_liveView;
static std::unordered_map<std::wstring, FileAgg> g_files;
static std::unordered_map<std::wstring, ProcAgg> g_procs;
static std::vector<const FileAgg*> g_fileRows;
static std::vector<const ProcAgg*> g_procRows;
static std::vector<std::wstring> g_terms;
static int  g_fSortCol = F_COUNT, g_pSortCol = P_RATE;
static bool g_fSortAsc = false, g_pSortAsc = false;
static int  g_procMaxRate = 0;
static ULONG64 g_total = 0;
static int  g_secCount = 0, g_rate = 0;
static std::vector<double> g_rateHist(GRAPH_N, 0.0);

// Caches
static std::unordered_map<DWORD, std::wstring> g_procNames;
static DWORD g_lastSnapshot = 0;
static std::vector<std::pair<std::wstring, std::wstring>> g_devMap;   // \Device\HarddiskVolume3 -> C:
static std::unordered_map<std::wstring, char> g_dirCache;
static std::unordered_set<std::wstring> g_knownDirs;   // rutas (en minúsculas) vistas como carpeta padre

static int S(int v) { return (int)(v * g_scale + 0.5); }

// ---------------------------------------------------------------------
//  Utilidades
// ---------------------------------------------------------------------
static std::wstring Fmt(const wchar_t* f, ...) {
    wchar_t b[2048];
    va_list ap;
    va_start(ap, f);
    _vsnwprintf(b, 2047, f, ap);
    va_end(ap);
    b[2047] = 0;
    return b;
}

static std::wstring Lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

static bool EndsWithI(const std::wstring& s, const wchar_t* suf) {
    size_t n = wcslen(suf);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, suf) == 0;
}

static bool ContainsI(const std::wstring& lowerHay, const wchar_t* lowerNeedle) {
    return lowerHay.find(lowerNeedle) != std::wstring::npos;
}

static std::wstring TimeText(ULONG64 ft, bool ms) {
    FILETIME u = { (DWORD)ft, (DWORD)(ft >> 32) }, l;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&u, &l);
    FileTimeToSystemTime(&l, &st);
    return ms ? Fmt(L"%02d:%02d:%02d.%03d", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds)
              : Fmt(L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
}

static const wchar_t* OpText(int op) {
    switch (op) {
    case OP_SUPERSEDE:   return L"Reemplazar";
    case OP_OPEN:        return L"Abrir";
    case OP_CREATE:      return L"Crear";
    case OP_OPENIF:      return L"Abrir o crear";
    case OP_OVERWRITE:   return L"Sobrescribir";
    case OP_OVERWRITEIF: return L"Sobrescribir o crear";
    case OP_DELETE:      return L"Eliminar";
    case OP_RENAME:      return L"Renombrar";
    }
    return L"?";
}

static bool IsElevated() {
    HANDLE t = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
    TOKEN_ELEVATION e = {};
    DWORD sz = 0;
    BOOL ok = GetTokenInformation(t, TokenElevation, &e, sizeof(e), &sz);
    CloseHandle(t);
    return ok && e.TokenIsElevated;
}

static bool IsWin8OrLater() {
    OSVERSIONINFOEXW v = {};
    v.dwOSVersionInfoSize = sizeof(v);
    v.dwMajorVersion = 6;
    v.dwMinorVersion = 2;
    DWORDLONG mask = 0;
    mask = VerSetConditionMask(mask, VER_MAJORVERSION, VER_GREATER_EQUAL);
    mask = VerSetConditionMask(mask, VER_MINORVERSION, VER_GREATER_EQUAL);
    return VerifyVersionInfoW(&v, VER_MAJORVERSION | VER_MINORVERSION, mask) != FALSE;
}

static std::wstring ProcessPath(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return L"";
    wchar_t buf[MAX_PATH * 2];
    DWORD len = MAX_PATH * 2;
    std::wstring r;
    if (QueryFullProcessImageNameW(h, 0, buf, &len)) r.assign(buf, len);
    CloseHandle(h);
    return r;
}

static void CopyToClipboard(const std::wstring& s) {
    if (!OpenClipboard(g_hWnd)) return;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (h) {
        memcpy(GlobalLock(h), s.c_str(), bytes);
        GlobalUnlock(h);
        if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h);
    }
    CloseClipboard();
}

static void RefreshProcNames() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do { g_procNames[pe.th32ProcessID] = pe.szExeFile; } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    g_procNames[0] = L"System Idle Process";
    g_procNames[4] = L"System";
    g_lastSnapshot = GetTickCount();
}

static std::wstring ProcName(DWORD pid) {
    auto it = g_procNames.find(pid);
    if (it != g_procNames.end()) return it->second;
    if (GetTickCount() - g_lastSnapshot > 300) {
        RefreshProcNames();
        it = g_procNames.find(pid);
        if (it != g_procNames.end()) return it->second;
    }
    return Fmt(L"PID %u (terminado)", pid);
}

static void BuildDeviceMap() {
    g_devMap.clear();
    for (wchar_t c = L'A'; c <= L'Z'; ++c) {
        wchar_t drv[3] = { c, L':', 0 };
        wchar_t target[1024];
        if (QueryDosDeviceW(drv, target, 1024)) g_devMap.push_back(std::make_pair(std::wstring(target), std::wstring(drv)));
    }
}

static std::wstring ToDosPath(const std::wstring& p) {
    for (const auto& m : g_devMap) {
        const std::wstring& dev = m.first;
        if (p.size() >= dev.size() && _wcsnicmp(p.c_str(), dev.c_str(), dev.size()) == 0 &&
            (p.size() == dev.size() || p[dev.size()] == L'\\'))
            return m.second + p.substr(dev.size());
    }
    if (_wcsnicmp(p.c_str(), L"\\Device\\Mup\\", 12) == 0) return L"\\\\" + p.substr(12);
    if (_wcsnicmp(p.c_str(), L"\\??\\", 4) == 0) return p.substr(4);
    return p;
}

static bool IsDirPath(const std::wstring& path) {
    if (path.empty()) return false;
    if (path.back() == L'\\') return true;
    if (path.size() == 2 && path[1] == L':') return true;   // la raíz de una unidad
    auto it = g_dirCache.find(path);
    if (it != g_dirCache.end()) return it->second != 0;
    if (g_dirCache.size() > 200000) g_dirCache.clear();
    DWORD a = GetFileAttributesW(path.c_str());
    bool dir = a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
    g_dirCache[path] = dir ? 1 : 0;
    return dir;
}

// "Ruido": accesos internos del sistema que casi nunca interesan
static bool IsNoise(const std::wstring& path, DWORD pid) {
    if (pid == 0 || pid == 4) return true;
    if (path.empty()) return true;
    if (_wcsnicmp(path.c_str(), L"\\Device\\", 8) == 0) return true;   // tuberías, sockets, volúmenes
    if (path.find(L"\\$") != std::wstring::npos) return true;            // metadatos NTFS ($Mft, $Extend...)
    if (EndsWithI(path, L"\\pagefile.sys") || EndsWithI(path, L"\\swapfile.sys") ||
        EndsWithI(path, L"\\hiberfil.sys")) return true;
    std::wstring l = Lower(path);
    if (ContainsI(l, L"\\windows\\prefetch\\") || ContainsI(l, L"\\system volume information")) return true;
    return false;
}

// ---------------------------------------------------------------------
//  ETW: lectura genérica de propiedades con TDH (esquema en caché)
// ---------------------------------------------------------------------
// Tipos de dato de ETW (valores estándar de winmeta.xml; MinGW no trae el enum en tdh.h)
enum {
    IT_UNICODESTRING = 1, IT_ANSISTRING = 2, IT_INT8 = 3, IT_UINT8 = 4, IT_INT16 = 5, IT_UINT16 = 6,
    IT_INT32 = 7, IT_UINT32 = 8, IT_INT64 = 9, IT_UINT64 = 10, IT_FLOAT = 11, IT_DOUBLE = 12,
    IT_BOOLEAN = 13, IT_BINARY = 14, IT_GUID = 15, IT_POINTER = 16, IT_FILETIME = 17,
    IT_SYSTEMTIME = 18, IT_SID = 19, IT_HEXINT32 = 20, IT_HEXINT64 = 21
};

struct PropDef { USHORT inType = 0; USHORT len = 0; USHORT count = 1; bool simple = true; };
struct Schema {
    bool ok = false;
    std::vector<PropDef> props;
    int iPath = -1, iTid = -1, iOpts = -1;
};
static std::unordered_map<ULONG64, Schema> g_schemas;   // solo lo usa el hilo ETW

static const Schema& GetSchema(PEVENT_RECORD r) {
    const EVENT_HEADER& h = r->EventHeader;
    ULONG64 key = (ULONG64)h.ProviderId.Data1 ^ ((ULONG64)h.EventDescriptor.Id << 32) ^
                  ((ULONG64)h.EventDescriptor.Version << 48) ^ ((ULONG64)h.EventDescriptor.Opcode << 56);
    auto it = g_schemas.find(key);
    if (it != g_schemas.end()) return it->second;

    Schema s;
    ULONG size = 0;
    if (TdhGetEventInformation(r, 0, nullptr, nullptr, &size) == ERROR_INSUFFICIENT_BUFFER) {
        std::vector<BYTE> buf(size);
        auto* info = (PTRACE_EVENT_INFO)buf.data();
        if (TdhGetEventInformation(r, 0, nullptr, info, &size) == ERROR_SUCCESS) {
            s.ok = true;
            int pathScore = -1;
            for (ULONG i = 0; i < info->TopLevelPropertyCount; ++i) {
                const EVENT_PROPERTY_INFO& pi = info->EventPropertyInfoArray[i];
                PropDef d;
                if (pi.Flags & (PropertyStruct | PropertyParamLength | PropertyParamCount)) d.simple = false;
                else {
                    d.inType = pi.nonStructType.InType;
                    d.len = pi.length;
                    d.count = pi.count ? pi.count : 1;
                }
                s.props.push_back(d);
                std::wstring name = Lower((const wchar_t*)((const BYTE*)info + pi.NameOffset));
                if (d.simple && d.inType == IT_UNICODESTRING) {
                    int score = (name.find(L"name") != std::wstring::npos || name.find(L"path") != std::wstring::npos) ? 1 : 0;
                    if (score > pathScore) { pathScore = score; s.iPath = (int)i; }
                }
                if (name == L"ttid" || name == L"issuingthreadid" || name == L"threadid") s.iTid = (int)i;
                if (name == L"createoptions") s.iOpts = (int)i;
            }
        }
    }
    return g_schemas.emplace(key, s).first->second;
}

struct Parsed { std::wstring path; ULONG64 tid = 0; ULONG opts = 0; bool hasOpts = false; };

static bool ParseEvent(PEVENT_RECORD r, Parsed& out) {
    const Schema& s = GetSchema(r);
    if (!s.ok || s.iPath < 0) return false;
    int need = std::max(s.iPath, std::max(s.iTid, s.iOpts));
    const BYTE* p = (const BYTE*)r->UserData;
    const BYTE* end = p + r->UserDataLength;
    const size_t ptrSize = (r->EventHeader.Flags & EVENT_HEADER_FLAG_32_BIT_HEADER) ? 4 : 8;

    for (int i = 0; i <= need && i < (int)s.props.size(); ++i) {
        const PropDef& d = s.props[i];
        if (!d.simple || p > end) return !out.path.empty();
        size_t sz = 0;
        switch (d.inType) {
        case IT_UNICODESTRING: {
            const wchar_t* w = (const wchar_t*)p;
            size_t maxc = (size_t)(end - p) / sizeof(wchar_t), n = 0;
            while (n < maxc && w[n]) ++n;
            if (i == s.iPath) out.path.assign(w, n);
            sz = (n + (n < maxc ? 1 : 0)) * sizeof(wchar_t);
            break;
        }
        case IT_ANSISTRING: {
            size_t n = 0, maxc = (size_t)(end - p);
            while (n < maxc && p[n]) ++n;
            sz = n + (n < maxc ? 1 : 0);
            break;
        }
        case IT_INT8: case IT_UINT8:   sz = 1; break;
        case IT_INT16: case IT_UINT16: sz = 2; break;
        case IT_INT32: case IT_UINT32: case IT_HEXINT32:
        case IT_FLOAT: case IT_BOOLEAN: sz = 4; break;
        case IT_INT64: case IT_UINT64: case IT_HEXINT64:
        case IT_DOUBLE: case IT_FILETIME: sz = 8; break;
        case IT_POINTER: sz = ptrSize; break;
        case IT_GUID: case IT_SYSTEMTIME: sz = 16; break;
        default:
            if (d.len) sz = d.len;
            else return !out.path.empty();
        }
        if (d.inType != IT_UNICODESTRING && d.inType != IT_ANSISTRING) sz *= d.count;
        if (p + sz > end) return !out.path.empty();
        if (i == s.iTid) out.tid = (sz == 4) ? *(const UINT32*)p : (sz == 8 ? *(const UINT64*)p : 0);
        if (i == s.iOpts && sz >= 4) { out.opts = *(const UINT32*)p; out.hasOpts = true; }
        p += sz;
    }
    return !out.path.empty();
}

// Nombre del proceso visto desde el hilo ETW. Se consulta en el instante del evento
// para no perder los procesos que viven muy poco (cmd, conhost, scripts...).
static std::unordered_map<DWORD, std::pair<std::wstring, DWORD>> g_etwNames;   // solo hilo ETW

static std::wstring EtwProcName(DWORD pid) {
    if (pid == 0 || pid == 4) return L"";
    DWORD now = GetTickCount();
    auto it = g_etwNames.find(pid);
    if (it != g_etwNames.end() && now - it->second.second < 5000) return it->second.first;
    std::wstring path = ProcessPath(pid);
    std::wstring name;
    if (!path.empty()) {
        size_t s = path.find_last_of(L'\\');
        name = s == std::wstring::npos ? path : path.substr(s + 1);
    } else if (it != g_etwNames.end()) {
        name = it->second.first;
    }
    if (g_etwNames.size() > 5000) g_etwNames.clear();
    g_etwNames[pid] = std::make_pair(name, now);
    return name;
}

// Callback del hilo ETW: filtra rápido y encola. Nada de interfaz aquí.
static void WINAPI OnEtwEvent(PEVENT_RECORD r) {
    const EVENT_HEADER& h = r->EventHeader;
    int op = -1;
    if (IsEqualGUID(h.ProviderId, kKernelFileGuid)) {
        switch (h.EventDescriptor.Id) {
        case 12: op = -1; break;          // Create (abrir / crear)
        case 26: op = OP_DELETE; break;   // DeletePath
        case 27: op = OP_RENAME; break;   // RenamePath
        default: return;
        }
    } else if (IsEqualGUID(h.ProviderId, kFileIoGuid)) {
        if (h.EventDescriptor.Opcode != 64) return;   // FileIo_Create
    } else {
        return;
    }
    if (g_paused) return;

    DWORD pid = h.ProcessId;
    if (pid == g_selfPid) return;

    Parsed ps;
    if (!ParseEvent(r, ps)) return;

    if ((pid == 0xFFFFFFFF || pid == 0) && ps.tid) {   // Windows 7: el PID viene en el hilo
        HANDLE th = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)ps.tid);
        if (th) {
            DWORD p2 = GetProcessIdOfThread(th);
            if (p2) pid = p2;
            CloseHandle(th);
        }
        if (pid == g_selfPid) return;
    }

    RawEv e;
    e.time = (ULONG64)h.TimeStamp.QuadPart;
    e.pid = pid;
    if (op < 0) {
        ULONG disp = ps.hasOpts ? ((ps.opts >> 24) & 0xFF) : (ULONG)OP_OPEN;
        op = disp <= OP_OVERWRITEIF ? (int)disp : OP_OPEN;
        e.dirFlag = ps.hasOpts && (ps.opts & 0x1);   // FILE_DIRECTORY_FILE
    }
    e.op = op;
    e.path = std::move(ps.path);
    e.proc = EtwProcName(pid);

    EnterCriticalSection(&g_qLock);
    if (g_queue.size() < MAX_QUEUE) g_queue.push_back(std::move(e));
    else InterlockedIncrement(&g_lost);
    LeaveCriticalSection(&g_qLock);
}

static DWORD WINAPI TraceThread(LPVOID) {
    ProcessTrace(&g_trace, 1, nullptr, nullptr);
    return 0;
}

static std::vector<BYTE> MakeProps(const wchar_t* name, bool legacy) {
    size_t nameBytes = (wcslen(name) + 1) * sizeof(wchar_t);
    std::vector<BYTE> buf(sizeof(EVENT_TRACE_PROPERTIES) + nameBytes + 2048, 0);
    auto* p = (EVENT_TRACE_PROPERTIES*)buf.data();
    p->Wnode.BufferSize = (ULONG)buf.size();
    p->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    p->Wnode.ClientContext = 1;
    if (legacy) {
        p->Wnode.Guid = kSystemTraceGuid;
        p->EnableFlags = EVENT_TRACE_FLAG_FILE_IO_INIT;
    }
    p->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    p->BufferSize = 256;
    p->MinimumBuffers = 32;
    p->MaximumBuffers = 256;
    p->FlushTimer = 1;
    p->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
    return buf;
}

typedef ULONG (WINAPI* PFN_EnableTraceEx2)(TRACEHANDLE, LPCGUID, ULONG, UCHAR, ULONGLONG, ULONGLONG, ULONG, PVOID);

static bool StartEtw() {
    g_legacy = g_forceLegacy || !IsWin8OrLater();
    const wchar_t* name = g_legacy ? KERNEL_LOGGER_NAMEW : kSessionName;

    if (!g_legacy) {   // por si quedó una sesión nuestra de una ejecución anterior
        auto old = MakeProps(name, false);
        ControlTraceW(0, name, (EVENT_TRACE_PROPERTIES*)old.data(), EVENT_TRACE_CONTROL_STOP);
    }
    auto props = MakeProps(name, g_legacy);
    ULONG r = StartTraceW(&g_session, name, (EVENT_TRACE_PROPERTIES*)props.data());
    if (r == ERROR_ALREADY_EXISTS && g_legacy &&
        MessageBoxW(nullptr,
                    L"El \"NT Kernel Logger\" ya está en uso.\n\n"
                    L"Puede ser de otro programa (Process Monitor, Process Hacker, un antivirus...) "
                    L"o haber quedado abierto si EscanearArchivos se cerró a la fuerza.\n\n"
                    L"¿Detenerlo y usarlo para EscanearArchivos? El otro programa dejaría de recibir sus eventos.",
                    L"EscanearArchivos", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES) {
        auto stop = MakeProps(name, true);
        ControlTraceW(0, name, (EVENT_TRACE_PROPERTIES*)stop.data(), EVENT_TRACE_CONTROL_STOP);
        props = MakeProps(name, true);
        r = StartTraceW(&g_session, name, (EVENT_TRACE_PROPERTIES*)props.data());
    }
    if (r != ERROR_SUCCESS) {
        g_session = 0;
        if (r == ERROR_ACCESS_DENIED)
            g_etwError = L"Acceso denegado: EscanearArchivos necesita ejecutarse como administrador.";
        else if (r == ERROR_ALREADY_EXISTS && g_legacy)
            g_etwError = L"El \"NT Kernel Logger\" ya lo está usando otro programa (por ejemplo Process Monitor). Ciérralo y vuelve a abrir EscanearArchivos.";
        else
            g_etwError = Fmt(L"No se pudo iniciar la sesión de seguimiento (error %u).", r);
        return false;
    }

    if (!g_legacy) {
        auto fn = (PFN_EnableTraceEx2)(void*)GetProcAddress(GetModuleHandleW(L"advapi32.dll"), "EnableTraceEx2");
        r = fn ? fn(g_session, &kKernelFileGuid, 1 /*ENABLE_PROVIDER*/, 5 /*VERBOSE*/,
                    KW_CREATE | KW_DELETE_PATH | KW_RENAME_PATH, 0, 0, nullptr)
               : ERROR_PROC_NOT_FOUND;
        if (r != ERROR_SUCCESS) {
            g_etwError = Fmt(L"No se pudo activar el proveedor de archivos del kernel (error %u).", r);
            auto stop = MakeProps(name, false);
            ControlTraceW(g_session, nullptr, (EVENT_TRACE_PROPERTIES*)stop.data(), EVENT_TRACE_CONTROL_STOP);
            g_session = 0;
            return false;
        }
    }

    EVENT_TRACE_LOGFILEW lf = {};
    lf.LoggerName = (LPWSTR)name;
    lf.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
    lf.EventRecordCallback = OnEtwEvent;
    g_trace = OpenTraceW(&lf);
    if (g_trace == INVALID_PROCESSTRACE_HANDLE) {
        g_etwError = Fmt(L"No se pudo abrir la sesión en tiempo real (error %u).", GetLastError());
        auto stop = MakeProps(name, g_legacy);
        ControlTraceW(g_session, nullptr, (EVENT_TRACE_PROPERTIES*)stop.data(), EVENT_TRACE_CONTROL_STOP);
        g_session = 0;
        return false;
    }
    g_traceThread = CreateThread(nullptr, 0, TraceThread, nullptr, 0, nullptr);
    return true;
}

static void StopEtw() {
    if (g_session) {
        auto stop = MakeProps(g_legacy ? KERNEL_LOGGER_NAMEW : kSessionName, g_legacy);
        ControlTraceW(g_session, nullptr, (EVENT_TRACE_PROPERTIES*)stop.data(), EVENT_TRACE_CONTROL_STOP);
        g_session = 0;
    }
    if (g_trace != INVALID_PROCESSTRACE_HANDLE) {
        CloseTrace(g_trace);
        g_trace = INVALID_PROCESSTRACE_HANDLE;
    }
    if (g_traceThread) {
        WaitForSingleObject(g_traceThread, 3000);
        CloseHandle(g_traceThread);
        g_traceThread = nullptr;
    }
}

// ---------------------------------------------------------------------
//  Filtros y vistas
// ---------------------------------------------------------------------
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static int ComboSel(HWND h) { return (int)SendMessageW(h, CB_GETCURSEL, 0, 0); }

static bool MatchTerms(const std::wstring& hay) {
    for (const auto& t : g_terms) {
        if (t.size() > 1 && t[0] == L'-') {
            if (hay.find(t.c_str() + 1) != std::wstring::npos) return false;
        } else if (hay.find(t) == std::wstring::npos) return false;
    }
    return true;
}

static bool OpMatches(int op) {
    switch (ComboSel(g_hOps)) {
    case 1: return op == OP_OPEN || op == OP_OPENIF;
    case 2: return op == OP_CREATE || op == OP_SUPERSEDE || op == OP_OVERWRITE || op == OP_OVERWRITEIF;
    case 3: return op == OP_DELETE;
    case 4: return op == OP_RENAME;
    }
    return true;
}

static bool EvMatches(const FEv& e) {
    if (e.dir && Checked(g_hHideDirs)) return false;
    if (e.noise && Checked(g_hHideNoise)) return false;
    if (!OpMatches(e.op)) return false;
    return MatchTerms(e.hay);
}

static const FEv& EvAt(ULONG64 seq) { return g_events[(size_t)(seq - g_firstSeq)]; }

static int RowCount(int tab) {
    return tab == TAB_LIVE ? (int)g_liveView.size() : tab == TAB_FILES ? (int)g_fileRows.size()
                                                                       : (int)g_procRows.size();
}

static std::wstring CellText(int tab, int row, int col) {
    if (row < 0 || row >= RowCount(tab)) return L"";
    if (tab == TAB_LIVE) {
        const FEv& e = EvAt(g_liveView[row]);
        switch (col) {
        case L_TIME:   return e.timeText;
        case L_PROC:   return e.proc;
        case L_PID:    return Fmt(L"%u", e.pid);
        case L_OP:     return e.dir ? std::wstring(OpText(e.op)) + L" (carpeta)" : OpText(e.op);
        case L_NAME:   return e.name;
        case L_FOLDER: return e.folder;
        case L_EXT:    return e.ext;
        }
        return L"";
    }
    if (tab == TAB_FILES) {
        const FileAgg& f = *g_fileRows[row];
        switch (col) {
        case F_NAME:   return f.name;
        case F_FOLDER: return f.folder;
        case F_COUNT:  return Fmt(L"%I64u", f.count);
        case F_LAST:   return TimeText(f.last, false);
        case F_LASTOP: return OpText(f.lastOp);
        case F_PROCS:  return f.procText;
        }
        return L"";
    }
    const ProcAgg& p = *g_procRows[row];
    switch (col) {
    case P_PROC:     return p.name;
    case P_RATE:     return Fmt(L"%d /s", p.rate);
    case P_TOTAL:    return Fmt(L"%I64u", p.total);
    case P_FILES:    return Fmt(L"%d", (int)p.files.size());
    case P_LASTFILE: return p.lastFile;
    case P_PIDS:     return p.pidText;
    }
    return L"";
}

static ULONG64 SelectedSeq() {
    int i = ListView_GetNextItem(g_lists[TAB_LIVE], -1, LVNI_SELECTED);
    return (i >= 0 && i < (int)g_liveView.size()) ? g_liveView[i] : 0;
}

static void SelectRow(HWND h, int sel) {
    ListView_SetItemState(h, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (sel >= 0) ListView_SetItemState(h, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
}

static void RestoreLiveSelection(ULONG64 seq) {
    int sel = -1;
    if (seq) {
        auto it = std::lower_bound(g_liveView.begin(), g_liveView.end(), seq);
        if (it != g_liveView.end() && *it == seq) sel = (int)(it - g_liveView.begin());
    }
    SelectRow(g_lists[TAB_LIVE], sel);
}

static void UpdateLiveCount(bool scroll) {
    HWND h = g_lists[TAB_LIVE];
    ListView_SetItemCountEx(h, (int)g_liveView.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    InvalidateRect(h, nullptr, FALSE);
    if (scroll && !g_liveView.empty() && Checked(g_hAutoScroll) &&
        ListView_GetNextItem(h, -1, LVNI_SELECTED) < 0)
        ListView_EnsureVisible(h, (int)g_liveView.size() - 1, FALSE);
}

static void RebuildLive() {
    ULONG64 sel = SelectedSeq();
    g_liveView.clear();
    for (const auto& e : g_events)
        if (EvMatches(e)) g_liveView.push_back(e.seq);
    UpdateLiveCount(true);
    RestoreLiveSelection(sel);
}

static std::wstring SelectedKey(int tab) {
    int i = ListView_GetNextItem(g_lists[tab], -1, LVNI_SELECTED);
    if (i < 0 || i >= RowCount(tab)) return L"";
    return tab == TAB_FILES ? g_fileRows[i]->key : g_procRows[i]->key;
}

static void RebuildFiles() {
    std::wstring sel = SelectedKey(TAB_FILES);
    bool hideDirs = Checked(g_hHideDirs), hideNoise = Checked(g_hHideNoise);
    g_fileRows.clear();
    for (const auto& kv : g_files) {
        const FileAgg& f = kv.second;
        if ((f.dir && hideDirs) || (f.noise && hideNoise) || !OpMatches(f.lastOp)) continue;
        if (!g_terms.empty() && !MatchTerms(f.hay)) continue;
        g_fileRows.push_back(&f);
    }
    const int col = g_fSortCol;
    const bool asc = g_fSortAsc;
    std::sort(g_fileRows.begin(), g_fileRows.end(), [col, asc](const FileAgg* a, const FileAgg* b) {
        int r = 0;
        switch (col) {
        case F_NAME:   r = lstrcmpiW(a->name.c_str(), b->name.c_str()); break;
        case F_FOLDER: r = lstrcmpiW(a->folder.c_str(), b->folder.c_str()); break;
        case F_COUNT:  r = a->count < b->count ? -1 : a->count > b->count; break;
        case F_LAST:   r = a->last < b->last ? -1 : a->last > b->last; break;
        case F_LASTOP: r = a->lastOp - b->lastOp; break;
        case F_PROCS:  r = lstrcmpiW(a->procText.c_str(), b->procText.c_str()); break;
        }
        if (r == 0) r = a->count < b->count ? -1 : a->count > b->count;
        if (r == 0) return a->key < b->key;
        return asc ? r < 0 : r > 0;
    });
    HWND h = g_lists[TAB_FILES];
    ListView_SetItemCountEx(h, (int)g_fileRows.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    int idx = -1;
    if (!sel.empty())
        for (int i = 0; i < (int)g_fileRows.size(); ++i)
            if (g_fileRows[i]->key == sel) { idx = i; break; }
    SelectRow(h, idx);
    InvalidateRect(h, nullptr, FALSE);
}

static void RebuildProcs() {
    std::wstring sel = SelectedKey(TAB_PROCS);
    bool hideNoise = Checked(g_hHideNoise);
    g_procRows.clear();
    g_procMaxRate = 0;
    for (auto& kv : g_procs) {
        ProcAgg& p = kv.second;
        if (p.noise && hideNoise) continue;
        if (!g_terms.empty()) {
            std::wstring hay = Lower(p.name + L"|" + p.lastFile + L"|" + p.pidText);
            if (!MatchTerms(hay)) continue;
        }
        g_procRows.push_back(&p);
        g_procMaxRate = std::max(g_procMaxRate, p.rate);
    }
    const int col = g_pSortCol;
    const bool asc = g_pSortAsc;
    std::sort(g_procRows.begin(), g_procRows.end(), [col, asc](const ProcAgg* a, const ProcAgg* b) {
        int r = 0;
        switch (col) {
        case P_PROC:     r = lstrcmpiW(a->name.c_str(), b->name.c_str()); break;
        case P_RATE:     r = a->rate - b->rate; break;
        case P_TOTAL:    r = a->total < b->total ? -1 : a->total > b->total; break;
        case P_FILES:    r = (int)a->files.size() - (int)b->files.size(); break;
        case P_LASTFILE: r = lstrcmpiW(a->lastFile.c_str(), b->lastFile.c_str()); break;
        case P_PIDS:     r = lstrcmpiW(a->pidText.c_str(), b->pidText.c_str()); break;
        }
        if (r == 0) r = a->total < b->total ? -1 : a->total > b->total;
        if (r == 0) return a->key < b->key;
        return asc ? r < 0 : r > 0;
    });
    HWND h = g_lists[TAB_PROCS];
    ListView_SetItemCountEx(h, (int)g_procRows.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    int idx = -1;
    if (!sel.empty())
        for (int i = 0; i < (int)g_procRows.size(); ++i)
            if (g_procRows[i]->key == sel) { idx = i; break; }
    SelectRow(h, idx);
    InvalidateRect(h, nullptr, FALSE);
}

static void RebuildAll() {
    RebuildLive();
    RebuildFiles();
    RebuildProcs();
}

// ---------------------------------------------------------------------
//  Ingreso de eventos (hilo de la interfaz)
// ---------------------------------------------------------------------
static void Ingest(RawEv& r) {
    FEv e;
    e.seq = g_nextSeq++;
    e.time = r.time;
    e.pid = r.pid;
    e.op = r.op;
    e.path = ToDosPath(r.path);
    e.noise = IsNoise(e.path, e.pid);
    e.dir = r.dirFlag || (r.op != OP_DELETE && r.op != OP_RENAME && !e.noise && IsDirPath(e.path));

    size_t slash = e.path.find_last_of(L'\\');
    if (slash == std::wstring::npos || slash + 1 >= e.path.size()) {
        e.name = e.path;
    } else {
        e.name = e.path.substr(slash + 1);
        e.folder = e.path.substr(0, slash);
    }
    if (e.folder.size() == 2 && e.folder[1] == L':') e.folder += L'\\';

    // Detección estructural de carpetas: sirve para rutas virtualizadas que no existen en disco
    std::wstring key = Lower(e.path);
    if (!e.dir && g_knownDirs.count(key)) e.dir = true;
    if (!e.folder.empty()) {
        std::wstring fk = Lower(e.path.substr(0, slash == std::wstring::npos ? 0 : slash));
        if (!fk.empty() && g_knownDirs.size() < 300000 && g_knownDirs.insert(fk).second) {
            auto pf = g_files.find(fk);
            if (pf != g_files.end()) pf->second.dir = true;   // ya estaba listada como archivo
        }
    }
    size_t dot = e.name.find_last_of(L'.');
    if (!e.dir && dot != std::wstring::npos && dot > 0 && e.name.size() - dot <= 8) e.ext = Lower(e.name.substr(dot + 1));
    if (!r.proc.empty()) {
        e.proc = r.proc;
        g_procNames[e.pid] = r.proc;
    } else {
        e.proc = ProcName(e.pid);
    }
    if (e.pid == 4 || e.pid == 0) e.noise = true;
    e.timeText = TimeText(e.time, true);
    e.hay = Lower(e.proc + L"|" + e.path + L"|" + OpText(e.op) + L"|" + e.ext + Fmt(L"|%u", e.pid));

    ++g_total;
    ++g_secCount;

    // Por archivo
    auto fit = g_files.find(key);
    if (fit == g_files.end() && g_files.size() < MAX_FILES) {
        FileAgg f;
        f.path = e.path; f.name = e.name; f.folder = e.folder; f.key = key;
        f.dir = e.dir; f.noise = e.noise;
        fit = g_files.emplace(key, f).first;
    }
    if (fit != g_files.end()) {
        FileAgg& f = fit->second;
        if (e.dir) f.dir = true;
        f.count++;
        f.last = e.time;
        f.lastOp = e.op;
        if (std::find(f.procs.begin(), f.procs.end(), e.proc) == f.procs.end() && f.procs.size() < 6) {
            f.procs.push_back(e.proc);
            f.procText.clear();
            for (size_t i = 0; i < f.procs.size(); ++i) { if (i) f.procText += L", "; f.procText += f.procs[i]; }
            f.hay = Lower(f.path + L"|" + f.procText);
        }
    }

    // Por proceso (sin carpetas ni ruido de rutas)
    if (!e.dir && !(e.noise && e.pid != 4 && e.pid != 0)) {
        std::wstring pk = Lower(e.proc);
        ProcAgg& p = g_procs[pk];
        if (p.key.empty()) { p.key = pk; p.name = e.proc; p.noise = (e.pid == 4 || e.pid == 0); }
        p.total++;
        p.secCount++;
        p.lastFile = e.path;
        p.files.insert(std::hash<std::wstring>()(key));
        if (std::find(p.pids.begin(), p.pids.end(), e.pid) == p.pids.end()) {
            p.pids.push_back(e.pid);
            std::sort(p.pids.begin(), p.pids.end());
            p.pidText.clear();
            for (size_t i = 0; i < p.pids.size() && i < 6; ++i) { if (i) p.pidText += L", "; p.pidText += Fmt(L"%u", p.pids[i]); }
            if (p.pids.size() > 6) p.pidText += Fmt(L" (+%d)", (int)p.pids.size() - 6);
        }
    }

    bool show = EvMatches(e);
    g_events.push_back(std::move(e));
    if (show) g_liveView.push_back(g_events.back().seq);
}

static void Drain() {
    std::vector<RawEv> batch;
    EnterCriticalSection(&g_qLock);
    batch.swap(g_queue);
    LeaveCriticalSection(&g_qLock);
    if (batch.empty()) return;

    ULONG64 sel = SelectedSeq();
    for (auto& r : batch) Ingest(r);

    bool trimmed = false;
    while (g_events.size() > MAX_EVENTS) { g_events.pop_front(); ++g_firstSeq; trimmed = true; }
    if (trimmed) {
        auto it = std::lower_bound(g_liveView.begin(), g_liveView.end(), g_firstSeq);
        g_liveView.erase(g_liveView.begin(), it);
    }
    UpdateLiveCount(true);
    if (trimmed) RestoreLiveSelection(sel);
}

// ---------------------------------------------------------------------
//  Gráfica: aperturas por segundo
// ---------------------------------------------------------------------
static double NiceCeil(double v) {
    if (v <= 10) return 10;
    double p = std::pow(10.0, std::floor(std::log10(v)));
    double m = v / p;
    return (m <= 1 ? 1 : m <= 2 ? 2 : m <= 5 ? 5 : 10) * p;
}

static LRESULT CALLBACK GraphProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg != WM_PAINT) return DefWindowProcW(h, msg, wp, lp);

    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    int w = rc.right, ht = rc.bottom;
    if (w > 0 && ht > 0) {
        HDC dc = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, w, ht);
        HGDIOBJ oldBmp = SelectObject(dc, bmp);
        HBRUSH bg = CreateSolidBrush(RGB(16, 20, 28));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);

        int left = S(10), right = w - S(10), top = S(30), bottom = ht - S(8);
        if (right > left + 10 && bottom > top + 10) {
            double maxV = 0;
            for (double v : g_rateHist) maxV = std::max(maxV, v);
            double scale = NiceCeil(maxV * 1.1);

            HPEN grid = CreatePen(PS_SOLID, 1, RGB(36, 44, 58));
            HGDIOBJ oldPen = SelectObject(dc, grid);
            for (int k = 0; k <= 4; ++k) {
                int y = top + (bottom - top) * k / 4;
                MoveToEx(dc, left, y, nullptr);
                LineTo(dc, right, y);
            }
            for (int k = 0; k <= GRAPH_N; k += 10) {
                int x = left + (right - left) * k / GRAPH_N;
                MoveToEx(dc, x, top, nullptr);
                LineTo(dc, x, bottom);
            }
            std::vector<POINT> pts(GRAPH_N + 2);
            for (int i = 0; i < GRAPH_N; ++i) {
                pts[i].x = left + (int)((double)(right - left) * i / (GRAPH_N - 1));
                pts[i].y = bottom - (int)((bottom - top) * std::min(1.0, g_rateHist[i] / scale));
            }
            pts[GRAPH_N] = { right, bottom };
            pts[GRAPH_N + 1] = { left, bottom };
            HBRUSH fill = CreateSolidBrush(RGB(30, 50, 90));
            HGDIOBJ oldBr = SelectObject(dc, fill);
            SelectObject(dc, GetStockObject(NULL_PEN));
            Polygon(dc, pts.data(), GRAPH_N + 2);
            SelectObject(dc, oldBr);
            DeleteObject(fill);
            HPEN line = CreatePen(PS_SOLID, std::max(1, S(2)), RGB(90, 170, 255));
            SelectObject(dc, line);
            Polyline(dc, pts.data(), GRAPH_N);
            SelectObject(dc, oldPen);
            DeleteObject(grid);
            DeleteObject(line);

            SetBkMode(dc, TRANSPARENT);
            HGDIOBJ oldFont = SelectObject(dc, g_hFontBold);
            int x = left, ty = S(7);
            SIZE sz;
            std::wstring t1 = L"ACTIVIDAD DE ARCHIVOS";
            SetTextColor(dc, RGB(150, 165, 185));
            TextOutW(dc, x, ty, t1.c_str(), (int)t1.size());
            GetTextExtentPoint32W(dc, t1.c_str(), (int)t1.size(), &sz);
            x += sz.cx + S(18);
            std::wstring t2 = Fmt(L"\u25CF %d eventos/s", g_rate);
            SetTextColor(dc, RGB(90, 170, 255));
            TextOutW(dc, x, ty, t2.c_str(), (int)t2.size());
            SelectObject(dc, g_hFont);
            std::wstring info = Fmt(L"Escala %.0f/s   \u00B7   Total sesión %I64u eventos   \u00B7   últimos 120 s",
                                    scale, g_total);
            GetTextExtentPoint32W(dc, info.c_str(), (int)info.size(), &sz);
            SetTextColor(dc, RGB(120, 135, 155));
            TextOutW(dc, right - sz.cx, ty, info.c_str(), (int)info.size());
            SelectObject(dc, oldFont);
        }
        BitBlt(hdc, 0, 0, w, ht, dc, 0, 0, SRCCOPY);
        SelectObject(dc, oldBmp);
        DeleteObject(bmp);
        DeleteDC(dc);
    }
    EndPaint(h, &ps);
    return 0;
}

// ---------------------------------------------------------------------
//  Cada segundo: ritmos, gráfica, vistas agregadas y barra de estado
// ---------------------------------------------------------------------
static void UpdateStatus() {
    int shown = RowCount(g_tab);
    std::wstring p0 = Fmt(L"  Eventos: %I64u", g_total);
    std::wstring p1 = Fmt(L"Ritmo: %d/s", g_rate);
    std::wstring p2 = Fmt(L"Mostrando: %d", shown);
    std::wstring p3 = g_etwOk ? (g_legacy ? L"Motor: NT Kernel Logger" : L"Motor: Kernel-File (ETW)")
                              : L"Motor: DETENIDO";
    LONG lost = g_lost;
    std::wstring p4 = Fmt(L"%s%s", g_paused ? L"PAUSADO   " : L"",
                          lost ? Fmt(L"Eventos descartados por saturación: %ld", lost).c_str() : L"");
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)p0.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)p1.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 2, (LPARAM)p2.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 3, (LPARAM)p3.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 4, (LPARAM)p4.c_str());
}

static void OnSecond() {
    if (!g_paused) {
        g_rate = g_secCount;
        g_secCount = 0;
        g_rateHist.erase(g_rateHist.begin());
        g_rateHist.push_back((double)g_rate);
        for (auto& kv : g_procs) { kv.second.rate = kv.second.secCount; kv.second.secCount = 0; }
        InvalidateRect(g_hGraph, nullptr, FALSE);
    }
    if (g_tab == TAB_FILES) RebuildFiles();
    if (g_tab == TAB_PROCS) RebuildProcs();
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  Acciones
// ---------------------------------------------------------------------
struct ColSpec { const wchar_t* name; int w; int fmt; };
static const ColSpec kLiveCols[NLCOLS] = {
    { L"Hora", 95, LVCFMT_LEFT },        { L"Proceso", 170, LVCFMT_LEFT },
    { L"PID", 60, LVCFMT_RIGHT },        { L"Operación", 130, LVCFMT_LEFT },
    { L"Archivo", 260, LVCFMT_LEFT },    { L"Carpeta", 520, LVCFMT_LEFT },
    { L"Tipo", 60, LVCFMT_LEFT },
};
static const ColSpec kFileCols[NFCOLS] = {
    { L"Archivo", 280, LVCFMT_LEFT },    { L"Carpeta", 480, LVCFMT_LEFT },
    { L"Veces", 80, LVCFMT_RIGHT },      { L"Último acceso", 100, LVCFMT_LEFT },
    { L"Última operación", 140, LVCFMT_LEFT }, { L"Procesos", 300, LVCFMT_LEFT },
};
static const ColSpec kProcCols[NPCOLS] = {
    { L"Proceso", 200, LVCFMT_LEFT },    { L"Ahora", 100, LVCFMT_RIGHT },
    { L"Total", 100, LVCFMT_RIGHT },     { L"Archivos distintos", 130, LVCFMT_RIGHT },
    { L"Último archivo", 600, LVCFMT_LEFT }, { L"PID(s)", 160, LVCFMT_LEFT },
};
static const ColSpec* const kCols[NTABS] = { kLiveCols, kFileCols, kProcCols };
static const int kNumCols[NTABS] = { NLCOLS, NFCOLS, NPCOLS };

static int SelectedRow() {
    int i = ListView_GetNextItem(g_lists[g_tab], -1, LVNI_SELECTED);
    return (i >= 0 && i < RowCount(g_tab)) ? i : -1;
}

static std::wstring SelectedRowText() {
    int i = SelectedRow();
    if (i < 0) return L"";
    std::wstring s;
    for (int c = 0; c < kNumCols[g_tab]; ++c) { if (c) s += L'\t'; s += CellText(g_tab, i, c); }
    return s;
}

static std::wstring SelectedPath() {
    int i = SelectedRow();
    if (i < 0) return L"";
    if (g_tab == TAB_LIVE) return EvAt(g_liveView[i]).path;
    if (g_tab == TAB_FILES) return g_fileRows[i]->path;
    return g_procRows[i]->lastFile;
}

static std::wstring SelectedFolder() {
    int i = SelectedRow();
    if (i < 0) return L"";
    if (g_tab == TAB_LIVE) return EvAt(g_liveView[i]).folder;
    if (g_tab == TAB_FILES) return g_fileRows[i]->folder;
    return L"";
}

static bool SelectedProc(std::wstring& name, std::vector<DWORD>& pids) {
    int i = SelectedRow();
    if (i < 0) return false;
    if (g_tab == TAB_LIVE) { const FEv& e = EvAt(g_liveView[i]); name = e.proc; pids = { e.pid }; return true; }
    if (g_tab == TAB_PROCS) { name = g_procRows[i]->name; pids = g_procRows[i]->pids; return true; }
    return false;
}

static std::wstring QuoteTerm(const std::wstring& s) {
    return s.find(L' ') != std::wstring::npos ? L"\"" + s + L"\"" : s;
}

static void ApplyFilterText() {
    int len = GetWindowTextLengthW(g_hFilter);
    std::wstring t(len + 1, L'\0');
    GetWindowTextW(g_hFilter, &t[0], len + 1);
    t.resize(len);
    t = Lower(t);
    g_terms.clear();
    size_t i = 0, n = t.size();
    while (i < n) {
        while (i < n && t[i] == L' ') ++i;
        if (i >= n) break;
        bool neg = false;
        if (t[i] == L'-' && i + 1 < n && t[i + 1] == L'"') { neg = true; ++i; }
        std::wstring term;
        if (t[i] == L'"') {
            size_t j = t.find(L'"', i + 1);
            if (j == std::wstring::npos) j = n;
            term = t.substr(i + 1, j - i - 1);
            i = j + 1;
        } else {
            size_t j = i;
            while (j < n && t[j] != L' ') ++j;
            term = t.substr(i, j - i);
            i = j;
        }
        if (!term.empty() && term != L"-") g_terms.push_back(neg ? L"-" + term : term);
    }
}

static void OpenLocation() {
    std::wstring p = SelectedPath();
    if (g_tab == TAB_PROCS) {
        std::wstring name;
        std::vector<DWORD> pids;
        if (SelectedProc(name, pids))
            for (DWORD pid : pids) { std::wstring e = ProcessPath(pid); if (!e.empty()) { p = e; break; } }
    }
    if (p.empty()) return;
    DWORD a = GetFileAttributesW(p.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) {
        // Ya no existe (temporal o eliminado): abrir la carpeta si existe
        size_t s = p.find_last_of(L'\\');
        std::wstring folder = s == std::wstring::npos ? p : p.substr(0, s);
        if (GetFileAttributesW(folder.c_str()) == INVALID_FILE_ATTRIBUTES) {
            MessageBoxW(g_hWnd, (L"Ese archivo ya no existe:\n" + p).c_str(), L"Abrir ubicación", MB_ICONINFORMATION);
            return;
        }
        ShellExecuteW(g_hWnd, L"open", L"explorer.exe", (L"\"" + folder + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        return;
    }
    ShellExecuteW(g_hWnd, L"open", L"explorer.exe", (L"/select,\"" + p + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

static void KillSelected() {
    std::wstring name;
    std::vector<DWORD> all, pids;
    if (!SelectedProc(name, all)) return;
    for (DWORD p : all) if (p != 0 && p != 4 && p != g_selfPid) pids.push_back(p);
    if (pids.empty()) {
        MessageBoxW(g_hWnd, L"Este proceso no se puede finalizar.", L"Finalizar proceso", MB_ICONWARNING);
        return;
    }
    std::wstring q = pids.size() == 1
        ? Fmt(L"¿Finalizar \"%s\" (PID %u)?\n\nSe perderán los datos no guardados de ese programa.", name.c_str(), pids[0])
        : Fmt(L"¿Finalizar los %d procesos de \"%s\"?\n\nSe perderán los datos no guardados de ese programa.",
              (int)pids.size(), name.c_str());
    if (MessageBoxW(g_hWnd, q.c_str(), L"Finalizar proceso", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES) return;
    int failed = 0;
    for (DWORD p : pids) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, p);
        if (!h || !TerminateProcess(h, 1)) ++failed;
        if (h) CloseHandle(h);
    }
    if (failed) MessageBoxW(g_hWnd, L"No se pudo finalizar el proceso.", L"Finalizar proceso", MB_ICONERROR);
}

static void SetPaused(bool p) {
    InterlockedExchange(&g_paused, p ? 1 : 0);
    SetWindowTextW(g_hPause, p ? L"Reanudar" : L"Pausar");
    UpdateStatus();
}

static void ClearAll() {
    EnterCriticalSection(&g_qLock);
    g_queue.clear();
    LeaveCriticalSection(&g_qLock);
    g_liveView.clear();
    g_fileRows.clear();
    g_procRows.clear();
    for (int t = 0; t < NTABS; ++t) ListView_SetItemCountEx(g_lists[t], 0, 0);
    g_events.clear();
    g_firstSeq = g_nextSeq;
    g_files.clear();
    g_procs.clear();
    g_total = 0;
    g_secCount = g_rate = 0;
    std::fill(g_rateHist.begin(), g_rateHist.end(), 0.0);
    InterlockedExchange(&g_lost, 0);
    InvalidateRect(g_hGraph, nullptr, FALSE);
    UpdateStatus();
}

static void ExportCsv() {
    static const wchar_t* prefix[NTABS] = { L"archivos_en_vivo", L"archivos_por_ruta", L"archivos_por_proceso" };
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t file[MAX_PATH];
    lstrcpynW(file, Fmt(L"%s_%04d%02d%02d_%02d%02d%02d.csv", prefix[g_tab], st.wYear, st.wMonth, st.wDay,
                        st.wHour, st.wMinute, st.wSecond).c_str(), MAX_PATH);
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hWnd;
    ofn.lpstrFilter = L"CSV (*.csv)\0*.csv\0Todos los archivos\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"csv";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;

    auto quote = [](const std::wstring& s) {
        std::wstring q = L"\"";
        for (wchar_t ch : s) { if (ch == L'"') q += L'"'; q += ch; }
        return q + L"\"";
    };
    int nc = kNumCols[g_tab], nr = RowCount(g_tab);
    std::wstring out;
    for (int c = 0; c < nc; ++c) { if (c) out += L','; out += quote(kCols[g_tab][c].name); }
    if (g_tab != TAB_PROCS) out += L",\"Ruta completa\"";
    out += L"\r\n";
    for (int r = 0; r < nr; ++r) {
        for (int c = 0; c < nc; ++c) { if (c) out += L','; out += quote(CellText(g_tab, r, c)); }
        if (g_tab == TAB_LIVE) out += L"," + quote(EvAt(g_liveView[r]).path);
        if (g_tab == TAB_FILES) out += L"," + quote(g_fileRows[r]->path);
        out += L"\r\n";
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, out.c_str(), (int)out.size(), nullptr, 0, nullptr, nullptr);
    std::string utf8(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, out.c_str(), (int)out.size(), &utf8[0], n, nullptr, nullptr);
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        MessageBoxW(g_hWnd, L"No se pudo crear el archivo.", L"Exportar", MB_ICONERROR);
        return;
    }
    DWORD wr;
    const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
    WriteFile(f, bom, 3, &wr, nullptr);
    WriteFile(f, utf8.data(), (DWORD)utf8.size(), &wr, nullptr);
    CloseHandle(f);
    MessageBoxW(g_hWnd, Fmt(L"Se exportaron %d filas a:\n%s", nr, file).c_str(), L"Exportar", MB_ICONINFORMATION);
}

static void UpdateSortArrow(int tab) {
    if (tab == TAB_LIVE) return;
    int col = tab == TAB_FILES ? g_fSortCol : g_pSortCol;
    bool asc = tab == TAB_FILES ? g_fSortAsc : g_pSortAsc;
    HWND hdr = ListView_GetHeader(g_lists[tab]);
    for (int i = 0; i < kNumCols[tab]; ++i) {
        HDITEMW hi = {};
        hi.mask = HDI_FORMAT;
        Header_GetItem(hdr, i, &hi);
        hi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == col) hi.fmt |= asc ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(hdr, i, &hi);
    }
}

static const wchar_t* TabInfo() {
    if (!g_etwOk) return g_etwError.c_str();
    switch (g_tab) {
    case TAB_LIVE:
        return L"Cada archivo que abre, crea, elimina o renombra cualquier programa, al instante.   "
               L"Selecciona una fila para dejar de desplazar.   Doble clic = abrir su carpeta.";
    case TAB_FILES:
        return L"Archivos agrupados: cuántas veces se abrió cada uno y qué programas lo usaron.   "
               L"Doble clic = abrir su carpeta.";
    default:
        return L"Qué programa está tocando más archivos ahora mismo (\"Ahora\" = eventos en el último segundo).   "
               L"Doble clic = ver sus archivos en vivo.";
    }
}

static void OnTabChanged() {
    g_tab = TabCtrl_GetCurSel(g_hTab);
    if (g_tab < 0 || g_tab >= NTABS) g_tab = TAB_LIVE;
    for (int t = 0; t < NTABS; ++t) ShowWindow(g_lists[t], t == g_tab ? SW_SHOW : SW_HIDE);
    if (g_tab == TAB_FILES) RebuildFiles();
    if (g_tab == TAB_PROCS) RebuildProcs();
    SetWindowTextW(g_hInfo, TabInfo());
    InvalidateRect(g_hInfo, nullptr, TRUE);
    UpdateStatus();
}

static void SelectTab(int t) {
    TabCtrl_SetCurSel(g_hTab, t);
    OnTabChanged();
}

static void ShowContextMenu() {
    int i = SelectedRow();
    bool has = i >= 0;
    UINT f = has ? MF_STRING : MF_STRING | MF_GRAYED;
    HMENU m = CreatePopupMenu();
    std::wstring name;
    std::vector<DWORD> pids;
    bool hasProc = SelectedProc(name, pids);

    if (g_tab == TAB_PROCS) {
        AppendMenuW(m, f, IDM_SHOWLIVE, hasProc ? (L"Ver en vivo lo que abre " + name + L"\tDoble clic").c_str() : L"Ver en vivo");
        AppendMenuW(m, f, IDM_COPYROW, L"Copiar fila\tCtrl+C");
        AppendMenuW(m, f, IDM_COPYPATH, L"Copiar ruta del último archivo");
        AppendMenuW(m, f, IDM_OPENLOC, L"Abrir ubicación del programa");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, f, IDM_EXCLUDEPROC, hasProc ? (L"Ocultar " + name).c_str() : L"Ocultar proceso");
        AppendMenuW(m, f, IDM_KILL, (hasProc && pids.size() > 1) ? L"Finalizar todos sus procesos..." : L"Finalizar proceso...");
    } else {
        AppendMenuW(m, f, IDM_OPENLOC, L"Abrir ubicación del archivo\tDoble clic");
        AppendMenuW(m, f, IDM_COPYPATH, L"Copiar ruta completa");
        AppendMenuW(m, f, IDM_COPYROW, L"Copiar fila\tCtrl+C");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, f, IDM_FILTERFOLDER, L"Filtrar por esta carpeta");
        if (g_tab == TAB_LIVE) {
            AppendMenuW(m, f, IDM_FILTERPROC, hasProc ? (L"Filtrar por " + name).c_str() : L"Filtrar por proceso");
            AppendMenuW(m, f, IDM_EXCLUDEPROC, hasProc ? (L"Ocultar " + name).c_str() : L"Ocultar proceso");
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(m, f, IDM_KILL, L"Finalizar proceso...");
        }
    }
    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

// ---------------------------------------------------------------------
//  Icono (documento con lupa), generado por código
// ---------------------------------------------------------------------
static HICON CreateAppIcon(int sz) {
    HDC sdc = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(sdc);
    HBITMAP color = CreateCompatibleBitmap(sdc, sz, sz);
    HBITMAP mask = CreateBitmap(sz, sz, 1, 1, nullptr);
    RECT r = { 0, 0, sz, sz };
    int pw = std::max(1, sz / 16);
    RECT page = { sz / 8, sz / 16, sz * 3 / 4, sz * 7 / 8 };

    HGDIOBJ oldBmp = SelectObject(dc, color);
    FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    HBRUSH paper = CreateSolidBrush(RGB(16, 26, 40));
    HPEN edge = CreatePen(PS_SOLID, pw, RGB(90, 170, 255));
    HGDIOBJ oldBr = SelectObject(dc, paper);
    HGDIOBJ oldPen = SelectObject(dc, edge);
    Rectangle(dc, page.left, page.top, page.right, page.bottom);
    for (int k = 1; k <= 3; ++k) {
        int y = page.top + (page.bottom - page.top) * k / 5;
        MoveToEx(dc, page.left + sz / 10, y, nullptr);
        LineTo(dc, page.right - sz / 10, y);
    }
    HPEN lens = CreatePen(PS_SOLID, std::max(2, sz / 10), RGB(255, 160, 50));
    SelectObject(dc, lens);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    int c = sz * 5 / 8, rad = sz / 5;
    Ellipse(dc, c - rad, c - rad, c + rad, c + rad);
    MoveToEx(dc, c + rad * 7 / 10, c + rad * 7 / 10, nullptr);
    LineTo(dc, sz - pw, sz - pw);
    SelectObject(dc, oldBr);
    SelectObject(dc, oldPen);
    DeleteObject(paper);
    DeleteObject(edge);
    DeleteObject(lens);

    // máscara: blanco = transparente; todo lo que no es negro en el color es opaco
    SelectObject(dc, mask);
    FillRect(dc, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
    HDC cdc = CreateCompatibleDC(sdc);
    HGDIOBJ oc = SelectObject(cdc, color);
    for (int y = 0; y < sz; ++y)
        for (int x = 0; x < sz; ++x)
            if (GetPixel(cdc, x, y) != RGB(0, 0, 0)) SetPixel(dc, x, y, RGB(0, 0, 0));
    SelectObject(cdc, oc);
    DeleteDC(cdc);
    SelectObject(dc, oldBmp);

    ICONINFO ii = {};
    ii.fIcon = TRUE;
    ii.hbmMask = mask;
    ii.hbmColor = color;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    DeleteDC(dc);
    ReleaseDC(nullptr, sdc);
    return icon;
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd,
                             (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}

// ---------------------------------------------------------------------
//  Fondo de las listas: wallpaper difuminado y oscurecido (wallpaper.jpg,
//  incrustado en el .exe). Se pinta fijo debajo de las filas, ajustado
//  para cubrir la lista, y las filas quedan transparentes encima.
// ---------------------------------------------------------------------
static bool g_logoBg = false;          // filas transparentes (hay fondo)
static HBITMAP g_wallSrc = nullptr;
static int g_wallW = 0, g_wallH = 0;
static bool g_wallTried = false;
struct WallCache { int w, h; HBITMAP bmp; };
static std::vector<WallCache> g_wallCache;

static void LoadWallpaper() {
    if (g_wallTried) return;
    g_wallTried = true;
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(3), MAKEINTRESOURCEW(10));   // 10 = RT_RCDATA
    if (!r) return;
    HGLOBAL res = LoadResource(nullptr, r);
    DWORD sz = SizeofResource(nullptr, r);
    const void* data = res ? LockResource(res) : nullptr;
    if (!data || !sz) return;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!g) return;
    memcpy(GlobalLock(g), data, sz);
    GlobalUnlock(g);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IStream* st = nullptr;
    if (FAILED(CreateStreamOnHGlobal(g, TRUE, &st))) { GlobalFree(g); return; }
    IPicture* pic = nullptr;
    if (SUCCEEDED(OleLoadPicture(st, (LONG)sz, FALSE, IID_IPicture, (void**)&pic)) && pic) {
        OLE_HANDLE hb = 0;
        if (SUCCEEDED(pic->get_Handle(&hb)) && hb) {
            g_wallSrc = (HBITMAP)CopyImage((HBITMAP)(UINT_PTR)hb, IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION);
            BITMAP bm = {};
            if (g_wallSrc && GetObjectW(g_wallSrc, sizeof(bm), &bm)) { g_wallW = bm.bmWidth; g_wallH = bm.bmHeight; }
        }
        pic->Release();
    }
    st->Release();
}

// El wallpaper escalado (recortado para cubrir sin deformar) al tamaño pedido
static HBITMAP WallFor(HDC ref, int w, int h) {
    for (auto& c : g_wallCache) if (c.w == w && c.h == h) return c.bmp;
    if (!g_wallSrc || w <= 0 || h <= 0) return nullptr;
    HBITMAP bmp = CreateCompatibleBitmap(ref, w, h);
    if (!bmp) return nullptr;
    HDC src = CreateCompatibleDC(ref), dst = CreateCompatibleDC(ref);
    HGDIOBJ os = SelectObject(src, g_wallSrc), od = SelectObject(dst, bmp);
    double sc = std::max((double)w / g_wallW, (double)h / g_wallH);
    int cw = std::max(1, (int)(w / sc)), ch = std::max(1, (int)(h / sc));
    int cx = (g_wallW - cw) / 2, cy = (g_wallH - ch) / 2;
    SetStretchBltMode(dst, HALFTONE);
    SetBrushOrgEx(dst, 0, 0, nullptr);
    StretchBlt(dst, 0, 0, w, h, src, cx, cy, cw, ch, SRCCOPY);
    SelectObject(src, os);
    SelectObject(dst, od);
    DeleteDC(src);
    DeleteDC(dst);
    if (g_wallCache.size() >= 10) { DeleteObject(g_wallCache.front().bmp); g_wallCache.erase(g_wallCache.begin()); }
    g_wallCache.push_back({ w, h, bmp });
    return bmp;
}

// Zona que la lista estÃ¡ repintando ahora (el fondo solo se pinta ahÃ­: si se
// pintara entero, borrarÃ­a el texto de las filas que no se vuelven a dibujar)
static HWND g_wallPaintWnd = nullptr;
static RECT g_wallPaintRc = {};

// Al desplazar, la lista se repinta entera para que el fondo no se mueva con las filas
static LRESULT CALLBACK LogoListProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_PAINT) {
        UINT_PTR key = (UINT_PTR)MAKELONG(ListView_GetTopIndex(h) & 0xFFFF, GetScrollPos(h, SB_HORZ) & 0xFFFF) + 1;
        if ((UINT_PTR)GetPropW(h, L"LogoKey") != key) {
            SetPropW(h, L"LogoKey", (HANDLE)key);
            InvalidateRect(h, nullptr, FALSE);
        }
        RECT ur;
        if (!GetUpdateRect(h, &ur, FALSE)) GetClientRect(h, &ur);
        HWND prevWnd = g_wallPaintWnd;
        RECT prevRc = g_wallPaintRc;
        g_wallPaintWnd = h;
        g_wallPaintRc = ur;
        LRESULT r = DefSubclassProc(h, msg, wp, lp);
        g_wallPaintWnd = prevWnd;
        g_wallPaintRc = prevRc;
        return r;
    } else if (msg == WM_VSCROLL || msg == WM_HSCROLL || msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL || msg == WM_KEYDOWN) {
        LRESULT r = DefSubclassProc(h, msg, wp, lp);
        RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        return r;
    } else if (msg == WM_SIZE) {
        InvalidateRect(h, nullptr, FALSE);
    } else if (msg == WM_NCDESTROY) {
        RemovePropW(h, L"LogoKey");
        RemoveWindowSubclass(h, LogoListProc, 1);
    }
    return DefSubclassProc(h, msg, wp, lp);
}

// (bg, opacidad y tamaño se ignoran: se mantienen por compatibilidad de llamadas)
static void SetListLogo(HWND lv, COLORREF, int, int) {
    LoadWallpaper();
    if (!g_wallSrc) return;
    ListView_SetTextBkColor(lv, CLR_NONE);
    SetWindowSubclass(lv, LogoListProc, 1, 0);
    g_logoBg = true;
}

// Copia al DC el trozo del wallpaper que cae en r (coordenadas de la lista)
static void BlitWall(HWND lv, HDC dc, RECT r) {
    RECT rc;
    GetClientRect(lv, &rc);
    int top = 0;
    HWND hdr = ListView_GetHeader(lv);
    if (hdr && IsWindowVisible(hdr)) {
        RECT hr;
        GetWindowRect(hdr, &hr);
        top = hr.bottom - hr.top;
    }
    int w = rc.right, hgt = rc.bottom - top;
    RECT area = { 0, top, w, top + hgt }, part;
    if (!IntersectRect(&part, &area, &r)) return;
    if (g_wallPaintWnd == lv) {
        RECT p2;
        if (!IntersectRect(&p2, &part, &g_wallPaintRc)) return;
        part = p2;
    }
    HBITMAP bmp = WallFor(dc, w, hgt);
    if (!bmp) return;
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ o = SelectObject(m, bmp);
    BitBlt(dc, part.left, part.top, part.right - part.left, part.bottom - part.top, m, part.left, part.top - top, SRCCOPY);
    SelectObject(m, o);
    DeleteDC(m);
}

// Antes de dibujar cada fila: su trozo de fondo (solo esa fila, para no
// borrar el texto de las demÃ¡s cuando Windows repinta una sola)
static void DrawRowBg(const NMCUSTOMDRAW& cd) {
    if (!g_wallSrc || !g_logoBg) return;
    RECT r;
    if (!ListView_GetItemRect(cd.hdr.hwndFrom, (int)cd.dwItemSpec, &r, LVIR_BOUNDS)) return;
    BlitWall(cd.hdr.hwndFrom, cd.hdc, r);
}

// Al empezar a pintar: solo los huecos sin filas (debajo de la Ãºltima y a la derecha de las columnas)
static void DrawListLogo(const NMCUSTOMDRAW& cd) {
    if (!g_wallSrc || !g_logoBg) return;
    HWND lv = cd.hdr.hwndFrom;
    RECT rc;
    GetClientRect(lv, &rc);
    int n = ListView_GetItemCount(lv);
    if (n <= 0) { BlitWall(lv, cd.hdc, rc); return; }
    int first = ListView_GetTopIndex(lv);
    int last = std::min(n - 1, first + ListView_GetCountPerPage(lv));
    RECT a, b;
    if (!ListView_GetItemRect(lv, first, &a, LVIR_BOUNDS) || !ListView_GetItemRect(lv, last, &b, LVIR_BOUNDS)) {
        BlitWall(lv, cd.hdc, rc);
        return;
    }
    RECT below = { rc.left, b.bottom, rc.right, rc.bottom };
    RECT right = { a.right, a.top, rc.right, b.bottom };
    RECT above = { rc.left, rc.top, rc.right, a.top };
    if (!IsRectEmpty(&below)) BlitWall(lv, cd.hdc, below);
    if (!IsRectEmpty(&right)) BlitWall(lv, cd.hdc, right);
    if (!IsRectEmpty(&above)) BlitWall(lv, cd.hdc, above);
}

// ---------------------------------------------------------------------
//  Modo oscuro: paleta, barra de título, menús, casillas, pestañas y
//  barra de estado pintadas a mano (los controles estándar son claros).
// ---------------------------------------------------------------------
static const COLORREF K_BG      = RGB(15, 17, 22);
static const COLORREF K_PANEL   = RGB(21, 24, 31);
static const COLORREF K_BAR     = RGB(11, 13, 17);
static const COLORREF K_INPUT   = RGB(28, 32, 41);
static const COLORREF K_BORDER  = RGB(48, 54, 66);
static const COLORREF K_TEXT    = RGB(226, 231, 239);
static const COLORREF K_TEXT2   = RGB(170, 180, 195);
static const COLORREF K_DIM     = RGB(125, 135, 150);
static const COLORREF K_ACCENT  = RGB(190, 110, 255);
static const COLORREF K_CYAN    = RGB(90, 215, 255);    // IPs locales
static const COLORREF K_AQUA    = RGB(110, 240, 200);   // IPs remotas
static const COLORREF K_BLUE    = RGB(115, 165, 255);
static const COLORREF K_GREEN   = RGB(80, 230, 140);
static const COLORREF K_YELLOW  = RGB(255, 205, 90);    // puertos
static const COLORREF K_ORANGE  = RGB(255, 150, 70);
static const COLORREF K_RED     = RGB(255, 95, 95);
static const COLORREF K_MAGENTA = RGB(210, 140, 255);   // servicios
static const COLORREF K_ROWNEW  = RGB(16, 58, 34);      // fondo fila nueva
static const COLORREF K_ROWGONE = RGB(66, 20, 26);      // fondo fila cerrada/borrada

static HBRUSH g_kBg = nullptr, g_kInput = nullptr, g_kPanel = nullptr;
static DWORD g_kBuild = 0;

static void DarkInit() {
    g_kBg = CreateSolidBrush(K_BG);
    g_kInput = CreateSolidBrush(K_INPUT);
    g_kPanel = CreateSolidBrush(K_PANEL);
    typedef LONG(WINAPI * PFN_RtlGetVersion)(OSVERSIONINFOW*);
    if (HMODULE nt = GetModuleHandleW(L"ntdll.dll"))
        if (auto fn = (PFN_RtlGetVersion)(void*)GetProcAddress(nt, "RtlGetVersion")) {
            OSVERSIONINFOW v = {};
            v.dwOSVersionInfoSize = sizeof(v);
            if (fn(&v) == 0) g_kBuild = v.dwBuildNumber;
        }
    if (g_kBuild >= 18362) {   // menús contextuales oscuros (Windows 10 1903+)
        if (HMODULE ux = LoadLibraryW(L"uxtheme.dll")) {
            typedef int(WINAPI * PFN_Mode)(int);
            typedef void(WINAPI * PFN_Flush)();
            auto setMode = (PFN_Mode)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135));
            auto flush = (PFN_Flush)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(136));
            if (setMode) setMode(2);
            if (flush) flush();
        }
    }
}

static void DarkTitle(HWND h) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    typedef HRESULT(WINAPI * PFN)(HWND, DWORD, LPCVOID, DWORD);
    auto fn = (PFN)(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
    BOOL on = TRUE;
    if (fn && FAILED(fn(h, 20, &on, sizeof(on)))) fn(h, 19, &on, sizeof(on));
}

// Casilla de verificación oscura
static LRESULT CALLBACK DarkCheckProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, g_kBg);
        bool on = SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
        bool en = IsWindowEnabled(h) != FALSE;
        int bs = S(14);
        RECT b = { 0, (rc.bottom - bs) / 2, bs, (rc.bottom - bs) / 2 + bs };
        HBRUSH fill = CreateSolidBrush(on ? K_ACCENT : K_INPUT);
        HPEN pen = CreatePen(PS_SOLID, 1, on ? K_ACCENT : K_BORDER);
        HGDIOBJ ob = SelectObject(dc, fill), op = SelectObject(dc, pen);
        RoundRect(dc, b.left, b.top, b.right, b.bottom, S(4), S(4));
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(fill);
        DeleteObject(pen);
        if (on) {
            HPEN tick = CreatePen(PS_SOLID, std::max(2, S(2)), RGB(255, 255, 255));
            op = SelectObject(dc, tick);
            MoveToEx(dc, b.left + bs * 3 / 14, b.top + bs * 7 / 14, nullptr);
            LineTo(dc, b.left + bs * 6 / 14, b.top + bs * 10 / 14);
            LineTo(dc, b.left + bs * 11 / 14, b.top + bs * 4 / 14);
            SelectObject(dc, op);
            DeleteObject(tick);
        }
        wchar_t txt[128];
        GetWindowTextW(h, txt, 128);
        HGDIOBJ of = SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, en ? K_TEXT : K_DIM);
        RECT tr = { b.right + S(6), 0, rc.right, rc.bottom };
        DrawTextW(dc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    case BM_SETCHECK: case BM_SETSTATE: case BM_CLICK: case WM_ENABLE: case WM_SETTEXT:
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_KEYDOWN: case WM_KEYUP: case WM_UPDATEUISTATE: case WM_MOUSELEAVE: case WM_CAPTURECHANGED: {
        LRESULT r = DefSubclassProc(h, m, wp, lp);
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, DarkCheckProc, 2);
        break;
    }
    return DefSubclassProc(h, m, wp, lp);
}

// Pestañas oscuras: texto y una raya de color bajo la pestaña activa
static LRESULT CALLBACK DarkTabProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, g_kBg);
        HGDIOBJ of = SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        SetBkMode(dc, TRANSPARENT);
        int sel = TabCtrl_GetCurSel(h), n = TabCtrl_GetItemCount(h), bottom = 0;
        for (int i = 0; i < n; ++i) {
            RECT r;
            TabCtrl_GetItemRect(h, i, &r);
            bottom = std::max(bottom, (int)r.bottom);
            wchar_t buf[128] = {};
            TCITEMW ti = {};
            ti.mask = TCIF_TEXT;
            ti.pszText = buf;
            ti.cchTextMax = 128;
            TabCtrl_GetItem(h, i, &ti);
            SetTextColor(dc, i == sel ? K_TEXT : K_DIM);
            DrawTextW(dc, buf, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (i == sel) {
                RECT u = { r.left + S(8), r.bottom - S(3), r.right - S(8), r.bottom };
                HBRUSH a = CreateSolidBrush(K_ACCENT);
                FillRect(dc, &u, a);
                DeleteObject(a);
            }
        }
        RECT line = { 0, bottom, rc.right, bottom + 1 };
        HBRUSH lb = CreateSolidBrush(K_BORDER);
        FillRect(dc, &line, lb);
        DeleteObject(lb);
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    case TCM_SETCURSEL: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_KEYDOWN: case WM_SIZE: {
        LRESULT r = DefSubclassProc(h, m, wp, lp);
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, DarkTabProc, 3);
        break;
    }
    return DefSubclassProc(h, m, wp, lp);
}

// Barra de estado oscura (la última parte es la firma, en el color de acento)
static LRESULT CALLBACK DarkStatusProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH bg = CreateSolidBrush(K_BAR), br = CreateSolidBrush(K_BORDER);
        FillRect(dc, &rc, bg);
        RECT top = { 0, 0, rc.right, 1 };
        FillRect(dc, &top, br);
        HGDIOBJ of = SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        SetBkMode(dc, TRANSPARENT);
        int edges[16];
        int n = (int)SendMessageW(h, SB_GETPARTS, 16, (LPARAM)edges);
        for (int i = 0; i < n; ++i) {
            int left = i ? edges[i - 1] : 0, right = (edges[i] < 0 || i == n - 1) ? rc.right : edges[i];
            int len = LOWORD(SendMessageW(h, SB_GETTEXTLENGTHW, i, 0));
            std::wstring t(len + 1, L'\0');
            SendMessageW(h, SB_GETTEXTW, i, (LPARAM)&t[0]);
            t.resize(len);
            bool credit = i == n - 1 && t.find(L"@tio.sistemas") != std::wstring::npos;
            SetTextColor(dc, credit ? K_ACCENT : i == 0 ? K_TEXT : K_TEXT2);
            RECT tr = { left + S(8), 1, right - S(8), rc.bottom };
            DrawTextW(dc, t.c_str(), -1, &tr, (credit ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (i < n - 1) {
                RECT sep = { right, S(4), right + 1, rc.bottom - S(4) };
                FillRect(dc, &sep, br);
            }
        }
        SelectObject(dc, of);
        DeleteObject(bg);
        DeleteObject(br);
        EndPaint(h, &ps);
        return 0;
    }
    case SB_SETTEXTW: case SB_SETPARTS: case WM_SIZE: {
        LRESULT r = DefSubclassProc(h, m, wp, lp);
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, DarkStatusProc, 4);
        break;
    }
    return DefSubclassProc(h, m, wp, lp);
}

// Texto claro en los encabezados de columna (el tema oscuro los deja grises)
static LRESULT CALLBACK DarkListHdrProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (m == WM_NOTIFY) {
        auto* nh = (NMHDR*)lp;
        if (nh->code == NM_CUSTOMDRAW && nh->hwndFrom == ListView_GetHeader(h)) {
            auto* cd = (NMCUSTOMDRAW*)lp;
            if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                SetTextColor(cd->hdc, K_TEXT2);
                return CDRF_DODEFAULT;
            }
        }
    } else if (m == WM_NCDESTROY) {
        RemoveWindowSubclass(h, DarkListHdrProc, 5);
    }
    return DefSubclassProc(h, m, wp, lp);
}

static BOOL CALLBACK DarkChildEnum(HWND c, LPARAM) {    wchar_t cls[64] = {};
    GetClassNameW(c, cls, 64);
    bool v1903 = g_kBuild >= 18362, v1809 = g_kBuild >= 17763;
    if (!lstrcmpiW(cls, L"Button")) {
        LONG st = GetWindowLongW(c, GWL_STYLE) & BS_TYPEMASK;
        if (st == BS_AUTOCHECKBOX || st == BS_CHECKBOX || st == BS_AUTORADIOBUTTON || st == BS_RADIOBUTTON)
            SetWindowSubclass(c, DarkCheckProc, 2, 0);
        else if (v1809) SetWindowTheme(c, L"DarkMode_Explorer", nullptr);
    } else if (!lstrcmpiW(cls, L"Edit") || !lstrcmpiW(cls, L"ComboBox")) {
        if (v1903) SetWindowTheme(c, L"DarkMode_CFD", nullptr);
    } else if (!lstrcmpiW(cls, WC_TABCONTROLW)) {
        SetWindowSubclass(c, DarkTabProc, 3, 0);
    } else if (!lstrcmpiW(cls, STATUSCLASSNAMEW)) {
        SetWindowSubclass(c, DarkStatusProc, 4, 0);
    } else if (!lstrcmpiW(cls, WC_LISTVIEWW)) {
        SetWindowTheme(c, L"DarkMode_Explorer", nullptr);
        if (v1809) SetWindowTheme(ListView_GetHeader(c), L"DarkMode_ItemsView", nullptr);
        SetWindowSubclass(c, DarkListHdrProc, 5, 0);
        ListView_SetBkColor(c, K_PANEL);
        if (!g_logoBg) ListView_SetTextBkColor(c, K_PANEL);
        ListView_SetTextColor(c, K_TEXT);
    }
    return TRUE;
}

static void DarkApply(HWND main) {
    DarkTitle(main);
    EnumChildWindows(main, DarkChildEnum, 0);
}

// Colores de etiquetas, campos de texto y listas desplegables
static LRESULT DarkCtlColor(UINT msg, WPARAM wp, LPARAM) {
    HDC dc = (HDC)wp;
    switch (msg) {
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        SetTextColor(dc, K_TEXT);
        SetBkColor(dc, K_INPUT);
        return (LRESULT)g_kInput;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORDLG:
        SetTextColor(dc, K_TEXT2);
        SetBkColor(dc, K_BG);
        return (LRESULT)g_kBg;
    }
    return 0;
}

static HWND MakeList(int id, int tab) {
    HWND h = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, id);
    SetWindowTheme(h, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyle(h, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetListLogo(h, RGB(255, 255, 255), 50, S(420));
    for (int i = 0; i < kNumCols[tab]; ++i) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lc.pszText = (LPWSTR)kCols[tab][i].name;
        lc.cx = S(kCols[tab][i].w);
        lc.fmt = kCols[tab][i].fmt;
        ListView_InsertColumn(h, i, &lc);
    }
    g_lists[tab] = h;
    UpdateSortArrow(tab);
    return h;
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT rs;
    GetWindowRect(g_hStatus, &rs);
    int sh = rs.bottom - rs.top;

    int x = S(8), y = S(8), h = S(25);
    auto place = [&](HWND w, int width, int hh, int dy) {
        MoveWindow(w, x, y + dy, width, hh, TRUE);
        x += width + S(6);
    };
    place(g_hLblFilter, S(44), h, S(4));
    place(g_hFilter, S(280), h, 0);
    place(g_hOps, S(150), S(200), 0);
    place(g_hHideDirs, S(120), h, 0);
    place(g_hHideNoise, S(165), h, 0);
    place(g_hAutoScroll, S(115), h, 0);
    place(g_hPause, S(90), h, 0);
    place(g_hClear, S(80), h, 0);
    place(g_hExport, S(110), h, 0);

    int top = y + h + S(8);
    int tabH = S(28), infoH = S(24);
    MoveWindow(g_hTab, S(4), top, rc.right - S(8), tabH, TRUE);
    MoveWindow(g_hInfo, S(10), top + tabH + S(2), rc.right - S(20), infoH, TRUE);
    int listTop = top + tabH + infoH + S(4);
    int graphH = S(120);
    int bottom = rc.bottom - sh;
    int listH = std::max(0, bottom - graphH - listTop);
    for (int t = 0; t < NTABS; ++t) MoveWindow(g_lists[t], 0, listTop, rc.right, listH, TRUE);
    MoveWindow(g_hGraph, 0, bottom - graphH, rc.right, graphH, TRUE);

    int p3 = S(170) + S(110) + S(140) + S(220);
    int parts[6] = { S(170), S(170) + S(110), S(170) + S(110) + S(140), p3, std::max(p3 + S(60), (int)rc.right - S(250)), -1 };
    SendMessageW(g_hStatus, SB_SETPARTS, 6, (LPARAM)parts);
    SendMessageW(g_hStatus, SB_SETTEXTW, 5, (LPARAM)kCredit);
}

static void CreateControls() {
    g_hLblFilter = MakeChild(L"STATIC", L"Buscar:", SS_LEFT, IDC_LBLFILTER);
    g_hFilter = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_FILTER, WS_EX_CLIENTEDGE);
    SendMessageW(g_hFilter, EM_SETCUEBANNER, TRUE, (LPARAM)L"programa, carpeta, .ext...  (-texto excluye)");

    g_hOps = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_OPS);
    for (const wchar_t* s : { L"Todas las operaciones", L"Solo abrir", L"Crear / escribir", L"Eliminar", L"Renombrar" })
        SendMessageW(g_hOps, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hOps, CB_SETCURSEL, 0, 0);

    g_hHideDirs = MakeChild(L"BUTTON", L"Ocultar carpetas", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_HIDEDIRS);
    g_hHideNoise = MakeChild(L"BUTTON", L"Ocultar ruido del sistema", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_HIDENOISE);
    g_hAutoScroll = MakeChild(L"BUTTON", L"Auto-desplazar", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_AUTOSCROLL);
    SendMessageW(g_hHideDirs, BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(g_hHideNoise, BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(g_hAutoScroll, BM_SETCHECK, BST_CHECKED, 0);

    g_hPause = MakeChild(L"BUTTON", L"Pausar", BS_PUSHBUTTON | WS_TABSTOP, IDC_PAUSE);
    g_hClear = MakeChild(L"BUTTON", L"Limpiar", BS_PUSHBUTTON | WS_TABSTOP, IDC_CLEAR);
    g_hExport = MakeChild(L"BUTTON", L"Exportar CSV...", BS_PUSHBUTTON | WS_TABSTOP, IDC_EXPORT);

    g_hTab = MakeChild(WC_TABCONTROLW, L"", TCS_FOCUSNEVER | WS_CLIPSIBLINGS, IDC_TAB);
    const wchar_t* names[NTABS] = { L"  En vivo  (Ctrl+1)  ", L"  Por archivo  (Ctrl+2)  ", L"  Por programa  (Ctrl+3)  " };
    for (int t = 0; t < NTABS; ++t) {
        TCITEMW ti = {};
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)names[t];
        TabCtrl_InsertItem(g_hTab, t, &ti);
    }
    g_hInfo = MakeChild(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, IDC_INFO);

    MakeList(IDC_LIVE, TAB_LIVE);
    MakeList(IDC_FILES, TAB_FILES);
    MakeList(IDC_PROCS, TAB_PROCS);

    g_hGraph = CreateWindowExW(0, L"EscanearArchivosGraph", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd,
                               (HMENU)(INT_PTR)IDC_GRAPH, g_hInst, nullptr);
    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0,
                                g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}

static int TabFromId(UINT_PTR id) {
    return id == IDC_LIVE ? TAB_LIVE : id == IDC_FILES ? TAB_FILES : id == IDC_PROCS ? TAB_PROCS : -1;
}

static COLORREF OpColor(int op) {
    switch (op) {
    case OP_DELETE: return K_RED;
    case OP_RENAME: return K_MAGENTA;
    case OP_CREATE: case OP_SUPERSEDE: case OP_OVERWRITE: case OP_OVERWRITEIF: return K_GREEN;
    case OP_OPENIF: return K_BLUE;
    }
    return K_TEXT;
}

static LRESULT OnNotify(NMHDR* nh) {
    if (nh->idFrom == IDC_TAB) {
        if (nh->code == TCN_SELCHANGE) OnTabChanged();
        return 0;
    }
    int tab = TabFromId(nh->idFrom);
    if (tab < 0) return 0;

    switch (nh->code) {
    case LVN_GETDISPINFOW: {
        auto* di = (NMLVDISPINFOW*)nh;
        int i = di->item.iItem;
        if ((di->item.mask & LVIF_TEXT) && i >= 0 && i < RowCount(tab) &&
            di->item.iSubItem >= 0 && di->item.iSubItem < kNumCols[tab])
            lstrcpynW(di->item.pszText, CellText(tab, i, di->item.iSubItem).c_str(), di->item.cchTextMax);
        return 0;
    }
    case NM_CUSTOMDRAW: {
        auto* cd = (NMLVCUSTOMDRAW*)nh;
        if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) { DrawListLogo(cd->nmcd); return CDRF_NOTIFYITEMDRAW; }
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) DrawRowBg(cd->nmcd);
        int i = (int)cd->nmcd.dwItemSpec;
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT || cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
            if (i < 0 || i >= RowCount(tab)) return CDRF_DODEFAULT;
            COLORREF bk = g_logoBg ? CLR_NONE : K_PANEL;
            if (tab == TAB_LIVE && EvAt(g_liveView[i]).op == OP_DELETE) bk = K_ROWGONE;
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                cd->clrTextBk = bk;
                return CDRF_NOTIFYSUBITEMDRAW | (tab == TAB_PROCS ? CDRF_NOTIFYPOSTPAINT : 0);
            }
            // Un color por columna: archivo en cian, operación según su tipo, proceso en blanco...
            COLORREF fg = K_TEXT;
            int col = cd->iSubItem;
            if (tab == TAB_LIVE) {
                const FEv& e = EvAt(g_liveView[i]);
                if (e.noise) fg = K_DIM;
                else switch (col) {
                case L_TIME:   fg = K_DIM; break;
                case L_PROC:   fg = K_TEXT; break;
                case L_PID:    fg = K_DIM; break;
                case L_OP:     fg = OpColor(e.op); break;
                case L_NAME:   fg = e.dir ? K_BLUE : K_CYAN; break;
                case L_FOLDER: fg = K_TEXT2; break;
                default:       fg = K_YELLOW; break;
                }
            } else if (tab == TAB_FILES) {
                const auto* r = g_fileRows[i];
                switch (col) {
                case F_NAME:   fg = r->dir ? K_BLUE : K_CYAN; break;
                case F_FOLDER: fg = K_TEXT2; break;
                case F_COUNT:  fg = K_YELLOW; break;
                case F_LAST:   fg = K_DIM; break;
                case F_LASTOP: fg = OpColor(r->lastOp); break;
                default:       fg = K_TEXT; break;
                }
            } else {
                bool act = g_procRows[i]->rate > 0;
                switch (col) {
                case P_PROC:     fg = act ? K_TEXT : K_TEXT2; break;
                case P_RATE:     fg = act ? K_GREEN : K_DIM; break;
                case P_TOTAL:    fg = K_YELLOW; break;
                case P_FILES:    fg = K_CYAN; break;
                case P_LASTFILE: fg = K_TEXT2; break;
                default:         fg = K_DIM; break;
                }
            }
            cd->clrText = fg;
            cd->clrTextBk = bk;
            return CDRF_NEWFONT;
        }
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPOSTPAINT && tab == TAB_PROCS && i >= 0 && i < RowCount(tab)) {
            int v = g_procRows[i]->rate;
            if (v > 0 && g_procMaxRate > 0) {
                RECT r;
                ListView_GetSubItemRect(g_lists[TAB_PROCS], i, P_RATE, LVIR_BOUNDS, &r);
                int full = (r.right - r.left) - S(10);
                int w = std::max(S(2), full * v / g_procMaxRate);
                RECT b = { r.right - S(5) - w, r.bottom - S(4), r.right - S(5), r.bottom - S(1) };
                HBRUSH br = CreateSolidBrush(RGB(90, 170, 255));
                FillRect(cd->nmcd.hdc, &b, br);
                DeleteObject(br);
            }
        }
        return CDRF_DODEFAULT;
    }
    case LVN_COLUMNCLICK: {
        int c = ((NMLISTVIEW*)nh)->iSubItem;
        if (tab == TAB_FILES) {
            if (c == g_fSortCol) g_fSortAsc = !g_fSortAsc;
            else { g_fSortCol = c; g_fSortAsc = (c == F_NAME || c == F_FOLDER || c == F_PROCS || c == F_LASTOP); }
            RebuildFiles();
        } else if (tab == TAB_PROCS) {
            if (c == g_pSortCol) g_pSortAsc = !g_pSortAsc;
            else { g_pSortCol = c; g_pSortAsc = (c == P_PROC || c == P_LASTFILE || c == P_PIDS); }
            RebuildProcs();
        }
        UpdateSortArrow(tab);
        return 0;
    }
    case NM_RCLICK:
        ShowContextMenu();
        return 0;
    case NM_DBLCLK:
        PostMessageW(g_hWnd, WM_COMMAND, tab == TAB_PROCS ? IDM_SHOWLIVE : IDM_OPENLOC, 0);
        return 0;
    }
    return 0;
}

static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_FILTER:
        if (code == EN_CHANGE) { ApplyFilterText(); RebuildAll(); UpdateStatus(); }
        break;
    case IDC_OPS:
        if (code == CBN_SELCHANGE) { RebuildAll(); UpdateStatus(); }
        break;
    case IDC_HIDEDIRS:
    case IDC_HIDENOISE:
        if (code == BN_CLICKED) { RebuildAll(); UpdateStatus(); }
        break;
    case IDC_AUTOSCROLL:
        if (code == BN_CLICKED) UpdateLiveCount(true);
        break;
    case IDC_PAUSE:
    case IDM_PAUSE:
        SetPaused(!g_paused);
        break;
    case IDC_CLEAR:
    case IDM_CLEAR:
        ClearAll();
        break;
    case IDC_EXPORT:
    case IDM_EXPORT:
        ExportCsv();
        break;
    case IDM_FOCUSFILTER:
        SetFocus(g_hFilter);
        SendMessageW(g_hFilter, EM_SETSEL, 0, -1);
        break;
    case IDM_CLEARFILTER:
        if (GetWindowTextLengthW(g_hFilter) > 0) SetWindowTextW(g_hFilter, L"");
        else SelectRow(g_lists[g_tab], -1);   // segundo Esc: quitar selección (reactiva el auto-desplazamiento)
        break;
    case IDM_TAB1: SelectTab(TAB_LIVE); break;
    case IDM_TAB2: SelectTab(TAB_FILES); break;
    case IDM_TAB3: SelectTab(TAB_PROCS); break;
    case IDM_COPYROW: {
        if (GetFocus() == g_hFilter) { SendMessageW(g_hFilter, WM_COPY, 0, 0); break; }
        std::wstring s = SelectedRowText();
        if (!s.empty()) CopyToClipboard(s);
        break;
    }
    case IDM_COPYPATH: {
        std::wstring p = SelectedPath();
        if (!p.empty()) CopyToClipboard(p);
        break;
    }
    case IDM_OPENLOC: OpenLocation(); break;
    case IDM_FILTERFOLDER: {
        std::wstring f = SelectedFolder();
        if (!f.empty()) SetWindowTextW(g_hFilter, QuoteTerm(f).c_str());
        break;
    }
    case IDM_FILTERPROC:
    case IDM_SHOWLIVE: {
        std::wstring name;
        std::vector<DWORD> pids;
        if (!SelectedProc(name, pids)) break;
        if (id == IDM_SHOWLIVE) SelectTab(TAB_LIVE);
        SetWindowTextW(g_hFilter, QuoteTerm(name).c_str());
        break;
    }
    case IDM_EXCLUDEPROC: {
        std::wstring name;
        std::vector<DWORD> pids;
        if (!SelectedProc(name, pids)) break;
        int len = GetWindowTextLengthW(g_hFilter);
        std::wstring t(len + 1, L'\0');
        GetWindowTextW(g_hFilter, &t[0], len + 1);
        t.resize(len);
        if (!t.empty() && t.back() != L' ') t += L' ';
        t += name.find(L' ') != std::wstring::npos ? L"-\"" + name + L"\"" : L"-" + name;
        SetWindowTextW(g_hFilter, t.c_str());
        break;
    }
    case IDM_KILL: KillSelected(); break;
    }
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        Layout();
        g_etwOk = StartEtw();
        OnTabChanged();
        SetTimer(h, TIMER_DRAIN, 250, nullptr);
        SetTimer(h, TIMER_SEC, 1000, nullptr);
        SetFocus(g_lists[TAB_LIVE]);
        return 0;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(900);
        mm->ptMinTrackSize.y = S(480);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_DRAIN) Drain();
        else if (wp == TIMER_SEC) OnSecond();
        return 0;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_hInfo) {
            HDC dc = (HDC)wp;
            SetTextColor(dc, g_etwOk ? K_DIM : K_RED);
            SetBkMode(dc, TRANSPARENT);
            return (LRESULT)g_kBg;
        }
        return DarkCtlColor(msg, wp, lp);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY:
        return OnNotify((NMHDR*)lp);
    case WM_COMMAND:
        OnCommand(LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_DRAIN);
        KillTimer(h, TIMER_SEC);
        StopEtw();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static BOOL WINAPI ConsoleCtrl(DWORD) { StopEtw(); return FALSE; }

// Icono de la app: la imagen incrustada en el .exe (app.ico); si falta, el dibujado
static HICON LoadAppIcon(int size) {
    HICON h = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
    return h ? h : CreateAppIcon(size);
}
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmd, int nCmdShow) {
    g_hInst = hInst;
    g_selfPid = GetCurrentProcessId();
    if (cmd && (wcsstr(cmd, L"/legacy") || wcsstr(cmd, L"-legacy"))) g_forceLegacy = true;
    InitializeCriticalSection(&g_qLock);
    SetConsoleCtrlHandler(ConsoleCtrl, TRUE);

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES };
    InitCommonControlsEx(&icc);

    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);

    if (!IsElevated()) {
        // El manifiesto ya pide admin; esto cubre el caso de que se lance sin elevar.
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if ((INT_PTR)ShellExecuteW(nullptr, L"runas", exe, cmd, nullptr, SW_SHOWNORMAL) > 32) return 0;
    }

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_hFont = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW bold = ncm.lfMessageFont;
    bold.lfWeight = FW_BOLD;
    g_hFontBold = CreateFontIndirectW(&bold);

    BuildDeviceMap();
    RefreshProcNames();

    DarkInit();
    HICON iconBig = LoadAppIcon(GetSystemMetrics(SM_CXICON));
    HICON iconSmall = LoadAppIcon(GetSystemMetrics(SM_CXSMICON));

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(15, 17, 22));
    wc.lpszClassName = L"EscanearArchivosMain";
    wc.hIcon = iconBig;
    wc.hIconSm = iconSmall;
    RegisterClassExW(&wc);

    WNDCLASSEXW gc = {};
    gc.cbSize = sizeof(gc);
    gc.lpfnWndProc = GraphProc;
    gc.hInstance = hInst;
    gc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    gc.lpszClassName = L"EscanearArchivosGraph";
    RegisterClassExW(&gc);

    int w = S(1280), ht = S(780);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    w = std::min(w, (int)(wa.right - wa.left));
    ht = std::min(ht, (int)(wa.bottom - wa.top));
    int x = wa.left + ((wa.right - wa.left) - w) / 2;
    int y = wa.top + ((wa.bottom - wa.top) - ht) / 2;

    std::wstring title = std::wstring(L"EscanearArchivos \u2014 Archivos abiertos en tiempo real   \u00B7   ") + kCredit;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(),
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    ACCEL acc[] = {
        { FVIRTKEY | FCONTROL, 'F', IDM_FOCUSFILTER },
        { FVIRTKEY | FCONTROL, 'C', IDM_COPYROW },
        { FVIRTKEY | FCONTROL, 'E', IDM_EXPORT },
        { FVIRTKEY | FCONTROL, 'P', IDM_PAUSE },
        { FVIRTKEY | FCONTROL, 'L', IDM_CLEAR },
        { FVIRTKEY,            VK_ESCAPE, IDM_CLEARFILTER },
        { FVIRTKEY | FCONTROL, '1', IDM_TAB1 },
        { FVIRTKEY | FCONTROL, '2', IDM_TAB2 },
        { FVIRTKEY | FCONTROL, '3', IDM_TAB3 },
    };
    g_hAccel = CreateAcceleratorTableW(acc, (int)(sizeof(acc) / sizeof(acc[0])));

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!TranslateAcceleratorW(hwnd, g_hAccel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    StopEtw();
    DestroyAcceleratorTable(g_hAccel);
    DeleteObject(g_hFont);
    DeleteObject(g_hFontBold);
    DestroyIcon(iconBig);
    DestroyIcon(iconSmall);
    DeleteCriticalSection(&g_qLock);
    return (int)msg.wParam;
}
