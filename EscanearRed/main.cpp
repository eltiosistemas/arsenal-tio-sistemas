// =====================================================================
//  EscanearRed - Escáner de red (estilo nmap) + recon en vivo (estilo ticker)
//  Modo oscuro, varios tipos de escaneo, sin drivers ni dependencias.
//
//  Tipos de escaneo: descubrimiento (ARP + ICMP + TCP), ARP, ping ICMP,
//  TCP Connect, rápido, todos los puertos, UDP con sondas reales,
//  versiones de servicios (banners), intenso y lista.
//  Recon en vivo: vigila la red local y avisa de equipos nuevos/perdidos.
//
//  Úsalo solo en redes y equipos tuyos o con permiso del dueño.
//  C++17 + Win32 API. MSVC o MinGW-w64. Windows Vista a 11.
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
#define FD_SETSIZE 512
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#define _WINSOCK_DEPRECATED_NO_WARNINGS

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <uxtheme.h>
#define SECURITY_WIN32
#include <security.h>
#include <schannel.h>
#include <wincrypt.h>

#include <string>
#include <vector>
#include <ole2.h>
#include <olectl.h>
#include <cmath>

// Firma de autor (título, barra de estado y propiedades del .exe)
static const wchar_t* kCredit = L"Created by @tio.sistemas (TikTok)";
#include <deque>
#include <map>
#include <set>
#include <unordered_map>
#include <algorithm>
#include <thread>
#include <atomic>
#include <mutex>
#include <functional>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cwchar>

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "iphlpapi.lib")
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
#pragma comment(lib, "secur32.lib")
#pragma comment(lib, "crypt32.lib")
#endif

// ---------------------------------------------------------------------
//  Paleta (modo oscuro)
// ---------------------------------------------------------------------
static const COLORREF C_BG      = RGB(15, 17, 22);
static const COLORREF C_PANEL   = RGB(21, 24, 31);
static const COLORREF C_PANEL2  = RGB(25, 28, 36);
static const COLORREF C_INPUT   = RGB(30, 34, 44);
static const COLORREF C_BORDER  = RGB(48, 54, 68);
static const COLORREF C_BAR     = RGB(10, 12, 16);
static const COLORREF C_TEXT    = RGB(222, 228, 238);
static const COLORREF C_TEXT2   = RGB(175, 184, 200);
static const COLORREF C_DIM     = RGB(120, 130, 148);
static const COLORREF C_GREEN   = RGB(80, 230, 140);
static const COLORREF C_CYAN    = RGB(90, 195, 255);
static const COLORREF C_RED     = RGB(255, 100, 100);
static const COLORREF C_YELLOW  = RGB(245, 205, 90);
static const COLORREF C_ORANGE  = RGB(255, 160, 80);
static const COLORREF C_MAGENTA = RGB(220, 130, 255);
static const COLORREF C_BLUE    = RGB(110, 150, 255);

// ---------------------------------------------------------------------
//  Identificadores
// ---------------------------------------------------------------------
enum {
    IDC_TARGET = 100, IDC_TYPE, IDC_PORTS, IDC_TIMING, IDC_SCAN, IDC_STOP, IDC_PN, IDC_NAMES, IDC_RECON,
    IDC_EXPORT, IDC_CLEAR, IDC_TAB0, IDC_TAB1, IDC_TAB2, IDC_TAB3, IDC_HOSTS, IDC_PORTLIST, IDC_TICKLIST,
    IDC_OUTPUT, IDC_TICKER, IDC_STATUS, IDC_LBL1, IDC_LBL2, IDC_LBL3, IDC_LBL4, IDC_DESC,

    IDM_COPYIP = 300, IDM_COPYMAC, IDM_COPYROW, IDM_BROWSER, IDM_SCANHOST, IDM_SHOWPORTS, IDM_COPYADDR,
    IDM_TAB1, IDM_TAB2, IDM_TAB3, IDM_TAB4, IDM_SCAN, IDM_ESC, IDM_EXPORT, IDM_RECON, IDM_FOCUSTARGET,
    IDM_FORGET, IDM_FORGETALL,
    IDC_SEENLIST = 400, IDC_SEENTITLE
};
enum { TIMER_UI = 1, TIMER_SEC = 2 };
enum { TAB_HOSTS = 0, TAB_PORTS, TAB_TICKER, TAB_OUTPUT, NTABS };
enum { K_NORMAL = 0, K_PRIMARY, K_DANGER, K_TOGGLE, K_TAB };

enum { H_STATE = 0, H_IP, H_NAME, H_MAC, H_VENDOR, H_OS, H_TTL, H_RTT, H_PORTS, H_METHOD, H_SEEN, NHCOLS };
enum { P_IP = 0, P_PORT, P_PROTO, P_STATE, P_SVC, P_VER, P_HOST, NPCOLS };
enum { T_TIME = 0, T_TAG, T_TEXT, NTCOLS };
enum { S_STATE = 0, S_IP, S_MAC, S_VENDOR, S_NAME, S_FIRST, S_LAST, S_COUNT, NSCOLS };
static const int TAB_SEEN = 10;   // tabla "Hosts vistos" (dentro de la pestaña Ticker)

enum { ST_OPEN = 0, ST_CLOSED, ST_FILTERED, ST_OPENFILTERED };
enum { M_ARP = 1, M_ICMP = 2, M_TCP = 4, M_RECON = 8, M_PN = 16 };

// ---------------------------------------------------------------------
//  Tipos de escaneo y velocidades
// ---------------------------------------------------------------------
enum { SC_DISC = 0, SC_ARP, SC_ICMP, SC_TCP, SC_FAST, SC_ALL, SC_UDP, SC_VERSION, SC_INTENSE, SC_LIST, NSCANS };

struct ScanType { const wchar_t* name; const wchar_t* flag; const wchar_t* desc; };
static const ScanType kScans[NSCANS] = {
    { L"Descubrimiento de hosts", L"-sn",
      L"Encuentra qué equipos están encendidos: ARP (red local) + ping ICMP + sondeo TCP. No escanea puertos." },
    { L"Barrido ARP (red local)", L"-PR",
      L"Pregunta por ARP \"¿quién tiene esta IP?\". Solo red local, pero encuentra equipos aunque tengan firewall." },
    { L"Barrido ping ICMP", L"-sn -PE",
      L"Ping clásico (eco ICMP). Rápido, pero los Windows con firewall no responden." },
    { L"TCP Connect", L"-sT",
      L"Conecta a cada puerto. abierto = acepta, cerrado = rechaza (RST), filtrado = no responde (firewall)." },
    { L"Rápido (30 puertos)", L"-F",
      L"TCP Connect solo a los 30 puertos más comunes. Ideal para barrer toda la red en segundos." },
    { L"Todos los puertos", L"-p-",
      L"TCP Connect a los 65535 puertos. Tarda: úsalo contra uno o pocos equipos." },
    { L"UDP", L"-sU",
      L"Sondas UDP reales (DNS, NTP, NetBIOS, SNMP, SSDP, mDNS, TFTP, OpenVPN). Sin respuesta = abierto|filtrado." },
    { L"Versiones de servicios", L"-sV",
      L"TCP Connect + lee el banner de cada servicio abierto (SSH, servidor HTTP y título, FTP, SMTP, MySQL, RDP...)." },
    { L"Intenso", L"-A",
      L"Puertos 1-1024 + comunes, versiones de servicios, nombres NetBIOS/DNS y sistema operativo estimado." },
    { L"Lista (sin enviar nada)", L"-sL",
      L"Solo lista los objetivos y busca sus nombres DNS. No envía ningún paquete a los equipos." },
};

struct Timing { const wchar_t* name; const wchar_t* flag; int timeout; int threads; int batch; int hostThreads; };
static const Timing kTimings[] = {
    { L"T1 Sigiloso",  L"-T1", 3000, 1, 16, 8 },
    { L"T2 Educado",   L"-T2", 2000, 2, 64, 16 },
    { L"T3 Normal",    L"-T3", 1200, 8, 128, 64 },
    { L"T4 Agresivo",  L"-T4", 700, 16, 256, 128 },
    { L"T5 Locura",    L"-T5", 400, 16, 500, 256 },
};
static const int NTIMINGS = (int)(sizeof(kTimings) / sizeof(kTimings[0]));

// Puertos TCP más comunes, ordenados por popularidad aproximada (los 30 primeros = escaneo rápido)
static const USHORT kTopTcp[] = {
    80, 443, 22, 21, 23, 25, 53, 445, 139, 135, 3389, 110, 143, 8080, 3306, 8443, 5900, 993, 995, 1723,
    111, 587, 465, 8000, 8888, 5432, 6379, 1433, 27017, 9100,
    81, 88, 113, 119, 179, 389, 514, 515, 548, 554, 631, 636, 873, 902, 990, 1025, 1080, 1194, 1521, 1883,
    2000, 2049, 2082, 2083, 2222, 2375, 2376, 3000, 3128, 3268, 3690, 4443, 4444, 5000, 5001, 5060, 5222,
    5357, 5555, 5601, 5672, 5800, 5901, 5985, 5986, 6000, 6443, 7000, 7070, 7547, 8008, 8009, 8081, 8086,
    8088, 8181, 8200, 8291, 9000, 9001, 9042, 9090, 9091, 9200, 9300, 9443, 9999, 10000, 10250, 11211,
    32400, 49152, 49153, 62078,
};
static const USHORT kTopUdp[] = { 53, 67, 69, 123, 137, 138, 161, 500, 514, 520, 1194, 1900, 4500, 5353, 5355 };
static const USHORT kPingPorts[] = { 80, 443, 22, 445, 3389, 139, 8080, 53, 5000, 62078 };

// ---------------------------------------------------------------------
//  Datos
// ---------------------------------------------------------------------
struct PortInfo {
    USHORT port = 0;
    bool udp = false;
    int state = ST_OPEN;
    std::wstring service, version;
};

struct Host {
    DWORD ip = 0;                // orden de host
    bool up = false, lost = false, listed = false, self = false, gateway = false, reconKnown = false;
    bool hasMac = false;
    BYTE mac[6] = {};
    std::wstring dns, nb, vendor;
    int ttl = 0, rtt = -1;
    unsigned methods = 0;
    ULONGLONG firstSeen = 0, lastSeen = 0, lastActive = 0;
    std::vector<PortInfo> ports;
    int tcpClosed = 0, tcpFiltered = 0, tcpInferred = 0, udpClosed = 0, udpOF = 0;
};

struct Ev {
    int type = 0;
    DWORD ip = 0;
    int a = 0, b = 0, c = 0, d = 0;
    bool hasMac = false;
    BYTE mac[6] = {};
    std::wstring s1, s2;
};
enum { EV_HOSTUP = 1, EV_DNS, EV_NB, EV_PORT, EV_PORTSUM, EV_LOG, EV_PHASE, EV_DONE, EV_RECON, EV_SWEEP, EV_LISTED };

struct TLine { std::wstring time, tag, text; COLORREF color; };

struct LocalNet {
    bool ok = false;
    DWORD ip = 0, mask = 0, gw = 0;     // orden de host
    int prefix = 24;
    ULONG ifIndex = 0;
    BYTE mac[6] = {};
    std::wstring ifName;
};

struct ScanParams {
    int type = SC_DISC, timing = 2;
    bool pn = false, names = true;
    std::vector<DWORD> targets;
    std::vector<USHORT> ports;
    std::wstring targetText, portsText;
};

// ---------------------------------------------------------------------
//  Estado global
// ---------------------------------------------------------------------
static HINSTANCE g_hInst;
static HWND g_hWnd, g_hTarget, g_hType, g_hPorts, g_hTiming, g_hScan, g_hStop, g_hPn, g_hNames, g_hRecon,
            g_hExport, g_hClear, g_hTabs[NTABS], g_hHosts, g_hPortList, g_hTickList, g_hOutput, g_hTicker,
            g_hStatus, g_hLbl[4], g_hDesc;
static HFONT g_font, g_fontBold, g_fontMono, g_fontSmall;
static HBRUSH g_brBg, g_brPanel, g_brInput;
static HACCEL g_hAccel;
static double g_scale = 1.0;
static int g_tab = TAB_HOSTS;
static int g_fontH = 16;
static DWORD g_winBuild = 0;
static RECT g_frameTarget, g_framePorts;

static LocalNet g_net;
static std::map<DWORD, Host> g_hosts;
static std::vector<DWORD> g_hostRows;
struct PortRow { DWORD ip; size_t idx; };
static std::vector<PortRow> g_portRows;
static std::deque<TLine> g_tick;
static DWORD g_portFilter = 0;
static int g_hSortCol = H_IP, g_pSortCol = P_IP;
static bool g_hSortAsc = true, g_pSortAsc = true;
static bool g_hostsDirty = false, g_portsDirty = false, g_tickDirty = false, g_outputDirty = true;

static std::mutex g_evLock;
static std::vector<Ev> g_evq;
static std::atomic<bool> g_stop(false), g_scanning(false), g_reconOn(false), g_reconStop(false);
static std::atomic<long long> g_probes(0);
static std::atomic<int> g_progDone(0), g_progTotal(0);
static std::thread g_scanThread, g_reconThread;
static std::wstring g_phase = L"Listo";
static ULONGLONG g_scanStart = 0, g_scanElapsed = 0;
static ScanParams g_lastParams;
static bool g_haveScan = false;
static int g_reconNew = 0, g_reconLost = 0;
static ULONGLONG g_reconStart = 0, g_lastTickerLine = 0;
static std::unordered_map<DWORD, std::wstring> g_ouiExtra;

// Historial de hosts vistos (se guarda en disco)
struct Seen {
    std::wstring key, ip, mac, vendor, name;
    ULONGLONG first = 0, last = 0;   // segundos Unix
    int count = 0;                   // veces que apareció (conexiones)
    bool online = false;             // aparición en curso (solo en esta sesión)
};
static std::map<std::wstring, Seen> g_seen;
static std::vector<std::wstring> g_seenRows;
static HWND g_hSeenList, g_hSeenTitle;
static int g_sSortCol = S_LAST;
static bool g_sSortAsc = false, g_seenDirty = true, g_seenSaveDirty = false;
static std::wstring g_seenFile;
static ULONGLONG g_seenLastSave = 0;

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

static std::wstring IpStr(DWORD ip) {
    return Fmt(L"%u.%u.%u.%u", (ip >> 24) & 255, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

static std::wstring MacStr(const BYTE* m) {
    return Fmt(L"%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static std::wstring NowText() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return Fmt(L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
}

static std::wstring TickText(ULONGLONG t) {   // GetTickCount64 -> hora local
    if (!t) return L"";
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULONGLONG now = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    now -= (GetTickCount64() - t) * 10000ULL;
    FILETIME u = { (DWORD)now, (DWORD)(now >> 32) }, l;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&u, &l);
    FileTimeToSystemTime(&l, &st);
    return Fmt(L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
}

static std::wstring Widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    UINT cp = CP_UTF8;
    if (n <= 0) { cp = 1252; n = MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), nullptr, 0); }
    std::wstring w(n, L'\0');
    MultiByteToWideChar(cp, cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::wstring Trim(std::wstring s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

static std::wstring Lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}

// Deja solo caracteres imprimibles (para banners)
static std::wstring CleanLine(const std::string& raw, size_t maxLen = 140) {
    std::string line;
    for (char ch : raw) {
        if (ch == '\r' || ch == '\n') { if (!line.empty()) break; else continue; }
        unsigned char u = (unsigned char)ch;
        line += (u < 32 || u == 127) ? '.' : ch;
        if (line.size() >= maxLen) break;
    }
    return Trim(Widen(line));
}

static std::wstring GetText(HWND h) {
    int len = GetWindowTextLengthW(h);
    std::wstring t(len + 1, L'\0');
    GetWindowTextW(h, &t[0], len + 1);
    t.resize(len);
    return t;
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

static void Post(Ev&& e) {
    std::lock_guard<std::mutex> l(g_evLock);
    g_evq.push_back(std::move(e));
}

static void Log(const wchar_t* tag, const std::wstring& text) {
    Ev e;
    e.type = EV_LOG;
    e.s1 = tag;
    e.s2 = text;
    Post(std::move(e));
}

static void Phase(const std::wstring& text, int total) {
    g_progDone = 0;
    g_progTotal = total;
    Ev e;
    e.type = EV_PHASE;
    e.s1 = text;
    Post(std::move(e));
}

static bool InLocalNet(DWORD ip) {
    return g_net.ok && (ip & g_net.mask) == (g_net.ip & g_net.mask);
}

// ---------------------------------------------------------------------
//  Servicios conocidos y fabricantes (OUI)
// ---------------------------------------------------------------------
static const wchar_t* ServiceName(USHORT p, bool udp) {
    if (udp) {
        switch (p) {
        case 53: return L"domain";     case 67: return L"dhcps";       case 68: return L"dhcpc";
        case 69: return L"tftp";       case 123: return L"ntp";        case 137: return L"netbios-ns";
        case 138: return L"netbios-dgm"; case 161: return L"snmp";     case 162: return L"snmptrap";
        case 500: return L"isakmp";    case 514: return L"syslog";     case 520: return L"rip";
        case 1194: return L"openvpn";  case 1900: return L"upnp-ssdp"; case 3702: return L"ws-discovery";
        case 4500: return L"ipsec-nat-t"; case 5353: return L"mdns";   case 5355: return L"llmnr";
        case 51820: return L"wireguard";
        }
        return L"";
    }
    switch (p) {
    case 21: return L"ftp";            case 22: return L"ssh";             case 23: return L"telnet";
    case 25: return L"smtp";           case 53: return L"domain";          case 80: return L"http";
    case 81: return L"http-alt";       case 88: return L"kerberos";        case 110: return L"pop3";
    case 111: return L"rpcbind";       case 113: return L"ident";          case 119: return L"nntp";
    case 135: return L"msrpc";         case 139: return L"netbios-ssn";    case 143: return L"imap";
    case 179: return L"bgp";           case 389: return L"ldap";           case 443: return L"https";
    case 445: return L"microsoft-ds";  case 465: return L"smtps";          case 514: return L"shell";
    case 515: return L"printer";       case 548: return L"afp";            case 554: return L"rtsp";
    case 587: return L"submission";    case 631: return L"ipp";            case 636: return L"ldaps";
    case 873: return L"rsync";         case 902: return L"vmware-auth";    case 990: return L"ftps";
    case 993: return L"imaps";         case 995: return L"pop3s";          case 1025: return L"msrpc-alt";
    case 1080: return L"socks";        case 1194: return L"openvpn";       case 1433: return L"ms-sql-s";
    case 1521: return L"oracle";       case 1723: return L"pptp";          case 1883: return L"mqtt";
    case 2000: return L"cisco-sccp";   case 2049: return L"nfs";           case 2082: return L"cpanel";
    case 2083: return L"cpanel-ssl";   case 2222: return L"ssh-alt";       case 2375: return L"docker";
    case 2376: return L"docker-ssl";   case 3000: return L"http-dev";      case 3128: return L"squid-http";
    case 3268: return L"globalcat";    case 3306: return L"mysql";         case 3389: return L"ms-wbt-server";
    case 3690: return L"svn";          case 4443: return L"https-alt";     case 4444: return L"krb524";
    case 5000: return L"upnp";         case 5001: return L"commplex";      case 5060: return L"sip";
    case 5222: return L"xmpp";         case 5357: return L"wsdapi";        case 5432: return L"postgresql";
    case 5555: return L"adb";          case 5601: return L"kibana";        case 5672: return L"amqp";
    case 5800: return L"vnc-http";     case 5900: return L"vnc";           case 5901: return L"vnc-1";
    case 5985: return L"winrm";        case 5986: return L"winrm-ssl";     case 6000: return L"x11";
    case 6379: return L"redis";        case 6443: return L"kubernetes";    case 7000: return L"afs3/airplay";
    case 7070: return L"realserver";   case 7547: return L"tr-069";        case 8000: return L"http-alt";
    case 8008: return L"http";         case 8009: return L"ajp13";         case 8080: return L"http-proxy";
    case 8081: return L"http-alt";     case 8086: return L"influxdb";      case 8088: return L"http-alt";
    case 8181: return L"http-alt";     case 8200: return L"http-alt";      case 8291: return L"winbox";
    case 8443: return L"https-alt";    case 8888: return L"http-alt";      case 9000: return L"cslistener";
    case 9001: return L"tor-orport";   case 9042: return L"cassandra";     case 9090: return L"http-admin";
    case 9091: return L"transmission"; case 9100: return L"jetdirect";     case 9200: return L"elasticsearch";
    case 9300: return L"elastic-node"; case 9443: return L"https-alt";     case 9999: return L"abyss";
    case 10000: return L"webmin";      case 10250: return L"kubelet";      case 11211: return L"memcached";
    case 27017: return L"mongodb";     case 32400: return L"plex";         case 49152: return L"unknown-rpc";
    case 49153: return L"unknown-rpc"; case 62078: return L"iphone-sync";
    }
    return L"";
}

static bool IsTlsPort(USHORT p) {
    switch (p) {
    case 443: case 465: case 636: case 853: case 990: case 993: case 995: case 2083: case 2376: case 4443:
    case 5986: case 6443: case 8443: case 9443: case 10250:
        return true;
    }
    return false;
}

static bool IsHttpPort(USHORT p) {
    switch (p) {
    case 80: case 81: case 591: case 2082: case 3000: case 3128: case 5000: case 5357: case 5800: case 7070:
    case 8000: case 8008: case 8080: case 8081: case 8086: case 8088: case 8181: case 8200: case 8888:
    case 9000: case 9090: case 9091: case 9200: case 10000: case 32400: case 2375:
        return true;
    }
    return false;
}

struct Oui { DWORD prefix; const wchar_t* vendor; };
static const Oui kOui[] = {
    { 0x005056, L"VMware" }, { 0x000C29, L"VMware" }, { 0x000569, L"VMware" }, { 0x080027, L"VirtualBox" },
    { 0x00155D, L"Microsoft Hyper-V" }, { 0x001C42, L"Parallels" }, { 0x525400, L"QEMU / KVM" },
    { 0xB827EB, L"Raspberry Pi" }, { 0xDCA632, L"Raspberry Pi" }, { 0xE45F01, L"Raspberry Pi" },
    { 0x28CDC1, L"Raspberry Pi" }, { 0x2CCF67, L"Raspberry Pi" },
    { 0x001788, L"Philips Hue" }, { 0xECFABC, L"Espressif (ESP)" }, { 0x240AC4, L"Espressif (ESP)" },
    { 0x30AEA4, L"Espressif (ESP)" }, { 0xA4CF12, L"Espressif (ESP)" }, { 0x84F3EB, L"Espressif (ESP)" },
    { 0x00E04C, L"Realtek" }, { 0x000000, L"" },
    { 0x00000C, L"Cisco" }, { 0x001D7E, L"Cisco-Linksys" }, { 0x001839, L"Cisco-Linksys" },
    { 0x000B86, L"Aruba" }, { 0x00090F, L"Fortinet" },
    { 0xF81A67, L"TP-Link" }, { 0x50C7BF, L"TP-Link" }, { 0x14CC20, L"TP-Link" }, { 0xC04A00, L"TP-Link" },
    { 0x98DED0, L"TP-Link" },
    { 0x00156D, L"Ubiquiti" }, { 0x002722, L"Ubiquiti" }, { 0x24A43C, L"Ubiquiti" }, { 0x0418D6, L"Ubiquiti" },
    { 0xDC9FDB, L"Ubiquiti" }, { 0x802AA8, L"Ubiquiti" },
    { 0x00095B, L"Netgear" }, { 0x00146C, L"Netgear" }, { 0x001B2F, L"Netgear" }, { 0x204E7F, L"Netgear" },
    { 0xA040A0, L"Netgear" },
    { 0x000C42, L"MikroTik" }, { 0x4C5E0C, L"MikroTik" }, { 0x6C3B6B, L"MikroTik" }, { 0xD4CA6D, L"MikroTik" },
    { 0xE48D8C, L"MikroTik" },
    { 0x001132, L"Synology" }, { 0x00089B, L"QNAP" },
    { 0x000E58, L"Sonos" }, { 0x5CAAFD, L"Sonos" }, { 0x949F3E, L"Sonos" },
    { 0xB0A737, L"Roku" }, { 0xDC3A5E, L"Roku" },
    { 0x001A11, L"Google" }, { 0xF4F5D8, L"Google" }, { 0x3C5AB4, L"Google" },
    { 0x44650D, L"Amazon" }, { 0x74C246, L"Amazon" }, { 0xF0272D, L"Amazon" }, { 0x6837E9, L"Amazon" },
    { 0x001B63, L"Apple" }, { 0x000393, L"Apple" }, { 0xACBC32, L"Apple" }, { 0xF01898, L"Apple" },
    { 0x3C22FB, L"Apple" }, { 0x001EC2, L"Apple" }, { 0x286ABA, L"Apple" }, { 0xA483E7, L"Apple" },
    { 0x0000F0, L"Samsung" }, { 0x001632, L"Samsung" }, { 0x5C0A5B, L"Samsung" }, { 0x8C7712, L"Samsung" },
    { 0x001B21, L"Intel" }, { 0x0024D7, L"Intel" }, { 0xA0369F, L"Intel" }, { 0x3C970E, L"Intel" },
    { 0x04D4C4, L"ASUS" }, { 0x00E018, L"ASUS" }, { 0x2C56DC, L"ASUS" }, { 0x001A92, L"ASUS" },
    { 0x00248C, L"ASUS" }, { 0xB06EBF, L"ASUS" },
    { 0x001422, L"Dell" }, { 0x00219B, L"Dell" }, { 0xF8BC12, L"Dell" }, { 0x001E4F, L"Dell" },
    { 0x3CD92B, L"HP" }, { 0x00215A, L"HP" }, { 0x0025B3, L"HP" },
    { 0x00044B, L"NVIDIA" }, { 0x001DD8, L"Microsoft" }, { 0x7C1E52, L"Microsoft" }, { 0x0050F2, L"Microsoft" },
    { 0x000D3A, L"Microsoft" },
    { 0x00E0FC, L"Huawei" }, { 0x001882, L"Huawei" }, { 0x4846FB, L"Huawei" },
    { 0x640980, L"Xiaomi" }, { 0x286C07, L"Xiaomi" },
    { 0x0009BF, L"Nintendo" }, { 0x001F32, L"Nintendo" },
    { 0x008077, L"Brother" }, { 0x000085, L"Canon" }, { 0x001E8F, L"Canon" }, { 0x000048, L"Epson" },
    { 0x00E091, L"LG Electronics" },
};

static std::wstring Vendor(const BYTE* m) {
    DWORD p = ((DWORD)m[0] << 16) | ((DWORD)m[1] << 8) | m[2];
    auto it = g_ouiExtra.find(p);
    if (it != g_ouiExtra.end()) return it->second;
    for (const auto& o : kOui) if (o.prefix == p && o.vendor[0]) return o.vendor;
    if (m[0] & 0x02) return L"MAC privada / aleatoria";
    return L"";
}

// Carga opcional de una base OUI completa: oui.txt (IEEE) o manuf (Wireshark) junto al .exe
static void LoadOuiFile() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir = exe;
    dir = dir.substr(0, dir.find_last_of(L'\\') + 1);
    for (const wchar_t* fn : { L"oui.txt", L"manuf", L"manuf.txt" }) {
        HANDLE f = CreateFileW((dir + fn).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) continue;
        DWORD size = GetFileSize(f, nullptr), rd = 0;
        std::string data(size, '\0');
        if (size) ReadFile(f, &data[0], size, &rd, nullptr);
        CloseHandle(f);
        size_t pos = 0;
        while (pos < data.size()) {
            size_t e = data.find('\n', pos);
            if (e == std::string::npos) e = data.size();
            std::string line = data.substr(pos, e - pos);
            pos = e + 1;
            if (line.empty() || line[0] == '#') continue;
            std::string hex;
            size_t i = 0;
            while (i < line.size() && hex.size() < 6) {
                char c = line[i];
                if (isxdigit((unsigned char)c)) hex += c;
                else if (c != '-' && c != ':') break;
                ++i;
            }
            if (hex.size() != 6 || (i < line.size() && line[i] == '/')) continue;   // rangos /28 /36: se ignoran
            std::string rest = line.substr(i);
            size_t hx = rest.find("(hex)");
            if (hx != std::string::npos) rest = rest.substr(hx + 5);
            else if (line.find("(base 16)") != std::string::npos) continue;
            else {   // manuf: corto<TAB>largo
                size_t t1 = rest.find('\t', rest.find_first_not_of(" \t"));
                if (t1 != std::string::npos && t1 + 1 < rest.size()) rest = rest.substr(t1 + 1);
            }
            std::wstring v = Trim(Widen(rest));
            if (v.empty()) continue;
            g_ouiExtra[(DWORD)strtoul(hex.c_str(), nullptr, 16)] = v;
        }
    }
}

// ---------------------------------------------------------------------
//  Red local
// ---------------------------------------------------------------------
static void DetectLocalNet() {
    ULONG size = 16384;
    std::vector<BYTE> buf;
    ULONG r = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && r == ERROR_BUFFER_OVERFLOW; ++i) {
        buf.resize(size);
        r = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST,
                                 nullptr, (PIP_ADAPTER_ADDRESSES)buf.data(), &size);
    }
    if (r != NO_ERROR) return;
    ULONG bestMetric = ~0u;
    for (auto* a = (PIP_ADAPTER_ADDRESSES)buf.data(); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (!a->FirstGatewayAddress || !a->FirstUnicastAddress) continue;
        auto* gwsa = (sockaddr_in*)a->FirstGatewayAddress->Address.lpSockaddr;
        if (gwsa->sin_family != AF_INET) continue;
        ULONG metric = a->Ipv4Metric;
        if (metric >= bestMetric) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            auto* sa = (sockaddr_in*)u->Address.lpSockaddr;
            if (sa->sin_family != AF_INET) continue;
            bestMetric = metric;
            g_net.ok = true;
            g_net.ip = ntohl(sa->sin_addr.s_addr);
            g_net.prefix = u->OnLinkPrefixLength ? u->OnLinkPrefixLength : 24;
            g_net.mask = g_net.prefix >= 32 ? 0xFFFFFFFF : (g_net.prefix == 0 ? 0 : (0xFFFFFFFFu << (32 - g_net.prefix)));
            g_net.gw = ntohl(gwsa->sin_addr.s_addr);
            g_net.ifIndex = a->IfIndex;
            if (a->PhysicalAddressLength == 6) memcpy(g_net.mac, a->PhysicalAddress, 6);
            g_net.ifName = a->FriendlyName ? a->FriendlyName : L"";
            break;
        }
    }
}

static std::wstring LocalCidr() {
    if (!g_net.ok) return L"192.168.1.0/24";
    int p = std::max(g_net.prefix, 16);
    DWORD mask = 0xFFFFFFFFu << (32 - p);
    return IpStr(g_net.ip & mask) + Fmt(L"/%d", p);
}

// ---------------------------------------------------------------------
//  Objetivos y puertos
// ---------------------------------------------------------------------
static bool ParseIPv4(const std::wstring& s, DWORD& out) {
    unsigned a, b, c, d;
    wchar_t extra;
    if (swscanf(s.c_str(), L"%u.%u.%u.%u%lc", &a, &b, &c, &d, &extra) != 4) return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    out = (a << 24) | (b << 16) | (c << 8) | d;
    return true;
}

static bool ParseTargets(const std::wstring& text, std::vector<DWORD>& out, std::wstring& err) {
    out.clear();
    std::set<DWORD> seen;
    std::wstring tok;
    std::vector<std::wstring> toks;
    for (wchar_t ch : text + L" ") {
        if (ch == L' ' || ch == L',' || ch == L';' || ch == L'\t') { if (!tok.empty()) toks.push_back(tok); tok.clear(); }
        else tok += ch;
    }
    auto add = [&](DWORD ip) {
        if (seen.insert(ip).second) out.push_back(ip);
        return out.size() <= 65536;
    };
    for (const auto& t : toks) {
        size_t sl = t.find(L'/'), da = t.find(L'-');
        DWORD ip;
        if (sl != std::wstring::npos) {
            int pre = _wtoi(t.c_str() + sl + 1);
            if (!ParseIPv4(t.substr(0, sl), ip) || pre < 0 || pre > 32) { err = L"Red no válida: " + t; return false; }
            if (pre < 16) { err = L"Red demasiado grande: " + t + L" (máximo /16 = 65536 direcciones)"; return false; }
            DWORD mask = pre == 32 ? 0xFFFFFFFF : (0xFFFFFFFFu << (32 - pre));
            DWORD net = ip & mask, cnt = pre == 32 ? 1 : (1u << (32 - pre));
            for (DWORD i = 0; i < cnt; ++i) {
                if (pre <= 30 && (i == 0 || i == cnt - 1)) continue;   // red y broadcast
                if (!add(net + i)) break;
            }
        } else if (da != std::wstring::npos) {
            DWORD a, b;
            if (!ParseIPv4(t.substr(0, da), a)) { err = L"Rango no válido: " + t; return false; }
            std::wstring right = t.substr(da + 1);
            if (right.find(L'.') == std::wstring::npos) {
                int last = _wtoi(right.c_str());
                if (last < 0 || last > 255) { err = L"Rango no válido: " + t; return false; }
                b = (a & 0xFFFFFF00) | (DWORD)last;
            } else if (!ParseIPv4(right, b)) { err = L"Rango no válido: " + t; return false; }
            if (b < a) std::swap(a, b);
            if (b - a > 65535) { err = L"Rango demasiado grande: " + t; return false; }
            for (DWORD x = a; x <= b; ++x) { if (!add(x)) break; if (x == 0xFFFFFFFF) break; }
        } else if (ParseIPv4(t, ip)) {
            add(ip);
        } else {
            ADDRINFOW hints = {}, *res = nullptr;
            hints.ai_family = AF_INET;
            if (GetAddrInfoW(t.c_str(), nullptr, &hints, &res) != 0 || !res) { err = L"No se pudo resolver: " + t; return false; }
            add(ntohl(((sockaddr_in*)res->ai_addr)->sin_addr.s_addr));
            FreeAddrInfoW(res);
        }
        if (out.size() > 65536) { err = L"Demasiados objetivos (máximo 65536)."; return false; }
    }
    if (out.empty()) { err = L"Escribe un objetivo: IP, red (192.168.1.0/24), rango (192.168.1.1-50) o nombre."; return false; }
    return true;
}

static bool ParsePorts(const std::wstring& text, bool udp, std::vector<USHORT>& out, std::wstring& err) {
    std::set<USHORT> s;
    std::wstring t = Lower(Trim(text));
    std::wstring tok;
    std::vector<std::wstring> toks;
    for (wchar_t ch : t + L",") {
        if (ch == L',' || ch == L' ') { if (!tok.empty()) toks.push_back(tok); tok.clear(); }
        else tok += ch;
    }
    for (const auto& k : toks) {
        if (k == L"top" || k == L"comunes") {
            if (udp) for (USHORT p : kTopUdp) s.insert(p);
            else for (USHORT p : kTopTcp) s.insert(p);
        } else if (k == L"all" || k == L"todos" || k == L"-") {
            for (int p = 1; p <= 65535; ++p) s.insert((USHORT)p);
        } else {
            size_t d = k.find(L'-');
            int a = _wtoi(k.c_str()), b = a;
            if (d != std::wstring::npos) b = d + 1 < k.size() ? _wtoi(k.c_str() + d + 1) : 65535;
            if (d == 0) a = 1;
            if (a < 1 || b > 65535 || a > b) { err = L"Puertos no válidos: " + k; return false; }
            for (int p = a; p <= b; ++p) s.insert((USHORT)p);
        }
    }
    out.assign(s.begin(), s.end());
    if (out.empty()) { err = L"No hay puertos que escanear."; return false; }
    return true;
}

// ---------------------------------------------------------------------
//  Motor: utilidades de concurrencia y sondas
// ---------------------------------------------------------------------
static void ParallelFor(size_t n, int threads, const std::function<void(size_t)>& fn, const std::atomic<bool>& stop) {
    if (!n) return;
    threads = (int)std::min<size_t>((size_t)std::max(1, threads), n);
    std::atomic<size_t> next(0);
    std::vector<std::thread> ts;
    ts.reserve(threads);
    for (int t = 0; t < threads; ++t)
        ts.emplace_back([&]() {
            for (;;) {
                if (stop) break;
                size_t i = next++;
                if (i >= n) break;
                fn(i);
            }
        });
    for (auto& t : ts) t.join();
}

static bool ArpPing(DWORD ip, BYTE mac[6]) {
    ULONG m[2] = {}, len = 6;
    g_probes++;
    if (SendARP(htonl(ip), 0, m, &len) != NO_ERROR || len != 6) return false;
    memcpy(mac, m, 6);
    return true;
}

static bool IcmpPing(HANDLE h, DWORD ip, int timeout, int& rtt, int& ttl) {
    char data[32] = "EscanearRed-ping-abcdefghijklm";
    BYTE reply[sizeof(ICMP_ECHO_REPLY) + 64 + 8];
    g_probes++;
    DWORD n = IcmpSendEcho(h, htonl(ip), data, sizeof(data), nullptr, reply, sizeof(reply), (DWORD)timeout);
    if (!n) return false;
    auto* r = (PICMP_ECHO_REPLY)reply;
    if (r->Status != IP_SUCCESS || ntohl(r->Address) != ip) return false;
    rtt = (int)r->RoundTripTime;
    ttl = r->Options.Ttl;
    return true;
}

// Sin reintentos de SYN del sistema: el puerto cerrado se detecta al instante y los reintentos los
// controla el escáner (Windows 8+). En Windows 7 no existe: ahí un cerrado tarda ~1 s en confirmarse.
static std::atomic<int> g_rtoCtl(-1);   // -1 sin probar, 0 no soportado, 1 soportado
static void TuneSocket(SOCKET s) {
    linger lg = { 1, 0 };
    setsockopt(s, SOL_SOCKET, SO_LINGER, (const char*)&lg, sizeof(lg));
    struct { USHORT Rtt; UCHAR MaxSyn; } rto = { 0xFFFF, 0xFE };
    DWORD br = 0;
    int r = WSAIoctl(s, 0x98000011 /*SIO_TCP_INITIAL_RTO*/, &rto, sizeof(rto), nullptr, 0, &br, nullptr, nullptr);
    if (g_rtoCtl < 0) g_rtoCtl = r == 0 ? 1 : 0;
}

struct ConnJob { DWORD ip; USHORT port; };
typedef std::function<void(size_t idx, int state, int rtt)> ConnCb;

// Parámetros del motor TCP por velocidad (parecidos a los de nmap)
struct EngineTune { int initCwnd, maxCwnd, minTimeout, retries, delayMs; };
static const EngineTune kEngine[] = {
    // T1        T2             T3              T4              T5
    { 1, 1, 1000, 3, 400 }, { 4, 16, 600, 3, 15 }, { 10, 150, 300, 2, 0 }, { 32, 300, 250, 2, 0 }, { 64, 800, 150, 1, 0 },
};

struct ScanStats { long long sent = 0, retries = 0, drops = 0; };
static ScanStats g_lastStats;

// Escáner TCP connect con "ventana deslizante" y control de congestión POR EQUIPO:
//  - cada equipo tiene una ventana (cwnd) de conexiones simultáneas que crece mientras responde
//    y se reduce a la mitad cuando detecta pérdidas (un reintento que sí responde = se perdió el primero)
//  - timeout adaptativo por equipo a partir del tiempo de respuesta medido (como TCP: srtt + 4·rttvar)
//  - reintentos para los que no responden, separados en el tiempo, antes de darlos por filtrados
// rttHint: latencia conocida de cada IP (ping), o -1.
static void BatchConnect(const std::vector<ConnJob>& jobs, const Timing& tm, const ConnCb& cb,
                         const std::map<DWORD, int>* rttHint = nullptr, int forceRetries = -1,
                         const EngineTune* tuneOverride = nullptr) {
    if (jobs.empty()) return;
    int ti = 3;
    for (int i = 0; i < NTIMINGS; ++i) if (kTimings[i].flag == tm.flag) ti = i;
    const EngineTune& et = tuneOverride ? *tuneOverride : kEngine[ti];
    const int retries = forceRetries >= 0 ? forceRetries : et.retries;
    const int perThread = std::min(tm.batch, FD_SETSIZE - 4);

    struct HostQ {
        DWORD ip = 0;
        std::deque<std::pair<size_t, int>> q;   // (trabajo, intento)
        int inflight = 0;
        double cwnd = 1, ssthresh = 1e9;
        double srtt = 0, rttvar = 0;
        int samples = 0, timeout = 1000, maxTry = 1;
        ULONGLONG lastCut = 0;
    };
    const int minCwnd = std::max(1, std::min(8, et.initCwnd / 2));
    std::vector<HostQ> hq;
    std::map<DWORD, size_t> hidx;
    for (size_t i = 0; i < jobs.size(); ++i) {
        auto it = hidx.find(jobs[i].ip);
        size_t h;
        if (it == hidx.end()) {
            h = hq.size();
            hidx[jobs[i].ip] = h;
            hq.emplace_back();
            HostQ& x = hq.back();
            x.ip = jobs[i].ip;
            x.cwnd = et.initCwnd;
            x.timeout = tm.timeout;
            if (rttHint) {
                auto r = rttHint->find(x.ip);
                if (r != rttHint->end() && r->second >= 0) x.timeout = r->second * 6 + 150;
            }
        } else h = it->second;
        hq[h].q.push_back({ i, 0 });
    }
    int minT = et.minTimeout;
    if (g_rtoCtl < 0) {   // averiguar si este Windows deja quitar los reintentos de SYN
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s != INVALID_SOCKET) { TuneSocket(s); closesocket(s); }
    }
    if (g_rtoCtl == 0) minT = std::max(minT, 1600);
    for (auto& x : hq) {
        x.timeout = std::max(minT, std::min(x.timeout, std::max(tm.timeout, minT)));
        x.maxTry = std::min(1, retries);   // empieza con 1 reintento; sube si se detectan pérdidas
    }

    std::mutex mu;
    std::atomic<size_t> remaining(jobs.size());
    std::atomic<long long> sent(0), retried(0), drops(0);
    size_t rr = 0;
    ULONGLONG lastSend = 0;

    auto pull = [&](size_t want, std::vector<std::pair<size_t, int>>& out) {   // con 'mu' tomado
        size_t nh = hq.size(), idle = 0;
        while (out.size() < want && idle < nh) {
            HostQ& x = hq[rr % nh];
            rr++;
            if (x.q.empty() || x.inflight >= (int)x.cwnd) { idle++; continue; }
            idle = 0;
            out.push_back(x.q.front());
            x.q.pop_front();
            x.inflight++;
            if (et.delayMs) break;
        }
    };

    int nthreads = (int)std::min<size_t>((size_t)std::max(1, tm.threads), (jobs.size() + perThread - 1) / perThread + 1);
    std::vector<std::thread> ts;
    for (int t = 0; t < nthreads; ++t)
        ts.emplace_back([&]() {
            struct P { SOCKET s; size_t job; int tryno; ULONGLONG start, deadline; size_t host; };
            std::vector<P> pend;
            std::vector<std::pair<size_t, int>> got;
            struct Res { size_t job; int st; int rtt; };
            std::vector<Res> done;
            while (!g_stop && remaining > 0) {
                got.clear();
                {
                    std::lock_guard<std::mutex> l(mu);
                    bool may = true;
                    if (et.delayMs) {
                        ULONGLONG now = GetTickCount64();
                        may = now - lastSend >= (ULONGLONG)et.delayMs;
                        if (may) lastSend = now;
                    }
                    if (may && pend.size() < (size_t)perThread) pull(perThread - pend.size(), got);
                }
                for (auto& g : got) {
                    const ConnJob& j = jobs[g.first];
                    size_t h = hidx[j.ip];
                    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                    ULONGLONG now = GetTickCount64();
                    if (s == INVALID_SOCKET) {   // sin sockets libres: lo devolvemos a la cola
                        std::lock_guard<std::mutex> l(mu);
                        hq[h].inflight--;
                        hq[h].q.push_front(g);
                        Sleep(20);
                        continue;
                    }
                    u_long nb = 1;
                    ioctlsocket(s, FIONBIO, &nb);
                    TuneSocket(s);
                    sockaddr_in a = {};
                    a.sin_family = AF_INET;
                    a.sin_port = htons(j.port);
                    a.sin_addr.s_addr = htonl(j.ip);
                    g_probes++;
                    sent++;
                    if (g.second) retried++;
                    int to;
                    { std::lock_guard<std::mutex> l(mu); to = hq[h].timeout; }
                    P p = { s, g.first, g.second, now, now + (ULONGLONG)(to << std::min(g.second, 2)), h };
                    if (connect(s, (sockaddr*)&a, sizeof(a)) == 0) { pend.push_back(p); continue; }
                    int err = WSAGetLastError();
                    if (err == WSAEWOULDBLOCK) { pend.push_back(p); continue; }
                    closesocket(s);
                    if (err == WSAENOBUFS || err == WSAEADDRINUSE) {   // sin puertos locales: reintentar luego
                        std::lock_guard<std::mutex> l(mu);
                        hq[h].inflight--;
                        hq[h].q.push_back(g);
                        Sleep(50);
                        continue;
                    }
                    { std::lock_guard<std::mutex> l(mu); hq[h].inflight--; }
                    remaining--;
                    cb(g.first, err == WSAECONNREFUSED ? ST_CLOSED : ST_FILTERED, -1);
                }
                if (pend.empty()) { Sleep(et.delayMs ? 5 : 2); continue; }

                fd_set w, e;
                FD_ZERO(&w);
                FD_ZERO(&e);
                for (auto& p : pend) { FD_SET(p.s, &w); FD_SET(p.s, &e); }
                timeval tv = { 0, 15000 };
                int n = select(0, nullptr, &w, &e, &tv);
                if (n == SOCKET_ERROR) { Sleep(5); n = 0; }
                ULONGLONG now = GetTickCount64();
                done.clear();
                {
                std::lock_guard<std::mutex> l(mu);
                for (size_t k = pend.size(); k-- > 0;) {
                    P p = pend[k];
                    int st = -1;
                    if (n > 0 && FD_ISSET(p.s, &w)) st = ST_OPEN;
                    else if (n > 0 && FD_ISSET(p.s, &e)) {
                        int so = 0, sl = sizeof(so);
                        getsockopt(p.s, SOL_SOCKET, SO_ERROR, (char*)&so, &sl);
                        st = so == WSAECONNREFUSED ? ST_CLOSED : so == WSAETIMEDOUT ? -2 : ST_FILTERED;
                    } else if (now >= p.deadline) st = -2;
                    if (st == -1) continue;
                    closesocket(p.s);
                    pend[k] = pend.back();
                    pend.pop_back();
                    HostQ& x = hq[p.host];
                    x.inflight--;
                    if (st == -2) {                        // sin respuesta: no es señal de congestión por sí sola
                        if (x.cwnd < x.ssthresh) x.cwnd += 0.5; else x.cwnd += 0.5 / x.cwnd;
                        if (x.cwnd > et.maxCwnd) x.cwnd = et.maxCwnd;
                        if (p.tryno < x.maxTry) { x.q.push_back({ p.job, p.tryno + 1 }); continue; }
                        done.push_back({ p.job, ST_FILTERED, -1 });
                        continue;
                    }
                    int rtt = (int)(now - p.start);
                    auto cut = [&]() {   // una sola reducción por episodio (si no, la ventana se desploma)
                        if (now - x.lastCut > (ULONGLONG)std::max(400, x.timeout * 2)) {
                            x.lastCut = now;
                            x.ssthresh = std::max((double)minCwnd, x.cwnd / 2);
                            x.cwnd = x.ssthresh;
                        }
                    };
                    if (p.tryno > 0) {                     // el reintento respondió: se perdió el primero
                        // Solo un ABIERTO perdido indica congestión. Un RST que llega en el reintento suele ser
                        // un equipo que limita cuántos RST manda por segundo: frenar ahí no compensa.
                        if (st == ST_OPEN) {
                            drops++;
                            cut();
                            x.maxTry = std::min(retries, std::max(x.maxTry, p.tryno + 1));
                        }
                    } else {
                        if (x.cwnd < x.ssthresh) x.cwnd += 1; else x.cwnd += 1.0 / x.cwnd;
                        if (x.cwnd > et.maxCwnd) x.cwnd = et.maxCwnd;
                        if (x.samples == 0) { x.srtt = rtt; x.rttvar = rtt / 2.0; }
                        else { x.rttvar = 0.75 * x.rttvar + 0.25 * std::abs(x.srtt - rtt); x.srtt = 0.875 * x.srtt + 0.125 * rtt; }
                        x.samples++;
                        if (x.samples >= 3) {
                            int t2 = (int)(x.srtt + 4 * x.rttvar + 100);
                            x.timeout = std::max(minT, std::min(t2, std::max(tm.timeout, minT)));
                        }
                    }
                    done.push_back({ p.job, st, rtt });
                }
                }
                for (auto& d : done) { remaining--; cb(d.job, d.st, d.rtt); }
            }
            for (auto& p : pend) closesocket(p.s);
        });
    for (auto& t : ts) t.join();
    g_lastStats.sent = sent;
    g_lastStats.retries = retried;
    g_lastStats.drops = drops;
}

static bool ConnectTimeout(DWORD ip, USHORT port, int timeout, SOCKET& out) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    linger lg = { 1, 0 };
    setsockopt(s, SOL_SOCKET, SO_LINGER, (const char*)&lg, sizeof(lg));
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(ip);
    g_probes++;
    if (connect(s, (sockaddr*)&a, sizeof(a)) != 0 && WSAGetLastError() != WSAEWOULDBLOCK) { closesocket(s); return false; }
    fd_set w, e;
    FD_ZERO(&w); FD_ZERO(&e);
    FD_SET(s, &w); FD_SET(s, &e);
    timeval tv = { timeout / 1000, (timeout % 1000) * 1000 };
    if (select(0, nullptr, &w, &e, &tv) <= 0 || !FD_ISSET(s, &w)) { closesocket(s); return false; }
    out = s;
    return true;
}

// Espera datos hasta 'timeout' y luego sigue leyendo mientras lleguen (máx 'maxLen')
static void RecvSome(SOCKET s, std::string& out, int timeout, size_t maxLen) {
    int wait = timeout;
    while (out.size() < maxLen && !g_stop) {
        fd_set r;
        FD_ZERO(&r);
        FD_SET(s, &r);
        timeval tv = { wait / 1000, (wait % 1000) * 1000 };
        if (select(0, &r, nullptr, nullptr, &tv) <= 0) break;
        char buf[4096];
        int n = recv(s, buf, sizeof(buf), 0);
        if (n <= 0) break;
        out.append(buf, n);
        wait = 250;
    }
}

static void SendStr(SOCKET s, const std::string& d) {
    size_t off = 0;
    while (off < d.size()) {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(s, &w);
        timeval tv = { 1, 0 };
        if (select(0, nullptr, &w, nullptr, &tv) <= 0) return;
        int n = send(s, d.data() + off, (int)(d.size() - off), 0);
        if (n <= 0) return;
        off += n;
    }
}

static std::string HeaderValue(const std::string& resp, const char* name) {
    std::string low = resp;
    for (auto& c : low) c = (char)tolower((unsigned char)c);
    std::string key = std::string("\n") + name + ":";
    size_t p = low.find(key);
    if (p == std::string::npos) return "";
    p += key.size();
    size_t e = resp.find_first_of("\r\n", p);
    std::string v = resp.substr(p, e == std::string::npos ? std::string::npos : e - p);
    size_t a = v.find_first_not_of(' ');
    return a == std::string::npos ? "" : v.substr(a);
}

static std::string HtmlTitle(const std::string& resp) {
    std::string low = resp;
    for (auto& c : low) c = (char)tolower((unsigned char)c);
    size_t a = low.find("<title");
    if (a == std::string::npos) return "";
    a = low.find('>', a);
    if (a == std::string::npos) return "";
    size_t b = low.find("</title", a);
    if (b == std::string::npos) return "";
    std::string t = resp.substr(a + 1, std::min<size_t>(b - a - 1, 90));
    for (auto& c : t) if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    return t;
}

static void Interpret(const std::string& got, USHORT port, std::wstring& svc, std::wstring& ver) {
    if (got.empty()) return;
    if (got.compare(0, 5, "HTTP/") == 0) {
        svc = IsTlsPort(port) ? L"https" : L"http";
        std::wstring status = CleanLine(got, 60);
        size_t sp = status.find(L' ');
        std::wstring code = sp != std::wstring::npos ? status.substr(sp + 1, 3) : L"";
        std::wstring server = Trim(Widen(HeaderValue(got, "server")));
        std::wstring title = Trim(Widen(HtmlTitle(got)));
        ver = server.empty() ? L"HTTP" : server;
        if (!code.empty()) ver += L"  [" + code + L"]";
        if (!title.empty()) ver += L"  \u00AB" + title + L"\u00BB";
        return;
    }
    std::wstring line = CleanLine(got);
    if (got.compare(0, 4, "SSH-") == 0) { svc = L"ssh"; ver = line; return; }
    if (got.compare(0, 4, "RFB ") == 0) { svc = L"vnc"; ver = L"VNC protocolo " + line.substr(4); return; }
    if (got.compare(0, 3, "+OK") == 0) { svc = L"pop3"; ver = line; return; }
    if (got.compare(0, 4, "* OK") == 0) { svc = L"imap"; ver = line; return; }
    if (got.compare(0, 8, "@RSYNCD:") == 0) { svc = L"rsync"; ver = line; return; }
    if (got.compare(0, 4, "AMQP") == 0) { svc = L"amqp"; ver = L"AMQP"; return; }
    if (got.compare(0, 3, "220") == 0) {
        std::wstring low = Lower(line);
        if (port == 21 || low.find(L"ftp") != std::wstring::npos) svc = L"ftp";
        else if (port == 25 || port == 587 || low.find(L"smtp") != std::wstring::npos || low.find(L"mail") != std::wstring::npos) svc = L"smtp";
        ver = Trim(line.substr(3));
        return;
    }
    if (got.size() > 6 && (BYTE)got[4] == 0x0A && (BYTE)got[3] == 0) {   // saludo MySQL/MariaDB
        size_t e = got.find('\0', 5);
        if (e != std::string::npos && e - 5 < 60) {
            svc = L"mysql";
            ver = L"MySQL/MariaDB " + Widen(got.substr(5, e - 5));
            return;
        }
    }
    if (got[0] == '-' && (got.compare(0, 4, "-ERR") == 0 || got.compare(0, 7, "-NOAUTH") == 0)) { svc = L"redis"; ver = line; return; }
    // Respuesta binaria (protocolo propio): no sirve como banner
    size_t n = std::min<size_t>(got.size(), 64), printable = 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)got[i];
        if ((c >= 32 && c < 127) || c == '\r' || c == '\n' || c == '\t') ++printable;
    }
    if (printable * 100 < n * 85 || line.size() < 3) return;
    ver = line;
}

// ---------------------------------------------------------------------
//  TLS (Schannel): versión, certificado y HTTP por encima
// ---------------------------------------------------------------------
static bool RecvChunk(SOCKET s, std::string& buf, int timeout) {
    fd_set r;
    FD_ZERO(&r);
    FD_SET(s, &r);
    timeval tv = { timeout / 1000, (timeout % 1000) * 1000 };
    if (select(0, &r, nullptr, nullptr, &tv) <= 0) return false;
    char tmp[8192];
    int n = recv(s, tmp, sizeof(tmp), 0);
    if (n <= 0) return false;
    buf.append(tmp, n);
    return true;
}

struct TlsInfo {
    bool ok = false;
    std::wstring proto, subject, issuer, expires, altNames;
    bool selfSigned = false, expired = false;
};

class TlsConn {
public:
    SOCKET s = INVALID_SOCKET;
    CredHandle cred = {};
    CtxtHandle ctx = {};
    bool haveCred = false, haveCtx = false;
    std::string extra;   // datos cifrados ya recibidos y aún sin procesar
    SecPkgContext_StreamSizes sizes = {};

    ~TlsConn() {
        if (haveCtx) DeleteSecurityContext(&ctx);
        if (haveCred) FreeCredentialsHandle(&cred);
    }

    bool Handshake(SOCKET sock, const std::wstring& sni, int timeout) {
        s = sock;
        SCHANNEL_CRED sc = {};
        sc.dwVersion = SCHANNEL_CRED_VERSION;
        sc.dwFlags = SCH_CRED_MANUAL_CRED_VALIDATION | SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_NO_SERVERNAME_CHECK;
        TimeStamp ts;
        if (AcquireCredentialsHandleW(nullptr, (LPWSTR)UNISP_NAME_W, SECPKG_CRED_OUTBOUND, nullptr, &sc, nullptr, nullptr,
                                      &cred, &ts) != SEC_E_OK)
            return false;
        haveCred = true;
        DWORD req = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY | ISC_REQ_ALLOCATE_MEMORY |
                    ISC_REQ_STREAM | ISC_REQ_MANUAL_CRED_VALIDATION;
        DWORD attr = 0;
        SecBuffer ob = { 0, SECBUFFER_TOKEN, nullptr };
        SecBufferDesc obd = { SECBUFFER_VERSION, 1, &ob };
        SECURITY_STATUS st = InitializeSecurityContextW(&cred, nullptr, (SEC_WCHAR*)sni.c_str(), req, 0, 0, nullptr, 0, &ctx,
                                                        &obd, &attr, &ts);
        if (st != SEC_I_CONTINUE_NEEDED) return false;
        haveCtx = true;
        if (ob.cbBuffer) { SendStr(s, std::string((char*)ob.pvBuffer, ob.cbBuffer)); FreeContextBuffer(ob.pvBuffer); }
        std::string in;
        ULONGLONG t0 = GetTickCount64();
        for (int rounds = 0; rounds < 30; ++rounds) {
            if (st == SEC_E_INCOMPLETE_MESSAGE || in.empty()) {
                int left = timeout - (int)(GetTickCount64() - t0);
                if (left <= 0 || !RecvChunk(s, in, left)) return false;
            }
            SecBuffer ib[2] = { { (ULONG)in.size(), SECBUFFER_TOKEN, &in[0] }, { 0, SECBUFFER_EMPTY, nullptr } };
            SecBufferDesc ibd = { SECBUFFER_VERSION, 2, ib };
            SecBuffer ob2 = { 0, SECBUFFER_TOKEN, nullptr };
            SecBufferDesc obd2 = { SECBUFFER_VERSION, 1, &ob2 };
            st = InitializeSecurityContextW(&cred, &ctx, nullptr, req, 0, 0, &ibd, 0, nullptr, &obd2, &attr, &ts);
            if (st == SEC_E_INCOMPLETE_MESSAGE) continue;
            if (ob2.cbBuffer && ob2.pvBuffer) { SendStr(s, std::string((char*)ob2.pvBuffer, ob2.cbBuffer)); FreeContextBuffer(ob2.pvBuffer); }
            std::string rest = ib[1].BufferType == SECBUFFER_EXTRA ? in.substr(in.size() - ib[1].cbBuffer) : std::string();
            if (st == SEC_E_OK) {
                extra = rest;
                QueryContextAttributesW(&ctx, SECPKG_ATTR_STREAM_SIZES, &sizes);
                return true;
            }
            if (st != SEC_I_CONTINUE_NEEDED && st != SEC_I_INCOMPLETE_CREDENTIALS) return false;
            in = rest;
        }
        return false;
    }

    void Info(TlsInfo& ti) {
        ti.ok = true;
        SecPkgContext_ConnectionInfo ci = {};
        if (QueryContextAttributesW(&ctx, SECPKG_ATTR_CONNECTION_INFO, &ci) == SEC_E_OK) {
            DWORD p = ci.dwProtocol;
            ti.proto = (p & 0x00002000) ? L"TLS 1.3" : (p & SP_PROT_TLS1_2_CLIENT) ? L"TLS 1.2" : (p & SP_PROT_TLS1_1_CLIENT) ? L"TLS 1.1"
                     : (p & SP_PROT_TLS1_0_CLIENT) ? L"TLS 1.0" : (p & SP_PROT_SSL3_CLIENT) ? L"SSL 3.0" : L"TLS";
        }
        PCCERT_CONTEXT cert = nullptr;
        if (QueryContextAttributesW(&ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &cert) != SEC_E_OK || !cert) return;
        wchar_t nm[256];
        if (CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, nm, 256) > 1) ti.subject = nm;
        if (CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, CERT_NAME_ISSUER_FLAG, nullptr, nm, 256) > 1) ti.issuer = nm;
        ti.selfSigned = CertCompareCertificateName(X509_ASN_ENCODING, &cert->pCertInfo->Subject, &cert->pCertInfo->Issuer) != FALSE ||
                        (!ti.subject.empty() && ti.subject == ti.issuer);
        SYSTEMTIME st;
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        ti.expired = CompareFileTime(&cert->pCertInfo->NotAfter, &now) < 0;
        if (FileTimeToSystemTime(&cert->pCertInfo->NotAfter, &st)) ti.expires = Fmt(L"%02d/%02d/%04d", st.wDay, st.wMonth, st.wYear);
        PCERT_EXTENSION ext = CertFindExtension(szOID_SUBJECT_ALT_NAME2, cert->pCertInfo->cExtension, cert->pCertInfo->rgExtension);
        if (ext) {
            CERT_ALT_NAME_INFO* an = nullptr;
            DWORD sz = 0;
            if (CryptDecodeObjectEx(X509_ASN_ENCODING, X509_ALTERNATE_NAME, ext->Value.pbData, ext->Value.cbData,
                                    CRYPT_DECODE_ALLOC_FLAG, nullptr, &an, &sz) && an) {
                int shown = 0;
                for (DWORD i = 0; i < an->cAltEntry && shown < 3; ++i)
                    if (an->rgAltEntry[i].dwAltNameChoice == CERT_ALT_NAME_DNS_NAME) {
                        std::wstring d = an->rgAltEntry[i].pwszDNSName;
                        if (d == ti.subject) continue;
                        ti.altNames += (shown++ ? L", " : L"") + d;
                    }
                LocalFree(an);
            }
        }
        CertFreeCertificateContext(cert);
    }

    bool Send(const std::string& data) {
        if (!sizes.cbMaximumMessage) return false;
        std::string buf(sizes.cbHeader + data.size() + sizes.cbTrailer, '\0');
        memcpy(&buf[sizes.cbHeader], data.data(), data.size());
        SecBuffer b[4] = { { sizes.cbHeader, SECBUFFER_STREAM_HEADER, &buf[0] },
                           { (ULONG)data.size(), SECBUFFER_DATA, &buf[sizes.cbHeader] },
                           { sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, &buf[sizes.cbHeader + data.size()] },
                           { 0, SECBUFFER_EMPTY, nullptr } };
        SecBufferDesc d = { SECBUFFER_VERSION, 4, b };
        if (EncryptMessage(&ctx, 0, &d, 0) != SEC_E_OK) return false;
        SendStr(s, buf.substr(0, b[0].cbBuffer + b[1].cbBuffer + b[2].cbBuffer));
        return true;
    }

    void Recv(std::string& out, int timeout, size_t maxLen) {
        std::string in = extra;
        ULONGLONG t0 = GetTickCount64();
        while (out.size() < maxLen && !g_stop) {
            if (in.empty()) {
                int left = timeout - (int)(GetTickCount64() - t0);
                if (left <= 0 || !RecvChunk(s, in, std::min(left, out.empty() ? left : 300))) break;
            }
            SecBuffer b[4] = { { (ULONG)in.size(), SECBUFFER_DATA, &in[0] }, { 0, SECBUFFER_EMPTY, nullptr },
                               { 0, SECBUFFER_EMPTY, nullptr }, { 0, SECBUFFER_EMPTY, nullptr } };
            SecBufferDesc d = { SECBUFFER_VERSION, 4, b };
            SECURITY_STATUS st = DecryptMessage(&ctx, &d, 0, nullptr);
            if (st == SEC_E_INCOMPLETE_MESSAGE) {
                int left = timeout - (int)(GetTickCount64() - t0);
                if (left <= 0 || !RecvChunk(s, in, left)) break;
                continue;
            }
            if (st != SEC_E_OK && st != SEC_I_RENEGOTIATE) break;
            std::string rest;
            for (auto& x : b) {
                if (x.BufferType == SECBUFFER_DATA && x.cbBuffer) out.append((char*)x.pvBuffer, x.cbBuffer);
                if (x.BufferType == SECBUFFER_EXTRA && x.cbBuffer) rest.assign((char*)x.pvBuffer, x.cbBuffer);
            }
            in = rest;
            if (st == SEC_I_RENEGOTIATE) break;
        }
    }
};

static std::wstring TlsText(const TlsInfo& t) {
    std::wstring r = t.proto;
    if (!t.subject.empty()) r += L"  cert: " + t.subject;
    if (!t.altNames.empty()) r += L" (+" + t.altNames + L")";
    if (t.selfSigned) r += L"  [autofirmado]";
    else if (!t.issuer.empty()) r += L"  emisor: " + t.issuer;
    if (!t.expires.empty()) r += (t.expired ? L"  CADUCÓ " : L"  vence ") + t.expires;
    return r;
}

// Conecta, negocia TLS y (si se pide) hace un GET por HTTPS. Devuelve false si no habla TLS.
static bool ProbeTls(DWORD ip, USHORT port, int timeout, TlsInfo& ti, std::string* resp, bool sendGet,
                     SOCKET pre = INVALID_SOCKET) {
    SOCKET s = pre;
    if (s == INVALID_SOCKET && !ConnectTimeout(ip, port, std::max(timeout, 1000), s)) return false;
    TlsConn c;
    std::wstring ipw = IpStr(ip);
    bool ok = c.Handshake(s, ipw, 4000);
    if (ok) {
        c.Info(ti);
        if (resp) {
            std::string get = "GET / HTTP/1.0\r\nHost: " + std::string(ipw.begin(), ipw.end()) +
                              "\r\nUser-Agent: EscanearRed/1.0\r\nAccept: */*\r\nConnection: close\r\n\r\n";
            if (!sendGet || c.Send(get)) c.Recv(*resp, sendGet ? 3000 : 2000, 16384);
        }
    }
    closesocket(s);
    return ok;
}

// ---------------------------------------------------------------------
//  SMB2 + NTLM: dialecto, firma, versión de Windows, nombre y dominio
// ---------------------------------------------------------------------
static std::string Smb2Header(USHORT cmd, ULONGLONG msgId) {
    std::string h(64, '\0');
    memcpy(&h[0], "\xFESMB", 4);
    h[4] = 64;
    h[12] = (char)(cmd & 0xFF);
    h[14] = 1;   // créditos pedidos
    memcpy(&h[24], &msgId, 8);
    return h;
}
static std::string NbFrame(const std::string& smb) {
    std::string f(4, '\0');
    f[1] = (char)((smb.size() >> 16) & 0xFF);
    f[2] = (char)((smb.size() >> 8) & 0xFF);
    f[3] = (char)(smb.size() & 0xFF);
    return f + smb;
}
static bool RecvNb(SOCKET s, std::string& msg, int timeout) {   // un mensaje NetBIOS completo
    std::string buf;
    ULONGLONG t0 = GetTickCount64();
    while (buf.size() < 4 || buf.size() < 4 + (((size_t)(BYTE)buf[1] << 16) | ((size_t)(BYTE)buf[2] << 8) | (BYTE)buf[3])) {
        int left = timeout - (int)(GetTickCount64() - t0);
        if (left <= 0 || !RecvChunk(s, buf, left) || buf.size() > 65536) return false;
    }
    size_t len = ((size_t)(BYTE)buf[1] << 16) | ((size_t)(BYTE)buf[2] << 8) | (BYTE)buf[3];
    msg = buf.substr(4, len);
    return true;
}
static USHORT U16(const std::string& b, size_t o) { return o + 2 <= b.size() ? (USHORT)((BYTE)b[o] | ((BYTE)b[o + 1] << 8)) : 0; }
static DWORD U32(const std::string& b, size_t o) { return o + 4 <= b.size() ? (DWORD)U16(b, o) | ((DWORD)U16(b, o + 2) << 16) : 0; }
static std::wstring Utf16At(const std::string& b, size_t o, size_t bytes) {
    std::wstring r;
    for (size_t i = 0; i + 1 < bytes && o + i + 1 < b.size(); i += 2) r += (wchar_t)U16(b, o + i);
    return r;
}

static std::wstring WindowsName(int major, int minor, int build) {
    if (major == 10) return build >= 22000 ? (build >= 26100 ? L"Windows 11 24H2 / Server 2025" : L"Windows 11 / Server 2022") :
                            build >= 20348 ? L"Windows Server 2022" : build >= 17763 ? L"Windows 10 / Server 2019" : L"Windows 10 / Server 2016";
    if (major == 6 && minor == 3) return L"Windows 8.1 / Server 2012 R2";
    if (major == 6 && minor == 2) return L"Windows 8 / Server 2012";
    if (major == 6 && minor == 1) return L"Windows 7 / Server 2008 R2";
    if (major == 6 && minor == 0) return L"Windows Vista / Server 2008";
    return Fmt(L"Windows %d.%d", major, minor);
}

static bool ProbeSmb(DWORD ip, int timeout, std::wstring& out, std::wstring* hostName) {
    SOCKET s;
    if (!ConnectTimeout(ip, 445, std::max(timeout, 1000), s)) return false;
    // NEGOTIATE (dialectos 2.0.2 a 3.0.2; sin 3.1.1 para no necesitar contextos)
    std::string neg(36, '\0');
    neg[0] = 36;
    neg[2] = 4;              // número de dialectos
    neg[4] = 1;              // firma habilitada
    for (int i = 0; i < 16; ++i) neg[12 + i] = (char)(0x5A ^ i);   // GUID de cliente
    const USHORT dial[4] = { 0x0202, 0x0210, 0x0300, 0x0302 };
    for (USHORT d : dial) { neg += (char)(d & 0xFF); neg += (char)(d >> 8); }
    SendStr(s, NbFrame(Smb2Header(0, 0) + neg));
    std::string r;
    bool ok = RecvNb(s, r, 3000) && r.size() >= 64 + 8 && r.compare(0, 4, "\xFESMB") == 0;
    if (!ok) { closesocket(s); return false; }
    USHORT secMode = U16(r, 64 + 2), dialect = U16(r, 64 + 4);
    out = Fmt(L"SMB %d.%d.%d", dialect >> 8, (dialect >> 4) & 0xF, dialect & 0xF);
    out += (secMode & 2) ? L" (firma obligatoria)" : L" (firma NO obligatoria)";
    // SESSION_SETUP con NTLMSSP NEGOTIATE: el servidor responde con su versión y nombres
    static const unsigned char ntlm[] = { 'N', 'T', 'L', 'M', 'S', 'S', 'P', 0, 1, 0, 0, 0, 0x97, 0x82, 0x08, 0xe2,
                                          0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 10, 0, 0x61, 0x4a, 0, 0, 0, 15 };
    std::string ss(24, '\0');
    ss[0] = 25;
    ss[3] = 1;
    USHORT off = 64 + 24, len = sizeof(ntlm);
    memcpy(&ss[12], &off, 2);
    memcpy(&ss[14], &len, 2);
    ss += std::string((const char*)ntlm, sizeof(ntlm));
    SendStr(s, NbFrame(Smb2Header(1, 1) + ss));
    std::string r2;
    if (RecvNb(s, r2, 3000)) {
        size_t p = r2.find(std::string("NTLMSSP\0\x02\0\0\0", 12));
        if (p != std::string::npos) {
            std::string c = r2.substr(p);
            std::wstring nbName, nbDom, dnsName, dnsDom;
            USHORT tiLen = U16(c, 40);
            DWORD tiOff = U32(c, 44);
            for (size_t q = tiOff; q + 4 <= c.size() && q < tiOff + tiLen;) {
                USHORT id = U16(c, q), l = U16(c, q + 2);
                if (id == 0) break;
                std::wstring v = Utf16At(c, q + 4, l);
                if (id == 1) nbName = v; else if (id == 2) nbDom = v; else if (id == 3) dnsName = v; else if (id == 4) dnsDom = v;
                q += 4 + l;
            }
            if (c.size() >= 56 && (U32(c, 20) & 0x02000000)) {   // NTLMSSP_NEGOTIATE_VERSION
                int major = (BYTE)c[48], minor = (BYTE)c[49], build = U16(c, 50);
                if (build) out += L" \u00B7 " + WindowsName(major, minor, build) + Fmt(L" (build %d)", build);
                else out += L" \u00B7 Samba / no Windows";
            }
            if (!nbName.empty()) out += L" \u00B7 equipo " + nbName;
            if (!dnsDom.empty() && dnsDom != nbName) out += L" \u00B7 dominio " + dnsDom;
            else if (!nbDom.empty() && nbDom != nbName) out += L" \u00B7 grupo " + nbDom;
            if (hostName) *hostName = nbName;
        }
    }
    closesocket(s);
    return true;
}

static void ProbeService(DWORD ip, USHORT port, int timeout, std::wstring& svc, std::wstring& ver) {
    const wchar_t* known = ServiceName(port, false);
    svc = known ? known : L"";
    auto tlsSvc = [&]() { if (svc.find(L"ssl") == std::wstring::npos && svc != L"https") svc = L"ssl/" + (svc.empty() ? L"unknown" : svc); };
    // Servicios con TLS desde el principio: negociar TLS, leer el certificado y hablar por encima
    if (IsTlsPort(port)) {
        bool serverFirst = port == 465 || port == 993 || port == 995 || port == 990;   // correo/FTP saludan solos
        TlsInfo ti;
        std::string resp;
        tlsSvc();
        if (!ProbeTls(ip, port, timeout, ti, &resp, !serverFirst)) { ver = L"TLS/SSL (no se pudo negociar)"; return; }
        std::wstring inner, innerSvc = svc;
        Interpret(resp, port, innerSvc, inner);
        if (!inner.empty()) {
            if (innerSvc == L"http") svc = L"https";
            else if (!innerSvc.empty() && innerSvc.find(L"ssl") == std::wstring::npos) svc = L"ssl/" + innerSvc;
            ver = inner + L"  \u00B7 " + TlsText(ti);
        } else ver = TlsText(ti);
        return;
    }
    if (port == 445) {   // SMB: dialecto, firma y versión de Windows (vía NTLM)
        std::wstring info;
        if (ProbeSmb(ip, timeout, info, nullptr)) { svc = L"microsoft-ds"; ver = info; }
        return;
    }
    SOCKET s;
    if (!ConnectTimeout(ip, port, std::max(timeout, 1000), s)) return;
    std::string got;
    if (port == 3389) {   // RDP: negociar TLS para leer el certificado (su nombre es el del equipo)
        static const unsigned char rdp[] = { 0x03, 0x00, 0x00, 0x13, 0x0e, 0xe0, 0x00, 0x00, 0x00, 0x00, 0x00,
                                             0x01, 0x00, 0x08, 0x00, 0x03, 0x00, 0x00, 0x00 };
        SendStr(s, std::string((const char*)rdp, sizeof(rdp)));
        RecvSome(s, got, 2000, 19);
        if (got.size() >= 4 && got[0] == 3 && got[1] == 0) {
            svc = L"ms-wbt-server";
            ver = L"Microsoft Escritorio remoto (RDP)";
            if (got.size() >= 19 && (BYTE)got[11] == 0x02) {
                DWORD sel = U32(got, 15);
                ver += sel & 2 ? L"  NLA (CredSSP)" : sel & 1 ? L"  TLS sin NLA" : L"  seguridad RDP clásica (débil)";
                if (sel) {
                    TlsInfo ti;
                    if (ProbeTls(ip, port, timeout, ti, nullptr, false, s)) ver += L"  \u00B7 " + TlsText(ti);
                    return;   // ProbeTls cierra el socket
                }
            }
        }
        closesocket(s);
        return;
    }
    std::wstring ipw = IpStr(ip);
    std::string get = "GET / HTTP/1.0\r\nHost: " + std::string(ipw.begin(), ipw.end()) +
                      "\r\nUser-Agent: EscanearRed/1.0\r\nAccept: */*\r\nConnection: close\r\n\r\n";
    if (IsHttpPort(port)) {
        SendStr(s, get);
        RecvSome(s, got, 2500, 16384);
    } else {
        RecvSome(s, got, 1800, 4096);          // muchos servicios saludan solos (SSH, FTP, SMTP, MySQL...)
        if (got.empty()) {
            closesocket(s);
            if (!ConnectTimeout(ip, port, std::max(timeout, 1000), s)) return;
            SendStr(s, get);                   // si no, probamos si habla HTTP
            RecvSome(s, got, 1500, 16384);
        }
    }
    closesocket(s);
    Interpret(got, port, svc, ver);
    if (ver.empty() && got.empty()) {   // servicios de Windows que no saludan
        if (port == 135) { svc = L"msrpc"; ver = L"Microsoft Windows RPC"; return; }
        if (port == 139) { svc = L"netbios-ssn"; ver = L"Microsoft Windows netbios-ssn"; return; }
        if (port == 5357) { svc = L"http"; ver = L"Microsoft HTTPAPI (WSD)"; return; }
    }
    // Nada legible: ¿habla TLS? (muchos paneles web y APIs usan puertos raros con HTTPS)
    if (ver.empty() && !g_stop) {
        TlsInfo ti;
        std::string resp;
        if (ProbeTls(ip, port, timeout, ti, &resp, true)) {
            std::wstring inner, innerSvc;
            Interpret(resp, port, innerSvc, inner);
            if (innerSvc == L"http") svc = L"https";
            else tlsSvc();
            ver = (inner.empty() ? L"" : inner + L"  \u00B7 ") + TlsText(ti);
        }
    }
}

static std::string UdpPayload(USHORT port) {
    switch (port) {
    case 53: {
        static const unsigned char d[] = { 0x13, 0x37, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
            7, 'v', 'e', 'r', 's', 'i', 'o', 'n', 4, 'b', 'i', 'n', 'd', 0, 0x00, 0x10, 0x00, 0x03 };
        return std::string((const char*)d, sizeof(d));
    }
    case 123: { std::string d(48, '\0'); d[0] = 0x1b; return d; }
    case 137: {
        std::string d("\x13\x37\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x20", 13);
        d += "CK";
        d += std::string(30, 'A');
        d += std::string("\x00\x00\x21\x00\x01", 5);
        return d;
    }
    case 161: {
        static const unsigned char d[] = { 0x30, 0x29, 0x02, 0x01, 0x00, 0x04, 0x06, 'p', 'u', 'b', 'l', 'i', 'c',
            0xa0, 0x1c, 0x02, 0x04, 0x13, 0x37, 0x13, 0x37, 0x02, 0x01, 0x00, 0x02, 0x01, 0x00,
            0x30, 0x0e, 0x30, 0x0c, 0x06, 0x08, 0x2b, 0x06, 0x01, 0x02, 0x01, 0x01, 0x01, 0x00, 0x05, 0x00 };
        return std::string((const char*)d, sizeof(d));
    }
    case 1900:
        return "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: ssdp:all\r\n\r\n";
    case 5353: {
        std::string d("\x00\x00\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00", 12);
        d += "\x09_services\x07_dns-sd\x04_udp\x05local";
        d += std::string("\x00\x00\x0c\x80\x01", 5);
        return d;
    }
    case 69: return std::string("\x00\x01" "escanearred\x00" "octet\x00", 2 + 12 + 6);
    case 1194: return std::string("\x38\x13\x37\x13\x37\x13\x37\x13\x37\x00\x00\x00\x00\x00", 14);
    }
    return "";
}

static int UdpProbe(DWORD ip, USHORT port, int timeout, std::string& resp) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return ST_OPENFILTERED;
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(ip);
    connect(s, (sockaddr*)&a, sizeof(a));
    std::string pl = UdpPayload(port);
    int result = ST_OPENFILTERED;
    for (int attempt = 0; attempt < 2 && !g_stop; ++attempt) {
        send(s, pl.data(), (int)pl.size(), 0);
        g_probes++;
        fd_set r;
        FD_ZERO(&r);
        FD_SET(s, &r);
        timeval tv = { timeout / 1000, (timeout % 1000) * 1000 };
        if (select(0, &r, nullptr, nullptr, &tv) > 0) {
            char buf[2048];
            int got = recv(s, buf, sizeof(buf), 0);
            if (got >= 0) { resp.assign(buf, got); result = ST_OPEN; break; }
            int err = WSAGetLastError();
            if (err == WSAEMSGSIZE) { resp.assign(buf, sizeof(buf)); result = ST_OPEN; break; }
            if (err == WSAECONNRESET) { result = ST_CLOSED; break; }   // ICMP "puerto inalcanzable"
        }
    }
    closesocket(s);
    return result;
}

static bool ParseNbstat(const std::string& r, std::wstring& name, BYTE mac[6], bool& hasMac) {
    hasMac = false;
    if (r.size() < 57) return false;
    int n = (BYTE)r[56];
    size_t off = 57;
    if (r.size() < off + (size_t)n * 18) return false;
    for (int i = 0; i < n; ++i) {
        const char* e = r.data() + off + i * 18;
        BYTE suffix = (BYTE)e[15];
        USHORT flags = (USHORT)(((BYTE)e[16] << 8) | (BYTE)e[17]);
        if (suffix == 0x00 && !(flags & 0x8000)) {
            std::string nm(e, 15);
            while (!nm.empty() && (nm.back() == ' ' || nm.back() == 0)) nm.pop_back();
            name = Widen(nm);
            break;
        }
    }
    size_t mo = off + (size_t)n * 18;
    if (r.size() >= mo + 6) {
        memcpy(mac, r.data() + mo, 6);
        for (int i = 0; i < 6; ++i) if (mac[i]) hasMac = true;
    }
    return !name.empty();
}

static std::wstring DescribeUdp(USHORT port, const std::string& r) {
    if (port == 123 && r.size() >= 2) return Fmt(L"NTP v%d, estrato %d", ((BYTE)r[0] >> 3) & 7, (BYTE)r[1]);
    if (port == 137) {
        std::wstring nm;
        BYTE mac[6];
        bool hm;
        if (ParseNbstat(r, nm, mac, hm)) return L"NetBIOS: " + nm + (hm ? L"  (MAC " + MacStr(mac) + L")" : L"");
        return L"NetBIOS";
    }
    if (port == 161) {
        static const char oid[] = "\x2b\x06\x01\x02\x01\x01\x01\x00";
        size_t p = r.find(std::string(oid, 8));
        if (p != std::string::npos && p + 10 < r.size() && r[p + 8] == 0x04) {
            size_t len = (BYTE)r[p + 9], s = p + 10;
            if (len == 0x81 && s < r.size()) { len = (BYTE)r[s]; ++s; }
            if (s + len <= r.size()) return L"SNMP public: " + CleanLine(r.substr(s, len), 120);
        }
        return L"SNMP (comunidad \"public\" responde)";
    }
    if (port == 1900) {
        std::wstring srv = Trim(Widen(HeaderValue(r, "server")));
        return srv.empty() ? L"SSDP / UPnP" : L"UPnP: " + srv;
    }
    if (port == 53) return L"Servidor DNS";
    if (port == 5353) return L"mDNS / Bonjour";
    if (port == 69) return L"TFTP";
    if (port == 1194) return L"OpenVPN";
    return r.empty() ? L"" : CleanLine(r, 80);
}

static std::wstring ReverseName(DWORD ip) {
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(ip);
    wchar_t host[NI_MAXHOST];
    g_probes++;
    if (GetNameInfoW((sockaddr*)&a, sizeof(a), host, NI_MAXHOST, nullptr, 0, NI_NAMEREQD) == 0) return host;
    return L"";
}

static void LookupNames(DWORD ip, int timeout) {
    std::wstring dns = ReverseName(ip);
    if (!dns.empty()) { Ev e; e.type = EV_DNS; e.ip = ip; e.s1 = dns; Post(std::move(e)); }
    std::string resp;
    if (UdpProbe(ip, 137, std::min(timeout, 1000), resp) == ST_OPEN) {
        Ev e;
        e.type = EV_NB;
        e.ip = ip;
        if (ParseNbstat(resp, e.s1, e.mac, e.hasMac)) Post(std::move(e));
    }
}

// ---------------------------------------------------------------------
//  Hilo de escaneo
// ---------------------------------------------------------------------
static void PostHostUp(DWORD ip, int method, int rtt, int ttl, const BYTE* mac) {
    Ev e;
    e.type = EV_HOSTUP;
    e.ip = ip;
    e.a = method;
    e.b = rtt;
    e.c = ttl;
    if (mac) { e.hasMac = true; memcpy(e.mac, mac, 6); }
    Post(std::move(e));
}

static bool ti_slowHint(int timing) { return timing >= 2; }   // T3+ puede saturar equipos sensibles

static void ScanMain(ScanParams p) {
    const Timing& tm = kTimings[p.timing];
    const ScanType& st = kScans[p.type];
    ULONGLONG t0 = GetTickCount64();
    size_t n = p.targets.size();
    Log(L"scan.start", Fmt(L"%s (%s %s) contra %s \u2014 %u objetivo(s)", st.name, st.flag, tm.flag,
                           p.targetText.c_str(), (unsigned)n));

    std::vector<char> up(n, 0);
    std::vector<int> ttls(n, 0);
    std::map<DWORD, int> rttHint;   // latencia medida en el descubrimiento (para ajustar los timeouts)
    std::mutex hintMu;

    if (p.type == SC_LIST) {
        Phase(L"Resolviendo nombres (sin contactar a los equipos)", (int)n);
        ParallelFor(n, std::min(tm.hostThreads, 64), [&](size_t i) {
            Ev e;
            e.type = EV_LISTED;
            e.ip = p.targets[i];
            e.s1 = ReverseName(p.targets[i]);
            Post(std::move(e));
            g_progDone++;
        }, g_stop);
    } else {
        bool doArp = p.type != SC_ICMP && !p.pn;
        bool doIcmp = p.type != SC_ARP && !p.pn;
        bool doTcpPing = p.type != SC_ARP && p.type != SC_ICMP && !p.pn;

        // 1) ARP (solo la red local)
        if (doArp) {
            std::vector<size_t> local;
            for (size_t i = 0; i < n; ++i) if (InLocalNet(p.targets[i])) local.push_back(i);
            if (!local.empty()) {
                Phase(Fmt(L"Barrido ARP: %u direcciones de la red local", (unsigned)local.size()), (int)local.size());
                ParallelFor(local.size(), std::max(32, tm.hostThreads), [&](size_t k) {
                    size_t i = local[k];
                    BYTE mac[6];
                    if (ArpPing(p.targets[i], mac)) { up[i] = 1; PostHostUp(p.targets[i], M_ARP, -1, 0, mac); }
                    g_progDone++;
                }, g_stop);
            } else if (p.type == SC_ARP) {
                Log(L"sys.warn", L"Ningún objetivo está en tu red local: ARP solo funciona en la misma red.");
            }
        }
        // 2) Ping ICMP (también a los que ya respondieron por ARP, para obtener el TTL)
        if (doIcmp && !g_stop) {
            Phase(Fmt(L"Ping ICMP a %u direcciones", (unsigned)n), (int)n);
            ParallelFor(n, tm.hostThreads, [&](size_t i) {
                HANDLE h = IcmpCreateFile();
                int rtt = 0, ttl = 0;
                if (h != INVALID_HANDLE_VALUE) {
                    if (IcmpPing(h, p.targets[i], std::min(tm.timeout, 1500), rtt, ttl)) {
                        up[i] = 1;
                        ttls[i] = ttl;
                        { std::lock_guard<std::mutex> l(hintMu); rttHint[p.targets[i]] = rtt; }
                        PostHostUp(p.targets[i], M_ICMP, rtt, ttl, nullptr);
                    }
                    IcmpCloseHandle(h);
                }
                g_progDone++;
            }, g_stop);
        }
        // 3) Sondeo TCP a los que no respondieron (un RST también delata que el equipo existe)
        if (doTcpPing && !g_stop) {
            std::vector<ConnJob> jobs;
            std::vector<size_t> owner;
            for (size_t i = 0; i < n; ++i)
                if (!up[i])
                    for (USHORT pt : kPingPorts) { jobs.push_back({ p.targets[i], pt }); owner.push_back(i); }
            if (!jobs.empty()) {
                Phase(Fmt(L"Sondeo TCP de descubrimiento (%u conexiones)", (unsigned)jobs.size()), (int)jobs.size());
                std::mutex mu;
                BatchConnect(jobs, tm, [&](size_t k, int state, int rtt) {
                    g_progDone++;
                    if (state == ST_FILTERED) return;
                    size_t i = owner[k];
                    std::lock_guard<std::mutex> l(mu);
                    if (!up[i]) { up[i] = 1; rttHint[p.targets[i]] = rtt; PostHostUp(p.targets[i], M_TCP, rtt, 0, nullptr); }
                }, nullptr, 1);
            }
        }
        if (p.pn) for (size_t i = 0; i < n; ++i) up[i] = 1;

        std::vector<DWORD> hosts;
        for (size_t i = 0; i < n; ++i) if (up[i]) hosts.push_back(p.targets[i]);
        if (!p.pn) Log(L"scan.hosts", Fmt(L"%u de %u equipos activos", (unsigned)hosts.size(), (unsigned)n));

        // 4) Nombres (DNS inverso + NetBIOS)
        if (p.names && !hosts.empty() && !g_stop && !p.pn) {
            Phase(Fmt(L"Buscando nombres de %u equipos (DNS + NetBIOS)", (unsigned)hosts.size()), (int)hosts.size());
            ParallelFor(hosts.size(), std::min(64, std::max(16, tm.hostThreads)), [&](size_t i) {
                LookupNames(hosts[i], tm.timeout);
                g_progDone++;
            }, g_stop);
        }

        bool tcpScan = p.type == SC_TCP || p.type == SC_FAST || p.type == SC_ALL || p.type == SC_VERSION || p.type == SC_INTENSE;
        std::map<DWORD, std::vector<USHORT>> openTcp;

        // 5) Puertos TCP
        if (tcpScan && !hosts.empty() && !g_stop) {
            std::vector<ConnJob> jobs;
            jobs.reserve(hosts.size() * p.ports.size());
            for (DWORD h : hosts) for (USHORT pt : p.ports) jobs.push_back({ h, pt });
            ULONGLONG tp = GetTickCount64();
            Phase(Fmt(L"TCP Connect: %u puertos \u00D7 %u equipos", (unsigned)p.ports.size(), (unsigned)hosts.size()),
                  (int)jobs.size());
            std::map<DWORD, std::pair<int, int>> counts;   // cerrados, filtrados
            std::map<DWORD, std::vector<USHORT>> filteredPorts;
            std::map<DWORD, int> inferred;   // sin respuesta pero casi seguro cerrados (equipo que limita los RST)
            std::mutex mu;
            auto postOpen = [&](DWORD ip, USHORT port) {
                openTcp[ip].push_back(port);
                Ev e;
                e.type = EV_PORT;
                e.ip = ip;
                e.a = port;
                e.b = 0;
                e.c = ST_OPEN;
                const wchar_t* sn = ServiceName(port, false);
                e.s1 = sn ? sn : L"";
                Post(std::move(e));
            };
            BatchConnect(jobs, tm, [&](size_t k, int state, int rtt) {
                g_progDone++;
                const ConnJob& j = jobs[k];
                std::lock_guard<std::mutex> l(mu);
                if (state == ST_OPEN) {
                    postOpen(j.ip, j.port);
                    if (p.pn) PostHostUp(j.ip, M_PN, rtt, 0, nullptr);
                } else if (state == ST_CLOSED) {
                    counts[j.ip].first++;
                    if (p.pn) PostHostUp(j.ip, M_PN, rtt, 0, nullptr);
                } else {
                    counts[j.ip].second++;
                    filteredPorts[j.ip].push_back(j.port);
                }
            }, &rttHint);
            double secs = (GetTickCount64() - tp) / 1000.0;
            Log(L"scan.stats", Fmt(L"TCP: %u puertos en %.1f s (%.0f/s) \u00B7 %lld sondas, %lld reintentos, %lld pérdidas corregidas",
                                   (unsigned)jobs.size(), secs, secs > 0 ? jobs.size() / secs : 0.0,
                                   g_lastStats.sent, g_lastStats.retries, g_lastStats.drops));

            // ¿Límite de RST? Muchos routers y Linux limitan cuántos RST ("cerrado") mandan por segundo.
            // Con la ráfaga, la mayoría de cerrados quedan sin respuesta y parecen filtrados. Si el equipo
            // mezcla cerrados y silencios, se prueba despacio una muestra de los silenciosos: si casi todos
            // responden RST, son cerrados. Además se reconfirman uno a uno los puertos comunes.
            Timing slowTm = tm;
            slowTm.timeout = 1500;
            static const EngineTune oneByOne = { 1, 1, 1500, 0, 60 };   // de uno en uno, con pausa
            bool warnedSlow = false;
            for (auto& kv : filteredPorts) {
                if (g_stop) break;
                DWORD ip = kv.first;
                std::vector<USHORT>& fp = kv.second;
                auto& c = counts[ip];
                if (c.first < 1 || fp.size() < 20) continue;
                Phase(L"Comprobando si " + IpStr(ip) + L" limita los RST (despacio)", 12);
                for (int w = 0; w < 10 && !g_stop; ++w) Sleep(100);
                std::vector<ConnJob> sample;
                for (int i = 0; i < 12; ++i) sample.push_back({ ip, fp[(size_t)i * fp.size() / 12] });
                int rst = 0, opened = 0;
                BatchConnect(sample, slowTm, [&](size_t k, int st, int) {
                    g_progDone++;
                    if (st == ST_CLOSED) ++rst;
                    else if (st == ST_OPEN) { ++opened; std::lock_guard<std::mutex> l(mu); postOpen(ip, sample[k].port); }
                }, nullptr, 0, &oneByOne);
                if (rst < 8) continue;   // de verdad filtra: se deja como está

                // Reconfirmar despacio los puertos comunes que quedaron sin respuesta
                std::set<USHORT> top(std::begin(kTopTcp), std::end(kTopTcp));
                std::set<USHORT> sampled;
                for (auto& s : sample) sampled.insert(s.port);
                std::vector<ConnJob> recheck;
                for (USHORT pt : fp) if (top.count(pt) && !sampled.count(pt)) recheck.push_back({ ip, pt });
                int reOpen = 0, reClosed = 0, reSilent = 0;
                if (!recheck.empty() && !g_stop) {
                    Phase(Fmt(L"Reconfirmando %u puertos comunes de %s, uno a uno", (unsigned)recheck.size(), IpStr(ip).c_str()),
                          (int)recheck.size());
                    BatchConnect(recheck, slowTm, [&](size_t k, int st, int) {
                        g_progDone++;
                        std::lock_guard<std::mutex> l(mu);
                        if (st == ST_OPEN) { ++reOpen; postOpen(ip, recheck[k].port); }
                        else if (st == ST_CLOSED) ++reClosed;
                        else ++reSilent;
                    }, nullptr, 1, &oneByOne);
                }
                int confirmed = rst + reClosed;
                int silent = (int)fp.size() - confirmed - opened - reOpen;
                c.first += confirmed;
                c.second = 0;
                inferred[ip] = std::max(0, silent);
                Log(L"scan.ratelimit", IpStr(ip) + Fmt(L" limita los RST: con la ráfaga no contestó %u puertos, pero de uno en uno "
                                                       L"%d de 12 respondieron \"cerrado\". %d cerrados confirmados; los otros %d "
                                                       L"se cuentan como cerrados (inferido).",
                                                       (unsigned)fp.size(), rst, confirmed, std::max(0, silent)) +
                                         (reOpen + opened ? Fmt(L"  ¡%d abiertos recuperados!", reOpen + opened) : L""));
                if (ti_slowHint(p.timing) && !warnedSlow) {
                    warnedSlow = true;
                    Log(L"sys.warn", L"Hay equipos que se saturan con ráfagas: para buscar puertos poco comunes en ellos usa "
                                     L"velocidad T2 (más lenta, pero no pierde respuestas).");
                }
            }
            for (auto& kv : counts) {
                Ev e;
                e.type = EV_PORTSUM;
                e.ip = kv.first;
                e.a = kv.second.first;
                e.b = kv.second.second;
                e.c = 0;
                e.d = inferred.count(kv.first) ? inferred[kv.first] : 0;
                Post(std::move(e));
            }
        }

        // 6) Versiones de servicios (banners)
        if ((p.type == SC_VERSION || p.type == SC_INTENSE) && !openTcp.empty() && !g_stop) {
            std::vector<ConnJob> jobs;
            for (auto& kv : openTcp) for (USHORT pt : kv.second) jobs.push_back({ kv.first, pt });
            Phase(Fmt(L"Detectando versiones de %u servicios abiertos", (unsigned)jobs.size()), (int)jobs.size());
            ParallelFor(jobs.size(), std::min(32, std::max(8, tm.hostThreads / 2)), [&](size_t i) {
                std::wstring svc, ver;
                ProbeService(jobs[i].ip, jobs[i].port, tm.timeout, svc, ver);
                Ev e;
                e.type = EV_PORT;
                e.ip = jobs[i].ip;
                e.a = jobs[i].port;
                e.b = 0;
                e.c = ST_OPEN;
                e.s1 = svc;
                e.s2 = ver;
                if (!ver.empty()) Log(L"svc.found", IpStr(jobs[i].ip) + Fmt(L":%u  %s  ", jobs[i].port, svc.c_str()) + ver);
                Post(std::move(e));
                g_progDone++;
            }, g_stop);
        }

        // 7) UDP
        if (p.type == SC_UDP && !hosts.empty() && !g_stop) {
            std::vector<ConnJob> jobs;
            for (DWORD h : hosts) for (USHORT pt : p.ports) jobs.push_back({ h, pt });
            Phase(Fmt(L"UDP: %u puertos \u00D7 %u equipos", (unsigned)p.ports.size(), (unsigned)hosts.size()), (int)jobs.size());
            std::map<DWORD, std::pair<int, int>> counts;
            std::mutex mu;
            ParallelFor(jobs.size(), tm.hostThreads, [&](size_t i) {
                std::string resp;
                int state = UdpProbe(jobs[i].ip, jobs[i].port, std::max(tm.timeout, 800), resp);
                g_progDone++;
                std::lock_guard<std::mutex> l(mu);
                bool known = !UdpPayload(jobs[i].port).empty();
                if (state == ST_OPEN || (state == ST_OPENFILTERED && known)) {
                    Ev e;
                    e.type = EV_PORT;
                    e.ip = jobs[i].ip;
                    e.a = jobs[i].port;
                    e.b = 1;
                    e.c = state;
                    const wchar_t* sn = ServiceName(jobs[i].port, true);
                    e.s1 = sn ? sn : L"";
                    if (state == ST_OPEN) e.s2 = DescribeUdp(jobs[i].port, resp);
                    Post(std::move(e));
                } else if (state == ST_CLOSED) counts[jobs[i].ip].first++;
                else counts[jobs[i].ip].second++;
            }, g_stop);
            for (auto& kv : counts) {
                Ev e;
                e.type = EV_PORTSUM;
                e.ip = kv.first;
                e.a = kv.second.first;
                e.b = kv.second.second;
                e.c = 1;
                Post(std::move(e));
            }
        }
    }

    Ev e;
    e.type = EV_DONE;
    e.a = (int)(GetTickCount64() - t0);
    e.b = g_stop ? 1 : 0;
    Post(std::move(e));
}

// ---------------------------------------------------------------------
//  Hilo de recon en vivo (ticker)
// ---------------------------------------------------------------------
static void ReconMain() {
    ULONGLONG lastSweep = 0;
    bool first = true;
    DWORD mask = g_net.prefix >= 22 ? g_net.mask : 0xFFFFFF00;   // máximo 1024 direcciones en el sondeo
    DWORD net = g_net.ip & mask, cnt = ~mask + 1;
    while (!g_reconStop) {
        PMIB_IPNET_TABLE2 t = nullptr;
        if (GetIpNetTable2(AF_INET, &t) == NO_ERROR && t) {
            for (ULONG i = 0; i < t->NumEntries; ++i) {
                const MIB_IPNET_ROW2& r = t->Table[i];
                if (r.InterfaceIndex != g_net.ifIndex || r.PhysicalAddressLength != 6) continue;
                if (r.State < NlnsProbe || r.State == NlnsUnreachable) continue;
                const BYTE* m = r.PhysicalAddress;
                if ((m[0] & 1) || (!m[0] && !m[1] && !m[2] && !m[3] && !m[4] && !m[5])) continue;
                DWORD ip = ntohl(r.Address.Ipv4.sin_addr.s_addr);
                if (!InLocalNet(ip) || (ip & ~g_net.mask) == 0 || (ip | g_net.mask) == 0xFFFFFFFF) continue;
                Ev e;
                e.type = EV_RECON;
                e.ip = ip;
                e.a = r.State == NlnsReachable ? 1 : 0;
                e.hasMac = true;
                memcpy(e.mac, m, 6);
                Post(std::move(e));
            }
            FreeMibTable(t);
        }
        if (first || GetTickCount64() - lastSweep >= 30000) {
            ParallelFor(cnt, 64, [&](size_t k) {
                DWORD ip = net + (DWORD)k;
                if (k == 0 || k == cnt - 1 || ip == g_net.ip) return;
                BYTE mac[6];
                if (ArpPing(ip, mac)) {
                    Ev e;
                    e.type = EV_RECON;
                    e.ip = ip;
                    e.a = 1;
                    e.hasMac = true;
                    memcpy(e.mac, mac, 6);
                    Post(std::move(e));
                }
            }, g_reconStop);
            if (!g_reconStop) { Ev e; e.type = EV_SWEEP; Post(std::move(e)); }
            lastSweep = GetTickCount64();
            first = false;
        }
        for (int i = 0; i < 20 && !g_reconStop; ++i) Sleep(100);
    }
}

// ---------------------------------------------------------------------
//  Interfaz: datos derivados
// ---------------------------------------------------------------------
static bool HasPort(const Host& h, USHORT p) {
    for (const auto& x : h.ports) if (!x.udp && x.port == p && x.state == ST_OPEN) return true;
    return false;
}

static std::wstring GuessOS(const Host& h) {
    if (h.self) return L"Este equipo (Windows)";
    std::wstring v = h.vendor;
    if (v == L"VMware" || v == L"VirtualBox" || v == L"Microsoft Hyper-V" || v == L"QEMU / KVM" || v == L"Parallels")
        return L"Máquina virtual (" + v + L")";
    if (HasPort(h, 62078)) return L"iOS (iPhone / iPad)";
    if (HasPort(h, 3389) || (HasPort(h, 445) && HasPort(h, 135))) return L"Windows";
    if (HasPort(h, 8291)) return L"MikroTik RouterOS";
    if (HasPort(h, 9100) || HasPort(h, 631) || HasPort(h, 515)) return L"Impresora";
    if (HasPort(h, 8008) && HasPort(h, 8009)) return L"Chromecast / Google TV";
    if (HasPort(h, 5555)) return L"Android (ADB abierto)";
    if (HasPort(h, 548)) return L"macOS";
    if (h.gateway) return L"Router / puerta de enlace";
    if (HasPort(h, 554)) return L"Cámara IP / video (RTSP)";
    if (v.find(L"Espressif") != std::wstring::npos) return L"IoT (ESP32 / ESP8266)";
    if (v == L"Raspberry Pi") return L"Linux (Raspberry Pi)";
    if (v == L"Apple") return h.ttl && h.ttl <= 64 ? L"Apple (iOS / macOS)" : L"Apple";
    if (h.ttl > 0) {
        if (h.ttl <= 64) return HasPort(h, 22) ? L"Linux / Unix (SSH)" : L"Linux / Android / macOS / iOS";
        if (h.ttl <= 128) return L"Windows";
        return L"Equipo de red / embebido";
    }
    if (h.hasMac && (h.mac[0] & 0x02)) return L"Móvil probable (MAC privada)";
    if (HasPort(h, 22)) return L"Linux / Unix (SSH)";
    return L"";
}

static std::wstring HostName(const Host& h) {
    if (!h.dns.empty() && !h.nb.empty() && Lower(h.dns).find(Lower(h.nb)) == std::wstring::npos)
        return h.dns + L"  (" + h.nb + L")";
    if (!h.dns.empty()) return h.dns;
    return h.nb;
}

static std::wstring MethodText(unsigned m) {
    std::wstring s;
    auto add = [&](const wchar_t* t) { if (!s.empty()) s += L", "; s += t; };
    if (m & M_ARP) add(L"ARP");
    if (m & M_ICMP) add(L"ICMP");
    if (m & M_TCP) add(L"TCP");
    if (m & M_RECON) add(L"Recon");
    if (m & M_PN) add(L"Puertos");
    return s;
}

static std::wstring PortsText(const Host& h) {
    std::wstring s;
    for (const auto& p : h.ports) {
        if (p.state != ST_OPEN) continue;
        if (!s.empty()) s += L", ";
        s += Fmt(L"%u", p.port);
        if (p.udp) s += L"/udp";
        else if (!p.service.empty()) s += L"/" + p.service;
    }
    return s;
}

static const wchar_t* StateText(int st) {
    switch (st) {
    case ST_OPEN: return L"abierto";
    case ST_CLOSED: return L"cerrado";
    case ST_FILTERED: return L"filtrado";
    case ST_OPENFILTERED: return L"abierto|filtrado";
    }
    return L"";
}

static COLORREF StateColor(int st) {
    switch (st) {
    case ST_OPEN: return C_GREEN;
    case ST_CLOSED: return C_RED;
    case ST_FILTERED: return C_YELLOW;
    case ST_OPENFILTERED: return C_ORANGE;
    }
    return C_TEXT;
}

static COLORREF TagColor(const std::wstring& tag) {
    if (tag == L"endpoint.new" || tag == L"host.up") return C_GREEN;
    if (tag == L"endpoint.lost" || tag == L"sys.warn" || tag == L"scan.stop") return C_RED;
    if (tag == L"port.open") return C_YELLOW;
    if (tag == L"svc.found") return C_MAGENTA;
    if (tag == L"ticker") return C_BLUE;
    if (tag == L"net.recon" || tag == L"endpoint.back") return C_MAGENTA;
    if (tag.compare(0, 5, L"scan.") == 0) return C_CYAN;
    return C_DIM;
}

static void AddTick(const std::wstring& tag, const std::wstring& text) {
    g_tick.push_back({ NowText(), tag, text, TagColor(tag) });
    while (g_tick.size() > 5000) g_tick.pop_front();
    g_tickDirty = true;
}

static Host& GetHost(DWORD ip) {
    Host& h = g_hosts[ip];
    if (!h.ip) {
        h.ip = ip;
        h.firstSeen = GetTickCount64();
        h.self = g_net.ok && ip == g_net.ip;
        h.gateway = g_net.ok && ip == g_net.gw;
        if (h.self) { h.hasMac = true; memcpy(h.mac, g_net.mac, 6); h.vendor = Vendor(h.mac); }
        g_hostsDirty = true;
    }
    return h;
}

static void SetMac(Host& h, const BYTE* m) {
    if (h.hasMac && !memcmp(h.mac, m, 6)) return;
    memcpy(h.mac, m, 6);
    h.hasMac = true;
    h.vendor = Vendor(m);
}

// ---------------------------------------------------------------------
//  Historial de hosts vistos
// ---------------------------------------------------------------------
static const ULONGLONG SEEN_ONLINE_SECS = 120;

static ULONGLONG UnixNow() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULONGLONG t = ((ULONGLONG)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (t - 116444736000000000ULL) / 10000000ULL;
}

static std::wstring UnixDate(ULONGLONG s) {
    if (!s) return L"";
    ULONGLONG t = s * 10000000ULL + 116444736000000000ULL;
    FILETIME u = { (DWORD)t, (DWORD)(t >> 32) }, l;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&u, &l);
    FileTimeToSystemTime(&l, &st);
    return Fmt(L"%02d/%02d/%04d %02d:%02d", st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute);
}

static bool SeenOnline(const Seen& s) { return s.online && UnixNow() - s.last <= SEEN_ONLINE_SECS; }

static std::wstring Ago(ULONGLONG s) {
    ULONGLONG d = UnixNow() - std::min(s, UnixNow());
    if (d < 60) return L"hace segundos";
    if (d < 3600) return Fmt(L"hace %d min", (int)(d / 60));
    if (d < 86400) return Fmt(L"hace %d h", (int)(d / 3600));
    return Fmt(L"hace %d días", (int)(d / 86400));
}

static std::wstring SeenKey(const Host& h) {
    return h.hasMac ? MacStr(h.mac) : L"IP " + IpStr(h.ip);
}

// Registra (o refresca) un host en el historial. Cuenta una "conexión" nueva cuando
// el host no estaba en línea (primera vez, volvió tras perderse, o hace >2 min que no se veía).
static void NoteSeen(const Host& h) {
    if (!h.up || h.lost) return;
    std::wstring key = SeenKey(h);
    ULONGLONG now = UnixNow();
    if (h.hasMac) {   // si antes se guardó solo por IP, se fusiona con la entrada por MAC
        auto old = g_seen.find(L"IP " + IpStr(h.ip));
        if (old != g_seen.end()) {
            Seen merged = old->second;
            g_seen.erase(old);
            Seen& s = g_seen[key];
            if (!s.first || (merged.first && merged.first < s.first)) s.first = merged.first;
            s.count += merged.count;
            s.online = s.online || merged.online;
            if (s.name.empty()) s.name = merged.name;
        }
    }
    Seen& s = g_seen[key];
    bool isNew = s.key.empty();
    if (isNew) { s.key = key; s.first = now; }
    if (!(s.online && now - s.last <= SEEN_ONLINE_SECS)) s.count++;
    s.online = true;
    s.last = now;
    s.ip = IpStr(h.ip);
    if (h.hasMac) { s.mac = MacStr(h.mac); if (!h.vendor.empty()) s.vendor = h.vendor; }
    std::wstring nm = HostName(h);
    if (!nm.empty()) s.name = nm;
    g_seenDirty = g_seenSaveDirty = true;
}

static void SeenName(const Host& h) {
    auto it = g_seen.find(SeenKey(h));
    std::wstring nm = HostName(h);
    if (it != g_seen.end() && !nm.empty() && it->second.name != nm) {
        it->second.name = nm;
        g_seenDirty = g_seenSaveDirty = true;
    }
}

static void SeenOffline(const Host& h) {
    auto it = g_seen.find(SeenKey(h));
    if (it != g_seen.end()) { it->second.online = false; g_seenDirty = true; }
}

static std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

static std::wstring NoTabs(std::wstring s) {
    for (auto& c : s) if (c == L'\t' || c == L'\r' || c == L'\n') c = L' ';
    return s;
}

// Archivo: hosts_vistos.tsv junto al .exe (o en %APPDATA%\EscanearRed si esa carpeta no deja escribir)
static void ChooseSeenFile() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir = exe;
    dir = dir.substr(0, dir.find_last_of(L'\\') + 1);
    std::wstring f = dir + L"hosts_vistos.tsv";
    HANDLE h = CreateFileW(f.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); g_seenFile = f; return; }
    wchar_t app[MAX_PATH];
    if (GetEnvironmentVariableW(L"APPDATA", app, MAX_PATH)) {
        std::wstring d = std::wstring(app) + L"\\EscanearRed";
        CreateDirectoryW(d.c_str(), nullptr);
        g_seenFile = d + L"\\hosts_vistos.tsv";
    }
}

static void SaveSeen() {
    if (g_seenFile.empty()) return;
    std::string out = "# EscanearRed - hosts vistos (clave, ip, mac, fabricante, nombre, primera vez, ultima vez, veces; fechas en segundos Unix)\n";
    for (const auto& kv : g_seen) {
        const Seen& s = kv.second;
        out += ToUtf8(NoTabs(s.key) + L"\t" + s.ip + L"\t" + s.mac + L"\t" + NoTabs(s.vendor) + L"\t" + NoTabs(s.name) +
                      Fmt(L"\t%llu\t%llu\t%d\n", s.first, s.last, s.count));
    }
    std::wstring tmp = g_seenFile + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0;
    BOOL ok = WriteFile(f, out.data(), (DWORD)out.size(), &wr, nullptr);
    CloseHandle(f);
    if (ok && wr == out.size()) MoveFileExW(tmp.c_str(), g_seenFile.c_str(), MOVEFILE_REPLACE_EXISTING);
    else DeleteFileW(tmp.c_str());
    g_seenSaveDirty = false;
    g_seenLastSave = GetTickCount64();
}

static void LoadSeen() {
    ChooseSeenFile();
    if (g_seenFile.empty()) return;
    HANDLE f = CreateFileW(g_seenFile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD size = GetFileSize(f, nullptr), rd = 0;
    std::string data(size, '\0');
    if (size) ReadFile(f, &data[0], size, &rd, nullptr);
    CloseHandle(f);
    size_t pos = 0;
    while (pos < data.size()) {
        size_t e = data.find('\n', pos);
        if (e == std::string::npos) e = data.size();
        std::string line = data.substr(pos, e - pos);
        pos = e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::wstring> fl;
        size_t a = 0;
        for (;;) {
            size_t t = line.find('\t', a);
            fl.push_back(Widen(line.substr(a, t == std::string::npos ? std::string::npos : t - a)));
            if (t == std::string::npos) break;
            a = t + 1;
        }
        if (fl.size() < 8 || fl[0].empty()) continue;
        Seen s;
        s.key = fl[0]; s.ip = fl[1]; s.mac = fl[2]; s.vendor = fl[3]; s.name = fl[4];
        s.first = _wcstoui64(fl[5].c_str(), nullptr, 10);
        s.last = _wcstoui64(fl[6].c_str(), nullptr, 10);
        s.count = _wtoi(fl[7].c_str());
        g_seen[s.key] = s;
    }
}

static void RebuildSeen() {
    HWND lv = g_hSeenList;
    int selIdx = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
    std::wstring sel = (selIdx >= 0 && selIdx < (int)g_seenRows.size()) ? g_seenRows[selIdx] : L"";
    g_seenRows.clear();
    for (auto& kv : g_seen) g_seenRows.push_back(kv.first);
    const int col = g_sSortCol;
    const bool asc = g_sSortAsc;
    auto ipNum = [](const std::wstring& ip) { DWORD v = 0; ParseIPv4(ip, v); return v; };
    std::stable_sort(g_seenRows.begin(), g_seenRows.end(), [&](const std::wstring& ka, const std::wstring& kb) {
        const Seen& x = g_seen[ka];
        const Seen& y = g_seen[kb];
        int r = 0;
        switch (col) {
        case S_STATE: r = (int)SeenOnline(x) - (int)SeenOnline(y); if (!r) r = x.last < y.last ? -1 : x.last > y.last; break;
        case S_IP: { DWORD a = ipNum(x.ip), b = ipNum(y.ip); r = a < b ? -1 : a > b; break; }
        case S_MAC: r = lstrcmpiW(x.mac.c_str(), y.mac.c_str()); break;
        case S_VENDOR: r = lstrcmpiW(x.vendor.c_str(), y.vendor.c_str()); break;
        case S_NAME: r = lstrcmpiW(x.name.c_str(), y.name.c_str()); break;
        case S_FIRST: r = x.first < y.first ? -1 : x.first > y.first; break;
        case S_LAST: r = x.last < y.last ? -1 : x.last > y.last; break;
        case S_COUNT: r = x.count - y.count; break;
        }
        if (r == 0) return ka < kb;
        return asc ? r < 0 : r > 0;
    });
    ListView_SetItemCountEx(lv, (int)g_seenRows.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    ListView_SetItemState(lv, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (!sel.empty())
        for (size_t i = 0; i < g_seenRows.size(); ++i)
            if (g_seenRows[i] == sel) { ListView_SetItemState(lv, (int)i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); break; }
    InvalidateRect(lv, nullptr, FALSE);
    int online = 0;
    for (auto& kv : g_seen) if (SeenOnline(kv.second)) ++online;
    SetWindowTextW(g_hSeenTitle, Fmt(L"HOSTS VISTOS   %d guardados  \u00B7  %d en línea ahora", (int)g_seen.size(), online).c_str());
    g_seenDirty = false;
}

// ---------------------------------------------------------------------
//  Interfaz: listas
// ---------------------------------------------------------------------
static int RowCount(int tab) {
    if (tab == TAB_SEEN) return (int)g_seenRows.size();
    switch (tab) {
    case TAB_HOSTS: return (int)g_hostRows.size();
    case TAB_PORTS: return (int)g_portRows.size();
    case TAB_TICKER: return (int)g_tick.size();
    }
    return 0;
}

static const PortInfo* PortAt(int row, const Host** hostOut) {
    if (row < 0 || row >= (int)g_portRows.size()) return nullptr;
    auto it = g_hosts.find(g_portRows[row].ip);
    if (it == g_hosts.end() || g_portRows[row].idx >= it->second.ports.size()) return nullptr;
    if (hostOut) *hostOut = &it->second;
    return &it->second.ports[g_portRows[row].idx];
}

static std::wstring CellText(int tab, int row, int col) {
    if (tab == TAB_HOSTS) {
        if (row < 0 || row >= (int)g_hostRows.size()) return L"";
        auto it = g_hosts.find(g_hostRows[row]);
        if (it == g_hosts.end()) return L"";
        const Host& h = it->second;
        switch (col) {
        case H_STATE:  return h.up && !h.lost ? L"\u25CF" : L"\u25CB";
        case H_IP:     return IpStr(h.ip) + (h.self ? L"  (tú)" : h.gateway ? L"  (gw)" : L"");
        case H_NAME:   return HostName(h);
        case H_MAC:    return h.hasMac ? MacStr(h.mac) : L"";
        case H_VENDOR: return h.vendor;
        case H_OS:     return GuessOS(h);
        case H_TTL:    return h.ttl ? Fmt(L"%d", h.ttl) : L"";
        case H_RTT:    return h.rtt >= 0 ? (h.rtt == 0 ? L"<1 ms" : Fmt(L"%d ms", h.rtt)) : L"";
        case H_PORTS:  return PortsText(h);
        case H_METHOD: return h.listed && !h.up ? L"Lista" : MethodText(h.methods);
        case H_SEEN:   return TickText(h.lastSeen ? h.lastSeen : h.firstSeen);
        }
        return L"";
    }
    if (tab == TAB_PORTS) {
        const Host* h = nullptr;
        const PortInfo* p = PortAt(row, &h);
        if (!p) return L"";
        switch (col) {
        case P_IP:    return IpStr(h->ip);
        case P_PORT:  return Fmt(L"%u", p->port);
        case P_PROTO: return p->udp ? L"udp" : L"tcp";
        case P_STATE: return StateText(p->state);
        case P_SVC:   return p->service;
        case P_VER:   return p->version;
        case P_HOST:  return HostName(*h);
        }
        return L"";
    }
    if (tab == TAB_TICKER) {
        if (row < 0 || row >= (int)g_tick.size()) return L"";
        const TLine& t = g_tick[row];
        switch (col) {
        case T_TIME: return t.time;
        case T_TAG:  return L"[" + t.tag + L"]";
        case T_TEXT: return t.text;
        }
    }
    if (tab == TAB_SEEN) {
        if (row < 0 || row >= (int)g_seenRows.size()) return L"";
        auto it = g_seen.find(g_seenRows[row]);
        if (it == g_seen.end()) return L"";
        const Seen& s = it->second;
        switch (col) {
        case S_STATE:  return SeenOnline(s) ? L"\u25CF en línea" : L"\u25CB " + Ago(s.last);
        case S_IP:     return s.ip;
        case S_MAC:    return s.mac;
        case S_VENDOR: return s.vendor;
        case S_NAME:   return s.name;
        case S_FIRST:  return UnixDate(s.first);
        case S_LAST:   return UnixDate(s.last);
        case S_COUNT:  return Fmt(L"%d", s.count);
        }
    }
    return L"";
}

static HWND ListOf(int tab) {
    return tab == TAB_HOSTS ? g_hHosts : tab == TAB_PORTS ? g_hPortList : tab == TAB_TICKER ? g_hTickList
         : tab == TAB_SEEN ? g_hSeenList : nullptr;
}

// Lista "activa": en la pestaña Ticker puede ser el registro o la tabla de hosts vistos
static int ActiveListTab() {
    if (g_tab == TAB_TICKER && GetFocus() == g_hSeenList) return TAB_SEEN;
    return g_tab;
}

static void RebuildHosts() {
    HWND lv = g_hHosts;
    int selIdx = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
    DWORD sel = (selIdx >= 0 && selIdx < (int)g_hostRows.size()) ? g_hostRows[selIdx] : 0;
    g_hostRows.clear();
    for (auto& kv : g_hosts)
        if (kv.second.up || kv.second.listed || kv.second.lost) g_hostRows.push_back(kv.first);
    const int col = g_hSortCol;
    const bool asc = g_hSortAsc;
    std::stable_sort(g_hostRows.begin(), g_hostRows.end(), [col, asc](DWORD a, DWORD b) {
        const Host& x = g_hosts[a];
        const Host& y = g_hosts[b];
        int r = 0;
        auto cnt = [](const Host& h) { int c = 0; for (auto& p : h.ports) if (p.state == ST_OPEN) ++c; return c; };
        switch (col) {
        case H_STATE: r = (int)(x.up && !x.lost) - (int)(y.up && !y.lost); break;
        case H_TTL: r = x.ttl - y.ttl; break;
        case H_RTT: r = x.rtt - y.rtt; break;
        case H_PORTS: r = cnt(x) - cnt(y); break;
        case H_SEEN: r = x.lastSeen < y.lastSeen ? -1 : x.lastSeen > y.lastSeen; break;
        case H_IP: r = 0; break;
        default: {
            std::wstring ta, tb;
            if (col == H_NAME) { ta = HostName(x); tb = HostName(y); }
            else if (col == H_MAC) { ta = x.hasMac ? MacStr(x.mac) : L""; tb = y.hasMac ? MacStr(y.mac) : L""; }
            else if (col == H_VENDOR) { ta = x.vendor; tb = y.vendor; }
            else if (col == H_OS) { ta = GuessOS(x); tb = GuessOS(y); }
            else if (col == H_METHOD) { ta = MethodText(x.methods); tb = MethodText(y.methods); }
            if (ta.empty() != tb.empty()) return ta.empty() ? false : true;   // vacíos siempre al final
            r = lstrcmpiW(ta.c_str(), tb.c_str());
        }
        }
        if (r == 0) return a < b;
        return asc ? r < 0 : r > 0;
    });
    ListView_SetItemCountEx(lv, (int)g_hostRows.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    ListView_SetItemState(lv, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    if (sel)
        for (size_t i = 0; i < g_hostRows.size(); ++i)
            if (g_hostRows[i] == sel) { ListView_SetItemState(lv, (int)i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); break; }
    InvalidateRect(lv, nullptr, FALSE);
}

static void RebuildPorts() {
    HWND lv = g_hPortList;
    g_portRows.clear();
    for (auto& kv : g_hosts) {
        if (g_portFilter && kv.first != g_portFilter) continue;
        for (size_t i = 0; i < kv.second.ports.size(); ++i) g_portRows.push_back({ kv.first, i });
    }
    const int col = g_pSortCol;
    const bool asc = g_pSortAsc;
    std::stable_sort(g_portRows.begin(), g_portRows.end(), [col, asc](const PortRow& a, const PortRow& b) {
        const Host& ha = g_hosts[a.ip];
        const Host& hb = g_hosts[b.ip];
        const PortInfo& x = ha.ports[a.idx];
        const PortInfo& y = hb.ports[b.idx];
        int r = 0;
        switch (col) {
        case P_IP: r = a.ip < b.ip ? -1 : a.ip > b.ip; if (!r) r = (int)x.udp - (int)y.udp; if (!r) r = (int)x.port - (int)y.port; break;
        case P_PORT: r = (int)x.port - (int)y.port; break;
        case P_PROTO: r = (int)x.udp - (int)y.udp; break;
        case P_STATE: r = x.state - y.state; break;
        case P_SVC: r = lstrcmpiW(x.service.c_str(), y.service.c_str()); break;
        case P_VER: r = lstrcmpiW(x.version.c_str(), y.version.c_str()); break;
        case P_HOST: r = lstrcmpiW(HostName(ha).c_str(), HostName(hb).c_str()); break;
        }
        if (r == 0) { if (a.ip != b.ip) return a.ip < b.ip; return x.port < y.port; }
        return asc ? r < 0 : r > 0;
    });
    ListView_SetItemCountEx(lv, (int)g_portRows.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    InvalidateRect(lv, nullptr, FALSE);
}

static void RefreshTickList() {
    HWND lv = g_hTickList;
    ListView_SetItemCountEx(lv, (int)g_tick.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    if (!g_tick.empty() && ListView_GetNextItem(lv, -1, LVNI_SELECTED) < 0)
        ListView_EnsureVisible(lv, (int)g_tick.size() - 1, FALSE);
    InvalidateRect(lv, nullptr, FALSE);
}

// Salida de texto estilo nmap
static std::wstring BuildOutput() {
    std::wstring o;
    auto line = [&](const std::wstring& s) { o += s; o += L"\r\n"; };
    if (g_haveScan) {
        const ScanParams& p = g_lastParams;
        line(Fmt(L"EscanearRed 1.0  \u2014  %s (%s %s)", kScans[p.type].name, kScans[p.type].flag, kTimings[p.timing].flag));
        line(L"Objetivo: " + p.targetText + (p.portsText.empty() ? L"" : L"    Puertos: " + p.portsText));
        line(L"");
    } else {
        line(L"EscanearRed 1.0  \u2014  todavía no has hecho ningún escaneo (pulsa Escanear o F5).");
        line(L"");
    }
    int upCount = 0;
    for (auto& kv : g_hosts) {
        const Host& h = kv.second;
        if (!h.up && !h.listed) continue;
        if (h.up) ++upCount;
        std::wstring name = HostName(h);
        line(L"Informe de escaneo para " + (name.empty() ? IpStr(h.ip) : name + L" (" + IpStr(h.ip) + L")") +
             (h.self ? L"  [este equipo]" : h.gateway ? L"  [puerta de enlace]" : L""));
        if (!h.up) { line(L"Solo listado (sin contactar)."); line(L""); continue; }
        std::wstring lat = h.rtt >= 0 ? Fmt(L" (latencia %.4f s)", h.rtt / 1000.0) : L"";
        line(L"El host está activo" + lat + L".    Detectado por: " + MethodText(h.methods) + (h.lost ? L"   ** ya no responde **" : L""));
        if (h.hasMac) line(L"Dirección MAC: " + MacStr(h.mac) + (h.vendor.empty() ? L"" : L" (" + h.vendor + L")"));
        if (h.tcpInferred)
            line(Fmt(L"No se muestran: %d puertos tcp cerrados (%d confirmados con RST; %d sin respuesta porque el equipo "
                     L"limita los RST)", h.tcpClosed + h.tcpInferred, h.tcpClosed, h.tcpInferred) +
                 (h.tcpFiltered ? Fmt(L", %d filtrados", h.tcpFiltered) : L""));
        else if (h.tcpClosed || h.tcpFiltered)
            line(Fmt(L"No se muestran: %d puertos tcp cerrados, %d filtrados", h.tcpClosed, h.tcpFiltered));
        if (h.udpClosed || h.udpOF)
            line(Fmt(L"No se muestran: %d puertos udp cerrados, %d abiertos|filtrados sin sonda", h.udpClosed, h.udpOF));
        if (!h.ports.empty()) {
            std::vector<const PortInfo*> ps;
            for (const auto& p : h.ports) ps.push_back(&p);
            std::sort(ps.begin(), ps.end(), [](const PortInfo* a, const PortInfo* b) {
                if (a->udp != b->udp) return !a->udp;
                return a->port < b->port;
            });
            line(L"PUERTO     ESTADO            SERVICIO          VERSIÓN");
            for (const PortInfo* p : ps) {
                std::wstring pp = Fmt(L"%u/%s", p->port, p->udp ? L"udp" : L"tcp");
                line(Fmt(L"%-10s %-17s %-17s ", pp.c_str(), StateText(p->state), p->service.c_str()) + p->version);
            }
        }
        std::wstring os = GuessOS(h);
        if (!os.empty()) line(L"Sistema estimado: " + os + (h.ttl ? Fmt(L"  (TTL %d)", h.ttl) : L""));
        line(L"");
    }
    if (g_haveScan)
        line(Fmt(L"Escaneo terminado: %u direcciones IP (%d hosts activos) en %.2f segundos",
                 (unsigned)g_lastParams.targets.size(), upCount, g_scanElapsed / 1000.0));
    return o;
}

static void RefreshOutput() {
    std::wstring t = BuildOutput();
    SetWindowTextW(g_hOutput, t.c_str());
    g_outputDirty = false;
}

// ---------------------------------------------------------------------
//  Procesamiento de eventos (hilo de la interfaz)
// ---------------------------------------------------------------------
static void HandleEvent(Ev& e) {
    switch (e.type) {
    case EV_HOSTUP: {
        Host& h = GetHost(e.ip);
        bool wasUp = h.up && !h.lost;
        h.up = true;
        h.lost = false;
        h.methods |= (unsigned)e.a;
        if (e.b >= 0 && (h.rtt < 0 || e.b < h.rtt)) h.rtt = e.b;
        if (e.c) h.ttl = e.c;
        if (e.hasMac) SetMac(h, e.mac);
        h.lastSeen = GetTickCount64();
        if (!wasUp)
            AddTick(L"host.up", IpStr(e.ip) + L"  " + MethodText((unsigned)e.a) +
                                (e.hasMac ? L"  " + MacStr(e.mac) + (h.vendor.empty() ? L"" : L" (" + h.vendor + L")") : L"") +
                                (e.b >= 0 ? Fmt(L"  %d ms", e.b) : L""));
        NoteSeen(h);
        g_hostsDirty = g_outputDirty = true;
        break;
    }
    case EV_DNS: {
        Host& h = GetHost(e.ip);
        h.dns = e.s1;
        SeenName(h);
        g_hostsDirty = g_outputDirty = g_portsDirty = true;
        break;
    }
    case EV_NB: {
        Host& h = GetHost(e.ip);
        h.nb = e.s1;
        if (e.hasMac && !h.hasMac) SetMac(h, e.mac);
        SeenName(h);
        g_hostsDirty = g_outputDirty = g_portsDirty = true;
        break;
    }
    case EV_LISTED: {
        Host& h = GetHost(e.ip);
        h.listed = true;
        if (!e.s1.empty()) h.dns = e.s1;
        g_hostsDirty = g_outputDirty = true;
        break;
    }
    case EV_PORT: {
        Host& h = GetHost(e.ip);
        PortInfo* pi = nullptr;
        for (auto& p : h.ports) if (p.port == e.a && p.udp == (e.b != 0)) { pi = &p; break; }
        bool isNew = !pi;
        if (!pi) { h.ports.push_back(PortInfo()); pi = &h.ports.back(); pi->port = (USHORT)e.a; pi->udp = e.b != 0; }
        pi->state = e.c;
        if (!e.s1.empty()) pi->service = e.s1;
        if (!e.s2.empty()) pi->version = e.s2;
        if (isNew && e.c == ST_OPEN)
            AddTick(L"port.open", IpStr(e.ip) + Fmt(L":%u/%s  ", e.a, e.b ? L"udp" : L"tcp") + pi->service +
                                  (pi->version.empty() ? L"" : L"  " + pi->version));
        g_hostsDirty = g_portsDirty = g_outputDirty = true;
        break;
    }
    case EV_PORTSUM: {
        Host& h = GetHost(e.ip);
        if (e.c) { h.udpClosed = e.a; h.udpOF = e.b; }
        else { h.tcpClosed = e.a; h.tcpFiltered = e.b; h.tcpInferred = e.d; }
        g_outputDirty = true;
        break;
    }
    case EV_LOG:
        AddTick(e.s1, e.s2);
        break;
    case EV_PHASE:
        g_phase = e.s1;
        AddTick(L"scan.phase", e.s1);
        break;
    case EV_DONE: {
        if (g_scanThread.joinable()) g_scanThread.join();
        g_scanning = false;
        g_scanElapsed = (ULONGLONG)e.a;
        int up = 0, open = 0;
        for (auto& kv : g_hosts) {
            if (kv.second.up && !kv.second.lost) ++up;
            for (auto& p : kv.second.ports) if (p.state == ST_OPEN) ++open;
        }
        g_phase = e.b ? L"Escaneo detenido" : Fmt(L"Terminado en %.1f s", e.a / 1000.0);
        AddTick(e.b ? L"scan.stop" : L"scan.done",
                Fmt(L"%s en %.2f s \u2014 %d hosts activos, %d puertos abiertos en total",
                    e.b ? L"Detenido" : L"Terminado", e.a / 1000.0, up, open));
        EnableWindow(g_hScan, TRUE);
        EnableWindow(g_hStop, FALSE);
        g_outputDirty = g_hostsDirty = true;
        break;
    }
    case EV_RECON: {
        Host& h = GetHost(e.ip);
        bool wasLost = h.lost;
        bool isNew = !h.reconKnown;
        if (!e.a && wasLost) break;   // entrada vieja de la tabla ARP: no "revive" a un equipo perdido
        h.reconKnown = true;
        h.up = true;
        h.lost = false;
        h.methods |= M_RECON;
        if (e.hasMac) SetMac(h, e.mac);
        h.lastSeen = GetTickCount64();
        if (e.a || isNew) h.lastActive = h.lastSeen;
        if (isNew) {
            ++g_reconNew;
            AddTick(L"endpoint.new", IpStr(e.ip) + L"  " + MacStr(h.mac) + (h.vendor.empty() ? L"" : L"  (" + h.vendor + L")") +
                                     (h.gateway ? L"  [puerta de enlace]" : L""));
            if ((GetWindowLongPtrW(g_hNames, GWLP_USERDATA) >> 8) & 1) {
                DWORD ip = e.ip;
                std::thread([ip]() { LookupNames(ip, 1000); }).detach();
            }
        } else if (wasLost) {
            AddTick(L"endpoint.back", IpStr(e.ip) + L"  " + MacStr(h.mac) + L"  volvió a conectarse");
        }
        if (e.a || isNew) NoteSeen(h);
        g_hostsDirty = g_outputDirty = true;
        break;
    }
    case EV_SWEEP: {
        ULONGLONG now = GetTickCount64();
        for (auto& kv : g_hosts) {
            Host& h = kv.second;
            if (!h.reconKnown || h.lost || h.self) continue;
            if (now - h.lastActive > 75000) {
                h.lost = true;
                ++g_reconLost;
                AddTick(L"endpoint.lost", IpStr(h.ip) + L"  " + (h.hasMac ? MacStr(h.mac) : L"") +
                                          Fmt(L"  sin responder desde hace %d s", (int)((now - h.lastActive) / 1000)));
                SeenOffline(h);
                g_hostsDirty = g_outputDirty = true;
            }
        }
        break;
    }
    }
}

static void Drain() {
    std::vector<Ev> batch;
    {
        std::lock_guard<std::mutex> l(g_evLock);
        batch.swap(g_evq);
    }
    for (auto& e : batch) HandleEvent(e);
    if (g_hostsDirty) { RebuildHosts(); g_hostsDirty = false; }
    if (g_portsDirty) { RebuildPorts(); g_portsDirty = false; }
    if (g_tickDirty) { RefreshTickList(); g_tickDirty = false; }
    if (g_seenDirty) RebuildSeen();
    if (g_outputDirty && g_tab == TAB_OUTPUT && !g_scanning) RefreshOutput();
    if (!batch.empty()) InvalidateRect(g_hTicker, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Dibujo: modo oscuro
// ---------------------------------------------------------------------
static void RoundBox(HDC dc, const RECT& r, COLORREF fill, COLORREF border, int radius) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static COLORREF Mix(COLORREF a, COLORREF b, int pct) {
    return RGB((GetRValue(a) * (100 - pct) + GetRValue(b) * pct) / 100,
               (GetGValue(a) * (100 - pct) + GetGValue(b) * pct) / 100,
               (GetBValue(a) * (100 - pct) + GetBValue(b) * pct) / 100);
}

static bool IsOn(HWND h) { return ((GetWindowLongPtrW(h, GWLP_USERDATA) >> 8) & 1) != 0; }
static void SetOn(HWND h, bool on) {
    LONG_PTR v = GetWindowLongPtrW(h, GWLP_USERDATA);
    SetWindowLongPtrW(h, GWLP_USERDATA, (v & 0xFF) | (on ? 0x100 : 0));
    InvalidateRect(h, nullptr, FALSE);
}

static void DrawButton(const DRAWITEMSTRUCT* d) {
    LONG_PTR v = GetWindowLongPtrW(d->hwndItem, GWLP_USERDATA);
    int kind = (int)(v & 0xFF);
    bool on = ((v >> 8) & 1) != 0;
    bool press = (d->itemState & ODS_SELECTED) != 0, dis = (d->itemState & ODS_DISABLED) != 0;
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    FillRect(dc, &r, g_brBg);
    wchar_t text[128];
    GetWindowTextW(d->hwndItem, text, 128);
    SetBkMode(dc, TRANSPARENT);
    int id = GetDlgCtrlID(d->hwndItem);
    COLORREF accent = id == IDC_RECON ? C_MAGENTA : C_CYAN;

    if (kind == K_TAB) {
        SelectObject(dc, on ? g_fontBold : g_font);
        SetTextColor(dc, on ? C_TEXT : C_DIM);
        if (on) {
            RECT u = { r.left + S(10), r.bottom - S(3), r.right - S(10), r.bottom };
            HBRUSH b = CreateSolidBrush(C_GREEN);
            FillRect(dc, &u, b);
            DeleteObject(b);
        }
        DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    COLORREF fill = C_INPUT, border = C_BORDER, fg = dis ? C_DIM : C_TEXT;
    if (kind == K_PRIMARY) {
        fill = dis ? RGB(34, 52, 42) : (press ? RGB(50, 170, 100) : RGB(62, 205, 122));
        border = fill;
        fg = dis ? C_DIM : RGB(8, 22, 14);
    } else if (kind == K_DANGER) {
        fill = dis ? C_INPUT : (press ? RGB(150, 45, 50) : RGB(125, 38, 44));
        border = dis ? C_BORDER : RGB(170, 60, 66);
        fg = dis ? C_DIM : RGB(255, 225, 225);
    } else if (kind == K_TOGGLE) {
        fill = on ? Mix(C_INPUT, accent, 18) : C_INPUT;
        border = on ? accent : C_BORDER;
        fg = on ? accent : C_TEXT2;
    } else if (press) {
        fill = Mix(C_INPUT, C_TEXT, 10);
    }
    RECT box = r;
    InflateRect(&box, -1, -1);
    RoundBox(dc, box, fill, border, S(8));
    SelectObject(dc, kind == K_PRIMARY ? g_fontBold : g_font);
    SetTextColor(dc, fg);
    if (kind == K_TOGGLE) {
        int sz = S(14);
        RECT cb = { r.left + S(10), (r.top + r.bottom - sz) / 2, r.left + S(10) + sz, (r.top + r.bottom + sz) / 2 };
        RoundBox(dc, cb, on ? accent : C_PANEL, on ? accent : C_DIM, S(4));
        if (on) {
            HPEN pen = CreatePen(PS_SOLID, std::max(2, S(2)), C_BG);
            HGDIOBJ op = SelectObject(dc, pen);
            MoveToEx(dc, cb.left + sz * 2 / 9, cb.top + sz / 2, nullptr);
            LineTo(dc, cb.left + sz * 4 / 9, cb.top + sz * 3 / 4);
            LineTo(dc, cb.left + sz * 7 / 9, cb.top + sz / 4);
            SelectObject(dc, op);
            DeleteObject(pen);
        }
        RECT tr = r;
        tr.left = cb.right + S(8);
        DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else {
        DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

static std::wstring Compact(long long v) {
    if (v >= 1000000) return Fmt(L"%.1fM", v / 1e6);
    if (v >= 10000) return Fmt(L"%.1fk", v / 1e3);
    return Fmt(L"%lld", v);
}

static LRESULT CALLBACK TickerProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg != WM_PAINT) return DefWindowProcW(h, msg, wp, lp);
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    HBRUSH bg = CreateSolidBrush(C_BAR);
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);

    int x = S(12), cy = rc.bottom / 2;
    auto seg = [&](const std::wstring& t, COLORREF c, HFONT f) {
        SelectObject(dc, f);
        SIZE sz;
        GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz);
        SetTextColor(dc, c);
        TextOutW(dc, x, cy - sz.cy / 2, t.c_str(), (int)t.size());
        x += sz.cx;
    };
    auto badge = [&](const std::wstring& label, const std::wstring& val, COLORREF c) {
        SelectObject(dc, g_fontSmall);
        std::wstring t = label + L" " + val;
        SIZE sz;
        GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &sz);
        RECT b = { x, cy - S(11), x + sz.cx + S(16), cy + S(11) };
        RoundBox(dc, b, Mix(C_BAR, c, 14), Mix(C_BAR, c, 45), S(6));
        SetTextColor(dc, c);
        TextOutW(dc, x + S(8), cy - sz.cy / 2, t.c_str(), (int)t.size());
        x = b.right + S(8);
    };

    int up = 0, open = 0;
    for (auto& kv : g_hosts) {
        if (kv.second.up && !kv.second.lost) ++up;
        for (auto& p : kv.second.ports) if (p.state == ST_OPEN) ++open;
    }
    seg(L"EscanearRed ", C_GREEN, g_fontBold);
    seg(LocalCidr(), C_TEXT, g_fontMono);
    seg(L" > ", C_DIM, g_fontMono);
    seg(g_net.ok ? IpStr(g_net.ip) : L"sin red", C_CYAN, g_fontMono);
    seg(L"  \u00BB  ", C_GREEN, g_fontBold);
    badge(L"hosts", Fmt(L"%d", up), C_GREEN);
    badge(L"puertos", Fmt(L"%d", open), C_YELLOW);
    badge(L"sondas", Compact(g_probes.load()), C_CYAN);
    ULONGLONG el = g_scanning ? GetTickCount64() - g_scanStart : g_scanElapsed;
    badge(L"tiempo", Fmt(L"%02d:%02d", (int)(el / 60000), (int)(el / 1000 % 60)), C_BLUE);
    badge(L"recon", g_reconOn ? Fmt(L"ON  +%d  -%d", g_reconNew, g_reconLost) : L"OFF", g_reconOn ? C_MAGENTA : C_DIM);

    // Fase y progreso a la derecha
    SelectObject(dc, g_font);
    int total = g_progTotal, done = g_progDone;
    std::wstring ph = g_phase;
    if (g_scanning && total > 0) ph += Fmt(L"   %d%%", (int)(100.0 * std::min(done, total) / total));
    SIZE sz;
    GetTextExtentPoint32W(dc, ph.c_str(), (int)ph.size(), &sz);
    int px = std::max(x + S(10), (int)(rc.right - S(14) - sz.cx));
    SetTextColor(dc, g_scanning ? C_TEXT : C_DIM);
    RECT tr = { px, 0, rc.right - S(10), rc.bottom };
    DrawTextW(dc, ph.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (g_scanning) {
        RECT pb = { 0, rc.bottom - S(3), rc.right, rc.bottom };
        HBRUSH b1 = CreateSolidBrush(RGB(30, 36, 46));
        FillRect(dc, &pb, b1);
        DeleteObject(b1);
        if (total > 0) {
            pb.right = (LONG)((double)rc.right * std::min(done, total) / total);
            HBRUSH b2 = CreateSolidBrush(C_GREEN);
            FillRect(dc, &pb, b2);
            DeleteObject(b2);
        }
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(h, &ps);
    return 0;
}

static std::wstring g_statusLeft;
static LRESULT CALLBACK StatusProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg != WM_PAINT) return DefWindowProcW(h, msg, wp, lp);
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    HBRUSH bg = CreateSolidBrush(C_BAR);
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, g_fontSmall);
    std::wstring right = g_net.ok
        ? L"Interfaz: " + g_net.ifName + L"   \u00B7   Equipo " + IpStr(g_net.ip) + L"   \u00B7   Puerta de enlace " + IpStr(g_net.gw) +
          L"   \u00B7   Escanea solo redes tuyas o con permiso"
        : L"No se detectó una red con puerta de enlace";
    // Firma a la derecha del todo, en el color de acento
    SIZE cz;
    int clen = (int)wcslen(kCredit);
    GetTextExtentPoint32W(dc, kCredit, clen, &cz);
    SetTextColor(dc, RGB(200, 120, 255));
    TextOutW(dc, rc.right - cz.cx - S(12), (rc.bottom - cz.cy) / 2, kCredit, clen);
    rc.right -= cz.cx + S(30);
    SIZE sz;
    GetTextExtentPoint32W(dc, right.c_str(), (int)right.size(), &sz);
    SetTextColor(dc, C_DIM);
    TextOutW(dc, rc.right - sz.cx - S(12), (rc.bottom - sz.cy) / 2, right.c_str(), (int)right.size());
    SetTextColor(dc, C_TEXT2);
    RECT lr = { S(12), 0, rc.right - sz.cx - S(30), rc.bottom };
    DrawTextW(dc, g_statusLeft.c_str(), -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    EndPaint(h, &ps);
    return 0;
}

// Encabezados de lista oscuros (Windows 10 1809+): tema ItemsView + texto claro
static LRESULT CALLBACK ListSubclass(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_NOTIFY) {
        auto* nh = (NMHDR*)lp;
        if (nh->code == NM_CUSTOMDRAW && nh->hwndFrom == ListView_GetHeader(h)) {
            auto* cd = (NMCUSTOMDRAW*)lp;
            if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                if (g_winBuild >= 17763) SetTextColor(cd->hdc, C_TEXT2);
                return CDRF_DODEFAULT;
            }
        }
    }
    return DefSubclassProc(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Acciones
// ---------------------------------------------------------------------
static void UpdateStatusLeft() {
    int type = (int)SendMessageW(g_hType, CB_GETCURSEL, 0, 0);
    int tim = (int)SendMessageW(g_hTiming, CB_GETCURSEL, 0, 0);
    if (type < 0) type = 0;
    if (tim < 0) tim = 2;
    std::wstring ports = Trim(GetText(g_hPorts));
    std::wstring flags = kScans[type].flag;
    if (type == SC_TCP || type == SC_FAST || type == SC_VERSION || type == SC_INTENSE || type == SC_UDP || type == SC_ALL)
        if (!ports.empty()) flags += L" -p " + ports;
    if (IsOn(g_hPn) && type != SC_LIST) flags += L" -Pn";
    if (!IsOn(g_hNames)) flags += L" -n";
    g_statusLeft = L"Equivale a:  nmap " + flags + L" " + kTimings[tim].flag + L" " + Trim(GetText(g_hTarget));
    InvalidateRect(g_hStatus, nullptr, FALSE);
    SetWindowTextW(g_hDesc, kScans[type].desc);
}

static void StartScan(int forceType = -1, const std::wstring& forceTarget = L"") {
    if (g_scanning) return;
    if (forceType >= 0) SendMessageW(g_hType, CB_SETCURSEL, forceType, 0);
    if (!forceTarget.empty()) SetWindowTextW(g_hTarget, forceTarget.c_str());
    ScanParams p;
    p.type = (int)SendMessageW(g_hType, CB_GETCURSEL, 0, 0);
    p.timing = (int)SendMessageW(g_hTiming, CB_GETCURSEL, 0, 0);
    if (p.type < 0) p.type = 0;
    if (p.timing < 0) p.timing = 2;
    p.pn = IsOn(g_hPn) && p.type != SC_LIST;
    p.names = IsOn(g_hNames);
    p.targetText = Trim(GetText(g_hTarget));
    std::wstring err;
    if (!ParseTargets(p.targetText, p.targets, err)) {
        MessageBoxW(g_hWnd, err.c_str(), L"Objetivo", MB_ICONWARNING);
        return;
    }
    std::wstring portsText = Trim(GetText(g_hPorts));
    if (portsText.empty()) {
        switch (p.type) {
        case SC_FAST: for (int i = 0; i < 30; ++i) p.ports.push_back(kTopTcp[i]); std::sort(p.ports.begin(), p.ports.end()); break;
        case SC_ALL: ParsePorts(L"1-65535", false, p.ports, err); break;
        case SC_UDP: ParsePorts(L"top", true, p.ports, err); break;
        case SC_INTENSE: ParsePorts(L"top,1-1024", false, p.ports, err); break;
        default: ParsePorts(L"top", false, p.ports, err); break;
        }
    } else if (!ParsePorts(portsText, p.type == SC_UDP, p.ports, err)) {
        MessageBoxW(g_hWnd, err.c_str(), L"Puertos", MB_ICONWARNING);
        return;
    }
    bool portScan = p.type == SC_TCP || p.type == SC_FAST || p.type == SC_ALL || p.type == SC_UDP ||
                    p.type == SC_VERSION || p.type == SC_INTENSE;
    if (portScan) {
        unsigned long long work = (unsigned long long)p.targets.size() * p.ports.size();
        if (work > 2000000 && MessageBoxW(g_hWnd,
                Fmt(L"Vas a probar %llu combinaciones de equipo y puerto. Puede tardar bastante.\n\n¿Continuar?", work).c_str(),
                L"Escaneo grande", MB_ICONQUESTION | MB_YESNO) != IDYES)
            return;
        p.portsText = portsText.empty() ? Fmt(L"%u puertos (%s)", (unsigned)p.ports.size(),
                                              p.type == SC_UDP ? L"UDP comunes" : p.type == SC_ALL ? L"todos" :
                                              p.type == SC_FAST ? L"top 30" : p.type == SC_INTENSE ? L"comunes + 1-1024" : L"comunes")
                                        : portsText;
    } else {
        p.ports.clear();
    }
    g_lastParams = p;
    g_haveScan = true;
    g_stop = false;
    g_scanning = true;
    g_scanStart = GetTickCount64();
    g_phase = L"Iniciando...";
    g_progDone = 0;
    g_progTotal = 0;
    EnableWindow(g_hScan, FALSE);
    EnableWindow(g_hStop, TRUE);
    g_scanThread = std::thread(ScanMain, p);
    InvalidateRect(g_hTicker, nullptr, FALSE);
}

static void StopScan() {
    if (!g_scanning) return;
    g_stop = true;
    g_phase = L"Deteniendo...";
    InvalidateRect(g_hTicker, nullptr, FALSE);
}

static void SetRecon(bool on) {
    if (on == g_reconOn) return;
    if (on) {
        if (!g_net.ok) {
            MessageBoxW(g_hWnd, L"No se detectó una red local con puerta de enlace.", L"Recon en vivo", MB_ICONWARNING);
            SetOn(g_hRecon, false);
            return;
        }
        if (g_reconThread.joinable()) g_reconThread.join();
        g_reconStop = false;
        g_reconOn = true;
        g_reconNew = g_reconLost = 0;
        g_reconStart = g_lastTickerLine = GetTickCount64();
        AddTick(L"net.recon", L"Recon en vivo iniciado en " + LocalCidr() + L" (" + g_net.ifName +
                              L"): tabla ARP cada 2 s y sondeo ARP de la red cada 30 s");
        g_reconThread = std::thread(ReconMain);
    } else {
        g_reconStop = true;
        g_reconOn = false;
        if (g_reconThread.joinable()) g_reconThread.detach();   // termina solo en unos segundos
        AddTick(L"net.recon", Fmt(L"Recon en vivo detenido: %d endpoints nuevos, %d perdidos", g_reconNew, g_reconLost));
    }
    SetOn(g_hRecon, on);
    RefreshTickList();
    InvalidateRect(g_hTicker, nullptr, FALSE);
}

static void ClearAll() {
    if (g_scanning) return;
    g_hosts.clear();
    g_hostRows.clear();
    g_portRows.clear();
    g_portFilter = 0;
    g_tick.clear();
    g_probes = 0;
    g_scanElapsed = 0;
    g_haveScan = false;
    g_reconNew = g_reconLost = 0;
    g_phase = L"Listo";
    ListView_SetItemCountEx(g_hHosts, 0, 0);
    ListView_SetItemCountEx(g_hPortList, 0, 0);
    ListView_SetItemCountEx(g_hTickList, 0, 0);
    RefreshOutput();
    InvalidateRect(g_hTicker, nullptr, FALSE);
}

static const wchar_t* kTabNames[NTABS] = { L"Hosts", L"Puertos y servicios", L"Ticker (en vivo)", L"Salida estilo nmap" };

static void SelectTab(int t) {
    g_tab = t;
    for (int i = 0; i < NTABS; ++i) SetOn(g_hTabs[i], i == t);
    ShowWindow(g_hHosts, t == TAB_HOSTS ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hPortList, t == TAB_PORTS ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hTickList, t == TAB_TICKER ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hSeenList, t == TAB_TICKER ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hSeenTitle, t == TAB_TICKER ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hOutput, t == TAB_OUTPUT ? SW_SHOW : SW_HIDE);
    if (t == TAB_TICKER) RebuildSeen();
    if (t == TAB_OUTPUT) RefreshOutput();
    if (t == TAB_PORTS) {
        std::wstring name = g_portFilter ? L"Puertos de " + IpStr(g_portFilter) + L"  (Esc = todos)" : kTabNames[TAB_PORTS];
        SetWindowTextW(g_hTabs[TAB_PORTS], name.c_str());
    }
}

static void ExportCurrent() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    static const wchar_t* prefix[NTABS] = { L"hosts", L"puertos", L"ticker", L"salida_nmap" };
    const int tab = ActiveListTab();
    bool txt = tab == TAB_OUTPUT;
    wchar_t file[MAX_PATH];
    lstrcpynW(file, Fmt(L"escanearred_%s_%04d%02d%02d_%02d%02d%02d.%s", tab == TAB_SEEN ? L"hosts_vistos" : prefix[tab],
                        st.wYear, st.wMonth, st.wDay,
                        st.wHour, st.wMinute, st.wSecond, txt ? L"txt" : L"csv").c_str(), MAX_PATH);
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hWnd;
    ofn.lpstrFilter = txt ? L"Texto (*.txt)\0*.txt\0Todos\0*.*\0" : L"CSV (*.csv)\0*.csv\0Todos\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = txt ? L"txt" : L"csv";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;
    std::wstring out;
    int rows = 0;
    if (txt) out = BuildOutput();
    else {
        auto q = [](const std::wstring& s) {
            std::wstring r = L"\"";
            for (wchar_t c : s) { if (c == L'"') r += L'"'; r += c; }
            return r + L"\"";
        };
        HWND lv = ListOf(tab);
        HWND hdr = ListView_GetHeader(lv);
        int nc = Header_GetItemCount(hdr);
        for (int c = 0; c < nc; ++c) {
            wchar_t name[128] = L"";
            HDITEMW hi = {};
            hi.mask = HDI_TEXT;
            hi.pszText = name;
            hi.cchTextMax = 128;
            Header_GetItem(hdr, c, &hi);
            if (c) out += L",";
            out += q(name);
        }
        out += L"\r\n";
        rows = RowCount(tab);
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < nc; ++c) { if (c) out += L","; out += q(CellText(tab, r, c)); }
            out += L"\r\n";
        }
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, out.c_str(), (int)out.size(), nullptr, 0, nullptr, nullptr);
    std::string u(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, out.c_str(), (int)out.size(), &u[0], n, nullptr, nullptr);
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) { MessageBoxW(g_hWnd, L"No se pudo crear el archivo.", L"Exportar", MB_ICONERROR); return; }
    DWORD wr;
    const unsigned char bom[3] = { 0xEF, 0xBB, 0xBF };
    WriteFile(f, bom, 3, &wr, nullptr);
    WriteFile(f, u.data(), (DWORD)u.size(), &wr, nullptr);
    CloseHandle(f);
    std::wstring done = (txt ? std::wstring(L"Salida guardada en:\n") : Fmt(L"Se exportaron %d filas a:\n", rows)) + file;
    MessageBoxW(g_hWnd, done.c_str(), L"Exportar", MB_ICONINFORMATION);
}

static int SelRow() {
    int tab = ActiveListTab();
    HWND lv = ListOf(tab);
    if (!lv) return -1;
    int i = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
    return (i >= 0 && i < RowCount(tab)) ? i : -1;
}

static const Seen* SelSeen() {
    if (ActiveListTab() != TAB_SEEN) return nullptr;
    int i = SelRow();
    if (i < 0) return nullptr;
    auto it = g_seen.find(g_seenRows[i]);
    return it == g_seen.end() ? nullptr : &it->second;
}

static DWORD SelIp() {
    int i = SelRow();
    if (i < 0) return 0;
    int tab = ActiveListTab();
    if (tab == TAB_HOSTS) return g_hostRows[i];
    if (tab == TAB_PORTS) return g_portRows[i].ip;
    if (const Seen* s = SelSeen()) { DWORD ip = 0; ParseIPv4(s->ip, ip); return ip; }
    return 0;
}

static void ShowContextMenu() {
    if (g_tab != TAB_HOSTS && g_tab != TAB_PORTS && g_tab != TAB_TICKER) return;
    int row = SelRow();
    UINT f = row >= 0 ? MF_STRING : MF_STRING | MF_GRAYED;
    HMENU m = CreatePopupMenu();
    if (ActiveListTab() == TAB_SEEN) {
        const Seen* s = SelSeen();
        AppendMenuW(m, g_scanning ? MF_STRING | MF_GRAYED : f, IDM_SCANHOST, L"Escaneo intenso de este equipo (-A)");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, f, IDM_COPYIP, L"Copiar IP");
        AppendMenuW(m, (s && !s->mac.empty()) ? MF_STRING : MF_STRING | MF_GRAYED, IDM_COPYMAC, L"Copiar MAC");
        AppendMenuW(m, f, IDM_COPYROW, L"Copiar fila\tCtrl+C");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, f, IDM_FORGET, L"Olvidar este host");
        AppendMenuW(m, g_seen.empty() ? MF_STRING | MF_GRAYED : MF_STRING, IDM_FORGETALL, L"Borrar todo el historial...");
    } else if (g_tab == TAB_HOSTS) {
        DWORD ip = SelIp();
        const Host* h = ip ? &g_hosts[ip] : nullptr;
        bool web = h && (HasPort(*h, 80) || HasPort(*h, 443) || HasPort(*h, 8080));
        AppendMenuW(m, f, IDM_SHOWPORTS, L"Ver sus puertos\tDoble clic");
        AppendMenuW(m, g_scanning ? MF_STRING | MF_GRAYED : f, IDM_SCANHOST, L"Escaneo intenso de este equipo (-A)");
        AppendMenuW(m, web ? MF_STRING : MF_STRING | MF_GRAYED, IDM_BROWSER, L"Abrir en el navegador");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, f, IDM_COPYIP, L"Copiar IP");
        AppendMenuW(m, (h && h->hasMac) ? MF_STRING : MF_STRING | MF_GRAYED, IDM_COPYMAC, L"Copiar MAC");
        AppendMenuW(m, f, IDM_COPYROW, L"Copiar fila\tCtrl+C");
    } else if (g_tab == TAB_PORTS) {
        const PortInfo* p = PortAt(row, nullptr);
        bool web = p && !p->udp && p->state == ST_OPEN &&
                   (IsHttpPort(p->port) || IsTlsPort(p->port) || p->service.find(L"http") != std::wstring::npos);
        AppendMenuW(m, web ? MF_STRING : MF_STRING | MF_GRAYED, IDM_BROWSER, L"Abrir en el navegador");
        AppendMenuW(m, f, IDM_COPYADDR, L"Copiar IP:puerto");
        AppendMenuW(m, f, IDM_COPYROW, L"Copiar fila\tCtrl+C");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, g_scanning ? MF_STRING | MF_GRAYED : f, IDM_SCANHOST, L"Escaneo intenso de este equipo (-A)");
    } else {
        AppendMenuW(m, f, IDM_COPYROW, L"Copiar línea\tCtrl+C");
    }
    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

static void OpenBrowser() {
    std::wstring url;
    if (g_tab == TAB_HOSTS) {
        DWORD ip = SelIp();
        if (!ip) return;
        const Host& h = g_hosts[ip];
        url = HasPort(h, 80) ? L"http://" + IpStr(ip) + L"/" : HasPort(h, 443) ? L"https://" + IpStr(ip) + L"/"
                                                                                : L"http://" + IpStr(ip) + L":8080/";
    } else if (g_tab == TAB_PORTS) {
        const Host* h = nullptr;
        const PortInfo* p = PortAt(SelRow(), &h);
        if (!p) return;
        bool tls = IsTlsPort(p->port) || p->service == L"https";
        url = (tls ? L"https://" : L"http://") + IpStr(h->ip) + Fmt(L":%u/", p->port);
    }
    if (!url.empty()) ShellExecuteW(g_hWnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd,
                             (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_font, TRUE);
    return h;
}

static HWND MakeButton(const wchar_t* text, int id, int kind, bool on = false) {
    HWND h = MakeChild(L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, id);
    SetWindowLongPtrW(h, GWLP_USERDATA, kind | (on ? 0x100 : 0));
    return h;
}

struct ColSpec { const wchar_t* name; int w; int fmt; };
static const ColSpec kHostCols[NHCOLS] = {
    { L"", 30, LVCFMT_CENTER }, { L"IP", 150, LVCFMT_LEFT }, { L"Nombre", 210, LVCFMT_LEFT },
    { L"MAC", 135, LVCFMT_LEFT }, { L"Fabricante", 165, LVCFMT_LEFT }, { L"Sistema (estimado)", 200, LVCFMT_LEFT },
    { L"TTL", 45, LVCFMT_RIGHT }, { L"Latencia", 70, LVCFMT_RIGHT }, { L"Puertos abiertos", 300, LVCFMT_LEFT },
    { L"Detectado por", 120, LVCFMT_LEFT }, { L"Visto", 70, LVCFMT_LEFT },
};
static const ColSpec kPortCols[NPCOLS] = {
    { L"IP", 130, LVCFMT_LEFT }, { L"Puerto", 65, LVCFMT_RIGHT }, { L"Proto", 55, LVCFMT_LEFT },
    { L"Estado", 115, LVCFMT_LEFT }, { L"Servicio", 140, LVCFMT_LEFT }, { L"Versión / banner", 560, LVCFMT_LEFT },
    { L"Equipo", 220, LVCFMT_LEFT },
};
static const ColSpec kTickCols[NTCOLS] = {
    { L"Hora", 80, LVCFMT_LEFT }, { L"Evento", 135, LVCFMT_LEFT }, { L"Detalle", 1100, LVCFMT_LEFT },
};
static const ColSpec kSeenCols[NSCOLS] = {
    { L"Estado", 125, LVCFMT_LEFT }, { L"IP", 125, LVCFMT_LEFT }, { L"MAC", 140, LVCFMT_LEFT },
    { L"Fabricante", 175, LVCFMT_LEFT }, { L"Nombre", 240, LVCFMT_LEFT }, { L"Primera vez", 135, LVCFMT_LEFT },
    { L"Última vez", 135, LVCFMT_LEFT }, { L"Veces visto", 90, LVCFMT_RIGHT },
};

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

static HWND MakeList(int id, const ColSpec* cols, int n) {
    HWND h = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, id);
    ListView_SetExtendedListViewStyle(h, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetWindowTheme(h, L"DarkMode_Explorer", nullptr);
    if (g_winBuild >= 17763) SetWindowTheme(ListView_GetHeader(h), L"DarkMode_ItemsView", nullptr);
    ListView_SetBkColor(h, C_PANEL);
    ListView_SetTextBkColor(h, C_PANEL);
    ListView_SetTextColor(h, C_TEXT);
    SetListLogo(h, C_PANEL, 60, S(420));
    for (int i = 0; i < n; ++i) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lc.pszText = (LPWSTR)cols[i].name;
        lc.cx = S(cols[i].w);
        lc.fmt = cols[i].fmt;
        ListView_InsertColumn(h, i, &lc);
    }
    SetWindowSubclass(h, ListSubclass, 1, 0);
    return h;
}

static void CreateControls() {
    const wchar_t* lbls[4] = { L"Objetivo", L"Escaneo", L"Puertos", L"Velocidad" };
    for (int i = 0; i < 4; ++i) g_hLbl[i] = MakeChild(L"STATIC", lbls[i], SS_LEFT | SS_CENTERIMAGE, IDC_LBL1 + i);

    g_hTarget = MakeChild(L"EDIT", LocalCidr().c_str(), ES_AUTOHSCROLL | WS_TABSTOP, IDC_TARGET);
    SendMessageW(g_hTarget, EM_SETCUEBANNER, TRUE, (LPARAM)L"IP, red/24, rango o nombre");
    g_hPorts = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_PORTS);
    SendMessageW(g_hPorts, EM_SETCUEBANNER, TRUE, (LPARAM)L"auto (según el tipo)");

    g_hType = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_TYPE);
    for (int i = 0; i < NSCANS; ++i)
        SendMessageW(g_hType, CB_ADDSTRING, 0, (LPARAM)Fmt(L"%s   %s", kScans[i].name, kScans[i].flag).c_str());
    SendMessageW(g_hType, CB_SETCURSEL, SC_DISC, 0);
    g_hTiming = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_TIMING);
    for (int i = 0; i < NTIMINGS; ++i) SendMessageW(g_hTiming, CB_ADDSTRING, 0, (LPARAM)kTimings[i].name);
    SendMessageW(g_hTiming, CB_SETCURSEL, 3, 0);
    if (g_winBuild >= 17763) {
        SetWindowTheme(g_hType, L"DarkMode_CFD", nullptr);
        SetWindowTheme(g_hTiming, L"DarkMode_CFD", nullptr);
    }

    g_hScan = MakeButton(L"\u25B6  Escanear", IDC_SCAN, K_PRIMARY);
    g_hStop = MakeButton(L"\u25A0  Detener", IDC_STOP, K_DANGER);
    EnableWindow(g_hStop, FALSE);
    g_hPn = MakeButton(L"Sin ping (-Pn)", IDC_PN, K_TOGGLE, false);
    g_hNames = MakeButton(L"Resolver nombres", IDC_NAMES, K_TOGGLE, true);
    g_hRecon = MakeButton(L"Recon en vivo", IDC_RECON, K_TOGGLE, false);
    g_hClear = MakeButton(L"Limpiar", IDC_CLEAR, K_NORMAL);
    g_hExport = MakeButton(L"Exportar...", IDC_EXPORT, K_NORMAL);
    g_hDesc = MakeChild(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, IDC_DESC);

    g_hTicker = CreateWindowExW(0, L"SSTicker", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd,
                                (HMENU)(INT_PTR)IDC_TICKER, g_hInst, nullptr);
    for (int i = 0; i < NTABS; ++i) g_hTabs[i] = MakeButton(kTabNames[i], IDC_TAB0 + i, K_TAB, i == 0);

    g_hHosts = MakeList(IDC_HOSTS, kHostCols, NHCOLS);
    g_hPortList = MakeList(IDC_PORTLIST, kPortCols, NPCOLS);
    g_hTickList = MakeList(IDC_TICKLIST, kTickCols, NTCOLS);
    SendMessageW(g_hTickList, WM_SETFONT, (WPARAM)g_fontMono, TRUE);
    g_hSeenTitle = MakeChild(L"STATIC", L"HOSTS VISTOS", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, IDC_SEENTITLE);
    SendMessageW(g_hSeenTitle, WM_SETFONT, (WPARAM)g_fontBold, TRUE);
    g_hSeenList = MakeList(IDC_SEENLIST, kSeenCols, NSCOLS);
    g_hOutput =MakeChild(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL | WS_VSCROLL | WS_HSCROLL,
                          IDC_OUTPUT);
    SendMessageW(g_hOutput, WM_SETFONT, (WPARAM)g_fontMono, TRUE);
    SendMessageW(g_hOutput, EM_SETLIMITTEXT, 0, 0);
    SetWindowTheme(g_hOutput, L"DarkMode_Explorer", nullptr);
    g_hStatus = CreateWindowExW(0, L"SSStatus", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd,
                                (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int pad = S(12), rowH = S(32), y = S(12), x = pad, gap = S(8);
    auto lbl = [&](int i, int w) {
        MoveWindow(g_hLbl[i], x, y, w, rowH, TRUE);
        x += w;
    };
    auto edit = [&](HWND h, RECT& frame, int w) {
        frame = { x, y, x + w, y + rowH };
        int eh = g_fontH + S(2);
        MoveWindow(h, x + S(9), y + (rowH - eh) / 2, w - S(18), eh, TRUE);
        x += w + gap * 2;
    };
    auto combo = [&](HWND h, int w) {
        MoveWindow(h, x, y + S(4), w, S(300), TRUE);
        x += w + gap * 2;
    };
    lbl(0, S(64));
    edit(g_hTarget, g_frameTarget, S(210));
    lbl(1, S(62));
    combo(g_hType, S(290));
    lbl(2, S(60));
    edit(g_hPorts, g_framePorts, S(170));
    lbl(3, S(72));
    combo(g_hTiming, S(130));
    MoveWindow(g_hScan, x, y, S(120), rowH, TRUE);
    x += S(120) + gap;
    MoveWindow(g_hStop, x, y, S(105), rowH, TRUE);

    y += rowH + S(10);
    x = pad;
    int th = S(30);
    MoveWindow(g_hPn, x, y, S(140), th, TRUE); x += S(140) + gap;
    MoveWindow(g_hNames, x, y, S(160), th, TRUE); x += S(160) + gap;
    MoveWindow(g_hRecon, x, y, S(150), th, TRUE); x += S(150) + gap;
    MoveWindow(g_hClear, x, y, S(90), th, TRUE); x += S(90) + gap;
    MoveWindow(g_hExport, x, y, S(110), th, TRUE); x += S(110) + gap * 2;
    MoveWindow(g_hDesc, x, y, std::max(0, (int)rc.right - x - pad), th, TRUE);

    y += th + S(12);
    int tickH = S(40);
    MoveWindow(g_hTicker, 0, y, rc.right, tickH, TRUE);
    y += tickH + S(6);
    int tabH = S(34);
    x = pad / 2;
    for (int i = 0; i < NTABS; ++i) {
        int w = S(i == TAB_PORTS ? 290 : 170);
        MoveWindow(g_hTabs[i], x, y, w, tabH, TRUE);
        x += w;
    }
    y += tabH + S(2);
    int stH = S(26);
    int ch = std::max(0, (int)rc.bottom - stH - y);
    MoveWindow(g_hHosts, 0, y, rc.right, ch, TRUE);
    MoveWindow(g_hPortList, 0, y, rc.right, ch, TRUE);
    // Pestaña Ticker: registro arriba, tabla de hosts vistos abajo
    int titleH = S(30);
    int tickPart = std::max(S(80), (ch - titleH) * 55 / 100);
    MoveWindow(g_hTickList, 0, y, rc.right, tickPart, TRUE);
    MoveWindow(g_hSeenTitle, pad, y + tickPart, std::max(0, (int)rc.right - 2 * pad), titleH, TRUE);
    MoveWindow(g_hSeenList, 0, y + tickPart + titleH, rc.right, std::max(0, ch - tickPart - titleH), TRUE);
    MoveWindow(g_hOutput, 0, y, rc.right, ch, TRUE);
    MoveWindow(g_hStatus, 0, rc.bottom - stH, rc.right, stH, TRUE);
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

static int TabOfList(UINT_PTR id) {
    return id == IDC_HOSTS ? TAB_HOSTS : id == IDC_PORTLIST ? TAB_PORTS : id == IDC_TICKLIST ? TAB_TICKER
         : id == IDC_SEENLIST ? TAB_SEEN : -1;
}

static COLORREF CellColor(int tab, int row, int col) {
    if (tab == TAB_HOSTS) {
        auto it = g_hosts.find(g_hostRows[row]);
        if (it == g_hosts.end()) return C_TEXT;
        const Host& h = it->second;
        if (h.lost) return col == H_STATE ? C_RED : C_DIM;
        switch (col) {
        case H_STATE: return h.up ? C_GREEN : C_DIM;
        case H_IP: return h.self ? C_YELLOW : h.gateway ? C_MAGENTA : C_CYAN;
        case H_NAME: return C_TEXT;
        case H_VENDOR: return C_TEXT2;
        case H_OS: return C_ORANGE;
        case H_PORTS: return C_GREEN;
        default: return C_DIM;
        }
    }
    if (tab == TAB_PORTS) {
        const PortInfo* p = PortAt(row, nullptr);
        if (!p) return C_TEXT;
        switch (col) {
        case P_IP: return C_CYAN;
        case P_PORT: return C_YELLOW;
        case P_STATE: return StateColor(p->state);
        case P_SVC: return C_MAGENTA;
        case P_VER: return C_TEXT;
        default: return C_DIM;
        }
    }
    if (tab == TAB_TICKER) {
        if (row >= (int)g_tick.size()) return C_TEXT;
        if (col == T_TAG) return g_tick[row].color;
        if (col == T_TIME) return C_DIM;
        return C_TEXT;
    }
    if (tab == TAB_SEEN) {
        auto it = g_seen.find(g_seenRows[row]);
        if (it == g_seen.end()) return C_TEXT;
        bool on = SeenOnline(it->second);
        switch (col) {
        case S_STATE: return on ? C_GREEN : C_DIM;
        case S_IP: return on ? C_CYAN : C_TEXT2;
        case S_NAME: return on ? C_TEXT : C_TEXT2;
        case S_VENDOR: return C_TEXT2;
        case S_COUNT: return C_YELLOW;
        default: return C_DIM;
        }
    }
    return C_TEXT;
}

static LRESULT OnNotify(NMHDR* nh) {
    int tab = TabOfList(nh->idFrom);
    if (tab < 0) return 0;
    switch (nh->code) {
    case LVN_GETDISPINFOW: {
        auto* di = (NMLVDISPINFOW*)nh;
        if ((di->item.mask & LVIF_TEXT) && di->item.iItem >= 0 && di->item.iItem < RowCount(tab))
            lstrcpynW(di->item.pszText, CellText(tab, di->item.iItem, di->item.iSubItem).c_str(), di->item.cchTextMax);
        return 0;
    }
    case NM_CUSTOMDRAW: {
        auto* cd = (NMLVCUSTOMDRAW*)nh;
        if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) { DrawListLogo(cd->nmcd); return CDRF_NOTIFYITEMDRAW; }
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) DrawRowBg(cd->nmcd);
        int i = (int)cd->nmcd.dwItemSpec;
        if (i < 0 || i >= RowCount(tab)) return CDRF_DODEFAULT;
        COLORREF bk = g_logoBg ? CLR_NONE : (i & 1) ? C_PANEL2 : C_PANEL;   // con logo: filas transparentes
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
            cd->clrTextBk = bk;
            return CDRF_NOTIFYSUBITEMDRAW;
        }
        if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
            cd->clrText = CellColor(tab, i, cd->iSubItem);
            cd->clrTextBk = bk;
            return CDRF_NEWFONT;
        }
        return CDRF_DODEFAULT;
    }
    case LVN_COLUMNCLICK: {
        int c = ((NMLISTVIEW*)nh)->iSubItem;
        if (tab == TAB_HOSTS) {
            if (c == g_hSortCol) g_hSortAsc = !g_hSortAsc;
            else { g_hSortCol = c; g_hSortAsc = !(c == H_PORTS || c == H_SEEN || c == H_STATE); }
            RebuildHosts();
        } else if (tab == TAB_PORTS) {
            if (c == g_pSortCol) g_pSortAsc = !g_pSortAsc;
            else { g_pSortCol = c; g_pSortAsc = true; }
            RebuildPorts();
        } else if (tab == TAB_SEEN) {
            if (c == g_sSortCol) g_sSortAsc = !g_sSortAsc;
            else { g_sSortCol = c; g_sSortAsc = !(c == S_STATE || c == S_FIRST || c == S_LAST || c == S_COUNT); }
            RebuildSeen();
        }
        return 0;
    }
    case NM_RCLICK:
        ShowContextMenu();
        return 0;
    case NM_DBLCLK:
        if (tab == TAB_HOSTS) PostMessageW(g_hWnd, WM_COMMAND, IDM_SHOWPORTS, 0);
        else if (tab == TAB_PORTS) PostMessageW(g_hWnd, WM_COMMAND, IDM_BROWSER, 0);
        return 0;
    }
    return 0;
}

static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_SCAN: case IDM_SCAN: StartScan(); break;
    case IDC_STOP: StopScan(); break;
    case IDM_ESC:
        if (g_scanning) StopScan();
        else if (g_portFilter) { g_portFilter = 0; RebuildPorts(); SelectTab(g_tab); }
        break;
    case IDC_PN: case IDC_NAMES:
        if (code == BN_CLICKED) { HWND h = GetDlgItem(g_hWnd, id); SetOn(h, !IsOn(h)); UpdateStatusLeft(); }
        break;
    case IDC_RECON: case IDM_RECON: SetRecon(!g_reconOn); break;
    case IDC_CLEAR: ClearAll(); break;
    case IDC_EXPORT: case IDM_EXPORT: ExportCurrent(); break;
    case IDC_TAB0: case IDC_TAB1: case IDC_TAB2: case IDC_TAB3: SelectTab(id - IDC_TAB0); break;
    case IDM_TAB1: case IDM_TAB2: case IDM_TAB3: case IDM_TAB4: SelectTab(id - IDM_TAB1); break;
    case IDC_TYPE: case IDC_TIMING:
        if (code == CBN_SELCHANGE) UpdateStatusLeft();
        break;
    case IDC_TARGET: case IDC_PORTS:
        if (code == EN_CHANGE) UpdateStatusLeft();
        if (code == EN_SETFOCUS || code == EN_KILLFOCUS) InvalidateRect(g_hWnd, nullptr, FALSE);
        break;
    case IDM_FOCUSTARGET:
        SetFocus(g_hTarget);
        SendMessageW(g_hTarget, EM_SETSEL, 0, -1);
        break;
    case IDM_COPYROW: {
        HWND f = GetFocus();
        if (f == g_hTarget || f == g_hPorts || f == g_hOutput) { SendMessageW(f, WM_COPY, 0, 0); break; }
        int r = SelRow();
        if (r < 0) break;
        int tab = ActiveListTab();
        HWND lv = ListOf(tab);
        int nc = Header_GetItemCount(ListView_GetHeader(lv));
        std::wstring s;
        for (int c = 0; c < nc; ++c) { if (c) s += L'\t'; s += CellText(tab, r, c); }
        CopyToClipboard(s);
        break;
    }
    case IDM_COPYIP: { DWORD ip = SelIp(); if (ip) CopyToClipboard(IpStr(ip)); break; }
    case IDM_COPYMAC: {
        if (const Seen* s = SelSeen()) { if (!s->mac.empty()) CopyToClipboard(s->mac); break; }
        DWORD ip = SelIp();
        if (ip && g_hosts[ip].hasMac) CopyToClipboard(MacStr(g_hosts[ip].mac));
        break;
    }
    case IDM_FORGET: {
        const Seen* s = SelSeen();
        if (!s) break;
        std::wstring key = s->key;
        g_seen.erase(key);
        g_seenSaveDirty = true;
        RebuildSeen();
        SaveSeen();
        break;
    }
    case IDM_FORGETALL:
        if (MessageBoxW(g_hWnd, Fmt(L"¿Borrar los %d hosts del historial?\n\nNo se puede deshacer.", (int)g_seen.size()).c_str(),
                        L"Hosts vistos", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES) {
            g_seen.clear();
            RebuildSeen();
            SaveSeen();
        }
        break;
    case IDM_COPYADDR: {
        const Host* h = nullptr;
        const PortInfo* p = PortAt(SelRow(), &h);
        if (p) CopyToClipboard(IpStr(h->ip) + Fmt(L":%u", p->port));
        break;
    }
    case IDM_BROWSER: OpenBrowser(); break;
    case IDM_SHOWPORTS: {
        DWORD ip = SelIp();
        if (!ip) break;
        g_portFilter = ip;
        RebuildPorts();
        SelectTab(TAB_PORTS);
        break;
    }
    case IDM_SCANHOST: {
        DWORD ip = SelIp();
        if (ip) { SetWindowTextW(g_hPorts, L""); StartScan(SC_INTENSE, IpStr(ip)); }
        break;
    }
    }
}

static void PaintMain(HWND h) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    FillRect(dc, &rc, g_brBg);
    HWND f = GetFocus();
    RoundBox(dc, g_frameTarget, C_INPUT, f == g_hTarget ? C_GREEN : C_BORDER, S(8));
    RoundBox(dc, g_framePorts, C_INPUT, f == g_hPorts ? C_GREEN : C_BORDER, S(8));
    EndPaint(h, &ps);
}

static void ApplyDarkTitle(HWND h) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    typedef HRESULT(WINAPI * PFN)(HWND, DWORD, LPCVOID, DWORD);
    auto fn = (PFN)(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
    BOOL on = TRUE;
    if (fn && FAILED(fn(h, 20, &on, sizeof(on)))) fn(h, 19, &on, sizeof(on));
}

static void InitDarkMenus() {   // menús contextuales oscuros (Windows 10 1903+)
    if (g_winBuild < 18362) return;
    HMODULE ux = LoadLibraryW(L"uxtheme.dll");
    if (!ux) return;
    typedef int(WINAPI * PFN_Mode)(int);
    typedef void(WINAPI * PFN_Flush)();
    auto setMode = (PFN_Mode)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    auto flush = (PFN_Flush)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(136));
    if (setMode) setMode(2);
    if (flush) flush();
}

static DWORD WindowsBuild() {
    typedef LONG(WINAPI * PFN)(PRTL_OSVERSIONINFOW);
    auto fn = (PFN)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    RTL_OSVERSIONINFOW v = {};
    v.dwOSVersionInfoSize = sizeof(v);
    if (fn && fn(&v) == 0) return v.dwMajorVersion >= 10 ? v.dwBuildNumber : 0;
    return 0;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        ApplyDarkTitle(h);
        CreateControls();
        Layout();
        UpdateStatusLeft();
        RefreshOutput();
        AddTick(L"sys.log", L"EscanearRed listo. " + (g_net.ok ? L"Red local " + LocalCidr() + L" en " + g_net.ifName + L"." :
                                                                std::wstring(L"No se detectó red local.")) +
                            (g_ouiExtra.empty() ? L"" : Fmt(L"  Base de fabricantes cargada: %u prefijos.", (unsigned)g_ouiExtra.size())));
        AddTick(L"sys.log", g_seenFile.empty() ? std::wstring(L"No se pudo elegir dónde guardar el historial de hosts vistos.")
                                               : Fmt(L"Historial: %d hosts vistos cargados (se guarda en %s)", (int)g_seen.size(),
                                                     g_seenFile.c_str()));
        RefreshTickList();
        SelectTab(TAB_HOSTS);
        SetTimer(h, TIMER_UI, 120, nullptr);
        SetTimer(h, TIMER_SEC, 1000, nullptr);
        return 0;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(1100);
        mm->ptMinTrackSize.y = S(560);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        PaintMain(h);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_UI) Drain();
        else {
            if (g_reconOn && GetTickCount64() - g_lastTickerLine >= 60000) {
                g_lastTickerLine = GetTickCount64();
                int act = 0;
                for (auto& kv : g_hosts) if (kv.second.reconKnown && !kv.second.lost) ++act;
                AddTick(L"ticker", Fmt(L"%d endpoints activos en %s \u00B7 %d nuevos \u00B7 %d perdidos desde que empezó el recon",
                                       act, LocalCidr().c_str(), g_reconNew, g_reconLost));
            }
            static int secs = 0;
            if (g_tab == TAB_TICKER && ++secs % 5 == 0) RebuildSeen();   // "hace X min" y quién sigue en línea
            if (g_seenSaveDirty && GetTickCount64() - g_seenLastSave >= 5000) SaveSeen();
            InvalidateRect(g_hTicker, nullptr, FALSE);
        }
        return 0;
    case WM_DRAWITEM: {
        auto* d = (DRAWITEMSTRUCT*)lp;
        if (d->CtlType == ODT_BUTTON) { DrawButton(d); return TRUE; }
        break;
    }
    case WM_CTLCOLOREDIT: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, C_TEXT);
        SetBkColor(dc, C_INPUT);
        return (LRESULT)g_brInput;
    }
    case WM_CTLCOLORLISTBOX: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, C_TEXT);
        SetBkColor(dc, C_INPUT);
        return (LRESULT)g_brInput;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        HWND c = (HWND)lp;
        if (c == g_hOutput) {
            SetTextColor(dc, C_TEXT);
            SetBkColor(dc, C_PANEL);
            return (LRESULT)g_brPanel;
        }
        SetTextColor(dc, c == g_hDesc ? C_DIM : c == g_hSeenTitle ? C_GREEN : C_TEXT2);
        SetBkColor(dc, C_BG);
        return (LRESULT)g_brBg;
    }
    case WM_NOTIFY:
        return OnNotify((NMHDR*)lp);
    case WM_COMMAND:
        OnCommand(LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_CLOSE:
        if (g_scanning) {
            g_stop = true;
            Sleep(200);
        }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_UI);
        KillTimer(h, TIMER_SEC);
        if (g_seenSaveDirty) SaveSeen();
        g_stop = true;
        g_reconStop = true;
        if (g_scanThread.joinable()) g_scanThread.detach();
        if (g_reconThread.joinable()) g_reconThread.detach();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// Icono: radar verde, generado por código
static HICON CreateAppIcon(int sz) {
    HDC sdc = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(sdc);
    HBITMAP color = CreateCompatibleBitmap(sdc, sz, sz);
    HBITMAP mask = CreateBitmap(sz, sz, 1, 1, nullptr);
    RECT r = { 0, 0, sz, sz };
    HGDIOBJ ob = SelectObject(dc, color);
    FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    HBRUSH fill = CreateSolidBrush(RGB(12, 30, 20));
    HPEN ring = CreatePen(PS_SOLID, std::max(1, sz / 16), RGB(80, 230, 140));
    HGDIOBJ obr = SelectObject(dc, fill), op = SelectObject(dc, ring);
    Ellipse(dc, 1, 1, sz - 1, sz - 1);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    Ellipse(dc, sz / 4, sz / 4, sz * 3 / 4, sz * 3 / 4);
    MoveToEx(dc, sz / 2, sz / 2, nullptr);
    LineTo(dc, sz - sz / 6, sz / 6);
    HBRUSH dot = CreateSolidBrush(RGB(255, 200, 80));
    SelectObject(dc, dot);
    SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, sz * 5 / 8, sz / 3, sz * 5 / 8 + sz / 6, sz / 3 + sz / 6);
    SelectObject(dc, obr);
    SelectObject(dc, op);
    DeleteObject(fill);
    DeleteObject(ring);
    DeleteObject(dot);
    SelectObject(dc, mask);
    FillRect(dc, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
    HDC cdc = CreateCompatibleDC(sdc);
    HGDIOBJ oc = SelectObject(cdc, color);
    for (int y = 0; y < sz; ++y)
        for (int x = 0; x < sz; ++x)
            if (GetPixel(cdc, x, y) != RGB(0, 0, 0)) SetPixel(dc, x, y, RGB(0, 0, 0));
    SelectObject(cdc, oc);
    DeleteDC(cdc);
    SelectObject(dc, ob);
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

// Icono de la app: la imagen incrustada en el .exe (app.ico); si falta, el dibujado
static HICON LoadAppIcon(int size) {
    HICON h = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
    return h ? h : CreateAppIcon(size);
}
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    g_winBuild = WindowsBuild();
    InitDarkMenus();

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfHeight = -S(14);
    lf.lfQuality = CLEARTYPE_QUALITY;
    g_font = CreateFontIndirectW(&lf);
    lf.lfWeight = FW_SEMIBOLD;
    g_fontBold = CreateFontIndirectW(&lf);
    lf.lfWeight = FW_NORMAL;
    lf.lfHeight = -S(12);
    g_fontSmall = CreateFontIndirectW(&lf);
    LOGFONTW mf = {};
    mf.lfHeight = -S(13);
    mf.lfQuality = CLEARTYPE_QUALITY;
    lstrcpyW(mf.lfFaceName, L"Consolas");
    g_fontMono = CreateFontIndirectW(&mf);
    {
        HDC dc = GetDC(nullptr);
        HGDIOBJ o = SelectObject(dc, g_font);
        TEXTMETRICW tm;
        GetTextMetricsW(dc, &tm);
        g_fontH = tm.tmHeight;
        SelectObject(dc, o);
        ReleaseDC(nullptr, dc);
    }
    g_brBg = CreateSolidBrush(C_BG);
    g_brPanel = CreateSolidBrush(C_PANEL);
    g_brInput = CreateSolidBrush(C_INPUT);

    DetectLocalNet();
    LoadOuiFile();
    LoadSeen();

    HICON big = LoadAppIcon(GetSystemMetrics(SM_CXICON));
    HICON small = LoadAppIcon(GetSystemMetrics(SM_CXSMICON));

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = g_brBg;
    wc.lpszClassName = L"EscanearRedMain";
    wc.hIcon = big;
    wc.hIconSm = small;
    RegisterClassExW(&wc);

    WNDCLASSEXW tc = {};
    tc.cbSize = sizeof(tc);
    tc.lpfnWndProc = TickerProc;
    tc.hInstance = hInst;
    tc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    tc.lpszClassName = L"SSTicker";
    RegisterClassExW(&tc);
    tc.lpfnWndProc = StatusProc;
    tc.lpszClassName = L"SSStatus";
    RegisterClassExW(&tc);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1400), (int)(wa.right - wa.left)), ht = std::min(S(820), (int)(wa.bottom - wa.top));
    std::wstring title = std::wstring(L"EscanearRed \u2014 Escáner de red y recon en vivo   \u00B7   ") + kCredit;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(),
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2,
                                w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    ACCEL acc[] = {
        { FVIRTKEY, VK_F5, IDM_SCAN },
        { FVIRTKEY, VK_ESCAPE, IDM_ESC },
        { FVIRTKEY | FCONTROL, 'E', IDM_EXPORT },
        { FVIRTKEY | FCONTROL, 'C', IDM_COPYROW },
        { FVIRTKEY | FCONTROL, 'R', IDM_RECON },
        { FVIRTKEY | FCONTROL, 'L', IDM_FOCUSTARGET },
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
    WSACleanup();
    ExitProcess((UINT)msg.wParam);   // corta hilos de sondeo que sigan esperando respuesta
}
