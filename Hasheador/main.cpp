// =====================================================================
//  Hasheador - Hashes de archivos y texto (CRC32, MD5, SHA-1, SHA-2,
//  SHA3-256, NTLM), verificación contra .sha256/.md5/.sfv y comparación.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "hashes.h"
#include <windowsx.h>

enum {
    IDC_ADDFILES = 100, IDC_ADDDIR, IDC_VERIFY, IDC_SAVE, IDC_CLEAR, IDC_STOP, IDC_SENDTO, IDC_HELPBTN,
    IDC_ALG0, IDC_UPPER = IDC_ALG0 + NALG, IDC_LBLTEXT, IDC_TEXT, IDC_LBLCMP, IDC_COMPARE, IDC_DASH, IDC_LIST, IDC_DETAIL, IDC_STATUS
};
enum { IDM_COPY0 = 300, IDM_COPYALL = IDM_COPY0 + NALG, IDM_COPYLINE, IDM_VT, IDM_OPENLOC, IDM_RECALC, IDM_REMOVE, IDM_COMPARE2, IDM_SELALL };
enum { TIMER_UI = 1 };
enum { CK_NAME = -1, CK_SIZE = -2, CK_STATE = -3, CK_DIR = -4 };

static HWND g_hAddFiles, g_hAddDir, g_hVerify, g_hSave, g_hClear, g_hStop, g_hSendTo, g_hHelp, g_hAlg[NALG], g_hUpper;
static HWND g_hLblText, g_hText, g_hLblCmp, g_hCompare, g_hDash, g_hList, g_hDetail, g_hStatus;
static HFONT g_hFontBig, g_hFontMono;

static unsigned g_mask = (1u << A_MD5) | (1u << A_SHA1) | (1u << A_SHA256);
static bool g_upper = false;
static std::vector<int> g_cols;               // qué muestra cada columna
static std::vector<Item*> g_view;             // filas (la 1ª puede ser el texto)
static std::unique_ptr<Item> g_textItem;
static std::wstring g_textVal;
static std::unordered_set<std::wstring> g_paths;   // para no repetir archivos
static std::wstring g_cmp;                    // hash pegado en "Comparar con"
static std::wstring g_msg, g_verifyName;
static std::atomic<int> g_scanning{ 0 };
static int g_nextId = 1;
static std::deque<double> g_hist(60, 0.0);
static uint64_t g_lastBytes = 0;
static double g_speed = 0;
static Item* g_detailItem = nullptr;

static const wchar_t* kRegKey = L"Software\\tio.sistemas\\Hasheador";

// ---------------------------------------------------------------------
//  Utilidades
// ---------------------------------------------------------------------
static std::wstring Num(uint64_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, L".");
    return s;
}
static std::wstring GetText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static std::wstring Show(const std::wstring& h) {
    if (!g_upper) return h;
    std::wstring u = h;
    for (auto& c : u) c = (wchar_t)towupper(c);
    return u;
}
static std::wstring CleanHex(std::wstring s) {
    std::wstring r;
    for (wchar_t c : s) if (iswxdigit(c)) r += (wchar_t)towlower(c); else if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n' && c != L':' && c != L'-') return L"";
    return r;
}
static COLORREF AlgColor(int a) {
    static const COLORREF c[NALG] = { K_ORANGE, K_MAGENTA, K_BLUE, K_GREEN, K_AQUA, K_CYAN, K_YELLOW, K_RED };
    return c[a];
}
static void SaveSettings() {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    DWORD m = g_mask, u = g_upper ? 1 : 0;
    RegSetValueExW(k, L"Algoritmos", 0, REG_DWORD, (BYTE*)&m, 4);
    RegSetValueExW(k, L"Mayusculas", 0, REG_DWORD, (BYTE*)&u, 4);
    RegCloseKey(k);
}
static void LoadSettings() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    DWORD v = 0, sz = 4;
    if (RegQueryValueExW(k, L"Algoritmos", nullptr, nullptr, (BYTE*)&v, &sz) == ERROR_SUCCESS && (v & ((1u << NALG) - 1))) g_mask = v & ((1u << NALG) - 1);
    sz = 4;
    if (RegQueryValueExW(k, L"Mayusculas", nullptr, nullptr, (BYTE*)&v, &sz) == ERROR_SUCCESS) g_upper = v != 0;
    RegCloseKey(k);
}

// ---------------------------------------------------------------------
//  Dibujo (igual que en las otras herramientas)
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
static void DrawGraph(HDC dc, RECT r, const std::deque<double>& a, double maxV, COLORREF ca, COLORREF fill) {
    if (r.right - r.left < 20 || r.bottom - r.top < 12) return;
    FillAlpha(dc, r, RGB(6, 8, 12), 170);
    int n = (int)a.size();
    std::vector<POINT> pa(n + 2);
    for (int i = 0; i < n; ++i)
        pa[i] = { r.left + (int)((double)(r.right - r.left - 1) * i / std::max(1, n - 1)),
                  r.bottom - 1 - (int)((r.bottom - r.top - 2) * std::min(1.0, a[i] / maxV)) };
    pa[n] = { r.right - 1, r.bottom - 1 };
    pa[n + 1] = { r.left, r.bottom - 1 };
    HBRUSH fb = CreateSolidBrush(fill);
    HGDIOBJ ob = SelectObject(dc, fb);
    HGDIOBJ op = SelectObject(dc, GetStockObject(NULL_PEN));
    Polygon(dc, pa.data(), n + 2);
    SelectObject(dc, ob);
    DeleteObject(fb);
    HPEN pA = CreatePen(PS_SOLID, std::max(1, S(2)), ca);
    SelectObject(dc, pA);
    Polyline(dc, pa.data(), n);
    SelectObject(dc, op);
    DeleteObject(pA);
    Frame(dc, r, RGB(44, 52, 66));
}
static RECT Card(HDC dc, const RECT& r, const std::wstring& title, COLORREF tcol) {
    FillAlpha(dc, r, RGB(10, 12, 18), 210);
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
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Estado general
// ---------------------------------------------------------------------
struct Totals {
    size_t files = 0, ok = 0, pend = 0, err = 0, missing = 0;
    size_t expOk = 0, expBad = 0, expTotal = 0;
    uint64_t bytesAll = 0, bytesDone = 0;
    std::wstring current;
};
static Totals GetTotals() {
    Totals t;
    std::lock_guard<std::mutex> l(g_itemsMx);
    for (Item* it : g_view) {
        if (it->text) continue;
        t.files++;
        int st = it->state;
        uint64_t sz = it->size;
        if (st == ST_OK) t.ok++;
        else if (st == ST_ERR) t.err++;
        else if (st == ST_MISSING) t.missing++;
        else if (st == ST_PEND || st == ST_RUN) t.pend++;
        if (st == ST_RUN || st == ST_PEND || it->pending) {
            t.bytesAll += sz;
            t.bytesDone += std::min<uint64_t>(sz, it->done);
            if (st == ST_RUN && t.current.empty()) t.current = it->name;
        }
        if (!it->expected.empty()) {
            t.expTotal++;
            int a;
            if (st == ST_OK) (CheckExpected(*it, a) ? t.expOk : t.expBad)++;
        }
    }
    return t;
}

// ¿Esta fila coincide con el hash de "Comparar con"? (con g_itemsMx)
static int CompareAlg(const Item& it) {
    if (g_cmp.empty()) return -1;
    for (int a = 0; a < NALG; ++a)
        if ((size_t)kAlgHex[a] == g_cmp.size() && !it.hash[a].empty() && it.hash[a] == g_cmp) return a;
    return -1;
}

static void PaintDash(HDC dc, int W, int H) {
    FillSolid(dc, { 0, 0, W, H }, K_BG);
    Totals t = GetTotals();
    int gap = S(8), cw = (W - 3 * gap) / 4;
    RECT rc[4];
    for (int i = 0; i < 4; ++i) rc[i] = { i * (cw + gap), 0, i == 3 ? W : i * (cw + gap) + cw, H };

    RECT in = Card(dc, rc[0], L"ARCHIVOS", K_CYAN);
    int w = TextAt(dc, in.left, in.top - S(2), Num(t.files), K_CYAN, g_hFontBig);
    TextAt(dc, in.left + w + S(8), in.top + S(10), g_scanning ? L"buscando en carpetas..." : L"en la lista", K_TEXT2, g_hFontSmall);
    int y = in.top + FontH(dc, g_hFontBig);
    TextIn(dc, { in.left, y, in.right, y + S(16) }, Fmt(L"%s listos  \u00b7  %s en cola", Num(t.ok).c_str(), Num(t.pend).c_str()), K_TEXT2, g_hFontSmall);
    if (t.err || t.missing)
        TextIn(dc, { in.left, y + S(16), in.right, y + S(32) }, Fmt(L"%s con error  \u00b7  %s no existen", Num(t.err).c_str(), Num(t.missing).c_str()), K_RED, g_hFontSmall);

    in = Card(dc, rc[1], L"VELOCIDAD", K_GREEN);
    TextIn(dc, { in.left + S(80), rc[1].top + S(4), in.right, rc[1].top + S(24) }, FormatRate(g_speed), K_GREEN, g_hFontBold, DT_RIGHT);
    double mx = 1024 * 1024;
    for (double v : g_hist) mx = std::max(mx, v);
    DrawGraph(dc, { in.left, in.top + S(2), in.right, in.bottom }, g_hist, mx * 1.1, K_GREEN, RGB(22, 70, 46));

    in = Card(dc, rc[2], L"PROGRESO", K_YELLOW);
    double frac = t.bytesAll ? (double)t.bytesDone / (double)t.bytesAll : (t.pend ? 0.0 : (t.files ? 1.0 : 0.0));
    TextAt(dc, in.left, in.top - S(2), t.files ? Fmt(L"%.0f%%", frac * 100) : L"\u2014", K_YELLOW, g_hFontBig);
    if (t.bytesAll && g_speed > 0) {
        double eta = (double)(t.bytesAll - t.bytesDone) / g_speed;
        TextIn(dc, { in.left + S(90), in.top, in.right, in.top + S(20) }, eta < 60 ? Fmt(L"quedan %.0f s", eta) : Fmt(L"quedan %.0f min", eta / 60), K_TEXT2, g_hFontSmall, DT_RIGHT);
    }
    y = in.top + FontH(dc, g_hFontBig) - S(2);
    RECT bar = { in.left, y, in.right, y + S(6) };
    FillSolid(dc, bar, RGB(38, 44, 56));
    bar.right = bar.left + (int)((bar.right - bar.left) * frac);
    FillSolid(dc, bar, K_YELLOW);
    TextIn(dc, { in.left, y + S(8), in.right, y + S(24) },
           !t.current.empty() ? L"\u2192 " + t.current : t.bytesAll ? FormatBytes((double)t.bytesDone) + L" de " + FormatBytes((double)t.bytesAll) : std::wstring(t.files ? L"Todo calculado" : L"Arrastra archivos aqu\u00ed"),
           K_DIM, g_hFontSmall);

    // Verificación
    COLORREF vc = K_ACCENT;
    std::wstring big, l1, l2;
    if (!g_cmp.empty()) {
        std::wstring who;
        int alg = -1, n = 0;
        {
            std::lock_guard<std::mutex> l(g_itemsMx);
            for (Item* it : g_view) {
                int a = CompareAlg(*it);
                if (a >= 0) { if (!n) { who = it->text ? L"el texto" : it->name; alg = a; } n++; }
            }
        }
        unsigned possible = AlgsForLength(g_cmp.size());
        if (!possible) { big = L"?"; l1 = Fmt(L"%u caracteres: no es un hash conocido", (unsigned)g_cmp.size()); vc = K_ORANGE; }
        else if (n) { big = L"\u2714 COINCIDE"; l1 = who + L"  (" + kAlgName[alg] + L")"; if (n > 1) l2 = Fmt(L"y %d m\u00e1s", n - 1); vc = K_GREEN; }
        else {
            big = L"\u2718 NO COINCIDE";
            std::wstring names;
            for (int a = 0; a < NALG; ++a) if (possible & (1u << a)) names += (names.empty() ? L"" : L" / ") + std::wstring(kAlgName[a]);
            l1 = L"Ning\u00fan elemento tiene ese " + names;
            bool missingAlg = false;
            for (int a = 0; a < NALG; ++a) if ((possible & (1u << a)) && !(g_mask & (1u << a))) missingAlg = true;
            l2 = missingAlg ? L"(activa ese algoritmo arriba)" : (t.pend ? L"(todav\u00eda calculando...)" : L"");
            vc = t.pend ? K_YELLOW : K_RED;
        }
    } else if (t.expTotal) {
        bool done = t.expOk + t.expBad + t.missing >= t.expTotal;
        big = Fmt(L"%s / %s", Num(t.expOk).c_str(), Num(t.expTotal).c_str());
        l1 = Fmt(L"\u2714 %s correctos   \u2718 %s fallan   %s faltan", Num(t.expOk).c_str(), Num(t.expBad).c_str(), Num(t.missing).c_str());
        l2 = g_verifyName;
        vc = !done ? K_YELLOW : (t.expBad || t.missing) ? K_RED : K_GREEN;
    } else {
        big = L"\u2014";
        l1 = L"Pega un hash en \u00abComparar con\u00bb";
        l2 = L"o abre un .sha256 / .md5 / .sfv";
    }
    in = Card(dc, rc[3], L"VERIFICACI\u00d3N", vc);
    TextIn(dc, { in.left, in.top - S(2), in.right, in.top + FontH(dc, g_hFontBig) - S(2) }, big, vc, g_hFontBig);
    y = in.top + FontH(dc, g_hFontBig) - S(2);
    TextIn(dc, { in.left, y, in.right, y + S(16) }, l1, K_TEXT, g_hFontSmall);
    TextIn(dc, { in.left, y + S(16), in.right, y + S(32) }, l2, K_DIM, g_hFontSmall);
}
static LRESULT CALLBACK DashProc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return BufferedProc(h, m, wp, lp, PaintDash); }

// ---------------------------------------------------------------------
//  Lista
// ---------------------------------------------------------------------
static void SetupColumns() {
    SendMessageW(g_hList, WM_SETREDRAW, FALSE, 0);
    HWND hdr = ListView_GetHeader(g_hList);
    for (int i = Header_GetItemCount(hdr) - 1; i >= 0; --i) ListView_DeleteColumn(g_hList, i);
    g_cols.clear();
    auto add = [&](int kind, const wchar_t* name, int w, int fmt = LVCFMT_LEFT) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lc.pszText = (LPWSTR)name;
        lc.cx = S(w);
        lc.fmt = fmt;
        ListView_InsertColumn(g_hList, (int)g_cols.size(), &lc);
        g_cols.push_back(kind);
    };
    add(CK_NAME, L"Nombre", 230);
    add(CK_SIZE, L"Tama\u00f1o", 80, LVCFMT_RIGHT);
    int nAlg = 0;
    for (int a = 0; a < NALG; ++a) if (g_mask & (1u << a)) nAlg++;
    for (int a = 0; a < NALG; ++a) {
        if (!(g_mask & (1u << a))) continue;
        int w = kAlgHex[a] * 7 + 18;
        if (nAlg > 3) w = std::min(w, 300);
        add(a, kAlgName[a], w);
    }
    add(CK_STATE, L"Estado", 150);
    add(CK_DIR, L"Carpeta", 320);
    SendMessageW(g_hList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_hList, nullptr, TRUE);
}

static void RebuildView() {
    g_view.clear();
    if (g_textItem && !g_textVal.empty()) g_view.push_back(g_textItem.get());
    for (auto& p : g_items) if (!p->path.empty()) g_view.push_back(p.get());
    ListView_SetItemCountEx(g_hList, (int)g_view.size(), LVSICF_NOSCROLL);
    InvalidateRect(g_hList, nullptr, FALSE);
    InvalidateRect(g_hDash, nullptr, FALSE);
}

static std::wstring StateText(const Item& it) {
    if (it.text) return L"Texto (al instante)";
    switch ((int)it.state) {
    case ST_PEND: return it.pending ? L"En cola" : L"";
    case ST_RUN: {
        uint64_t sz = it.size, d = it.done;
        return Fmt(L"Calculando %d%%", sz ? (int)(d * 100 / sz) : 0);
    }
    case ST_OK: {
        int a;
        if (!it.expected.empty()) return CheckExpected(it, a) ? L"\u2714 Correcto (" + std::wstring(kAlgName[a]) + L")" : L"\u2718 NO coincide";
        return it.ms >= 1000 ? Fmt(L"Listo  \u00b7  %.1f s", it.ms / 1000) : L"Listo";
    }
    case ST_ERR: return L"\u26A0 " + it.error;
    case ST_MISSING: return L"\u2718 No existe";
    case ST_CANCEL: return L"Cancelado";
    }
    return L"";
}

static void ListDispInfo(NMLVDISPINFOW* di) {
    if (!(di->item.mask & LVIF_TEXT)) return;
    int i = di->item.iItem, c = di->item.iSubItem;
    if (i < 0 || i >= (int)g_view.size() || c < 0 || c >= (int)g_cols.size()) return;
    Item& it = *g_view[i];
    std::wstring s;
    int k = g_cols[c];
    std::lock_guard<std::mutex> l(g_itemsMx);
    switch (k) {
    case CK_NAME:
        if (it.text) {
            std::wstring t = g_textVal.substr(0, 60);
            for (auto& ch : t) if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
            s = L"\u270E \u00ab" + t + (g_textVal.size() > 60 ? L"...\u00bb" : L"\u00bb");
        } else s = it.name;
        break;
    case CK_SIZE: s = it.text ? Fmt(L"%llu B", (unsigned long long)it.size.load()) : FormatBytes((double)it.size); break;
    case CK_STATE: s = StateText(it); break;
    case CK_DIR: s = it.text ? L"" : DirOf(it.path); break;
    default:
        if (!it.hash[k].empty()) s = Show(it.hash[k]);
        else if (it.pending & (1u << k)) s = L"\u2026";
        else if (k == A_NTLM && !it.text) s = L"\u2014 (solo texto)";
        break;
    }
    lstrcpynW(di->item.pszText, s.c_str(), di->item.cchTextMax);
}

static int g_rowMatch = -1, g_rowState = 0, g_rowExp = 0;
static bool g_rowText = false;

static LRESULT ListCustomDraw(NMLVCUSTOMDRAW* cd) {
    DWORD stage = cd->nmcd.dwDrawStage;
    if (stage == CDDS_PREPAINT) {
        DrawListLogo(cd->nmcd);
        return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    }
    if (stage == CDDS_POSTPAINT) {
        if (g_view.empty()) {
            RECT rc;
            GetClientRect(g_hList, &rc);
            HWND hdr = ListView_GetHeader(g_hList);
            RECT hr = {};
            if (hdr) GetWindowRect(hdr, &hr);
            rc.top += hr.bottom - hr.top;
            SetBkMode(cd->nmcd.hdc, TRANSPARENT);
            int mid = (rc.top + rc.bottom) / 2;
            HFONT big = CreateFontW(-S(22), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            TextIn(cd->nmcd.hdc, { rc.left, mid - S(30), rc.right, mid }, L"Arrastra archivos o carpetas aqu\u00ed", K_TEXT, big, DT_CENTER);
            TextIn(cd->nmcd.hdc, { rc.left, mid + S(2), rc.right, mid + S(26) },
                   L"o escribe un texto arriba \u00b7 abre un .sha256 / .md5 / .sfv para verificar \u00b7 Ctrl+V pega archivos copiados", K_TEXT2, g_hFont, DT_CENTER);
            DeleteObject(big);
        }
        return CDRF_DODEFAULT;
    }
    int i = (int)cd->nmcd.dwItemSpec;
    bool valid = i >= 0 && i < (int)g_view.size();
    if (stage == CDDS_ITEMPREPAINT) {
        DrawRowBg(cd->nmcd);
        cd->clrTextBk = g_logoBg ? CLR_NONE : K_PANEL;
        g_rowMatch = -1;
        g_rowExp = 0;
        if (valid) {
            Item& it = *g_view[i];
            std::lock_guard<std::mutex> l(g_itemsMx);
            g_rowMatch = CompareAlg(it);
            g_rowState = it.state;
            g_rowText = it.text;
            int a;
            if (!it.expected.empty() && it.state == ST_OK) g_rowExp = CheckExpected(it, a) ? 1 : -1;
            if (!it.expected.empty() && it.state == ST_MISSING) g_rowExp = -1;
        }
        bool sel = (cd->nmcd.uItemState & CDIS_SELECTED) != 0;
        if (!sel) {
            if (g_rowMatch >= 0 || g_rowExp > 0) cd->clrTextBk = K_ROWNEW;
            else if (g_rowExp < 0) cd->clrTextBk = K_ROWGONE;
        }
        return CDRF_NOTIFYSUBITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    }
    if (stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
        int c = cd->iSubItem;
        int k = (c >= 0 && c < (int)g_cols.size()) ? g_cols[c] : CK_DIR;
        SelectObject(cd->nmcd.hdc, g_hFont);
        switch (k) {
        case CK_NAME: cd->clrText = g_rowText ? K_YELLOW : K_TEXT; break;
        case CK_SIZE: cd->clrText = K_CYAN; break;
        case CK_DIR: cd->clrText = K_DIM; break;
        case CK_STATE:
            cd->clrText = g_rowExp > 0 ? K_GREEN : g_rowExp < 0 ? K_RED : g_rowState == ST_OK ? K_GREEN : g_rowState == ST_RUN ? K_YELLOW
                        : (g_rowState == ST_ERR || g_rowState == ST_MISSING) ? K_RED : K_DIM;
            break;
        default:
            cd->clrText = AlgColor(k);
            if (k == g_rowMatch) { cd->clrText = RGB(255, 255, 255); SelectObject(cd->nmcd.hdc, g_hFontBold); }
            break;
        }
        return CDRF_NEWFONT;
    }
    if (stage == CDDS_ITEMPOSTPAINT && valid && g_view[i]->state == ST_RUN) {
        // barrita de progreso bajo la columna Estado
        for (int c = 0; c < (int)g_cols.size(); ++c) {
            if (g_cols[c] != CK_STATE) continue;
            RECT rc;
            if (!ListView_GetSubItemRect(g_hList, i, c, LVIR_BOUNDS, &rc)) break;
            uint64_t sz = g_view[i]->size, d = g_view[i]->done;
            RECT tr = { rc.left + S(6), rc.bottom - S(5), rc.right - S(6), rc.bottom - S(2) };
            FillSolid(cd->nmcd.hdc, tr, RGB(38, 44, 56));
            tr.right = tr.left + (int)((tr.right - tr.left) * (sz ? (double)d / (double)sz : 0));
            FillSolid(cd->nmcd.hdc, tr, K_YELLOW);
        }
    }
    return CDRF_DODEFAULT;
}

static std::vector<Item*> SelectedItems() {
    std::vector<Item*> r;
    int i = -1;
    while ((i = ListView_GetNextItem(g_hList, i, LVNI_SELECTED)) >= 0)
        if (i < (int)g_view.size()) r.push_back(g_view[i]);
    return r;
}

// ---------------------------------------------------------------------
//  Panel de detalle
// ---------------------------------------------------------------------
static void UpdateDetail() {
    int i = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED);
    if (i < 0) i = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
    std::wstring o;
    Item* it = (i >= 0 && i < (int)g_view.size()) ? g_view[i] : nullptr;
    g_detailItem = it;
    if (!it) {
        o = L"Selecciona una fila para ver todos sus hashes completos (y copiarlos).\r\n\r\n"
            L"\u2022 Arrastra archivos/carpetas o usa \u00abAgregar\u00bb.\r\n"
            L"\u2022 Escribe en \u00abTexto\u00bb para el hash de una palabra o contrase\u00f1a.\r\n"
            L"\u2022 Pega el hash que publica la p\u00e1gina de descarga en \u00abComparar con\u00bb: la fila que coincida se pone verde.";
    } else {
        std::lock_guard<std::mutex> l(g_itemsMx);
        if (it->text) o = Fmt(L"\u270E Texto  (UTF-8, %llu bytes)\r\n", (unsigned long long)it->size.load());
        else {
            o = L"\U0001F4C4 " + it->path + L"\r\n";
            uint64_t sz = it->size;
            o += L"Tama\u00f1o: " + FormatBytes((double)sz) + L"  (" + Num(sz) + L" bytes)";
            if (it->state == ST_OK && it->ms > 0) o += Fmt(L"   \u00b7   calculado en %.2f s", it->ms / 1000) + (it->ms > 50 ? L"  (" + FormatRate(sz / (it->ms / 1000)) + L")" : L"");
            o += L"\r\n";
            if (it->state == ST_ERR || it->state == ST_MISSING) o += L"\u26A0 " + (it->error.empty() ? std::wstring(L"No existe") : it->error) + L"\r\n";
        }
        o += L"\r\n";
        for (int a = 0; a < NALG; ++a) {
            if (it->hash[a].empty()) continue;
            std::wstring lab = Fmt(L"%-9s", kAlgName[a]);
            o += lab + L"  " + Show(it->hash[a]) + (CompareAlg(*it) == a ? L"   \u2714 coincide" : L"") + L"\r\n";
        }
        if (it->text) o += L"\r\n(NTLM = MD4 del texto en UTF-16LE: as\u00ed guarda Windows las contrase\u00f1as)\r\n";
        if (!it->expected.empty()) {
            int a;
            bool ok = CheckExpected(*it, a);
            o += L"\r\nEsperado (" + std::wstring(it->expAlg >= 0 ? kAlgName[it->expAlg] : L"?") + L")  " + Show(it->expected) + L"\r\n";
            if (it->state == ST_OK) o += ok ? L"\u2714 COINCIDE: el archivo est\u00e1 intacto\r\n" : L"\u2718 NO COINCIDE: el archivo cambi\u00f3 o est\u00e1 da\u00f1ado\r\n";
        }
    }
    SetWindowTextW(g_hDetail, o.c_str());
}

// ---------------------------------------------------------------------
//  Agregar archivos
// ---------------------------------------------------------------------
static Item* AddFile(const std::wstring& path, uint64_t size, bool enqueue = true) {
    std::wstring key = Lower(path);
    if (g_paths.count(key)) {
        for (auto& p : g_items) if (Lower(p->path) == key) return p.get();
        return nullptr;
    }
    g_paths.insert(key);
    auto* it = new Item();
    it->id = g_nextId++;
    it->path = path;
    it->name = FileNameOf(path);
    it->size = size;
    {
        std::lock_guard<std::mutex> l(g_itemsMx);
        g_items.emplace_back(it);
    }
    if (enqueue) Enqueue(it, g_mask);
    return it;
}

static void ScanDir(const std::wstring& dir, std::vector<std::pair<std::wstring, uint64_t>>& out) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        std::wstring p = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) ScanDir(p, out);
        } else out.push_back({ p, ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow });
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static bool IsChecksumFile(const std::wstring& p) {
    std::wstring e = Lower(p);
    size_t d = e.rfind(L'.');
    e = d == std::wstring::npos ? L"" : e.substr(d);
    std::wstring n = Lower(FileNameOf(p));
    return e == L".md5" || e == L".sha1" || e == L".sha256" || e == L".sha384" || e == L".sha512" || e == L".sha3" || e == L".sfv" ||
           n.find(L"sha256sums") != std::wstring::npos || n.find(L"sha1sums") != std::wstring::npos || n.find(L"md5sums") != std::wstring::npos ||
           n.find(L"sha512sums") != std::wstring::npos;
}

static void LoadChecksumFile(const std::wstring& file);

static void AddPaths(const std::vector<std::wstring>& paths) {
    if (paths.size() == 1 && IsChecksumFile(paths[0]) && !(GetFileAttributesW(paths[0].c_str()) & FILE_ATTRIBUTE_DIRECTORY)) {
        LoadChecksumFile(paths[0]);
        return;
    }
    std::vector<std::wstring> dirs;
    for (auto& p : paths) {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) continue;
        if (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) dirs.push_back(p);
        else AddFile(p, ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow);
    }
    if (!dirs.empty()) {
        g_scanning++;
        std::thread([dirs]() {
            auto* out = new std::vector<std::pair<std::wstring, uint64_t>>();
            for (auto d : dirs) {
                while (d.size() > 3 && d.back() == L'\\') d.pop_back();
                ScanDir(d, *out);
            }
            PostMessageW(g_hWnd, WM_APP_SCANNED, 0, (LPARAM)out);
        }).detach();
    }
    RebuildView();
}

// Lee .sha256 / .md5 / SHA256SUMS (formato GNU "hash  *archivo"),
// formato BSD "SHA256 (archivo) = hash" y .sfv "archivo CRC32".
static void LoadChecksumFile(const std::wstring& file) {
    std::wstring text = ReadTextFile(file);
    std::wstring ext = Lower(file);
    size_t d = ext.rfind(L'.');
    ext = d == std::wstring::npos ? L"" : ext.substr(d);
    std::wstring base = DirOf(file);
    std::wregex bsd(L"^\\s*([A-Za-z0-9-]+)\\s*\\((.+)\\)\\s*=\\s*([0-9A-Fa-f]+)\\s*$");
    std::wregex gnu(L"^\\s*([0-9A-Fa-f]{8,128})\\s+\\*?(.+?)\\s*$");
    std::wregex sfv(L"^\\s*(.+?)\\s+([0-9A-Fa-f]{8})\\s*$");
    int added = 0, bad = 0;
    unsigned need = 0;
    for (auto& line : SplitLines(text)) {
        std::wstring ln = TrimSpaces(line);
        if (ln.empty() || ln[0] == L';' || ln[0] == L'#') continue;
        std::wsmatch m;
        std::wstring hex, name, algName;
        if (std::regex_match(ln, m, bsd)) { algName = Lower(m[1].str()); name = m[2].str(); hex = m[3].str(); }
        else if (ext == L".sfv" && std::regex_match(ln, m, sfv)) { name = m[1].str(); hex = m[2].str(); }
        else if (std::regex_match(ln, m, gnu)) { hex = m[1].str(); name = m[2].str(); }
        else { bad++; continue; }
        hex = Lower(hex);
        int alg = -1;
        if (!algName.empty()) {
            std::wstring a = algName;
            a.erase(std::remove(a.begin(), a.end(), L'-'), a.end());
            if (a == L"md5") alg = A_MD5;
            else if (a == L"sha1") alg = A_SHA1;
            else if (a == L"sha256") alg = A_SHA256;
            else if (a == L"sha384") alg = A_SHA384;
            else if (a == L"sha512") alg = A_SHA512;
            else if (a == L"sha3256") alg = A_SHA3;
            else if (a == L"crc32") alg = A_CRC32;
        }
        if (alg < 0) {
            switch (hex.size()) {
            case 8: alg = A_CRC32; break;
            case 32: alg = A_MD5; break;
            case 40: alg = A_SHA1; break;
            case 64: alg = ext == L".sha3" ? A_SHA3 : A_SHA256; break;
            case 96: alg = A_SHA384; break;
            case 128: alg = A_SHA512; break;
            }
        }
        if (alg < 0 || (size_t)kAlgHex[alg] != hex.size()) { bad++; continue; }
        std::replace(name.begin(), name.end(), L'/', L'\\');
        std::wstring path = (name.size() > 2 && (name[1] == L':' || (name[0] == L'\\' && name[1] == L'\\'))) ? name : base + L"\\" + name;
        wchar_t full[MAX_PATH * 4];
        if (GetFullPathNameW(path.c_str(), MAX_PATH * 4, full, nullptr)) path = full;
        WIN32_FILE_ATTRIBUTE_DATA fa = {};
        bool exists = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) && !(fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
        Item* it = AddFile(path, exists ? (((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) : 0, false);
        if (!it) continue;
        {
            std::lock_guard<std::mutex> l(g_itemsMx);
            it->expected = hex;
            it->expAlg = alg;
            if (!exists) { it->state = ST_MISSING; it->error = L"No existe (aparece en " + FileNameOf(file) + L")"; }
        }
        need |= 1u << alg;
        added++;
    }
    if (!added) {
        MessageBoxW(g_hWnd, (L"No encontr\u00e9 l\u00edneas de hashes en " + FileNameOf(file) + L".\n\nFormatos: \u00abhash  archivo\u00bb (sha256sum/md5sum), \u00abSHA256 (archivo) = hash\u00bb o .sfv.").c_str(),
                    L"Hasheador", MB_ICONWARNING);
        return;
    }
    // Activa los algoritmos que hacen falta y calcula
    unsigned newBits = need & ~g_mask;
    if (newBits) {
        g_mask |= newBits;
        for (int a = 0; a < NALG; ++a) SendMessageW(g_hAlg[a], BM_SETCHECK, (g_mask & (1u << a)) ? BST_CHECKED : BST_UNCHECKED, 0);
        SetupColumns();
        SaveSettings();
    }
    for (auto& p : g_items) {
        Item* it = p.get();
        if (it->expected.empty() || it->state == ST_MISSING) continue;
        unsigned missing = 0;
        {
            std::lock_guard<std::mutex> l(g_itemsMx);
            for (int a = 0; a < NALG; ++a) if ((g_mask & (1u << a)) && it->hash[a].empty() && !(it->pending & (1u << a))) missing |= 1u << a;
        }
        if (missing) Enqueue(it, missing);
    }
    g_verifyName = L"de " + FileNameOf(file);
    g_msg = Fmt(L"Verificando %d archivos de %s", added, FileNameOf(file).c_str()) + (bad ? Fmt(L"  (%d l\u00edneas ignoradas)", bad) : L"");
    RebuildView();
}

// ---------------------------------------------------------------------
//  Acciones
// ---------------------------------------------------------------------
static void UpdateStatus();

static void OnTextChanged() {
    g_textVal = GetText(g_hText);
    if (!g_textItem) { g_textItem.reset(new Item()); g_textItem->text = true; g_textItem->id = 0; }
    {
        std::lock_guard<std::mutex> l(g_itemsMx);
        for (int a = 0; a < NALG; ++a) g_textItem->hash[a] = g_textVal.empty() ? L"" : HashText(a, g_textVal);
        g_textItem->size = WToUtf8(g_textVal).size();
        g_textItem->state = ST_OK;
    }
    RebuildView();
    if (!g_textVal.empty()) {
        ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_SetItemState(g_hList, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        ListView_EnsureVisible(g_hList, 0, FALSE);
    }
    UpdateDetail();
}

static void OnCompareChanged() {
    std::wstring raw = GetText(g_hCompare);
    g_cmp = CleanHex(raw);
    if (!raw.empty() && g_cmp.empty()) g_msg = L"\u00abComparar con\u00bb: solo n\u00fameros hexadecimales (0-9, a-f)";
    InvalidateRect(g_hList, nullptr, FALSE);
    InvalidateRect(g_hDash, nullptr, FALSE);
    // Salta a la fila que coincide
    if (!g_cmp.empty()) {
        std::lock_guard<std::mutex> l(g_itemsMx);
        for (int i = 0; i < (int)g_view.size(); ++i)
            if (CompareAlg(*g_view[i]) >= 0) { ListView_EnsureVisible(g_hList, i, FALSE); break; }
    }
    UpdateDetail();
}

static void OnAlgToggle(int a) {
    bool on = Checked(g_hAlg[a]);
    if (on) g_mask |= 1u << a;
    else g_mask &= ~(1u << a);
    if (!g_mask) { g_mask = 1u << a; SendMessageW(g_hAlg[a], BM_SETCHECK, BST_CHECKED, 0); return; }
    SetupColumns();
    SaveSettings();
    if (on && a != A_NTLM) {
        for (auto& p : g_items) {
            Item* it = p.get();
            bool need;
            {
                std::lock_guard<std::mutex> l(g_itemsMx);
                need = it->state != ST_MISSING && it->hash[a].empty() && !(it->pending & (1u << a));
            }
            if (need) Enqueue(it, 1u << a);
        }
    }
    RebuildView();
}

static void ClearAll() {
    CancelAll();
    for (int i = 0; i < 300 && g_running > 0; ++i) Sleep(10);
    if (g_running > 0) { g_msg = L"Espera a que termine el archivo actual"; return; }
    {
        std::lock_guard<std::mutex> l(g_itemsMx);
        g_items.clear();
    }
    g_paths.clear();
    g_verifyName.clear();
    g_detailItem = nullptr;
    RebuildView();
    UpdateDetail();
    g_msg = L"Lista vac\u00eda";
}

static void RemoveSelected() {
    auto sel = SelectedItems();
    if (sel.empty()) return;
    for (Item* it : sel) {
        if (it->text) { SetWindowTextW(g_hText, L""); continue; }
        if (it->state == ST_RUN) continue;   // se quita cuando termine (se vuelve a pulsar)
        std::lock_guard<std::mutex> l(g_itemsMx);
        g_paths.erase(Lower(it->path));
        it->path.clear();   // queda oculto (un hilo podría tenerlo en la cola)
        it->pending = 0;
        it->state = ST_CANCEL;
    }
    ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED);
    RebuildView();
    UpdateDetail();
}

static void RecalcSelected() {
    auto sel = SelectedItems();
    if (sel.empty()) for (auto& p : g_items) if (!p->path.empty()) sel.push_back(p.get());
    int n = 0;
    for (Item* it : sel) {
        if (it->text || it->state == ST_RUN) continue;
        {
            std::lock_guard<std::mutex> l(g_itemsMx);
            for (auto& h : it->hash) h.clear();
        }
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExW(it->path.c_str(), GetFileExInfoStandard, &fa)) it->size = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        Enqueue(it, g_mask);
        n++;
    }
    g_msg = Fmt(L"Recalculando %d archivos", n);
    RebuildView();
}

static void PickFiles() {
    std::vector<wchar_t> buf(65536, 0);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Todos los archivos\0*.*\0";
    of.lpstrFile = buf.data();
    of.nMaxFile = (DWORD)buf.size();
    of.Flags = OFN_FILEMUSTEXIST | OFN_EXPLORER | OFN_ALLOWMULTISELECT;
    if (!GetOpenFileNameW(&of)) return;
    std::vector<std::wstring> paths;
    std::wstring first = buf.data();
    const wchar_t* p = buf.data() + first.size() + 1;
    if (!*p) paths.push_back(first);
    else for (; *p; p += wcslen(p) + 1) paths.push_back(first + L"\\" + p);
    AddPaths(paths);
}

static void PickFolder() {
    BROWSEINFOW bi = {};
    bi.hwndOwner = g_hWnd;
    bi.lpszTitle = L"Carpeta para calcular los hashes de todos sus archivos (incluye subcarpetas)";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    wchar_t path[MAX_PATH] = {};
    SHGetPathFromIDListW(pidl, path);
    CoTaskMemFree(pidl);
    if (*path) AddPaths({ path });
}

static void PickChecksum() {
    wchar_t file[MAX_PATH] = {};
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Archivos de hashes\0*.sha256;*.sha1;*.md5;*.sha512;*.sha384;*.sha3;*.sfv;*sums*;*.txt\0Todos los archivos\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.lpstrTitle = L"Abrir archivo de verificaci\u00f3n (.sha256, .md5, SHA256SUMS, .sfv...)";
    of.Flags = OFN_FILEMUSTEXIST | OFN_EXPLORER;
    if (GetOpenFileNameW(&of)) LoadChecksumFile(file);
}

static void SaveHashes() {
    wchar_t file[MAX_PATH] = L"hashes";
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"SHA-256 (*.sha256)\0*.sha256\0MD5 (*.md5)\0*.md5\0SHA-1 (*.sha1)\0*.sha1\0SHA-512 (*.sha512)\0*.sha512\0SHA-384 (*.sha384)\0*.sha384\0"
                     L"SHA3-256 (*.sha3)\0*.sha3\0CRC32 (*.sfv)\0*.sfv\0Tabla CSV con todo (*.csv)\0*.csv\0";
    static const int algOf[] = { A_SHA256, A_MD5, A_SHA1, A_SHA512, A_SHA384, A_SHA3, A_CRC32, -1 };
    static const wchar_t* extOf[] = { L".sha256", L".md5", L".sha1", L".sha512", L".sha384", L".sha3", L".sfv", L".csv" };
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.nFilterIndex = 1;
    of.lpstrTitle = L"Guardar hashes (elige el tipo abajo)";
    of.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER;
    std::vector<Item*> items;
    for (auto& p : g_items) if (!p->path.empty() && p->state == ST_OK) items.push_back(p.get());
    if (items.empty()) { MessageBoxW(g_hWnd, L"Todav\u00eda no hay archivos calculados.", L"Hasheador", MB_ICONINFORMATION); return; }
    if (!GetSaveFileNameW(&of)) return;
    int idx = std::max(1, (int)of.nFilterIndex) - 1;
    if (idx > 7) idx = 0;
    std::wstring path = file;
    if (Lower(path).size() < wcslen(extOf[idx]) || Lower(path).compare(path.size() - wcslen(extOf[idx]), std::wstring::npos, extOf[idx]) != 0) path += extOf[idx];
    int alg = algOf[idx];
    std::wstring base = Lower(DirOf(path)) + L"\\";
    std::wstring out;
    size_t written = 0, lacking = 0;
    {
        std::lock_guard<std::mutex> l(g_itemsMx);
        if (alg < 0) {
            out = L"Nombre;Ruta;Bytes";
            for (int a = 0; a < A_NTLM; ++a) if (g_mask & (1u << a)) out += std::wstring(L";") + kAlgName[a];
            out += L"\r\n";
        }
        for (Item* it : items) {
            std::wstring rel = Lower(it->path).compare(0, base.size(), base) == 0 ? it->path.substr(base.size()) : it->path;
            if (alg < 0) {
                out += it->name + L";" + it->path + L";" + std::to_wstring(it->size.load());
                for (int a = 0; a < A_NTLM; ++a) if (g_mask & (1u << a)) out += L";" + Show(it->hash[a]);
                out += L"\r\n";
                written++;
            } else if (it->hash[alg].empty()) lacking++;
            else if (alg == A_CRC32) { std::wstring c = it->hash[alg]; for (auto& ch : c) ch = (wchar_t)towupper(ch); out += rel + L" " + c + L"\n"; written++; }
            else { out += Show(it->hash[alg]) + L" *" + rel + L"\n"; written++; }
        }
    }
    if (alg >= 0 && lacking) {
        if (!(g_mask & (1u << alg))) { SendMessageW(g_hAlg[alg], BM_SETCHECK, BST_CHECKED, 0); OnAlgToggle(alg); }
        if (!written) {
            MessageBoxW(g_hWnd, (std::wstring(L"Ning\u00fan archivo tiene todav\u00eda ") + kAlgName[alg] + L". Lo activ\u00e9: espera a que termine y vuelve a guardar.").c_str(), L"Hasheador", MB_ICONINFORMATION);
            return;
        }
    }
    std::string u = (alg < 0 ? "\xEF\xBB\xBF" : "") + WToUtf8(out);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr) && w == u.size();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (!ok) { MessageBoxW(g_hWnd, L"No se pudo guardar.", L"Hasheador", MB_ICONWARNING); return; }
    g_msg = Fmt(L"Guardados %d hashes en %s", (int)written, FileNameOf(path).c_str()) + (lacking ? Fmt(L"  (%d sin calcular a\u00fan)", (int)lacking) : L"");
}

static std::wstring SendToLink() {
    PWSTR p = nullptr;
    std::wstring r;
    if (SHGetKnownFolderPath(FOLDERID_SendTo, 0, nullptr, &p) == S_OK) r = std::wstring(p) + L"\\Hasheador (hashes).lnk";
    if (p) CoTaskMemFree(p);
    return r;
}
static void UpdateSendToButton() {
    std::wstring l = SendToLink();
    SetWindowTextW(g_hSendTo, !l.empty() && FileExists(l) ? L"Quitar de \u00abEnviar a\u00bb" : L"A\u00f1adir a \u00abEnviar a\u00bb");
}
static void ToggleSendTo() {
    std::wstring l = SendToLink();
    if (l.empty()) return;
    if (FileExists(l)) { DeleteFileW(l.c_str()); g_msg = L"Quitado del men\u00fa \u00abEnviar a\u00bb"; }
    else {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        IShellLinkW* sl = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) {
            sl->SetPath(exe);
            sl->SetIconLocation(exe, 0);
            sl->SetDescription(L"Calcular hashes con Hasheador");
            IPersistFile* pf = nullptr;
            if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) { pf->Save(l.c_str(), TRUE); pf->Release(); }
            sl->Release();
        }
        g_msg = FileExists(l) ? L"Listo: clic derecho en cualquier archivo \u2192 Enviar a \u2192 Hasheador" : L"No se pudo crear el acceso directo";
    }
    UpdateSendToButton();
}

static void CompareTwo(Item* a, Item* b) {
    std::wstring r;
    int alg = -1;
    {
        std::lock_guard<std::mutex> l(g_itemsMx);
        for (int x : { A_SHA512, A_SHA256, A_SHA3, A_SHA384, A_SHA1, A_MD5, A_CRC32 })
            if (!a->hash[x].empty() && !b->hash[x].empty()) { alg = x; break; }
        if (alg < 0) r = L"Espera a que terminen de calcularse los dos.";
        else if (a->hash[alg] == b->hash[alg])
            r = L"\u2714 SON ID\u00c9NTICOS\n\nMismo " + std::wstring(kAlgName[alg]) + L":\n" + Show(a->hash[alg]) + L"\n\n" + a->name + L"\n" + b->name;
        else
            r = L"\u2718 SON DISTINTOS\n\n" + a->name + L"  (" + FormatBytes((double)a->size) + L")\n" + Show(a->hash[alg]) + L"\n\n" + b->name + L"  (" +
                FormatBytes((double)b->size) + L")\n" + Show(b->hash[alg]);
    }
    MessageBoxW(g_hWnd, r.c_str(), L"Comparar archivos", alg >= 0 ? MB_ICONINFORMATION : MB_ICONWARNING);
}

static void CopySelected(int alg) {
    auto sel = SelectedItems();
    std::wstring out;
    std::lock_guard<std::mutex> l(g_itemsMx);
    for (Item* it : sel) {
        int a = alg;
        if (a < 0) { for (int x : { A_SHA256, A_SHA1, A_MD5, A_SHA512, A_SHA384, A_SHA3, A_CRC32, A_NTLM }) if ((g_mask & (1u << x)) && !it->hash[x].empty()) { a = x; break; } }
        if (a < 0 || it->hash[a].empty()) continue;
        if (!out.empty()) out += L"\r\n";
        out += sel.size() > 1 ? Show(it->hash[a]) + L" *" + (it->text ? L"texto" : it->name) : Show(it->hash[a]);
    }
    if (!out.empty()) { CopyToClipboard(out); g_msg = L"Copiado"; }
}

static void ShowMenu(POINT pt) {
    auto sel = SelectedItems();
    if (sel.empty()) return;
    Item* it = sel[0];
    HMENU m = CreatePopupMenu();
    {
        std::lock_guard<std::mutex> l(g_itemsMx);
        for (int a = 0; a < NALG; ++a)
            if (!it->hash[a].empty()) AppendMenuW(m, MF_STRING, IDM_COPY0 + a, (L"Copiar " + std::wstring(kAlgName[a]) + (a == A_SHA256 ? L"\tCtrl+C" : L"")).c_str());
    }
    AppendMenuW(m, MF_STRING, IDM_COPYALL, L"Copiar todos los hashes");
    if (!it->text) AppendMenuW(m, MF_STRING, IDM_COPYLINE, L"Copiar l\u00ednea \u00abhash *archivo\u00bb (SHA-256)");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    if (sel.size() == 2 && !sel[0]->text && !sel[1]->text) AppendMenuW(m, MF_STRING, IDM_COMPARE2, L"Comparar estos 2 archivos");
    if (!it->text && !it->hash[A_SHA256].empty()) AppendMenuW(m, MF_STRING, IDM_VT, L"Buscar en VirusTotal (por SHA-256)");
    if (!it->text) AppendMenuW(m, MF_STRING, IDM_OPENLOC, L"Abrir ubicaci\u00f3n");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_RECALC, L"Recalcular\tF5");
    AppendMenuW(m, MF_STRING, IDM_REMOVE, L"Quitar de la lista\tSupr");
    AppendMenuW(m, MF_STRING, IDM_SELALL, L"Seleccionar todo\tCtrl+A");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    if (cmd >= IDM_COPY0 && cmd < IDM_COPY0 + NALG) CopySelected(cmd - IDM_COPY0);
    else if (cmd == IDM_COPYALL) {
        std::wstring o;
        std::lock_guard<std::mutex> l(g_itemsMx);
        for (Item* x : sel) {
            o += (x->text ? L"Texto: " + g_textVal : x->path) + L"\r\n";
            for (int a = 0; a < NALG; ++a) if (!x->hash[a].empty()) { std::wstring lab = Fmt(L"%-9s", kAlgName[a]); o += lab + L"  " + Show(x->hash[a]) + L"\r\n"; }
            o += L"\r\n";
        }
        CopyToClipboard(o);
        g_msg = L"Copiado";
    } else if (cmd == IDM_COPYLINE) {
        std::wstring o;
        std::lock_guard<std::mutex> l(g_itemsMx);
        for (Item* x : sel) if (!x->text && !x->hash[A_SHA256].empty()) o += Show(x->hash[A_SHA256]) + L" *" + x->name + L"\r\n";
        CopyToClipboard(o);
    } else if (cmd == IDM_COMPARE2) CompareTwo(sel[0], sel[1]);
    else if (cmd == IDM_VT) ShellExecuteW(g_hWnd, L"open", (L"https://www.virustotal.com/gui/file/" + it->hash[A_SHA256]).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else if (cmd == IDM_OPENLOC) OpenInExplorer(it->path);
    else if (cmd == IDM_RECALC) RecalcSelected();
    else if (cmd == IDM_REMOVE) RemoveSelected();
    else if (cmd == IDM_SELALL) ListView_SetItemState(g_hList, -1, LVIS_SELECTED, LVIS_SELECTED);
    UpdateStatus();
}

static void ShowHelp() {
    MessageBoxW(g_hWnd,
        L"ALGORITMOS\n"
        L"  CRC32      r\u00e1pido, detecta errores de copia (ZIP, SFV). No es seguro.\n"
        L"  MD5        el m\u00e1s visto en descargas viejas. Roto para seguridad.\n"
        L"  SHA-1      Git, torrents, certificados viejos. Roto (colisiones).\n"
        L"  SHA-256    el est\u00e1ndar actual: ISOs, VirusTotal, Bitcoin.\n"
        L"  SHA-384/512  la familia SHA-2 m\u00e1s larga.\n"
        L"  SHA3-256   el est\u00e1ndar m\u00e1s nuevo (Keccak).\n"
        L"  NTLM       hash de contrase\u00f1as de Windows (solo texto).\n\n"
        L"VERIFICAR UNA DESCARGA\n"
        L"  1) Arrastra el archivo.  2) Pega el hash de la web en \u00abComparar con\u00bb.\n"
        L"  Verde = coincide (archivo intacto). Rojo = no coincide.\n"
        L"  O abre su .sha256 / .md5 / SHA256SUMS / .sfv con \u00abVerificar...\u00bb\n"
        L"  (o arrastra ese archivo solo).\n\n"
        L"TECLAS\n"
        L"  Ctrl+O agregar   Ctrl+V pegar archivos copiados o un hash\n"
        L"  Ctrl+C copiar hash   Ctrl+S guardar   Supr quitar   F5 recalcular\n"
        L"  Ctrl+A seleccionar todo   Esc detener\n\n"
        L"Con 2 archivos seleccionados: clic derecho \u2192 Comparar.",
        L"Hasheador \u2014 ayuda", MB_ICONINFORMATION);
}

// ---------------------------------------------------------------------
//  Ventana
// ---------------------------------------------------------------------
static void UpdateStatus() {
    Totals t = GetTotals();
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    set(0, Num(t.files) + L" archivos");
    set(1, t.pend ? Fmt(L"Calculando... %s en cola", Num(t.pend).c_str()) : L"Listo");
    set(2, g_speed > 0 ? FormatRate(g_speed) : L"");
    set(3, g_msg);
    set(4, kCredit);
    EnableWindow(g_hStop, t.pend > 0);
}

static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom, pad = S(10), bh = S(30), gap = S(8);
    int x = pad, y = pad;
    struct { HWND h; int w; } row1[] = { { g_hAddFiles, 150 }, { g_hAddDir, 150 }, { g_hVerify, 200 }, { g_hSave, 160 }, { g_hStop, 100 }, { g_hClear, 90 } };
    for (auto& b : row1) { MoveWindow(b.h, x, y, S(b.w), bh, TRUE); x += S(b.w) + gap; }
    MoveWindow(g_hHelp, W - pad - S(34), y, S(34), bh, TRUE);
    MoveWindow(g_hSendTo, W - pad - S(34) - gap - S(190), y, S(190), bh, TRUE);
    y += bh + gap;
    x = pad;
    static const int aw[NALG] = { 74, 64, 70, 84, 84, 84, 96, 120 };
    for (int a = 0; a < NALG; ++a) { MoveWindow(g_hAlg[a], x, y, S(aw[a]), S(26), TRUE); x += S(aw[a]) + S(4); }
    MoveWindow(g_hUpper, x + S(16), y, S(120), S(26), TRUE);
    y += S(26) + gap;
    int lw1 = S(50), lw2 = S(110), half = (W - 2 * pad - lw1 - lw2 - 3 * gap) / 2;
    MoveWindow(g_hLblText, pad, y + S(5), lw1, S(22), TRUE);
    MoveWindow(g_hText, pad + lw1, y, half, S(30), TRUE);
    MoveWindow(g_hLblCmp, pad + lw1 + half + 2 * gap, y + S(5), lw2, S(22), TRUE);
    MoveWindow(g_hCompare, pad + lw1 + half + 2 * gap + lw2, y, W - pad - (pad + lw1 + half + 2 * gap + lw2), S(30), TRUE);
    y += S(30) + gap;
    int dashH = S(100);
    MoveWindow(g_hDash, pad, y, W - 2 * pad, dashH, TRUE);
    y += dashH + gap;
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int stH = sr.bottom - sr.top, detH = S(170);
    int listH = std::max(S(120), H - stH - S(6) - y - detH - S(6));
    MoveWindow(g_hList, pad, y, W - 2 * pad, listH, TRUE);
    MoveWindow(g_hDetail, pad, y + listH + S(6), W - 2 * pad, detH, TRUE);
    int parts[5];
    parts[0] = S(130);
    parts[1] = parts[0] + S(220);
    parts[2] = parts[1] + S(120);
    parts[3] = std::max(parts[2] + S(100), W - S(240));
    parts[4] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 5, (LPARAM)parts);
}

static void CreateControls() {
    g_hAddFiles = MakeChild(L"BUTTON", L"+ Agregar archivos...", BS_PUSHBUTTON | WS_TABSTOP, IDC_ADDFILES);
    g_hAddDir = MakeChild(L"BUTTON", L"+ Agregar carpeta...", BS_PUSHBUTTON | WS_TABSTOP, IDC_ADDDIR);
    g_hVerify = MakeChild(L"BUTTON", L"\u2714 Verificar .sha256 / .md5...", BS_PUSHBUTTON | WS_TABSTOP, IDC_VERIFY);
    g_hSave = MakeChild(L"BUTTON", L"Guardar hashes...", BS_PUSHBUTTON | WS_TABSTOP, IDC_SAVE);
    g_hStop = MakeChild(L"BUTTON", L"\u25A0 Detener", BS_PUSHBUTTON | WS_TABSTOP, IDC_STOP);
    g_hClear = MakeChild(L"BUTTON", L"Limpiar", BS_PUSHBUTTON | WS_TABSTOP, IDC_CLEAR);
    g_hSendTo = MakeChild(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP, IDC_SENDTO);
    UpdateSendToButton();
    g_hHelp = MakeChild(L"BUTTON", L"?", BS_PUSHBUTTON | WS_TABSTOP, IDC_HELPBTN);
    for (int a = 0; a < NALG; ++a) {
        g_hAlg[a] = MakeChild(L"BUTTON", a == A_NTLM ? L"NTLM (texto)" : kAlgName[a], BS_AUTOCHECKBOX | WS_TABSTOP, IDC_ALG0 + a);
        SendMessageW(g_hAlg[a], BM_SETCHECK, (g_mask & (1u << a)) ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    g_hUpper = MakeChild(L"BUTTON", L"MAY\u00daSCULAS", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_UPPER);
    SendMessageW(g_hUpper, BM_SETCHECK, g_upper ? BST_CHECKED : BST_UNCHECKED, 0);
    g_hLblText = MakeChild(L"STATIC", L"Texto:", SS_LEFT, IDC_LBLTEXT);
    g_hText = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_TEXT, WS_EX_CLIENTEDGE);
    SendMessageW(g_hText, EM_SETCUEBANNER, TRUE, (LPARAM)L"escribe un texto o contrase\u00f1a para ver sus hashes al instante");
    SendMessageW(g_hText, EM_SETLIMITTEXT, 1 << 20, 0);
    g_hLblCmp = MakeChild(L"STATIC", L"Comparar con:", SS_LEFT, IDC_LBLCMP);
    g_hCompare = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_COMPARE, WS_EX_CLIENTEDGE);
    SendMessageW(g_hCompare, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
    SendMessageW(g_hCompare, EM_SETCUEBANNER, TRUE, (LPARAM)L"pega aqu\u00ed el hash de la p\u00e1gina de descarga");

    g_hDash = CreateWindowExW(0, L"HasheadorDash", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_DASH, g_hInst, nullptr);
    g_hList = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LIST);
    ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    SendMessageW(g_hList, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    SetListLogo(g_hList, K_PANEL, 0, 0);
    SetupColumns();
    g_hDetail = MakeChild(L"EDIT", L"", WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP, IDC_DETAIL, WS_EX_CLIENTEDGE);
    SendMessageW(g_hDetail, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    UpdateDetail();
}

static void OnCommand(int id, int code) {
    if (id >= IDC_ALG0 && id < IDC_ALG0 + NALG) { if (code == BN_CLICKED) OnAlgToggle(id - IDC_ALG0); UpdateStatus(); return; }
    switch (id) {
    case IDC_ADDFILES: PickFiles(); break;
    case IDC_ADDDIR: PickFolder(); break;
    case IDC_VERIFY: PickChecksum(); break;
    case IDC_SAVE: SaveHashes(); break;
    case IDC_STOP: CancelAll(); g_msg = L"Detenido"; InvalidateRect(g_hList, nullptr, FALSE); break;
    case IDC_CLEAR: ClearAll(); break;
    case IDC_SENDTO: ToggleSendTo(); break;
    case IDC_HELPBTN: ShowHelp(); break;
    case IDC_UPPER:
        if (code == BN_CLICKED) { g_upper = Checked(g_hUpper); SaveSettings(); InvalidateRect(g_hList, nullptr, FALSE); UpdateDetail(); }
        break;
    case IDC_TEXT: if (code == EN_CHANGE) OnTextChanged(); break;
    case IDC_COMPARE: if (code == EN_CHANGE) OnCompareChanged(); break;
    }
    UpdateStatus();
}

static LRESULT OnNotify(NMHDR* nh) {
    if (nh->hwndFrom != g_hList) return 0;
    switch (nh->code) {
    case LVN_GETDISPINFOW: ListDispInfo((NMLVDISPINFOW*)nh); return 0;
    case NM_CUSTOMDRAW: return ListCustomDraw((NMLVCUSTOMDRAW*)nh);
    case NM_RCLICK: { POINT pt; GetCursorPos(&pt); ShowMenu(pt); return 0; }
    case NM_DBLCLK: { auto s = SelectedItems(); if (!s.empty() && !s[0]->text) OpenInExplorer(s[0]->path); return 0; }
    case LVN_ITEMCHANGED: case LVN_ODSTATECHANGED: UpdateDetail(); return 0;
    case LVN_ODFINDITEMW: return -1;
    }
    return 0;
}

static void PasteClipboard() {
    if (!OpenClipboard(g_hWnd)) return;
    std::vector<std::wstring> files;
    std::wstring text;
    if (HANDLE h = GetClipboardData(CF_HDROP)) {
        HDROP d = (HDROP)h;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            wchar_t p[MAX_PATH * 2];
            if (DragQueryFileW(d, i, p, MAX_PATH * 2)) files.push_back(p);
        }
    } else if (HANDLE t = GetClipboardData(CF_UNICODETEXT)) {
        if (auto* s = (const wchar_t*)GlobalLock(t)) { text = s; GlobalUnlock(t); }
    }
    CloseClipboard();
    if (!files.empty()) AddPaths(files);
    else if (!text.empty()) {
        std::wstring h = CleanHex(text);
        if (AlgsForLength(h.size())) SetWindowTextW(g_hCompare, h.c_str());
        else g_msg = L"El portapapeles no tiene archivos ni un hash";
    }
}

static bool PreTranslate(MSG& m) {
    if (m.message != WM_KEYDOWN) return false;
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    WPARAM k = m.wParam;
    wchar_t cls[16] = {};
    GetClassNameW(m.hwnd, cls, 16);
    bool inEdit = !lstrcmpiW(cls, L"Edit");
    if (ctrl && k == 'O') { PickFiles(); UpdateStatus(); return true; }
    if (ctrl && k == 'S') { SaveHashes(); UpdateStatus(); return true; }
    if (ctrl && k == 'A' && inEdit) { SendMessageW(m.hwnd, EM_SETSEL, 0, -1); return true; }
    if (inEdit && m.hwnd != g_hDetail) return false;
    if (ctrl && k == 'V') { PasteClipboard(); UpdateStatus(); return true; }
    if (m.hwnd == g_hList) {
        if (ctrl && k == 'C') { CopySelected(-1); UpdateStatus(); return true; }
        if (ctrl && k == 'A') { ListView_SetItemState(g_hList, -1, LVIS_SELECTED, LVIS_SELECTED); return true; }
        if (k == VK_DELETE) { RemoveSelected(); UpdateStatus(); return true; }
    }
    if (k == VK_F5) { RecalcSelected(); UpdateStatus(); return true; }
    if (k == VK_ESCAPE) { CancelAll(); g_msg = L"Detenido"; UpdateStatus(); return true; }
    return false;
}

static void OnScanned(std::vector<std::pair<std::wstring, uint64_t>>* v) {
    g_scanning--;
    // Primero los pequeños: se ven resultados enseguida
    std::stable_sort(v->begin(), v->end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    for (auto& f : *v) AddFile(f.first, f.second);
    g_msg = Fmt(L"%s archivos agregados", Num(v->size()).c_str());
    delete v;
    RebuildView();
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        DragAcceptFiles(h, TRUE);
        SetTimer(h, TIMER_UI, 250, nullptr);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(1060);
        mm->ptMinTrackSize.y = S(620);
        return 0;
    }
    case WM_TIMER: {
        static int tick = 0;
        if (++tick % 4 == 0) {
            uint64_t b = g_bytesDone;
            g_speed = (double)(b - std::min(b, g_lastBytes));
            g_lastBytes = b;
            g_hist.pop_front();
            g_hist.push_back(g_speed);
            UpdateStatus();
        }
        if (g_running > 0 || QueueCount()) InvalidateRect(g_hList, nullptr, FALSE);
        InvalidateRect(g_hDash, nullptr, FALSE);
        return 0;
    }
    case WM_APP_FILEDONE:
        InvalidateRect(g_hList, nullptr, FALSE);
        if (g_detailItem && g_detailItem->id == (int)wp) UpdateDetail();
        return 0;
    case WM_APP_SCANNED: OnScanned((std::vector<std::pair<std::wstring, uint64_t>>*)lp); UpdateStatus(); return 0;
    case WM_DROPFILES: {
        HDROP d = (HDROP)wp;
        std::vector<std::wstring> files;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; ++i) {
            wchar_t p[MAX_PATH * 2];
            if (DragQueryFileW(d, i, p, MAX_PATH * 2)) files.push_back(p);
        }
        DragFinish(d);
        AddPaths(files);
        UpdateStatus();
        return 0;
    }
    case WM_COPYDATA: {   // otra instancia (menú "Enviar a") nos pasa sus archivos
        auto* cds = (COPYDATASTRUCT*)lp;
        if (cds->dwData != 0x48415348) return FALSE;
        std::wstring all((const wchar_t*)cds->lpData, cds->cbData / sizeof(wchar_t));
        std::vector<std::wstring> files;
        for (auto& l : SplitLines(all)) if (!l.empty()) files.push_back(l);
        AddPaths(files);
        if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
        SetForegroundWindow(h);
        UpdateStatus();
        return TRUE;
    }
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_hDetail) {
            SetTextColor((HDC)wp, K_TEXT);
            SetBkColor((HDC)wp, K_INPUT);
            return (LRESULT)g_kInput;
        }
        return DarkCtlColor(msg, wp, lp);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY: return OnNotify((NMHDR*)lp);
    case WM_COMMAND: OnCommand(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_DESTROY:
        CancelAll();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Modo prueba:  Hasheador.exe /selftest informe.txt archivo1 archivo2 ...
//  Escribe todos los hashes (para compararlos con Python/Get-FileHash),
//  vectores de texto conocidos y la velocidad.
// ---------------------------------------------------------------------
static void SelfTest(int argc, LPWSTR* argv) {
    std::wstring o;
    for (const wchar_t* t : { L"", L"abc", L"password" })
        for (int a = 0; a < NALG; ++a) o += Fmt(L"texto[%s] %s %s\r\n", t, kAlgName[a], HashText(a, t).c_str());
    for (int i = 3; i < argc; ++i) {
        std::wstring out[NALG], err;
        ULONGLONG t0 = GetTickCount64();
        bool ok = HashFileAlgs(argv[i], kFileAlgs, out, err, nullptr, g_cancelGen);
        double s = (GetTickCount64() - t0) / 1000.0;
        WIN32_FILE_ATTRIBUTE_DATA fa = {};
        GetFileAttributesExW(argv[i], GetFileExInfoStandard, &fa);
        uint64_t sz = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
        o += Fmt(L"archivo %s  ok=%d  %llu bytes  %.2f s  %s\r\n", argv[i], ok ? 1 : 0, (unsigned long long)sz, s, s > 0 ? FormatRate(sz / s).c_str() : L"");
        for (int a = 0; a < A_NTLM; ++a) o += Fmt(L"  %s %s\r\n", kAlgName[a], out[a].c_str());
        if (!ok) o += L"  error: " + err + L"\r\n";
        if (sz >= kBigFile) {   // velocidad de cada algoritmo solo
            for (int a = 0; a < A_NTLM; ++a) {
                std::wstring o1[NALG], e1;
                ULONGLONG t1 = GetTickCount64();
                HashFileAlgs(argv[i], 1u << a, o1, e1, nullptr, g_cancelGen);
                double s1 = std::max(0.001, (GetTickCount64() - t1) / 1000.0);
                o += Fmt(L"  velocidad %-9s %s\r\n", kAlgName[a], FormatRate(sz / s1).c_str());
            }
        }
    }
    std::string u = WToUtf8(o);
    HANDLE f = CreateFileW(argv[2], GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    HashInit();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 3 && EqualsI(argv[1], L"/selftest")) { SelfTest(argc, argv); ExitProcess(0); }
    std::vector<std::wstring> startFiles;
    for (int i = 1; argv && i < argc; ++i) startFiles.push_back(argv[i]);
    // Si ya hay un Hasheador abierto, le pasa los archivos (menú "Enviar a")
    if (!startFiles.empty()) {
        if (HWND other = FindWindowW(L"HasheadorMain", nullptr)) {
            std::wstring all;
            for (auto& f : startFiles) {
                wchar_t full[MAX_PATH * 4];
                all += (GetFullPathNameW(f.c_str(), MAX_PATH * 4, full, nullptr) ? std::wstring(full) : f) + L"\n";
            }
            COPYDATASTRUCT cds = { 0x48415348, (DWORD)(all.size() * sizeof(wchar_t)), (void*)all.c_str() };
            DWORD_PTR r = 0;
            if (SendMessageTimeoutW(other, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_ABORTIFHUNG, 3000, &r) && r) ExitProcess(0);
        }
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);
    g_elevated = IsElevated();
    LoadSettings();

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
    g_hFontMono = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");

    DarkInit();
    LoadWallpaper();
    StartWorkers();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"HasheadorMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW dc = {};
    dc.cbSize = sizeof(dc);
    dc.hInstance = hInst;
    dc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    dc.lpfnWndProc = DashProc;
    dc.lpszClassName = L"HasheadorDash";
    RegisterClassExW(&dc);

    std::wstring title = L"Hasheador \u2014 hashes de archivos y texto   \u00B7   " + std::wstring(kCredit);
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1300), (int)(wa.right - wa.left)), ht = std::min(S(820), (int)(wa.bottom - wa.top));
    HWND hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    if (!startFiles.empty()) AddPaths(startFiles);
    if (argv) LocalFree(argv);
    UpdateStatus();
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
