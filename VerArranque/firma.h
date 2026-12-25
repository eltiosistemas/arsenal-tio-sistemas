// =====================================================================
//  firma.h - Firma digital, datos del archivo, SHA256 y análisis del comando
//  (la parte de firmas es la misma de MonitorSistema)
// =====================================================================
#pragma once
#include "comun.h"

// ---------------------------------------------------------------------
//  Firma digital (Authenticode incrustada o por catálogo de Windows)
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

static SigInfo CheckSignature(const std::wstring& path0) {
    const std::wstring path = NativePath(path0);
    SigInfo si;
    if (path.empty()) return si;
    if (!FileExists(path)) { si.estado = SIG_MISSING; return si; }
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
    return si;
}

// ---------------------------------------------------------------------
//  Datos del archivo: fabricante, descripción, fechas y tamaño
// ---------------------------------------------------------------------
struct FileData {
    std::wstring company, desc;
    FILETIME created = {}, modified = {};
    ULONGLONG size = 0;
    bool exists = false;
};

static std::wstring VerString(const std::vector<BYTE>& blk, WORD lang, WORD cp, const wchar_t* key) {
    wchar_t q[128];
    swprintf(q, 128, L"\\StringFileInfo\\%04x%04x\\%s", lang, cp, key);
    wchar_t* v = nullptr;
    UINT n = 0;
    if (VerQueryValueW(blk.data(), q, (void**)&v, &n) && v && n) return TrimSpaces(std::wstring(v, wcsnlen(v, n)));
    return L"";
}

static FileData ReadFileData(const std::wstring& path0) {
    const std::wstring path = NativePath(path0);
    FileData d;
    if (path.empty()) return d;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) || (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return d;
    d.exists = true;
    d.created = fa.ftCreationTime;
    d.modified = fa.ftLastWriteTime;
    d.size = ((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    DWORD h = 0, sz = GetFileVersionInfoSizeW(path.c_str(), &h);
    if (sz) {
        std::vector<BYTE> blk(sz);
        if (GetFileVersionInfoW(path.c_str(), 0, sz, blk.data())) {
            struct LC { WORD lang, cp; }* tr = nullptr;
            UINT n = 0;
            std::vector<LC> list;
            if (VerQueryValueW(blk.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &n) && tr)
                for (UINT i = 0; i < n / sizeof(LC); ++i) list.push_back(tr[i]);
            list.push_back({ 0x0409, 0x04B0 });
            list.push_back({ 0x0409, 0x04E4 });
            list.push_back({ 0x0000, 0x04B0 });
            for (auto& lc : list) {
                if (d.company.empty()) d.company = VerString(blk, lc.lang, lc.cp, L"CompanyName");
                if (d.desc.empty()) d.desc = VerString(blk, lc.lang, lc.cp, L"FileDescription");
                if (!d.company.empty() && !d.desc.empty()) break;
            }
        }
    }
    return d;
}

// ---------------------------------------------------------------------
//  SHA256 de un archivo
// ---------------------------------------------------------------------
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

// ---------------------------------------------------------------------
//  Análisis del comando: archivo que realmente se ejecuta y señales raras
// ---------------------------------------------------------------------
static const std::wregex& RxRutaSospechosa() {
    static const std::wregex r(LR"(\\AppData\\Local\\Temp\\|\\Windows\\Temp\\|\\Users\\Public\\|\\Downloads\\|\\Descargas\\|\$Recycle\.Bin|\\Perflogs\\|\\AppData\\Roaming\\[^\\]+\.(exe|scr|com|bat|vbs|js|ps1|dll)$|\\ProgramData\\[^\\]+\.(exe|scr|com|bat|vbs|js|ps1|dll)$|\\AppData\\[^\\]+\.(exe|scr|dll)$)",
                               std::regex::icase | std::regex::ECMAScript);
    return r;
}
static const std::wregex& RxComandoOculto() {
    static const std::wregex r(LR"((-e(nc|ncodedcommand)?\s+[A-Za-z0-9+/=]{20,}|frombase64string|invoke-expression|\biex\b|downloadstring|downloadfile|net\.webclient|invoke-webrequest.*\|\s*iex|\biwr\b.*\|\s*iex))",
                               std::regex::icase | std::regex::ECMAScript);
    return r;
}
static const std::wregex& RxVentanaOculta() {
    static const std::wregex r(LR"(-w(indowstyle)?\s+h(idden)?\b)", std::regex::icase | std::regex::ECMAScript);
    return r;
}
static const std::wregex& RxLolbin() {
    static const std::wregex r(LR"((mshta(\.exe)?\s+["]?(http|javascript|vbscript)|regsvr32.*/i:\s*http|rundll32.*(javascript|http)|certutil.*(-urlcache|-decode)|bitsadmin.*/transfer|\bwscript(\.exe)?\s|\bcscript(\.exe)?\s|\bmshta(\.exe)?\s))",
                               std::regex::icase | std::regex::ECMAScript);
    return r;
}
static const std::wregex& RxScript() {
    static const std::wregex r(LR"(\.(vbs|vbe|js|jse|wsf|wsh|hta|ps1|bat|cmd)$)", std::regex::icase | std::regex::ECMAScript);
    return r;
}

static bool RxFind(const std::wstring& s, const std::wregex& r) {
    if (s.empty()) return false;
    try { return std::regex_search(s, r); } catch (...) { return false; }
}

static std::wstring NormalizePath(std::wstring p) {
    p = TrimSpaces(ExpandEnv(p));
    while (!p.empty() && p.front() == L'"') p.erase(0, 1);
    while (!p.empty() && p.back() == L'"') p.pop_back();
    if (StartsWithI(p, L"\\??\\") || StartsWithI(p, L"\\\\?\\")) p = p.substr(4);
    if (StartsWithI(p, L"\\SystemRoot\\")) p = WinDir() + p.substr(11);
    if (StartsWithI(p, L"SystemRoot\\")) p = WinDir() + p.substr(10);
    if (StartsWithI(p, L"system32\\")) p = WinDir() + L"\\" + p;
    return p;
}

static std::wstring SearchExe(const std::wstring& p, const wchar_t* ext = L".exe") {
    bool rooted = (p.size() >= 2 && p[1] == L':') || StartsWithI(p, L"\\\\");
    if (p.empty() || rooted) return p;
    wchar_t buf[MAX_PATH] = {};
    if (SearchPathW(nullptr, p.c_str(), ext, MAX_PATH, buf, nullptr)) return buf;
    std::wstring s32 = WinDir() + L"\\System32\\" + p;
    if (FileExists(s32)) return s32;
    return p;
}

// Primer ejecutable de una línea de comandos
static std::wstring ExtractPath(const std::wstring& cmd0) {
    std::wstring c = TrimSpaces(ExpandEnv(TrimSpaces(cmd0)));
    if (c.empty()) return L"";
    std::wstring p;
    if (c[0] == L'"') {
        size_t e = c.find(L'"', 1);
        p = c.substr(1, e == std::wstring::npos ? std::wstring::npos : e - 1);
    } else {
        static const std::wregex rx(LR"(^(.+?\.(exe|com|bat|cmd|ps1|vbs|js|dll|scr|lnk|sys|cpl|ocx|hta))(\s|$|,|"))", std::regex::icase | std::regex::ECMAScript);
        std::wsmatch m;
        bool ok = false;
        try { ok = std::regex_search(c, m, rx); } catch (...) {}
        if (ok) p = m[1].str();
        else p = c.substr(0, c.find_first_of(L" \t,"));
    }
    return SearchExe(NormalizePath(p));
}

// El archivo que importa: la DLL de rundll32/regsvr32 o el script de wscript/cscript/mshta/powershell -File
// Lo que viene después del programa anfitrión (rundll32.exe, powershell...) en el comando
static std::wstring ArgsAfterHost(const std::wstring& c, const std::wstring& host) {
    std::wstring lc = Lower(c), stem = host.substr(0, host.size() - 4);
    size_t p = lc.find(stem);
    if (p == std::wstring::npos) return c;
    p += stem.size();
    if (lc.compare(p, 4, L".exe") == 0) p += 4;
    if (p < c.size() && c[p] == L'"') ++p;
    return c.substr(p);
}

static std::wstring FirstMatch(const std::wsmatch& m) {
    for (size_t i = 1; i < m.size(); ++i) if (m[i].matched) return m[i].str();
    return L"";
}

static std::wstring TargetOf(const std::wstring& cmd) {
    std::wstring exe = ExtractPath(cmd);
    std::wstring n = Lower(FileNameOf(exe));
    std::wstring c = ExpandEnv(cmd);
    std::wsmatch m;
    if (n == L"rundll32.exe" || n == L"regsvr32.exe") {
        std::wstring rest = ArgsAfterHost(c, n);
        static const std::wregex rxDll(LR"RX((?:"((?:[A-Za-z]:\\|\\\\)[^"]+?\.(?:dll|ocx|cpl|tmp|dat))"|([A-Za-z]:\\[^,"]+?\.(?:dll|ocx|cpl|tmp|dat))|(?:^|[\s"])([^\s,"\\/:]+\.(?:dll|ocx|cpl))))RX",
                                       std::regex::icase | std::regex::ECMAScript);
        try { if (std::regex_search(rest, m, rxDll)) return SearchExe(NormalizePath(FirstMatch(m)), L".dll"); } catch (...) {}
    } else if (n == L"wscript.exe" || n == L"cscript.exe" || n == L"mshta.exe" || n == L"powershell.exe" || n == L"pwsh.exe" || n == L"cmd.exe") {
        std::wstring rest = ArgsAfterHost(c, n);
        static const std::wregex rxScr(LR"RX((?:"((?:[A-Za-z]:\\|\\\\)[^"]+?\.(?:vbs|vbe|js|jse|wsf|hta|ps1|bat|cmd))"|([A-Za-z]:\\[^"]+?\.(?:vbs|vbe|js|jse|wsf|hta|ps1|bat|cmd))(?=\s|"|$)|(?:^|[\s"])([^\s"\\/:]+\.(?:vbs|vbe|js|jse|wsf|hta|ps1|bat|cmd))(?=\s|"|$)))RX",
                                       std::regex::icase | std::regex::ECMAScript);
        try { if (std::regex_search(rest, m, rxScr)) return NormalizePath(FirstMatch(m)); } catch (...) {}
    }
    return exe;
}
