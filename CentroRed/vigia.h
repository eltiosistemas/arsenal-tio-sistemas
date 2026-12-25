// =====================================================================
//  vigia.h - Motor del Centro de Red
//    · quién me habla (por IP: bytes, programas, puertos, entrantes)
//    · dispositivos de la red local (ARP + barrido) y cambios de MAC
//    · puertos que se abren / cierran en esta PC
//    · procesos nuevos con análisis de "rareza" (firma, ruta, nombre, comando)
//    · alertas con niveles, sin repetir, con lista de ignorados
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "comun.h"
#include "captura.h"
#include <wintrust.h>
#include <softpub.h>
#include <condition_variable>
#include <functional>

// ---------------------------------------------------------------------
//  Utilidades
// ---------------------------------------------------------------------
static std::wstring DataDir() {
    std::wstring d = ExpandEnv(L"%APPDATA%\\CentroRed");
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}
static std::wstring TimeOf(uint64_t ft, bool date = false) {
    FILETIME f = { (DWORD)ft, (DWORD)(ft >> 32) }, lf;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&f, &lf);
    FileTimeToSystemTime(&lf, &st);
    if (date) return Fmt(L"%02d/%02d %02d:%02d:%02d", st.wDay, st.wMonth, st.wHour, st.wMinute, st.wSecond);
    return Fmt(L"%02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
}
static const uint64_t FT_SEC = 10000000ull;
static std::wstring AgoText(uint64_t ft) {
    uint64_t now = NowFt();
    if (ft > now) return L"ahora";
    uint64_t s = (now - ft) / FT_SEC;
    if (s < 5) return L"ahora";
    if (s < 60) return Fmt(L"hace %llu s", (unsigned long long)s);
    if (s < 3600) return Fmt(L"hace %llu min", (unsigned long long)(s / 60));
    if (s < 86400) return Fmt(L"hace %llu h", (unsigned long long)(s / 3600));
    return Fmt(L"hace %llu d", (unsigned long long)(s / 86400));
}
static std::wstring Ip4(DWORD ip) { return Fmt(L"%u.%u.%u.%u", (ip >> 24) & 255, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255); }
static std::wstring MacText(const BYTE* m) { return Fmt(L"%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]); }
static void AppendFile(const std::wstring& path, const std::wstring& line) {
    std::string u = WToUtf8(line);
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w;
    WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr);
    CloseHandle(h);
}
static void WriteFileUtf8(const std::wstring& path, const std::wstring& s) {
    std::string u = WToUtf8(s);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w;
    WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr);
    CloseHandle(h);
}

// ---------------------------------------------------------------------
//  Alertas
// ---------------------------------------------------------------------
enum { SEV_INFO, SEV_LOW, SEV_MED, SEV_HIGH };
static const wchar_t* kSevName[] = { L"Info", L"Baja", L"Media", L"ALTA" };
struct Alert {
    uint64_t ft = 0, first = 0;
    int sev = SEV_INFO;
    std::wstring cat, title, detail, key, ip, path;
    DWORD pid = 0;
    int count = 1;
    uint64_t id = 0;
};
static std::vector<Alert> g_alerts;
static uint64_t g_alertSeq = 0;
static std::set<std::wstring> g_ignore;                     // "ip:..", "proc:..", "port:..", o una clave exacta
static std::unordered_map<std::wstring, size_t> g_alertByKey;
static std::function<void(const Alert&)> g_onAlert;          // la interfaz avisa (notificación)
static bool g_quiet = false;                                 // durante la línea base no se notifica

static void SaveIgnore() {
    std::wstring s;
    for (auto& i : g_ignore) s += i + L"\n";
    WriteFileUtf8(DataDir() + L"\\ignorados.txt", s);
}
static void LoadIgnore() {
    for (auto& l : SplitLines(ReadTextFile(DataDir() + L"\\ignorados.txt"))) { std::wstring t = TrimSpaces(l); if (!t.empty()) g_ignore.insert(t); }
}
static bool IsIgnored(const std::wstring& key, const std::wstring& ip, const std::wstring& path) {
    if (g_ignore.count(key)) return true;
    if (!ip.empty() && g_ignore.count(L"ip:" + ip)) return true;
    if (!path.empty() && g_ignore.count(L"proc:" + Lower(path))) return true;
    size_t c = key.find(L':');
    if (c != std::wstring::npos && g_ignore.count(L"tipo:" + key.substr(0, c))) return true;
    return false;
}
static void RaiseAlert(int sev, const std::wstring& cat, const std::wstring& title, const std::wstring& detail, const std::wstring& key,
                       const std::wstring& ip = L"", const std::wstring& path = L"", DWORD pid = 0, int dedupeSecs = 600) {
    if (IsIgnored(key, ip, path)) return;
    uint64_t now = NowFt();
    auto it = g_alertByKey.find(key);
    if (it != g_alertByKey.end() && it->second < g_alerts.size()) {
        Alert& a = g_alerts[it->second];
        if (now - a.ft < (uint64_t)dedupeSecs * FT_SEC) { a.count++; a.ft = now; if (sev > a.sev) a.sev = sev; return; }
    }
    Alert a;
    a.ft = a.first = now;
    a.sev = sev; a.cat = cat; a.title = title; a.detail = detail; a.key = key; a.ip = ip; a.path = path; a.pid = pid;
    a.id = ++g_alertSeq;
    if (g_alerts.size() > 20000) { g_alerts.erase(g_alerts.begin(), g_alerts.begin() + 5000); g_alertByKey.clear(); for (size_t i = 0; i < g_alerts.size(); ++i) g_alertByKey[g_alerts[i].key] = i; }
    g_alerts.push_back(a);
    g_alertByKey[key] = g_alerts.size() - 1;
    AppendFile(DataDir() + L"\\alertas.log", TimeOf(now, true) + L"\t" + kSevName[sev] + L"\t" + cat + L"\t" + title + L"\t" + detail + L"\r\n");
    if (g_onAlert && !g_quiet) g_onAlert(a);
}

// ---------------------------------------------------------------------
//  Firma digital (incrustada o por catálogo de Windows)
// ---------------------------------------------------------------------
struct SigInfo { int state = -1; std::wstring signer; };   // state: 1 firmado, 0 sin firma, -1 no se pudo leer
static std::mutex g_sigMx;
static std::unordered_map<std::wstring, SigInfo> g_sigCache;

static std::wstring SignerFromState(HANDLE st) {
    std::wstring r;
    CRYPT_PROVIDER_DATA* pd = WTHelperProvDataFromStateData(st);
    if (!pd) return r;
    CRYPT_PROVIDER_SGNR* sg = WTHelperGetProvSignerFromChain(pd, 0, FALSE, 0);
    if (!sg || !sg->csCertChain || !sg->pasCertChain || !sg->pasCertChain[0].pCert) return r;
    wchar_t name[256] = {};
    CertGetNameStringW(sg->pasCertChain[0].pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, name, 256);
    return name;
}
static LONG TrustFile(const std::wstring& path0, std::wstring& signer) {
    const std::wstring path = NativePath(path0);
    WINTRUST_FILE_INFO fi = {};
    fi.cbStruct = sizeof(fi);
    fi.pcwszFilePath = path.c_str();
    WINTRUST_DATA wd = {};
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wd.dwUnionChoice = WTD_CHOICE_FILE;
    wd.pFile = &fi;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    wd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    GUID g = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG r = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &g, &wd);
    if (r == 0) signer = SignerFromState(wd.hWVTStateData);
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &g, &wd);
    return r;
}
// Catálogo: los programas de Windows suelen estar firmados así (no dentro del .exe)
typedef BOOL(WINAPI* PFN_CatAcq)(HANDLE*, const GUID*, DWORD);
typedef BOOL(WINAPI* PFN_CatAcq2)(HANDLE*, const GUID*, PCWSTR, PCCERT_STRONG_SIGN_PARA, DWORD);
typedef BOOL(WINAPI* PFN_CatHash)(HANDLE, DWORD*, BYTE*, DWORD);
typedef BOOL(WINAPI* PFN_CatHash2)(HANDLE, HANDLE, DWORD*, BYTE*, DWORD);
typedef HANDLE(WINAPI* PFN_CatEnum)(HANDLE, BYTE*, DWORD, DWORD, HANDLE*);
typedef BOOL(WINAPI* PFN_CatInfo)(HANDLE, void*, DWORD);
typedef BOOL(WINAPI* PFN_CatRelCat)(HANDLE, HANDLE, DWORD);
typedef BOOL(WINAPI* PFN_CatRelCtx)(HANDLE, DWORD);
struct CatInfoW { DWORD cbStruct; WCHAR wszCatalogFile[MAX_PATH]; };
static bool TrustCatalog(const std::wstring& path, std::wstring& signer) {
    static HMODULE wt = LoadLibraryW(L"wintrust.dll");
    if (!wt) return false;
    static auto acq2 = (PFN_CatAcq2)(void*)GetProcAddress(wt, "CryptCATAdminAcquireContext2");
    static auto acq = (PFN_CatAcq)(void*)GetProcAddress(wt, "CryptCATAdminAcquireContext");
    static auto hash2 = (PFN_CatHash2)(void*)GetProcAddress(wt, "CryptCATAdminCalcHashFromFileHandle2");
    static auto hash1 = (PFN_CatHash)(void*)GetProcAddress(wt, "CryptCATAdminCalcHashFromFileHandle");
    static auto en = (PFN_CatEnum)(void*)GetProcAddress(wt, "CryptCATAdminEnumCatalogFromHash");
    static auto info = (PFN_CatInfo)(void*)GetProcAddress(wt, "CryptCATCatalogInfoFromContext");
    static auto relCat = (PFN_CatRelCat)(void*)GetProcAddress(wt, "CryptCATAdminReleaseCatalogContext");
    static auto relCtx = (PFN_CatRelCtx)(void*)GetProcAddress(wt, "CryptCATAdminReleaseContext");
    if (!en || !info || !relCat || !relCtx) return false;
    GUID drv = DRIVER_ACTION_VERIFY;
    for (int pass = 0; pass < 2; ++pass) {   // SHA-256 y luego SHA-1
        HANDLE adm = nullptr;
        bool ok = pass == 0 ? (acq2 && hash2 && acq2(&adm, &drv, L"SHA256", nullptr, 0)) : (acq && hash1 && acq(&adm, &drv, 0));
        if (!ok) continue;
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) { relCtx(adm, 0); return false; }
        BYTE h[64];
        DWORD hl = sizeof(h);
        BOOL hok = pass == 0 ? hash2(adm, f, &hl, h, 0) : hash1(f, &hl, h, 0);
        CloseHandle(f);
        bool found = false;
        if (hok) {
            HANDLE cat = en(adm, h, hl, 0, nullptr);
            if (cat) {
                CatInfoW ci = {};
                ci.cbStruct = sizeof(ci);
                if (info(cat, &ci, 0)) {
                    std::wstring tag;
                    for (DWORD i = 0; i < hl; ++i) tag += Fmt(L"%02X", h[i]);
                    WINTRUST_CATALOG_INFO wc = {};
                    wc.cbStruct = sizeof(wc);
                    wc.pcwszCatalogFilePath = ci.wszCatalogFile;
                    wc.pcwszMemberFilePath = path.c_str();
                    wc.pcwszMemberTag = tag.c_str();
                    wc.pbCalculatedFileHash = h;
                    wc.cbCalculatedFileHash = hl;
                    WINTRUST_DATA wd = {};
                    wd.cbStruct = sizeof(wd);
                    wd.dwUIChoice = WTD_UI_NONE;
                    wd.fdwRevocationChecks = WTD_REVOKE_NONE;
                    wd.dwUnionChoice = WTD_CHOICE_CATALOG;
                    wd.pCatalog = &wc;
                    wd.dwStateAction = WTD_STATEACTION_VERIFY;
                    wd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
                    GUID g = WINTRUST_ACTION_GENERIC_VERIFY_V2;
                    if (WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &g, &wd) == 0) { found = true; signer = SignerFromState(wd.hWVTStateData); if (signer.empty()) signer = L"Microsoft Windows"; }
                    wd.dwStateAction = WTD_STATEACTION_CLOSE;
                    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &g, &wd);
                }
                relCat(adm, cat, 0);
            }
        }
        relCtx(adm, 0);
        if (found) return true;
    }
    return false;
}
static SigInfo SigOf(const std::wstring& path) {
    if (path.empty()) return {};
    std::wstring k = Lower(path);
    {
        std::lock_guard<std::mutex> l(g_sigMx);
        auto it = g_sigCache.find(k);
        if (it != g_sigCache.end()) return it->second;
    }
    SigInfo s;
    std::wstring signer;
    std::wstring np = NativePath(path);   // en 32 bits: el System32 real
    if (GetFileAttributesW(np.c_str()) == INVALID_FILE_ATTRIBUTES) s.state = -1;
    else if (TrustFile(np, signer) == 0) { s.state = 1; s.signer = signer; }
    else if (TrustCatalog(np, signer)) { s.state = 1; s.signer = signer; }
    else s.state = 0;
    std::lock_guard<std::mutex> l(g_sigMx);
    g_sigCache[k] = s;
    return s;
}

// ---------------------------------------------------------------------
//  Red local: interfaz, puerta de enlace, fabricantes
// ---------------------------------------------------------------------
struct LocalNet { bool ok = false; DWORD ip = 0, mask = 0, gw = 0; int prefix = 24; ULONG ifIndex = 0; BYTE mac[6] = {}; std::wstring ifName; };
static LocalNet g_net;
static void DetectLocalNet() {
    ULONG size = 16384;
    std::vector<BYTE> buf;
    ULONG r = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && r == ERROR_BUFFER_OVERFLOW; ++i) {
        buf.resize(size);
        r = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST, nullptr, (PIP_ADAPTER_ADDRESSES)buf.data(), &size);
    }
    if (r != NO_ERROR) return;
    ULONG best = ~0u;
    LocalNet n;
    for (auto* a = (PIP_ADAPTER_ADDRESSES)buf.data(); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (!a->FirstGatewayAddress || !a->FirstUnicastAddress) continue;
        auto* gw = (sockaddr_in*)a->FirstGatewayAddress->Address.lpSockaddr;
        if (gw->sin_family != AF_INET || a->Ipv4Metric >= best) continue;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            auto* sa = (sockaddr_in*)u->Address.lpSockaddr;
            if (sa->sin_family != AF_INET) continue;
            best = a->Ipv4Metric;
            n.ok = true;
            n.ip = ntohl(sa->sin_addr.s_addr);
            n.prefix = u->OnLinkPrefixLength ? u->OnLinkPrefixLength : 24;
            n.mask = n.prefix >= 32 ? 0xFFFFFFFF : (n.prefix == 0 ? 0 : (0xFFFFFFFFu << (32 - n.prefix)));
            n.gw = ntohl(gw->sin_addr.s_addr);
            n.ifIndex = a->IfIndex;
            if (a->PhysicalAddressLength == 6) memcpy(n.mac, a->PhysicalAddress, 6);
            n.ifName = a->FriendlyName ? a->FriendlyName : L"";
            break;
        }
    }
    g_net = n;
}
static bool InLan4(DWORD ip) { return g_net.ok && (ip & g_net.mask) == (g_net.ip & g_net.mask); }

struct Oui { DWORD prefix; const wchar_t* vendor; };
static const Oui kOui[] = {
    { 0x005056, L"VMware" }, { 0x000C29, L"VMware" }, { 0x000569, L"VMware" }, { 0x080027, L"VirtualBox" },
    { 0x00155D, L"Microsoft Hyper-V" }, { 0x001C42, L"Parallels" }, { 0x525400, L"QEMU / KVM" },
    { 0xB827EB, L"Raspberry Pi" }, { 0xDCA632, L"Raspberry Pi" }, { 0xE45F01, L"Raspberry Pi" }, { 0x28CDC1, L"Raspberry Pi" }, { 0x2CCF67, L"Raspberry Pi" },
    { 0x001788, L"Philips Hue" }, { 0xECFABC, L"Espressif (IoT)" }, { 0x240AC4, L"Espressif (IoT)" }, { 0x30AEA4, L"Espressif (IoT)" },
    { 0xA4CF12, L"Espressif (IoT)" }, { 0x84F3EB, L"Espressif (IoT)" }, { 0x00E04C, L"Realtek" },
    { 0x00000C, L"Cisco" }, { 0x001D7E, L"Cisco-Linksys" }, { 0x001839, L"Cisco-Linksys" }, { 0x000B86, L"Aruba" }, { 0x00090F, L"Fortinet" },
    { 0xF81A67, L"TP-Link" }, { 0x50C7BF, L"TP-Link" }, { 0x14CC20, L"TP-Link" }, { 0xC04A00, L"TP-Link" }, { 0x98DED0, L"TP-Link" },
    { 0x00156D, L"Ubiquiti" }, { 0x002722, L"Ubiquiti" }, { 0x24A43C, L"Ubiquiti" }, { 0x0418D6, L"Ubiquiti" }, { 0xDC9FDB, L"Ubiquiti" }, { 0x802AA8, L"Ubiquiti" },
    { 0x00095B, L"Netgear" }, { 0x00146C, L"Netgear" }, { 0x001B2F, L"Netgear" }, { 0x204E7F, L"Netgear" }, { 0xA040A0, L"Netgear" },
    { 0x000C42, L"MikroTik" }, { 0x4C5E0C, L"MikroTik" }, { 0x6C3B6B, L"MikroTik" }, { 0xD4CA6D, L"MikroTik" }, { 0xE48D8C, L"MikroTik" },
    { 0x001132, L"Synology" }, { 0x00089B, L"QNAP" }, { 0x000E58, L"Sonos" }, { 0x5CAAFD, L"Sonos" }, { 0x949F3E, L"Sonos" },
    { 0xB0A737, L"Roku" }, { 0xDC3A5E, L"Roku" }, { 0x001A11, L"Google" }, { 0xF4F5D8, L"Google" }, { 0x3C5AB4, L"Google" },
    { 0x44650D, L"Amazon" }, { 0x74C246, L"Amazon" }, { 0xF0272D, L"Amazon" }, { 0x6837E9, L"Amazon" },
    { 0x001B63, L"Apple" }, { 0x000393, L"Apple" }, { 0xACBC32, L"Apple" }, { 0xF01898, L"Apple" }, { 0x3C22FB, L"Apple" }, { 0x001EC2, L"Apple" },
    { 0x286ABA, L"Apple" }, { 0xA483E7, L"Apple" }, { 0x0000F0, L"Samsung" }, { 0x001632, L"Samsung" }, { 0x5C0A5B, L"Samsung" }, { 0x8C7712, L"Samsung" },
    { 0x001B21, L"Intel" }, { 0x0024D7, L"Intel" }, { 0xA0369F, L"Intel" }, { 0x3C970E, L"Intel" },
    { 0x04D4C4, L"ASUS" }, { 0x00E018, L"ASUS" }, { 0x2C56DC, L"ASUS" }, { 0x001A92, L"ASUS" }, { 0x00248C, L"ASUS" }, { 0xB06EBF, L"ASUS" },
    { 0x001422, L"Dell" }, { 0x00219B, L"Dell" }, { 0xF8BC12, L"Dell" }, { 0x001E4F, L"Dell" }, { 0x3CD92B, L"HP" }, { 0x00215A, L"HP" }, { 0x0025B3, L"HP" },
    { 0x00044B, L"NVIDIA" }, { 0x001DD8, L"Microsoft" }, { 0x7C1E52, L"Microsoft" }, { 0x0050F2, L"Microsoft" }, { 0x000D3A, L"Microsoft" },
    { 0x00E0FC, L"Huawei" }, { 0x001882, L"Huawei" }, { 0x4846FB, L"Huawei" }, { 0x640980, L"Xiaomi" }, { 0x286C07, L"Xiaomi" },
    { 0x0009BF, L"Nintendo" }, { 0x001F32, L"Nintendo" }, { 0x008077, L"Brother" }, { 0x000085, L"Canon" }, { 0x001E8F, L"Canon" }, { 0x000048, L"Epson" },
    { 0x00E091, L"LG Electronics" },
};
static std::unordered_map<DWORD, std::wstring> g_ouiExtra;
// Base OUI completa opcional: oui.txt (IEEE) o manuf (Wireshark) junto al .exe o en %APPDATA%\CentroRed
static void LoadOuiFile() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    for (const std::wstring& dir : { DirOf(exe), DataDir() })
        for (const wchar_t* fn : { L"oui.txt", L"manuf", L"manuf.txt" }) {
            HANDLE f = CreateFileW((dir + L"\\" + fn).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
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
                while (i < line.size() && hex.size() < 6) { char c = line[i]; if (isxdigit((unsigned char)c)) hex += c; else if (c != '-' && c != ':') break; ++i; }
                if (hex.size() != 6 || (i < line.size() && line[i] == '/')) continue;
                std::string rest = line.substr(i);
                size_t hx = rest.find("(hex)");
                if (hx != std::string::npos) rest = rest.substr(hx + 5);
                else if (line.find("(base 16)") != std::string::npos) continue;
                else { size_t t1 = rest.find('\t', rest.find_first_not_of(" \t")); if (t1 != std::string::npos && t1 + 1 < rest.size()) rest = rest.substr(t1 + 1); }
                std::wstring v = TrimSpaces(Utf8ToW(rest));
                if (!v.empty()) g_ouiExtra[(DWORD)strtoul(hex.c_str(), nullptr, 16)] = v;
            }
        }
}
static std::wstring Vendor(const BYTE* m) {
    DWORD p = ((DWORD)m[0] << 16) | ((DWORD)m[1] << 8) | m[2];
    auto ex = g_ouiExtra.find(p);
    if (ex != g_ouiExtra.end()) return ex->second;
    for (const auto& o : kOui) if (o.prefix == p) return o.vendor;
    if (m[0] & 0x02) return L"MAC privada (móvil / aleatoria)";
    return L"";
}

// ---------------------------------------------------------------------
//  Dispositivos de la red local
// ---------------------------------------------------------------------
struct Device {
    DWORD ip = 0;
    BYTE mac[6] = {};
    bool hasMac = false;
    std::wstring vendor, name;
    uint64_t first = 0, last = 0;
    bool online = false, isNew = false, gateway = false, self = false, nameTried = false;
    uint64_t bIn = 0, bOut = 0;
};
static std::map<DWORD, Device> g_devs;
static std::map<std::wstring, std::wstring> g_knownMacs;   // MAC -> "primera vez"
static bool g_firstRun = false;
static bool g_devBaseline = true;

static void LoadKnown() {
    std::wstring s = ReadTextFile(DataDir() + L"\\dispositivos.txt");
    if (s.empty()) { g_firstRun = true; return; }
    for (auto& l : SplitLines(s)) { size_t t = l.find(L'\t'); std::wstring m = TrimSpaces(t == std::wstring::npos ? l : l.substr(0, t)); if (m.size() == 17) g_knownMacs[m] = t == std::wstring::npos ? L"" : l.substr(t + 1); }
}
static void SaveKnown() {
    std::wstring s;
    for (auto& kv : g_knownMacs) s += kv.first + L"\t" + kv.second + L"\n";
    WriteFileUtf8(DataDir() + L"\\dispositivos.txt", s);
}
static std::wstring DevLabel(const Device& d) {
    std::wstring s = Ip4(d.ip);
    if (!d.name.empty()) s += L" (" + d.name + L")";
    else if (!d.vendor.empty()) s += L" (" + d.vendor + L")";
    return s;
}
static void NoteDevice(DWORD ip, const BYTE* mac) {
    if (!InLan4(ip)) return;
    DWORD host = ip & ~g_net.mask;
    if (host == 0 || host == (~g_net.mask)) return;   // red / difusión
    uint64_t now = NowFt();
    bool existed = g_devs.count(ip) != 0;
    Device& d = g_devs[ip];
    if (!existed) { d.ip = ip; d.first = now; d.gateway = ip == g_net.gw; d.self = ip == g_net.ip; }
    bool wasOnline = d.online;
    d.last = now;
    d.online = true;
    if (mac && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) {
        if (d.hasMac && memcmp(d.mac, mac, 6) != 0) {
            std::wstring old = MacText(d.mac), nw = MacText(mac);
            RaiseAlert(d.gateway ? SEV_HIGH : SEV_MED, L"Dispositivo",
                       d.gateway ? L"¡La MAC del router cambió! Posible ataque (ARP spoofing / hombre en el medio)" : L"Un equipo cambió de MAC: " + Ip4(ip),
                       Ip4(ip) + L" antes era " + old + L" y ahora responde " + nw + L" (" + Vendor(mac) + L"). Si no cambiaste ese equipo, alguien puede estar haciéndose pasar por él.",
                       L"mac:" + Ip4(ip) + L":" + nw, Ip4(ip), L"", 0, 3600);
        }
        bool hadMac = d.hasMac;
        memcpy(d.mac, mac, 6);
        d.hasMac = true;
        d.vendor = Vendor(mac);
        std::wstring m = MacText(mac);
        if (!g_knownMacs.count(m)) {
            g_knownMacs[m] = TimeOf(now, true) + L"\t" + Ip4(ip);
            SaveKnown();
            if (!g_firstRun && !d.self) {
                d.isNew = true;
                RaiseAlert(SEV_MED, L"Dispositivo", L"Dispositivo NUEVO en tu red: " + Ip4(ip),
                           L"Nunca antes visto. MAC " + m + (d.vendor.empty() ? L"" : L"  ·  " + d.vendor) + L". Si no es tuyo, alguien se conectó a tu Wi-Fi.",
                           L"newdev:" + m, Ip4(ip), L"", 0, 86400);
            }
        } else if (!hadMac && !wasOnline && !g_devBaseline && existed) {
            RaiseAlert(SEV_INFO, L"Dispositivo", L"Volvió a conectarse: " + DevLabel(d), L"MAC " + m, L"back:" + m, Ip4(ip), L"", 0, 1800);
        }
    }
}
// Tabla ARP de Windows (pasivo, sin mandar nada)
static void ReadArpTable() {
    if (!g_net.ok) return;
    MIB_IPNET_TABLE2* t = nullptr;
    if (GetIpNetTable2(AF_INET, &t) != NO_ERROR || !t) return;
    for (ULONG i = 0; i < t->NumEntries; ++i) {
        MIB_IPNET_ROW2& r = t->Table[i];
        if (r.InterfaceIndex != g_net.ifIndex || r.PhysicalAddressLength != 6) continue;
        if (r.State == NlnsUnreachable || r.State == NlnsIncomplete) continue;
        DWORD ip = ntohl(r.Address.Ipv4.sin_addr.s_addr);
        if ((ip >> 28) == 14 || ip == 0xFFFFFFFF) continue;
        if (r.PhysicalAddress[0] == 0xFF || (r.PhysicalAddress[0] == 0x01 && r.PhysicalAddress[1] == 0x00 && r.PhysicalAddress[2] == 0x5E)) continue;
        // solo cuenta como "en línea" si la entrada está viva
        if (r.State == NlnsReachable || r.State == NlnsDelay || r.State == NlnsProbe || r.State == NlnsPermanent) NoteDevice(ip, r.PhysicalAddress);
        else if (!g_devs.count(ip)) { NoteDevice(ip, r.PhysicalAddress); g_devs[ip].online = false; }
    }
    FreeMibTable(t);
}
// Barrido ARP activo de la subred (en otro hilo)
static std::mutex g_sweepMx;
struct SweepHit { DWORD ip; BYTE mac[6]; std::wstring name; };
static std::vector<SweepHit> g_sweepHits;
static std::atomic<bool> g_sweeping{ false };
static std::atomic<int> g_sweepDone{ 0 }, g_sweepTotal{ 0 };
static std::wstring NetBiosName(DWORD ip);
static std::wstring NameOfIp(DWORD ip) {
    sockaddr_in sa = {};
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(ip);
    wchar_t host[NI_MAXHOST] = {};
    if (GetNameInfoW((sockaddr*)&sa, sizeof(sa), host, NI_MAXHOST, nullptr, 0, NI_NAMEREQD) == 0) {
        std::wstring h = host;
        if (h.size() > 6 && EqualsI(h.substr(h.size() - 6), L".local")) h = h.substr(0, h.size() - 6);
        if (EqualsI(h.substr(0, std::min<size_t>(h.size(), 4)), L"_gat")) h = L"";
        if (!h.empty()) return h;
    }
    return NetBiosName(ip);
}
static std::wstring NetBiosName(DWORD ip) {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return L"";
    DWORD to = 700;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
    static const unsigned char q[] = { 0x13, 0x37, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0x20, 'C', 'K', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A',
                                       'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 'A', 0, 0, 0x21, 0, 1 };
    sockaddr_in sa = {};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(137);
    sa.sin_addr.s_addr = htonl(ip);
    std::wstring name;
    unsigned char r[1024];
    if (sendto(s, (const char*)q, sizeof(q), 0, (sockaddr*)&sa, sizeof(sa)) == (int)sizeof(q)) {
        int n = recv(s, (char*)r, sizeof(r), 0);
        if (n > 57) {
            int cnt = r[56];
            for (int i = 0; i < cnt && 57 + i * 18 + 18 <= n; ++i) {
                const unsigned char* e = r + 57 + i * 18;
                unsigned flags = (e[16] << 8) | e[17];
                if (e[15] == 0x00 && !(flags & 0x8000)) {   // nombre de equipo (no de grupo)
                    std::string nm((const char*)e, 15);
                    while (!nm.empty() && nm.back() == ' ') nm.pop_back();
                    name = Utf8ToW(nm);
                    break;
                }
            }
        }
    }
    closesocket(s);
    return name;
}
static void StartSweep() {
    if (g_sweeping || !g_net.ok) return;
    g_sweeping = true;
    std::thread([]() {
        int p = std::max(g_net.prefix, 22);
        DWORD mask = p >= 32 ? 0xFFFFFFFF : (0xFFFFFFFFu << (32 - p));
        DWORD base = g_net.ip & mask, count = ~mask;
        std::vector<DWORD> ips;
        for (DWORD h = 1; h < count; ++h) ips.push_back(base | h);
        g_sweepTotal = (int)ips.size();
        g_sweepDone = 0;
        std::atomic<size_t> next{ 0 };
        std::vector<std::thread> th;
        for (int t = 0; t < 48; ++t)
            th.emplace_back([&]() {
                for (;;) {
                    size_t i = next++;
                    if (i >= ips.size()) break;
                    ULONG m[2] = {}, len = 6;
                    if (SendARP(htonl(ips[i]), 0, m, &len) == NO_ERROR && len == 6) {
                        SweepHit hit;
                        hit.ip = ips[i];
                        memcpy(hit.mac, m, 6);
                        hit.name = NameOfIp(ips[i]);
                        std::lock_guard<std::mutex> l(g_sweepMx);
                        g_sweepHits.push_back(hit);
                    }
                    g_sweepDone++;
                }
            });
        for (auto& t : th) t.join();
        // marca de fin
        SweepHit end = {};
        std::lock_guard<std::mutex> l(g_sweepMx);
        g_sweepHits.push_back(end);
        g_sweeping = false;
    }).detach();
}
static bool DrainSweep() {   // true = terminó un barrido
    std::vector<SweepHit> hits;
    { std::lock_guard<std::mutex> l(g_sweepMx); hits.swap(g_sweepHits); }
    bool finished = false;
    for (auto& h : hits) {
        if (h.ip == 0) { finished = true; continue; }
        bool hasMac = (h.mac[0] | h.mac[1] | h.mac[2] | h.mac[3] | h.mac[4] | h.mac[5]) != 0;
        if (hasMac) NoteDevice(h.ip, h.mac);
        auto it = g_devs.find(h.ip);
        if (it == g_devs.end()) continue;
        if (!h.name.empty()) it->second.name = h.name;
        it->second.nameTried = true;
    }
    return finished;
}

// ---------------------------------------------------------------------
//  Quién me habla (por IP remota)
// ---------------------------------------------------------------------
struct Peer {
    std::string key;
    int ver = 4;
    uint8_t addr[16] = {};
    std::wstring ip, name;
    bool lan = false;
    uint64_t bIn = 0, bOut = 0, pIn = 0, pOut = 0;
    std::set<std::wstring> procs;
    std::set<uint16_t> lports, rports, inPorts;   // inPorts: puertos míos a los que llegó
    uint32_t inboundSyn = 0, inboundConns = 0, activeConns = 0;
    uint64_t first = 0, last = 0;
    uint64_t secIn = 0, secOut = 0;
    double rateIn = 0, rateOut = 0;
    int hotSecs = 0;
    std::deque<std::pair<uint64_t, uint16_t>> synLog;
    uint64_t lastScan = 0;
};
static std::unordered_map<std::string, Peer> g_peers;
static std::set<uint32_t> g_listenSet;   // (proto << 16) | puerto que escucha

static bool IsMulticastOrBcast(int ver, const uint8_t* a) {
    if (ver == 4) {
        if (a[0] >= 224) return true;
        DWORD ip = BE32(a);
        if (g_net.ok && InLan4(ip) && (ip & ~g_net.mask) == ~g_net.mask) return true;
        if (a[0] == 0 || a[3] == 255) return true;   // difusión de cualquier subred /24
        return false;
    }
    return a[0] == 0xFF;
}
static bool IsLoop(int ver, const uint8_t* a) {
    if (ver == 4) return a[0] == 127;
    static const uint8_t lo[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
    return memcmp(a, lo, 16) == 0;
}
static bool IsLanAddr(int ver, const uint8_t* a) {
    if (ver == 4) return InLan4(BE32(a));
    return (a[0] == 0xFE && (a[1] & 0xC0) == 0x80) || (a[0] & 0xFE) == 0xFC;
}
static const std::set<uint16_t> kBadPorts = { 4444, 1337, 31337, 6666, 6667, 6697, 5555, 12345, 54321, 2323, 9001, 9030, 4782, 7777, 1604, 3460 };
static std::wstring PeerLabel(const Peer& p) {
    std::wstring s = p.ip;
    if (!p.name.empty()) s += L" (" + p.name + L")";
    return s;
}
static Peer& GetPeer(int ver, const uint8_t* a, uint64_t ft) {
    std::string k = AddrKey(ver, a);
    auto it = g_peers.find(k);
    if (it != g_peers.end()) return it->second;
    if (g_peers.size() > 20000) {   // no crecer sin fin: quitar los más viejos
        std::vector<std::pair<uint64_t, std::string>> v;
        for (auto& kv : g_peers) v.push_back({ kv.second.last, kv.first });
        std::sort(v.begin(), v.end());
        for (size_t i = 0; i < v.size() / 3; ++i) g_peers.erase(v[i].second);
    }
    Peer& p = g_peers[k];
    p.key = k;
    p.ver = ver;
    memcpy(p.addr, a, ver == 4 ? 4 : 16);
    p.ip = IpText(ver, a);
    p.lan = IsLanAddr(ver, a);
    p.first = ft;
    return p;
}
// Un paquete capturado (en el hilo de la interfaz)
static void ProcessPacket(const Packet& pk) {
    if (pk.ipver != 4 && pk.ipver != 6) return;
    const uint8_t* r = pk.dir == DIR_OUT ? pk.dst : pk.src;
    uint16_t lp = pk.dir == DIR_OUT ? pk.sport : pk.dport, rp = pk.dir == DIR_OUT ? pk.dport : pk.sport;
    size_t len = pk.data.size();
    // dispositivos de la LAN vistos pasivamente
    if (pk.ipver == 4 && pk.dir == DIR_IN) {
        DWORD s = BE32(pk.src);
        if (InLan4(s) && s != g_net.ip) {
            auto it = g_devs.find(s);
            if (it == g_devs.end()) NoteDevice(s, nullptr);
            else { it->second.last = pk.ft; it->second.online = true; }
        }
    }
    if (IsMulticastOrBcast(pk.ipver, r) || IsLoop(pk.ipver, r) || g_localAddrs.count(AddrKey(pk.ipver, r))) return;
    Peer& p = GetPeer(pk.ipver, r, pk.ft);
    p.last = pk.ft;
    if (pk.dir == DIR_IN) { p.bIn += len; p.pIn++; p.secIn += len; }
    else { p.bOut += len; p.pOut++; p.secOut += len; }
    if (!pk.proc.empty() && pk.proc != L"Inactivo" && p.procs.size() < 12) p.procs.insert(pk.proc);
    if (lp && p.lports.size() < 64) p.lports.insert(lp);
    if (rp && p.rports.size() < 64) p.rports.insert(rp);
    if (pk.ipver == 4) {
        auto it = g_devs.find(BE32(r));
        if (it != g_devs.end()) (pk.dir == DIR_IN ? it->second.bIn : it->second.bOut) += len;
    }
    // ---- intentos de conexión hacia esta PC
    if (pk.dir == DIR_IN && pk.proto == 6 && (pk.tcpFlags & TF_SYN) && !(pk.tcpFlags & TF_ACK)) {
        p.inboundSyn++;
        if (p.inPorts.size() < 256) p.inPorts.insert(lp);
        p.synLog.push_back({ pk.ft, lp });
        while (!p.synLog.empty() && pk.ft - p.synLog.front().first > 20 * FT_SEC) p.synLog.pop_front();
        std::set<uint16_t> distinct;
        for (auto& e : p.synLog) distinct.insert(e.second);
        if (distinct.size() >= 12 && pk.ft - p.lastScan > 300 * FT_SEC) {
            p.lastScan = pk.ft;
            std::wstring ports;
            int n = 0;
            for (uint16_t x : distinct) { if (n++ == 12) { ports += L"…"; break; } ports += std::to_wstring(x) + L" "; }
            RaiseAlert(SEV_HIGH, L"Escaneo", L"¡Te están escaneando los puertos! Desde " + PeerLabel(p),
                       Fmt(L"%d puertos distintos en 20 segundos: ", (int)distinct.size()) + ports + (p.lan ? L"\r\nViene de un equipo DE TU RED." : L"\r\nViene de Internet."),
                       L"scan:" + p.ip, p.ip, L"", 0, 300);
        } else if (distinct.size() < 12) {
            bool open = g_listenSet.count((6u << 16) | lp) != 0;
            if (open)
                RaiseAlert(p.lan ? SEV_MED : SEV_HIGH, L"Entrante", PeerLabel(p) + Fmt(L" intenta conectarse a tu puerto TCP %u", lp),
                           (p.lan ? L"Equipo de tu red local. " : L"Viene de INTERNET (alguien de afuera llega a tu PC). ") + std::wstring(L"El puerto está abierto: ") +
                               (pk.proc.empty() ? L"" : L"lo atiende " + pk.proc + L"."),
                           Fmt(L"in:%s:%u", p.ip.c_str(), lp), p.ip, L"", 0, 1800);
            else
                RaiseAlert(SEV_LOW, L"Entrante", PeerLabel(p) + Fmt(L" tocó tu puerto cerrado TCP %u", lp), L"Nadie escucha ahí: Windows lo rechaza. Si se repite con muchos puertos, es un escaneo.",
                           L"closed:" + p.ip, p.ip, L"", 0, 900);
        }
    }
    // ---- ping hacia esta PC
    if (pk.dir == DIR_IN && ((pk.proto == 1 && pk.data.size() > pk.l4Off && pk.data[pk.l4Off] == 8) || (pk.proto == 58 && pk.data.size() > pk.l4Off && pk.data[pk.l4Off] == 128)))
        RaiseAlert(SEV_LOW, L"Ping", PeerLabel(p) + L" te está haciendo ping", p.lan ? L"Equipo de tu red local (puede ser normal: router, impresora)." : L"Desde Internet.",
                   L"ping:" + p.ip, p.ip, L"", 0, 900);
    // ---- salida a puertos típicos de troyanos / C2
    if (pk.dir == DIR_OUT && pk.proto == 6 && (pk.tcpFlags & TF_SYN) && !(pk.tcpFlags & TF_ACK) && kBadPorts.count(rp))
        RaiseAlert(SEV_HIGH, L"Salida", (pk.proc.empty() ? std::wstring(L"Un programa") : pk.proc) + Fmt(L" se conecta a %s puerto %u (sospechoso)", PeerLabel(p).c_str(), rp),
                   Fmt(L"El puerto %u lo usan mucho los troyanos y programas de control remoto (Metasploit, IRC, Tor…).", rp),
                   Fmt(L"badout:%s:%u", pk.proc.c_str(), rp), p.ip, L"", pk.pid, 1800);
}
// Cada segundo: velocidades por IP y tráfico anormal
static double g_hotLimit = 8.0 * 1024 * 1024;   // bytes/s
static void TickPeers() {
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        for (auto& kv : g_peers)
            if (kv.second.name.empty()) {
                auto it = g_ipName.find(kv.first);
                if (it != g_ipName.end()) kv.second.name = it->second;
            }
    }
    for (auto& kv : g_peers) {
        Peer& q = kv.second;
        if (q.ver == 4 && q.lan && q.name.empty()) {
            auto d = g_devs.find(BE32(q.addr));
            if (d != g_devs.end()) q.name = !d->second.name.empty() ? d->second.name : d->second.gateway ? L"router" : d->second.vendor;
        }
    }
    for (auto& kv : g_peers) {
        Peer& p = kv.second;
        p.rateIn = (double)p.secIn;
        p.rateOut = (double)p.secOut;
        p.secIn = p.secOut = 0;
        if (std::max(p.rateIn, p.rateOut) > g_hotLimit) {
            if (++p.hotSecs == 4)
                RaiseAlert(SEV_MED, L"Tráfico", L"Tráfico muy alto con " + PeerLabel(p),
                           L"▼ " + FormatRate(p.rateIn) + L"   ▲ " + FormatRate(p.rateOut) + (p.procs.empty() ? L"" : L"   ·   programas: " + *p.procs.begin()) +
                               (p.rateOut > p.rateIn ? L"\r\nEstás ENVIANDO mucho: revisa qué programa sube datos." : L""),
                           L"hot:" + p.ip, p.ip, L"", 0, 600);
        } else p.hotSecs = 0;
    }
}

// ---------------------------------------------------------------------
//  Conexiones TCP activas (funciona sin administrador)
// ---------------------------------------------------------------------
struct Conn { int ver; uint8_t l[16], r[16]; uint16_t lp, rp; DWORD state, pid; std::wstring proc; bool inbound; };
static std::vector<Conn> g_conns;
static std::unordered_map<DWORD, std::pair<std::wstring, std::wstring>> g_pidPath;   // pid -> (nombre, ruta)
static std::pair<std::wstring, std::wstring> PidInfo(DWORD pid) {
    if (pid == 0) return { L"Inactivo", L"" };
    if (pid == 4) return { L"System", L"" };
    auto it = g_pidPath.find(pid);
    if (it != g_pidPath.end()) return it->second;
    std::wstring path = ProcessPathOf(pid);
    auto v = std::make_pair(path.empty() ? Fmt(L"PID %lu", pid) : FileNameOf(path), path);
    g_pidPath[pid] = v;
    return v;
}
static void RefreshConns() {
    std::vector<Conn> out;
    for (int fam : { AF_INET, AF_INET6 }) {
        DWORD sz = 0;
        GetExtendedTcpTable(nullptr, &sz, FALSE, fam, TCP_TABLE_OWNER_PID_ALL, 0);
        std::vector<uint8_t> b(sz + 8192);
        sz = (DWORD)b.size();
        if (GetExtendedTcpTable(b.data(), &sz, FALSE, fam, TCP_TABLE_OWNER_PID_ALL, 0) != NO_ERROR) continue;
        if (fam == AF_INET) {
            auto* t = (MIB_TCPTABLE_OWNER_PID*)b.data();
            for (DWORD i = 0; i < t->dwNumEntries; ++i) {
                auto& e = t->table[i];
                if (e.dwState == MIB_TCP_STATE_LISTEN) continue;
                Conn c = {};
                c.ver = 4;
                memcpy(c.l, &e.dwLocalAddr, 4);
                memcpy(c.r, &e.dwRemoteAddr, 4);
                c.lp = ntohs((u_short)e.dwLocalPort);
                c.rp = ntohs((u_short)e.dwRemotePort);
                c.state = e.dwState;
                c.pid = e.dwOwningPid;
                out.push_back(c);
            }
        } else {
            auto* t = (MIB_TCP6TABLE_OWNER_PID*)b.data();
            for (DWORD i = 0; i < t->dwNumEntries; ++i) {
                auto& e = t->table[i];
                if (e.dwState == MIB_TCP_STATE_LISTEN) continue;
                Conn c = {};
                c.ver = 6;
                memcpy(c.l, e.ucLocalAddr, 16);
                memcpy(c.r, e.ucRemoteAddr, 16);
                c.lp = ntohs((u_short)e.dwLocalPort);
                c.rp = ntohs((u_short)e.dwRemotePort);
                c.state = e.dwState;
                c.pid = e.dwOwningPid;
                out.push_back(c);
            }
        }
    }
    uint64_t now = NowFt();
    for (auto& kv : g_peers) kv.second.activeConns = 0;
    for (auto& c : out) {
        c.proc = PidInfo(c.pid).first;
        c.inbound = g_listenSet.count((6u << 16) | c.lp) != 0 && c.rp >= 1024;
        if (IsLoop(c.ver, c.r) || g_localAddrs.count(AddrKey(c.ver, c.r))) continue;
        bool zero = true;
        for (int i = 0; i < (c.ver == 4 ? 4 : 16); ++i) if (c.r[i]) zero = false;
        if (zero) continue;
        Peer& p = GetPeer(c.ver, c.r, now);
        if (c.state == MIB_TCP_STATE_ESTAB) { p.activeConns++; p.last = now; }
        if (c.proc != L"Inactivo" && p.procs.size() < 12) p.procs.insert(c.proc);
        if (p.rports.size() < 64) p.rports.insert(c.rp);
        if (c.inbound && c.state == MIB_TCP_STATE_ESTAB) {
            if (p.inPorts.insert(c.lp).second) p.inboundConns++;
            RaiseAlert(p.lan ? SEV_MED : SEV_HIGH, L"Entrante", PeerLabel(p) + Fmt(L" está CONECTADO a tu puerto TCP %u (%s)", c.lp, c.proc.c_str()),
                       p.lan ? L"Un equipo de tu red local usa un servicio de esta PC." : L"Alguien desde INTERNET está conectado a un servicio de tu PC.",
                       Fmt(L"in:%s:%u", p.ip.c_str(), c.lp), p.ip, PidInfo(c.pid).second, c.pid, 1800);
        }
    }
    g_conns.swap(out);
}

// ---------------------------------------------------------------------
//  Puertos que escuchan en esta PC
// ---------------------------------------------------------------------
struct Listen { int proto = 6; uint16_t port = 0; std::wstring addr; bool exposed = false; DWORD pid = 0; std::wstring proc, path; uint64_t since = 0; bool isNew = false; bool seen = false; };
static std::map<std::wstring, Listen> g_listens;
static bool g_portBaseline = true;
static const wchar_t* PortService(int proto, uint16_t p) {
    if (proto == 17) {
        switch (p) { case 53: return L"DNS"; case 67: case 68: return L"DHCP"; case 123: return L"NTP"; case 137: return L"NetBIOS"; case 138: return L"NetBIOS"; case 161: return L"SNMP"; case 500: return L"IPsec"; case 1900: return L"SSDP/UPnP"; case 3702: return L"WS-Discovery"; case 5353: return L"mDNS"; case 5355: return L"LLMNR"; case 4500: return L"IPsec NAT"; }
        return L"";
    }
    switch (p) {
    case 21: return L"FTP"; case 22: return L"SSH"; case 23: return L"Telnet"; case 25: return L"SMTP"; case 53: return L"DNS"; case 80: return L"HTTP";
    case 135: return L"RPC de Windows"; case 139: return L"NetBIOS (compartir)"; case 443: return L"HTTPS"; case 445: return L"SMB (carpetas compartidas)";
    case 1433: return L"SQL Server"; case 2869: return L"UPnP"; case 3306: return L"MySQL"; case 3389: return L"Escritorio remoto (RDP)"; case 5040: return L"Servicio de Windows";
    case 5357: return L"WSD (descubrimiento)"; case 5432: return L"PostgreSQL"; case 5900: return L"VNC"; case 5985: return L"WinRM"; case 7680: return L"Optimización de entrega";
    case 8080: return L"HTTP alterno"; case 8443: return L"HTTPS alterno"; case 902: case 912: return L"VMware"; case 27017: return L"MongoDB"; case 6379: return L"Redis";
    case 4444: return L"¡Metasploit / troyano!"; case 1337: case 31337: return L"¡puerta trasera típica!"; case 5555: return L"ADB / troyano"; case 6667: return L"IRC (bots)";
    }
    if (p >= 49664 && p <= 49700) return L"RPC dinámico de Windows";
    return L"";
}
static void RefreshListens() {
    std::map<std::wstring, Listen> now;
    uint64_t t = NowFt();
    auto add = [&](int proto, int ver, const uint8_t* addr, uint16_t port, DWORD pid) {
        Listen l;
        l.proto = proto;
        l.port = port;
        l.addr = IpText(ver, addr);
        bool any = true;
        for (int i = 0; i < (ver == 4 ? 4 : 16); ++i) if (addr[i]) any = false;
        l.exposed = !IsLoop(ver, addr);
        if (any) l.addr = ver == 4 ? L"0.0.0.0 (todas)" : L":: (todas)";
        l.pid = pid;
        auto pi = PidInfo(pid);
        l.proc = pi.first;
        l.path = pi.second;
        std::wstring key = Fmt(L"%s/%u/%s/%lu", proto == 6 ? L"TCP" : L"UDP", port, l.addr.c_str(), pid);
        now[key] = l;
    };
    for (int fam : { AF_INET, AF_INET6 }) {
        DWORD sz = 0;
        GetExtendedTcpTable(nullptr, &sz, FALSE, fam, TCP_TABLE_OWNER_PID_LISTENER, 0);
        std::vector<uint8_t> b(sz + 4096);
        sz = (DWORD)b.size();
        if (GetExtendedTcpTable(b.data(), &sz, FALSE, fam, TCP_TABLE_OWNER_PID_LISTENER, 0) == NO_ERROR) {
            if (fam == AF_INET) { auto* tb = (MIB_TCPTABLE_OWNER_PID*)b.data(); for (DWORD i = 0; i < tb->dwNumEntries; ++i) add(6, 4, (uint8_t*)&tb->table[i].dwLocalAddr, ntohs((u_short)tb->table[i].dwLocalPort), tb->table[i].dwOwningPid); }
            else { auto* tb = (MIB_TCP6TABLE_OWNER_PID*)b.data(); for (DWORD i = 0; i < tb->dwNumEntries; ++i) add(6, 6, tb->table[i].ucLocalAddr, ntohs((u_short)tb->table[i].dwLocalPort), tb->table[i].dwOwningPid); }
        }
        sz = 0;
        GetExtendedUdpTable(nullptr, &sz, FALSE, fam, UDP_TABLE_OWNER_PID, 0);
        std::vector<uint8_t> u(sz + 4096);
        sz = (DWORD)u.size();
        if (GetExtendedUdpTable(u.data(), &sz, FALSE, fam, UDP_TABLE_OWNER_PID, 0) == NO_ERROR) {
            if (fam == AF_INET) { auto* tb = (MIB_UDPTABLE_OWNER_PID*)u.data(); for (DWORD i = 0; i < tb->dwNumEntries; ++i) { uint16_t p = ntohs((u_short)tb->table[i].dwLocalPort); if (p < 49152) add(17, 4, (uint8_t*)&tb->table[i].dwLocalAddr, p, tb->table[i].dwOwningPid); } }
            else { auto* tb = (MIB_UDP6TABLE_OWNER_PID*)u.data(); for (DWORD i = 0; i < tb->dwNumEntries; ++i) { uint16_t p = ntohs((u_short)tb->table[i].dwLocalPort); if (p < 49152) add(17, 6, tb->table[i].ucLocalAddr, p, tb->table[i].dwOwningPid); } }
        }
    }
    std::set<uint32_t> set;
    for (auto& kv : now) {
        Listen& l = kv.second;
        set.insert(((uint32_t)l.proto << 16) | l.port);
        auto old = g_listens.find(kv.first);
        if (old != g_listens.end()) { l.since = old->second.since; l.isNew = old->second.isNew; continue; }
        l.since = t;
        if (g_portBaseline) continue;
        l.isNew = true;
        // ¿qué tan grave?
        SigInfo sg = SigOf(l.path);
        bool bad = kBadPorts.count(l.port) != 0;
        bool winDyn = l.proto == 6 && l.port >= 49152 && sg.state == 1;
        int sev = bad ? SEV_HIGH : !l.exposed ? SEV_LOW : (sg.state == 0 ? SEV_HIGH : winDyn ? SEV_INFO : SEV_MED);
        if (l.proto == 17 && sev == SEV_MED) sev = SEV_LOW;
        std::wstring svc = PortService(l.proto, l.port);
        std::wstring det = (l.exposed ? L"Escucha en " + l.addr + L": otros equipos " + (l.addr.find(L"todas") != std::wstring::npos ? L"de la red pueden conectarse." : L"pueden llegar.")
                                      : L"Solo escucha dentro de esta PC (127.0.0.1): no es accesible desde afuera.") +
                           L"\r\nPrograma: " + l.proc + (l.path.empty() ? L"" : L"  ·  " + l.path) +
                           (sg.state == 1 ? L"\r\nFirmado por: " + sg.signer : sg.state == 0 ? L"\r\n⚠ El programa NO está firmado." : L"") + (svc.empty() ? L"" : L"\r\nServicio típico: " + svc);
        RaiseAlert(sev, L"Puerto", Fmt(L"%s abrió el puerto %s %u", l.proc.c_str(), l.proto == 6 ? L"TCP" : L"UDP", l.port) + (bad ? L"  ¡PUERTO DE TROYANO!" : L""), det,
                   Fmt(L"port:%s/%u", l.proto == 6 ? L"TCP" : L"UDP", l.port) + L":" + Lower(l.proc), L"", l.path, l.pid, 3600);
    }
    if (!g_portBaseline)
        for (auto& kv : g_listens)
            if (!now.count(kv.first) && kv.second.exposed && kv.second.proto == 6 && kv.second.port < 49152)
                RaiseAlert(SEV_INFO, L"Puerto", Fmt(L"Se cerró el puerto TCP %u (%s)", kv.second.port, kv.second.proc.c_str()), L"", Fmt(L"portclose:%u", kv.second.port), L"", kv.second.path, 0, 600);
    g_listens.swap(now);
    g_listenSet.swap(set);
    g_portBaseline = false;
}

// ---------------------------------------------------------------------
//  Procesos: nuevos y "raros"
// ---------------------------------------------------------------------
struct ProcInfo {
    DWORD pid = 0, ppid = 0;
    std::wstring name, path, cmd, parent, signer, reasons;
    int sig = -1, score = 0;
    uint64_t start = 0, seen = 0, gone = 0;
    bool analyzed = false, baseline = false, alive = true;
};
static std::map<DWORD, ProcInfo> g_procs;
static bool g_procBaseline = true;
// trabajo para el hilo analizador
static std::mutex g_paMx;
static std::condition_variable g_paCv;
static std::deque<ProcInfo> g_paIn, g_paOut;

typedef LONG(NTAPI* PFN_NtQIP)(HANDLE, ULONG, PVOID, ULONG, PULONG);
static std::wstring CommandLineOf(HANDLE h) {
    static auto q = (PFN_NtQIP)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
    if (!q) return L"";
    ULONG need = 0;
    std::vector<uint8_t> b(4096);
    LONG st = q(h, 60, b.data(), (ULONG)b.size(), &need);   // ProcessCommandLineInformation
    if (st != 0 && need > b.size() && need < (1u << 20)) { b.resize(need); st = q(h, 60, b.data(), (ULONG)b.size(), &need); }
    if (st != 0) return L"";
    struct US { USHORT Length, MaximumLength; PWSTR Buffer; };
    US* u = (US*)b.data();
    if (!u->Buffer || !u->Length) return L"";
    return std::wstring(u->Buffer, u->Length / 2);
}
static int EditDistance(const std::wstring& a, const std::wstring& b) {
    std::vector<int> d(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) d[j] = (int)j;
    for (size_t i = 1; i <= a.size(); ++i) {
        int prev = d[0];
        d[0] = (int)i;
        for (size_t j = 1; j <= b.size(); ++j) {
            int t = d[j];
            d[j] = std::min({ d[j] + 1, d[j - 1] + 1, prev + (a[i - 1] == b[j - 1] ? 0 : 1) });
            prev = t;
        }
    }
    return d[b.size()];
}
static bool IsSwap(const std::wstring& a, const std::wstring& b) {   // dos letras vecinas cambiadas: scvhost / svchost
    if (a.size() != b.size()) return false;
    int diff = 0; size_t first = 0;
    for (size_t i = 0; i < a.size(); ++i) if (a[i] != b[i]) { if (!diff) first = i; ++diff; }
    return diff == 2 && first + 1 < a.size() && a[first] == b[first + 1] && a[first + 1] == b[first];
}
// Decodifica el -EncodedCommand de PowerShell (base64 de UTF-16)
static std::wstring DecodePsCommand(const std::wstring& cmdLower, const std::wstring& cmd) {
    size_t p = std::wstring::npos;
    for (const wchar_t* k : { L" -encodedcommand ", L" -enc ", L" -ec ", L" -e " }) { p = cmdLower.find(k); if (p != std::wstring::npos) { p += wcslen(k); break; } }
    if (p == std::wstring::npos) return L"";
    while (p < cmd.size() && cmd[p] == L' ') ++p;
    std::string b64;
    while (p < cmd.size() && cmd[p] != L' ' && cmd[p] != L'"') b64 += (char)cmd[p++];
    DWORD n = 0;
    if (!CryptStringToBinaryA(b64.c_str(), (DWORD)b64.size(), CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr) || n < 2) return L"";
    std::vector<BYTE> raw(n);
    if (!CryptStringToBinaryA(b64.c_str(), (DWORD)b64.size(), CRYPT_STRING_BASE64, raw.data(), &n, nullptr, nullptr)) return L"";
    return std::wstring((const wchar_t*)raw.data(), n / 2);
}
static const wchar_t* kSysNames[] = { L"svchost.exe", L"lsass.exe", L"csrss.exe", L"winlogon.exe", L"services.exe", L"smss.exe", L"explorer.exe", L"spoolsv.exe",
                                      L"taskhostw.exe", L"rundll32.exe", L"dllhost.exe", L"conhost.exe", L"wininit.exe", L"ctfmon.exe", L"lsm.exe", L"taskmgr.exe",
                                      L"searchindexer.exe", L"runtimebroker.exe", L"sihost.exe", L"fontdrvhost.exe", L"dwm.exe", L"winword.exe", L"chrome.exe", L"msedge.exe" };
static void Analyze(ProcInfo& p) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid);
    if (h) {
        wchar_t buf[MAX_PATH * 2];
        DWORD n = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(h, 0, buf, &n)) p.path = buf;
        p.cmd = CommandLineOf(h);
        FILETIME c, e, k, u;
        if (GetProcessTimes(h, &c, &e, &k, &u)) p.start = ((uint64_t)c.dwHighDateTime << 32) | c.dwLowDateTime;
        CloseHandle(h);
    }
    p.analyzed = true;
    std::wstring name = Lower(p.name), path = Lower(p.path), cmd = Lower(p.cmd), parent = Lower(p.parent);
    if (p.pid <= 4 || name == L"system" || name == L"registry" || name == L"memory compression" || name == L"secure system") return;
    std::wstring win = Lower(WinDir());
    std::vector<std::wstring> why;
    int score = 0;
    auto add = [&](int s, const std::wstring& w) { score += s; why.push_back(w); };
    SigInfo sg = SigOf(p.path);
    p.sig = sg.state;
    p.signer = sg.signer;
    if (sg.state == 0) add(2, L"sin firma digital");
    // ruta
    if (!path.empty()) {
        std::wstring tmp = Lower(ExpandEnv(L"%TEMP%")), up = Lower(ExpandEnv(L"%USERPROFILE%"));
        if (path.find(L"\\temp\\") != std::wstring::npos || (!tmp.empty() && path.rfind(tmp, 0) == 0)) add(sg.state == 1 ? 1 : 3, L"corre desde una carpeta temporal");
        else if (path.find(L"\\downloads\\") != std::wstring::npos || path.find(L"\\descargas\\") != std::wstring::npos) add(sg.state == 1 ? 0 : 1, L"corre desde Descargas");
        else if (path.find(L"\\users\\public\\") != std::wstring::npos) add(3, L"corre desde la carpeta Pública");
        else if (path.find(L"$recycle.bin") != std::wstring::npos) add(5, L"corre desde la PAPELERA");
        else if (path.find(L"\\appdata\\roaming\\") != std::wstring::npos && sg.state == 0) add(1, L"sin firma en AppData\\Roaming");
        else if (path.rfind(L"c:\\programdata\\", 0) == 0 && std::count(path.begin(), path.end(), L'\\') <= 2) add(2, L"suelto en la raíz de ProgramData");
    }
    // se hace pasar por un programa del sistema
    for (const wchar_t* sn : kSysNames) {
        std::wstring s = sn;
        bool sys = s != L"winword.exe" && s != L"chrome.exe" && s != L"msedge.exe";
        if (name == s && sys && !path.empty()) {
            bool okPath = path.rfind(win + L"\\system32\\", 0) == 0 || path.rfind(win + L"\\syswow64\\", 0) == 0 || path == win + L"\\explorer.exe" || path.rfind(win + L"\\winsxs\\", 0) == 0 ||
                          path.rfind(win + L"\\systemapps\\", 0) == 0;
            if (!okPath) add(6, L"se llama como un programa de Windows (" + s + L") pero NO está en System32");
        } else if (name != s && name.size() >= 6 && (EditDistance(name, s) == 1 || IsSwap(name, s)) && name.find(L"64") == std::wstring::npos) {
            add(4, L"nombre parecido a " + s + L" (imitación)");
        }
    }
    // doble extensión
    for (const wchar_t* e : { L".pdf.exe", L".doc.exe", L".docx.exe", L".jpg.exe", L".png.exe", L".txt.exe", L".mp4.exe", L".xls.exe", L".zip.exe", L".pdf.scr", L".jpg.scr" })
        if (name.size() > wcslen(e) && name.compare(name.size() - wcslen(e), wcslen(e), e) == 0) add(5, L"doble extensión (engaña: parece documento)");
    if (name.size() > 4 && (name.compare(name.size() - 4, 4, L".scr") == 0 || name.compare(name.size() - 4, 4, L".pif") == 0)) add(3, L"extensión .scr/.pif (típica de malware)");
    // comandos peligrosos
    auto has = [&](const wchar_t* s) { return cmd.find(s) != std::wstring::npos; };
    bool ps = name == L"powershell.exe" || name == L"pwsh.exe";
    if (ps && (has(L" -enc") || has(L" -e ") || has(L" -ec ") || has(L"-encodedcommand"))) {
        std::wstring dec = Lower(DecodePsCommand(cmd, p.cmd));
        auto dh = [&](const wchar_t* s) { return dec.find(s) != std::wstring::npos; };
        bool download = dh(L"downloadstring") || dh(L"downloadfile") || dh(L"downloaddata") || dh(L"net.webclient") || dh(L"invoke-webrequest") || dh(L"iwr ") ||
                        dh(L"invoke-restmethod") || dh(L"start-bitstransfer");
        bool iex = dh(L"iex ") || dh(L"iex(") || dh(L"|iex") || dh(L"| iex") || dh(L"invoke-expression");
        bool inject = dh(L"virtualalloc") || dh(L"[reflection.assembly]::load") || dh(L"amsiutils") || dh(L"amsiinitfailed") || dh(L"createthread");
        bool evil = download || inject || (iex && (dh(L"http") || dh(L"frombase64")));
        if (dec.empty()) add(4, L"PowerShell con comando oculto (codificado)");
        else if (evil) add(5, L"PowerShell con comando oculto que DESCARGA o EJECUTA c\u00f3digo: " + dec.substr(0, 120));
        else add(1, L"PowerShell con comando codificado (se decodific\u00f3 y no tiene nada peligroso)");
    }
    if (ps && (has(L"-w hidden") || has(L"-windowstyle hidden") || has(L"-w 1 "))) add(3, L"PowerShell con ventana oculta");
    if (ps && (has(L"downloadstring") || has(L"downloadfile") || has(L"invoke-webrequest") || has(L"iwr ") || has(L"net.webclient") || has(L"start-bitstransfer")) && (has(L"iex") || has(L"invoke-expression") || has(L"http")))
        add(4, L"PowerShell descargando de Internet");
    if (ps && has(L"frombase64string")) add(2, L"PowerShell decodificando base64");
    if (name == L"mshta.exe" && (has(L"http") || has(L"javascript:") || has(L"vbscript:"))) add(5, L"mshta ejecutando código remoto");
    if (name == L"rundll32.exe" && (has(L"javascript:") || has(L"http") || has(L"\\temp\\") || has(L"\\appdata\\"))) add(4, L"rundll32 cargando algo raro");
    if (name == L"regsvr32.exe" && (has(L"/i:http") || has(L"scrobj"))) add(5, L"regsvr32 ejecutando un script remoto (Squiblydoo)");
    if (name == L"certutil.exe" && (has(L"-urlcache") || has(L"-decode") || has(L"/urlcache"))) add(5, L"certutil descargando/decodificando archivos");
    if (name == L"bitsadmin.exe" && has(L"/transfer")) add(3, L"bitsadmin descargando archivos");
    if ((name == L"wscript.exe" || name == L"cscript.exe") && (has(L"\\temp\\") || has(L"\\downloads\\") || has(L"\\appdata\\") || has(L".js") || has(L".vbe") || has(L".jse"))) add(3, L"script de Windows (.js/.vbs) desde carpeta de usuario");
    if (name == L"vssadmin.exe" && has(L"delete") && has(L"shadow")) add(7, L"¡BORRA las copias de seguridad de Windows! (típico de ransomware)");
    if (name == L"wmic.exe" && has(L"shadowcopy") && has(L"delete")) add(7, L"¡BORRA las copias de seguridad de Windows! (típico de ransomware)");
    if (name == L"bcdedit.exe" && (has(L"recoveryenabled no") || has(L"ignoreallfailures"))) add(6, L"desactiva la recuperación de Windows (ransomware)");
    if (name == L"wbadmin.exe" && has(L"delete")) add(6, L"borra copias de seguridad");
    if (name == L"net.exe" || name == L"net1.exe") { if (has(L"user") && has(L"/add")) add(4, L"crea un usuario nuevo"); if (has(L"localgroup") && has(L"administra") && has(L"/add")) add(5, L"agrega un usuario a Administradores"); }
    if (name == L"reg.exe" && has(L"add") && has(L"\\run")) add(3, L"se agrega al inicio de Windows (Run)");
    if (name == L"schtasks.exe" && has(L"/create")) add(2, L"crea una tarea programada");
    if (name == L"netsh.exe" && (has(L"firewall") || has(L"advfirewall")) && (has(L"disable") || has(L"state off") || has(L"add rule"))) add(3, L"cambia el firewall");
    if (has(L"set-mppreference") && (has(L"disablerealtimemonitoring") || has(L"exclusionpath"))) add(5, L"intenta apagar o esquivar Windows Defender");
    if (name == L"cmd.exe" && (has(L"powershell") && (has(L"-enc") || has(L"hidden")))) add(2, L"cmd lanzando PowerShell oculto");
    // padre raro: Office o lector de PDF lanzando consolas
    bool office = parent == L"winword.exe" || parent == L"excel.exe" || parent == L"powerpnt.exe" || parent == L"outlook.exe" || parent == L"acrord32.exe" || parent == L"msaccess.exe";
    bool shell = name == L"cmd.exe" || ps || name == L"wscript.exe" || name == L"cscript.exe" || name == L"mshta.exe" || name == L"rundll32.exe" || name == L"regsvr32.exe" || name == L"certutil.exe";
    if (office && shell) add(5, p.parent + L" (Office/PDF) abrió " + p.name + L": típico de documentos con macros maliciosas");
    if ((parent == L"wscript.exe" || parent == L"mshta.exe") && shell) add(2, p.parent + L" abrió " + p.name);
    // nombre al azar (ej. "xkqzvbn.exe") y sin firma
    if (sg.state == 0 && name.size() >= 10) {
        int cons = 0, maxCons = 0, digits = 0;
        for (wchar_t c : name.substr(0, name.size() - 4)) {
            if (c >= L'0' && c <= L'9') ++digits;
            if (wcschr(L"bcdfghjklmnpqrstvwxz", c)) { if (++cons > maxCons) maxCons = cons; } else cons = 0;
        }
        if (maxCons >= 5 || digits >= 6) add(1, L"nombre que parece al azar");
    }
    p.score = score;
    for (size_t i = 0; i < why.size(); ++i) p.reasons += (i ? L"; " : L"") + why[i];
}
static void StartAnalyzer() {
    std::thread([]() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (;;) {
            ProcInfo p;
            {
                std::unique_lock<std::mutex> l(g_paMx);
                g_paCv.wait(l, [] { return !g_paIn.empty(); });
                p = std::move(g_paIn.front());
                g_paIn.pop_front();
            }
            Analyze(p);
            std::lock_guard<std::mutex> l(g_paMx);
            g_paOut.push_back(std::move(p));
        }
    }).detach();
}
static void SnapshotProcs() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe = { sizeof(pe) };
    std::set<DWORD> alive;
    std::unordered_map<DWORD, std::wstring> names;
    std::vector<PROCESSENTRY32W> all;
    if (Process32FirstW(s, &pe)) do { all.push_back(pe); names[pe.th32ProcessID] = pe.szExeFile; } while (Process32NextW(s, &pe));
    CloseHandle(s);
    uint64_t now = NowFt();
    std::vector<ProcInfo> jobs;
    for (auto& e : all) {
        alive.insert(e.th32ProcessID);
        auto it = g_procs.find(e.th32ProcessID);
        if (it != g_procs.end() && EqualsI(it->second.name, e.szExeFile)) { it->second.alive = true; continue; }
        ProcInfo p;
        p.pid = e.th32ProcessID;
        p.ppid = e.th32ParentProcessID;
        p.name = e.szExeFile;
        auto pn = names.find(p.ppid);
        if (pn != names.end()) p.parent = pn->second;
        p.seen = now;
        p.baseline = g_procBaseline;
        g_procs[p.pid] = p;
        g_pidPath.erase(p.pid);   // el PID pudo reutilizarse
        jobs.push_back(p);
    }
    for (auto it = g_procs.begin(); it != g_procs.end();) {
        if (!alive.count(it->first)) {
            if (it->second.alive) { it->second.alive = false; it->second.gone = now; }
            // los sospechosos se quedan 10 min en la lista; el resto se va
            if (now - it->second.gone > (it->second.score >= 3 ? 600 : 5) * FT_SEC) { it = g_procs.erase(it); continue; }
        }
        ++it;
    }
    if (!jobs.empty()) {
        std::lock_guard<std::mutex> l(g_paMx);
        for (auto& j : jobs) g_paIn.push_back(std::move(j));
        g_paCv.notify_one();
    }
    g_procBaseline = false;
}
static int g_procAlertMin = 3;   // puntaje desde el que avisa
static void DrainAnalyzer() {
    std::deque<ProcInfo> out;
    { std::lock_guard<std::mutex> l(g_paMx); out.swap(g_paOut); }
    for (auto& p : out) {
        auto it = g_procs.find(p.pid);
        if (it == g_procs.end() || !EqualsI(it->second.name, p.name)) { if (p.score < 3) continue; p.alive = false; p.gone = NowFt(); g_procs[p.pid] = p; it = g_procs.find(p.pid); }
        else { bool alive = it->second.alive; uint64_t gone = it->second.gone; it->second = p; it->second.alive = alive; it->second.gone = gone; }
        if (p.score < g_procAlertMin) continue;
        if (p.baseline && p.score < 5) continue;   // ya estaba corriendo al abrir: solo lo grave
        int sev = p.score >= 6 ? SEV_HIGH : p.score >= 4 ? SEV_MED : SEV_LOW;
        RaiseAlert(sev, L"Proceso", (p.baseline ? L"Proceso sospechoso ya corriendo: " : L"Se abrió un proceso raro: ") + p.name + Fmt(L" (PID %lu)", p.pid),
                   L"Motivos: " + p.reasons + L"\r\nRuta: " + (p.path.empty() ? L"(no se pudo leer)" : p.path) + (p.cmd.empty() ? L"" : L"\r\nComando: " + p.cmd.substr(0, 600)) +
                       (p.parent.empty() ? L"" : L"\r\nLo abrió: " + p.parent) + (p.sig == 1 ? L"\r\nFirmado por: " + p.signer : L""),
                   L"proc:" + Lower(p.path.empty() ? p.name : p.path) + L"|" + p.reasons.substr(0, 60), L"", p.path, p.pid, 1800);
    }
}

// ---------------------------------------------------------------------
//  Tráfico total de la interfaz (funciona sin administrador)
// ---------------------------------------------------------------------
static uint64_t g_ifIn = 0, g_ifOut = 0;
static bool g_ifOk = false;
static void ReadIfCounters() {
    if (!g_net.ok) return;
    MIB_IF_ROW2 r = {};
    r.InterfaceIndex = g_net.ifIndex;
    if (GetIfEntry2(&r) == NO_ERROR) { g_ifIn = r.InOctets; g_ifOut = r.OutOctets; g_ifOk = true; }
}

// ---------------------------------------------------------------------
//  Motor: se llama cada 500 ms desde la interfaz (o la prueba sin ventana)
// ---------------------------------------------------------------------
static std::atomic<bool> g_capOn{ false };
static int g_capSockets = 0;
static std::wstring g_capErr;
static uint64_t g_tick = 0;
static std::deque<double> g_hIn(90, 0.0), g_hOut(90, 0.0);
static uint64_t g_lastIfIn = 0, g_lastIfOut = 0;
static double g_rIn = 0, g_rOut = 0;
static uint64_t g_started = 0;
static bool g_paused = false;

static void EngineInit() {
    g_started = NowFt();
    LoadIgnore();
    LoadKnown();
    LoadOuiFile();
    DetectLocalNet();
    LoadInterfaces();
    g_quiet = true;
    RefreshListens();
    RefreshConns();
    ReadArpTable();
    if (g_net.ok) { BYTE m[6]; memcpy(m, g_net.mac, 6); NoteDevice(g_net.ip, m); }
    StartAnalyzer();
    SnapshotProcs();
    g_quiet = false;
    StartSweep();
    ReadIfCounters();
    g_lastIfIn = g_ifIn;
    g_lastIfOut = g_ifOut;
}
static bool StartCap() {
    if (g_capOn) return true;
    g_capErr.clear();
    g_capSockets = StartCapture(-1, g_capErr);
    g_capOn = g_capSockets > 0;
    return g_capOn;
}
static void StopCap() { if (g_capOn) { StopCapture(); g_capOn = false; } }
static void DrainPackets() {
    std::vector<Packet*> pk;
    {
        std::lock_guard<std::mutex> l(g_dataMx);
        pk.swap(g_pending);
        if (g_flows.size() > 20000) g_flows.clear();
    }
    for (Packet* p : pk) { if (!g_paused) ProcessPacket(*p); delete p; }
}
static void EngineTick() {
    ++g_tick;
    DrainPackets();
    if (g_paused) return;
    DrainAnalyzer();
    bool sweepEnded = DrainSweep();
    if (sweepEnded && g_firstRun) {
        int n = 0;
        for (auto& kv : g_devs) if (kv.second.hasMac) ++n;
        RaiseAlert(SEV_INFO, L"Dispositivo", Fmt(L"Primera vez: se registraron %d dispositivos de tu red como conocidos", n),
                   L"A partir de ahora, cualquier equipo que no esté en esta lista te avisa como NUEVO.", L"firstrun", L"", L"", 0, 999999);
        g_firstRun = false;
    }
    if (sweepEnded) g_devBaseline = false;
    if (g_tick % 2 == 0) {   // cada segundo
        SnapshotProcs();
        TickPeers();
        ReadIfCounters();
        g_rIn = (double)(g_ifIn - std::min(g_ifIn, g_lastIfIn));
        g_rOut = (double)(g_ifOut - std::min(g_ifOut, g_lastIfOut));
        g_lastIfIn = g_ifIn;
        g_lastIfOut = g_ifOut;
        g_hIn.pop_front(); g_hIn.push_back(g_rIn);
        g_hOut.pop_front(); g_hOut.push_back(g_rOut);
    }
    if (g_tick % 4 == 0) { RefreshListens(); RefreshConns(); }
    if (g_tick % 10 == 0) {
        ReadArpTable();
        uint64_t now = NowFt();
        for (auto& kv : g_devs) {
            Device& d = kv.second;
            if (d.self) { d.online = true; d.last = now; continue; }
            if (d.online && now - d.last > 300 * FT_SEC) d.online = false;
        }
    }
    if (g_tick % 120 == 0) StartSweep();                     // barrido cada minuto
    if (g_tick % 120 == 60) { g_pidPath.clear(); DetectLocalNet(); }
    if (g_tick % 20 == 0) {   // nombres de los dispositivos (de a uno, en otro hilo)
        for (auto& kv : g_devs)
            if (!kv.second.nameTried && !kv.second.self) {
                kv.second.nameTried = true;
                DWORD ip = kv.first;
                std::thread([ip]() {
                    std::wstring n = NameOfIp(ip);
                    if (n.empty()) return;
                    SweepHit h = {};
                    h.ip = ip;
                    h.name = n;
                    std::lock_guard<std::mutex> l(g_sweepMx);
                    g_sweepHits.push_back(h);
                }).detach();
                break;
            }
    }
}
