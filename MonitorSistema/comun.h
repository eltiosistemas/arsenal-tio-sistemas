// =====================================================================
//  comun.h - Cabeceras, globales y utilidades compartidas
// =====================================================================
#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601   // Windows 7 o superior
#endif
#ifndef WINVER
#define WINVER _WIN32_WINNT
#endif
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincrypt.h>
#include <iphlpapi.h>
#include <tcpestats.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <ole2.h>
#include <olectl.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <uxtheme.h>
#include <wbemidl.h>
#include <taskschd.h>
#include <wintrust.h>
#include <softpub.h>
#include <mscat.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <string>
#include <vector>
#include <deque>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <regex>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>

static const wchar_t* kCredit = L"Created by @tio.sistemas (TikTok)";

// Pestañas
enum { TAB_RESUMEN = 0, TAB_PROCESOS, TAB_DISCOS, TAB_RED, TAB_CONEX, TAB_AMENAZAS, NTABS };

// Mensajes que mandan los hilos de trabajo a la ventana principal
enum {
    WM_APP_DISKS = WM_APP + 1,   // lParam = DiskResult*
    WM_APP_SCANPROG,             // lParam = std::wstring*  (progreso del escaneo de amenazas)
    WM_APP_SCANDONE,             // lParam = ScanResult*
    WM_APP_DNS,                  // nombres DNS nuevos
    WM_APP_DEFSCAN,              // wParam = código de salida del escaneo de Defender
};

static HINSTANCE g_hInst;
static HWND  g_hWnd;
static HFONT g_hFont, g_hFontBold, g_hFontBig, g_hFontTitle, g_hFontSmall;
static double g_scale = 1.0;
static bool  g_elevated = false;

static int S(int v) { return (int)(v * g_scale + 0.5); }

// "Color por defecto" en las celdas (distinto de cualquier RGB real)
static const COLORREF CLR_DEF = 0xFE000000;

// ---------------------------------------------------------------------
//  Texto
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

static std::wstring TrimSpaces(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

static bool StartsWithI(const std::wstring& s, const std::wstring& p) {
    return s.size() >= p.size() && _wcsnicmp(s.c_str(), p.c_str(), p.size()) == 0;
}

static bool ContainsI(const std::wstring& s, const std::wstring& p) {
    return Lower(s).find(Lower(p)) != std::wstring::npos;
}

static bool EqualsI(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }

static std::wstring FormatBytes(double b) {
    const wchar_t* u[] = { L"B", L"KB", L"MB", L"GB", L"TB" };
    int i = 0;
    while (b >= 1024.0 && i < 4) { b /= 1024.0; ++i; }
    if (i == 0) return Fmt(L"%.0f B", b);
    if (b >= 100) return Fmt(L"%.0f %s", b, u[i]);
    return Fmt(L"%.1f %s", b, u[i]);
}

static std::wstring FormatGB(double b) { return Fmt(L"%.1f GB", b / (1024.0 * 1024.0 * 1024.0)); }

static std::wstring FormatRate(double bps) {
    if (bps < 1) return L"0 B/s";
    return FormatBytes(bps) + L"/s";
}

static std::wstring FormatMbps(double bps) {   // bytes/s → megabits/s
    double m = bps * 8.0 / (1024.0 * 1024.0);
    return m >= 10 ? Fmt(L"%.0f Mbps", m) : Fmt(L"%.2f Mbps", m);
}

static std::wstring FormatLinkSpeed(ULONG64 bitsPerSec) {
    if (bitsPerSec >= 1000000000ULL) return Fmt(L"%.1f Gbps", bitsPerSec / 1e9);
    if (bitsPerSec >= 1000000ULL) return Fmt(L"%.0f Mbps", bitsPerSec / 1e6);
    return Fmt(L"%.0f Kbps", bitsPerSec / 1e3);
}

static std::wstring FileNameOf(const std::wstring& p) {
    size_t k = p.find_last_of(L"\\/");
    return k == std::wstring::npos ? p : p.substr(k + 1);
}

static std::wstring DirOf(const std::wstring& p) {
    size_t k = p.find_last_of(L"\\/");
    return k == std::wstring::npos ? L"" : p.substr(0, k);
}

static std::wstring StripExe(const std::wstring& n) {
    if (n.size() > 4 && EqualsI(n.substr(n.size() - 4), L".exe")) return n.substr(0, n.size() - 4);
    return n;
}

static std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::string WToUtf8(const std::wstring& s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], n, nullptr, nullptr);
    return r;
}

static std::wstring ExpandEnv(const std::wstring& s) {
    wchar_t buf[4096];
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf, 4096);
    return (n && n <= 4096) ? std::wstring(buf) : s;
}

static std::wstring WinDir() {
    wchar_t b[MAX_PATH] = {};
    GetWindowsDirectoryW(b, MAX_PATH);
    return b;
}

// En la versiÃ³n de 32 bits sobre Windows de 64, Windows redirige System32 a
// SysWOW64. Sysnative es la ruta que deja ver el System32 real.
static bool IsWow64() {
    static int w = -1;
    if (w < 0) { BOOL b = FALSE; IsWow64Process(GetCurrentProcess(), &b); w = b ? 1 : 0; }
    return w == 1;
}
static std::wstring NativePath(const std::wstring& p) {
    if (!IsWow64()) return p;
    std::wstring s32 = WinDir() + L"\\System32";
    if (p.size() >= s32.size() && _wcsnicmp(p.c_str(), s32.c_str(), s32.size()) == 0 && (p.size() == s32.size() || p[s32.size()] == L'\\'))
        return WinDir() + L"\\Sysnative" + p.substr(s32.size());
    return p;
}
// %ProgramFiles% de 64 bits (en 32 bits %ProgramFiles% es "Program Files (x86)")
static std::wstring ProgramFiles64() {
    std::wstring p = ExpandEnv(L"%ProgramW6432%");
    if (p.empty() || p[0] == L'%') p = ExpandEnv(L"%ProgramFiles%");
    return p;
}
static bool FileExists(const std::wstring& p0) {
    std::wstring p = NativePath(p0);
    if (p.empty()) return false;
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::wstring ExeDir() {
    wchar_t b[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, b, MAX_PATH * 2);
    return DirOf(b);
}

static std::wstring ReadTextFile(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return L"";
    std::string data;
    char buf[8192];
    DWORD rd = 0;
    while (ReadFile(f, buf, sizeof(buf), &rd, nullptr) && rd) { data.append(buf, rd); if (data.size() > 8 * 1024 * 1024) break; }
    CloseHandle(f);
    if (data.size() >= 2 && (unsigned char)data[0] == 0xFF && (unsigned char)data[1] == 0xFE)
        return std::wstring((const wchar_t*)(data.data() + 2), (data.size() - 2) / 2);
    if (data.size() >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF)
        data.erase(0, 3);
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data.data(), (int)data.size(), nullptr, 0);
    if (n > 0) return Utf8ToW(data);
    n = MultiByteToWideChar(CP_ACP, 0, data.data(), (int)data.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_ACP, 0, data.data(), (int)data.size(), &w[0], n);
    return w;
}

static std::vector<std::wstring> SplitLines(const std::wstring& s) {
    std::vector<std::wstring> r;
    size_t a = 0;
    while (a <= s.size()) {
        size_t b = s.find(L'\n', a);
        if (b == std::wstring::npos) b = s.size();
        std::wstring l = s.substr(a, b - a);
        if (!l.empty() && l.back() == L'\r') l.pop_back();
        r.push_back(l);
        a = b + 1;
    }
    return r;
}

static std::wstring ReadRegStr(HKEY root, const wchar_t* path, const wchar_t* name, REGSAM extra = 0) {
    HKEY k;
    if (RegOpenKeyExW(root, path, 0, KEY_READ | extra, &k) != ERROR_SUCCESS) return L"";
    wchar_t buf[1024] = {};
    DWORD sz = sizeof(buf) - sizeof(wchar_t), type = 0;
    std::wstring r;
    if (RegQueryValueExW(k, name, nullptr, &type, (BYTE*)buf, &sz) == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ))
        r = buf;
    RegCloseKey(k);
    return r;
}

static std::wstring NowStamp(const wchar_t* fmt = L"%04d-%02d-%02d_%02d-%02d-%02d") {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return Fmt(fmt, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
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
//  Sistema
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

static std::wstring ProcessPathOf(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return L"";
    wchar_t buf[MAX_PATH * 2];
    DWORD len = MAX_PATH * 2;
    std::wstring r;
    if (QueryFullProcessImageNameW(h, 0, buf, &len)) r.assign(buf, len);
    CloseHandle(h);
    return r;
}

static void OpenInExplorer(const std::wstring& path) {
    if (path.empty()) return;
    std::wstring args = L"/select,\"" + path + L"\"";
    ShellExecuteW(g_hWnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

// ---------------------------------------------------------------------
//  WMI (Instrumental de administración de Windows)
// ---------------------------------------------------------------------
static const GUID kCLSID_WbemLocator = { 0x4590f811, 0x1d3a, 0x11d0, { 0x89, 0x1f, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24 } };
static const GUID kIID_IWbemLocator  = { 0xdc12a687, 0x737f, 0x11cf, { 0x88, 0x4d, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24 } };

struct Wmi {
    IWbemServices* svc = nullptr;
    Wmi() = default;
    Wmi(const Wmi&) = delete;
    Wmi& operator=(const Wmi&) = delete;
    ~Wmi() { if (svc) svc->Release(); }

    bool Open(const wchar_t* ns) {
        IWbemLocator* loc = nullptr;
        if (FAILED(CoCreateInstance(kCLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, kIID_IWbemLocator, (void**)&loc)) || !loc)
            return false;
        BSTR b = SysAllocString(ns);
        HRESULT hr = loc->ConnectServer(b, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc);
        SysFreeString(b);
        loc->Release();
        if (FAILED(hr) || !svc) { svc = nullptr; return false; }
        CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                          RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        return true;
    }

    // Llama fn(IWbemClassObject*) por cada resultado. Devuelve cuántos hubo (-1 = error).
    template <typename Fn>
    int Query(const wchar_t* q, Fn fn) {
        if (!svc) return -1;
        IEnumWbemClassObject* en = nullptr;
        BSTR lang = SysAllocString(L"WQL"), qq = SysAllocString(q);
        HRESULT hr = svc->ExecQuery(lang, qq, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en);
        SysFreeString(lang);
        SysFreeString(qq);
        if (FAILED(hr) || !en) return -1;
        CoSetProxyBlanket(en, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                          RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        int count = 0;
        for (;;) {
            IWbemClassObject* o = nullptr;
            ULONG n = 0;
            hr = en->Next(15000, 1, &o, &n);
            if (n == 0 || !o) break;
            fn(o);
            o->Release();
            ++count;
        }
        en->Release();
        return count;
    }
};

static std::wstring WStr(IWbemClassObject* o, const wchar_t* name) {
    VARIANT v;
    VariantInit(&v);
    if (FAILED(o->Get(name, 0, &v, nullptr, nullptr))) return L"";
    std::wstring r;
    if (v.vt == VT_BSTR) { if (v.bstrVal) r = v.bstrVal; }
    else if (v.vt != VT_NULL && v.vt != VT_EMPTY && !(v.vt & VT_ARRAY)) {
        VARIANT s;
        VariantInit(&s);
        if (SUCCEEDED(VariantChangeType(&s, &v, 0, VT_BSTR)) && s.bstrVal) r = s.bstrVal;
        VariantClear(&s);
    }
    VariantClear(&v);
    return r;
}

static double WNum(IWbemClassObject* o, const wchar_t* name, double def = -1) {
    VARIANT v;
    VariantInit(&v);
    if (FAILED(o->Get(name, 0, &v, nullptr, nullptr))) return def;
    double r = def;
    if (v.vt == VT_BSTR) { if (v.bstrVal && *v.bstrVal) r = wcstod(v.bstrVal, nullptr); }
    else if (v.vt == VT_BOOL) r = v.boolVal ? 1 : 0;
    else if (v.vt != VT_NULL && v.vt != VT_EMPTY && !(v.vt & VT_ARRAY)) {
        VARIANT s;
        VariantInit(&s);
        if (SUCCEEDED(VariantChangeType(&s, &v, 0, VT_R8))) r = s.dblVal;
        VariantClear(&s);
    }
    VariantClear(&v);
    return r;
}

static bool WBool(IWbemClassObject* o, const wchar_t* name) { return WNum(o, name, 0) != 0; }

static std::vector<std::wstring> WStrArr(IWbemClassObject* o, const wchar_t* name) {
    std::vector<std::wstring> r;
    VARIANT v;
    VariantInit(&v);
    if (FAILED(o->Get(name, 0, &v, nullptr, nullptr))) return r;
    if ((v.vt & VT_ARRAY) && v.parray) {
        LONG lo = 0, hi = -1;
        SafeArrayGetLBound(v.parray, 1, &lo);
        SafeArrayGetUBound(v.parray, 1, &hi);
        VARTYPE vt = VT_EMPTY;
        SafeArrayGetVartype(v.parray, &vt);
        for (LONG i = lo; i <= hi; ++i) {
            if (vt == VT_BSTR) {
                BSTR b = nullptr;
                if (SUCCEEDED(SafeArrayGetElement(v.parray, &i, &b)) && b) { r.push_back(b); SysFreeString(b); }
            } else {
                LONG x = 0;
                if (SUCCEEDED(SafeArrayGetElement(v.parray, &i, &x))) r.push_back(Fmt(L"%ld", vt == VT_I2 || vt == VT_UI2 ? (LONG)(USHORT)x : x));
            }
        }
    } else if (v.vt == VT_BSTR && v.bstrVal) r.push_back(v.bstrVal);
    VariantClear(&v);
    return r;
}

// Fecha CIM "yyyymmddHHMMSS.mmmmmm+UUU" → FILETIME (UTC). false si no se pudo.
static bool ParseCimDate(const std::wstring& s, FILETIME& out) {
    if (s.size() < 14) return false;
    SYSTEMTIME st = {};
    st.wYear = (WORD)_wtoi(s.substr(0, 4).c_str());
    st.wMonth = (WORD)_wtoi(s.substr(4, 2).c_str());
    st.wDay = (WORD)_wtoi(s.substr(6, 2).c_str());
    st.wHour = (WORD)_wtoi(s.substr(8, 2).c_str());
    st.wMinute = (WORD)_wtoi(s.substr(10, 2).c_str());
    st.wSecond = (WORD)_wtoi(s.substr(12, 2).c_str());
    if (st.wYear < 1990 || !SystemTimeToFileTime(&st, &out)) return false;
    if (s.size() >= 25) {   // desplazamiento en minutos respecto de UTC
        int off = _wtoi(s.substr(22, 3).c_str());
        if (s[21] == L'-') off = -off;
        ULARGE_INTEGER u;
        u.LowPart = out.dwLowDateTime;
        u.HighPart = out.dwHighDateTime;
        u.QuadPart -= (LONGLONG)off * 60LL * 10000000LL;
        out.dwLowDateTime = u.LowPart;
        out.dwHighDateTime = u.HighPart;
    }
    return true;
}

static double DaysSince(const FILETIME& ft) {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER a, b;
    a.LowPart = ft.dwLowDateTime; a.HighPart = ft.dwHighDateTime;
    b.LowPart = now.dwLowDateTime; b.HighPart = now.dwHighDateTime;
    return ((double)b.QuadPart - (double)a.QuadPart) / (10000000.0 * 86400.0);
}

static std::wstring FileTimeLocalText(const FILETIME& ft, const wchar_t* fmt = L"%02d/%02d %02d:%02d") {
    FILETIME lf;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&ft, &lf);
    FileTimeToSystemTime(&lf, &st);
    return Fmt(fmt, st.wDay, st.wMonth, st.wHour, st.wMinute);
}

// Hilo con COM (multihilo) inicializado
struct ComThread {
    bool ok;
    ComThread() { ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
    ~ComThread() { if (ok) CoUninitialize(); }
};
