// =====================================================================
//  red.h - Consumo de red por programa (Red.ps1) y conexiones / puertos
//  abiertos (Conexiones.ps1)
// =====================================================================
#pragma once
#include "comun.h"
#include "sistema.h"
#include "tabla.h"
#include "procesos.h"

// ---------------------------------------------------------------------
//  Tablas de conexiones del sistema
// ---------------------------------------------------------------------
struct TcpConn {
    int family = 4;
    DWORD state = 0, pid = 0;
    DWORD la = 0, ra = 0, lp = 0, rp = 0;          // en bruto (para EStats)
    UCHAR la6[16] = {}, ra6[16] = {};
    DWORD lscope = 0, rscope = 0;
    std::wstring lip, rip;
    DWORD lport = 0, rport = 0;
};

struct UdpEp {
    int family = 4;
    DWORD pid = 0, lport = 0;
    std::wstring lip;
};

static DWORD PortFromRaw(DWORD p) { return ((p & 0xFF) << 8) | ((p >> 8) & 0xFF); }

static std::wstring FormatIPv4(DWORD addr) {
    const BYTE* b = (const BYTE*)&addr;
    return Fmt(L"%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

static std::wstring FormatIPv6(const UCHAR* a) {
    unsigned short w[8];
    for (int i = 0; i < 8; ++i) w[i] = (unsigned short)((a[2 * i] << 8) | a[2 * i + 1]);
    if (!w[0] && !w[1] && !w[2] && !w[3] && !w[4] && w[5] == 0xFFFF)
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

static void QueryTcp(std::vector<TcpConn>& out) {
    std::vector<BYTE> buf;
    if (FetchTable(buf, [](void* p, DWORD* sz) { return GetExtendedTcpTable(p, sz, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0); })) {
        auto* t = (MIB_TCPTABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            const auto& r = t->table[i];
            TcpConn c;
            c.family = 4; c.state = r.dwState; c.pid = r.dwOwningPid;
            c.la = r.dwLocalAddr; c.ra = r.dwRemoteAddr; c.lp = r.dwLocalPort; c.rp = r.dwRemotePort;
            c.lport = PortFromRaw(r.dwLocalPort); c.rport = PortFromRaw(r.dwRemotePort);
            c.lip = FormatIPv4(r.dwLocalAddr); c.rip = FormatIPv4(r.dwRemoteAddr);
            out.push_back(std::move(c));
        }
    }
    buf.clear();
    if (FetchTable(buf, [](void* p, DWORD* sz) { return GetExtendedTcpTable(p, sz, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0); })) {
        auto* t = (MIB_TCP6TABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            const auto& r = t->table[i];
            TcpConn c;
            c.family = 6; c.state = r.dwState; c.pid = r.dwOwningPid;
            c.lp = r.dwLocalPort; c.rp = r.dwRemotePort;
            memcpy(c.la6, r.ucLocalAddr, 16); memcpy(c.ra6, r.ucRemoteAddr, 16);
            c.lscope = r.dwLocalScopeId; c.rscope = r.dwRemoteScopeId;
            c.lport = PortFromRaw(r.dwLocalPort); c.rport = PortFromRaw(r.dwRemotePort);
            c.lip = FormatIPv6(r.ucLocalAddr); c.rip = FormatIPv6(r.ucRemoteAddr);
            out.push_back(std::move(c));
        }
    }
}

static void QueryUdp(std::vector<UdpEp>& out) {
    std::vector<BYTE> buf;
    if (FetchTable(buf, [](void* p, DWORD* sz) { return GetExtendedUdpTable(p, sz, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0); })) {
        auto* t = (MIB_UDPTABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i)
            out.push_back({ 4, t->table[i].dwOwningPid, PortFromRaw(t->table[i].dwLocalPort), FormatIPv4(t->table[i].dwLocalAddr) });
    }
    buf.clear();
    if (FetchTable(buf, [](void* p, DWORD* sz) { return GetExtendedUdpTable(p, sz, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0); })) {
        auto* t = (MIB_UDP6TABLE_OWNER_PID*)buf.data();
        for (DWORD i = 0; i < t->dwNumEntries; ++i)
            out.push_back({ 6, t->table[i].dwOwningPid, PortFromRaw(t->table[i].dwLocalPort), FormatIPv6(t->table[i].ucLocalAddr) });
    }
}

static bool IsLoopbackIp(const std::wstring& ip) {
    return ip.compare(0, 4, L"127.") == 0 || ip == L"::1" || ip.compare(0, 11, L"::ffff:127.") == 0;
}

static bool IsLocalOrAny(const std::wstring& ip) {   // como Test-IpLocal del script
    return IsLoopbackIp(ip) || ip == L"0.0.0.0" || ip == L"::";
}

static const wchar_t* ServiceName(DWORD port) {
    switch (port) {
    case 20: case 21: return L"FTP";   case 22: return L"SSH";     case 23: return L"Telnet";
    case 25: return L"SMTP";           case 53: return L"DNS";     case 67: case 68: return L"DHCP";
    case 80: return L"HTTP";           case 110: return L"POP3";   case 123: return L"NTP";
    case 135: return L"RPC (Windows)"; case 137: case 138: case 139: return L"NetBIOS (Windows)";
    case 143: return L"IMAP";          case 161: case 162: return L"SNMP";
    case 389: return L"LDAP";          case 443: return L"HTTPS";  case 445: return L"SMB (compartir archivos)";
    case 465: case 587: return L"SMTP-TLS"; case 500: case 4500: return L"IPsec";
    case 853: return L"DNS-TLS";       case 993: return L"IMAPS";  case 995: return L"POP3S";
    case 1433: return L"SQL Server";   case 1900: return L"SSDP/UPnP"; case 1883: return L"MQTT";
    case 3306: return L"MySQL";        case 3389: return L"Escritorio remoto (RDP)";
    case 5040: return L"CDP (Windows)"; case 5353: return L"mDNS"; case 5355: return L"LLMNR";
    case 5357: case 5358: return L"WSD"; case 5432: return L"PostgreSQL"; case 5900: return L"VNC";
    case 7680: return L"Optimización de entrega"; case 8080: case 8000: case 8008: return L"HTTP-alt";
    case 8443: return L"HTTPS-alt";    case 27017: return L"MongoDB";
    default: return nullptr;
    }
}

static bool IsWindowsPort(DWORD p) { return p == 135 || p == 139 || p == 445 || p == 5040 || (p >= 49664 && p <= 49670); }

// ---------------------------------------------------------------------
//  Consumo de red por programa (EStats de TCP; requiere administrador)
// ---------------------------------------------------------------------
struct NetApp {
    std::wstring name, path;
    double rIn = 0, rOut = 0, tIn = 0, tOut = 0;
    int conns = 0;
    std::unordered_map<std::wstring, double> dest;   // IP → bytes en la sesión
};

static std::unordered_map<std::string, std::pair<ULONG64, ULONG64>> g_connBytes;
static std::unordered_map<std::wstring, NetApp> g_netApps;
static ULONGLONG g_lastRedTick = 0;
static bool g_estatsDenied = false;
static std::wstring g_udpProgs;          // programas con puertos UDP abiertos
static ULONGLONG g_lastUdpProgs = 0;
static std::vector<TcpConn> g_tcpNow;    // última lectura (la usan Red y Conexiones)

static std::string ConnKey(const TcpConn& c) {
    std::string k(1, (char)c.family);
    if (c.family == 4) {
        k.append((const char*)&c.la, 4); k.append((const char*)&c.ra, 4);
    } else {
        k.append((const char*)c.la6, 16); k.append((const char*)c.ra6, 16);
    }
    k.append((const char*)&c.lp, 4); k.append((const char*)&c.rp, 4);
    return k;
}

static bool ReadConnBytes(const TcpConn& c, ULONG64& in, ULONG64& out, bool enable) {
    TCP_ESTATS_DATA_ROD_v0 rod = {};
    ULONG r;
    if (c.family == 4) {
        MIB_TCPROW row = {};
        row.dwState = c.state;
        row.dwLocalAddr = c.la; row.dwLocalPort = c.lp;
        row.dwRemoteAddr = c.ra; row.dwRemotePort = c.rp;
        if (enable) {
            TCP_ESTATS_DATA_RW_v0 rw = {};
            rw.EnableCollection = TRUE;
            r = SetPerTcpConnectionEStats(&row, TcpConnectionEstatsData, (PUCHAR)&rw, 0, sizeof(rw), 0);
            if (r == ERROR_ACCESS_DENIED) g_estatsDenied = true;
            if (r != NO_ERROR) return false;
        }
        r = GetPerTcpConnectionEStats(&row, TcpConnectionEstatsData, nullptr, 0, 0, nullptr, 0, 0, (PUCHAR)&rod, 0, sizeof(rod));
    } else {
        MIB_TCP6ROW row = {};
        row.State = (MIB_TCP_STATE)c.state;
        memcpy(&row.LocalAddr, c.la6, 16);  row.dwLocalScopeId = c.lscope;  row.dwLocalPort = c.lp;
        memcpy(&row.RemoteAddr, c.ra6, 16); row.dwRemoteScopeId = c.rscope; row.dwRemotePort = c.rp;
        if (enable) {
            TCP_ESTATS_DATA_RW_v0 rw = {};
            rw.EnableCollection = TRUE;
            r = SetPerTcp6ConnectionEStats(&row, TcpConnectionEstatsData, (PUCHAR)&rw, 0, sizeof(rw), 0);
            if (r == ERROR_ACCESS_DENIED) g_estatsDenied = true;
            if (r != NO_ERROR) return false;
        }
        r = GetPerTcp6ConnectionEStats(&row, TcpConnectionEstatsData, nullptr, 0, 0, nullptr, 0, 0, (PUCHAR)&rod, 0, sizeof(rod));
    }
    if (r != NO_ERROR) return false;
    in = rod.DataBytesIn;
    out = rod.DataBytesOut;
    return true;
}

static void SampleRed() {
    g_tcpNow.clear();
    QueryTcp(g_tcpNow);
    ULONGLONG now = GetTickCount64();
    double secs = g_lastRedTick ? std::max(0.05, (now - g_lastRedTick) / 1000.0) : 1.0;
    g_lastRedTick = now;

    for (auto& kv : g_netApps) { kv.second.rIn = kv.second.rOut = 0; kv.second.conns = 0; }
    if (g_elevated) {
        std::unordered_map<std::string, std::pair<ULONG64, ULONG64>> next;
        for (const auto& c : g_tcpNow) {
            if (c.state != 5 || IsLoopbackIp(c.rip)) continue;
            std::wstring name = NameOfPid(c.pid);
            NetApp& a = g_netApps[Lower(name)];
            if (a.name.empty()) a.name = name;
            if (a.path.empty()) a.path = PathOfPid(c.pid);
            a.conns++;
            std::string k = ConnKey(c);
            auto prev = g_connBytes.find(k);
            bool known = prev != g_connBytes.end();
            ULONG64 in = 0, out = 0;
            if (!ReadConnBytes(c, in, out, !known)) continue;
            next[k] = std::make_pair(in, out);
            if (known) {
                double di = in >= prev->second.first ? (double)(in - prev->second.first) : 0;
                double dout = out >= prev->second.second ? (double)(out - prev->second.second) : 0;
                a.rIn += di / secs;
                a.rOut += dout / secs;
                a.tIn += di;
                a.tOut += dout;
                if (di + dout > 0) a.dest[c.rip] += di + dout;
            }
        }
        g_connBytes.swap(next);
    }

    if (now - g_lastUdpProgs > 5000 || g_udpProgs.empty()) {   // quién tiene UDP abierto (tráfico no atribuido)
        g_lastUdpProgs = now;
        std::vector<UdpEp> u;
        QueryUdp(u);
        std::map<std::wstring, int> cnt;
        for (auto& e : u) {
            if (IsLoopbackIp(e.lip) || e.pid <= 4) continue;
            std::wstring n = NameOfPid(e.pid);
            if (EqualsI(n, L"svchost") || EqualsI(n, L"System") || EqualsI(n, L"lsass")) continue;
            cnt[n]++;
        }
        std::vector<std::pair<int, std::wstring>> v;
        for (auto& kv : cnt) v.push_back({ kv.second, kv.first });
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; });
        std::wstring s;
        for (size_t i = 0; i < v.size() && i < 12; ++i) { if (i) s += L", "; s += v[i].second; }
        g_udpProgs = s.empty() ? L"(ninguno)" : s;
    }
}

enum { RD_NAME = 0, RD_DOWN, RD_UP, RD_TDOWN, RD_TUP, RD_PCT, RD_CONNS, RD_DEST, RD_PATH, NRD };

static std::vector<ColDef> RedCols() {
    return {
        { L"Programa", 180 },
        { L"Descarga", 95, LVCFMT_RIGHT, true, K_GREEN },
        { L"Subida", 95, LVCFMT_RIGHT, true, K_ORANGE },
        { L"Total bajado", 95, LVCFMT_RIGHT, true },
        { L"Total subido", 95, LVCFMT_RIGHT, true },
        { L"% del tráfico", 95, LVCFMT_RIGHT, true },
        { L"Conexiones", 80, LVCFMT_RIGHT, true },
        { L"Hacia (IPs con más tráfico)", 360 },
        { L"Ruta", 330 },
    };
}

static double g_tcpTotIn = 0, g_tcpTotOut = 0;

static std::vector<Row> BuildRedRows() {
    std::vector<Row> rows;
    double sumIn = 0, sumOut = 0, sumRIn = 0, sumROut = 0, maxR = 1;
    for (auto& kv : g_netApps) {
        sumIn += kv.second.tIn; sumOut += kv.second.tOut;
        sumRIn += kv.second.rIn; sumROut += kv.second.rOut;
        maxR = std::max(maxR, std::max(kv.second.rIn, kv.second.rOut));
    }
    g_tcpTotIn = sumIn;
    g_tcpTotOut = sumOut;
    double tot = sumIn + sumOut;
    for (auto& kv : g_netApps) {
        const NetApp& a = kv.second;
        if (a.conns == 0 && a.tIn + a.tOut <= 0) continue;
        std::vector<std::pair<double, std::wstring>> d;
        for (auto& x : a.dest) d.push_back({ x.second, x.first });
        std::sort(d.begin(), d.end(), [](auto& x, auto& y) { return x.first > y.first; });
        std::wstring hacia;
        for (size_t i = 0; i < d.size() && i < 3; ++i) {
            if (i) hacia += L",  ";
            hacia += d[i].second + L" (" + FormatBytes(d[i].first) + L")";
        }
        double pct = tot > 0 ? (a.tIn + a.tOut) * 100.0 / tot : 0;
        bool act = a.rIn + a.rOut >= 1;
        RowB b(NRD);
        b.s(RD_NAME, a.name, act ? K_TEXT : K_TEXT2)
         .v(RD_DOWN, FormatRate(a.rIn), a.rIn, a.rIn >= 1 ? K_GREEN : K_DIM).b(RD_DOWN, a.rIn / maxR)
         .v(RD_UP, FormatRate(a.rOut), a.rOut, a.rOut >= 1 ? K_ORANGE : K_DIM).b(RD_UP, a.rOut / maxR)
         .v(RD_TDOWN, FormatBytes(a.tIn), a.tIn, K_TEXT2)
         .v(RD_TUP, FormatBytes(a.tOut), a.tOut, K_TEXT2)
         .v(RD_PCT, Fmt(L"%.1f %%", pct), pct, pct >= 30 ? K_YELLOW : K_TEXT2)
         .v(RD_CONNS, Fmt(L"%d", a.conns), a.conns, K_CYAN)
         .s(RD_DEST, hacia, K_AQUA)
         .s(RD_PATH, a.path, K_DIM);
        b.r.key = kv.first;
        b.r.path = a.path;
        rows.push_back(std::move(b.r));
    }
    // Tráfico que Windows no reporta por programa (UDP: streaming, llamadas, juegos, QUIC)
    double noIn = std::max(0.0, g_down.back() - sumRIn), noOut = std::max(0.0, g_up.back() - sumROut);
    double noTIn = std::max(0.0, g_totDown - sumIn), noTOut = std::max(0.0, g_totUp - sumOut);
    if (g_elevated && noTIn + noTOut > 0) {
        RowB b(NRD);
        b.s(RD_NAME, L"(no atribuido: UDP / QUIC)", K_ORANGE)
         .v(RD_DOWN, FormatRate(noIn), noIn, K_DIM)
         .v(RD_UP, FormatRate(noOut), noOut, K_DIM)
         .v(RD_TDOWN, FormatBytes(noTIn), noTIn, K_DIM)
         .v(RD_TUP, FormatBytes(noTOut), noTOut, K_DIM)
         .s(RD_DEST, L"Programas con puertos UDP abiertos: " + g_udpProgs, K_DIM);
        b.r.key = L"~noatribuido";
        b.r.n[RD_DOWN] = -1;   // siempre al final al ordenar por velocidad
        b.r.n[RD_UP] = -1;
        rows.push_back(std::move(b.r));
    }
    return rows;
}

// ---------------------------------------------------------------------
//  Nombres DNS inversos (opción "Resolver nombres"), en un hilo aparte
// ---------------------------------------------------------------------
static CRITICAL_SECTION g_dnsLock;
static std::unordered_map<std::wstring, std::wstring> g_dnsCache;   // "" = sin nombre, L"…" = pendiente
static std::deque<std::wstring> g_dnsQueue;
static HANDLE g_dnsEvent = nullptr;   // evento manual: despierta a todos los hilos
static bool g_dnsStarted = false;

static DWORD WINAPI DnsThread(LPVOID) {
    for (;;) {
        WaitForSingleObject(g_dnsEvent, INFINITE);
        EnterCriticalSection(&g_dnsLock);
        if (g_dnsQueue.empty()) ResetEvent(g_dnsEvent);
        LeaveCriticalSection(&g_dnsLock);
        for (;;) {
            std::wstring ip;
            EnterCriticalSection(&g_dnsLock);
            if (!g_dnsQueue.empty()) { ip = g_dnsQueue.front(); g_dnsQueue.pop_front(); }
            size_t left = g_dnsQueue.size();
            LeaveCriticalSection(&g_dnsLock);
            if (ip.empty()) break;
            std::wstring name;
            ADDRINFOW hints = {}, *res = nullptr;
            hints.ai_flags = AI_NUMERICHOST;
            if (GetAddrInfoW(ip.c_str(), nullptr, &hints, &res) == 0 && res) {
                wchar_t host[NI_MAXHOST] = {};
                if (GetNameInfoW(res->ai_addr, (socklen_t)res->ai_addrlen, host, NI_MAXHOST, nullptr, 0, NI_NAMEREQD) == 0) name = host;
                FreeAddrInfoW(res);
            }
            EnterCriticalSection(&g_dnsLock);
            g_dnsCache[ip] = name;
            LeaveCriticalSection(&g_dnsLock);
            if (left == 0 || left % 8 == 0) PostMessageW(g_hWnd, WM_APP_DNS, 0, 0);
        }
    }
    return 0;
}

static std::wstring DnsName(const std::wstring& ip) {
    EnterCriticalSection(&g_dnsLock);
    auto it = g_dnsCache.find(ip);
    std::wstring r;
    bool queue = false;
    if (it != g_dnsCache.end()) r = it->second;
    else {
        g_dnsCache[ip] = L"\u2026";
        g_dnsQueue.push_back(ip);
        r = L"\u2026";
        queue = true;
    }
    LeaveCriticalSection(&g_dnsLock);
    if (queue) {
        if (!g_dnsStarted) {
            g_dnsStarted = true;
            for (int i = 0; i < 6; ++i) {   // varias a la vez: una IP sin nombre tarda ~10 s en fallar
                HANDLE h = CreateThread(nullptr, 0, DnsThread, nullptr, 0, nullptr);
                if (h) CloseHandle(h);
            }
        }
        SetEvent(g_dnsEvent);
    }
    return r;
}

// ---------------------------------------------------------------------
//  Pestaña Conexiones: 4 vistas
// ---------------------------------------------------------------------
enum { CV_INTERNET = 0, CV_RESUMEN, CV_TCP, CV_UDP, NCV };
static int g_conView = CV_INTERNET;
static bool g_resolveDns = false;
static std::wstring g_conInfo;

static std::vector<ColDef> ConCols(int view) {
    switch (view) {
    case CV_INTERNET:
        return { { L"Programa", 170 }, { L"PID", 60, LVCFMT_RIGHT }, { L"IP remota", 230 }, { L"Puerto", 65, LVCFMT_RIGHT },
                 { L"Servicio", 130 }, { L"Servidor (DNS)", 260 }, { L"Puerto local", 85, LVCFMT_RIGHT }, { L"Ruta", 330 } };
    case CV_RESUMEN:
        return { { L"Programa", 180 }, { L"Conexiones", 85, LVCFMT_RIGHT, true }, { L"IPs remotas", 470 },
                 { L"Puertos remotos", 160 }, { L"Ruta", 330 } };
    default:
        return { { L"Puerto", 70 }, { L"Programa", 170 }, { L"PID", 60, LVCFMT_RIGHT }, { L"Dirección", 200 },
                 { L"Alcance", 170 }, { L"Servicio", 170 }, { L"Nota", 190 }, { L"Ruta", 320 } };
    }
}

static std::vector<Row> BuildConRows() {
    std::vector<Row> rows;
    if (g_conView == CV_INTERNET || g_conView == CV_RESUMEN) {
        struct Agg { std::wstring name, path; int n = 0; std::vector<std::wstring> ips; std::set<DWORD> ports; std::vector<DWORD> pids; };
        std::map<std::wstring, Agg> agg;
        int total = 0;
        for (const auto& c : g_tcpNow) {
            if (c.state != 5 || IsLocalOrAny(c.rip)) continue;
            total++;
            std::wstring name = NameOfPid(c.pid), path = PathOfPid(c.pid);
            if (g_conView == CV_INTERNET) {
                const wchar_t* svc = ServiceName(c.rport);
                RowB b(8);
                b.s(0, name, K_TEXT).v(1, Fmt(L"%u", c.pid), c.pid, K_DIM).s(2, c.rip, K_AQUA)
                 .v(3, Fmt(L"%u", c.rport), c.rport, K_YELLOW).s(4, svc ? svc : L"", K_MAGENTA)
                 .v(6, Fmt(L"%u", c.lport), c.lport, K_DIM).s(7, path, K_DIM);
                if (g_resolveDns) b.s(5, DnsName(c.rip), K_CYAN);
                b.r.key = c.rip + Fmt(L"|%u|%u|%u", c.rport, c.lport, c.pid);
                b.r.pid = c.pid;
                b.r.pids = { c.pid };
                b.r.path = path;
                b.r.extra = c.rip;
                rows.push_back(std::move(b.r));
            } else {
                Agg& a = agg[Lower(name)];
                a.name = name;
                if (a.path.empty()) a.path = path;
                a.n++;
                if (std::find(a.ips.begin(), a.ips.end(), c.rip) == a.ips.end()) a.ips.push_back(c.rip);
                a.ports.insert(c.rport);
                if (std::find(a.pids.begin(), a.pids.end(), c.pid) == a.pids.end()) a.pids.push_back(c.pid);
            }
        }
        if (g_conView == CV_RESUMEN) {
            for (auto& kv : agg) {
                Agg& a = kv.second;
                std::wstring ips, ports;
                for (size_t i = 0; i < a.ips.size() && i < 8; ++i) { if (i) ips += L", "; ips += a.ips[i]; }
                if (a.ips.size() > 8) ips += Fmt(L"  (+%d)", (int)a.ips.size() - 8);
                int k = 0;
                for (DWORD p : a.ports) { if (k++) ports += L", "; ports += Fmt(L"%u", p); if (k >= 8) break; }
                RowB b(5);
                b.s(0, a.name, K_TEXT).v(1, Fmt(L"%d", a.n), a.n, K_CYAN).s(2, ips, K_AQUA).s(3, ports, K_YELLOW).s(4, a.path, K_DIM);
                b.r.key = kv.first;
                b.r.pids = a.pids;
                b.r.pid = a.pids.empty() ? 0 : a.pids[0];
                b.r.path = a.path;
                rows.push_back(std::move(b.r));
            }
            g_conInfo = Fmt(L"Programas conectados a internet / red: %d   ·   %d conexiones activas", (int)agg.size(), total);
        } else {
            g_conInfo = Fmt(L"Conexiones activas hacia otros equipos: %d   ·   Si ves un programa que no conoces, busca su nombre o revisa su ruta (clic derecho)", total);
        }
        return rows;
    }

    // Puertos abiertos (TCP escuchando o UDP)
    struct PortAgg { DWORD port = 0, pid = 0; std::vector<std::wstring> addrs; bool net = false; };
    std::map<std::pair<DWORD, DWORD>, PortAgg> ports;
    if (g_conView == CV_TCP) {
        for (const auto& c : g_tcpNow) {
            if (c.state != 2) continue;
            PortAgg& p = ports[{ c.lport, c.pid }];
            p.port = c.lport; p.pid = c.pid;
            if (std::find(p.addrs.begin(), p.addrs.end(), c.lip) == p.addrs.end()) p.addrs.push_back(c.lip);
            if (!IsLoopbackIp(c.lip)) p.net = true;
        }
    } else {
        std::vector<UdpEp> u;
        QueryUdp(u);
        for (const auto& e : u) {
            if (IsLoopbackIp(e.lip)) continue;   // como el script: sin las de solo este equipo
            PortAgg& p = ports[{ e.lport, e.pid }];
            p.port = e.lport; p.pid = e.pid;
            if (std::find(p.addrs.begin(), p.addrs.end(), e.lip) == p.addrs.end()) p.addrs.push_back(e.lip);
            p.net = true;
        }
    }
    int net = 0;
    for (auto& kv : ports) {
        PortAgg& p = kv.second;
        std::wstring addrs;
        for (size_t i = 0; i < p.addrs.size(); ++i) { if (i) addrs += L", "; addrs += p.addrs[i]; }
        std::wstring name = NameOfPid(p.pid), path = PathOfPid(p.pid);
        const wchar_t* svc = ServiceName(p.port);
        if (p.net) net++;
        RowB b(8);
        b.v(0, Fmt(L"%u", p.port), p.port, K_YELLOW).s(1, name, K_TEXT).v(2, Fmt(L"%u", p.pid), p.pid, K_DIM)
         .s(3, addrs, K_CYAN)
         .s(4, p.net ? L"Accesible desde la red" : L"Solo este equipo", p.net ? K_ORANGE : K_GREEN)
         .s(5, svc ? svc : L"", K_MAGENTA)
         .s(6, IsWindowsPort(p.port) ? L"normal de Windows" : L"", K_DIM)
         .s(7, path, K_DIM);
        b.r.key = Fmt(L"%u|%u", p.port, p.pid);
        b.r.pid = p.pid;
        b.r.pids = { p.pid };
        b.r.path = path;
        rows.push_back(std::move(b.r));
    }
    g_conInfo = Fmt(L"Puertos %s abiertos: %d   ·   accesibles desde la red: %d   ·   135, 139, 445, 5040 y 49664-49670 suelen ser normales de Windows",
                    g_conView == CV_TCP ? L"TCP" : L"UDP", (int)ports.size(), net);
    return rows;
}
