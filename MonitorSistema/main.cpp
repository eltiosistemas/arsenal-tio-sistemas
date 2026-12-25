// =====================================================================
//  MonitorSistema - Monitor del sistema completo para Windows
//  En C++ puro + Win32 API, sin dependencias (solo DLLs del sistema).
//
//  Junta en un solo programa lo que hacían los scripts de PowerShell:
//    Resumen     (EstadoSistema.ps1)  hora, CPU, RAM, red, discos, avisos
//    Procesos    (Procesos.ps1)       CPU, RAM y disco por programa
//    Discos      (Discos.ps1)         salud, temperatura, particiones
//    Red         (Red.ps1)            ancho de banda por programa
//    Conexiones  (Conexiones.ps1)     a qué IPs se conecta cada programa y puertos
//    Amenazas    (BuscarAmenazas.ps1) sospechas de malware (no borra nada)
//
//  Created by @tio.sistemas (TikTok)
// =====================================================================

#include "comun.h"
#include "ui_oscuro.h"
#include "sistema.h"
#include "tabla.h"
#include "procesos.h"
#include "discos.h"
#include "red.h"
#include "amenazas.h"

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "msimg32.lib")

// ---------------------------------------------------------------------
//  Identificadores
// ---------------------------------------------------------------------
enum {
    IDC_LBLFILTER = 100, IDC_FILTER, IDC_TAB, IDC_INFO, IDC_DASH, IDC_STATUS, IDC_SAVE, IDC_ADMIN,
    IDC_GROUP, IDC_DISKREFRESH, IDC_RESETNET, IDC_CONVIEW, IDC_DNS, IDC_SCAN, IDC_BLACKLIST, IDC_VT, IDC_DEFSCAN,
    IDC_LIST0 = 200,   // + número de pestaña
};
enum {
    IDM_COPYROW = 1000, IDM_COPYPATH, IDM_COPYIP, IDM_OPENLOC, IDM_FILEPROPS, IDM_KILL, IDM_SHOWCONNS,
    IDM_FILTERPROG, IDM_VTOPEN, IDM_VTHASH, IDM_OPENDRIVE, IDM_DISKMGMT,
    IDM_REFRESH, IDM_FOCUSFILTER, IDM_CLEARFILTER, IDM_SAVE,
    IDM_TAB1, IDM_TAB2, IDM_TAB3, IDM_TAB4, IDM_TAB5, IDM_TAB6,
};
enum { TIMER_TICK = 1 };

static HWND g_hTab, g_hInfo, g_hDash, g_hStatus, g_hFilter, g_hLblFilter, g_hSave, g_hAdmin;
static HWND g_hGroup, g_hDiskRefresh, g_hResetNet, g_hConView, g_hDns, g_hScan, g_hBlack, g_hVt, g_hDefScan;
static HACCEL g_hAccel;
static int g_tab = TAB_RESUMEN;
static int g_tick = 0;
static std::wstring g_defMsg;

static const wchar_t* kTabNames[NTABS] = {
    L"  Resumen  (Ctrl+1)  ", L"  Procesos  (Ctrl+2)  ", L"  Discos  (Ctrl+3)  ",
    L"  Red  (Ctrl+4)  ", L"  Conexiones  (Ctrl+5)  ", L"  Amenazas  (Ctrl+6)  ",
};

// ---------------------------------------------------------------------
//  Dibujo: utilidades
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

static void FillSolid(HDC dc, const RECT& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void Frame(HDC dc, const RECT& r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FrameRect(dc, &r, b);
    DeleteObject(b);
}

static int TextW(HDC dc, const std::wstring& s, HFONT f) {
    SelectObject(dc, f);
    SIZE sz = {};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    return sz.cx;
}

static int TextAt(HDC dc, int x, int y, const std::wstring& s, COLORREF col, HFONT f) {
    SelectObject(dc, f);
    SetTextColor(dc, col);
    TextOutW(dc, x, y, s.c_str(), (int)s.size());
    SIZE sz = {};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &sz);
    return sz.cx;
}

static int FontH(HDC dc, HFONT f) {
    SelectObject(dc, f);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    return tm.tmHeight;
}

// Texto en un rectángulo, recortado con "..."
static void TextIn(HDC dc, RECT r, const std::wstring& s, COLORREF col, HFONT f, UINT fmt = DT_LEFT) {
    SelectObject(dc, f);
    SetTextColor(dc, col);
    DrawTextW(dc, s.c_str(), -1, &r, fmt | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}

static void DrawBar(HDC dc, RECT r, double frac, COLORREF col) {
    FillSolid(dc, r, RGB(36, 42, 54));
    frac = std::max(0.0, std::min(1.0, frac));
    RECT f = r;
    f.right = r.left + (int)((r.right - r.left) * frac);
    if (frac > 0 && f.right == f.left) f.right = f.left + 1;
    FillSolid(dc, f, col);
}

static COLORREF LevelColor(double pct, double alto, double crit) {
    return pct >= crit ? K_RED : pct >= alto ? K_ORANGE : K_GREEN;
}

static double NiceCeil(double v) {
    if (v <= 1) return 1;
    double unit = 1;
    while (v / unit >= 1024.0) unit *= 1024.0;
    double m = v / unit;
    double p = std::pow(10.0, std::floor(std::log10(m)));
    double r = m / p;
    double n = (r <= 1 ? 1 : r <= 2 ? 2 : r <= 5 ? 5 : 10) * p;
    if (n >= 1024.0) return unit * 1024.0;
    return n * unit;
}

// Gráfica de historial (120 s): serie a rellena + serie b opcional
static void DrawGraph(HDC dc, RECT r, const std::vector<double>& a, const std::vector<double>* b, double maxV,
                      COLORREF ca, COLORREF fill, COLORREF cb) {
    if (r.right - r.left < 20 || r.bottom - r.top < 20) return;
    FillAlpha(dc, r, RGB(6, 8, 12), 170);
    HPEN grid = CreatePen(PS_SOLID, 1, RGB(38, 46, 60));
    HGDIOBJ op = SelectObject(dc, grid);
    for (int k = 1; k < 4; ++k) {
        int y = r.top + (r.bottom - r.top) * k / 4;
        MoveToEx(dc, r.left, y, nullptr);
        LineTo(dc, r.right, y);
    }
    for (int k = 20; k < HIST_N; k += 20) {
        int x = r.left + (r.right - r.left) * k / HIST_N;
        MoveToEx(dc, x, r.top, nullptr);
        LineTo(dc, x, r.bottom);
    }
    int n = (int)a.size();
    std::vector<POINT> pa(n + 2), pb(n);
    for (int i = 0; i < n; ++i) {
        int x = r.left + (int)((double)(r.right - r.left - 1) * i / (n - 1));
        pa[i] = { x, r.bottom - 1 - (int)((r.bottom - r.top - 2) * std::min(1.0, a[i] / maxV)) };
        if (b) pb[i] = { x, r.bottom - 1 - (int)((r.bottom - r.top - 2) * std::min(1.0, (*b)[i] / maxV)) };
    }
    pa[n] = { r.right - 1, r.bottom - 1 };
    pa[n + 1] = { r.left, r.bottom - 1 };
    HBRUSH fb = CreateSolidBrush(fill);
    HGDIOBJ ob = SelectObject(dc, fb);
    SelectObject(dc, GetStockObject(NULL_PEN));
    Polygon(dc, pa.data(), n + 2);
    SelectObject(dc, ob);
    DeleteObject(fb);
    HPEN pA = CreatePen(PS_SOLID, std::max(1, S(2)), ca);
    SelectObject(dc, pA);
    Polyline(dc, pa.data(), n);
    HPEN pB = nullptr;
    if (b) {
        pB = CreatePen(PS_SOLID, std::max(1, S(2)), cb);
        SelectObject(dc, pB);
        Polyline(dc, pb.data(), n);
    }
    SelectObject(dc, op);
    DeleteObject(grid);
    DeleteObject(pA);
    if (pB) DeleteObject(pB);
    Frame(dc, r, RGB(44, 52, 66));
}

// Tarjeta translúcida con título; devuelve el área de contenido
static RECT Card(HDC dc, const RECT& r, const std::wstring& title, COLORREF tcol = K_ACCENT) {
    FillAlpha(dc, r, RGB(10, 12, 18), 200);
    Frame(dc, r, RGB(52, 60, 78));
    RECT accent = { r.left, r.top, r.left + S(3), r.bottom };
    FillSolid(dc, accent, tcol);
    TextAt(dc, r.left + S(14), r.top + S(9), title, tcol, g_hFontBold);
    RECT c = { r.left + S(14), r.top + S(9) + FontH(dc, g_hFontBold) + S(8), r.right - S(14), r.bottom - S(10) };
    return c;
}

// ---------------------------------------------------------------------
//  Avisos (conclusión del Resumen y del reporte)
// ---------------------------------------------------------------------
struct Aviso { std::wstring txt; COLORREF col; };

static std::vector<Aviso> BuildAvisos() {
    std::vector<Aviso> v;
    if (g_cpuNow >= 85) v.push_back({ Fmt(L"El procesador está casi al máximo (%.0f %%): cierra lo que no uses.", g_cpuNow), K_RED });
    if (g_ramPct >= 90) v.push_back({ Fmt(L"RAM CRÍTICA (%.0f %%): el equipo puede ir lento.", g_ramPct), K_RED });
    else if (g_ramPct >= 75) v.push_back({ Fmt(L"RAM alta (%.0f %%): cierra programas que no uses.", g_ramPct), K_ORANGE });
    for (auto& vo : g_vols) {
        double p = VolPct(vo);
        if (p >= 90) v.push_back({ Fmt(L"Unidad %s casi llena (%.0f %%): libera espacio pronto.", vo.root.c_str(), p), K_RED });
        else if (p >= 80) v.push_back({ Fmt(L"Unidad %s con poco espacio (%.0f %%).", vo.root.c_str(), p), K_ORANGE });
    }
    if (g_disks)
        for (auto& d : g_disks->disks) {
            if (d.healthCode == 1) v.push_back({ Fmt(L"Disco %d con ADVERTENCIA de salud: haz copia de seguridad.", d.number), K_ORANGE });
            if (d.healthCode == 2) v.push_back({ Fmt(L"Disco %d con salud MALA: respalda tus datos YA.", d.number), K_RED });
            if (d.temp >= 55) v.push_back({ Fmt(L"Disco %d caliente (%.0f °C).", d.number, d.temp), K_RED });
            if (d.errors > 0) v.push_back({ Fmt(L"Disco %d con errores de lectura/escritura.", d.number), K_RED });
        }
    if (g_scan) {
        if (g_scan->nAlto) v.push_back({ Fmt(L"Amenazas: %d sospecha(s) ALTA(S). Mira la pestaña Amenazas.", g_scan->nAlto), K_RED });
        else if (g_scan->nMedio) v.push_back({ Fmt(L"Amenazas: nada grave, %d cosa(s) para revisar.", g_scan->nMedio), K_YELLOW });
    }
    if (v.empty()) v.push_back({ L"Todo bien: el equipo tiene recursos de sobra.", K_GREEN });
    return v;
}

// ---------------------------------------------------------------------
//  Panel Resumen
// ---------------------------------------------------------------------
static void PaintDash(HDC dc, int W, int H) {
    HBITMAP wb = WallFor(dc, W, H);
    if (wb) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, wb);
        BitBlt(dc, 0, 0, W, H, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
    } else {
        RECT all = { 0, 0, W, H };
        FillSolid(dc, all, K_PANEL);
    }
    SetBkMode(dc, TRANSPARENT);
    const int m = S(10), gap = S(10);
    int lh = FontH(dc, g_hFont) + S(5);

    // --- Cabecera ---
    int hh = S(14) + FontH(dc, g_hFontTitle) + S(6) + lh * 3 + S(8);
    RECT hr = { m, m, W - m, m + hh };
    FillAlpha(dc, hr, RGB(10, 12, 18), 205);
    Frame(dc, hr, RGB(52, 60, 78));
    RECT acc = { hr.left, hr.top, hr.left + S(3), hr.bottom };
    FillSolid(dc, acc, K_ACCENT);
    int x = hr.left + S(16), y = hr.top + S(12);
    TextAt(dc, x, y, L"ESTADO DEL SISTEMA", K_ACCENT, g_hFontTitle);
    y += FontH(dc, g_hFontTitle) + S(6);
    auto kv = [&](int& cx, int cy, const std::wstring& k, const std::wstring& v, COLORREF vc) {
        cx += TextAt(dc, cx, cy, k + L"  ", K_DIM, g_hFont);
        cx += TextAt(dc, cx, cy, v, vc, g_hFontBold) + S(22);
    };
    int cx = x;
    kv(cx, y, L"Equipo", g_compName, K_CYAN);
    kv(cx, y, L"Sistema", g_osName, K_TEXT);
    kv(cx, y, L"Usuario", g_userName, K_TEXT);
    y += lh;
    cx = x;
    kv(cx, y, L"Procesador", g_cpuName.empty() ? L"?" : g_cpuName, K_TEXT);
    kv(cx, y, L"Núcleos", Fmt(L"%d", g_nCpu), K_YELLOW);
    kv(cx, y, L"RAM", FormatGB((double)g_ramTotal), K_YELLOW);
    y += lh;
    cx = x;
    kv(cx, y, L"Encendido", UptimeText(), K_GREEN);
    kv(cx, y, L"Administrador", g_elevated ? L"Sí" : L"No (algunos datos faltan)", g_elevated ? K_GREEN : K_ORANGE);
    kv(cx, y, L"Procesos", Fmt(L"%d de %d programas", (int)g_procs.size(), (int)g_progs.size()), K_TEXT);
    // Hora grande a la derecha
    std::wstring tt = TimeText(), dt = DateText();
    int tw = TextW(dc, tt, g_hFontBig);
    TextAt(dc, hr.right - S(18) - tw, hr.top + S(12), tt, K_TEXT, g_hFontBig);
    int dw = TextW(dc, dt, g_hFont);
    TextAt(dc, hr.right - S(18) - dw, hr.top + S(14) + FontH(dc, g_hFontBig), dt, K_TEXT2, g_hFont);

    // --- Fila 2: CPU, RAM, RED ---
    int top2 = hr.bottom + gap;
    int avail = H - top2 - m - gap;
    int h2 = std::max(S(150), avail * 46 / 100);
    int w3 = (W - 2 * m - 2 * gap) / 3;
    RECT rc1 = { m, top2, m + w3, top2 + h2 };
    RECT rc2 = { rc1.right + gap, top2, rc1.right + gap + w3, top2 + h2 };
    RECT rc3 = { rc2.right + gap, top2, W - m, top2 + h2 };

    {   // CPU
        RECT c = Card(dc, rc1, L"CPU  (PROCESADOR)", K_ORANGE);
        COLORREF col = g_cpuNow >= 85 ? K_RED : g_cpuNow >= 50 ? K_YELLOW : K_GREEN;
        int bx = c.left;
        bx += TextAt(dc, bx, c.top, Fmt(L"%.0f %%", g_cpuNow), col, g_hFontBig) + S(14);
        int sy = c.top + (FontH(dc, g_hFontBig) - FontH(dc, g_hFont)) / 2;
        TextAt(dc, bx, sy, Fmt(L"de %d núcleos   ·   %s", g_nCpu, g_cpuNow >= 85 ? L"CASI AL MÁXIMO" : L"normal"), K_TEXT2, g_hFont);
        int yy = c.top + FontH(dc, g_hFontBig) + S(6);
        RECT bar = { c.left, yy, c.right, yy + S(6) };
        DrawBar(dc, bar, g_cpuNow / 100.0, col);
        RECT g = { c.left, bar.bottom + S(10), c.right, c.bottom };
        DrawGraph(dc, g, g_cpuHist, nullptr, 100.0, RGB(255, 150, 60), RGB(70, 40, 18), 0);
    }
    {   // RAM
        RECT c = Card(dc, rc2, L"MEMORIA RAM", K_BLUE);
        COLORREF col = LevelColor(g_ramPct, 75, 90);
        int bx = c.left;
        bx += TextAt(dc, bx, c.top, Fmt(L"%.0f %%", g_ramPct), col, g_hFontBig) + S(14);
        int sy = c.top + (FontH(dc, g_hFontBig) - 2 * FontH(dc, g_hFont)) / 2;
        TextAt(dc, bx, sy, L"En uso " + FormatGB((double)(g_ramTotal - g_ramAvail)) + L" de " + FormatGB((double)g_ramTotal), K_TEXT2, g_hFont);
        int bx2 = bx;
        bx2 += TextAt(dc, bx2, sy + FontH(dc, g_hFont), L"Libre " + FormatGB((double)g_ramAvail) + L"   ·   Estado ", K_TEXT2, g_hFont);
        TextAt(dc, bx2, sy + FontH(dc, g_hFont), LevelText(g_ramPct, 75, 90), col, g_hFontBold);
        int yy = c.top + FontH(dc, g_hFontBig) + S(6);
        RECT bar = { c.left, yy, c.right, yy + S(6) };
        DrawBar(dc, bar, g_ramPct / 100.0, col);
        RECT g = { c.left, bar.bottom + S(10), c.right, c.bottom };
        DrawGraph(dc, g, g_ramHist, nullptr, 100.0, RGB(115, 165, 255), RGB(24, 38, 72), 0);
    }
    {   // RED
        RECT c = Card(dc, rc3, L"RED  (TODO EL EQUIPO)", K_GREEN);
        double dn = g_down.back(), up = g_up.back();
        int bx = c.left;
        bx += TextAt(dc, bx, c.top, L"\u25BC " + FormatRate(dn), K_GREEN, g_hFontTitle) + S(18);
        TextAt(dc, bx, c.top, L"\u25B2 " + FormatRate(up), K_ORANGE, g_hFontTitle);
        int yy = c.top + FontH(dc, g_hFontTitle) + S(3);
        TextAt(dc, c.left, yy, L"(" + FormatMbps(dn) + L" bajando,  " + FormatMbps(up) + L" subiendo)", K_TEXT2, g_hFont);
        yy += lh;
        TextAt(dc, c.left, yy, L"Sesión:  \u25BC " + FormatBytes(g_totDown) + L"   \u25B2 " + FormatBytes(g_totUp), K_DIM, g_hFont);
        double mx = 1024;
        for (int i = 0; i < HIST_N; ++i) mx = std::max(mx, std::max(g_down[i], g_up[i]));
        double sc = NiceCeil(mx * 1.1);
        RECT g = { c.left, yy + lh + S(2), c.right, c.bottom };
        DrawGraph(dc, g, g_down, &g_up, sc, RGB(0, 220, 130), RGB(0, 62, 44), RGB(255, 160, 50));
        if (g.bottom - g.top > S(30))
            TextAt(dc, g.left + S(6), g.top + S(4), L"escala " + FormatRate(sc), RGB(110, 125, 145), g_hFontSmall);
    }

    // --- Fila 3: discos, top consumo, avisos ---
    int top3 = rc1.bottom + gap;
    int wD = (W - 2 * m - 2 * gap) * 40 / 100, wT = (W - 2 * m - 2 * gap) * 33 / 100;
    RECT rd = { m, top3, m + wD, H - m };
    RECT rt = { rd.right + gap, top3, rd.right + gap + wT, H - m };
    RECT ra = { rt.right + gap, top3, W - m, H - m };

    {   // Discos
        RECT c = Card(dc, rd, L"DISCOS", K_MAGENTA);
        HRGN clip = CreateRectRgn(c.left, c.top, c.right, c.bottom);
        SelectClipRgn(dc, clip);
        int yy = c.top;
        for (auto& v : g_vols) {
            double p = VolPct(v);
            COLORREF col = LevelColor(p, 80, 90);
            int bx = c.left;
            bx += TextAt(dc, bx, yy, v.root, K_CYAN, g_hFontBold) + S(8);
            TextIn(dc, { bx, yy, c.right - S(130), yy + FontH(dc, g_hFont) }, v.label.empty() ? v.fs : v.label + L"  (" + v.fs + L")", K_TEXT2, g_hFont);
            std::wstring pt = Fmt(L"%.1f %%  ", p);
            std::wstring st = LevelText(p, 80, 90);
            int stw = TextW(dc, st, g_hFontBold), ptw = TextW(dc, pt, g_hFontBold);
            TextAt(dc, c.right - stw, yy, st, col, g_hFontBold);
            TextAt(dc, c.right - stw - ptw, yy, pt, col, g_hFontBold);
            yy += FontH(dc, g_hFont) + S(3);
            RECT bar = { c.left, yy, c.right, yy + S(6) };
            DrawBar(dc, bar, p / 100.0, col);
            yy += S(9);
            TextAt(dc, c.left, yy, L"usado " + FormatGB((double)(v.total - v.freeB)) + L" de " + FormatGB((double)v.total) +
                   L"   ·   libre " + FormatGB((double)v.freeB), K_DIM, g_hFontSmall);
            yy += FontH(dc, g_hFontSmall) + S(9);
        }
        if (g_disks) {
            for (auto& d : g_disks->disks) {
                if (d.number < 0) continue;
                COLORREF hc;
                std::wstring ht = HealthText(d.healthCode, hc);
                size_t k = ht.find(L" - ");
                if (k != std::wstring::npos) ht = ht.substr(0, k);
                int bx = c.left;
                bx += TextAt(dc, bx, yy, Fmt(L"Disco %d", d.number), K_TEXT, g_hFontBold) + S(8);
                std::wstring info = (d.media.empty() ? L"" : d.media + L" ") + d.bus + L"  ·  " + FormatGB((double)d.size);
                if (d.temp > 0) info += Fmt(L"  ·  %.0f °C", d.temp);
                int hw = TextW(dc, L"Salud " + ht, g_hFontBold);
                TextIn(dc, { bx, yy, c.right - hw - S(10), yy + FontH(dc, g_hFont) }, d.model + L"  ·  " + info, K_TEXT2, g_hFont);
                TextAt(dc, c.right - hw, yy, L"Salud " + ht, hc, g_hFontBold);
                yy += lh;
            }
        } else {
            TextAt(dc, c.left, yy, g_diskBusy ? L"Leyendo la salud de los discos..." : L"", K_DIM, g_hFont);
        }
        SelectClipRgn(dc, nullptr);
        DeleteObject(clip);
    }
    {   // Top consumo
        RECT c = Card(dc, rt, L"LO QUE MÁS CONSUME", K_YELLOW);
        HRGN clip = CreateRectRgn(c.left, c.top, c.right, c.bottom);
        SelectClipRgn(dc, clip);
        int half = (c.right - c.left - S(16)) / 2;
        for (int col = 0; col < 2; ++col) {
            bool ram = col == 1;
            int cx0 = c.left + col * (half + S(16)), cx1 = cx0 + half;
            int yy = c.top;
            TextAt(dc, cx0, yy, ram ? L"MÁS RAM" : L"MÁS CPU", ram ? K_BLUE : K_ORANGE, g_hFontBold);
            yy += lh;
            auto top = TopProgs(6, ram);
            double mx = 0.0001;
            for (auto* p : top) mx = std::max(mx, ram ? (double)p->ram : p->cpu);
            int rowH = std::max(lh + S(6), (int)(c.bottom - yy) / 6);
            for (auto* p : top) {
                if (yy + lh > c.bottom) break;
                std::wstring val = ram ? FormatBytes((double)p->ram) : Fmt(L"%.1f %%", p->cpu);
                int vw = TextW(dc, val, g_hFontBold);
                TextIn(dc, { cx0, yy, cx1 - vw - S(6), yy + FontH(dc, g_hFont) }, p->name + (p->count > 1 ? Fmt(L" (%d)", p->count) : L""), K_TEXT, g_hFont);
                TextAt(dc, cx1 - vw, yy, val, ram ? K_BLUE : CpuColor(p->cpu), g_hFontBold);
                RECT bar = { cx0, yy + FontH(dc, g_hFont) + S(2), cx1, yy + FontH(dc, g_hFont) + S(5) };
                DrawBar(dc, bar, (ram ? (double)p->ram : p->cpu) / mx, ram ? RGB(90, 140, 240) : RGB(240, 140, 50));
                yy += rowH;
            }
        }
        SelectClipRgn(dc, nullptr);
        DeleteObject(clip);
    }
    {   // Avisos
        auto av = BuildAvisos();
        bool bad = false, warn = false;
        for (auto& a : av) { if (a.col == K_RED) bad = true; else if (a.col != K_GREEN) warn = true; }
        RECT c = Card(dc, ra, L"CONCLUSIÓN", bad ? K_RED : warn ? K_ORANGE : K_GREEN);
        HRGN clip = CreateRectRgn(c.left, c.top, c.right, c.bottom);
        SelectClipRgn(dc, clip);
        int yy = c.top;
        SelectObject(dc, g_hFont);
        for (auto& a : av) {
            RECT tr = { c.left + S(12), yy, c.right, c.bottom };
            RECT calc = tr;
            DrawTextW(dc, a.txt.c_str(), -1, &calc, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
            RECT dot = { c.left, yy + S(5), c.left + S(6), yy + S(11) };
            FillSolid(dc, dot, a.col);
            SetTextColor(dc, a.col);
            DrawTextW(dc, a.txt.c_str(), -1, &tr, DT_WORDBREAK | DT_NOPREFIX);
            yy += (calc.bottom - calc.top) + S(8);
        }
        yy += S(4);
        std::wstring hint = g_scan ? L"Último escaneo de amenazas: " + std::to_wstring(g_scan->nAlto) + L" altas, " +
                                         std::to_wstring(g_scan->nMedio) + L" medias, " + std::to_wstring(g_scan->nBajo) + L" bajas."
                                   : L"Consejo: pasa un escaneo en la pestaña Amenazas (Ctrl+6).";
        RECT tr = { c.left, yy, c.right, c.bottom };
        SetTextColor(dc, K_DIM);
        SelectObject(dc, g_hFontSmall);
        DrawTextW(dc, hint.c_str(), -1, &tr, DT_WORDBREAK | DT_NOPREFIX);
        SelectClipRgn(dc, nullptr);
        DeleteObject(clip);
    }
}

static LRESULT CALLBACK DashProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        if (rc.right > 0 && rc.bottom > 0) {
            HDC dc = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HGDIOBJ ob = SelectObject(dc, bmp);
            HGDIOBJ of = SelectObject(dc, g_hFont);
            PaintDash(dc, rc.right, rc.bottom);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, of);
            SelectObject(dc, ob);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Línea de información (varias líneas, cada una con su color)
// ---------------------------------------------------------------------
static std::vector<std::pair<std::wstring, COLORREF>> g_infoLines;

static LRESULT CALLBACK InfoProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        FillRect(dc, &rc, g_kBg);
        SetBkMode(dc, TRANSPARENT);
        int lh = FontH(dc, g_hFont) + S(4);
        int y = 0;
        for (auto& l : g_infoLines) {
            TextIn(dc, { S(2), y, rc.right, y + lh }, l.first, l.second, g_hFont);
            y += lh;
        }
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void SetInfo(std::vector<std::pair<std::wstring, COLORREF>> lines) {
    if (lines == g_infoLines) return;
    g_infoLines.swap(lines);
    InvalidateRect(g_hInfo, nullptr, FALSE);
}

static void UpdateInfo() {
    std::vector<std::pair<std::wstring, COLORREF>> l;
    switch (g_tab) {
    case TAB_RESUMEN:
        l.push_back({ L"Resumen en tiempo real (se actualiza cada segundo).   F5 = actualizar todo   ·   Ctrl+S = guardar un reporte .txt con todas las pestañas", K_DIM });
        break;
    case TAB_PROCESOS: {
        auto tc = TopProgs(1, false), tr = TopProgs(1, true);
        std::wstring s = Fmt(L"CPU total %.0f %% (%d núcleos)   ·   RAM %.0f %% (%s de %s)   ·   %d procesos de %d programas",
                             g_cpuNow, g_nCpu, g_ramPct, FormatGB((double)(g_ramTotal - g_ramAvail)).c_str(), FormatGB((double)g_ramTotal).c_str(),
                             (int)g_procs.size(), (int)g_progs.size());
        if (!tc.empty()) s += Fmt(L"   ·   Más CPU: %s (%.1f %%)", tc[0]->name.c_str(), tc[0]->cpu);
        if (!tr.empty()) s += L"   ·   Más RAM: " + tr[0]->name + L" (" + FormatBytes((double)tr[0]->ram) + L")";
        l.push_back({ s, g_cpuNow >= 85 || g_ramPct >= 85 ? K_ORANGE : K_TEXT2 });
        break;
    }
    case TAB_DISCOS: {
        if (g_diskBusy && !g_disks) { l.push_back({ L"Leyendo los discos (salud, temperatura, particiones)...", K_YELLOW }); break; }
        int problems = 0;
        BuildDiskRows(problems);
        int n = 0;
        ULONGLONG tot = 0;
        if (g_disks) for (auto& d : g_disks->disks) if (d.number >= 0) { n++; tot += d.size; }
        std::wstring s = Fmt(L"Discos físicos: %d   ·   Capacidad total %s   ·   Estado general: ", n, FormatGB((double)tot).c_str());
        s += problems ? Fmt(L"REVISAR (%d aviso(s))", problems) : L"TODO BIEN";
        if (!g_elevated) s += L"   ·   Ejecuta como administrador para ver temperatura y horas de uso";
        if (g_diskBusy) s += L"   ·   actualizando...";
        l.push_back({ s, problems ? K_ORANGE : K_GREEN });
        break;
    }
    case TAB_RED: {
        std::wstring ad;
        for (auto& a : g_adapters) { if (!ad.empty()) ad += L", "; ad += a.name + L" (" + FormatLinkSpeed(a.speed) + L")"; }
        std::wstring s = L"Total del equipo:  \u25BC " + FormatRate(g_down.back()) + L" (" + FormatMbps(g_down.back()) + L")   \u25B2 " +
                         FormatRate(g_up.back()) + L" (" + FormatMbps(g_up.back()) + L")   ·   Adaptador: " + (ad.empty() ? L"?" : ad) +
                         L"   ·   1 MB/s = 8 Mbps";
        if (!g_elevated)
            l.push_back({ L"Para medir la red POR PROGRAMA hace falta administrador: pulsa «Reiniciar como admin».   " + s, K_ORANGE });
        else
            l.push_back({ s + L"   ·   Windows solo reporta por programa el TCP; el UDP sale como «no atribuido»", K_TEXT2 });
        break;
    }
    case TAB_CONEX:
        l.push_back({ g_conInfo + (g_elevated ? L"" : L"   ·   Sin admin pueden faltar nombres de programas"), K_TEXT2 });
        break;
    case TAB_AMENAZAS:
        if (g_scanBusy) {
            l.push_back({ L"Escaneando...  " + g_scanProgress, K_YELLOW });
            l.push_back({ L"NO es un antivirus y NO borra nada: solo muestra cosas que conviene revisar.", K_DIM });
        } else if (!g_scan) {
            l.push_back({ L"Pulsa «Escanear ahora» para buscar sospechas de virus/malware (mejor como administrador).", K_TEXT });
            l.push_back({ L"NO es un antivirus y NO borra nada: solo muestra SOSPECHAS.  [ALTO] revisar ya · [MEDIO] revisar si no reconoces el programa · [BAJO] informativo", K_DIM });
        } else {
            l.push_back({ g_scan->defender, g_scan->problemaDefender ? K_RED : K_GREEN });
            l.push_back({ g_scan->resultado, g_scan->nAlto ? K_RED : g_scan->nMedio ? K_YELLOW : K_GREEN });
            l.push_back({ g_scan->revisado, K_DIM });
        }
        if (g_defScanBusy) l.push_back({ L"Windows Defender está haciendo un escaneo rápido (puede tardar varios minutos)...", K_YELLOW });
        else if (!g_defMsg.empty()) l.push_back({ g_defMsg, ContainsI(g_defMsg, L"encontr") ? K_RED : K_GREEN });
        if (!g_elevated) l.push_back({ L"Sin administrador el escaneo ve menos: usa «Reiniciar como admin».", K_ORANGE });
        break;
    }
    SetInfo(l);
}

// ---------------------------------------------------------------------
//  Barra de estado
// ---------------------------------------------------------------------
static void UpdateStatus() {
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    set(0, Fmt(L"CPU %.0f %%", g_cpuNow));
    set(1, Fmt(L"RAM %.0f %%  (%s libre)", g_ramPct, FormatGB((double)g_ramAvail).c_str()));
    set(2, L"\u25BC " + FormatRate(g_down.back()) + L"   \u25B2 " + FormatRate(g_up.back()));
    set(3, Fmt(L"%d procesos", (int)g_procs.size()));
    set(4, g_elevated ? L"\u25CF Administrador" : L"\u25CB Sin administrador");
    set(5, L"Encendido " + UptimeText());
    set(6, kCredit);
}

// ---------------------------------------------------------------------
//  Llenado de las tablas
// ---------------------------------------------------------------------
static void RefreshTab(int tab) {
    switch (tab) {
    case TAB_PROCESOS: SetRows(g_tbl[tab], BuildProcRows()); break;
    case TAB_DISCOS: { int p; SetRows(g_tbl[tab], BuildDiskRows(p)); break; }
    case TAB_RED:      SetRows(g_tbl[tab], BuildRedRows()); break;
    case TAB_CONEX:    SetRows(g_tbl[tab], BuildConRows()); break;
    case TAB_AMENAZAS: SetRows(g_tbl[tab], BuildAmenazaRows()); break;
    case TAB_RESUMEN:  InvalidateRect(g_hDash, nullptr, FALSE); break;
    }
}

static void Tick() {
    SampleCpuRam();
    SampleNet();
    SampleProcesses();
    SampleRed();
    if (g_tick % 5 == 0) SampleVolumes();
    ++g_tick;
    if (g_tab == TAB_CONEX) { if (g_tick % 2 == 0) RefreshTab(TAB_CONEX); }
    else if (g_tab != TAB_DISCOS && g_tab != TAB_AMENAZAS) RefreshTab(g_tab);
    UpdateInfo();
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  Controles y distribución
// ---------------------------------------------------------------------
static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd,
                             (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}

static HWND MakeList(int tab) {
    HWND h = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LIST0 + tab);
    SetWindowTheme(h, L"Explorer", nullptr);
    ListView_SetExtendedListViewStyle(h, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SetListLogo(h, K_PANEL, 0, 0);
    g_tbl[tab].lv = h;
    return h;
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom;
    int pad = S(10), ch = S(26);
    int y = pad, x = pad;

    MoveWindow(g_hLblFilter, x, y + S(4), S(52), S(20), TRUE);
    x += S(54);
    MoveWindow(g_hFilter, x, y, S(250), ch, TRUE);
    x += S(250) + S(16);

    HWND all[] = { g_hGroup, g_hDiskRefresh, g_hResetNet, g_hConView, g_hDns, g_hScan, g_hBlack, g_hVt, g_hDefScan };
    for (HWND h : all) ShowWindow(h, SW_HIDE);
    auto place = [&](HWND h, int w, int hh = 0) {
        MoveWindow(h, x, y + (hh ? (ch - hh) / 2 : 0), w, hh ? hh : ch, TRUE);
        ShowWindow(h, SW_SHOW);
        x += w + S(10);
    };
    switch (g_tab) {
    case TAB_PROCESOS: place(g_hGroup, S(190), S(22)); break;
    case TAB_DISCOS:   place(g_hDiskRefresh, S(160)); break;
    case TAB_RED:      place(g_hResetNet, S(170)); break;
    case TAB_CONEX:
        MoveWindow(g_hConView, x, y, S(260), S(300), TRUE);
        ShowWindow(g_hConView, SW_SHOW);
        x += S(270);
        place(g_hDns, S(200), S(22));
        break;
    case TAB_AMENAZAS:
        place(g_hScan, S(140));
        place(g_hBlack, S(200), S(22));
        place(g_hVt, S(210), S(22));
        place(g_hDefScan, S(210));
        break;
    }

    int rx = W - pad;
    if (!g_elevated) {
        MoveWindow(g_hAdmin, rx - S(180), y, S(180), ch, TRUE);
        rx -= S(190);
    }
    MoveWindow(g_hSave, rx - S(150), y, S(150), ch, TRUE);

    y += ch + S(8);
    int tabH = S(30);
    MoveWindow(g_hTab, pad, y, W - 2 * pad, tabH, TRUE);
    y += tabH + S(4);

    int lines = g_tab == TAB_AMENAZAS ? 4 : 1;
    HDC dc = GetDC(g_hWnd);
    int lh = FontH(dc, g_hFont) + S(4);
    ReleaseDC(g_hWnd, dc);
    int infoH = lh * lines;
    MoveWindow(g_hInfo, pad, y, W - 2 * pad, infoH, TRUE);
    y += infoH + S(4);

    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int sh = sr.bottom - sr.top;
    int contentH = std::max(S(50), H - sh - pad - y);
    MoveWindow(g_hDash, pad, y, W - 2 * pad, contentH, TRUE);
    for (int t = 1; t < NTABS; ++t) MoveWindow(g_tbl[t].lv, pad, y, W - 2 * pad, contentH, TRUE);

    int parts[7];
    int w = W;
    int credit = S(240);
    parts[0] = S(90);
    parts[1] = parts[0] + S(200);
    parts[2] = parts[1] + S(210);
    parts[3] = parts[2] + S(110);
    parts[4] = parts[3] + S(150);
    parts[5] = std::max(parts[4] + S(60), w - credit);
    parts[6] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 7, (LPARAM)parts);
}

static void ShowTabWindows() {
    ShowWindow(g_hDash, g_tab == TAB_RESUMEN ? SW_SHOW : SW_HIDE);
    for (int t = 1; t < NTABS; ++t) ShowWindow(g_tbl[t].lv, g_tab == t ? SW_SHOW : SW_HIDE);
}

static void OnTabChanged() {
    g_tab = TabCtrl_GetCurSel(g_hTab);
    if (g_tab < 0) g_tab = 0;
    Layout();
    ShowTabWindows();
    if (g_tab == TAB_DISCOS && !g_disks) StartDiskScan();
    RefreshTab(g_tab);
    UpdateInfo();
    if (g_tab != TAB_RESUMEN) SetFocus(g_tbl[g_tab].lv);
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

static void SelectTab(int t) {
    TabCtrl_SetCurSel(g_hTab, t);
    OnTabChanged();
}

static void CreateControls() {
    g_hLblFilter = MakeChild(L"STATIC", L"Buscar:", SS_LEFT, IDC_LBLFILTER);
    g_hFilter = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_FILTER, WS_EX_CLIENTEDGE);
    SendMessageW(g_hFilter, EM_SETCUEBANNER, TRUE, (LPARAM)L"programa, IP, ruta...  (-texto excluye)");

    g_hGroup = MakeChild(L"BUTTON", L"Agrupar por programa", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_GROUP);
    SendMessageW(g_hGroup, BM_SETCHECK, BST_CHECKED, 0);
    g_hDiskRefresh = MakeChild(L"BUTTON", L"Volver a leer discos", BS_PUSHBUTTON | WS_TABSTOP, IDC_DISKREFRESH);
    g_hResetNet = MakeChild(L"BUTTON", L"Reiniciar totales", BS_PUSHBUTTON | WS_TABSTOP, IDC_RESETNET);
    g_hConView = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_CONVIEW);
    for (const wchar_t* s : { L"Programas conectados a internet", L"Resumen por programa", L"Puertos TCP abiertos (escuchando)", L"Puertos UDP abiertos" })
        SendMessageW(g_hConView, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hConView, CB_SETCURSEL, 0, 0);
    g_hDns = MakeChild(L"BUTTON", L"Resolver nombres (DNS)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_DNS);
    g_hScan = MakeChild(L"BUTTON", L"Escanear ahora", BS_PUSHBUTTON | WS_TABSTOP, IDC_SCAN);
    g_hBlack = MakeChild(L"BUTTON", L"Lista negra (abuse.ch)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_BLACKLIST);
    g_hVt = MakeChild(L"BUTTON", L"VirusTotal (vt_apikey.txt)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_VT);
    g_hDefScan = MakeChild(L"BUTTON", L"Escaneo rápido Defender", BS_PUSHBUTTON | WS_TABSTOP, IDC_DEFSCAN);

    g_hSave = MakeChild(L"BUTTON", L"Guardar reporte...", BS_PUSHBUTTON | WS_TABSTOP, IDC_SAVE);
    g_hAdmin = MakeChild(L"BUTTON", L"Reiniciar como admin", BS_PUSHBUTTON | WS_TABSTOP, IDC_ADMIN);
    SendMessageW(g_hAdmin, BCM_SETSHIELD, 0, TRUE);
    if (g_elevated) ShowWindow(g_hAdmin, SW_HIDE);

    g_hTab = MakeChild(WC_TABCONTROLW, L"", TCS_FOCUSNEVER | WS_CLIPSIBLINGS, IDC_TAB);
    for (int t = 0; t < NTABS; ++t) {
        TCITEMW ti = {};
        ti.mask = TCIF_TEXT;
        ti.pszText = (LPWSTR)kTabNames[t];
        TabCtrl_InsertItem(g_hTab, t, &ti);
    }
    g_hInfo = CreateWindowExW(0, L"MonitorSistemaInfo", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_INFO, g_hInst, nullptr);
    g_hDash = CreateWindowExW(0, L"MonitorSistemaDash", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_DASH, g_hInst, nullptr);

    for (int t = 1; t < NTABS; ++t) MakeList(t);
    SetColumns(g_tbl[TAB_PROCESOS], ProcCols(true), PR_CPU, false);
    SetColumns(g_tbl[TAB_DISCOS], DiskCols(), -1, true);
    g_tbl[TAB_DISCOS].sortable = false;
    UpdateSortArrow(g_tbl[TAB_DISCOS]);
    SetColumns(g_tbl[TAB_RED], RedCols(), RD_PCT, false);
    SetColumns(g_tbl[TAB_CONEX], ConCols(CV_INTERNET), 0, true);
    SetColumns(g_tbl[TAB_AMENAZAS], AmenazaCols(), AM_LEVEL, false);

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0,
                                g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}

// ---------------------------------------------------------------------
//  Acciones
// ---------------------------------------------------------------------
static void ApplyFilterText() {
    int len = GetWindowTextLengthW(g_hFilter);
    std::wstring t(len + 1, L'\0');
    GetWindowTextW(g_hFilter, &t[0], len + 1);
    t.resize(len);
    g_terms.clear();
    std::wstring cur;
    for (wchar_t ch : Lower(t) + L" ") {
        if (ch == L' ' || ch == L'\t') { if (!cur.empty() && cur != L"-") g_terms.push_back(cur); cur.clear(); }
        else cur += ch;
    }
    for (int i = 1; i < NTABS; ++i) ApplyView(g_tbl[i]);
}

static void RelaunchAsAdmin() {
    wchar_t exe[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
    SHELLEXECUTEINFOW sei = { sizeof(sei) };
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) DestroyWindow(g_hWnd);
}

static void KillRow(const Row& r) {
    std::vector<DWORD> pids = r.pids;
    if (pids.empty() && r.pid) pids.push_back(r.pid);
    DWORD self = GetCurrentProcessId();
    pids.erase(std::remove_if(pids.begin(), pids.end(), [self](DWORD p) { return p <= 4 || p == self; }), pids.end());
    if (pids.empty()) {
        MessageBoxW(g_hWnd, L"Ese proceso no se puede terminar desde aquí.", L"MonitorSistema", MB_ICONINFORMATION);
        return;
    }
    std::wstring name = NameOfPid(pids[0]);
    std::wstring q = pids.size() > 1
        ? Fmt(L"¿Terminar los %d procesos de «%s»?\n\nSe cerrarán sin guardar.", (int)pids.size(), name.c_str())
        : Fmt(L"¿Terminar «%s» (PID %u)?\n\nSe cerrará sin guardar.", name.c_str(), pids[0]);
    if (MessageBoxW(g_hWnd, q.c_str(), L"Terminar proceso", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    int ok = 0, fail = 0;
    for (DWORD p : pids) {
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, p);
        if (h && TerminateProcess(h, 1)) ok++;
        else fail++;
        if (h) CloseHandle(h);
    }
    if (fail) MessageBoxW(g_hWnd, Fmt(L"Terminados: %d.  No se pudieron terminar: %d (falta permiso o ya se cerró).", ok, fail).c_str(),
                          L"Terminar proceso", MB_ICONWARNING);
}

static void ShowContextMenu() {
    if (g_tab == TAB_RESUMEN) return;
    const Row* r = SelectedRow(g_tbl[g_tab]);
    if (!r) return;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_COPYROW, L"Copiar fila\tCtrl+C");
    if (!r->path.empty() && g_tab != TAB_DISCOS) {
        AppendMenuW(m, MF_STRING, IDM_COPYPATH, L"Copiar ruta");
        AppendMenuW(m, MF_STRING, IDM_OPENLOC, L"Abrir ubicación del archivo");
        AppendMenuW(m, MF_STRING, IDM_FILEPROPS, L"Propiedades del archivo");
    }
    if (g_tab == TAB_CONEX && !r->extra.empty()) AppendMenuW(m, MF_STRING, IDM_COPYIP, L"Copiar IP remota");
    if (g_tab == TAB_PROCESOS || g_tab == TAB_RED || g_tab == TAB_CONEX) {
        AppendMenuW(m, MF_STRING, IDM_FILTERPROG, L"Ver solo este programa (filtro)");
        if (g_tab != TAB_CONEX) AppendMenuW(m, MF_STRING, IDM_SHOWCONNS, L"Ver sus conexiones");
    }
    if (g_tab == TAB_AMENAZAS && !r->hash.empty()) {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, IDM_VTOPEN, L"Abrir en VirusTotal (navegador)");
        AppendMenuW(m, MF_STRING, IDM_VTHASH, L"Copiar huella SHA256");
    }
    if (g_tab == TAB_DISCOS) {
        if (!r->path.empty()) AppendMenuW(m, MF_STRING, IDM_OPENDRIVE, L"Abrir la unidad");
        AppendMenuW(m, MF_STRING, IDM_DISKMGMT, L"Abrir Administración de discos");
    }
    if ((g_tab == TAB_PROCESOS || g_tab == TAB_CONEX) && (r->pid > 4 || !r->pids.empty())) {
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, IDM_KILL, g_tab == TAB_PROCESOS && g_groupProcs && r->pids.size() > 1 ? L"Terminar el programa (todos sus procesos)..." : L"Terminar proceso...");
    }
    POINT pt;
    GetCursorPos(&pt);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

static std::wstring ProgramNameOfRow(const Row& r) {
    if (g_tab == TAB_CONEX && g_conView >= CV_TCP) return r.t.size() > 1 ? r.t[1] : L"";
    return r.t.empty() ? L"" : r.t[0];
}

// --- Reporte .txt con todas las pestañas ---
static std::wstring ReportTable(const std::vector<ColDef>& cols, std::vector<Row> rows, int sortCol, bool desc, size_t maxRows = 100000) {
    Table t;
    t.cols = cols;
    if (sortCol >= 0)
        std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
            double x = a.n[sortCol], y = b.n[sortCol];
            if (std::isnan(x) || std::isnan(y)) return desc ? lstrcmpiW(a.t[sortCol].c_str(), b.t[sortCol].c_str()) > 0
                                                            : lstrcmpiW(a.t[sortCol].c_str(), b.t[sortCol].c_str()) < 0;
            return desc ? x > y : x < y;
        });
    t.view = std::move(rows);
    return TableText(t, maxRows);
}

static void SaveReport() {
    wchar_t file[MAX_PATH] = {};
    std::wstring name = L"Reporte_" + NowStamp() + L".txt";
    lstrcpynW(file, name.c_str(), MAX_PATH);
    std::wstring dir = DirOf(ExeDir());
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Texto (*.txt)\0*.txt\0Todos los archivos\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.lpstrInitialDir = dir.c_str();
    of.lpstrDefExt = L"txt";
    of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&of)) return;

    std::wstring sep(78, L'='), sub(78, L'-');
    std::wstring o;
    auto L = [&](const std::wstring& s) { o += s + L"\r\n"; };
    L(sep);
    L(L"   MONITOR DEL SISTEMA - REPORTE COMPLETO");
    L(L"   " + std::wstring(kCredit));
    L(sep);
    L(L"Equipo      : " + g_compName + L"   (usuario " + g_userName + L")");
    L(L"Sistema     : " + g_osName);
    L(L"Procesador  : " + g_cpuName + Fmt(L"  (%d núcleos lógicos)", g_nCpu));
    L(L"Fecha/Hora  : " + DateText() + L" " + TimeText());
    L(L"Encendido   : " + UptimeText());
    L(std::wstring(L"Admin       : ") + (g_elevated ? L"sí" : L"no (algunos datos pueden faltar)"));
    L(L"");
    L(L"---------------- CPU Y MEMORIA RAM " + std::wstring(43, L'-'));
    L(Fmt(L"CPU total   : %.0f %%", g_cpuNow));
    L(Fmt(L"RAM         : %s usados de %s (%.1f %%) - libre %s - %s", FormatGB((double)(g_ramTotal - g_ramAvail)).c_str(),
          FormatGB((double)g_ramTotal).c_str(), g_ramPct, FormatGB((double)g_ramAvail).c_str(), LevelText(g_ramPct, 75, 90)));
    L(L"");
    L(L"---------------- UNIDADES " + std::wstring(52, L'-'));
    for (auto& v : g_vols)
        L(Fmt(L"Unidad %s  : %s usados de %s (%.1f %%) - libre %s - %s  %s", v.root.c_str(), FormatGB((double)(v.total - v.freeB)).c_str(),
              FormatGB((double)v.total).c_str(), VolPct(v), FormatGB((double)v.freeB).c_str(), LevelText(VolPct(v), 80, 90), v.label.c_str()));
    L(L"");
    L(L"---------------- CONCLUSIÓN " + std::wstring(50, L'-'));
    for (auto& a : BuildAvisos()) L(L"  - " + a.txt);
    L(L"");

    L(sep);
    L(L"   PROCESOS: LOS QUE MÁS CPU CONSUMEN (por programa)");
    L(sep);
    bool g = g_groupProcs;
    g_groupProcs = true;
    std::vector<Row> pr = BuildProcRows();
    o += ReportTable(ProcCols(true), pr, PR_CPU, true, 25);
    L(L"");
    L(L"   PROCESOS: LOS QUE MÁS RAM CONSUMEN");
    L(sub);
    o += ReportTable(ProcCols(true), pr, PR_RAM, true, 25);
    g_groupProcs = g;
    L(L"");

    L(sep);
    L(L"   DISCOS");
    L(sep);
    if (g_disks) { int p; o += ReportTable(DiskCols(), BuildDiskRows(p), -1, false); }
    else L(L"(los discos aún no se habían leído)");
    L(L"");

    L(sep);
    L(L"   RED: PROGRAMAS QUE MÁS ANCHO DE BANDA USAN (desde que se abrió el programa)");
    L(sep);
    L(L"Total del equipo en la sesión: bajado " + FormatBytes(g_totDown) + L", subido " + FormatBytes(g_totUp));
    if (g_elevated) o += ReportTable(RedCols(), BuildRedRows(), RD_PCT, true, 40);
    else L(L"(sin administrador no se puede medir por programa)");
    L(L"");

    int view = g_conView;
    const wchar_t* titles[NCV] = { L"CONEXIONES: PROGRAMAS CONECTADOS A INTERNET", L"CONEXIONES: RESUMEN POR PROGRAMA",
                                   L"PUERTOS TCP ABIERTOS (ESCUCHANDO)", L"PUERTOS UDP ABIERTOS" };
    for (int v = 0; v < NCV; ++v) {
        g_conView = v;
        L(sep);
        L(std::wstring(L"   ") + titles[v]);
        L(sep);
        std::vector<Row> rows = BuildConRows();
        L(g_conInfo);
        o += ReportTable(ConCols(v), rows, v == CV_RESUMEN ? 1 : 0, v == CV_RESUMEN, 400);
        L(L"");
    }
    g_conView = view;
    BuildConRows();   // deja g_conInfo como estaba

    L(sep);
    L(L"   AMENAZAS (SOLO SOSPECHAS; NO ES UN ANTIVIRUS)");
    L(sep);
    if (g_scan) {
        L(g_scan->defender);
        L(g_scan->revisado);
        L(g_scan->resultado);
        L(L"");
        int lvl = -1;
        for (const auto& s : g_scan->s) {
            if (s.nivel != lvl) {
                lvl = s.nivel;
                L(L"");
                L(lvl == NV_ALTO ? L"[ALTO]  Revisar YA" : lvl == NV_MEDIO ? L"[MEDIO] Revisar si no reconoces el programa" : L"[BAJO]  Informativo, normalmente inofensivo");
            }
            L(L"  - " + s.cat + L": " + s.elem);
            L(L"      Motivo: " + s.motivo);
            if (!s.ruta.empty()) L(L"      Ruta  : " + s.ruta);
            if (!s.firma.empty()) L(L"      Firma : " + s.firma);
            if (!s.hash.empty()) L(L"      VT    : https://www.virustotal.com/gui/file/" + s.hash + (s.vt.empty() || StartsWithI(s.vt, L"clic") ? L"" : L"  (" + s.vt + L")"));
        }
    } else L(L"(no se hizo el escaneo de amenazas: pestaña Amenazas > Escanear ahora)");
    L(L"");
    L(sep);

    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        MessageBoxW(g_hWnd, L"No se pudo crear el archivo.", L"Guardar reporte", MB_ICONERROR);
        return;
    }
    std::string u = "\xEF\xBB\xBF" + WToUtf8(o);
    DWORD wr = 0;
    WriteFile(f, u.data(), (DWORD)u.size(), &wr, nullptr);
    CloseHandle(f);
    if (MessageBoxW(g_hWnd, (L"Reporte guardado en:\n" + std::wstring(file) + L"\n\n¿Abrirlo ahora?").c_str(), L"Guardar reporte",
                    MB_YESNO | MB_ICONINFORMATION) == IDYES)
        ShellExecuteW(g_hWnd, L"open", file, nullptr, nullptr, SW_SHOWNORMAL);
}

static void OnCommand(int id, int code) {
    const Row* r = g_tab != TAB_RESUMEN ? SelectedRow(g_tbl[g_tab]) : nullptr;
    switch (id) {
    case IDC_FILTER:
        if (code == EN_CHANGE) ApplyFilterText();
        break;
    case IDC_GROUP:
        if (code == BN_CLICKED) {
            g_groupProcs = SendMessageW(g_hGroup, BM_GETCHECK, 0, 0) == BST_CHECKED;
            SetColumns(g_tbl[TAB_PROCESOS], ProcCols(g_groupProcs), PR_CPU, false);
            RefreshTab(TAB_PROCESOS);
        }
        break;
    case IDC_DISKREFRESH:
        StartDiskScan();
        UpdateInfo();
        break;
    case IDC_RESETNET:
        g_netApps.clear();
        g_totDown = g_totUp = 0;
        RefreshTab(TAB_RED);
        break;
    case IDC_CONVIEW:
        if (code == CBN_SELCHANGE) {
            g_conView = (int)SendMessageW(g_hConView, CB_GETCURSEL, 0, 0);
            SetColumns(g_tbl[TAB_CONEX], ConCols(g_conView), g_conView == CV_RESUMEN ? 1 : 0, g_conView != CV_RESUMEN);
            RefreshTab(TAB_CONEX);
            UpdateInfo();
        }
        break;
    case IDC_DNS:
        if (code == BN_CLICKED) {
            g_resolveDns = SendMessageW(g_hDns, BM_GETCHECK, 0, 0) == BST_CHECKED;
            RefreshTab(TAB_CONEX);
        }
        break;
    case IDC_SCAN: {
        ScanOpts o;
        o.listaNegra = SendMessageW(g_hBlack, BM_GETCHECK, 0, 0) == BST_CHECKED;
        o.virusTotal = SendMessageW(g_hVt, BM_GETCHECK, 0, 0) == BST_CHECKED;
        StartScan(o);
        if (g_scanBusy) {
            SetWindowTextW(g_hScan, L"Escaneando...");
            EnableWindow(g_hScan, FALSE);
        }
        UpdateInfo();
        break;
    }
    case IDC_DEFSCAN:
        if (MessageBoxW(g_hWnd, L"Se lanzará un escaneo rápido de Windows Defender en segundo plano.\nPuede tardar varios minutos. ¿Continuar?",
                        L"Escaneo rápido de Defender", MB_YESNO | MB_ICONQUESTION) == IDYES) {
            StartDefenderScan();
            if (g_defScanBusy) EnableWindow(g_hDefScan, FALSE);
            UpdateInfo();
        }
        break;
    case IDC_SAVE:
    case IDM_SAVE:
        SaveReport();
        break;
    case IDC_ADMIN:
        RelaunchAsAdmin();
        break;
    case IDM_REFRESH:
        SampleVolumes();
        if (g_tab == TAB_DISCOS || g_tab == TAB_RESUMEN) StartDiskScan();
        RefreshTab(g_tab);
        UpdateInfo();
        break;
    case IDM_FOCUSFILTER:
        SetFocus(g_hFilter);
        SendMessageW(g_hFilter, EM_SETSEL, 0, -1);
        break;
    case IDM_CLEARFILTER:
        SetWindowTextW(g_hFilter, L"");
        break;
    case IDM_TAB1: case IDM_TAB2: case IDM_TAB3: case IDM_TAB4: case IDM_TAB5: case IDM_TAB6:
        SelectTab(id - IDM_TAB1);
        break;
    case IDM_COPYROW:
        if (GetFocus() == g_hFilter) { SendMessageW(g_hFilter, WM_COPY, 0, 0); break; }
        if (r) CopyToClipboard(RowText(*r));
        break;
    case IDM_COPYPATH:
        if (r) CopyToClipboard(r->path);
        break;
    case IDM_COPYIP:
        if (r) CopyToClipboard(r->extra);
        break;
    case IDM_OPENLOC:
        if (r) OpenInExplorer(r->path);
        break;
    case IDM_FILEPROPS:
        if (r && !r->path.empty()) {
            SHELLEXECUTEINFOW sei = { sizeof(sei) };
            sei.fMask = SEE_MASK_INVOKEIDLIST;
            sei.lpVerb = L"properties";
            sei.lpFile = r->path.c_str();
            sei.hwnd = g_hWnd;
            sei.nShow = SW_SHOW;
            ShellExecuteExW(&sei);
        }
        break;
    case IDM_KILL:
        if (r) { Row copy = *r; KillRow(copy); }
        break;
    case IDM_FILTERPROG:
        if (r) SetWindowTextW(g_hFilter, ProgramNameOfRow(*r).c_str());
        break;
    case IDM_SHOWCONNS:
        if (r) {
            std::wstring n = ProgramNameOfRow(*r);
            SendMessageW(g_hConView, CB_SETCURSEL, CV_INTERNET, 0);
            OnCommand(IDC_CONVIEW, CBN_SELCHANGE);
            SelectTab(TAB_CONEX);
            SetWindowTextW(g_hFilter, n.c_str());
        }
        break;
    case IDM_VTOPEN:
        if (r && !r->hash.empty())
            ShellExecuteW(g_hWnd, L"open", (L"https://www.virustotal.com/gui/file/" + r->hash).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case IDM_VTHASH:
        if (r) CopyToClipboard(r->hash);
        break;
    case IDM_OPENDRIVE:
        if (r && !r->path.empty()) ShellExecuteW(g_hWnd, L"open", r->path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case IDM_DISKMGMT:
        ShellExecuteW(g_hWnd, L"open", L"diskmgmt.msc", nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }
}

static LRESULT OnNotify(NMHDR* nh) {
    if (nh->idFrom == IDC_TAB) {
        if (nh->code == TCN_SELCHANGE) OnTabChanged();
        return 0;
    }
    int tab = (int)nh->idFrom - IDC_LIST0;
    if (tab < 1 || tab >= NTABS) return 0;
    Table& t = g_tbl[tab];
    switch (nh->code) {
    case LVN_GETDISPINFOW:
        TableDispInfo(t, (NMLVDISPINFOW*)nh);
        return 0;
    case NM_CUSTOMDRAW:
        return TableCustomDraw(t, (NMLVCUSTOMDRAW*)nh);
    case LVN_COLUMNCLICK:
        OnColumnClick(t, ((NMLISTVIEW*)nh)->iSubItem);
        return 0;
    case NM_RCLICK:
        ShowContextMenu();
        return 0;
    case NM_DBLCLK:
        if (const Row* r = SelectedRow(t)) {
            if (tab == TAB_DISCOS) { if (!r->path.empty()) ShellExecuteW(g_hWnd, L"open", r->path.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
            else if (!r->path.empty()) OpenInExplorer(r->path);
        }
        return 0;
    }
    return 0;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        SampleCpuRam();
        SampleNet();
        SampleVolumes();
        SampleProcesses();
        SampleRed();
        StartDiskScan();
        OnTabChanged();
        UpdateStatus();
        SetTimer(h, TIMER_TICK, 1000, nullptr);
        return 0;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(1100);
        mm->ptMinTrackSize.y = S(660);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_TICK) Tick();
        return 0;
    case WM_APP_DISKS:
        delete g_disks;
        g_disks = (DiskResult*)lp;
        g_diskBusy = false;
        if (g_tab == TAB_DISCOS) RefreshTab(TAB_DISCOS);
        InvalidateRect(g_hDash, nullptr, FALSE);
        UpdateInfo();
        return 0;
    case WM_APP_SCANPROG: {
        std::wstring* p = (std::wstring*)lp;
        g_scanProgress = *p;
        delete p;
        UpdateInfo();
        return 0;
    }
    case WM_APP_SCANDONE:
        delete g_scan;
        g_scan = (ScanResult*)lp;
        g_scanBusy = false;
        SetWindowTextW(g_hScan, L"Escanear de nuevo");
        EnableWindow(g_hScan, TRUE);
        RefreshTab(TAB_AMENAZAS);
        UpdateInfo();
        InvalidateRect(g_hDash, nullptr, FALSE);
        return 0;
    case WM_APP_DNS:
        if (g_tab == TAB_CONEX && g_resolveDns) RefreshTab(TAB_CONEX);
        return 0;
    case WM_APP_DEFSCAN:
        g_defScanBusy = false;
        EnableWindow(g_hDefScan, TRUE);
        g_defMsg = wp == 0 ? L"Escaneo rápido de Defender terminado: no encontró amenazas."
                 : wp == 2 ? L"Escaneo rápido de Defender: encontró amenazas. Revisa Seguridad de Windows > Protección contra virus."
                 : wp == (WPARAM)(DWORD)-1 ? L"No se pudo lanzar Windows Defender (MpCmdRun.exe no está o no hay permiso)."
                           : Fmt(L"Escaneo rápido de Defender terminado (código %u).", (unsigned)wp);
        UpdateInfo();
        return 0;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY:
        return OnNotify((NMHDR*)lp);
    case WM_COMMAND:
        OnCommand(LOWORD(wp), HIWORD(wp));
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_TICK);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static HICON LoadAppIcon(int size) {
    return (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
                         nullptr, EOAC_NONE, nullptr);
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    InitializeCriticalSection(&g_dnsLock);
    g_dnsEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_TAB_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);
    g_elevated = IsElevated();
    SysInit();

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_hFont = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW lf = ncm.lfMessageFont;
    lf.lfWeight = FW_BOLD;
    g_hFontBold = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(30);
    g_hFontBig = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(17);
    g_hFontTitle = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.88);
    g_hFontSmall = CreateFontIndirectW(&lf);

    DarkInit();
    LoadWallpaper();
    HICON iconBig = LoadAppIcon(GetSystemMetrics(SM_CXICON));
    HICON iconSmall = LoadAppIcon(GetSystemMetrics(SM_CXSMICON));

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"MonitorSistemaMain";
    wc.hIcon = iconBig;
    wc.hIconSm = iconSmall;
    RegisterClassExW(&wc);

    WNDCLASSEXW dc = {};
    dc.cbSize = sizeof(dc);
    dc.lpfnWndProc = DashProc;
    dc.hInstance = hInst;
    dc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    dc.lpszClassName = L"MonitorSistemaDash";
    RegisterClassExW(&dc);
    dc.lpfnWndProc = InfoProc;
    dc.lpszClassName = L"MonitorSistemaInfo";
    RegisterClassExW(&dc);

    std::wstring title = L"MonitorSistema \u2014 Monitor del sistema completo";
    if (g_elevated) title += L"  [Administrador]";
    title += std::wstring(L"   \u00B7   ") + kCredit;

    int w = S(1280), ht = S(820);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    w = std::min(w, (int)(wa.right - wa.left));
    ht = std::min(ht, (int)(wa.bottom - wa.top));
    int x = wa.left + ((wa.right - wa.left) - w) / 2;
    int y = wa.top + ((wa.bottom - wa.top) - ht) / 2;

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                x, y, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    ACCEL acc[] = {
        { FVIRTKEY, VK_F5, IDM_REFRESH },
        { FVIRTKEY | FCONTROL, 'F', IDM_FOCUSFILTER },
        { FVIRTKEY | FCONTROL, 'C', IDM_COPYROW },
        { FVIRTKEY | FCONTROL, 'S', IDM_SAVE },
        { FVIRTKEY, VK_ESCAPE, IDM_CLEARFILTER },
        { FVIRTKEY | FCONTROL, '1', IDM_TAB1 },
        { FVIRTKEY | FCONTROL, '2', IDM_TAB2 },
        { FVIRTKEY | FCONTROL, '3', IDM_TAB3 },
        { FVIRTKEY | FCONTROL, '4', IDM_TAB4 },
        { FVIRTKEY | FCONTROL, '5', IDM_TAB5 },
        { FVIRTKEY | FCONTROL, '6', IDM_TAB6 },
    };
    g_hAccel = CreateAcceleratorTableW(acc, (int)(sizeof(acc) / sizeof(acc[0])));

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!TranslateAcceleratorW(hwnd, g_hAccel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    DestroyAcceleratorTable(g_hAccel);
    return (int)msg.wParam;
}
