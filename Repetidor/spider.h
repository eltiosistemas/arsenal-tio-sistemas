// =====================================================================
//  spider.h - Rastreador (spidering) que descubre la estructura de una web
//  - Empieza en una URL, lee robots.txt y sitemap.xml y sigue los enlaces
//    (href, src, action, srcset, meta refresh, data-*) y, si se pide,
//    las rutas que aparecen dentro del JavaScript.
//  - Solo hace GET: nunca envía formularios (solo los apunta con sus campos).
//  - No visita enlaces de cerrar sesión ni descarga imágenes/vídeos/fuentes.
//  - Varias peticiones a la vez (hilos), con pausa opcional entre peticiones.
// =====================================================================
#pragma once
#include "sitemap.h"
#include <condition_variable>

enum { WM_APP_SPIDER = WM_APP + 23 };

struct SpiderOpts {
    std::wstring start;
    int maxDepth = 5, maxPages = 500, threads = 4, delayMs = 0;
    bool subdomains = false, robots = true, jsPaths = true;
    std::string cookie;
};
struct SpJob { std::wstring url; int depth; int kind; };   // kind: 0 página, 2 sitemap

struct Spider {
    std::mutex m;
    std::condition_variable cv;
    std::deque<SpJob> q;
    std::set<std::string> seen;
    std::vector<std::string> disallow;
    int busy = 0;
    std::atomic<bool> running{ false };
    std::atomic<int> done{ 0 }, errors{ 0 }, queued{ 0 }, external{ 0 }, skipped{ 0 }, found{ 0 };
    SpiderOpts o;
    std::wstring host, base;
    std::thread sup;
    double t0 = 0, t1 = 0;
    std::atomic<SOCKET> slots[16];
};
static Spider g_sp;
static std::atomic<bool> g_spCancel{ false };

// ---------- URLs ----------
static std::wstring SpRemoveDots(const std::wstring& path) {
    std::vector<std::wstring> out;
    size_t p = 0;
    bool lead = !path.empty() && path[0] == L'/', trail = false;
    while (p <= path.size()) {
        size_t e = path.find(L'/', p);
        if (e == std::wstring::npos) e = path.size();
        std::wstring seg = path.substr(p, e - p);
        trail = false;
        if (seg == L"..") { if (!out.empty()) out.pop_back(); trail = true; }
        else if (seg == L".") trail = true;
        else if (!seg.empty()) out.push_back(seg);
        else if (e == path.size()) trail = true;
        p = e + 1;
    }
    std::wstring r = lead ? L"/" : L"";
    for (size_t i = 0; i < out.size(); ++i) { if (i) r += L"/"; r += out[i]; }
    if (trail && !out.empty()) r += L"/";
    return r.empty() ? L"/" : r;
}

static std::wstring SpResolve(const std::wstring& base, std::wstring ref) {
    std::wstring t;
    for (wchar_t c : ref) if (c != L'\r' && c != L'\n' && c != L'\t') t += c;
    ref = TrimSpaces(t);
    size_t hash = ref.find(L'#');
    if (hash != std::wstring::npos) ref.resize(hash);
    if (ref.empty()) return L"";
    size_t colon = ref.find(L':'), sl = ref.find_first_of(L"/?");
    std::wstring abs;
    if (colon != std::wstring::npos && (sl == std::wstring::npos || colon < sl)) {
        std::wstring sch = Lower(ref.substr(0, colon));
        if (sch != L"http" && sch != L"https") return L"";   // mailto:, javascript:, data:, tel:...
        abs = ref;
    } else {
        size_t se = base.find(L"://");
        if (se == std::wstring::npos) return L"";
        size_t ps = base.find(L'/', se + 3);
        std::wstring origin = base.substr(0, ps), bpath = ps == std::wstring::npos ? L"/" : base.substr(ps);
        size_t bq = bpath.find(L'?');
        if (bq != std::wstring::npos) bpath.resize(bq);
        if (ref.compare(0, 2, L"//") == 0) abs = base.substr(0, se + 1) + ref;
        else if (ref[0] == L'/') abs = origin + ref;
        else if (ref[0] == L'?') abs = origin + bpath + ref;
        else abs = origin + bpath.substr(0, bpath.rfind(L'/') + 1) + ref;
    }
    // Normaliza la ruta (quita . y ..)
    size_t se = abs.find(L"://");
    size_t ps = abs.find(L'/', se + 3);
    if (ps == std::wstring::npos) return abs + L"/";
    size_t qs = abs.find(L'?', ps);
    std::wstring path = abs.substr(ps, qs == std::wstring::npos ? std::wstring::npos : qs - ps);
    return abs.substr(0, ps) + SpRemoveDots(path) + (qs == std::wstring::npos ? L"" : abs.substr(qs));
}

static std::string SpEntities(std::string s) {
    if (s.find('&') == std::string::npos) return s;
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            size_t e = s.find(';', i);
            if (e != std::string::npos && e - i < 10) {
                std::string ent = s.substr(i + 1, e - i - 1);
                long cp = -1;
                if (ent == "amp") cp = '&'; else if (ent == "quot") cp = '"'; else if (ent == "apos") cp = '\''; else if (ent == "lt") cp = '<'; else if (ent == "gt") cp = '>';
                else if (!ent.empty() && ent[0] == '#') cp = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')) ? strtol(ent.c_str() + 2, nullptr, 16) : strtol(ent.c_str() + 1, nullptr, 10);
                if (cp > 0 && cp < 128) { o += (char)cp; i = e; continue; }
            }
        }
        o += s[i];
    }
    return o;
}

static bool SpBinaryExt(const std::string& path) {
    std::string p = LowerA(path.substr(0, path.find('?')));
    size_t dot = p.rfind('.'), sl = p.rfind('/');
    if (dot == std::string::npos || (sl != std::string::npos && dot < sl)) return false;
    static const std::set<std::string> ext = { "png", "jpg", "jpeg", "gif", "webp", "avif", "bmp", "ico", "svg", "tif", "tiff", "woff", "woff2", "ttf", "otf", "eot",
                                               "mp4", "webm", "avi", "mov", "mkv", "mp3", "ogg", "wav", "flac", "m4a", "pdf", "zip", "rar", "7z", "gz", "tar", "exe",
                                               "msi", "dmg", "iso", "apk", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "bin", "dll", "map" };
    return ext.count(p.substr(dot + 1)) != 0;
}
static bool SpLogoutLike(const std::string& path) {
    std::string p = LowerA(path);
    for (const char* w : { "logout", "log-out", "log_out", "logoff", "signout", "sign-out", "sign_out", "cerrar-sesion", "cerrarsesion", "/salir" })
        if (p.find(w) != std::string::npos) return true;
    return false;
}

// Clave para no repetir: host + ruta + NOMBRES de parámetros (no sus valores)
static std::string SpKey(const Url& u) {
    std::string path = u.path, q;
    size_t qs = path.find('?');
    if (qs != std::string::npos) { q = path.substr(qs + 1); path.resize(qs); }
    std::vector<std::string> names;
    size_t a = 0;
    while (!q.empty() && a <= q.size()) {
        size_t e = q.find('&', a);
        if (e == std::string::npos) e = q.size();
        names.push_back(q.substr(a, q.find('=', a) < e ? q.find('=', a) - a : e - a));
        a = e + 1;
    }
    std::sort(names.begin(), names.end());
    std::string k = (u.https ? "s:" : "h:") + WToUtf8(Lower(u.host)) + ":" + std::to_string(u.port) + path;
    if (!names.empty()) { k += "?"; for (auto& n : names) k += n + "&"; }
    return k;
}

static bool SpInScope(const Url& u) {
    std::wstring h = Lower(u.host);
    if (h == g_sp.host) return true;
    if (g_sp.o.subdomains && h.size() > g_sp.base.size() && h.compare(h.size() - g_sp.base.size() - 1, std::wstring::npos, L"." + g_sp.base) == 0) return true;
    return h == g_sp.base;
}

static void SpEnqueue(const std::wstring& absUrl, int depth, int kind, int flags, const std::set<std::wstring>* params = nullptr, const std::wstring& method = L"") {
    if (absUrl.empty()) return;
    Url u = ParseUrl(absUrl);
    if (!u.ok) return;
    if (!SpInScope(u)) { g_sp.external++; return; }
    g_sp.found++;
    std::string path = u.path.substr(0, u.path.find('?'));
    // ¿Se descarga?
    std::wstring note;
    int add = flags | MAP_LINK;
    bool fetch = true;
    if (SpBinaryExt(u.path)) { fetch = false; add |= MAP_STATIC; }
    else if (SpLogoutLike(u.path)) { fetch = false; add |= MAP_SKIP; note = L"Parece cerrar sesión: no se visita"; }
    else if (depth > g_sp.o.maxDepth) { fetch = false; add |= MAP_SKIP; note = L"Más profundo que el límite"; }
    else if (g_sp.o.robots) {
        for (auto& d : g_sp.disallow) if (!d.empty() && path.compare(0, d.size(), d) == 0) { fetch = false; add |= MAP_SKIP | MAP_ROBOTS; note = L"Prohibido en robots.txt (Respetar robots.txt)"; break; }
    }
    if (fetch) {
        std::lock_guard<std::mutex> lk(g_sp.m);
        if (!g_sp.seen.insert(SpKey(u)).second) fetch = false;
        else if (g_sp.done + g_sp.queued >= g_sp.o.maxPages) { fetch = false; add |= MAP_SKIP; note = L"Límite de páginas alcanzado"; }
        else { g_sp.q.push_back({ absUrl, depth, kind }); g_sp.queued++; g_sp.cv.notify_one(); }
    }
    if (!fetch && note.empty() && !(add & MAP_STATIC)) add &= ~0;   // ya visto: solo suma parámetros/orígenes
    MapAdd(u.https, u.host, u.port, u.path, method, 0, L"", 0, add, nullptr, params, note);
}

// ---------- extracción de enlaces ----------
static void SpFromJs(const std::string& js, const std::wstring& pageUrl, int depth) {
    if (!g_sp.o.jsPaths) return;
    int count = 0;
    for (size_t i = 0; i < js.size() && count < 2000; ++i) {
        char qc = js[i];
        if (qc != '"' && qc != '\'' && qc != '`') continue;
        size_t j = i + 1;
        while (j < js.size() && js[j] != qc && js[j] != '\n' && j - i < 400) { if (js[j] == '\\') ++j; ++j; }
        if (j >= js.size() || js[j] != qc) { i = j; continue; }
        std::string s = js.substr(i + 1, j - i - 1);
        i = j;
        if (s.size() < 2) continue;
        bool absu = s.compare(0, 7, "http://") == 0 || s.compare(0, 8, "https://") == 0;
        if (!absu && !(s[0] == '/' && s[1] != '/' && s[1] != '*' && (isalnum((unsigned char)s[1]) || s[1] == '_' || s[1] == '-' || s[1] == '.'))) continue;
        if (s.find_first_of(" <>{}()\\*$[]|^\"'`,;") != std::string::npos) continue;
        count++;
        SpEnqueue(SpResolve(pageUrl, Utf8ToW(s)), depth, 0, MAP_JS);
    }
}

static void SpFromHtml(const std::string& html, const std::wstring& pageUrl, int depth) {
    std::wstring base = pageUrl;
    bool inForm = false;
    std::wstring formAction, formMethod;
    std::set<std::wstring> formParams;
    auto link = [&](const std::string& v, int flags = 0) { SpEnqueue(SpResolve(base, Utf8ToW(SpEntities(v))), depth + 1, 0, flags); };
    size_t i = 0, n = html.size();
    while (i < n) {
        size_t lt = html.find('<', i);
        if (lt == std::string::npos) break;
        if (html.compare(lt, 4, "<!--") == 0) { size_t e = html.find("-->", lt); i = e == std::string::npos ? n : e + 3; continue; }
        size_t p = lt + 1;
        bool closing = p < n && html[p] == '/';
        if (closing) ++p;
        size_t ns = p;
        while (p < n && (isalnum((unsigned char)html[p]) || html[p] == '-')) ++p;
        std::string tag = LowerA(html.substr(ns, p - ns));
        if (tag.empty()) { i = lt + 1; continue; }
        // atributos
        std::map<std::string, std::string> at;
        while (p < n && html[p] != '>') {
            while (p < n && (isspace((unsigned char)html[p]) || html[p] == '/')) ++p;
            size_t an = p;
            while (p < n && !isspace((unsigned char)html[p]) && html[p] != '=' && html[p] != '>' && html[p] != '/') ++p;
            std::string name = LowerA(html.substr(an, p - an));
            while (p < n && isspace((unsigned char)html[p])) ++p;
            std::string val;
            if (p < n && html[p] == '=') {
                ++p;
                while (p < n && isspace((unsigned char)html[p])) ++p;
                if (p < n && (html[p] == '"' || html[p] == '\'')) {
                    char qc = html[p];
                    size_t e = html.find(qc, p + 1);
                    if (e == std::string::npos) e = n;
                    val = html.substr(p + 1, e - p - 1);
                    p = e + 1;
                } else {
                    size_t vs = p;
                    while (p < n && !isspace((unsigned char)html[p]) && html[p] != '>') ++p;
                    val = html.substr(vs, p - vs);
                }
            }
            if (!name.empty() && !at.count(name)) at[name] = val;
            if (name.empty() && p < n && html[p] != '>') ++p;
        }
        i = p + 1;
        if (closing) {
            if (tag == "form" && inForm) {
                inForm = false;
                SpEnqueue(SpResolve(base, formAction.empty() ? pageUrl : formAction), depth + 1, 0, MAP_FORM, &formParams, formMethod);
            }
            continue;
        }
        auto get = [&](const char* k) -> std::string { auto f = at.find(k); return f == at.end() ? std::string() : f->second; };
        if (tag == "script" || tag == "style") {
            std::string src = get("src");
            if (!src.empty()) link(src);
            size_t e = html.find(tag == "script" ? "</script" : "</style", i);
            if (e == std::string::npos) e = n;
            if (tag == "script" && src.empty()) SpFromJs(html.substr(i, e - i), base, depth + 1);
            if (tag == "style") {   // url(...)
                std::string css = html.substr(i, e - i);
                for (size_t u = css.find("url("); u != std::string::npos; u = css.find("url(", u + 4)) {
                    size_t ce = css.find(')', u);
                    if (ce == std::string::npos) break;
                    std::string v = TrimA(css.substr(u + 4, ce - u - 4));
                    if (!v.empty() && (v[0] == '"' || v[0] == '\'')) v = v.substr(1, v.size() - 2);
                    link(v);
                }
            }
            i = e;
            continue;
        }
        if (tag == "base") { std::string h = get("href"); if (!h.empty()) { std::wstring b2 = SpResolve(pageUrl, Utf8ToW(SpEntities(h))); if (!b2.empty()) base = b2; } }
        for (const char* k : { "href", "src", "data-src", "data-href", "data-url", "poster", "formaction", "background", "data-original" }) {
            std::string v = get(k);
            if (!v.empty() && !(tag == "base" && !strcmp(k, "href"))) link(v);
        }
        std::string srcset = get("srcset");
        if (!srcset.empty()) {
            size_t a = 0;
            while (a < srcset.size()) {
                size_t e = srcset.find(',', a);
                if (e == std::string::npos) e = srcset.size();
                std::string part = TrimA(srcset.substr(a, e - a));
                link(part.substr(0, part.find(' ')));
                a = e + 1;
            }
        }
        if (tag == "meta" && LowerA(get("http-equiv")) == "refresh") {
            std::string c = get("content");
            size_t u = LowerA(c).find("url=");
            if (u != std::string::npos) { std::string v = TrimA(c.substr(u + 4)); if (!v.empty() && (v[0] == '\'' || v[0] == '"')) v = v.substr(1, v.size() - 2); link(v); }
        }
        if (tag == "form") {
            inForm = true;
            formAction = Utf8ToW(SpEntities(get("action")));
            std::string m = get("method");
            formMethod = m.empty() ? L"GET" : Utf8ToW(LowerA(m) == "post" ? std::string("POST") : std::string("GET"));
            formParams.clear();
        }
        if (inForm && (tag == "input" || tag == "select" || tag == "textarea" || tag == "button")) {
            std::string nm = get("name");
            if (!nm.empty() && nm.size() < 80) formParams.insert(Utf8ToW(SpEntities(nm)));
        }
    }
    if (inForm) SpEnqueue(SpResolve(base, formAction.empty() ? pageUrl : formAction), depth + 1, 0, MAP_FORM, &formParams, formMethod);
}

static void SpFromSitemap(const std::string& xml, const std::wstring& pageUrl, int depth) {
    bool index = xml.find("<sitemapindex") != std::string::npos;
    int count = 0;
    for (size_t p = xml.find("<loc>"); p != std::string::npos && count < 5000; p = xml.find("<loc>", p + 5)) {
        size_t e = xml.find("</loc>", p);
        if (e == std::string::npos) break;
        std::string v = TrimA(SpEntities(xml.substr(p + 5, e - p - 5)));
        if (v.compare(0, 9, "<![CDATA[") == 0) v = v.substr(9, v.size() - 12);
        SpEnqueue(SpResolve(pageUrl, Utf8ToW(v)), index ? depth : 1, index ? 2 : 0, MAP_SITEMAPX);
        count++;
    }
}

// ---------- descarga ----------
static std::shared_ptr<HttpResult> SpGet(const Url& u, std::string& req) {
    req = "GET " + u.path + " HTTP/1.1\r\nHost: " + WToUtf8(HostHeader(u)) + "\r\nUser-Agent: " + kUA +
          "\r\nAccept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8\r\nAccept-Encoding: gzip, deflate\r\nAccept-Language: es-ES,es;q=0.9\r\n";
    if (!g_sp.o.cookie.empty()) req += "Cookie: " + g_sp.o.cookie + "\r\n";
    req += "Connection: close\r\n\r\n";
    ReqSpec q;
    q.host = u.host;
    q.port = u.port;
    q.https = u.https;
    q.ignoreCert = true;
    q.raw = req;
    q.method = "GET";
    auto r = std::make_shared<HttpResult>();
    Exchange(q, *r);
    return r;
}

static void SpFetch(const SpJob& job) {
    Url u = ParseUrl(job.url);
    if (!u.ok) return;
    std::string req;
    auto r = SpGet(u, req);
    g_sp.done++;
    if (!r->ok) g_sp.errors++;
    if (r->body.size() > (2u << 20)) r->body.resize(2u << 20);
    if (r->raw.size() > (2u << 20)) r->raw.resize(2u << 20);
    auto ex = std::make_shared<MapEx>();
    ex->req = req; ex->host = u.host; ex->port = u.port; ex->https = u.https; ex->res = r;
    std::string ct = LowerA(r->Header("Content-Type"));
    MapAdd(u.https, u.host, u.port, u.path, L"GET", r->ok ? r->status : -1, Utf8ToW(ct), r->body.size(), MAP_SPIDER | (job.kind == 2 ? MAP_SITEMAPX : 0), ex,
           nullptr, r->ok ? L"" : r->err);
    if (!r->ok || g_spCancel) return;
    if (r->status >= 300 && r->status < 400) {
        std::string loc = r->Header("Location");
        if (!loc.empty()) SpEnqueue(SpResolve(job.url, Utf8ToW(loc)), job.depth, 0, 0);
        return;
    }
    const std::string& b = r->body;
    if (b.empty()) return;
    std::string pl = LowerA(u.path.substr(0, u.path.find('?')));
    bool xml = ct.find("xml") != std::string::npos || (pl.size() > 4 && pl.compare(pl.size() - 4, 4, ".xml") == 0);
    if (job.kind == 2 || (xml && (b.find("<urlset") != std::string::npos || b.find("<sitemapindex") != std::string::npos))) SpFromSitemap(b, job.url, job.depth);
    else if (ct.find("html") != std::string::npos || (ct.empty() && b.find('<') != std::string::npos)) SpFromHtml(b, job.url, job.depth);
    else if (ct.find("javascript") != std::string::npos || ct.find("ecmascript") != std::string::npos || (pl.size() > 3 && pl.compare(pl.size() - 3, 3, ".js") == 0)) SpFromJs(b, job.url, job.depth);
    else if (ct.find("css") != std::string::npos) {
        for (size_t p = b.find("url("); p != std::string::npos; p = b.find("url(", p + 4)) {
            size_t ce = b.find(')', p);
            if (ce == std::string::npos) break;
            std::string v = TrimA(b.substr(p + 4, ce - p - 4));
            if (!v.empty() && (v[0] == '"' || v[0] == '\'')) v = v.substr(1, v.size() - 2);
            SpEnqueue(SpResolve(job.url, Utf8ToW(v)), job.depth + 1, 0, 0);
        }
    } else if (ct.find("json") != std::string::npos) SpFromJs(b, job.url, job.depth);
}

static void SpWorker(int idx) {
    t_cancel = &g_spCancel;
    t_slot = &g_sp.slots[idx];
    for (;;) {
        SpJob job;
        {
            std::unique_lock<std::mutex> lk(g_sp.m);
            g_sp.cv.wait(lk, [] { return g_spCancel || !g_sp.q.empty() || g_sp.busy == 0; });
            if (g_spCancel || (g_sp.q.empty() && g_sp.busy == 0)) { g_sp.cv.notify_all(); return; }
            job = g_sp.q.front();
            g_sp.q.pop_front();
            g_sp.busy++;
        }
        SpFetch(job);
        {
            std::lock_guard<std::mutex> lk(g_sp.m);
            g_sp.busy--;
            g_sp.queued--;
            g_sp.cv.notify_all();
        }
        if (g_sp.o.delayMs > 0) for (int w = 0; w < g_sp.o.delayMs && !g_spCancel; w += 50) Sleep(50);
    }
}

static void SpSupervisor() {
    t_cancel = &g_spCancel;
    t_slot = &g_sp.slots[15];
    Url su = ParseUrl(g_sp.o.start);
    std::wstring origin = MapOrigin(su.https, su.host, su.port);
    // 1) robots.txt (antes de nada, para poder respetarlo)
    {
        Url ru = ParseUrl(origin + L"/robots.txt");
        std::string req;
        auto r = SpGet(ru, req);
        g_sp.done++;
        auto ex = std::make_shared<MapEx>();
        ex->req = req; ex->host = ru.host; ex->port = ru.port; ex->https = ru.https; ex->res = r;
        MapAdd(ru.https, ru.host, ru.port, "/robots.txt", L"GET", r->ok ? r->status : -1, Utf8ToW(r->Header("Content-Type")), r->body.size(), MAP_SPIDER | MAP_ROBOTS, ex);
        { std::lock_guard<std::mutex> lk(g_sp.m); g_sp.seen.insert(SpKey(ru)); }
        if (r->ok && r->status == 200 && r->body.find('<') == std::string::npos) {
            std::vector<std::string> paths, maps;
            bool forUs = true;
            size_t p = 0;
            const std::string& b = r->body;
            while (p < b.size()) {
                size_t e = b.find('\n', p);
                if (e == std::string::npos) e = b.size();
                std::string l = TrimA(b.substr(p, e - p));
                p = e + 1;
                size_t hc = l.find('#');
                if (hc != std::string::npos) l = TrimA(l.substr(0, hc));
                size_t c = l.find(':');
                if (c == std::string::npos) continue;
                std::string k = LowerA(TrimA(l.substr(0, c))), v = TrimA(l.substr(c + 1));
                if (k == "user-agent") forUs = v == "*";
                else if ((k == "disallow" || k == "allow") && !v.empty()) {
                    std::string clean = v.substr(0, v.find_first_of("*$"));
                    if (clean.empty()) clean = "/";
                    if (k == "disallow" && forUs) g_sp.disallow.push_back(clean);
                    paths.push_back(clean);
                } else if (k == "sitemap") maps.push_back(v);
            }
            for (auto& pth : paths) {
                Url pu = ParseUrl(origin + Utf8ToW(pth));
                bool blocked = false;
                for (auto& d : g_sp.disallow) if (pth.compare(0, d.size(), d) == 0) blocked = true;
                if (g_sp.o.robots && blocked) MapAdd(pu.https, pu.host, pu.port, pu.path, L"", 0, L"", 0, MAP_ROBOTS | MAP_SKIP, nullptr, nullptr, L"Prohibido en robots.txt");
                else SpEnqueue(origin + Utf8ToW(pth), 1, 0, MAP_ROBOTS);
            }
            for (auto& m : maps) SpEnqueue(SpResolve(origin + L"/", Utf8ToW(m)), 1, 2, MAP_SITEMAPX);
        }
    }
    // 2) la página inicial y sitemap.xml
    SpEnqueue(g_sp.o.start, 0, 0, 0);
    SpEnqueue(origin + L"/sitemap.xml", 1, 2, MAP_SITEMAPX);
    // 3) hilos
    std::vector<std::thread> th;
    int n = std::max(1, std::min(12, g_sp.o.threads));
    for (int i = 0; i < n; ++i) th.emplace_back(SpWorker, i);
    for (auto& t : th) t.join();
    g_sp.t1 = NowMs();
    g_sp.running = false;
    if (g_hWnd) PostMessageW(g_hWnd, WM_APP_SPIDER, 1, 0);
}

static bool SpiderStart(const SpiderOpts& o, std::wstring& err) {
    if (g_sp.running) { err = L"El spider ya está en marcha"; return false; }
    if (g_sp.sup.joinable()) g_sp.sup.join();
    Url u = ParseUrl(o.start);
    if (!u.ok) { err = L"URL no válida (ej.: https://ejemplo.com/)"; return false; }
    g_sp.o = o;
    g_sp.o.start = MapOrigin(u.https, u.host, u.port) + Utf8ToW(u.path);
    g_sp.host = Lower(u.host);
    g_sp.base = g_sp.host.compare(0, 4, L"www.") == 0 ? g_sp.host.substr(4) : g_sp.host;
    {
        std::lock_guard<std::mutex> lk(g_sp.m);
        g_sp.q.clear();
        g_sp.seen.clear();
        g_sp.disallow.clear();
        g_sp.busy = 0;
    }
    g_sp.done = g_sp.errors = g_sp.queued = g_sp.external = g_sp.skipped = g_sp.found = 0;
    for (auto& s : g_sp.slots) s = INVALID_SOCKET;
    g_spCancel = false;
    g_sp.running = true;
    g_sp.t0 = NowMs();
    g_sp.t1 = 0;
    g_sp.sup = std::thread(SpSupervisor);
    return true;
}

static void SpiderStop() {
    if (!g_sp.running) return;
    g_spCancel = true;
    g_sp.cv.notify_all();
    for (auto& s : g_sp.slots) { SOCKET k = s; if (k != INVALID_SOCKET) shutdown(k, SD_BOTH); }
}
