// =====================================================================
//  ui_oscuro.h - Fondo (wallpaper difuminado) y modo oscuro
//  (el mismo kit que VerConexiones, EscanearArchivos y EscanearRed)
// =====================================================================
#pragma once
#include "comun.h"
static bool g_logoBg = false;          // filas transparentes (hay fondo)
static HBITMAP g_wallSrc = nullptr;
static int g_wallW = 0, g_wallH = 0;
static bool g_wallTried = false;
struct WallCache { int w, h; HBITMAP bmp; };
static std::vector<WallCache> g_wallCache;

static void LoadWallpaper() {
    if (g_wallTried) return;
    g_wallTried = true;
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(3), MAKEINTRESOURCEW(10));   // 10 = RT_RCDATA
    if (!r) return;
    HGLOBAL res = LoadResource(nullptr, r);
    DWORD sz = SizeofResource(nullptr, r);
    const void* data = res ? LockResource(res) : nullptr;
    if (!data || !sz) return;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sz);
    if (!g) return;
    memcpy(GlobalLock(g), data, sz);
    GlobalUnlock(g);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IStream* st = nullptr;
    if (FAILED(CreateStreamOnHGlobal(g, TRUE, &st))) { GlobalFree(g); return; }
    IPicture* pic = nullptr;
    if (SUCCEEDED(OleLoadPicture(st, (LONG)sz, FALSE, IID_IPicture, (void**)&pic)) && pic) {
        OLE_HANDLE hb = 0;
        if (SUCCEEDED(pic->get_Handle(&hb)) && hb) {
            g_wallSrc = (HBITMAP)CopyImage((HBITMAP)(UINT_PTR)hb, IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION);
            BITMAP bm = {};
            if (g_wallSrc && GetObjectW(g_wallSrc, sizeof(bm), &bm)) { g_wallW = bm.bmWidth; g_wallH = bm.bmHeight; }
        }
        pic->Release();
    }
    st->Release();
}

// El wallpaper escalado (recortado para cubrir sin deformar) al tamaño pedido
static HBITMAP WallFor(HDC ref, int w, int h) {
    for (auto& c : g_wallCache) if (c.w == w && c.h == h) return c.bmp;
    if (!g_wallSrc || w <= 0 || h <= 0) return nullptr;
    HBITMAP bmp = CreateCompatibleBitmap(ref, w, h);
    if (!bmp) return nullptr;
    HDC src = CreateCompatibleDC(ref), dst = CreateCompatibleDC(ref);
    HGDIOBJ os = SelectObject(src, g_wallSrc), od = SelectObject(dst, bmp);
    double sc = std::max((double)w / g_wallW, (double)h / g_wallH);
    int cw = std::max(1, (int)(w / sc)), ch = std::max(1, (int)(h / sc));
    int cx = (g_wallW - cw) / 2, cy = (g_wallH - ch) / 2;
    SetStretchBltMode(dst, HALFTONE);
    SetBrushOrgEx(dst, 0, 0, nullptr);
    StretchBlt(dst, 0, 0, w, h, src, cx, cy, cw, ch, SRCCOPY);
    SelectObject(src, os);
    SelectObject(dst, od);
    DeleteDC(src);
    DeleteDC(dst);
    if (g_wallCache.size() >= 10) { DeleteObject(g_wallCache.front().bmp); g_wallCache.erase(g_wallCache.begin()); }
    g_wallCache.push_back({ w, h, bmp });
    return bmp;
}

// Zona que la lista está repintando ahora (el fondo solo se pinta ahí: si se
// pintara entero, borraría el texto de las filas que no se vuelven a dibujar)
static HWND g_wallPaintWnd = nullptr;
static RECT g_wallPaintRc = {};

// Al desplazar, la lista se repinta entera para que el fondo no se mueva con las filas
static LRESULT CALLBACK LogoListProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (msg == WM_PAINT) {
        UINT_PTR key = (UINT_PTR)MAKELONG(ListView_GetTopIndex(h) & 0xFFFF, GetScrollPos(h, SB_HORZ) & 0xFFFF) + 1;
        if ((UINT_PTR)GetPropW(h, L"LogoKey") != key) {
            SetPropW(h, L"LogoKey", (HANDLE)key);
            InvalidateRect(h, nullptr, FALSE);
        }
        RECT ur;
        if (!GetUpdateRect(h, &ur, FALSE)) GetClientRect(h, &ur);
        HWND prevWnd = g_wallPaintWnd;
        RECT prevRc = g_wallPaintRc;
        g_wallPaintWnd = h;
        g_wallPaintRc = ur;
        LRESULT r = DefSubclassProc(h, msg, wp, lp);
        g_wallPaintWnd = prevWnd;
        g_wallPaintRc = prevRc;
        return r;
    } else if (msg == WM_VSCROLL || msg == WM_HSCROLL || msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL || msg == WM_KEYDOWN) {
        LRESULT r = DefSubclassProc(h, msg, wp, lp);
        RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        return r;
    } else if (msg == WM_SIZE) {
        InvalidateRect(h, nullptr, FALSE);
    } else if (msg == WM_NCDESTROY) {
        RemovePropW(h, L"LogoKey");
        RemoveWindowSubclass(h, LogoListProc, 1);
    }
    return DefSubclassProc(h, msg, wp, lp);
}

// (bg, opacidad y tamaño se ignoran: se mantienen por compatibilidad de llamadas)
static void SetListLogo(HWND lv, COLORREF, int, int) {
    LoadWallpaper();
    if (!g_wallSrc) return;
    ListView_SetTextBkColor(lv, CLR_NONE);
    SetWindowSubclass(lv, LogoListProc, 1, 0);
    g_logoBg = true;
}

// Copia al DC el trozo del wallpaper que cae en r (coordenadas de la lista)
static void BlitWall(HWND lv, HDC dc, RECT r) {
    RECT rc;
    GetClientRect(lv, &rc);
    int top = 0;
    HWND hdr = ListView_GetHeader(lv);
    if (hdr && IsWindowVisible(hdr)) {
        RECT hr;
        GetWindowRect(hdr, &hr);
        top = hr.bottom - hr.top;
    }
    int w = rc.right, hgt = rc.bottom - top;
    RECT area = { 0, top, w, top + hgt }, part;
    if (!IntersectRect(&part, &area, &r)) return;
    if (g_wallPaintWnd == lv) {
        RECT p2;
        if (!IntersectRect(&p2, &part, &g_wallPaintRc)) return;
        part = p2;
    }
    HBITMAP bmp = WallFor(dc, w, hgt);
    if (!bmp) return;
    HDC m = CreateCompatibleDC(dc);
    HGDIOBJ o = SelectObject(m, bmp);
    BitBlt(dc, part.left, part.top, part.right - part.left, part.bottom - part.top, m, part.left, part.top - top, SRCCOPY);
    SelectObject(m, o);
    DeleteDC(m);
}

// Antes de dibujar cada fila: su trozo de fondo (solo esa fila, para no
// borrar el texto de las demás cuando Windows repinta una sola)
static void DrawRowBg(const NMCUSTOMDRAW& cd) {
    if (!g_wallSrc || !g_logoBg) return;
    RECT r;
    if (!ListView_GetItemRect(cd.hdr.hwndFrom, (int)cd.dwItemSpec, &r, LVIR_BOUNDS)) return;
    BlitWall(cd.hdr.hwndFrom, cd.hdc, r);
}

// Al empezar a pintar: solo los huecos sin filas (debajo de la última y a la derecha de las columnas)
static void DrawListLogo(const NMCUSTOMDRAW& cd) {
    if (!g_wallSrc || !g_logoBg) return;
    HWND lv = cd.hdr.hwndFrom;
    RECT rc;
    GetClientRect(lv, &rc);
    int n = ListView_GetItemCount(lv);
    if (n <= 0) { BlitWall(lv, cd.hdc, rc); return; }
    int first = ListView_GetTopIndex(lv);
    int last = std::min(n - 1, first + ListView_GetCountPerPage(lv));
    RECT a, b;
    if (!ListView_GetItemRect(lv, first, &a, LVIR_BOUNDS) || !ListView_GetItemRect(lv, last, &b, LVIR_BOUNDS)) {
        BlitWall(lv, cd.hdc, rc);
        return;
    }
    RECT below = { rc.left, b.bottom, rc.right, rc.bottom };
    RECT right = { a.right, a.top, rc.right, b.bottom };
    RECT above = { rc.left, rc.top, rc.right, a.top };
    if (!IsRectEmpty(&below)) BlitWall(lv, cd.hdc, below);
    if (!IsRectEmpty(&right)) BlitWall(lv, cd.hdc, right);
    if (!IsRectEmpty(&above)) BlitWall(lv, cd.hdc, above);
}

// ---------------------------------------------------------------------
//  Modo oscuro: paleta, barra de título, menús, casillas, pestañas y
//  barra de estado pintadas a mano (los controles estándar son claros).
// ---------------------------------------------------------------------
static const COLORREF K_BG      = RGB(15, 17, 22);
static const COLORREF K_PANEL   = RGB(21, 24, 31);
static const COLORREF K_BAR     = RGB(11, 13, 17);
static const COLORREF K_INPUT   = RGB(28, 32, 41);
static const COLORREF K_BORDER  = RGB(48, 54, 66);
static const COLORREF K_TEXT    = RGB(226, 231, 239);
static const COLORREF K_TEXT2   = RGB(170, 180, 195);
static const COLORREF K_DIM     = RGB(125, 135, 150);
static const COLORREF K_ACCENT  = RGB(190, 110, 255);
static const COLORREF K_CYAN    = RGB(90, 215, 255);    // IPs locales
static const COLORREF K_AQUA    = RGB(110, 240, 200);   // IPs remotas
static const COLORREF K_BLUE    = RGB(115, 165, 255);
static const COLORREF K_GREEN   = RGB(80, 230, 140);
static const COLORREF K_YELLOW  = RGB(255, 205, 90);    // puertos
static const COLORREF K_ORANGE  = RGB(255, 150, 70);
static const COLORREF K_RED     = RGB(255, 95, 95);
static const COLORREF K_MAGENTA = RGB(210, 140, 255);   // servicios
static const COLORREF K_ROWNEW  = RGB(16, 58, 34);      // fondo fila nueva
static const COLORREF K_ROWGONE = RGB(66, 20, 26);      // fondo fila cerrada/borrada

static HBRUSH g_kBg = nullptr, g_kInput = nullptr, g_kPanel = nullptr;
static DWORD g_kBuild = 0;

static void DarkInit() {
    g_kBg = CreateSolidBrush(K_BG);
    g_kInput = CreateSolidBrush(K_INPUT);
    g_kPanel = CreateSolidBrush(K_PANEL);
    typedef LONG(WINAPI * PFN_RtlGetVersion)(OSVERSIONINFOW*);
    if (HMODULE nt = GetModuleHandleW(L"ntdll.dll"))
        if (auto fn = (PFN_RtlGetVersion)(void*)GetProcAddress(nt, "RtlGetVersion")) {
            OSVERSIONINFOW v = {};
            v.dwOSVersionInfoSize = sizeof(v);
            if (fn(&v) == 0) g_kBuild = v.dwBuildNumber;
        }
    if (g_kBuild >= 18362) {   // menús contextuales oscuros (Windows 10 1903+)
        if (HMODULE ux = LoadLibraryW(L"uxtheme.dll")) {
            typedef int(WINAPI * PFN_Mode)(int);
            typedef void(WINAPI * PFN_Flush)();
            auto setMode = (PFN_Mode)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135));
            auto flush = (PFN_Flush)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(136));
            if (setMode) setMode(2);
            if (flush) flush();
        }
    }
}

static void DarkTitle(HWND h) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    typedef HRESULT(WINAPI * PFN)(HWND, DWORD, LPCVOID, DWORD);
    auto fn = (PFN)(void*)GetProcAddress(dwm, "DwmSetWindowAttribute");
    BOOL on = TRUE;
    if (fn && FAILED(fn(h, 20, &on, sizeof(on)))) fn(h, 19, &on, sizeof(on));
}

// Casilla de verificación oscura
static LRESULT CALLBACK DarkCheckProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, g_kBg);
        bool on = SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
        bool en = IsWindowEnabled(h) != FALSE;
        int bs = S(14);
        RECT b = { 0, (rc.bottom - bs) / 2, bs, (rc.bottom - bs) / 2 + bs };
        HBRUSH fill = CreateSolidBrush(on ? K_ACCENT : K_INPUT);
        HPEN pen = CreatePen(PS_SOLID, 1, on ? K_ACCENT : K_BORDER);
        HGDIOBJ ob = SelectObject(dc, fill), op = SelectObject(dc, pen);
        RoundRect(dc, b.left, b.top, b.right, b.bottom, S(4), S(4));
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(fill);
        DeleteObject(pen);
        if (on) {
            HPEN tick = CreatePen(PS_SOLID, std::max(2, S(2)), RGB(255, 255, 255));
            op = SelectObject(dc, tick);
            MoveToEx(dc, b.left + bs * 3 / 14, b.top + bs * 7 / 14, nullptr);
            LineTo(dc, b.left + bs * 6 / 14, b.top + bs * 10 / 14);
            LineTo(dc, b.left + bs * 11 / 14, b.top + bs * 4 / 14);
            SelectObject(dc, op);
            DeleteObject(tick);
        }
        wchar_t txt[128];
        GetWindowTextW(h, txt, 128);
        HGDIOBJ of = SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, en ? K_TEXT : K_DIM);
        RECT tr = { b.right + S(6), 0, rc.right, rc.bottom };
        DrawTextW(dc, txt, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    case BM_SETCHECK: case BM_SETSTATE: case BM_CLICK: case WM_ENABLE: case WM_SETTEXT:
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_KEYDOWN: case WM_KEYUP: case WM_UPDATEUISTATE: case WM_MOUSELEAVE: case WM_CAPTURECHANGED: {
        LRESULT r = DefSubclassProc(h, m, wp, lp);
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, DarkCheckProc, 2);
        break;
    }
    return DefSubclassProc(h, m, wp, lp);
}

// Pestañas oscuras: texto y una raya de color bajo la pestaña activa
static LRESULT CALLBACK DarkTabProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, g_kBg);
        HGDIOBJ of = SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        SetBkMode(dc, TRANSPARENT);
        int sel = TabCtrl_GetCurSel(h), n = TabCtrl_GetItemCount(h), bottom = 0;
        for (int i = 0; i < n; ++i) {
            RECT r;
            TabCtrl_GetItemRect(h, i, &r);
            bottom = std::max(bottom, (int)r.bottom);
            wchar_t buf[128] = {};
            TCITEMW ti = {};
            ti.mask = TCIF_TEXT;
            ti.pszText = buf;
            ti.cchTextMax = 128;
            TabCtrl_GetItem(h, i, &ti);
            SetTextColor(dc, i == sel ? K_TEXT : K_DIM);
            DrawTextW(dc, buf, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (i == sel) {
                RECT u = { r.left + S(8), r.bottom - S(3), r.right - S(8), r.bottom };
                HBRUSH a = CreateSolidBrush(K_ACCENT);
                FillRect(dc, &u, a);
                DeleteObject(a);
            }
        }
        RECT line = { 0, bottom, rc.right, bottom + 1 };
        HBRUSH lb = CreateSolidBrush(K_BORDER);
        FillRect(dc, &line, lb);
        DeleteObject(lb);
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    case TCM_SETCURSEL: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_KEYDOWN: case WM_SIZE: {
        LRESULT r = DefSubclassProc(h, m, wp, lp);
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, DarkTabProc, 3);
        break;
    }
    return DefSubclassProc(h, m, wp, lp);
}

// Barra de estado oscura (la última parte es la firma, en el color de acento)
static LRESULT CALLBACK DarkStatusProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    switch (m) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH bg = CreateSolidBrush(K_BAR), br = CreateSolidBrush(K_BORDER);
        FillRect(dc, &rc, bg);
        RECT top = { 0, 0, rc.right, 1 };
        FillRect(dc, &top, br);
        HGDIOBJ of = SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        SetBkMode(dc, TRANSPARENT);
        int edges[16];
        int n = (int)SendMessageW(h, SB_GETPARTS, 16, (LPARAM)edges);
        for (int i = 0; i < n; ++i) {
            int left = i ? edges[i - 1] : 0, right = (edges[i] < 0 || i == n - 1) ? rc.right : edges[i];
            int len = LOWORD(SendMessageW(h, SB_GETTEXTLENGTHW, i, 0));
            std::wstring t(len + 1, L'\0');
            SendMessageW(h, SB_GETTEXTW, i, (LPARAM)&t[0]);
            t.resize(len);
            bool credit = i == n - 1 && t.find(L"@tio.sistemas") != std::wstring::npos;
            SetTextColor(dc, credit ? K_ACCENT : i == 0 ? K_TEXT : K_TEXT2);
            RECT tr = { left + S(8), 1, right - S(8), rc.bottom };
            DrawTextW(dc, t.c_str(), -1, &tr, (credit ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (i < n - 1) {
                RECT sep = { right, S(4), right + 1, rc.bottom - S(4) };
                FillRect(dc, &sep, br);
            }
        }
        SelectObject(dc, of);
        DeleteObject(bg);
        DeleteObject(br);
        EndPaint(h, &ps);
        return 0;
    }
    case SB_SETTEXTW: case SB_SETPARTS: case WM_SIZE: {
        LRESULT r = DefSubclassProc(h, m, wp, lp);
        InvalidateRect(h, nullptr, FALSE);
        return r;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, DarkStatusProc, 4);
        break;
    }
    return DefSubclassProc(h, m, wp, lp);
}

// Texto claro en los encabezados de columna (el tema oscuro los deja grises)
static LRESULT CALLBACK DarkListHdrProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (m == WM_NOTIFY) {
        auto* nh = (NMHDR*)lp;
        if (nh->code == NM_CUSTOMDRAW && nh->hwndFrom == ListView_GetHeader(h)) {
            auto* cd = (NMCUSTOMDRAW*)lp;
            if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
            if (cd->dwDrawStage == CDDS_ITEMPREPAINT) {
                SetTextColor(cd->hdc, K_TEXT2);
                return CDRF_DODEFAULT;
            }
        }
    } else if (m == WM_NCDESTROY) {
        RemoveWindowSubclass(h, DarkListHdrProc, 5);
    }
    return DefSubclassProc(h, m, wp, lp);
}

static BOOL CALLBACK DarkChildEnum(HWND c, LPARAM) {    wchar_t cls[64] = {};
    GetClassNameW(c, cls, 64);
    bool v1903 = g_kBuild >= 18362, v1809 = g_kBuild >= 17763;
    if (!lstrcmpiW(cls, L"Button")) {
        LONG st = GetWindowLongW(c, GWL_STYLE) & BS_TYPEMASK;
        if (st == BS_AUTOCHECKBOX || st == BS_CHECKBOX || st == BS_AUTORADIOBUTTON || st == BS_RADIOBUTTON)
            SetWindowSubclass(c, DarkCheckProc, 2, 0);
        else if (v1809) SetWindowTheme(c, L"DarkMode_Explorer", nullptr);
    } else if (!lstrcmpiW(cls, L"Edit") || !lstrcmpiW(cls, L"ComboBox")) {
        if (v1903) SetWindowTheme(c, L"DarkMode_CFD", nullptr);
    } else if (!lstrcmpiW(cls, WC_TABCONTROLW)) {
        SetWindowSubclass(c, DarkTabProc, 3, 0);
    } else if (!lstrcmpiW(cls, STATUSCLASSNAMEW)) {
        SetWindowSubclass(c, DarkStatusProc, 4, 0);
    } else if (!lstrcmpiW(cls, WC_LISTVIEWW)) {
        SetWindowTheme(c, L"DarkMode_Explorer", nullptr);
        if (v1809) SetWindowTheme(ListView_GetHeader(c), L"DarkMode_ItemsView", nullptr);
        SetWindowSubclass(c, DarkListHdrProc, 5, 0);
        ListView_SetBkColor(c, K_PANEL);
        if (!g_logoBg) ListView_SetTextBkColor(c, K_PANEL);
        ListView_SetTextColor(c, K_TEXT);
    }
    return TRUE;
}

static void DarkApply(HWND main) {
    DarkTitle(main);
    EnumChildWindows(main, DarkChildEnum, 0);
}

// Colores de etiquetas, campos de texto y listas desplegables
static LRESULT DarkCtlColor(UINT msg, WPARAM wp, LPARAM) {
    HDC dc = (HDC)wp;
    switch (msg) {
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        SetTextColor(dc, K_TEXT);
        SetBkColor(dc, K_INPUT);
        return (LRESULT)g_kInput;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORDLG:
        SetTextColor(dc, K_TEXT2);
        SetBkColor(dc, K_BG);
        return (LRESULT)g_kBg;
    }
    return 0;
}

