// =====================================================================
//  procesos.h - Consumo de CPU, RAM y disco por proceso y por programa
//  (lo que hacía Procesos.ps1, medido cada segundo)
// =====================================================================
#pragma once
#include "comun.h"
#include "sistema.h"
#include "tabla.h"

struct ProcCache {
    HANDLE h = nullptr;
    ULONGLONG create = 0;
    ULONGLONG cpu = 0, io = 0;
    bool init = false;
    std::wstring path;
};

struct ProcInfo {
    DWORD pid = 0, ppid = 0, threads = 0;
    std::wstring name, path;
    double cpu = 0, ioRate = 0;
    ULONGLONG ram = 0;
};

struct ProgInfo {
    std::wstring name, path;
    int count = 0, threads = 0;
    double cpu = 0, io = 0;
    ULONGLONG ram = 0;
    std::vector<DWORD> pids;
};

static std::unordered_map<DWORD, ProcCache> g_pcache;
static std::vector<ProcInfo> g_procs;
static std::unordered_map<DWORD, size_t> g_procIdx;   // pid → posición en g_procs
static std::vector<ProgInfo> g_progs;
static ULONGLONG g_lastProcTick = 0;
static bool g_groupProcs = true;

static std::wstring NameOfPid(DWORD pid) {
    if (pid == 0) return L"System Idle Process";
    if (pid == 4) return L"System";
    auto it = g_procIdx.find(pid);
    if (it != g_procIdx.end()) return g_procs[it->second].name;
    return Fmt(L"PID %u", pid);
}

static std::wstring PathOfPid(DWORD pid) {
    auto it = g_procIdx.find(pid);
    if (it != g_procIdx.end()) return g_procs[it->second].path;
    return L"";
}

static void SampleProcesses() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    ULONGLONG now = GetTickCount64();
    double ms = g_lastProcTick ? std::max(50.0, (double)(now - g_lastProcTick)) : 0;
    g_lastProcTick = now;

    std::vector<ProcInfo> list;
    std::unordered_set<DWORD> alive;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == 0) continue;
            ProcInfo p;
            p.pid = pe.th32ProcessID;
            p.ppid = pe.th32ParentProcessID;
            p.threads = pe.cntThreads;
            p.name = StripExe(pe.szExeFile);
            alive.insert(p.pid);

            ProcCache& c = g_pcache[p.pid];
            if (!c.h) {
                c.h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, p.pid);
                if (!c.h) c.h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p.pid);
                c.init = false;
                c.path.clear();
            }
            if (c.h) {
                FILETIME cr, ex, k, u;
                if (GetProcessTimes(c.h, &cr, &ex, &k, &u)) {
                    ULONGLONG create = FtU(cr);
                    if (c.init && create != c.create) {   // el PID se reutilizó
                        c.init = false;
                        c.path.clear();
                    }
                    ULONGLONG cpu = FtU(k) + FtU(u);
                    IO_COUNTERS io = {};
                    ULONGLONG iob = GetProcessIoCounters(c.h, &io) ? io.ReadTransferCount + io.WriteTransferCount : 0;
                    if (c.init && ms > 0) {
                        p.cpu = std::max(0.0, (double)(cpu - c.cpu) / (ms * 10000.0) / g_nCpu * 100.0);
                        p.ioRate = iob >= c.io ? (double)(iob - c.io) / (ms / 1000.0) : 0;
                    }
                    c.create = create;
                    c.cpu = cpu;
                    c.io = iob;
                    c.init = true;
                }
                PROCESS_MEMORY_COUNTERS pmc = {};
                pmc.cb = sizeof(pmc);
                if (GetProcessMemoryInfo(c.h, &pmc, sizeof(pmc))) p.ram = pmc.WorkingSetSize;
                if (c.path.empty()) {
                    wchar_t buf[MAX_PATH * 2];
                    DWORD len = MAX_PATH * 2;
                    if (QueryFullProcessImageNameW(c.h, 0, buf, &len)) c.path.assign(buf, len);
                    else c.path = L" ";   // no reintentar cada segundo
                }
                p.path = c.path == L" " ? L"" : c.path;
            }
            if (p.pid == 4) p.name = L"System";
            list.push_back(std::move(p));
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    for (auto it = g_pcache.begin(); it != g_pcache.end();) {
        if (!alive.count(it->first)) {
            if (it->second.h) CloseHandle(it->second.h);
            it = g_pcache.erase(it);
        } else ++it;
    }

    g_procs.swap(list);
    g_procIdx.clear();
    for (size_t i = 0; i < g_procs.size(); ++i) g_procIdx[g_procs[i].pid] = i;

    // Agrupar por programa (un navegador abre muchos procesos)
    std::unordered_map<std::wstring, size_t> idx;
    std::vector<ProgInfo> progs;
    for (const auto& p : g_procs) {
        std::wstring k = Lower(p.name);
        auto it = idx.find(k);
        if (it == idx.end()) {
            idx[k] = progs.size();
            ProgInfo g;
            g.name = p.name;
            progs.push_back(g);
            it = idx.find(k);
        }
        ProgInfo& g = progs[it->second];
        g.count++;
        g.cpu += p.cpu;
        g.ram += p.ram;
        g.io += p.ioRate;
        g.threads += p.threads;
        g.pids.push_back(p.pid);
        if (g.path.empty()) g.path = p.path;
    }
    g_progs.swap(progs);
}

static COLORREF CpuColor(double pct) {
    return pct >= 50 ? K_RED : pct >= 20 ? K_ORANGE : pct >= 5 ? K_YELLOW : pct >= 0.5 ? K_GREEN : K_DIM;
}

enum { PR_NAME = 0, PR_COUNT, PR_CPU, PR_RAM, PR_RAMPCT, PR_DISK, PR_THREADS, PR_PIDS, PR_PATH, NPR };

static std::vector<ColDef> ProcCols(bool grouped) {
    return {
        { grouped ? L"Programa" : L"Proceso", 190 },
        { grouped ? L"Procesos" : L"PID", 70, LVCFMT_RIGHT, true },
        { L"CPU", 80, LVCFMT_RIGHT, true, K_ORANGE },
        { L"RAM", 95, LVCFMT_RIGHT, true, K_BLUE },
        { L"% de la RAM", 90, LVCFMT_RIGHT, true },
        { L"Disco (lect.+escr.)", 125, LVCFMT_RIGHT, true },
        { L"Hilos", 60, LVCFMT_RIGHT, true },
        { grouped ? L"PIDs" : L"PID padre", 150 },
        { L"Ruta", 380 },
    };
}

static std::wstring PidList(const std::vector<DWORD>& pids) {
    std::vector<DWORD> v = pids;
    std::sort(v.begin(), v.end());
    std::wstring s;
    for (size_t i = 0; i < v.size() && i < 6; ++i) {
        if (i) s += L", ";
        s += Fmt(L"%u", v[i]);
    }
    if (v.size() > 6) s += Fmt(L"  (+%d)", (int)v.size() - 6);
    return s;
}

static std::vector<Row> BuildProcRows() {
    std::vector<Row> rows;
    double ramTot = g_ramTotal ? (double)g_ramTotal : 1.0;
    double maxCpu = 1, maxRam = 1;
    if (g_groupProcs) {
        for (auto& g : g_progs) { maxCpu = std::max(maxCpu, g.cpu); maxRam = std::max(maxRam, (double)g.ram); }
        for (auto& g : g_progs) {
            RowB b(NPR);
            double rp = g.ram * 100.0 / ramTot;
            b.s(PR_NAME, g.name, g.cpu >= 0.5 ? K_TEXT : K_TEXT2)
             .v(PR_COUNT, Fmt(L"%d", g.count), g.count, K_CYAN)
             .v(PR_CPU, Fmt(L"%.1f %%", g.cpu), g.cpu, CpuColor(g.cpu)).b(PR_CPU, g.cpu / std::max(10.0, maxCpu))
             .v(PR_RAM, FormatBytes((double)g.ram), (double)g.ram, K_BLUE).b(PR_RAM, g.ram / maxRam)
             .v(PR_RAMPCT, Fmt(L"%.1f %%", rp), rp, rp >= 20 ? K_ORANGE : K_TEXT2)
             .v(PR_DISK, g.io >= 1024 ? FormatRate(g.io) : L"", g.io, K_MAGENTA)
             .v(PR_THREADS, Fmt(L"%d", g.threads), g.threads, K_DIM)
             .s(PR_PIDS, PidList(g.pids), K_DIM)
             .s(PR_PATH, g.path, K_DIM);
            b.r.key = Lower(g.name);
            b.r.pids = g.pids;
            b.r.pid = g.pids.empty() ? 0 : g.pids[0];
            b.r.path = g.path;
            rows.push_back(std::move(b.r));
        }
    } else {
        for (auto& p : g_procs) { maxCpu = std::max(maxCpu, p.cpu); maxRam = std::max(maxRam, (double)p.ram); }
        for (auto& p : g_procs) {
            RowB b(NPR);
            double rp = p.ram * 100.0 / ramTot;
            b.s(PR_NAME, p.name, p.cpu >= 0.5 ? K_TEXT : K_TEXT2)
             .v(PR_COUNT, Fmt(L"%u", p.pid), p.pid, K_CYAN)
             .v(PR_CPU, Fmt(L"%.1f %%", p.cpu), p.cpu, CpuColor(p.cpu)).b(PR_CPU, p.cpu / std::max(10.0, maxCpu))
             .v(PR_RAM, FormatBytes((double)p.ram), (double)p.ram, K_BLUE).b(PR_RAM, p.ram / maxRam)
             .v(PR_RAMPCT, Fmt(L"%.1f %%", rp), rp, rp >= 20 ? K_ORANGE : K_TEXT2)
             .v(PR_DISK, p.ioRate >= 1024 ? FormatRate(p.ioRate) : L"", p.ioRate, K_MAGENTA)
             .v(PR_THREADS, Fmt(L"%u", p.threads), p.threads, K_DIM)
             .s(PR_PIDS, Fmt(L"%u  (%s)", p.ppid, NameOfPid(p.ppid).c_str()), K_DIM)
             .s(PR_PATH, p.path, K_DIM);
            b.r.key = Fmt(L"%u", p.pid);
            b.r.pid = p.pid;
            b.r.pids = { p.pid };
            b.r.path = p.path;
            rows.push_back(std::move(b.r));
        }
    }
    return rows;
}

// Top N programas por CPU o RAM (para el Resumen)
static std::vector<const ProgInfo*> TopProgs(int n, bool byRam) {
    std::vector<const ProgInfo*> v;
    for (auto& g : g_progs) if (!EqualsI(g.name, L"System Idle Process")) v.push_back(&g);
    std::sort(v.begin(), v.end(), [byRam](const ProgInfo* a, const ProgInfo* b) {
        return byRam ? a->ram > b->ram : a->cpu > b->cpu;
    });
    if ((int)v.size() > n) v.resize(n);
    return v;
}
