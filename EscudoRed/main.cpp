// =====================================================================
//  EscudoRed - Firewall gráfico en tiempo real para Windows
//  Created by @tio.sistemas (TikTok)
//
//  - Conexiones en vivo (TCP/UDP, IPv4/IPv6): salientes, entrantes y puertos
//    abiertos, con programa, servicio, host remoto y duración.
//  - Bloqueo con un clic: programa (todo / salida / entrada), IP remota,
//    puerto local o remoto. Corta al momento las conexiones que ya estaban abiertas.
//  - Modo pánico: corta todo menos 127.0.0.1.
//  - Registro de cada intento bloqueado (eventos de WFP) y de cada conexión nueva.
//
//  Motor: Windows Filtering Platform (ver wfp.h). Requiere administrador.
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "tabla.h"
#include "wfp.h"

// ---------------------------------------------------------------------
//  Identificadores
// ---------------------------------------------------------------------
enum {
    IDC_FILTER = 101, IDC_LBLFILTER, IDC_VIEW, IDC_ACTVIEW, IDC_HIDELOCAL, IDC_DNS, IDC_PAUSE,
    IDC_BLOCKBTN, IDC_PANIC, IDC_SAVE, IDC_TAB, IDC_INFO, IDC_DASH, IDC_STATUS,
    IDC_LIST0 = 200,
};
enum {
    IDM_REFRESH = 1000, IDM_FOCUSFILTER, IDM_COPYROW, IDM_SAVE, IDM_CLEARFILTER,
    IDM_TAB1, IDM_TAB2, IDM_TAB3, IDM_TAB4,
    IDM_BLK_ALL, IDM_BLK_OUT, IDM_BLK_IN, IDM_BLK_IP, IDM_BLK_LPORT, IDM_BLK_RPORT, IDM_CUT,
    IDM_UNBLOCK_PROG, IDM_UNBLOCK_IP, IDM_DEL_RULE, IDM_FILTERPROG, IDM_SHOWCONNS,
    IDM_OPENLOC, IDM_FILEPROPS, IDM_COPYPATH, IDM_COPYIP, IDM_WHOIS,
    IDM_ADD_EXE, IDM_ADD_IP, IDM_ADD_PORTIN, IDM_ADD_PORTOUT, IDM_CLEAR_RULES, IDM_OPEN_RULESFILE,
    IDM_TRAY_SHOW, IDM_TRAY_PANIC, IDM_TRAY_EXIT, IDM_ENABLE_LOG,
    IDM_UNBLOCK_RULE0 = 1500,   // + índice: quitar una regla concreta desde el menú
};
enum { TIMER_TICK = 1, TIMER_FAST = 2 };
static const int HIST_N = 120;

static HWND g_hTab, g_hInfo, g_hDash, g_hStatus, g_hFilter, g_hLblFilter, g_hView, g_hActView;
static HWND g_hHideLocal, g_hDns, g_hPause, g_hBlockBtn, g_hPanic, g_hSave;
static HFONT g_hFontBig, g_hFontTitle;
static HACCEL g_hAccel;
static int g_tab = TAB_CONEX;
static int g_tick = 0;

static const wchar_t* kTabNames[NTABS] = {
    L"  Conexiones en vivo  (Ctrl+1)  ", L"  Programas  (Ctrl+2)  ",
    L"  Reglas de bloqueo  (Ctrl+3)  ", L"  Actividad y bloqueos  (Ctrl+4)  ",
};

// ---------------------------------------------------------------------
//  Dibujo: utilidades
// ---------------------------------------------------------------------
static void FillAlpha(HDC dc, const RECT& r, COLORREF c, BYTE a) {
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 1;
    bi.bmiHeader.biHeight = 1;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!b) return;
    *(DWORD*)bits = ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | GetBValue(c);
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ o = SelectObject(m, b);
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, a, 0 };
    AlphaBlend(dc, r.left, r.top, w, h, m, 0, 0, 1, 1, bf);
    SelectObject(m, o);
    DeleteDC(m);
    DeleteObject(b);
}

static void FillSolid(HDC dc, const RECT& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void Frame(HDC dc, const RECT& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FrameRect(dc, &r, b);
    DeleteObject(b);
}

static int TextAt(HDC dc, int x, int y, const std::wstring& s, COLORREF col, HFONT f) {
    SelectObject(dc, f);
    SetTextColor(dc, col);
    TextOutW(dc, x, y, s.c_str(), (int)s.size());
    SIZE sz = {};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    return sz.cx;
}

static int FontH(HDC dc, HFONT f) {
    SelectObject(dc, f);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    return tm.tmHeight;
}

static void TextIn(HDC dc, RECT r, const std::wstring& s, COLORREF col, HFONT f, UINT fmt = DT_LEFT) {
    SelectObject(dc, f);
    SetTextColor(dc, col);
    DrawTextW(dc, s.c_str(), -1, &r, fmt | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}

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

// Gráfica de historial (120 s): serie a rellena + serie b opcional
static void DrawGraph(HDC dc, RECT r, const std::deque<double>& a, const std::deque<double>* b, double maxV,
                      COLORREF ca, COLORREF fill, COLORREF cb) {
    if (r.right - r.left < 20 || r.bottom - r.top < 12) return;
    FillAlpha(dc, r, RGB(6, 8, 12), 170);
    HPEN grid = CreatePen(PS_SOLID, 1, RGB(38, 46, 60));
    HGDIOBJ op = SelectObject(dc, grid);
    for (int k = 1; k < 3; ++k) {
        int y = r.top + (r.bottom - r.top) * k / 3;
        MoveToEx(dc, r.left, y, nullptr);
        LineTo(dc, r.right, y);
    }
    int n = (int)a.size();
    std::vector<POINT> pa(n + 2), pb(n);
    for (int i = 0; i < n; ++i) {
        int x = r.left + (int)((double)(r.right - r.left - 1) * i / std::max(1, n - 1));
        pa[i] = { x, r.bottom - 1 - (int)((r.bottom - r.top - 2) * std::min(1.0, a[i] / maxV)) };
        if (b) pb[i] = { x, r.bottom - 1 - (int)((r.bottom - r.top - 2) * std::min(1.0, (*b)[i] / maxV)) };
    }
    pa[n] = { r.right - 1, r.bottom - 1 };
    pa[n + 1] = { r.left, r.bottom - 1 };
    HBRUSH fb = CreateSolidBrush(fill);
    HGDIOBJ ob = SelectObject(dc, fb);
    SelectObject(dc, GetStockObject(NULL_PEN));
    Polygon(dc, pa.data(), n + 2);
    SelectObject(dc, ob);
    DeleteObject(fb);
    HPEN pA = CreatePen(PS_SOLID, std::max(1, S(2)), ca);
    SelectObject(dc, pA);
    Polyline(dc, pa.data(), n);
    HPEN pB = nullptr;
    if (b) {
        pB = CreatePen(PS_SOLID, std::max(1, S(2)), cb);
        SelectObject(dc, pB);
        Polyline(dc, pb.data(), n);
    }
    SelectObject(dc, op);
    DeleteObject(grid);
    DeleteObject(pA);
    if (pB) DeleteObject(pB);
    Frame(dc, r, RGB(44, 52, 66));
}

// Tarjeta translúcida con título; devuelve el área de contenido
static RECT Card(HDC dc, const RECT& r, const std::wstring& title, COLORREF tcol = K_ACCENT) {
    FillAlpha(dc, r, RGB(10, 12, 18), 210);
    Frame(dc, r, RGB(52, 60, 78));
    RECT accent = { r.left, r.top, r.left + S(3), r.bottom };
    FillSolid(dc, accent, tcol);
    TextAt(dc, r.left + S(12), r.top + S(7), title, tcol, g_hFontBold);
    RECT c = { r.left + S(12), r.top + S(7) + FontH(dc, g_hFontBold) + S(2), r.right - S(10), r.bottom - S(6) };
    return c;
}

// ---------------------------------------------------------------------
//  Utilidades de red
// ---------------------------------------------------------------------
static bool IsLoopbackText(const std::wstring& ip) {
    return StartsWithI(ip, L"127.") || ip == L"::1" || StartsWithI(ip, L"::ffff:127.");
}

static bool IsAnyText(const std::wstring& ip) { return ip == L"0.0.0.0" || ip == L"::"; }

static bool IsPrivateText(const std::wstring& ip) {
    if (ip.empty() || IsLoopbackText(ip) || IsAnyText(ip)) return true;
    int fam;
    BYTE b[16];
    if (!ParseIp(ip, fam, b)) return true;
    if (fam == AF_INET) {
        return b[0] == 10 || (b[0] == 172 && (b[1] & 0xF0) == 16) || (b[0] == 192 && b[1] == 168) ||
               (b[0] == 169 && b[1] == 254) || b[0] == 0 || b[0] >= 224 || (b[0] == 100 && (b[1] & 0xC0) == 64);
    }
    return (b[0] == 0xFE && (b[1] & 0xC0) == 0x80) || (b[0] & 0xFE) == 0xFC || b[0] == 0xFF;
}

static const wchar_t* PortName(USHORT p, int proto) {
    switch (p) {
    case 20: case 21: return L"ftp";
    case 22: return L"ssh";
    case 23: return L"telnet";
    case 25: return L"smtp";
    case 53: return L"dns";
    case 67: case 68: return L"dhcp";
    case 80: return L"http";
    case 110: return L"pop3";
    case 123: return L"ntp";
    case 135: return L"rpc";
    case 137: return L"netbios-ns";
    case 138: return L"netbios-dgm";
    case 139: return L"netbios";
    case 143: return L"imap";
    case 161: return L"snmp";
    case 389: return L"ldap";
    case 443: return proto == 17 ? L"quic" : L"https";
    case 445: return L"smb";
    case 465: case 587: return L"smtp-tls";
    case 500: case 4500: return L"ipsec";
    case 993: return L"imaps";
    case 995: return L"pop3s";
    case 1194: return L"openvpn";
    case 1433: return L"sql server";
    case 1900: return L"ssdp/upnp";
    case 3306: return L"mysql";
    case 3389: return L"escritorio remoto";
    case 3478: case 3479: return L"stun";
    case 5040: return L"cdp";
    case 5050: return L"yahoo";
    case 5353: return L"mdns";
    case 5355: return L"llmnr";
    case 5357: return L"wsd";
    case 5432: return L"postgres";
    case 5900: return L"vnc";
    case 7680: return L"entrega optimizada";
    case 8080: return L"http-alt";
    case 8443: return L"https-alt";
    case 27017: return L"mongodb";
    case 51820: return L"wireguard";
    }
    return nullptr;
}

static std::wstring PortText(USHORT p, int proto) {
    if (!p) return L"";
    const wchar_t* n = PortName(p, proto);
    return n ? Fmt(L"%u (%s)", p, n) : Fmt(L"%u", p);
}

static std::wstring EndpointText(const std::wstring& ip, USHORT port) {
    if (ip.empty()) return L"";
    if (ip.find(L':') != std::wstring::npos) return L"[" + ip + L"]:" + Fmt(L"%u", port);
    return ip + Fmt(L":%u", port);
}

static std::wstring DurationText(ULONGLONG ms) {
    ULONGLONG s = ms / 1000;
    if (s < 60) return Fmt(L"%llu s", s);
    if (s < 3600) return Fmt(L"%llu min %02llu s", s / 60, s % 60);
    return Fmt(L"%llu h %02llu min", s / 3600, (s / 60) % 60);
}

static const wchar_t* TcpStateText(DWORD s) {
    switch (s) {
    case MIB_TCP_STATE_CLOSED: return L"Cerrada";
    case MIB_TCP_STATE_LISTEN: return L"Escuchando";
    case MIB_TCP_STATE_SYN_SENT: return L"Conectando...";
    case MIB_TCP_STATE_SYN_RCVD: return L"Aceptando...";
    case MIB_TCP_STATE_ESTAB: return L"Establecida";
    case MIB_TCP_STATE_FIN_WAIT1: case MIB_TCP_STATE_FIN_WAIT2: return L"Cerr\u00e1ndose";
    case MIB_TCP_STATE_CLOSE_WAIT: return L"Esperando cierre";
    case MIB_TCP_STATE_CLOSING: case MIB_TCP_STATE_LAST_ACK: return L"Cerr\u00e1ndose";
    case MIB_TCP_STATE_TIME_WAIT: return L"Cerrada (espera)";
    }
    return L"?";
}

// ---------------------------------------------------------------------
//  DNS inverso en segundo plano (IP pública -> nombre)
// ---------------------------------------------------------------------
static CRITICAL_SECTION g_dnsLock;
static HANDLE g_dnsEvent;
static std::unordered_map<std::wstring, std::wstring> g_dnsCache;
static std::deque<std::wstring> g_dnsQueue;
static bool g_resolveDns = true;

static DWORD WINAPI DnsThread(void*) {
    for (;;) {
        WaitForSingleObject(g_dnsEvent, INFINITE);
        for (;;) {
            std::wstring ip;
            EnterCriticalSection(&g_dnsLock);
            if (!g_dnsQueue.empty()) { ip = g_dnsQueue.front(); g_dnsQueue.pop_front(); }
            else ResetEvent(g_dnsEvent);
            LeaveCriticalSection(&g_dnsLock);
            if (ip.empty()) break;
            sockaddr_storage ss = {};
            int len = 0, fam;
            BYTE b[16];
            if (!ParseIp(ip, fam, b)) continue;
            if (fam == AF_INET) {
                auto* s4 = (sockaddr_in*)&ss;
                s4->sin_family = AF_INET;
                memcpy(&s4->sin_addr, b, 4);
                len = sizeof(sockaddr_in);
            } else {
                auto* s6 = (sockaddr_in6*)&ss;
                s6->sin6_family = AF_INET6;
                memcpy(&s6->sin6_addr, b, 16);
                len = sizeof(sockaddr_in6);
            }
            wchar_t host[NI_MAXHOST] = {};
            std::wstring name = L"(sin nombre)";
            if (GetNameInfoW((sockaddr*)&ss, len, host, NI_MAXHOST, nullptr, 0, NI_NAMEREQD) == 0) name = host;
            EnterCriticalSection(&g_dnsLock);
            g_dnsCache[ip] = name;
            LeaveCriticalSection(&g_dnsLock);
            PostMessageW(g_hWnd, WM_APP_DNS, 0, 0);
        }
    }
    return 0;
}

static std::wstring HostOf(const std::wstring& ip) {
    if (ip.empty() || IsAnyText(ip)) return L"";
    if (IsLoopbackText(ip)) return L"este equipo";
    if (IsPrivateText(ip)) return L"red local";
    if (!g_resolveDns) return L"";
    std::wstring r;
    EnterCriticalSection(&g_dnsLock);
    auto it = g_dnsCache.find(ip);
    if (it != g_dnsCache.end()) r = it->second;
    else {
        g_dnsCache[ip] = L"\u2026";
        g_dnsQueue.push_back(ip);
        SetEvent(g_dnsEvent);
        r = L"\u2026";
    }
    LeaveCriticalSection(&g_dnsLock);
    return r;
}

// ---------------------------------------------------------------------
//  Procesos: nombre, ruta, servicios (svchost) y fabricante
// ---------------------------------------------------------------------
struct ProcInfo { std::wstring name, path; };
static std::unordered_map<DWORD, ProcInfo> g_procs;
static std::unordered_map<DWORD, std::wstring> g_svcOfPid;
static std::unordered_map<std::wstring, std::wstring> g_company;   // ruta en minúsculas -> fabricante

static void SampleProcesses() {
    std::unordered_map<DWORD, std::wstring> names;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe = { sizeof(pe) };
        if (Process32FirstW(snap, &pe))
            do names[pe.th32ProcessID] = pe.szExeFile;
            while (Process32NextW(snap, &pe));
        CloseHandle(snap);
    }
    for (auto it = g_procs.begin(); it != g_procs.end();) {
        auto n = names.find(it->first);
        if (n == names.end() || !EqualsI(n->second, it->second.name)) it = g_procs.erase(it);
        else ++it;
    }
    for (auto& n : names) {
        if (g_procs.count(n.first)) continue;
        ProcInfo pi;
        pi.name = n.second;
        if (n.first == 0) pi.name = L"Sistema (inactivo)";
        else if (n.first == 4) pi.name = L"System";
        else pi.path = ProcessPathOf(n.first);
        g_procs[n.first] = pi;
    }
}

static void SampleServices() {
    g_svcOfPid.clear();
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
    if (!scm) return;
    DWORD need = 0, count = 0, resume = 0;
    EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, nullptr, 0, &need, &count, &resume, nullptr);
    std::vector<BYTE> buf(need + 4096);
    resume = 0;
    if (EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, buf.data(), (DWORD)buf.size(),
                              &need, &count, &resume, nullptr)) {
        auto* s = (ENUM_SERVICE_STATUS_PROCESSW*)buf.data();
        for (DWORD i = 0; i < count; ++i) {
            DWORD pid = s[i].ServiceStatusProcess.dwProcessId;
            if (!pid) continue;
            std::wstring& v = g_svcOfPid[pid];
            if (!v.empty()) v += L", ";
            v += s[i].lpServiceName;
        }
    }
    CloseServiceHandle(scm);
}

static std::wstring CompanyOf(const std::wstring& path0) {
    const std::wstring path = NativePath(path0);
    if (path.empty()) return L"";
    std::wstring k = Lower(path);
    auto it = g_company.find(k);
    if (it != g_company.end()) return it->second;
    std::wstring r;
    DWORD h = 0, sz = GetFileVersionInfoSizeW(path.c_str(), &h);
    if (sz) {
        std::vector<BYTE> d(sz);
        if (GetFileVersionInfoW(path.c_str(), 0, sz, d.data())) {
            struct LC { WORD lang, cp; } *tr = nullptr;
            UINT n = 0;
            std::vector<std::wstring> keys;
            if (VerQueryValueW(d.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &n) && n >= sizeof(LC))
                keys.push_back(Fmt(L"\\StringFileInfo\\%04x%04x\\CompanyName", tr[0].lang, tr[0].cp));
            keys.push_back(L"\\StringFileInfo\\040904b0\\CompanyName");
            keys.push_back(L"\\StringFileInfo\\040904e4\\CompanyName");
            for (auto& key : keys) {
                wchar_t* v = nullptr;
                UINT vl = 0;
                if (VerQueryValueW(d.data(), key.c_str(), (void**)&v, &vl) && v && vl > 1) { r = TrimSpaces(v); break; }
            }
        }
    }
    g_company[k] = r;
    return r;
}

// ---------------------------------------------------------------------
//  Conexiones
// ---------------------------------------------------------------------
enum { D_OUT = 0, D_IN, D_LISTEN };

struct Conn {
    int proto = 6, fam = AF_INET, dir = D_OUT;
    std::wstring lip, rip;
    USHORT lport = 0, rport = 0;
    DWORD state = 0, pid = 0;
    DWORD l4 = 0, r4 = 0, lpRaw = 0, rpRaw = 0;   // para cortar (SetTcpEntry, solo IPv4)
    ULONGLONG first = 0, gone = 0;
    std::wstring key;
};

struct Prog {
    std::wstring path, name;
    int out = 0, in = 0, listen = 0;
    std::set<std::wstring> remotes;
    std::set<std::wstring> ports;
    int hits = 0;
    std::wstring firstSeen;
    ULONGLONG lastActive = 0;
};

static std::unordered_map<std::wstring, Conn> g_conns;
static std::map<std::wstring, Prog> g_progs;     // clave: ruta en minúsculas (o nombre si no hay ruta)
static bool g_firstSample = true;
static int g_nOut = 0, g_nIn = 0, g_nListen = 0, g_nExposed = 0, g_nRemote = 0;

// Historiales para el panel
static std::deque<double> g_hDown(HIST_N, 0.0), g_hUp(HIST_N, 0.0), g_hBlk(HIST_N, 0.0);
static ULONG64 g_lastIn = 0, g_lastOut = 0;
static ULONGLONG g_lastNetTick = 0;
static double g_downNow = 0, g_upNow = 0;

// Bloqueos
static int g_blockTotal = 0, g_blockSec = 0, g_sysDrops = 0;
static std::wstring g_lastBlock;
static ULONGLONG g_lastBlockTick = 0;
static std::wstring g_msg;   // último mensaje de acción (barra de estado)
static ULONGLONG g_lastBalloon = 0;
static bool g_winFwOn = false;

// ---------------------------------------------------------------------
//  Registro de actividad
// ---------------------------------------------------------------------
enum { A_BLOCK = 0, A_SYS, A_OUT, A_IN, A_LISTEN, A_RULE, A_NEWPROG, A_CUT };
struct Act {
    int kind;
    std::wstring time, ev, prog, proto, src, dst, detail, path, rip;
    COLORREF col;
};
static std::deque<Act> g_act;
static bool g_actDirty = false;
static const size_t kMaxAct = 5000;

static std::wstring TimeNow() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return Fmt(L"%02d:%02d:%02d", t.wHour, t.wMinute, t.wSecond);
}

static void Log(int kind, const std::wstring& ev, COLORREF col, const std::wstring& prog = L"", const std::wstring& proto = L"",
                const std::wstring& src = L"", const std::wstring& dst = L"", const std::wstring& detail = L"",
                const std::wstring& path = L"", const std::wstring& rip = L"", const std::wstring& when = L"") {
    Act a;
    a.kind = kind;
    a.time = when.empty() ? TimeNow() : when;
    a.ev = ev;
    a.col = col;
    a.prog = prog;
    a.proto = proto;
    a.src = src;
    a.dst = dst;
    a.detail = detail;
    a.path = path;
    a.rip = rip;
    g_act.push_front(a);
    while (g_act.size() > kMaxAct) g_act.pop_back();
    g_actDirty = true;
}

static void SetMsg(const std::wstring& m) {
    g_msg = TimeNow() + L"  " + m;
}

// ---------------------------------------------------------------------
//  Reglas aplicadas a conexiones / programas
// ---------------------------------------------------------------------
static std::wstring ProgKey(const std::wstring& path, const std::wstring& name) {
    return path.empty() ? L"*" + Lower(name) : Lower(path);
}

static std::wstring RulesOnProg(const std::wstring& path) {
    if (path.empty()) return L"";
    bool all = false, out = false, in = false;
    for (auto& r : g_rules)
        if (RuleIsProg(r.type) && r.error.empty() && EqualsI(r.target, path)) {
            if (r.type == RT_PROG_ALL) all = true;
            if (r.type == RT_PROG_OUT) out = true;
            if (r.type == RT_PROG_IN) in = true;
        }
    if (all || (out && in)) return L"\u26D4 BLOQUEADO";
    if (out) return L"\u26D4 Salida bloqueada";
    if (in) return L"\u26D4 Entrada bloqueada";
    return L"";
}

static std::wstring RulesOnConn(const Conn& c, const std::wstring& path) {
    if (g_panic && !IsLoopbackText(c.rip) && !(c.dir == D_LISTEN && IsLoopbackText(c.lip))) return L"\u26D4 modo p\u00e1nico";
    for (auto& r : g_rules) {
        if (!r.error.empty()) continue;
        switch (r.type) {
        case RT_PROG_ALL: if (EqualsI(r.target, path)) return L"\u26D4 programa bloqueado"; break;
        case RT_PROG_OUT: if (c.dir == D_OUT && EqualsI(r.target, path)) return L"\u26D4 salida bloqueada"; break;
        case RT_PROG_IN:  if (c.dir != D_OUT && EqualsI(r.target, path)) return L"\u26D4 entrada bloqueada"; break;
        case RT_IP:       if (!c.rip.empty() && EqualsI(r.target, c.rip)) return L"\u26D4 IP bloqueada"; break;
        case RT_PORT_IN:  if (c.dir != D_OUT && _wtoi(r.target.c_str()) == c.lport) return L"\u26D4 puerto bloqueado"; break;
        case RT_PORT_OUT: if (c.dir == D_OUT && _wtoi(r.target.c_str()) == c.rport) return L"\u26D4 puerto bloqueado"; break;
        }
    }
    return L"";
}

// ---------------------------------------------------------------------
//  Muestreo
// ---------------------------------------------------------------------
template <class F>
static bool GetTable(F fn, std::vector<BYTE>& buf) {
    DWORD sz = (DWORD)buf.size();
    for (int tries = 0; tries < 4; ++tries) {
        if (buf.size() < sz) buf.resize(sz + 8192);
        sz = (DWORD)buf.size();
        DWORD e = fn(buf.data(), &sz);
        if (e == NO_ERROR) return true;
        if (e != ERROR_INSUFFICIENT_BUFFER) return false;
    }
    return false;
}

static const ProcInfo* ProcOf(DWORD pid) {
    auto it = g_procs.find(pid);
    return it == g_procs.end() ? nullptr : &it->second;
}

static std::wstring ProcName(DWORD pid) {
    const ProcInfo* p = ProcOf(pid);
    return p ? p->name : Fmt(L"PID %u", pid);
}

static std::wstring ProcPath(DWORD pid) {
    const ProcInfo* p = ProcOf(pid);
    return p ? p->path : L"";
}

static void SampleConns() {
    ULONGLONG now = GetTickCount64();
    std::vector<Conn> cur;
    cur.reserve(512);
    static std::vector<BYTE> buf(64 * 1024);
    std::set<std::pair<int, USHORT>> listenTcp;   // (familia, puerto)

    if (GetTable([](BYTE* b, DWORD* s) { return GetExtendedTcpTable(b, s, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0); }, buf)) {
        auto* t = (MIB_TCPTABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            auto& r = t->table[i];
            if (r.dwState == MIB_TCP_STATE_TIME_WAIT || r.dwOwningPid == 0) continue;
            Conn c;
            c.proto = 6;
            c.fam = AF_INET;
            c.lip = Ip4Text(r.dwLocalAddr);
            c.lport = ntohs((u_short)r.dwLocalPort);
            c.state = r.dwState;
            c.pid = r.dwOwningPid;
            c.l4 = r.dwLocalAddr;
            c.lpRaw = r.dwLocalPort;
            if (r.dwState != MIB_TCP_STATE_LISTEN) {
                c.rip = Ip4Text(r.dwRemoteAddr);
                c.rport = ntohs((u_short)r.dwRemotePort);
                c.r4 = r.dwRemoteAddr;
                c.rpRaw = r.dwRemotePort;
            } else listenTcp.insert({ AF_INET, c.lport });
            cur.push_back(c);
        }
    }
    if (GetTable([](BYTE* b, DWORD* s) { return GetExtendedTcpTable(b, s, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0); }, buf)) {
        auto* t = (MIB_TCP6TABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            auto& r = t->table[i];
            if (r.dwState == MIB_TCP_STATE_TIME_WAIT || r.dwOwningPid == 0) continue;
            Conn c;
            c.proto = 6;
            c.fam = AF_INET6;
            c.lip = Ip6Text(r.ucLocalAddr);
            c.lport = ntohs((u_short)r.dwLocalPort);
            c.state = r.dwState;
            c.pid = r.dwOwningPid;
            if (r.dwState != MIB_TCP_STATE_LISTEN) {
                c.rip = Ip6Text(r.ucRemoteAddr);
                c.rport = ntohs((u_short)r.dwRemotePort);
            } else listenTcp.insert({ AF_INET6, c.lport });
            cur.push_back(c);
        }
    }
    if (GetTable([](BYTE* b, DWORD* s) { return GetExtendedUdpTable(b, s, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0); }, buf)) {
        auto* t = (MIB_UDPTABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            Conn c;
            c.proto = 17;
            c.fam = AF_INET;
            c.lip = Ip4Text(t->table[i].dwLocalAddr);
            c.lport = ntohs((u_short)t->table[i].dwLocalPort);
            c.pid = t->table[i].dwOwningPid;
            cur.push_back(c);
        }
    }
    if (GetTable([](BYTE* b, DWORD* s) { return GetExtendedUdpTable(b, s, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0); }, buf)) {
        auto* t = (MIB_UDP6TABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            Conn c;
            c.proto = 17;
            c.fam = AF_INET6;
            c.lip = Ip6Text(t->table[i].ucLocalAddr);
            c.lport = ntohs((u_short)t->table[i].dwLocalPort);
            c.pid = t->table[i].dwOwningPid;
            cur.push_back(c);
        }
    }

    for (auto& p : g_progs) { p.second.out = p.second.in = p.second.listen = 0; p.second.remotes.clear(); p.second.ports.clear(); }
    g_nOut = g_nIn = g_nListen = g_nExposed = 0;
    std::set<std::wstring> remotes;
    std::unordered_set<std::wstring> seen;

    for (auto& c : cur) {
        if (c.proto == 17 || c.state == MIB_TCP_STATE_LISTEN) c.dir = D_LISTEN;
        else if (c.state == MIB_TCP_STATE_SYN_RCVD || listenTcp.count({ c.fam, c.lport })) c.dir = D_IN;
        else c.dir = D_OUT;
        c.key = Fmt(L"%d|%s|%u|%s|%u|%u", c.proto, c.lip.c_str(), c.lport, c.rip.c_str(), c.rport, c.pid);
        seen.insert(c.key);

        auto it = g_conns.find(c.key);
        bool isNew = it == g_conns.end() || it->second.gone;
        c.first = (it != g_conns.end() && !it->second.gone) ? it->second.first : now;

        std::wstring path = ProcPath(c.pid), name = ProcName(c.pid);
        std::wstring pk = ProgKey(path, name);
        auto pit = g_progs.find(pk);
        bool newProg = pit == g_progs.end();
        Prog& p = g_progs[pk];
        if (newProg) { p.path = path; p.name = name; p.firstSeen = TimeNow(); }
        bool loop = IsLoopbackText(c.rip) || (c.dir == D_LISTEN && IsLoopbackText(c.lip));
        bool exposed = c.dir == D_LISTEN && !IsLoopbackText(c.lip);
        if (c.dir == D_OUT) { p.out++; if (!loop) { g_nOut++; p.remotes.insert(c.rip); remotes.insert(c.rip); } }
        else if (c.dir == D_IN) { p.in++; if (!loop) { g_nIn++; p.remotes.insert(c.rip); remotes.insert(c.rip); } }
        else {
            p.listen++;
            if (exposed && (c.proto == 6 || c.lport < 49152)) {
                p.ports.insert(Fmt(L"%u%s", c.lport, c.proto == 17 ? L"/udp" : L""));
                g_nListen++;
                if (IsAnyText(c.lip)) g_nExposed++;
            }
        }
        if (!loop && c.dir != D_LISTEN) p.lastActive = now;

        if (isNew && !g_firstSample && !loop) {
            std::wstring proto = c.proto == 6 ? L"TCP" : L"UDP";
            if (newProg && c.dir != D_LISTEN)
                Log(A_NEWPROG, L"\u2605 Programa nuevo en la red", K_MAGENTA, name, proto, EndpointText(c.lip, c.lport),
                    EndpointText(c.rip, c.rport), L"es la primera vez que se conecta desde que abriste EscudoRed", path, c.rip);
            if (c.dir == D_OUT && c.proto == 6)
                Log(A_OUT, L"\u25B2 Nueva salida", K_BLUE, name, proto, EndpointText(c.lip, c.lport), EndpointText(c.rip, c.rport),
                    PortText(c.rport, 6), path, c.rip);
            else if (c.dir == D_IN)
                Log(A_IN, L"\u25BC Nueva ENTRANTE", K_ORANGE, name, proto, EndpointText(c.rip, c.rport), EndpointText(c.lip, c.lport),
                    L"alguien se conect\u00f3 a tu puerto " + PortText(c.lport, 6), path, c.rip);
            else if (exposed && (c.proto == 6 || c.lport < 49152))
                Log(A_LISTEN, L"\u25CF Puerto abierto", K_MAGENTA, name, proto, EndpointText(c.lip, c.lport), L"",
                    L"empez\u00f3 a escuchar en " + PortText(c.lport, c.proto) + (IsAnyText(c.lip) ? L" (todas las redes)" : L""), path);
        }
        g_conns[c.key] = c;
    }
    g_nRemote = (int)remotes.size();
    for (auto it = g_conns.begin(); it != g_conns.end();) {
        if (seen.count(it->first)) { ++it; continue; }
        if (!it->second.gone) { it->second.gone = now; ++it; }
        else if (now - it->second.gone > 3000) it = g_conns.erase(it);
        else ++it;
    }
    g_firstSample = false;
}

static void SampleTraffic() {
    MIB_IF_TABLE2* t = nullptr;
    if (GetIfTable2(&t) != NO_ERROR || !t) return;
    ULONG64 in = 0, out = 0;
    for (ULONG i = 0; i < t->NumEntries; ++i) {
        auto& r = t->Table[i];
        if (!r.InterfaceAndOperStatusFlags.HardwareInterface || r.Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (r.OperStatus != IfOperStatusUp) continue;
        in += r.InOctets;
        out += r.OutOctets;
    }
    FreeMibTable(t);
    ULONGLONG now = GetTickCount64();
    if (g_lastNetTick && now > g_lastNetTick && in >= g_lastIn && out >= g_lastOut) {
        double dt = (now - g_lastNetTick) / 1000.0;
        g_downNow = (in - g_lastIn) / dt;
        g_upNow = (out - g_lastOut) / dt;
    }
    g_lastIn = in;
    g_lastOut = out;
    g_lastNetTick = now;
    g_hDown.pop_front(); g_hDown.push_back(g_downNow);
    g_hUp.pop_front(); g_hUp.push_back(g_upNow);
    g_hBlk.pop_front(); g_hBlk.push_back(g_blockSec);
    g_blockSec = 0;
}

static void SampleWinFw() {
    static const wchar_t* prof[] = { L"DomainProfile", L"StandardProfile", L"PublicProfile" };
    g_winFwOn = false;
    for (auto p : prof) {
        std::wstring k = std::wstring(L"SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters\\FirewallPolicy\\") + p;
        HKEY h;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, k.c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) continue;
        DWORD v = 0, sz = sizeof(v);
        if (RegQueryValueExW(h, L"EnableFirewall", nullptr, nullptr, (BYTE*)&v, &sz) == ERROR_SUCCESS && v) g_winFwOn = true;
        RegCloseKey(h);
    }
}

// ---------------------------------------------------------------------
//  Cortar conexiones TCP abiertas (IPv4; Windows no ofrece esto para IPv6)
// ---------------------------------------------------------------------
template <class P>
static int CutTcp(P pred) {
    int n = 0;
    for (auto& kv : g_conns) {
        const Conn& c = kv.second;
        if (c.gone || c.proto != 6 || c.fam != AF_INET || c.state == MIB_TCP_STATE_LISTEN) continue;
        if (!pred(c)) continue;
        MIB_TCPROW r = {};
        r.dwState = MIB_TCP_STATE_DELETE_TCB;
        r.dwLocalAddr = c.l4;
        r.dwLocalPort = c.lpRaw;
        r.dwRemoteAddr = c.r4;
        r.dwRemotePort = c.rpRaw;
        if (SetTcpEntry(&r) == NO_ERROR) {
            n++;
            Log(A_CUT, L"\u2702 Conexi\u00f3n cortada", K_RED, ProcName(c.pid), L"TCP", EndpointText(c.lip, c.lport),
                EndpointText(c.rip, c.rport), L"", ProcPath(c.pid), c.rip);
        }
    }
    return n;
}

// ---------------------------------------------------------------------
//  Filas de las tablas
// ---------------------------------------------------------------------
enum { C_DIR, C_PROG, C_PID, C_PROTO, C_LIP, C_LPORT, C_RIP, C_RPORT, C_HOST, C_STATE, C_DUR, C_RULE, C_PATH, C_N };
enum { P_STATE, P_NAME, P_OUT, P_IN, P_PORTS, P_DEST, P_HITS, P_COMP, P_FIRST, P_PATH, P_N };
enum { R_STATE, R_TYPE, R_TARGET, R_DIR, R_HITS, R_CREATED, R_NOTE, R_FILTERS, R_N };
enum { A_TIME, A_EV, A_PROG, A_PROTO, A_SRC, A_DST, A_DETAIL, A_PATH, A_N };

static std::vector<ColDef> ConCols() {
    return {
        { L"Direcci\u00f3n", 108 }, { L"Programa", 190 }, { L"PID", 60, LVCFMT_RIGHT }, { L"Proto", 50 },
        { L"IP local", 120 }, { L"Puerto local", 110 }, { L"IP remota", 140 }, { L"Puerto remoto", 110 },
        { L"Host remoto", 220 }, { L"Estado", 100 }, { L"Duraci\u00f3n", 90, LVCFMT_RIGHT, true }, { L"Regla", 140 }, { L"Ruta", 380 },
    };
}
static std::vector<ColDef> ProgCols() {
    return {
        { L"Estado", 150 }, { L"Programa", 190 }, { L"Salientes", 80, LVCFMT_RIGHT, true }, { L"Entrantes", 80, LVCFMT_RIGHT, true },
        { L"Puertos abiertos", 170 }, { L"Destinos", 75, LVCFMT_RIGHT, true }, { L"Bloqueos", 80, LVCFMT_RIGHT, true },
        { L"Fabricante", 190 }, { L"Visto desde", 90 }, { L"Ruta", 420 },
    };
}
static std::vector<ColDef> RuleCols() {
    return {
        { L"Estado", 110 }, { L"Tipo", 170 }, { L"Objetivo", 430 }, { L"Direcci\u00f3n", 140 }, { L"Bloqueos", 80, LVCFMT_RIGHT, true },
        { L"Creada", 130 }, { L"Nota", 180 }, { L"Filtros WFP", 110 },
    };
}
static std::vector<ColDef> ActCols() {
    return {
        { L"Hora", 75 }, { L"Evento", 170 }, { L"Programa", 170 }, { L"Proto", 50 }, { L"Origen", 190 }, { L"Destino", 190 },
        { L"Detalle", 360 }, { L"Ruta", 360 },
    };
}

static bool ConnVisible(const Conn& c) {
    bool hideLocal = SendMessageW(g_hHideLocal, BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool loop = IsLoopbackText(c.rip) || (c.dir == D_LISTEN && IsLoopbackText(c.lip));
    if (hideLocal && loop) return false;
    int v = (int)SendMessageW(g_hView, CB_GETCURSEL, 0, 0);
    switch (v) {
    case 1: return c.dir == D_OUT;
    case 2: return c.dir == D_IN;
    case 3: return c.dir == D_LISTEN && !IsLoopbackText(c.lip) && (c.proto == 6 || c.lport < 49152);
    case 4: return c.dir != D_LISTEN && !IsPrivateText(c.rip);
    case 5: return c.dir != D_LISTEN && !loop && IsPrivateText(c.rip);
    }
    return true;
}

static std::vector<Row> BuildConRows() {
    std::vector<Row> rows;
    ULONGLONG now = GetTickCount64();
    rows.reserve(g_conns.size());
    for (auto& kv : g_conns) {
        const Conn& c = kv.second;
        if (!ConnVisible(c)) continue;
        RowB b(C_N);
        std::wstring path = ProcPath(c.pid), name = ProcName(c.pid);
        auto svc = g_svcOfPid.find(c.pid);
        std::wstring shown = name;
        if (svc != g_svcOfPid.end() && EqualsI(name, L"svchost.exe")) shown += L" (" + svc->second + L")";
        const wchar_t* dt = c.dir == D_OUT ? L"\u25B2 Saliente" : c.dir == D_IN ? L"\u25BC Entrante" : L"\u25CF Escuchando";
        COLORREF dc = c.dir == D_OUT ? K_BLUE : c.dir == D_IN ? K_ORANGE : K_MAGENTA;
        b.v(C_DIR, dt, c.dir, dc);
        b.s(C_PROG, shown, K_TEXT);
        b.v(C_PID, Fmt(L"%u", c.pid), c.pid, K_DIM);
        b.s(C_PROTO, c.proto == 6 ? L"TCP" : L"UDP", K_TEXT2);
        b.s(C_LIP, c.lip, K_CYAN);
        b.v(C_LPORT, PortText(c.lport, c.proto), c.lport, K_YELLOW);
        b.s(C_RIP, c.rip, IsPrivateText(c.rip) ? K_CYAN : K_AQUA);
        if (c.rport) b.v(C_RPORT, PortText(c.rport, c.proto), c.rport, K_YELLOW);
        b.s(C_HOST, HostOf(c.rip), K_TEXT2);
        std::wstring st;
        COLORREF sc = K_TEXT2;
        if (c.proto == 17) { st = IsAnyText(c.lip) ? L"Abierto (todas)" : IsLoopbackText(c.lip) ? L"Solo este equipo" : L"Abierto"; }
        else {
            st = TcpStateText(c.state);
            if (c.state == MIB_TCP_STATE_ESTAB) sc = K_GREEN;
            if (c.state == MIB_TCP_STATE_LISTEN) { st = IsAnyText(c.lip) ? L"Escuchando (todas)" : IsLoopbackText(c.lip) ? L"Solo este equipo" : L"Escuchando"; sc = K_MAGENTA; }
        }
        if (c.gone) { st = L"Cerrada"; sc = K_RED; }
        b.s(C_STATE, st, sc);
        b.v(C_DUR, DurationText((c.gone ? c.gone : now) - c.first), (double)((c.gone ? c.gone : now) - c.first), K_DIM);
        std::wstring rule = RulesOnConn(c, path);
        b.s(C_RULE, rule, K_RED);
        b.s(C_PATH, path, K_DIM);
        Row r = std::move(b.r);
        r.pid = c.pid;
        r.path = path;
        r.extra = c.rip;
        r.key = c.key;
        if (c.gone) r.bk = K_ROWGONE;
        else if (now - c.first < 3000 && c.first > 0 && !g_firstSample) r.bk = K_ROWNEW;
        if (!rule.empty()) r.bold = true;
        rows.push_back(std::move(r));
    }
    return rows;
}

static std::vector<Row> BuildProgRows() {
    std::vector<Row> rows;
    // Programas con regla que nunca se vieron en esta sesión
    for (auto& r : g_rules)
        if (RuleIsProg(r.type)) {
            std::wstring k = Lower(r.target);
            if (!g_progs.count(k)) { Prog p; p.path = r.target; p.name = FileNameOf(r.target); p.firstSeen = L"\u2014"; g_progs[k] = p; }
        }
    double maxOut = 1;
    for (auto& kv : g_progs) maxOut = std::max(maxOut, (double)kv.second.out);
    for (auto& kv : g_progs) {
        const Prog& p = kv.second;
        RowB b(P_N);
        std::wstring st = RulesOnProg(p.path);
        bool active = p.out || p.in || p.listen;
        if (st.empty()) b.s(P_STATE, active ? L"\u2714 Permitido" : L"\u2714 Permitido (inactivo)", active ? K_GREEN : K_DIM);
        else b.s(P_STATE, st, K_RED);
        b.s(P_NAME, p.name, active ? K_TEXT : K_DIM);
        b.v(P_OUT, p.out ? Fmt(L"%d", p.out) : L"", p.out, K_BLUE).b(P_OUT, p.out / maxOut);
        b.v(P_IN, p.in ? Fmt(L"%d", p.in) : L"", p.in, K_ORANGE);
        std::wstring ports;
        for (auto& x : p.ports) { if (!ports.empty()) ports += L", "; ports += x; }
        b.v(P_PORTS, ports, (double)p.ports.size(), K_YELLOW);
        b.v(P_DEST, p.remotes.empty() ? L"" : Fmt(L"%d", (int)p.remotes.size()), (double)p.remotes.size(), K_AQUA);
        b.v(P_HITS, p.hits ? Fmt(L"%d", p.hits) : L"", p.hits, K_RED);
        b.s(P_COMP, CompanyOf(p.path), K_TEXT2);
        b.s(P_FIRST, p.firstSeen, K_DIM);
        b.s(P_PATH, p.path, K_DIM);
        Row r = std::move(b.r);
        r.path = p.path;
        r.key = kv.first;
        r.extra = p.name;
        if (!st.empty()) { r.bold = true; r.bk = RGB(52, 18, 24); }
        rows.push_back(std::move(r));
    }
    return rows;
}

static std::vector<Row> BuildRuleRows() {
    std::vector<Row> rows;
    for (auto& r : g_rules) {
        RowB b(R_N);
        if (r.error.empty()) b.s(R_STATE, L"\u25CF Activa", K_GREEN);
        else b.s(R_STATE, L"\u2716 Error", K_RED);
        b.s(R_TYPE, RuleTypeText(r.type), r.type == RT_PANIC ? K_RED : K_TEXT);
        b.s(R_TARGET, r.target, RuleIsProg(r.type) ? K_TEXT : r.type == RT_IP ? K_AQUA : K_YELLOW);
        b.s(R_DIR, RuleDirText(r.type), K_TEXT2);
        b.v(R_HITS, Fmt(L"%d", r.hits), r.hits, r.hits ? K_RED : K_DIM);
        b.s(R_CREATED, r.created, K_DIM);
        b.s(R_NOTE, r.error.empty() ? r.note : r.error, r.error.empty() ? K_TEXT2 : K_RED);
        b.v(R_FILTERS, Fmt(L"%d", (int)r.filters.size()), (double)r.filters.size(), K_DIM);
        Row row = std::move(b.r);
        row.key = Fmt(L"%d", r.id);
        row.pid = (DWORD)r.id;
        row.path = RuleIsProg(r.type) ? r.target : L"";
        if (r.type == RT_PANIC) { row.bk = RGB(70, 16, 22); row.bold = true; }
        rows.push_back(std::move(row));
    }
    return rows;
}

static bool ActVisible(const Act& a) {
    int v = (int)SendMessageW(g_hActView, CB_GETCURSEL, 0, 0);
    switch (v) {
    case 0: return a.kind != A_SYS;
    case 1: return a.kind == A_BLOCK || a.kind == A_CUT;
    case 2: return a.kind == A_IN || a.kind == A_LISTEN;
    case 3: return a.kind == A_OUT || a.kind == A_IN || a.kind == A_NEWPROG;
    case 4: return a.kind == A_RULE || a.kind == A_CUT;
    case 5: return true;
    }
    return true;
}

static std::vector<Row> BuildActRows() {
    std::vector<Row> rows;
    for (auto& a : g_act) {
        if (!ActVisible(a)) continue;
        RowB b(A_N);
        b.s(A_TIME, a.time, K_DIM);
        b.s(A_EV, a.ev, a.col);
        b.s(A_PROG, a.prog, K_TEXT);
        b.s(A_PROTO, a.proto, K_TEXT2);
        b.s(A_SRC, a.src, K_CYAN);
        b.s(A_DST, a.dst, K_AQUA);
        b.s(A_DETAIL, a.detail, a.kind == A_BLOCK ? K_RED : K_TEXT2);
        b.s(A_PATH, a.path, K_DIM);
        Row r = std::move(b.r);
        r.path = a.path;
        r.extra = a.rip;
        r.key = a.time + a.ev + a.src + a.dst + Fmt(L"%d", (int)rows.size());
        if (a.kind == A_BLOCK) { r.bold = true; r.bk = RGB(52, 18, 24); }
        rows.push_back(std::move(r));
    }
    return rows;
}

// ---------------------------------------------------------------------
//  Panel superior (tarjetas y gráfica)
// ---------------------------------------------------------------------
static void PaintDash(HDC dc, int W, int H) {
    FillSolid(dc, { 0, 0, W, H }, K_BG);
    SetBkMode(dc, TRANSPARENT);
    int gap = S(8);
    int wShield = S(250), wOut = S(175), wIn = S(205), wBlk = S(275);
    int x = 0;
    auto next = [&](int w) { RECT r = { x, 0, x + w, H }; x += w + gap; return r; };

    // Escudo
    {
        COLORREF col = !g_engine ? K_ORANGE : g_panic ? K_RED : K_GREEN;
        RECT c = Card(dc, next(wShield), L"ESCUDO", col);
        std::wstring big = !g_engine ? L"SIN MOTOR" : g_panic ? L"P\u00c1NICO" : L"ACTIVO";
        int y = c.top;
        TextAt(dc, c.left, y, big, col, g_hFontBig);
        y += FontH(dc, g_hFontBig);
        int nf = 0, nr = 0;
        for (auto& r : g_rules) { nf += (int)r.filters.size(); if (r.type != RT_PANIC) nr++; }
        TextAt(dc, c.left, y, g_engine ? Fmt(L"%d reglas  \u00b7  %d filtros WFP", nr, nf) : L"abre como administrador", K_TEXT2, g_hFontSmall);
        y += FontH(dc, g_hFontSmall) + S(1);
        TextAt(dc, c.left, y, g_winFwOn ? L"Firewall de Windows: encendido" : L"Firewall de Windows: apagado", g_winFwOn ? K_DIM : K_ORANGE, g_hFontSmall);
    }
    // Salientes
    {
        RECT c = Card(dc, next(wOut), L"\u25B2 SALIENTES", K_BLUE);
        TextAt(dc, c.left, c.top, Fmt(L"%d", g_nOut), K_BLUE, g_hFontBig);
        int y = c.top + FontH(dc, g_hFontBig);
        TextAt(dc, c.left, y, Fmt(L"a %d IPs remotas", g_nRemote), K_TEXT2, g_hFontSmall);
        y += FontH(dc, g_hFontSmall) + S(1);
        int progs = 0;
        for (auto& p : g_progs) if (p.second.out) progs++;
        TextAt(dc, c.left, y, Fmt(L"%d programas", progs), K_DIM, g_hFontSmall);
    }
    // Entrantes
    {
        RECT c = Card(dc, next(wIn), L"\u25BC ENTRANTES", K_ORANGE);
        TextAt(dc, c.left, c.top, Fmt(L"%d", g_nIn), g_nIn ? K_ORANGE : K_TEXT, g_hFontBig);
        int y = c.top + FontH(dc, g_hFontBig);
        TextAt(dc, c.left, y, Fmt(L"puertos abiertos: %d", g_nListen), K_MAGENTA, g_hFontSmall);
        y += FontH(dc, g_hFontSmall) + S(1);
        TextAt(dc, c.left, y, Fmt(L"en todas las redes: %d", g_nExposed), g_nExposed ? K_YELLOW : K_DIM, g_hFontSmall);
    }
    // Bloqueos
    {
        RECT r = next(wBlk);
        RECT c = Card(dc, r, L"\u26D4 BLOQUEADOS", K_RED);
        int bw = TextAt(dc, c.left, c.top, Fmt(L"%d", g_blockTotal), g_blockTotal ? K_RED : K_TEXT, g_hFontBig);
        double mx = 1;
        for (double v : g_hBlk) mx = std::max(mx, v);
        RECT g = { c.left + bw + S(12), c.top + S(4), c.right, c.top + FontH(dc, g_hFontBig) - S(2) };
        DrawGraph(dc, g, g_hBlk, nullptr, NiceCeil(mx), K_RED, RGB(70, 22, 28), 0);
        int y = c.top + FontH(dc, g_hFontBig);
        std::wstring last = g_lastBlock.empty() ? L"ning\u00fan intento todav\u00eda" : g_lastBlock;
        TextIn(dc, { c.left, y, c.right, y + FontH(dc, g_hFontSmall) }, last, g_lastBlock.empty() ? K_DIM : K_TEXT2, g_hFontSmall);
        y += FontH(dc, g_hFontSmall) + S(1);
        if (g_lastBlockTick)
            TextAt(dc, c.left, y, L"hace " + DurationText(GetTickCount64() - g_lastBlockTick), K_DIM, g_hFontSmall);
        else
            TextAt(dc, c.left, y, g_collect == 0 ? L"(registro de eventos WFP apagado)" : L"esta sesi\u00f3n", K_DIM, g_hFontSmall);
    }
    // Tráfico
    {
        RECT r = { x, 0, W, H };
        if (r.right - r.left > S(160)) {
            RECT c = Card(dc, r, L"TR\u00c1FICO  (120 s)", K_AQUA);
            int tw = TextAt(dc, c.left + S(130), c.top - FontH(dc, g_hFontBold) - S(2) + S(1), L"\u25BC " + FormatRate(g_downNow), K_AQUA, g_hFontBold);
            TextAt(dc, c.left + S(130) + tw + S(14), c.top - FontH(dc, g_hFontBold) - S(2) + S(1), L"\u25B2 " + FormatRate(g_upNow), K_ACCENT, g_hFontBold);
            double mx = 1;
            for (int i = 0; i < HIST_N; ++i) mx = std::max(mx, std::max(g_hDown[i], g_hUp[i]));
            DrawGraph(dc, c, g_hDown, &g_hUp, NiceCeil(mx), K_AQUA, RGB(18, 60, 56), K_ACCENT);
        }
    }
}

static LRESULT CALLBACK DashProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        if (rc.right > 0 && rc.bottom > 0) {
            HDC dc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ ob = SelectObject(dc, bmp);
            HGDIOBJ of = SelectObject(dc, g_hFont);
            PaintDash(dc, rc.right, rc.bottom);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, of);
            SelectObject(dc, ob);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Línea de información
// ---------------------------------------------------------------------
static std::vector<std::pair<std::wstring, COLORREF>> g_infoLines;

static LRESULT CALLBACK InfoProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, g_kBg);
        SetBkMode(dc, TRANSPARENT);
        int lh = FontH(dc, g_hFont) + S(4);
        int y = 0;
        for (auto& l : g_infoLines) {
            TextIn(dc, { S(2), y, rc.right, y + lh }, l.first, l.second, g_hFont);
            y += lh;
        }
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void UpdateInfo() {
    std::vector<std::pair<std::wstring, COLORREF>> l;
    if (!g_wfpError.empty()) l.push_back({ g_wfpError, K_RED });
    else if (g_panic) l.push_back({ L"MODO P\u00c1NICO ACTIVO: todo el tr\u00e1fico de red nuevo est\u00e1 bloqueado (menos 127.0.0.1). Pulsa el bot\u00f3n rojo para quitarlo.", K_RED });
    else switch (g_tab) {
    case TAB_CONEX:
        l.push_back({ Fmt(L"%d en la lista   \u00b7   \u25B2 %d salientes   \u00b7   \u25BC %d entrantes   \u00b7   \u25CF %d puertos abiertos   \u00b7   "
                          L"clic derecho = bloquear programa / IP / puerto o cortar la conexi\u00f3n   \u00b7   verde = nueva, rojo = se cerr\u00f3",
                          (int)g_tbl[TAB_CONEX].view.size(), g_nOut, g_nIn, g_nListen), K_TEXT2 });
        break;
    case TAB_PROGS: {
        int blocked = 0;
        for (auto& p : g_progs) if (!RulesOnProg(p.second.path).empty()) blocked++;
        l.push_back({ Fmt(L"%d programas usaron la red desde que abriste EscudoRed   \u00b7   %d bloqueados   \u00b7   "
                          L"doble clic o tecla B = bloquear / desbloquear todo   \u00b7   clic derecho = solo salida o solo entrada",
                          (int)g_progs.size(), blocked), K_TEXT2 });
        break;
    }
    case TAB_REGLAS: {
        int nf = 0;
        for (auto& r : g_rules) nf += (int)r.filters.size();
        l.push_back({ Fmt(L"%d reglas (%d filtros WFP)   \u00b7   se guardan en reglas_escudo.txt y se vuelven a aplicar al abrir   \u00b7   "
                          L"Supr o doble clic = quitar la regla   \u00b7   al cerrar EscudoRed, Windows quita los filtros solo",
                          (int)g_rules.size(), nf), K_TEXT2 });
        break;
    }
    case TAB_ACTIV:
        l.push_back({ Fmt(L"%d eventos   \u00b7   %d intentos bloqueados por tus reglas   \u00b7   %d descartados por Windows   \u00b7   ",
                          (int)g_act.size(), g_blockTotal, g_sysDrops) +
                      (g_collect == 0 ? std::wstring(L"el registro de eventos de WFP est\u00e1 apagado en este equipo (no llegar\u00e1n los avisos de bloqueo)")
                                      : std::wstring(L"lo m\u00e1s nuevo arriba   \u00b7   clic derecho = bloquear desde aqu\u00ed")),
                      g_collect == 0 ? K_ORANGE : K_TEXT2 });
        break;
    }
    if (l != g_infoLines) {
        g_infoLines.swap(l);
        InvalidateRect(g_hInfo, nullptr, FALSE);
    }
}

// ---------------------------------------------------------------------
//  Barra de estado y bandeja
// ---------------------------------------------------------------------
static NOTIFYICONDATAW g_nid = {};

static void UpdateStatus() {
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    set(0, !g_engine ? L"\u25CB Sin motor WFP" : g_panic ? L"\u25CF MODO P\u00c1NICO" : L"\u25CF Escudo activo");
    set(1, Fmt(L"\u25B2 %d   \u25BC %d   \u25CF %d", g_nOut, g_nIn, g_nListen));
    set(2, Fmt(L"\u26D4 %d bloqueos", g_blockTotal));
    set(3, L"\u25BC " + FormatRate(g_downNow) + L"   \u25B2 " + FormatRate(g_upNow));
    set(4, g_msg.empty() ? L"Listo" : g_msg);
    set(5, kCredit);

    std::wstring tip = Fmt(L"EscudoRed \u2014 %s\n\u25B2 %d  \u25BC %d  \u00b7  %d bloqueos", g_panic ? L"P\u00c1NICO" : L"activo", g_nOut, g_nIn, g_blockTotal);
    if (g_nid.hWnd && tip != g_nid.szTip) {
        lstrcpynW(g_nid.szTip, tip.c_str(), 128);
        g_nid.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    }
}

static void Balloon(const std::wstring& title, const std::wstring& text) {
    if (!g_nid.hWnd) return;
    g_nid.uFlags = NIF_INFO;
    lstrcpynW(g_nid.szInfoTitle, title.c_str(), 64);
    lstrcpynW(g_nid.szInfo, text.c_str(), 256);
    g_nid.dwInfoFlags = NIIF_WARNING;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

// ---------------------------------------------------------------------
//  Refresco
// ---------------------------------------------------------------------
static void RefreshTab(int tab) {
    switch (tab) {
    case TAB_CONEX:  SetRows(g_tbl[tab], BuildConRows()); break;
    case TAB_PROGS:  SetRows(g_tbl[tab], BuildProgRows()); break;
    case TAB_REGLAS: SetRows(g_tbl[tab], BuildRuleRows()); break;
    case TAB_ACTIV:  SetRows(g_tbl[tab], BuildActRows()); g_actDirty = false; break;
    }
}

static bool Paused() { return SendMessageW(g_hPause, BM_GETCHECK, 0, 0) == BST_CHECKED; }

static void Tick() {
    SampleProcesses();
    if (g_tick % 15 == 0) SampleServices();
    if (g_tick % 5 == 0) SampleWinFw();
    SampleConns();
    SampleTraffic();
    ++g_tick;
    if (!Paused()) RefreshTab(g_tab);
    UpdateInfo();
    UpdateStatus();
    InvalidateRect(g_hDash, nullptr, FALSE);
}

static void RulesChanged() {
    RefreshTab(TAB_REGLAS);
    if (g_tab != TAB_REGLAS) RefreshTab(g_tab);
    UpdateInfo();
    UpdateStatus();
    InvalidateRect(g_hDash, nullptr, FALSE);
    InvalidateRect(g_hPanic, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Acciones de bloqueo
// ---------------------------------------------------------------------
static bool IsCriticalProgram(const std::wstring& path) {
    std::wstring n = Lower(FileNameOf(path));
    return n == L"svchost.exe" || n == L"lsass.exe" || n == L"services.exe" || n == L"wininit.exe" || n == L"csrss.exe" ||
           n == L"smss.exe" || n == L"spoolsv.exe";
}

static void BlockProgram(const std::wstring& path, int type) {
    if (path.empty()) {
        MessageBoxW(g_hWnd, L"Este proceso no tiene un archivo .exe (es parte del n\u00facleo de Windows, como \u00abSystem\u00bb), as\u00ed que no se puede bloquear por programa.\n\n"
                            L"Puedes bloquear su IP o su puerto desde el men\u00fa.", L"EscudoRed", MB_ICONINFORMATION);
        return;
    }
    if (IsCriticalProgram(path)) {
        std::wstring q = L"\u00ab" + FileNameOf(path) + L"\u00bb es un proceso del sistema que usan muchos servicios de Windows "
                         L"(DNS, actualizaciones, DHCP...).\n\nSi lo bloqueas puedes quedarte sin internet hasta que quites la regla o cierres EscudoRed.\n\n\u00bfBloquearlo de todos modos?";
        if (MessageBoxW(g_hWnd, q.c_str(), L"EscudoRed", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    }
    Rule* r = AddRule(type, path, L"");
    if (!r->error.empty()) {
        std::wstring e = r->error;
        DeleteRule(r->id);
        MessageBoxW(g_hWnd, (L"No se pudo crear el bloqueo: " + e).c_str(), L"EscudoRed", MB_ICONERROR);
        return;
    }
    std::wstring lp = Lower(path);
    int cut = CutTcp([&](const Conn& c) {
        if (Lower(ProcPath(c.pid)) != lp) return false;
        return type == RT_PROG_ALL || (type == RT_PROG_OUT ? c.dir == D_OUT : c.dir == D_IN);
    });
    std::wstring what = std::wstring(type == RT_PROG_ALL ? L"bloqueado" : type == RT_PROG_OUT ? L"salida bloqueada" : L"entrada bloqueada");
    Log(A_RULE, L"\u271A Regla a\u00f1adida", K_RED, FileNameOf(path), L"", L"", L"",
        std::wstring(RuleTypeText(type)) + (cut ? Fmt(L"  \u00b7  %d conexiones cortadas", cut) : L""), path);
    SetMsg(FileNameOf(path) + L": " + what + (cut ? Fmt(L" (%d conexiones cortadas)", cut) : L""));
    RulesChanged();
}

static void BlockIp(const std::wstring& ip, const std::wstring& note = L"") {
    int fam;
    BYTE b[16];
    if (!ParseIp(ip, fam, b)) { MessageBoxW(g_hWnd, (L"\u00ab" + ip + L"\u00bb no es una IP v\u00e1lida.").c_str(), L"EscudoRed", MB_ICONWARNING); return; }
    if (IsLoopbackText(ip)) { MessageBoxW(g_hWnd, L"127.0.0.1 / ::1 es tu propio equipo: bloquearla rompe muchos programas.", L"EscudoRed", MB_ICONWARNING); return; }
    Rule* r = AddRule(RT_IP, ip, note);
    if (!r->error.empty()) {
        std::wstring e = r->error;
        DeleteRule(r->id);
        MessageBoxW(g_hWnd, (L"No se pudo crear el bloqueo: " + e).c_str(), L"EscudoRed", MB_ICONERROR);
        return;
    }
    int cut = CutTcp([&](const Conn& c) { return EqualsI(c.rip, ip); });
    Log(A_RULE, L"\u271A Regla a\u00f1adida", K_RED, L"", L"", L"", ip, L"IP remota bloqueada" + (cut ? Fmt(L"  \u00b7  %d conexiones cortadas", cut) : std::wstring()), L"", ip);
    SetMsg(L"IP " + ip + L" bloqueada" + (cut ? Fmt(L" (%d conexiones cortadas)", cut) : L""));
    RulesChanged();
}

static void BlockPort(int port, bool inbound) {
    if (port <= 0 || port > 65535) { MessageBoxW(g_hWnd, L"El puerto debe estar entre 1 y 65535.", L"EscudoRed", MB_ICONWARNING); return; }
    if (!inbound && (port == 53 || port == 443 || port == 80)) {
        std::wstring q = Fmt(L"Bloquear el puerto remoto %d (%s) deja sin %s a TODOS los programas.\n\n\u00bfSeguro?", port, PortName((USHORT)port, 6),
                             port == 53 ? L"DNS (nombres de p\u00e1ginas)" : L"p\u00e1ginas web");
        if (MessageBoxW(g_hWnd, q.c_str(), L"EscudoRed", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    }
    int type = inbound ? RT_PORT_IN : RT_PORT_OUT;
    Rule* r = AddRule(type, Fmt(L"%d", port), L"");
    if (!r->error.empty()) {
        std::wstring e = r->error;
        DeleteRule(r->id);
        MessageBoxW(g_hWnd, (L"No se pudo crear el bloqueo: " + e).c_str(), L"EscudoRed", MB_ICONERROR);
        return;
    }
    int cut = CutTcp([&](const Conn& c) { return inbound ? (c.dir == D_IN && c.lport == port) : (c.dir == D_OUT && c.rport == port); });
    Log(A_RULE, L"\u271A Regla a\u00f1adida", K_RED, L"", L"", L"", L"", std::wstring(RuleTypeText(type)) + L" " + PortText((USHORT)port, 6));
    SetMsg(std::wstring(inbound ? L"Puerto local " : L"Puerto remoto ") + Fmt(L"%d bloqueado", port) + (cut ? Fmt(L" (%d conexiones cortadas)", cut) : L""));
    RulesChanged();
}

static void RemoveRule(int id) {
    for (auto& r : g_rules)
        if (r.id == id) {
            std::wstring t = std::wstring(RuleTypeText(r.type)) + L" " + r.target;
            bool panic = r.type == RT_PANIC;
            DeleteRule(id);
            Log(A_RULE, panic ? L"\u2716 Modo p\u00e1nico quitado" : L"\u2716 Regla quitada", K_GREEN, L"", L"", L"", L"", t);
            SetMsg(L"Desbloqueado: " + t);
            RulesChanged();
            return;
        }
}

static void UnblockProgram(const std::wstring& path) {
    std::vector<int> ids;
    for (auto& r : g_rules) if (RuleIsProg(r.type) && EqualsI(r.target, path)) ids.push_back(r.id);
    for (int id : ids) RemoveRule(id);
}

static void UnblockIp(const std::wstring& ip) {
    std::vector<int> ids;
    for (auto& r : g_rules) if (r.type == RT_IP && EqualsI(r.target, ip)) ids.push_back(r.id);
    for (int id : ids) RemoveRule(id);
}

static void TogglePanic() {
    if (!g_engine) { MessageBoxW(g_hWnd, g_wfpError.c_str(), L"EscudoRed", MB_ICONERROR); return; }
    if (!g_panic) {
        if (MessageBoxW(g_hWnd, L"MODO P\u00c1NICO\n\nSe bloquea TODO el tr\u00e1fico de red nuevo (entrante y saliente) y se cortan las conexiones TCP abiertas. "
                                L"Solo queda 127.0.0.1 (tu propio equipo).\n\nSirve si crees que algo est\u00e1 robando datos o te est\u00e1n atacando.\n"
                                L"Para volver a tener internet pulsa otra vez el bot\u00f3n rojo (o cierra EscudoRed).\n\n\u00bfActivar el modo p\u00e1nico?",
                        L"EscudoRed", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
            return;
        SetPanic(true);
        if (g_panic) {
            int cut = CutTcp([](const Conn& c) { return !IsLoopbackText(c.rip); });
            Log(A_RULE, L"\u26D4 MODO P\u00c1NICO", K_RED, L"", L"", L"", L"", Fmt(L"todo bloqueado menos 127.0.0.1  \u00b7  %d conexiones cortadas", cut));
            SetMsg(L"Modo p\u00e1nico ACTIVADO");
        } else MessageBoxW(g_hWnd, L"No se pudo activar el modo p\u00e1nico.", L"EscudoRed", MB_ICONERROR);
    } else {
        SetPanic(false);
        Log(A_RULE, L"\u2716 Modo p\u00e1nico quitado", K_GREEN, L"", L"", L"", L"", L"la red vuelve a funcionar");
        SetMsg(L"Modo p\u00e1nico desactivado");
    }
    RulesChanged();
}

// ---------------------------------------------------------------------
//  Cuadro para escribir una IP o un puerto
// ---------------------------------------------------------------------
struct InputState { bool done = false, ok = false; std::wstring value; HWND edit = nullptr; };

static LRESULT CALLBACK InputProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto* st = (InputState*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_CREATE:
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
        return 0;
    case WM_COMMAND:
        if (!st) break;
        if (LOWORD(wp) == IDOK) {
            int n = GetWindowTextLengthW(st->edit);
            std::wstring t(n + 1, L'\0');
            GetWindowTextW(st->edit, &t[0], n + 1);
            t.resize(n);
            st->value = TrimSpaces(t);
            st->ok = true;
            st->done = true;
        } else if (LOWORD(wp) == IDCANCEL) st->done = true;
        return 0;
    case WM_CLOSE:
        if (st) st->done = true;
        return 0;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORBTN:
        return DarkCtlColor(m, wp, lp);
    }
    return DefWindowProcW(h, m, wp, lp);
}

static bool InputBox(const std::wstring& title, const std::wstring& prompt, std::wstring& value) {
    InputState st;
    RECT mr;
    GetWindowRect(g_hWnd, &mr);
    int w = S(480), h = S(190);
    int x = mr.left + (mr.right - mr.left - w) / 2, y = mr.top + (mr.bottom - mr.top - h) / 3;
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"EscudoRedInput", title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU,
                               x, y, w, h, g_hWnd, nullptr, g_hInst, &st);
    if (!dlg) return false;
    RECT cr;
    GetClientRect(dlg, &cr);
    auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int id, int cx, int cy, int cw, int ch, DWORD ex = 0) {
        HWND c = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | style, cx, cy, cw, ch, dlg, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        SendMessageW(c, WM_SETFONT, (WPARAM)g_hFont, TRUE);
        return c;
    };
    int p = S(14);
    mk(L"STATIC", prompt.c_str(), SS_LEFT, 0, p, p, cr.right - 2 * p, S(54));
    st.edit = mk(L"EDIT", value.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, 100, p, p + S(60), cr.right - 2 * p, S(26), WS_EX_CLIENTEDGE);
    mk(L"BUTTON", L"Bloquear", BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK, cr.right - p - S(220), cr.bottom - p - S(30), S(105), S(30));
    mk(L"BUTTON", L"Cancelar", BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL, cr.right - p - S(105), cr.bottom - p - S(30), S(105), S(30));
    DarkApply(dlg);
    EnableWindow(g_hWnd, FALSE);
    ShowWindow(dlg, SW_SHOW);
    SetFocus(st.edit);
    SendMessageW(st.edit, EM_SETSEL, 0, -1);
    MSG msg;
    bool quit = false;
    while (!st.done) {
        if (GetMessageW(&msg, nullptr, 0, 0) <= 0) { quit = true; break; }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(g_hWnd, TRUE);
    DestroyWindow(dlg);
    SetForegroundWindow(g_hWnd);
    if (quit) PostQuitMessage(0);
    if (st.ok) value = st.value;
    return st.ok && !st.value.empty();
}

static void AskBlockIp(const std::wstring& def = L"") {
    std::wstring v = def;
    if (InputBox(L"Bloquear una IP", L"Escribe la IP remota que quieres bloquear (IPv4 o IPv6).\nSe bloquea en las dos direcciones y se cortan las conexiones abiertas con ella.", v))
        BlockIp(v, L"a\u00f1adida a mano");
}

static void AskBlockPort(bool inbound) {
    std::wstring v;
    std::wstring prompt = inbound
        ? L"Puerto LOCAL que nadie de fuera podr\u00e1 usar para entrar a tu PC (ej. 3389 escritorio remoto, 445 carpetas compartidas):"
        : L"Puerto REMOTO al que ning\u00fan programa podr\u00e1 conectarse (ej. 23 telnet, 6667 IRC):";
    if (InputBox(inbound ? L"Bloquear un puerto entrante" : L"Bloquear un puerto saliente", prompt, v)) BlockPort(_wtoi(v.c_str()), inbound);
}

static void AskBlockExe() {
    wchar_t file[MAX_PATH * 2] = {};
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Programas (*.exe)\0*.exe\0Todos los archivos\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrTitle = L"Elige el programa que quieres bloquear";
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&of)) BlockProgram(file, RT_PROG_ALL);
}

// ---------------------------------------------------------------------
//  Controles y distribución
// ---------------------------------------------------------------------
static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}

static void MakeList(int tab) {
    HWND h = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LIST0 + tab);
    SetWindowTheme(h, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyle(h, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetListLogo(h, K_PANEL, 0, 0);
    g_tbl[tab].lv = h;
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom;
    int pad = S(10), ch = S(28);
    int y = pad, x = pad;

    MoveWindow(g_hLblFilter, x, y + S(5), S(52), S(20), TRUE);
    x += S(54);
    MoveWindow(g_hFilter, x, y + S(1), S(210), ch - S(2), TRUE);
    x += S(210) + S(10);
    bool con = g_tab == TAB_CONEX, act = g_tab == TAB_ACTIV;
    ShowWindow(g_hView, con ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hHideLocal, con ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hDns, con ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hActView, act ? SW_SHOW : SW_HIDE);
    if (con) {
        MoveWindow(g_hView, x, y + S(1), S(205), S(300), TRUE);
        x += S(213);
        MoveWindow(g_hHideLocal, x, y + S(3), S(132), S(22), TRUE);
        x += S(136);
        MoveWindow(g_hDns, x, y + S(3), S(116), S(22), TRUE);
        x += S(120);
    } else if (act) {
        MoveWindow(g_hActView, x, y + S(1), S(250), S(300), TRUE);
        x += S(258);
    }
    MoveWindow(g_hPause, x, y + S(3), S(76), S(22), TRUE);
    int leftEnd = x + S(80);

    int rx = W - pad;
    int wSave = S(130), wPanic = S(160), wBlk = S(116);
    MoveWindow(g_hSave, rx - wSave, y, wSave, ch, TRUE);
    rx -= wSave + S(8);
    MoveWindow(g_hPanic, rx - wPanic, y, wPanic, ch, TRUE);
    rx -= wPanic + S(8);
    MoveWindow(g_hBlockBtn, rx - wBlk, y, wBlk, ch, TRUE);
    rx -= wBlk;
    ShowWindow(g_hPause, leftEnd <= rx ? SW_SHOW : SW_HIDE);

    y += ch + S(8);
    int dashH = S(104);
    MoveWindow(g_hDash, pad, y, W - 2 * pad, dashH, TRUE);
    y += dashH + S(6);

    int tabH = S(30);
    MoveWindow(g_hTab, pad, y, W - 2 * pad, tabH, TRUE);
    y += tabH + S(4);

    HDC dc = GetDC(g_hWnd);
    int lh = FontH(dc, g_hFont) + S(4);
    ReleaseDC(g_hWnd, dc);
    MoveWindow(g_hInfo, pad, y, W - 2 * pad, lh, TRUE);
    y += lh + S(4);

    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int sh = sr.bottom - sr.top;
    int contentH = std::max(S(60), H - sh - pad - y);
    for (int t = 0; t < NTABS; ++t) MoveWindow(g_tbl[t].lv, pad, y, W - 2 * pad, contentH, TRUE);

    int parts[6];
    parts[0] = S(140);
    parts[1] = parts[0] + S(170);
    parts[2] = parts[1] + S(130);
    parts[3] = parts[2] + S(200);
    parts[4] = std::max(parts[3] + S(100), W - S(240));
    parts[5] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 6, (LPARAM)parts);
}

static void OnTabChanged() {
    g_tab = TabCtrl_GetCurSel(g_hTab);
    if (g_tab < 0) g_tab = 0;
    Layout();
    for (int t = 0; t < NTABS; ++t) ShowWindow(g_tbl[t].lv, g_tab == t ? SW_SHOW : SW_HIDE);
    RefreshTab(g_tab);
    UpdateInfo();
    SetFocus(g_tbl[g_tab].lv);
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

static void SelectTab(int t) {
    TabCtrl_SetCurSel(g_hTab, t);
    OnTabChanged();
}

static void CreateControls() {
    g_hLblFilter = MakeChild(L"STATIC", L"Buscar:", SS_LEFT, IDC_LBLFILTER);
    g_hFilter = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_FILTER, WS_EX_CLIENTEDGE);
    SendMessageW(g_hFilter, EM_SETCUEBANNER, TRUE, (LPARAM)L"programa, IP, puerto, host...  (-texto excluye)");

    g_hView = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_VIEW);
    for (const wchar_t* s : { L"Todas las conexiones", L"\u25B2 Solo salientes", L"\u25BC Solo entrantes",
                              L"\u25CF Solo puertos abiertos", L"Solo con internet (IPs p\u00fablicas)", L"Solo red local" })
        SendMessageW(g_hView, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hView, CB_SETCURSEL, 0, 0);
    g_hActView = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_ACTVIEW);
    for (const wchar_t* s : { L"Todo (menos descartes de Windows)", L"\u26D4 Solo bloqueos", L"\u25BC Solo entrantes y puertos",
                              L"Solo conexiones nuevas", L"Solo reglas y acciones", L"Todo + descartes de Windows" })
        SendMessageW(g_hActView, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hActView, CB_SETCURSEL, 0, 0);
    g_hHideLocal = MakeChild(L"BUTTON", L"Ocultar 127.0.0.1", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_HIDELOCAL);
    SendMessageW(g_hHideLocal, BM_SETCHECK, BST_CHECKED, 0);
    g_hDns = MakeChild(L"BUTTON", L"Nombres (DNS)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_DNS);
    SendMessageW(g_hDns, BM_SETCHECK, BST_CHECKED, 0);
    g_hPause = MakeChild(L"BUTTON", L"Pausar", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_PAUSE);

    g_hBlockBtn = MakeChild(L"BUTTON", L"Bloquear...  \u25BE", BS_PUSHBUTTON | WS_TABSTOP, IDC_BLOCKBTN);
    g_hPanic = MakeChild(L"BUTTON", L"MODO P\u00c1NICO", BS_OWNERDRAW | WS_TABSTOP, IDC_PANIC);
    g_hSave = MakeChild(L"BUTTON", L"Guardar reporte...", BS_PUSHBUTTON | WS_TABSTOP, IDC_SAVE);

    g_hDash = CreateWindowExW(0, L"EscudoRedDash", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_DASH, g_hInst, nullptr);
    g_hTab = MakeChild(WC_TABCONTROLW, L"", TCS_FOCUSNEVER | WS_CLIPSIBLINGS, IDC_TAB);
    for (int t = 0; t < NTABS; ++t) {
        TCITEMW ti = {};
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)kTabNames[t];
        TabCtrl_InsertItem(g_hTab, t, &ti);
    }
    g_hInfo = CreateWindowExW(0, L"EscudoRedInfo", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_INFO, g_hInst, nullptr);

    for (int t = 0; t < NTABS; ++t) MakeList(t);
    SetColumns(g_tbl[TAB_CONEX], ConCols(), C_DIR, true);
    SetColumns(g_tbl[TAB_PROGS], ProgCols(), P_OUT, false);
    SetColumns(g_tbl[TAB_REGLAS], RuleCols(), -1, true);
    SetColumns(g_tbl[TAB_ACTIV], ActCols(), -1, true);

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0,
                                g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}

static void DrawPanicButton(DRAWITEMSTRUCT* di) {
    HDC dc = di->hDC;
    RECT r = di->rcItem;
    bool down = (di->itemState & ODS_SELECTED) != 0;
    COLORREF bg = g_panic ? (down ? RGB(150, 25, 35) : RGB(205, 38, 52)) : (down ? RGB(95, 20, 28) : RGB(62, 18, 24));
    FillSolid(dc, r, K_BG);
    HBRUSH b = CreateSolidBrush(bg);
    HPEN p = CreatePen(PS_SOLID, 1, K_RED);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, S(6), S(6));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
    SetBkMode(dc, TRANSPARENT);
    std::wstring t = g_panic ? L"\u26D4 QUITAR P\u00c1NICO" : L"\u26D4 MODO P\u00c1NICO";
    TextIn(dc, r, t, g_panic ? RGB(255, 255, 255) : RGB(255, 140, 140), g_hFontBold, DT_CENTER);
    if (di->itemState & ODS_FOCUS) {
        RECT f = r;
        InflateRect(&f, -S(3), -S(3));
        DrawFocusRect(dc, &f);
    }
}

// ---------------------------------------------------------------------
//  Filtro, reporte
// ---------------------------------------------------------------------
static void ApplyFilterText() {
    int len = GetWindowTextLengthW(g_hFilter);
    std::wstring t(len + 1, L'\0');
    GetWindowTextW(g_hFilter, &t[0], len + 1);
    t.resize(len);
    g_terms.clear();
    std::wstring cur;
    for (wchar_t ch : Lower(t) + L" ") {
        if (ch == L' ' || ch == L'\t') { if (!cur.empty() && cur != L"-") g_terms.push_back(cur); cur.clear(); }
        else cur += ch;
    }
    for (int i = 0; i < NTABS; ++i) ApplyView(g_tbl[i]);
    UpdateInfo();
}

static void SetFilter(const std::wstring& s) {
    SetWindowTextW(g_hFilter, s.c_str());
    ApplyFilterText();
}

static void SaveReport() {
    wchar_t file[MAX_PATH * 2] = {};
    std::wstring def = L"EscudoRed_reporte_" + NowStamp() + L".txt";
    lstrcpynW(file, def.c_str(), MAX_PATH * 2);
    wchar_t desk[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, desk);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Texto (*.txt)\0*.txt\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrInitialDir = desk;
    of.lpstrDefExt = L"txt";
    of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&of)) return;

    for (int t = 0; t < NTABS; ++t) RefreshTab(t);
    wchar_t pc[256] = {};
    DWORD n = 256;
    GetComputerNameW(pc, &n);
    std::wstring s = L"EscudoRed - Reporte del firewall\r\n";
    s += std::wstring(kCredit) + L"\r\n";
    s += L"Equipo: " + std::wstring(pc) + L"   Fecha: " + NowStamp(L"%04d-%02d-%02d %02d:%02d:%02d") + L"\r\n";
    s += Fmt(L"Salientes: %d   Entrantes: %d   Puertos abiertos: %d (%d en todas las redes)   Bloqueos: %d   Modo p\u00e1nico: %s\r\n",
             g_nOut, g_nIn, g_nListen, g_nExposed, g_blockTotal, g_panic ? L"S\u00cd" : L"no");
    s += std::wstring(L"Firewall de Windows: ") + (g_winFwOn ? L"encendido" : L"apagado") + L"\r\n";
    if (!g_terms.empty()) s += L"(Las tablas est\u00e1n filtradas por el cuadro Buscar)\r\n";
    const wchar_t* titles[NTABS] = { L"CONEXIONES", L"PROGRAMAS", L"REGLAS DE BLOQUEO", L"ACTIVIDAD Y BLOQUEOS" };
    for (int t = 0; t < NTABS; ++t) {
        s += L"\r\n=== " + std::wstring(titles[t]) + L" ===\r\n";
        s += TableText(g_tbl[t]);
    }
    RefreshTab(g_tab);
    std::string u = "\xEF\xBB\xBF" + WToUtf8(s);
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { MessageBoxW(g_hWnd, L"No se pudo guardar el archivo.", L"EscudoRed", MB_ICONERROR); return; }
    DWORD wr;
    WriteFile(f, u.data(), (DWORD)u.size(), &wr, nullptr);
    CloseHandle(f);
    SetMsg(L"Reporte guardado: " + FileNameOf(file));
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  Menús
// ---------------------------------------------------------------------
struct CtxTarget {
    std::wstring path, name, rip;
    USHORT lport = 0, rport = 0;
    int proto = 6, dir = -1;
    int ruleId = 0;
    std::wstring connKey;
    std::vector<int> progRules;
};
static CtxTarget g_ctx;

static void FillCtxFromRow(const Row& r) {
    g_ctx = CtxTarget();
    g_ctx.path = r.path;
    if (g_tab == TAB_CONEX) {
        auto it = g_conns.find(r.key);
        if (it != g_conns.end()) {
            const Conn& c = it->second;
            g_ctx.name = ProcName(c.pid);
            g_ctx.rip = c.rip;
            g_ctx.lport = c.lport;
            g_ctx.rport = c.rport;
            g_ctx.proto = c.proto;
            g_ctx.dir = c.dir;
            g_ctx.connKey = c.key;
        }
    } else if (g_tab == TAB_PROGS) {
        g_ctx.name = r.extra;
    } else if (g_tab == TAB_REGLAS) {
        g_ctx.ruleId = (int)r.pid;
    } else if (g_tab == TAB_ACTIV) {
        g_ctx.name = r.t[A_PROG];
        g_ctx.rip = r.extra;
    }
    if (g_ctx.name.empty() && !g_ctx.path.empty()) g_ctx.name = FileNameOf(g_ctx.path);
    for (auto& rule : g_rules)
        if (RuleIsProg(rule.type) && !g_ctx.path.empty() && EqualsI(rule.target, g_ctx.path)) g_ctx.progRules.push_back(rule.id);
}

static bool IpBlocked(const std::wstring& ip) {
    for (auto& r : g_rules) if (r.type == RT_IP && EqualsI(r.target, ip)) return true;
    return false;
}

static void ShowContextMenu() {
    const Row* r = SelectedRow(g_tbl[g_tab]);
    if (!r) return;
    FillCtxFromRow(*r);
    HMENU m = CreatePopupMenu();
    std::wstring prog = g_ctx.name.empty() ? L"el programa" : L"\u00ab" + g_ctx.name + L"\u00bb";

    if (g_tab == TAB_REGLAS) {
        AppendMenuW(m, MF_STRING, IDM_DEL_RULE, L"Quitar esta regla (desbloquear)\tSupr");
    } else {
        if (!g_ctx.path.empty()) {
            if (g_ctx.progRules.empty()) {
                AppendMenuW(m, MF_STRING, IDM_BLK_ALL, (L"\u26D4 Bloquear " + prog + L" (todo)\tB").c_str());
                AppendMenuW(m, MF_STRING, IDM_BLK_OUT, (L"\u25B2 Bloquear solo la SALIDA de " + prog).c_str());
                AppendMenuW(m, MF_STRING, IDM_BLK_IN, (L"\u25BC Bloquear solo la ENTRADA a " + prog).c_str());
            } else {
                AppendMenuW(m, MF_STRING, IDM_UNBLOCK_PROG, (L"\u2714 Desbloquear " + prog + L"\tB").c_str());
            }
        } else if (g_tab != TAB_ACTIV) {
            AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"(este proceso no tiene .exe: no se puede bloquear por programa)");
        }
        if (!g_ctx.rip.empty() && !IsAnyText(g_ctx.rip) && !IsLoopbackText(g_ctx.rip)) {
            if (IpBlocked(g_ctx.rip)) AppendMenuW(m, MF_STRING, IDM_UNBLOCK_IP, (L"\u2714 Desbloquear la IP " + g_ctx.rip).c_str());
            else AppendMenuW(m, MF_STRING, IDM_BLK_IP, (L"\u26D4 Bloquear la IP " + g_ctx.rip + L" (para todos los programas)").c_str());
        }
        if (g_tab == TAB_CONEX) {
            if (g_ctx.dir != D_OUT && g_ctx.lport)
                AppendMenuW(m, MF_STRING, IDM_BLK_LPORT, (L"\u26D4 Bloquear la entrada por el puerto " + PortText(g_ctx.lport, g_ctx.proto)).c_str());
            if (g_ctx.dir == D_OUT && g_ctx.rport)
                AppendMenuW(m, MF_STRING, IDM_BLK_RPORT, (L"\u26D4 Bloquear la salida al puerto " + PortText(g_ctx.rport, g_ctx.proto)).c_str());
            auto it = g_conns.find(g_ctx.connKey);
            if (it != g_conns.end() && it->second.proto == 6 && it->second.dir != D_LISTEN && !it->second.gone)
                AppendMenuW(m, MF_STRING | (it->second.fam == AF_INET ? 0 : MF_GRAYED), IDM_CUT,
                            it->second.fam == AF_INET ? L"\u2702 Cortar esta conexi\u00f3n ahora" : L"\u2702 Cortar esta conexi\u00f3n (Windows no lo permite en IPv6)");
        }
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        if (!g_ctx.name.empty() && g_tab != TAB_CONEX) AppendMenuW(m, MF_STRING, IDM_SHOWCONNS, L"Ver sus conexiones");
        if (!g_ctx.name.empty() && g_tab == TAB_CONEX) AppendMenuW(m, MF_STRING, IDM_FILTERPROG, L"Ver solo este programa (filtro)");
        if (!g_ctx.rip.empty() && !IsPrivateText(g_ctx.rip)) AppendMenuW(m, MF_STRING, IDM_WHOIS, L"\u00bfDe qui\u00e9n es esta IP? (abre el navegador)");
    }
    AppendMenuW(m, MF_STRING, IDM_COPYROW, L"Copiar fila\tCtrl+C");
    if (!g_ctx.rip.empty()) AppendMenuW(m, MF_STRING, IDM_COPYIP, L"Copiar IP remota");
    if (!g_ctx.path.empty()) {
        AppendMenuW(m, MF_STRING, IDM_COPYPATH, L"Copiar ruta del programa");
        AppendMenuW(m, MF_STRING, IDM_OPENLOC, L"Abrir ubicaci\u00f3n del archivo");
        AppendMenuW(m, MF_STRING, IDM_FILEPROPS, L"Propiedades del archivo");
    }
    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

static void ShowBlockMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_ADD_EXE, L"Bloquear un programa (.exe)...");
    AppendMenuW(m, MF_STRING, IDM_ADD_IP, L"Bloquear una IP remota...");
    AppendMenuW(m, MF_STRING, IDM_ADD_PORTIN, L"Bloquear un puerto ENTRANTE (que nadie entre por \u00e9l)...");
    AppendMenuW(m, MF_STRING, IDM_ADD_PORTOUT, L"Bloquear un puerto SALIENTE (que nadie salga por \u00e9l)...");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_rules.empty() ? MF_GRAYED : 0), IDM_CLEAR_RULES, L"Quitar TODAS las reglas");
    AppendMenuW(m, MF_STRING, IDM_OPEN_RULESFILE, L"Abrir la carpeta de reglas_escudo.txt");
    if (g_engine && g_collect == 0) {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, IDM_ENABLE_LOG, L"Activar el registro de intentos bloqueados (WFP)...");
    }
    RECT r;
    GetWindowRect(g_hBlockBtn, &r);
    TrackPopupMenu(m, TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

static void ToggleBlockSelected() {
    const Row* r = SelectedRow(g_tbl[g_tab]);
    if (!r) return;
    FillCtxFromRow(*r);
    if (g_tab == TAB_REGLAS) { RemoveRule(g_ctx.ruleId); return; }
    if (g_ctx.path.empty()) { BlockProgram(L"", RT_PROG_ALL); return; }
    if (!g_ctx.progRules.empty()) UnblockProgram(g_ctx.path);
    else BlockProgram(g_ctx.path, RT_PROG_ALL);
}

static void ShowWindowFromTray() {
    ShowWindow(g_hWnd, SW_SHOW);
    if (IsIconic(g_hWnd)) ShowWindow(g_hWnd, SW_RESTORE);
    SetForegroundWindow(g_hWnd);
}

static void OnCommand(int id, int code) {
    if (id >= IDM_UNBLOCK_RULE0 && id < IDM_UNBLOCK_RULE0 + 400) { RemoveRule(id - IDM_UNBLOCK_RULE0); return; }
    switch (id) {
    case IDC_FILTER:
        if (code == EN_CHANGE) ApplyFilterText();
        break;
    case IDC_VIEW: case IDC_ACTVIEW:
        if (code == CBN_SELCHANGE) { RefreshTab(g_tab); UpdateInfo(); SetFocus(g_tbl[g_tab].lv); }
        break;
    case IDC_HIDELOCAL: case IDC_PAUSE:
        RefreshTab(g_tab);
        UpdateInfo();
        break;
    case IDC_DNS:
        g_resolveDns = SendMessageW(g_hDns, BM_GETCHECK, 0, 0) == BST_CHECKED;
        RefreshTab(g_tab);
        break;
    case IDC_BLOCKBTN: ShowBlockMenu(); break;
    case IDC_PANIC: case IDM_TRAY_PANIC: TogglePanic(); break;
    case IDC_SAVE: case IDM_SAVE: SaveReport(); break;
    case IDM_REFRESH: Tick(); break;
    case IDM_FOCUSFILTER: SetFocus(g_hFilter); SendMessageW(g_hFilter, EM_SETSEL, 0, -1); break;
    case IDM_CLEARFILTER: SetFilter(L""); break;
    case IDM_TAB1: SelectTab(0); break;
    case IDM_TAB2: SelectTab(1); break;
    case IDM_TAB3: SelectTab(2); break;
    case IDM_TAB4: SelectTab(3); break;
    case IDM_COPYROW:
        if (GetFocus() == g_hFilter) { SendMessageW(g_hFilter, WM_COPY, 0, 0); break; }
        if (const Row* r = SelectedRow(g_tbl[g_tab])) { CopyToClipboard(RowText(*r)); SetMsg(L"Fila copiada"); UpdateStatus(); }
        break;
    case IDM_COPYPATH: CopyToClipboard(g_ctx.path); break;
    case IDM_COPYIP: CopyToClipboard(g_ctx.rip); break;
    case IDM_OPENLOC: OpenInExplorer(g_ctx.path); break;
    case IDM_FILEPROPS: {
        SHELLEXECUTEINFOW sei = { sizeof(sei) };
        sei.fMask = SEE_MASK_INVOKEIDLIST;
        sei.lpVerb = L"properties";
        sei.lpFile = g_ctx.path.c_str();
        sei.hwnd = g_hWnd;
        ShellExecuteExW(&sei);
        break;
    }
    case IDM_WHOIS: {
        std::wstring url = L"https://ipinfo.io/" + g_ctx.rip;
        ShellExecuteW(g_hWnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }
    case IDM_BLK_ALL: BlockProgram(g_ctx.path, RT_PROG_ALL); break;
    case IDM_BLK_OUT: BlockProgram(g_ctx.path, RT_PROG_OUT); break;
    case IDM_BLK_IN: BlockProgram(g_ctx.path, RT_PROG_IN); break;
    case IDM_UNBLOCK_PROG: UnblockProgram(g_ctx.path); break;
    case IDM_BLK_IP: BlockIp(g_ctx.rip, g_ctx.name.empty() ? L"" : L"visto con " + g_ctx.name); break;
    case IDM_UNBLOCK_IP: UnblockIp(g_ctx.rip); break;
    case IDM_BLK_LPORT: BlockPort(g_ctx.lport, true); break;
    case IDM_BLK_RPORT: BlockPort(g_ctx.rport, false); break;
    case IDM_DEL_RULE: RemoveRule(g_ctx.ruleId); break;
    case IDM_CUT: {
        std::wstring key = g_ctx.connKey;
        int n = CutTcp([&](const Conn& c) { return c.key == key; });
        SetMsg(n ? L"Conexi\u00f3n cortada (el programa puede volver a conectarse si no lo bloqueas)" : L"No se pudo cortar (ya se cerr\u00f3 o falta permiso)");
        Tick();
        break;
    }
    case IDM_FILTERPROG:
        SetFilter(Lower(g_ctx.name));
        break;
    case IDM_SHOWCONNS: {
        std::wstring n = Lower(g_ctx.name);
        SendMessageW(g_hView, CB_SETCURSEL, 0, 0);
        SelectTab(TAB_CONEX);
        SetFilter(n);
        break;
    }
    case IDM_ADD_EXE: AskBlockExe(); break;
    case IDM_ADD_IP: AskBlockIp(); break;
    case IDM_ADD_PORTIN: AskBlockPort(true); break;
    case IDM_ADD_PORTOUT: AskBlockPort(false); break;
    case IDM_CLEAR_RULES:
        if (MessageBoxW(g_hWnd, Fmt(L"\u00bfQuitar las %d reglas? Todo vuelve a estar permitido.", (int)g_rules.size()).c_str(), L"EscudoRed",
                        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
            std::vector<int> ids;
            for (auto& r : g_rules) ids.push_back(r.id);
            for (int i : ids) RemoveRule(i);
        }
        break;
    case IDM_OPEN_RULESFILE:
        if (!FileExists(RulesFile())) SaveRules();
        OpenInExplorer(RulesFile());
        break;
    case IDM_ENABLE_LOG:
        if (MessageBoxW(g_hWnd, L"En este equipo el registro de eventos de WFP est\u00e1 apagado, as\u00ed que Windows no avisa a EscudoRed "
                                L"cuando bloquea algo (los bloqueos funcionan igual, pero el contador se queda en 0).\n\n"
                                L"Esto lo enciende para todo el sistema (es lo normal en Windows y queda encendido aunque cierres EscudoRed). "
                                L"Se puede volver a apagar con:\n  netsh wfp set options netevents=off\n\n\u00bfEncenderlo?",
                        L"EscudoRed", MB_YESNO | MB_ICONQUESTION) == IDYES) {
            DWORD e = WfpEnableNetEvents();
            if (e == ERROR_SUCCESS) { SetMsg(L"Registro de intentos bloqueados activado"); Log(A_RULE, L"\u25CF Registro WFP activado", K_GREEN); }
            else MessageBoxW(g_hWnd, Fmt(L"Windows no dej\u00f3 cambiar la opci\u00f3n (error 0x%08lX).\n\nPrueba en PowerShell como administrador:\n  netsh wfp set options netevents=on", e).c_str(),
                             L"EscudoRed", MB_ICONERROR);
            UpdateInfo();
            UpdateStatus();
            InvalidateRect(g_hDash, nullptr, FALSE);
        }
        break;
    case IDM_TRAY_SHOW: ShowWindowFromTray(); break;
    case IDM_TRAY_EXIT: DestroyWindow(g_hWnd); break;
    }
}

static LRESULT OnNotify(NMHDR* nh) {
    if (nh->idFrom == IDC_TAB) {
        if (nh->code == TCN_SELCHANGE) OnTabChanged();
        return 0;
    }
    int tab = (int)nh->idFrom - IDC_LIST0;
    if (tab < 0 || tab >= NTABS) return 0;
    Table& t = g_tbl[tab];
    switch (nh->code) {
    case LVN_GETDISPINFOW:
        TableDispInfo(t, (NMLVDISPINFOW*)nh);
        return 0;
    case NM_CUSTOMDRAW:
        return TableCustomDraw(t, (NMLVCUSTOMDRAW*)nh);
    case LVN_COLUMNCLICK:
        OnColumnClick(t, ((NMLISTVIEW*)nh)->iSubItem);
        return 0;
    case NM_RCLICK:
        ShowContextMenu();
        return 0;
    case NM_DBLCLK:
        if (tab == TAB_PROGS || tab == TAB_REGLAS) ToggleBlockSelected();
        else if (const Row* r = SelectedRow(t)) { FillCtxFromRow(*r); ShowContextMenu(); }
        return 0;
    case LVN_KEYDOWN: {
        WORD k = ((NMLVKEYDOWN*)nh)->wVKey;
        if (k == 'B') ToggleBlockSelected();
        else if (k == VK_DELETE && tab == TAB_REGLAS) ToggleBlockSelected();
        else if (k == VK_APPS) ShowContextMenu();
        return 0;
    }
    }
    return 0;
}

// ---------------------------------------------------------------------
//  Eventos de bloqueo (llegan desde WFP)
// ---------------------------------------------------------------------
static void OnDropEvent(DropEvent* d) {
    InterlockedDecrement(&g_dropPending);
    bool inbound = false;
    Rule* r = RuleByFilter(d->filterId, &inbound);
    if (!r) inbound = d->layerId >= 44 && d->layerId <= 47;
    SYSTEMTIME st, lt;
    FileTimeToSystemTime(&d->when, &st);
    SystemTimeToTzSpecificLocalTime(nullptr, &st, &lt);
    std::wstring when = Fmt(L"%02d:%02d:%02d", lt.wHour, lt.wMinute, lt.wSecond);
    std::wstring proto = d->proto == 6 ? L"TCP" : d->proto == 17 ? L"UDP" : d->proto == 1 ? L"ICMP" : d->proto == 58 ? L"ICMPv6" : Fmt(L"%d", d->proto);
    std::wstring name = d->app.empty() ? L"" : FileNameOf(d->app);
    std::wstring local = EndpointText(d->lip, d->lport), remote = EndpointText(d->rip, d->rport);
    std::wstring src = inbound ? remote : local, dst = inbound ? local : remote;
    if (r) {
        r->hits++;
        g_blockTotal++;
        g_blockSec++;
        g_lastBlockTick = GetTickCount64();
        if (!d->app.empty()) {
            auto it = g_progs.find(Lower(d->app));
            if (it != g_progs.end()) it->second.hits++;
        }
        std::wstring who = name.empty() ? L"algo" : name;
        g_lastBlock = inbound ? (remote + L" \u2192 " + who + L" :" + Fmt(L"%u", d->lport)) : (who + L" \u2192 " + remote);
        Log(A_BLOCK, inbound ? L"\u26D4 BLOQUEADO (entrada)" : L"\u26D4 BLOQUEADO (salida)", K_RED, name, proto, src, dst,
            std::wstring(L"regla: ") + RuleTypeText(r->type) + L" " + (RuleIsProg(r->type) ? FileNameOf(r->target) : r->target) +
                (inbound ? L"" : L"   " + HostOf(d->rip)),
            d->app, d->rip, when);
        if (!IsWindowVisible(g_hWnd) && GetTickCount64() - g_lastBalloon > 15000) {
            g_lastBalloon = GetTickCount64();
            Balloon(L"EscudoRed bloque\u00f3 una conexi\u00f3n", g_lastBlock);
        }
    } else {
        g_sysDrops++;
        Log(A_SYS, L"Descartado por Windows", K_DIM, name, proto, src, dst, Fmt(L"filtro de Windows %llu (no es de EscudoRed)", d->filterId), d->app, d->rip, when);
    }
    delete d;
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static void AddTray() {
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hWnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    lstrcpynW(g_nid.szTip, L"EscudoRed", 128);
    if (!Shell_NotifyIconW(NIM_ADD, &g_nid)) g_nid.hWnd = nullptr;
}

static void TrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_TRAY_SHOW, L"Mostrar EscudoRed");
    AppendMenuW(m, MF_STRING, IDM_TRAY_PANIC, g_panic ? L"Quitar el modo p\u00e1nico" : L"\u26D4 Modo p\u00e1nico (cortar todo)");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_TRAY_EXIT, L"Salir (quita los bloqueos)");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hWnd);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        BuildDevMap();
        WfpOpen();
        LoadRules();
        if (!g_rules.empty()) Log(A_RULE, L"\u271A Reglas cargadas", K_RED, L"", L"", L"", L"", Fmt(L"%d reglas de reglas_escudo.txt aplicadas", (int)g_rules.size()));
        Log(A_RULE, L"\u25CF EscudoRed iniciado", K_GREEN, L"", L"", L"", L"",
            g_engine ? std::wstring(L"motor WFP abierto (sesi\u00f3n din\u00e1mica)") : g_wfpError);
        SampleServices();
        SampleWinFw();
        SampleProcesses();
        SampleConns();
        SampleTraffic();
        AddTray();
        OnTabChanged();
        UpdateStatus();
        SetTimer(h, TIMER_TICK, 1000, nullptr);
        SetTimer(h, TIMER_FAST, 400, nullptr);
        return 0;
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED && g_nid.hWnd) {
            ShowWindow(h, SW_HIDE);
            static bool told = false;
            if (!told) { told = true; Balloon(L"EscudoRed sigue protegiendo", L"Est\u00e1 aqu\u00ed en la bandeja. Clic para abrirlo."); }
            return 0;
        }
        Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(1120);
        mm->ptMinTrackSize.y = S(620);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_TICK) Tick();
        else if (wp == TIMER_FAST && g_actDirty && g_tab == TAB_ACTIV && !Paused()) { RefreshTab(TAB_ACTIV); UpdateInfo(); InvalidateRect(g_hDash, nullptr, FALSE); }
        return 0;
    case WM_APP_NETEVENT:
        OnDropEvent((DropEvent*)lp);
        return 0;
    case WM_APP_DNS:
        return 0;   // se ve en el siguiente refresco
    case WM_APP_TRAY:
        if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK || lp == NIN_BALLOONUSERCLICK) ShowWindowFromTray();
        else if (lp == WM_RBUTTONUP) TrayMenu();
        return 0;
    case WM_DRAWITEM:
        if (wp == IDC_PANIC) { DrawPanicButton((DRAWITEMSTRUCT*)lp); return TRUE; }
        break;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY:
        return OnNotify((NMHDR*)lp);
    case WM_COMMAND:
        OnCommand(LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_CLOSE: {
        int nr = 0;
        for (auto& r : g_rules) if (r.error.empty()) nr++;
        if (nr && g_nid.hWnd) {
            int a = MessageBoxW(h, Fmt(L"Tienes %d bloqueo(s) activos.\n\nSi cierras EscudoRed, Windows los quita hasta que lo vuelvas a abrir "
                                       L"(las reglas quedan guardadas).\n\n\u00bfCerrar de todos modos?\n\nS\u00ed = cerrar     No = seguir protegiendo desde la bandeja",
                                       nr).c_str(),
                                L"EscudoRed", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
            if (a == IDCANCEL) return 0;
            if (a == IDNO) { ShowWindow(h, SW_HIDE); return 0; }
        }
        DestroyWindow(h);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(h, TIMER_TICK);
        KillTimer(h, TIMER_FAST);
        if (g_nid.hWnd) Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_hWnd = nullptr;
        WfpClose();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static HICON LoadAppIcon(int size) {
    return (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    // Una sola instancia: si ya está abierto, se muestra ese
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\EscudoRed_tio_sistemas");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(L"EscudoRedMain", nullptr)) {
            ShowWindow(other, SW_SHOW);
            ShowWindow(other, SW_RESTORE);
            SetForegroundWindow(other);
        }
        return 0;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    InitializeCriticalSection(&g_dnsLock);
    g_dnsEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CloseHandle(CreateThread(nullptr, 0, DnsThread, nullptr, 0, nullptr));

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_TAB_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);
    g_elevated = IsElevated();

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_hFont = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_BOLD;
    g_hFontBold = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(30);
    g_hFontBig = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(17);
    g_hFontTitle = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.92);
    g_hFontSmall = CreateFontIndirectW(&lf);

    DarkInit();
    LoadWallpaper();
    HICON iconBig = LoadAppIcon(GetSystemMetrics(SM_CXICON));
    HICON iconSmall = LoadAppIcon(GetSystemMetrics(SM_CXSMICON));

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"EscudoRedMain";
    wc.hIcon = iconBig;
    wc.hIconSm = iconSmall;
    RegisterClassExW(&wc);

    WNDCLASSEXW dc = {};
    dc.cbSize = sizeof(dc);
    dc.lpfnWndProc = DashProc;
    dc.hInstance = hInst;
    dc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    dc.lpszClassName = L"EscudoRedDash";
    RegisterClassExW(&dc);
    dc.lpfnWndProc = InfoProc;
    dc.lpszClassName = L"EscudoRedInfo";
    RegisterClassExW(&dc);
    dc.lpfnWndProc = InputProc;
    dc.lpszClassName = L"EscudoRedInput";
    dc.hbrBackground = CreateSolidBrush(K_BG);
    dc.hIcon = iconBig;
    RegisterClassExW(&dc);

    std::wstring title = L"EscudoRed \u2014 Firewall en tiempo real";
    if (g_elevated) title += L"  [Administrador]";
    title += std::wstring(L"   \u00B7   ") + kCredit;

    int w = S(1360), ht = S(860);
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
        { FVIRTKEY, VK_F5, IDM_REFRESH },
        { FVIRTKEY | FCONTROL, 'F', IDM_FOCUSFILTER },
        { FVIRTKEY | FCONTROL, 'C', IDM_COPYROW },
        { FVIRTKEY | FCONTROL, 'S', IDM_SAVE },
        { FVIRTKEY, VK_ESCAPE, IDM_CLEARFILTER },
        { FVIRTKEY | FCONTROL, '1', IDM_TAB1 },
        { FVIRTKEY | FCONTROL, '2', IDM_TAB2 },
        { FVIRTKEY | FCONTROL, '3', IDM_TAB3 },
        { FVIRTKEY | FCONTROL, '4', IDM_TAB4 },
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
    if (mtx) CloseHandle(mtx);
    return (int)msg.wParam;
}
