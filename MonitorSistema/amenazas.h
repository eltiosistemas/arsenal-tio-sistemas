// =====================================================================
//  amenazas.h - Búsqueda BÁSICA de sospechas (BuscarAmenazas.ps1)
//  NO borra ni modifica nada: solo reporta cosas que conviene revisar.
//   1) Windows Defender / antivirus y amenazas recientes
//   2) Procesos raros (rutas sospechosas, sin firma, nombres que imitan
//      a Windows, PowerShell con comandos ocultos)
//   3) Conexiones (sin firma, puertos de malware, lista negra abuse.ch)
//   4) Autoarranque: Run/RunOnce, Winlogon, carpeta Inicio, tareas
//      programadas, servicios y archivo hosts
//   5) VirusTotal: huella SHA256 de los archivos sospechosos
// =====================================================================
#pragma once
#include "comun.h"
#include "tabla.h"
#include "red.h"

enum { NV_ALTO = 0, NV_MEDIO = 1, NV_BAJO = 2 };

struct Sospecha {
    int nivel = NV_BAJO;
    std::wstring cat, elem, motivo, ruta, firma, vt, hash;
};

struct ScanOpts {
    bool listaNegra = false;
    bool virusTotal = false;
};

struct ScanResult {
    std::vector<Sospecha> s;
    std::wstring defender, revisado, resultado;
    int nAlto = 0, nMedio = 0, nBajo = 0;
    bool problemaDefender = false;
};

static ScanResult* g_scan = nullptr;
static bool g_scanBusy = false;
static bool g_defScanBusy = false;
static std::wstring g_scanProgress;

// ---------------------------------------------------------------------
//  Firma digital (Authenticode, incrustada o por catálogo de Windows)
// ---------------------------------------------------------------------
enum { SIG_VALID = 0, SIG_NONE, SIG_MISSING, SIG_NOPATH };

struct SigInfo {
    int estado = SIG_NOPATH;
    std::wstring firmante;
};

// WINTRUST_CATALOG_INFO de Windows 8+ (con hCatAdmin, para catálogos SHA256)
struct WtCatInfo8 {
    DWORD cbStruct;
    DWORD dwCatalogVersion;
    LPCWSTR pcwszCatalogFilePath;
    LPCWSTR pcwszMemberTag;
    LPCWSTR pcwszMemberFilePath;
    HANDLE hMemberFile;
    BYTE* pbCalculatedFileHash;
    DWORD cbCalculatedFileHash;
    PCCTL_CONTEXT pcCatalogContext;
    HCATADMIN hCatAdmin;
};

static std::wstring SignerName(HANDLE state) {
    CRYPT_PROVIDER_DATA* pd = WTHelperProvDataFromStateData(state);
    if (!pd) return L"";
    CRYPT_PROVIDER_SGNR* sg = WTHelperGetProvSignerFromChain(pd, 0, FALSE, 0);
    if (!sg || !sg->csCertChain) return L"";
    CRYPT_PROVIDER_CERT* pc = WTHelperGetProvCertFromChain(sg, 0);
    if (!pc || !pc->pCert) return L"";
    wchar_t b[256] = {};
    CertGetNameStringW(pc->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, b, 256);
    return b;
}

static LONG RunTrust(WINTRUST_DATA& wd, std::wstring& signer) {
    GUID act = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    wd.cbStruct = sizeof(wd);
    wd.dwUIChoice = WTD_UI_NONE;
    wd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wd.dwStateAction = WTD_STATEACTION_VERIFY;
    wd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    LONG r = WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &act, &wd);
    if (r == ERROR_SUCCESS) signer = SignerName(wd.hWVTStateData);
    wd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &act, &wd);
    return r;
}

static LONG VerifyCatalog(const std::wstring& path0, std::wstring& signer) {
    const std::wstring path = NativePath(path0);
    typedef BOOL(WINAPI * PFN_Acq2)(HCATADMIN*, const GUID*, const WCHAR*, const void*, DWORD);
    typedef BOOL(WINAPI * PFN_Calc2)(HCATADMIN, HANDLE, DWORD*, BYTE*, DWORD);
    static HMODULE wt = LoadLibraryW(L"wintrust.dll");
    static PFN_Acq2 acq2 = wt ? (PFN_Acq2)(void*)GetProcAddress(wt, "CryptCATAdminAcquireContext2") : nullptr;
    static PFN_Calc2 calc2 = wt ? (PFN_Calc2)(void*)GetProcAddress(wt, "CryptCATAdminCalcHashFromFileHandle2") : nullptr;

    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return TRUST_E_NOSIGNATURE;
    LONG result = TRUST_E_NOSIGNATURE;
    bool found = false;
    for (int pass = 0; pass < 2 && !found; ++pass) {
        HCATADMIN ca = nullptr;
        bool v2 = pass == 0;
        if (v2 && (!acq2 || !calc2)) continue;
        if (v2 ? !acq2(&ca, nullptr, BCRYPT_SHA256_ALGORITHM, nullptr, 0) : !CryptCATAdminAcquireContext(&ca, nullptr, 0)) continue;
        BYTE hash[64];
        DWORD hs = sizeof(hash);
        SetFilePointer(f, 0, nullptr, FILE_BEGIN);
        BOOL ok = v2 ? calc2(ca, f, &hs, hash, 0) : CryptCATAdminCalcHashFromFileHandle(f, &hs, hash, 0);
        if (ok) {
            HCATINFO ci = CryptCATAdminEnumCatalogFromHash(ca, hash, hs, 0, nullptr);
            if (ci) {
                found = true;
                CATALOG_INFO inf = {};
                inf.cbStruct = sizeof(inf);
                if (CryptCATCatalogInfoFromContext(ci, &inf, 0)) {
                    std::wstring tag;
                    for (DWORD i = 0; i < hs; ++i) tag += Fmt(L"%02X", hash[i]);
                    WtCatInfo8 wc = {};
                    wc.cbStruct = v2 ? sizeof(WtCatInfo8) : sizeof(WINTRUST_CATALOG_INFO);
                    wc.pcwszCatalogFilePath = inf.wszCatalogFile;
                    wc.pcwszMemberFilePath = path.c_str();
                    wc.pcwszMemberTag = tag.c_str();
                    wc.pbCalculatedFileHash = hash;
                    wc.cbCalculatedFileHash = hs;
                    wc.hMemberFile = f;
                    if (v2) wc.hCatAdmin = ca;
                    WINTRUST_DATA wd = {};
                    wd.dwUnionChoice = WTD_CHOICE_CATALOG;
                    wd.pCatalog = (WINTRUST_CATALOG_INFO*)&wc;
                    result = RunTrust(wd, signer);
                }
                CryptCATAdminReleaseCatalogContext(ca, ci, 0);
            }
        }
        CryptCATAdminReleaseContext(ca, 0);
    }
    CloseHandle(f);
    return result;
}

static std::unordered_map<std::wstring, SigInfo> g_sigCache;   // solo lo usa el hilo del escaneo

static SigInfo CheckSignature(const std::wstring& path0) {
    const std::wstring path = NativePath(path0);
    SigInfo si;
    if (path.empty()) return si;
    std::wstring k = Lower(path);
    auto it = g_sigCache.find(k);
    if (it != g_sigCache.end()) return it->second;
    if (!FileExists(path)) si.estado = SIG_MISSING;
    else {
        WINTRUST_FILE_INFO fi = {};
        fi.cbStruct = sizeof(fi);
        fi.pcwszFilePath = path.c_str();
        WINTRUST_DATA wd = {};
        wd.dwUnionChoice = WTD_CHOICE_FILE;
        wd.pFile = &fi;
        LONG r = RunTrust(wd, si.firmante);
        if (r == TRUST_E_NOSIGNATURE || r == TRUST_E_SUBJECT_FORM_UNKNOWN || r == TRUST_E_PROVIDER_UNKNOWN)
            r = VerifyCatalog(path, si.firmante);
        si.estado = r == ERROR_SUCCESS ? SIG_VALID : SIG_NONE;
    }
    g_sigCache[k] = si;
    return si;
}

static std::wstring SigText(const SigInfo& s) {
    switch (s.estado) {
    case SIG_VALID:   return L"Firmado: " + (s.firmante.empty() ? std::wstring(L"(válida)") : s.firmante);
    case SIG_NONE:    return L"SIN firma válida";
    case SIG_MISSING: return L"El archivo no existe";
    default:          return L"";
    }
}

// ---------------------------------------------------------------------
//  Utilidades: ruta del ejecutable de un comando, SHA256, HTTPS
// ---------------------------------------------------------------------
static const std::wregex& RxRutaSospechosa() {
    static const std::wregex r(LR"(\\AppData\\Local\\Temp\\|\\Windows\\Temp\\|\\Users\\Public\\|\\Downloads\\|\\Descargas\\|\$Recycle\.Bin|\\AppData\\Roaming\\[^\\]+\.(exe|scr|com|bat|vbs|js|ps1)$|\\ProgramData\\[^\\]+\.(exe|scr|com|bat|vbs|js|ps1)$|\\AppData\\[^\\]+\.(exe|scr)$)",
                               std::regex::icase | std::regex::ECMAScript);
    return r;
}
static const std::wregex& RxComandoOculto() {
    static const std::wregex r(LR"((-e(nc|ncodedcommand)?\s+[A-Za-z0-9+/=]{20,}|frombase64string|invoke-expression|\biex\b|downloadstring|downloadfile|net\.webclient|invoke-webrequest.*\|\s*iex))",
                               std::regex::icase | std::regex::ECMAScript);
    return r;
}
static const std::wregex& RxVentanaOculta() {
    static const std::wregex r(LR"(-w(indowstyle)?\s+hidden)", std::regex::icase | std::regex::ECMAScript);
    return r;
}
static const std::wregex& RxLolbin() {
    static const std::wregex r(LR"((mshta(\.exe)?\s+["]?(http|javascript|vbscript)|regsvr32.*/i:\s*http|rundll32.*(javascript|http)|certutil.*(-urlcache|-decode)|bitsadmin.*/transfer|wscript(\.exe)?\s|cscript(\.exe)?\s))",
                               std::regex::icase | std::regex::ECMAScript);
    return r;
}

static bool RxFind(const std::wstring& s, const std::wregex& r) {
    if (s.empty()) return false;
    try { return std::regex_search(s, r); } catch (...) { return false; }
}

static std::wstring ExtractPath(const std::wstring& cmd0) {
    std::wstring c = TrimSpaces(ExpandEnv(TrimSpaces(cmd0)));
    if (c.empty()) return L"";
    std::wstring p;
    if (c[0] == L'"') {
        size_t e = c.find(L'"', 1);
        p = c.substr(1, e == std::wstring::npos ? std::wstring::npos : e - 1);
    } else {
        static const std::wregex rx(LR"(^(.+?\.(exe|com|bat|cmd|ps1|vbs|js|dll|scr|lnk))(\s|$|,|"))", std::regex::icase | std::regex::ECMAScript);
        std::wsmatch m;
        bool ok = false;
        try { ok = std::regex_search(c, m, rx); } catch (...) {}
        if (ok) p = m[1].str();
        else p = c.substr(0, c.find_first_of(L" \t"));
    }
    if (StartsWithI(p, L"\\??\\") || StartsWithI(p, L"\\\\?\\")) p = p.substr(4);
    if (StartsWithI(p, L"\\SystemRoot")) p = WinDir() + p.substr(11);
    if (StartsWithI(p, L"system32\\")) p = WinDir() + L"\\" + p;
    bool rooted = (p.size() >= 2 && p[1] == L':') || StartsWithI(p, L"\\\\");
    if (!p.empty() && !rooted) {
        wchar_t buf[MAX_PATH] = {};
        if (SearchPathW(nullptr, p.c_str(), L".exe", MAX_PATH, buf, nullptr)) p = buf;
    }
    return p;
}

static std::wstring Sha256File(const std::wstring& path0) {
    const std::wstring path = NativePath(path0);
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return L"";
    DWORD objLen = 0, got = 0;
    BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objLen, sizeof(objLen), &got, 0);
    std::vector<UCHAR> obj(objLen ? objLen : 1);
    BCRYPT_HASH_HANDLE h = nullptr;
    std::wstring out;
    if (BCryptCreateHash(alg, &h, obj.data(), objLen, nullptr, 0, 0) == 0) {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            std::vector<UCHAR> buf(1 << 16);
            DWORD rd = 0;
            bool ok = true;
            while (ReadFile(f, buf.data(), (DWORD)buf.size(), &rd, nullptr) && rd)
                if (BCryptHashData(h, buf.data(), rd, 0) != 0) { ok = false; break; }
            CloseHandle(f);
            UCHAR dig[32];
            if (ok && BCryptFinishHash(h, dig, 32, 0) == 0)
                for (int i = 0; i < 32; ++i) out += Fmt(L"%02X", dig[i]);
        }
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return out;
}

static bool HttpsGet(const wchar_t* host, const std::wstring& path, const std::wstring& headers, std::string& body, DWORD& status) {
    status = 0;
    body.clear();
    HINTERNET s = WinHttpOpen(L"MonitorSistema/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) return false;
    WinHttpSetTimeouts(s, 10000, 10000, 20000, 30000);
    bool ok = false;
    HINTERNET c = WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (c) {
        HINTERNET r = WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (r) {
            if (WinHttpSendRequest(r, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(r, nullptr)) {
                DWORD sz = sizeof(status);
                WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(r, &avail) && avail) {
                    std::string chunk(avail, '\0');
                    DWORD rd = 0;
                    if (!WinHttpReadData(r, &chunk[0], avail, &rd) || !rd) break;
                    body.append(chunk.data(), rd);
                    if (body.size() > 16 * 1024 * 1024) break;
                }
                ok = true;
            }
            WinHttpCloseHandle(r);
        }
        WinHttpCloseHandle(c);
    }
    WinHttpCloseHandle(s);
    return ok;
}

static long JsonNum(const std::string& js, size_t from, const char* key) {
    std::string k = std::string("\"") + key + "\"";
    size_t p = js.find(k, from);
    if (p == std::string::npos) return -1;
    p = js.find(':', p);
    if (p == std::string::npos) return -1;
    return strtol(js.c_str() + p + 1, nullptr, 10);
}

static std::wstring VtKey() {
    for (const std::wstring& d : { ExeDir(), DirOf(ExeDir()) }) {
        std::wstring t = ReadTextFile(d + L"\\vt_apikey.txt");
        if (!t.empty()) {
            std::wstring k = TrimSpaces(SplitLines(t)[0]);
            if (!k.empty()) return k;
        }
    }
    return L"";
}

// ---------------------------------------------------------------------
//  Escaneo (en un hilo aparte)
// ---------------------------------------------------------------------
struct Scanner {
    ScanOpts opt;
    ScanResult* res = nullptr;

    void Progress(const std::wstring& s) {
        std::wstring* p = new std::wstring(s);
        if (!PostMessageW(g_hWnd, WM_APP_SCANPROG, 0, (LPARAM)p)) delete p;
    }

    void Add(int nivel, const std::wstring& cat, const std::wstring& elem, const std::wstring& motivo, const std::wstring& ruta, const std::wstring& firma = L"") {
        Sospecha s;
        s.nivel = nivel; s.cat = cat; s.elem = elem; s.motivo = motivo; s.ruta = ruta; s.firma = firma;
        res->s.push_back(s);
    }

    // Evalúa un comando de autoarranque / servicio / tarea (Test-Entrada del script)
    void TestEntry(const std::wstring& cat, const std::wstring& name, const std::wstring& cmd) {
        if (TrimSpaces(cmd).empty()) return;
        std::wstring ruta = ExtractPath(cmd), objetivo = ruta;
        static const std::wregex rxRun(LR"((rundll32|regsvr32))", std::regex::icase | std::regex::ECMAScript);
        static const std::wregex rxDll(LR"(([A-Za-z]:\\[^,"]+?\.(dll|ocx|cpl)))", std::regex::icase | std::regex::ECMAScript);
        if (RxFind(cmd, rxRun)) {
            std::wsmatch m;
            std::wstring c2 = ExpandEnv(cmd);
            try { if (std::regex_search(c2, m, rxDll)) objetivo = m[1].str(); } catch (...) {}
        }
        std::vector<std::wstring> motivos;
        int nivel = -1;
        if (RxFind(cmd, RxComandoOculto())) { motivos.push_back(L"comando oculto/codificado (típico de malware)"); nivel = NV_ALTO; }
        else if (RxFind(cmd, RxVentanaOculta())) { motivos.push_back(L"se ejecuta con ventana oculta (algunos programas legítimos también lo hacen)"); nivel = NV_MEDIO; }
        if (RxFind(cmd, RxLolbin())) { motivos.push_back(L"usa una herramienta de Windows para ejecutar scripts (mshta/wscript/certutil...)"); if (nivel < 0) nivel = NV_MEDIO; }
        if (RxFind(objetivo, RxRutaSospechosa())) { motivos.push_back(L"se ejecuta desde carpeta temporal/descargas/pública"); nivel = NV_ALTO; }
        SigInfo f = CheckSignature(objetivo);
        if (f.estado == SIG_MISSING) { motivos.push_back(L"el archivo ya no existe (entrada huérfana)"); if (nivel < 0) nivel = NV_BAJO; }
        else if (f.estado == SIG_NONE) { motivos.push_back(L"archivo SIN firma digital válida"); if (nivel < 0) nivel = NV_MEDIO; }
        if (nivel >= 0) {
            std::wstring m;
            for (size_t i = 0; i < motivos.size(); ++i) { if (i) m += L"; "; m += motivos[i]; }
            Add(nivel, cat, name, m, objetivo, SigText(f));
        }
    }

    void Defender() {
        Progress(L"Revisando Windows Defender y antivirus...");
        Wmi w;
        bool mp = false, rt = false, av = false;
        std::wstring linea;
        if (w.Open(L"ROOT\\Microsoft\\Windows\\Defender")) {
            w.Query(L"SELECT * FROM MSFT_MpComputerStatus", [&](IWbemClassObject* o) {
                mp = true;
                av = WBool(o, L"AntivirusEnabled");
                rt = WBool(o, L"RealTimeProtectionEnabled");
                linea = std::wstring(L"Antivirus ") + (av ? L"ACTIVADO" : L"DESACTIVADO") +
                        L"   ·   Tiempo real " + (rt ? L"ACTIVADO" : L"DESACTIVADO");
                FILETIME ft;
                if (ParseCimDate(WStr(o, L"AntivirusSignatureLastUpdated"), ft)) {
                    double d = DaysSince(ft);
                    linea += Fmt(L"   ·   Firmas de hace %.1f días%s", d, d > 7 ? L" (DESACTUALIZADAS)" : L"");
                }
            });
            if (mp) {
                if (!rt) { Add(NV_ALTO, L"Defender", L"Protección en tiempo real", L"está desactivada (algunos malware la apagan)", L""); res->problemaDefender = true; }
                std::map<std::wstring, std::wstring> nombres;
                w.Query(L"SELECT ThreatID, ThreatName FROM MSFT_MpThreat", [&](IWbemClassObject* o) { nombres[WStr(o, L"ThreatID")] = WStr(o, L"ThreatName"); });
                int n = 0;
                w.Query(L"SELECT * FROM MSFT_MpThreatDetection", [&](IWbemClassObject* o) {
                    FILETIME ft;
                    if (!ParseCimDate(WStr(o, L"InitialDetectionTime"), ft) || DaysSince(ft) > 30) return;
                    n++;
                    std::wstring id = WStr(o, L"ThreatID"), nm = nombres.count(id) ? nombres[id] : L"ID " + id;
                    std::wstring recursos;
                    for (auto& r : WStrArr(o, L"Resources")) { if (!recursos.empty()) recursos += L", "; recursos += r; }
                    Add(NV_MEDIO, L"Defender", L"Amenaza detectada: " + nm,
                        L"Defender la detectó el " + FileTimeLocalText(ft) + L" (revisa Seguridad de Windows > Historial de protección)", recursos);
                });
                linea += n ? Fmt(L"   ·   Amenazas (30 días): %d", n) : L"   ·   Amenazas (30 días): ninguna";
            }
        }
        if (!mp) linea = L"Windows Defender: NO está instalado o no responde";
        std::wstring avs;
        Wmi sc;
        if (sc.Open(L"ROOT\\SecurityCenter2"))
            sc.Query(L"SELECT displayName FROM AntivirusProduct", [&](IWbemClassObject* o) {
                if (!avs.empty()) avs += L", ";
                avs += WStr(o, L"displayName");
            });
        linea += L"   ·   Antivirus registrados: " + (avs.empty() ? std::wstring(L"NINGUNO") : avs);
        if (avs.empty() && !mp) { Add(NV_ALTO, L"Antivirus", L"Sin protección", L"no hay ningún antivirus activo en el equipo (ni Defender ni otro)", L""); res->problemaDefender = true; }
        res->defender = linea;
    }

    struct WProc { DWORD pid = 0, ppid = 0; std::wstring name, path, cmd; };
    std::unordered_map<DWORD, WProc> procs;
    int nConn = 0, nRun = 0, nInicio = 0, nTareas = 0, nSrv = 0, nHosts = 0;

    void Procesos() {
        Progress(L"Revisando procesos...");
        Wmi w;
        if (w.Open(L"ROOT\\CIMV2"))
            w.Query(L"SELECT ProcessId, ParentProcessId, Name, ExecutablePath, CommandLine FROM Win32_Process", [&](IWbemClassObject* o) {
                WProc p;
                p.pid = (DWORD)WNum(o, L"ProcessId", 0);
                p.ppid = (DWORD)WNum(o, L"ParentProcessId", 0);
                p.name = WStr(o, L"Name");
                p.path = WStr(o, L"ExecutablePath");
                if (StartsWithI(p.path, L"\\\\?\\")) p.path = p.path.substr(4);
                p.cmd = WStr(o, L"CommandLine");
                procs[p.pid] = p;
            });
        if (procs.empty()) {   // sin WMI: al menos nombres y rutas
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            PROCESSENTRY32W pe = {};
            pe.dwSize = sizeof(pe);
            if (snap != INVALID_HANDLE_VALUE && Process32FirstW(snap, &pe)) {
                do {
                    WProc p;
                    p.pid = pe.th32ProcessID;
                    p.ppid = pe.th32ParentProcessID;
                    p.name = pe.szExeFile;
                    p.path = ProcessPathOf(p.pid);
                    procs[p.pid] = p;
                } while (Process32NextW(snap, &pe));
            }
            if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
        }
        static const wchar_t* sistema[] = { L"svchost", L"lsass", L"csrss", L"winlogon", L"services", L"smss", L"wininit", L"spoolsv",
                                            L"taskhostw", L"dllhost", L"conhost", L"lsm", L"explorer", L"rundll32", L"sihost", L"fontdrvhost" };
        static const wchar_t* imitacion[] = { L"scvhost", L"svch0st", L"svchosts", L"svhost", L"lsas", L"lsasss", L"isass", L"csrs", L"csrsss",
                                              L"winlogin", L"expl0rer", L"explore", L"explorer32", L"taskhost32", L"dllhst", L"services32", L"smss32" };
        static const wchar_t* shells[] = { L"powershell", L"pwsh", L"cmd", L"mshta", L"wscript", L"cscript" };
        auto in = [](const std::wstring& n, const wchar_t* const* list, size_t cnt) {
            for (size_t i = 0; i < cnt; ++i) if (n == list[i]) return true;
            return false;
        };
        std::wstring wd = Lower(WinDir());
        DWORD self = GetCurrentProcessId();
        for (auto& kv : procs) {
            const WProc& p = kv.second;
            if (p.pid == self || p.pid == 0) continue;
            std::wstring nombre = Lower(StripExe(p.name));
            std::wstring elem = p.name + Fmt(L" (PID %u)", p.pid);
            if (in(nombre, imitacion, sizeof(imitacion) / sizeof(*imitacion))) {
                Add(NV_ALTO, L"Proceso", elem, L"nombre que imita a un proceso de Windows", p.path, SigText(CheckSignature(p.path)));
                continue;
            }
            if (!p.path.empty() && in(nombre, sistema, sizeof(sistema) / sizeof(*sistema))) {
                std::wstring carpeta = Lower(DirOf(p.path));
                if (carpeta != wd + L"\\system32" && carpeta != wd + L"\\syswow64" && carpeta != wd) {
                    Add(NV_ALTO, L"Proceso", elem, L"proceso de Windows ejecutándose fuera de su carpeta normal", p.path, SigText(CheckSignature(p.path)));
                    continue;
                }
            }
            if (!p.cmd.empty() && in(nombre, shells, sizeof(shells) / sizeof(*shells)) && RxFind(p.cmd, RxComandoOculto())) {
                std::wstring cmd = p.cmd.size() > 160 ? p.cmd.substr(0, 157) + L"..." : p.cmd;
                Add(NV_ALTO, L"Proceso", elem, L"ejecuta un comando oculto/codificado: " + cmd, p.path);
                continue;
            }
            if (!p.path.empty() && RxFind(p.path, RxRutaSospechosa())) {
                SigInfo f = CheckSignature(p.path);
                bool ok = f.estado == SIG_VALID;
                Add(ok ? NV_MEDIO : NV_ALTO, L"Proceso", elem,
                    std::wstring(L"se ejecuta desde carpeta temporal/descargas/pública") + (ok ? L" (firmado por " + f.firmante + L")" : L" y SIN firma"),
                    p.path, SigText(f));
            }
        }
    }

    void Conexiones() {
        std::unordered_set<std::wstring> malas;
        if (opt.listaNegra) {
            Progress(L"Descargando la lista de IPs maliciosas (abuse.ch Feodo Tracker)...");
            std::string body;
            DWORD st = 0;
            if (HttpsGet(L"feodotracker.abuse.ch", L"/downloads/ipblocklist.txt", L"", body, st) && st == 200) {
                for (auto& l : SplitLines(Utf8ToW(body))) {
                    std::wstring t = TrimSpaces(l);
                    if (!t.empty() && t[0] != L'#') malas.insert(t);
                }
            } else Add(NV_BAJO, L"Lista negra", L"abuse.ch", Fmt(L"no se pudo descargar la lista (HTTP %u)", st), L"");
        }
        Progress(L"Revisando conexiones de red...");
        static const DWORD puertosMalware[] = { 4444, 4445, 1337, 31337, 6666, 6667, 6697, 12345, 54321, 9001, 9050, 9150, 5552, 1604, 3460, 7777 };
        std::vector<TcpConn> tcp;
        QueryTcp(tcp);
        std::unordered_set<std::wstring> visto;
        auto nameOf = [&](DWORD pid) { auto it = procs.find(pid); return it != procs.end() ? it->second.name : Fmt(L"PID %u", pid); };
        auto pathOf = [&](DWORD pid) { auto it = procs.find(pid); return it != procs.end() ? it->second.path : std::wstring(); };
        for (const auto& c : tcp) {
            if (c.state == 5 && !IsLocalOrAny(c.rip)) {
                nConn++;
                std::wstring pn = nameOf(c.pid), pr = pathOf(c.pid);
                std::wstring dest = (c.family == 6 ? L"[" + c.rip + L"]" : c.rip) + Fmt(L":%u", c.rport);
                if (malas.count(c.rip))
                    Add(NV_ALTO, L"Conexión", pn + L" -> " + dest, L"IP en lista negra de servidores de malware (abuse.ch)", pr);
                for (DWORD mp : puertosMalware)
                    if (c.rport == mp) { Add(NV_MEDIO, L"Conexión", pn + L" -> " + dest, Fmt(L"puerto %u usado a menudo por malware / Tor", c.rport), pr); break; }
                if (!pr.empty() && visto.insert(Lower(pr)).second) {
                    SigInfo f = CheckSignature(pr);
                    if (f.estado != SIG_VALID)
                        Add(RxFind(pr, RxRutaSospechosa()) ? NV_ALTO : NV_MEDIO, L"Conexión", pn + L" -> " + dest,
                            L"programa SIN firma digital conectado a internet", pr, SigText(f));
                }
            } else if (c.state == 2 && !IsLoopbackIp(c.lip)) {
                std::wstring pr = pathOf(c.pid);
                if (pr.empty()) continue;
                SigInfo f = CheckSignature(pr);
                if (f.estado != SIG_VALID)
                    Add(NV_MEDIO, L"Puerto abierto", nameOf(c.pid) + Fmt(L" escucha en puerto %u", c.lport),
                        L"programa SIN firma acepta conexiones desde la red", pr, SigText(f));
            }
        }
    }

    void Registro() {
        Progress(L"Revisando autoarranque: registro Run/RunOnce y Winlogon...");
        struct K { HKEY root; const wchar_t* path; REGSAM view; const wchar_t* label; };
        const K keys[] = {
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", KEY_WOW64_64KEY, L"HKLM\\Run" },
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunOnce", KEY_WOW64_64KEY, L"HKLM\\RunOnce" },
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run", KEY_WOW64_64KEY, L"HKLM\\Run (32 bits)" },
            { HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\RunOnce", KEY_WOW64_64KEY, L"HKLM\\RunOnce (32 bits)" },
            { HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", 0, L"HKCU\\Run" },
            { HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunOnce", 0, L"HKCU\\RunOnce" },
        };
        for (const K& k : keys) {
            HKEY h;
            if (RegOpenKeyExW(k.root, k.path, 0, KEY_READ | k.view, &h) != ERROR_SUCCESS) continue;
            for (DWORD i = 0;; ++i) {
                wchar_t name[512];
                DWORD nl = 512, type = 0, dl = 0;
                LONG r = RegEnumValueW(h, i, name, &nl, nullptr, &type, nullptr, &dl);
                if (r == ERROR_NO_MORE_ITEMS) break;
                if (r != ERROR_SUCCESS && r != ERROR_MORE_DATA) break;
                if (type != REG_SZ && type != REG_EXPAND_SZ) continue;
                std::vector<wchar_t> data(dl / sizeof(wchar_t) + 2, 0);
                nl = 512;
                DWORD dl2 = (DWORD)(data.size() * sizeof(wchar_t)) - sizeof(wchar_t);
                if (RegEnumValueW(h, i, name, &nl, nullptr, &type, (BYTE*)data.data(), &dl2) != ERROR_SUCCESS) continue;
                nRun++;
                TestEntry(L"Registro Run", std::wstring(name) + L"  [" + k.label + L"]", data.data());
            }
            RegCloseKey(h);
        }
        std::wstring shell = TrimSpaces(ReadRegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon", L"Shell", KEY_WOW64_64KEY));
        std::wstring init = TrimSpaces(ReadRegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon", L"Userinit", KEY_WOW64_64KEY));
        static const std::wregex rxShell(LR"(^explorer\.exe,?$)", std::regex::icase | std::regex::ECMAScript);
        static const std::wregex rxInit(LR"(^[a-z]:\\windows\\system32\\userinit\.exe,?$)", std::regex::icase | std::regex::ECMAScript);
        if (!shell.empty() && !RxFind(shell, rxShell)) Add(NV_ALTO, L"Registro Winlogon", L"Shell", L"valor modificado: " + shell, L"");
        if (!init.empty() && !RxFind(init, rxInit)) Add(NV_ALTO, L"Registro Winlogon", L"Userinit", L"valor modificado: " + init, L"");
    }

    void Inicio() {
        Progress(L"Revisando las carpetas de Inicio...");
        static const std::wregex rxScript(LR"(\.(vbs|js|bat|cmd|ps1|hta)$)", std::regex::icase | std::regex::ECMAScript);
        for (int csidl : { CSIDL_STARTUP, CSIDL_COMMON_STARTUP }) {
            wchar_t dir[MAX_PATH] = {};
            if (FAILED(SHGetFolderPathW(nullptr, csidl, nullptr, 0, dir))) continue;
            WIN32_FIND_DATAW fd;
            HANDLE f = FindFirstFileW((std::wstring(dir) + L"\\*").c_str(), &fd);
            if (f == INVALID_HANDLE_VALUE) continue;
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::wstring n = fd.cFileName;
                if (EqualsI(n, L"desktop.ini")) continue;
                nInicio++;
                std::wstring full = std::wstring(dir) + L"\\" + n;
                std::wstring cmd = full;
                if (n.size() > 4 && EqualsI(n.substr(n.size() - 4), L".lnk")) {
                    IShellLinkW* sl = nullptr;
                    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl)) && sl) {
                        IPersistFile* pf = nullptr;
                        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf)) && pf) {
                            if (SUCCEEDED(pf->Load(full.c_str(), STGM_READ))) {
                                wchar_t target[MAX_PATH * 2] = {}, args[2048] = {};
                                sl->GetPath(target, MAX_PATH * 2, nullptr, SLGP_RAWPATH);
                                sl->GetArguments(args, 2048);
                                cmd = TrimSpaces(L"\"" + ExpandEnv(target) + L"\" " + args);
                            }
                            pf->Release();
                        }
                        sl->Release();
                    }
                } else if (RxFind(n, rxScript)) {
                    Add(NV_MEDIO, L"Carpeta Inicio", n, L"script que se ejecuta al iniciar sesión", full);
                    continue;
                }
                TestEntry(L"Carpeta Inicio", n, cmd);
            } while (FindNextFileW(f, &fd));
            FindClose(f);
        }
    }

    void TareasEn(ITaskFolder* folder) {
        BSTR fpath = nullptr;
        folder->get_Path(&fpath);
        std::wstring fp = fpath ? fpath : L"\\";
        if (fpath) SysFreeString(fpath);
        if (StartsWithI(fp, L"\\Microsoft")) return;   // las de Microsoft no se revisan (como el script)
        IRegisteredTaskCollection* tasks = nullptr;
        if (SUCCEEDED(folder->GetTasks(TASK_ENUM_HIDDEN, &tasks)) && tasks) {
            LONG n = 0;
            tasks->get_Count(&n);
            for (LONG i = 1; i <= n; ++i) {
                VARIANT idx;
                VariantInit(&idx);
                idx.vt = VT_I4;
                idx.lVal = i;
                IRegisteredTask* t = nullptr;
                if (FAILED(tasks->get_Item(idx, &t)) || !t) continue;
                TASK_STATE st = TASK_STATE_UNKNOWN;
                t->get_State(&st);
                BSTR tn = nullptr;
                t->get_Path(&tn);
                std::wstring tname = tn ? tn : L"";
                if (tn) SysFreeString(tn);
                if (st != TASK_STATE_DISABLED) {
                    nTareas++;
                    ITaskDefinition* def = nullptr;
                    if (SUCCEEDED(t->get_Definition(&def)) && def) {
                        IActionCollection* acts = nullptr;
                        if (SUCCEEDED(def->get_Actions(&acts)) && acts) {
                            LONG na = 0;
                            acts->get_Count(&na);
                            for (LONG a = 1; a <= na; ++a) {
                                IAction* act = nullptr;
                                if (FAILED(acts->get_Item(a, &act)) || !act) continue;
                                IExecAction* ex = nullptr;
                                static const GUID kIID_IExecAction = { 0x4c3d624d, 0xfd6b, 0x49a3, { 0xb9, 0xb7, 0x09, 0xcb, 0x3c, 0xd3, 0xf0, 0x47 } };
                                if (SUCCEEDED(act->QueryInterface(kIID_IExecAction, (void**)&ex)) && ex) {
                                    BSTR p = nullptr, ar = nullptr;
                                    ex->get_Path(&p);
                                    ex->get_Arguments(&ar);
                                    std::wstring exe = p ? p : L"", args = ar ? ar : L"";
                                    if (p) SysFreeString(p);
                                    if (ar) SysFreeString(ar);
                                    while (!exe.empty() && exe.front() == L'"') exe.erase(0, 1);
                                    while (!exe.empty() && exe.back() == L'"') exe.pop_back();
                                    if (!exe.empty()) TestEntry(L"Tarea programada", tname, L"\"" + exe + L"\" " + args);
                                    ex->Release();
                                }
                                act->Release();
                            }
                            acts->Release();
                        }
                        def->Release();
                    }
                }
                t->Release();
            }
            tasks->Release();
        }
        ITaskFolderCollection* subs = nullptr;
        if (SUCCEEDED(folder->GetFolders(0, &subs)) && subs) {
            LONG n = 0;
            subs->get_Count(&n);
            for (LONG i = 1; i <= n; ++i) {
                VARIANT idx;
                VariantInit(&idx);
                idx.vt = VT_I4;
                idx.lVal = i;
                ITaskFolder* sf = nullptr;
                if (SUCCEEDED(subs->get_Item(idx, &sf)) && sf) {
                    TareasEn(sf);
                    sf->Release();
                }
            }
            subs->Release();
        }
    }

    void Tareas() {
        Progress(L"Revisando tareas programadas...");
        static const GUID kCLSID_TaskScheduler = { 0x0f87369f, 0xa4e5, 0x4cfc, { 0xbd, 0x3e, 0x73, 0xe6, 0x15, 0x45, 0x72, 0xdd } };
        static const GUID kIID_ITaskService = { 0x2faba4c7, 0x4da9, 0x4013, { 0x96, 0x97, 0x20, 0xcc, 0x3f, 0xd4, 0x0f, 0x85 } };
        ITaskService* svc = nullptr;
        if (FAILED(CoCreateInstance(kCLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, kIID_ITaskService, (void**)&svc)) || !svc) return;
        VARIANT e;
        VariantInit(&e);
        if (SUCCEEDED(svc->Connect(e, e, e, e))) {
            ITaskFolder* root = nullptr;
            BSTR r = SysAllocString(L"\\");
            if (SUCCEEDED(svc->GetFolder(r, &root)) && root) {
                TareasEn(root);
                root->Release();
            }
            SysFreeString(r);
        }
        svc->Release();
    }

    void Servicios() {
        Progress(L"Revisando servicios de terceros...");
        SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
        if (!scm) return;
        DWORD need = 0, count = 0, resume = 0;
        EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL, nullptr, 0, &need, &count, &resume, nullptr);
        std::vector<BYTE> buf(need + 4096);
        resume = 0;
        if (EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_STATE_ALL, buf.data(), (DWORD)buf.size(), &need, &count, &resume, nullptr)) {
            auto* list = (ENUM_SERVICE_STATUS_PROCESSW*)buf.data();
            std::wstring wd = Lower(WinDir()) + L"\\";
            for (DWORD i = 0; i < count; ++i) {
                SC_HANDLE s = OpenServiceW(scm, list[i].lpServiceName, SERVICE_QUERY_CONFIG);
                if (!s) continue;
                DWORD n2 = 0;
                QueryServiceConfigW(s, nullptr, 0, &n2);
                std::vector<BYTE> cb(n2 + 64);
                auto* cfg = (QUERY_SERVICE_CONFIGW*)cb.data();
                if (n2 && QueryServiceConfigW(s, cfg, (DWORD)cb.size(), &n2) && cfg->dwStartType != SERVICE_DISABLED && cfg->lpBinaryPathName && *cfg->lpBinaryPathName) {
                    std::wstring bin = cfg->lpBinaryPathName;
                    std::wstring r = Lower(ExtractPath(bin));
                    if (!(StartsWithI(r, wd) && r.find(L"\\temp\\") == std::wstring::npos)) {
                        nSrv++;
                        TestEntry(L"Servicio", std::wstring(list[i].lpDisplayName) + L" (" + list[i].lpServiceName + L")", bin);
                    }
                }
                CloseServiceHandle(s);
            }
        }
        CloseServiceHandle(scm);
    }

    void Hosts() {
        std::wstring path = WinDir() + L"\\System32\\drivers\\etc\\hosts";
        static const std::wregex rxImp(LR"((google|microsoft|windowsupdate|facebook|bank|banco|paypal|virustotal|avast|kaspersky|eset|malwarebytes))", std::regex::icase | std::regex::ECMAScript);
        for (auto& l : SplitLines(ReadTextFile(path))) {
            std::wstring t = TrimSpaces(l);
            if (t.empty() || t[0] == L'#') continue;
            nHosts++;
            Add(RxFind(t, rxImp) ? NV_ALTO : NV_BAJO, L"Archivo hosts", t,
                L"redirección manual de un dominio (el malware lo usa para bloquear antivirus o falsificar sitios)", path);
        }
    }

    void VirusTotal() {
        std::vector<std::wstring> rutas;
        std::unordered_set<std::wstring> seen;
        for (auto& s : res->s)
            if (s.nivel != NV_BAJO && !s.ruta.empty() && FileExists(s.ruta) && seen.insert(Lower(s.ruta)).second) rutas.push_back(s.ruta);
        if (rutas.empty()) return;
        Progress(L"Calculando huellas SHA256 de los archivos sospechosos...");
        std::map<std::wstring, std::wstring> hashes, vt;
        for (auto& r : rutas) hashes[Lower(r)] = Sha256File(r);
        std::wstring key = opt.virusTotal ? VtKey() : L"";
        if (opt.virusTotal && key.empty())
            Add(NV_BAJO, L"VirusTotal", L"Sin clave API", L"no encontré vt_apikey.txt junto al programa (mira LEEME). Usa clic derecho > Abrir en VirusTotal", L"");
        if (opt.virusTotal && !key.empty()) {
            int i = 0, total = (int)std::min<size_t>(rutas.size(), 15);
            for (auto& r : rutas) {
                if (i >= total) break;
                ++i;
                std::wstring h = hashes[Lower(r)];
                if (h.empty()) continue;
                Progress(Fmt(L"VirusTotal %d/%d: %s  (solo se envía la huella SHA256, no el archivo)", i, total, FileNameOf(r).c_str()));
                std::string body;
                DWORD st = 0;
                std::wstring txt;
                if (!HttpsGet(L"www.virustotal.com", L"/api/v3/files/" + h, L"x-apikey: " + key, body, st)) txt = L"error de conexión";
                else if (st == 200) {
                    size_t p = body.find("\"last_analysis_stats\"");
                    long mal = JsonNum(body, p, "malicious"), sus = JsonNum(body, p, "suspicious"),
                         und = JsonNum(body, p, "undetected"), harm = JsonNum(body, p, "harmless");
                    long tot = std::max(0L, mal) + std::max(0L, sus) + std::max(0L, und) + std::max(0L, harm);
                    txt = Fmt(L"%ld de %ld antivirus lo marcan como malicioso", std::max(0L, mal), tot);
                    if (mal >= 3) Add(NV_ALTO, L"VirusTotal", FileNameOf(r), txt, r);
                } else if (st == 404) txt = L"VirusTotal no conoce este archivo (no es necesariamente malo)";
                else if (st == 401) { txt = L"clave API inválida (revisa vt_apikey.txt)"; vt[Lower(r)] = txt; break; }
                else if (st == 429) txt = L"límite de consultas alcanzado, prueba más tarde";
                else txt = Fmt(L"error al consultar (HTTP %u)", st);
                vt[Lower(r)] = txt;
                if (i < total) {
                    for (int w = 16; w > 0; --w) {   // la cuenta gratis permite 4 consultas por minuto
                        Progress(Fmt(L"VirusTotal %d/%d: esperando %d s (límite de la cuenta gratis)...", i, total, w));
                        Sleep(1000);
                    }
                }
            }
        }
        for (auto& s : res->s) {
            if (s.ruta.empty()) continue;
            auto h = hashes.find(Lower(s.ruta));
            if (h != hashes.end()) s.hash = h->second;
            auto v = vt.find(Lower(s.ruta));
            if (v != vt.end()) s.vt = v->second;
            else if (!s.hash.empty()) s.vt = L"clic derecho > Abrir en VirusTotal";
        }
    }

    void Run() {
        ULONGLONG t0 = GetTickCount64();
        g_sigCache.clear();
        Defender();
        Procesos();
        Conexiones();
        Registro();
        Inicio();
        Tareas();
        Servicios();
        Hosts();
        VirusTotal();

        // Únicas por nivel + categoría + elemento, ALTO primero
        std::stable_sort(res->s.begin(), res->s.end(), [](const Sospecha& a, const Sospecha& b) {
            if (a.nivel != b.nivel) return a.nivel < b.nivel;
            int c = lstrcmpiW(a.cat.c_str(), b.cat.c_str());
            if (c) return c < 0;
            return lstrcmpiW(a.elem.c_str(), b.elem.c_str()) < 0;
        });
        std::vector<Sospecha> u;
        for (auto& s : res->s)
            if (u.empty() || u.back().nivel != s.nivel || !EqualsI(u.back().cat, s.cat) || !EqualsI(u.back().elem, s.elem)) u.push_back(s);
        res->s.swap(u);
        for (auto& s : res->s) (s.nivel == NV_ALTO ? res->nAlto : s.nivel == NV_MEDIO ? res->nMedio : res->nBajo)++;
        res->revisado = Fmt(L"Revisado: %d procesos  ·  %d conexiones  ·  %d entradas Run/RunOnce  ·  %d en carpetas de Inicio  ·  "
                            L"%d tareas programadas (no Microsoft)  ·  %d servicios de terceros  ·  %d líneas en hosts  ·  %.1f s",
                            (int)procs.size(), nConn, nRun, nInicio, nTareas, nSrv, nHosts, (GetTickCount64() - t0) / 1000.0);
        if (res->nAlto) res->resultado = Fmt(L"RESULTADO: %d sospecha(s) ALTA(S). Revísalas y pasa un escaneo completo con un antivirus.", res->nAlto);
        else if (res->nMedio) res->resultado = Fmt(L"RESULTADO: nada grave. %d cosa(s) para revisar si no las reconoces.", res->nMedio);
        else res->resultado = L"RESULTADO: no se encontró nada sospechoso.";
        res->resultado += L"   ('Sin firma' no significa virus: muchos programas legítimos no están firmados.)";
    }
};

static DWORD WINAPI ScanThread(LPVOID p) {
    ComThread com;
    Scanner sc;
    sc.opt = *(ScanOpts*)p;
    delete (ScanOpts*)p;
    sc.res = new ScanResult;
    sc.Run();
    if (!PostMessageW(g_hWnd, WM_APP_SCANDONE, 0, (LPARAM)sc.res)) delete sc.res;
    return 0;
}

static void StartScan(const ScanOpts& o) {
    if (g_scanBusy) return;
    g_scanBusy = true;
    g_scanProgress = L"Iniciando el escaneo...";
    HANDLE h = CreateThread(nullptr, 0, ScanThread, new ScanOpts(o), 0, nullptr);
    if (h) CloseHandle(h);
    else g_scanBusy = false;
}

// Escaneo rápido de Windows Defender (MpCmdRun -Scan -ScanType 1)
static DWORD WINAPI DefScanThread(LPVOID) {
    wchar_t pf[MAX_PATH] = {};
    lstrcpynW(pf, (ProgramFiles64() + L"\\Windows Defender\\MpCmdRun.exe").c_str(), MAX_PATH);   // en 32 bits %ProgramFiles% es el de x86
    std::wstring cmd = L"\"" + std::wstring(pf) + L"\" -Scan -ScanType 1";
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi = {};
    DWORD code = (DWORD)-1;
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    PostMessageW(g_hWnd, WM_APP_DEFSCAN, code, 0);
    return 0;
}

static void StartDefenderScan() {
    if (g_defScanBusy) return;
    g_defScanBusy = true;
    HANDLE h = CreateThread(nullptr, 0, DefScanThread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
    else g_defScanBusy = false;
}

enum { AM_LEVEL = 0, AM_CAT, AM_ELEM, AM_MOTIVO, AM_RUTA, AM_FIRMA, AM_VT, NAM };

static std::vector<ColDef> AmenazaCols() {
    return {
        { L"Nivel", 75 },
        { L"Categoría", 125 },
        { L"Elemento", 260 },
        { L"Motivo", 420 },
        { L"Ruta", 320 },
        { L"Firma digital", 200 },
        { L"VirusTotal", 260 },
    };
}

static std::vector<Row> BuildAmenazaRows() {
    std::vector<Row> rows;
    if (!g_scan) return rows;
    int i = 0;
    for (const auto& s : g_scan->s) {
        RowB b(NAM);
        COLORREF lc = s.nivel == NV_ALTO ? K_RED : s.nivel == NV_MEDIO ? K_ORANGE : K_DIM;
        b.v(AM_LEVEL, s.nivel == NV_ALTO ? L"ALTO" : s.nivel == NV_MEDIO ? L"MEDIO" : L"BAJO", -s.nivel, lc)
         .s(AM_CAT, s.cat, K_MAGENTA)
         .s(AM_ELEM, s.elem, s.nivel == NV_BAJO ? K_TEXT2 : K_TEXT)
         .s(AM_MOTIVO, s.motivo, s.nivel == NV_ALTO ? K_ORANGE : K_TEXT2)
         .s(AM_RUTA, s.ruta, K_CYAN)
         .s(AM_FIRMA, s.firma, StartsWithI(s.firma, L"Firmado") ? K_GREEN : s.firma.empty() ? K_DIM : K_YELLOW)
         .s(AM_VT, s.vt, ContainsI(s.vt, L"malicioso") && !StartsWithI(s.vt, L"0 de") ? K_RED : K_DIM);
        if (s.nivel == NV_ALTO) b.r.bk = RGB(58, 18, 24);
        b.r.key = Fmt(L"%d|", s.nivel) + s.cat + L"|" + s.elem;
        b.r.path = s.ruta;
        b.r.hash = s.hash;
        b.r.order = i++;
        rows.push_back(std::move(b.r));
    }
    return rows;
}
