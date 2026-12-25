// =====================================================================
//  VerConexiones - Monitor gráfico de conexiones de red para Windows
//  Un "netstat / ss" con interfaz gráfica, en C++ puro + Win32 API.
//
//  - Sin dependencias externas (solo DLLs del sistema).
//  - Compatible con Windows Vista, 7, 8, 8.1, 10 y 11 (x86 y x64).
//  - Compila con MSVC (Visual Studio) o MinGW-w64 (g++).
// =====================================================================

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600   // Vista o superior (tablas IPv6 con PID, GetIfTable2)
#endif
#ifndef WINVER
#define WINVER _WIN32_WINNT
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <tcpestats.h>
#include <uxtheme.h>

#include <string>
#include <vector>
#include <ole2.h>
#include <olectl.h>

// Firma de autor (título, barra de estado y propiedades del .exe)
static const wchar_t* kCredit = L"Created by @tio.sistemas (TikTok)";
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>

#ifdef _MSC_VER
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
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
#endif

// ---------------------------------------------------------------------
//  Identificadores
// ---------------------------------------------------------------------
enum {
    IDC_LIST = 100, IDC_FILTER, IDC_LBLFILTER, IDC_PROTO, IDC_STATE, IDC_IPV4, IDC_IPV6,
    IDC_INTERVAL, IDC_PAUSE, IDC_EXPORT, IDC_ADMIN, IDC_STATUS, IDC_GRAPH,
    IDC_TAB, IDC_INFO, IDC_PORTS, IDC_APPS,

    IDM_COPYROW = 200, IDM_COPYLOCAL, IDM_COPYREMOTE, IDM_OPENLOC, IDM_FILTERPROC,
    IDM_FILTERREMOTE, IDM_CLOSECONN, IDM_KILL, IDM_PROPS, IDM_REFRESH, IDM_FOCUSFILTER,
    IDM_CLEARFILTER, IDM_EXPORT, IDM_PAUSE, IDM_SHOWCONNS, IDM_TAB1, IDM_TAB2, IDM_TAB3
};

// Pestañas
enum { TAB_CONNS = 0, TAB_PORTS, TAB_APPS, NTABS };

// Columnas de "Puertos abiertos"
enum { P_PORT = 0, P_PROTO, P_ADDRS, P_EXPO, P_SERVICE, P_ACTIVE, P_PROC, P_PID, NPCOLS };

// Columnas de "Consumo por app"
enum { A_PROC = 0, A_DOWN, A_UP, A_TOTDOWN, A_TOTUP, A_CONNS, A_PORTS, A_PIDS, A_PATH, NACOLS };

enum { TIMER_REFRESH = 1, TIMER_TRAFFIC = 2 };

enum { PROTO_TCP = 0, PROTO_UDP = 1 };

enum {
    COL_PROTO = 0, COL_LADDR, COL_LPORT, COL_RADDR, COL_RPORT, COL_STATE, COL_SERVICE,
    COL_PID, COL_PROC, NCOLS
};

static const DWORD NEW_HIGHLIGHT_MS = 4000;   // tiempo que una conexión nueva sale en verde
static const DWORD GONE_KEEP_MS     = 3000;   // tiempo que una conexión cerrada sale en rojo
static const DWORD RECENT_MS        = 60000;  // ventana del filtro "Cambios (último minuto)"
static const int   GRAPH_N          = 120;    // muestras en la gráfica (120 s)
static const int   kIntervals[]     = { 500, 1000, 2000, 5000 };

// ---------------------------------------------------------------------
//  Modelo de datos
// ---------------------------------------------------------------------
struct Conn {
    int   proto  = PROTO_TCP;
    int   family = 4;
    DWORD state = 0, pid = 0, lport = 0, rport = 0;
    DWORD rawLA = 0, rawRA = 0, rawLP = 0, rawRP = 0;   // valores crudos (puertos: IPv4 e IPv6)
    UCHAR la6[16] = {}, ra6[16] = {};                   // direcciones crudas IPv6
    DWORD lscope = 0, rscope = 0;
    std::string  lsort, rsort;                          // claves binarias para ordenar direcciones
    std::wstring col[NCOLS];                            // texto ya formateado de cada columna
    std::wstring key;                                   // identidad única de la conexión
    std::wstring hay;                                   // texto en minúsculas para el buscador
    DWORD seenTick = 0;
    DWORD goneAt   = 0;                                 // != 0 -> conexión que desapareció
    bool  fresh    = false;                             // apareció después de abrir el monitor
};

// Un puerto en escucha (agrupa IPv4/IPv6 y sockets repetidos del mismo proceso)
struct PortRow {
    int   proto = PROTO_TCP;
    DWORD port = 0, pid = 0;
    int   expo = 0;                       // 0 = solo este equipo, 1 = una interfaz, 2 = toda la red
    int   active = 0;                     // conexiones TCP entrantes establecidas en ese puerto
    std::vector<std::wstring> addrs;
    std::wstring addrText, proc, svc, key;
};

// Acumulados de tráfico por aplicación (persisten toda la sesión)
struct AppStat {
    double rIn = 0, rOut = 0;             // bytes/s en la última muestra
    double tIn = 0, tOut = 0;             // total de la sesión
};

// Fila de "Consumo por app" (agrupada por nombre de ejecutable)
struct AppRow {
    std::wstring name, key, path, pidText;
    std::vector<DWORD> pids;
    double rIn = 0, rOut = 0, tIn = 0, tOut = 0;
    int conns = 0, ports = 0;
};

// ---------------------------------------------------------------------
//  Estado global
// ---------------------------------------------------------------------
static HINSTANCE g_hInst;
static HWND  g_hWnd, g_hList, g_hFilter, g_hLblFilter, g_hProto, g_hState, g_hV4, g_hV6,
             g_hInterval, g_hPause, g_hExport, g_hAdmin, g_hStatus, g_hGraph;
static HFONT g_hFont, g_hFontBold;
static HACCEL g_hAccel;
static double g_scale = 1.0;

static std::vector<Conn>          g_all;
static std::vector<int>           g_view;
static std::vector<std::wstring>  g_terms;
static int   g_sortCol = COL_PROC;
static bool  g_sortAsc = true;
static bool  g_paused = false, g_elevated = false, g_firstRefresh = true;
static int   g_intervalMs = 1000;
static SYSTEMTIME g_lastUpdate;

// Tráfico
static std::vector<double> g_down(GRAPH_N, 0.0), g_up(GRAPH_N, 0.0);
static std::unordered_map<ULONG64, std::pair<ULONG64, ULONG64>> g_ifPrev;
static DWORD  g_lastTrafficTick = 0;
static bool   g_trafficInit = false;
static double g_totDown = 0, g_totUp = 0;

// Pestañas, puertos y consumo por app
static HWND  g_hTab, g_hInfo, g_hPorts, g_hApps;
static HWND  g_lists[NTABS];
static int   g_tab = TAB_CONNS;
static int   g_pSortCol = P_PORT, g_aSortCol = A_DOWN;
static bool  g_pSortAsc = true, g_aSortAsc = false;
static std::vector<PortRow> g_portRows;
static std::vector<AppRow>  g_appRows;
static double g_appMaxRate = 0;
static std::unordered_map<std::wstring, AppStat> g_appStats;                       // por nombre (minúsculas)
static std::unordered_map<std::wstring, std::pair<ULONG64, ULONG64>> g_connBytes;  // por conexión
static std::unordered_map<DWORD, std::wstring> g_pathCache;
static DWORD g_lastAppTick = 0;
static bool  g_estatsDenied = false;

static int S(int v) { return (int)(v * g_scale + 0.5); }

static void RebuildPorts();
static void RebuildApps();

// ---------------------------------------------------------------------
//  Utilidades de texto
// ---------------------------------------------------------------------
static std::wstring Fmt(const wchar_t* f, ...) {
    wchar_t b[1024];
    va_list ap;
    va_start(ap, f);
    _vsnwprintf(b, 1023, f, ap);
    va_end(ap);
    b[1023] = 0;
    return b;
}

static std::wstring Lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

static std::wstring FormatBytes(double b) {
    const wchar_t* u[] = { L"B", L"KB", L"MB", L"GB", L"TB" };
    int i = 0;
    while (b >= 1024.0 && i < 4) { b /= 1024.0; ++i; }
    bool whole = std::fabs(b - std::floor(b + 0.5)) < 0.05;
    return (i == 0 || whole) ? Fmt(L"%.0f %s", b, u[i]) : Fmt(L"%.1f %s", b, u[i]);
}

static DWORD PortFromRaw(DWORD p) { return ((p & 0xFF) << 8) | ((p >> 8) & 0xFF); }

static std::wstring FormatIPv4(DWORD addr) {
    const BYTE* b = (const BYTE*)&addr;
    return Fmt(L"%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static std::wstring FormatIPv6(const UCHAR* a) {
    unsigned short w[8];
    for (int i = 0; i < 8; ++i) w[i] = (unsigned short)((a[2 * i] << 8) | a[2 * i + 1]);

    if (!w[0] && !w[1] && !w[2] && !w[3] && !w[4] && w[5] == 0xFFFF)   // ::ffff:a.b.c.d
        return Fmt(L"::ffff:%u.%u.%u.%u", a[12], a[13], a[14], a[15]);

    int bestStart = -1, bestLen = 0;
    for (int i = 0; i < 8;) {
        if (w[i] == 0) {
            int j = i;
            while (j < 8 && w[j] == 0) ++j;
            if (j - i > bestLen) { bestLen = j - i; bestStart = i; }
            i = j;
        } else ++i;
    }
    if (bestLen < 2) bestStart = -1;

    std::wstring s;
    for (int i = 0; i < 8; ++i) {
        if (i == bestStart) { s += L"::"; i += bestLen - 1; continue; }
        if (!s.empty() && s.back() != L':') s += L':';
        s += Fmt(L"%x", w[i]);
    }
    return s;
}

static const wchar_t* StateName(DWORD s) {
    switch (s) {
    case 1:  return L"CLOSED";
    case 2:  return L"LISTEN";
    case 3:  return L"SYN_SENT";
    case 4:  return L"SYN_RCVD";
    case 5:  return L"ESTABLISHED";
    case 6:  return L"FIN_WAIT1";
    case 7:  return L"FIN_WAIT2";
    case 8:  return L"CLOSE_WAIT";
    case 9:  return L"CLOSING";
    case 10: return L"LAST_ACK";
    case 11: return L"TIME_WAIT";
    case 12: return L"DELETE_TCB";
    default: return L"";
    }
}

static const wchar_t* ServiceName(DWORD port) {
    switch (port) {
    case 20: case 21: return L"FTP";
    case 22:    return L"SSH";
    case 23:    return L"Telnet";
    case 25:    return L"SMTP";
    case 53:    return L"DNS";
    case 67: case 68: return L"DHCP";
    case 80:    return L"HTTP";
    case 110:   return L"POP3";
    case 123:   return L"NTP";
    case 135:   return L"RPC";
    case 137: case 138: case 139: return L"NetBIOS";
    case 143:   return L"IMAP";
    case 161: case 162: return L"SNMP";
    case 389:   return L"LDAP";
    case 443:   return L"HTTPS";
    case 445:   return L"SMB";
    case 465: case 587: return L"SMTP-TLS";
    case 500: case 4500: return L"IPsec";
    case 636:   return L"LDAPS";
    case 853:   return L"DNS-TLS";
    case 993:   return L"IMAPS";
    case 995:   return L"POP3S";
    case 1433:  return L"SQL Server";
    case 1900:  return L"SSDP/UPnP";
    case 1883:  return L"MQTT";
    case 3306:  return L"MySQL";
    case 3389:  return L"RDP";
    case 5040:  return L"CDP";
    case 5353:  return L"mDNS";
    case 5355:  return L"LLMNR";
    case 5357: case 5358: return L"WSD";
    case 5432:  return L"PostgreSQL";
    case 5900:  return L"VNC";
    case 6379:  return L"Redis";
    case 7680:  return L"Delivery Opt.";
    case 8080: case 8000: case 8008: return L"HTTP-alt";
    case 8443:  return L"HTTPS-alt";
    case 27017: return L"MongoDB";
    default:    return nullptr;
    }
}

// ---------------------------------------------------------------------
//  Sistema: procesos, privilegios
// ---------------------------------------------------------------------
static bool IsElevated() {
    HANDLE t = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return false;
    TOKEN_ELEVATION e = {};
    DWORD sz = 0;
    BOOL ok = GetTokenInformation(t, TokenElevation, &e, sizeof(e), &sz);
    CloseHandle(t);
    return ok && e.TokenIsElevated;
}

static std::unordered_map<DWORD, std::wstring> SnapshotProcesses() {
    std::unordered_map<DWORD, std::wstring> m;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return m;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do { m[pe.th32ProcessID] = pe.szExeFile; } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    m[0] = L"System Idle Process";
    return m;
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

// ---------------------------------------------------------------------
//  Lectura de las tablas de conexiones (IP Helper API)
// ---------------------------------------------------------------------
template <typename Fn>
static bool FetchTable(std::vector<BYTE>& buf, Fn fn) {
    DWORD size = 0, ret = 0;
    for (int tries = 0; tries < 6; ++tries) {
        ret = fn(buf.empty() ? nullptr : buf.data(), &size);
        if (ret == ERROR_INSUFFICIENT_BUFFER) {
            buf.resize(size + 8192);
            size = (DWORD)buf.size();
            continue;
        }
        break;
    }
    return ret == NO_ERROR && !buf.empty();
}

static std::string SortKey(int family, const void* bytes) {
    std::string s(17, '\0');
    s[0] = (char)family;
    memcpy(&s[1], bytes, family == 4 ? 4 : 16);
    return s;
}

static void QueryConnections(std::vector<Conn>& out) {
    std::vector<BYTE> buf;

    // TCP IPv4
    if (FetchTable(buf, [](void* p, DWORD* sz) {
            return GetExtendedTcpTable(p, sz, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0); })) {
        auto* t = (MIB_TCPTABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            const auto& r = t->table[i];
            Conn c;
            c.proto = PROTO_TCP; c.family = 4;
            c.state = r.dwState; c.pid = r.dwOwningPid;
            c.rawLA = r.dwLocalAddr; c.rawRA = r.dwRemoteAddr;
            c.rawLP = r.dwLocalPort; c.rawRP = r.dwRemotePort;
            c.lport = PortFromRaw(r.dwLocalPort); c.rport = PortFromRaw(r.dwRemotePort);
            c.col[COL_LADDR] = FormatIPv4(r.dwLocalAddr);
            c.col[COL_RADDR] = FormatIPv4(r.dwRemoteAddr);
            c.lsort = SortKey(4, &r.dwLocalAddr);
            c.rsort = SortKey(4, &r.dwRemoteAddr);
            out.push_back(std::move(c));
        }
    }

    // TCP IPv6
    buf.clear();
    if (FetchTable(buf, [](void* p, DWORD* sz) {
            return GetExtendedTcpTable(p, sz, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0); })) {
        auto* t = (MIB_TCP6TABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            const auto& r = t->table[i];
            Conn c;
            c.proto = PROTO_TCP; c.family = 6;
            c.state = r.dwState; c.pid = r.dwOwningPid;
            c.lport = PortFromRaw(r.dwLocalPort); c.rport = PortFromRaw(r.dwRemotePort);
            c.rawLP = r.dwLocalPort; c.rawRP = r.dwRemotePort;
            memcpy(c.la6, r.ucLocalAddr, 16);
            memcpy(c.ra6, r.ucRemoteAddr, 16);
            c.lscope = r.dwLocalScopeId; c.rscope = r.dwRemoteScopeId;
            c.col[COL_LADDR] = FormatIPv6(r.ucLocalAddr);
            c.col[COL_RADDR] = FormatIPv6(r.ucRemoteAddr);
            c.lsort = SortKey(6, r.ucLocalAddr);
            c.rsort = SortKey(6, r.ucRemoteAddr);
            out.push_back(std::move(c));
        }
    }

    // UDP IPv4
    buf.clear();
    if (FetchTable(buf, [](void* p, DWORD* sz) {
            return GetExtendedUdpTable(p, sz, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0); })) {
        auto* t = (MIB_UDPTABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            const auto& r = t->table[i];
            Conn c;
            c.proto = PROTO_UDP; c.family = 4;
            c.pid = r.dwOwningPid;
            c.lport = PortFromRaw(r.dwLocalPort);
            c.col[COL_LADDR] = FormatIPv4(r.dwLocalAddr);
            DWORD zero = 0;
            c.lsort = SortKey(4, &r.dwLocalAddr);
            c.rsort = SortKey(4, &zero);
            out.push_back(std::move(c));
        }
    }

    // UDP IPv6
    buf.clear();
    if (FetchTable(buf, [](void* p, DWORD* sz) {
            return GetExtendedUdpTable(p, sz, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0); })) {
        auto* t = (MIB_UDP6TABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            const auto& r = t->table[i];
            Conn c;
            c.proto = PROTO_UDP; c.family = 6;
            c.pid = r.dwOwningPid;
            c.lport = PortFromRaw(r.dwLocalPort);
            c.col[COL_LADDR] = FormatIPv6(r.ucLocalAddr);
            UCHAR zero[16] = {};
            c.lsort = SortKey(6, r.ucLocalAddr);
            c.rsort = SortKey(6, zero);
            out.push_back(std::move(c));
        }
    }
}

// Completa columnas de texto, clave y texto de búsqueda.
static void FinalizeConn(Conn& c, const std::unordered_map<DWORD, std::wstring>& names) {
    bool listening = (c.proto == PROTO_UDP) || c.state == 2;

    c.col[COL_PROTO] = c.proto == PROTO_TCP ? (c.family == 4 ? L"TCP" : L"TCP6")
                                            : (c.family == 4 ? L"UDP" : L"UDP6");
    c.col[COL_LPORT] = Fmt(L"%u", c.lport);
    if (listening) {
        c.col[COL_RADDR] = L"*";
        c.col[COL_RPORT] = L"*";
    } else {
        c.col[COL_RPORT] = Fmt(L"%u", c.rport);
    }
    c.col[COL_STATE] = c.proto == PROTO_TCP ? StateName(c.state) : L"";

    const wchar_t* svc = nullptr;
    if (listening) svc = ServiceName(c.lport);
    else {
        svc = ServiceName(c.rport);
        if (!svc) svc = ServiceName(c.lport);
    }
    c.col[COL_SERVICE] = svc ? svc : L"";

    c.col[COL_PID] = Fmt(L"%u", c.pid);
    auto it = names.find(c.pid);
    c.col[COL_PROC] = it != names.end() ? it->second : (c.pid == 4 ? L"System" : L"?");

    c.key = c.col[COL_PROTO] + L"|" + c.col[COL_LADDR] + L"|" + c.col[COL_LPORT] + L"|" +
            c.col[COL_RADDR] + L"|" + c.col[COL_RPORT] + L"|" + c.col[COL_PID];

    std::wstring h;
    for (int i = 0; i < NCOLS; ++i) { h += c.col[i]; h += L'|'; }
    c.hay = Lower(h);
}

// ---------------------------------------------------------------------
//  Vista: filtro + orden
// ---------------------------------------------------------------------
static int ComboSel(HWND h) { return (int)SendMessageW(h, CB_GETCURSEL, 0, 0); }
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }

static bool Matches(const Conn& c) {
    int ps = ComboSel(g_hProto);
    if (ps == 1 && c.proto != PROTO_TCP) return false;
    if (ps == 2 && c.proto != PROTO_UDP) return false;
    if (c.family == 4 && !Checked(g_hV4)) return false;
    if (c.family == 6 && !Checked(g_hV6)) return false;

    switch (ComboSel(g_hState)) {
    case 1: if (!(c.proto == PROTO_UDP || c.state == 2)) return false; break;     // escuchando
    case 2: if (!(c.proto == PROTO_TCP && c.state == 5)) return false; break;     // establecidas
    case 3: if (!(c.proto == PROTO_TCP && c.state != 2 && c.state != 5)) return false; break;
    case 4:                                                                       // cambios del último minuto
        if (!(c.goneAt || (c.fresh && GetTickCount() - c.seenTick < RECENT_MS))) return false;
        break;
    }

    for (const auto& t : g_terms) {
        if (t.size() > 1 && t[0] == L'-') {
            if (c.hay.find(t.c_str() + 1) != std::wstring::npos) return false;
        } else if (c.hay.find(t) == std::wstring::npos) return false;
    }
    return true;
}

static int CompareCol(const Conn& a, const Conn& b, int col) {
    switch (col) {
    case COL_PROTO: return a.proto != b.proto ? a.proto - b.proto : a.family - b.family;
    case COL_LADDR: return a.lsort.compare(b.lsort);
    case COL_LPORT: return (int)a.lport - (int)b.lport;
    case COL_RADDR: return a.rsort.compare(b.rsort);
    case COL_RPORT: return (int)a.rport - (int)b.rport;
    case COL_PID:   return a.pid < b.pid ? -1 : (a.pid > b.pid ? 1 : 0);
    default:        return lstrcmpiW(a.col[col].c_str(), b.col[col].c_str());
    }
}

static std::wstring SelectedKey() {
    int i = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
    if (i >= 0 && i < (int)g_view.size()) return g_all[g_view[i]].key;
    return L"";
}

static bool GetSelected(Conn& out) {
    int i = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
    if (i < 0 || i >= (int)g_view.size()) return false;
    out = g_all[g_view[i]];
    return true;
}

static void UpdateStatus() {
    int total = 0, tcp = 0, udp = 0, est = 0, lis = 0;
    std::unordered_set<DWORD> procs;
    for (const auto& c : g_all) {
        if (c.goneAt) continue;
        ++total;
        if (c.proto == PROTO_TCP) {
            ++tcp;
            if (c.state == 5) ++est;
            if (c.state == 2) ++lis;
        } else ++udp;
        procs.insert(c.pid);
    }
    int shown = 0;
    for (int idx : g_view) if (!g_all[idx].goneAt) ++shown;
    std::wstring p0 = Fmt(L"  Conexiones: %d  (mostrando %d)", total, shown);
    std::wstring p1 = Fmt(L"TCP: %d   UDP: %d", tcp, udp);
    std::wstring p2 = Fmt(L"Establecidas: %d   Escuchando: %d", est, lis);
    std::wstring p3 = Fmt(L"Procesos: %d", (int)procs.size());
    std::wstring p4 = Fmt(L"%s   %s  %02d:%02d:%02d",
                          g_elevated ? L"\u25CF Administrador" : L"\u25CB Usuario normal",
                          g_paused ? L"PAUSADO" : L"Actualizado",
                          g_lastUpdate.wHour, g_lastUpdate.wMinute, g_lastUpdate.wSecond);
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)p0.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)p1.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 2, (LPARAM)p2.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 3, (LPARAM)p3.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 4, (LPARAM)p4.c_str());
}

static void RebuildView(const std::wstring& selKey) {
    g_view.clear();
    g_view.reserve(g_all.size());
    for (int i = 0; i < (int)g_all.size(); ++i)
        if (Matches(g_all[i])) g_view.push_back(i);

    const int col = g_sortCol;
    const bool asc = g_sortAsc;
    std::stable_sort(g_view.begin(), g_view.end(), [col, asc](int ia, int ib) {
        const Conn& a = g_all[ia];
        const Conn& b = g_all[ib];
        int r = CompareCol(a, b, col);
        if (r == 0 && col != COL_PROC) r = CompareCol(a, b, COL_PROC);
        if (r == 0) r = CompareCol(a, b, COL_LPORT);
        if (r == 0) r = CompareCol(a, b, COL_RADDR);
        return asc ? r < 0 : r > 0;
    });

    ListView_SetItemCountEx(g_hList, (int)g_view.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);

    int sel = -1;
    if (!selKey.empty()) {
        for (int i = 0; i < (int)g_view.size(); ++i)
            if (g_all[g_view[i]].key == selKey) { sel = i; break; }
    }
    ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (sel >= 0)
        ListView_SetItemState(g_hList, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);

    InvalidateRect(g_hList, nullptr, FALSE);
    UpdateStatus();
}

static void RefreshConnections() {
    std::wstring selKey = SelectedKey();
    auto names = SnapshotProcesses();

    std::vector<Conn> cur;
    cur.reserve(g_all.size() + 64);
    QueryConnections(cur);

    DWORD now = GetTickCount();
    std::unordered_map<std::wstring, size_t> oldIdx;
    oldIdx.reserve(g_all.size() * 2);
    for (size_t i = 0; i < g_all.size(); ++i)
        if (!g_all[i].goneAt) oldIdx[g_all[i].key] = i;

    std::unordered_set<std::wstring> curKeys;
    curKeys.reserve(cur.size() * 2);
    for (auto& c : cur) {
        FinalizeConn(c, names);
        auto it = oldIdx.find(c.key);
        if (it != oldIdx.end()) {
            c.seenTick = g_all[it->second].seenTick;
            c.fresh = g_all[it->second].fresh;
        } else {
            c.seenTick = now;
            c.fresh = !g_firstRefresh;
        }
        curKeys.insert(c.key);
    }

    // Conexiones que desaparecieron: se conservan unos segundos en rojo.
    for (auto& o : g_all) {
        if (curKeys.count(o.key)) continue;
        if (!o.goneAt) o.goneAt = now ? now : 1;
        if (now - o.goneAt < GONE_KEEP_MS) cur.push_back(std::move(o));
    }

    g_all.swap(cur);
    g_firstRefresh = false;
    GetLocalTime(&g_lastUpdate);
    RebuildView(selKey);
    RebuildPorts();
    RebuildApps();
}

// ---------------------------------------------------------------------
//  Pestañas: utilidades comunes
// ---------------------------------------------------------------------
static int RowCount(int tab) {
    return tab == TAB_CONNS ? (int)g_view.size() : tab == TAB_PORTS ? (int)g_portRows.size()
                                                                     : (int)g_appRows.size();
}

static std::wstring RowKey(int tab, int i) {
    if (i < 0 || i >= RowCount(tab)) return L"";
    if (tab == TAB_CONNS) return g_all[g_view[i]].key;
    if (tab == TAB_PORTS) return g_portRows[i].key;
    return g_appRows[i].key;
}

static std::wstring SelectedRowKey(int tab) {
    return RowKey(tab, ListView_GetNextItem(g_lists[tab], -1, LVNI_SELECTED));
}

static void RestoreSelection(int tab, const std::wstring& key) {
    HWND h = g_lists[tab];
    int sel = -1;
    if (!key.empty())
        for (int i = 0, n = RowCount(tab); i < n; ++i)
            if (RowKey(tab, i) == key) { sel = i; break; }
    ListView_SetItemState(h, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (sel >= 0) ListView_SetItemState(h, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
}

static std::wstring RateText(double v) {
    if (!g_elevated) return L"—";
    return v < 1 ? L"0 B/s" : FormatBytes(v) + L"/s";
}

static const wchar_t* ExpoText(int e) {
    return e == 2 ? L"Toda la red" : e == 1 ? L"Una interfaz" : L"Solo este equipo";
}

static std::wstring CellText(int tab, int row, int col) {
    if (row < 0 || row >= RowCount(tab)) return L"";
    if (tab == TAB_CONNS) return g_all[g_view[row]].col[col];
    if (tab == TAB_PORTS) {
        const PortRow& p = g_portRows[row];
        switch (col) {
        case P_PORT:    return Fmt(L"%u", p.port);
        case P_PROTO:   return p.proto == PROTO_TCP ? L"TCP" : L"UDP";
        case P_ADDRS:   return p.addrText;
        case P_EXPO:    return ExpoText(p.expo);
        case P_SERVICE: return p.svc;
        case P_ACTIVE:  return p.proto == PROTO_TCP ? Fmt(L"%d", p.active) : L"";
        case P_PROC:    return p.proc;
        case P_PID:     return Fmt(L"%u", p.pid);
        }
        return L"";
    }
    const AppRow& a = g_appRows[row];
    switch (col) {
    case A_PROC:    return a.name;
    case A_DOWN:    return RateText(a.rIn);
    case A_UP:      return RateText(a.rOut);
    case A_TOTDOWN: return g_elevated ? FormatBytes(a.tIn) : L"—";
    case A_TOTUP:   return g_elevated ? FormatBytes(a.tOut) : L"—";
    case A_CONNS:   return Fmt(L"%d", a.conns);
    case A_PORTS:   return Fmt(L"%d", a.ports);
    case A_PIDS:    return a.pidText;
    case A_PATH:    return a.path;
    }
    return L"";
}

static bool MatchTerms(const std::wstring& hay) {
    for (const auto& t : g_terms) {
        if (t.size() > 1 && t[0] == L'-') {
            if (hay.find(t.c_str() + 1) != std::wstring::npos) return false;
        } else if (hay.find(t) == std::wstring::npos) return false;
    }
    return true;
}

static std::wstring RowHay(int tab, int row, int ncols) {
    std::wstring h;
    for (int c = 0; c < ncols; ++c) { h += CellText(tab, row, c); h += L'|'; }
    return Lower(h);
}

static std::wstring ProcessPathCached(DWORD pid) {
    auto it = g_pathCache.find(pid);
    if (it != g_pathCache.end()) return it->second;
    std::wstring p = ProcessPath(pid);
    g_pathCache[pid] = p;
    return p;
}

// ---------------------------------------------------------------------
//  Pestaña "Puertos abiertos"
// ---------------------------------------------------------------------
static int AddrExposure(const std::wstring& a) {
    if (a == L"0.0.0.0" || a == L"::") return 2;
    if (a.compare(0, 4, L"127.") == 0 || a == L"::1" || a.compare(0, 11, L"::ffff:127.") == 0) return 0;
    return 1;
}

static void RebuildPorts() {
    std::wstring sel = SelectedRowKey(TAB_PORTS);
    int ps = ComboSel(g_hProto);
    bool v4 = Checked(g_hV4), v6 = Checked(g_hV6);

    std::vector<PortRow> rows;
    std::unordered_map<std::wstring, size_t> idx;
    for (const auto& c : g_all) {
        if (c.goneAt) continue;
        bool listening = c.proto == PROTO_UDP || c.state == 2;
        if (!listening) continue;
        if ((ps == 1 && c.proto != PROTO_TCP) || (ps == 2 && c.proto != PROTO_UDP)) continue;
        if ((c.family == 4 && !v4) || (c.family == 6 && !v6)) continue;

        std::wstring key = Fmt(L"%d|%u|%u", c.proto, c.lport, c.pid);
        auto it = idx.find(key);
        if (it == idx.end()) {
            PortRow p;
            p.proto = c.proto; p.port = c.lport; p.pid = c.pid;
            p.proc = c.col[COL_PROC];
            const wchar_t* s = ServiceName(c.lport);
            p.svc = s ? s : L"";
            p.key = key;
            idx[key] = rows.size();
            rows.push_back(p);
            it = idx.find(key);
        }
        PortRow& p = rows[it->second];
        const std::wstring& a = c.col[COL_LADDR];
        if (std::find(p.addrs.begin(), p.addrs.end(), a) == p.addrs.end()) p.addrs.push_back(a);
        p.expo = std::max(p.expo, AddrExposure(a));
    }

    // Conexiones entrantes activas en cada puerto TCP
    for (const auto& c : g_all) {
        if (c.goneAt || c.proto != PROTO_TCP || c.state != 5) continue;
        auto it = idx.find(Fmt(L"%d|%u|%u", PROTO_TCP, c.lport, c.pid));
        if (it != idx.end()) rows[it->second].active++;
    }

    for (auto& p : rows) {
        for (size_t i = 0; i < p.addrs.size(); ++i) {
            if (i) p.addrText += L", ";
            p.addrText += p.addrs[i];
        }
    }

    g_portRows.swap(rows);
    if (!g_terms.empty()) {
        std::vector<PortRow> keep;
        for (int i = 0; i < (int)g_portRows.size(); ++i)
            if (MatchTerms(RowHay(TAB_PORTS, i, NPCOLS))) keep.push_back(g_portRows[i]);
        g_portRows.swap(keep);
    }

    const int col = g_pSortCol;
    const bool asc = g_pSortAsc;
    auto cmp = [col](const PortRow& a, const PortRow& b) -> int {
        switch (col) {
        case P_PORT:    return (int)a.port - (int)b.port;
        case P_PROTO:   return a.proto - b.proto;
        case P_ADDRS:   return lstrcmpiW(a.addrText.c_str(), b.addrText.c_str());
        case P_EXPO:    return a.expo - b.expo;
        case P_SERVICE: return lstrcmpiW(a.svc.c_str(), b.svc.c_str());
        case P_ACTIVE:  return a.active - b.active;
        case P_PROC:    return lstrcmpiW(a.proc.c_str(), b.proc.c_str());
        case P_PID:     return a.pid < b.pid ? -1 : (a.pid > b.pid ? 1 : 0);
        }
        return 0;
    };
    std::stable_sort(g_portRows.begin(), g_portRows.end(), [&](const PortRow& a, const PortRow& b) {
        int r = cmp(a, b);
        if (r == 0) r = (int)a.port - (int)b.port;
        if (r == 0) r = a.proto - b.proto;
        return asc ? r < 0 : r > 0;
    });

    ListView_SetItemCountEx(g_hPorts, (int)g_portRows.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    RestoreSelection(TAB_PORTS, sel);
    InvalidateRect(g_hPorts, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Pestaña "Consumo por app"
//  Usa las estadísticas extendidas de TCP (EStats) de Windows: bytes enviados y
//  recibidos por cada conexión. Requiere administrador. Solo mide TCP (la gran
//  mayoría del tráfico: web, descargas, juegos online usan también UDP).
// ---------------------------------------------------------------------
static bool ReadConnBytes(const Conn& c, ULONG64& in, ULONG64& out, bool enable) {
    TCP_ESTATS_DATA_ROD_v0 rod = {};
    ULONG r;
    if (c.family == 4) {
        MIB_TCPROW row = {};
        row.dwState = c.state;
        row.dwLocalAddr = c.rawLA; row.dwLocalPort = c.rawLP;
        row.dwRemoteAddr = c.rawRA; row.dwRemotePort = c.rawRP;
        if (enable) {
            TCP_ESTATS_DATA_RW_v0 rw = {};
            rw.EnableCollection = TRUE;
            r = SetPerTcpConnectionEStats(&row, TcpConnectionEstatsData, (PUCHAR)&rw, 0, sizeof(rw), 0);
            if (r == ERROR_ACCESS_DENIED) g_estatsDenied = true;
            if (r != NO_ERROR) return false;
        }
        r = GetPerTcpConnectionEStats(&row, TcpConnectionEstatsData, nullptr, 0, 0, nullptr, 0, 0,
                                      (PUCHAR)&rod, 0, sizeof(rod));
    } else {
        MIB_TCP6ROW row = {};
        row.State = (MIB_TCP_STATE)c.state;
        memcpy(&row.LocalAddr, c.la6, 16);  row.dwLocalScopeId = c.lscope;  row.dwLocalPort = c.rawLP;
        memcpy(&row.RemoteAddr, c.ra6, 16); row.dwRemoteScopeId = c.rscope; row.dwRemotePort = c.rawRP;
        if (enable) {
            TCP_ESTATS_DATA_RW_v0 rw = {};
            rw.EnableCollection = TRUE;
            r = SetPerTcp6ConnectionEStats(&row, TcpConnectionEstatsData, (PUCHAR)&rw, 0, sizeof(rw), 0);
            if (r == ERROR_ACCESS_DENIED) g_estatsDenied = true;
            if (r != NO_ERROR) return false;
        }
        r = GetPerTcp6ConnectionEStats(&row, TcpConnectionEstatsData, nullptr, 0, 0, nullptr, 0, 0,
                                       (PUCHAR)&rod, 0, sizeof(rod));
    }
    if (r != NO_ERROR) return false;
    in = rod.DataBytesIn;
    out = rod.DataBytesOut;
    return true;
}

static bool IsLoopback(const Conn& c) {
    const std::wstring& r = c.col[COL_RADDR];
    return r.compare(0, 4, L"127.") == 0 || r == L"::1" || r.compare(0, 11, L"::ffff:127.") == 0;
}

static void SampleApps() {
    if (!g_elevated) return;
    DWORD now = GetTickCount();
    double secs = g_lastAppTick ? (now - g_lastAppTick) / 1000.0 : 1.0;
    if (secs < 0.05) secs = 0.05;
    g_lastAppTick = now;

    std::unordered_map<std::wstring, std::pair<double, double>> delta;   // por app
    std::unordered_map<std::wstring, std::pair<ULONG64, ULONG64>> next;
    for (const auto& c : g_all) {
        if (c.goneAt || c.proto != PROTO_TCP || c.state != 5 || IsLoopback(c)) continue;
        auto prev = g_connBytes.find(c.key);
        bool known = prev != g_connBytes.end();
        ULONG64 in = 0, out = 0;
        if (!ReadConnBytes(c, in, out, !known)) continue;
        next[c.key] = std::make_pair(in, out);
        if (known) {
            auto& d = delta[Lower(c.col[COL_PROC])];
            if (in >= prev->second.first)   d.first  += (double)(in - prev->second.first);
            if (out >= prev->second.second) d.second += (double)(out - prev->second.second);
        }
    }
    g_connBytes.swap(next);

    for (auto& kv : g_appStats) kv.second.rIn = kv.second.rOut = 0;
    for (auto& kv : delta) {
        AppStat& s = g_appStats[kv.first];
        s.rIn = kv.second.first / secs;
        s.rOut = kv.second.second / secs;
        s.tIn += kv.second.first;
        s.tOut += kv.second.second;
    }
}

static void RebuildApps() {
    std::wstring sel = SelectedRowKey(TAB_APPS);
    std::vector<AppRow> rows;
    std::unordered_map<std::wstring, size_t> idx;
    std::unordered_set<std::wstring> portSeen;

    auto getRow = [&](const std::wstring& name) -> AppRow& {
        std::wstring k = Lower(name);
        auto it = idx.find(k);
        if (it != idx.end()) return rows[it->second];
        AppRow a;
        a.name = name;
        a.key = k;
        idx[k] = rows.size();
        rows.push_back(a);
        return rows.back();
    };

    for (const auto& c : g_all) {
        if (c.goneAt) continue;
        AppRow& a = getRow(c.col[COL_PROC]);
        if (std::find(a.pids.begin(), a.pids.end(), c.pid) == a.pids.end()) a.pids.push_back(c.pid);
        bool listening = c.proto == PROTO_UDP || c.state == 2;
        if (listening) {
            if (portSeen.insert(a.key + Fmt(L"|%d|%u", c.proto, c.lport)).second) a.ports++;
        } else {
            a.conns++;
        }
    }
    // Apps que ya no tienen sockets pero consumieron algo en la sesión
    for (const auto& kv : g_appStats) {
        if (idx.count(kv.first) || kv.second.tIn + kv.second.tOut <= 0) continue;
        AppRow a;
        a.name = kv.first;
        a.key = kv.first;
        idx[a.key] = rows.size();
        rows.push_back(a);
    }

    g_appMaxRate = 0;
    for (auto& a : rows) {
        auto st = g_appStats.find(a.key);
        if (st != g_appStats.end()) {
            a.rIn = st->second.rIn; a.rOut = st->second.rOut;
            a.tIn = st->second.tIn; a.tOut = st->second.tOut;
        }
        g_appMaxRate = std::max(g_appMaxRate, std::max(a.rIn, a.rOut));
        std::sort(a.pids.begin(), a.pids.end());
        for (size_t i = 0; i < a.pids.size() && i < 6; ++i) {
            if (i) a.pidText += L", ";
            a.pidText += Fmt(L"%u", a.pids[i]);
        }
        if (a.pids.size() > 6) a.pidText += Fmt(L" (+%d)", (int)a.pids.size() - 6);
        for (DWORD pid : a.pids) {
            a.path = ProcessPathCached(pid);
            if (!a.path.empty()) break;
        }
    }

    g_appRows.swap(rows);
    if (!g_terms.empty()) {
        std::vector<AppRow> keep;
        for (int i = 0; i < (int)g_appRows.size(); ++i)
            if (MatchTerms(RowHay(TAB_APPS, i, NACOLS))) keep.push_back(g_appRows[i]);
        g_appRows.swap(keep);
    }

    const int col = g_aSortCol;
    const bool asc = g_aSortAsc;
    auto num = [](double a, double b) { return a < b ? -1 : (a > b ? 1 : 0); };
    std::stable_sort(g_appRows.begin(), g_appRows.end(), [&](const AppRow& a, const AppRow& b) {
        int r = 0;
        switch (col) {
        case A_PROC:    r = lstrcmpiW(a.name.c_str(), b.name.c_str()); break;
        case A_DOWN:    r = num(a.rIn, b.rIn); break;
        case A_UP:      r = num(a.rOut, b.rOut); break;
        case A_TOTDOWN: r = num(a.tIn, b.tIn); break;
        case A_TOTUP:   r = num(a.tOut, b.tOut); break;
        case A_CONNS:   r = a.conns - b.conns; break;
        case A_PORTS:   r = a.ports - b.ports; break;
        case A_PIDS:    r = num(a.pids.empty() ? 0 : a.pids[0], b.pids.empty() ? 0 : b.pids[0]); break;
        case A_PATH:    r = lstrcmpiW(a.path.c_str(), b.path.c_str()); break;
        }
        if (r == 0) r = num(a.rIn + a.rOut, b.rIn + b.rOut);
        if (r == 0) r = num(a.tIn + a.tOut, b.tIn + b.tOut);
        if (r == 0) r = a.conns - b.conns;
        if (r == 0) return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0;
        return asc ? r < 0 : r > 0;
    });

    ListView_SetItemCountEx(g_hApps, (int)g_appRows.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    RestoreSelection(TAB_APPS, sel);
    InvalidateRect(g_hApps, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Tráfico de red (bytes/s de los adaptadores físicos)
// ---------------------------------------------------------------------
static void SampleTraffic() {
    PMIB_IF_TABLE2 t = nullptr;
    if (GetIfTable2(&t) != NO_ERROR || !t) return;

    auto usable = [](const MIB_IF_ROW2& r, bool needHw) {
        if (r.Type == IF_TYPE_SOFTWARE_LOOPBACK) return false;
        if (r.InterfaceAndOperStatusFlags.FilterInterface) return false;
        if (r.OperStatus != IfOperStatusUp) return false;
        if (needHw && !r.InterfaceAndOperStatusFlags.HardwareInterface) return false;
        return true;
    };

    bool anyHw = false;
    for (ULONG i = 0; i < t->NumEntries; ++i)
        if (usable(t->Table[i], true)) { anyHw = true; break; }

    ULONG64 din = 0, dout = 0;
    for (ULONG i = 0; i < t->NumEntries; ++i) {
        const MIB_IF_ROW2& r = t->Table[i];
        if (!usable(r, anyHw)) continue;
        ULONG64 key = r.InterfaceLuid.Value;
        auto it = g_ifPrev.find(key);
        if (it != g_ifPrev.end()) {
            if (r.InOctets >= it->second.first)   din  += r.InOctets - it->second.first;
            if (r.OutOctets >= it->second.second) dout += r.OutOctets - it->second.second;
        }
        g_ifPrev[key] = std::make_pair((ULONG64)r.InOctets, (ULONG64)r.OutOctets);
    }
    FreeMibTable(t);

    DWORD now = GetTickCount();
    if (g_trafficInit) {
        double secs = (now - g_lastTrafficTick) / 1000.0;
        if (secs < 0.05) secs = 0.05;
        g_down.erase(g_down.begin());
        g_up.erase(g_up.begin());
        g_down.push_back((double)din / secs);
        g_up.push_back((double)dout / secs);
        g_totDown += (double)din;
        g_totUp += (double)dout;
    }
    g_trafficInit = true;
    g_lastTrafficTick = now;
    InvalidateRect(g_hGraph, nullptr, FALSE);
}

// Redondea hacia arriba a 1/2/5 x 10^n dentro de la unidad (B, KB, MB...), para que
// la escala se lea como "500 KB/s" o "2 MB/s" y no "488.3 KB/s".
static double NiceCeil(double v) {
    if (v <= 1) return 1;
    double unit = 1;
    while (v / unit >= 1024.0) unit *= 1024.0;
    double m = v / unit;
    double p = std::pow(10.0, std::floor(std::log10(m)));
    double r = m / p;
    double n = (r <= 1 ? 1 : r <= 2 ? 2 : r <= 5 ? 5 : 10) * p;
    if (n >= 1024.0) return unit * 1024.0;
    return n * unit;
}

static void DrawTextAt(HDC dc, int x, int y, const std::wstring& s, COLORREF col, int* advance = nullptr) {
    SetTextColor(dc, col);
    TextOutW(dc, x, y, s.c_str(), (int)s.size());
    if (advance) {
        SIZE sz;
        GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
        *advance = sz.cx;
    }
}

static LRESULT CALLBACK GraphProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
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

            int left = S(10), right = w - S(10), top = S(30), bottom = ht - S(10);
            if (right <= left + 10 || bottom <= top + 10) goto blit;

            {
                // Escala
                double maxV = 1024.0;
                for (int i = 0; i < GRAPH_N; ++i) maxV = std::max(maxV, std::max(g_down[i], g_up[i]));
                double scale = NiceCeil(maxV * 1.1);

                // Cuadrícula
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

                // Puntos
                std::vector<POINT> pd(GRAPH_N + 2), pu(GRAPH_N);
                for (int i = 0; i < GRAPH_N; ++i) {
                    int x = left + (int)((double)(right - left) * i / (GRAPH_N - 1));
                    pd[i].x = x;
                    pd[i].y = bottom - (int)((bottom - top) * std::min(1.0, g_down[i] / scale));
                    pu[i].x = x;
                    pu[i].y = bottom - (int)((bottom - top) * std::min(1.0, g_up[i] / scale));
                }
                pd[GRAPH_N]     = { right, bottom };
                pd[GRAPH_N + 1] = { left, bottom };

                // Descarga: área rellena + línea
                HBRUSH fill = CreateSolidBrush(RGB(0, 70, 50));
                HGDIOBJ oldBr = SelectObject(dc, fill);
                SelectObject(dc, GetStockObject(NULL_PEN));
                Polygon(dc, pd.data(), GRAPH_N + 2);
                SelectObject(dc, oldBr);
                DeleteObject(fill);

                HPEN pDown = CreatePen(PS_SOLID, std::max(1, S(2)), RGB(0, 220, 130));
                SelectObject(dc, pDown);
                Polyline(dc, pd.data(), GRAPH_N);

                HPEN pUp = CreatePen(PS_SOLID, std::max(1, S(2)), RGB(255, 160, 50));
                SelectObject(dc, pUp);
                Polyline(dc, pu.data(), GRAPH_N);

                SelectObject(dc, oldPen);
                DeleteObject(grid);
                DeleteObject(pDown);
                DeleteObject(pUp);

                // Textos
                SetBkMode(dc, TRANSPARENT);
                HGDIOBJ oldFont = SelectObject(dc, g_hFontBold);
                int x = left, adv = 0, ty = S(7);
                DrawTextAt(dc, x, ty, L"TRÁFICO DE RED", RGB(150, 165, 185), &adv);
                x += adv + S(18);
                DrawTextAt(dc, x, ty, L"\u25BC Descarga " + FormatBytes(g_down.back()) + L"/s",
                           RGB(0, 220, 130), &adv);
                x += adv + S(18);
                DrawTextAt(dc, x, ty, L"\u25B2 Subida " + FormatBytes(g_up.back()) + L"/s",
                           RGB(255, 160, 50), &adv);

                SelectObject(dc, g_hFont);
                std::wstring info = L"Escala " + FormatBytes(scale) + L"/s   \u00B7   Total sesión  \u25BC " +
                                    FormatBytes(g_totDown) + L"   \u25B2 " + FormatBytes(g_totUp) +
                                    L"   \u00B7   últimos 120 s";
                SIZE sz;
                GetTextExtentPoint32W(dc, info.c_str(), (int)info.size(), &sz);
                DrawTextAt(dc, std::max(x + adv + S(18), right - (int)sz.cx), ty, info, RGB(120, 135, 155));
                SelectObject(dc, oldFont);
            }
        blit:
            BitBlt(hdc, 0, 0, w, ht, dc, 0, 0, SRCCOPY);
            SelectObject(dc, oldBmp);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Acciones
// ---------------------------------------------------------------------
static std::wstring Endpoint(const std::wstring& addr, const std::wstring& port, int family) {
    if (addr == L"*") return L"*";
    return family == 6 ? L"[" + addr + L"]:" + port : addr + L":" + port;
}

static void ApplyFilterText() {
    int len = GetWindowTextLengthW(g_hFilter);
    std::wstring t(len + 1, L'\0');
    GetWindowTextW(g_hFilter, &t[0], len + 1);
    t.resize(len);
    t = Lower(t);
    g_terms.clear();
    size_t i = 0;
    while (i < t.size()) {
        while (i < t.size() && t[i] == L' ') ++i;
        size_t j = i;
        while (j < t.size() && t[j] != L' ') ++j;
        if (j > i) g_terms.push_back(t.substr(i, j - i));
        i = j;
    }
}

static void SetPaused(bool p) {
    g_paused = p;
    SetWindowTextW(g_hPause, p ? L"Reanudar" : L"Pausar");
    if (p) KillTimer(g_hWnd, TIMER_REFRESH);
    else {
        SetTimer(g_hWnd, TIMER_REFRESH, g_intervalMs, nullptr);
        RefreshConnections();
    }
    UpdateStatus();
}

// Definición de columnas de cada pestaña
struct ColSpec { const wchar_t* name; int w; int fmt; };
static const ColSpec kConnCols[NCOLS] = {
    { L"Proto", 58, LVCFMT_LEFT },          { L"Dirección local", 170, LVCFMT_LEFT },
    { L"Puerto", 62, LVCFMT_RIGHT },        { L"Dirección remota", 170, LVCFMT_LEFT },
    { L"Puerto", 62, LVCFMT_RIGHT },        { L"Estado", 105, LVCFMT_LEFT },
    { L"Servicio", 90, LVCFMT_LEFT },       { L"PID", 62, LVCFMT_RIGHT },
    { L"Proceso", 190, LVCFMT_LEFT },
};
static const ColSpec kPortCols[NPCOLS] = {
    { L"Puerto", 70, LVCFMT_RIGHT },        { L"Proto", 60, LVCFMT_LEFT },
    { L"Escucha en", 340, LVCFMT_LEFT },    { L"Exposición", 130, LVCFMT_LEFT },
    { L"Servicio", 110, LVCFMT_LEFT },      { L"Activas", 70, LVCFMT_RIGHT },
    { L"Proceso", 200, LVCFMT_LEFT },       { L"PID", 70, LVCFMT_RIGHT },
};
static const ColSpec kAppCols[NACOLS] = {
    { L"Aplicación", 200, LVCFMT_LEFT },    { L"Descarga/s", 125, LVCFMT_RIGHT },
    { L"Subida/s", 125, LVCFMT_RIGHT },{ L"Total descargado", 125, LVCFMT_RIGHT },
    { L"Total subido", 115, LVCFMT_RIGHT }, { L"Conexiones", 90, LVCFMT_RIGHT },
    { L"Puertos", 70, LVCFMT_RIGHT },       { L"PID(s)", 150, LVCFMT_LEFT },
    { L"Ruta", 420, LVCFMT_LEFT },
};
static const ColSpec* const kCols[NTABS] = { kConnCols, kPortCols, kAppCols };
static const int kNumCols[NTABS] = { NCOLS, NPCOLS, NACOLS };

static std::wstring SelectedRowText() {
    int i = ListView_GetNextItem(g_lists[g_tab], -1, LVNI_SELECTED);
    if (i < 0 || i >= RowCount(g_tab)) return L"";
    std::wstring s;
    for (int c = 0; c < kNumCols[g_tab]; ++c) {
        if (c) s += L'\t';
        s += CellText(g_tab, i, c);
    }
    return s;
}

// Proceso(s) de la fila seleccionada en la pestaña activa
struct Target { std::vector<DWORD> pids; std::wstring name; };
static bool GetTarget(Target& t) {
    int i = ListView_GetNextItem(g_lists[g_tab], -1, LVNI_SELECTED);
    if (i < 0 || i >= RowCount(g_tab)) return false;
    if (g_tab == TAB_CONNS) {
        const Conn& c = g_all[g_view[i]];
        t.pids = { c.pid };
        t.name = c.col[COL_PROC];
    } else if (g_tab == TAB_PORTS) {
        t.pids = { g_portRows[i].pid };
        t.name = g_portRows[i].proc;
    } else {
        t.pids = g_appRows[i].pids;
        t.name = g_appRows[i].name;
    }
    return true;
}

static void ExportCsv() {
    static const wchar_t* prefix[NTABS] = { L"conexiones", L"puertos", L"consumo_apps" };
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
    const int nc = kNumCols[g_tab];
    const int nr = RowCount(g_tab);
    std::wstring out;
    for (int c = 0; c < nc; ++c) { if (c) out += L','; out += quote(kCols[g_tab][c].name); }
    out += L"\r\n";
    for (int r = 0; r < nr; ++r) {
        for (int c = 0; c < nc; ++c) { if (c) out += L','; out += quote(CellText(g_tab, r, c)); }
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

static void ShowProperties(const Conn& c) {
    std::wstring path = ProcessPath(c.pid);
    DWORD age = (GetTickCount() - c.seenTick) / 1000;
    std::wstring seen = c.fresh ? Fmt(L"hace %u s (conexión nueva)", age)
                                : L"ya existía al abrir el monitor";
    if (c.goneAt) seen += L"  —  CERRADA";
    std::wstring svc = c.col[COL_SERVICE].empty() ? L"—" : c.col[COL_SERVICE];
    std::wstring txt =
        L"Proceso:\t" + c.col[COL_PROC] + L"\n" +
        L"PID:\t" + c.col[COL_PID] + L"\n" +
        L"Ruta:\t" + (path.empty() ? L"(sin acceso; prueba como administrador)" : path) + L"\n\n" +
        L"Tipo:\t" + (c.proto == PROTO_TCP ? L"TCP" : L"UDP") + (c.family == 4 ? L" / IPv4" : L" / IPv6") + L"\n" +
        L"Local:\t" + Endpoint(c.col[COL_LADDR], c.col[COL_LPORT], c.family) + L"\n" +
        L"Remota:\t" + Endpoint(c.col[COL_RADDR], c.col[COL_RPORT], c.family) + L"\n" +
        L"Estado:\t" + (c.col[COL_STATE].empty() ? L"—" : c.col[COL_STATE]) + L"\n" +
        L"Servicio:\t" + svc + L"\n" +
        L"Visto:\t" + seen;
    MessageBoxW(g_hWnd, txt.c_str(), L"Detalles de la conexión", MB_ICONINFORMATION);
}

static void KillSelected() {
    Target t;
    if (!GetTarget(t)) return;
    std::vector<DWORD> pids;
    for (DWORD p : t.pids)
        if (p != 0 && p != 4 && p != GetCurrentProcessId()) pids.push_back(p);
    if (pids.empty()) {
        MessageBoxW(g_hWnd, L"Este proceso no se puede finalizar.", L"Finalizar proceso", MB_ICONWARNING);
        return;
    }
    std::wstring q = pids.size() == 1
        ? Fmt(L"¿Finalizar el proceso \"%s\" (PID %u)?\n\nSe perderán los datos no guardados de ese programa.",
              t.name.c_str(), pids[0])
        : Fmt(L"¿Finalizar los %d procesos de \"%s\"?\n\nSe perderán los datos no guardados de ese programa.",
              (int)pids.size(), t.name.c_str());
    if (MessageBoxW(g_hWnd, q.c_str(), L"Finalizar proceso", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES)
        return;
    int failed = 0;
    bool denied = false;
    for (DWORD p : pids) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, p);
        if (!h || !TerminateProcess(h, 1)) {
            ++failed;
            if (GetLastError() == ERROR_ACCESS_DENIED) denied = true;
        }
        if (h) CloseHandle(h);
    }
    if (failed)
        MessageBoxW(g_hWnd, denied ? L"Acceso denegado. Reinicia VerConexiones como administrador."
                                   : L"No se pudo finalizar el proceso.",
                    L"Finalizar proceso", MB_ICONERROR);
    RefreshConnections();
}

static void CloseSelectedConnection() {
    Conn c;
    if (!GetSelected(c)) return;
    if (c.proto != PROTO_TCP || c.family != 4 || c.state == 2 || c.goneAt) {
        MessageBoxW(g_hWnd, L"Solo se pueden cerrar conexiones TCP IPv4 activas (no LISTEN).\n"
                            L"Windows no permite cerrar sockets IPv6 o UDP de otros procesos.",
                    L"Cerrar conexión", MB_ICONINFORMATION);
        return;
    }
    std::wstring q = L"¿Cerrar la conexión " + Endpoint(c.col[COL_LADDR], c.col[COL_LPORT], 4) +
                     L"  \u2192  " + Endpoint(c.col[COL_RADDR], c.col[COL_RPORT], 4) +
                     L" de " + c.col[COL_PROC] + L"?";
    if (MessageBoxW(g_hWnd, q.c_str(), L"Cerrar conexión", MB_ICONQUESTION | MB_YESNO) != IDYES) return;

    MIB_TCPROW row = {};
    row.dwState = 12;   // MIB_TCP_STATE_DELETE_TCB
    row.dwLocalAddr = c.rawLA;
    row.dwLocalPort = c.rawLP;
    row.dwRemoteAddr = c.rawRA;
    row.dwRemotePort = c.rawRP;
    DWORD r = SetTcpEntry(&row);
    if (r != NO_ERROR) {
        MessageBoxW(g_hWnd, (r == ERROR_ACCESS_DENIED || r == 317)
                        ? L"Se necesitan permisos de administrador para cerrar conexiones."
                        : Fmt(L"No se pudo cerrar la conexión (error %u).", r).c_str(),
                    L"Cerrar conexión", MB_ICONERROR);
    }
    RefreshConnections();
}

static void OpenProcessLocation() {
    Target t;
    if (!GetTarget(t)) return;
    std::wstring path;
    for (DWORD p : t.pids) {
        path = ProcessPath(p);
        if (!path.empty()) break;
    }
    if (path.empty()) {
        MessageBoxW(g_hWnd, L"No se pudo obtener la ruta del proceso (prueba como administrador).",
                    L"Abrir ubicación", MB_ICONWARNING);
        return;
    }
    std::wstring args = L"/select,\"" + path + L"\"";
    ShellExecuteW(g_hWnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

static void RelaunchAsAdmin() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    HINSTANCE r = ShellExecuteW(nullptr, L"runas", exe, nullptr, nullptr, SW_SHOWNORMAL);
    if ((INT_PTR)r > 32) DestroyWindow(g_hWnd);
}

static void ShowContextMenu() {
    HMENU m = CreatePopupMenu();
    if (g_tab == TAB_CONNS) {
        Conn c;
        bool has = GetSelected(c);
        UINT f = has ? MF_STRING : MF_STRING | MF_GRAYED;
        AppendMenuW(m, f, IDM_PROPS, L"Detalles...\tDoble clic");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, f, IDM_COPYROW, L"Copiar fila\tCtrl+C");
        AppendMenuW(m, f, IDM_COPYLOCAL, L"Copiar dirección local");
        AppendMenuW(m, (has && c.col[COL_RADDR] != L"*") ? MF_STRING : MF_STRING | MF_GRAYED,
                    IDM_COPYREMOTE, L"Copiar dirección remota");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, f, IDM_FILTERPROC, has ? (L"Filtrar por proceso: " + c.col[COL_PROC]).c_str()
                                              : L"Filtrar por proceso");
        AppendMenuW(m, (has && c.col[COL_RADDR] != L"*") ? MF_STRING : MF_STRING | MF_GRAYED,
                    IDM_FILTERREMOTE, L"Filtrar por IP remota");
        AppendMenuW(m, f, IDM_OPENLOC, L"Abrir ubicación del archivo");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        bool canClose = has && c.proto == PROTO_TCP && c.family == 4 && c.state != 2 && !c.goneAt;
        AppendMenuW(m, canClose ? MF_STRING : MF_STRING | MF_GRAYED, IDM_CLOSECONN,
                    g_elevated ? L"Cerrar conexión TCP" : L"Cerrar conexión TCP (requiere admin)");
        AppendMenuW(m, f, IDM_KILL, L"Finalizar proceso...");
    } else {
        Target t;
        bool has = GetTarget(t);
        UINT f = has ? MF_STRING : MF_STRING | MF_GRAYED;
        AppendMenuW(m, f, IDM_SHOWCONNS, has ? (L"Ver conexiones de " + t.name + L"\tDoble clic").c_str()
                                             : L"Ver conexiones");
        AppendMenuW(m, f, IDM_COPYROW, L"Copiar fila\tCtrl+C");
        AppendMenuW(m, f, IDM_OPENLOC, L"Abrir ubicación del archivo");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, f, IDM_KILL, (has && t.pids.size() > 1) ? L"Finalizar todos sus procesos..."
                                                               : L"Finalizar proceso...");
    }

    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

static void UpdateSortArrow(int tab) {
    int col = tab == TAB_CONNS ? g_sortCol : tab == TAB_PORTS ? g_pSortCol : g_aSortCol;
    bool asc = tab == TAB_CONNS ? g_sortAsc : tab == TAB_PORTS ? g_pSortAsc : g_aSortAsc;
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

static const wchar_t* TabInfo(int tab) {
    switch (tab) {
    case TAB_CONNS:
        return L"Todas las conexiones del equipo.   Verde = nueva  \u00B7  Rojo = recién cerrada  \u00B7  "
               L"Azul = escuchando  \u00B7  Morado = UDP.   Clic derecho para más opciones.";
    case TAB_PORTS:
        return L"Puertos abiertos (en escucha) de este equipo.   Naranja = accesible desde la red  \u00B7  "
               L"Verde = solo este equipo.   \"Activas\" = conexiones entrantes en ese puerto.";
    default:
        return g_elevated
            ? L"Consumo de red por aplicación (TCP), medido cada segundo.   Las barras comparan la velocidad "
              L"actual.   Los totales cuentan desde que abriste VerConexiones."
            : L"\u26A0  Para medir cuánto consume cada app, Windows exige permisos de administrador: pulsa "
              L"\"Reiniciar como admin\".   Mientras tanto se muestran conexiones y puertos por app.";
    }
}

static void OnTabChanged() {
    g_tab = TabCtrl_GetCurSel(g_hTab);
    if (g_tab < 0 || g_tab >= NTABS) g_tab = TAB_CONNS;
    for (int t = 0; t < NTABS; ++t) ShowWindow(g_lists[t], t == g_tab ? SW_SHOW : SW_HIDE);
    EnableWindow(g_hState, g_tab == TAB_CONNS);
    SetWindowTextW(g_hInfo, TabInfo(g_tab));
    InvalidateRect(g_hInfo, nullptr, TRUE);
}

static void SelectTab(int tab) {
    TabCtrl_SetCurSel(g_hTab, tab);
    OnTabChanged();
}

// ---------------------------------------------------------------------
//  Icono generado por código (radar)
// ---------------------------------------------------------------------
static HICON CreateAppIcon(int sz) {
    HDC sdc = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(sdc);
    HBITMAP color = CreateCompatibleBitmap(sdc, sz, sz);
    HBITMAP mask = CreateBitmap(sz, sz, 1, 1, nullptr);
    RECT r = { 0, 0, sz, sz };

    HGDIOBJ oldBmp = SelectObject(dc, color);
    FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    HBRUSH body = CreateSolidBrush(RGB(16, 26, 40));
    HPEN ring = CreatePen(PS_SOLID, std::max(1, sz / 16), RGB(0, 220, 130));
    HGDIOBJ oldBr = SelectObject(dc, body);
    HGDIOBJ oldPen = SelectObject(dc, ring);
    Ellipse(dc, 0, 0, sz, sz);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    int m = sz / 4;
    Ellipse(dc, m, m, sz - m, sz - m);
    MoveToEx(dc, sz / 2, sz / 2, nullptr);
    LineTo(dc, sz - sz / 6, sz / 6);
    HBRUSH dot = CreateSolidBrush(RGB(255, 160, 50));
    SelectObject(dc, dot);
    SelectObject(dc, GetStockObject(NULL_PEN));
    int d = std::max(3, sz / 6);
    Ellipse(dc, sz / 4 - d / 2, sz * 2 / 3 - d / 2, sz / 4 + d / 2 + 1, sz * 2 / 3 + d / 2 + 1);
    SelectObject(dc, oldBr);
    SelectObject(dc, oldPen);
    DeleteObject(body);
    DeleteObject(ring);
    DeleteObject(dot);

    SelectObject(dc, mask);
    FillRect(dc, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
    SelectObject(dc, GetStockObject(BLACK_BRUSH));
    SelectObject(dc, GetStockObject(BLACK_PEN));
    Ellipse(dc, 0, 0, sz, sz);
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

// Reparte el ancho libre de la lista entre las dos columnas de dirección, para que
// las IPv6 largas se vean completas cuando la ventana es ancha.
static void AutoSizeAddressColumns() {
    RECT rc;
    GetClientRect(g_hList, &rc);
    int avail = rc.right - GetSystemMetrics(SM_CXVSCROLL) - S(4);
    int others = 0;
    for (int i = 0; i < NCOLS; ++i)
        if (i != COL_LADDR && i != COL_RADDR) others += ListView_GetColumnWidth(g_hList, i);
    int each = std::max(S(170), (avail - others) / 2);
    each = std::min(each, S(330));   // una IPv6 completa cabe en ~300 px
    ListView_SetColumnWidth(g_hList, COL_LADDR, each);
    ListView_SetColumnWidth(g_hList, COL_RADDR, each);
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
    place(g_hFilter, S(240), h, 0);
    place(g_hProto, S(90), S(200), 0);
    place(g_hState, S(170), S(220), 0);
    place(g_hV4, S(52), h, 0);
    place(g_hV6, S(52), h, 0);
    place(g_hInterval, S(76), S(200), 0);
    place(g_hPause, S(96), h, 0);
    place(g_hExport, S(110), h, 0);
    if (!g_elevated) place(g_hAdmin, S(170), h, 0);

    int top = y + h + S(8);
    int tabH = S(28), infoH = S(24);
    MoveWindow(g_hTab, S(4), top, rc.right - S(8), tabH, TRUE);
    MoveWindow(g_hInfo, S(10), top + tabH + S(2), rc.right - S(20), infoH, TRUE);
    int listTop = top + tabH + infoH + S(4);

    int graphH = S(150);
    int bottom = rc.bottom - sh;
    int listH = std::max(0, bottom - graphH - listTop);
    for (int t = 0; t < NTABS; ++t) MoveWindow(g_lists[t], 0, listTop, rc.right, listH, TRUE);
    MoveWindow(g_hGraph, 0, bottom - graphH, rc.right, graphH, TRUE);
    AutoSizeAddressColumns();

    int parts[6];
    parts[0] = S(240);
    parts[1] = parts[0] + S(150);
    parts[2] = parts[1] + S(230);
    parts[3] = parts[2] + S(110);
    parts[4] = std::max(parts[3] + S(60), (int)rc.right - S(250));
    parts[5] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 6, (LPARAM)parts);
    SendMessageW(g_hStatus, SB_SETTEXTW, 5, (LPARAM)kCredit);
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
    HWND h = MakeChild(WC_LISTVIEWW, L"",
                       LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, id);
    SetWindowTheme(h, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyle(h, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER |
                                             LVS_EX_HEADERDRAGDROP);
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

static void CreateControls() {
    g_hLblFilter = MakeChild(L"STATIC", L"Buscar:", SS_LEFT, IDC_LBLFILTER);
    g_hFilter = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_FILTER, WS_EX_CLIENTEDGE);
    SendMessageW(g_hFilter, EM_SETCUEBANNER, TRUE, (LPARAM)L"proceso, IP, puerto...  (-texto excluye)");

    g_hProto = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_PROTO);
    for (const wchar_t* s : { L"TCP + UDP", L"Solo TCP", L"Solo UDP" })
        SendMessageW(g_hProto, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hProto, CB_SETCURSEL, 0, 0);

    g_hState = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_STATE);
    for (const wchar_t* s : { L"Todos los estados", L"Escuchando", L"Establecidas",
                              L"Otros estados TCP", L"Cambios (último minuto)" })
        SendMessageW(g_hState, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hState, CB_SETCURSEL, 0, 0);

    g_hV4 = MakeChild(L"BUTTON", L"IPv4", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_IPV4);
    g_hV6 = MakeChild(L"BUTTON", L"IPv6", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_IPV6);
    SendMessageW(g_hV4, BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(g_hV6, BM_SETCHECK, BST_CHECKED, 0);

    g_hInterval = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_INTERVAL);
    for (const wchar_t* s : { L"0.5 s", L"1 s", L"2 s", L"5 s" })
        SendMessageW(g_hInterval, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hInterval, CB_SETCURSEL, 1, 0);

    g_hPause  = MakeChild(L"BUTTON", L"Pausar", BS_PUSHBUTTON | WS_TABSTOP, IDC_PAUSE);
    g_hExport = MakeChild(L"BUTTON", L"Exportar CSV...", BS_PUSHBUTTON | WS_TABSTOP, IDC_EXPORT);
    g_hAdmin  = MakeChild(L"BUTTON", L"Reiniciar como admin", BS_PUSHBUTTON | WS_TABSTOP, IDC_ADMIN);
    SendMessageW(g_hAdmin, BCM_SETSHIELD, 0, TRUE);
    if (g_elevated) ShowWindow(g_hAdmin, SW_HIDE);

    g_hTab = MakeChild(WC_TABCONTROLW, L"", TCS_FOCUSNEVER | WS_CLIPSIBLINGS, IDC_TAB);
    const wchar_t* tabNames[NTABS] = { L"  Conexiones  (Ctrl+1)  ", L"  Puertos abiertos  (Ctrl+2)  ",
                                       L"  Consumo por app  (Ctrl+3)  " };
    for (int t = 0; t < NTABS; ++t) {
        TCITEMW ti = {};
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)tabNames[t];
        TabCtrl_InsertItem(g_hTab, t, &ti);
    }
    g_hInfo = MakeChild(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, IDC_INFO);

    g_hList  = MakeList(IDC_LIST, TAB_CONNS);
    g_hPorts = MakeList(IDC_PORTS, TAB_PORTS);
    g_hApps  = MakeList(IDC_APPS, TAB_APPS);

    g_hGraph = CreateWindowExW(0, L"VerConexionesGraph", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd,
                               (HMENU)(INT_PTR)IDC_GRAPH, g_hInst, nullptr);
    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0,
                                g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    OnTabChanged();
}

static int TabFromId(UINT_PTR id) {
    return id == IDC_LIST ? TAB_CONNS : id == IDC_PORTS ? TAB_PORTS : id == IDC_APPS ? TAB_APPS : -1;
}

static LRESULT CustomDrawConns(NMLVCUSTOMDRAW* cd) {
    int i = (int)cd->nmcd.dwItemSpec;
    if (i < 0 || i >= (int)g_view.size()) return CDRF_DODEFAULT;
    const Conn& c = g_all[g_view[i]];
    bool gone = c.goneAt != 0;
    bool fresh = !gone && c.fresh && GetTickCount() - c.seenTick < NEW_HIGHLIGHT_MS;
    COLORREF bk = gone ? K_ROWGONE : fresh ? K_ROWNEW : g_logoBg ? CLR_NONE : K_PANEL;
    if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
        cd->clrTextBk = bk;
        return CDRF_NOTIFYSUBITEMDRAW;
    }
    // Un color por columna: IPs en cian, puertos en amarillo, estado según su tipo...
    COLORREF fg = K_TEXT;
    if (gone) fg = K_RED;
    else switch (cd->iSubItem) {
    case COL_PROTO:   fg = c.proto == PROTO_UDP ? K_MAGENTA : K_BLUE; break;
    case COL_LADDR:   fg = K_CYAN; break;
    case COL_RADDR:   fg = c.col[COL_RADDR] == L"*" ? K_DIM : K_AQUA; break;
    case COL_LPORT:   fg = K_YELLOW; break;
    case COL_RPORT:   fg = c.col[COL_RPORT] == L"*" ? K_DIM : K_YELLOW; break;
    case COL_STATE:
        switch (c.state) {
        case 2:  fg = K_BLUE; break;                    // LISTEN
        case 5:  fg = K_GREEN; break;                   // ESTABLISHED
        case 3: case 4: fg = K_ORANGE; break;           // SYN
        default: fg = K_DIM; break;                     // cerrándose
        }
        break;
    case COL_SERVICE: fg = K_MAGENTA; break;
    case COL_PID:     fg = K_DIM; break;
    default:          fg = fresh ? K_GREEN : K_TEXT; break;
    }
    cd->clrText = fg;
    cd->clrTextBk = bk;
    return CDRF_NEWFONT;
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
            di->item.iSubItem >= 0 && di->item.iSubItem < kNumCols[tab]) {
            if (tab == TAB_CONNS)
                lstrcpynW(di->item.pszText, g_all[g_view[i]].col[di->item.iSubItem].c_str(), di->item.cchTextMax);
            else
                lstrcpynW(di->item.pszText, CellText(tab, i, di->item.iSubItem).c_str(), di->item.cchTextMax);
        }
        return 0;
    }
    case NM_CUSTOMDRAW: {
        auto* cd = (NMLVCUSTOMDRAW*)nh;
        if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) { DrawListLogo(cd->nmcd); return CDRF_NOTIFYITEMDRAW; }
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) DrawRowBg(cd->nmcd);
        int i = (int)cd->nmcd.dwItemSpec;
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT || cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
            if (tab == TAB_CONNS) return CustomDrawConns(cd);
            if (i < 0 || i >= RowCount(tab)) return CDRF_DODEFAULT;
            COLORREF bk = g_logoBg ? CLR_NONE : K_PANEL;
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                cd->clrTextBk = bk;
                return CDRF_NOTIFYSUBITEMDRAW | (tab == TAB_APPS ? CDRF_NOTIFYPOSTPAINT : 0);
            }
            COLORREF fg = K_TEXT;
            if (tab == TAB_PORTS) {
                int e = g_portRows[i].expo;
                switch (cd->iSubItem) {
                case P_PORT:    fg = K_YELLOW; break;
                case P_PROTO:   fg = K_BLUE; break;
                case P_ADDRS:   fg = K_CYAN; break;
                case P_EXPO:    fg = e == 2 ? K_RED : e == 1 ? K_ORANGE : K_GREEN; break;
                case P_SERVICE: fg = K_MAGENTA; break;
                case P_ACTIVE:  fg = K_GREEN; break;
                case P_PID:     fg = K_DIM; break;
                }
            } else {
                const AppRow& a = g_appRows[i];
                bool act = a.rIn + a.rOut >= 1;
                switch (cd->iSubItem) {
                case A_PROC:    fg = act ? K_TEXT : K_TEXT2; break;
                case A_DOWN:    fg = K_GREEN; break;
                case A_UP:      fg = K_ORANGE; break;
                case A_TOTDOWN: case A_TOTUP: fg = K_TEXT2; break;
                case A_CONNS:   fg = K_CYAN; break;
                case A_PORTS:   fg = K_YELLOW; break;
                default:        fg = K_DIM; break;
                }
            }
            cd->clrText = fg;
            cd->clrTextBk = bk;
            return CDRF_NEWFONT;
        }
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPOSTPAINT && tab == TAB_APPS && i >= 0 && i < RowCount(tab)) {
            // Barras de velocidad bajo los valores de descarga y subida
            const AppRow& a = g_appRows[i];
            for (int col : { A_DOWN, A_UP }) {
                double v = col == A_DOWN ? a.rIn : a.rOut;
                if (v < 1 || g_appMaxRate < 1) continue;
                RECT r;
                ListView_GetSubItemRect(g_hApps, i, col, LVIR_BOUNDS, &r);
                int full = (r.right - r.left) - S(10);
                int w = std::max(S(2), (int)(full * v / g_appMaxRate));
                RECT b = { r.right - S(5) - w, r.bottom - S(4), r.right - S(5), r.bottom - S(1) };
                HBRUSH br = CreateSolidBrush(col == A_DOWN ? RGB(0, 200, 120) : RGB(255, 150, 40));
                FillRect(cd->nmcd.hdc, &b, br);
                DeleteObject(br);
            }
        }
        return CDRF_DODEFAULT;
    }
    case LVN_COLUMNCLICK: {
        auto* nl = (NMLISTVIEW*)nh;
        int c = nl->iSubItem;
        if (tab == TAB_CONNS) {
            if (c == g_sortCol) g_sortAsc = !g_sortAsc;
            else { g_sortCol = c; g_sortAsc = true; }
            RebuildView(SelectedKey());
        } else if (tab == TAB_PORTS) {
            if (c == g_pSortCol) g_pSortAsc = !g_pSortAsc;
            else { g_pSortCol = c; g_pSortAsc = (c != P_ACTIVE && c != P_EXPO); }
            RebuildPorts();
        } else {
            if (c == g_aSortCol) g_aSortAsc = !g_aSortAsc;
            else {
                g_aSortCol = c;
                g_aSortAsc = (c == A_PROC || c == A_PIDS || c == A_PATH);   // números: mayor primero
            }
            RebuildApps();
        }
        UpdateSortArrow(tab);
        return 0;
    }
    case NM_RCLICK:
        ShowContextMenu();
        return 0;
    case NM_DBLCLK: {
        if (tab == TAB_CONNS) {
            Conn c;
            if (GetSelected(c)) ShowProperties(c);
        } else {
            PostMessageW(g_hWnd, WM_COMMAND, IDM_SHOWCONNS, 0);
        }
        return 0;
    }
    }
    return 0;
}

static void RebuildAll() {
    RebuildView(SelectedKey());
    RebuildPorts();
    RebuildApps();
}

static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_FILTER:
        if (code == EN_CHANGE) {
            std::wstring k = SelectedKey();
            ApplyFilterText();
            RebuildView(k);
            RebuildPorts();
            RebuildApps();
        }
        break;
    case IDC_PROTO:
    case IDC_STATE:
        if (code == CBN_SELCHANGE) RebuildAll();
        break;
    case IDC_IPV4:
    case IDC_IPV6:
        if (code == BN_CLICKED) RebuildAll();
        break;
    case IDC_INTERVAL:
        if (code == CBN_SELCHANGE) {
            int s = ComboSel(g_hInterval);
            if (s >= 0 && s < 4) g_intervalMs = kIntervals[s];
            if (!g_paused) SetTimer(g_hWnd, TIMER_REFRESH, g_intervalMs, nullptr);
        }
        break;
    case IDC_PAUSE:
    case IDM_PAUSE:
        SetPaused(!g_paused);
        break;
    case IDC_EXPORT:
    case IDM_EXPORT:
        ExportCsv();
        break;
    case IDC_ADMIN:
        RelaunchAsAdmin();
        break;
    case IDM_REFRESH:
        RefreshConnections();
        SampleTraffic();
        break;
    case IDM_FOCUSFILTER:
        SetFocus(g_hFilter);
        SendMessageW(g_hFilter, EM_SETSEL, 0, -1);
        break;
    case IDM_CLEARFILTER:
        SetWindowTextW(g_hFilter, L"");
        break;
    case IDM_TAB1: SelectTab(TAB_CONNS); break;
    case IDM_TAB2: SelectTab(TAB_PORTS); break;
    case IDM_TAB3: SelectTab(TAB_APPS); break;
    case IDM_SHOWCONNS: {
        Target t;
        if (!GetTarget(t)) break;
        SelectTab(TAB_CONNS);
        SetWindowTextW(g_hFilter, t.name.c_str());
        break;
    }
    case IDM_COPYROW: {
        if (GetFocus() == g_hFilter) { SendMessageW(g_hFilter, WM_COPY, 0, 0); break; }
        std::wstring s = SelectedRowText();
        if (!s.empty()) CopyToClipboard(s);
        break;
    }
    case IDM_COPYLOCAL: {
        Conn c;
        if (GetSelected(c)) CopyToClipboard(Endpoint(c.col[COL_LADDR], c.col[COL_LPORT], c.family));
        break;
    }
    case IDM_COPYREMOTE: {
        Conn c;
        if (GetSelected(c)) CopyToClipboard(Endpoint(c.col[COL_RADDR], c.col[COL_RPORT], c.family));
        break;
    }
    case IDM_FILTERPROC: {
        Conn c;
        if (GetSelected(c)) SetWindowTextW(g_hFilter, c.col[COL_PROC].c_str());
        break;
    }
    case IDM_FILTERREMOTE: {
        Conn c;
        if (GetSelected(c) && c.col[COL_RADDR] != L"*") SetWindowTextW(g_hFilter, c.col[COL_RADDR].c_str());
        break;
    }
    case IDM_OPENLOC:   OpenProcessLocation(); break;
    case IDM_CLOSECONN: CloseSelectedConnection(); break;
    case IDM_KILL:      KillSelected(); break;
    case IDM_PROPS: {
        Conn c;
        if (GetSelected(c)) ShowProperties(c);
        break;
    }
    }
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        Layout();
        RefreshConnections();
        SampleTraffic();
        SetTimer(h, TIMER_REFRESH, g_intervalMs, nullptr);
        SetTimer(h, TIMER_TRAFFIC, 1000, nullptr);
        SetFocus(g_hList);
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
        if (wp == TIMER_REFRESH) RefreshConnections();
        else if (wp == TIMER_TRAFFIC) {
            SampleTraffic();
            SampleApps();
            RebuildApps();
            if (g_paused) InvalidateRect(g_hList, nullptr, FALSE);
        }
        return 0;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_hInfo) {
            HDC dc = (HDC)wp;
            bool warn = g_tab == TAB_APPS && !g_elevated;
            SetTextColor(dc, warn ? K_ORANGE : K_DIM);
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
        KillTimer(h, TIMER_REFRESH);
        KillTimer(h, TIMER_TRAFFIC);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// Icono de la app: la imagen incrustada en el .exe (app.ico); si falta, el dibujado
static HICON LoadAppIcon(int size) {
    HICON h = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
    return h ? h : CreateAppIcon(size);
}
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);
    g_elevated = IsElevated();

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_hFont = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW bold = ncm.lfMessageFont;
    bold.lfWeight = FW_BOLD;
    g_hFontBold = CreateFontIndirectW(&bold);

    DarkInit();
    HICON iconBig = LoadAppIcon(GetSystemMetrics(SM_CXICON));
    HICON iconSmall = LoadAppIcon(GetSystemMetrics(SM_CXSMICON));

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(15, 17, 22));
    wc.lpszClassName = L"VerConexionesMain";
    wc.hIcon = iconBig;
    wc.hIconSm = iconSmall;
    RegisterClassExW(&wc);

    WNDCLASSEXW gc = {};
    gc.cbSize = sizeof(gc);
    gc.lpfnWndProc = GraphProc;
    gc.hInstance = hInst;
    gc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    gc.lpszClassName = L"VerConexionesGraph";
    RegisterClassExW(&gc);

    std::wstring title = L"VerConexiones \u2014 Monitor de conexiones de red";
    if (g_elevated) title += L"  [Administrador]";
    title += std::wstring(L"   \u00B7   ") + kCredit;

    int w = S(1180), ht = S(760);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    w = std::min(w, (int)(wa.right - wa.left));
    ht = std::min(ht, (int)(wa.bottom - wa.top));
    int x = wa.left + ((wa.right - wa.left) - w) / 2;
    int y = wa.top + ((wa.bottom - wa.top) - ht) / 2;

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                x, y, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    ACCEL acc[] = {
        { FVIRTKEY,            VK_F5,     IDM_REFRESH },
        { FVIRTKEY | FCONTROL, 'F',       IDM_FOCUSFILTER },
        { FVIRTKEY | FCONTROL, 'C',       IDM_COPYROW },
        { FVIRTKEY | FCONTROL, 'E',       IDM_EXPORT },
        { FVIRTKEY | FCONTROL, 'P',       IDM_PAUSE },
        { FVIRTKEY,            VK_ESCAPE, IDM_CLEARFILTER },
        { FVIRTKEY | FCONTROL, '1',       IDM_TAB1 },
        { FVIRTKEY | FCONTROL, '2',       IDM_TAB2 },
        { FVIRTKEY | FCONTROL, '3',       IDM_TAB3 },
    };
    g_hAccel = CreateAcceleratorTableW(acc, (int)(sizeof(acc) / sizeof(acc[0])));

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!TranslateAcceleratorW(hwnd, g_hAccel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    DestroyAcceleratorTable(g_hAccel);
    DeleteObject(g_hFont);
    DeleteObject(g_hFontBold);
    DestroyIcon(iconBig);
    DestroyIcon(iconSmall);
    return (int)msg.wParam;
}
