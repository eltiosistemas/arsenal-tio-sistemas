// =====================================================================
//  busqueda.h - Buscar en el índice (en paralelo) y dentro de los archivos
//
//  Sintaxis del cuadro de búsqueda:
//    factura 2026        las dos palabras (en cualquier orden)
//    !temp               que NO contenga "temp"
//    "mis fotos"         frase exacta con espacio
//    *.pdf  foto?.jpg    comodines (todo el nombre)
//    \proyectos\         con "\" busca en la ruta completa
//    ext:jpg;png         extensión
//    size:>100mb  size:1mb..10mb  tam:<4kb
//    dm:hoy dm:ayer dm:semana dm:mes dm:año dm:2026-12 dm:2026-01-01..2026-03-31
//    tipo:carpeta  tipo:archivo
//    ruta:descargas      palabra en la ruta (no solo en el nombre)
// =====================================================================
#pragma once
#include "indice.h"

enum SortKey { SK_NAME = 0, SK_PATH, SK_SIZE, SK_DATE, SK_EXT, SK_COUNT };

enum TypeGroup { TG_ALL = 0, TG_DIRS, TG_FILES, TG_DOCS, TG_IMG, TG_VIDEO, TG_AUDIO, TG_ARCH, TG_EXE, TG_CODE };

static const wchar_t* kExtDocs[] = { L"pdf", L"doc", L"docx", L"xls", L"xlsx", L"ppt", L"pptx", L"txt", L"rtf", L"odt", L"ods", L"odp", L"csv", L"md", L"epub", L"xps", nullptr };
static const wchar_t* kExtImg[] = { L"jpg", L"jpeg", L"png", L"gif", L"bmp", L"webp", L"heic", L"tif", L"tiff", L"ico", L"svg", L"raw", L"cr2", L"nef", L"psd", L"avif", nullptr };
static const wchar_t* kExtVideo[] = { L"mp4", L"mkv", L"avi", L"mov", L"wmv", L"flv", L"webm", L"m4v", L"mpg", L"mpeg", L"3gp", L"ts", nullptr };
static const wchar_t* kExtAudio[] = { L"mp3", L"wav", L"flac", L"aac", L"ogg", L"m4a", L"wma", L"opus", L"mid", L"midi", nullptr };
static const wchar_t* kExtArch[] = { L"zip", L"rar", L"7z", L"tar", L"gz", L"tgz", L"bz2", L"xz", L"zst", L"cab", L"iso", L"img", L"vhd", L"vhdx", nullptr };
static const wchar_t* kExtExe[] = { L"exe", L"msi", L"bat", L"cmd", L"ps1", L"com", L"scr", L"lnk", L"appx", L"msix", L"vbs", L"jar", nullptr };
static const wchar_t* kExtCode[] = { L"c", L"cpp", L"h", L"hpp", L"cs", L"java", L"py", L"js", L"ts", L"jsx", L"tsx", L"html", L"css", L"php", L"go",
                                     L"rs", L"rb", L"lua", L"json", L"xml", L"yml", L"yaml", L"sql", L"sh", L"kt", L"swift", L"ini", L"toml", nullptr };

static bool ExtIn(const wchar_t* ext, size_t n, const wchar_t** list) {
    for (; *list; ++list) if (wcslen(*list) == n && !wmemcmp(*list, ext, n)) return true;
    return false;
}

// Extensión (minúsculas) de un nombre en minúsculas
static inline const wchar_t* ExtOf(const wchar_t* lname, size_t n, size_t& elen) {
    for (size_t i = n; i-- > 0;) {
        if (lname[i] == L'.') { elen = n - i - 1; return i == 0 ? nullptr : lname + i + 1; }
    }
    elen = 0;
    return nullptr;
}

// Grupo de colores por tipo (para la lista)
static int TypeOfName(const wchar_t* lname, size_t n, bool dir) {
    if (dir) return TG_DIRS;
    size_t el;
    const wchar_t* e = ExtOf(lname, n, el);
    if (!e || !el) return TG_FILES;
    if (ExtIn(e, el, kExtDocs)) return TG_DOCS;
    if (ExtIn(e, el, kExtImg)) return TG_IMG;
    if (ExtIn(e, el, kExtVideo)) return TG_VIDEO;
    if (ExtIn(e, el, kExtAudio)) return TG_AUDIO;
    if (ExtIn(e, el, kExtArch)) return TG_ARCH;
    if (ExtIn(e, el, kExtExe)) return TG_EXE;
    if (ExtIn(e, el, kExtCode)) return TG_CODE;
    return TG_FILES;
}

// Comodines * y ? sobre el texto completo
static bool WildMatch(const wchar_t* s, size_t sn, const wchar_t* p, size_t pn) {
    size_t si = 0, pi = 0, star = (size_t)-1, mark = 0;
    while (si < sn) {
        if (pi < pn && (p[pi] == L'?' || p[pi] == s[si])) { si++; pi++; }
        else if (pi < pn && p[pi] == L'*') { star = pi++; mark = si; }
        else if (star != (size_t)-1) { pi = star + 1; si = ++mark; }
        else return false;
    }
    while (pi < pn && p[pi] == L'*') pi++;
    return pi == pn;
}

static inline bool Contains(const wchar_t* s, size_t sn, const std::wstring& t) {
    if (t.size() > sn) return false;
    if (t.empty()) return true;
    const wchar_t c0 = t[0];
    const size_t last = sn - t.size();
    for (size_t i = 0; i <= last; ++i)
        if (s[i] == c0 && !wmemcmp(s + i + 1, t.data() + 1, t.size() - 1)) return true;
    return false;
}

// ---------------------------------------------------------------------
//  Consulta
// ---------------------------------------------------------------------
struct Term { std::wstring s; bool neg = false, wild = false, path = false; };

struct Query {
    std::wstring text;
    bool matchCase = false, useRegex = false, fullPath = false, hideSys = false;
    int typeGroup = TG_ALL;
    int vol = -1;            // -1 todos los discos
    int sortKey = SK_NAME;
    bool asc = true;
    // ya interpretado:
    std::vector<Term> terms;
    std::vector<std::wstring> exts;
    bool sizeOn = false, dateOn = false;
    uint64_t smin = 0, smax = UINT64_MAX, dmin = 0, dmax = UINT64_MAX;
    int only = 0;            // 1 archivos, 2 carpetas
    bool needPaths = false;
    std::shared_ptr<std::wregex> re;
    std::wstring error;
};

static bool ParseSizeVal(const std::wstring& s, uint64_t& out) {
    if (s.empty()) return false;
    wchar_t* end = nullptr;
    double v = wcstod(s.c_str(), &end);
    std::wstring u = Lower(TrimSpaces(end ? end : L""));
    double m = 1;
    if (u.empty() || u == L"b") m = 1;
    else if (u == L"k" || u == L"kb") m = 1024.0;
    else if (u == L"m" || u == L"mb") m = 1048576.0;
    else if (u == L"g" || u == L"gb") m = 1073741824.0;
    else if (u == L"t" || u == L"tb") m = 1099511627776.0;
    else return false;
    out = (uint64_t)(v * m);
    return true;
}

static uint64_t FtOfLocal(int y, int mo, int d) {
    SYSTEMTIME st = {};
    st.wYear = (WORD)y; st.wMonth = (WORD)mo; st.wDay = (WORD)d;
    FILETIME lf, ft;
    if (!SystemTimeToFileTime(&st, &lf) || !LocalFileTimeToFileTime(&lf, &ft)) return 0;
    return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
}
static const uint64_t FT_DAY = 864000000000ull;

// Fecha: devuelve [desde, hasta)
static bool ParseDate(const std::wstring& s0, uint64_t& a, uint64_t& b) {
    std::wstring s = Lower(s0);
    SYSTEMTIME now;
    GetLocalTime(&now);
    uint64_t today = FtOfLocal(now.wYear, now.wMonth, now.wDay);
    FILETIME nf;
    GetSystemTimeAsFileTime(&nf);
    uint64_t nowFt = ((uint64_t)nf.dwHighDateTime << 32) | nf.dwLowDateTime;
    if (s == L"hoy" || s == L"today") { a = today; b = UINT64_MAX; return true; }
    if (s == L"ayer" || s == L"yesterday") { a = today - FT_DAY; b = today; return true; }
    if (s == L"semana" || s == L"week") { a = nowFt - 7 * FT_DAY; b = UINT64_MAX; return true; }
    if (s == L"mes" || s == L"month") { a = nowFt - 30 * FT_DAY; b = UINT64_MAX; return true; }
    if (s == L"a\u00f1o" || s == L"ano" || s == L"year") { a = nowFt - 365 * FT_DAY; b = UINT64_MAX; return true; }
    int y = 0, mo = 0, d = 0;
    int n = swscanf(s.c_str(), L"%d-%d-%d", &y, &mo, &d);
    if (n < 1 || y < 1601 || y > 30000) return false;
    if (n == 1) { a = FtOfLocal(y, 1, 1); b = FtOfLocal(y + 1, 1, 1); return true; }
    if (mo < 1 || mo > 12) return false;
    if (n == 2) { a = FtOfLocal(y, mo, 1); b = mo == 12 ? FtOfLocal(y + 1, 1, 1) : FtOfLocal(y, mo + 1, 1); return true; }
    if (d < 1 || d > 31) return false;
    a = FtOfLocal(y, mo, d);
    b = a + FT_DAY;
    return a != 0;
}

static std::vector<std::wstring> Tokenize(const std::wstring& s) {
    std::vector<std::wstring> out;
    std::wstring cur;
    bool q = false;
    for (wchar_t c : s) {
        if (c == L'"') { q = !q; continue; }
        if (!q && (c == L' ' || c == L'\t')) { if (!cur.empty()) out.push_back(cur); cur.clear(); continue; }
        cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

static void ParseQuery(Query& q) {
    auto lc = [&](const std::wstring& s) { return q.matchCase ? s : Lower(s); };
    for (auto& tok : Tokenize(q.text)) {
        size_t colon = tok.find(L':');
        std::wstring key = colon != std::wstring::npos && colon > 1 ? Lower(tok.substr(0, colon)) : L"";
        std::wstring val = colon != std::wstring::npos ? tok.substr(colon + 1) : L"";
        if (key == L"ext") {
            std::wstring tmp = val;
            for (auto& ch : tmp) if (ch == L';' || ch == L',') ch = L'\n';
            for (auto& e : SplitLines(tmp)) {
                std::wstring x = Lower(TrimSpaces(e));
                while (!x.empty() && (x[0] == L'.' || x[0] == L'*')) x.erase(0, 1);
                if (!x.empty()) q.exts.push_back(x);
            }
            continue;
        }
        if (key == L"size" || key == L"tam") {
            size_t dots = val.find(L"..");
            uint64_t a = 0, b = 0;
            bool ok = true;
            if (dots != std::wstring::npos) {
                ok = ParseSizeVal(val.substr(0, dots), a) && ParseSizeVal(val.substr(dots + 2), b);
                if (ok) { q.smin = a; q.smax = b; }
            } else if (StartsWithI(val, L">=")) { ok = ParseSizeVal(val.substr(2), a); q.smin = a; }
            else if (StartsWithI(val, L"<=")) { ok = ParseSizeVal(val.substr(2), b); q.smax = b; }
            else if (StartsWithI(val, L">")) { ok = ParseSizeVal(val.substr(1), a); q.smin = a + 1; }
            else if (StartsWithI(val, L"<")) { ok = ParseSizeVal(val.substr(1), b); q.smax = b ? b - 1 : 0; }
            else { ok = ParseSizeVal(StartsWithI(val, L"=") ? val.substr(1) : val, a); q.smin = q.smax = a; }
            if (!ok) q.error = L"Tama\u00f1o no v\u00e1lido: " + tok + L"  (ej: size:>10mb, size:1mb..5mb)";
            else q.sizeOn = true;
            continue;
        }
        if (key == L"dm" || key == L"fecha") {
            size_t dots = val.find(L"..");
            uint64_t a, b, a2, b2;
            bool ok;
            if (dots != std::wstring::npos) {
                ok = ParseDate(val.substr(0, dots), a, b) && ParseDate(val.substr(dots + 2), a2, b2);
                if (ok) { q.dmin = a; q.dmax = b2; }
            } else {
                ok = ParseDate(val, a, b);
                if (ok) { q.dmin = a; q.dmax = b; }
            }
            if (!ok) q.error = L"Fecha no v\u00e1lida: " + tok + L"  (ej: dm:hoy, dm:semana, dm:2026-12)";
            else q.dateOn = true;
            continue;
        }
        if (key == L"tipo" || key == L"type") {
            std::wstring x = Lower(val);
            if (x == L"carpeta" || x == L"folder" || x == L"dir") q.only = 2;
            else if (x == L"archivo" || x == L"file") q.only = 1;
            continue;
        }
        Term t;
        if (key == L"ruta" || key == L"path") { t.path = true; tok = val; }
        if (tok.size() > 1 && tok[0] == L'!') { t.neg = true; tok.erase(0, 1); }
        if (tok.empty()) continue;
        t.s = lc(tok);
        t.wild = t.s.find_first_of(L"*?") != std::wstring::npos;
        if (t.s.find(L'\\') != std::wstring::npos || q.fullPath) t.path = true;
        q.terms.push_back(t);
    }
    for (auto& t : q.terms) if (t.path) q.needPaths = true;
    if (q.useRegex && !q.text.empty()) {
        try {
            auto fl = std::regex::ECMAScript | std::regex::optimize;
            if (!q.matchCase) fl |= std::regex::icase;
            q.re = std::make_shared<std::wregex>(q.text, fl);
            q.terms.clear();
            q.exts.clear();
            q.sizeOn = q.dateOn = false;
            q.only = 0;
        } catch (...) {
            q.error = L"Expresi\u00f3n regular no v\u00e1lida";
        }
    }
}

// ¿Cumple la consulta? (con el índice en lectura). buf: memoria para la ruta.
static bool Matches(const Query& q, size_t vi, uint32_t r, std::wstring& buf) {
    Volume& v = *g_vols[vi];
    const Rec& e = v.recs[r];
    if ((e.flags & (RF_VALID | RF_NAMED)) != (RF_VALID | RF_NAMED) || r == v.rootRec) return false;
    const bool dir = (e.flags & RF_DIR) != 0;
    if (q.hideSys && (e.attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) return false;
    if (q.only == 1 && dir) return false;
    if (q.only == 2 && !dir) return false;
    if (q.typeGroup == TG_DIRS && !dir) return false;
    if (q.typeGroup != TG_ALL && q.typeGroup != TG_DIRS && dir) return false;
    if (q.sizeOn && (dir || e.size < q.smin || e.size > q.smax)) return false;
    if (q.dateOn && (e.mtime < q.dmin || e.mtime >= q.dmax)) return false;
    const wchar_t* ln = &v.lnames[e.nameOff];
    const size_t n = e.nameLen;
    if (!q.exts.empty() || q.typeGroup > TG_FILES) {
        size_t el;
        const wchar_t* ex = ExtOf(ln, n, el);
        if (!q.exts.empty()) {
            bool any = false;
            for (auto& x : q.exts) if (ex && x.size() == el && !wmemcmp(x.data(), ex, el)) { any = true; break; }
            if (!any) return false;
        }
        if (q.typeGroup > TG_FILES && TypeOfName(ln, n, false) != q.typeGroup) return false;
    }
    const wchar_t* nm = q.matchCase ? &v.names[e.nameOff] : ln;
    if (q.re) {
        try { return std::regex_search(nm, nm + n, *q.re); } catch (...) { return false; }
    }
    bool pathBuilt = false;
    for (const Term& t : q.terms) {
        const wchar_t* s = nm;
        size_t sn = n;
        if (t.path) {
            if (!pathBuilt) {
                buf = DirPathOf(v, e.parent, !q.matchCase);
                buf += L'\\';
                buf.append(nm, n);
                pathBuilt = true;
            }
            s = buf.data();
            sn = buf.size();
        }
        bool hit = t.wild ? WildMatch(s, sn, t.s.data(), t.s.size()) : Contains(s, sn, t.s);
        if (hit == t.neg) return false;
    }
    return true;
}

// ---------------------------------------------------------------------
//  Órdenes precalculados (como Everything): los resultados salen ya ordenados
// ---------------------------------------------------------------------
struct OrderCache { std::vector<Id> ids; uint64_t gen = 0; ULONGLONG built = 0; size_t extraBase = 0; int volsDone = -1; };
static OrderCache g_orders[SK_COUNT];

static bool LessBy(int key, Id a, Id b) {
    const Volume& va = VolOf(a);
    const Volume& vb = VolOf(b);
    const Rec& x = va.recs[(uint32_t)a];
    const Rec& y = vb.recs[(uint32_t)b];
    auto nameCmp = [&]() {
        int c = wcscmp(&va.lnames[x.nameOff], &vb.lnames[y.nameOff]);
        return c ? c < 0 : a < b;
    };
    switch (key) {
    case SK_SIZE: if (x.size != y.size) return x.size < y.size; return nameCmp();
    case SK_DATE: if (x.mtime != y.mtime) return x.mtime < y.mtime; return nameCmp();
    case SK_EXT: {
        size_t ea, eb;
        const wchar_t* pa = ExtOf(&va.lnames[x.nameOff], x.nameLen, ea);
        const wchar_t* pb = ExtOf(&vb.lnames[y.nameOff], y.nameLen, eb);
        int c = wcsncmp(pa ? pa : L"", pb ? pb : L"", std::max(ea, eb) + 1);
        if (!pa && pb) c = -1;
        else if (pa && !pb) c = 1;
        if (c) return c < 0;
        return nameCmp();
    }
    case SK_PATH: {
        if ((a >> 32) != (b >> 32)) return a < b;
        auto ia = va.dirRank.find(x.parent), ib = vb.dirRank.find(y.parent);
        uint32_t ra = ia == va.dirRank.end() ? UINT32_MAX : ia->second, rb = ib == vb.dirRank.end() ? UINT32_MAX : ib->second;
        if (ra != rb) return ra < rb;
        return nameCmp();
    }
    default: return nameCmp();
    }
}

// Devuelve el orden para key (rehaciéndolo si el índice cambió hace rato)
static const OrderCache& GetOrder(int key) {
    OrderCache& o = g_orders[key];
    uint64_t gen = g_idxGen;
    int volsDone = 0;
    for (auto& v : g_vols) if (v->done) volsDone++;
    if (o.gen == gen && o.volsDone == volsDone) return o;
    if (o.volsDone == volsDone && GetTickCount64() - o.built < 30000) return o;   // vale el viejo + los nuevos
    if (key == SK_PATH) for (auto& v : g_vols) if (v->done) EnsureDirPaths(*v);
    std::vector<Id> ids;
    size_t total = 0;
    for (auto& v : g_vols) total += v->done ? v->files + v->dirs : 0;
    ids.reserve(total + 16);
    for (size_t vi = 0; vi < g_vols.size(); ++vi) {
        Volume& v = *g_vols[vi];
        if (!v.done) continue;
        for (uint32_t r = 0; r < (uint32_t)v.recs.size(); ++r)
            if ((v.recs[r].flags & (RF_VALID | RF_NAMED)) == (RF_VALID | RF_NAMED) && r != v.rootRec) ids.push_back(MakeId(vi, r));
    }
    // Orden en paralelo: se parte en trozos, se ordena cada uno y se mezclan
    int T = std::max(1, std::min(16, (int)std::thread::hardware_concurrency()));
    if (ids.size() < 200000) T = 1;
    std::vector<size_t> cuts(T + 1);
    for (int i = 0; i <= T; ++i) cuts[i] = ids.size() * i / T;
    std::vector<std::thread> th;
    for (int i = 0; i < T; ++i)
        th.emplace_back([&, i]() { std::sort(ids.begin() + cuts[i], ids.begin() + cuts[i + 1], [key](Id a, Id b) { return LessBy(key, a, b); }); });
    for (auto& t : th) t.join();
    for (int w = 1; w < T; w *= 2)
        for (int i = 0; i + w < T; i += 2 * w) {
            size_t a = cuts[i], m = cuts[i + w], b = cuts[std::min(T, i + 2 * w)];
            std::inplace_merge(ids.begin() + a, ids.begin() + m, ids.begin() + b, [key](Id x, Id y) { return LessBy(key, x, y); });
        }
    o.ids = std::move(ids);
    o.gen = gen;
    o.volsDone = volsDone;
    o.built = GetTickCount64();
    o.extraBase = g_newIds.size();
    return o;
}

// ---------------------------------------------------------------------
//  Búsqueda
// ---------------------------------------------------------------------
struct SearchResult {
    uint64_t seq = 0;
    std::vector<Id> ids;
    uint64_t totalSize = 0;
    size_t nFiles = 0, nDirs = 0;
    double ms = 0;
    std::wstring error;
};

static std::atomic<uint64_t> g_searchSeq{ 0 };

static SearchResult* RunSearch(Query q, uint64_t seq) {
    ULONGLONG t0 = GetTickCount64();
    LARGE_INTEGER f, c0, c1;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c0);
    auto* res = new SearchResult();
    res->seq = seq;
    ParseQuery(q);
    res->error = q.error;
    if (!q.error.empty() && !q.re && q.useRegex) { return res; }
    RLock lock;
    if (q.needPaths) for (auto& v : g_vols) if (v->done) EnsureDirPaths(*v);
    const OrderCache& o = GetOrder(q.sortKey);
    std::vector<Id> extra;
    for (size_t i = o.extraBase; i < g_newIds.size(); ++i) extra.push_back(g_newIds[i]);
    // Filtrar en paralelo manteniendo el orden
    const std::vector<Id>& src = o.ids;
    int T = std::max(1, std::min(16, (int)std::thread::hardware_concurrency()));
    if (src.size() < 50000) T = 1;
    std::vector<std::vector<Id>> parts(T);
    std::atomic<bool> stale{ false };
    auto work = [&](int ti) {
        size_t a = src.size() * ti / T, b = src.size() * (ti + 1) / T;
        std::wstring buf;
        auto& out = parts[ti];
        for (size_t i = a; i < b; ++i) {
            if ((i & 0xFFFF) == 0 && g_searchSeq != seq) { stale = true; return; }
            Id id = src[i];
            size_t vi = (size_t)(id >> 32);
            if (q.vol >= 0 && (int)vi != q.vol) continue;
            if (Matches(q, vi, (uint32_t)id, buf)) out.push_back(id);
        }
    };
    if (T == 1) work(0);
    else {
        std::vector<std::thread> th;
        for (int i = 0; i < T; ++i) th.emplace_back(work, i);
        for (auto& t : th) t.join();
    }
    if (stale) { delete res; return nullptr; }
    size_t total = 0;
    for (auto& p : parts) total += p.size();
    res->ids.reserve(total + extra.size());
    for (auto& p : parts) res->ids.insert(res->ids.end(), p.begin(), p.end());
    // Archivos nuevos (llegaron por el diario después de ordenar): se meten en su sitio
    if (!extra.empty()) {
        std::sort(extra.begin(), extra.end());
        extra.erase(std::unique(extra.begin(), extra.end()), extra.end());
        std::unordered_set<Id> have;
        std::wstring buf;
        size_t mid = res->ids.size();
        for (Id id : extra) {
            size_t vi = (size_t)(id >> 32);
            if (q.vol >= 0 && (int)vi != q.vol) continue;
            if (Matches(q, vi, (uint32_t)id, buf)) res->ids.push_back(id);
        }
        if (res->ids.size() > mid) {
            // Quitar duplicados (un "nuevo" que ya estaba en el orden)
            std::unordered_set<Id> tail(res->ids.begin() + mid, res->ids.end());
            res->ids.erase(std::remove_if(res->ids.begin(), res->ids.begin() + mid, [&](Id x) { return tail.count(x) > 0; }), res->ids.begin() + mid);
            mid = res->ids.size() - tail.size();
            int key = q.sortKey;
            std::sort(res->ids.begin() + mid, res->ids.end(), [key](Id a, Id b) { return LessBy(key, a, b); });
            std::inplace_merge(res->ids.begin(), res->ids.begin() + mid, res->ids.end(), [key](Id a, Id b) { return LessBy(key, a, b); });
        }
        (void)have;
    }
    if (!q.asc) std::reverse(res->ids.begin(), res->ids.end());
    for (Id id : res->ids) {
        const Rec& e = RecOf(id);
        if (e.flags & RF_DIR) res->nDirs++;
        else { res->nFiles++; res->totalSize += e.size; }
    }
    QueryPerformanceCounter(&c1);
    res->ms = (c1.QuadPart - c0.QuadPart) * 1000.0 / f.QuadPart;
    (void)t0;
    return res;
}

// Hilo de búsqueda: siempre atiende la última consulta pedida
static std::mutex g_qMx;
static Query g_qPending;
static bool g_qHas = false;
static HANDLE g_qEvent = nullptr;

static DWORD WINAPI SearchThread(void*) {
    for (;;) {
        WaitForSingleObject(g_qEvent, INFINITE);
        for (;;) {
            Query q;
            {
                std::lock_guard<std::mutex> g(g_qMx);
                if (!g_qHas) break;
                q = g_qPending;
                g_qHas = false;
            }
            uint64_t seq = g_searchSeq;
            SearchResult* r = RunSearch(q, seq);
            if (r) {
                if (g_searchSeq == seq) PostMessageW(g_hWnd, WM_APP_RESULTS, 0, (LPARAM)r);
                else delete r;
            }
        }
    }
}

static void RequestSearch(const Query& q) {
    {
        std::lock_guard<std::mutex> g(g_qMx);
        g_qPending = q;
        g_qHas = true;
        g_searchSeq++;
    }
    SetEvent(g_qEvent);
}

// ---------------------------------------------------------------------
//  Buscar texto DENTRO de los archivos
// ---------------------------------------------------------------------
struct ContentHit { Id id; std::wstring snippet; uint64_t line; };
struct ContentBatch { uint64_t job; std::vector<ContentHit> hits; size_t done, total; bool finished; uint64_t bytes; };

static std::atomic<uint64_t> g_contentJob{ 0 };

static const wchar_t* kSkipContent[] = { L"exe", L"dll", L"sys", L"jpg", L"jpeg", L"png", L"gif", L"bmp", L"webp", L"mp4", L"mkv", L"avi", L"mov",
                                         L"mp3", L"flac", L"wav", L"ogg", L"zip", L"rar", L"7z", L"gz", L"iso", L"vhd", L"vhdx", L"msi", L"cab",
                                         L"pdb", L"obj", L"lib", L"ico", L"ttf", L"otf", L"woff", L"woff2", L"pak", L"dat", L"bin", L"db", nullptr };

static inline uint8_t FoldA(uint8_t c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static inline uint16_t FoldW(uint16_t c) {
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) return c + 32;
    return c;
}

// Línea alrededor de la coincidencia
static std::wstring Snippet(const uint8_t* buf, size_t n, size_t at, size_t mlen, bool wide) {
    if (wide) {
        const uint16_t* w = (const uint16_t*)buf;
        size_t wn = n / 2, wa = at / 2;
        size_t s = wa, e = wa + mlen / 2;
        while (s > 0 && wa - s < 50 && w[s - 1] != L'\n' && w[s - 1] != L'\r') s--;
        while (e < wn && e - wa < 120 && w[e] != L'\n' && w[e] != L'\r') e++;
        std::wstring r((const wchar_t*)(w + s), e - s);
        for (auto& c : r) if (c < 32) c = L' ';
        return TrimSpaces(r);
    }
    size_t s = at, e = at + mlen;
    while (s > 0 && at - s < 60 && buf[s - 1] != '\n' && buf[s - 1] != '\r') s--;
    while (e < n && e - at < 140 && buf[e] != '\n' && buf[e] != '\r') e++;
    while (s < at && (buf[s] & 0xC0) == 0x80) s++;   // no empezar a mitad de un carácter UTF-8
    std::string part((const char*)buf + s, e - s);
    int wl = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, part.data(), (int)part.size(), nullptr, 0);
    UINT cp = wl > 0 ? CP_UTF8 : CP_ACP;
    if (wl <= 0) wl = MultiByteToWideChar(cp, 0, part.data(), (int)part.size(), nullptr, 0);
    std::wstring r(std::max(0, wl), L'\0');
    if (wl > 0) MultiByteToWideChar(cp, cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0, part.data(), (int)part.size(), &r[0], wl);
    for (auto& c : r) if (c < 32) c = L' ';
    return TrimSpaces(r);
}

// Busca en un archivo; true si lo encuentra (con la línea y el trozo de texto)
static bool SearchInFile(const std::wstring& path, const std::string& n8, const std::u16string& n16, bool matchCase, std::atomic<uint64_t>& bytes,
                         uint64_t job, std::wstring& snip, uint64_t& lineNo) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    const size_t BS = 1 << 20;
    const size_t keep = std::max(n8.size(), n16.size() * 2) + 256;
    std::vector<uint8_t> buf(BS + keep + 8);
    size_t have = 0, start = 0;
    uint64_t lines8 = 1, lines16 = 1;
    bool found = false;
    for (;;) {
        if (g_contentJob != job) break;
        DWORD r = 0;
        if (!ReadFile(f, buf.data() + have, (DWORD)BS, &r, nullptr)) r = 0;
        bytes += r;
        size_t n = have + r;
        if (n == 0) break;
        bool last = r == 0;
        // Se prueban las posiciones [start, scanEnd); lo de después se repite en el siguiente bloque
        size_t scanEnd = last ? n : (n > keep ? n - keep : 0);
        // Coincidencia en UTF-8/ANSI
        size_t m = n8.size();
        if (m && n >= m) {
            uint8_t c0 = matchCase ? (uint8_t)n8[0] : FoldA((uint8_t)n8[0]);
            for (size_t i = start; i + m <= n && i < scanEnd; ++i) {
                if (buf[i] == '\n') lines8++;
                uint8_t c = matchCase ? buf[i] : FoldA(buf[i]);
                if (c != c0) continue;
                size_t k = 1;
                if (matchCase) { if (!memcmp(buf.data() + i + 1, n8.data() + 1, m - 1)) k = m; }
                else while (k < m && FoldA(buf[i + k]) == (uint8_t)n8[k]) k++;
                if (k == m) { snip = Snippet(buf.data(), n, i, m, false); lineNo = lines8; found = true; break; }
            }
        }
        // Coincidencia en UTF-16 (archivos de Windows "Unicode")
        size_t m2 = n16.size();
        if (!found && m2 && n >= m2 * 2) {
            const uint16_t* w = (const uint16_t*)buf.data();
            size_t wn = n / 2, wEnd = last ? wn : (scanEnd / 2);
            uint16_t c0 = matchCase ? n16[0] : FoldW(n16[0]);
            for (size_t i = (start + 1) / 2; i + m2 <= wn && i < wEnd; ++i) {
                if (w[i] == L'\n') lines16++;
                uint16_t c = matchCase ? w[i] : FoldW(w[i]);
                if (c != c0) continue;
                size_t k = 1;
                while (k < m2 && (matchCase ? w[i + k] : FoldW(w[i + k])) == (matchCase ? n16[k] : FoldW(n16[k]))) k++;
                if (k == m2) { snip = Snippet(buf.data(), n, i * 2, m2 * 2, true); lineNo = lines16; found = true; break; }
            }
        }
        if (found || last) break;
        // Guardar el final del bloque (por si la palabra quedó partida)
        size_t from = scanEnd & ~(size_t)1;   // alineado para UTF-16
        size_t tail = n - from;
        memmove(buf.data(), buf.data() + from, tail);
        have = tail;
        start = scanEnd - from;
    }
    CloseHandle(f);
    return found;
}

struct ContentJob {
    uint64_t job;
    std::vector<Id> ids;
    std::wstring text;
    bool matchCase;
    uint64_t maxSize;
    bool skipBinary;
};

static DWORD WINAPI ContentThread(void* p) {
    std::unique_ptr<ContentJob> j((ContentJob*)p);
    std::string n8 = WToUtf8(j->text);
    std::u16string n16(j->text.begin(), j->text.end());
    if (!j->matchCase) {
        for (auto& c : n8) c = (char)FoldA((uint8_t)c);
        for (auto& c : n16) c = (char16_t)FoldW((uint16_t)c);
    }
    std::atomic<uint64_t> bytes{ 0 };
    std::atomic<size_t> next{ 0 }, done{ 0 };
    std::mutex outMx;
    std::vector<ContentHit> pending;
    ULONGLONG lastPost = GetTickCount64();
    auto flush = [&](bool fin) {
        auto* b = new ContentBatch();
        b->job = j->job;
        b->done = done;
        b->total = j->ids.size();
        b->finished = fin;
        b->bytes = bytes;
        b->hits.swap(pending);
        PostMessageW(g_hWnd, WM_APP_CONTENT, 0, (LPARAM)b);
        lastPost = GetTickCount64();
    };
    int T = std::max(2, std::min(8, (int)std::thread::hardware_concurrency()));
    std::vector<std::thread> th;
    for (int t = 0; t < T; ++t)
        th.emplace_back([&]() {
            for (;;) {
                size_t i = next++;
                if (i >= j->ids.size() || g_contentJob != j->job) return;
                Id id = j->ids[i];
                std::wstring path;
                bool skip = false;
                {
                    RLock l;
                    Volume& v = VolOf(id);
                    const Rec& e = RecOf(id);
                    if (!(e.flags & RF_VALID) || (e.flags & RF_DIR) || e.size == 0 || e.size > j->maxSize) skip = true;
                    else {
                        if (j->skipBinary) {
                            size_t el;
                            const wchar_t* ex = ExtOf(&v.lnames[e.nameOff], e.nameLen, el);
                            if (ex && ExtIn(ex, el, kSkipContent)) skip = true;
                        }
                        if (!skip) path = FullPathOf(id);
                    }
                }
                std::wstring snip;
                uint64_t line = 0;
                if (!skip && SearchInFile(path, n8, n16, j->matchCase, bytes, j->job, snip, line)) {
                    std::lock_guard<std::mutex> g(outMx);
                    pending.push_back({ id, snip, line });
                }
                done++;
                std::lock_guard<std::mutex> g(outMx);
                if (GetTickCount64() - lastPost > 200) flush(false);
            }
        });
    for (auto& t : th) t.join();
    if (g_contentJob == j->job) flush(true);
    return 0;
}
