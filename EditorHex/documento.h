// =====================================================================
//  documento.h - Motor de EditorHex
//  - El archivo se mapea en memoria (MapViewOfFile): abre al instante
//    aunque pese varios GB y no se carga entero en RAM.
//  - Las ediciones van a una "piece table": lista de trozos que apuntan
//    al archivo original o a un búfer de añadidos. Insertar/borrar en
//    medio de un archivo de 10 GB cuesta lo mismo que en uno de 10 KB.
//  - Deshacer/rehacer guardando la lista de trozos (es pequeña).
//  - Búsqueda (texto, UTF-16, hex con comodines), cadenas, entropía,
//    tipo de archivo y cabecera PE, en hilos sobre una "foto" del documento.
// =====================================================================
#pragma once
#include "comun.h"
#include <thread>
#include <mutex>
#include <functional>

enum {
    WM_APP_FOUND = WM_APP + 10,   // wParam = generación, lParam = FindRes*
    WM_APP_STRINGS,               // wParam = generación, lParam = StrBatch*
    WM_APP_ENTROPY,               // wParam = generación, lParam = EntRes*
    WM_APP_TASKEND,
};

// ---------------------------------------------------------------------
//  Piece table
// ---------------------------------------------------------------------
struct Piece { uint64_t off, len; uint8_t src; };   // src 0 = archivo, 1 = añadidos

struct Pieces {
    std::vector<Piece> p;
    std::vector<uint64_t> st;   // posición donde empieza cada trozo
    uint64_t size = 0;
    void Rebuild() {
        st.resize(p.size());
        uint64_t a = 0;
        for (size_t i = 0; i < p.size(); ++i) { st[i] = a; a += p[i].len; }
        size = a;
    }
    size_t Find(uint64_t pos) const {   // trozo que contiene pos (pos < size)
        auto it = std::upper_bound(st.begin(), st.end(), pos);
        return (size_t)(it - st.begin()) - 1;
    }
};

struct Reader {
    const uint8_t* orig = nullptr;
    const uint8_t* add = nullptr;
    const Pieces* ps = nullptr;
    HANDLE file = INVALID_HANDLE_VALUE;   // si está, los bloques grandes del original se leen con ReadFile
    uint64_t Size() const { return ps ? ps->size : 0; }
    // Lee hasta n bytes desde pos. mod (opcional) = 1 en los bytes editados.
    size_t Read(uint64_t pos, uint8_t* out, size_t n, uint8_t* mod = nullptr) const {
        if (!ps || pos >= ps->size || !n) return 0;
        n = (size_t)std::min<uint64_t>(n, ps->size - pos);
        size_t i = ps->Find(pos), done = 0;
        while (done < n && i < ps->p.size()) {
            const Piece& pc = ps->p[i];
            uint64_t in = pos + done - ps->st[i];
            size_t k = (size_t)std::min<uint64_t>(n - done, pc.len - in);
            bool viaFile = false;
            if (!pc.src && file != INVALID_HANDLE_VALUE && k >= 65536) {
                // Lectura secuencial grande: ReadFile es mucho más rápido que los fallos de página del mapeo
                OVERLAPPED ov = {};
                uint64_t at = pc.off + in;
                ov.Offset = (DWORD)at;
                ov.OffsetHigh = (DWORD)(at >> 32);
                DWORD got = 0;
                viaFile = ReadFile(file, out + done, (DWORD)k, &got, &ov) && got == k;
            }
            if (!viaFile) memcpy(out + done, (pc.src ? add : orig) + pc.off + in, k);
            if (mod) memset(mod + done, pc.src, k);
            done += k;
            ++i;
        }
        return done;
    }
    int Byte(uint64_t pos) const { uint8_t b; return Read(pos, &b, 1) ? b : -1; }
};

// Copia independiente del documento para los hilos (el archivo mapeado debe
// seguir abierto mientras se usa: se paran los hilos antes de cerrarlo)
struct Snapshot {
    const uint8_t* orig = nullptr;
    HANDLE file = INVALID_HANDLE_VALUE;
    std::vector<uint8_t> add;
    Pieces ps;
    Reader R() const { Reader r; r.orig = orig; r.add = add.data(); r.ps = &ps; r.file = file; return r; }
};

class Doc {
public:
    std::wstring path;          // vacío = documento nuevo sin guardar
    HANDLE hFile = INVALID_HANDLE_VALUE, hMap = nullptr;
    const uint8_t* orig = nullptr;
    uint64_t origSize = 0;
    std::vector<uint8_t> add;
    Pieces ps;
    struct State { std::vector<Piece> p; uint64_t caret; int id; };
    std::vector<State> undo, redo;
    int curId = 0, savedId = 0, nextId = 1;
    int64_t lastMerge = -1;
    size_t undoBytes = 0;

    Reader R() const { Reader r; r.orig = orig; r.add = add.data(); r.ps = &ps; return r; }
    uint64_t Size() const { return ps.size; }
    bool Dirty() const { return curId != savedId; }

    std::shared_ptr<Snapshot> Snap() const {
        auto s = std::make_shared<Snapshot>();
        s->orig = orig;
        s->file = hFile;
        s->add = add;
        s->ps = ps;
        return s;
    }

    void CloseMap() {
        if (orig) UnmapViewOfFile(orig);
        if (hMap) CloseHandle(hMap);
        if (hFile != INVALID_HANDLE_VALUE) CloseHandle(hFile);
        orig = nullptr;
        hMap = nullptr;
        hFile = INVALID_HANDLE_VALUE;
        origSize = 0;
    }
    void Reset() {
        add.clear();
        add.shrink_to_fit();
        ps.p.clear();
        if (origSize) ps.p.push_back({ 0, origSize, 0 });
        ps.Rebuild();
        undo.clear();
        redo.clear();
        undoBytes = 0;
        curId = savedId = 0;
        nextId = 1;
        lastMerge = -1;
    }
    void New() { CloseMap(); path.clear(); Reset(); }

    bool Open(const std::wstring& p, std::wstring& err) {
        HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) { err = SysErr(GetLastError()); return false; }
        LARGE_INTEGER sz = {};
        GetFileSizeEx(f, &sz);
        HANDLE m = nullptr;
        const uint8_t* v = nullptr;
        if (sz.QuadPart > 0) {
            m = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
            if (m) v = (const uint8_t*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
            if (!v) {
                err = SysErr(GetLastError());
                if (m) CloseHandle(m);
                CloseHandle(f);
                return false;
            }
        }
        CloseMap();
        hFile = f;
        hMap = m;
        orig = v;
        origSize = (uint64_t)sz.QuadPart;
        path = p;
        Reset();
        return true;
    }

    static std::wstring SysErr(DWORD e) {
        wchar_t* b = nullptr;
        FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, (LPWSTR)&b, 0, nullptr);
        std::wstring s = b ? b : L"";
        if (b) LocalFree(b);
        while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ' || s.back() == L'.')) s.pop_back();
        return Fmt(L"%s (error %lu)", s.c_str(), e);
    }

    // Reemplaza del bytes en pos por data[0..n). mergeKey >= 0: si coincide
    // con la edición anterior, se deshacen juntas (p. ej. los 2 nibbles de un byte).
    void Splice(uint64_t pos, uint64_t del, const uint8_t* data, size_t n, uint64_t caretBefore, int64_t mergeKey = -1) {
        if (pos > ps.size) pos = ps.size;
        del = std::min(del, ps.size - pos);
        if (!del && !n) return;
        bool merge = mergeKey >= 0 && mergeKey == lastMerge && redo.empty() && !undo.empty();
        // 2º nibble del mismo byte recién escrito: se cambia en el sitio
        if (merge && del == 1 && n == 1 && pos < ps.size && !add.empty()) {
            size_t i = ps.Find(pos);
            const Piece& pc = ps.p[i];
            if (pc.src == 1 && pc.off + (pos - ps.st[i]) == add.size() - 1) {
                add.back() = data[0];
                curId = nextId++;
                return;
            }
        }
        if (!merge) PushUndo(caretBefore);
        lastMerge = mergeKey;
        curId = nextId++;
        size_t a = SplitAt(pos);
        size_t b = SplitAt(pos + del);
        ps.p.erase(ps.p.begin() + a, ps.p.begin() + b);
        if (n) {
            uint64_t off = add.size();
            add.insert(add.end(), data, data + n);
            if (a > 0 && ps.p[a - 1].src == 1 && ps.p[a - 1].off + ps.p[a - 1].len == off) ps.p[a - 1].len += n;
            else ps.p.insert(ps.p.begin() + a, Piece{ off, (uint64_t)n, 1 });
        }
        ps.Rebuild();
    }

    bool Undo(uint64_t& caret) {
        if (undo.empty()) return false;
        redo.push_back({ ps.p, caret, curId });
        State s = std::move(undo.back());
        undo.pop_back();
        undoBytes -= std::min(undoBytes, s.p.size() * sizeof(Piece));
        ps.p = std::move(s.p);
        ps.Rebuild();
        caret = std::min(s.caret, ps.size);
        curId = s.id;
        lastMerge = -1;
        return true;
    }
    bool Redo(uint64_t& caret) {
        if (redo.empty()) return false;
        undo.push_back({ ps.p, caret, curId });
        undoBytes += ps.p.size() * sizeof(Piece);
        State s = std::move(redo.back());
        redo.pop_back();
        ps.p = std::move(s.p);
        ps.Rebuild();
        caret = std::min(s.caret, ps.size);
        curId = s.id;
        lastMerge = -1;
        return true;
    }
    size_t EditedBytes() const {
        uint64_t n = 0;
        for (auto& p : ps.p) if (p.src) n += p.len;
        return (size_t)n;
    }

private:
    void PushUndo(uint64_t caret) {
        undo.push_back({ ps.p, caret, curId });
        undoBytes += ps.p.size() * sizeof(Piece);
        redo.clear();
        // Límite: 2000 pasos o 128 MB de historial
        while (undo.size() > 2000 || (undoBytes > (128u << 20) && undo.size() > 1)) {
            undoBytes -= std::min(undoBytes, undo.front().p.size() * sizeof(Piece));
            undo.erase(undo.begin());
        }
    }
    size_t SplitAt(uint64_t pos) {
        if (pos >= ps.size) return ps.p.size();
        size_t i = ps.Find(pos);
        uint64_t in = pos - ps.st[i];
        if (!in) return i;
        Piece b = ps.p[i];
        ps.p[i].len = in;
        b.off += in;
        b.len -= in;
        ps.p.insert(ps.p.begin() + i + 1, b);
        ps.st.insert(ps.st.begin() + i + 1, ps.st[i] + in);
        return i + 1;
    }
};

// ---------------------------------------------------------------------
//  Tareas en segundo plano
// ---------------------------------------------------------------------
struct Task {
    std::thread th;
    std::atomic<bool> cancel{ false }, running{ false };
    std::atomic<double> prog{ 0 };
    void Stop() {
        cancel = true;
        if (th.joinable()) th.join();
        cancel = false;
        running = false;
    }
    template <class F> void Start(F f) {
        Stop();
        running = true;
        prog = 0;
        th = std::thread([this, f]() {
            f(*this);
            running = false;
            PostMessageW(g_hWnd, WM_APP_TASKEND, 0, 0);
        });
    }
};

// ---------------------------------------------------------------------
//  Búsqueda con máscara (?? = cualquier byte) y sin distinguir mayúsculas
// ---------------------------------------------------------------------
struct Pat {
    std::vector<uint8_t> b, m;   // m[i] = 0 -> comodín
    bool icase = false;
    int anchor = -1;
    size_t Len() const { return b.size(); }
};
static inline uint8_t Fold(uint8_t c) { return (c >= 'A' && c <= 'Z') ? (uint8_t)(c + 32) : c; }
static void PatPrepare(Pat& P) {
    P.anchor = -1;
    for (size_t i = 0; i < P.b.size(); ++i) {
        if (P.icase) P.b[i] = Fold(P.b[i]);
        if (P.m[i] && P.anchor < 0) P.anchor = (int)i;
    }
}
static inline bool MatchAt(const uint8_t* p, const Pat& P) {
    size_t L = P.b.size();
    for (size_t i = 0; i < L; ++i) {
        if (!P.m[i]) continue;
        uint8_t c = P.icase ? Fold(p[i]) : p[i];
        if (c != P.b[i]) return false;
    }
    return true;
}
static const size_t NPOS = (size_t)-1;
// Primera coincidencia que empieza en [from, n-L]
static size_t FindFwd(const uint8_t* buf, size_t n, const Pat& P, size_t from) {
    size_t L = P.Len();
    if (!L || n < L || from > n - L) return NPOS;
    if (P.anchor < 0) return from;
    uint8_t a = P.b[P.anchor];
    bool ic = P.icase && a >= 'a' && a <= 'z';
    size_t i = from;
    while (i + L <= n) {
        const uint8_t* s = buf + i + P.anchor;
        size_t rem = n - L + 1 - i;
        const uint8_t* f = nullptr;
        if (!ic) f = (const uint8_t*)memchr(s, a, rem);
        else for (size_t k = 0; k < rem; ++k) if (Fold(s[k]) == a) { f = s + k; break; }
        if (!f) return NPOS;
        size_t cand = (size_t)(f - buf) - P.anchor;
        if (MatchAt(buf + cand, P)) return cand;
        i = cand + 1;
    }
    return NPOS;
}

static const size_t kBlock = 4u << 20;

// Busca una coincidencia que empiece en [from, to). forward=false -> la última.
static uint64_t SearchRange(const Reader& R, const Pat& P, uint64_t from, uint64_t to, bool forward, Task& t, double p0, double p1) {
    uint64_t size = R.Size();
    size_t L = P.Len();
    to = std::min(to, size);
    if (from >= to || L > size) return UINT64_MAX;
    std::vector<uint8_t> buf(kBlock + L);
    uint64_t total = to - from;
    if (forward) {
        for (uint64_t pos = from; pos < to; pos += kBlock) {
            if (t.cancel) return UINT64_MAX;
            size_t n = R.Read(pos, buf.data(), (size_t)std::min<uint64_t>(kBlock + L - 1, size - pos));
            size_t limit = (size_t)std::min<uint64_t>(kBlock, to - pos);
            size_t i = FindFwd(buf.data(), n, P, 0);
            if (i != NPOS && i < limit) return pos + i;
            t.prog = p0 + (p1 - p0) * (double)(pos - from + limit) / (double)total;
        }
    } else {
        for (uint64_t end = to; end > from;) {
            if (t.cancel) return UINT64_MAX;
            uint64_t bs = end - from > kBlock ? end - kBlock : from;
            size_t n = R.Read(bs, buf.data(), (size_t)std::min<uint64_t>(end - bs + L - 1, size - bs));
            size_t limit = (size_t)(end - bs), i = 0, last = NPOS;
            while ((i = FindFwd(buf.data(), n, P, i)) != NPOS && i < limit) { last = i; ++i; }
            if (last != NPOS) return bs + last;
            t.prog = p0 + (p1 - p0) * (double)(to - bs) / (double)total;
            end = bs;
        }
    }
    return UINT64_MAX;
}

struct FindRes {
    uint64_t pos = UINT64_MAX;
    int mode = 0;               // 1 siguiente, -1 anterior, 0 contar
    bool wrapped = false, cancelled = false;
    uint64_t count = 0;
    std::vector<uint64_t> firsts;
};

static void RunSearch(Task& t, std::shared_ptr<Snapshot> snap, Pat P, uint64_t start, int mode, int gen) {
    auto* res = new FindRes();
    res->mode = mode;
    Reader R = snap->R();
    uint64_t size = R.Size();
    if (mode == 1) {
        res->pos = SearchRange(R, P, start, size, true, t, 0, start > 0 ? 0.5 : 1);
        if (res->pos == UINT64_MAX && !t.cancel && start > 0) { res->pos = SearchRange(R, P, 0, start, true, t, 0.5, 1); res->wrapped = res->pos != UINT64_MAX; }
    } else if (mode == -1) {
        res->pos = SearchRange(R, P, 0, start, false, t, 0, start < size ? 0.5 : 1);
        if (res->pos == UINT64_MAX && !t.cancel && start < size) { res->pos = SearchRange(R, P, start, size, false, t, 0.5, 1); res->wrapped = res->pos != UINT64_MAX; }
    } else {
        size_t L = P.Len();
        std::vector<uint8_t> buf(kBlock + L);
        for (uint64_t pos = 0; pos < size && !t.cancel; pos += kBlock) {
            size_t n = R.Read(pos, buf.data(), (size_t)std::min<uint64_t>(kBlock + L - 1, size - pos));
            size_t limit = (size_t)std::min<uint64_t>(kBlock, size - pos), i = 0;
            while ((i = FindFwd(buf.data(), n, P, i)) != NPOS && i < limit) {
                if (res->firsts.size() < 1000) res->firsts.push_back(pos + i);
                res->count++;
                i += 1;
            }
            t.prog = (double)(pos + limit) / (double)size;
        }
    }
    res->cancelled = t.cancel;
    PostMessageW(g_hWnd, WM_APP_FOUND, (WPARAM)gen, (LPARAM)res);
}

// ---------------------------------------------------------------------
//  Cadenas (como strings.exe): ASCII y UTF-16LE
// ---------------------------------------------------------------------
struct StrHit { uint64_t off; uint32_t len; uint8_t wide; std::string txt; };
struct StrBatch { std::vector<StrHit> v; bool done = false; bool capped = false; };
static const size_t kMaxStrings = 500000;

static inline bool PrintableA(uint8_t c) { return (c >= 0x20 && c < 0x7F) || c == '\t'; }

static void RunStrings(Task& t, std::shared_ptr<Snapshot> snap, int minLen, int gen) {
    Reader R = snap->R();
    uint64_t size = R.Size();
    auto* batch = new StrBatch();
    size_t total = 0;
    // Estado ASCII
    uint64_t aStart = 0;
    uint32_t aLen = 0;
    std::string aTxt;
    // Estado UTF-16 (uno por paridad de posición)
    uint64_t wStart[2] = {};
    uint32_t wLen[2] = {};
    std::string wTxt[2];
    auto flush = [&](bool done) {
        if (batch->v.empty() && !done) return;
        batch->done = done;
        PostMessageW(g_hWnd, WM_APP_STRINGS, (WPARAM)gen, (LPARAM)batch);
        batch = done ? nullptr : new StrBatch();
    };
    auto emit = [&](uint64_t off, uint32_t len, bool wide, std::string& txt) {
        if ((int)len >= minLen && total < kMaxStrings) {
            batch->v.push_back({ off, len, (uint8_t)wide, txt });
            total++;
            if (total >= kMaxStrings) batch->capped = true;
            if (batch->v.size() >= 4000) flush(false);
        }
        txt.clear();
    };
    std::vector<uint8_t> buf(kBlock + 1);
    for (uint64_t pos = 0; pos < size && !t.cancel && total < kMaxStrings; pos += kBlock) {
        size_t n = R.Read(pos, buf.data(), (size_t)std::min<uint64_t>(kBlock + 1, size - pos));
        size_t lim = (size_t)std::min<uint64_t>(kBlock, size - pos);
        for (size_t i = 0; i < lim; ++i) {
            uint8_t c = buf[i];
            uint64_t at = pos + i;
            if (PrintableA(c)) {
                if (!aLen) aStart = at;
                aLen++;
                if (aTxt.size() < 300) aTxt += (char)c;
            } else if (aLen) { emit(aStart, aLen, false, aTxt); aLen = 0; }
            // UTF-16: par (imprimible, 0)
            int par = (int)(at & 1);
            bool w = i + 1 < n && PrintableA(c) && buf[i + 1] == 0;
            // el par empieza en "at"; la otra paridad se evalúa en su turno
            if (w) {
                if (!wLen[par]) wStart[par] = at;
                wLen[par]++;
                if (wTxt[par].size() < 300) wTxt[par] += (char)c;
            } else if (wLen[par]) {
                emit(wStart[par], wLen[par] * 2, true, wTxt[par]);
                wLen[par] = 0;
            }
        }
        t.prog = (double)(pos + lim) / (double)std::max<uint64_t>(1, size);
    }
    if (!t.cancel) {
        if (aLen) emit(aStart, aLen, false, aTxt);
        for (int p = 0; p < 2; ++p) if (wLen[p]) emit(wStart[p], wLen[p] * 2, true, wTxt[p]);
    }
    if (batch) { batch->capped = total >= kMaxStrings; flush(true); }
}
// Nota: un texto UTF-16 ("h\0o\0l\0a\0") también tiene letras ASCII sueltas de 1
// carácter, que no llegan al mínimo, así que no se repite como ASCII.

// ---------------------------------------------------------------------
//  Entropía (0 = todo igual, 8 = aleatorio: comprimido o cifrado)
// ---------------------------------------------------------------------
static double EntropyOf(const uint64_t* h, uint64_t n) {
    if (!n) return 0;
    double e = 0;
    for (int i = 0; i < 256; ++i)
        if (h[i]) { double p = (double)h[i] / (double)n; e -= p * std::log2(p); }
    return e;
}
static double EntropyRange(const Reader& R, uint64_t pos, uint64_t len, uint64_t maxSample = 16u << 20) {
    uint64_t h[256] = {};
    std::vector<uint8_t> buf(1 << 20);
    uint64_t n = 0;
    uint64_t step = len > maxSample ? len / (maxSample / (1 << 20)) : (1 << 20);   // muestras repartidas
    for (uint64_t p = pos; p < pos + len && n < maxSample; p += step) {
        size_t k = R.Read(p, buf.data(), (size_t)std::min<uint64_t>(buf.size(), pos + len - p));
        for (size_t i = 0; i < k; ++i) h[buf[i]]++;
        n += k;
        if (!k) break;
    }
    return EntropyOf(h, n);
}

struct EntRes { std::vector<float> e; std::vector<uint8_t> zero; double total = 0, zeroFrac = 0; };

static void RunEntropy(Task& t, std::shared_ptr<Snapshot> snap, int gen) {
    Reader R = snap->R();
    uint64_t size = R.Size();
    auto* res = new EntRes();
    int nb = (int)std::min<uint64_t>(1024, std::max<uint64_t>(1, (size + 4095) / 4096));
    if (!size) nb = 0;
    res->e.resize(nb);
    res->zero.resize(nb);
    uint64_t gh[256] = {}, gn = 0;
    std::vector<uint8_t> buf(64 * 1024);
    for (int b = 0; b < nb && !t.cancel; ++b) {
        uint64_t s = size * b / nb, e = size * (b + 1) / nb;
        size_t k = R.Read(s, buf.data(), (size_t)std::min<uint64_t>(buf.size(), e - s));
        uint64_t h[256] = {};
        for (size_t i = 0; i < k; ++i) h[buf[i]]++;
        for (int i = 0; i < 256; ++i) gh[i] += h[i];
        gn += k;
        res->e[b] = (float)EntropyOf(h, k);
        res->zero[b] = k && h[0] == k;
        t.prog = (double)(b + 1) / nb;
    }
    res->total = EntropyOf(gh, gn);
    res->zeroFrac = gn ? (double)gh[0] / (double)gn : 0;
    if (t.cancel) { delete res; return; }
    PostMessageW(g_hWnd, WM_APP_ENTROPY, (WPARAM)gen, (LPARAM)res);
}

static std::wstring EntropyVerdict(double e, double zeroFrac) {
    if (e < 0.01) return zeroFrac > 0.99 ? L"Todo ceros" : L"Un solo valor repetido";
    if (e < 3.0) return L"Muy repetitivo / casi vacío";
    if (e < 5.2) return L"Texto o datos simples";
    if (e < 6.6) return L"Código / binario normal";
    if (e < 7.5) return L"Mezcla (binario con recursos)";
    if (e < 7.95) return L"Comprimido (zip, jpg, mp4...)";
    return L"Comprimido o CIFRADO";
}

// ---------------------------------------------------------------------
//  Tipo de archivo por sus "bytes mágicos" y datos de la cabecera
// ---------------------------------------------------------------------
struct InfoRow { std::wstring k, v; int64_t off = -1; uint64_t len = 0; };

static uint16_t U16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t U32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint64_t U64(const uint8_t* p) { return (uint64_t)U32(p) | ((uint64_t)U32(p + 4) << 32); }
static uint32_t B32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

static std::wstring UnixTimeText(int64_t t) {
    if (t <= 0 || t > 32503680000LL) return L"\u2014";
    ULARGE_INTEGER u;
    u.QuadPart = (uint64_t)t * 10000000ULL + 116444736000000000ULL;
    FILETIME ft = { u.LowPart, u.HighPart };
    SYSTEMTIME st;
    if (!FileTimeToSystemTime(&ft, &st)) return L"\u2014";
    return Fmt(L"%04d-%02d-%02d %02d:%02d:%02d UTC", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

static bool Has(const uint8_t* h, size_t n, size_t at, const char* sig, size_t len) { return n >= at + len && !memcmp(h + at, sig, len); }

static std::wstring DetectType(const Reader& R) {
    uint64_t size = R.Size();
    if (!size) return L"Vacío";
    uint8_t h[4096] = {};
    size_t n = R.Read(0, h, sizeof(h));
    auto in = [&](const char* s) { std::string a((const char*)h, n); return a.find(s) != std::string::npos; };
    if (Has(h, n, 0, "MZ", 2)) {
        uint32_t e = n >= 0x40 ? U32(h + 0x3C) : 0;
        uint8_t pe[0x80] = {};
        if (e && R.Read(e, pe, sizeof(pe)) >= 0x60 && !memcmp(pe, "PE\0\0", 4)) {
            uint16_t mach = U16(pe + 4), ch = U16(pe + 22), magic = U16(pe + 24), sub = U16(pe + 24 + 68);
            std::wstring a = mach == 0x14c ? L"x86" : mach == 0x8664 ? L"x64" : mach == 0xAA64 ? L"ARM64" : mach == 0x1c4 ? L"ARM" : Fmt(L"máquina 0x%X", mach);
            std::wstring k = (ch & 0x2000) ? L"DLL" : sub == 1 ? L"driver (.sys)" : sub == 10 ? L"EFI" : sub == 3 ? L"EXE consola" : L"EXE";
            return Fmt(L"Ejecutable Windows %s %s (%s)", magic == 0x20b ? L"PE32+" : L"PE32", k.c_str(), a.c_str());
        }
        return L"Ejecutable MS-DOS (MZ)";
    }
    if (Has(h, n, 0, "\x7F" "ELF", 4)) {
        uint16_t m = U16(h + 18);
        return Fmt(L"Ejecutable Linux ELF %d bits (%s)", h[4] == 2 ? 64 : 32,
                   m == 0x3E ? L"x86-64" : m == 3 ? L"x86" : m == 0xB7 ? L"ARM64" : m == 0x28 ? L"ARM" : L"otra CPU");
    }
    if (Has(h, n, 0, "PK\x03\x04", 4) || Has(h, n, 0, "PK\x05\x06", 4)) {
        if (in("[Content_Types].xml")) return in("word/") ? L"Word (.docx)" : in("xl/") ? L"Excel (.xlsx)" : in("ppt/") ? L"PowerPoint (.pptx)" : L"Office Open XML";
        if (in("AndroidManifest.xml") || in("classes.dex")) return L"App Android (.apk)";
        if (in("META-INF/")) return L"Java (.jar) / ZIP";
        if (in("mimetype")) return in("epub") ? L"Libro EPUB" : L"OpenDocument (.odt/.ods)";
        return L"ZIP";
    }
    if (Has(h, n, 0, "Rar!\x1A\x07", 6)) return h[6] == 1 ? L"RAR 5" : L"RAR";
    if (Has(h, n, 0, "7z\xBC\xAF\x27\x1C", 6)) return L"7-Zip";
    if (Has(h, n, 0, "\x1F\x8B", 2)) return L"GZIP (.gz)";
    if (Has(h, n, 0, "BZh", 3)) return L"BZIP2";
    if (Has(h, n, 0, "\xFD" "7zXZ", 5)) return L"XZ";
    if (Has(h, n, 0, "\x28\xB5\x2F\xFD", 4)) return L"Zstandard";
    if (Has(h, n, 0, "MSCF", 4)) return L"Cabinet (.cab)";
    if (Has(h, n, 0, "%PDF", 4)) return Fmt(L"PDF %c.%c", n > 7 ? h[5] : '?', n > 7 ? h[7] : '?');
    if (Has(h, n, 0, "\x89PNG\r\n\x1A\n", 8)) return n >= 24 ? Fmt(L"Imagen PNG %u×%u", B32(h + 16), B32(h + 20)) : L"Imagen PNG";
    if (Has(h, n, 0, "\xFF\xD8\xFF", 3)) return in("Exif") ? L"Imagen JPEG (con EXIF)" : L"Imagen JPEG";
    if (Has(h, n, 0, "GIF87a", 6) || Has(h, n, 0, "GIF89a", 6)) return n >= 10 ? Fmt(L"Imagen GIF %u×%u", U16(h + 6), U16(h + 8)) : L"Imagen GIF";
    if (Has(h, n, 0, "BM", 2) && n >= 26 && U32(h + 2) == size) return Fmt(L"Imagen BMP %d×%d", (int)U32(h + 18), std::abs((int)U32(h + 22)));
    if (Has(h, n, 0, "RIFF", 4) && n >= 12) {
        if (Has(h, n, 8, "WAVE", 4)) return L"Audio WAV";
        if (Has(h, n, 8, "AVI ", 4)) return L"Vídeo AVI";
        if (Has(h, n, 8, "WEBP", 4)) return L"Imagen WebP";
        return L"RIFF";
    }
    if (Has(h, n, 4, "ftyp", 4)) {
        std::string b((const char*)h + 8, 4);
        if (b == "heic" || b == "heix" || b == "mif1") return L"Imagen HEIC";
        if (b == "qt  ") return L"Vídeo QuickTime (.mov)";
        if (b.compare(0, 3, "M4A") == 0) return L"Audio M4A";
        return L"Vídeo MP4 (" + Utf8ToW(b) + L")";
    }
    if (Has(h, n, 0, "\x1A\x45\xDF\xA3", 4)) return in("webm") ? L"Vídeo WebM" : L"Vídeo MKV";
    if (Has(h, n, 0, "ID3", 3) || (n > 2 && h[0] == 0xFF && (h[1] & 0xE0) == 0xE0)) return L"Audio MP3";
    if (Has(h, n, 0, "OggS", 4)) return L"Audio/Vídeo OGG";
    if (Has(h, n, 0, "fLaC", 4)) return L"Audio FLAC";
    if (Has(h, n, 0, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8)) return L"Office antiguo / MSI (OLE: .doc .xls .msi)";
    if (Has(h, n, 0, "SQLite format 3", 15)) return L"Base de datos SQLite";
    if (Has(h, n, 0, "regf", 4)) return L"Colmena del registro de Windows";
    if (Has(h, n, 0, "ElfFile", 7)) return L"Registro de eventos (.evtx)";
    if (Has(h, n, 0, "\x4C\x00\x00\x00\x01\x14\x02\x00", 8)) return L"Acceso directo (.lnk)";
    if (Has(h, n, 0, "\x00\x00\x01\x00", 4)) return L"Icono (.ico)";
    if (Has(h, n, 0, "vhdxfile", 8)) return L"Disco virtual VHDX";
    if (Has(h, n, 0, "KDMV", 4)) return L"Disco virtual VMDK";
    if (Has(h, n, 0, "ITSF", 4)) return L"Ayuda CHM";
    if (Has(h, n, 0, "dex\n", 4)) return L"Android DEX";
    if (Has(h, n, 0, "\xCA\xFE\xBA\xBE", 4)) return L"Clase Java / binario Mach-O universal";
    if (Has(h, n, 0, "\xCF\xFA\xED\xFE", 4) || Has(h, n, 0, "\xCE\xFA\xED\xFE", 4)) return L"Ejecutable macOS (Mach-O)";
    if (Has(h, n, 0, "{\\rtf", 5)) return L"Documento RTF";
    if (size > 0x8006) { uint8_t c[5]; if (R.Read(0x8001, c, 5) == 5 && !memcmp(c, "CD001", 5)) return L"Imagen de disco ISO 9660"; }
    if (Has(h, n, 0, "\xEF\xBB\xBF", 3)) return L"Texto UTF-8 (con BOM)";
    if (Has(h, n, 0, "\xFF\xFE", 2)) return L"Texto UTF-16 LE";
    if (Has(h, n, 0, "\xFE\xFF", 2)) return L"Texto UTF-16 BE";
    if (Has(h, n, 0, "#!", 2)) return L"Script (#!)";
    if (Has(h, n, 0, "<?xml", 5)) return L"XML";
    // ¿Parece texto?
    size_t print = 0, zero = 0;
    for (size_t i = 0; i < n; ++i) { if (PrintableA(h[i]) || h[i] == '\r' || h[i] == '\n' || h[i] >= 0x80) print++; if (!h[i]) zero++; }
    if (!zero && print == n) return in("<html") || in("<HTML") || in("<!DOCTYPE") ? L"HTML" : L"Texto";
    return L"Datos binarios (desconocido)";
}

// Filas de la pestaña "Info" (cabecera PE con secciones, overlay, firma...)
static void BuildInfo(const Reader& R, const std::wstring& path, std::vector<InfoRow>& rows) {
    rows.clear();
    uint64_t size = R.Size();
    auto add = [&](const std::wstring& k, const std::wstring& v, int64_t off = -1, uint64_t len = 0) { rows.push_back({ k, v, off, len }); };
    add(L"Archivo", path.empty() ? L"(nuevo, sin guardar)" : FileNameOf(path));
    if (!path.empty()) add(L"Carpeta", DirOf(path));
    add(L"Tamaño", Fmt(L"%llu bytes (%s)  \u00b7  0x%llX", (unsigned long long)size, FormatBytes((double)size).c_str(), (unsigned long long)size));
    if (!path.empty()) {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) {
            SYSTEMTIME st;
            FILETIME lf;
            FileTimeToLocalFileTime(&fa.ftCreationTime, &lf);
            FileTimeToSystemTime(&lf, &st);
            add(L"Creado", Fmt(L"%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond));
            FileTimeToLocalFileTime(&fa.ftLastWriteTime, &lf);
            FileTimeToSystemTime(&lf, &st);
            add(L"Modificado", Fmt(L"%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond));
            std::wstring at;
            if (fa.dwFileAttributes & FILE_ATTRIBUTE_READONLY) at += L"solo lectura ";
            if (fa.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) at += L"oculto ";
            if (fa.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) at += L"sistema ";
            if (fa.dwFileAttributes & FILE_ATTRIBUTE_COMPRESSED) at += L"comprimido ";
            if (fa.dwFileAttributes & FILE_ATTRIBUTE_ENCRYPTED) at += L"cifrado(EFS) ";
            if (!at.empty()) add(L"Atributos", at);
        }
    }
    add(L"Tipo", DetectType(R));
    if (!size) return;

    uint8_t h[0x40] = {};
    if (R.Read(0, h, 0x40) < 0x40 || h[0] != 'M' || h[1] != 'Z') return;
    uint32_t e = U32(h + 0x3C);
    std::vector<uint8_t> pe(0x1000);
    size_t pn = R.Read(e, pe.data(), pe.size());
    if (pn < 0x78 || memcmp(pe.data(), "PE\0\0", 4)) return;
    uint16_t mach = U16(&pe[4]), nsec = U16(&pe[6]), optSz = U16(&pe[20]), ch = U16(&pe[22]);
    uint32_t stamp = U32(&pe[8]);
    const uint8_t* o = &pe[24];
    uint16_t magic = U16(o);
    bool p64 = magic == 0x20b;
    uint32_t ep = U32(o + 16);
    uint16_t sub = U16(o + 68);
    uint64_t base = p64 ? U64(o + 24) : U32(o + 28);
    uint32_t ndir = U32(o + (p64 ? 108 : 92));
    const uint8_t* dirs = o + (p64 ? 112 : 96);
    add(L"\u2500\u2500 Cabecera PE", L"", e, 24 + optSz);
    add(L"CPU", mach == 0x14c ? L"x86 (32 bits)" : mach == 0x8664 ? L"x64 (64 bits)" : mach == 0xAA64 ? L"ARM64" : Fmt(L"0x%04X", mach), e + 4, 2);
    add(L"Compilado", stamp ? UnixTimeText(stamp) + L"  (puede estar falseado)" : L"\u2014", e + 8, 4);
    add(L"Tipo PE", std::wstring(p64 ? L"PE32+" : L"PE32") + ((ch & 0x2000) ? L"  DLL" : L"  EXE"), e + 22, 2);
    add(L"Subsistema", sub == 2 ? L"Ventanas (GUI)" : sub == 3 ? L"Consola" : sub == 1 ? L"Nativo (driver)" : sub == 10 ? L"EFI" : Fmt(L"%u", sub), e + 24 + 68, 2);
    add(L"ImageBase", Fmt(L"0x%llX", (unsigned long long)base));
    // Secciones
    size_t so = 24 + optSz;
    struct Sec { std::wstring name; uint32_t va, vs, raw, rs; };
    std::vector<Sec> secs;
    for (int i = 0; i < nsec && so + 40 * (i + 1) <= pn; ++i) {
        const uint8_t* s = &pe[so + 40 * i];
        char nm[9] = {};
        memcpy(nm, s, 8);
        secs.push_back({ Utf8ToW(nm), U32(s + 12), U32(s + 8), U32(s + 20), U32(s + 16) });
    }
    auto rvaToOff = [&](uint32_t rva) -> int64_t {
        for (auto& s : secs) if (rva >= s.va && rva < s.va + std::max(s.vs, s.rs)) return (int64_t)s.raw + (rva - s.va);
        return -1;
    };
    int64_t epOff = rvaToOff(ep);
    add(L"Punto de entrada", Fmt(L"RVA 0x%X", ep) + (epOff >= 0 ? Fmt(L"  \u2192  offset 0x%llX", (unsigned long long)epOff) : L""), epOff, 16);
    if (ndir > 14 && U32(dirs + 14 * 8)) add(L".NET", L"Sí (ensamblado .NET / C#)");
    uint64_t end = 0;
    add(Fmt(L"\u2500\u2500 Secciones (%d)", (int)secs.size()), L"nombre: offset, tamaño, entropía");
    for (auto& s : secs) {
        double en = s.rs ? EntropyRange(R, s.raw, std::min<uint64_t>(s.rs, size - std::min<uint64_t>(size, s.raw)), 4u << 20) : 0;
        add(L"   " + s.name, Fmt(L"0x%08X  %s  entropía %.2f%s", s.raw, FormatBytes(s.rs).c_str(), en, en > 7.2 ? (s.name == L".rsrc" ? L"  (recursos comprimidos: imágenes, iconos...)" : L"  \u26A0 comprimida/cifrada (¿packer?)") : L""), s.rs ? (int64_t)s.raw : -1, s.rs);
        end = std::max<uint64_t>(end, (uint64_t)s.raw + s.rs);
    }
    // Firma digital (directorio 4: offset de archivo, no RVA)
    uint32_t certOff = ndir > 4 ? U32(dirs + 4 * 8) : 0, certSz = ndir > 4 ? U32(dirs + 4 * 8 + 4) : 0;
    if (certOff && certSz) add(L"Firma digital", Fmt(L"Sí, %s en 0x%X (Authenticode)", FormatBytes(certSz).c_str(), certOff), certOff, certSz);
    else add(L"Firma digital", L"No tiene");
    uint64_t ovStart = end, ovEnd = size;
    if (certOff && certOff >= end && (uint64_t)certOff + certSz >= size - 8) ovEnd = certOff;
    if (ovStart < ovEnd && ovEnd - ovStart > 16)
        add(L"Overlay", Fmt(L"%s de datos extra al final (0x%llX)  \u2190 instaladores, malware", FormatBytes((double)(ovEnd - ovStart)).c_str(), (unsigned long long)ovStart), (int64_t)ovStart, ovEnd - ovStart);
}

// ---------------------------------------------------------------------
//  Hashes de un rango (selección)
// ---------------------------------------------------------------------
static uint32_t g_crcT[256];
static void CrcInit() {
    for (uint32_t i = 0; i < 256; ++i) {
        uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        g_crcT[i] = c;
    }
}

static bool HashRange(const Reader& R, uint64_t pos, uint64_t len, std::wstring& out, std::atomic<double>& prog, std::atomic<bool>& cancel) {
    const wchar_t* names[3] = { BCRYPT_MD5_ALGORITHM, BCRYPT_SHA1_ALGORITHM, BCRYPT_SHA256_ALGORITHM };
    const wchar_t* labels[3] = { L"MD5", L"SHA-1", L"SHA-256" };
    BCRYPT_ALG_HANDLE alg[3] = {};
    BCRYPT_HASH_HANDLE hh[3] = {};
    for (int i = 0; i < 3; ++i) {
        BCryptOpenAlgorithmProvider(&alg[i], names[i], nullptr, 0);
        if (alg[i]) BCryptCreateHash(alg[i], &hh[i], nullptr, 0, nullptr, 0, 0);
    }
    uint32_t crc = 0xFFFFFFFFu;
    std::vector<uint8_t> buf(1 << 20);
    for (uint64_t p = pos; p < pos + len && !cancel;) {
        size_t k = R.Read(p, buf.data(), (size_t)std::min<uint64_t>(buf.size(), pos + len - p));
        if (!k) break;
        for (int i = 0; i < 3; ++i) if (hh[i]) BCryptHashData(hh[i], buf.data(), (ULONG)k, 0);
        for (size_t i = 0; i < k; ++i) crc = g_crcT[(crc ^ buf[i]) & 0xFF] ^ (crc >> 8);
        p += k;
        prog = (double)(p - pos) / (double)std::max<uint64_t>(1, len);
    }
    out = Fmt(L"CRC32     %08x\r\n", crc ^ 0xFFFFFFFFu);
    for (int i = 0; i < 3; ++i) {
        uint8_t d[64];
        DWORD dl = 0, cb = 0;
        if (hh[i]) {
            BCryptGetProperty(alg[i], BCRYPT_HASH_LENGTH, (PUCHAR)&dl, sizeof(dl), &cb, 0);
            BCryptFinishHash(hh[i], d, dl, 0);
            BCryptDestroyHash(hh[i]);
        }
        if (alg[i]) BCryptCloseAlgorithmProvider(alg[i], 0);
        std::wstring hx;
        for (DWORD j = 0; j < dl; ++j) hx += Fmt(L"%02x", d[j]);
        out += Fmt(L"%-9s %s\r\n", labels[i], hx.c_str());
    }
    return !cancel;
}

// Escribe un rango del documento en un archivo abierto
static bool WriteRange(const Reader& R, uint64_t pos, uint64_t len, HANDLE f, std::atomic<double>& prog, std::atomic<bool>& cancel, std::wstring& err) {
    std::vector<uint8_t> buf(kBlock);
    for (uint64_t p = pos; p < pos + len;) {
        if (cancel) { err = L"Cancelado"; return false; }
        size_t k = R.Read(p, buf.data(), (size_t)std::min<uint64_t>(buf.size(), pos + len - p));
        if (!k) { err = L"Error leyendo"; return false; }
        DWORD w = 0;
        if (!WriteFile(f, buf.data(), (DWORD)k, &w, nullptr) || w != k) { err = Doc::SysErr(GetLastError()); return false; }
        p += k;
        prog = (double)(p - pos) / (double)std::max<uint64_t>(1, len);
    }
    return true;
}
