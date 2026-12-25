// =====================================================================
//  hashes.h - Motor de hashes
//  MD5 / SHA-1 / SHA-2 / MD4(NTLM): CNG de Windows (bcrypt.dll, usa las
//  instrucciones SHA del procesador si las tiene). CRC32 y SHA3-256 propios.
//  Archivos grandes: se leen UNA vez y cada algoritmo corre en su propio
//  hilo sobre los mismos bloques (la velocidad la marca el más lento).
// =====================================================================
#pragma once
#include "comun.h"
#include <mutex>
#include <thread>
#include <condition_variable>

enum Alg { A_CRC32, A_MD5, A_SHA1, A_SHA256, A_SHA384, A_SHA512, A_SHA3, A_NTLM, NALG };
static const wchar_t* kAlgName[NALG] = { L"CRC32", L"MD5", L"SHA-1", L"SHA-256", L"SHA-384", L"SHA-512", L"SHA3-256", L"NTLM" };
static const int kAlgHex[NALG] = { 8, 32, 40, 64, 96, 128, 64, 32 };
static const unsigned kFileAlgs = (1u << A_NTLM) - 1;   // NTLM solo tiene sentido para texto (contraseñas)

// ---------------------------------------------------------------------
//  CRC32 (el de ZIP, SFV, PNG...) con tablas "slicing-by-8"
// ---------------------------------------------------------------------
static uint32_t g_crcT[8][256];
static void CrcInit() {
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        g_crcT[0][i] = c;
    }
    for (uint32_t i = 0; i < 256; ++i)
        for (int t = 1; t < 8; ++t) g_crcT[t][i] = (g_crcT[t - 1][i] >> 8) ^ g_crcT[0][g_crcT[t - 1][i] & 0xFF];
}
static uint32_t CrcUpdate(uint32_t crc, const uint8_t* p, size_t n) {
    crc = ~crc;
    while (n >= 8) {
        uint32_t a, b;
        memcpy(&a, p, 4);
        memcpy(&b, p + 4, 4);
        a ^= crc;
        crc = g_crcT[7][a & 0xFF] ^ g_crcT[6][(a >> 8) & 0xFF] ^ g_crcT[5][(a >> 16) & 0xFF] ^ g_crcT[4][a >> 24] ^
              g_crcT[3][b & 0xFF] ^ g_crcT[2][(b >> 8) & 0xFF] ^ g_crcT[1][(b >> 16) & 0xFF] ^ g_crcT[0][b >> 24];
        p += 8;
        n -= 8;
    }
    while (n--) crc = (crc >> 8) ^ g_crcT[0][(crc ^ *p++) & 0xFF];
    return ~crc;
}

// ---------------------------------------------------------------------
//  SHA3-256 (Keccak-f[1600], FIPS 202)
// ---------------------------------------------------------------------
struct Sha3 {
    uint64_t st[25] = {};
    uint8_t buf[136];
    size_t n = 0;
    static uint64_t Rotl(uint64_t x, int y) { return (x << y) | (x >> (64 - y)); }
    static void F(uint64_t* s) {
        static const uint64_t RC[24] = {
            0x0000000000000001ull, 0x0000000000008082ull, 0x800000000000808aull, 0x8000000080008000ull, 0x000000000000808bull, 0x0000000080000001ull,
            0x8000000080008081ull, 0x8000000000008009ull, 0x000000000000008aull, 0x0000000000000088ull, 0x0000000080008009ull, 0x000000008000000aull,
            0x000000008000808bull, 0x800000000000008bull, 0x8000000000008089ull, 0x8000000000008003ull, 0x8000000000008002ull, 0x8000000000000080ull,
            0x000000000000800aull, 0x800000008000000aull, 0x8000000080008081ull, 0x8000000000008080ull, 0x0000000080000001ull, 0x8000000080008008ull };
        // Versión desenrollada (las 25 "lanes" en variables): ~4 veces más rápida que el bucle
        uint64_t Aba = s[0], Abe = s[1], Abi = s[2], Abo = s[3], Abu = s[4];
        uint64_t Aga = s[5], Age = s[6], Agi = s[7], Ago = s[8], Agu = s[9];
        uint64_t Aka = s[10], Ake = s[11], Aki = s[12], Ako = s[13], Aku = s[14];
        uint64_t Ama = s[15], Ame = s[16], Ami = s[17], Amo = s[18], Amu = s[19];
        uint64_t Asa = s[20], Ase = s[21], Asi = s[22], Aso = s[23], Asu = s[24];
        uint64_t Ca, Ce, Ci, Co, Cu, Da, De, Di, Do, Du;
        for (int r = 0; r < 24; ++r) {
            Ca = Aba ^ Aga ^ Aka ^ Ama ^ Asa;
            Ce = Abe ^ Age ^ Ake ^ Ame ^ Ase;
            Ci = Abi ^ Agi ^ Aki ^ Ami ^ Asi;
            Co = Abo ^ Ago ^ Ako ^ Amo ^ Aso;
            Cu = Abu ^ Agu ^ Aku ^ Amu ^ Asu;
            Da = Cu ^ Rotl(Ce, 1);
            De = Ca ^ Rotl(Ci, 1);
            Di = Ce ^ Rotl(Co, 1);
            Do = Ci ^ Rotl(Cu, 1);
            Du = Co ^ Rotl(Ca, 1);
            uint64_t B0, B1, B2, B3, B4;
            B0 = Aba ^ Da; B1 = Rotl(Age ^ De, 44); B2 = Rotl(Aki ^ Di, 43); B3 = Rotl(Amo ^ Do, 21); B4 = Rotl(Asu ^ Du, 14);
            uint64_t Eba = B0 ^ (~B1 & B2) ^ RC[r], Ebe = B1 ^ (~B2 & B3), Ebi = B2 ^ (~B3 & B4), Ebo = B3 ^ (~B4 & B0), Ebu = B4 ^ (~B0 & B1);
            B0 = Rotl(Abo ^ Do, 28); B1 = Rotl(Agu ^ Du, 20); B2 = Rotl(Aka ^ Da, 3); B3 = Rotl(Ame ^ De, 45); B4 = Rotl(Asi ^ Di, 61);
            uint64_t Ega = B0 ^ (~B1 & B2), Ege = B1 ^ (~B2 & B3), Egi = B2 ^ (~B3 & B4), Ego = B3 ^ (~B4 & B0), Egu = B4 ^ (~B0 & B1);
            B0 = Rotl(Abe ^ De, 1); B1 = Rotl(Agi ^ Di, 6); B2 = Rotl(Ako ^ Do, 25); B3 = Rotl(Amu ^ Du, 8); B4 = Rotl(Asa ^ Da, 18);
            uint64_t Eka = B0 ^ (~B1 & B2), Eke = B1 ^ (~B2 & B3), Eki = B2 ^ (~B3 & B4), Eko = B3 ^ (~B4 & B0), Eku = B4 ^ (~B0 & B1);
            B0 = Rotl(Abu ^ Du, 27); B1 = Rotl(Aga ^ Da, 36); B2 = Rotl(Ake ^ De, 10); B3 = Rotl(Ami ^ Di, 15); B4 = Rotl(Aso ^ Do, 56);
            uint64_t Ema = B0 ^ (~B1 & B2), Eme = B1 ^ (~B2 & B3), Emi = B2 ^ (~B3 & B4), Emo = B3 ^ (~B4 & B0), Emu = B4 ^ (~B0 & B1);
            B0 = Rotl(Abi ^ Di, 62); B1 = Rotl(Ago ^ Do, 55); B2 = Rotl(Aku ^ Du, 39); B3 = Rotl(Ama ^ Da, 41); B4 = Rotl(Ase ^ De, 2);
            uint64_t Esa = B0 ^ (~B1 & B2), Ese = B1 ^ (~B2 & B3), Esi = B2 ^ (~B3 & B4), Eso = B3 ^ (~B4 & B0), Esu = B4 ^ (~B0 & B1);
            Aba = Eba; Abe = Ebe; Abi = Ebi; Abo = Ebo; Abu = Ebu;
            Aga = Ega; Age = Ege; Agi = Egi; Ago = Ego; Agu = Egu;
            Aka = Eka; Ake = Eke; Aki = Eki; Ako = Eko; Aku = Eku;
            Ama = Ema; Ame = Eme; Ami = Emi; Amo = Emo; Amu = Emu;
            Asa = Esa; Ase = Ese; Asi = Esi; Aso = Eso; Asu = Esu;
        }
        s[0] = Aba; s[1] = Abe; s[2] = Abi; s[3] = Abo; s[4] = Abu;
        s[5] = Aga; s[6] = Age; s[7] = Agi; s[8] = Ago; s[9] = Agu;
        s[10] = Aka; s[11] = Ake; s[12] = Aki; s[13] = Ako; s[14] = Aku;
        s[15] = Ama; s[16] = Ame; s[17] = Ami; s[18] = Amo; s[19] = Amu;
        s[20] = Asa; s[21] = Ase; s[22] = Asi; s[23] = Aso; s[24] = Asu;
    }
    void Absorb(const uint8_t* b) {
        for (int i = 0; i < 17; ++i) {
            uint64_t v;
            memcpy(&v, b + i * 8, 8);   // x86/x64: little-endian, como pide Keccak
            st[i] ^= v;
        }
        F(st);
    }
    void Update(const uint8_t* p, size_t len) {
        if (n) {
            size_t take = std::min(136 - n, len);
            memcpy(buf + n, p, take);
            n += take;
            p += take;
            len -= take;
            if (n == 136) { Absorb(buf); n = 0; }
        }
        while (len >= 136) { Absorb(p); p += 136; len -= 136; }
        if (len) { memcpy(buf, p, len); n = len; }
    }
    void Final(uint8_t out[32]) {
        memset(buf + n, 0, 136 - n);
        buf[n] ^= 0x06;
        buf[135] ^= 0x80;
        Absorb(buf);
        memcpy(out, st, 32);
    }
};

// ---------------------------------------------------------------------
//  Un calculador de un algoritmo
// ---------------------------------------------------------------------
static BCRYPT_ALG_HANDLE g_algH[NALG] = {};

static void HashInit() {
    CrcInit();
    const wchar_t* ids[NALG] = { nullptr, BCRYPT_MD5_ALGORITHM, BCRYPT_SHA1_ALGORITHM, BCRYPT_SHA256_ALGORITHM, BCRYPT_SHA384_ALGORITHM,
                                 BCRYPT_SHA512_ALGORITHM, nullptr, BCRYPT_MD4_ALGORITHM };
    for (int a = 0; a < NALG; ++a)
        if (ids[a]) BCryptOpenAlgorithmProvider(&g_algH[a], ids[a], nullptr, 0);
}

static std::wstring ToHex(const uint8_t* d, size_t n) {
    static const wchar_t* hx = L"0123456789abcdef";
    std::wstring s(n * 2, L'0');
    for (size_t i = 0; i < n; ++i) { s[2 * i] = hx[d[i] >> 4]; s[2 * i + 1] = hx[d[i] & 15]; }
    return s;
}

struct Hasher {
    int alg = -1;
    BCRYPT_HASH_HANDLE h = nullptr;
    uint32_t crc = 0;
    Sha3 s3;
    Hasher() = default;
    Hasher(const Hasher&) = delete;
    Hasher& operator=(const Hasher&) = delete;
    ~Hasher() { if (h) BCryptDestroyHash(h); }
    bool Begin(int a) {
        alg = a;
        if (a == A_CRC32 || a == A_SHA3) return true;
        return g_algH[a] && BCryptCreateHash(g_algH[a], &h, nullptr, 0, nullptr, 0, 0) == 0;
    }
    void Update(const uint8_t* p, size_t n) {
        if (alg == A_CRC32) crc = CrcUpdate(crc, p, n);
        else if (alg == A_SHA3) s3.Update(p, n);
        else {
            while (n) {   // BCryptHashData usa ULONG
                ULONG k = (ULONG)std::min<size_t>(n, 1u << 30);
                BCryptHashData(h, (PUCHAR)p, k, 0);
                p += k;
                n -= k;
            }
        }
    }
    std::wstring Finish() {
        uint8_t out[64];
        if (alg == A_CRC32) return Fmt(L"%08x", crc);
        if (alg == A_SHA3) { s3.Final(out); return ToHex(out, 32); }
        ULONG len = (ULONG)kAlgHex[alg] / 2;
        if (!h || BCryptFinishHash(h, out, len, 0) != 0) return L"";
        return ToHex(out, len);
    }
};

// Hash de un texto (UTF-8; NTLM usa UTF-16LE, como Windows)
static std::wstring HashText(int alg, const std::wstring& text) {
    Hasher h;
    if (!h.Begin(alg)) return L"";
    if (alg == A_NTLM) h.Update((const uint8_t*)text.data(), text.size() * 2);
    else {
        std::string u = WToUtf8(text);
        h.Update((const uint8_t*)u.data(), u.size());
    }
    return h.Finish();
}

// ---------------------------------------------------------------------
//  Elementos de la lista
// ---------------------------------------------------------------------
enum { ST_PEND, ST_RUN, ST_OK, ST_ERR, ST_MISSING, ST_CANCEL };

struct Item {
    int id = 0;
    std::wstring path, name;
    bool text = false;
    std::atomic<uint64_t> size{ 0 }, done{ 0 };
    std::atomic<int> state{ ST_PEND };
    std::wstring hash[NALG];         // (con g_itemsMx)
    std::wstring error;
    std::wstring expected;           // hash esperado (de un .sha256, .md5...)
    int expAlg = -1;
    double ms = 0;
    unsigned pending = 0;            // algoritmos que faltan por calcular
};

static std::mutex g_itemsMx;
static std::vector<std::unique_ptr<Item>> g_items;
static std::atomic<int> g_cancelGen{ 0 };
static std::atomic<uint64_t> g_bytesDone{ 0 };
static std::atomic<int> g_running{ 0 };

// ---------------------------------------------------------------------
//  Calcular los hashes de un archivo
// ---------------------------------------------------------------------
static std::wstring WinErr(DWORD e) {
    wchar_t* m = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, (LPWSTR)&m, 0, nullptr);
    std::wstring s = m ? m : Fmt(L"error %lu", e);
    if (m) LocalFree(m);
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L'.')) s.pop_back();
    return s;
}

static const uint64_t kBigFile = 16ull << 20;

// Devuelve false si se canceló o hubo error (err con el motivo)
static bool HashFileAlgs(const std::wstring& path, unsigned mask, std::wstring out[NALG], std::wstring& err, Item* it, int gen) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) { err = WinErr(GetLastError()); return false; }
    LARGE_INTEGER sz = {};
    GetFileSizeEx(f, &sz);
    if (it) it->size = (uint64_t)sz.QuadPart;
    std::vector<int> algs;
    for (int a = 0; a < NALG; ++a) if (mask & (1u << a)) algs.push_back(a);
    std::vector<std::unique_ptr<Hasher>> hs;
    for (int a : algs) {
        hs.emplace_back(new Hasher());
        if (!hs.back()->Begin(a)) { CloseHandle(f); err = L"No se pudo iniciar " + std::wstring(kAlgName[a]); return false; }
    }
    auto progress = [&](DWORD n) {
        if (it) it->done += n;
        g_bytesDone += n;
    };
    bool ok = true;
    if ((uint64_t)sz.QuadPart < kBigFile || algs.size() == 1) {
        // Pequeño (o un solo algoritmo): todo en este hilo
        std::vector<uint8_t> b(1 << 20);
        for (;;) {
            DWORD n = 0;
            if (!ReadFile(f, b.data(), (DWORD)b.size(), &n, nullptr)) { err = WinErr(GetLastError()); ok = false; break; }
            if (!n) break;
            for (auto& h : hs) h->Update(b.data(), n);
            progress(n);
            if (g_cancelGen != gen) { ok = false; break; }
        }
    } else {
        // Grande: un lector y un hilo por algoritmo sobre un anillo de bloques
        const int R = 4;
        const DWORD B = 4u << 20;
        std::vector<uint8_t> ring[R];
        DWORD len[R] = {};
        for (auto& r : ring) r.resize(B);
        std::mutex m;
        std::condition_variable cv;
        uint64_t produced = 0;
        bool eof = false;
        std::vector<uint64_t> consumed(hs.size(), 0);
        std::vector<std::thread> th;
        for (size_t k = 0; k < hs.size(); ++k) {
            th.emplace_back([&, k]() {
                for (;;) {
                    std::unique_lock<std::mutex> l(m);
                    cv.wait(l, [&] { return consumed[k] < produced || eof; });
                    if (consumed[k] >= produced) break;   // eof y nada más que leer
                    uint64_t idx = consumed[k];
                    l.unlock();
                    hs[k]->Update(ring[idx % R].data(), len[idx % R]);
                    l.lock();
                    consumed[k]++;
                    cv.notify_all();
                }
            });
        }
        for (;;) {
            {
                std::unique_lock<std::mutex> l(m);
                cv.wait(l, [&] {
                    uint64_t mn = *std::min_element(consumed.begin(), consumed.end());
                    return produced - mn < (uint64_t)R;
                });
            }
            int slot = (int)(produced % R);
            DWORD n = 0;
            bool rd = ReadFile(f, ring[slot].data(), B, &n, nullptr) != 0;
            if (!rd) { err = WinErr(GetLastError()); ok = false; }
            if (g_cancelGen != gen) ok = false;
            std::lock_guard<std::mutex> l(m);
            if (!rd || !n || !ok) { eof = true; cv.notify_all(); break; }
            len[slot] = n;
            produced++;
            cv.notify_all();
            progress(n);
        }
        for (auto& t : th) t.join();
    }
    CloseHandle(f);
    if (!ok) return false;
    for (size_t k = 0; k < hs.size(); ++k) out[algs[k]] = hs[k]->Finish();
    return true;
}

// ---------------------------------------------------------------------
//  Colas y trabajadores: 1 para archivos grandes (no pelear por el disco)
//  y 3 para los pequeños.
// ---------------------------------------------------------------------
struct Job { Item* it; unsigned mask; int gen; };
static std::mutex g_qMx;
static std::condition_variable g_qCv;
static std::deque<Job> g_qBig, g_qSmall;

static void Enqueue(Item* it, unsigned mask) {
    mask &= kFileAlgs;
    if (!mask || it->text) return;
    {
        std::lock_guard<std::mutex> l(g_itemsMx);
        it->pending |= mask;
        it->state = ST_PEND;
        it->done = 0;
        it->error.clear();
    }
    std::lock_guard<std::mutex> l(g_qMx);
    (it->size >= kBigFile ? g_qBig : g_qSmall).push_back({ it, mask, g_cancelGen.load() });
    g_qCv.notify_all();
}

static size_t QueueCount() {
    std::lock_guard<std::mutex> l(g_qMx);
    return g_qBig.size() + g_qSmall.size();
}

static void CancelAll() {
    g_cancelGen++;
    std::lock_guard<std::mutex> l(g_qMx);
    for (auto* q : { &g_qBig, &g_qSmall })
        for (auto& j : *q) {
            std::lock_guard<std::mutex> l2(g_itemsMx);
            j.it->pending = 0;
            if (j.it->state == ST_PEND) j.it->state = ST_CANCEL;
        }
    g_qBig.clear();
    g_qSmall.clear();
}

static bool CheckExpected(const Item& it, int& alg);

static void Worker(bool big) {
    for (;;) {
        Job j;
        {
            std::unique_lock<std::mutex> l(g_qMx);
            auto& q = big ? g_qBig : g_qSmall;
            g_qCv.wait(l, [&] { return !q.empty(); });
            j = q.front();
            q.pop_front();
        }
        if (j.gen != g_cancelGen) continue;
        std::wstring path;
        {
            std::lock_guard<std::mutex> l(g_itemsMx);
            path = j.it->path;   // vacío = lo quitaron de la lista
        }
        if (path.empty()) continue;
        g_running++;
        j.it->state = ST_RUN;
        j.it->done = 0;
        std::wstring out[NALG], err;
        ULONGLONG t0 = GetTickCount64();
        bool ok = HashFileAlgs(path, j.mask, out, err, j.it, j.gen);
        {
            std::lock_guard<std::mutex> l(g_itemsMx);
            j.it->pending &= ~j.mask;
            if (ok) {
                for (int a = 0; a < NALG; ++a) if (j.mask & (1u << a)) j.it->hash[a] = out[a];
                j.it->ms = (double)(GetTickCount64() - t0);
                j.it->state = j.it->pending ? ST_PEND : ST_OK;
            } else if (j.gen != g_cancelGen) {
                j.it->state = ST_CANCEL;
            } else {
                j.it->error = err;
                j.it->state = GetFileAttributesW(j.it->path.c_str()) == INVALID_FILE_ATTRIBUTES ? ST_MISSING : ST_ERR;
            }
        }
        g_running--;
        PostMessageW(g_hWnd, WM_APP_FILEDONE, (WPARAM)j.it->id, 0);
    }
}

static void StartWorkers() {
    std::thread(Worker, true).detach();
    for (int i = 0; i < 3; ++i) std::thread(Worker, false).detach();
}

// ¿Coincide con el hash esperado? (con g_itemsMx tomado). alg = el que coincidió
static bool CheckExpected(const Item& it, int& alg) {
    alg = -1;
    if (it.expected.empty()) return false;
    for (int a = 0; a < NALG; ++a) {
        if (it.expAlg >= 0 && a != it.expAlg) continue;
        if ((int)it.expected.size() == kAlgHex[a] && !it.hash[a].empty() && _wcsicmp(it.hash[a].c_str(), it.expected.c_str()) == 0) { alg = a; return true; }
    }
    return false;
}

// Algoritmos posibles para un hash de cierto largo
static unsigned AlgsForLength(size_t n) {
    unsigned m = 0;
    for (int a = 0; a < NALG; ++a) if ((size_t)kAlgHex[a] == n) m |= 1u << a;
    return m;
}
static bool IsHex(const std::wstring& s) {
    if (s.empty()) return false;
    for (wchar_t c : s) if (!iswxdigit(c)) return false;
    return true;
}
