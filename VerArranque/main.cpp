// =====================================================================
//  VerArranque - Qué programas se inician solos con Windows (forense)
//  Created by @tio.sistemas (TikTok)
//
//  Revisa los lugares que usa Windows (y el malware) para arrancar cosas solas:
//    - Registro: Run, RunOnce, RunServices, Policies\Explorer\Run (todos los usuarios)
//    - Carpetas de Inicio de cada usuario y la común
//    - Winlogon (Shell, Userinit), AutoRun de cmd.exe, Windows\Load
//    - Servicios automáticos (con la ServiceDll de los svchost) y drivers
//    - Tareas programadas (con disparadores, usuario, autor y última ejecución)
//    - Secuestro de programas: Image File Execution Options (Debugger) y SilentProcessExit
//    - DLLs inyectadas: AppInit_DLLs, paquetes LSA, monitores de impresión, NetSh
//    - BootExecute (antes de que arranque Windows) y Active Setup
//    - Persistencia por WMI (consumidores de eventos)
//  Para cada entrada verifica la firma digital, lee fabricante y fechas, y marca
//  lo sospechoso. SOLO LEE: no borra ni cambia nada del sistema.
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "firma.h"
#include <sddl.h>

// ---------------------------------------------------------------------
//  Identificadores
// ---------------------------------------------------------------------
enum {
    IDC_LBLFILTER = 101, IDC_FILTER, IDC_CAT, IDC_HIDEMS, IDC_SUSP, IDC_RESCAN, IDC_EXPORT, IDC_ADMIN,
    IDC_LIST, IDC_DETAIL, IDC_STATUS, IDC_INFO,
    IDM_OPENLOC = 201, IDM_OPENFOLDER, IDM_PROPS, IDM_HASH, IDM_VT, IDM_COPYROW, IDM_COPYPATH, IDM_COPYCMD,
    IDM_EXPCSV, IDM_EXPTXT, IDM_REFRESH, IDM_FOCUSFILTER, IDM_CLEARFILTER,
};

enum { R_ALTO = 0, R_MEDIO, R_BAJO, R_OK, R_PEND };

enum { CT_RUN, CT_INICIO, CT_WINLOGON, CT_SERV, CT_DRV, CT_TAREA, CT_IFEO, CT_DLL, CT_BOOT, CT_ACTSETUP, CT_WMI, NCAT };
static const wchar_t* kCatNames[NCAT] = {
    L"Registro (Run)", L"Carpeta Inicio", L"Winlogon y shell", L"Servicios", L"Drivers", L"Tareas programadas",
    L"Secuestro (IFEO)", L"DLLs inyectadas", L"BootExecute", L"Active Setup", L"WMI",
};

enum { C_RISK, C_CAT, C_NAME, C_STATE, C_PATH, C_SIG, C_COMPANY, C_MOTIVE, C_FTIME, C_LTIME, C_LOC, C_CMD, NCOLS };
struct ColDef { const wchar_t* name; int w; };
static const ColDef kCols[NCOLS] = {
    { L"Riesgo", 70 }, { L"Categor\u00eda", 125 }, { L"Nombre", 210 }, { L"Estado", 150 }, { L"Archivo", 300 },
    { L"Firma", 200 }, { L"Fabricante", 160 }, { L"Motivo", 280 }, { L"Fecha del archivo", 120 },
    { L"Modificado (registro/tarea)", 160 }, { L"Ubicaci\u00f3n", 330 }, { L"Comando", 400 },
};

// ---------------------------------------------------------------------
//  Datos
// ---------------------------------------------------------------------
struct Entry {
    int cat = 0;
    std::wstring name, location, regPath, filePath, cmd, path, state, extra;
    bool enabled = true, running = false;
    FILETIME locTime = {};
    std::vector<std::pair<int, std::wstring>> base;    // motivos que salen del comando / la ubicación
    bool sigDone = false;
    int sig = SIG_NOPATH;
    std::wstring signer;
    FileData fd;
    bool isMs = false;
    int risk = R_PEND;
    std::wstring motive, sha, hay;
};

struct EntriesMsg { std::vector<Entry> e; std::vector<std::wstring> notes; };
struct SigUpdate { int idx; int sig; std::wstring signer; FileData fd; };
struct HashResult { LONG gen; int idx; std::wstring sha; bool openVt; };

static std::vector<Entry> g_entries;
static std::vector<std::wstring> g_notes;
static std::vector<int> g_view;
static volatile LONG g_gen = 0;
static bool g_busy = false;
static int g_sigTotal = 0, g_sigDoneN = 0;
static std::wstring g_progress;
static ULONGLONG g_scanStart = 0;
static double g_scanSecs = 0;
static SYSTEMTIME g_scanTime = {};

static bool g_hideMs = true, g_onlySusp = false;
static int g_catFilter = -1;
static int g_sortCol = C_RISK;
static bool g_sortAsc = true;
static std::vector<std::wstring> g_terms;

static HWND g_hLblFilter, g_hFilter, g_hCat, g_hHideMs, g_hSusp, g_hRescan, g_hExport, g_hAdmin, g_hList, g_hDetail, g_hStatus, g_hInfo;
static HACCEL g_hAccel;

// ---------------------------------------------------------------------
//  Utilidades
// ---------------------------------------------------------------------
static ULONGLONG FtVal(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }

static std::wstring FtText(const FILETIME& ft) {
    if (!FtVal(ft)) return L"";
    FILETIME lf;
    SYSTEMTIME st;
    FileTimeToLocalFileTime(&ft, &lf);
    FileTimeToSystemTime(&lf, &st);
    return Fmt(L"%02d/%02d/%04d %02d:%02d", st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute);
}

static std::wstring RiskText(int r) {
    switch (r) {
    case R_ALTO: return L"ALTO";
    case R_MEDIO: return L"MEDIO";
    case R_BAJO: return L"BAJO";
    case R_OK: return L"OK";
    default: return L"\u2026";
    }
}
static COLORREF RiskColor(int r) {
    return r == R_ALTO ? K_RED : r == R_MEDIO ? K_ORANGE : r == R_BAJO ? K_YELLOW : r == R_OK ? K_GREEN : K_DIM;
}

static std::wstring SigCell(const Entry& e) {
    if (e.path.empty()) return L"";
    if (!e.sigDone) return L"verificando...";
    switch (e.sig) {
    case SIG_VALID: return L"\u2714 " + (e.signer.empty() ? std::wstring(L"Firma v\u00e1lida") : e.signer);
    case SIG_NONE: return L"\u2716 Sin firma v\u00e1lida";
    case SIG_MISSING: return L"\u2716 El archivo no existe";
    default: return L"";
    }
}

static std::wstring Cell(const Entry& e, int c) {
    switch (c) {
    case C_RISK: return RiskText(e.risk);
    case C_CAT: return kCatNames[e.cat];
    case C_NAME: return e.name;
    case C_STATE: return e.state;
    case C_PATH: return e.path;
    case C_SIG: return SigCell(e);
    case C_COMPANY: return e.fd.company;
    case C_MOTIVE: return e.motive;
    case C_FTIME: return FtText(e.fd.modified);
    case C_LTIME: return FtText(e.locTime);
    case C_LOC: return e.location;
    case C_CMD: return e.cmd;
    }
    return L"";
}

static void ComputeRisk(Entry& e) {
    e.isMs = e.sigDone && e.sig == SIG_VALID && ContainsI(e.signer, L"Microsoft") && !ContainsI(e.signer, L"Hardware Compatibility");
    auto rs = e.base;
    // Tareas propias de Windows firmadas por Microsoft: las señales "medias" (script, ventana
    // oculta...) son normales ahí y solo meten ruido. Las de riesgo ALTO se mantienen.
    if (e.isMs && e.cat == CT_TAREA && StartsWithI(e.name, L"\\Microsoft\\Windows\\"))
        rs.erase(std::remove_if(rs.begin(), rs.end(), [](const std::pair<int, std::wstring>& x) { return x.first == R_MEDIO; }), rs.end());
    if (e.sigDone && !e.path.empty()) {
        if (e.sig == SIG_MISSING) rs.push_back({ R_BAJO, L"el archivo ya no existe (entrada hu\u00e9rfana)" });
        else if (e.sig == SIG_NONE) rs.push_back({ R_MEDIO, L"archivo SIN firma digital v\u00e1lida" });
    }
    int r = e.sigDone || e.path.empty() ? R_OK : R_PEND;
    for (auto& x : rs) r = std::min(r, x.first);
    std::stable_sort(rs.begin(), rs.end(), [](const std::pair<int, std::wstring>& a, const std::pair<int, std::wstring>& b) { return a.first < b.first; });
    std::wstring m;
    for (auto& x : rs) { if (!m.empty()) m += L"; "; m += x.second; }
    e.risk = r;
    e.motive = m;
    std::wstring h;
    for (int c = 0; c < NCOLS; ++c) { h += Cell(e, c); h += L'|'; }
    h += e.extra + L"|" + e.fd.desc + L"|" + e.signer + L"|" + e.sha;
    e.hay = Lower(h);
}

// ---------------------------------------------------------------------
//  Registro
// ---------------------------------------------------------------------
struct RegVal { std::wstring name; DWORD type = 0; std::wstring str; std::vector<std::wstring> multi; std::vector<BYTE> raw; };

static std::vector<RegVal> RegValues(HKEY root, const std::wstring& path, REGSAM view) {
    std::vector<RegVal> out;
    HKEY h;
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_READ | view, &h) != ERROR_SUCCESS) return out;
    for (DWORD i = 0;; ++i) {
        wchar_t name[16384];
        DWORD nl = 16384, type = 0, dl = 0;
        LONG r = RegEnumValueW(h, i, name, &nl, nullptr, &type, nullptr, &dl);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS && r != ERROR_MORE_DATA) break;
        std::vector<BYTE> data(dl + 4, 0);
        nl = 16384;
        DWORD dl2 = dl;
        if (RegEnumValueW(h, i, name, &nl, nullptr, &type, data.data(), &dl2) != ERROR_SUCCESS) continue;
        RegVal v;
        v.name = name;
        v.type = type;
        data.resize(dl2);
        v.raw = data;
        if (type == REG_SZ || type == REG_EXPAND_SZ) {
            v.str.assign((const wchar_t*)data.data(), dl2 / sizeof(wchar_t));
            while (!v.str.empty() && v.str.back() == 0) v.str.pop_back();
        } else if (type == REG_MULTI_SZ) {
            const wchar_t* p = (const wchar_t*)data.data();
            size_t n = dl2 / sizeof(wchar_t), a = 0;
            for (size_t k = 0; k <= n; ++k)
                if (k == n || p[k] == 0) {
                    if (k > a) v.multi.push_back(std::wstring(p + a, k - a));
                    a = k + 1;
                }
            for (auto& s : v.multi) { if (!v.str.empty()) v.str += L"  "; v.str += s; }
        }
        out.push_back(v);
    }
    RegCloseKey(h);
    return out;
}

static std::vector<std::wstring> RegSubkeys(HKEY root, const std::wstring& path, REGSAM view) {
    std::vector<std::wstring> out;
    HKEY h;
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_READ | view, &h) != ERROR_SUCCESS) return out;
    for (DWORD i = 0;; ++i) {
        wchar_t name[512];
        DWORD nl = 512;
        if (RegEnumKeyExW(h, i, name, &nl, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        out.push_back(name);
    }
    RegCloseKey(h);
    return out;
}

static bool RegGet(HKEY root, const std::wstring& path, const wchar_t* name, REGSAM view, RegVal& out) {
    for (auto& v : RegValues(root, path, view))
        if (EqualsI(v.name, name ? name : L"")) { out = v; return true; }
    return false;
}

static std::wstring RegStr(HKEY root, const std::wstring& path, const wchar_t* name, REGSAM view = KEY_WOW64_64KEY) {
    RegVal v;
    return RegGet(root, path, name, view, v) ? v.str : L"";
}

static DWORD RegDword(HKEY root, const std::wstring& path, const wchar_t* name, DWORD def, REGSAM view = KEY_WOW64_64KEY) {
    RegVal v;
    if (RegGet(root, path, name, view, v) && v.type == REG_DWORD && v.raw.size() >= 4) return *(const DWORD*)v.raw.data();
    return def;
}

static FILETIME RegKeyTime(HKEY root, const std::wstring& path, REGSAM view) {
    FILETIME ft = {};
    HKEY h;
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_READ | view, &h) == ERROR_SUCCESS) {
        RegQueryInfoKeyW(h, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &ft);
        RegCloseKey(h);
    }
    return ft;
}

// Una "colmena": HKLM o la de cada usuario cargado en HKEY_USERS
struct Hive {
    HKEY root;
    std::wstring prefix;   // "S-1-5-21-...\\" para HKEY_USERS
    std::wstring label;    // HKLM, HKCU o HKU\usuario
    std::wstring regRoot;  // raíz para regedit
    bool machine;
};

static std::wstring CurrentUserSid() {
    HANDLE t = nullptr;
    std::wstring r;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) return r;
    DWORD n = 0;
    GetTokenInformation(t, TokenUser, nullptr, 0, &n);
    std::vector<BYTE> b(n + 16);
    if (GetTokenInformation(t, TokenUser, b.data(), (DWORD)b.size(), &n)) {
        LPWSTR s = nullptr;
        if (ConvertSidToStringSidW(((TOKEN_USER*)b.data())->User.Sid, &s) && s) { r = s; LocalFree(s); }
    }
    CloseHandle(t);
    return r;
}

static std::wstring SidUser(const std::wstring& sid) {
    PSID p = nullptr;
    std::wstring r = sid;
    if (ConvertStringSidToSidW(sid.c_str(), &p) && p) {
        wchar_t name[256], dom[256];
        DWORD nn = 256, dn = 256;
        SID_NAME_USE use;
        if (LookupAccountSidW(nullptr, p, name, &nn, dom, &dn, &use)) r = name;
        LocalFree(p);
    }
    return r;
}

static std::vector<Hive> Hives() {
    std::vector<Hive> h;
    h.push_back({ HKEY_LOCAL_MACHINE, L"", L"HKLM", L"HKEY_LOCAL_MACHINE\\", true });
    std::wstring me = CurrentUserSid();
    bool meFound = false;
    for (auto& sid : RegSubkeys(HKEY_USERS, L"", 0)) {
        if (sid.find(L"_Classes") != std::wstring::npos) continue;
        if (!StartsWithI(sid, L"S-1-5-21-") && sid != L"S-1-5-18" && sid != L"S-1-5-19" && sid != L"S-1-5-20") continue;
        if (EqualsI(sid, me)) {
            meFound = true;
            h.push_back({ HKEY_USERS, sid + L"\\", L"HKCU", L"HKEY_CURRENT_USER\\", false });
        } else {
            h.push_back({ HKEY_USERS, sid + L"\\", L"HKU\\" + SidUser(sid), L"HKEY_USERS\\" + sid + L"\\", false });
        }
    }
    if (!meFound) h.push_back({ HKEY_CURRENT_USER, L"", L"HKCU", L"HKEY_CURRENT_USER\\", false });
    return h;
}

// ---------------------------------------------------------------------
//  Recolección (hilo aparte)
// ---------------------------------------------------------------------
static const GUID kCLSID_TaskScheduler = { 0x0f87369f, 0xa4e5, 0x4cfc, { 0xbd, 0x3e, 0x73, 0xe6, 0x15, 0x45, 0x72, 0xdd } };
static const GUID kIID_ITaskService = { 0x2faba4c7, 0x4da9, 0x4013, { 0x96, 0x97, 0x20, 0xcc, 0x3f, 0xd4, 0x0f, 0x85 } };
static const GUID kIID_IExecAction = { 0x4c3d624d, 0xfd6b, 0x49a3, { 0xb9, 0xb7, 0x09, 0xcb, 0x3c, 0xd3, 0xf0, 0x47 } };
static const GUID kIID_IComHandlerAction = { 0x6d2fd252, 0x75c5, 0x4f66, { 0x90, 0xba, 0x2a, 0x7d, 0x8c, 0xc3, 0x03, 0x9f } };

// IComHandlerAction no viene en los encabezados de MinGW: se declara aquí (mismo orden que en taskschd.idl)
struct IComHandlerActionX : public IAction {
    virtual HRESULT STDMETHODCALLTYPE get_ClassId(BSTR* p) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ClassId(BSTR v) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Data(BSTR* p) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Data(BSTR v) = 0;
};

static std::wstring Bstr(BSTR b) { std::wstring s = b ? b : L""; if (b) SysFreeString(b); return s; }

struct Collector {
    LONG gen;
    std::vector<Entry> out;
    std::vector<std::wstring> notes;
    std::vector<Hive> hives;

    bool Stale() const { return g_gen != gen; }

    void Progress(const std::wstring& s) {
        auto* p = new std::wstring(s);
        if (!PostMessageW(g_hWnd, WM_APP_PROGRESS, (WPARAM)gen, (LPARAM)p)) delete p;
    }

    Entry& Add(int cat, const std::wstring& name, const std::wstring& location, const std::wstring& regPath,
               const std::wstring& cmd, FILETIME t, const std::wstring& pathOverride = L"") {
        Entry e;
        e.cat = cat;
        e.name = name;
        e.location = location;
        e.regPath = regPath;
        e.cmd = TrimSpaces(cmd);
        e.locTime = t;
        e.path = pathOverride.empty() ? TargetOf(e.cmd) : pathOverride;
        e.state = L"Habilitado";
        const std::wstring& c = e.cmd;
        if (RxFind(c, RxComandoOculto())) e.base.push_back({ R_ALTO, L"comando oculto o codificado (t\u00edpico de malware)" });
        else if (RxFind(c, RxVentanaOculta())) e.base.push_back({ R_MEDIO, L"se ejecuta con la ventana oculta" });
        if (RxFind(c, RxLolbin())) e.base.push_back({ R_MEDIO, L"usa una herramienta de Windows para lanzar scripts (mshta/wscript/rundll32...)" });
        if (RxFind(e.path, RxScript())) e.base.push_back({ R_MEDIO, L"ejecuta un script" });
        if (RxFind(e.path, RxRutaSospechosa())) e.base.push_back({ R_ALTO, L"se ejecuta desde una carpeta temporal, Descargas o P\u00fablica" });
        out.push_back(std::move(e));
        return out.back();
    }

    // Estado "deshabilitado" que pone el Administrador de tareas (StartupApproved)
    struct Approved { bool disabled; FILETIME when; };
    std::map<std::wstring, Approved> LoadApproved(const Hive& hv, const wchar_t* sub) {
        std::map<std::wstring, Approved> m;
        std::wstring p = hv.prefix + L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\" + sub;
        for (auto& v : RegValues(hv.root, p, KEY_WOW64_64KEY)) {
            if (v.type != REG_BINARY || v.raw.empty()) continue;
            Approved a = { (v.raw[0] & 1) != 0, {} };
            if (v.raw.size() >= 12) memcpy(&a.when, v.raw.data() + 4, sizeof(FILETIME));
            m[Lower(v.name)] = a;
        }
        return m;
    }
    static void ApplyApproved(Entry& e, const std::map<std::wstring, Approved>& m, const std::wstring& key) {
        auto it = m.find(Lower(key));
        if (it == m.end() || !it->second.disabled) return;
        e.enabled = false;
        e.state = L"Deshabilitado";
        if (FtVal(it->second.when)) e.state += L" (" + FtText(it->second.when) + L")";
    }

    void Run() {
        Progress(L"Leyendo el registro (Run, RunOnce)...");
        struct K { const wchar_t* path; const wchar_t* approved; const wchar_t* label; };
        static const K keys[] = {
            { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", L"Run", nullptr },
            { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunOnce", nullptr, L"Se ejecuta una vez" },
            { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunServices", nullptr, nullptr },
            { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\RunServicesOnce", nullptr, L"Se ejecuta una vez" },
            { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer\\Run", nullptr, L"Por pol\u00edtica" },
            { L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run", L"Run32", nullptr },
            { L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\RunOnce", nullptr, L"Se ejecuta una vez" },
            { L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer\\Run", nullptr, L"Por pol\u00edtica" },
        };
        for (auto& hv : hives) {
            auto ap = LoadApproved(hv, L"Run"), ap32 = LoadApproved(hv, L"Run32");
            for (auto& k : keys) {
                std::wstring p = hv.prefix + k.path;
                FILETIME t = RegKeyTime(hv.root, p, KEY_WOW64_64KEY);
                for (auto& v : RegValues(hv.root, p, KEY_WOW64_64KEY)) {
                    if (v.str.empty() || (v.type != REG_SZ && v.type != REG_EXPAND_SZ)) continue;
                    Entry& e = Add(CT_RUN, v.name.empty() ? L"(predeterminado)" : v.name, hv.label + L"\\" + k.path, hv.regRoot + k.path, v.str, t);
                    if (k.label) e.state = k.label;
                    if (k.approved) ApplyApproved(e, wcscmp(k.approved, L"Run32") == 0 ? ap32 : ap, v.name);
                }
            }
        }
    }

    std::wstring ResolveLnk(const std::wstring& full, std::wstring& args) {
        std::wstring target;
        IShellLinkW* sl = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl)) && sl) {
            IPersistFile* pf = nullptr;
            if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf)) && pf) {
                if (SUCCEEDED(pf->Load(full.c_str(), STGM_READ))) {
                    wchar_t t[MAX_PATH * 2] = {}, a[4096] = {};
                    sl->GetPath(t, MAX_PATH * 2, nullptr, SLGP_RAWPATH);
                    sl->GetArguments(a, 4096);
                    target = ExpandEnv(t);
                    args = a;
                }
                pf->Release();
            }
            sl->Release();
        }
        return target;
    }

    void StartupDir(const std::wstring& dir, const std::wstring& who, const std::map<std::wstring, Approved>& ap) {
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileW((dir + L"\\*").c_str(), &fd);
        if (f == INVALID_HANDLE_VALUE) return;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring n = fd.cFileName;
            if (EqualsI(n, L"desktop.ini")) continue;
            std::wstring full = dir + L"\\" + n, cmd = L"\"" + full + L"\"", target;
            bool lnk = n.size() > 4 && EqualsI(n.substr(n.size() - 4), L".lnk");
            if (lnk) {
                std::wstring args;
                target = ResolveLnk(full, args);
                if (!target.empty()) cmd = TrimSpaces(L"\"" + target + L"\" " + args);
            }
            Entry& e = Add(CT_INICIO, n, L"Inicio de " + who + L": " + dir, L"", cmd, fd.ftLastWriteTime);
            e.filePath = full;
            if (lnk && target.empty()) e.path = full;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) e.base.push_back({ R_MEDIO, L"archivo oculto en la carpeta Inicio" });
            ApplyApproved(e, ap, n);
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }

    void Startup() {
        Progress(L"Revisando las carpetas de Inicio...");
        std::map<std::wstring, Approved> none;
        std::wstring pl = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\ProfileList";
        for (auto& sid : RegSubkeys(HKEY_LOCAL_MACHINE, pl, KEY_WOW64_64KEY)) {
            if (!StartsWithI(sid, L"S-1-5-21-")) continue;
            std::wstring prof = ExpandEnv(RegStr(HKEY_LOCAL_MACHINE, pl + L"\\" + sid, L"ProfileImagePath"));
            if (prof.empty()) continue;
            std::map<std::wstring, Approved> ap;
            for (auto& hv : hives) if (!hv.machine && StartsWithI(hv.prefix, sid + L"\\")) ap = LoadApproved(hv, L"StartupFolder");
            StartupDir(prof + L"\\AppData\\Roaming\\Microsoft\\Windows\\Start Menu\\Programs\\Startup", FileNameOf(prof), ap);
        }
        wchar_t dir[MAX_PATH] = {};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_COMMON_STARTUP, nullptr, 0, dir)))
            StartupDir(dir, L"todos los usuarios", LoadApproved(hives[0], L"StartupFolder"));
    }

    void Winlogon() {
        Progress(L"Revisando Winlogon y shell...");
        const std::wstring wl = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon";
        FILETIME t = RegKeyTime(HKEY_LOCAL_MACHINE, wl, KEY_WOW64_64KEY);
        static const std::wregex rxShell(LR"(^\s*explorer\.exe\s*,?\s*$)", std::regex::icase | std::regex::ECMAScript);
        static const std::wregex rxInit(LR"(^\s*([a-z]:\\windows\\system32\\)?userinit\.exe\s*,?\s*$)", std::regex::icase | std::regex::ECMAScript);
        for (const wchar_t* v : { L"Shell", L"Userinit", L"Taskman", L"AppSetup" }) {
            std::wstring val = RegStr(HKEY_LOCAL_MACHINE, wl, v);
            if (TrimSpaces(val).empty()) continue;
            std::wstring first = val.substr(0, val.find(L','));
            Entry& e = Add(CT_WINLOGON, std::wstring(L"Winlogon ") + v, L"HKLM\\" + wl, L"HKEY_LOCAL_MACHINE\\" + wl, val, t, ExtractPath(first));
            if (!wcscmp(v, L"Shell") && !RxFind(val, rxShell)) e.base.push_back({ R_ALTO, L"Shell cambiado (lo normal es explorer.exe)" });
            if (!wcscmp(v, L"Userinit") && !RxFind(val, rxInit)) e.base.push_back({ R_ALTO, L"Userinit cambiado (lo normal es solo userinit.exe)" });
            if (!wcscmp(v, L"Taskman") || !wcscmp(v, L"AppSetup")) e.base.push_back({ R_MEDIO, L"valor poco com\u00fan en Winlogon" });
        }
        for (auto& hv : hives) {
            if (hv.machine) continue;
            std::wstring p = hv.prefix + wl;
            std::wstring sh = RegStr(hv.root, p, L"Shell");
            if (!TrimSpaces(sh).empty()) {
                Entry& e = Add(CT_WINLOGON, L"Winlogon Shell (usuario)", hv.label + L"\\" + wl, hv.regRoot + wl, sh, RegKeyTime(hv.root, p, KEY_WOW64_64KEY));
                e.base.push_back({ R_ALTO, L"Shell propio del usuario: reemplaza al escritorio de Windows" });
            }
            std::wstring w = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Windows";
            for (const wchar_t* v : { L"Load", L"Run" }) {
                std::wstring val = RegStr(hv.root, hv.prefix + w, v);
                if (TrimSpaces(val).empty()) continue;
                Entry& e = Add(CT_WINLOGON, std::wstring(L"Windows\\") + v, hv.label + L"\\" + w, hv.regRoot + w, val, RegKeyTime(hv.root, hv.prefix + w, KEY_WOW64_64KEY));
                e.base.push_back({ R_ALTO, L"valor antiguo de arranque que casi solo usa el malware" });
            }
        }
        const std::wstring cp = L"SOFTWARE\\Microsoft\\Command Processor", cp32 = L"SOFTWARE\\WOW6432Node\\Microsoft\\Command Processor";
        for (auto& hv : hives)
            for (const std::wstring& k : { cp, cp32 }) {
                if (!hv.machine && k == cp32) continue;
                std::wstring val = RegStr(hv.root, hv.prefix + k, L"AutoRun");
                if (TrimSpaces(val).empty()) continue;
                Entry& e = Add(CT_WINLOGON, L"cmd.exe AutoRun", hv.label + L"\\" + k, hv.regRoot + k, val, RegKeyTime(hv.root, hv.prefix + k, KEY_WOW64_64KEY));
                e.base.push_back({ R_MEDIO, L"se ejecuta cada vez que se abre cmd.exe" });
            }
    }

    void Services() {
        Progress(L"Revisando servicios y drivers...");
        SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
        if (!scm) { notes.push_back(L"no se pudo abrir el administrador de servicios"); return; }
        DWORD need = 0, count = 0, resume = 0;
        EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32 | SERVICE_DRIVER, SERVICE_STATE_ALL, nullptr, 0, &need, &count, &resume, nullptr);
        std::vector<BYTE> buf(need + 8192);
        resume = 0;
        if (EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32 | SERVICE_DRIVER, SERVICE_STATE_ALL, buf.data(), (DWORD)buf.size(), &need, &count, &resume, nullptr)) {
            auto* list = (ENUM_SERVICE_STATUS_PROCESSW*)buf.data();
            for (DWORD i = 0; i < count && !Stale(); ++i) {
                SC_HANDLE s = OpenServiceW(scm, list[i].lpServiceName, SERVICE_QUERY_CONFIG);
                if (!s) continue;
                DWORD n2 = 0;
                QueryServiceConfigW(s, nullptr, 0, &n2);
                std::vector<BYTE> cb(n2 + 64);
                auto* cfg = (QUERY_SERVICE_CONFIGW*)cb.data();
                if (n2 && QueryServiceConfigW(s, cfg, (DWORD)cb.size(), &n2) && cfg->dwStartType <= SERVICE_AUTO_START) {
                    std::wstring svc = list[i].lpServiceName;
                    bool drv = (cfg->dwServiceType & SERVICE_DRIVER) != 0;
                    std::wstring key = L"SYSTEM\\CurrentControlSet\\Services\\" + svc;
                    std::wstring bin = cfg->lpBinaryPathName ? cfg->lpBinaryPathName : L"";
                    std::wstring path;
                    if (drv && TrimSpaces(bin).empty()) path = WinDir() + L"\\System32\\drivers\\" + svc + L".sys";
                    std::wstring dll = RegStr(HKEY_LOCAL_MACHINE, key + L"\\Parameters", L"ServiceDll");
                    if (dll.empty()) dll = RegStr(HKEY_LOCAL_MACHINE, key, L"ServiceDll");
                    if (!dll.empty()) path = NormalizePath(dll);
                    std::wstring disp = list[i].lpDisplayName ? list[i].lpDisplayName : svc;
                    Entry& e = Add(drv ? CT_DRV : CT_SERV, disp == svc ? svc : disp + L" (" + svc + L")", L"HKLM\\" + key,
                                   L"HKEY_LOCAL_MACHINE\\" + key, bin, RegKeyTime(HKEY_LOCAL_MACHINE, key, KEY_WOW64_64KEY), path);
                    if (e.path.empty() && drv) e.path = SearchExe(NormalizePath(ExtractPath(bin)), L".sys");
                    std::wstring st = cfg->dwStartType == SERVICE_BOOT_START ? L"Arranque (boot)"
                                    : cfg->dwStartType == SERVICE_SYSTEM_START ? L"Sistema"
                                    : RegDword(HKEY_LOCAL_MACHINE, key, L"DelayedAutostart", 0) ? L"Autom\u00e1tico (retrasado)" : L"Autom\u00e1tico";
                    e.running = list[i].ServiceStatusProcess.dwCurrentState == SERVICE_RUNNING;
                    e.state = st + (e.running ? L" \u00b7 en ejecuci\u00f3n" : L" \u00b7 detenido");
                    if (!dll.empty()) e.extra = L"ServiceDll: " + dll;
                    if (cfg->lpServiceStartName && *cfg->lpServiceStartName)
                        e.extra += (e.extra.empty() ? L"" : L"   \u00b7   ") + std::wstring(L"Cuenta: ") + cfg->lpServiceStartName;
                }
                CloseServiceHandle(s);
            }
        }
        CloseServiceHandle(scm);
    }

    std::wstring TriggerText(ITaskDefinition* def) {
        std::wstring r;
        ITriggerCollection* tc = nullptr;
        if (SUCCEEDED(def->get_Triggers(&tc)) && tc) {
            LONG n = 0;
            tc->get_Count(&n);
            for (LONG i = 1; i <= n; ++i) {
                ITrigger* t = nullptr;
                if (FAILED(tc->get_Item(i, &t)) || !t) continue;
                TASK_TRIGGER_TYPE2 ty = TASK_TRIGGER_EVENT;
                t->get_Type(&ty);
                const wchar_t* s = L"otro";
                switch ((int)ty) {
                case 0: s = L"evento"; break;
                case 1: s = L"una vez"; break;
                case 2: s = L"diaria"; break;
                case 3: s = L"semanal"; break;
                case 4: case 5: s = L"mensual"; break;
                case 6: s = L"inactividad"; break;
                case 7: s = L"al crearla"; break;
                case 8: s = L"AL ARRANCAR"; break;
                case 9: s = L"AL INICIAR SESI\u00d3N"; break;
                case 11: s = L"cambio de sesi\u00f3n"; break;
                }
                if (r.find(s) == std::wstring::npos) { if (!r.empty()) r += L", "; r += s; }
                t->Release();
            }
            tc->Release();
        }
        return r.empty() ? L"sin disparadores" : r;
    }

    void TasksIn(ITaskFolder* folder) {
        if (Stale()) return;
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
                BSTR b = nullptr;
                t->get_Path(&b);
                std::wstring tpath = Bstr(b);
                TASK_STATE st = TASK_STATE_UNKNOWN;
                t->get_State(&st);
                DATE last = 0;
                t->get_LastRunTime(&last);
                ITaskDefinition* def = nullptr;
                if (SUCCEEDED(t->get_Definition(&def)) && def) {
                    std::wstring trig = TriggerText(def), user, author;
                    bool hidden = false;
                    IPrincipal* pr = nullptr;
                    if (SUCCEEDED(def->get_Principal(&pr)) && pr) {
                        b = nullptr;
                        pr->get_UserId(&b);
                        user = Bstr(b);
                        TASK_RUNLEVEL_TYPE rl = TASK_RUNLEVEL_LUA;
                        pr->get_RunLevel(&rl);
                        if (rl == TASK_RUNLEVEL_HIGHEST) user += L" (m\u00e1ximos privilegios)";
                        pr->Release();
                    }
                    IRegistrationInfo* ri = nullptr;
                    if (SUCCEEDED(def->get_RegistrationInfo(&ri)) && ri) {
                        b = nullptr;
                        ri->get_Author(&b);
                        author = Bstr(b);
                        ri->Release();
                    }
                    ITaskSettings* ts = nullptr;
                    if (SUCCEEDED(def->get_Settings(&ts)) && ts) {
                        VARIANT_BOOL h = VARIANT_FALSE;
                        ts->get_Hidden(&h);
                        hidden = h != VARIANT_FALSE;
                        ts->Release();
                    }
                    std::wstring lastTxt;
                    if (last > 1.0) {
                        SYSTEMTIME s;
                        if (VariantTimeToSystemTime(last, &s) && s.wYear > 2000)
                            lastTxt = Fmt(L"%02d/%02d/%04d %02d:%02d", s.wDay, s.wMonth, s.wYear, s.wHour, s.wMinute);
                    }
                    std::wstring extra = L"Disparadores: " + trig;
                    if (!user.empty()) extra += L"   \u00b7   Usuario: " + user;
                    if (!author.empty()) extra += L"   \u00b7   Autor: " + author;
                    if (!lastTxt.empty()) extra += L"   \u00b7   \u00daltima ejecuci\u00f3n: " + lastTxt;
                    if (hidden) extra += L"   \u00b7   OCULTA";
                    WIN32_FILE_ATTRIBUTE_DATA fa = {};
                    FILETIME ft = {};
                    if (GetFileAttributesExW(NativePath(WinDir() + L"\\System32\\Tasks" + tpath).c_str(), GetFileExInfoStandard, &fa)) ft = fa.ftLastWriteTime;
                    std::wstring state = st == TASK_STATE_DISABLED ? L"Deshabilitada" : st == TASK_STATE_RUNNING ? L"Ejecut\u00e1ndose" : L"Lista";
                    bool ms = StartsWithI(tpath, L"\\Microsoft\\");

                    IActionCollection* acts = nullptr;
                    if (SUCCEEDED(def->get_Actions(&acts)) && acts) {
                        LONG na = 0;
                        acts->get_Count(&na);
                        for (LONG a = 1; a <= na; ++a) {
                            IAction* act = nullptr;
                            if (FAILED(acts->get_Item(a, &act)) || !act) continue;
                            std::wstring cmd, workDir;
                            bool isCom = false, comMissing = false;
                            std::wstring comDll;
                            IExecAction* ex = nullptr;
                            IComHandlerActionX* com = nullptr;
                            if (SUCCEEDED(act->QueryInterface(kIID_IExecAction, (void**)&ex)) && ex) {
                                BSTR p = nullptr, ar = nullptr, wd = nullptr;
                                ex->get_Path(&p);
                                ex->get_Arguments(&ar);
                                ex->get_WorkingDirectory(&wd);
                                std::wstring exe = Bstr(p), args = Bstr(ar);
                                workDir = ExpandEnv(Bstr(wd));
                                while (!exe.empty() && exe.front() == L'"') exe.erase(0, 1);
                                while (!exe.empty() && exe.back() == L'"') exe.pop_back();
                                if (!exe.empty()) cmd = TrimSpaces(L"\"" + exe + L"\" " + args);
                                ex->Release();
                            } else if (SUCCEEDED(act->QueryInterface(kIID_IComHandlerAction, (void**)&com)) && com) {
                                BSTR c = nullptr;
                                com->get_ClassId(&c);
                                std::wstring clsid = Bstr(c);
                                std::wstring dll = RegStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Classes\\CLSID\\" + clsid + L"\\InprocServer32", L"");
                                cmd = L"COM " + clsid + (dll.empty() ? L"" : L"  \u2192  " + dll);
                                isCom = true;
                                comMissing = TrimSpaces(dll).empty();
                                if (!comMissing) comDll = SearchExe(NormalizePath(dll), L".dll");
                                com->Release();
                            }
                            act->Release();
                            if (cmd.empty()) continue;
                            Entry& e = Add(CT_TAREA, tpath, L"Programador de tareas: " + tpath, L"", cmd, ft, comDll);
                            if (isCom && comMissing) {
                                e.path.clear();
                                e.base.push_back({ R_BAJO, L"la clase COM no est\u00e1 registrada (entrada hu\u00e9rfana)" });
                            }
                            // archivo relativo (p. ej. "task.bat"): se busca en la carpeta de trabajo de la tarea
                            bool rooted = e.path.size() >= 2 && (e.path[1] == L':' || StartsWithI(e.path, L"\\\\"));
                            if (!isCom && !e.path.empty() && !rooted && !workDir.empty() && FileExists(workDir + L"\\" + e.path)) {
                                e.path = workDir + L"\\" + e.path;
                                if (RxFind(e.path, RxRutaSospechosa())) e.base.push_back({ R_ALTO, L"se ejecuta desde una carpeta temporal, Descargas o P\u00fablica" });
                            }
                            e.enabled = st != TASK_STATE_DISABLED;
                            e.state = state;
                            e.extra = extra + (workDir.empty() ? L"" : L"   \u00b7   Carpeta de trabajo: " + workDir);
                            if (hidden && !ms) e.base.push_back({ R_MEDIO, L"tarea marcada como oculta" });
                        }
                        acts->Release();
                    }
                    def->Release();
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
                    TasksIn(sf);
                    sf->Release();
                }
            }
            subs->Release();
        }
    }

    void Tasks() {
        Progress(L"Revisando tareas programadas...");
        ITaskService* svc = nullptr;
        if (FAILED(CoCreateInstance(kCLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, kIID_ITaskService, (void**)&svc)) || !svc) {
            notes.push_back(L"no se pudo abrir el Programador de tareas");
            return;
        }
        VARIANT e;
        VariantInit(&e);
        if (SUCCEEDED(svc->Connect(e, e, e, e))) {
            ITaskFolder* root = nullptr;
            BSTR r = SysAllocString(L"\\");
            if (SUCCEEDED(svc->GetFolder(r, &root)) && root) {
                TasksIn(root);
                root->Release();
            }
            SysFreeString(r);
        }
        svc->Release();
    }

    void Ifeo() {
        Progress(L"Revisando secuestro de programas (IFEO)...");
        for (const std::wstring& base : { std::wstring(L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options"),
                                         std::wstring(L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options") }) {
            for (auto& sk : RegSubkeys(HKEY_LOCAL_MACHINE, base, KEY_WOW64_64KEY)) {
                std::wstring k = base + L"\\" + sk;
                std::wstring dbg = RegStr(HKEY_LOCAL_MACHINE, k, L"Debugger");
                FILETIME t = RegKeyTime(HKEY_LOCAL_MACHINE, k, KEY_WOW64_64KEY);
                if (!TrimSpaces(dbg).empty()) {
                    Entry& e = Add(CT_IFEO, sk + L"  (Debugger)", L"HKLM\\" + k, L"HKEY_LOCAL_MACHINE\\" + k, dbg, t);
                    e.base.push_back({ R_ALTO, L"al abrir " + sk + L", Windows ejecuta este programa en su lugar" });
                }
                std::wstring vd = RegStr(HKEY_LOCAL_MACHINE, k, L"VerifierDlls");
                if (!TrimSpaces(vd).empty()) {
                    Entry& e = Add(CT_IFEO, sk + L"  (VerifierDlls)", L"HKLM\\" + k, L"HKEY_LOCAL_MACHINE\\" + k, vd, t,
                                   SearchExe(NormalizePath(vd), L".dll"));
                    e.base.push_back({ R_ALTO, L"DLL que se inyecta en " + sk + L" al abrirlo" });
                }
                DWORD gf = RegDword(HKEY_LOCAL_MACHINE, k, L"GlobalFlag", 0);
                if (gf & 0x200) {
                    std::wstring sp = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SilentProcessExit\\" + sk;
                    std::wstring mon = RegStr(HKEY_LOCAL_MACHINE, sp, L"MonitorProcess");
                    if (!TrimSpaces(mon).empty()) {
                        Entry& e = Add(CT_IFEO, sk + L"  (SilentProcessExit)", L"HKLM\\" + sp, L"HKEY_LOCAL_MACHINE\\" + sp, mon,
                                       RegKeyTime(HKEY_LOCAL_MACHINE, sp, KEY_WOW64_64KEY));
                        e.base.push_back({ R_ALTO, L"cuando " + sk + L" se cierra, Windows lanza este programa" });
                    }
                }
            }
        }
    }

    void Dlls() {
        Progress(L"Revisando DLLs que se cargan solas (AppInit, LSA, impresi\u00f3n, NetSh)...");
        for (const std::wstring& k : { std::wstring(L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Windows"),
                                      std::wstring(L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows NT\\CurrentVersion\\Windows") }) {
            std::wstring v = RegStr(HKEY_LOCAL_MACHINE, k, L"AppInit_DLLs");
            if (TrimSpaces(v).empty()) continue;
            bool load = RegDword(HKEY_LOCAL_MACHINE, k, L"LoadAppInit_DLLs", 0) != 0;
            std::wstring cur;
            for (wchar_t ch : v + L" ") {
                if (ch == L' ' || ch == L',' || ch == L';') {
                    if (!cur.empty()) {
                        Entry& e = Add(CT_DLL, L"AppInit_DLLs", L"HKLM\\" + k, L"HKEY_LOCAL_MACHINE\\" + k, cur,
                                       RegKeyTime(HKEY_LOCAL_MACHINE, k, KEY_WOW64_64KEY), SearchExe(NormalizePath(cur), L".dll"));
                        e.state = load ? L"Activo" : L"Inactivo (LoadAppInit_DLLs = 0)";
                        e.enabled = load;
                        e.base.push_back({ load ? R_ALTO : R_MEDIO, L"DLL que se inyecta en todos los programas con ventanas" });
                    }
                    cur.clear();
                } else cur += ch;
            }
        }
        auto lsa = [&](const std::wstring& k, const wchar_t* val) {
            RegVal v;
            if (!RegGet(HKEY_LOCAL_MACHINE, k, val, KEY_WOW64_64KEY, v)) return;
            FILETIME t = RegKeyTime(HKEY_LOCAL_MACHINE, k, KEY_WOW64_64KEY);
            std::vector<std::wstring> items = v.multi;
            if (items.empty() && !v.str.empty()) items.push_back(v.str);
            for (auto it : items) {
                it = TrimSpaces(it);
                if (it.empty() || it == L"\"\"") continue;
                std::wstring file = it;
                if (file.find(L'.') == std::wstring::npos) file += L".dll";
                Add(CT_DLL, it + L"  (LSA " + val + L")", L"HKLM\\" + k, L"HKEY_LOCAL_MACHINE\\" + k, it, t, SearchExe(NormalizePath(file), L".dll"));
            }
        };
        const std::wstring lk = L"SYSTEM\\CurrentControlSet\\Control\\Lsa";
        lsa(lk, L"Authentication Packages");
        lsa(lk, L"Notification Packages");
        lsa(lk, L"Security Packages");
        lsa(lk + L"\\OSConfig", L"Security Packages");

        const std::wstring pm = L"SYSTEM\\CurrentControlSet\\Control\\Print\\Monitors";
        for (auto& m : RegSubkeys(HKEY_LOCAL_MACHINE, pm, KEY_WOW64_64KEY)) {
            std::wstring drv = RegStr(HKEY_LOCAL_MACHINE, pm + L"\\" + m, L"Driver");
            if (TrimSpaces(drv).empty()) continue;
            Add(CT_DLL, m + L"  (monitor de impresi\u00f3n)", L"HKLM\\" + pm + L"\\" + m, L"HKEY_LOCAL_MACHINE\\" + pm + L"\\" + m, drv,
                RegKeyTime(HKEY_LOCAL_MACHINE, pm + L"\\" + m, KEY_WOW64_64KEY), SearchExe(NormalizePath(drv), L".dll"));
        }
        const std::wstring ns = L"SOFTWARE\\Microsoft\\NetSh";
        FILETIME nt = RegKeyTime(HKEY_LOCAL_MACHINE, ns, KEY_WOW64_64KEY);
        for (auto& v : RegValues(HKEY_LOCAL_MACHINE, ns, KEY_WOW64_64KEY)) {
            if (TrimSpaces(v.str).empty()) continue;
            Add(CT_DLL, v.name + L"  (ayudante NetSh)", L"HKLM\\" + ns, L"HKEY_LOCAL_MACHINE\\" + ns, v.str, nt, SearchExe(NormalizePath(v.str), L".dll"));
        }
    }

    void Boot() {
        Progress(L"Revisando BootExecute y Active Setup...");
        const std::wstring sm = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager";
        FILETIME t = RegKeyTime(HKEY_LOCAL_MACHINE, sm, KEY_WOW64_64KEY);
        static const std::wregex rxDef(LR"(^autocheck\s+autochk\s+(/[a-z]\s+)*\*$)", std::regex::icase | std::regex::ECMAScript);
        for (const wchar_t* val : { L"BootExecute", L"SetupExecute", L"Execute" }) {
            RegVal v;
            if (!RegGet(HKEY_LOCAL_MACHINE, sm, val, KEY_WOW64_64KEY, v)) continue;
            for (auto& line0 : v.multi) {
                std::wstring line = TrimSpaces(line0);
                if (line.empty()) continue;
                std::wstring tok = line;
                std::vector<std::wstring> parts;
                std::wstring cur;
                for (wchar_t ch : line + L" ") { if (ch == L' ') { if (!cur.empty()) parts.push_back(cur); cur.clear(); } else cur += ch; }
                if (!parts.empty()) tok = EqualsI(parts[0], L"autocheck") && parts.size() > 1 ? parts[1] : parts[0];
                std::wstring exe = tok.find(L'.') == std::wstring::npos ? tok + L".exe" : tok;
                Entry& e = Add(CT_BOOT, val, L"HKLM\\" + sm, L"HKEY_LOCAL_MACHINE\\" + sm, line, t, SearchExe(NormalizePath(exe)));
                if (!RxFind(line, rxDef)) e.base.push_back({ R_MEDIO, L"programa extra que corre antes de que arranque Windows" });
            }
        }
        for (const std::wstring& base : { std::wstring(L"SOFTWARE\\Microsoft\\Active Setup\\Installed Components"),
                                         std::wstring(L"SOFTWARE\\WOW6432Node\\Microsoft\\Active Setup\\Installed Components") }) {
            for (auto& sk : RegSubkeys(HKEY_LOCAL_MACHINE, base, KEY_WOW64_64KEY)) {
                std::wstring k = base + L"\\" + sk;
                std::wstring stub = RegStr(HKEY_LOCAL_MACHINE, k, L"StubPath");
                if (TrimSpaces(stub).empty()) continue;
                std::wstring nm = RegStr(HKEY_LOCAL_MACHINE, k, L"");
                Entry& e = Add(CT_ACTSETUP, nm.empty() ? sk : nm, L"HKLM\\" + k, L"HKEY_LOCAL_MACHINE\\" + k, stub, RegKeyTime(HKEY_LOCAL_MACHINE, k, KEY_WOW64_64KEY));
                if (RegDword(HKEY_LOCAL_MACHINE, k, L"IsInstalled", 1) == 0) { e.enabled = false; e.state = L"Deshabilitado (IsInstalled = 0)"; }
            }
        }
    }

    void Wmi_() {
        Progress(L"Revisando persistencia por WMI...");
        Wmi w;
        if (!w.Open(L"ROOT\\subscription")) { notes.push_back(L"WMI: no se pudo leer ROOT\\subscription"); return; }
        std::map<std::wstring, std::wstring> filters;   // nombre -> consulta
        int nf = w.Query(L"SELECT Name, Query FROM __EventFilter", [&](IWbemClassObject* o) { filters[WStr(o, L"Name")] = WStr(o, L"Query"); });
        if (nf < 0) { notes.push_back(L"WMI: acceso denegado a ROOT\\subscription (abre como admin para revisarlo)"); return; }
        std::vector<std::pair<std::wstring, std::wstring>> binds;   // consumidor, filtro (referencias en texto)
        w.Query(L"SELECT Consumer, Filter FROM __FilterToConsumerBinding", [&](IWbemClassObject* o) { binds.push_back({ WStr(o, L"Consumer"), WStr(o, L"Filter") }); });
        auto filtersFor = [&](const std::wstring& cls, const std::wstring& name) {
            std::wstring r;
            for (auto& b : binds) {
                if (!ContainsI(b.first, cls) || b.first.find(L"\"" + name + L"\"") == std::wstring::npos) continue;
                for (auto& f : filters)
                    if (b.second.find(L"\"" + f.first + L"\"") != std::wstring::npos) {
                        if (!r.empty()) r += L"   \u00b7   ";
                        r += L"Filtro \"" + f.first + L"\": " + f.second;
                    }
            }
            return r.empty() ? std::wstring(L"sin filtro enlazado") : r;
        };
        w.Query(L"SELECT Name, CommandLineTemplate, ExecutablePath FROM CommandLineEventConsumer", [&](IWbemClassObject* o) {
            std::wstring nm = WStr(o, L"Name"), cmd = WStr(o, L"CommandLineTemplate");
            if (cmd.empty()) cmd = WStr(o, L"ExecutablePath");
            Entry& e = Add(CT_WMI, nm + L"  (CommandLine)", L"WMI ROOT\\subscription \u00b7 CommandLineEventConsumer", L"", cmd, FILETIME{});
            e.extra = filtersFor(L"CommandLineEventConsumer", nm);
            e.base.push_back({ R_ALTO, L"WMI ejecuta este comando cuando ocurre un evento (persistencia t\u00edpica de malware)" });
        });
        w.Query(L"SELECT Name, ScriptingEngine, ScriptText, ScriptFileName FROM ActiveScriptEventConsumer", [&](IWbemClassObject* o) {
            std::wstring nm = WStr(o, L"Name"), file = WStr(o, L"ScriptFileName"), text = WStr(o, L"ScriptText");
            std::wstring cmd = !file.empty() ? file : WStr(o, L"ScriptingEngine") + L": " + text.substr(0, 400);
            Entry& e = Add(CT_WMI, nm + L"  (script)", L"WMI ROOT\\subscription \u00b7 ActiveScriptEventConsumer", L"", cmd, FILETIME{},
                           file.empty() ? L"" : NormalizePath(file));
            e.extra = filtersFor(L"ActiveScriptEventConsumer", nm);
            e.base.push_back({ R_ALTO, L"WMI ejecuta este script cuando ocurre un evento (persistencia t\u00edpica de malware)" });
        });
    }

    void CollectAll() {
        hives = Hives();
        Run();         if (Stale()) return;
        Startup();     if (Stale()) return;
        Winlogon();    if (Stale()) return;
        Ifeo();        if (Stale()) return;
        Dlls();        if (Stale()) return;
        Boot();        if (Stale()) return;
        Wmi_();        if (Stale()) return;
        Services();    if (Stale()) return;
        Tasks();
        if (!g_elevated) notes.push_back(L"sin administrador no se ven las tareas y usuarios protegidos ni WMI: usa \"Reiniciar como admin\"");
    }
};

static DWORD WINAPI CollectThread(LPVOID p) {
    LONG gen = (LONG)(INT_PTR)p;
    ComThread com;
    Collector c;
    c.gen = gen;
    c.CollectAll();
    if (c.Stale()) return 0;
    for (auto& e : c.out) ComputeRisk(e);
    auto* msg = new EntriesMsg{ c.out, c.notes };
    if (!PostMessageW(g_hWnd, WM_APP_ENTRIES, (WPARAM)gen, (LPARAM)msg)) { delete msg; return 0; }

    // Firmas: una vez por archivo distinto
    std::map<std::wstring, SigUpdate> cache;
    auto* batch = new std::vector<SigUpdate>();
    int total = (int)c.out.size();
    for (int i = 0; i < total; ++i) {
        if (c.Stale()) { delete batch; return 0; }
        const std::wstring& path = c.out[i].path;
        SigUpdate u;
        std::wstring k = Lower(path);
        auto it = cache.find(k);
        if (it != cache.end()) u = it->second;
        else {
            SigInfo si = CheckSignature(path);
            u.sig = si.estado;
            u.signer = si.firmante;
            u.fd = ReadFileData(path);
            cache[k] = u;
        }
        u.idx = i;
        batch->push_back(u);
        if (batch->size() >= 25 || i == total - 1) {
            if (!PostMessageW(g_hWnd, WM_APP_SIGS, (WPARAM)gen, (LPARAM)batch)) delete batch;
            batch = new std::vector<SigUpdate>();
        }
    }
    delete batch;
    PostMessageW(g_hWnd, WM_APP_SIGDONE, (WPARAM)gen, 0);
    return 0;
}

struct HashJob { LONG gen; int idx; std::wstring path; bool openVt; };
static DWORD WINAPI HashThread(LPVOID p) {
    HashJob* j = (HashJob*)p;
    auto* r = new HashResult{ j->gen, j->idx, Sha256File(j->path), j->openVt };
    if (!PostMessageW(g_hWnd, WM_APP_HASH, 0, (LPARAM)r)) delete r;
    delete j;
    return 0;
}

// ---------------------------------------------------------------------
//  Vista
// ---------------------------------------------------------------------
static void UpdateInfo();
static void UpdateStatus();
static void UpdateDetail();

static int SelectedEntry() {
    int i = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
    return (i >= 0 && i < (int)g_view.size()) ? g_view[i] : -1;
}

static bool Visible(const Entry& e) {
    if (g_catFilter >= 0 && e.cat != g_catFilter) return false;
    if (g_onlySusp && e.risk > R_MEDIO) return false;
    if (g_hideMs && e.risk >= R_OK) {
        if (e.isMs) return false;
        if (!e.sigDone && !e.path.empty() && StartsWithI(e.path, WinDir() + L"\\")) return false;   // casi seguro de Windows: se oculta mientras se verifica
    }
    for (const auto& t : g_terms) {
        if (t.size() > 1 && t[0] == L'-') { if (e.hay.find(t.substr(1)) != std::wstring::npos) return false; }
        else if (e.hay.find(t) == std::wstring::npos) return false;
    }
    return true;
}

static void UpdateSortArrow() {
    HWND hdr = ListView_GetHeader(g_hList);
    for (int i = 0; i < NCOLS; ++i) {
        HDITEMW hi = {};
        hi.mask = HDI_FORMAT;
        Header_GetItem(hdr, i, &hi);
        hi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == g_sortCol) hi.fmt |= g_sortAsc ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(hdr, i, &hi);
    }
}

static void Rebuild() {
    int sel = SelectedEntry();
    g_view.clear();
    for (int i = 0; i < (int)g_entries.size(); ++i)
        if (Visible(g_entries[i])) g_view.push_back(i);
    const int c = g_sortCol;
    const bool asc = g_sortAsc;
    std::stable_sort(g_view.begin(), g_view.end(), [c, asc](int ia, int ib) {
        const Entry& a = g_entries[ia];
        const Entry& b = g_entries[ib];
        int r = 0;
        if (c == C_RISK) r = a.risk - b.risk;
        else if (c == C_CAT) r = a.cat - b.cat;
        else if (c == C_FTIME) r = FtVal(a.fd.modified) < FtVal(b.fd.modified) ? -1 : FtVal(a.fd.modified) > FtVal(b.fd.modified);
        else if (c == C_LTIME) r = FtVal(a.locTime) < FtVal(b.locTime) ? -1 : FtVal(a.locTime) > FtVal(b.locTime);
        else r = lstrcmpiW(Cell(a, c).c_str(), Cell(b, c).c_str());
        if (r == 0) {
            if (a.risk != b.risk) return a.risk < b.risk;
            if (a.cat != b.cat) return a.cat < b.cat;
            return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0;
        }
        return asc ? r < 0 : r > 0;
    });
    ListView_SetItemCountEx(g_hList, (int)g_view.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    int want = -1;
    for (int i = 0; i < (int)g_view.size() && sel >= 0; ++i) if (g_view[i] == sel) { want = i; break; }
    int cur = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
    if (want != cur) {
        ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        if (want >= 0) ListView_SetItemState(g_hList, want, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    InvalidateRect(g_hList, nullptr, FALSE);
    UpdateInfo();
    UpdateStatus();
    UpdateDetail();
}

static void FillCatCombo() {
    int cnt[NCAT] = {};
    for (auto& e : g_entries) cnt[e.cat]++;
    SendMessageW(g_hCat, WM_SETREDRAW, FALSE, 0);
    SendMessageW(g_hCat, CB_RESETCONTENT, 0, 0);
    SendMessageW(g_hCat, CB_ADDSTRING, 0, (LPARAM)Fmt(L"Todas las categor\u00edas (%d)", (int)g_entries.size()).c_str());
    for (int i = 0; i < NCAT; ++i) SendMessageW(g_hCat, CB_ADDSTRING, 0, (LPARAM)Fmt(L"%s (%d)", kCatNames[i], cnt[i]).c_str());
    SendMessageW(g_hCat, CB_SETCURSEL, g_catFilter + 1, 0);
    SendMessageW(g_hCat, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_hCat, nullptr, TRUE);
}

static LRESULT ListCustomDraw(NMLVCUSTOMDRAW* cd) {
    DWORD stage = cd->nmcd.dwDrawStage;
    if (stage == CDDS_PREPAINT) {
        DrawListLogo(cd->nmcd);
        return CDRF_NOTIFYITEMDRAW;
    }
    int i = (int)cd->nmcd.dwItemSpec;
    if (i < 0 || i >= (int)g_view.size()) return CDRF_DODEFAULT;
    const Entry& e = g_entries[g_view[i]];
    COLORREF bk = e.risk == R_ALTO ? RGB(72, 20, 28) : e.risk == R_MEDIO ? RGB(58, 38, 14) : (g_logoBg ? CLR_NONE : K_PANEL);
    if (stage == CDDS_ITEMPREPAINT) {
        DrawRowBg(cd->nmcd);
        cd->clrTextBk = bk;
        return CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT;
    }
    if (stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
        int c = cd->iSubItem;
        COLORREF fg = K_TEXT;
        bool bold = false;
        switch (c) {
        case C_RISK: fg = RiskColor(e.risk); bold = e.risk <= R_MEDIO; break;
        case C_CAT: fg = K_BLUE; break;
        case C_NAME: fg = K_TEXT; bold = e.risk == R_ALTO; break;
        case C_STATE: fg = !e.enabled ? K_DIM : e.running ? K_GREEN : K_TEXT2; break;
        case C_PATH: fg = K_CYAN; break;
        case C_SIG:
            fg = e.path.empty() || !e.sigDone ? K_DIM : e.sig == SIG_VALID ? K_GREEN : e.sig == SIG_MISSING ? K_RED : K_ORANGE;
            break;
        case C_COMPANY: fg = K_MAGENTA; break;
        case C_MOTIVE: fg = RiskColor(e.risk); break;
        case C_FTIME: case C_LTIME: fg = K_TEXT2; break;
        case C_LOC: fg = K_TEXT2; break;
        case C_CMD: fg = K_YELLOW; break;
        }
        if (!e.enabled && c != C_RISK && c != C_STATE) fg = K_DIM;
        cd->clrText = fg;
        cd->clrTextBk = bk;
        SelectObject(cd->nmcd.hdc, bold ? g_hFontBold : g_hFont);
        return CDRF_NEWFONT;
    }
    return CDRF_DODEFAULT;
}

static std::wstring DetailText(const Entry& e) {
    std::wstring s;
    auto line = [&](const wchar_t* k, const std::wstring& v) {
        if (v.empty()) return;
        s += Fmt(L"%-18s", k) + v + L"\r\n";
    };
    line(L"Nombre:", e.name);
    line(L"Categor\u00eda:", kCatNames[e.cat]);
    line(L"Riesgo:", RiskText(e.risk) + (e.motive.empty() ? L"" : L"  \u2014  " + e.motive));
    line(L"Estado:", e.state);
    line(L"Comando:", e.cmd);
    line(L"Archivo:", e.path);
    line(L"Firma:", SigCell(e));
    std::wstring fab = e.fd.company;
    if (!e.fd.desc.empty()) fab += (fab.empty() ? L"" : L"  \u00b7  ") + e.fd.desc;
    line(L"Fabricante:", fab);
    if (e.fd.exists)
        line(L"Archivo info:", FormatBytes((double)e.fd.size) + L"   \u00b7   creado " + FtText(e.fd.created) + L"   \u00b7   modificado " + FtText(e.fd.modified));
    line(L"Ubicaci\u00f3n:", e.location);
    line(L"Modificado:", FtText(e.locTime) + (FtVal(e.locTime) ? L"  (\u00faltima escritura de la clave / tarea / archivo)" : L""));
    line(L"Detalles:", e.extra);
    line(L"SHA256:", e.sha.empty() ? (e.fd.exists ? L"(clic derecho > Calcular SHA256)" : L"") : e.sha);
    return s;
}

static void UpdateDetail() {
    int i = SelectedEntry();
    std::wstring t = i >= 0 ? DetailText(g_entries[i])
                            : L"Selecciona una fila para ver todos sus datos aqu\u00ed.   Doble clic = abrir su ubicaci\u00f3n (regedit, carpeta o tareas).   Clic derecho = m\u00e1s acciones.";
    int len = GetWindowTextLengthW(g_hDetail);
    std::wstring cur(len + 1, L'\0');
    GetWindowTextW(g_hDetail, &cur[0], len + 1);
    cur.resize(len);
    if (cur != t) SetWindowTextW(g_hDetail, t.c_str());
}

// ---------------------------------------------------------------------
//  Línea de información
// ---------------------------------------------------------------------
struct Seg { std::wstring s; COLORREF c; bool bold; };
static std::vector<std::vector<Seg>> g_info;

static LRESULT CALLBACK InfoProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC dc = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, std::max(1, (int)rc.right), std::max(1, (int)rc.bottom));
        HGDIOBJ ob = SelectObject(dc, bmp);
        FillRect(dc, &rc, g_kBg);
        SetBkMode(dc, TRANSPARENT);
        TEXTMETRICW tm;
        SelectObject(dc, g_hFont);
        GetTextMetricsW(dc, &tm);
        int lh = tm.tmHeight + S(4), y = 0;
        for (auto& line : g_info) {
            int x = S(2);
            for (auto& sg : line) {
                SelectObject(dc, sg.bold ? g_hFontBold : g_hFont);
                SetTextColor(dc, sg.c);
                SIZE sz;
                GetTextExtentPoint32W(dc, sg.s.c_str(), (int)sg.s.size(), &sz);
                RECT tr = { x, y, rc.right, y + lh };
                DrawTextW(dc, sg.s.c_str(), (int)sg.s.size(), &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
                x += sz.cx;
                if (x >= rc.right) break;
            }
            y += lh;
        }
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void UpdateInfo() {
    std::vector<std::vector<Seg>> info(2);
    const std::wstring dot = L"   \u00b7   ";
    int n[5] = {}, nosig = 0, hidden = 0, dis = 0;
    for (auto& e : g_entries) {
        n[e.risk]++;
        if (e.sigDone && e.sig == SIG_NONE) ++nosig;
        if (!e.enabled) ++dis;
    }
    hidden = (int)g_entries.size() - (int)g_view.size();
    auto& l1 = info[0];
    l1.push_back({ Fmt(L"%d", (int)g_entries.size()), K_TEXT, true });
    l1.push_back({ L" entradas de arranque", K_TEXT2, false });
    l1.push_back({ dot, K_TEXT2, false });
    l1.push_back({ Fmt(L"ALTO %d", n[R_ALTO]), n[R_ALTO] ? K_RED : K_DIM, n[R_ALTO] > 0 });
    l1.push_back({ L"   ", K_TEXT2, false });
    l1.push_back({ Fmt(L"MEDIO %d", n[R_MEDIO]), n[R_MEDIO] ? K_ORANGE : K_DIM, n[R_MEDIO] > 0 });
    l1.push_back({ L"   ", K_TEXT2, false });
    l1.push_back({ Fmt(L"BAJO %d", n[R_BAJO]), n[R_BAJO] ? K_YELLOW : K_DIM, false });
    l1.push_back({ L"   ", K_TEXT2, false });
    l1.push_back({ Fmt(L"OK %d", n[R_OK]), K_GREEN, false });
    l1.push_back({ dot + Fmt(L"%d sin firma", nosig), nosig ? K_ORANGE : K_TEXT2, false });
    l1.push_back({ dot + Fmt(L"%d deshabilitadas", dis), K_TEXT2, false });
    if (hidden > 0) l1.push_back({ dot + Fmt(L"%d ocultas por los filtros", hidden), K_DIM, false });

    auto& l2 = info[1];
    if (g_busy) {
        l2.push_back({ g_progress, K_ACCENT, true });
    } else if (g_scanTime.wYear) {
        l2.push_back({ Fmt(L"Escaneo completo a las %02d:%02d:%02d en %.1f s", g_scanTime.wHour, g_scanTime.wMinute, g_scanTime.wSecond, g_scanSecs), K_DIM, false });
        l2.push_back({ dot + L"solo lectura: no se modific\u00f3 nada", K_DIM, false });
    }
    for (auto& nt : g_notes) l2.push_back({ dot + nt, K_YELLOW, false });

    bool same = info.size() == g_info.size();
    for (size_t i = 0; same && i < info.size(); ++i) {
        if (info[i].size() != g_info[i].size()) { same = false; break; }
        for (size_t k = 0; k < info[i].size(); ++k)
            if (info[i][k].s != g_info[i][k].s || info[i][k].c != g_info[i][k].c) { same = false; break; }
    }
    if (same) return;
    g_info.swap(info);
    InvalidateRect(g_hInfo, nullptr, FALSE);
}

static void UpdateStatus() {
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    set(0, g_elevated ? L"\u25cf Administrador" : L"\u25cb Sin administrador");
    set(1, Fmt(L"%d en la lista", (int)g_view.size()));
    set(2, g_busy ? (g_sigTotal ? Fmt(L"Verificando firmas %d / %d", g_sigDoneN, g_sigTotal) : std::wstring(L"Recolectando...")) : L"Listo");
    set(3, kCredit);
}

// ---------------------------------------------------------------------
//  Acciones
// ---------------------------------------------------------------------
static void StartScan() {
    LONG gen = InterlockedIncrement(&g_gen);
    g_busy = true;
    g_sigTotal = g_sigDoneN = 0;
    g_progress = L"Empezando...";
    g_scanStart = GetTickCount64();
    SetWindowTextW(g_hRescan, L"Escaneando...");
    EnableWindow(g_hRescan, FALSE);
    HANDLE t = CreateThread(nullptr, 0, CollectThread, (LPVOID)(INT_PTR)gen, 0, nullptr);
    if (t) CloseHandle(t);
    UpdateInfo();
    UpdateStatus();
}

static void OpenRegedit(const std::wstring& regPath) {
    const wchar_t* ak = L"Software\\Microsoft\\Windows\\CurrentVersion\\Applets\\Regedit";
    std::wstring prefix = L"Computer";
    std::wstring last = ReadRegStr(HKEY_CURRENT_USER, ak, L"LastKey");
    size_t k = last.find(L"\\HKEY_");
    if (k != std::wstring::npos && k > 0) prefix = last.substr(0, k);
    std::wstring v = prefix + L"\\" + regPath;
    HKEY h;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, ak, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &h, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(h, L"LastKey", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(h);
    }
    ShellExecuteW(g_hWnd, L"open", L"regedit.exe", L"-m", nullptr, SW_SHOWNORMAL);   // -m: ventana nueva aunque ya esté abierto
}

static void OpenLocation(const Entry& e) {
    if (!e.regPath.empty()) OpenRegedit(e.regPath);
    else if (!e.filePath.empty()) OpenInExplorer(e.filePath);
    else if (e.cat == CT_TAREA) ShellExecuteW(g_hWnd, L"open", L"taskschd.msc", nullptr, nullptr, SW_SHOWNORMAL);
    else if (e.cat == CT_WMI) MessageBoxW(g_hWnd, L"Las entradas de WMI no tienen una carpeta ni una clave para abrir.\nTodos sus datos est\u00e1n en el panel de abajo.", L"VerArranque", MB_ICONINFORMATION);
}

static void StartHash(int idx, bool openVt) {
    if (idx < 0) return;
    Entry& e = g_entries[idx];
    if (!e.sha.empty()) {
        if (openVt) ShellExecuteW(g_hWnd, L"open", (L"https://www.virustotal.com/gui/file/" + e.sha).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (!e.fd.exists) { MessageBoxW(g_hWnd, L"Esta entrada no tiene un archivo que exista en el disco.", L"VerArranque", MB_ICONINFORMATION); return; }
    auto* j = new HashJob{ g_gen, idx, e.path, openVt };
    HANDLE t = CreateThread(nullptr, 0, HashThread, j, 0, nullptr);
    if (t) CloseHandle(t); else delete j;
}

static std::wstring Csv(const std::wstring& s) {
    std::wstring r = L"\"";
    for (wchar_t c : s) { if (c == L'"') r += L"\"\""; else if (c == L'\r' || c == L'\n') r += L' '; else r += c; }
    return r + L"\"";
}

static bool WriteUtf8(const std::wstring& file, const std::wstring& txt) {
    std::string u = "\xEF\xBB\xBF" + WToUtf8(txt);
    HANDLE f = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD wr = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, u.data(), (DWORD)u.size(), &wr, nullptr) && wr == u.size();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return ok;
}

static void Export(bool csv) {
    wchar_t file[MAX_PATH] = {};
    lstrcpynW(file, (L"Arranque_" + NowStamp() + (csv ? L".csv" : L".txt")).c_str(), MAX_PATH);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = csv ? L"CSV para Excel (*.csv)\0*.csv\0Todos\0*.*\0" : L"Texto (*.txt)\0*.txt\0Todos\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.lpstrDefExt = csv ? L"csv" : L"txt";
    of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&of)) return;
    std::wstring txt;
    if (csv) {
        for (int c = 0; c < NCOLS; ++c) txt += Csv(kCols[c].name) + L";";
        txt += Csv(L"Detalles") + L";" + Csv(L"Descripci\u00f3n") + L";" + Csv(L"SHA256") + L"\r\n";
        for (int i : g_view) {
            const Entry& e = g_entries[i];
            for (int c = 0; c < NCOLS; ++c) txt += Csv(Cell(e, c)) + L";";
            txt += Csv(e.extra) + L";" + Csv(e.fd.desc) + L";" + Csv(e.sha) + L"\r\n";
        }
    } else {
        wchar_t pc[256] = {};
        DWORD n = 256;
        GetComputerNameW(pc, &n);
        txt = L"VerArranque - Programas que se inician con Windows (reporte forense)\r\n";
        txt += std::wstring(kCredit) + L"\r\n";
        txt += L"Equipo: " + std::wstring(pc) + L"   \u00b7   Fecha: " + NowStamp(L"%04d-%02d-%02d %02d:%02d:%02d") +
               (g_elevated ? L"   \u00b7   con administrador" : L"   \u00b7   SIN administrador (puede faltar informaci\u00f3n)") + L"\r\n";
        int cnt[5] = {};
        for (int i : g_view) cnt[g_entries[i].risk]++;
        txt += Fmt(L"Entradas en el reporte: %d   (ALTO %d, MEDIO %d, BAJO %d, OK %d)\r\n", (int)g_view.size(), cnt[0], cnt[1], cnt[2], cnt[3]);
        if (g_hideMs) txt += L"Filtro: ocultando lo firmado por Microsoft sin se\u00f1ales raras.\r\n";
        txt += std::wstring(78, L'=') + L"\r\n";
        for (int r = R_ALTO; r <= R_PEND; ++r) {
            bool head = false;
            for (int i : g_view) {
                const Entry& e = g_entries[i];
                if (e.risk != r) continue;
                if (!head) { txt += L"\r\n#### RIESGO " + RiskText(r) + L" ####\r\n\r\n"; head = true; }
                txt += DetailText(e) + L"\r\n";
            }
        }
    }
    if (!WriteUtf8(file, txt)) MessageBoxW(g_hWnd, L"No se pudo guardar el archivo.", L"VerArranque", MB_ICONERROR);
}

static void ApplyFilterText() {
    int len = GetWindowTextLengthW(g_hFilter);
    std::wstring t(len + 1, L'\0');
    GetWindowTextW(g_hFilter, &t[0], len + 1);
    t.resize(len);
    g_terms.clear();
    std::wstring cur;
    for (wchar_t c : Lower(t) + L" ") {
        if (c == L' ' || c == L'\t') { if (!cur.empty() && cur != L"-") g_terms.push_back(cur); cur.clear(); }
        else cur += c;
    }
    Rebuild();
}

static void RelaunchAsAdmin() {
    wchar_t exe[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    SHELLEXECUTEINFOW sei = { sizeof(sei) };
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) DestroyWindow(g_hWnd);
}

static void ShowContextMenu() {
    int i = SelectedEntry();
    if (i < 0) return;
    const Entry& e = g_entries[i];
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_OPENLOC, e.regPath.empty() ? (e.cat == CT_TAREA ? L"Abrir el Programador de tareas" : L"Abrir ubicaci\u00f3n\tDoble clic")
                                                             : L"Abrir en el Editor del Registro\tDoble clic");
    UINT f = e.fd.exists ? MF_STRING : MF_STRING | MF_GRAYED;
    AppendMenuW(m, f, IDM_OPENFOLDER, L"Abrir carpeta del archivo");
    AppendMenuW(m, f, IDM_PROPS, L"Propiedades del archivo");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, f, IDM_HASH, L"Calcular SHA256");
    AppendMenuW(m, f, IDM_VT, L"Buscar en VirusTotal (abre el navegador)");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_COPYROW, L"Copiar todos los datos\tCtrl+C");
    AppendMenuW(m, e.path.empty() ? MF_GRAYED : MF_STRING, IDM_COPYPATH, L"Copiar ruta del archivo");
    AppendMenuW(m, MF_STRING, IDM_COPYCMD, L"Copiar comando");
    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

static void OnCommand(int id, int code) {
    int sel = SelectedEntry();
    switch (id) {
    case IDC_FILTER: if (code == EN_CHANGE) ApplyFilterText(); break;
    case IDC_CAT:
        if (code == CBN_SELCHANGE) { g_catFilter = (int)SendMessageW(g_hCat, CB_GETCURSEL, 0, 0) - 1; Rebuild(); }
        break;
    case IDC_HIDEMS: g_hideMs = SendMessageW(g_hHideMs, BM_GETCHECK, 0, 0) == BST_CHECKED; Rebuild(); break;
    case IDC_SUSP: g_onlySusp = SendMessageW(g_hSusp, BM_GETCHECK, 0, 0) == BST_CHECKED; Rebuild(); break;
    case IDC_RESCAN: case IDM_REFRESH: if (!g_busy) StartScan(); break;
    case IDC_ADMIN: RelaunchAsAdmin(); break;
    case IDC_EXPORT: {
        HMENU m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, IDM_EXPTXT, L"Reporte forense (.txt)\tCtrl+S");
        AppendMenuW(m, MF_STRING, IDM_EXPCSV, L"Tabla para Excel (.csv)");
        RECT r;
        GetWindowRect(g_hExport, &r);
        TrackPopupMenu(m, TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, 0, g_hWnd, nullptr);
        DestroyMenu(m);
        break;
    }
    case IDM_EXPTXT: Export(false); break;
    case IDM_EXPCSV: Export(true); break;
    case IDM_FOCUSFILTER: SetFocus(g_hFilter); SendMessageW(g_hFilter, EM_SETSEL, 0, -1); break;
    case IDM_CLEARFILTER: SetWindowTextW(g_hFilter, L""); break;
    case IDM_OPENLOC: if (sel >= 0) OpenLocation(g_entries[sel]); break;
    case IDM_OPENFOLDER: if (sel >= 0) OpenInExplorer(g_entries[sel].path); break;
    case IDM_PROPS:
        if (sel >= 0) {
            SHELLEXECUTEINFOW sei = { sizeof(sei) };
            sei.fMask = SEE_MASK_INVOKEIDLIST;
            sei.lpVerb = L"properties";
            sei.lpFile = g_entries[sel].path.c_str();
            sei.hwnd = g_hWnd;
            sei.nShow = SW_SHOW;
            ShellExecuteExW(&sei);
        }
        break;
    case IDM_HASH: StartHash(sel, false); break;
    case IDM_VT: StartHash(sel, true); break;
    case IDM_COPYROW:
        if (GetFocus() == g_hFilter) SendMessageW(g_hFilter, WM_COPY, 0, 0);
        else if (GetFocus() == g_hDetail) SendMessageW(g_hDetail, WM_COPY, 0, 0);
        else if (sel >= 0) CopyToClipboard(DetailText(g_entries[sel]));
        break;
    case IDM_COPYPATH: if (sel >= 0) CopyToClipboard(g_entries[sel].path); break;
    case IDM_COPYCMD: if (sel >= 0) CopyToClipboard(g_entries[sel].cmd); break;
    }
}

static LRESULT OnNotify(NMHDR* nh) {
    if (nh->idFrom != IDC_LIST) return 0;
    switch (nh->code) {
    case LVN_GETDISPINFOW: {
        auto* di = (NMLVDISPINFOW*)nh;
        int i = di->item.iItem, c = di->item.iSubItem;
        if ((di->item.mask & LVIF_TEXT) && i >= 0 && i < (int)g_view.size() && c >= 0 && c < NCOLS)
            lstrcpynW(di->item.pszText, Cell(g_entries[g_view[i]], c).c_str(), di->item.cchTextMax);
        return 0;
    }
    case NM_CUSTOMDRAW:
        return ListCustomDraw((NMLVCUSTOMDRAW*)nh);
    case LVN_COLUMNCLICK: {
        int c = ((NMLISTVIEW*)nh)->iSubItem;
        if (c == g_sortCol) g_sortAsc = !g_sortAsc;
        else { g_sortCol = c; g_sortAsc = !(c == C_FTIME || c == C_LTIME); }
        UpdateSortArrow();
        Rebuild();
        return 0;
    }
    case LVN_ITEMCHANGED:
        if (((NMLISTVIEW*)nh)->uChanged & LVIF_STATE) UpdateDetail();
        return 0;
    case NM_DBLCLK: {
        int i = SelectedEntry();
        if (i >= 0) OpenLocation(g_entries[i]);
        return 0;
    }
    case NM_RCLICK:
        ShowContextMenu();
        return 0;
    }
    return 0;
}

// ---------------------------------------------------------------------
//  Controles y distribución
// ---------------------------------------------------------------------
static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd,
                             (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}

static void CreateControls() {
    g_hLblFilter = MakeChild(L"STATIC", L"Buscar:", SS_LEFT, IDC_LBLFILTER);
    g_hFilter = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_FILTER, WS_EX_CLIENTEDGE);
    SendMessageW(g_hFilter, EM_SETCUEBANNER, TRUE, (LPARAM)L"nombre, ruta, firma...  (-texto excluye)");
    g_hCat = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_CAT);
    g_hHideMs = MakeChild(L"BUTTON", L"Ocultar lo de Microsoft", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_HIDEMS);
    SendMessageW(g_hHideMs, BM_SETCHECK, BST_CHECKED, 0);
    g_hSusp = MakeChild(L"BUTTON", L"Solo sospechosos", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_SUSP);
    g_hRescan = MakeChild(L"BUTTON", L"Volver a escanear", BS_PUSHBUTTON | WS_TABSTOP, IDC_RESCAN);
    g_hExport = MakeChild(L"BUTTON", L"Exportar \u25BE", BS_PUSHBUTTON | WS_TABSTOP, IDC_EXPORT);
    g_hAdmin = MakeChild(L"BUTTON", L"Reiniciar como admin", BS_PUSHBUTTON | WS_TABSTOP, IDC_ADMIN);
    SendMessageW(g_hAdmin, BCM_SETSHIELD, 0, TRUE);
    if (g_elevated) ShowWindow(g_hAdmin, SW_HIDE);

    g_hInfo = CreateWindowExW(0, L"VerArranqueInfo", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_INFO, g_hInst, nullptr);

    g_hList = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LIST);
    SetWindowTheme(g_hList, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetListLogo(g_hList, K_PANEL, 0, 0);
    for (int i = 0; i < NCOLS; ++i) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lc.pszText = (LPWSTR)kCols[i].name;
        lc.cx = S(kCols[i].w);
        lc.fmt = LVCFMT_LEFT;
        ListView_InsertColumn(g_hList, i, &lc);
    }
    UpdateSortArrow();

    g_hDetail = MakeChild(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, IDC_DETAIL);
    SendMessageW(g_hDetail, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
    SendMessageW(g_hDetail, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELONG(S(8), S(8)));

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0,
                                g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom;
    int pad = S(10), ch = S(26), y = pad, x = pad;

    MoveWindow(g_hLblFilter, x, y + S(4), S(52), S(20), TRUE);
    x += S(54);
    MoveWindow(g_hFilter, x, y, S(220), ch, TRUE);
    x += S(230);
    MoveWindow(g_hCat, x, y, S(240), S(300), TRUE);
    x += S(252);
    MoveWindow(g_hHideMs, x, y + S(2), S(185), S(22), TRUE);
    x += S(190);
    MoveWindow(g_hSusp, x, y + S(2), S(150), S(22), TRUE);

    int rx = W - pad;
    if (!g_elevated) { MoveWindow(g_hAdmin, rx - S(175), y, S(175), ch, TRUE); rx -= S(185); }
    MoveWindow(g_hExport, rx - S(100), y, S(100), ch, TRUE);
    rx -= S(110);
    MoveWindow(g_hRescan, rx - S(145), y, S(145), ch, TRUE);

    y += ch + S(8);
    HDC dc = GetDC(g_hWnd);
    HGDIOBJ of = SelectObject(dc, g_hFont);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, of);
    ReleaseDC(g_hWnd, dc);
    int infoH = (tm.tmHeight + S(4)) * 2;
    MoveWindow(g_hInfo, pad, y, W - 2 * pad, infoH, TRUE);
    y += infoH + S(6);

    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int sh = sr.bottom - sr.top;
    int detH = S(190);
    int listH = std::max(S(80), H - sh - pad - y - detH - S(6));
    MoveWindow(g_hList, pad, y, W - 2 * pad, listH, TRUE);
    MoveWindow(g_hDetail, pad, y + listH + S(6), W - 2 * pad, H - sh - pad - (y + listH + S(6)), TRUE);

    int parts[4];
    parts[0] = S(160);
    parts[1] = parts[0] + S(130);
    parts[2] = std::max(parts[1] + S(100), W - S(250));
    parts[3] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 4, (LPARAM)parts);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        FillCatCombo();
        StartScan();
        return 0;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(1100);
        mm->ptMinTrackSize.y = S(600);
        return 0;
    }
    case WM_APP_PROGRESS: {
        std::wstring* p = (std::wstring*)lp;
        if ((LONG)wp == g_gen) { g_progress = *p; UpdateInfo(); }
        delete p;
        return 0;
    }
    case WM_APP_ENTRIES: {
        auto* m = (EntriesMsg*)lp;
        if ((LONG)wp == g_gen) {
            g_entries = std::move(m->e);
            g_notes = std::move(m->notes);
            g_sigTotal = (int)g_entries.size();
            g_sigDoneN = 0;
            g_progress = Fmt(L"Verificando firmas digitales de %d entradas...", g_sigTotal);
            FillCatCombo();
            Rebuild();
        }
        delete m;
        return 0;
    }
    case WM_APP_SIGS: {
        auto* v = (std::vector<SigUpdate>*)lp;
        if ((LONG)wp == g_gen) {
            for (auto& u : *v) {
                if (u.idx < 0 || u.idx >= (int)g_entries.size()) continue;
                Entry& e = g_entries[u.idx];
                e.sigDone = true;
                e.sig = u.sig;
                e.signer = u.signer;
                e.fd = u.fd;
                ComputeRisk(e);
                ++g_sigDoneN;
            }
            g_progress = Fmt(L"Verificando firmas digitales... %d / %d", g_sigDoneN, g_sigTotal);
            Rebuild();
        }
        delete v;
        return 0;
    }
    case WM_APP_SIGDONE:
        if ((LONG)wp == g_gen) {
            g_busy = false;
            g_scanSecs = (GetTickCount64() - g_scanStart) / 1000.0;
            GetLocalTime(&g_scanTime);
            SetWindowTextW(g_hRescan, L"Volver a escanear");
            EnableWindow(g_hRescan, TRUE);
            Rebuild();
        }
        return 0;
    case WM_APP_HASH: {
        auto* r = (HashResult*)lp;
        if (r->gen == g_gen && r->idx >= 0 && r->idx < (int)g_entries.size()) {
            Entry& e = g_entries[r->idx];
            e.sha = r->sha;
            ComputeRisk(e);
            UpdateDetail();
            if (r->openVt && !e.sha.empty())
                ShellExecuteW(g_hWnd, L"open", (L"https://www.virustotal.com/gui/file/" + e.sha).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (e.sha.empty()) MessageBoxW(g_hWnd, L"No se pudo leer el archivo para calcular el SHA256.", L"VerArranque", MB_ICONWARNING);
        }
        delete r;
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_hDetail) {
            SetTextColor((HDC)wp, K_TEXT);
            SetBkColor((HDC)wp, K_PANEL);
            return (LRESULT)g_kPanel;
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
        InterlockedIncrement(&g_gen);   // el hilo de trabajo se detiene solo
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
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);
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
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_BOLD;
    g_hFontBold = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.88);
    g_hFontSmall = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lstrcpyW(lf.lfFaceName, L"Consolas");
    g_hFontMono = CreateFontIndirectW(&lf);

    DarkInit();
    LoadWallpaper();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"VerArranqueMain";
    wc.hIcon = LoadAppIcon(GetSystemMetrics(SM_CXICON));
    wc.hIconSm = LoadAppIcon(GetSystemMetrics(SM_CXSMICON));
    RegisterClassExW(&wc);

    WNDCLASSEXW ic = {};
    ic.cbSize = sizeof(ic);
    ic.lpfnWndProc = InfoProc;
    ic.hInstance = hInst;
    ic.hCursor = LoadCursor(nullptr, IDC_ARROW);
    ic.lpszClassName = L"VerArranqueInfo";
    RegisterClassExW(&ic);

    std::wstring title = L"VerArranque \u2014 Qu\u00e9 se inicia con Windows (forense)";
    if (g_elevated) title += L"  [Administrador]";
    title += std::wstring(L"   \u00b7   ") + kCredit;
    int w = S(1400), ht = S(820);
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
        { FVIRTKEY | FCONTROL, 'S', IDM_EXPTXT },
        { FVIRTKEY, VK_ESCAPE, IDM_CLEARFILTER },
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
    return (int)msg.wParam;
}
