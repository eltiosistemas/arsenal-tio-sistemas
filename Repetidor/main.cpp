// =====================================================================
//  Repetidor - Peticiones HTTP a mano (tipo Repeater) + Decodificador
//  Escribes la petición cruda, la envías tal cual (HTTP o HTTPS) y ves la
//  respuesta coloreada, cabeceras con análisis de seguridad, cuerpo,
//  bytes, tiempos y certificado. Pestañas con historial atrás/adelante.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "proxy.h"
#include "spider.h"
#include <windowsx.h>
#include <richedit.h>

enum {
    IDC_MODETABS = 100, IDC_HELPBTN, IDC_REQTABS, IDC_NEWTAB, IDC_CLOSETAB, IDC_IMPORT, IDC_TOCURL,
    IDC_SEND, IDC_CANCEL, IDC_BACK, IDC_FWD, IDC_LBLHOST, IDC_HOST, IDC_PORT, IDC_HTTPS, IDC_INSECURE, IDC_FOLLOW, IDC_FIXCL,
    IDC_DASH, IDC_LBLREQ, IDC_REQ, IDC_RESPTABS, IDC_PRETTY, IDC_RSEARCH, IDC_RNEXT, IDC_RCOUNT, IDC_RESP, IDC_STATUS,
    IDC_DECIN, IDC_DECOUT, IDC_DECUSE, IDC_LBLDECIN, IDC_LBLDECOUT, IDC_WRAP, IDC_DEC0 = 200
};
enum { IDM_COPYRESP = 400, IDM_SAVEBODY, IDM_COPYBODY, IDM_SELALL };

static HWND g_hModeTabs, g_hHelp, g_hReqTabs, g_hNewTab, g_hCloseTab, g_hImport, g_hToCurl;
static HWND g_hSend, g_hCancel, g_hBack, g_hFwd, g_hLblHost, g_hHost, g_hPort, g_hHttps, g_hInsecure, g_hFollow, g_hFixCL;
static HWND g_hWrap;
static HWND g_hDash, g_hLblReq, g_hReq, g_hRespTabs, g_hPretty, g_hRSearch, g_hRNext, g_hRCount, g_hResp, g_hStatus;
static HWND g_hDecIn, g_hDecOut, g_hDecUse, g_hLblDecIn, g_hLblDecOut;
static std::vector<HWND> g_hDecBtns;
static HFONT g_hFontBig, g_hMono;

struct Exch { std::wstring text, host; int port; bool https; std::shared_ptr<HttpResult> res; };
struct RTab {
    int id;
    std::wstring host = L"example.com";
    int port = 443;
    bool https = true;
    std::wstring req;
    std::vector<Exch> hist;
    int histPos = -1;
    std::shared_ptr<HttpResult> res;
};
static std::vector<RTab> g_tabs;
static int g_cur = 0, g_nextTabId = 1;
static bool g_busy = false;
static int g_busyTab = -1, g_gen = 0;
static double g_busyStart = 0;
static int g_respView = 0, g_mode = 0;
static std::wstring g_msg;

struct Pending { int gen, tabId; std::wstring text, host; int port; bool https; HttpResult* r; };

static const wchar_t* kRegKey = L"Software\\tio.sistemas\\Repetidor";

// ---------------------------------------------------------------------
//  Utilidades
// ---------------------------------------------------------------------
static std::wstring GetText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static void Check(HWND h, bool v) { SendMessageW(h, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0); }
static std::wstring Num(uint64_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, L".");
    return s;
}
static std::wstring Ms(double ms) { return ms >= 1000 ? Fmt(L"%.2f s", ms / 1000) : Fmt(L"%.0f ms", ms); }
static std::wstring CRLF(const std::wstring& s) {   // \n sueltos -> \r\n (el control de edición los necesita)
    std::wstring r;
    r.reserve(s.size() + 64);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\n' && (i == 0 || s[i - 1] != L'\r')) r += L'\r';
        r += s[i];
    }
    return r;
}
static DWORD RegGet(const wchar_t* name, DWORD def) {
    HKEY k;
    DWORD v = def, sz = 4;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegKey, 0, KEY_READ, &k) == ERROR_SUCCESS) { RegQueryValueExW(k, name, nullptr, nullptr, (BYTE*)&v, &sz); RegCloseKey(k); }
    return v;
}
static void RegSet(const wchar_t* name, DWORD v) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) { RegSetValueExW(k, name, 0, REG_DWORD, (BYTE*)&v, 4); RegCloseKey(k); }
}

// ---------------------------------------------------------------------
//  Dibujo (kit de las otras herramientas)
// ---------------------------------------------------------------------
static void FillAlpha(HDC dc, const RECT& r, COLORREF c, BYTE a) {
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 1;
    bi.bmiHeader.biHeight = 1;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!b) return;
    *(DWORD*)bits = ((DWORD)GetRValue(c) << 16) | ((DWORD)GetGValue(c) << 8) | GetBValue(c);
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ o = SelectObject(m, b);
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, a, 0 };
    AlphaBlend(dc, r.left, r.top, w, h, m, 0, 0, 1, 1, bf);
    SelectObject(m, o);
    DeleteDC(m);
    DeleteObject(b);
}
static void FillSolid(HDC dc, const RECT& r, COLORREF c) { SetDCBrushColor(dc, c); FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH)); }
static void Frame(HDC dc, const RECT& r, COLORREF c) { SetDCBrushColor(dc, c); FrameRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH)); }
static int TextAt(HDC dc, int x, int y, const std::wstring& s, COLORREF col, HFONT f) {
    SelectObject(dc, f);
    SetTextColor(dc, col);
    TextOutW(dc, x, y, s.c_str(), (int)s.size());
    SIZE sz = {};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    return sz.cx;
}
static int FontH(HDC dc, HFONT f) { SelectObject(dc, f); TEXTMETRICW tm = {}; GetTextMetricsW(dc, &tm); return tm.tmHeight; }
static void TextIn(HDC dc, RECT r, const std::wstring& s, COLORREF col, HFONT f, UINT fmt = DT_LEFT) {
    SelectObject(dc, f);
    SetTextColor(dc, col);
    DrawTextW(dc, s.c_str(), -1, &r, fmt | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}
static RECT Card(HDC dc, const RECT& r, const std::wstring& title, COLORREF tcol) {
    FillAlpha(dc, r, RGB(10, 12, 18), 165);
    Frame(dc, r, RGB(52, 60, 78));
    FillSolid(dc, { r.left, r.top, r.left + S(3), r.bottom }, tcol);
    TextAt(dc, r.left + S(12), r.top + S(6), title, tcol, g_hFontBold);
    return { r.left + S(12), r.top + S(6) + FontH(dc, g_hFontBold) + S(1), r.right - S(10), r.bottom - S(5) };
}
static COLORREF StatusColor(int s) { return s >= 500 ? K_RED : s >= 400 ? K_ORANGE : s >= 300 ? K_CYAN : s >= 200 ? K_GREEN : K_YELLOW; }

// ---------------------------------------------------------------------
//  Texto coloreado (RTF) para la respuesta
// ---------------------------------------------------------------------
enum { C_TEXT = 1, C_DIM, C_CYAN, C_GREEN, C_YELLOW, C_ORANGE, C_RED, C_MAGENTA, C_AQUA, C_BLUE, C_TEXT2 };
struct Rtf {
    std::string o;
    int cur = -1;
    Rtf() {
        const COLORREF cols[] = { K_TEXT, K_DIM, K_CYAN, K_GREEN, K_YELLOW, K_ORANGE, K_RED, K_MAGENTA, K_AQUA, K_BLUE, K_TEXT2 };
        o = "{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0\\fmodern Consolas;}}{\\colortbl;";
        for (COLORREF c : cols) o += "\\red" + std::to_string(GetRValue(c)) + "\\green" + std::to_string(GetGValue(c)) + "\\blue" + std::to_string(GetBValue(c)) + ";";
        o += "}\\f0\\fs" + std::to_string(19) + " ";
    }
    void Col(int c) { if (c != cur) { o += "\\cf" + std::to_string(c) + " "; cur = c; } }
    void Ch(wchar_t ch) {
        if (ch == L'\\' || ch == L'{' || ch == L'}') { o += '\\'; o += (char)ch; }
        else if (ch == L'\n') o += "\\par\n";
        else if (ch == L'\r') {}
        else if (ch == L'\t') o += "\\tab ";
        else if (ch < 0x80) o += (char)ch;
        else { o += "\\u" + std::to_string((int)(short)ch) + "?"; }
    }
    void Put(int c, const std::wstring& s) { Col(c); for (wchar_t ch : s) Ch(ch); }
    void Put(int c, const std::string& s) { Put(c, Utf8ToW(s)); }
    std::string Done() { return o + "}"; }
};
static void SetRtf(HWND re, const std::string& rtf) {
    SendMessageW(re, WM_SETREDRAW, FALSE, 0);
    SETTEXTEX st = { ST_DEFAULT, CP_ACP };
    SendMessageW(re, EM_SETTEXTEX, (WPARAM)&st, (LPARAM)rtf.c_str());
    SendMessageW(re, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(re, nullptr, TRUE);
}

static bool LooksBinary(const std::string& b) {
    size_t n = std::min<size_t>(b.size(), 4096), bad = 0;
    for (size_t i = 0; i < n; ++i) { unsigned char c = (unsigned char)b[i]; if (c == 0 || (c < 0x20 && c != '\t' && c != '\r' && c != '\n' && c != 0x1B)) bad++; }
    return n && bad * 20 > n;
}
static std::wstring BytesToText(const std::string& b, const std::string& ctype) {
    std::string cs = LowerA(ctype);
    bool latin = cs.find("iso-8859-1") != std::string::npos || cs.find("windows-1252") != std::string::npos || cs.find("latin1") != std::string::npos;
    if (!latin && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, b.data(), (int)b.size(), nullptr, 0) > 0) return Utf8ToW(b);
    int n = MultiByteToWideChar(1252, 0, b.data(), (int)b.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    if (n) MultiByteToWideChar(1252, 0, b.data(), (int)b.size(), &w[0], n);
    return w;
}
static std::wstring HexDump(const std::string& b, size_t max = 65536) {
    std::wstring o;
    size_t n = std::min(b.size(), max);
    for (size_t i = 0; i < n; i += 16) {
        o += Fmt(L"%08X  ", (unsigned)i);
        for (size_t k = 0; k < 16; ++k) { if (i + k < n) o += Fmt(L"%02X ", (unsigned char)b[i + k]); else o += L"   "; if (k == 7) o += L' '; }
        o += L" ";
        for (size_t k = 0; k < 16 && i + k < n; ++k) { unsigned char c = (unsigned char)b[i + k]; o += (c >= 0x20 && c < 0x7F) ? (wchar_t)c : L'.'; }
        o += L"\n";
    }
    if (b.size() > max) o += Fmt(L"... (%s bytes más)\n", Num(b.size() - max).c_str());
    return o;
}
static std::wstring PrettyJson(const std::wstring& s) {
    std::wstring o, ind;
    bool inStr = false, esc = false;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];
        if (inStr) { o += c; if (esc) esc = false; else if (c == L'\\') esc = true; else if (c == L'"') inStr = false; continue; }
        switch (c) {
        case L'"': inStr = true; o += c; break;
        case L'{': case L'[': {
            size_t j = i + 1;
            while (j < s.size() && iswspace(s[j])) ++j;
            if (j < s.size() && (s[j] == L'}' || s[j] == L']')) { o += c; o += s[j]; i = j; break; }
            ind += L"  ";
            o += c; o += L'\n'; o += ind;
            break;
        }
        case L'}': case L']': if (ind.size() >= 2) ind.resize(ind.size() - 2); o += L'\n'; o += ind; o += c; break;
        case L',': o += c; o += L'\n'; o += ind; break;
        case L':': o += L": "; break;
        case L' ': case L'\t': case L'\r': case L'\n': break;
        default: o += c;
        }
    }
    return o;
}
static void ColorJson(Rtf& r, const std::wstring& s) {
    for (size_t i = 0; i < s.size();) {
        wchar_t c = s[i];
        if (c == L'"') {
            size_t j = i + 1;
            while (j < s.size() && s[j] != L'"') { if (s[j] == L'\\') ++j; ++j; }
            if (j < s.size()) ++j;
            size_t k = j;
            while (k < s.size() && (s[k] == L' ' || s[k] == L'\t')) ++k;
            r.Put(k < s.size() && s[k] == L':' ? C_AQUA : C_GREEN, s.substr(i, j - i));
            i = j;
        } else if (iswdigit(c) || (c == L'-' && i + 1 < s.size() && iswdigit(s[i + 1]))) {
            size_t j = i + 1;
            while (j < s.size() && (iswdigit(s[j]) || s[j] == L'.' || s[j] == L'e' || s[j] == L'E' || s[j] == L'+' || s[j] == L'-')) ++j;
            r.Put(C_ORANGE, s.substr(i, j - i));
            i = j;
        } else if (!s.compare(i, 4, L"true") || !s.compare(i, 4, L"null")) { r.Put(C_MAGENTA, s.substr(i, 4)); i += 4; }
        else if (!s.compare(i, 5, L"false")) { r.Put(C_MAGENTA, s.substr(i, 5)); i += 5; }
        else { r.Col(wcschr(L"{}[],:", c) ? C_DIM : C_TEXT); r.Ch(c); ++i; }
    }
}
static void ColorMarkup(Rtf& r, const std::wstring& s) {
    for (size_t i = 0; i < s.size();) {
        if (s[i] == L'<') {
            bool comment = !s.compare(i, 4, L"<!--");
            size_t e = comment ? s.find(L"-->", i) : s.find(L'>', i);
            e = e == std::wstring::npos ? s.size() : e + (comment ? 3 : 1);
            if (comment) { r.Put(C_DIM, s.substr(i, e - i)); i = e; continue; }
            // nombre de etiqueta en magenta, atributos en aqua, valores en verde
            std::wstring tag = s.substr(i, e - i);
            size_t k = 0;
            while (k < tag.size() && !iswspace(tag[k]) && tag[k] != L'>') ++k;
            r.Put(C_MAGENTA, tag.substr(0, k));
            while (k < tag.size()) {
                wchar_t ch = tag[k];
                if (ch == L'"' || ch == L'\'') { size_t q = tag.find(ch, k + 1); q = q == std::wstring::npos ? tag.size() : q + 1; r.Put(C_GREEN, tag.substr(k, q - k)); k = q; }
                else if (ch == L'>' || ch == L'/') { r.Col(C_MAGENTA); r.Ch(ch); ++k; }
                else { r.Col(ch == L'=' ? C_DIM : C_AQUA); r.Ch(ch); ++k; }
            }
            i = e;
        } else {
            size_t e = s.find(L'<', i);
            if (e == std::wstring::npos) e = s.size();
            r.Put(C_TEXT, s.substr(i, e - i));
            i = e;
        }
    }
}
static const size_t kShowMax = 1500000, kColorMax = 400000;
static void PutBody(Rtf& r, const HttpResult& res, bool pretty) {
    if (res.body.empty()) { r.Put(C_DIM, L"(sin cuerpo)"); return; }
    std::string ct = LowerA(res.Header("Content-Type"));
    if (LooksBinary(res.body)) {
        r.Put(C_DIM, Fmt(L"(contenido binario: %s, %s bytes \u2014 vista hex)\n\n", Utf8ToW(ct.empty() ? "sin tipo" : ct).c_str(), Num(res.body.size()).c_str()));
        r.Put(C_TEXT2, HexDump(res.body, 16384));
        return;
    }
    std::wstring t = BytesToText(res.body.size() > kShowMax ? res.body.substr(0, kShowMax) : res.body, ct);
    std::wstring trimmed = TrimSpaces(t);
    bool json = ct.find("json") != std::string::npos || (!trimmed.empty() && (trimmed[0] == L'{' || trimmed[0] == L'[') && ct.find("html") == std::string::npos);
    bool markup = ct.find("html") != std::string::npos || ct.find("xml") != std::string::npos || (!trimmed.empty() && trimmed[0] == L'<');
    if (json && pretty) t = PrettyJson(t);
    std::wstring head = t.size() > kColorMax ? t.substr(0, kColorMax) : t, tail = t.size() > kColorMax ? t.substr(kColorMax) : L"";
    if (json) ColorJson(r, head);
    else if (markup) ColorMarkup(r, head);
    else r.Put(C_TEXT, head);
    if (!tail.empty()) r.Put(C_TEXT, tail);
    if (res.body.size() > kShowMax) r.Put(C_DIM, Fmt(L"\n\n... cortado: se muestran %s de %s bytes (clic derecho \u2192 Guardar cuerpo)", Num(kShowMax).c_str(), Num(res.body.size()).c_str()));
}

static void PutHeaders(Rtf& r, const HttpResult& res) {
    r.Put(C_TEXT2, res.version + " ");
    r.Put(res.status >= 500 ? C_RED : res.status >= 400 ? C_ORANGE : res.status >= 300 ? C_CYAN : C_GREEN, std::to_string(res.status) + " " + res.reason);
    r.Put(C_TEXT, L"\n");
    for (auto& h : res.headers) {
        std::string n = LowerA(h.first);
        r.Put(n == "set-cookie" ? C_YELLOW : C_CYAN, h.first);
        r.Put(C_DIM, L": ");
        r.Put(C_TEXT, h.second + "\n");
    }
}

// Revisión rápida de cabeceras de seguridad y cookies
static void PutSecurity(Rtf& r, const HttpResult& res) {
    r.Put(C_MAGENTA, L"\n\u2500\u2500 ANÁLISIS DE SEGURIDAD \u2500\u2500\n");
    struct H { const char* name; const wchar_t* why; bool httpsOnly; };
    const H list[] = {
        { "Strict-Transport-Security", L"fuerza HTTPS (HSTS)", true },
        { "Content-Security-Policy", L"limita scripts: frena XSS", false },
        { "X-Frame-Options", L"evita clickjacking (o frame-ancestors en CSP)", false },
        { "X-Content-Type-Options", L"evita que el navegador adivine el tipo (nosniff)", false },
        { "Referrer-Policy", L"controla qué URL se filtra al salir", false },
        { "Permissions-Policy", L"limita cámara, micro, geolocalización...", false },
    };
    std::string csp = LowerA(res.Header("Content-Security-Policy"));
    for (auto& h : list) {
        if (h.httpsOnly && !res.https) continue;
        std::string v = res.Header(h.name);
        bool ok = !v.empty() || (std::string(h.name) == "X-Frame-Options" && csp.find("frame-ancestors") != std::string::npos);
        r.Put(ok ? C_GREEN : C_ORANGE, ok ? L"  \u2714 " : L"  \u2718 ");
        r.Put(C_TEXT, std::string(h.name));
        r.Put(C_DIM, ok ? L"" : L"  falta \u2014 " + std::wstring(h.why));
        r.Put(C_TEXT, L"\n");
    }
    for (const char* leak : { "Server", "X-Powered-By", "X-AspNet-Version", "X-AspNetMvc-Version", "X-Generator" }) {
        std::string v = res.Header(leak);
        if (v.empty()) continue;
        bool ver = v.find_first_of("0123456789") != std::string::npos;
        r.Put(ver ? C_YELLOW : C_DIM, ver ? L"  \u26A0 " : L"  \u2022 ");
        r.Put(C_TEXT, std::string(leak) + ": " + v);
        r.Put(C_DIM, ver ? L"  (revela software y versión)" : L"");
        r.Put(C_TEXT, L"\n");
    }
    std::string acao = res.Header("Access-Control-Allow-Origin");
    if (acao == "*") { r.Put(C_YELLOW, L"  \u26A0 "); r.Put(C_TEXT, L"CORS abierto a cualquier origen (Access-Control-Allow-Origin: *)\n"); }
    for (auto& h : res.headers) {
        if (LowerA(h.first) != "set-cookie") continue;
        std::string v = LowerA(h.second), name = h.second.substr(0, h.second.find('='));
        std::wstring miss;
        if (v.find("httponly") == std::string::npos) miss += L" HttpOnly";
        if (res.https && v.find("secure") == std::string::npos) miss += L" Secure";
        if (v.find("samesite") == std::string::npos) miss += L" SameSite";
        r.Put(miss.empty() ? C_GREEN : C_YELLOW, miss.empty() ? L"  \u2714 " : L"  \u26A0 ");
        r.Put(C_TEXT, "Cookie " + name);
        r.Put(C_DIM, miss.empty() ? L"  (HttpOnly, Secure, SameSite)" : L"  sin:" + miss);
        r.Put(C_TEXT, L"\n");
    }
}

static void PutInfo(Rtf& r, const HttpResult& res) {
    auto row = [&](const std::wstring& k, const std::wstring& v, int c = C_TEXT) { r.Put(C_DIM, Fmt(L"%-16s", k.c_str())); r.Put(c, v + L"\n"); };
    r.Put(C_MAGENTA, L"\u2500\u2500 CONEXIÓN \u2500\u2500\n");
    row(L"Destino", Fmt(L"%s://%s:%d", res.https ? L"https" : L"http", res.host.c_str(), res.port));
    row(L"IP", res.ip.empty() ? L"\u2014" : res.ip, C_CYAN);
    if (res.https) {
        row(L"TLS", res.tls.proto + L"  \u00b7  " + res.tls.cipher, C_AQUA);
        row(L"Certificado", res.tls.subject);
        row(L"Emitido por", res.tls.issuer);
        row(L"Caduca", res.tls.expiry);
        row(L"Validez", res.tls.status, res.tls.valid ? C_GREEN : C_RED);
    }
    r.Put(C_MAGENTA, L"\n\u2500\u2500 TIEMPOS \u2500\u2500\n");
    row(L"DNS", Ms(res.t.dns));
    row(L"Conexión TCP", Ms(res.t.tcp));
    if (res.https) row(L"Saludo TLS", Ms(res.t.tls));
    row(L"Espera (TTFB)", Ms(res.t.wait), C_YELLOW);
    row(L"Descarga", Ms(res.t.down));
    row(L"Total", Ms(res.t.total), C_GREEN);
    r.Put(C_MAGENTA, L"\n\u2500\u2500 TAMAÑOS \u2500\u2500\n");
    row(L"Recibido", Num(res.raw.size()) + L" bytes (cabeceras " + Num(res.headLen) + L")");
    row(L"Cuerpo", Num(res.body.size()) + L" bytes");
    if (!res.bodyNote.empty()) row(L"Nota", res.bodyNote, C_YELLOW);
    if (res.truncated) row(L"Aviso", L"respuesta cortada en 64 MB", C_ORANGE);
    if (!res.redirects.empty()) {
        r.Put(C_MAGENTA, L"\n\u2500\u2500 REDIRECCIONES \u2500\u2500\n");
        for (auto& s : res.redirects) r.Put(C_CYAN, L"  " + s + L"\n");
    }
    r.Put(C_MAGENTA, L"\n\u2500\u2500 PETICIÓN ENVIADA (bytes exactos) \u2500\u2500\n");
    r.Put(C_TEXT2, BytesToText(res.sent.size() > 200000 ? res.sent.substr(0, 200000) : res.sent, ""));
}

static void RenderResponse() {
    Rtf r;
    std::shared_ptr<HttpResult> res = g_tabs.empty() ? nullptr : g_tabs[g_cur].res;
    bool pretty = Checked(g_hPretty);
    if (g_busy && g_tabs[g_cur].id == g_busyTab) r.Put(C_YELLOW, L"Enviando...  (Esc o «Cancelar» para parar)");
    else if (!res) {
        r.Put(C_DIM, L"Aquí sale la respuesta.\n\n");
        r.Put(C_TEXT2, L"1) Escribe o pega la petición a la izquierda (o usa «Desde URL / curl»).\n2) Revisa el destino (host, puerto, HTTPS).\n3) Ctrl+Enter o «Enviar».\n\nCambia lo que quieras (parámetros, cabeceras, cookies, cuerpo) y vuelve a enviar:\n");
        r.Put(C_TEXT2, L"cada envío queda en el historial de la pestaña (\u25C0 \u25B6).");
    } else if (!res->ok) {
        r.Put(C_RED, L"\u2718 " + res->err + L"\n\n");
        PutInfo(r, *res);
    } else {
        if (!res->err.empty()) r.Put(C_ORANGE, L"\u26A0 " + res->err + L"\n\n");
        switch (g_respView) {
        case 0: PutHeaders(r, *res); r.Put(C_TEXT, L"\n"); PutBody(r, *res, pretty); break;
        case 1: PutHeaders(r, *res); PutSecurity(r, *res); break;
        case 2: PutBody(r, *res, pretty); break;
        case 3: r.Put(C_DIM, Fmt(L"Bytes recibidos tal cual (%s bytes, sin descomprimir ni quitar chunked)\n\n", Num(res->raw.size()).c_str())); r.Put(C_TEXT2, HexDump(res->raw)); break;
        case 4: PutInfo(r, *res); break;
        }
    }
    SetRtf(g_hResp, r.Done());
    SetWindowTextW(g_hRCount, L"");
}

// La misma vista "Respuesta" para los paneles de Proxy y Mapa
static void RenderResultTo(HWND re, const std::shared_ptr<HttpResult>& res, const std::wstring& empty, const std::wstring& note = L"") {
    Rtf r;
    if (!note.empty()) r.Put(C_YELLOW, L"\u2139 " + note + L"\n\n");
    if (!res) r.Put(C_DIM, empty);
    else if (!res->ok) { r.Put(C_RED, L"\u2718 " + res->err + L"\n\n"); PutInfo(r, *res); }
    else {
        if (!res->err.empty()) r.Put(C_ORANGE, L"\u26A0 " + res->err + L"\n\n");
        PutHeaders(r, *res);
        r.Put(C_TEXT, L"\n");
        PutBody(r, *res, true);
        if (res->https && !res->tls.status.empty()) {
            r.Put(C_MAGENTA, L"\n\n\u2500\u2500 CERTIFICADO REAL DEL SERVIDOR \u2500\u2500\n");
            r.Put(res->tls.valid ? C_GREEN : C_RED, res->tls.subject + L"  \u00b7  " + res->tls.issuer + L"  \u00b7  " + res->tls.status + L"\n");
        }
    }
    SetRtf(re, r.Done());
}

// ---------------------------------------------------------------------
//  Dash
// ---------------------------------------------------------------------
static void PaintDash(HDC dc, int W, int H) {
    FillSolid(dc, { 0, 0, W, H }, K_BG);
    // Wallpaper difuminado: el trozo que le toca al panel dentro de la ventana
    RECT mc, dr;
    GetClientRect(g_hWnd, &mc);
    GetWindowRect(g_hDash, &dr);
    MapWindowPoints(nullptr, g_hWnd, (POINT*)&dr, 2);
    if (HBITMAP wb = WallFor(dc, mc.right, mc.bottom)) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, wb);
        BitBlt(dc, 0, 0, W, H, m, dr.left, dr.top, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
        FillAlpha(dc, { 0, 0, W, H }, K_BG, 90);
    }
    int gap = S(8), cw = (W - 3 * gap) / 4;
    RECT rc[4];
    for (int i = 0; i < 4; ++i) rc[i] = { i * (cw + gap), 0, i == 3 ? W : i * (cw + gap) + cw, H };
    std::shared_ptr<HttpResult> res = g_tabs.empty() ? nullptr : g_tabs[g_cur].res;
    bool sending = g_busy && !g_tabs.empty() && g_tabs[g_cur].id == g_busyTab;
    int lh = S(18);

    COLORREF sc = sending ? K_YELLOW : !res ? K_DIM : !res->ok ? K_RED : StatusColor(res->status);
    RECT in = Card(dc, rc[0], L"ESTADO", sc);
    if (sending) {
        TextAt(dc, in.left, in.top - S(1), L"\u2026", K_YELLOW, g_hFontBig);
        TextIn(dc, { in.left, in.top + S(30), in.right, in.top + S(30) + lh }, L"Enviando " + Ms(NowMs() - g_busyStart), K_YELLOW, g_hFontSmall);
    } else if (!res) {
        TextAt(dc, in.left, in.top - S(1), L"\u2014", K_DIM, g_hFontBig);
        TextIn(dc, { in.left, in.top + S(30), in.right, in.top + S(30) + lh }, L"Ctrl+Enter para enviar", K_DIM, g_hFontSmall);
    } else if (!res->ok) {
        TextAt(dc, in.left, in.top - S(1), L"ERROR", K_RED, g_hFontBig);
        TextIn(dc, { in.left, in.top + S(30), in.right, in.top + S(30) + 2 * lh }, res->err, K_TEXT, g_hFontSmall);
    } else {
        int w = TextAt(dc, in.left, in.top - S(1), std::to_wstring(res->status), sc, g_hFontBig);
        TextIn(dc, { in.left + w + S(8), in.top + S(4), in.right, in.top + S(26) }, Utf8ToW(res->reason), K_TEXT, g_hFontBold);
        std::wstring kind = res->status >= 500 ? L"error del servidor" : res->status >= 400 ? L"error del cliente / no permitido" : res->status >= 300 ? L"redirección" : L"correcto";
        TextIn(dc, { in.left, in.top + S(30), in.right, in.top + S(30) + lh }, kind + (res->redirects.empty() ? L"" : Fmt(L"  \u00b7  %d redirecciones", (int)res->redirects.size())), K_TEXT2, g_hFontSmall);
        std::string loc = res->Header("Location");
        if (!loc.empty()) TextIn(dc, { in.left, in.top + S(30) + lh, in.right, in.top + S(30) + 2 * lh }, L"\u2192 " + Utf8ToW(loc), K_CYAN, g_hFontSmall);
    }

    in = Card(dc, rc[1], L"TIEMPO", K_YELLOW);
    if (res && !sending) {
        TextAt(dc, in.left, in.top - S(1), Ms(res->t.total), K_YELLOW, g_hFontBig);
        RECT bar = { in.left, in.top + S(32), in.right, in.top + S(40) };
        FillSolid(dc, bar, RGB(38, 44, 56));
        double tot = std::max(1.0, res->t.total);
        struct Seg { double v; COLORREF c; const wchar_t* n; } segs[] = {
            { res->t.dns, K_BLUE, L"DNS" }, { res->t.tcp, K_CYAN, L"TCP" }, { res->t.tls, K_MAGENTA, L"TLS" }, { res->t.wait, K_YELLOW, L"espera" }, { res->t.down, K_GREEN, L"descarga" } };
        int x = bar.left, bw = bar.right - bar.left;
        for (auto& s : segs) { int w = (int)(bw * s.v / tot); if (w > 0) { FillSolid(dc, { x, bar.top, x + w, bar.bottom }, s.c); x += w; } }
        int lx = in.left;
        for (auto& s : segs) {
            if (s.v < 0.5) continue;
            FillSolid(dc, { lx, in.top + S(47), lx + S(8), in.top + S(55) }, s.c);
            lx += S(11) + TextAt(dc, lx + S(11), in.top + S(43), Fmt(L"%s %s", s.n, Ms(s.v).c_str()), K_TEXT2, g_hFontSmall) + S(8);
            if (lx > in.right - S(40)) break;
        }
    } else TextAt(dc, in.left, in.top - S(1), sending ? Ms(NowMs() - g_busyStart) : L"\u2014", sending ? K_YELLOW : K_DIM, g_hFontBig);

    in = Card(dc, rc[2], L"TAMAÑO", K_CYAN);
    if (res && res->ok && !sending) {
        int w = TextAt(dc, in.left, in.top - S(1), FormatBytes((double)res->raw.size()), K_CYAN, g_hFontBig);
        TextAt(dc, in.left + w + S(8), in.top + S(8), L"recibidos", K_TEXT2, g_hFontSmall);
        std::string ct = res->Header("Content-Type");
        TextIn(dc, { in.left, in.top + S(30), in.right, in.top + S(30) + lh }, L"cuerpo " + Num(res->body.size()) + L" B  \u00b7  " + (ct.empty() ? L"sin tipo" : Utf8ToW(ct)), K_TEXT, g_hFontSmall);
        if (!res->bodyNote.empty()) TextIn(dc, { in.left, in.top + S(30) + lh, in.right, in.top + S(30) + 2 * lh }, res->bodyNote, K_YELLOW, g_hFontSmall);
    } else TextAt(dc, in.left, in.top - S(1), L"\u2014", K_DIM, g_hFontBig);

    COLORREF cc = res && res->https ? (res->tls.valid ? K_GREEN : K_RED) : K_ACCENT;
    in = Card(dc, rc[3], L"CONEXIÓN", cc);
    if (res && !sending) {
        TextIn(dc, { in.left, in.top, in.right, in.top + S(22) }, (res->ip.empty() ? res->host : res->ip) + Fmt(L"  :%d", res->port), K_TEXT, g_hFontBold);
        if (res->https && !res->tls.proto.empty()) {
            TextIn(dc, { in.left, in.top + S(22), in.right, in.top + S(22) + lh }, res->tls.proto + L"  \u00b7  " + res->tls.cipher, K_AQUA, g_hFontSmall);
            TextIn(dc, { in.left, in.top + S(22) + lh, in.right, in.top + S(22) + 2 * lh }, L"cert. " + res->tls.subject + L"  \u00b7  " + res->tls.status, res->tls.valid ? K_TEXT2 : K_RED, g_hFontSmall);
        } else TextIn(dc, { in.left, in.top + S(22), in.right, in.top + S(22) + lh }, res->https ? L"" : L"HTTP sin cifrar", K_ORANGE, g_hFontSmall);
    } else TextIn(dc, { in.left, in.top, in.right, in.top + S(22) }, L"\u2014", K_DIM, g_hFontBold);
}
static LRESULT CALLBACK DashProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        if (rc.right > 0 && rc.bottom > 0) {
            HDC dc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ ob = SelectObject(dc, bmp);
            SetBkMode(dc, TRANSPARENT);
            PaintDash(dc, rc.right, rc.bottom);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, ob);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Diálogo para pedir texto (URL / curl)
// ---------------------------------------------------------------------
static struct { HWND dlg, edit; bool done, ok; std::wstring val; } g_pr;
static LRESULT CALLBACK PromptProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_COMMAND:
        if (HIWORD(wp) != BN_CLICKED) break;
        if (LOWORD(wp) == IDOK) { g_pr.val = GetText(g_pr.edit); g_pr.ok = true; g_pr.done = true; return 0; }
        if (LOWORD(wp) == IDCANCEL) { g_pr.done = true; return 0; }
        break;
    case WM_CLOSE: g_pr.done = true; return 0;
    case WM_ERASEBKGND: { RECT rc; GetClientRect(h, &rc); FillRect((HDC)wp, &rc, g_kBg); return 1; }
    case WM_CTLCOLOREDIT: case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN: return DarkCtlColor(m, wp, lp);
    }
    return DefWindowProcW(h, m, wp, lp);
}
static bool Prompt(const std::wstring& title, const std::wstring& label, std::wstring& val) {
    RECT r = { 0, 0, S(640), S(330) };
    AdjustWindowRectEx(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    RECT mr;
    GetWindowRect(g_hWnd, &mr);
    int w = r.right - r.left, h = r.bottom - r.top;
    HWND d = CreateWindowExW(WS_EX_DLGMODALFRAME, L"RPPrompt", title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU,
                             mr.left + (mr.right - mr.left - w) / 2, mr.top + (mr.bottom - mr.top - h) / 3, w, h, g_hWnd, nullptr, g_hInst, nullptr);
    auto mk = [&](const wchar_t* cls, const wchar_t* t, DWORD st, int x, int y, int cw, int chh, int id, DWORD ex = 0) {
        HWND c = CreateWindowExW(ex, cls, t, WS_CHILD | WS_VISIBLE | st, S(x), S(y), S(cw), S(chh), d, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        SendMessageW(c, WM_SETFONT, (WPARAM)g_hFont, TRUE);
        return c;
    };
    mk(L"STATIC", label.c_str(), SS_LEFT, 16, 12, 608, 40, 0);
    g_pr.edit = mk(L"EDIT", val.c_str(), ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 16, 56, 608, 214, 100, WS_EX_CLIENTEDGE);
    SendMessageW(g_pr.edit, WM_SETFONT, (WPARAM)g_hMono, TRUE);
    mk(L"BUTTON", L"Aceptar", BS_DEFPUSHBUTTON | WS_TABSTOP, 412, 282, 100, 32, IDOK);
    mk(L"BUTTON", L"Cancelar", BS_PUSHBUTTON | WS_TABSTOP, 524, 282, 100, 32, IDCANCEL);
    DarkApply(d);
    g_pr.dlg = d;
    g_pr.done = g_pr.ok = false;
    ShowWindow(d, SW_SHOW);
    SetFocus(g_pr.edit);
    SendMessageW(g_pr.edit, EM_SETSEL, 0, -1);
    EnableWindow(g_hWnd, FALSE);
    MSG msg;
    while (!g_pr.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && GetKeyState(VK_CONTROL) < 0) { SendMessageW(d, WM_COMMAND, IDOK, 0); continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == 'A' && GetKeyState(VK_CONTROL) < 0 && msg.hwnd == g_pr.edit) { SendMessageW(g_pr.edit, EM_SETSEL, 0, -1); continue; }
        if (!IsDialogMessageW(d, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(g_hWnd, TRUE);
    DestroyWindow(d);
    SetForegroundWindow(g_hWnd);
    if (g_pr.ok) val = g_pr.val;
    return g_pr.ok;
}

// ---------------------------------------------------------------------
//  Pestañas de peticiones y sesión
// ---------------------------------------------------------------------
static std::wstring TabTitle(const RTab& t, int i) {
    std::wstring first = t.req.substr(0, t.req.find(L'\n'));
    size_t a = first.find(L' '), b = first.find(L' ', a + 1);
    std::wstring m = first.substr(0, a), path = a == std::wstring::npos ? L"" : first.substr(a + 1, b == std::wstring::npos ? std::wstring::npos : b - a - 1);
    if (path.size() > 18) path = path.substr(0, 17) + L"\u2026";
    return Fmt(L"%d  %s %s", i + 1, m.c_str(), path.c_str());
}
static void SaveCurTab() {
    if (g_tabs.empty()) return;
    RTab& t = g_tabs[g_cur];
    t.req = GetText(g_hReq);
    t.host = TrimSpaces(GetText(g_hHost));
    t.port = _wtoi(GetText(g_hPort).c_str());
    t.https = Checked(g_hHttps);
}
static void RefreshTabTitles() {
    for (int i = 0; i < (int)g_tabs.size(); ++i) {
        std::wstring s = TabTitle(g_tabs[i], i);
        TCITEMW ti = {};
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)s.c_str();
        TabCtrl_SetItem(g_hReqTabs, i, &ti);
    }
    InvalidateRect(g_hReqTabs, nullptr, FALSE);
}
static void UpdateStatus();
static void LoadTab(int i) {
    g_cur = std::max(0, std::min((int)g_tabs.size() - 1, i));
    RTab& t = g_tabs[g_cur];
    SetWindowTextW(g_hReq, t.req.c_str());
    SetWindowTextW(g_hHost, t.host.c_str());
    SetWindowTextW(g_hPort, std::to_wstring(t.port).c_str());
    Check(g_hHttps, t.https);
    TabCtrl_SetCurSel(g_hReqTabs, g_cur);
    RenderResponse();
    InvalidateRect(g_hDash, nullptr, FALSE);
    UpdateStatus();
}
static void AddTab(const std::wstring& req, const std::wstring& host, int port, bool https, bool select = true) {
    RTab t;
    t.id = g_nextTabId++;
    t.req = req;
    t.host = host;
    t.port = port;
    t.https = https;
    g_tabs.push_back(t);
    TCITEMW ti = {};
    ti.mask = TCIF_TEXT;
    std::wstring s = TabTitle(t, (int)g_tabs.size() - 1);
    ti.pszText = (LPWSTR)s.c_str();
    TabCtrl_InsertItem(g_hReqTabs, (int)g_tabs.size() - 1, &ti);
    if (select) { SaveCurTab(); LoadTab((int)g_tabs.size() - 1); }
}
static void CloseTab() {
    if (g_tabs.size() <= 1) {
        Url u = ParseUrl(L"https://example.com/");
        g_tabs[0] = RTab();
        g_tabs[0].id = g_nextTabId++;
        g_tabs[0].req = RequestFromUrl(u);
        LoadTab(0);
        RefreshTabTitles();
        return;
    }
    g_tabs.erase(g_tabs.begin() + g_cur);
    TabCtrl_DeleteItem(g_hReqTabs, g_cur);
    RefreshTabTitles();
    LoadTab(std::min(g_cur, (int)g_tabs.size() - 1));
}

static std::wstring SessionPath() {
    PWSTR p = nullptr;
    std::wstring r;
    if (SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p) == S_OK) r = std::wstring(p) + L"\\tio.sistemas\\Repetidor";
    if (p) CoTaskMemFree(p);
    return r;
}
static void SaveSession() {
    SaveCurTab();
    std::wstring dir = SessionPath();
    if (dir.empty()) return;
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    std::wstring o = L"REPETIDOR-SESION 1\r\n";
    for (auto& t : g_tabs) {
        o += Fmt(L"@@PESTANA|%s|%d|%d\r\n", t.host.c_str(), t.port, t.https ? 1 : 0);
        o += t.req;
        if (!t.req.empty() && t.req.back() != L'\n') o += L"\r\n";
        o += L"@@FIN\r\n";
    }
    std::string u = WToUtf8(o);
    HANDLE f = CreateFileW((dir + L"\\sesion.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
}
static bool LoadSession() {
    std::wstring dir = SessionPath();
    if (dir.empty()) return false;
    std::wstring s = ReadTextFile(dir + L"\\sesion.txt");
    if (s.compare(0, 18, L"REPETIDOR-SESION 1") != 0) return false;
    auto lines = SplitLines(s);
    bool any = false;
    for (size_t i = 1; i < lines.size(); ++i) {
        if (lines[i].compare(0, 10, L"@@PESTANA|") != 0) continue;
        std::wstring hdr = lines[i].substr(10);
        size_t a = hdr.find(L'|'), b = hdr.find(L'|', a + 1);
        std::wstring host = hdr.substr(0, a);
        int port = _wtoi(hdr.c_str() + a + 1);
        bool https = b != std::wstring::npos && hdr[b + 1] == L'1';
        std::wstring req;
        for (++i; i < lines.size() && lines[i] != L"@@FIN"; ++i) req += lines[i] + L"\r\n";
        AddTab(req, host, port, https, false);
        any = true;
    }
    return any;
}

// ---------------------------------------------------------------------
//  Enviar
// ---------------------------------------------------------------------
static void Send() {
    if (g_busy || g_tabs.empty()) return;
    SaveCurTab();
    RTab& t = g_tabs[g_cur];
    std::string method, hostHdr;
    bool fix = Checked(g_hFixCL);
    std::string raw = PrepareRequest(t.req, fix, method, hostHdr);
    if (method.empty()) { g_msg = L"La petición está vacía"; UpdateStatus(); return; }
    if (t.host.empty() && !hostHdr.empty()) {   // destino desde la cabecera Host
        Url u = ParseUrl((t.https ? L"https://" : L"http://") + Utf8ToW(hostHdr));
        if (u.ok) { t.host = u.host; t.port = u.port; SetWindowTextW(g_hHost, t.host.c_str()); SetWindowTextW(g_hPort, std::to_wstring(t.port).c_str()); }
    }
    if (t.host.empty()) { g_msg = L"Falta el destino (host)"; UpdateStatus(); SetFocus(g_hHost); return; }
    if (t.port <= 0 || t.port > 65535) { t.port = t.https ? 443 : 80; SetWindowTextW(g_hPort, std::to_wstring(t.port).c_str()); }
    // Si se corrigió el Content-Length, se refleja en el editor (como hace Burp)
    if (fix) {
        std::wstring fixed = Utf8ToW(raw);
        std::wstring cur = t.req;
        auto clOf = [](const std::wstring& s) { std::wstring l = Lower(s); size_t p = l.find(L"\ncontent-length:"); return p == std::wstring::npos ? std::wstring() : TrimSpaces(s.substr(p + 16, s.find(L'\n', p + 1) - p - 16)); };
        if (clOf(fixed) != clOf(cur)) {
            DWORD a = 0, b = 0;
            SendMessageW(g_hReq, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
            int top = (int)SendMessageW(g_hReq, EM_GETFIRSTVISIBLELINE, 0, 0);
            SetWindowTextW(g_hReq, fixed.c_str());
            SendMessageW(g_hReq, EM_SETSEL, a, b);
            SendMessageW(g_hReq, EM_LINESCROLL, 0, top);
            t.req = fixed;
        }
    }
    ReqSpec q;
    q.host = t.host;
    q.port = t.port;
    q.https = t.https;
    q.ignoreCert = Checked(g_hInsecure);
    q.follow = Checked(g_hFollow);
    q.raw = raw;
    q.method = method;
    auto* p = new Pending{ ++g_gen, t.id, t.req, t.host, t.port, t.https, new HttpResult() };
    g_busy = true;
    g_busyTab = t.id;
    g_busyStart = NowMs();
    g_netCancel = false;
    g_msg = Fmt(L"Enviando a %s:%d...", t.host.c_str(), t.port);
    std::thread([q, p]() {
        RunRequest(q, *p->r);
        if (!PostMessageW(g_hWnd, WM_APP_RESP, 0, (LPARAM)p)) { delete p->r; delete p; }
    }).detach();
    RefreshTabTitles();
    RenderResponse();
    InvalidateRect(g_hDash, nullptr, FALSE);
    UpdateStatus();
}
static void CancelSend() {
    if (!g_busy) return;
    g_netCancel = true;
    SOCKET s = g_netSock;
    if (s != INVALID_SOCKET) shutdown(s, SD_BOTH);
    g_msg = L"Cancelando...";
    UpdateStatus();
}
static void OnResponse(Pending* p) {
    std::shared_ptr<HttpResult> res(p->r);
    g_busy = false;
    for (int i = 0; i < (int)g_tabs.size(); ++i) {
        RTab& t = g_tabs[i];
        if (t.id != p->tabId) continue;
        t.hist.push_back({ p->text, p->host, p->port, p->https, res });
        if (t.hist.size() > 100) t.hist.erase(t.hist.begin());
        t.histPos = (int)t.hist.size() - 1;
        t.res = res;
        if (i == g_cur) RenderResponse();
    }
    g_msg = res->ok ? Fmt(L"%d %s  \u00b7  %s  \u00b7  %s", res->status, Utf8ToW(res->reason).c_str(), FormatBytes((double)res->raw.size()).c_str(), Ms(res->t.total).c_str())
                    : L"Error: " + res->err;
    delete p;
    SaveSession();
    InvalidateRect(g_hDash, nullptr, FALSE);
    UpdateStatus();
}
static void HistMove(int d) {
    if (g_tabs.empty()) return;
    RTab& t = g_tabs[g_cur];
    int np = t.histPos + d;
    if (np < 0 || np >= (int)t.hist.size()) { MessageBeep(MB_OK); return; }
    t.histPos = np;
    const Exch& e = t.hist[np];
    t.req = e.text;
    t.host = e.host;
    t.port = e.port;
    t.https = e.https;
    t.res = e.res;
    LoadTab(g_cur);
    g_msg = Fmt(L"Historial %d de %d", np + 1, (int)t.hist.size());
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  Buscar en la respuesta
// ---------------------------------------------------------------------
static void FindInResp(bool fromStart) {
    std::wstring q = GetText(g_hRSearch);
    if (q.empty()) { SetWindowTextW(g_hRCount, L""); return; }
    FINDTEXTEXW ft = {};
    ft.lpstrText = q.c_str();
    // Contar
    int count = 0;
    ft.chrg.cpMin = 0;
    ft.chrg.cpMax = -1;
    while (count < 100000) {
        LONG r = (LONG)SendMessageW(g_hResp, EM_FINDTEXTEXW, FR_DOWN, (LPARAM)&ft);
        if (r < 0) break;
        count++;
        ft.chrg.cpMin = ft.chrgText.cpMax;
    }
    CHARRANGE sel;
    SendMessageW(g_hResp, EM_EXGETSEL, 0, (LPARAM)&sel);
    ft.chrg.cpMin = fromStart ? 0 : sel.cpMax;
    ft.chrg.cpMax = -1;
    LONG r = (LONG)SendMessageW(g_hResp, EM_FINDTEXTEXW, FR_DOWN, (LPARAM)&ft);
    if (r < 0 && !fromStart) { ft.chrg.cpMin = 0; r = (LONG)SendMessageW(g_hResp, EM_FINDTEXTEXW, FR_DOWN, (LPARAM)&ft); }
    if (r >= 0) {
        SendMessageW(g_hResp, EM_EXSETSEL, 0, (LPARAM)&ft.chrgText);
        SendMessageW(g_hResp, EM_SCROLLCARET, 0, 0);
    }
    SetWindowTextW(g_hRCount, count ? Fmt(L"%d", count).c_str() : L"0");
}

// ---------------------------------------------------------------------
//  Decodificador
// ---------------------------------------------------------------------
static const wchar_t* kDecNames[] = { L"URL codificar", L"URL decodificar", L"Base64 codificar", L"Base64 decodificar", L"HTML codificar", L"HTML decodificar",
                                      L"Hex codificar", L"Hex decodificar", L"Ver JWT", L"MD5 / SHA-1 / SHA-256", L"\\u y \\x decodificar", L"Contar / longitud" };
static const int kDecN = sizeof(kDecNames) / sizeof(kDecNames[0]);

static std::wstring BytesOut(const std::string& b) {
    if (b.empty()) return L"";
    if (!LooksBinary(b) && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, b.data(), (int)b.size(), nullptr, 0) > 0) return CRLF(Utf8ToW(b));
    return L"(binario, " + Num(b.size()) + L" bytes)\r\n" + CRLF(HexDump(b, 1 << 20));
}
static bool B64Dec(std::string in, std::string& out) {
    out.clear();
    std::string s;
    for (char c : in) { if (c == '-') c = '+'; else if (c == '_') c = '/'; if (isalnum((unsigned char)c) || c == '+' || c == '/') s += c; else if (c == '=' || isspace((unsigned char)c)) continue; else return false; }
    uint32_t v = 0;
    int bits = 0;
    for (char c : s) {
        int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : 63;
        v = (v << 6) | d;
        bits += 6;
        if (bits >= 8) { bits -= 8; out += (char)((v >> bits) & 0xFF); }
    }
    return true;
}
static std::wstring HashesOf(const std::string& d) {
    std::wstring o;
    const wchar_t* algs[3] = { BCRYPT_MD5_ALGORITHM, BCRYPT_SHA1_ALGORITHM, BCRYPT_SHA256_ALGORITHM };
    const wchar_t* lab[3] = { L"MD5    ", L"SHA-1  ", L"SHA-256" };
    for (int i = 0; i < 3; ++i) {
        BCRYPT_ALG_HANDLE a = nullptr;
        BCRYPT_HASH_HANDLE h = nullptr;
        uint8_t dg[64];
        DWORD dl = 0, cb = 0;
        if (BCryptOpenAlgorithmProvider(&a, algs[i], nullptr, 0) != 0) continue;
        BCryptGetProperty(a, BCRYPT_HASH_LENGTH, (PUCHAR)&dl, sizeof(dl), &cb, 0);
        BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0);
        BCryptHashData(h, (PUCHAR)d.data(), (ULONG)d.size(), 0);
        BCryptFinishHash(h, dg, dl, 0);
        BCryptDestroyHash(h);
        BCryptCloseAlgorithmProvider(a, 0);
        o += std::wstring(lab[i]) + L"  ";
        for (DWORD k = 0; k < dl; ++k) o += Fmt(L"%02x", dg[k]);
        o += L"\r\n";
    }
    return o;
}
static void Decode(int op) {
    std::wstring in = GetText(g_hDecIn);
    std::string b = WToUtf8(in);
    std::wstring out;
    switch (op) {
    case 0: {
        std::string o;
        for (unsigned char c : b) { if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c; else { char t[4]; sprintf(t, "%%%02X", c); o += t; } }
        out = Utf8ToW(o);
        break;
    }
    case 1: {
        std::string o;
        for (size_t i = 0; i < b.size(); ++i) {
            if (b[i] == '%' && i + 2 < b.size() && isxdigit((unsigned char)b[i + 1]) && isxdigit((unsigned char)b[i + 2])) { o += (char)strtol(b.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
            else if (b[i] == '+') o += ' ';
            else o += b[i];
        }
        out = BytesOut(o);
        break;
    }
    case 2: out = Utf8ToW(B64Enc(b)); break;
    case 3: { std::string o; out = B64Dec(b, o) ? BytesOut(o) : L"No es Base64 válido"; break; }
    case 4:
        for (wchar_t c : in) {
            if (c == L'&') out += L"&amp;"; else if (c == L'<') out += L"&lt;"; else if (c == L'>') out += L"&gt;"; else if (c == L'"') out += L"&quot;"; else if (c == L'\'') out += L"&#39;"; else out += c;
        }
        break;
    case 5:
        for (size_t i = 0; i < in.size(); ++i) {
            if (in[i] == L'&') {
                size_t e = in.find(L';', i);
                if (e != std::wstring::npos && e - i < 12) {
                    std::wstring ent = in.substr(i + 1, e - i - 1);
                    wchar_t ch = 0;
                    if (ent == L"amp") ch = L'&'; else if (ent == L"lt") ch = L'<'; else if (ent == L"gt") ch = L'>'; else if (ent == L"quot") ch = L'"'; else if (ent == L"apos") ch = L'\''; else if (ent == L"nbsp") ch = 0xA0;
                    else if (!ent.empty() && ent[0] == L'#') ch = (wchar_t)((ent.size() > 1 && (ent[1] == L'x' || ent[1] == L'X')) ? wcstoul(ent.c_str() + 2, nullptr, 16) : wcstoul(ent.c_str() + 1, nullptr, 10));
                    if (ch) { out += ch; i = e; continue; }
                }
            }
            out += in[i];
        }
        break;
    case 6: for (unsigned char c : b) out += Fmt(L"%02x", c); break;
    case 7: {
        std::string o, hx;
        for (char c : b) if (isxdigit((unsigned char)c)) hx += c;
        for (size_t i = 0; i + 1 < hx.size(); i += 2) o += (char)strtol(hx.substr(i, 2).c_str(), nullptr, 16);
        out = hx.empty() ? L"No hay dígitos hex" : BytesOut(o);
        break;
    }
    case 8: {   // JWT: cabecera.carga.firma
        std::string t = TrimA(b);
        if (t.compare(0, 7, "Bearer ") == 0) t = t.substr(7);
        size_t p1 = t.find('.'), p2 = t.find('.', p1 + 1);
        if (p1 == std::string::npos || p2 == std::string::npos) { out = L"No parece un JWT (debe tener 3 partes separadas por puntos)"; break; }
        std::string h, pl;
        B64Dec(t.substr(0, p1), h);
        B64Dec(t.substr(p1 + 1, p2 - p1 - 1), pl);
        out = L"CABECERA\r\n" + CRLF(PrettyJson(Utf8ToW(h))) + L"\r\n\r\nCARGA (payload)\r\n" + CRLF(PrettyJson(Utf8ToW(pl)));
        for (const char* k : { "exp", "iat", "nbf" }) {
            size_t p = pl.find(std::string("\"") + k + "\"");
            if (p == std::string::npos) continue;
            p = pl.find(':', p);
            long long v = p == std::string::npos ? 0 : atoll(pl.c_str() + p + 1);
            if (v <= 0) continue;
            ULARGE_INTEGER u;
            u.QuadPart = (uint64_t)v * 10000000ULL + 116444736000000000ULL;
            FILETIME ft = { u.LowPart, u.HighPart }, lf;
            SYSTEMTIME st;
            FileTimeToLocalFileTime(&ft, &lf);
            FileTimeToSystemTime(&lf, &st);
            time_t now = time(nullptr);
            out += Fmt(L"\r\n%S = %04d-%02d-%02d %02d:%02d:%02d%s", k, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                       std::string(k) == "exp" ? (v < now ? L"   \u2718 CADUCADO" : L"   \u2714 vigente") : L"");
        }
        std::string alg = LowerA(h);
        out += L"\r\n\r\nFIRMA: " + Utf8ToW(t.substr(p2 + 1)) + (alg.find("\"none\"") != std::string::npos ? L"\r\n\u26A0 alg = none: token SIN firma" : L"");
        break;
    }
    case 9: out = HashesOf(b); break;
    case 10:
        for (size_t i = 0; i < in.size(); ++i) {
            if (in[i] == L'\\' && i + 5 < in.size() + 0 && in[i + 1] == L'u') { out += (wchar_t)wcstoul(in.substr(i + 2, 4).c_str(), nullptr, 16); i += 5; }
            else if (in[i] == L'\\' && i + 3 < in.size() + 0 && in[i + 1] == L'x') { out += (wchar_t)wcstoul(in.substr(i + 2, 2).c_str(), nullptr, 16); i += 3; }
            else if (in[i] == L'\\' && i + 1 < in.size() && in[i + 1] == L'n') { out += L"\r\n"; ++i; }
            else out += in[i];
        }
        break;
    case 11: {
        size_t lines = in.empty() ? 0 : std::count(in.begin(), in.end(), L'\n') + 1;
        out = Fmt(L"Caracteres: %s\r\nBytes UTF-8: %s\r\nLíneas: %s\r\nPalabras: ", Num(in.size()).c_str(), Num(b.size()).c_str(), Num(lines).c_str());
        size_t words = 0;
        bool inw = false;
        for (wchar_t c : in) { bool sp = iswspace(c) != 0; if (!sp && !inw) words++; inw = !sp; }
        out += Num(words);
        break;
    }
    }
    SetWindowTextW(g_hDecOut, out.c_str());
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static void UpdateStatus() {
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    set(0, Fmt(L"%d pestañas", (int)g_tabs.size()));
    if (!g_tabs.empty()) {
        RTab& t = g_tabs[g_cur];
        set(1, t.hist.empty() ? L"sin envíos" : Fmt(L"envío %d de %d", t.histPos + 1, (int)t.hist.size()));
        EnableWindow(g_hBack, t.histPos > 0);
        EnableWindow(g_hFwd, t.histPos + 1 < (int)t.hist.size());
    }
    set(2, g_msg);
    set(3, kCredit);
    EnableWindow(g_hSend, !g_busy);
    EnableWindow(g_hCancel, g_busy);
}

static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}
static void AddTabItem(HWND tc, int i, const wchar_t* t) { TCITEMW ti = {}; ti.mask = TCIF_TEXT; ti.pszText = (LPWSTR)t; TabCtrl_InsertItem(tc, i, &ti); }

#include "paneles.h"

// Modos: 0 Repetidor · 1 Proxy · 2 Mapa del sitio · 3 Decodificador
static void ShowMode(int m) {
    g_mode = m;
    if (TabCtrl_GetCurSel(g_hModeTabs) != m) TabCtrl_SetCurSel(g_hModeTabs, m);
    HWND rep[] = { g_hReqTabs, g_hNewTab, g_hCloseTab, g_hImport, g_hToCurl, g_hSend, g_hCancel, g_hBack, g_hFwd, g_hLblHost, g_hHost, g_hPort, g_hHttps, g_hInsecure,
                   g_hFollow, g_hFixCL, g_hDash, g_hLblReq, g_hReq, g_hRespTabs, g_hPretty, g_hWrap, g_hRSearch, g_hRNext, g_hRCount, g_hResp };
    for (HWND h : rep) ShowWindow(h, m == 0 ? SW_SHOW : SW_HIDE);
    HWND dec[] = { g_hDecIn, g_hDecOut, g_hDecUse, g_hLblDecIn, g_hLblDecOut };
    for (HWND h : dec) ShowWindow(h, m == 3 ? SW_SHOW : SW_HIDE);
    for (HWND h : g_hDecBtns) ShowWindow(h, m == 3 ? SW_SHOW : SW_HIDE);
    PanelsShow(m);
    if (m == 0) SetFocus(g_hReq);
    else if (m == 3) SetFocus(g_hDecIn);
}

static void CreateControls() {
    g_hModeTabs = MakeChild(WC_TABCONTROLW, L"", 0, IDC_MODETABS);
    AddTabItem(g_hModeTabs, 0, L"  Repetidor  ");
    AddTabItem(g_hModeTabs, 1, L"  Proxy (navegador)  ");
    AddTabItem(g_hModeTabs, 2, L"  Mapa del sitio  ");
    AddTabItem(g_hModeTabs, 3, L"  Decodificador  ");
    g_hHelp = MakeChild(L"BUTTON", L"?", BS_PUSHBUTTON, IDC_HELPBTN);

    g_hReqTabs = MakeChild(WC_TABCONTROLW, L"", TCS_SINGLELINE, IDC_REQTABS);
    g_hNewTab = MakeChild(L"BUTTON", L"+ Nueva", BS_PUSHBUTTON, IDC_NEWTAB);
    g_hCloseTab = MakeChild(L"BUTTON", L"\u2715 Cerrar", BS_PUSHBUTTON, IDC_CLOSETAB);
    g_hImport = MakeChild(L"BUTTON", L"Desde URL / curl...", BS_PUSHBUTTON, IDC_IMPORT);
    g_hToCurl = MakeChild(L"BUTTON", L"Copiar como curl", BS_PUSHBUTTON, IDC_TOCURL);

    g_hSend = MakeChild(L"BUTTON", L"\u25B6  Enviar", BS_PUSHBUTTON, IDC_SEND);
    g_hCancel = MakeChild(L"BUTTON", L"\u25A0 Cancelar", BS_PUSHBUTTON, IDC_CANCEL);
    g_hBack = MakeChild(L"BUTTON", L"\u25C0", BS_PUSHBUTTON, IDC_BACK);
    g_hFwd = MakeChild(L"BUTTON", L"\u25B6", BS_PUSHBUTTON, IDC_FWD);
    g_hLblHost = MakeChild(L"STATIC", L"Destino:", SS_RIGHT, IDC_LBLHOST);
    g_hHost = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_HOST, WS_EX_CLIENTEDGE);
    SendMessageW(g_hHost, EM_SETCUEBANNER, TRUE, (LPARAM)L"host o IP");
    g_hPort = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, IDC_PORT, WS_EX_CLIENTEDGE);
    g_hHttps = MakeChild(L"BUTTON", L"HTTPS", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_HTTPS);
    g_hInsecure = MakeChild(L"BUTTON", L"Ignorar certificado", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_INSECURE);
    g_hFollow = MakeChild(L"BUTTON", L"Seguir redirecciones", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_FOLLOW);
    g_hFixCL = MakeChild(L"BUTTON", L"Content-Length auto", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_FIXCL);
    Check(g_hInsecure, RegGet(L"IgnorarCert", 0) != 0);
    Check(g_hFollow, RegGet(L"Seguir", 0) != 0);
    Check(g_hFixCL, RegGet(L"FixCL", 1) != 0);

    g_hDash = CreateWindowExW(0, L"RPDash", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_DASH, g_hInst, nullptr);
    g_hLblReq = MakeChild(L"STATIC", L"PETICIÓN   (se envía tal cual  \u00b7  Ctrl+Enter)", SS_LEFT, IDC_LBLREQ);
    g_hReq = MakeChild(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_WANTRETURN | ES_NOHIDESEL | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP, IDC_REQ, WS_EX_CLIENTEDGE);
    SendMessageW(g_hReq, WM_SETFONT, (WPARAM)g_hMono, TRUE);
    SendMessageW(g_hReq, EM_SETLIMITTEXT, 32 << 20, 0);
    g_hRespTabs = MakeChild(WC_TABCONTROLW, L"", 0, IDC_RESPTABS);
    const wchar_t* rt[] = { L"Respuesta", L"Seguridad", L"Cuerpo", L"Hex", L"Info" };
    for (int i = 0; i < 5; ++i) AddTabItem(g_hRespTabs, i, rt[i]);
    g_hPretty = MakeChild(L"BUTTON", L"JSON bonito", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_PRETTY);
    Check(g_hPretty, RegGet(L"Bonito", 1) != 0);
    g_hWrap = MakeChild(L"BUTTON", L"Ajustar líneas", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_WRAP);
    Check(g_hWrap, RegGet(L"Ajustar", 0) != 0);
    g_hRSearch = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_RSEARCH, WS_EX_CLIENTEDGE);
    SendMessageW(g_hRSearch, EM_SETCUEBANNER, TRUE, (LPARAM)L"buscar en la respuesta (Ctrl+F)");
    g_hRNext = MakeChild(L"BUTTON", L"\u25BC", BS_PUSHBUTTON, IDC_RNEXT);
    g_hRCount = MakeChild(L"STATIC", L"", SS_CENTER, IDC_RCOUNT);
    g_hResp = CreateWindowExW(WS_EX_CLIENTEDGE, MSFTEDIT_CLASS, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_NOHIDESEL | ES_AUTOVSCROLL | ES_AUTOHSCROLL,
                              0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_RESP, g_hInst, nullptr);
    SendMessageW(g_hResp, EM_SETBKGNDCOLOR, 0, K_INPUT);
    SendMessageW(g_hResp, EM_EXLIMITTEXT, 0, 64 << 20);
    SendMessageW(g_hResp, EM_SETTARGETDEVICE, 0, Checked(g_hWrap) ? 0 : 1);   // ajuste de línea opcional
    if (g_kBuild >= 17763) SetWindowTheme(g_hResp, L"DarkMode_Explorer", nullptr);

    g_hLblDecIn = MakeChild(L"STATIC", L"ENTRADA  (pega aquí el texto)", SS_LEFT, IDC_LBLDECIN);
    g_hDecIn = MakeChild(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP, IDC_DECIN, WS_EX_CLIENTEDGE);
    SendMessageW(g_hDecIn, WM_SETFONT, (WPARAM)g_hMono, TRUE);
    SendMessageW(g_hDecIn, EM_SETLIMITTEXT, 16 << 20, 0);
    for (int i = 0; i < kDecN; ++i) g_hDecBtns.push_back(MakeChild(L"BUTTON", kDecNames[i], BS_PUSHBUTTON, IDC_DEC0 + i));
    g_hLblDecOut = MakeChild(L"STATIC", L"SALIDA", SS_LEFT, IDC_LBLDECOUT);
    g_hDecOut = MakeChild(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP, IDC_DECOUT, WS_EX_CLIENTEDGE);
    SendMessageW(g_hDecOut, WM_SETFONT, (WPARAM)g_hMono, TRUE);
    SendMessageW(g_hDecOut, EM_SETLIMITTEXT, 32 << 20, 0);
    g_hDecUse = MakeChild(L"BUTTON", L"\u2191 Usar la salida como entrada", BS_PUSHBUTTON, IDC_DECUSE);
    PanelsCreate();

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom, pad = S(10), bh = S(30), gap = S(6);
    int y = pad;
    MoveWindow(g_hModeTabs, pad, y, S(560), S(30), TRUE);
    MoveWindow(g_hHelp, W - pad - S(34), y, S(34), bh, TRUE);
    y += S(36);
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int bottom = H - (sr.bottom - sr.top) - S(6);
    PanelsLayout(W, y, bottom);
    // Repetidor
    int bx = W - pad;
    struct { HWND h; int w; } right[] = { { g_hToCurl, 140 }, { g_hImport, 160 }, { g_hCloseTab, 90 }, { g_hNewTab, 86 } };
    for (auto& b : right) { bx -= S(b.w); MoveWindow(b.h, bx, y, S(b.w), bh, TRUE); bx -= gap; }
    MoveWindow(g_hReqTabs, pad, y, bx - pad - gap, S(30), TRUE);
    y += bh + gap + S(2);
    int x = pad;
    auto put = [&](HWND h, int w, int hh = 0, int dy = 0) { MoveWindow(h, x, y + dy, S(w), hh ? hh : bh, TRUE); x += S(w) + gap; };
    put(g_hSend, 110); put(g_hCancel, 100); put(g_hBack, 36); put(g_hFwd, 36);
    x += S(8);
    put(g_hLblHost, 62, S(22), S(6));
    put(g_hHost, 240, S(30));
    put(g_hPort, 64, S(30));
    put(g_hHttps, 76, S(26), S(2));
    put(g_hInsecure, 156, S(26), S(2));
    put(g_hFollow, 166, S(26), S(2));
    put(g_hFixCL, 166, S(26), S(2));
    y += bh + gap + S(2);
    int dashH = S(92);
    MoveWindow(g_hDash, pad, y, W - 2 * pad, dashH, TRUE);
    y += dashH + gap + S(2);
    int lw = (W - 2 * pad - gap) * 42 / 100, rx = pad + lw + gap, rw = W - pad - rx;
    MoveWindow(g_hLblReq, pad, y + S(7), lw, S(20), TRUE);
    MoveWindow(g_hReq, pad, y + S(32), lw, bottom - y - S(32), TRUE);
    int sw = S(180);
    MoveWindow(g_hRCount, rx + rw - S(44), y + S(7), S(44), S(20), TRUE);
    MoveWindow(g_hRNext, rx + rw - S(44) - S(32), y + S(1), S(30), S(28), TRUE);
    MoveWindow(g_hRSearch, rx + rw - S(44) - S(32) - gap - sw, y + S(1), sw, S(28), TRUE);
    MoveWindow(g_hPretty, rx + rw - S(44) - S(32) - gap - sw - gap - S(110), y + S(2), S(110), S(26), TRUE);
    MoveWindow(g_hWrap, rx + rw - S(44) - S(32) - gap - sw - gap - S(110) - gap - S(118), y + S(2), S(118), S(26), TRUE);
    MoveWindow(g_hRespTabs, rx, y, rw - S(44) - S(32) - gap - sw - gap - S(110) - gap - S(118) - gap, S(30), TRUE);
    MoveWindow(g_hResp, rx, y + S(32), rw, bottom - y - S(32), TRUE);
    // Decodificador
    int dy = pad + S(40), half = (bottom - dy - S(140)) / 2;
    MoveWindow(g_hLblDecIn, pad, dy, W - 2 * pad, S(20), TRUE);
    MoveWindow(g_hDecIn, pad, dy + S(22), W - 2 * pad, half, TRUE);
    int by = dy + S(22) + half + gap, bw = (W - 2 * pad - 5 * gap) / 6;
    for (int i = 0; i < kDecN; ++i) MoveWindow(g_hDecBtns[i], pad + (i % 6) * (bw + gap), by + (i / 6) * (bh + gap), bw, bh, TRUE);
    int oy = by + 2 * (bh + gap) + S(4);
    MoveWindow(g_hLblDecOut, pad, oy + S(6), S(200), S(20), TRUE);
    MoveWindow(g_hDecUse, W - pad - S(240), oy, S(240), bh, TRUE);
    MoveWindow(g_hDecOut, pad, oy + bh + S(4), W - 2 * pad, bottom - (oy + bh + S(4)), TRUE);
    int parts[4];
    parts[0] = S(110);
    parts[1] = parts[0] + S(130);
    parts[2] = std::max(parts[1] + S(100), W - S(240));
    parts[3] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 4, (LPARAM)parts);
}

static void ShowHelp() {
    MessageBoxW(g_hWnd,
        L"REPETIDOR\n"
        L"  1) Escribe la petición HTTP cruda a la izquierda, o «Desde URL / curl»\n"
        L"     (pega una URL o un «Copy as cURL» del navegador: F12 \u2192 Red \u2192 clic derecho).\n"
        L"  2) Destino: host, puerto y HTTPS (se rellenan solos desde la URL/curl).\n"
        L"  3) Ctrl+Enter envía. Se manda EXACTAMENTE lo que escribiste\n"
        L"     (con «Content-Length auto» se corrige solo esa cabecera).\n"
        L"  Cambia parámetros, cookies, cabeceras o el cuerpo y reenvía. \u25C0 \u25B6 recorre\n"
        L"  los envíos de la pestaña. Las pestañas se guardan al cerrar.\n\n"
        L"RESPUESTA\n"
        L"  Respuesta: cabeceras y cuerpo coloreados (gzip/deflate descomprimido).\n"
        L"  Cabeceras + seguridad: falta de HSTS, CSP, X-Frame-Options..., cookies sin\n"
        L"  HttpOnly/Secure/SameSite, versiones de software expuestas, CORS abierto.\n"
        L"  Cuerpo: solo el cuerpo (JSON bonito). Bytes: lo recibido tal cual en hex.\n"
        L"  Info: IP, TLS, certificado, tiempos (DNS, TCP, TLS, espera, descarga)\n"
        L"  y la petición exacta que salió.\n\n"
        L"PROXY (navegador)\n"
        L"  Proxy en 127.0.0.1:8080. «Abrir navegador» abre Chrome/Edge/Firefox... ya\n"
        L"  configurado (perfil aparte). Historial, filtro, Interceptar y editar,\n"
        L"  doble clic o Ctrl+R = Enviar al Repetidor. HTTPS se descifra con la CA propia.\n\n"
        L"MAPA DEL SITIO\n"
        L"  Spider: URL + «Spider». Dibuja la estructura (radial o árbol): rueda = zoom,\n"
        L"  arrastrar = mover, doble clic = plegar. Solo GET, nunca envía formularios.\n\n"
        L"DECODIFICADOR\n"
        L"  URL, Base64 (también url-safe), HTML, hex, \\u, JWT (con fechas exp/iat),\n"
        L"  MD5/SHA-1/SHA-256. «Usar la salida como entrada» para encadenar.\n\n"
        L"TECLAS: Ctrl+Enter enviar  \u00b7  Esc cancelar  \u00b7  Ctrl+T nueva pestaña\n"
        L"Ctrl+W cerrar  \u00b7  Ctrl+F buscar en la respuesta  \u00b7  Alt+\u2190/\u2192 historial\n\n"
        L"Úsalo solo contra sitios tuyos o con permiso.",
        L"Repetidor \u2014 ayuda", MB_ICONINFORMATION);
}

static void DoImport() {
    std::wstring v;
    if (!Prompt(L"Nueva petición desde URL o curl",
                L"Pega una URL (https://sitio.com/api?x=1) o un comando curl completo.\nEn el navegador: F12 \u2192 Red \u2192 clic derecho en la petición \u2192 Copiar como cURL (bash).", v)) return;
    Imported im = ImportText(v);
    if (TrimSpaces(v).empty()) return;
    if (!im.ok) { MessageBoxW(g_hWnd, im.err.c_str(), L"Repetidor", MB_ICONWARNING); return; }
    if (im.insecure) Check(g_hInsecure, true);
    if (im.follow) Check(g_hFollow, true);
    SaveCurTab();
    RTab& t = g_tabs[g_cur];
    bool fresh = t.hist.empty();
    if (fresh) {   // la pestaña actual no se usó: la reutiliza
        t.req = CRLF(im.req); t.host = im.url.host; t.port = im.url.port; t.https = im.url.https;
        LoadTab(g_cur);
    } else AddTab(CRLF(im.req), im.url.host, im.url.port, im.url.https);
    RefreshTabTitles();
    g_msg = L"Petición creada: revisa y pulsa Ctrl+Enter";
    UpdateStatus();
    SetFocus(g_hReq);
}

static void ShowRespMenu(POINT pt) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_COPYRESP, L"Copiar selección / todo");
    AppendMenuW(m, MF_STRING, IDM_COPYBODY, L"Copiar el cuerpo");
    AppendMenuW(m, MF_STRING, IDM_SAVEBODY, L"Guardar el cuerpo como archivo...");
    AppendMenuW(m, MF_STRING, IDM_SELALL, L"Seleccionar todo");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    auto res = g_tabs.empty() ? nullptr : g_tabs[g_cur].res;
    if (cmd == IDM_COPYRESP) {
        CHARRANGE cr;
        SendMessageW(g_hResp, EM_EXGETSEL, 0, (LPARAM)&cr);
        if (cr.cpMin == cr.cpMax) { cr.cpMin = 0; cr.cpMax = -1; SendMessageW(g_hResp, EM_EXSETSEL, 0, (LPARAM)&cr); }
        SendMessageW(g_hResp, WM_COPY, 0, 0);
        g_msg = L"Copiado";
    } else if (cmd == IDM_SELALL) { CHARRANGE cr = { 0, -1 }; SendMessageW(g_hResp, EM_EXSETSEL, 0, (LPARAM)&cr); }
    else if (cmd == IDM_COPYBODY && res) { CopyToClipboard(CRLF(BytesToText(res->body, res->Header("Content-Type")))); g_msg = L"Cuerpo copiado"; }
    else if (cmd == IDM_SAVEBODY && res) {
        wchar_t file[MAX_PATH] = L"respuesta.bin";
        std::string ct = LowerA(res->Header("Content-Type"));
        if (ct.find("json") != std::string::npos) lstrcpyW(file, L"respuesta.json");
        else if (ct.find("html") != std::string::npos) lstrcpyW(file, L"respuesta.html");
        else if (ct.find("text") != std::string::npos) lstrcpyW(file, L"respuesta.txt");
        else if (ct.find("png") != std::string::npos) lstrcpyW(file, L"respuesta.png");
        else if (ct.find("jpeg") != std::string::npos) lstrcpyW(file, L"respuesta.jpg");
        OPENFILENAMEW of = { sizeof(of) };
        of.hwndOwner = g_hWnd;
        of.lpstrFilter = L"Todos los archivos\0*.*\0";
        of.lpstrFile = file;
        of.nMaxFile = MAX_PATH;
        of.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER;
        if (GetSaveFileNameW(&of)) {
            HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            DWORD w = 0;
            if (f != INVALID_HANDLE_VALUE) { WriteFile(f, res->body.data(), (DWORD)res->body.size(), &w, nullptr); CloseHandle(f); }
            g_msg = Fmt(L"Guardados %s bytes en %s", Num(w).c_str(), FileNameOf(file).c_str());
        }
    }
    UpdateStatus();
}

static void OnCommand(int id, int code) {
    if (id >= IDC_DEC0 && id < IDC_DEC0 + kDecN) { Decode(id - IDC_DEC0); return; }
    if (PanelsCommand(id, code)) { if (code != EN_CHANGE) UpdateStatus(); return; }
    switch (id) {
    case IDC_HELPBTN: ShowHelp(); break;
    case IDC_NEWTAB: {
        SaveCurTab();
        RTab& t = g_tabs[g_cur];
        AddTab(t.req, t.host, t.port, t.https);   // copia de la actual, como «Send to Repeater»
        RefreshTabTitles();
        break;
    }
    case IDC_CLOSETAB: CloseTab(); break;
    case IDC_IMPORT: DoImport(); break;
    case IDC_TOCURL: {
        SaveCurTab();
        RTab& t = g_tabs[g_cur];
        std::string m, hh;
        CopyToClipboard(CRLF(ToCurl(PrepareRequest(t.req, true, m, hh), t.host, t.port, t.https, Checked(g_hInsecure))));
        g_msg = L"Comando curl copiado al portapapeles";
        break;
    }
    case IDC_SEND: Send(); break;
    case IDC_CANCEL: CancelSend(); break;
    case IDC_BACK: HistMove(-1); break;
    case IDC_FWD: HistMove(1); break;
    case IDC_HTTPS:
        if (code == BN_CLICKED) {   // cambia el puerto por defecto si estaba en el otro
            int p = _wtoi(GetText(g_hPort).c_str());
            bool h = Checked(g_hHttps);
            if (h && (p == 80 || !p)) SetWindowTextW(g_hPort, L"443");
            if (!h && (p == 443 || !p)) SetWindowTextW(g_hPort, L"80");
            SaveCurTab();
        }
        break;
    case IDC_INSECURE: RegSet(L"IgnorarCert", Checked(g_hInsecure)); break;
    case IDC_FOLLOW: RegSet(L"Seguir", Checked(g_hFollow)); break;
    case IDC_FIXCL: RegSet(L"FixCL", Checked(g_hFixCL)); break;
    case IDC_PRETTY: RegSet(L"Bonito", Checked(g_hPretty)); RenderResponse(); break;
    case IDC_WRAP: RegSet(L"Ajustar", Checked(g_hWrap)); SendMessageW(g_hResp, EM_SETTARGETDEVICE, 0, Checked(g_hWrap) ? 0 : 1); break;
    case IDC_RNEXT: FindInResp(false); break;
    case IDC_RSEARCH: if (code == EN_CHANGE) FindInResp(true); break;
    case IDC_REQ: if (code == EN_CHANGE) { static ULONGLONG last = 0; if (GetTickCount64() - last > 400) { SaveCurTab(); RefreshTabTitles(); last = GetTickCount64(); } } return;
    case IDC_DECUSE: SetWindowTextW(g_hDecIn, GetText(g_hDecOut).c_str()); SetWindowTextW(g_hDecOut, L""); break;
    }
    UpdateStatus();
}

static LRESULT OnNotify(NMHDR* nh) {
    LRESULT pr = 0;
    if (PanelsNotify(nh, pr)) return pr;
    if (nh->code == TCN_SELCHANGE) {
        if (nh->hwndFrom == g_hModeTabs) ShowMode(TabCtrl_GetCurSel(g_hModeTabs));
        else if (nh->hwndFrom == g_hReqTabs) { SaveCurTab(); LoadTab(TabCtrl_GetCurSel(g_hReqTabs)); RefreshTabTitles(); }
        else if (nh->hwndFrom == g_hRespTabs) { g_respView = TabCtrl_GetCurSel(g_hRespTabs); RenderResponse(); }
    }
    return 0;
}

static bool PreTranslate(MSG& m) {
    if (m.message == WM_RBUTTONUP && m.hwnd == g_hResp) { POINT pt; GetCursorPos(&pt); ShowRespMenu(pt); return true; }
    if (m.message != WM_KEYDOWN && m.message != WM_SYSKEYDOWN) return false;
    bool ctrl = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_MENU) < 0;
    WPARAM k = m.wParam;
    if (PanelsKey(m)) return true;
    if (g_mode == 0) {
        if (ctrl && k == VK_RETURN) { Send(); return true; }
        if (k == VK_ESCAPE && g_busy) { CancelSend(); return true; }
        if (ctrl && k == 'T') { OnCommand(IDC_NEWTAB, 0); return true; }
        if (ctrl && k == 'W') { CloseTab(); UpdateStatus(); return true; }
        if (ctrl && k == 'F') { SetFocus(g_hRSearch); SendMessageW(g_hRSearch, EM_SETSEL, 0, -1); return true; }
        if (alt && k == VK_LEFT) { HistMove(-1); return true; }
        if (alt && k == VK_RIGHT) { HistMove(1); return true; }
        if (k == VK_RETURN && m.hwnd == g_hRSearch) { FindInResp(false); return true; }
        if (k == VK_RETURN && (m.hwnd == g_hHost || m.hwnd == g_hPort)) { Send(); return true; }
    }
    if (ctrl && k == 'A') {
        wchar_t cls[32] = {};
        GetClassNameW(m.hwnd, cls, 32);
        if (!lstrcmpiW(cls, L"Edit")) { SendMessageW(m.hwnd, EM_SETSEL, 0, -1); return true; }
        if (m.hwnd == g_hResp) { CHARRANGE cr = { 0, -1 }; SendMessageW(g_hResp, EM_EXSETSEL, 0, (LPARAM)&cr); return true; }
    }
    return false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        SetTimer(h, 1, 200, nullptr);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(1180); mm->ptMinTrackSize.y = S(620); return 0; }
    case WM_TIMER: if (g_busy) InvalidateRect(g_hDash, nullptr, FALSE); PanelsTimer(); return 0;
    case WM_APP_RESP: OnResponse((Pending*)lp); return 0;
    case WM_APP_PROXY: return 0;   // el temporizador refresca la lista (agrupa ráfagas)
    case WM_APP_INTERCEPT: IcUpdate(); if (g_intercept && g_mode != 1) { g_msg = L"Petición interceptada: mira la pestaña Proxy"; UpdateStatus(); } return 0;
    case WM_APP_SPIDER: SpUpdateProgress(); return 0;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_hPxInfo || (HWND)lp == g_hSpProg) { SetTextColor((HDC)wp, g_px.running || (HWND)lp == g_hSpProg ? K_GREEN : K_ORANGE); SetBkColor((HDC)wp, K_BG); return (LRESULT)g_kBg; }
        if ((HWND)lp == g_hIcLbl) { SetTextColor((HDC)wp, K_YELLOW); SetBkColor((HDC)wp, K_BG); return (LRESULT)g_kBg; }
        if ((HWND)lp == g_hRCount) { SetTextColor((HDC)wp, K_YELLOW); SetBkColor((HDC)wp, K_BG); return (LRESULT)g_kBg; }
        if ((HWND)lp == g_hLblReq || (HWND)lp == g_hLblDecIn || (HWND)lp == g_hLblDecOut) { SetTextColor((HDC)wp, K_ACCENT); SetBkColor((HDC)wp, K_BG); return (LRESULT)g_kBg; }
        return DarkCtlColor(msg, wp, lp);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY: return OnNotify((NMHDR*)lp);
    case WM_COMMAND: OnCommand(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_CLOSE: SaveSession(); PanelsShutdown(); DestroyWindow(h); return 0;
    case WM_ENDSESSION: if (wp) SaveSession(); return 0;
    case WM_DESTROY: g_netCancel = true; PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Modo prueba sin ventana:
//  Repetidor.exe /selftest informe.txt URL1 URL2 ...   (peticiones GET)
//  Repetidor.exe /inflate entrada.gz salida.bin         (prueba gzip)
// ---------------------------------------------------------------------
static int SelfTest(int argc, LPWSTR* argv) {
    std::wstring o;
    for (int i = 3; i < argc; ++i) {
        std::wstring a = argv[i];
        bool insecure = false, follow = false;
        if (StartsWithI(a, L"k:")) { insecure = true; a = a.substr(2); }
        if (StartsWithI(a, L"L:")) { follow = true; a = a.substr(2); }
        if (StartsWithI(a, L"@")) a = ReadTextFile(a.substr(1));   // URL o curl desde archivo
        Imported im = ImportText(a);
        if (a.size() > 200) a = a.substr(0, 200) + L"...";
        if (!im.ok) { o += L"URL mala: " + a + L"\r\n"; continue; }
        ReqSpec q;
        q.host = im.url.host;
        q.port = im.url.port;
        q.https = im.url.https;
        q.ignoreCert = insecure;
        q.follow = follow;
        std::string m, hh;
        q.raw = PrepareRequest(im.req, true, m, hh);
        q.method = m;
        HttpResult r;
        RunRequest(q, r);
        o += L"=== " + a + L"\r\n";
        o += Fmt(L"ok=%d estado=%d %s  err=%s\r\n", r.ok, r.status, Utf8ToW(r.reason).c_str(), r.err.c_str());
        o += Fmt(L"ip=%s  tls=%s %s  cert=%s (%s)\r\n", r.ip.c_str(), r.tls.proto.c_str(), r.tls.cipher.c_str(), r.tls.subject.c_str(), r.tls.status.c_str());
        o += Fmt(L"recibido=%u cabeceras=%u cuerpo=%u nota=%s  te=%S ce=%S\r\n", (unsigned)r.raw.size(), (unsigned)r.headLen, (unsigned)r.body.size(), r.bodyNote.c_str(),
                 r.Header("Transfer-Encoding").c_str(), r.Header("Content-Encoding").c_str());
        o += Fmt(L"tiempos dns=%.0f tcp=%.0f tls=%.0f espera=%.0f descarga=%.0f total=%.0f ms\r\n", r.t.dns, r.t.tcp, r.t.tls, r.t.wait, r.t.down, r.t.total);
        for (auto& rd : r.redirects) o += L"redir: " + rd + L"\r\n";
        o += L"cuerpo-sha256: " + HashesOf(r.body).substr(HashesOf(r.body).find(L"SHA-256") + 9, 64) + L"\r\n";
        o += L"inicio: " + BytesToText(r.body.substr(0, 120), "") + L"\r\n\r\n";
        std::wstring safe = a;
        for (auto& c : safe) if (!iswalnum(c)) c = L'_';
        HANDLE f = CreateFileW((std::wstring(argv[2]) + L"." + safe.substr(0, 60) + L".body").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD w;
        if (f != INVALID_HANDLE_VALUE) { WriteFile(f, r.body.data(), (DWORD)r.body.size(), &w, nullptr); CloseHandle(f); }
    }
    std::string u = WToUtf8(o);
    HANDLE f = CreateFileW(argv[2], GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
    return 0;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 3 && EqualsI(argv[1], L"/selftest")) ExitProcess((UINT)SelfTest(argc, argv));
    // Repetidor.exe /proxyserve PUERTO SEGUNDOS informe.txt   (proxy sin ventana, para pruebas)
    if (argv && argc >= 5 && EqualsI(argv[1], L"/proxyserve")) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::wstring err;
        if (!CaInit()) err = L"CA: " + g_ca.err;
        if (!ProxyStart(_wtoi(argv[2]), err)) ExitProcess(2);
        for (int i = 0; i < _wtoi(argv[3]) * 10 && !FileExists(std::wstring(argv[4]) + L".stop"); ++i) Sleep(100);
        ProxyStop();
        std::wstring o = L"CA ok=" + std::to_wstring(g_ca.ok) + L" spki=" + g_ca.spkiB64 + L" sha1=" + g_ca.caSha1 + L" " + err + L"\r\n";
        std::lock_guard<std::mutex> lk(g_histMx);
        for (auto& h : g_hist)
            o += Fmt(L"#%d %S ", h->id, h->method.c_str()) + h->Url() + Fmt(L"  estado=%d  cuerpo=%u  ", h->res ? h->res->status : 0, h->res ? (unsigned)h->res->body.size() : 0u) +
                 (h->edited ? L"[editada] " : L"") + (h->tunnel ? L"[tunel] " : L"") + (h->ws ? L"[ws] " : L"") + h->note + (h->res ? L" " + h->res->err : L"") + L"\r\n";
        int nodes = 0;
        o += L"\r\n" + MapExportText(nodes);
        std::string u = WToUtf8(o);
        HANDLE fh = CreateFileW(argv[4], GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD w;
        if (fh != INVALID_HANDLE_VALUE) { WriteFile(fh, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(fh); }
        ExitProcess(0);
    }
    // Repetidor.exe /spidertest URL informe.txt [paginas] [hilos]
    if (argv && argc >= 4 && EqualsI(argv[1], L"/spidertest")) {
        SpiderOpts so;
        so.start = argv[2];
        if (argc >= 5) so.maxPages = _wtoi(argv[4]);
        if (argc >= 6) so.threads = _wtoi(argv[5]);
        std::wstring err;
        double t0 = NowMs();
        if (!SpiderStart(so, err)) ExitProcess(2);
        while (g_sp.running) Sleep(100);
        if (g_sp.sup.joinable()) g_sp.sup.join();
        int nodes = 0;
        std::wstring o = Fmt(L"descargadas=%d errores=%d externos=%d nodos=", (int)g_sp.done, (int)g_sp.errors, (int)g_sp.external);
        std::wstring m = MapExportText(nodes);
        o += std::to_wstring(nodes) + Fmt(L" tiempo=%.1f s\r\n\r\n", (NowMs() - t0) / 1000) + m;
        std::string u = WToUtf8(o);
        HANDLE fh = CreateFileW(argv[3], GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD w;
        if (fh != INVALID_HANDLE_VALUE) { WriteFile(fh, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(fh); }
        ExitProcess(0);
    }
    if (argv && argc >= 4 && EqualsI(argv[1], L"/inflate")) {
        std::string in;
        HANDLE f = CreateFileW(argv[2], GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) { LARGE_INTEGER sz; GetFileSizeEx(f, &sz); in.resize((size_t)sz.QuadPart); DWORD r; ReadFile(f, &in[0], (DWORD)in.size(), &r, nullptr); CloseHandle(f); }
        std::string out;
        bool ok = Decompress(in, argc >= 5 ? WToUtf8(argv[4]) : "gzip", out);
        f = CreateFileW(argv[3], GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD w;
        if (f != INVALID_HANDLE_VALUE) { WriteFile(f, out.data(), (DWORD)out.size(), &w, nullptr); CloseHandle(f); }
        ExitProcess(ok ? 0 : 1);
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES };
    InitCommonControlsEx(&icc);
    LoadLibraryW(L"Msftedit.dll");
    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_hFont = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_BOLD;
    g_hFontBold = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(22);
    g_hFontBig = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.92);
    g_hFontSmall = CreateFontIndirectW(&lf);
    g_hMono = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    DarkInit();
    LoadWallpaper();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"RepetidorMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW c2 = {};
    c2.cbSize = sizeof(c2);
    c2.hInstance = hInst;
    c2.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c2.lpfnWndProc = DashProc;
    c2.lpszClassName = L"RPDash";
    RegisterClassExW(&c2);
    c2.lpfnWndProc = PromptProc;
    c2.lpszClassName = L"RPPrompt";
    c2.hIcon = wc.hIconSm;
    RegisterClassExW(&c2);
    PanelsStartup();

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1440), (int)(wa.right - wa.left)), ht = std::min(S(880), (int)(wa.bottom - wa.top));
    std::wstring title = L"Repetidor \u2014 peticiones HTTP a mano   \u00b7   " + std::wstring(kCredit);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    if (!LoadSession()) {
        Url u = ParseUrl(L"https://example.com/");
        AddTab(RequestFromUrl(u), u.host, u.port, u.https, false);
    }
    // URL o curl por línea de comandos: pestaña nueva
    if (argv && argc >= 2) {
        Imported im = ImportText(argv[1]);
        if (im.ok) AddTab(CRLF(im.req), im.url.host, im.url.port, im.url.https, false);
    }
    if (argv) LocalFree(argv);
    LoadTab((int)g_tabs.size() - 1);
    RefreshTabTitles();
    PanelsAfterCreate();
    ShowMode(0);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    g_msg = L"Listo. Ctrl+Enter envía la petición.";
    UpdateStatus();
    SetFocus(g_hReq);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (PreTranslate(msg)) continue;
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    ExitProcess((UINT)msg.wParam);
}
