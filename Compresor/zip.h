// =====================================================================
//  zip.h - Escritor de archivos ZIP
//
//  - Comprime en paralelo (un hilo por núcleo) trozos de 1 MB con deflate.h.
//  - ZIP64 automático: archivos de más de 4 GB y más de 65535 entradas.
//  - Nombres en UTF-8 (acentos y eñes bien en cualquier programa).
//  - Fechas exactas de Windows (campo NTFS) además de la fecha DOS.
//  - Contraseña: cifrado AES-256 de WinZip (AE-2), el que abren WinRAR, 7-Zip, etc.
//  - Los archivos que ya vienen comprimidos (jpg, mp4, zip...) se guardan sin
//    recomprimir: no se gana nada y se pierde tiempo.
// =====================================================================
#pragma once
#include "deflate.h"

struct Entry {
    std::wstring full;   // ruta en el disco
    std::wstring name;   // ruta dentro del archivo, con "/"
    uint64_t size = 0;
    DWORD attrs = 0;
    FILETIME ctime{}, atime{}, mtime{};
    bool dir = false;
};

static bool IsPrecompressed(const std::wstring& name) {
    static const wchar_t* ext[] = { L".jpg", L".jpeg", L".png", L".gif", L".webp", L".heic", L".avif", L".mp3", L".aac", L".ogg",
                                    L".opus", L".flac", L".m4a", L".mp4", L".m4v", L".mkv", L".avi", L".mov", L".webm", L".wmv",
                                    L".zip", L".rar", L".7z", L".gz", L".tgz", L".bz2", L".xz", L".zst", L".cab", L".jar", L".apk",
                                    L".docx", L".xlsx", L".pptx", L".odt", L".epub", L".msi", L".iso" };
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring e = Lower(name.substr(dot));
    for (auto x : ext) if (e == x) return true;
    return false;
}

// ---------------------------------------------------------------------
//  AES-256 de WinZip (AE-2): PBKDF2-HMAC-SHA1 (1000 vueltas), AES-CTR, HMAC-SHA1
// ---------------------------------------------------------------------
struct ZipAes {
    BCRYPT_ALG_HANDLE aesAlg = nullptr, hmacAlg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    BCRYPT_HASH_HANDLE hmac = nullptr;
    uint64_t counter = 0;
    uint8_t ks[16 * 4096];
    size_t ksLen = 0, ksPos = 0;

    bool Begin(const std::string& pwd, uint8_t salt[16], uint8_t verify[2]) {
        if (BCryptGenRandom(nullptr, salt, 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return false;
        BCRYPT_ALG_HANDLE prf = nullptr;
        if (BCryptOpenAlgorithmProvider(&prf, BCRYPT_SHA1_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) return false;
        uint8_t dk[66];
        NTSTATUS st = BCryptDeriveKeyPBKDF2(prf, (PUCHAR)pwd.data(), (ULONG)pwd.size(), salt, 16, 1000, dk, 66, 0);
        BCryptCloseAlgorithmProvider(prf, 0);
        if (st != 0) return false;
        verify[0] = dk[64];
        verify[1] = dk[65];
        if (BCryptOpenAlgorithmProvider(&aesAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) return false;
        BCryptSetProperty(aesAlg, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_ECB, sizeof(BCRYPT_CHAIN_MODE_ECB), 0);
        if (BCryptGenerateSymmetricKey(aesAlg, &key, nullptr, 0, dk, 32, 0) != 0) return false;
        if (BCryptOpenAlgorithmProvider(&hmacAlg, BCRYPT_SHA1_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) return false;
        if (BCryptCreateHash(hmacAlg, &hmac, nullptr, 0, dk + 32, 32, 0) != 0) return false;
        SecureZeroMemory(dk, sizeof(dk));
        counter = 0;
        ksLen = ksPos = 0;
        return true;
    }
    void Refill() {
        // Contador de 128 bits en little-endian que empieza en 1 (formato de WinZip)
        uint8_t ctr[sizeof(ks)];
        memset(ctr, 0, sizeof(ctr));
        for (size_t b = 0; b < sizeof(ks) / 16; ++b) {
            uint64_t c = ++counter;
            memcpy(ctr + b * 16, &c, 8);
        }
        ULONG got = 0;
        BCryptEncrypt(key, ctr, sizeof(ctr), nullptr, nullptr, 0, ks, sizeof(ks), &got, 0);
        ksLen = got;
        ksPos = 0;
    }
    void Crypt(uint8_t* p, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            if (ksPos >= ksLen) Refill();
            p[i] ^= ks[ksPos++];
        }
        BCryptHashData(hmac, p, (ULONG)n, 0);
    }
    void Finish(uint8_t mac[10]) {
        uint8_t full[20];
        BCryptFinishHash(hmac, full, 20, 0);
        memcpy(mac, full, 10);
    }
    ~ZipAes() {
        if (hmac) BCryptDestroyHash(hmac);
        if (key) BCryptDestroyKey(key);
        if (aesAlg) BCryptCloseAlgorithmProvider(aesAlg, 0);
        if (hmacAlg) BCryptCloseAlgorithmProvider(hmacAlg, 0);
    }
};

// ---------------------------------------------------------------------
//  Grupo de hilos para comprimir trozos en paralelo
// ---------------------------------------------------------------------
struct ChunkTask {
    int ei = 0;                    // índice de la entrada
    bool first = false, last = false;
    int method = 8;                // 8 = deflate, 0 = sin comprimir
    int level = 2;
    std::vector<uint8_t> data;     // diccionario + datos
    size_t dictLen = 0;
    std::vector<uint8_t> out;
};

static struct Pool {
    HANDLE semStart = nullptr, evDone = nullptr;
    std::vector<ChunkTask>* tasks = nullptr;
    std::atomic<int> next{ 0 }, remaining{ 0 };
    int threads = 1;
} g_pool;

static void RunTask(ChunkTask& t) {
    t.out.clear();
    if (t.method == 0) return;   // se copia tal cual al escribir
    t.out.reserve((t.data.size() - t.dictLen) / 2 + 1024);
    DeflateChunk(t.data.data(), t.dictLen, t.data.size(), t.last, t.level, t.out);
}

static DWORD WINAPI PoolWorker(void*) {
    for (;;) {
        WaitForSingleObject(g_pool.semStart, INFINITE);
        for (;;) {
            int i = g_pool.next++;
            if (i >= (int)g_pool.tasks->size()) break;
            RunTask((*g_pool.tasks)[i]);
        }
        if (--g_pool.remaining == 0) SetEvent(g_pool.evDone);
    }
    return 0;
}

static void PoolInit() {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    g_pool.threads = std::max(1, std::min(64, (int)si.dwNumberOfProcessors));
    g_pool.semStart = CreateSemaphoreW(nullptr, 0, 1024, nullptr);
    g_pool.evDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    for (int i = 0; i < g_pool.threads; ++i) CloseHandle(CreateThread(nullptr, 0, PoolWorker, nullptr, 0, nullptr));
}

static void PoolRun(std::vector<ChunkTask>& t) {
    if (t.empty()) return;
    g_pool.tasks = &t;
    g_pool.next = 0;
    g_pool.remaining = g_pool.threads;
    ResetEvent(g_pool.evDone);
    ReleaseSemaphore(g_pool.semStart, g_pool.threads, nullptr);
    WaitForSingleObject(g_pool.evDone, INFINITE);
}

// ---------------------------------------------------------------------
//  Trabajo de compresión
// ---------------------------------------------------------------------
struct ZipJob {
    std::vector<Entry> entries;
    std::wstring out;
    int level = 2;                 // 0 sin comprimir, 1 rápido, 2 normal, 3 máximo
    std::string password;          // UTF-8; vacío = sin cifrar
    std::atomic<bool> cancel{ false };
    std::atomic<uint64_t> done{ 0 }, written{ 0 };
    std::atomic<int> cur{ -1 };
    uint64_t total = 0;
    std::wstring error;
    std::vector<std::wstring> skipped;   // archivos que no se pudieron leer
};

static void Put16(std::string& s, uint16_t v) { s += (char)(v & 0xFF); s += (char)(v >> 8); }
static void Put32(std::string& s, uint32_t v) { Put16(s, (uint16_t)v); Put16(s, (uint16_t)(v >> 16)); }
static void Put64(std::string& s, uint64_t v) { Put32(s, (uint32_t)v); Put32(s, (uint32_t)(v >> 32)); }
static void PutFt(std::string& s, const FILETIME& f) { Put32(s, f.dwLowDateTime); Put32(s, f.dwHighDateTime); }

struct CdRec {
    std::string name;
    uint16_t method = 0, flags = 0, dtime = 0, ddate = 0, need = 20;
    uint32_t crc = 0;
    uint64_t csize = 0, usize = 0, offset = 0;
    DWORD attrs = 0;
    bool aes = false;
    int realMethod = 0;
    FILETIME m{}, a{}, c{};
};

struct ZipWriter {
    HANDLE f = INVALID_HANDLE_VALUE;
    uint64_t pos = 0;
    bool ok = true;
    void Write(const void* p, size_t n) {
        const uint8_t* b = (const uint8_t*)p;
        while (n && ok) {
            DWORD k = (DWORD)std::min<size_t>(n, 1u << 30), w = 0;
            if (!WriteFile(f, b, k, &w, nullptr) || w != k) { ok = false; break; }
            b += k;
            n -= k;
            pos += k;
        }
    }
    void WriteAt(uint64_t at, const void* p, size_t n) {
        LARGE_INTEGER li, cur;
        li.QuadPart = (LONGLONG)at;
        LARGE_INTEGER zero = {};
        SetFilePointerEx(f, zero, &cur, FILE_CURRENT);
        SetFilePointerEx(f, li, nullptr, FILE_BEGIN);
        DWORD w = 0;
        if (!WriteFile(f, p, (DWORD)n, &w, nullptr) || w != n) ok = false;
        SetFilePointerEx(f, cur, nullptr, FILE_BEGIN);
    }
};

static void DosTime(const FILETIME& ft, uint16_t& t, uint16_t& d) {
    FILETIME lt;
    WORD dd = 0x21, tt = 0;   // 1980-01-01 si falla
    if (FileTimeToLocalFileTime(&ft, &lt) && FileTimeToDosDateTime(&lt, &dd, &tt)) {}
    t = tt;
    d = dd;
}

static bool RunZip(ZipJob& j) {
    const size_t CH = 1 << 20;                  // trozo de 1 MB
    const size_t DICT = 32768;
    const bool enc = !j.password.empty();
    std::wstring tmp = j.out + L".tmp";
    ZipWriter w;
    w.f = CreateFileW(tmp.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (w.f == INVALID_HANDLE_VALUE) { j.error = L"No se pudo crear el archivo de salida (\u00bfcarpeta protegida o sin espacio?)."; return false; }

    std::vector<CdRec> cd;
    cd.reserve(j.entries.size());

    // Estado del archivo que se está leyendo
    size_t ei = 0;
    HANDLE fh = INVALID_HANDLE_VALUE;
    uint64_t left = 0;
    bool firstChunk = true;
    int curMethod = 8;
    std::vector<uint8_t> dict;

    // Estado del archivo que se está escribiendo
    CdRec rec;
    uint32_t crc = 0;
    bool zip64Local = false;
    uint16_t nameLen = 0;
    std::unique_ptr<ZipAes> aes;

    const size_t maxTasks = (size_t)g_pool.threads * 3;
    const size_t maxBytes = (size_t)g_pool.threads * CH * 2;
    bool fail = false;

    while (!fail && (ei < j.entries.size() || fh != INVALID_HANDLE_VALUE)) {
        if (j.cancel) break;
        // 1) Leer un lote de trozos
        std::vector<ChunkTask> batch;
        size_t bytes = 0;
        while (batch.size() < maxTasks && bytes < maxBytes) {
            if (fh == INVALID_HANDLE_VALUE) {
                if (ei >= j.entries.size()) break;
                Entry& e = j.entries[ei];
                j.cur = (int)ei;
                if (e.dir) {
                    ChunkTask t;
                    t.ei = (int)ei++;
                    t.first = t.last = true;
                    t.method = 0;
                    batch.push_back(std::move(t));
                    continue;
                }
                fh = CreateFileW(e.full.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
                if (fh == INVALID_HANDLE_VALUE) { j.skipped.push_back(e.full); j.done += e.size; ei++; continue; }
                LARGE_INTEGER sz;
                GetFileSizeEx(fh, &sz);
                e.size = (uint64_t)sz.QuadPart;
                left = e.size;
                firstChunk = true;
                dict.clear();
                curMethod = (j.level == 0 || IsPrecompressed(e.name)) ? 0 : 8;
            }
            ChunkTask t;
            t.ei = (int)ei;
            t.first = firstChunk;
            t.method = curMethod;
            t.level = j.level;
            size_t want = (size_t)std::min<uint64_t>(left, CH);
            t.dictLen = curMethod == 8 ? dict.size() : 0;
            t.data.resize(t.dictLen + want);
            if (t.dictLen) memcpy(t.data.data(), dict.data(), t.dictLen);
            size_t got = 0;
            while (got < want) {
                DWORD r = 0;
                if (!ReadFile(fh, t.data.data() + t.dictLen + got, (DWORD)(want - got), &r, nullptr)) {
                    j.error = L"Error al leer: " + j.entries[ei].full;
                    fail = true;
                    break;
                }
                if (r == 0) break;   // el archivo se achicó mientras se leía
                got += r;
            }
            if (fail) break;
            t.data.resize(t.dictLen + got);
            left -= got;
            if (got < want) left = 0;
            t.last = left == 0;
            firstChunk = false;
            if (curMethod == 8) {
                size_t keep = std::min(DICT, t.data.size());
                dict.assign(t.data.end() - keep, t.data.end());
            }
            bytes += got;
            batch.push_back(std::move(t));
            if (t.last || batch.back().last) {
                CloseHandle(fh);
                fh = INVALID_HANDLE_VALUE;
                ei++;
            }
        }
        if (fail || j.cancel) break;

        // 2) Comprimir en paralelo
        PoolRun(batch);

        // 3) Escribir en orden
        for (auto& t : batch) {
            const Entry& e = j.entries[t.ei];
            const uint8_t* raw = t.data.data() + t.dictLen;
            size_t rawLen = t.data.size() - t.dictLen;
            if (t.first) {
                rec = CdRec();
                std::wstring nm = e.name;
                if (e.dir && (nm.empty() || nm.back() != L'/')) nm += L'/';
                rec.name = WToUtf8(nm);
                nameLen = (uint16_t)std::min<size_t>(rec.name.size(), 65535);
                rec.name.resize(nameLen);
                rec.offset = w.pos;
                rec.realMethod = e.dir ? 0 : t.method;
                rec.aes = enc && !e.dir;
                rec.method = rec.aes ? 99 : (uint16_t)rec.realMethod;
                rec.flags = 0x0800 | (rec.aes ? 1 : 0);
                rec.attrs = e.dir ? FILE_ATTRIBUTE_DIRECTORY : (e.attrs & 0x27);
                rec.m = e.mtime; rec.a = e.atime; rec.c = e.ctime;
                DosTime(e.mtime, rec.dtime, rec.ddate);
                zip64Local = !e.dir && e.size >= 0xFF000000ull;
                rec.need = rec.aes ? 51 : zip64Local ? 45 : 20;
                crc = 0;
                std::string h;
                Put32(h, 0x04034b50);
                Put16(h, rec.need);
                Put16(h, rec.flags);
                Put16(h, rec.method);
                Put16(h, rec.dtime);
                Put16(h, rec.ddate);
                Put32(h, 0);                                   // CRC (se corrige al final)
                Put32(h, zip64Local ? 0xFFFFFFFF : 0);         // tamaño comprimido
                Put32(h, zip64Local ? 0xFFFFFFFF : 0);         // tamaño original
                Put16(h, nameLen);
                uint16_t extra = (zip64Local ? 20 : 0) + 36 + (rec.aes ? 11 : 0);
                Put16(h, extra);
                h += rec.name;
                if (zip64Local) { Put16(h, 0x0001); Put16(h, 16); Put64(h, 0); Put64(h, 0); }
                Put16(h, 0x000A); Put16(h, 32); Put32(h, 0); Put16(h, 1); Put16(h, 24); PutFt(h, e.mtime); PutFt(h, e.atime); PutFt(h, e.ctime);
                if (rec.aes) { Put16(h, 0x9901); Put16(h, 7); Put16(h, 2); h += "AE"; h += (char)3; Put16(h, (uint16_t)rec.realMethod); }
                w.Write(h.data(), h.size());
                if (rec.aes) {
                    aes.reset(new ZipAes());
                    uint8_t salt[16], ver[2];
                    if (!aes->Begin(j.password, salt, ver)) { j.error = L"No se pudo iniciar el cifrado AES."; fail = true; break; }
                    w.Write(salt, 16);
                    w.Write(ver, 2);
                    rec.csize += 18;
                }
            }
            if (rawLen) crc = Crc32(crc, raw, rawLen);
            rec.usize += rawLen;
            if (!e.dir) {
                if (t.method == 0) {
                    if (rec.aes) {
                        std::vector<uint8_t> tmpb(raw, raw + rawLen);
                        aes->Crypt(tmpb.data(), tmpb.size());
                        w.Write(tmpb.data(), tmpb.size());
                    } else w.Write(raw, rawLen);
                    rec.csize += rawLen;
                } else {
                    if (rec.aes) aes->Crypt(t.out.data(), t.out.size());
                    w.Write(t.out.data(), t.out.size());
                    rec.csize += t.out.size();
                }
            }
            j.done += rawLen;
            j.written = w.pos;
            if (t.last) {
                if (rec.aes) {
                    uint8_t mac[10];
                    aes->Finish(mac);
                    w.Write(mac, 10);
                    rec.csize += 10;
                    aes.reset();
                }
                rec.crc = rec.aes ? 0 : crc;   // AE-2 no guarda el CRC (lo protege el HMAC)
                std::string p;
                Put32(p, rec.crc);
                Put32(p, zip64Local ? 0xFFFFFFFF : (uint32_t)rec.csize);
                Put32(p, zip64Local ? 0xFFFFFFFF : (uint32_t)rec.usize);
                w.WriteAt(rec.offset + 14, p.data(), p.size());
                if (zip64Local) {
                    std::string z;
                    Put64(z, rec.usize);
                    Put64(z, rec.csize);
                    w.WriteAt(rec.offset + 30 + nameLen + 4, z.data(), z.size());
                } else if (rec.csize >= 0xFFFFFFFFull || rec.usize >= 0xFFFFFFFFull) {
                    j.error = L"Un archivo creci\u00f3 por encima de 4 GB mientras se comprim\u00eda.";
                    fail = true;
                    break;
                }
                cd.push_back(rec);
            }
            if (!w.ok) { j.error = L"Error al escribir (\u00bfdisco lleno?)."; fail = true; break; }
        }
    }
    if (fh != INVALID_HANDLE_VALUE) CloseHandle(fh);

    if (!fail && !j.cancel) {
        // Directorio central
        uint64_t cdStart = w.pos;
        std::string c;
        for (auto& r : cd) {
            bool bigU = r.usize >= 0xFFFFFFFFull, bigC = r.csize >= 0xFFFFFFFFull, bigO = r.offset >= 0xFFFFFFFFull;
            std::string z;
            if (bigU) Put64(z, r.usize);
            if (bigC) Put64(z, r.csize);
            if (bigO) Put64(z, r.offset);
            uint16_t need = r.need;
            if (!z.empty()) need = std::max<uint16_t>(need, 45);
            Put32(c, 0x02014b50);
            Put16(c, 63);   // hecho por: MS-DOS/Windows, especificación 6.3
            Put16(c, need);
            Put16(c, r.flags);
            Put16(c, r.method);
            Put16(c, r.dtime);
            Put16(c, r.ddate);
            Put32(c, r.crc);
            Put32(c, bigC ? 0xFFFFFFFF : (uint32_t)r.csize);
            Put32(c, bigU ? 0xFFFFFFFF : (uint32_t)r.usize);
            Put16(c, (uint16_t)r.name.size());
            uint16_t extra = (uint16_t)((z.empty() ? 0 : 4 + z.size()) + 36 + (r.aes ? 11 : 0));
            Put16(c, extra);
            Put16(c, 0);   // comentario
            Put16(c, 0);   // disco
            Put16(c, 0);   // atributos internos
            Put32(c, r.attrs);
            Put32(c, bigO ? 0xFFFFFFFF : (uint32_t)r.offset);
            c += r.name;
            if (!z.empty()) { Put16(c, 0x0001); Put16(c, (uint16_t)z.size()); c += z; }
            Put16(c, 0x000A); Put16(c, 32); Put32(c, 0); Put16(c, 1); Put16(c, 24); PutFt(c, r.m); PutFt(c, r.a); PutFt(c, r.c);
            if (r.aes) { Put16(c, 0x9901); Put16(c, 7); Put16(c, 2); c += "AE"; c += (char)3; Put16(c, (uint16_t)r.realMethod); }
            if (c.size() > (8u << 20)) { w.Write(c.data(), c.size()); c.clear(); }
        }
        w.Write(c.data(), c.size());
        uint64_t cdSize = w.pos - cdStart, n = cd.size();
        std::string e;
        if (n >= 0xFFFF || cdSize >= 0xFFFFFFFFull || cdStart >= 0xFFFFFFFFull) {
            uint64_t z64 = w.pos;
            Put32(e, 0x06064b50); Put64(e, 44); Put16(e, 63); Put16(e, 45); Put32(e, 0); Put32(e, 0);
            Put64(e, n); Put64(e, n); Put64(e, cdSize); Put64(e, cdStart);
            Put32(e, 0x07064b50); Put32(e, 0); Put64(e, z64); Put32(e, 1);
        }
        Put32(e, 0x06054b50); Put16(e, 0); Put16(e, 0);
        Put16(e, (uint16_t)std::min<uint64_t>(n, 0xFFFF)); Put16(e, (uint16_t)std::min<uint64_t>(n, 0xFFFF));
        Put32(e, (uint32_t)std::min<uint64_t>(cdSize, 0xFFFFFFFF)); Put32(e, (uint32_t)std::min<uint64_t>(cdStart, 0xFFFFFFFF));
        Put16(e, 0);
        w.Write(e.data(), e.size());
        j.written = w.pos;
        if (!w.ok) { j.error = L"Error al escribir (\u00bfdisco lleno?)."; fail = true; }
    }
    CloseHandle(w.f);
    if (fail || j.cancel) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), j.out.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        j.error = L"No se pudo reemplazar el archivo de destino (\u00bfest\u00e1 abierto en otro programa?).";
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}
