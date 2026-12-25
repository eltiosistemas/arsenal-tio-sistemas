// =====================================================================
//  sitemap.h - Mapa del sitio: árbol origen -> carpetas -> archivos
//  Lo alimentan el proxy (lo que navegas) y el spider (lo que descubre).
// =====================================================================
#pragma once
#include "red.h"
#include <mutex>

enum {
    MAP_PROXY = 1,      // visto navegando
    MAP_SPIDER = 2,     // descargado por el spider
    MAP_ROBOTS = 4,     // aparece en robots.txt
    MAP_SITEMAPX = 8,   // aparece en sitemap.xml
    MAP_JS = 16,        // ruta encontrada dentro de JavaScript
    MAP_FORM = 32,      // destino de un formulario
    MAP_LINK = 64,      // enlazado (aún sin descargar)
    MAP_STATIC = 128,   // imagen/fuente/vídeo: no se descarga
    MAP_SKIP = 256,     // no se descargó (robots, logout, límite)
};

struct MapEx {           // última petición/respuesta de ese nodo
    std::string req;
    std::wstring host;
    int port = 0;
    bool https = false;
    std::shared_ptr<HttpResult> res;
};

struct MapNode {
    std::wstring name, url;
    int parent = -1, depth = 0;
    std::vector<int> kids;
    int status = 0;                  // 0 = sin descargar, -1 = error de conexión
    std::wstring mime, note;
    size_t size = 0;
    std::set<std::wstring> methods, params;
    int flags = 0;
    bool fetched = false;
    std::shared_ptr<MapEx> ex;
    // ventana
    HTREEITEM ti = nullptr;
    bool collapsed = false;
    float x = 0, y = 0, a0 = 0, a1 = 0;
    int leaves = 0;
    bool vis = false;
};

static std::recursive_mutex g_mapMx;
static std::vector<MapNode> g_map;
static std::vector<int> g_mapRoots;
static std::atomic<int> g_mapVer{ 0 }, g_mapGen{ 0 };   // Ver: cambia el contenido; Gen: se vació

static std::wstring MapOrigin(bool https, const std::wstring& host, int port) {
    bool def = (https && port == 443) || (!https && port == 80);
    return std::wstring(https ? L"https://" : L"http://") + Lower(host) + (def ? L"" : L":" + std::to_wstring(port));
}

static int MapChild(int parent, const std::wstring& name, const std::wstring& url) {
    std::vector<int>& kids = parent < 0 ? g_mapRoots : g_map[parent].kids;
    auto it = std::lower_bound(kids.begin(), kids.end(), name, [](int a, const std::wstring& n) { return _wcsicmp(g_map[a].name.c_str(), n.c_str()) < 0; });
    if (it != kids.end() && g_map[*it].name == name) return *it;
    // nombres que solo difieren en mayúsculas: buscar exacto alrededor
    for (auto j = it; j != kids.end() && !_wcsicmp(g_map[*j].name.c_str(), name.c_str()); ++j) if (g_map[*j].name == name) return *j;
    MapNode n;
    n.name = name;
    n.url = url;
    n.parent = parent;
    n.depth = parent < 0 ? 0 : g_map[parent].depth + 1;
    int idx = (int)g_map.size();
    g_map.push_back(std::move(n));
    std::vector<int>& kids2 = parent < 0 ? g_mapRoots : g_map[parent].kids;   // (la referencia anterior pudo invalidarse)
    auto pos = std::lower_bound(kids2.begin(), kids2.end(), name, [](int a, const std::wstring& nm) { return _wcsicmp(g_map[a].name.c_str(), nm.c_str()) < 0; });
    kids2.insert(pos, idx);
    return idx;
}

// Añade (o actualiza) una URL. status > 0 o -1 = se intentó descargar.
static int MapAdd(bool https, const std::wstring& host, int port, const std::string& pathQ, const std::wstring& method, int status,
                  const std::wstring& mime, size_t size, int flags, const std::shared_ptr<MapEx>& ex, const std::set<std::wstring>* extraParams = nullptr,
                  const std::wstring& note = L"") {
    std::lock_guard<std::recursive_mutex> lk(g_mapMx);
    std::wstring origin = MapOrigin(https, host, port);
    int cur = MapChild(-1, origin, origin + L"/");
    std::string path = pathQ, query;
    size_t q = path.find('?');
    if (q != std::string::npos) { query = path.substr(q + 1); path.resize(q); }
    std::wstring url = origin;
    size_t p = 0;
    while (p < path.size()) {
        size_t e = path.find('/', p);
        if (e == std::string::npos) e = path.size();
        if (e > p) {
            std::wstring seg = Utf8ToW(path.substr(p, e - p));
            url += L"/" + seg;
            bool dir = e < path.size();
            cur = MapChild(cur, seg, url + (dir ? L"/" : L""));
            if (dir && g_map[cur].url.back() != L'/') g_map[cur].url += L"/";
        }
        p = e + 1;
    }
    MapNode& n = g_map[cur];
    if (status != 0) {
        if (status > 0 || !n.fetched) { n.status = status; n.mime = mime; n.size = size; }
        n.fetched = status > 0 || n.fetched;
        if (ex) n.ex = ex;
        if (!note.empty()) n.note = note;
    } else if (!note.empty() && n.note.empty()) n.note = note;
    if (!method.empty()) n.methods.insert(method);
    n.flags |= flags;
    if (!query.empty()) {
        size_t a = 0;
        while (a <= query.size()) {
            size_t e = query.find('&', a);
            if (e == std::string::npos) e = query.size();
            std::string kv = query.substr(a, e - a);
            std::string k = kv.substr(0, kv.find('='));
            if (!k.empty() && k.size() < 80) n.params.insert(Utf8ToW(k));
            a = e + 1;
        }
    }
    if (extraParams) for (auto& x : *extraParams) n.params.insert(x);
    g_mapVer++;
    return cur;
}

static void MapClear() {
    std::lock_guard<std::recursive_mutex> lk(g_mapMx);
    g_map.clear();
    g_mapRoots.clear();
    g_mapGen++;
    g_mapVer++;
}

// Texto del árbol (para exportar)
static void MapDumpNode(int i, int level, std::wstring& o, int& files) {
    const MapNode& n = g_map[i];
    std::wstring line(level * 2, L' ');
    line += n.kids.empty() ? L"\u2022 " : L"\u25B8 ";
    line += n.name;
    if (n.status > 0) line += Fmt(L"   [%d]", n.status);
    else if (n.status < 0) line += L"   [error" + (n.note.empty() ? std::wstring() : L": " + n.note) + L"]";
    else if (level && n.kids.empty()) line += (n.flags & MAP_STATIC) ? L"   [estático]" : (n.flags & MAP_SKIP) ? L"   [no descargado]" : L"   [sin visitar]";
    if (!n.params.empty()) {
        line += L"   ?";
        int k = 0;
        for (auto& p : n.params) { if (k++) line += L"&"; line += p; }
    }
    if (n.flags & MAP_FORM) line += L"   (formulario)";
    if (n.flags & MAP_ROBOTS) line += L"   (robots.txt)";
    o += line + L"\r\n";
    files++;
    for (int k : n.kids) MapDumpNode(k, level + 1, o, files);
}
static std::wstring MapExportText(int& nodes) {
    std::lock_guard<std::recursive_mutex> lk(g_mapMx);
    std::wstring o = L"Mapa del sitio \u2014 Repetidor (" + NowStamp() + L")\r\n" + std::wstring(kCredit) + L"\r\n\r\n";
    nodes = 0;
    for (int r : g_mapRoots) { MapDumpNode(r, 0, o, nodes); o += L"\r\n"; }
    o += L"\r\nURLs\r\n----\r\n";
    for (auto& n : g_map) if (n.parent >= 0 && (n.fetched || n.kids.empty())) o += n.url + L"\r\n";
    return o;
}
