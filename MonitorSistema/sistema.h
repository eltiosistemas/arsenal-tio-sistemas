// =====================================================================
//  sistema.h - Estado general: equipo, hora, CPU, RAM, red y unidades
//  (lo que hacía EstadoSistema.ps1, pero en tiempo real)
// =====================================================================
#pragma once
#include "comun.h"

static const int HIST_N = 120;   // muestras de las gráficas (120 s)

static std::vector<double> g_cpuHist(HIST_N, 0.0), g_ramHist(HIST_N, 0.0);
static std::vector<double> g_down(HIST_N, 0.0), g_up(HIST_N, 0.0);
static double g_cpuNow = 0, g_ramPct = 0;
static ULONGLONG g_ramTotal = 0, g_ramAvail = 0;
static double g_totDown = 0, g_totUp = 0;   // bytes en la sesión (adaptadores)

// Datos fijos del equipo
static std::wstring g_compName, g_userName, g_osName, g_cpuName;
static int g_nCpu = 1;

struct VolInfo {
    std::wstring root, label, fs;
    ULONGLONG total = 0, freeB = 0;
};
static std::vector<VolInfo> g_vols;

struct AdapterInfo {
    std::wstring name;
    ULONG64 speed = 0;
};
static std::vector<AdapterInfo> g_adapters;

// Estado de un porcentaje: OK / ALTO / CRITICO (umbrales de los scripts)
static const wchar_t* LevelText(double pct, double alto, double crit) {
    return pct >= crit ? L"CRÍTICO" : pct >= alto ? L"ALTO" : L"OK";
}

static void SysInit() {
    wchar_t b[256] = {};
    DWORD n = 256;
    if (GetComputerNameW(b, &n)) g_compName = b;
    n = 256;
    if (GetUserNameW(b, &n)) g_userName = b;

    const wchar_t* cv = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    std::wstring prod = ReadRegStr(HKEY_LOCAL_MACHINE, cv, L"ProductName", KEY_WOW64_64KEY);
    std::wstring disp = ReadRegStr(HKEY_LOCAL_MACHINE, cv, L"DisplayVersion", KEY_WOW64_64KEY);
    if (disp.empty()) disp = ReadRegStr(HKEY_LOCAL_MACHINE, cv, L"ReleaseId", KEY_WOW64_64KEY);
    std::wstring build = ReadRegStr(HKEY_LOCAL_MACHINE, cv, L"CurrentBuild", KEY_WOW64_64KEY);
    int bn = _wtoi(build.c_str());
    if (bn >= 22000) {   // Windows 11 sigue diciendo "Windows 10" en el registro
        size_t k = prod.find(L"Windows 10");
        if (k != std::wstring::npos) prod.replace(k, 10, L"Windows 11");
    }
    g_osName = prod.empty() ? L"Windows" : prod;
    if (!disp.empty()) g_osName += L" " + disp;
    if (!build.empty()) g_osName += L" (compilación " + build + L")";

    g_cpuName = TrimSpaces(ReadRegStr(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString"));
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    g_nCpu = std::max(1, (int)si.dwNumberOfProcessors);
}

static std::wstring UptimeText() {
    ULONGLONG s = GetTickCount64() / 1000;
    return Fmt(L"%llu días, %llu horas, %llu min", s / 86400, (s / 3600) % 24, (s / 60) % 60);
}

static std::wstring DateText() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t d[128] = {};
    if (!GetDateFormatEx(L"es-ES", 0, &t, L"dddd dd/MM/yyyy", d, 128, nullptr))
        swprintf(d, 128, L"%02d/%02d/%04d", t.wDay, t.wMonth, t.wYear);
    return d;
}

static std::wstring TimeText() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return Fmt(L"%02d:%02d:%02d", t.wHour, t.wMinute, t.wSecond);
}

static void PushHist(std::vector<double>& h, double v) {
    h.erase(h.begin());
    h.push_back(v);
}

// --- CPU total y RAM ---
static ULONGLONG g_prevIdle = 0, g_prevKernel = 0, g_prevUser = 0;
static bool g_cpuInit = false;

static ULONGLONG FtU(const FILETIME& f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; }

static void SampleCpuRam() {
    FILETIME fi, fk, fu;
    if (GetSystemTimes(&fi, &fk, &fu)) {
        ULONGLONG i = FtU(fi), k = FtU(fk), u = FtU(fu);
        if (g_cpuInit) {
            ULONGLONG di = i - g_prevIdle, dk = k - g_prevKernel, du = u - g_prevUser;
            ULONGLONG tot = dk + du;   // el tiempo de kernel incluye el ocioso
            g_cpuNow = tot ? std::min(100.0, std::max(0.0, (double)(tot - di) * 100.0 / (double)tot)) : 0;
            PushHist(g_cpuHist, g_cpuNow);
        }
        g_prevIdle = i; g_prevKernel = k; g_prevUser = u;
        g_cpuInit = true;
    }
    MEMORYSTATUSEX ms = { sizeof(ms) };
    if (GlobalMemoryStatusEx(&ms)) {
        g_ramTotal = ms.ullTotalPhys;
        g_ramAvail = ms.ullAvailPhys;
        g_ramPct = g_ramTotal ? (double)(g_ramTotal - g_ramAvail) * 100.0 / (double)g_ramTotal : 0;
        if (g_ramHist.back() == 0) std::fill(g_ramHist.begin(), g_ramHist.end(), g_ramPct);
        PushHist(g_ramHist, g_ramPct);
    }
}

// --- Tráfico de los adaptadores de red (bytes/s) ---
static std::unordered_map<ULONG64, std::pair<ULONG64, ULONG64>> g_ifPrev;
static ULONGLONG g_lastNetTick = 0;
static bool g_netInit = false;

static void SampleNet() {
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

    std::vector<AdapterInfo> ads;
    ULONG64 din = 0, dout = 0;
    for (ULONG i = 0; i < t->NumEntries; ++i) {
        const MIB_IF_ROW2& r = t->Table[i];
        if (!usable(r, anyHw)) continue;
        ads.push_back({ r.Alias, std::max(r.ReceiveLinkSpeed, r.TransmitLinkSpeed) });
        ULONG64 key = r.InterfaceLuid.Value;
        auto it = g_ifPrev.find(key);
        if (it != g_ifPrev.end()) {
            if (r.InOctets >= it->second.first) din += r.InOctets - it->second.first;
            if (r.OutOctets >= it->second.second) dout += r.OutOctets - it->second.second;
        }
        g_ifPrev[key] = std::make_pair((ULONG64)r.InOctets, (ULONG64)r.OutOctets);
    }
    FreeMibTable(t);
    g_adapters.swap(ads);

    ULONGLONG now = GetTickCount64();
    if (g_netInit) {
        double secs = std::max(0.05, (now - g_lastNetTick) / 1000.0);
        PushHist(g_down, (double)din / secs);
        PushHist(g_up, (double)dout / secs);
        g_totDown += (double)din;
        g_totUp += (double)dout;
    }
    g_netInit = true;
    g_lastNetTick = now;
}

// --- Unidades fijas (C:, D:...) ---
static void SampleVolumes() {
    std::vector<VolInfo> v;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        VolInfo vi;
        vi.root = std::wstring(root, 2);
        ULARGE_INTEGER avail, total, freeB;
        if (!GetDiskFreeSpaceExW(root, &avail, &total, &freeB)) continue;
        vi.total = total.QuadPart;
        vi.freeB = freeB.QuadPart;
        wchar_t label[MAX_PATH + 1] = {}, fs[MAX_PATH + 1] = {};
        if (GetVolumeInformationW(root, label, MAX_PATH, nullptr, nullptr, nullptr, fs, MAX_PATH)) {
            vi.label = label;
            vi.fs = fs;
        }
        v.push_back(vi);
    }
    g_vols.swap(v);
}

static double VolPct(const VolInfo& v) { return v.total ? (double)(v.total - v.freeB) * 100.0 / (double)v.total : 0; }
