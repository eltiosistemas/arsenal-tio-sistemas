// =====================================================================
//  captura.h - Captura de paquetes sin drivers y decodificación
//
//  Cómo captura: un socket "raw" por interfaz con SIO_RCVALL (modo
//  promiscuo de Windows a nivel IP). No hace falta instalar Npcap; sí
//  hace falta administrador. Se ven los paquetes IP (IPv4 e IPv6) que
//  entran y salen de esta PC, sin la cabecera Ethernet.
//
//  Además de lo que hace Wireshark, dice QUÉ PROGRAMA mandó o recibió
//  cada paquete (por el puerto local, con la tabla TCP/UDP de Windows).
// =====================================================================
#pragma once
#include "comun.h"
#include <mswsock.h>

enum AppProto { AP_OTHER, AP_TCP, AP_UDP, AP_ICMP, AP_DNS, AP_TLS, AP_HTTP, AP_QUIC, AP_DHCP, AP_MDNS, AP_LLMNR, AP_NBNS, AP_SSDP, AP_NTP, AP_IGMP, AP_COUNT };
static const wchar_t* kApName[AP_COUNT] = { L"Otro", L"TCP", L"UDP", L"ICMP", L"DNS", L"TLS", L"HTTP", L"QUIC", L"DHCP", L"mDNS", L"LLMNR", L"NBNS", L"SSDP", L"NTP", L"IGMP" };

enum { DIR_IN = 0, DIR_OUT = 1 };
enum { TF_FIN = 1, TF_SYN = 2, TF_RST = 4, TF_PSH = 8, TF_ACK = 16, TF_URG = 32 };

struct Packet {
    uint64_t no = 0;
    uint64_t ft = 0;          // FILETIME (UTC) de llegada
    std::vector<uint8_t> data;   // paquete IP completo
    uint8_t ipver = 0, proto = 0, dir = DIR_IN, tcpFlags = 0;
    bool frag = false;
    bool rebuilt = false;     // IPv6: Windows no da la cabecera, se reconstruye
    uint8_t src[16] = {}, dst[16] = {};
    uint16_t sport = 0, dport = 0;
    int ap = AP_OTHER;
    uint32_t pid = 0;
    uint32_t l4Off = 0, payOff = 0, payLen = 0;
    std::wstring proc, srcS, dstS, info, host;
};

// ---------------------------------------------------------------------
//  Lectura de bytes en orden de red
// ---------------------------------------------------------------------
static inline uint16_t BE16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline uint32_t BE32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

static std::wstring IpText(int ver, const uint8_t* a) {
    wchar_t b[64] = {};
    if (ver == 4) swprintf(b, 64, L"%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
    else InetNtopW(AF_INET6, (void*)a, b, 64);
    return b;
}
static std::wstring EndpointText(int ver, const uint8_t* a, uint16_t port, bool hasPort) {
    std::wstring ip = IpText(ver, a);
    if (!hasPort) return ip;
    return ver == 6 ? L"[" + ip + L"]:" + std::to_wstring(port) : ip + L":" + std::to_wstring(port);
}
static std::string AddrKey(int ver, const uint8_t* a) { return std::string((const char*)a, ver == 4 ? 4 : 16); }

// ---------------------------------------------------------------------
//  Direcciones propias e interfaces
// ---------------------------------------------------------------------
struct NetIf {
    std::wstring name;        // "Wi-Fi"
    std::wstring v4, v6;      // dirección elegida para capturar
    sockaddr_in sa4 = {};
    sockaddr_in6 sa6 = {};
    bool has4 = false, has6 = false;
};
static std::vector<NetIf> g_ifs;
static std::unordered_set<std::string> g_localAddrs;

static void LoadInterfaces() {
    g_ifs.clear();
    g_localAddrs.clear();
    ULONG sz = 32 * 1024;
    std::vector<uint8_t> buf;
    ULONG r;
    do {
        buf.resize(sz);
        r = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr,
                                 (IP_ADAPTER_ADDRESSES*)buf.data(), &sz);
    } while (r == ERROR_BUFFER_OVERFLOW);
    if (r != NO_ERROR) return;
    for (auto* a = (IP_ADAPTER_ADDRESSES*)buf.data(); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        NetIf ni;
        ni.name = a->FriendlyName ? a->FriendlyName : L"?";
        bool v6global = false;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            sockaddr* s = u->Address.lpSockaddr;
            if (s->sa_family == AF_INET) {
                auto* s4 = (sockaddr_in*)s;
                g_localAddrs.insert(AddrKey(4, (uint8_t*)&s4->sin_addr));
                if (!ni.has4) { ni.sa4 = *s4; ni.has4 = true; ni.v4 = IpText(4, (uint8_t*)&s4->sin_addr); }
            } else if (s->sa_family == AF_INET6) {
                auto* s6 = (sockaddr_in6*)s;
                g_localAddrs.insert(AddrKey(6, (uint8_t*)&s6->sin6_addr));
                bool ll = s6->sin6_addr.s6_addr[0] == 0xFE && (s6->sin6_addr.s6_addr[1] & 0xC0) == 0x80;
                // Una sola dirección IPv6 por interfaz (si no, cada paquete saldría repetido)
                if (!ni.has6 || (!v6global && !ll)) {
                    ni.sa6 = *s6;
                    ni.has6 = true;
                    v6global = !ll;
                    ni.v6 = IpText(6, (uint8_t*)&s6->sin6_addr);
                }
            }
        }
        if (ni.has4 || ni.has6) g_ifs.push_back(ni);
    }
}

// ---------------------------------------------------------------------
//  Puerto local -> programa
// ---------------------------------------------------------------------
static std::mutex g_portMx;
static std::unordered_map<uint32_t, uint32_t> g_portPid;   // (proto << 16 | puerto) -> PID
static ULONGLONG g_portTick = 0;
static std::unordered_map<uint32_t, std::pair<std::wstring, ULONGLONG>> g_pidName;

static void RefreshPorts() {
    g_portPid.clear();
    for (int fam : { AF_INET, AF_INET6 }) {
        DWORD sz = 0;
        GetExtendedTcpTable(nullptr, &sz, FALSE, fam, TCP_TABLE_OWNER_PID_ALL, 0);
        std::vector<uint8_t> b(sz + 4096);
        sz = (DWORD)b.size();
        if (GetExtendedTcpTable(b.data(), &sz, FALSE, fam, TCP_TABLE_OWNER_PID_ALL, 0) == NO_ERROR) {
            if (fam == AF_INET) {
                auto* t = (MIB_TCPTABLE_OWNER_PID*)b.data();
                for (DWORD i = 0; i < t->dwNumEntries; ++i) g_portPid[(6u << 16) | ntohs((u_short)t->table[i].dwLocalPort)] = t->table[i].dwOwningPid;
            } else {
                auto* t = (MIB_TCP6TABLE_OWNER_PID*)b.data();
                for (DWORD i = 0; i < t->dwNumEntries; ++i) g_portPid[(6u << 16) | ntohs((u_short)t->table[i].dwLocalPort)] = t->table[i].dwOwningPid;
            }
        }
        sz = 0;
        GetExtendedUdpTable(nullptr, &sz, FALSE, fam, UDP_TABLE_OWNER_PID, 0);
        std::vector<uint8_t> u(sz + 4096);
        sz = (DWORD)u.size();
        if (GetExtendedUdpTable(u.data(), &sz, FALSE, fam, UDP_TABLE_OWNER_PID, 0) == NO_ERROR) {
            if (fam == AF_INET) {
                auto* t = (MIB_UDPTABLE_OWNER_PID*)u.data();
                for (DWORD i = 0; i < t->dwNumEntries; ++i) g_portPid[(17u << 16) | ntohs((u_short)t->table[i].dwLocalPort)] = t->table[i].dwOwningPid;
            } else {
                auto* t = (MIB_UDP6TABLE_OWNER_PID*)u.data();
                for (DWORD i = 0; i < t->dwNumEntries; ++i) g_portPid[(17u << 16) | ntohs((u_short)t->table[i].dwLocalPort)] = t->table[i].dwOwningPid;
            }
        }
    }
    g_portTick = GetTickCount64();
}

static uint32_t PidForPort(uint8_t proto, uint16_t port, std::wstring& name) {
    if (proto != 6 && proto != 17) return 0;
    std::lock_guard<std::mutex> g(g_portMx);
    uint32_t key = ((uint32_t)proto << 16) | port;
    auto it = g_portPid.find(key);
    if (it == g_portPid.end() && GetTickCount64() - g_portTick > 250) {
        RefreshPorts();
        it = g_portPid.find(key);
    }
    if (it == g_portPid.end()) return 0;
    uint32_t pid = it->second;
    if (pid == 0) { name = L"Inactivo"; return 0; }
    if (pid == 4) { name = L"System"; return 4; }
    auto pn = g_pidName.find(pid);
    if (pn != g_pidName.end() && GetTickCount64() - pn->second.second < 30000) { name = pn->second.first; return pid; }
    std::wstring path = ProcessPathOf(pid);
    name = path.empty() ? Fmt(L"PID %u", pid) : FileNameOf(path);
    g_pidName[pid] = { name, GetTickCount64() };
    return pid;
}

// ---------------------------------------------------------------------
//  DNS (también mDNS, LLMNR y NetBIOS, que usan el mismo formato)
// ---------------------------------------------------------------------
struct DnsRec { std::wstring name, type, value; };
struct DnsMsg {
    bool ok = false, resp = false;
    uint16_t id = 0, flags = 0;
    int rcode = 0;
    std::wstring qname, qtype;
    std::vector<DnsRec> ans;
};

static bool DnsName(const uint8_t* m, size_t n, size_t& off, std::string& out, int depth = 0) {
    if (depth > 8) return false;
    size_t p = off;
    bool jumped = false;
    int guard = 0;
    while (p < n && guard++ < 128) {
        uint8_t l = m[p];
        if (l == 0) { if (!jumped) off = p + 1; return true; }
        if ((l & 0xC0) == 0xC0) {
            if (p + 1 >= n) return false;
            size_t ptr = ((l & 0x3F) << 8) | m[p + 1];
            if (!jumped) off = p + 2;
            if (ptr >= n) return false;
            size_t q = ptr;
            std::string rest;
            if (!DnsName(m, n, q, rest, depth + 1)) return false;
            if (!out.empty() && !rest.empty()) out += '.';
            out += rest;
            return true;
        }
        if (p + 1 + l > n) return false;
        if (!out.empty()) out += '.';
        out.append((const char*)m + p + 1, l);
        p += 1 + l;
    }
    return false;
}

static const wchar_t* DnsTypeName(uint16_t t) {
    switch (t) {
    case 1: return L"A"; case 2: return L"NS"; case 5: return L"CNAME"; case 6: return L"SOA"; case 12: return L"PTR";
    case 15: return L"MX"; case 16: return L"TXT"; case 28: return L"AAAA"; case 32: return L"NB"; case 33: return L"SRV";
    case 47: return L"NSEC"; case 64: return L"SVCB"; case 65: return L"HTTPS"; case 255: return L"ANY";
    }
    return nullptr;
}
static std::wstring DnsType(uint16_t t) { const wchar_t* s = DnsTypeName(t); return s ? s : Fmt(L"TYPE%u", t); }

// Nombre NetBIOS codificado ("FEEFFDFE..." -> "EQUIPO")
static std::wstring NbDecode(const std::string& s) {
    std::string first = s.substr(0, s.find('.'));
    if (first.size() != 32) return Utf8ToW(s);
    std::string r;
    for (size_t i = 0; i < 32; i += 2) {
        char a = first[i], b = first[i + 1];
        if (a < 'A' || a > 'P' || b < 'A' || b > 'P') return Utf8ToW(s);
        r += (char)(((a - 'A') << 4) | (b - 'A'));
    }
    unsigned char suffix = (unsigned char)r[15];
    r.resize(15);
    while (!r.empty() && r.back() == ' ') r.pop_back();
    return Utf8ToW(r) + Fmt(L"<%02X>", suffix);
}

static DnsMsg ParseDns(const uint8_t* m, size_t n, bool netbios) {
    DnsMsg d;
    if (n < 12) return d;
    d.id = BE16(m);
    d.flags = BE16(m + 2);
    d.resp = (d.flags & 0x8000) != 0;
    d.rcode = d.flags & 15;
    uint16_t qd = BE16(m + 4), an = BE16(m + 6), ns = BE16(m + 8), ar = BE16(m + 10);
    size_t off = 12;
    for (int i = 0; i < qd && i < 8; ++i) {
        std::string nm;
        if (!DnsName(m, n, off, nm) || off + 4 > n) return d;
        uint16_t t = BE16(m + off);
        off += 4;
        if (i == 0) { d.qname = netbios ? NbDecode(nm) : Utf8ToW(nm); d.qtype = DnsType(t); }
    }
    int total = an + ns + ar;
    for (int i = 0; i < total && i < 64; ++i) {
        std::string nm;
        if (!DnsName(m, n, off, nm) || off + 10 > n) break;
        uint16_t t = BE16(m + off), rdlen = BE16(m + off + 8);
        off += 10;
        if (off + rdlen > n) break;
        const uint8_t* rd = m + off;
        DnsRec r;
        r.name = netbios ? NbDecode(nm) : Utf8ToW(nm);
        r.type = DnsType(t);
        if (t == 1 && rdlen == 4) r.value = IpText(4, rd);
        else if (t == 28 && rdlen == 16) r.value = IpText(6, rd);
        else if (t == 32 && rdlen >= 6) r.value = IpText(4, rd + 2);   // NetBIOS: flags + IPv4
        else if (t == 5 || t == 12 || t == 2) {
            size_t o2 = off;
            std::string v;
            if (DnsName(m, n, o2, v)) r.value = Utf8ToW(v);
        }
        if (i < an && !r.value.empty()) d.ans.push_back(r);
        off += rdlen;
    }
    d.ok = true;
    return d;
}

// ---------------------------------------------------------------------
//  TLS: nombre del sitio (SNI) en el Client Hello
// ---------------------------------------------------------------------
static std::wstring TlsSni(const uint8_t* p, size_t n) {
    if (n < 43 || p[0] != 0x16 || p[5] != 1) return L"";
    size_t off = 43;
    if (off >= n) return L"";
    off += 1 + p[off];                      // id de sesión
    if (off + 2 > n) return L"";
    off += 2 + BE16(p + off);               // cifrados
    if (off + 1 > n) return L"";
    off += 1 + p[off];                      // compresión
    if (off + 2 > n) return L"";
    size_t extEnd = std::min(n, off + 2 + BE16(p + off));
    off += 2;
    while (off + 4 <= extEnd) {
        uint16_t type = BE16(p + off), len = BE16(p + off + 2);
        off += 4;
        if (off + len > extEnd) break;
        if (type == 0 && len >= 5 && p[off + 2] == 0) {
            uint16_t nl = BE16(p + off + 3);
            if (5u + nl <= len) return Utf8ToW(std::string((const char*)p + off + 5, nl));
        }
        off += len;
    }
    return L"";
}

static const wchar_t* TlsVersion(uint16_t v) {
    switch (v) { case 0x0301: return L"TLS 1.0"; case 0x0302: return L"TLS 1.1"; case 0x0303: return L"TLS 1.2"; case 0x0304: return L"TLS 1.3"; }
    return L"TLS";
}

static bool IsHttpStart(const uint8_t* p, size_t n) {
    static const char* m[] = { "GET ", "POST ", "PUT ", "HEAD ", "DELETE ", "OPTIONS ", "PATCH ", "CONNECT ", "HTTP/1.", nullptr };
    for (int i = 0; m[i]; ++i) {
        size_t l = strlen(m[i]);
        if (n >= l && !memcmp(p, m[i], l)) return true;
    }
    return false;
}

static std::wstring FirstLine(const uint8_t* p, size_t n, size_t max = 160) {
    size_t e = 0;
    while (e < n && e < max && p[e] != '\r' && p[e] != '\n') e++;
    std::string s((const char*)p, e);
    for (auto& c : s) if ((unsigned char)c < 32) c = ' ';
    return Utf8ToW(s);
}

static std::wstring HttpHeader(const uint8_t* p, size_t n, const char* name) {
    size_t nl = strlen(name);
    for (size_t i = 0; i + nl + 2 < n && i < 8192; ++i) {
        if ((i == 0 || p[i - 1] == '\n') && _strnicmp((const char*)p + i, name, nl) == 0 && p[i + nl] == ':') {
            size_t s = i + nl + 1;
            while (s < n && p[s] == ' ') s++;
            return FirstLine(p + s, n - s, 200);
        }
        if (p[i] == '\r' && i + 3 < n && p[i + 1] == '\n' && p[i + 2] == '\r') break;   // fin de cabeceras
    }
    return L"";
}

static const wchar_t* IcmpName(uint8_t t, uint8_t c, bool v6) {
    if (!v6) {
        switch (t) {
        case 0: return L"Respuesta de eco (ping)";
        case 3:
            switch (c) { case 0: return L"Red inalcanzable"; case 1: return L"Host inalcanzable"; case 3: return L"Puerto inalcanzable"; case 4: return L"Se necesita fragmentar"; }
            return L"Destino inalcanzable";
        case 5: return L"Redirecci\u00f3n";
        case 8: return L"Solicitud de eco (ping)";
        case 11: return L"TTL agotado (traceroute)";
        }
        return L"ICMP";
    }
    switch (t) {
    case 1: return L"Destino inalcanzable";
    case 2: return L"Paquete demasiado grande";
    case 3: return L"Tiempo agotado";
    case 128: return L"Solicitud de eco (ping)";
    case 129: return L"Respuesta de eco (ping)";
    case 133: return L"Solicitud de router";
    case 134: return L"Anuncio de router";
    case 135: return L"Solicitud de vecino (\u00bfqui\u00e9n tiene?)";
    case 136: return L"Anuncio de vecino";
    case 143: return L"Informe de multicast (MLDv2)";
    }
    return L"ICMPv6";
}

static std::wstring TcpFlagsText(uint8_t f) {
    std::wstring s;
    auto add = [&](const wchar_t* t) { if (!s.empty()) s += L", "; s += t; };
    if (f & TF_SYN) add(L"SYN");
    if (f & TF_FIN) add(L"FIN");
    if (f & TF_RST) add(L"RST");
    if (f & TF_PSH) add(L"PSH");
    if (f & TF_ACK) add(L"ACK");
    if (f & TF_URG) add(L"URG");
    return s;
}

static const wchar_t* DhcpType(uint8_t t) {
    static const wchar_t* n[] = { L"?", L"Discover", L"Offer", L"Request", L"Decline", L"ACK", L"NAK", L"Release", L"Inform" };
    return t <= 8 ? n[t] : L"?";
}

static std::wstring ProtoName(uint8_t p) {
    switch (p) {
    case 1: return L"ICMP"; case 2: return L"IGMP"; case 6: return L"TCP"; case 17: return L"UDP"; case 41: return L"IPv6-en-IPv4";
    case 47: return L"GRE"; case 50: return L"ESP (IPsec)"; case 51: return L"AH (IPsec)"; case 58: return L"ICMPv6"; case 89: return L"OSPF"; case 132: return L"SCTP";
    }
    return Fmt(L"protocolo %u", p);
}

// ---------------------------------------------------------------------
//  Estado compartido (protegido por g_dataMx)
// ---------------------------------------------------------------------
struct Flow {
    uint8_t proto = 0, ipver = 0;
    uint8_t laddr[16] = {}, raddr[16] = {};
    uint16_t lport = 0, rport = 0;
    uint32_t pid = 0;
    std::wstring proc, host;
    int ap = AP_OTHER;
    uint64_t pkts = 0, bOut = 0, bIn = 0, first = 0, last = 0;
};
struct DomainInfo {
    std::wstring name, source, proc, qtypes;
    std::set<std::wstring> ips;
    uint64_t count = 0, last = 0;
};

static std::mutex g_dataMx;
static std::vector<Packet*> g_pending;
static std::unordered_map<std::string, Flow> g_flows;
static std::unordered_map<std::wstring, DomainInfo> g_domains;
static std::unordered_map<std::string, std::wstring> g_ipName;     // IP -> dominio
static std::unordered_map<std::wstring, uint64_t> g_procBytes;
static uint64_t g_apCount[AP_COUNT] = {};
static std::atomic<uint64_t> g_pktTotal{ 0 }, g_bytesIn{ 0 }, g_bytesOut{ 0 }, g_pktNo{ 0 };
static std::atomic<bool> g_capturing{ false };

static void NoteDomain(const std::wstring& name, const std::wstring& ip, const wchar_t* source, const std::wstring& proc, const std::wstring& qtype,
                       uint64_t ft) {
    if (name.empty()) return;
    std::wstring key = Lower(name);
    DomainInfo& d = g_domains[key];
    if (d.name.empty()) d.name = name;
    if (d.source.find(source) == std::wstring::npos) d.source += (d.source.empty() ? L"" : L", ") + std::wstring(source);
    if (!proc.empty() && proc != L"svchost.exe") d.proc = proc;
    else if (d.proc.empty()) d.proc = proc;
    if (!qtype.empty() && d.qtypes.find(qtype) == std::wstring::npos) d.qtypes += (d.qtypes.empty() ? L"" : L" ") + qtype;
    if (!ip.empty() && d.ips.size() < 16) d.ips.insert(ip);
    d.count++;
    d.last = ft;
}

// ---------------------------------------------------------------------
//  Decodificar un paquete (resumen para la lista)
// ---------------------------------------------------------------------
static void Dissect(Packet& pk, bool live = true) {
    const uint8_t* d = pk.data.data();
    size_t n = pk.data.size();
    if (n < 1) { pk.info = L"vac\u00edo"; return; }
    pk.ipver = d[0] >> 4;
    size_t l4 = 0, l4len = 0;
    if (pk.ipver == 4 && n >= 20) {
        size_t ihl = (d[0] & 15) * 4u;
        size_t tot = BE16(d + 2);
        if (tot == 0 || tot > n) tot = n;   // con "large send offload" puede venir en 0
        if (ihl < 20 || ihl > tot) { pk.info = L"IPv4 mal formado"; return; }
        pk.proto = d[9];
        memcpy(pk.src, d + 12, 4);
        memcpy(pk.dst, d + 16, 4);
        uint16_t fr = BE16(d + 6);
        pk.frag = (fr & 0x1FFF) != 0;
        l4 = ihl;
        l4len = tot - ihl;
    } else if (pk.ipver == 6 && n >= 40) {
        uint8_t nh = d[6];
        memcpy(pk.src, d + 8, 16);
        memcpy(pk.dst, d + 24, 16);
        size_t off = 40, end = std::min(n, 40u + (size_t)BE16(d + 4));
        if (BE16(d + 4) == 0) end = n;
        for (int k = 0; k < 8 && off + 8 <= end; ++k) {
            if (nh == 0 || nh == 43 || nh == 60) { uint8_t nx = d[off]; off += (d[off + 1] + 1) * 8u; nh = nx; }
            else if (nh == 44) { uint8_t nx = d[off]; if (BE16(d + off + 2) & 0xFFF8) pk.frag = true; off += 8; nh = nx; }
            else if (nh == 51) { uint8_t nx = d[off]; off += (d[off + 1] + 2) * 4u; nh = nx; }
            else break;
        }
        pk.proto = nh;
        l4 = off;
        l4len = off < end ? end - off : 0;
    } else {
        pk.info = Fmt(L"Paquete desconocido (versi\u00f3n %u)", pk.ipver);
        return;
    }
    pk.dir = g_localAddrs.count(AddrKey(pk.ipver, pk.src)) ? DIR_OUT : DIR_IN;
    pk.l4Off = (uint32_t)l4;
    const uint8_t* p = d + l4;
    bool ports = false;
    if (pk.frag) {
        pk.info = L"Fragmento IP (" + ProtoName(pk.proto) + L")";
        pk.ap = AP_OTHER;
    } else if (pk.proto == 6 && l4len >= 20) {
        ports = true;
        pk.sport = BE16(p);
        pk.dport = BE16(p + 2);
        size_t hl = (p[12] >> 4) * 4u;
        pk.tcpFlags = p[13] & 0x3F;
        if (hl < 20 || hl > l4len) hl = std::min<size_t>(20, l4len);
        pk.payOff = (uint32_t)(l4 + hl);
        pk.payLen = (uint32_t)(l4len - hl);
        const uint8_t* pl = d + pk.payOff;
        size_t pn = pk.payLen;
        pk.ap = AP_TCP;
        std::wstring base = Fmt(L"%u \u2192 %u [%s]", pk.sport, pk.dport, TcpFlagsText(pk.tcpFlags).c_str());
        if (pn >= 6 && pl[0] >= 0x14 && pl[0] <= 0x17 && pl[1] == 3 && pl[2] <= 4) {
            pk.ap = AP_TLS;
            if (pl[0] == 0x16 && pl[5] == 1) {
                pk.host = TlsSni(pl, pn);
                pk.info = L"Client Hello" + (pk.host.empty() ? L"" : L"   \U0001F310 " + pk.host);
            } else if (pl[0] == 0x16 && pl[5] == 2) pk.info = L"Server Hello";
            else if (pl[0] == 0x16) pk.info = L"Handshake";
            else if (pl[0] == 0x17) pk.info = Fmt(L"Datos cifrados  (%u bytes)", (unsigned)pn);
            else if (pl[0] == 0x15) pk.info = L"Alerta TLS";
            else pk.info = L"Change Cipher Spec";
        } else if (pn > 0 && IsHttpStart(pl, pn)) {
            pk.ap = AP_HTTP;
            pk.info = FirstLine(pl, pn);
            std::wstring h = HttpHeader(pl, pn, "Host");
            if (!h.empty()) { pk.host = h; pk.info += L"   \U0001F310 " + h; }
        } else if ((pk.sport == 53 || pk.dport == 53) && pn > 14) {
            pk.ap = AP_DNS;
            DnsMsg m = ParseDns(pl + 2, pn - 2, false);
            pk.info = m.ok ? (m.resp ? L"Respuesta " : L"Consulta ") + m.qtype + L" " + m.qname : L"DNS por TCP";
        } else {
            pk.info = base + (pn ? Fmt(L"  Len=%u", (unsigned)pn) : L"");
        }
        if (pk.ap != AP_TCP && (pk.tcpFlags & (TF_SYN | TF_FIN | TF_RST))) pk.info = L"[" + TcpFlagsText(pk.tcpFlags) + L"] " + pk.info;
    } else if (pk.proto == 17 && l4len >= 8) {
        ports = true;
        pk.sport = BE16(p);
        pk.dport = BE16(p + 2);
        pk.payOff = (uint32_t)(l4 + 8);
        pk.payLen = (uint32_t)(l4len - 8);
        const uint8_t* pl = d + pk.payOff;
        size_t pn = pk.payLen;
        auto either = [&](uint16_t x) { return pk.sport == x || pk.dport == x; };
        pk.ap = AP_UDP;
        if (either(53) || either(5353) || either(5355) || either(137)) {
            bool nb = either(137);
            pk.ap = either(5353) ? AP_MDNS : either(5355) ? AP_LLMNR : nb ? AP_NBNS : AP_DNS;
            DnsMsg m = ParseDns(pl, pn, nb);
            if (!m.ok) pk.info = L"DNS mal formado";
            else if (!m.resp) pk.info = L"Consulta " + m.qtype + L"  " + m.qname;
            else {
                std::wstring list;
                int k = 0;
                for (auto& a : m.ans) {
                    if (a.type == L"CNAME") continue;
                    if (k++ < 3) list += (list.empty() ? L"" : L", ") + a.value;
                }
                if (k > 3) list += Fmt(L" (+%d)", k - 3);
                pk.info = L"Respuesta " + m.qtype + L"  " + m.qname + (m.rcode == 3 ? L"  \u2192 NO EXISTE" : m.rcode ? Fmt(L"  \u2192 error %d", m.rcode) : list.empty() ? L"" : L"  \u2192 " + list);
            }
            pk.host = m.qname;
        } else if (either(67) || either(68)) {
            pk.ap = AP_DHCP;
            std::wstring s = L"DHCP";
            if (pn >= 240 && BE32(pl + 236) == 0x63825363) {
                std::wstring type, hostn;
                for (size_t o = 240; o + 2 <= pn;) {
                    uint8_t opt = pl[o];
                    if (opt == 255) break;
                    if (opt == 0) { o++; continue; }
                    uint8_t l = pl[o + 1];
                    if (o + 2 + l > pn) break;
                    if (opt == 53 && l >= 1) type = DhcpType(pl[o + 2]);
                    if (opt == 12) hostn = Utf8ToW(std::string((const char*)pl + o + 2, l));
                    o += 2 + l;
                }
                s += L" " + type + Fmt(L"   MAC %02X:%02X:%02X:%02X:%02X:%02X", pl[28], pl[29], pl[30], pl[31], pl[32], pl[33]);
                if (!hostn.empty()) s += L"   equipo \u00ab" + hostn + L"\u00bb";
                if (BE32(pl + 16)) s += L"   IP asignada " + IpText(4, pl + 16);
            }
            pk.info = s;
        } else if (either(1900)) {
            pk.ap = AP_SSDP;
            pk.info = FirstLine(pl, pn);
            std::wstring st = HttpHeader(pl, pn, "ST");
            if (st.empty()) st = HttpHeader(pl, pn, "NT");
            if (!st.empty()) pk.info += L"   " + st;
        } else if (either(123) && pn >= 48) {
            pk.ap = AP_NTP;
            int mode = pl[0] & 7;
            pk.info = mode == 3 ? L"NTP: pide la hora" : mode == 4 ? L"NTP: respuesta con la hora" : L"NTP";
        } else if (either(443) && pn >= 5) {
            pk.ap = AP_QUIC;
            if (pl[0] & 0x80) {
                static const wchar_t* t[] = { L"Initial", L"0-RTT", L"Handshake", L"Retry" };
                uint32_t ver = BE32(pl + 1);
                pk.info = std::wstring(L"QUIC ") + t[(pl[0] >> 4) & 3] + (ver == 1 ? L" v1" : ver == 0x6b3343cf ? L" v2" : Fmt(L" ver 0x%08X", ver));
            } else pk.info = Fmt(L"QUIC datos cifrados  (%u bytes)", (unsigned)pn);
        } else {
            pk.info = Fmt(L"%u \u2192 %u  Len=%u", pk.sport, pk.dport, (unsigned)pn);
        }
    } else if ((pk.proto == 1 || pk.proto == 58) && l4len >= 4) {
        pk.ap = AP_ICMP;
        pk.info = IcmpName(p[0], p[1], pk.proto == 58);
        if ((p[0] == 8 || p[0] == 0 || p[0] == 128 || p[0] == 129) && l4len >= 8) pk.info += Fmt(L"   id=%u seq=%u", BE16(p + 4), BE16(p + 6));
        if (pk.proto == 58 && (p[0] == 135 || p[0] == 136) && l4len >= 24) pk.info += L"   " + IpText(6, p + 8);
    } else if (pk.proto == 2 && l4len >= 8) {
        pk.ap = AP_IGMP;
        uint8_t t = p[0];
        pk.info = t == 0x11 ? L"IGMP: consulta de grupos" : (t == 0x16 || t == 0x22) ? L"IGMP: me uno a un grupo multicast" : t == 0x17 ? L"IGMP: salgo del grupo" : L"IGMP";
    } else {
        pk.info = ProtoName(pk.proto);
    }
    pk.srcS = EndpointText(pk.ipver, pk.src, pk.sport, ports);
    pk.dstS = EndpointText(pk.ipver, pk.dst, pk.dport, ports);
    if (ports && live) pk.pid = PidForPort(pk.proto, pk.dir == DIR_OUT ? pk.sport : pk.dport, pk.proc);
}

// Guarda en conversaciones, dominios y estadísticas (con g_dataMx tomado)
static void Account(Packet& pk) {
    size_t len = pk.data.size();
    const uint8_t* l = pk.dir == DIR_OUT ? pk.src : pk.dst;
    const uint8_t* r = pk.dir == DIR_OUT ? pk.dst : pk.src;
    uint16_t lp = pk.dir == DIR_OUT ? pk.sport : pk.dport, rp = pk.dir == DIR_OUT ? pk.dport : pk.sport;
    int al = pk.ipver == 4 ? 4 : 16;
    std::string key;
    key.reserve(40);
    key += (char)pk.proto;
    key.append((const char*)l, al);
    key.append((const char*)&lp, 2);
    key.append((const char*)r, al);
    key.append((const char*)&rp, 2);
    bool isNew = g_flows.find(key) == g_flows.end();
    if (isNew && g_flows.size() > 50000) g_flows.clear();   // no crecer sin fin
    Flow& f = g_flows[key];
    if (f.pkts == 0) {
        f.proto = pk.proto;
        f.ipver = pk.ipver;
        memcpy(f.laddr, l, al);
        memcpy(f.raddr, r, al);
        f.lport = lp;
        f.rport = rp;
        f.first = pk.ft;
    }
    f.pkts++;
    (pk.dir == DIR_OUT ? f.bOut : f.bIn) += len;
    f.last = pk.ft;
    if (!pk.proc.empty()) { f.proc = pk.proc; f.pid = pk.pid; }
    if (pk.ap > AP_ICMP || f.ap == AP_OTHER) f.ap = pk.ap;
    // Nombres
    if (!pk.host.empty() && (pk.ap == AP_TLS || pk.ap == AP_HTTP)) {
        f.host = pk.host;
        g_ipName[AddrKey(pk.ipver, r)] = pk.host;
        NoteDomain(pk.host, IpText(pk.ipver, r), pk.ap == AP_TLS ? L"TLS (SNI)" : L"HTTP", pk.proc, L"", pk.ft);
    }
    if (f.host.empty()) {
        auto it = g_ipName.find(AddrKey(pk.ipver, r));
        if (it != g_ipName.end()) f.host = it->second;
    }
    if ((pk.ap == AP_DNS || pk.ap == AP_MDNS || pk.ap == AP_LLMNR) && pk.payLen) {
        const uint8_t* pl = pk.data.data() + pk.payOff;
        size_t pn = pk.payLen;
        if (pk.proto == 6) { pl += 2; pn = pn >= 2 ? pn - 2 : 0; }
        DnsMsg m = ParseDns(pl, pn, false);
        if (m.ok && m.resp && m.rcode == 0) {
            bool any = false;
            for (auto& a : m.ans) {
                if (a.type != L"A" && a.type != L"AAAA") continue;
                any = true;
                uint8_t bin[16];
                int fam = a.type == L"A" ? AF_INET : AF_INET6;
                if (InetPtonW(fam, a.value.c_str(), bin) == 1) g_ipName[std::string((const char*)bin, fam == AF_INET ? 4 : 16)] = m.qname;
                NoteDomain(m.qname, a.value, pk.ap == AP_DNS ? L"DNS" : kApName[pk.ap], pk.proc, m.qtype, pk.ft);
            }
            if (!any && !m.qname.empty()) NoteDomain(m.qname, L"", pk.ap == AP_DNS ? L"DNS" : kApName[pk.ap], pk.proc, m.qtype, pk.ft);
        }
    }
    g_apCount[pk.ap]++;
    g_procBytes[pk.proc.empty() ? (pk.ap == AP_ICMP ? L"(ICMP / sistema)" : L"(desconocido)") : pk.proc] += len;
}

// ---------------------------------------------------------------------
//  Hilos de captura
// ---------------------------------------------------------------------
struct CapSock { SOCKET s = INVALID_SOCKET; std::wstring what; };
static std::vector<CapSock> g_socks;
static std::mutex g_sockMx;

static uint64_t NowFt() {
    FILETIME f;
    typedef void(WINAPI * PFN)(LPFILETIME);
    static PFN precise = (PFN)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetSystemTimePreciseAsFileTime");
    if (precise) precise(&f);
    else GetSystemTimeAsFileTime(&f);
    return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime;
}

static std::atomic<int> g_capGen{ 0 };   // cambia en cada inicio/parada: los hilos viejos terminan
struct CapArg { SOCKET s; int gen; bool v6; LPFN_WSARECVMSG recvMsg; };

// ---------------------------------------------------------------------
//  IPv6: con SIO_RCVALL Windows entrega el paquete SIN la cabecera IPv6.
//  Origen = recvfrom, destino = IPV6_PKTINFO, y el protocolo se deduce
//  probando qué checksum (TCP, UDP o ICMPv6) cuadra con esas direcciones.
// ---------------------------------------------------------------------
static uint32_t CkSum(const uint8_t* p, size_t n, uint32_t s = 0) {
    for (size_t i = 0; i + 1 < n; i += 2) s += (uint32_t)((p[i] << 8) | p[i + 1]);
    if (n & 1) s += (uint32_t)(p[n - 1] << 8);
    return s;
}
static uint16_t CkFold(uint32_t s) { while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return (uint16_t)s; }
static int GuessV6Proto(const uint8_t* src, const uint8_t* dst, const uint8_t* d, size_t n) {
    for (int pr : { 6, 17, 58 }) {
        size_t co = pr == 6 ? 16 : pr == 17 ? 6 : 2;
        if (n < co + 2 || (pr == 6 && n < 20) || (pr == 17 && n < 8)) continue;
        uint32_t ph = CkSum(src, 16) + CkSum(dst, 16) + (uint32_t)(n >> 16) + (uint32_t)(n & 0xFFFF) + (uint32_t)pr;
        if (CkFold(CkSum(d, n, ph)) == 0xFFFF) return pr;            // checksum completo
        uint16_t stored = (uint16_t)((d[co] << 8) | d[co + 1]), part = CkFold(ph);
        if (stored == part || stored == (uint16_t)~part) return pr;    // la tarjeta lo calcula después (offload)
    }
    // Sin checksum que cuadre: por la forma de la cabecera
    if (n >= 8 && BE16(d + 4) == n) return 17;
    if (n >= 20 && (d[12] >> 4) >= 5 && (size_t)(d[12] >> 4) * 4 <= n) return 6;
    return 59;   // "sin siguiente cabecera"
}

// Copias del mismo paquete que llegan por varias interfaces (broadcast/multicast)
static std::mutex g_dupMx;
struct DupEnt { uint64_t h = 0, ft = 0; SOCKET s = 0; };
static DupEnt g_dup[128];
static int g_dupPos = 0;
static bool IsDuplicate(const uint8_t* d, size_t n, uint64_t ft, SOCKET s) {
    uint64_t h = 1469598103934665603ull ^ n;
    for (size_t i = 0; i < n; ++i) h = (h ^ d[i]) * 1099511628211ull;
    std::lock_guard<std::mutex> g(g_dupMx);
    // TCP no se toca en el mismo socket (los ACK duplicados son información útil)
    bool tcp = n >= 20 && ((d[0] >> 4) == 4 ? d[9] == 6 : (n >= 40 && d[6] == 6));
    for (auto& e : g_dup) {
        if (e.h != h) continue;
        uint64_t dt = ft > e.ft ? ft - e.ft : e.ft - ft;
        if ((e.s != s && dt < 500000) || (!tcp && dt < 50000)) return true;   // otro socket < 50 ms, o eco < 5 ms
    }
    g_dup[g_dupPos] = { h, ft, s };
    g_dupPos = (g_dupPos + 1) % 128;
    return false;
}

static DWORD WINAPI CaptureThread(void* arg) {
    CapArg a = *(CapArg*)arg;
    delete (CapArg*)arg;
    SOCKET s = a.s;
    std::vector<uint8_t> buf(65536 + 64);
    uint8_t* body = buf.data() + 40;   // en IPv6 se deja sitio para la cabecera reconstruida
    for (;;) {
        int r;
        sockaddr_in6 from = {};
        in6_addr dst = {};
        if (a.v6) {
            char ctl[256];
            WSABUF wb = { (ULONG)(buf.size() - 40), (char*)body };
            WSAMSG m = {};
            m.name = (sockaddr*)&from;
            m.namelen = sizeof(from);
            m.lpBuffers = &wb;
            m.dwBufferCount = 1;
            m.Control.buf = ctl;
            m.Control.len = sizeof(ctl);
            DWORD got = 0;
            r = a.recvMsg(s, &m, &got, nullptr, nullptr) == 0 ? (int)got : -1;
            if (r > 0)
                for (WSACMSGHDR* c = WSA_CMSG_FIRSTHDR(&m); c; c = WSA_CMSG_NXTHDR(&m, c))
                    if (c->cmsg_level == IPPROTO_IPV6 && c->cmsg_type == IPV6_PKTINFO) dst = ((IN6_PKTINFO*)WSA_CMSG_DATA(c))->ipi6_addr;
        } else {
            r = recv(s, (char*)buf.data(), (int)buf.size(), 0);
        }
        if (g_capGen != a.gen) break;
        if (r <= 0) {
            int e = WSAGetLastError();
            if (r == 0 || e == WSAENOTSOCK || e == WSAEINTR || e == WSAESHUTDOWN || !g_capturing) break;
            if (e == WSAEMSGSIZE) continue;
            Sleep(10);
            continue;
        }
        uint64_t ft = NowFt();
        const uint8_t* pd = buf.data();
        size_t pn = (size_t)r;
        bool rebuilt = false;
        if (a.v6) {
            if (r >= 40 && (body[0] >> 4) == 6 && BE16(body + 4) + 40u == (unsigned)r &&
                !memcmp(body + 8, &from.sin6_addr, 16)) {
                pd = body;   // ya traía la cabecera
            } else {
                uint8_t* h = buf.data();
                memset(h, 0, 40);
                h[0] = 0x60;
                h[4] = (uint8_t)(r >> 8);
                h[5] = (uint8_t)r;
                h[6] = (uint8_t)GuessV6Proto((uint8_t*)&from.sin6_addr, (uint8_t*)&dst, body, (size_t)r);
                h[7] = 0;    // límite de saltos: Windows no lo da
                memcpy(h + 8, &from.sin6_addr, 16);
                memcpy(h + 24, &dst, 16);
                pn = (size_t)r + 40;
                rebuilt = true;
            }
        }
        if (IsDuplicate(pd, pn, ft, s)) continue;
        auto* pk = new Packet();
        pk->ft = ft;
        pk->rebuilt = rebuilt;
        pk->data.assign(pd, pd + pn);
        Dissect(*pk);
        g_pktTotal++;
        (pk->dir == DIR_OUT ? g_bytesOut : g_bytesIn) += (uint64_t)pn;
        std::lock_guard<std::mutex> g(g_dataMx);
        pk->no = ++g_pktNo;
        Account(*pk);
        g_pending.push_back(pk);
    }
    return 0;
}

// Abre un socket raw por interfaz y familia; devuelve cuántos abrió
static int StartCapture(int ifIndex, std::wstring& err) {
    std::lock_guard<std::mutex> g(g_sockMx);
    LoadInterfaces();
    { std::lock_guard<std::mutex> g2(g_portMx); RefreshPorts(); }
    g_capturing = true;
    int gen = ++g_capGen;
    int ok = 0;
    for (size_t i = 0; i < g_ifs.size(); ++i) {
        if (ifIndex >= 0 && (size_t)ifIndex != i) continue;
        const NetIf& ni = g_ifs[i];
        for (int fam : { AF_INET, AF_INET6 }) {
            if ((fam == AF_INET && !ni.has4) || (fam == AF_INET6 && !ni.has6)) continue;
            // IPv4: protocolo IPPROTO_IP. IPv6: protocolo 0 (el único con el que SIO_RCVALL entrega todo)
            SOCKET s = socket(fam, SOCK_RAW, 0);
            if (s == INVALID_SOCKET) { err = Fmt(L"socket raw: error %d", WSAGetLastError()); continue; }
            int rb = 16 << 20;
            setsockopt(s, SOL_SOCKET, SO_RCVBUF, (const char*)&rb, sizeof(rb));
            LPFN_WSARECVMSG recvMsg = nullptr;
            DWORD ret = 0;
            if (fam == AF_INET6) {
                DWORD one = 1;
                setsockopt(s, IPPROTO_IPV6, IPV6_PKTINFO, (const char*)&one, sizeof(one));
                GUID g = WSAID_WSARECVMSG;
                WSAIoctl(s, SIO_GET_EXTENSION_FUNCTION_POINTER, &g, sizeof(g), &recvMsg, sizeof(recvMsg), &ret, nullptr, nullptr);
                if (!recvMsg) { closesocket(s); continue; }
            }
            int br = fam == AF_INET ? bind(s, (sockaddr*)&ni.sa4, sizeof(ni.sa4)) : bind(s, (sockaddr*)&ni.sa6, sizeof(ni.sa6));
            DWORD on = RCVALL_ON;
            if (br != 0 || WSAIoctl(s, SIO_RCVALL, &on, sizeof(on), nullptr, 0, &ret, nullptr, nullptr) != 0) {
                err = Fmt(L"%s (%s): error %d", ni.name.c_str(), fam == AF_INET ? L"IPv4" : L"IPv6", WSAGetLastError());
                closesocket(s);
                continue;
            }
            g_socks.push_back({ s, ni.name + (fam == AF_INET ? L" IPv4" : L" IPv6") });
            CloseHandle(CreateThread(nullptr, 0, CaptureThread, new CapArg{ s, gen, fam == AF_INET6, recvMsg }, 0, nullptr));
            ok++;
        }
    }
    if (!ok) g_capturing = false;
    return ok;
}

static void StopCapture() {
    std::lock_guard<std::mutex> g(g_sockMx);
    g_capturing = false;
    ++g_capGen;
    for (auto& c : g_socks) {
        DWORD off = RCVALL_OFF, ret = 0;
        WSAIoctl(c.s, SIO_RCVALL, &off, sizeof(off), nullptr, 0, &ret, nullptr, nullptr);
        closesocket(c.s);
    }
    g_socks.clear();
}

// ---------------------------------------------------------------------
//  Detalle completo de un paquete (panel de abajo)
// ---------------------------------------------------------------------
static std::wstring DescribePacket(const Packet& pk, const std::wstring& remoteName) {
    const uint8_t* d = pk.data.data();
    size_t n = pk.data.size();
    std::wstring o;
    FILETIME f = { (DWORD)pk.ft, (DWORD)(pk.ft >> 32) }, lf;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&f, &lf);
    FileTimeToSystemTime(&lf, &st);
    o += Fmt(L"Paquete #%llu  \u00b7  %u bytes  \u00b7  %04d-%02d-%02d %02d:%02d:%02d.%06u  \u00b7  %s\r\n", (unsigned long long)pk.no, (unsigned)n, st.wYear,
             st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, (unsigned)((pk.ft / 10) % 1000000), pk.dir == DIR_OUT ? L"SALIDA \u25B2" : L"ENTRADA \u25BC");
    if (!pk.proc.empty()) o += L"Programa: " + pk.proc + (pk.pid ? Fmt(L"  (PID %u)", pk.pid) : L"") + L"\r\n";
    if (!remoteName.empty()) o += L"Nombre del otro extremo: " + remoteName + L"\r\n";
    if (pk.ipver == 4 && n >= 20) {
        size_t ihl = (d[0] & 15) * 4u;
        uint16_t fr = BE16(d + 6);
        o += L"\r\n\u2500\u2500 IPv4 \u2500\u2500\r\n";
        o += Fmt(L"  Cabecera %u bytes  \u00b7  longitud total %u  \u00b7  TOS 0x%02X\r\n", (unsigned)ihl, BE16(d + 2), d[1]);
        o += Fmt(L"  Id 0x%04X  \u00b7  flags%s%s  \u00b7  offset %u\r\n", BE16(d + 4), (fr & 0x4000) ? L" DF (no fragmentar)" : L"", (fr & 0x2000) ? L" MF (hay m\u00e1s)" : L"", (fr & 0x1FFF) * 8);
        o += Fmt(L"  TTL %u  \u00b7  protocolo %u (%s)  \u00b7  checksum 0x%04X\r\n", d[8], d[9], ProtoName(d[9]).c_str(), BE16(d + 10));
        o += L"  Origen   " + IpText(4, d + 12) + L"\r\n  Destino  " + IpText(4, d + 16) + L"\r\n";
    } else if (pk.ipver == 6 && n >= 40) {
        o += L"\r\n\u2500\u2500 IPv6 \u2500\u2500\r\n";
        o += Fmt(L"  Clase de tr\u00e1fico 0x%02X  \u00b7  etiqueta de flujo 0x%05X  \u00b7  carga %u bytes\r\n", ((d[0] & 15) << 4) | (d[1] >> 4),
                 ((d[1] & 15) << 16) | BE16(d + 2), BE16(d + 4));
        if (pk.rebuilt)
            o += Fmt(L"  Siguiente cabecera %u (%s)  \u00b7  l\u00edmite de saltos: Windows no lo entrega\r\n", pk.proto, ProtoName(pk.proto).c_str()) +
                 L"  (Cabecera reconstruida: Windows entrega IPv6 sin ella; el protocolo se dedujo por el checksum)\r\n";
        else
            o += Fmt(L"  Siguiente cabecera %u (%s)  \u00b7  l\u00edmite de saltos %u\r\n", pk.proto, ProtoName(pk.proto).c_str(), d[7]);
        o += L"  Origen   " + IpText(6, d + 8) + L"\r\n  Destino  " + IpText(6, d + 24) + L"\r\n";
    }
    const uint8_t* p = d + pk.l4Off;
    size_t l4len = n > pk.l4Off ? n - pk.l4Off : 0;
    if (pk.frag) o += L"\r\n(Fragmento: el resto de cabeceras va en el primer fragmento)\r\n";
    else if (pk.proto == 6 && l4len >= 20) {
        o += L"\r\n\u2500\u2500 TCP \u2500\u2500\r\n";
        o += Fmt(L"  Puerto origen %u  \u2192  destino %u\r\n", pk.sport, pk.dport);
        o += Fmt(L"  Seq %u  \u00b7  Ack %u\r\n", BE32(p + 4), BE32(p + 8));
        o += L"  Flags [" + TcpFlagsText(pk.tcpFlags) + Fmt(L"]  \u00b7  ventana %u  \u00b7  checksum 0x%04X\r\n", BE16(p + 14), BE16(p + 16));
        o += Fmt(L"  Cabecera %u bytes  \u00b7  datos %u bytes\r\n", (p[12] >> 4) * 4, pk.payLen);
        if (pk.tcpFlags & TF_SYN) o += (pk.tcpFlags & TF_ACK) ? L"  \u2192 El servidor acepta la conexi\u00f3n (2\u00ba paso del saludo)\r\n" : L"  \u2192 Pide abrir una conexi\u00f3n (1er paso del saludo)\r\n";
        if (pk.tcpFlags & TF_FIN) o += L"  \u2192 Cierra la conexi\u00f3n de forma normal\r\n";
        if (pk.tcpFlags & TF_RST) o += L"  \u2192 Corta la conexi\u00f3n de golpe (rechazada o abortada)\r\n";
    } else if (pk.proto == 17 && l4len >= 8) {
        o += L"\r\n\u2500\u2500 UDP \u2500\u2500\r\n";
        o += Fmt(L"  Puerto origen %u  \u2192  destino %u  \u00b7  longitud %u  \u00b7  checksum 0x%04X\r\n", pk.sport, pk.dport, BE16(p + 4), BE16(p + 6));
    } else if ((pk.proto == 1 || pk.proto == 58) && l4len >= 4) {
        o += pk.proto == 1 ? L"\r\n\u2500\u2500 ICMP \u2500\u2500\r\n" : L"\r\n\u2500\u2500 ICMPv6 \u2500\u2500\r\n";
        o += Fmt(L"  Tipo %u  \u00b7  c\u00f3digo %u  \u2192  %s\r\n", p[0], p[1], IcmpName(p[0], p[1], pk.proto == 58));
    }
    // Capa de aplicación
    const uint8_t* pl = d + pk.payOff;
    size_t pn = pk.payLen;
    if (pk.ap == AP_TLS && pn >= 6) {
        o += L"\r\n\u2500\u2500 TLS \u2500\u2500\r\n";
        static const wchar_t* ct[] = { L"Change Cipher Spec", L"Alerta", L"Handshake", L"Datos de aplicaci\u00f3n (cifrados)" };
        o += Fmt(L"  Registro: %s  \u00b7  versi\u00f3n %s  \u00b7  %u bytes\r\n", ct[pl[0] - 0x14], TlsVersion(BE16(pl + 1)), BE16(pl + 3));
        if (pl[0] == 0x16 && pl[5] == 1) {
            o += L"  Client Hello: el navegador/programa saluda al servidor.\r\n";
            std::wstring sni = TlsSni(pl, pn);
            if (!sni.empty()) o += L"  SNI (sitio pedido, viaja SIN cifrar): " + sni + L"\r\n";
        }
        if (pl[0] == 0x17) o += L"  El contenido va cifrado: solo se ve el tama\u00f1o.\r\n";
    } else if (pk.ap == AP_HTTP && pn) {
        o += L"\r\n\u2500\u2500 HTTP (sin cifrar) \u2500\u2500\r\n";
        size_t e = 0, lines = 0;
        while (e < pn && lines < 20) {
            size_t s = e;
            while (e < pn && pl[e] != '\n') e++;
            std::wstring ln = FirstLine(pl + s, e - s, 200);
            if (ln.empty()) break;
            o += L"  " + ln + L"\r\n";
            e++;
            lines++;
        }
    } else if ((pk.ap == AP_DNS || pk.ap == AP_MDNS || pk.ap == AP_LLMNR || pk.ap == AP_NBNS) && pn) {
        const uint8_t* m = pl;
        size_t mn = pn;
        if (pk.proto == 6) { m += 2; mn = mn >= 2 ? mn - 2 : 0; }
        DnsMsg dm = ParseDns(m, mn, pk.ap == AP_NBNS);
        o += L"\r\n\u2500\u2500 " + std::wstring(kApName[pk.ap]) + L" \u2500\u2500\r\n";
        if (dm.ok) {
            o += Fmt(L"  %s  \u00b7  id 0x%04X  \u00b7  c\u00f3digo %d%s\r\n", dm.resp ? L"Respuesta" : L"Consulta", dm.id, dm.rcode, dm.rcode == 3 ? L" (el nombre no existe)" : L"");
            o += L"  Pregunta: " + dm.qname + L"  (" + dm.qtype + L")\r\n";
            for (auto& a : dm.ans) o += L"  Respuesta: " + a.name + L"  " + a.type + L"  " + a.value + L"\r\n";
        }
    } else if (pk.ap != AP_TCP && pk.ap != AP_UDP && !pk.info.empty()) {
        o += L"\r\n\u2500\u2500 " + std::wstring(kApName[pk.ap]) + L" \u2500\u2500\r\n  " + pk.info + L"\r\n";
    }
    return o;
}

static std::wstring HexDump(const std::vector<uint8_t>& d, size_t max = 4096) {
    std::wstring o;
    size_t n = std::min(d.size(), max);
    o.reserve(n / 16 * 80 + 64);
    for (size_t i = 0; i < n; i += 16) {
        wchar_t line[96];
        int k = swprintf(line, 96, L"%04X  ", (unsigned)i);
        for (size_t j = 0; j < 16; ++j) {
            if (i + j < n) k += swprintf(line + k, 96 - k, L"%02x ", d[i + j]);
            else k += swprintf(line + k, 96 - k, L"   ");
            if (j == 7) line[k++] = L' ';
        }
        line[k++] = L' ';
        for (size_t j = 0; j < 16 && i + j < n; ++j) {
            uint8_t c = d[i + j];
            line[k++] = (c >= 32 && c < 127) ? (wchar_t)c : L'\u00b7';
        }
        line[k] = 0;
        o += line;
        o += L"\r\n";
    }
    if (d.size() > max) o += Fmt(L"... (%u bytes m\u00e1s)\r\n", (unsigned)(d.size() - max));
    return o;
}

// ---------------------------------------------------------------------
//  Guardar en formato .pcap (se abre con Wireshark)
// ---------------------------------------------------------------------
static bool SavePcap(const std::wstring& file, const std::vector<Packet*>& pkts) {
    HANDLE f = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    std::vector<uint8_t> out;
    auto put32 = [&](uint32_t v) { out.insert(out.end(), (uint8_t*)&v, (uint8_t*)&v + 4); };
    auto put16 = [&](uint16_t v) { out.insert(out.end(), (uint8_t*)&v, (uint8_t*)&v + 2); };
    put32(0xa1b2c3d4);   // pcap clásico, microsegundos
    put16(2);
    put16(4);
    put32(0);
    put32(0);
    put32(65535);
    put32(101);          // LINKTYPE_RAW: paquetes IP sin cabecera Ethernet
    bool ok = true;
    DWORD w;
    for (Packet* p : pkts) {
        uint64_t us = (p->ft - 116444736000000000ull) / 10;
        put32((uint32_t)(us / 1000000));
        put32((uint32_t)(us % 1000000));
        put32((uint32_t)p->data.size());
        put32((uint32_t)p->data.size());
        out.insert(out.end(), p->data.begin(), p->data.end());
        if (out.size() > (4u << 20)) {
            ok = ok && WriteFile(f, out.data(), (DWORD)out.size(), &w, nullptr) && w == out.size();
            out.clear();
        }
    }
    ok = ok && WriteFile(f, out.data(), (DWORD)out.size(), &w, nullptr) && w == out.size();
    CloseHandle(f);
    return ok;
}
