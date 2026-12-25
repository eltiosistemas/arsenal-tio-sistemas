// =====================================================================
//  CambiarMAC - cambia la MAC de cada tarjeta de red en un clic y la
//  devuelve a la original cuando quieras.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include <windowsx.h>
#include "ui_oscuro.h"
#include "mac.h"

enum { WM_APP_JOBDONE = WM_APP + 20 };
enum { IDC_CARDS = 100, IDC_STATUS, IDC_VIRT, IDC_KEEP, IDC_REFRESH, IDC_RESTOREALL, IDC_HISTORY, IDC_ELEVATE };
enum { B_RANDOM, B_CUSTOM, B_RESTORE, B_RESTART, B_COUNT };

static HWND g_hCards, g_hStatus, g_hVirt, g_hKeep, g_hRefresh, g_hRestoreAll, g_hHistory, g_hElevate;
static HFONT g_hFontMono, g_hFontMonoBig, g_hFontTitle, g_hFontIcon;
static std::vector<Adapter> g_all, g_ad;
static std::set<std::wstring> g_busy;
static bool g_busyAll = false;
static bool g_simulate = false;   // /simular: modo práctica, no toca nada
static std::map<std::wstring, std::pair<bool, std::wstring>> g_note;   // guid -> (ok, texto)
static std::wstring g_msg, g_sig;
static int g_scroll = 0, g_hoverCard = -1, g_hoverBtn = -1, g_pressCard = -1, g_pressBtn = -1;
static bool g_tracking = false;
static int g_headerH = 0;

static const wchar_t* kReg = L"Software\\tio.sistemas\\CambiarMAC";
static DWORD RegGet(const wchar_t* n, DWORD def) {
    DWORD v = def, sz = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, kReg, n, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS ? v : def;
}
static void RegSet(const wchar_t* n, DWORD v) { RegSetKeyValueW(HKEY_CURRENT_USER, kReg, n, REG_DWORD, &v, sizeof(v)); }
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }

// ---------------------------------------------------------------------
//  Dibujo: fondo (wallpaper oscurecido), rectángulos redondeados, botones
// ---------------------------------------------------------------------
static HDC g_blackDc = nullptr;
static void Darken(HDC dc, const RECT& r, BYTE alpha) {
    if (!g_blackDc) {
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = 1;
        bi.bmiHeader.biHeight = 1;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        HBITMAP b = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        *(DWORD*)bits = 0xFF000000;
        g_blackDc = CreateCompatibleDC(nullptr);
        SelectObject(g_blackDc, b);
    }
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, alpha, 0 };
    AlphaBlend(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, g_blackDc, 0, 0, 1, 1, bf);
}
// Pinta el fondo de la ventana principal que queda detrás de 'child' (o de la principal)
static void PaintBackdrop(HDC dc, HWND child, int w, int h) {
    RECT mc;
    GetClientRect(g_hWnd, &mc);
    POINT o = { 0, 0 };
    if (child) MapWindowPoints(child, g_hWnd, &o, 1);
    RECT r = { 0, 0, w, h };
    if (HBITMAP wb = WallFor(dc, mc.right, mc.bottom)) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(m, wb);
        BitBlt(dc, 0, 0, w, h, m, o.x, o.y, SRCCOPY);
        SelectObject(m, old);
        DeleteDC(m);
        Darken(dc, r, 150);
    } else FillRect(dc, &r, g_kBg);
}
static void RoundBox(HDC dc, const RECT& r, COLORREF fill, COLORREF border, int rad) {
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}
static COLORREF Lighten(COLORREF c, int d) { return RGB(std::min(255, GetRValue(c) + d), std::min(255, GetGValue(c) + d), std::min(255, GetBValue(c) + d)); }
static void Text(HDC dc, const std::wstring& t, RECT r, COLORREF c, HFONT f, UINT fmt = DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS) {
    HGDIOBJ of = SelectObject(dc, f);
    SetTextColor(dc, c);
    DrawTextW(dc, t.c_str(), -1, &r, fmt | DT_NOPREFIX);
    SelectObject(dc, of);
}
static int TextW(HDC dc, const std::wstring& t, HFONT f) {
    HGDIOBJ of = SelectObject(dc, f);
    SIZE s = {};
    GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &s);
    SelectObject(dc, of);
    return s.cx;
}
// Píldora de color con texto; devuelve el ancho
static int Pill(HDC dc, int x, int y, const std::wstring& t, COLORREF bg, COLORREF fg) {
    int w = TextW(dc, t, g_hFontSmall) + S(16), h = S(20);
    RECT r = { x, y, x + w, y + h };
    RoundBox(dc, r, bg, bg, h);
    Text(dc, t, r, fg, g_hFontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    return w;
}

// ---------------------------------------------------------------------
//  Tarjetas
// ---------------------------------------------------------------------
struct CardGeo { RECT card, icon, mac, btn[B_COUNT]; };
static int CardH() { return S(156); }
static int CardGap() { return S(12); }
static CardGeo Geo(int i, int width) {
    CardGeo g;
    int pad = S(14), h = CardH(), top = CardGap() + i * (h + CardGap()) - g_scroll;
    g.card = { pad, top, width - pad, top + h };
    int bw = S(200), bh = S(29), bg = S(6), bx = g.card.right - S(16) - bw;
    int by = g.card.top + (h - (B_COUNT * bh + (B_COUNT - 1) * bg)) / 2;
    for (int k = 0; k < B_COUNT; ++k) g.btn[k] = { bx, by + k * (bh + bg), bx + bw, by + k * (bh + bg) + bh };
    g.icon = { g.card.left + S(18), g.card.top + S(18), g.card.left + S(18) + S(50), g.card.top + S(18) + S(50) };
    g.mac = { g.card.left + S(86), g.card.top + S(78), bx - S(16), g.card.top + S(108) };
    return g;
}
static bool BtnEnabled(const Adapter& a, int k) {
    if (g_busy.count(a.guid) || g_busyAll) return false;
    if (k == B_RESTORE) return a.Changed();
    return true;
}
static const wchar_t* kBtnText[B_COUNT] = { L"🎲   MAC aleatoria", L"✎   Escribir una MAC...", L"↺   Volver a la original", L"⟳   Reiniciar la tarjeta" };

static void DrawCard(HDC dc, int i, int width) {
    const Adapter& a = g_ad[i];
    CardGeo g = Geo(i, width);
    bool busy = g_busy.count(a.guid) > 0;
    COLORREF border = a.Changed() ? RGB(120, 70, 170) : K_BORDER;
    RoundBox(dc, g.card, K_BG, border, S(14));
    // icono
    COLORREF ic = !a.hardware ? K_DIM : a.wifi ? K_CYAN : K_GREEN;
    HBRUSH ib = CreateSolidBrush(RGB(GetRValue(ic) / 5, GetGValue(ic) / 5, GetBValue(ic) / 5));
    HPEN ip = CreatePen(PS_SOLID, S(2), ic);
    HGDIOBJ ob = SelectObject(dc, ib), op = SelectObject(dc, ip);
    Ellipse(dc, g.icon.left, g.icon.top, g.icon.right, g.icon.bottom);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(ib);
    DeleteObject(ip);
    Text(dc, !a.hardware ? L"🧩" : a.wifi ? L"📶" : L"🔌", g.icon, ic, g_hFontIcon, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    // nombre + estado
    int x = g.card.left + S(86), y = g.card.top + S(14), right = g.btn[0].left - S(16);
    int nw = std::min(TextW(dc, a.name, g_hFontTitle), right - x - S(260));
    Text(dc, a.name, { x, y, x + nw, y + S(28) }, K_TEXT, g_hFontTitle);
    int px = x + nw + S(10), py = y + S(5);
    px += Pill(dc, px, py, a.up ? L"● Conectada" : L"○ Desconectada", a.up ? RGB(20, 70, 40) : RGB(45, 48, 58), a.up ? K_GREEN : K_DIM) + S(6);
    px += Pill(dc, px, py, !a.hardware ? L"Virtual" : a.wifi ? L"Wi-Fi" : L"Cable", RGB(35, 40, 52), K_TEXT2) + S(6);
    // descripción
    std::wstring d = a.desc;
    if (a.speed) d += L"   ·   " + FormatLinkSpeed(a.speed);
    if (!a.ipv4.empty()) d += L"   ·   IP " + a.ipv4;
    Text(dc, d, { x, y + S(32), right, y + S(52) }, K_DIM, g_hFont);
    // MAC actual
    Text(dc, L"MAC ACTUAL", { x, g.card.top + S(62), right, g.card.top + S(78) }, K_DIM, g_hFontSmall);
    COLORREF mc = a.Changed() ? K_MAGENTA : a.DiffersFromPerm() ? K_ORANGE : K_GREEN;
    std::wstring mt = MacText(a.cur);
    Text(dc, mt, g.mac, g_hoverCard == i && g_hoverBtn == 100 ? Lighten(mc, 40) : mc, g_hFontMonoBig);
    int mw = TextW(dc, mt, g_hFontMonoBig);
    int tx = g.mac.left + mw + S(14), ty = g.mac.top + S(6);
    if (a.Changed()) tx += Pill(dc, tx, ty, L"CAMBIADA", RGB(70, 35, 100), K_MAGENTA) + S(6);
    else if (a.DiffersFromPerm()) tx += Pill(dc, tx, ty, a.wifi ? L"ALEATORIA DE WINDOWS" : L"DISTINTA", RGB(90, 50, 20), K_ORANGE) + S(6);
    else tx += Pill(dc, tx, ty, L"ORIGINAL", RGB(20, 70, 40), K_GREEN) + S(6);
    if (g_hoverCard == i && g_hoverBtn == 100) Text(dc, L"clic = copiar", { tx, ty, right, ty + S(20) }, K_DIM, g_hFontSmall, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    // línea de detalle
    std::wstring info = L"De fábrica: " + (a.hasPerm ? MacText(a.perm) : std::wstring(L"desconocida"));
    if (!a.driverParam && a.hardware) info += L"     ⚠ el driver no anuncia la opción «Dirección de red»: puede que no la acepte";
    else if (a.Changed()) info += L"     · en el registro: " + a.regValue;
    else if (a.DiffersFromPerm() && a.wifi) info += L"     · la pone Windows («Direcciones de hardware aleatorias» en Configuración > Wi-Fi)";
    Text(dc, info, { x, g.card.top + S(110), right, g.card.top + S(128) }, (!a.driverParam && a.hardware) ? K_ORANGE : K_TEXT2, g_hFontSmall);
    // aviso / resultado
    std::wstring note;
    COLORREF nc = K_TEXT2;
    if (busy) { note = L"⏳  Aplicando y reiniciando la tarjeta... (la red se corta unos segundos)"; nc = K_YELLOW; }
    else {
        auto it = g_note.find(a.guid);
        if (it != g_note.end()) { note = (it->second.first ? L"✔  " : L"✖  ") + it->second.second; nc = it->second.first ? K_GREEN : K_RED; }
    }
    if (!note.empty()) Text(dc, note, { x, g.card.top + S(130), right, g.card.top + S(150) }, nc, g_hFontBold);
    // botones
    for (int k = 0; k < B_COUNT; ++k) {
        bool en = BtnEnabled(a, k), hov = en && g_hoverCard == i && g_hoverBtn == k, down = hov && g_pressCard == i && g_pressBtn == k;
        COLORREF bg = k == B_RANDOM ? RGB(105, 55, 165) : k == B_RESTORE ? RGB(25, 95, 65) : RGB(38, 43, 56);
        if (!en) bg = RGB(28, 31, 40);
        else if (down) bg = Lighten(bg, -15 + 15);
        if (hov) bg = Lighten(bg, down ? 5 : 22);
        RoundBox(dc, g.btn[k], bg, hov ? K_ACCENT : bg, S(10));
        RECT tr = g.btn[k];
        tr.left += S(14);
        Text(dc, kBtnText[k], tr, en ? K_TEXT : K_DIM, g_hFontBold, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}

static int ContentH() { return CardGap() + (int)g_ad.size() * (CardH() + CardGap()); }
static void UpdateScroll() {
    RECT rc;
    GetClientRect(g_hCards, &rc);
    int maxS = std::max(0, ContentH() - (int)rc.bottom);
    g_scroll = std::max(0, std::min(g_scroll, maxS));
    SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, ContentH() - 1, (UINT)rc.bottom, g_scroll, 0 };
    SetScrollInfo(g_hCards, SB_VERT, &si, TRUE);
}

static void ApplyFilter() {
    g_ad.clear();
    bool virt = Checked(g_hVirt);
    for (auto& a : g_all) if (virt || a.hardware) g_ad.push_back(a);
    UpdateScroll();
    InvalidateRect(g_hCards, nullptr, FALSE);
}
static void UpdateStatus();
static void Refresh(bool force = false) {
    auto list = ListAdapters();
    std::wstring sig;
    for (auto& a : list) sig += a.guid + MacText(a.cur) + (a.up ? L"1" : L"0") + a.regValue + a.ipv4 + L"|";
    if (!force && sig == g_sig) return;
    g_sig = sig;
    g_all = list;
    ApplyFilter();
    UpdateStatus();
}

static void UpdateStatus() {
    int changed = 0, hidden = 0;
    for (auto& a : g_all) { if (a.Changed()) ++changed; if (!a.hardware && !Checked(g_hVirt)) ++hidden; }
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)(g_elevated ? L"🛡 Administrador" : L"Solo lectura (sin administrador)"));
    std::wstring t = Fmt(L"%d tarjetas · %d cambiadas", (int)g_ad.size(), changed) + (hidden ? Fmt(L" · %d virtuales ocultas", hidden) : L"");
    SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)t.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 2, (LPARAM)g_msg.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 3, (LPARAM)kCredit);
    EnableWindow(g_hRestoreAll, !g_busyAll && g_busy.empty());
}

// ---------------------------------------------------------------------
//  Administrador
// ---------------------------------------------------------------------
static void Elevate() {
    wchar_t exe[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    SHELLEXECUTEINFOW sei = { sizeof(sei) };
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) DestroyWindow(g_hWnd);
    else { g_msg = L"Se canceló el permiso de administrador"; UpdateStatus(); }
}
static bool NeedAdmin() {
    if (g_elevated || g_simulate) return false;
    if (MessageBoxW(g_hWnd, L"Para cambiar la MAC hace falta abrir CambiarMAC como administrador.\n\n¿Reabrirlo ahora como administrador?", L"CambiarMAC", MB_YESNO | MB_ICONINFORMATION) == IDYES) Elevate();
    return true;
}

// ---------------------------------------------------------------------
//  Trabajos en segundo plano
// ---------------------------------------------------------------------
static void StartJob(const Adapter& a, std::wstring value) {
    if (NeedAdmin()) return;
    BYTE b[6];
    if (value != L"*" && !value.empty() && ParseMac(value, b)) {
        if (MacEq(b, a.cur)) { g_note[a.guid] = { true, L"La tarjeta ya tiene esa MAC: no hay nada que cambiar" }; InvalidateRect(g_hCards, nullptr, FALSE); return; }
        if (a.hasPerm && MacEq(b, a.perm)) value = L"";   // la de fábrica = volver a la original (borra el valor)
    }
    g_busy.insert(a.guid);
    g_note.erase(a.guid);
    Adapter copy = a;
    HWND w = g_hWnd;
    std::thread([copy, value, w] {
        JobResult* r;
        if (g_simulate) { Sleep(1500); r = new JobResult; r->guid = copy.guid; r->name = copy.name; r->ok = true; r->msg = L"(práctica) se habría aplicado: " + (value.empty() ? std::wstring(L"ORIGINAL") : value == L"*" ? std::wstring(L"reinicio") : value); HistoryAdd(L"[práctica] " + copy.name + L": " + r->msg); }
        else r = new JobResult(RunChange(copy, value));
        if (!PostMessageW(w, WM_APP_JOBDONE, 0, (LPARAM)r)) delete r;
    }).detach();
    g_msg = L"Trabajando en " + a.name + L"...";
    InvalidateRect(g_hCards, nullptr, FALSE);
    UpdateStatus();
}
static void RestoreAll() {
    if (NeedAdmin()) return;
    int n = 0;
    for (auto& e : ReadNetClass()) if (!e.value.empty()) ++n;
    if (n == 0) { g_msg = L"Ninguna tarjeta tiene la MAC cambiada"; UpdateStatus(); return; }
    if (MessageBoxW(g_hWnd, Fmt(L"Se van a devolver %d tarjeta(s) a su MAC original y se reiniciarán (la red se corta unos segundos).\n\n¿Seguir?", n).c_str(), L"CambiarMAC", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    g_busyAll = true;
    HWND w = g_hWnd;
    std::thread([w] {
        JobResult* r = g_simulate ? new JobResult{ L"", L"", L"(práctica) se habrían vuelto todas a la original", true } : new JobResult(RunRestoreAll());
        if (!PostMessageW(w, WM_APP_JOBDONE, 1, (LPARAM)r)) delete r;
    }).detach();
    g_msg = L"Volviendo todas a la original...";
    InvalidateRect(g_hCards, nullptr, FALSE);
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  Ventana "Escribir una MAC"
// ---------------------------------------------------------------------
struct AskState { const Adapter* a; HWND edit, hint, ok; std::wstring result; bool done, accepted; COLORREF hintColor; };
static AskState* g_ask = nullptr;
static void AskValidate() {
    wchar_t buf[64] = {};
    GetWindowTextW(g_ask->edit, buf, 64);
    BYTE b[6];
    std::wstring t;
    COLORREF c = K_GREEN;
    bool ok = false;
    if (!ParseMac(buf, b)) { t = L"Escribe 12 dígitos hexadecimales, por ejemplo 02:1A:2B:3C:4D:5E"; c = K_RED; }
    else if (IsMulticast(b)) { t = L"El 2º dígito no puede ser impar (sería una MAC de grupo/multicast)"; c = K_RED; }
    else if (MacZero(b) || (b[0] & b[1] & b[2] & b[3] & b[4] & b[5]) == 0xFF) { t = L"Esa MAC no es válida"; c = K_RED; }
    else {
        ok = true;
        if (g_ask->a->hasPerm && MacEq(b, g_ask->a->perm)) t = L"Es la original: mejor usa «Volver a la original»";
        else if (g_ask->a->wifi && !IsLocalAdmin(b)) { t = L"⚠ En Wi-Fi Windows suele exigir que el 2º dígito sea 2, 6, A o E"; c = K_ORANGE; }
        else t = IsLocalAdmin(b) ? L"✔ MAC válida (administrada localmente)" : L"✔ MAC válida (con código de fabricante)";
    }
    g_ask->hintColor = c;
    SetWindowTextW(g_ask->hint, t.c_str());
    EnableWindow(g_ask->ok, ok);
}
static LRESULT CALLBACK AskProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: {
        RECT rc;
        GetClientRect(h, &rc);
        FillRect((HDC)wp, &rc, g_kBg);
        return 1;
    }
    case WM_COMMAND:
        if (!g_ask) break;
        if (LOWORD(wp) == 201) { if (HIWORD(wp) == EN_CHANGE) AskValidate(); return 0; }   // el campo de texto (no confundir con IDOK = 1)
        if (HIWORD(wp) != BN_CLICKED) return 0;
        if (LOWORD(wp) == IDOK) {
            if (!IsWindowEnabled(g_ask->ok)) return 0;   // Intro con una MAC no válida
            wchar_t buf[64] = {};
            GetWindowTextW(g_ask->edit, buf, 64);
            BYTE b[6];
            if (ParseMac(buf, b)) { g_ask->result = MacText(b, nullptr); g_ask->accepted = true; g_ask->done = true; }
        } else if (LOWORD(wp) == IDCANCEL) g_ask->done = true;
        else if (LOWORD(wp) == 203) {
            SetWindowTextW(g_ask->edit, MacText([&] { static BYTE b[6]; ParseMac(RandomMac(*g_ask->a, Checked(g_hKeep)), b); return b; }()).c_str());
        }
        return 0;
    case WM_CTLCOLORSTATIC:
        if (g_ask && (HWND)lp == g_ask->hint) { SetTextColor((HDC)wp, g_ask->hintColor); SetBkColor((HDC)wp, K_BG); return (LRESULT)g_kBg; }
        return DarkCtlColor(m, wp, lp);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORBTN: return DarkCtlColor(m, wp, lp);
    case WM_CLOSE: if (g_ask) g_ask->done = true; return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static bool AskMac(const Adapter& a, std::wstring& out) {
    AskState st = { &a, nullptr, nullptr, nullptr, L"", false, false, K_TEXT2 };
    g_ask = &st;
    int W = S(520), H = S(230);
    RECT mr;
    GetWindowRect(g_hWnd, &mr);
    std::wstring title = L"Escribir una MAC — " + a.name;
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"CMAsk", title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU,
                               (mr.left + mr.right - W) / 2, (mr.top + mr.bottom - H) / 2, W, H, g_hWnd, nullptr, g_hInst, nullptr);
    RECT cr;
    GetClientRect(dlg, &cr);
    int p = S(16), w = cr.right - 2 * p;
    auto mk = [&](const wchar_t* cls, const wchar_t* t, DWORD style, int id, int x, int y, int cw, int ch, DWORD ex = 0, HFONT f = g_hFont) {
        HWND c = CreateWindowExW(ex, cls, t, WS_CHILD | WS_VISIBLE | style, x, y, cw, ch, dlg, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        SendMessageW(c, WM_SETFONT, (WPARAM)f, TRUE);
        return c;
    };
    mk(L"STATIC", (L"Nueva MAC para " + a.desc + L":").c_str(), SS_LEFT | SS_ENDELLIPSIS, 0, p, p, w, S(20));
    st.edit = mk(L"EDIT", MacText(a.cur).c_str(), ES_AUTOHSCROLL | ES_UPPERCASE | WS_TABSTOP, 201, p, p + S(26), w - S(130), S(32), WS_EX_CLIENTEDGE, g_hFontMonoBig);
    mk(L"BUTTON", L"🎲 Aleatoria", BS_PUSHBUTTON | WS_TABSTOP, 203, p + w - S(120), p + S(26), S(120), S(32));
    st.hint = mk(L"STATIC", L"", SS_LEFT, 202, p, p + S(66), w, S(40));
    mk(L"STATIC", L"Vale con o sin separadores: 021A2B3C4D5E, 02:1A:..., 02-1A-...", SS_LEFT, 0, p, p + S(104), w, S(20), 0, g_hFontSmall);
    st.ok = mk(L"BUTTON", L"Aplicar", BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK, cr.right - p - S(220), cr.bottom - p - S(32), S(105), S(32));
    mk(L"BUTTON", L"Cancelar", BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL, cr.right - p - S(105), cr.bottom - p - S(32), S(105), S(32));
    DarkApply(dlg);
    AskValidate();
    EnableWindow(g_hWnd, FALSE);
    ShowWindow(dlg, SW_SHOW);
    SetFocus(st.edit);
    SendMessageW(st.edit, EM_SETSEL, 0, -1);
    MSG msg;
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { st.done = true; continue; }
        if (!IsDialogMessageW(dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(g_hWnd, TRUE);
    DestroyWindow(dlg);
    SetForegroundWindow(g_hWnd);
    g_ask = nullptr;
    if (st.accepted) out = st.result;
    return st.accepted;
}

// ---------------------------------------------------------------------
//  Panel de tarjetas
// ---------------------------------------------------------------------
static void HitTest(int x, int y, int& card, int& btn) {
    card = btn = -1;
    RECT rc;
    GetClientRect(g_hCards, &rc);
    POINT pt = { x, y };
    for (int i = 0; i < (int)g_ad.size(); ++i) {
        CardGeo g = Geo(i, rc.right);
        if (!PtInRect(&g.card, pt)) continue;
        card = i;
        for (int k = 0; k < B_COUNT; ++k) if (PtInRect(&g.btn[k], pt)) btn = k;
        RECT m = g.mac;
        m.right = m.left + S(260);
        if (btn < 0 && PtInRect(&m, pt)) btn = 100;
        return;
    }
}
static void OnCardButton(int i, int k) {
    if (i < 0 || i >= (int)g_ad.size()) return;
    Adapter a = g_ad[i];
    if (k == 100) { CopyToClipboard(MacText(a.cur)); g_msg = L"MAC copiada: " + MacText(a.cur); UpdateStatus(); return; }
    if (!BtnEnabled(a, k)) return;
    if (k == B_RANDOM) {
        if (Checked(g_hKeep) && a.wifi) g_msg = L"En Wi-Fi no se puede mantener el fabricante: se usa una MAC local";
        StartJob(a, RandomMac(a, Checked(g_hKeep)));
    } else if (k == B_CUSTOM) {
        if (NeedAdmin()) return;
        std::wstring v;
        if (AskMac(a, v)) StartJob(a, v);
    } else if (k == B_RESTORE) StartJob(a, L"");
    else if (k == B_RESTART) StartJob(a, L"*");
}
static LRESULT CALLBACK CardsProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: UpdateScroll(); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC dc = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HGDIOBJ ob = SelectObject(dc, bmp);
        SetBkMode(dc, TRANSPARENT);
        PaintBackdrop(dc, h, rc.right, rc.bottom);
        for (int i = 0; i < (int)g_ad.size(); ++i) {
            CardGeo g = Geo(i, rc.right);
            if (g.card.bottom < 0 || g.card.top > rc.bottom) continue;
            DrawCard(dc, i, rc.right);
        }
        if (g_ad.empty()) Text(dc, g_all.empty() ? L"No se encontraron tarjetas de red" : L"Solo hay adaptadores virtuales: marca «Mostrar adaptadores virtuales»", rc, K_TEXT2, g_hFontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (g_busyAll) {
            RECT r = { 0, 0, rc.right, rc.bottom };
            Darken(dc, r, 120);
            Text(dc, L"⏳  Volviendo todas a la original...", rc, K_YELLOW, g_hFontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_VSCROLL: {
        RECT rc;
        GetClientRect(h, &rc);
        SCROLLINFO si = { sizeof(si), SIF_ALL };
        GetScrollInfo(h, SB_VERT, &si);
        int pos = g_scroll;
        switch (LOWORD(wp)) {
        case SB_LINEUP: pos -= S(40); break;
        case SB_LINEDOWN: pos += S(40); break;
        case SB_PAGEUP: pos -= rc.bottom; break;
        case SB_PAGEDOWN: pos += rc.bottom; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        case SB_TOP: pos = 0; break;
        case SB_BOTTOM: pos = ContentH(); break;
        }
        g_scroll = pos;
        UpdateScroll();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEWHEEL:
        g_scroll -= GET_WHEEL_DELTA_WPARAM(wp) * S(60) / WHEEL_DELTA;
        UpdateScroll();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_MOUSEMOVE: {
        if (!g_tracking) { TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 }; TrackMouseEvent(&t); g_tracking = true; }
        int c, b;
        HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), c, b);
        if (c != g_hoverCard || b != g_hoverBtn) { g_hoverCard = c; g_hoverBtn = b; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE:
        g_tracking = false;
        g_hoverCard = g_hoverBtn = -1;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT && g_hoverCard >= 0 && g_hoverBtn >= 0 && (g_hoverBtn == 100 || BtnEnabled(g_ad[g_hoverCard], g_hoverBtn))) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; }
        break;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), g_pressCard, g_pressBtn);
        if (g_pressBtn >= 0) SetCapture(h);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        if (GetCapture() == h) ReleaseCapture();
        int c, b;
        HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), c, b);
        int pc = g_pressCard, pb = g_pressBtn;
        g_pressCard = g_pressBtn = -1;
        InvalidateRect(h, nullptr, FALSE);
        if (c == pc && b == pb && b >= 0) OnCardButton(c, b);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
    HWND h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}
static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int sh = sr.bottom - sr.top, pad = S(14), W = rc.right;
    int bh = S(32), y = pad + S(6);
    int bw1 = S(120), bw2 = S(220), bw3 = S(110);
    int x = W - pad - bw3;
    MoveWindow(g_hHistory, x, y, bw3, bh, TRUE); x -= bw2 + S(8);
    MoveWindow(g_hRestoreAll, x, y, bw2, bh, TRUE); x -= bw1 + S(8);
    MoveWindow(g_hRefresh, x, y, bw1, bh, TRUE);
    int y2 = pad + S(56);
    MoveWindow(g_hVirt, pad + S(4), y2, S(250), S(24), TRUE);
    MoveWindow(g_hKeep, pad + S(270), y2, S(420), S(24), TRUE);
    int top = y2 + S(34);
    if (!g_elevated) {
        MoveWindow(g_hElevate, W - pad - S(250) - S(10), top + S(6), S(250), S(30), TRUE);
        top += S(54);
    } else ShowWindow(g_hElevate, SW_HIDE);
    g_headerH = top;
    MoveWindow(g_hCards, 0, top, W, rc.bottom - sh - top, TRUE);
    int parts[4] = { S(230), S(520), std::max(S(600), W - S(260)), -1 };
    SendMessageW(g_hStatus, SB_SETPARTS, 4, (LPARAM)parts);
    UpdateStatus();
    InvalidateRect(g_hWnd, nullptr, FALSE);
}
static void DrawButton(DRAWITEMSTRUCT* d) {
    bool en = !(d->itemState & ODS_DISABLED), down = (d->itemState & ODS_SELECTED) != 0, focus = (d->itemState & ODS_FOCUS) != 0;
    COLORREF bg = d->CtlID == IDC_ELEVATE ? RGB(150, 100, 20) : d->CtlID == IDC_RESTOREALL ? RGB(25, 95, 65) : RGB(38, 43, 56);
    if (!en) bg = RGB(28, 31, 40);
    if (down) bg = Lighten(bg, 25);
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    PaintBackdrop(dc, d->hwndItem, r.right, r.bottom);
    RoundBox(dc, r, bg, focus ? K_ACCENT : bg, S(10));
    wchar_t t[128];
    GetWindowTextW(d->hwndItem, t, 128);
    SetBkMode(dc, TRANSPARENT);
    Text(dc, t, r, en ? K_TEXT : K_DIM, g_hFontBold, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static void PaintMain(HDC hdc) {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, std::max(1, g_headerH));
    HGDIOBJ ob = SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);
    PaintBackdrop(dc, nullptr, rc.right, g_headerH);
    int pad = S(14);
    Text(dc, L"Cambiar MAC", { pad + S(4), pad, rc.right / 2, pad + S(34) }, K_TEXT, g_hFontTitle);
    int tw = TextW(dc, L"Cambiar MAC", g_hFontTitle);
    Text(dc, L"una MAC nueva en un clic por tarjeta · vuelve a la original cuando quieras", { pad + S(4) + tw + S(14), pad + S(8), rc.right - S(500), pad + S(30) }, K_DIM, g_hFont);
    if (!g_elevated) {
        int top = pad + S(56) + S(34);
        RECT b = { pad, top, rc.right - pad, top + S(42) };
        RoundBox(dc, b, RGB(60, 45, 15), RGB(150, 100, 20), S(10));
        RECT t = b;
        t.left += S(14);
        t.right -= S(280);
        Text(dc, L"⚠  Sin permisos de administrador: puedes ver las MAC, pero para cambiarlas hace falta abrirlo como administrador.", t, K_YELLOW, g_hFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    BitBlt(hdc, 0, 0, rc.right, g_headerH, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        g_hRefresh = Make(L"BUTTON", L"⟳  Actualizar", BS_OWNERDRAW, IDC_REFRESH);
        g_hRestoreAll = Make(L"BUTTON", L"↺  Volver todas a la original", BS_OWNERDRAW, IDC_RESTOREALL);
        g_hHistory = Make(L"BUTTON", L"📜  Historial", BS_OWNERDRAW, IDC_HISTORY);
        g_hVirt = Make(L"BUTTON", L"Mostrar adaptadores virtuales", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_VIRT);
        g_hKeep = Make(L"BUTTON", L"Mantener el fabricante en las aleatorias (solo cable)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_KEEP);
        g_hElevate = Make(L"BUTTON", L"🛡  Reabrir como administrador", BS_OWNERDRAW, IDC_ELEVATE);
        g_hCards = CreateWindowExW(0, L"CMCards", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL, 0, 0, 10, 10, h, (HMENU)IDC_CARDS, g_hInst, nullptr);
        g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, h, (HMENU)IDC_STATUS, g_hInst, nullptr);
        SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
        SendMessageW(g_hVirt, BM_SETCHECK, RegGet(L"Virtuales", 0) ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(g_hKeep, BM_SETCHECK, RegGet(L"Fabricante", 0) ? BST_CHECKED : BST_UNCHECKED, 0);
        SetTimer(h, 1, 3000, nullptr);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(980); mm->ptMinTrackSize.y = S(520); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        PaintMain(hdc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER: if (g_busy.empty() && !g_busyAll) Refresh(); return 0;
    case WM_APP_JOBDONE: {
        std::unique_ptr<JobResult> r((JobResult*)lp);
        if (wp == 1) g_busyAll = false;
        else { g_busy.erase(r->guid); g_note[r->guid] = { r->ok, r->msg }; }
        g_msg = (r->name.empty() ? L"" : r->name + L": ") + r->msg;
        if (!r->ok) MessageBeep(MB_ICONWARNING);
        Refresh(true);
        return 0;
    }
    case WM_DRAWITEM: DrawButton((DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN: case WM_CTLCOLOREDIT: return DarkCtlColor(msg, wp, lp);
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_REFRESH: g_note.clear(); Refresh(true); g_msg = L"Lista actualizada"; UpdateStatus(); break;
        case IDC_RESTOREALL: RestoreAll(); break;
        case IDC_HISTORY: {
            std::wstring p = HistoryPath();
            if (!FileExists(p)) HistoryAdd(L"(historial creado)");
            ShellExecuteW(h, L"open", L"notepad.exe", (L"\"" + p + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
            break;
        }
        case IDC_VIRT: RegSet(L"Virtuales", Checked(g_hVirt)); ApplyFilter(); UpdateStatus(); break;
        case IDC_KEEP: RegSet(L"Fabricante", Checked(g_hKeep)); break;
        case IDC_ELEVATE: Elevate(); break;
        }
        return 0;
    case WM_CLOSE:
        if ((!g_busy.empty() || g_busyAll) && MessageBoxW(h, L"Hay una tarjeta reiniciándose. ¿Salir igualmente?", L"CambiarMAC", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Línea de comandos
//   CambiarMAC.exe /listar [archivo]
//   CambiarMAC.exe /aleatoria "<nombre o GUID>" [archivo]
//   CambiarMAC.exe /poner "<nombre o GUID>" 02:11:22:33:44:55 [archivo]
//   CambiarMAC.exe /original "<nombre o GUID>" | todas [archivo]
// ---------------------------------------------------------------------
static std::wstring g_cliOut;
static void Out(const std::wstring& s) { g_cliOut += s + L"\r\n"; }
static void FlushOut(const wchar_t* file) {
    if (file) {
        std::string u = WToUtf8(g_cliOut);
        HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        DWORD w;
        if (f != INVALID_HANDLE_VALUE) { WriteFile(f, "\xEF\xBB\xBF", 3, &w, nullptr); WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
    }
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        HANDLE o = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD w;
        std::wstring s = L"\r\n" + g_cliOut;
        if (!WriteConsoleW(o, s.c_str(), (DWORD)s.size(), &w, nullptr)) { std::string u = WToUtf8(s); WriteFile(o, u.data(), (DWORD)u.size(), &w, nullptr); }
    }
}
static int Cli(int argc, LPWSTR* argv) {
    std::wstring mode = argv[1];
    auto list = ListAdapters();
    auto find = [&](const std::wstring& q) -> const Adapter* {
        for (auto& a : list) if (EqualsI(a.name, q) || EqualsI(a.guid, q)) return &a;
        for (auto& a : list) if (ContainsI(a.name, q) || ContainsI(a.desc, q)) return &a;
        return nullptr;
    };
    int rc = 0;
    const wchar_t* file = nullptr;
    if (EqualsI(mode, L"/listar")) {
        file = argc >= 3 ? argv[2] : nullptr;
        Out(Fmt(L"%d adaptadores  (administrador: %s)", (int)list.size(), IsElevated() ? L"sí" : L"no"));
        for (auto& a : list)
            Out(Fmt(L"- %s | %s | actual %s | fábrica %s | %s | %s%s | registro %s | NetworkAddress=%s | driver lo anuncia: %s",
                    a.name.c_str(), a.desc.c_str(), MacText(a.cur).c_str(), a.hasPerm ? MacText(a.perm).c_str() : L"?",
                    a.up ? L"conectada" : L"desconectada", !a.hardware ? L"virtual" : a.wifi ? L"wifi" : L"cable",
                    a.ipv4.empty() ? L"" : (L" " + a.ipv4).c_str(), a.regKey.c_str(), a.regValue.empty() ? L"(no)" : a.regValue.c_str(), a.driverParam ? L"sí" : L"no"));
    } else if ((EqualsI(mode, L"/aleatoria") || EqualsI(mode, L"/original")) && argc >= 3) {
        file = argc >= 4 ? argv[3] : nullptr;
        if (EqualsI(mode, L"/original") && EqualsI(argv[2], L"todas")) {
            JobResult r = RunRestoreAll();
            Out(r.msg);
            rc = r.ok ? 0 : 1;
        } else if (const Adapter* a = find(argv[2])) {
            JobResult r = RunChange(*a, EqualsI(mode, L"/aleatoria") ? RandomMac(*a, false) : L"");
            Out(a->name + L": " + r.msg);
            rc = r.ok ? 0 : 1;
        } else { Out(L"No encontré el adaptador: " + std::wstring(argv[2])); rc = 2; }
    } else if (EqualsI(mode, L"/poner") && argc >= 4) {
        file = argc >= 5 ? argv[4] : nullptr;
        BYTE b[6];
        if (!ParseMac(argv[3], b) || IsMulticast(b)) { Out(L"MAC no válida: " + std::wstring(argv[3])); rc = 2; }
        else if (const Adapter* a = find(argv[2])) {
            JobResult r = RunChange(*a, MacText(b, nullptr));
            Out(a->name + L": " + r.msg);
            rc = r.ok ? 0 : 1;
        } else { Out(L"No encontré el adaptador: " + std::wstring(argv[2])); rc = 2; }
    } else {
        Out(L"Uso: CambiarMAC.exe /listar | /aleatoria <nombre> | /poner <nombre> <MAC> | /original <nombre|todas>   [archivo de salida]");
        rc = 2;
    }
    FlushOut(file);
    return rc;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_elevated = IsElevated();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2 && EqualsI(argv[1], L"/simular")) g_simulate = true;
    else if (argv && argc >= 2 && argv[1][0] == L'/') ExitProcess((UINT)Cli(argc, argv));

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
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
    lf.lfHeight = -S(21);
    g_hFontTitle = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = -S(11);
    g_hFontSmall = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(24);
    wcscpy(lf.lfFaceName, L"Segoe UI Emoji");
    g_hFontIcon = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    wcscpy(lf.lfFaceName, L"Consolas");
    lf.lfHeight = -S(14);
    g_hFontMono = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(25);
    lf.lfWeight = FW_BOLD;
    g_hFontMonoBig = CreateFontIndirectW(&lf);
    DarkInit();
    LoadWallpaper();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"CambiarMACMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW c2 = {};
    c2.cbSize = sizeof(c2);
    c2.hInstance = hInst;
    c2.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c2.lpfnWndProc = CardsProc;
    c2.lpszClassName = L"CMCards";
    RegisterClassExW(&c2);
    c2.lpfnWndProc = AskProc;
    c2.lpszClassName = L"CMAsk";
    c2.hIcon = wc.hIconSm;
    RegisterClassExW(&c2);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1180), (int)(wa.right - wa.left)), ht = std::min(S(820), (int)(wa.bottom - wa.top));
    std::wstring title = L"CambiarMAC \u2014 MAC de las tarjetas de red" + std::wstring(g_elevated ? L"  (administrador)" : L"") + (g_simulate ? L"  [MODO PRÁCTICA: no cambia nada]" : L"") + L"   \u00b7   " + kCredit;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    g_msg = g_elevated ? L"Listo. Un clic en «MAC aleatoria» y la tarjeta se reinicia con la nueva." : L"Modo solo lectura";
    Refresh(true);
    Layout();
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    ExitProcess((UINT)msg.wParam);
}
