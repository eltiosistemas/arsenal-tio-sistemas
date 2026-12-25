// =====================================================================
//  selector.h - Elegir una región de la pantalla (o una ventana con un clic)
//  Congela la pantalla, la oscurece y deja arrastrar un rectángulo.
// =====================================================================
#pragma once
#include "captura.h"

struct SelState {
    Dib shot, dark;
    RECT vs = {};
    bool drag = false, done = false, ok = false;
    POINT a = {}, b = {}, cur = {};
    std::vector<RECT> wins;   // ventanas visibles (coordenadas de la superposición), de delante hacia atrás
    RECT result = {};
};
static SelState* g_sel = nullptr;

static RECT SelRect() {
    RECT r = { std::min(g_sel->a.x, g_sel->b.x), std::min(g_sel->a.y, g_sel->b.y), std::max(g_sel->a.x, g_sel->b.x), std::max(g_sel->a.y, g_sel->b.y) };
    return r;
}
static int SelHover() {
    for (size_t i = 0; i < g_sel->wins.size(); ++i) if (PtInRect(&g_sel->wins[i], g_sel->cur)) return (int)i;
    return -1;
}

static LRESULT CALLBACK SelProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    SelState& s = *g_sel;
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        Dib buf;
        buf.Make(s.shot.w, s.shot.h);
        BitBlt(buf.dc, 0, 0, buf.w, buf.h, s.dark.dc, 0, 0, SRCCOPY);
        RECT r = {};
        bool have = false;
        if (s.drag) { r = SelRect(); have = r.right - r.left > 2 || r.bottom - r.top > 2; }
        else { int hv = SelHover(); if (hv >= 0) { r = s.wins[hv]; have = true; } }
        if (have) {
            BitBlt(buf.dc, r.left, r.top, r.right - r.left, r.bottom - r.top, s.shot.dc, r.left, r.top, SRCCOPY);
            HPEN pen = CreatePen(PS_SOLID, std::max(2, S(2)), K_ACCENT);
            HGDIOBJ op = SelectObject(buf.dc, pen), ob = SelectObject(buf.dc, GetStockObject(NULL_BRUSH));
            Rectangle(buf.dc, r.left, r.top, r.right, r.bottom);
            SelectObject(buf.dc, op);
            SelectObject(buf.dc, ob);
            DeleteObject(pen);
            std::wstring t = Fmt(L"  %d × %d  ", r.right - r.left, r.bottom - r.top);
            HGDIOBJ of = SelectObject(buf.dc, g_hFontBold);
            SIZE sz;
            GetTextExtentPoint32W(buf.dc, t.c_str(), (int)t.size(), &sz);
            int ly = r.top - sz.cy - S(8);
            if (ly < 0) ly = r.top + S(6);
            RECT lb = { r.left, ly, r.left + sz.cx, ly + sz.cy + S(4) };
            HBRUSH br = CreateSolidBrush(K_ACCENT);
            FillRect(buf.dc, &lb, br);
            DeleteObject(br);
            SetBkMode(buf.dc, TRANSPARENT);
            SetTextColor(buf.dc, RGB(255, 255, 255));
            DrawTextW(buf.dc, t.c_str(), -1, &lb, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(buf.dc, of);
        }
        // cruz guía
        HPEN guide = CreatePen(PS_DOT, 1, RGB(200, 200, 210));
        HGDIOBJ og = SelectObject(buf.dc, guide);
        SetBkMode(buf.dc, TRANSPARENT);
        MoveToEx(buf.dc, s.cur.x, 0, nullptr); LineTo(buf.dc, s.cur.x, buf.h);
        MoveToEx(buf.dc, 0, s.cur.y, nullptr); LineTo(buf.dc, buf.w, s.cur.y);
        SelectObject(buf.dc, og);
        DeleteObject(guide);
        // ayuda arriba, en la pantalla donde está el ratón
        POINT sp = { s.cur.x + s.vs.left, s.cur.y + s.vs.top };
        MONITORINFO mi = { sizeof(mi) };
        GetMonitorInfoW(MonitorFromPoint(sp, MONITOR_DEFAULTTONEAREST), &mi);
        const wchar_t* help = L"   Arrastra para elegir una zona   ·   Clic = la ventana bajo el ratón   ·   Esc = cancelar   ";
        HGDIOBJ of = SelectObject(buf.dc, g_hFontBold);
        SIZE hs;
        GetTextExtentPoint32W(buf.dc, help, lstrlenW(help), &hs);
        int cx = (mi.rcMonitor.left + mi.rcMonitor.right) / 2 - s.vs.left;
        RECT hb = { cx - hs.cx / 2, mi.rcMonitor.top - s.vs.top + S(18), cx + hs.cx / 2, mi.rcMonitor.top - s.vs.top + S(18) + hs.cy + S(12) };
        HBRUSH hbg = CreateSolidBrush(RGB(20, 22, 30));
        FillRect(buf.dc, &hb, hbg);
        DeleteObject(hbg);
        SetTextColor(buf.dc, K_TEXT);
        DrawTextW(buf.dc, help, -1, &hb, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(buf.dc, of);
        BitBlt(hdc, 0, 0, buf.w, buf.h, buf.dc, 0, 0, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
        s.cur = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (s.drag) s.b = s.cur;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        s.drag = true;
        s.a = s.b = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        SetCapture(h);
        return 0;
    case WM_LBUTTONUP: {
        ReleaseCapture();
        s.b = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT r = SelRect();
        if (r.right - r.left < 6 && r.bottom - r.top < 6) {   // clic: la ventana de debajo
            s.cur = s.b;
            int hv = SelHover();
            if (hv < 0) { s.drag = false; return 0; }
            r = s.wins[hv];
        }
        if (r.right - r.left < 8 || r.bottom - r.top < 8) { s.drag = false; InvalidateRect(h, nullptr, FALSE); return 0; }
        s.result = r;
        s.ok = true;
        s.done = true;
        return 0;
    }
    case WM_RBUTTONUP: s.done = true; return 0;
    case WM_KEYDOWN: if (wp == VK_ESCAPE) s.done = true; return 0;
    case WM_SETCURSOR: SetCursor(LoadCursor(nullptr, IDC_CROSS)); return TRUE;
    case WM_CLOSE: s.done = true; return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// Devuelve la región en coordenadas de escritorio. Si crop no es null, copia ahí los píxeles.
struct SelWinCtx { SelState* s; HWND owner; };
// función normal con CALLBACK (stdcall): en 32 bits una lambda no sirve aquí
static BOOL CALLBACK SelWindowsProc(HWND h, LPARAM lp) {
    auto* c = (SelWinCtx*)lp;
    if (h == c->owner || !IsWindowVisible(h) || IsIconic(h) || IsCloaked(h)) return TRUE;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TRANSPARENT) return TRUE;
    RECT r = VisibleRect(h);
    if (r.right - r.left < 30 || r.bottom - r.top < 20) return TRUE;
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    bool desktop = !lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW");
    if (desktop) return TRUE;
    OffsetRect(&r, -c->s->vs.left, -c->s->vs.top);
    c->s->wins.push_back(r);
    return TRUE;
}
static bool SelectRegion(HWND owner, RECT& out, Dib* crop) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW c = {};
        c.cbSize = sizeof(c);
        c.lpfnWndProc = SelProc;
        c.hInstance = g_hInst;
        c.hCursor = LoadCursor(nullptr, IDC_CROSS);
        c.lpszClassName = L"GBSelect";
        RegisterClassExW(&c);
        reg = true;
    }
    SelState s;
    if (!GrabVirtualScreen(s.shot, s.vs)) return false;
    s.dark.CopyFrom(s.shot);
    for (size_t i = 0; i < (size_t)s.dark.w * s.dark.h; ++i) {
        uint32_t p = s.dark.px[i];
        s.dark.px[i] = 0xFF000000 | ((((p >> 16) & 0xFF) * 4 / 10) << 16) | ((((p >> 8) & 0xFF) * 4 / 10) << 8) | ((p & 0xFF) * 4 / 10);
    }
    SelWinCtx ctx = { &s, owner };
    EnumWindows(SelWindowsProc, (LPARAM)&ctx);
    // las pantallas enteras, al final (clic en el escritorio = pantalla completa)
    for (auto& m : ListMonitors()) { RECT r = m.rc; OffsetRect(&r, -s.vs.left, -s.vs.top); s.wins.push_back(r); }
    GetCursorPos(&s.cur);
    s.cur.x -= s.vs.left;
    s.cur.y -= s.vs.top;
    g_sel = &s;
    HWND w = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"GBSelect", L"Elegir región", WS_POPUP, s.vs.left, s.vs.top, s.shot.w, s.shot.h, nullptr, nullptr, g_hInst, nullptr);
    ShowWindow(w, SW_SHOW);
    SetForegroundWindow(w);
    SetFocus(w);
    MSG msg;
    while (!s.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { s.done = true; break; }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DestroyWindow(w);
    g_sel = nullptr;
    if (!s.ok) return false;
    out = s.result;
    if (crop && crop->Make(out.right - out.left, out.bottom - out.top)) BitBlt(crop->dc, 0, 0, crop->w, crop->h, s.shot.dc, out.left, out.top, SRCCOPY);
    OffsetRect(&out, s.vs.left, s.vs.top);
    return true;
}
