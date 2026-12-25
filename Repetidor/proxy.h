// =====================================================================
//  proxy.h - Proxy HTTP/HTTPS local para cualquier navegador
//  - Escucha en 127.0.0.1:puerto. El navegador se configura con ese proxy.
//  - HTTP: reenvía y guarda petición + respuesta.
//  - HTTPS (CONNECT): si "Descifrar HTTPS" está activo, se presenta al
//    navegador con un certificado de la CA propia y ve el tráfico en claro;
//    si no, hace de túnel ciego (solo apunta host:puerto).
//  - WebSocket (Upgrade): túnel bidireccional tras el saludo.
//  - Interceptar: retiene cada petición hasta que la reenvías / descartas.
//  - http://repetidor/ sirve la página de ayuda y el certificado de la CA.
// =====================================================================
#pragma once
#include "ca.h"
#include "sitemap.h"
#include <condition_variable>

enum { WM_APP_PROXY = WM_APP + 21, WM_APP_INTERCEPT };

struct HistItem {
    int id = 0;
    SYSTEMTIME time{};
    std::string method, path, req;
    std::wstring host;
    int port = 0;
    bool https = false, tunnel = false, edited = false, dropped = false, ws = false;
    std::shared_ptr<HttpResult> res;
    std::wstring note;
    std::wstring Url() const {
        bool def = (https && port == 443) || (!https && port == 80);
        return std::wstring(https ? L"https://" : L"http://") + host + (def ? L"" : L":" + std::to_wstring(port)) + Utf8ToW(path);
    }
};

static std::mutex g_histMx;
static std::vector<std::shared_ptr<HistItem>> g_hist;
static std::atomic<int> g_histId{ 0 };
static const size_t kHistMax = 20000, kKeepBody = 4u << 20;

// --- interceptación ---
struct IcSlot {
    std::shared_ptr<HistItem> item;
    std::string text;          // petición (editable desde la ventana)
    int decision = 0;          // 0 esperando, 1 reenviar, 2 descartar
};
static std::mutex g_icMx;
static std::condition_variable g_icCv;
static std::deque<std::shared_ptr<IcSlot>> g_icQueue;
static std::atomic<bool> g_intercept{ false }, g_mitm{ true };

static bool IsStaticPath(const std::string& path) {
    std::string p = LowerA(path.substr(0, path.find_first_of("?#")));
    size_t enc = p.find("%3f");   // "?" codificado (p. ej. fuente.woff%3Fv=3)
    if (enc != std::string::npos) p.resize(enc);
    size_t dot = p.rfind('.'), sl = p.rfind('/');
    if (dot == std::string::npos || (sl != std::string::npos && dot < sl)) return false;
    static const std::set<std::string> ext = { "gif", "jpg", "jpeg", "png", "css", "js", "ico", "svg", "eot", "woff", "woff2", "ttf", "otf", "webp", "bmp", "map", "avif", "mp4", "webm", "mp3" };
    return ext.count(p.substr(dot + 1)) != 0;
}

// --- servidor ---
struct ProxyServer {
    SOCKET ls = INVALID_SOCKET;
    std::thread th;
    std::atomic<bool> running{ false };
    int port = 8080;
    std::mutex cm;
    std::set<SOCKET> clients;
    std::atomic<int> active{ 0 };
};
static ProxyServer g_px;
static std::atomic<bool> g_pxStop{ false };
static std::atomic<SOCKET> g_pxDummySlot{ INVALID_SOCKET };

static void PxNotify() { if (g_hWnd) PostMessageW(g_hWnd, WM_APP_PROXY, 0, 0); }

static void PxRecord(const std::shared_ptr<HistItem>& it) {
    GetLocalTime(&it->time);
    {
        std::lock_guard<std::mutex> lk(g_histMx);
        it->id = ++g_histId;
        g_hist.push_back(it);
        if (g_hist.size() > kHistMax) g_hist.erase(g_hist.begin(), g_hist.begin() + (g_hist.size() - kHistMax));
    }
    // Al mapa del sitio
    if (!it->tunnel) {
        auto ex = std::make_shared<MapEx>();
        ex->req = it->req; ex->host = it->host; ex->port = it->port; ex->https = it->https; ex->res = it->res;
        int st = it->res ? (it->res->ok ? it->res->status : -1) : 0;
        std::wstring mime = it->res ? Utf8ToW(it->res->Header("Content-Type")) : L"";
        MapAdd(it->https, it->host, it->port, it->path, Utf8ToW(it->method), st, mime, it->res ? it->res->body.size() : 0, MAP_PROXY, ex);
    }
    PxNotify();
}

// Lee una petición HTTP completa (cabeceras + cuerpo) de c; 'buf' guarda lo sobrante
static bool PxReadRequest(Conn& c, std::string& buf, std::string& out) {
    size_t he;
    while ((he = buf.find("\r\n\r\n")) == std::string::npos) {
        if (buf.size() > (1u << 20)) return false;
        if (c.Recv(buf) <= 0) return false;
    }
    std::string head = LowerA(buf.substr(0, he));
    size_t total = he + 4;
    bool chunked = false;
    unsigned long long cl = 0;
    size_t p = 0;
    while ((p = head.find("\r\n", p)) != std::string::npos) {
        p += 2;
        if (head.compare(p, 15, "content-length:") == 0) cl = strtoull(head.c_str() + p + 15, nullptr, 10);
        if (head.compare(p, 18, "transfer-encoding:") == 0 && head.find("chunked", p) < head.find("\r\n", p)) chunked = true;
    }
    if (chunked) {
        size_t q = total;
        for (;;) {
            size_t le;
            while ((le = buf.find("\r\n", q)) == std::string::npos) if (c.Recv(buf) <= 0) return false;
            unsigned long long sz = strtoull(buf.c_str() + q, nullptr, 16);
            q = le + 2;
            if (!sz) {   // fin (y posibles trailers)
                size_t te;
                while ((te = buf.find("\r\n", q)) == std::string::npos) if (c.Recv(buf) <= 0) return false;
                while (te != q) { q = te + 2; while ((te = buf.find("\r\n", q)) == std::string::npos) if (c.Recv(buf) <= 0) return false; }
                total = q + 2;
                break;
            }
            if (sz > (512ull << 20)) return false;
            while (buf.size() < q + sz + 2) if (c.Recv(buf) <= 0) return false;
            q += (size_t)sz + 2;
        }
    } else {
        if (cl > (512ull << 20)) return false;
        while (buf.size() < total + cl) if (c.Recv(buf) <= 0) return false;
        total += (size_t)cl;
    }
    out = buf.substr(0, total);
    buf.erase(0, total);
    return true;
}

static std::string PxHeader(const std::string& raw, const char* name) {
    size_t he = raw.find("\r\n\r\n");
    std::string head = LowerA(raw.substr(0, he)), n = std::string("\r\n") + name + ":";
    size_t p = head.find(n);
    if (p == std::string::npos) return "";
    size_t e = head.find("\r\n", p + 2);
    return TrimA(raw.substr(p + n.size(), (e == std::string::npos ? he : e) - p - n.size()));
}

// Quita cabeceras de proxy (no deben llegar al servidor)
static std::string PxClean(const std::string& raw) {
    size_t he = raw.find("\r\n\r\n");
    if (he == std::string::npos) return raw;
    std::string out;
    size_t p = 0;
    bool firstLine = true;
    while (p < he) {
        size_t e = raw.find("\r\n", p);
        if (e > he) e = he;
        std::string l = raw.substr(p, e - p);
        std::string ll = LowerA(l);
        if (firstLine || (ll.compare(0, 17, "proxy-connection:") != 0 && ll.compare(0, 20, "proxy-authorization:") != 0)) out += l + "\r\n";
        firstLine = false;
        p = e + 2;
    }
    return out + "\r\n" + raw.substr(he + 4);
}

static void PxSendSimple(Conn& c, int code, const char* reason, const std::string& ctype, const std::string& body, bool close = false) {
    std::string r = "HTTP/1.1 " + std::to_string(code) + " " + reason + "\r\nContent-Type: " + ctype + "\r\nContent-Length: " + std::to_string(body.size()) +
                    "\r\nCache-Control: no-store\r\nConnection: " + (close ? "close" : "keep-alive") + "\r\n\r\n" + body;
    c.Send(r);
}

static std::string PxPage(const std::string& title, const std::string& msg) {
    return "<!doctype html><html><head><meta charset=utf-8><title>Repetidor</title><style>body{background:#0f1116;color:#e2e7ef;font:15px Segoe UI,sans-serif;max-width:760px;margin:40px auto;padding:0 20px}"
           "h1{color:#be6eff}a{color:#5ad7ff}code{background:#1c2029;padding:2px 6px;border-radius:4px}.b{display:inline-block;background:#be6eff;color:#fff;padding:10px 18px;border-radius:8px;text-decoration:none;font-weight:600}"
           "li{margin:6px 0}small{color:#7d8796}</style></head><body><h1>" + title + "</h1>" + msg +
           "<p><small>Created by @tio.sistemas (TikTok)</small></p></body></html>";
}

static void PxServeInfo(Conn& c, const std::string& path) {
    if (path.compare(0, 7, "/ca.crt") == 0 || path.compare(0, 7, "/ca.cer") == 0) {
        std::string der;
        { std::lock_guard<std::mutex> lk(g_ca.m); der.assign(g_ca.caDer.begin(), g_ca.caDer.end()); }
        std::string r = "HTTP/1.1 200 OK\r\nContent-Type: application/x-x509-ca-cert\r\nContent-Disposition: attachment; filename=\"Repetidor-CA.crt\"\r\nContent-Length: " +
                        std::to_string(der.size()) + "\r\nConnection: keep-alive\r\n\r\n" + der;
        c.Send(r);
        return;
    }
    std::string fp = WToUtf8(g_ca.caSha1);
    std::string msg =
        "<p>\xE2\x9C\x94 El navegador está pasando por el proxy del <b>Repetidor</b> (puerto " + std::to_string(g_px.port) + ").</p>"
        "<p><a class=b href=\"/ca.crt\">Descargar certificado de la CA</a></p>"
        "<p>Para ver el tráfico <b>HTTPS</b> el navegador tiene que confiar en esta CA:</p><ul>"
        "<li><b>Firefox</b>: al pulsar el botón te pregunta; marca <i>«Confiar en esta CA para identificar sitios web»</i>.</li>"
        "<li><b>Chrome / Edge / Brave / Opera</b>: usa «Abrir navegador» en el Repetidor (ya viene configurado) o «Certificado CA \xE2\x86\x92 Instalar en Windows».</li>"
        "<li><b>Cualquier otro</b>: proxy HTTP y HTTPS <code>127.0.0.1:" + std::to_string(g_px.port) + "</code> e importa el certificado como autoridad raíz.</li></ul>"
        "<p><small>Huella SHA-1 de la CA: " + fp + "<br>La CA se crea en tu PC y su clave privada nunca sale de ella. Quítala cuando termines (Certificado CA \xE2\x86\x92 Quitar de Windows).</small></p>";
    PxSendSimple(c, 200, "OK", "text/html; charset=utf-8", PxPage("Repetidor \xC2\xB7 proxy activo", msg));
}

// Relevo bidireccional (túnel ciego o WebSocket). Devuelve bytes {a->b, b->a}
static std::pair<uint64_t, uint64_t> PxRelay(Conn& a, Conn& b) {
    uint64_t ab = 0, ba = 0;
    for (;;) {
        if (g_pxStop) break;
        bool ra = a.HasBuffered(), rb = b.HasBuffered();
        if (!ra && !rb) {
            fd_set rs;
            FD_ZERO(&rs);
            FD_SET(a.s, &rs);
            FD_SET(b.s, &rs);
            timeval tv = { 1, 0 };
            int n = select(0, &rs, nullptr, nullptr, &tv);
            if (n < 0) break;
            if (n == 0) continue;
            ra = FD_ISSET(a.s, &rs) != 0;
            rb = FD_ISSET(b.s, &rs) != 0;
        }
        if (ra) { std::string d; int k = a.Recv(d); if (k <= 0 || !b.Send(d)) break; ab += d.size(); }
        if (rb) { std::string d; int k = b.Recv(d); if (k <= 0 || !a.Send(d)) break; ba += d.size(); }
    }
    return { ab, ba };
}

// Atiende una petición ya leída. Devuelve true si se puede seguir usando la conexión.
static bool PxProcess(Conn& cli, const std::wstring& host, int port, bool https, std::string raw) {
    raw = PxClean(raw);
    auto it = std::make_shared<HistItem>();
    size_t a = raw.find(' '), b = raw.find(' ', a + 1), e = raw.find("\r\n");
    it->method = raw.substr(0, a);
    it->path = a == std::string::npos ? "/" : raw.substr(a + 1, (b < e ? b : e) - a - 1);
    it->host = host;
    it->port = port;
    it->https = https;
    // Interceptar
    if (g_intercept && !IsStaticPath(it->path)) {
        auto slot = std::make_shared<IcSlot>();
        slot->item = it;
        slot->text = raw;
        {
            std::lock_guard<std::mutex> lk(g_icMx);
            g_icQueue.push_back(slot);
        }
        if (g_hWnd) PostMessageW(g_hWnd, WM_APP_INTERCEPT, 0, 0);
        std::unique_lock<std::mutex> lk(g_icMx);
        g_icCv.wait(lk, [&] { return slot->decision != 0 || !g_intercept || g_pxStop; });
        auto pos = std::find(g_icQueue.begin(), g_icQueue.end(), slot);
        if (pos != g_icQueue.end()) g_icQueue.erase(pos);
        lk.unlock();
        if (g_hWnd) PostMessageW(g_hWnd, WM_APP_INTERCEPT, 0, 0);
        if (slot->decision == 2) {
            it->dropped = true;
            it->req = raw;
            it->note = L"Descartada en la interceptación";
            PxRecord(it);
            PxSendSimple(cli, 403, "Forbidden", "text/html; charset=utf-8", PxPage("Petición descartada", "<p>La descartaste desde el Repetidor (Interceptar).</p>"));
            return true;
        }
        if (slot->decision == 1 && slot->text != raw) { raw = slot->text; it->edited = true; }
    }
    it->req = raw;
    ReqSpec q;
    q.host = host;
    q.port = port;
    q.https = https;
    q.ignoreCert = true;          // el navegador no ve el certificado real: lo apuntamos en Info
    q.raw = raw;
    q.method = it->method;
    // WebSocket / Upgrade: saludo y luego túnel
    if (!PxHeader(raw, "upgrade").empty()) {
        it->ws = true;
        auto res = std::make_shared<HttpResult>();
        Conn up;
        up.cancel = &g_pxStop;
        if (!ConnectTo(up, host, port, *res) || (https && !TlsHandshake(up, host, true, res->tls, res->err)) || !up.Send(raw)) {
            if (res->err.empty()) res->err = L"No se pudo conectar";
            it->res = res;
            PxRecord(it);
            PxSendSimple(cli, 502, "Bad Gateway", "text/plain; charset=utf-8", WToUtf8(res->err), true);
            return false;
        }
        res->ok = true;
        res->status = 101;
        res->reason = "Switching Protocols (túnel)";
        res->host = host; res->port = port; res->https = https;
        it->res = res;
        it->note = L"WebSocket";
        PxRecord(it);
        auto n = PxRelay(cli, up);
        it->note = Fmt(L"WebSocket cerrado: %s enviados, %s recibidos", FormatBytes((double)n.first).c_str(), FormatBytes((double)n.second).c_str());
        PxNotify();
        return false;
    }
    auto res = std::make_shared<HttpResult>();
    Exchange(q, *res);
    it->res = res;
    bool keep = true;
    if (!res->ok && res->raw.empty()) {
        std::string body = PxPage("Repetidor: error al conectar", "<p>" + WToUtf8(res->err) + "</p><p><code>" + WToUtf8(host) + ":" + std::to_string(port) + "</code></p>");
        PxSendSimple(cli, 502, "Bad Gateway", "text/html; charset=utf-8", body);
    } else {
        if (!cli.Send(res->raw)) keep = false;
        std::string te = LowerA(res->Header("Transfer-Encoding")), conn = LowerA(res->Header("Connection"));
        bool framed = !res->Header("Content-Length").empty() || te.find("chunked") != std::string::npos || res->status == 204 || res->status == 304 ||
                      LowerA(it->method) == "head";
        if (!framed || res->truncated || conn.find("close") != std::string::npos || (!res->bodyNote.empty() && res->bodyNote.find(L"incompleto") != std::wstring::npos)) keep = false;
        if (LowerA(PxHeader(raw, "connection")).find("close") != std::string::npos) keep = false;
    }
    // No guardar respuestas enormes enteras
    if (res->raw.size() > kKeepBody) { res->raw.resize(kKeepBody); res->bodyNote += L" (guardados solo 4 MB)"; }
    if (res->body.size() > kKeepBody) res->body.resize(kKeepBody);
    PxRecord(it);
    return keep;
}

static bool IsLoopback(const std::wstring& h) { std::wstring l = Lower(h); return l == L"127.0.0.1" || l == L"localhost" || l == L"[::1]" || l == L"::1"; }

static void PxClient(SOCKET s) {
    t_cancel = &g_pxStop;
    t_slot = &g_pxDummySlot;
    g_px.active++;
    {
        Conn cli;
        cli.s = s;
        cli.cancel = &g_pxStop;
        DWORD to = 120000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&to, sizeof(to));
        BOOL nd = TRUE;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char*)&nd, sizeof(nd));
        std::string buf, raw;
        while (!g_pxStop && PxReadRequest(cli, buf, raw)) {
            size_t a = raw.find(' '), b = raw.find(' ', a + 1), e = raw.find("\r\n");
            if (a == std::string::npos || b == std::string::npos || b > e) break;
            std::string method = raw.substr(0, a), target = raw.substr(a + 1, b - a - 1);
            if (method == "CONNECT") {
                Url u = ParseUrl(L"https://" + Utf8ToW(target));
                if (!u.ok) break;
                cli.SendRaw("HTTP/1.1 200 Connection Established\r\n\r\n", 39);
                // ¿Empieza un saludo TLS? (0x16)
                unsigned char first = 0;
                if (!buf.empty()) first = (unsigned char)buf[0];
                else { char c1 = 0; if (recv(s, &c1, 1, MSG_PEEK) <= 0) break; first = (unsigned char)c1; }
                bool tlsHello = first == 0x16;
                if (g_mitm && tlsHello && g_ca.ok) {
                    CredHandle cred;
                    std::wstring err;
                    bool ok = CaCredFor(u.host, cred, err) && TlsAccept(cli, cred, buf, err);
                    buf.clear();
                    if (!ok) {
                        auto it = std::make_shared<HistItem>();
                        it->method = "CONNECT"; it->path = ""; it->host = u.host; it->port = u.port; it->https = true; it->tunnel = true;
                        it->note = err;
                        PxRecord(it);
                        break;
                    }
                    std::string ibuf, ireq;
                    while (!g_pxStop && PxReadRequest(cli, ibuf, ireq)) {
                        // Dentro del túnel: ruta relativa; Host manda si apunta al mismo sitio
                        if (Lower(u.host) == L"repetidor") { PxServeInfo(cli, ireq.substr(ireq.find(' ') + 1, ireq.find(' ', ireq.find(' ') + 1) - ireq.find(' ') - 1)); continue; }
                        if (!PxProcess(cli, u.host, u.port, true, ireq)) break;
                    }
                } else {
                    // Túnel ciego
                    auto it = std::make_shared<HistItem>();
                    it->method = "CONNECT"; it->path = ""; it->host = u.host; it->port = u.port; it->https = true; it->tunnel = true;
                    auto res = std::make_shared<HttpResult>();
                    Conn up;
                    up.cancel = &g_pxStop;
                    if (!ConnectTo(up, u.host, u.port, *res)) { it->note = res->err; PxRecord(it); break; }
                    if (!buf.empty()) { up.Send(buf); buf.clear(); }
                    it->note = g_mitm ? (g_ca.ok ? L"Túnel (no era TLS)" : L"Túnel ciego (la CA no está lista)") : L"Túnel ciego (Descifrar HTTPS apagado)";
                    it->res = res;
                    PxRecord(it);
                    auto n = PxRelay(cli, up);
                    it->note += Fmt(L": %s \u2191  %s \u2193", FormatBytes((double)n.first).c_str(), FormatBytes((double)n.second).c_str());
                    PxNotify();
                }
                break;
            }
            // Petición normal: absoluta (http://host/ruta) o directa al proxy
            std::wstring wt = Utf8ToW(target);
            Url u;
            if (StartsWithI(wt, L"http://") || StartsWithI(wt, L"https://")) u = ParseUrl(wt);
            if (!u.ok || Lower(u.host) == L"repetidor" || (IsLoopback(u.host) && u.port == g_px.port)) {
                PxServeInfo(cli, u.ok ? u.path : target);
                continue;
            }
            // Línea de petición con ruta relativa
            std::string fixed = method + " " + u.path + raw.substr(b);
            if (!PxProcess(cli, u.host, u.port, u.https, fixed)) break;
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_px.cm);
        g_px.clients.erase(s);
    }
    g_px.active--;
}

static void PxAcceptLoop() {
    while (!g_pxStop) {
        fd_set rs;
        FD_ZERO(&rs);
        FD_SET(g_px.ls, &rs);
        timeval tv = { 0, 250000 };
        if (select(0, &rs, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET c = accept(g_px.ls, nullptr, nullptr);
        if (c == INVALID_SOCKET) continue;
        if (g_px.active > 400) { closesocket(c); continue; }
        {
            std::lock_guard<std::mutex> lk(g_px.cm);
            g_px.clients.insert(c);
        }
        std::thread(PxClient, c).detach();
    }
}

static bool ProxyStart(int port, std::wstring& err) {
    if (g_px.running) return true;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) { err = L"No se pudo crear el socket"; return false; }
    BOOL ex = TRUE;
    setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (char*)&ex, sizeof(ex));
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   // solo esta PC
    if (bind(s, (sockaddr*)&a, sizeof(a)) != 0 || listen(s, SOMAXCONN) != 0) {
        int e = WSAGetLastError();
        closesocket(s);
        err = e == WSAEADDRINUSE || e == WSAEACCES ? Fmt(L"El puerto %d ya lo usa otro programa: prueba otro", port) : SockErr(e);
        return false;
    }
    g_pxStop = false;
    g_px.ls = s;
    g_px.port = port;
    g_px.running = true;
    g_px.th = std::thread(PxAcceptLoop);
    return true;
}

static void ProxyStop() {
    if (!g_px.running) return;
    g_pxStop = true;
    g_icCv.notify_all();
    if (g_px.th.joinable()) g_px.th.join();
    closesocket(g_px.ls);
    g_px.ls = INVALID_SOCKET;
    {
        std::lock_guard<std::mutex> lk(g_px.cm);
        for (SOCKET c : g_px.clients) shutdown(c, SD_BOTH);
    }
    for (int i = 0; i < 40 && g_px.active > 0; ++i) Sleep(50);
    g_px.running = false;
}

// ---------------------------------------------------------------------
//  Navegadores: detectar y abrir ya configurados con el proxy
// ---------------------------------------------------------------------
struct Browser { std::wstring name, exe; bool firefox; };

static std::wstring AppPath(const wchar_t* exe) {
    for (HKEY root : { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE }) {
        wchar_t buf[MAX_PATH] = {};
        DWORD sz = sizeof(buf);
        std::wstring key = std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exe;
        if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ | 0x00010000 /*RRF_SUBKEY_WOW6464KEY*/, nullptr, buf, &sz) == ERROR_SUCCESS && FileExists(buf)) return buf;
    }
    return L"";
}
static std::wstring EnvPath(const wchar_t* var, const wchar_t* rest) {
    wchar_t b[MAX_PATH] = {};
    // en 32 bits %ProgramFiles% es "Program Files (x86)": se prueba primero el de 64 bits
    if (!lstrcmpiW(var, L"ProgramFiles") && GetEnvironmentVariableW(L"ProgramW6432", b, MAX_PATH)) {
        std::wstring p64 = std::wstring(b) + rest;
        if (FileExists(p64)) return p64;
    }
    if (!GetEnvironmentVariableW(var, b, MAX_PATH)) return L"";
    std::wstring p = std::wstring(b) + rest;
    return FileExists(p) ? p : L"";
}
static std::vector<Browser> DetectBrowsers() {
    std::vector<Browser> v;
    auto add = [&](const wchar_t* name, std::wstring exe, bool ff) { if (!exe.empty()) v.push_back({ name, exe, ff }); };
    std::wstring p;
    p = AppPath(L"chrome.exe");
    if (p.empty()) p = EnvPath(L"ProgramFiles", L"\\Google\\Chrome\\Application\\chrome.exe");
    if (p.empty()) p = EnvPath(L"LOCALAPPDATA", L"\\Google\\Chrome\\Application\\chrome.exe");
    add(L"Google Chrome", p, false);
    p = AppPath(L"msedge.exe");
    if (p.empty()) p = EnvPath(L"ProgramFiles(x86)", L"\\Microsoft\\Edge\\Application\\msedge.exe");
    add(L"Microsoft Edge", p, false);
    p = AppPath(L"brave.exe");
    if (p.empty()) p = EnvPath(L"ProgramFiles", L"\\BraveSoftware\\Brave-Browser\\Application\\brave.exe");
    add(L"Brave", p, false);
    p = EnvPath(L"LOCALAPPDATA", L"\\Programs\\Opera\\opera.exe");
    add(L"Opera", p, false);
    p = EnvPath(L"LOCALAPPDATA", L"\\Programs\\Opera GX\\opera.exe");
    add(L"Opera GX", p, false);
    p = EnvPath(L"LOCALAPPDATA", L"\\Vivaldi\\Application\\vivaldi.exe");
    add(L"Vivaldi", p, false);
    p = AppPath(L"firefox.exe");
    if (p.empty()) p = EnvPath(L"ProgramFiles", L"\\Mozilla Firefox\\firefox.exe");
    add(L"Firefox", p, true);
    return v;
}

// Abre el navegador con un perfil aparte (no toca tu perfil normal ni la configuración de Windows)
static bool OpenBrowser(const Browser& b, int port, std::wstring& err) {
    std::wstring prof = CaDir() + L"\\perfil-" + (b.firefox ? std::wstring(L"firefox") : Lower(b.name));
    for (auto& c : prof) if (c == L' ') c = L'-';
    SHCreateDirectoryExW(nullptr, prof.c_str(), nullptr);
    std::wstring args;
    if (b.firefox) {
        std::string js =
            "user_pref(\"network.proxy.type\", 1);\n"
            "user_pref(\"network.proxy.http\", \"127.0.0.1\");\nuser_pref(\"network.proxy.http_port\", " + std::to_string(port) + ");\n"
            "user_pref(\"network.proxy.ssl\", \"127.0.0.1\");\nuser_pref(\"network.proxy.ssl_port\", " + std::to_string(port) + ");\n"
            "user_pref(\"network.proxy.no_proxies_on\", \"\");\nuser_pref(\"network.proxy.allow_hijacking_localhost\", true);\n"
            "user_pref(\"security.enterprise_roots.enabled\", true);\n"
            "user_pref(\"browser.shell.checkDefaultBrowser\", false);\nuser_pref(\"browser.aboutwelcome.enabled\", false);\n"
            "user_pref(\"network.captive-portal-service.enabled\", false);\nuser_pref(\"network.connectivity-service.enabled\", false);\n"
            "user_pref(\"datareporting.policy.dataSubmissionEnabled\", false);\nuser_pref(\"toolkit.telemetry.enabled\", false);\n"
            "user_pref(\"browser.safebrowsing.malware.enabled\", false);\nuser_pref(\"browser.safebrowsing.phishing.enabled\", false);\n"
            "user_pref(\"app.normandy.enabled\", false);\nuser_pref(\"extensions.getAddons.cache.enabled\", false);\n";
        HANDLE f = CreateFileW((prof + L"\\user.js").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD w;
        if (f != INVALID_HANDLE_VALUE) { WriteFile(f, js.data(), (DWORD)js.size(), &w, nullptr); CloseHandle(f); }
        args = L"-no-remote -profile \"" + prof + L"\" http://repetidor/";
    } else {
        args = Fmt(L"--proxy-server=127.0.0.1:%d --proxy-bypass-list=\"<-loopback>\" ", port) + L"--user-data-dir=\"" + prof + L"\" " +
               L"--ignore-certificate-errors-spki-list=" + g_ca.spkiB64 +
               L" --no-first-run --no-default-browser-check --disable-background-networking --disable-sync --disable-component-update"
               L" --disable-features=OptimizationHints,MediaRouter,DialMediaRouteProvider --new-window http://repetidor/";
    }
    SHELLEXECUTEINFOW si = { sizeof(si) };
    si.fMask = SEE_MASK_NOASYNC;
    si.lpVerb = L"open";
    si.lpFile = b.exe.c_str();
    si.lpParameters = args.c_str();
    si.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&si)) { err = Fmt(L"No se pudo abrir %s (error %u)", b.name.c_str(), GetLastError()); return false; }
    return true;
}
