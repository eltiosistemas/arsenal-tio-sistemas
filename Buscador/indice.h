// =====================================================================
//  indice.h - Índice de TODOS los archivos de los discos
//
//  Modo rápido (administrador + NTFS):
//    Lee la MFT (la tabla maestra de NTFS) directamente del disco: nombre,
//    carpeta, tamaño, fecha y atributos de cada archivo en unos segundos,
//    sin recorrer carpetas. Después sigue el diario USN del disco para
//    enterarse al instante de cada archivo creado, borrado o renombrado.
//
//  Modo normal (sin administrador, o discos FAT/exFAT/ReFS):
//    Recorre las carpetas con FindFirstFileEx (más lento, sin cambios en vivo).
// =====================================================================
#pragma once
#include "comun.h"

enum : uint16_t { RF_VALID = 1, RF_DIR = 2, RF_NAMED = 4 };

#pragma pack(push, 4)
struct Rec {
    uint32_t parent = 0;    // índice de la carpeta padre (mismo disco)
    uint32_t nameOff = 0;   // posición del nombre en names / lnames
    uint16_t nameLen = 0;
    uint16_t flags = 0;
    uint32_t attrs = 0;     // atributos de Windows (oculto, sistema...)
    uint64_t size = 0;
    uint64_t mtime = 0;     // FILETIME de la última modificación
};
#pragma pack(pop)

struct Volume {
    wchar_t letter = L'C';
    std::wstring root;            // "C:"
    std::wstring fs;              // NTFS, FAT32...
    bool mft = false, live = false;
    uint32_t rootRec = 5;
    std::vector<Rec> recs;
    std::vector<wchar_t> names, lnames;   // nombres originales y en minúsculas (terminados en 0)
    std::vector<uint8_t> rank;            // solo al leer la MFT: calidad del nombre guardado
    HANDLE h = INVALID_HANDLE_VALUE;      // volumen abierto (OpenFileById)
    DWORDLONG journalId = 0;
    USN nextUsn = 0;
    // Rutas de las carpetas (se calculan cuando hacen falta)
    std::atomic<bool> pathsOk{ false };
    std::unordered_map<uint32_t, std::wstring> dirPath, dirPathL;
    std::unordered_map<uint32_t, uint32_t> dirRank;    // orden alfabético de la carpeta (para ordenar por ruta)
    std::mutex pathMx;
    // Estadísticas
    std::atomic<uint64_t> progress{ 0 };
    uint64_t files = 0, dirs = 0;
    double secs = 0;
    std::wstring note;
    bool done = false;
};

static std::vector<std::unique_ptr<Volume>> g_vols;
static SRWLOCK g_idxLock = SRWLOCK_INIT;            // lectores: búsqueda/pantalla; escritor: cambios en vivo
static std::atomic<uint64_t> g_idxGen{ 1 };         // cambia con cada modificación del índice
static std::atomic<uint32_t> g_liveChanges{ 0 };    // cambios recibidos (para la gráfica)
static std::atomic<uint64_t> g_liveTotal{ 0 };
static std::vector<uint64_t> g_newIds;              // archivos que aparecieron después de indexar
static std::atomic<int> g_volsPending{ 0 };

struct RLock { RLock() { AcquireSRWLockShared(&g_idxLock); } ~RLock() { ReleaseSRWLockShared(&g_idxLock); } };
struct WLock { WLock() { AcquireSRWLockExclusive(&g_idxLock); } ~WLock() { ReleaseSRWLockExclusive(&g_idxLock); } };

typedef uint64_t Id;   // (índice del disco << 32) | registro
static inline Id MakeId(size_t v, uint32_t r) { return ((uint64_t)v << 32) | r; }
static inline Volume& VolOf(Id id) { return *g_vols[(size_t)(id >> 32)]; }
static inline Rec& RecOf(Id id) { return g_vols[(size_t)(id >> 32)]->recs[(uint32_t)id]; }

static uint32_t AddName(Volume& v, const wchar_t* s, size_t n, bool lowerNow) {
    uint32_t off = (uint32_t)v.names.size();
    v.names.insert(v.names.end(), s, s + n);
    v.names.push_back(0);
    if (lowerNow) {
        size_t lo = v.lnames.size();
        v.lnames.insert(v.lnames.end(), s, s + n);
        v.lnames.push_back(0);
        if (n) CharLowerBuffW(&v.lnames[lo], (DWORD)n);
    }
    return off;
}

// ---------------------------------------------------------------------
//  Rutas
// ---------------------------------------------------------------------
// Calcula la ruta de todas las carpetas del disco (con el índice en lectura)
static void EnsureDirPaths(Volume& v) {
    if (v.pathsOk) return;
    std::lock_guard<std::mutex> g(v.pathMx);
    if (v.pathsOk) return;
    v.dirPath.clear();
    v.dirPathL.clear();
    v.dirRank.clear();
    v.dirPath.reserve(v.dirs + 16);
    v.dirPathL.reserve(v.dirs + 16);
    v.dirPath[v.rootRec] = v.root;
    v.dirPathL[v.rootRec] = Lower(v.root);
    std::vector<uint32_t> chain;
    for (uint32_t i = 0; i < (uint32_t)v.recs.size(); ++i) {
        const Rec& e = v.recs[i];
        if (!(e.flags & RF_DIR) || !(e.flags & RF_VALID) || v.dirPath.count(i)) continue;
        chain.clear();
        uint32_t c = i;
        bool ok = false;
        for (int depth = 0; depth < 512; ++depth) {
            if (v.dirPath.count(c)) { ok = true; break; }
            if (c >= v.recs.size() || !(v.recs[c].flags & RF_VALID) || c == v.rootRec) break;
            chain.push_back(c);
            c = v.recs[c].parent;
        }
        if (!ok) continue;
        std::wstring p = v.dirPath[c], pl = v.dirPathL[c];
        for (size_t k = chain.size(); k-- > 0;) {
            const Rec& d = v.recs[chain[k]];
            p += L'\\';
            p.append(&v.names[d.nameOff], d.nameLen);
            pl += L'\\';
            pl.append(&v.lnames[d.nameOff], d.nameLen);
            v.dirPath[chain[k]] = p;
            v.dirPathL[chain[k]] = pl;
        }
    }
    // Orden alfabético de las carpetas
    std::vector<std::pair<const std::wstring*, uint32_t>> order;
    order.reserve(v.dirPathL.size());
    for (auto& kv : v.dirPathL) order.push_back({ &kv.second, kv.first });
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return *a.first < *b.first; });
    v.dirRank.reserve(order.size());
    for (uint32_t k = 0; k < (uint32_t)order.size(); ++k) v.dirRank[order[k].second] = k;
    v.pathsOk = true;
}

static std::wstring DirPathOf(Volume& v, uint32_t dir, bool lower = false) {
    auto& m = lower ? v.dirPathL : v.dirPath;
    auto it = m.find(dir);
    return it == m.end() ? v.root + L"\\?" : it->second;
}

// Ruta completa (con el índice en lectura)
static std::wstring FullPathOf(Id id) {
    Volume& v = VolOf(id);
    uint32_t r = (uint32_t)id;
    if (r == v.rootRec) return v.root + L"\\";
    EnsureDirPaths(v);
    const Rec& e = v.recs[r];
    if (e.flags & RF_DIR) {
        auto it = v.dirPath.find(r);
        if (it != v.dirPath.end()) return it->second;
    }
    std::wstring p = DirPathOf(v, e.parent);
    if (p.size() == 2) p += L'\\';
    else p += L'\\';
    p.append(&v.names[e.nameOff], e.nameLen);
    return p;
}

static std::wstring FolderOf(Id id) {
    Volume& v = VolOf(id);
    EnsureDirPaths(v);
    std::wstring p = DirPathOf(v, v.recs[(uint32_t)id].parent);
    if (p.size() == 2) p += L'\\';
    return p;
}

// Quita del índice lo que no cuelga de la raíz (metadatos de NTFS, huérfanos)
static void DropUnreachable(Volume& v) {
    std::vector<uint8_t> st(v.recs.size(), 0);   // 0 no visto, 1 llega a la raíz, 2 no llega
    if (v.rootRec < st.size()) st[v.rootRec] = 1;
    std::vector<uint32_t> chain;
    for (uint32_t i = 0; i < (uint32_t)v.recs.size(); ++i) {
        if (st[i] || !(v.recs[i].flags & RF_VALID)) continue;
        chain.clear();
        uint32_t c = i;
        uint8_t res = 2;
        for (int depth = 0; depth < 512; ++depth) {
            if (c >= v.recs.size()) break;
            if (st[c]) { res = st[c]; break; }
            const Rec& e = v.recs[c];
            if (!(e.flags & RF_VALID) || !(e.flags & RF_NAMED)) break;
            chain.push_back(c);
            if (!(v.recs[e.parent < v.recs.size() ? e.parent : 0].flags & RF_DIR) && e.parent != v.rootRec) break;
            c = e.parent;
        }
        for (uint32_t x : chain) st[x] = res;
    }
    v.files = v.dirs = 0;
    for (uint32_t i = 0; i < (uint32_t)v.recs.size(); ++i) {
        Rec& e = v.recs[i];
        if (i == v.rootRec) continue;
        if (st[i] != 1) { e.flags = 0; continue; }
        if (e.flags & RF_DIR) { v.dirs++; e.size = 0; }
        else v.files++;
    }
}

// ---------------------------------------------------------------------
//  Lectura de la MFT
// ---------------------------------------------------------------------
struct Run { int64_t lcn; uint64_t len; };   // lcn -1 = hueco

static bool ApplyFixup(uint8_t* r, uint32_t recSize) {
    uint16_t usaOff = *(uint16_t*)(r + 4), usaCount = *(uint16_t*)(r + 6);
    if (usaCount < 2 || usaOff + usaCount * 2u > recSize) return false;
    uint32_t stride = recSize / (usaCount - 1);
    uint16_t* usa = (uint16_t*)(r + usaOff);
    for (uint32_t i = 1; i < usaCount; ++i) {
        uint32_t pos = i * stride - 2;
        if (pos + 2 > recSize) return false;
        uint16_t* p = (uint16_t*)(r + pos);
        if (*p != usa[0]) return false;
        *p = usa[i];
    }
    return true;
}

static bool ParseRuns(const uint8_t* p, const uint8_t* end, std::vector<Run>& out) {
    int64_t lcn = 0;
    while (p < end && *p) {
        int ls = *p & 15, os = *p >> 4;
        p++;
        if (ls == 0 || ls > 8 || os > 8 || p + ls + os > end) return false;
        uint64_t len = 0;
        for (int i = 0; i < ls; ++i) len |= (uint64_t)p[i] << (8 * i);
        p += ls;
        if (os == 0) { out.push_back({ -1, len }); continue; }
        uint64_t off = 0;
        for (int i = 0; i < os; ++i) off |= (uint64_t)p[i] << (8 * i);
        if (os < 8 && (p[os - 1] & 0x80)) off |= ~0ULL << (8 * os);
        p += os;
        lcn += (int64_t)off;
        out.push_back({ lcn, len });
    }
    return true;
}

// Busca el atributo $DATA sin nombre de un registro y agrega sus tramos
static bool DataRunsOf(uint8_t* r, uint32_t recSize, std::vector<Run>& runs, std::vector<uint64_t>* listRecs) {
    uint32_t off = *(uint16_t*)(r + 20), used = std::min(*(uint32_t*)(r + 24), recSize);
    bool found = false;
    while (off + 16 <= used) {
        uint32_t type = *(uint32_t*)(r + off), len = *(uint32_t*)(r + off + 4);
        if (type == 0xFFFFFFFF || len < 16 || off + len > used) break;
        uint8_t* a = r + off;
        if (type == 0x80 && a[8] && a[9] == 0 && len >= 64) {
            uint16_t ro = *(uint16_t*)(a + 32);
            if (ro < len && ParseRuns(a + ro, a + len, runs)) found = true;
        } else if (type == 0x20 && listRecs && !a[8]) {   // lista de atributos (MFT muy fragmentada)
            uint32_t vlen = *(uint32_t*)(a + 16);
            uint16_t voff = *(uint16_t*)(a + 20);
            uint32_t p = 0;
            while (voff + p + 26 <= len && p + 26 <= vlen) {
                uint8_t* le = a + voff + p;
                uint32_t lt = *(uint32_t*)le;
                uint16_t ll = *(uint16_t*)(le + 4);
                if (ll < 26) break;
                uint64_t startVcn = *(uint64_t*)(le + 8), ref = *(uint64_t*)(le + 16) & 0xFFFFFFFFFFFFULL;
                if (lt == 0x80 && startVcn > 0 && ref) listRecs->push_back(ref);
                p += ll;
            }
        }
        off += len;
    }
    return found;
}

static bool ReadAt(HANDLE h, uint64_t off, void* buf, DWORD n) {
    LARGE_INTEGER li;
    li.QuadPart = (LONGLONG)off;
    if (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) return false;
    DWORD got = 0;
    return ReadFile(h, buf, n, &got, nullptr) && got == n;
}

static void ParseRecord(Volume& v, uint8_t* r, uint32_t recSize, uint64_t recNo) {
    if (memcmp(r, "FILE", 4) != 0) return;
    uint16_t hflags = *(uint16_t*)(r + 22);
    if (!(hflags & 1)) return;   // registro libre
    if (!ApplyFixup(r, recSize)) return;
    uint64_t base = *(uint64_t*)(r + 32) & 0xFFFFFFFFFFFFULL;
    uint64_t idx = base ? base : recNo;
    if (idx >= v.recs.size()) return;
    Rec& e = v.recs[idx];
    if (!base) {
        e.flags |= RF_VALID;
        if (hflags & 2) e.flags |= RF_DIR;
    }
    uint32_t off = *(uint16_t*)(r + 20), used = std::min(*(uint32_t*)(r + 24), recSize);
    while (off + 16 <= used) {
        uint32_t type = *(uint32_t*)(r + off), len = *(uint32_t*)(r + off + 4);
        if (type == 0xFFFFFFFF || len < 16 || off + len > used) break;
        const uint8_t* a = r + off;
        uint8_t nonres = a[8], nlen = a[9];
        if (!nonres) {
            uint32_t vlen = *(uint32_t*)(a + 16);
            uint16_t voff = *(uint16_t*)(a + 20);
            if ((uint64_t)voff + vlen <= len) {
                const uint8_t* val = a + voff;
                if (type == 0x10 && vlen >= 48) {
                    e.mtime = *(const uint64_t*)(val + 8);
                    e.attrs = *(const uint32_t*)(val + 32);
                } else if (type == 0x30 && vlen >= 66) {
                    uint8_t fnl = val[64], ns = val[65];
                    if (66u + fnl * 2u <= vlen) {
                        uint8_t rk = ns == 2 ? 1 : ns == 0 ? 2 : 3;   // DOS 8.3 < POSIX < Win32
                        if (rk > v.rank[idx]) {
                            v.rank[idx] = rk;
                            e.parent = (uint32_t)(*(const uint64_t*)val & 0xFFFFFFFFFFFFULL);
                            wchar_t tmp[256];
                            memcpy(tmp, val + 66, fnl * 2u);
                            e.nameOff = AddName(v, tmp, fnl, false);
                            e.nameLen = fnl;
                            e.flags |= RF_NAMED;
                            if (!e.mtime) e.mtime = *(const uint64_t*)(val + 16);
                        }
                    }
                } else if (type == 0x80 && nlen == 0) {
                    e.size = vlen;
                }
            }
        } else if (type == 0x80 && nlen == 0 && len >= 56) {
            if (*(const uint64_t*)(a + 16) == 0) e.size = *(const uint64_t*)(a + 48);
        }
        off += len;
    }
}

static bool ReadMft(Volume& v, std::wstring& err) {
    std::wstring dev = L"\\\\.\\" + v.root;
    HANDLE h = CreateFileW(dev.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { err = Fmt(L"no se pudo abrir el disco (error %lu)", GetLastError()); return false; }
    NTFS_VOLUME_DATA_BUFFER nv = {};
    DWORD br = 0;
    if (!DeviceIoControl(h, FSCTL_GET_NTFS_VOLUME_DATA, nullptr, 0, &nv, sizeof(nv), &br, nullptr)) {
        err = L"no es NTFS";
        CloseHandle(h);
        return false;
    }
    const uint32_t recSize = nv.BytesPerFileRecordSegment, clus = nv.BytesPerCluster;
    const uint64_t total = (uint64_t)nv.MftValidDataLength.QuadPart / recSize;
    if (recSize < 512 || recSize > 65536 || !clus || total == 0 || total > 0xFFFFFFF0ull) { err = L"MFT rara"; CloseHandle(h); return false; }

    // Diario USN: se anota dónde va ANTES de leer, para no perder cambios
    USN_JOURNAL_DATA jd = {};
    if (DeviceIoControl(h, FSCTL_QUERY_USN_JOURNAL, nullptr, 0, &jd, sizeof(jd), &br, nullptr)) {
        v.journalId = jd.UsnJournalID;
        v.nextUsn = jd.NextUsn;
        v.live = true;
    }

    // Registro 0 = la propia MFT: de ahí salen los tramos del disco donde está guardada
    const uint32_t blk = std::max(recSize, clus);
    std::vector<uint8_t> r0(blk + 4096);
    uint8_t* r0p = (uint8_t*)(((uintptr_t)r0.data() + 4095) & ~(uintptr_t)4095);
    if (!ReadAt(h, (uint64_t)nv.MftStartLcn.QuadPart * clus, r0p, blk) || memcmp(r0p, "FILE", 4) || !ApplyFixup(r0p, recSize)) {
        err = L"no se pudo leer la MFT";
        CloseHandle(h);
        return false;
    }
    std::vector<Run> runs;
    std::vector<uint64_t> more;
    if (!DataRunsOf(r0p, recSize, runs, &more)) { err = L"MFT sin datos"; CloseHandle(h); return false; }
    // Si la MFT está muy fragmentada, el resto de sus tramos está en otros registros
    auto byteOfRec = [&](uint64_t rn, uint64_t& at) {
        uint64_t want = rn * recSize, vcnBytes = 0;
        for (auto& rr : runs) {
            uint64_t bytes = rr.len * clus;
            if (want < vcnBytes + bytes) {
                if (rr.lcn < 0) return false;
                at = (uint64_t)rr.lcn * clus + (want - vcnBytes);
                return true;
            }
            vcnBytes += bytes;
        }
        return false;
    };
    for (uint64_t rn : more) {
        uint64_t at;
        if (!byteOfRec(rn, at)) continue;
        uint64_t aligned = at / clus * clus;
        std::vector<uint8_t> tmp(blk * 2 + 4096);
        uint8_t* tp = (uint8_t*)(((uintptr_t)tmp.data() + 4095) & ~(uintptr_t)4095);
        if (!ReadAt(h, aligned, tp, blk * 2)) continue;
        uint8_t* rr = tp + (at - aligned);
        if (memcmp(rr, "FILE", 4) || !ApplyFixup(rr, recSize)) continue;
        DataRunsOf(rr, recSize, runs, nullptr);
    }
    uint64_t covered = 0;
    for (auto& rr : runs) covered += rr.len * clus;
    if (covered < total * recSize) { err = L"no se encontraron todos los tramos de la MFT"; CloseHandle(h); return false; }

    v.recs.assign((size_t)total, Rec());
    v.rank.assign((size_t)total, 0);
    v.names.clear();
    v.names.reserve((size_t)total * 20);

    // Lectura en bloques grandes: todos los registros, uno detrás de otro
    const DWORD CH = (DWORD)(std::max<uint64_t>(clus, 8u << 20) / clus * clus);
    uint8_t* buf = (uint8_t*)VirtualAlloc(nullptr, CH, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    std::vector<uint8_t> pend;            // trozo de registro que quedó partido entre dos tramos
    uint64_t recNo = 0;
    bool ok = buf != nullptr;
    for (auto& rr : runs) {
        if (!ok || recNo >= total) break;
        uint64_t bytes = rr.len * clus;
        if (rr.lcn < 0) { recNo += (bytes + pend.size()) / recSize; pend.clear(); continue; }
        uint64_t pos = 0;
        while (pos < bytes && recNo < total) {
            DWORD n = (DWORD)std::min<uint64_t>(CH, bytes - pos);
            if (!ReadAt(h, (uint64_t)rr.lcn * clus + pos, buf, n)) { ok = false; err = Fmt(L"error al leer la MFT (%lu)", GetLastError()); break; }
            pos += n;
            uint32_t i = 0;
            if (!pend.empty()) {
                uint32_t need = recSize - (uint32_t)pend.size();
                if (n < need) { pend.insert(pend.end(), buf, buf + n); continue; }
                pend.insert(pend.end(), buf, buf + need);
                ParseRecord(v, pend.data(), recSize, recNo++);
                pend.clear();
                i = need;
            }
            for (; i + recSize <= n && recNo < total; i += recSize) ParseRecord(v, buf + i, recSize, recNo++);
            if (i < n && recNo < total) pend.assign(buf + i, buf + n);
            v.progress = recNo;
        }
    }
    if (buf) VirtualFree(buf, 0, MEM_RELEASE);
    if (!ok) { CloseHandle(h); v.recs.clear(); v.names.clear(); return false; }

    // Minúsculas de todos los nombres de una vez
    v.lnames = v.names;
    if (!v.lnames.empty()) CharLowerBuffW(v.lnames.data(), (DWORD)v.lnames.size());
    v.rank.clear();
    v.rank.shrink_to_fit();
    // Registros 0-15: metadatos de NTFS ($MFT, $Bitmap...). El 5 es la raíz.
    for (uint32_t i = 0; i < 16 && i < v.recs.size(); ++i) if (i != 5) v.recs[i].flags = 0;
    v.rootRec = 5;
    Rec& root = v.recs[5];
    root.flags = RF_VALID | RF_DIR | RF_NAMED;
    root.parent = 5;
    root.nameLen = 0;
    v.h = h;
    v.mft = true;
    return true;
}

// ---------------------------------------------------------------------
//  Modo normal: recorrer carpetas
// ---------------------------------------------------------------------
static void ScanVolume(Volume& v) {
    v.recs.clear();
    v.names.clear();
    v.lnames.clear();
    Rec root;
    root.flags = RF_VALID | RF_DIR | RF_NAMED;
    root.nameOff = AddName(v, L"", 0, true);
    v.recs.push_back(root);
    v.rootRec = 0;
    std::vector<std::pair<uint32_t, std::wstring>> stack;
    stack.push_back({ 0, v.root });
    WIN32_FIND_DATAW fd;
    while (!stack.empty()) {
        auto [idx, path] = std::move(stack.back());
        stack.pop_back();
        HANDLE f = FindFirstFileExW((path + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (f == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.cFileName[0] == L'.' && (!fd.cFileName[1] || (fd.cFileName[1] == L'.' && !fd.cFileName[2]))) continue;
            Rec e;
            e.parent = idx;
            size_t n = wcslen(fd.cFileName);
            e.nameOff = AddName(v, fd.cFileName, n, true);
            e.nameLen = (uint16_t)n;
            e.flags = RF_VALID | RF_NAMED;
            e.attrs = fd.dwFileAttributes;
            e.mtime = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
            bool dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (dir) e.flags |= RF_DIR;
            else e.size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            uint32_t ni = (uint32_t)v.recs.size();
            v.recs.push_back(e);
            if (dir) { v.dirs++; if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) stack.push_back({ ni, path + L"\\" + fd.cFileName }); }
            else v.files++;
        } while (FindNextFileW(f, &fd));
        FindClose(f);
        v.progress = v.recs.size();
    }
}

// ---------------------------------------------------------------------
//  Cambios en vivo (diario USN)
// ---------------------------------------------------------------------
struct UsnChange { uint64_t frn, parent; uint32_t reason, attrs; std::wstring name; };

static void StatById(Volume& v, uint64_t frn, bool& ok, uint64_t& size, uint64_t& mtime, uint32_t& attrs) {
    ok = false;
    FILE_ID_DESCRIPTOR d = {};
    d.dwSize = sizeof(d);
    d.Type = FileIdType;
    d.FileId.QuadPart = (LONGLONG)frn;
    HANDLE f = OpenFileById(v.h, &d, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, FILE_FLAG_BACKUP_SEMANTICS);
    if (f == INVALID_HANDLE_VALUE) return;
    FILE_BASIC_INFO bi = {};
    FILE_STANDARD_INFO si = {};
    if (GetFileInformationByHandleEx(f, FileBasicInfo, &bi, sizeof(bi)) && GetFileInformationByHandleEx(f, FileStandardInfo, &si, sizeof(si))) {
        ok = true;
        mtime = (uint64_t)bi.LastWriteTime.QuadPart;
        attrs = bi.FileAttributes;
        size = si.Directory ? 0 : (uint64_t)si.EndOfFile.QuadPart;
    }
    CloseHandle(f);
}

static void ApplyChanges(size_t vi, std::vector<UsnChange>& ch) {
    Volume& v = *g_vols[vi];
    struct St { bool ok; uint64_t size, mtime; uint32_t attrs; };
    std::vector<St> st(ch.size());
    for (size_t i = 0; i < ch.size(); ++i) {   // fuera del candado: puede tocar el disco
        st[i] = { false, 0, 0, 0 };
        if (!(ch[i].reason & USN_REASON_FILE_DELETE)) StatById(v, ch[i].frn, st[i].ok, st[i].size, st[i].mtime, st[i].attrs);
    }
    WLock w;
    for (size_t i = 0; i < ch.size(); ++i) {
        const UsnChange& c = ch[i];
        uint32_t r = (uint32_t)(c.frn & 0xFFFFFFFFFFFFULL);
        uint32_t p = (uint32_t)(c.parent & 0xFFFFFFFFFFFFULL);
        if (r < 16) continue;
        if (r >= v.recs.size()) {
            if (r > v.recs.size() + 10000000u) continue;
            v.recs.resize((size_t)r + 1);
        }
        Rec& e = v.recs[r];
        bool wasValid = (e.flags & RF_VALID) != 0, wasDir = (e.flags & RF_DIR) != 0;
        if ((c.reason & USN_REASON_FILE_DELETE) || !st[i].ok) {
            if (wasValid) {
                e.flags = 0;
                if (wasDir) { v.dirs--; v.pathsOk = false; }
                else v.files--;
            }
            continue;
        }
        bool dir = (c.attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
        bool nameChanged = !wasValid || e.nameLen != c.name.size() || e.parent != p ||
                           wmemcmp(&v.names[e.nameOff], c.name.data(), c.name.size()) != 0;
        if (nameChanged) {
            e.nameOff = AddName(v, c.name.data(), c.name.size(), true);
            e.nameLen = (uint16_t)c.name.size();
            e.parent = p;
        }
        e.flags = RF_VALID | RF_NAMED | (dir ? RF_DIR : 0);
        e.attrs = st[i].attrs;
        e.size = st[i].size;
        e.mtime = st[i].mtime;
        if (!wasValid) {
            if (dir) v.dirs++; else v.files++;
            g_newIds.push_back(MakeId(vi, r));
        }
        if (dir && nameChanged) {
            if (wasValid) v.pathsOk = false;   // renombrar/mover una carpeta cambia todo lo de dentro
            else if (v.pathsOk) {
                auto it = v.dirPath.find(p);
                if (it != v.dirPath.end()) {
                    v.dirPath[r] = it->second + L"\\" + c.name;
                    v.dirPathL[r] = v.dirPathL[p] + L"\\" + Lower(c.name);
                    v.dirRank[r] = v.dirRank[p];
                } else v.pathsOk = false;
            }
        }
    }
    g_idxGen++;
}

static DWORD WINAPI UsnThread(void* p) {
    size_t vi = (size_t)p;
    Volume& v = *g_vols[vi];
    HANDLE h = CreateFileW((L"\\\\.\\" + v.root).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { v.live = false; return 0; }
    std::vector<uint8_t> buf(256 * 1024);
    READ_USN_JOURNAL_DATA rd = {};
    rd.StartUsn = v.nextUsn;
    rd.ReasonMask = USN_REASON_FILE_CREATE | USN_REASON_FILE_DELETE | USN_REASON_RENAME_NEW_NAME | USN_REASON_RENAME_OLD_NAME |
                    USN_REASON_DATA_EXTEND | USN_REASON_DATA_TRUNCATION | USN_REASON_DATA_OVERWRITE | USN_REASON_BASIC_INFO_CHANGE | USN_REASON_CLOSE;
    rd.ReturnOnlyOnClose = 1;
    rd.Timeout = 0;
    rd.BytesToWaitFor = 1;   // esperar hasta que haya algo
    rd.UsnJournalID = v.journalId;
    for (;;) {
        DWORD br = 0;
        if (!DeviceIoControl(h, FSCTL_READ_USN_JOURNAL, &rd, sizeof(rd), buf.data(), (DWORD)buf.size(), &br, nullptr)) {
            // El diario se reinició o se llenó: retomar desde el final
            USN_JOURNAL_DATA jd = {};
            DWORD b2 = 0;
            Sleep(1000);
            if (DeviceIoControl(h, FSCTL_QUERY_USN_JOURNAL, nullptr, 0, &jd, sizeof(jd), &b2, nullptr)) {
                rd.UsnJournalID = jd.UsnJournalID;
                rd.StartUsn = jd.NextUsn;
            }
            continue;
        }
        if (br < sizeof(USN)) continue;
        USN next = *(USN*)buf.data();
        std::vector<UsnChange> ch;
        DWORD off = sizeof(USN);
        while (off + sizeof(USN_RECORD) <= br) {
            auto* r = (USN_RECORD*)(buf.data() + off);
            if (r->RecordLength == 0 || off + r->RecordLength > br) break;
            if (r->MajorVersion == 2) {
                UsnChange c;
                c.frn = r->FileReferenceNumber;
                c.parent = r->ParentFileReferenceNumber;
                c.reason = r->Reason;
                c.attrs = r->FileAttributes;
                c.name.assign((const wchar_t*)((const uint8_t*)r + r->FileNameOffset), r->FileNameLength / 2);
                ch.push_back(std::move(c));
            }
            off += r->RecordLength;
        }
        rd.StartUsn = next;
        if (ch.empty()) continue;
        ApplyChanges(vi, ch);
        g_liveChanges += (uint32_t)ch.size();
        g_liveTotal += ch.size();
        PostMessageW(g_hWnd, WM_APP_LIVE, 0, 0);
    }
}

// ---------------------------------------------------------------------
//  Arranque: un hilo por disco
// ---------------------------------------------------------------------
static DWORD WINAPI IndexThread(void* p) {
    size_t vi = (size_t)p;
    Volume& v = *g_vols[vi];
    ULONGLONG t0 = GetTickCount64();
    std::wstring err;
    bool ok = false;
    if (g_elevated && EqualsI(v.fs, L"NTFS")) ok = ReadMft(v, err);
    if (ok) {
        DropUnreachable(v);
        v.note = L"MFT";
    } else {
        if (!g_elevated) v.note = L"escaneo (sin admin)";
        else if (!EqualsI(v.fs, L"NTFS")) v.note = L"escaneo (" + v.fs + L")";
        else v.note = L"escaneo (" + err + L")";
        v.live = false;
        {
            WLock w;   // nadie lo usa todavía, pero por si acaso
        }
        ScanVolume(v);
    }
    v.secs = (GetTickCount64() - t0) / 1000.0;
    {
        WLock w;
        v.done = true;
        g_idxGen++;
    }
    if (v.mft && v.live) CloseHandle(CreateThread(nullptr, 0, UsnThread, (void*)vi, 0, nullptr));
    g_volsPending--;
    PostMessageW(g_hWnd, WM_APP_INDEXED, vi, 0);
    return 0;
}

static void EnumVolumes() {
    wchar_t drives[512] = {};
    GetLogicalDriveStringsW(511, drives);
    for (wchar_t* d = drives; *d; d += wcslen(d) + 1) {
        UINT t = GetDriveTypeW(d);
        if (t != DRIVE_FIXED && t != DRIVE_REMOVABLE) continue;
        wchar_t fs[64] = {};
        if (!GetVolumeInformationW(d, nullptr, 0, nullptr, nullptr, nullptr, fs, 64)) continue;   // lector sin disco
        auto v = std::make_unique<Volume>();
        v->letter = (wchar_t)towupper(d[0]);
        v->root = std::wstring(1, v->letter) + L":";
        v->fs = fs;
        g_vols.push_back(std::move(v));
    }
    g_volsPending = (int)g_vols.size();
}

static void LaunchIndexing() {
    for (size_t i = 0; i < g_vols.size(); ++i) CloseHandle(CreateThread(nullptr, 0, IndexThread, (void*)i, 0, nullptr));
}
