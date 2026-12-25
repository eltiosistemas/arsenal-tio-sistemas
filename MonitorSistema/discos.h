// =====================================================================
//  discos.h - Discos físicos: modelo, tipo, salud, temperatura, horas,
//  particiones con su uso y espacio sin asignar (Discos.ps1)
//  Se lee por WMI (ROOT\Microsoft\Windows\Storage) en un hilo aparte.
// =====================================================================
#pragma once
#include "comun.h"
#include "tabla.h"

struct PartInfo {
    int number = 0;
    ULONGLONG offset = 0, size = 0;
    wchar_t letter = 0;
    std::wstring type, label, fs;
    bool hasVol = false;
    ULONGLONG volSize = 0, volFree = 0;
};

struct DiskInfo {
    int number = 0;
    std::wstring model, bus, media, health, opstatus, deviceId;
    int healthCode = -1;   // 0 bien, 1 advertencia, 2 mala
    ULONGLONG size = 0;
    bool isBoot = false, isSystem = false;
    double temp = -1, tempMax = -1, hours = -1, wear = -1, errors = -1;
    std::vector<PartInfo> parts;
};

struct DiskResult {
    std::vector<DiskInfo> disks;
    bool storageApi = false;
    bool reliability = false;
    ULONGLONG ms = 0;
};

static DiskResult* g_disks = nullptr;   // último resultado (lo usa también el Resumen)
static bool g_diskBusy = false;

static const wchar_t* BusName(int b) {
    switch (b) {
    case 1: return L"SCSI";   case 2: return L"ATAPI";  case 3: return L"ATA";     case 4: return L"1394";
    case 5: return L"SSA";    case 6: return L"Fibre Channel"; case 7: return L"USB"; case 8: return L"RAID";
    case 9: return L"iSCSI";  case 10: return L"SAS";   case 11: return L"SATA";   case 12: return L"SD";
    case 13: return L"MMC";   case 14: return L"Virtual"; case 15: return L"VHD";  case 16: return L"Espacios de almac.";
    case 17: return L"NVMe";
    default: return L"Desconocida";
    }
}

static std::wstring PartTypeName(const std::wstring& gpt, int mbr, bool isSystem) {
    std::wstring g = Lower(gpt);
    if (g.find(L"c12a7328-f81f-11d2-ba4b-00a0c93ec93b") != std::wstring::npos) return L"Sistema EFI";
    if (g.find(L"e3c9e316-0b5c-4db8-817d-f92df00215ae") != std::wstring::npos) return L"Reservada (MSR)";
    if (g.find(L"de94bba4-06d1-4d40-a16a-bfd50179d6ac") != std::wstring::npos) return L"Recuperación";
    if (g.find(L"ebd0a0a2-b9e5-4433-87c0-68b6b72699c7") != std::wstring::npos) return isSystem ? L"Sistema" : L"Básica";
    if (!g.empty()) return L"Otra (GPT)";
    switch (mbr) {
    case 7:  return isSystem ? L"Sistema (NTFS)" : L"Básica";
    case 6: case 11: case 12: case 14: return L"FAT";
    case 39: return L"Recuperación";
    case 239: return L"Sistema EFI";
    case 5: case 15: return L"Extendida";
    default: return isSystem ? L"Sistema" : L"Básica";
    }
}

static void FillVolume(PartInfo& p, const std::wstring& access) {
    std::wstring path = access;
    if (path.empty()) return;
    if (path.back() != L'\\') path += L'\\';
    ULARGE_INTEGER avail, total, freeB;
    if (!GetDiskFreeSpaceExW(path.c_str(), &avail, &total, &freeB)) return;
    p.hasVol = true;
    p.volSize = total.QuadPart;
    p.volFree = freeB.QuadPart;
    wchar_t label[MAX_PATH + 1] = {}, fs[MAX_PATH + 1] = {};
    if (GetVolumeInformationW(path.c_str(), label, MAX_PATH, nullptr, nullptr, nullptr, fs, MAX_PATH)) {
        p.label = label;
        p.fs = fs;
    }
}

static void QueryDisks(DiskResult& r) {
    Wmi w;
    if (w.Open(L"ROOT\\Microsoft\\Windows\\Storage")) {
        r.storageApi = true;
        w.Query(L"SELECT * FROM MSFT_Disk", [&](IWbemClassObject* o) {
            DiskInfo d;
            d.number = (int)WNum(o, L"Number", -1);
            d.model = TrimSpaces(WStr(o, L"FriendlyName"));
            d.size = (ULONGLONG)WNum(o, L"Size", 0);
            d.bus = BusName((int)WNum(o, L"BusType", 0));
            d.healthCode = (int)WNum(o, L"HealthStatus", -1);
            d.isBoot = WBool(o, L"IsBoot");
            d.isSystem = WBool(o, L"IsSystem");
            std::wstring ops;
            for (auto& s : WStrArr(o, L"OperationalStatus")) {
                int v = _wtoi(s.c_str());
                const wchar_t* t = v == 2 ? L"OK" : v == 3 ? L"Degradado" : v == 0xD010 ? L"En línea" : v == 0xD011 ? L"No preparado"
                                 : v == 0xD012 ? L"Sin medio" : v == 0xD013 ? L"Sin conexión" : v == 0xD014 ? L"Con errores" : nullptr;
                if (!t) continue;
                if (!ops.empty()) ops += L", ";
                ops += t;
            }
            d.opstatus = ops;
            r.disks.push_back(d);
        });

        struct Phys { std::wstring media, objPath; int health = -1; };
        std::map<std::wstring, Phys> phys;
        w.Query(L"SELECT * FROM MSFT_PhysicalDisk", [&](IWbemClassObject* o) {
            Phys p;
            int mt = (int)WNum(o, L"MediaType", 0);
            p.media = mt == 3 ? L"HDD" : mt == 4 ? L"SSD" : mt == 5 ? L"SCM" : L"";
            p.health = (int)WNum(o, L"HealthStatus", -1);
            p.objPath = WStr(o, L"__RELPATH");
            phys[WStr(o, L"DeviceId")] = p;
        });

        // Temperatura, horas de uso, desgaste y errores (mejor como administrador)
        std::map<std::wstring, IWbemClassObject*> rel;
        auto takeRel = [&](const std::wstring& dev, IWbemClassObject* o) {
            if (dev.empty() || rel.count(dev)) return;
            o->AddRef();
            rel[dev] = o;
        };
        w.Query(L"SELECT * FROM MSFT_StorageReliabilityCounter", [&](IWbemClassObject* o) { takeRel(WStr(o, L"DeviceId"), o); });
        for (auto& kv : phys) {
            if (rel.count(kv.first) || kv.second.objPath.empty()) continue;
            std::wstring q = L"ASSOCIATORS OF {" + kv.second.objPath + L"} WHERE ResultClass = MSFT_StorageReliabilityCounter";
            std::wstring dev = kv.first;
            w.Query(q.c_str(), [&](IWbemClassObject* o) { takeRel(dev, o); });
        }

        for (auto& d : r.disks) {
            d.deviceId = Fmt(L"%d", d.number);
            auto p = phys.find(d.deviceId);
            if (p != phys.end()) {
                d.media = p->second.media;
                if (d.healthCode < 0) d.healthCode = p->second.health;
            }
            auto it = rel.find(d.deviceId);
            if (it != rel.end()) {
                IWbemClassObject* o = it->second;
                r.reliability = true;
                d.temp = WNum(o, L"Temperature", -1);
                d.tempMax = WNum(o, L"TemperatureMax", -1);
                d.hours = WNum(o, L"PowerOnHours", -1);
                d.wear = WNum(o, L"Wear", -1);
                double re = WNum(o, L"ReadErrorsUncorrected", -1), we = WNum(o, L"WriteErrorsUncorrected", -1);
                if (re >= 0 || we >= 0) d.errors = std::max(0.0, re) + std::max(0.0, we);
            }
        }
        for (auto& kv : rel) kv.second->Release();

        w.Query(L"SELECT * FROM MSFT_Partition", [&](IWbemClassObject* o) {
            int dn = (int)WNum(o, L"DiskNumber", -1);
            PartInfo p;
            p.number = (int)WNum(o, L"PartitionNumber", 0);
            p.offset = (ULONGLONG)WNum(o, L"Offset", 0);
            p.size = (ULONGLONG)WNum(o, L"Size", 0);
            int dl = (int)WNum(o, L"DriveLetter", 0);
            if (dl >= L'A' && dl <= L'Z') p.letter = (wchar_t)dl;
            p.type = PartTypeName(WStr(o, L"GptType"), (int)WNum(o, L"MbrType", 0), WBool(o, L"IsSystem"));
            std::wstring access;
            for (auto& a : WStrArr(o, L"AccessPaths")) {
                if (a.size() >= 2 && a[1] == L':') { access = a; break; }
                if (access.empty() && StartsWithI(a, L"\\\\?\\Volume")) access = a;
            }
            if (p.letter && access.empty()) access = std::wstring(1, p.letter) + L":\\";
            FillVolume(p, access);
            for (auto& d : r.disks)
                if (d.number == dn) { d.parts.push_back(p); break; }
        });
        for (auto& d : r.disks)
            std::sort(d.parts.begin(), d.parts.end(), [](const PartInfo& a, const PartInfo& b) { return a.offset < b.offset; });
        std::sort(r.disks.begin(), r.disks.end(), [](const DiskInfo& a, const DiskInfo& b) { return a.number < b.number; });
    }

    if (r.disks.empty()) {   // Windows 7 o sin el proveedor de almacenamiento: Win32_DiskDrive
        Wmi c;
        if (c.Open(L"ROOT\\CIMV2")) {
            c.Query(L"SELECT Index, Model, Size, InterfaceType, Status FROM Win32_DiskDrive", [&](IWbemClassObject* o) {
                DiskInfo d;
                d.number = (int)WNum(o, L"Index", 0);
                d.model = TrimSpaces(WStr(o, L"Model"));
                d.size = (ULONGLONG)WNum(o, L"Size", 0);
                d.bus = WStr(o, L"InterfaceType");
                std::wstring st = WStr(o, L"Status");
                d.healthCode = EqualsI(st, L"OK") ? 0 : st.empty() ? -1 : 1;
                d.opstatus = st;
                r.disks.push_back(d);
            });
        }
        if (!r.disks.empty()) {   // las unidades con letra, en un disco aparte
            DiskInfo u;
            u.number = -1;
            u.model = L"Unidades (sin detalle de particiones)";
            for (int i = 0; i < 26; ++i) {
                if (!(GetLogicalDrives() & (1u << i))) continue;
                wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
                if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
                PartInfo p;
                p.letter = root[0];
                p.type = L"Básica";
                FillVolume(p, root);
                p.size = p.volSize;
                u.parts.push_back(p);
            }
            r.disks.push_back(u);
        }
    }
}

static DWORD WINAPI DiskThread(LPVOID) {
    ComThread com;
    ULONGLONG t0 = GetTickCount64();
    DiskResult* r = new DiskResult;
    QueryDisks(*r);
    r->ms = GetTickCount64() - t0;
    if (!PostMessageW(g_hWnd, WM_APP_DISKS, 0, (LPARAM)r)) delete r;
    return 0;
}

static void StartDiskScan() {
    if (g_diskBusy) return;
    g_diskBusy = true;
    HANDLE h = CreateThread(nullptr, 0, DiskThread, nullptr, 0, nullptr);
    if (h) CloseHandle(h);
    else g_diskBusy = false;
}

static std::wstring HealthText(int h, COLORREF& col) {
    switch (h) {
    case 0: col = K_GREEN; return L"BUENA";
    case 1: col = K_ORANGE; return L"ADVERTENCIA - haz copia de seguridad";
    case 2: col = K_RED; return L"MALA - respalda tus datos YA";
    default: col = K_DIM; return L"Desconocida";
    }
}

enum { DK_ITEM = 0, DK_TYPE, DK_CAP, DK_USED, DK_FREE, DK_PCT, DK_HEALTH, DK_TEMP, DK_HOURS, DK_DETAIL, NDK };

static std::vector<ColDef> DiskCols() {
    return {
        { L"Disco / partición", 270 },
        { L"Tipo", 150 },
        { L"Capacidad", 85, LVCFMT_RIGHT },
        { L"Usado", 85, LVCFMT_RIGHT },
        { L"Libre", 85, LVCFMT_RIGHT },
        { L"Uso", 110, LVCFMT_RIGHT, false, 1 },
        { L"Salud / estado", 170 },
        { L"Temperatura", 130 },
        { L"Horas de uso", 150 },
        { L"Detalle", 420 },
    };
}

// Filas de la pestaña Discos y cuántos avisos hay
static std::vector<Row> BuildDiskRows(int& problems) {
    std::vector<Row> rows;
    problems = 0;
    if (!g_disks) return rows;
    for (const auto& d : g_disks->disks) {
        RowB b(NDK);
        COLORREF hc;
        std::wstring ht = HealthText(d.healthCode, hc);
        if (d.healthCode == 1 || d.healthCode == 2) problems++;
        std::wstring tipo = d.media.empty() ? L"Desconocido" : d.media;
        tipo += L"  ·  " + d.bus;
        std::wstring name = d.number >= 0 ? Fmt(L"DISCO %d   %s", d.number, d.model.c_str()) : d.model;
        b.s(DK_ITEM, name, K_TEXT).s(DK_TYPE, tipo, K_MAGENTA);
        if (d.size) b.v(DK_CAP, FormatGB((double)d.size), (double)d.size, K_TEXT);
        b.s(DK_HEALTH, d.number >= 0 ? ht : L"", hc);
        if (d.temp > 0) {
            COLORREF tc = d.temp >= 55 ? K_RED : d.temp >= 45 ? K_ORANGE : K_GREEN;
            std::wstring tt = Fmt(L"%.0f °C %s", d.temp, d.temp >= 55 ? L"CALIENTE" : d.temp >= 45 ? L"(algo tibio)" : L"(normal)");
            if (d.tempMax > 0) tt += Fmt(L"  máx %.0f", d.tempMax);
            b.s(DK_TEMP, tt, tc);
        } else if (d.number >= 0) b.s(DK_TEMP, g_elevated ? L"no disponible" : L"(requiere admin)", K_DIM);
        if (d.hours > 0) b.s(DK_HOURS, Fmt(L"%.0f h  (%.1f años)", d.hours, d.hours / 8760.0), K_CYAN);
        std::wstring det = d.opstatus;
        auto add = [&](const std::wstring& s) { if (!det.empty()) det += L"  ·  "; det += s; };
        if (d.isBoot || d.isSystem) add(L"disco del sistema (aquí está Windows)");
        if (d.wear >= 0 && d.media == L"SSD") add(Fmt(L"desgaste SSD %.0f %%", d.wear));
        COLORREF dc = K_TEXT2;
        if (d.errors > 0) { add(Fmt(L"ERRORES: %.0f de lectura/escritura no corregidos", d.errors)); problems++; dc = K_RED; }
        b.s(DK_DETAIL, det, dc);
        b.r.bk = RGB(28, 24, 44);
        b.r.bold = true;
        b.r.key = Fmt(L"disk%d", d.number);
        rows.push_back(std::move(b.r));

        ULONGLONG used = 0;
        for (const auto& p : d.parts) {
            used += p.size;
            RowB pb(NDK);
            std::wstring letra = p.letter ? std::wstring(1, p.letter) + L":" : L"(sin letra)";
            std::wstring etiqueta = !p.label.empty() ? p.label : p.type;
            pb.s(DK_ITEM, L"      " + letra + L"   " + etiqueta, p.letter ? K_CYAN : K_TEXT2);
            pb.s(DK_TYPE, (p.fs.empty() ? L"" : p.fs + L"  ·  ") + p.type, K_TEXT2);
            if (p.hasVol && p.volSize) {
                ULONGLONG u = p.volSize - p.volFree;
                double pct = u * 100.0 / (double)p.volSize;
                COLORREF pc = pct >= 90 ? K_RED : pct >= 80 ? K_ORANGE : K_GREEN;
                pb.v(DK_CAP, FormatGB((double)p.volSize), (double)p.volSize, K_TEXT)
                  .v(DK_USED, FormatGB((double)u), (double)u, K_YELLOW)
                  .v(DK_FREE, FormatGB((double)p.volFree), (double)p.volFree, K_GREEN)
                  .v(DK_PCT, Fmt(L"%.1f %%", pct), pct, pc).b(DK_PCT, pct / 100.0);
                if (pct >= 90) { pb.s(DK_HEALTH, L"CASI LLENO", K_RED); problems++; }
                else if (pct >= 80) pb.s(DK_HEALTH, L"poco espacio", K_ORANGE);
                else pb.s(DK_HEALTH, L"OK", K_GREEN);
            } else {
                pb.v(DK_CAP, FormatGB((double)p.size), (double)p.size, K_TEXT2);
                pb.s(DK_DETAIL, L"partición del sistema / oculta", K_DIM);
            }
            pb.r.key = Fmt(L"disk%d-p%d-%llu", d.number, p.number, p.offset);
            pb.r.path = p.letter ? std::wstring(1, p.letter) + L":\\" : L"";
            rows.push_back(std::move(pb.r));
        }
        if (d.number >= 0 && d.parts.empty()) {
            RowB eb(NDK);
            eb.s(DK_ITEM, L"      (sin particiones: disco vacío o sin inicializar)", K_DIM);
            eb.r.key = Fmt(L"disk%d-empty", d.number);
            rows.push_back(std::move(eb.r));
        }
        if (d.number >= 0 && d.size > used && d.size - used > 1024ULL * 1024 * 1024) {
            ULONGLONG un = d.size - used;
            RowB ub(NDK);
            ub.s(DK_ITEM, L"      ESPACIO SIN ASIGNAR", K_ORANGE)
              .v(DK_CAP, FormatGB((double)un), (double)un, K_ORANGE)
              .s(DK_DETAIL, L"No lo estás usando: puedes crear una unidad nueva en Administración de discos (diskmgmt.msc)", K_ORANGE);
            ub.r.key = Fmt(L"disk%d-free", d.number);
            rows.push_back(std::move(ub.r));
        }
    }
    return rows;
}
