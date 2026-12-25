// =====================================================================
//  EditorHex - Editor hexadecimal
//  Abre archivos de cualquier tamaño al instante, edita (sobrescribir o
//  insertar), deshacer/rehacer, busca texto/hex/UTF-16, inspector de
//  datos, cadenas, entropía y cabecera PE.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "documento.h"
#include <windowsx.h>
#include <cerrno>
#include <climits>

enum {
    IDC_OPEN = 100, IDC_NEW, IDC_SAVE, IDC_SAVEAS, IDC_UNDO, IDC_REDO, IDC_LBLCOLS, IDC_COLS, IDC_MODE, IDC_HELPBTN,
    IDC_LBLFIND, IDC_FIND, IDC_FINDTYPE, IDC_ICASE, IDC_PREV, IDC_NEXT, IDC_COUNT, IDC_LBLGOTO, IDC_GOTO, IDC_GO,
    IDC_DASH, IDC_VIEW, IDC_TABS, IDC_BE, IDC_INSP, IDC_STRFILTER, IDC_STRMIN, IDC_STREXTRACT, IDC_STRLIST, IDC_INFO, IDC_STATUS
};
enum {
    IDM_COPY = 300, IDM_COPYHEX, IDM_COPYC, IDM_COPYPY, IDM_COPYB64, IDM_COPYTEXT, IDM_COPYOFF, IDM_PASTE, IDM_PASTEOVR,
    IDM_CUT, IDM_DELETE, IDM_SELALL, IDM_FILL, IDM_INSERT, IDM_EXPORT, IDM_HASH, IDM_SEARCHSEL, IDM_SELECTRANGE
};
enum { TIMER_UI = 1, TIMER_ENT = 2 };

static HWND g_hOpen, g_hNew, g_hSave, g_hSaveAs, g_hUndo, g_hRedo, g_hLblCols, g_hCols, g_hMode, g_hHelp;
static HWND g_hLblFind, g_hFind, g_hFindType, g_hICase, g_hPrev, g_hNext, g_hCount, g_hLblGoto, g_hGoto, g_hGo;
static HWND g_hDash, g_hView, g_hTabs, g_hBE, g_hInsp, g_hStrFilter, g_hStrMin, g_hStrExtract, g_hStrList, g_hInfo, g_hStatus;
static HFONT g_hFontBig, g_hHex, g_hHexB;
static int g_cw = 8, g_ch = 16, g_fontPx = 16;

static Doc g_doc;
static Task g_tSearch, g_tStrings, g_tEnt;
static int g_genSearch = 0, g_genStrings = 0, g_genEnt = 0;

// Estado de la vista
static int g_bprSetting = 16, g_bpr = 16;      // 0 = automático
static uint64_t g_top = 0, g_caret = 0, g_anchor = 0, g_dragByte = 0;
static int g_nib = 0, g_pane = 0;              // pane 0 = hex, 1 = texto
static bool g_insert = false, g_drag = false, g_mapDrag = false, g_be = false;
static uint64_t g_textRun = 0, g_textRunEnd = UINT64_MAX;
static Pat g_pat;
static bool g_patOn = false;
static std::vector<float> g_ent;
static std::vector<uint8_t> g_entZero;
static double g_entTotal = -1, g_entZeroFrac = 0;
static bool g_entDirty = false;
static std::wstring g_type, g_msg;
static std::vector<InfoRow> g_info;
static std::vector<StrHit> g_strs;
static std::vector<uint32_t> g_strView;
static bool g_strDone = false, g_strCapped = false;
static std::wstring g_strFilter;
static RECT g_entGraphRc = {};
static double g_selEnt = -1;
static uint64_t g_selEntKey0 = UINT64_MAX, g_selEntKey1 = 0;
static int g_selEntId = -1;
static bool g_modal = false;
static UINT g_cfBytes = 0;

static const wchar_t* kRegKey = L"Software\\tio.sistemas\\EditorHex";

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
static std::wstring Num(uint64_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, L".");
    return s;
}
static std::wstring Hex64(uint64_t v) { return Fmt(L"0x%llX", (unsigned long long)v); }
static uint64_t Size() { return g_doc.Size(); }
static bool HasSel() { return g_anchor != g_caret; }
static uint64_t SelStart() { return std::min(g_anchor, g_caret); }
static uint64_t SelEnd() { return std::max(g_anchor, g_caret); }
static uint64_t SelLen() { return SelEnd() - SelStart(); }
static uint64_t InspPos() { return HasSel() ? SelStart() : g_caret; }

static void SaveSettings() {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    DWORD a = (DWORD)g_bprSetting, b = (DWORD)g_fontPx, c = g_be ? 1 : 0;
    RegSetValueExW(k, L"Columnas", 0, REG_DWORD, (BYTE*)&a, 4);
    RegSetValueExW(k, L"Letra", 0, REG_DWORD, (BYTE*)&b, 4);
    RegSetValueExW(k, L"BigEndian", 0, REG_DWORD, (BYTE*)&c, 4);
    RegCloseKey(k);
}
static void LoadSettings() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    DWORD v = 0, sz = 4;
    if (RegQueryValueExW(k, L"Columnas", nullptr, nullptr, (BYTE*)&v, &sz) == ERROR_SUCCESS && (v == 0 || v == 8 || v == 16 || v == 24 || v == 32)) g_bprSetting = (int)v;
    sz = 4;
    if (RegQueryValueExW(k, L"Letra", nullptr, nullptr, (BYTE*)&v, &sz) == ERROR_SUCCESS && v >= 10 && v <= 32) g_fontPx = (int)v;
    sz = 4;
    if (RegQueryValueExW(k, L"BigEndian", nullptr, nullptr, (BYTE*)&v, &sz) == ERROR_SUCCESS) g_be = v != 0;
    RegCloseKey(k);
}

// Bytes desde texto hex: "4D 5A 90", "4d5a90", "0x4D,0x5A", "\x4d"; ?? = comodín
static bool ParseHex(const std::wstring& s, std::vector<uint8_t>& out, std::vector<uint8_t>* mask = nullptr) {
    out.clear();
    if (mask) mask->clear();
    std::wstring t;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];
        if (c == L'0' && i + 1 < s.size() && (s[i + 1] == L'x' || s[i + 1] == L'X')) { ++i; continue; }
        if (c == L'\\' && i + 1 < s.size() && (s[i + 1] == L'x' || s[i + 1] == L'X')) { ++i; continue; }
        if (c == L' ' || c == L',' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'-' || c == L':' || c == L'{' || c == L'}' || c == L';') {
            if (t.size() % 2) t.insert(t.end() - 1, L'0');   // "A" suelto -> "0A"
            continue;
        }
        if (iswxdigit(c) || (mask && c == L'?')) t += c;
        else return false;
    }
    if (t.size() % 2) t.insert(t.end() - 1, L'0');
    for (size_t i = 0; i + 1 < t.size(); i += 2) {
        if (t[i] == L'?' || t[i + 1] == L'?') {
            if (!mask) return false;
            out.push_back(0);
            mask->push_back(0);
            continue;
        }
        out.push_back((uint8_t)wcstoul(t.substr(i, 2).c_str(), nullptr, 16));
        if (mask) mask->push_back(0xFF);
    }
    return !out.empty();
}

static std::wstring Base64(const std::vector<uint8_t>& d) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::wstring r;
    size_t i = 0;
    for (; i + 2 < d.size(); i += 3) {
        uint32_t v = (d[i] << 16) | (d[i + 1] << 8) | d[i + 2];
        r += t[v >> 18]; r += t[(v >> 12) & 63]; r += t[(v >> 6) & 63]; r += t[v & 63];
    }
    if (d.size() - i == 1) { uint32_t v = d[i] << 16; r += t[v >> 18]; r += t[(v >> 12) & 63]; r += L"=="; }
    else if (d.size() - i == 2) { uint32_t v = (d[i] << 16) | (d[i + 1] << 8); r += t[v >> 18]; r += t[(v >> 12) & 63]; r += t[(v >> 6) & 63]; r += L'='; }
    return r;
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
static void FillSolid(HDC dc, const RECT& r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}
static void Frame(HDC dc, const RECT& r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FrameRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}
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
    FillAlpha(dc, r, RGB(10, 12, 18), 210);
    Frame(dc, r, RGB(52, 60, 78));
    FillSolid(dc, { r.left, r.top, r.left + S(3), r.bottom }, tcol);
    TextAt(dc, r.left + S(12), r.top + S(6), title, tcol, g_hFontBold);
    return { r.left + S(12), r.top + S(6) + FontH(dc, g_hFontBold) + S(1), r.right - S(10), r.bottom - S(5) };
}
static LRESULT BufferedPaint(HWND h, void (*paint)(HDC, int, int)) {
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

static COLORREF Mix(COLORREF a, COLORREF b, double t) {
    t = std::max(0.0, std::min(1.0, t));
    return RGB((int)(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t), (int)(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t),
               (int)(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t));
}
static COLORREF EntColor(double e, bool zero) {
    if (zero) return RGB(34, 38, 48);
    if (e < 3) return Mix(RGB(40, 60, 140), RGB(60, 110, 230), e / 3);
    if (e < 5) return Mix(RGB(60, 110, 230), RGB(60, 200, 120), (e - 3) / 2);
    if (e < 7) return Mix(RGB(60, 200, 120), RGB(245, 205, 60), (e - 5) / 2);
    return Mix(RGB(245, 205, 60), RGB(255, 60, 60), (e - 7));
}

// ---------------------------------------------------------------------
//  Vista hexadecimal
// ---------------------------------------------------------------------
static wchar_t kHexTxt[256][2];
static wchar_t kChr[256];
static COLORREF kCol[256];
static const COLORREF C_SEL = RGB(84, 50, 130), C_MATCH = RGB(16, 92, 64), C_MOD = RGB(72, 50, 8), C_ROW = RGB(30, 35, 48);

static void InitTables() {
    for (int b = 0; b < 256; ++b) {
        kHexTxt[b][0] = L"0123456789ABCDEF"[b >> 4];
        kHexTxt[b][1] = L"0123456789ABCDEF"[b & 15];
        if (b >= 0x20 && b < 0x7F) kChr[b] = (wchar_t)b;
        else if (b >= 0xA0) { char c = (char)b; wchar_t w = L'.'; MultiByteToWideChar(1252, 0, &c, 1, &w, 1); kChr[b] = w; }
        else kChr[b] = L'\u00B7';
        kCol[b] = b == 0 ? RGB(82, 90, 104) : b == 0xFF ? K_ORANGE : (b == 9 || b == 10 || b == 13) ? K_CYAN : b == 0x20 ? K_TEXT2
                : b < 0x20 || b == 0x7F ? K_BLUE : b < 0x80 ? K_TEXT : K_MAGENTA;
    }
}

struct Geo {
    int W, H, hdr, xOff, digits, xHex, xAsc, ascEnd, mapX, mapW, rows;
    int HexX(int i) const { return xHex + i * 3 * g_cw + (i / 8) * g_cw; }
    int AscX(int i) const { return xAsc + i * g_cw; }
};
static int HexWidth(int b) { return b * 3 * g_cw + ((b - 1) / 8) * g_cw - g_cw; }

static Geo GetGeo() {
    Geo g;
    RECT rc;
    GetClientRect(g_hView, &rc);
    g.W = rc.right;
    g.H = rc.bottom;
    g.mapW = S(16);
    g.mapX = g.W - g.mapW;
    g.digits = Size() > 0xFFFFFFFFull ? 12 : 8;
    g.xOff = S(10);
    g.xHex = g.xOff + (g.digits + 2) * g_cw;
    if (g_bprSetting == 0) {
        int b = 8;
        for (int t = 8; t <= 64; t += 8)
            if (g.xHex + HexWidth(t) + 3 * g_cw + t * g_cw + g.mapW + S(10) <= g.W) b = t;
        if (b != g_bpr) { uint64_t first = g_top * g_bpr; g_bpr = b; g_top = first / g_bpr; }
    } else if (g_bpr != g_bprSetting) { uint64_t first = g_top * g_bpr; g_bpr = g_bprSetting; g_top = first / g_bpr; }
    g.xAsc = g.xHex + HexWidth(g_bpr) + 3 * g_cw;
    g.ascEnd = g.xAsc + g_bpr * g_cw;
    g.hdr = g_ch + S(10);
    g.rows = std::max(1, (g.H - g.hdr) / g_ch);
    return g;
}
static uint64_t TotalRows() { return Size() / g_bpr + 1; }
static uint64_t MaxTop(const Geo& g) { uint64_t t = TotalRows(); return t > (uint64_t)g.rows ? t - g.rows : 0; }

static const uint64_t kScrollScale = 1000000000ULL;
static void UpdateScroll() {
    Geo g = GetGeo();
    uint64_t mt = MaxTop(g);
    if (g_top > mt) g_top = mt;
    SCROLLINFO si = { sizeof(si) };
    si.fMask = SIF_ALL | SIF_DISABLENOSCROLL;
    si.nMin = 0;
    if (mt + g.rows < 0x7FFF0000ULL) {
        si.nMax = (int)(TotalRows() - 1);
        si.nPage = (UINT)g.rows;
        si.nPos = (int)g_top;
    } else {
        si.nMax = (int)(kScrollScale + g.rows - 1);
        si.nPage = (UINT)g.rows;
        si.nPos = (int)(g_top * (double)kScrollScale / (double)mt);
    }
    SetScrollInfo(g_hView, SB_VERT, &si, TRUE);
}

static void UpdateAll();

static void EnsureVisible(uint64_t pos) {
    Geo g = GetGeo();
    uint64_t row = pos / g_bpr;
    if (row < g_top) g_top = row;
    else if (row >= g_top + g.rows) g_top = row - g.rows + 1;
}
static void CenterOn(uint64_t pos) {
    Geo g = GetGeo();
    uint64_t row = pos / g_bpr;
    g_top = row > (uint64_t)g.rows / 3 ? row - g.rows / 3 : 0;
    if (g_top > MaxTop(g)) g_top = MaxTop(g);
}

static void SetCaret(uint64_t pos, bool extend, bool keepNib = false) {
    pos = std::min(pos, Size());
    g_caret = pos;
    if (!extend) g_anchor = pos;
    if (!keepNib) g_nib = 0;
    EnsureVisible(pos);
    UpdateAll();
}
static void SelectRange(uint64_t a, uint64_t len, bool center = true) {
    a = std::min(a, Size());
    len = std::min(len, Size() - a);
    g_anchor = a;
    g_caret = a + len;
    g_nib = 0;
    if (center) CenterOn(a); else EnsureVisible(a);
    UpdateAll();
}

static void PaintView(HDC dc, int W, int H) {
    Geo g = GetGeo();
    HBITMAP wb = WallFor(dc, W, H);
    if (wb) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, wb);
        BitBlt(dc, 0, 0, W, H, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
        FillAlpha(dc, { 0, 0, W, H }, RGB(8, 10, 14), 196);
    } else FillSolid(dc, { 0, 0, W, H }, K_PANEL);
    uint64_t size = Size();
    int cw = g_cw, ch = g_ch, bpr = g_bpr;
    bool focus = GetFocus() == g_hView;
    uint64_t caretCol = g_caret % bpr;

    // Encabezado
    FillAlpha(dc, { 0, 0, g.mapX, g.hdr - S(4) }, RGB(16, 19, 26), 230);
    FillSolid(dc, { 0, g.hdr - S(4), g.mapX, g.hdr - S(3) }, K_BORDER);
    int hy = (g.hdr - S(4) - ch) / 2;
    TextAt(dc, g.xOff, hy, L"Offset", K_DIM, g_hHex);
    SelectObject(dc, g_hHex);
    for (int i = 0; i < bpr; ++i) {
        SetTextColor(dc, (uint64_t)i == caretCol ? K_YELLOW : K_DIM);
        wchar_t t[3] = { L"0123456789ABCDEF"[(i >> 4) & 15], L"0123456789ABCDEF"[i & 15], 0 };
        ExtTextOutW(dc, g.HexX(i), hy, 0, nullptr, t, 2, nullptr);
        ExtTextOutW(dc, g.AscX(i), hy, 0, nullptr, t + 1, 1, nullptr);
    }

    // Datos visibles
    uint64_t first = g_top * bpr;
    size_t want = (size_t)g.rows * bpr;
    std::vector<uint8_t> buf(want), mod(want), hit(want, 0);
    Reader R = g_doc.R();
    size_t got = R.Read(first, buf.data(), want, mod.data());
    if (g_patOn && g_pat.Len() && g_pat.Len() <= 4096) {
        size_t L = g_pat.Len();
        uint64_t s0 = first >= L - 1 ? first - (L - 1) : 0;
        size_t pre = (size_t)(first - s0);
        std::vector<uint8_t> tmp(pre + got + L);
        size_t n2 = R.Read(s0, tmp.data(), tmp.size());
        size_t i = 0;
        while ((i = FindFwd(tmp.data(), n2, g_pat, i)) != NPOS) {
            for (size_t k = 0; k < L; ++k) {
                int64_t idx = (int64_t)(i + k) - (int64_t)pre;
                if (idx >= 0 && (size_t)idx < got) hit[(size_t)idx] = 1;
            }
            ++i;
        }
    }
    uint64_t s0 = SelStart(), s1 = SelEnd();
    for (int r = 0; r < g.rows; ++r) {
        uint64_t rowPos = first + (uint64_t)r * bpr;
        if (rowPos > size || (rowPos == size && size % bpr && r > 0)) break;
        int y = g.hdr + r * ch;
        bool caretRow = g_caret / bpr == g_top + r;
        if (caretRow) FillSolid(dc, { 0, y, g.mapX, y + ch }, C_ROW);
        SelectObject(dc, g_hHex);
        std::wstring off = Fmt(g.digits == 8 ? L"%08llX" : L"%012llX", (unsigned long long)rowPos);
        SetTextColor(dc, caretRow ? K_YELLOW : RGB(96, 128, 190));
        ExtTextOutW(dc, g.xOff, y, 0, nullptr, off.c_str(), (UINT)off.size(), nullptr);
        for (int c = 0; c < bpr; ++c) {
            size_t idx = (size_t)r * bpr + c;
            if (idx >= got) break;
            uint64_t pos = rowPos + c;
            uint8_t b = buf[idx];
            bool sel = pos >= s0 && pos < s1;
            COLORREF bg = sel ? C_SEL : hit[idx] ? C_MATCH : mod[idx] ? C_MOD : CLR_INVALID;
            if (bg != CLR_INVALID) {
                int x = g.HexX(c);
                bool nextSame = c + 1 < bpr && idx + 1 < got && ((pos + 1 >= s0 && pos + 1 < s1) == sel) && (sel || (hit[idx + 1] == hit[idx] && mod[idx + 1] == mod[idx]));
                int extra = nextSame ? (((c + 1) % 8 == 0) ? 2 * cw : cw) : 0;
                FillSolid(dc, { x - cw / 2, y, x + 2 * cw + (extra ? extra - cw / 2 : cw / 2), y + ch }, bg);
                FillSolid(dc, { g.AscX(c), y, g.AscX(c) + cw, y + ch }, bg);
            }
            SetTextColor(dc, sel ? RGB(255, 255, 255) : mod[idx] ? K_YELLOW : kCol[b]);
            ExtTextOutW(dc, g.HexX(c), y, 0, nullptr, kHexTxt[b], 2, nullptr);
            ExtTextOutW(dc, g.AscX(c), y, 0, nullptr, &kChr[b], 1, nullptr);
        }
    }
    // Separadores
    FillSolid(dc, { g.xHex - cw - 1, 0, g.xHex - cw, H }, RGB(40, 46, 58));
    FillSolid(dc, { g.xAsc - cw * 3 / 2, 0, g.xAsc - cw * 3 / 2 + 1, H }, RGB(40, 46, 58));

    // Cursor
    if (g_caret / bpr >= g_top && g_caret / bpr < g_top + g.rows) {
        int r = (int)(g_caret / bpr - g_top), c = (int)(g_caret % bpr), y = g.hdr + r * ch;
        int hx = g.HexX(c), ax = g.AscX(c);
        int cb = g_caret < size ? R.Byte(g_caret) : -1;
        COLORREF cc = focus ? K_ACCENT : RGB(120, 120, 140);
        if (g_pane == 0) {
            int nx = hx + g_nib * cw;
            if (g_insert) FillSolid(dc, { nx - 1, y, nx + std::max(2, S(2)) - 1, y + ch }, cc);
            else {
                FillSolid(dc, { nx, y, nx + cw, y + ch }, cc);
                if (cb >= 0) { SetTextColor(dc, RGB(255, 255, 255)); ExtTextOutW(dc, nx, y, 0, nullptr, &kHexTxt[cb][g_nib], 1, nullptr); }
            }
            Frame(dc, { ax - 1, y, ax + cw + 1, y + ch }, cc);
        } else {
            if (g_insert) FillSolid(dc, { ax - 1, y, ax + std::max(2, S(2)) - 1, y + ch }, cc);
            else {
                FillSolid(dc, { ax, y, ax + cw, y + ch }, cc);
                if (cb >= 0) { SetTextColor(dc, RGB(255, 255, 255)); ExtTextOutW(dc, ax, y, 0, nullptr, &kChr[cb], 1, nullptr); }
            }
            Frame(dc, { hx - 2, y, hx + 2 * cw + 2, y + ch }, cc);
        }
    }

    // Minimapa de entropía (clic para saltar)
    RECT map = { g.mapX, 0, W, H };
    FillSolid(dc, map, RGB(12, 14, 19));
    FillSolid(dc, { g.mapX, 0, g.mapX + 1, H }, K_BORDER);
    int mh = H - g.hdr;
    if (!g_ent.empty() && mh > 0) {
        int nb = (int)g_ent.size();
        for (int py = 0; py < mh; ++py) {
            int b0 = (int)((int64_t)py * nb / mh), b1 = std::max(b0 + 1, (int)((int64_t)(py + 1) * nb / mh));
            float e = 0;
            bool z = true;
            for (int b = b0; b < b1 && b < nb; ++b) { e = std::max(e, g_ent[b]); z = z && g_entZero[b]; }
            FillSolid(dc, { g.mapX + S(3), g.hdr + py, W - S(2), g.hdr + py + 1 }, EntColor(e, z));
        }
    }
    if (size) {
        int y0 = g.hdr + (int)(mh * ((double)first / size)), y1 = g.hdr + (int)(mh * std::min(1.0, (double)(first + want) / size));
        Frame(dc, { g.mapX + 1, y0, W, std::max(y0 + 3, y1) }, RGB(230, 235, 245));
        int yc = g.hdr + (int)(mh * ((double)g_caret / size));
        FillSolid(dc, { g.mapX + 1, yc, W, yc + 2 }, K_YELLOW);
    }
    TextIn(dc, { g.mapX, 0, W, g.hdr - S(4) }, L"E", K_DIM, g_hFontSmall, DT_CENTER);

    if (!size && !g_doc.Dirty() && g_doc.path.empty()) {
        RECT rc = { 0, g.hdr + ch * 2, g.mapX, g.hdr + ch * 2 + S(60) };
        HFONT big = CreateFontW(-S(22), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        TextIn(dc, rc, L"Arrastra un archivo aquí o pulsa Ctrl+O", K_TEXT, big, DT_CENTER);
        rc.top += S(34);
        rc.bottom += S(34);
        TextIn(dc, rc, L"o escribe directamente para crear uno nuevo  \u00b7  Ins cambia entre sobrescribir e insertar", K_TEXT2, g_hFont, DT_CENTER);
        DeleteObject(big);
    }
}

// Posición bajo el ratón
static bool HitTest(int x, int y, uint64_t& pos, int& pane, int& nib) {
    Geo g = GetGeo();
    if (y < g.hdr) y = g.hdr;
    uint64_t row = g_top + (uint64_t)((y - g.hdr) / g_ch);
    int col = -1;
    nib = 0;
    if (x >= g.xAsc - g_cw) { pane = 1; col = (x - g.xAsc) / g_cw; if (x < g.xAsc) col = 0; }
    else {
        pane = 0;
        col = 0;
        for (int i = 0; i < g_bpr; ++i) if (x >= g.HexX(i) - g_cw / 2) { col = i; nib = x >= g.HexX(i) + g_cw ? 1 : 0; }
    }
    col = std::max(0, std::min(g_bpr - 1, col));
    pos = std::min(row * g_bpr + col, Size());
    return true;
}

// ---------------------------------------------------------------------
//  Edición
// ---------------------------------------------------------------------
static void AfterEdit() {
    g_entDirty = true;
    SetTimer(g_hWnd, TIMER_ENT, 1500, nullptr);
    UpdateAll();
}

static void DeleteSel() {
    if (!HasSel()) return;
    uint64_t a = SelStart(), n = SelLen();
    g_doc.Splice(a, n, nullptr, 0, g_caret);
    g_caret = g_anchor = a;
    g_nib = 0;
    EnsureVisible(a);
    AfterEdit();
}

static void WriteBytes(const std::vector<uint8_t>& d, bool insert) {
    if (d.empty()) return;
    uint64_t at;
    if (HasSel() && insert) { at = SelStart(); g_doc.Splice(at, SelLen(), d.data(), d.size(), g_caret); }
    else {
        at = HasSel() ? SelStart() : g_caret;
        uint64_t del = insert ? 0 : std::min<uint64_t>(d.size(), Size() - at);
        g_doc.Splice(at, del, d.data(), d.size(), g_caret);
    }
    g_anchor = at;
    g_caret = at + d.size();
    g_nib = 0;
    EnsureVisible(g_caret);
    AfterEdit();
}

static void TypeHex(int v) {
    if (HasSel()) {
        if (g_insert) DeleteSel();
        else { g_caret = g_anchor = SelStart(); }
    }
    uint64_t pos = g_caret, size = Size();
    int64_t key = (int64_t)pos;
    if (g_insert && g_nib == 0) {
        uint8_t b = (uint8_t)(v << 4);
        g_doc.Splice(pos, 0, &b, 1, pos, key);
        g_nib = 1;
    } else if (pos >= size) {
        uint8_t b = (uint8_t)(v << 4);
        g_doc.Splice(pos, 0, &b, 1, pos, key);
        g_nib = 1;
    } else {
        uint8_t b = (uint8_t)g_doc.R().Byte(pos);
        b = g_nib == 0 ? (uint8_t)((b & 0x0F) | (v << 4)) : (uint8_t)((b & 0xF0) | v);
        g_doc.Splice(pos, 1, &b, 1, pos, key);
        if (g_nib == 0) g_nib = 1;
        else { g_nib = 0; g_caret++; }
    }
    g_anchor = g_caret;
    EnsureVisible(g_caret);
    AfterEdit();
}
// En modo insertar, el 2º nibble completa el byte recién insertado
static void TypeHexInsertSecond(int v) {
    uint64_t pos = g_caret;
    uint8_t b = (uint8_t)g_doc.R().Byte(pos);
    b = (uint8_t)((b & 0xF0) | v);
    g_doc.Splice(pos, 1, &b, 1, pos, (int64_t)pos);
    g_nib = 0;
    g_caret++;
    g_anchor = g_caret;
    EnsureVisible(g_caret);
    AfterEdit();
}

static void TypeChar(wchar_t ch) {
    uint8_t b;
    if (ch < 0x80) b = (uint8_t)ch;
    else {
        char c = 0;
        BOOL used = FALSE;
        if (!WideCharToMultiByte(1252, WC_NO_BEST_FIT_CHARS, &ch, 1, &c, 1, nullptr, &used) || used) { MessageBeep(MB_OK); return; }
        b = (uint8_t)c;
    }
    if (HasSel()) {
        if (g_insert) DeleteSel();
        else g_caret = g_anchor = SelStart();
    }
    uint64_t pos = g_caret;
    if (pos != g_textRunEnd) g_textRun++;
    int64_t key = (int64_t)((1ULL << 62) | g_textRun);
    g_doc.Splice(pos, (g_insert || pos >= Size()) ? 0 : 1, &b, 1, pos, key);
    g_caret = g_anchor = pos + 1;
    g_textRunEnd = g_caret;
    g_nib = 0;
    EnsureVisible(g_caret);
    AfterEdit();
}

static void DoUndo(bool redo) {
    uint64_t c = g_caret;
    if (redo ? g_doc.Redo(c) : g_doc.Undo(c)) {
        g_caret = g_anchor = c;
        g_nib = 0;
        g_textRunEnd = UINT64_MAX;
        EnsureVisible(c);
        AfterEdit();
    } else MessageBeep(MB_OK);
}

// ---------------------------------------------------------------------
//  Portapapeles
// ---------------------------------------------------------------------
static const uint64_t kMaxCopy = 32u << 20;
static bool SelBytes(std::vector<uint8_t>& d) {
    if (!HasSel()) { if (g_caret < Size()) { d.assign(1, (uint8_t)g_doc.R().Byte(g_caret)); return true; } return false; }
    if (SelLen() > kMaxCopy) { MessageBoxW(g_hWnd, L"La selección es muy grande para el portapapeles (máx. 32 MB).\nUsa clic derecho \u2192 Exportar selección.", L"EditorHex", MB_ICONINFORMATION); return false; }
    d.resize((size_t)SelLen());
    g_doc.R().Read(SelStart(), d.data(), d.size());
    return true;
}
static void CopyAs(int how) {
    std::vector<uint8_t> d;
    if (!SelBytes(d)) return;
    std::wstring s;
    s.reserve(d.size() * 3);
    switch (how) {
    case IDM_COPY: for (size_t i = 0; i < d.size(); ++i) { if (i) s += L' '; s += kHexTxt[d[i]][0]; s += kHexTxt[d[i]][1]; } break;
    case IDM_COPYHEX: for (uint8_t b : d) { s += kHexTxt[b][0]; s += kHexTxt[b][1]; } break;
    case IDM_COPYC:
        s = Fmt(L"unsigned char datos[%u] = {", (unsigned)d.size());
        for (size_t i = 0; i < d.size(); ++i) s += (i % 16 == 0 ? L"\r\n    " : L" ") + Fmt(L"0x%02X", d[i]) + (i + 1 < d.size() ? L"," : L"");
        s += L"\r\n};";
        break;
    case IDM_COPYPY: s = L"b\""; for (uint8_t b : d) s += Fmt(L"\\x%02x", b); s += L"\""; break;
    case IDM_COPYB64: s = Base64(d); break;
    case IDM_COPYTEXT: {
        std::string a(d.begin(), d.end());
        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, a.data(), (int)a.size(), nullptr, 0);
        UINT cp = n > 0 ? CP_UTF8 : 1252;
        n = MultiByteToWideChar(cp, 0, a.data(), (int)a.size(), nullptr, 0);
        s.resize(n);
        if (n) MultiByteToWideChar(cp, 0, a.data(), (int)a.size(), &s[0], n);
        for (auto& c : s) if (c == 0) c = L' ';
        break;
    }
    case IDM_COPYOFF: s = Fmt(L"%llX", (unsigned long long)InspPos()); break;
    }
    if (!OpenClipboard(g_hWnd)) return;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (h) { memcpy(GlobalLock(h), s.c_str(), (s.size() + 1) * sizeof(wchar_t)); GlobalUnlock(h); if (!SetClipboardData(CF_UNICODETEXT, h)) GlobalFree(h); }
    if (how != IDM_COPYOFF && g_cfBytes) {   // los bytes exactos, para pegarlos tal cual aquí
        HGLOBAL hb = GlobalAlloc(GMEM_MOVEABLE, d.size() + 8);
        if (hb) {
            uint8_t* p = (uint8_t*)GlobalLock(hb);
            uint64_t n = d.size();
            memcpy(p, &n, 8);
            memcpy(p + 8, d.data(), d.size());
            GlobalUnlock(hb);
            if (!SetClipboardData(g_cfBytes, hb)) GlobalFree(hb);
        }
    }
    CloseClipboard();
    g_msg = how == IDM_COPYOFF ? L"Offset copiado" : Fmt(L"Copiados %s bytes", Num(d.size()).c_str());
}

static void Paste(int mode) {   // 0 = según el modo, 1 = insertar, 2 = sobrescribir
    if (!OpenClipboard(g_hWnd)) return;
    std::vector<uint8_t> d;
    bool got = false;
    if (g_cfBytes)
        if (HANDLE h = GetClipboardData(g_cfBytes)) {
            const uint8_t* p = (const uint8_t*)GlobalLock(h);
            if (p) {
                uint64_t n;
                memcpy(&n, p, 8);
                if (n <= GlobalSize(h) - 8) { d.assign(p + 8, p + 8 + n); got = true; }
                GlobalUnlock(h);
            }
        }
    std::wstring text;
    if (!got)
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
            if (auto* s = (const wchar_t*)GlobalLock(h)) { text = s; GlobalUnlock(h); }
        }
    CloseClipboard();
    if (!got && !text.empty()) {
        if (g_pane == 0 && ParseHex(text, d)) got = true;
        else {
            std::string u = WToUtf8(text);
            d.assign(u.begin(), u.end());
            got = !d.empty();
            if (g_pane == 0) g_msg = L"El texto no era hex: se pegó como texto UTF-8";
        }
    }
    if (!got || d.empty()) { MessageBeep(MB_OK); return; }
    WriteBytes(d, mode == 1 || (mode == 0 && g_insert));
    if (g_msg.empty() || g_msg.find(L"UTF-8") == std::wstring::npos) g_msg = Fmt(L"Pegados %s bytes", Num(d.size()).c_str());
}

// ---------------------------------------------------------------------
//  Diálogo sencillo para pedir un valor
// ---------------------------------------------------------------------
static struct { HWND dlg, edit; bool done, ok; std::wstring val; } g_pr;
static LRESULT CALLBACK PromptProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_COMMAND:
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
    RECT r = { 0, 0, S(480), S(176) };
    AdjustWindowRectEx(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    RECT mr;
    GetWindowRect(g_hWnd, &mr);
    int w = r.right - r.left, h = r.bottom - r.top;
    HWND d = CreateWindowExW(WS_EX_DLGMODALFRAME, L"EHPrompt", title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU,
                             mr.left + (mr.right - mr.left - w) / 2, mr.top + (mr.bottom - mr.top - h) / 3, w, h, g_hWnd, nullptr, g_hInst, nullptr);
    auto mk = [&](const wchar_t* cls, const wchar_t* t, DWORD st, int x, int y, int cw, int chh, int id, DWORD ex = 0) {
        HWND c = CreateWindowExW(ex, cls, t, WS_CHILD | WS_VISIBLE | st, S(x), S(y), S(cw), S(chh), d, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        SendMessageW(c, WM_SETFONT, (WPARAM)g_hFont, TRUE);
        return c;
    };
    mk(L"STATIC", label.c_str(), SS_LEFT, 16, 12, 448, 58, 0);
    g_pr.edit = mk(L"EDIT", val.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, 16, 76, 448, 30, 1, WS_EX_CLIENTEDGE);
    mk(L"BUTTON", L"Aceptar", BS_DEFPUSHBUTTON | WS_TABSTOP, 252, 126, 100, 32, IDOK);
    mk(L"BUTTON", L"Cancelar", BS_PUSHBUTTON | WS_TABSTOP, 364, 126, 100, 32, IDCANCEL);
    DarkApply(d);
    g_pr.dlg = d;
    g_pr.done = g_pr.ok = false;
    ShowWindow(d, SW_SHOW);
    SetFocus(g_pr.edit);
    SendMessageW(g_pr.edit, EM_SETSEL, 0, -1);
    EnableWindow(g_hWnd, FALSE);
    MSG msg;
    while (!g_pr.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(d, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(g_hWnd, TRUE);
    DestroyWindow(d);
    SetForegroundWindow(g_hWnd);
    SetFocus(g_hView);
    if (g_pr.ok) val = g_pr.val;
    return g_pr.ok;
}

// Ejecuta fn en un hilo mostrando el progreso (Esc cancela) sin congelar la ventana
static bool RunWithProgress(const std::wstring& label, std::function<bool(std::atomic<double>&, std::atomic<bool>&)> fn) {
    std::atomic<double> prog{ 0 };
    std::atomic<bool> cancel{ false }, done{ false };
    bool ok = false;
    g_modal = true;
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    std::thread th([&]() { ok = fn(prog, cancel); done = true; PostMessageW(g_hWnd, WM_NULL, 0, 0); });
    ULONGLONG t0 = GetTickCount64();
    while (!done) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 150, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST) { if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) cancel = true; continue; }
            if ((m.message >= WM_LBUTTONDOWN && m.message <= WM_MOUSELAST) || m.message == WM_NCLBUTTONDOWN) continue;
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (GetTickCount64() - t0 > 300) {
            std::wstring s = Fmt(L"%s %.0f%%   (Esc cancela)", label.c_str(), prog.load() * 100);
            SendMessageW(g_hStatus, SB_SETTEXTW, 4, (LPARAM)s.c_str());
        }
    }
    th.join();
    SetCursor(old);
    g_modal = false;
    return ok;
}

// ---------------------------------------------------------------------
//  Archivo: abrir, guardar
// ---------------------------------------------------------------------
static void RefreshAnalysis(bool strings);
static void UpdateTitle();

static void StopAll() { g_tSearch.Stop(); g_tStrings.Stop(); g_tEnt.Stop(); }

static void ResetView() {
    g_top = g_caret = g_anchor = 0;
    g_nib = 0;
    g_textRunEnd = UINT64_MAX;
    g_ent.clear();
    g_entZero.clear();
    g_entTotal = -1;
    g_selEntKey0 = UINT64_MAX;
}

static bool OpenFile(const std::wstring& path) {
    StopAll();
    std::wstring err;
    if (!g_doc.Open(path, err)) {
        MessageBoxW(g_hWnd, (L"No se pudo abrir:\n" + path + L"\n\n" + err).c_str(), L"EditorHex", MB_ICONWARNING);
        RefreshAnalysis(false);
        return false;
    }
    ResetView();
    g_msg = L"Abierto: " + FileNameOf(path);
    RefreshAnalysis(Size() <= (512ull << 20));
    UpdateScroll();
    UpdateAll();
    UpdateTitle();
    SetFocus(g_hView);
    return true;
}

static bool SaveTo(const std::wstring& target) {
    bool same = !g_doc.path.empty() && EqualsI(target, g_doc.path);
    StopAll();
    std::wstring err;
    uint64_t caret = g_caret, top = g_top;
    if (same && Size() == g_doc.origSize && g_doc.orig) {
        // Mismo tamaño: se escriben solo los trozos cambiados, en el sitio (rápido aunque pese GB)
        HANDLE f = CreateFileW(target.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            DWORD e = GetLastError();
            MessageBoxW(g_hWnd, (L"No se puede escribir en el archivo:\n" + Doc::SysErr(e) +
                                 (e == ERROR_ACCESS_DENIED ? L"\n\nPrueba «Guardar como» o abre EditorHex como administrador." : L"")).c_str(), L"EditorHex", MB_ICONWARNING);
            return false;
        }
        auto snap = g_doc.Snap();
        bool ok = RunWithProgress(L"Guardando...", [&](std::atomic<double>& prog, std::atomic<bool>&) {
            uint64_t total = 0, done = 0;
            for (auto& p : snap->ps.p) if (p.src) total += p.len;
            for (size_t i = 0; i < snap->ps.p.size(); ++i) {
                const Piece& p = snap->ps.p[i];
                if (!p.src) continue;
                LARGE_INTEGER li;
                li.QuadPart = (LONGLONG)snap->ps.st[i];
                SetFilePointerEx(f, li, nullptr, FILE_BEGIN);
                for (uint64_t k = 0; k < p.len;) {
                    DWORD n = (DWORD)std::min<uint64_t>(p.len - k, 1u << 24), w = 0;
                    if (!WriteFile(f, snap->add.data() + p.off + k, n, &w, nullptr) || w != n) { err = Doc::SysErr(GetLastError()); return false; }
                    k += n;
                    done += n;
                    prog = (double)done / (double)std::max<uint64_t>(1, total);
                }
            }
            return true;
        });
        FlushFileBuffers(f);
        CloseHandle(f);
        if (!ok) { MessageBoxW(g_hWnd, (L"Error al guardar:\n" + err).c_str(), L"EditorHex", MB_ICONWARNING); }
        // El archivo mapeado ya muestra los bytes nuevos: vuelve a ser un solo trozo
        std::wstring e2;
        g_doc.Open(target, e2);
        g_caret = g_anchor = std::min(caret, Size());
        g_top = top;
        g_msg = ok ? L"Guardado (" + FormatBytes((double)Size()) + L")" : L"Guardado incompleto";
    } else {
        // Tamaño distinto u otro archivo: se escribe uno nuevo y se reemplaza
        std::wstring tmp = target + L".ehtmp";
        HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            MessageBoxW(g_hWnd, (L"No se puede crear el archivo:\n" + Doc::SysErr(GetLastError())).c_str(), L"EditorHex", MB_ICONWARNING);
            return false;
        }
        auto snap = g_doc.Snap();
        Reader R = snap->R();
        bool ok = RunWithProgress(L"Guardando...", [&](std::atomic<double>& prog, std::atomic<bool>& cancel) {
            return WriteRange(R, 0, R.Size(), f, prog, cancel, err);
        });
        FlushFileBuffers(f);
        CloseHandle(f);
        if (!ok) { DeleteFileW(tmp.c_str()); MessageBoxW(g_hWnd, (L"No se guardó:\n" + err).c_str(), L"EditorHex", MB_ICONWARNING); return false; }
        bool hadTarget = FileExists(target);
        if (same) g_doc.CloseMap();   // hay que soltar el archivo para reemplazarlo
        BOOL rep = hadTarget ? ReplaceFileW(target.c_str(), tmp.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr) : FALSE;
        if (!rep) rep = MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        if (!rep) {
            DWORD e = GetLastError();
            DeleteFileW(tmp.c_str());
            MessageBoxW(g_hWnd, (L"No se pudo reemplazar el archivo:\n" + Doc::SysErr(e)).c_str(), L"EditorHex", MB_ICONWARNING);
            if (same) { std::wstring e2; g_doc.Open(target, e2); }
            return false;
        }
        std::wstring e2;
        if (!g_doc.Open(target, e2)) { MessageBoxW(g_hWnd, (L"Guardado, pero no se pudo reabrir:\n" + e2).c_str(), L"EditorHex", MB_ICONWARNING); g_doc.New(); }
        g_caret = g_anchor = std::min(caret, Size());
        g_top = top;
        g_msg = L"Guardado: " + FileNameOf(target) + L" (" + FormatBytes((double)Size()) + L")";
    }
    g_nib = 0;
    RefreshAnalysis(Size() <= (512ull << 20));
    UpdateScroll();
    UpdateAll();
    UpdateTitle();
    return true;
}

static bool SaveAsDialog() {
    wchar_t file[MAX_PATH * 2] = {};
    if (!g_doc.path.empty()) lstrcpynW(file, g_doc.path.c_str(), MAX_PATH * 2);
    else lstrcpyW(file, L"nuevo.bin");
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Todos los archivos\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrTitle = L"Guardar como";
    of.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&of)) return false;
    return SaveTo(file);
}
static bool Save() {
    if (g_doc.path.empty()) return SaveAsDialog();
    if (!g_doc.Dirty()) { g_msg = L"No hay cambios que guardar"; return true; }
    return SaveTo(g_doc.path);
}
static bool ConfirmDiscard() {
    if (!g_doc.Dirty()) return true;
    std::wstring n = g_doc.path.empty() ? L"el archivo nuevo" : FileNameOf(g_doc.path);
    int r = MessageBoxW(g_hWnd, (L"¿Guardar los cambios en " + n + L"?\n\nSi no, se pierden.").c_str(), L"EditorHex", MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return false;
    if (r == IDYES) return Save();
    return true;
}
static void OpenDialog() {
    if (!ConfirmDiscard()) return;
    wchar_t file[MAX_PATH * 2] = {};
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Todos los archivos\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 2;
    of.Flags = OFN_FILEMUSTEXIST | OFN_EXPLORER;
    if (GetOpenFileNameW(&of)) OpenFile(file);
}
static void NewFile() {
    if (!ConfirmDiscard()) return;
    StopAll();
    g_doc.New();
    ResetView();
    RefreshAnalysis(false);
    g_msg = L"Archivo nuevo: escribe bytes en hex o texto (modo insertar)";
    g_insert = true;
    UpdateScroll();
    UpdateAll();
    UpdateTitle();
    SetFocus(g_hView);
}

static void ExportSel() {
    if (!HasSel()) { MessageBoxW(g_hWnd, L"Selecciona primero los bytes que quieres guardar.", L"EditorHex", MB_ICONINFORMATION); return; }
    wchar_t file[MAX_PATH * 2] = L"seleccion.bin";
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Todos los archivos\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrTitle = L"Exportar selección a un archivo";
    of.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER;
    if (!GetSaveFileNameW(&of)) return;
    if (!g_doc.path.empty() && EqualsI(file, g_doc.path)) { MessageBoxW(g_hWnd, L"Elige otro archivo distinto del abierto.", L"EditorHex", MB_ICONWARNING); return; }
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) { MessageBoxW(g_hWnd, Doc::SysErr(GetLastError()).c_str(), L"EditorHex", MB_ICONWARNING); return; }
    std::wstring err;
    auto snap = g_doc.Snap();
    uint64_t a = SelStart(), n = SelLen();
    bool ok = RunWithProgress(L"Exportando...", [&](std::atomic<double>& p, std::atomic<bool>& c) { return WriteRange(snap->R(), a, n, f, p, c, err); });
    CloseHandle(f);
    if (!ok) DeleteFileW(file);
    g_msg = ok ? Fmt(L"Exportados %s bytes a %s", Num(n).c_str(), FileNameOf(file).c_str()) : L"Exportación cancelada";
}

static void HashSel() {
    auto snap = g_doc.Snap();
    uint64_t a = HasSel() ? SelStart() : 0, n = HasSel() ? SelLen() : Size();
    std::wstring out;
    bool ok = RunWithProgress(L"Calculando hashes...", [&](std::atomic<double>& p, std::atomic<bool>& c) { return HashRange(snap->R(), a, n, out, p, c); });
    if (!ok) return;
    std::wstring head = HasSel() ? Fmt(L"Selección 0x%llX - 0x%llX  (%s bytes)\r\n\r\n", (unsigned long long)a, (unsigned long long)(a + n - 1), Num(n).c_str())
                                 : Fmt(L"Archivo completo (%s bytes, con los cambios sin guardar)\r\n\r\n", Num(n).c_str());
    CopyToClipboard(head + out);
    MessageBoxW(g_hWnd, (head + out + L"\r\n(copiado al portapapeles)").c_str(), L"Hashes", MB_ICONINFORMATION);
}

static void FillSel() {
    if (!HasSel()) { MessageBoxW(g_hWnd, L"Selecciona primero los bytes a rellenar.", L"EditorHex", MB_ICONINFORMATION); return; }
    std::wstring v = L"00";
    if (!Prompt(L"Rellenar selección", Fmt(L"Valor en hex para rellenar %s bytes (se repite).\nEj.: 00   FF   90   DE AD BE EF", Num(SelLen()).c_str()), v)) return;
    std::vector<uint8_t> p;
    if (!ParseHex(v, p)) { MessageBoxW(g_hWnd, L"Escribe bytes en hex, por ejemplo: 00 o DE AD BE EF", L"EditorHex", MB_ICONWARNING); return; }
    if (SelLen() > (256ull << 20)) { MessageBoxW(g_hWnd, L"Máximo 256 MB por relleno.", L"EditorHex", MB_ICONWARNING); return; }
    std::vector<uint8_t> d((size_t)SelLen());
    for (size_t i = 0; i < d.size(); ++i) d[i] = p[i % p.size()];
    uint64_t a = SelStart();
    g_doc.Splice(a, d.size(), d.data(), d.size(), g_caret);
    g_anchor = a;
    g_caret = a + d.size();
    AfterEdit();
}

static void InsertBytes() {
    std::wstring v = L"16 00";
    if (!Prompt(L"Insertar bytes", L"Cantidad y valor en hex (opcional).\nEj.: «16» inserta 16 ceros  \u00b7  «0x100 FF» inserta 256 bytes FF", v)) return;
    std::wstring t = TrimSpaces(v), cnt = t, val = L"00";
    size_t sp = t.find_first_of(L" \t,");
    if (sp != std::wstring::npos) { cnt = t.substr(0, sp); val = TrimSpaces(t.substr(sp + 1)); }
    uint64_t n = _wcstoui64(cnt.c_str(), nullptr, 0);
    std::vector<uint8_t> p;
    if (!n || n > (256ull << 20) || !ParseHex(val, p)) { MessageBoxW(g_hWnd, L"Ejemplo válido: 16 00  (máximo 256 MB)", L"EditorHex", MB_ICONWARNING); return; }
    std::vector<uint8_t> d((size_t)n);
    for (size_t i = 0; i < d.size(); ++i) d[i] = p[i % p.size()];
    uint64_t a = g_caret;
    g_doc.Splice(a, 0, d.data(), d.size(), g_caret);
    g_anchor = a;
    g_caret = a + n;
    AfterEdit();
}

// ---------------------------------------------------------------------
//  Búsqueda e "Ir a"
// ---------------------------------------------------------------------
static bool BuildPattern(Pat& P, std::wstring& err) {
    std::wstring s = GetText(g_hFind);
    int type = (int)SendMessageW(g_hFindType, CB_GETCURSEL, 0, 0);
    P = Pat();
    P.icase = Checked(g_hICase) && type <= 1;
    if (s.empty()) { err = L"Escribe qué buscar"; return false; }
    if (type == 0) { std::string u = WToUtf8(s); P.b.assign(u.begin(), u.end()); }
    else if (type == 1) { for (wchar_t c : s) { P.b.push_back((uint8_t)(c & 0xFF)); P.b.push_back((uint8_t)(c >> 8)); } }
    else if (type == 2) { if (!ParseHex(s, P.b, &P.m)) { err = L"Hex no válido. Ejemplo: 4D 5A ?? 00"; return false; } }
    else {
        wchar_t* end = nullptr;
        bool neg = TrimSpaces(s)[0] == L'-';
        int64_t v = neg ? _wcstoi64(s.c_str(), &end, 0) : (int64_t)_wcstoui64(s.c_str(), &end, 0);
        if (end == s.c_str()) { err = L"Número no válido"; return false; }
        int bytes = type == 3 ? 4 : type == 4 ? 8 : 2;
        for (int i = 0; i < bytes; ++i) P.b.push_back((uint8_t)((uint64_t)v >> (8 * (g_be ? bytes - 1 - i : i))));
    }
    if (P.m.empty()) P.m.assign(P.b.size(), 0xFF);
    PatPrepare(P);
    return true;
}

static void StartSearch(int mode) {
    Pat P;
    std::wstring err;
    if (!BuildPattern(P, err)) { g_msg = err; UpdateAll(); SetFocus(g_hFind); return; }
    g_pat = P;
    g_patOn = true;
    uint64_t start = mode == 1 ? (HasSel() ? SelStart() + 1 : g_caret + (g_caret < Size() ? 1 : 0)) : (HasSel() ? SelStart() : g_caret);
    if (mode == 1 && !HasSel() && g_caret == 0) start = 0;
    int gen = ++g_genSearch;
    auto snap = g_doc.Snap();
    g_tSearch.Start([snap, P, start, mode, gen](Task& t) { RunSearch(t, snap, P, start, mode, gen); });
    g_msg = mode ? L"Buscando..." : L"Contando...";
    InvalidateRect(g_hView, nullptr, FALSE);
    UpdateAll();
}

static bool ParseOffset(const std::wstring& in, uint64_t& out) {
    std::wstring s = TrimSpaces(in);
    if (s.empty()) return false;
    for (auto& c : s) if (c == L'.' || c == L'_' || c == L'\'') c = L' ';
    s.erase(std::remove(s.begin(), s.end(), L' '), s.end());
    int rel = 0;
    if (s[0] == L'+') { rel = 1; s = s.substr(1); }
    else if (s[0] == L'-') { rel = -1; s = s.substr(1); }
    if (s.empty()) return false;
    uint64_t v;
    wchar_t* end = nullptr;
    if (s.back() == L'%') {
        double p = wcstod(s.c_str(), &end);
        if (p < 0 || p > 100) return false;
        v = (uint64_t)(Size() * (p / 100.0));
        rel = 0;
    } else {
        bool hex = StartsWithI(s, L"0x") || s.back() == L'h' || s.back() == L'H' || s.find_first_of(L"abcdefABCDEF") != std::wstring::npos;
        if (s.back() == L'h' || s.back() == L'H') s.pop_back();
        if (StartsWithI(s, L"0x")) s = s.substr(2);
        if (s.empty()) return false;
        v = _wcstoui64(s.c_str(), &end, hex ? 16 : 10);
        if (*end) return false;
    }
    if (rel > 0) v = g_caret + v;
    else if (rel < 0) v = v > g_caret ? 0 : g_caret - v;
    out = std::min(v, Size());
    return true;
}
static void GoTo() {
    uint64_t v;
    if (!ParseOffset(GetText(g_hGoto), v)) { g_msg = L"Offset no válido. Ejemplos: 0x1F00  1F00h  7936  +16  -0x10  50%"; UpdateAll(); return; }
    g_caret = g_anchor = v;
    g_nib = 0;
    CenterOn(v);
    UpdateAll();
    SetFocus(g_hView);
    g_msg = Fmt(L"Ir a 0x%llX (%s)", (unsigned long long)v, Num(v).c_str());
}

// ---------------------------------------------------------------------
//  Inspector de datos
// ---------------------------------------------------------------------
static const wchar_t* kInspName[] = {
    L"Binario", L"int8", L"uint8", L"int16", L"uint16", L"int32", L"uint32", L"int64", L"uint64", L"float (32)", L"double (64)",
    L"ASCII", L"UTF-8", L"UTF-16", L"Varint (LEB128)", L"Fecha Unix 32", L"Fecha Unix 64 (ms)", L"FILETIME", L"Fecha DOS", L"GUID", L"Texto ASCII", L"Texto UTF-16"
};
static const int kInspN = sizeof(kInspName) / sizeof(kInspName[0]);
enum { IN_BIN, IN_I8, IN_U8, IN_I16, IN_U16, IN_I32, IN_U32, IN_I64, IN_U64, IN_F32, IN_F64 };

static uint64_t GetN(const uint8_t* p, int n) {
    uint64_t v = 0;
    for (int i = 0; i < n; ++i) v |= (uint64_t)p[g_be ? n - 1 - i : i] << (8 * i);
    return v;
}
static std::wstring FileTimeText(uint64_t ft) {
    if (ft < 119600064000000000ULL || ft > 159000000000000000ULL) return L"\u2014";   // 1980..2104
    FILETIME f = { (DWORD)ft, (DWORD)(ft >> 32) };
    SYSTEMTIME st;
    if (!FileTimeToSystemTime(&f, &st)) return L"\u2014";
    return Fmt(L"%04d-%02d-%02d %02d:%02d:%02d UTC", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
}

static void UpdateInspector() {
    uint64_t pos = InspPos();
    uint8_t b[160] = {};
    size_t n = g_doc.R().Read(pos, b, sizeof(b));
    std::wstring v[kInspN];
    auto need = [&](size_t k) { return n >= k; };
    if (need(1)) {
        for (int i = 7; i >= 0; --i) { v[IN_BIN] += (b[0] >> i) & 1 ? L'1' : L'0'; if (i == 4) v[IN_BIN] += L' '; }
        v[IN_I8] = Fmt(L"%d", (int8_t)b[0]);
        v[IN_U8] = Fmt(L"%u  (0x%02X)", b[0], b[0]);
        v[11] = b[0] >= 0x20 && b[0] < 0x7F ? Fmt(L"'%c'", b[0]) : Fmt(L"(control %u)", b[0]);
        // UTF-8
        int len = b[0] < 0x80 ? 1 : (b[0] >> 5) == 6 ? 2 : (b[0] >> 4) == 14 ? 3 : (b[0] >> 3) == 30 ? 4 : 0;
        if (len && need((size_t)len)) {
            uint32_t cp = len == 1 ? b[0] : len == 2 ? (b[0] & 0x1F) : len == 3 ? (b[0] & 0x0F) : (b[0] & 0x07);
            bool ok = true;
            for (int i = 1; i < len; ++i) { if ((b[i] & 0xC0) != 0x80) ok = false; cp = (cp << 6) | (b[i] & 0x3F); }
            if (ok && cp >= 0x20) {
                wchar_t w[3] = {};
                if (cp < 0x10000) w[0] = (wchar_t)cp; else { cp -= 0x10000; w[0] = (wchar_t)(0xD800 + (cp >> 10)); w[1] = (wchar_t)(0xDC00 + (cp & 0x3FF)); cp += 0x10000; }
                v[12] = Fmt(L"'%s'  U+%04X  (%d bytes)", w, cp, len);
            } else v[12] = ok ? Fmt(L"U+%04X (control)", cp) : L"(no válido)";
        } else v[12] = L"(no válido)";
        // LEB128
        uint64_t lv = 0;
        int sh = 0, k = 0;
        for (; k < (int)n && k < 10; ++k) { lv |= (uint64_t)(b[k] & 0x7F) << sh; sh += 7; if (!(b[k] & 0x80)) break; }
        v[14] = k < 10 && k < (int)n ? Fmt(L"%llu  (%d bytes)", (unsigned long long)lv, k + 1) : L"\u2014";
    }
    if (need(2)) {
        uint16_t x = (uint16_t)GetN(b, 2);
        v[IN_I16] = Fmt(L"%d", (int16_t)x);
        v[IN_U16] = Fmt(L"%u  (0x%04X)", x, x);
        wchar_t w = (wchar_t)x;
        v[13] = w >= 0x20 && !(w >= 0xD800 && w < 0xE000) ? Fmt(L"'%c'  U+%04X", w, x) : Fmt(L"U+%04X", x);
    }
    if (need(4)) {
        uint32_t x = (uint32_t)GetN(b, 4);
        v[IN_I32] = Fmt(L"%d", (int32_t)x);
        v[IN_U32] = Fmt(L"%u  (0x%08X)", x, x);
        float f;
        memcpy(&f, &x, 4);
        v[IN_F32] = Fmt(L"%.7g", f);
        v[15] = UnixTimeText((int64_t)x);
        uint16_t tm = (uint16_t)(x & 0xFFFF), dt = (uint16_t)(x >> 16);
        int y = 1980 + (dt >> 9), mo = (dt >> 5) & 15, d = dt & 31, hh = tm >> 11, mi = (tm >> 5) & 63, ss = (tm & 31) * 2;
        v[18] = (mo >= 1 && mo <= 12 && d >= 1 && hh < 24 && mi < 60 && ss < 60) ? Fmt(L"%04d-%02d-%02d %02d:%02d:%02d", y, mo, d, hh, mi, ss) : L"\u2014";
    }
    if (need(8)) {
        uint64_t x = GetN(b, 8);
        v[IN_I64] = Fmt(L"%lld", (long long)x);
        v[IN_U64] = Fmt(L"%llu", (unsigned long long)x);
        double dd;
        memcpy(&dd, &x, 8);
        v[IN_F64] = Fmt(L"%.15g", dd);
        v[16] = (x > 0 && x < 32503680000000ULL) ? UnixTimeText((int64_t)(x / 1000)) : L"\u2014";
        v[17] = FileTimeText(x);
    }
    if (need(16))
        v[19] = Fmt(L"{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", U32(b), U16(b + 4), U16(b + 6), b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    {
        std::wstring s;
        for (size_t i = 0; i < n && i < 64 && PrintableA(b[i]); ++i) s += (wchar_t)b[i];
        v[20] = s.empty() ? L"\u2014" : L"\"" + s + L"\"";
        std::wstring w;
        for (size_t i = 0; i + 1 < n && w.size() < 64; i += 2) {
            wchar_t c = (wchar_t)(b[i] | (b[i + 1] << 8));
            if (c < 0x20 || (c >= 0xD800 && c < 0xE000)) break;
            w += c;
        }
        v[21] = w.empty() ? L"\u2014" : L"\"" + w + L"\"";
    }
    for (int i = 0; i < kInspN; ++i) {
        if (v[i].empty()) v[i] = L"\u2014";
        wchar_t cur[256] = {};
        ListView_GetItemText(g_hInsp, i, 1, cur, 256);
        if (v[i] != cur) ListView_SetItemText(g_hInsp, i, 1, (LPWSTR)v[i].c_str());
    }
}

static void EditInspector(int row) {
    if (row < IN_I8 || row > IN_F64) {
        if (row >= 0) g_msg = L"Solo se pueden editar los números (int8...double)";
        return;
    }
    static const int sz[] = { 0, 1, 1, 2, 2, 4, 4, 8, 8, 4, 8 };
    int n = sz[row];
    uint64_t pos = InspPos();
    wchar_t cur[256] = {};
    ListView_GetItemText(g_hInsp, row, 1, cur, 256);
    std::wstring v = cur;
    size_t sp = v.find(L"  (");
    if (sp != std::wstring::npos) v = v.substr(0, sp);
    if (v == L"\u2014") v = L"0";
    if (!Prompt(L"Cambiar valor", Fmt(L"Nuevo valor %s en 0x%llX (%d bytes, %s).\nAcepta decimal o 0x hex.", kInspName[row], (unsigned long long)pos, n,
                                      g_be ? L"big-endian" : L"little-endian"), v)) return;
    uint64_t raw = 0;
    wchar_t* end = nullptr;
    std::wstring t = TrimSpaces(v);
    if (t.empty()) return;
    if (row == IN_F32) { float f = (float)wcstod(t.c_str(), &end); uint32_t x; memcpy(&x, &f, 4); raw = x; }
    else if (row == IN_F64) { double d = wcstod(t.c_str(), &end); memcpy(&raw, &d, 8); }
    else {
        bool sgn = row == IN_I8 || row == IN_I16 || row == IN_I32 || row == IN_I64;
        errno = 0;
        if (sgn) {
            long long x = _wcstoi64(t.c_str(), &end, 0);
            long long lo = n == 8 ? LLONG_MIN : -(1LL << (8 * n - 1)), hi = n == 8 ? LLONG_MAX : (1LL << (8 * n - 1)) - 1;
            if (errno || x < lo || x > hi) { MessageBoxW(g_hWnd, Fmt(L"Fuera de rango para %s (%lld a %lld)", kInspName[row], lo, hi).c_str(), L"EditorHex", MB_ICONWARNING); return; }
            raw = (uint64_t)x;
        } else {
            if (t[0] == L'-') { MessageBoxW(g_hWnd, L"Un tipo sin signo no acepta negativos", L"EditorHex", MB_ICONWARNING); return; }
            unsigned long long x = _wcstoui64(t.c_str(), &end, 0);
            if (errno || (n < 8 && x >> (8 * n))) { MessageBoxW(g_hWnd, Fmt(L"Fuera de rango para %s", kInspName[row]).c_str(), L"EditorHex", MB_ICONWARNING); return; }
            raw = x;
        }
    }
    if (!end || end == t.c_str() || *end) { MessageBoxW(g_hWnd, L"Número no válido", L"EditorHex", MB_ICONWARNING); return; }
    uint8_t d[8];
    for (int i = 0; i < n; ++i) d[g_be ? n - 1 - i : i] = (uint8_t)(raw >> (8 * i));
    g_doc.Splice(pos, std::min<uint64_t>(n, Size() - pos), d, n, g_caret);
    g_anchor = pos;
    g_caret = pos + n;
    g_msg = Fmt(L"Escritos %d bytes en 0x%llX", n, (unsigned long long)pos);
    AfterEdit();
}

// ---------------------------------------------------------------------
//  Cadenas e Info
// ---------------------------------------------------------------------
static void SetTabText(int i, const std::wstring& t) {
    TCITEMW ti = {};
    ti.mask = TCIF_TEXT;
    ti.pszText = (LPWSTR)t.c_str();
    TabCtrl_SetItem(g_hTabs, i, &ti);
    InvalidateRect(g_hTabs, nullptr, FALSE);
}
static bool StrMatch(const StrHit& s) {
    if (g_strFilter.empty()) return true;
    std::wstring w = Lower(Utf8ToW(s.txt));
    return w.find(g_strFilter) != std::wstring::npos;
}
static void RebuildStrView() {
    g_strView.clear();
    for (uint32_t i = 0; i < g_strs.size(); ++i) if (StrMatch(g_strs[i])) g_strView.push_back(i);
    ListView_SetItemCountEx(g_hStrList, (int)g_strView.size(), 0);
    InvalidateRect(g_hStrList, nullptr, FALSE);
}
static void UpdateStrTab() {
    std::wstring t = g_strs.empty() && !g_tStrings.running ? L"Cadenas" : Fmt(L"Cadenas (%s%s)", Num(g_strs.size()).c_str(), g_strCapped ? L"+" : g_tStrings.running ? L"\u2026" : L"");
    SetTabText(1, t);
}
static void StartStrings() {
    g_tStrings.Stop();
    g_strs.clear();
    g_strDone = g_strCapped = false;
    RebuildStrView();
    int mins[] = { 4, 5, 6, 8, 10, 16 };
    int sel = (int)SendMessageW(g_hStrMin, CB_GETCURSEL, 0, 0);
    int minLen = mins[std::max(0, std::min(5, sel))];
    int gen = ++g_genStrings;
    auto snap = g_doc.Snap();
    if (!snap->ps.size) { UpdateStrTab(); return; }
    g_tStrings.Start([snap, minLen, gen](Task& t) { RunStrings(t, snap, minLen, gen); });
    UpdateStrTab();
}
static void StartEntropy() {
    int gen = ++g_genEnt;
    auto snap = g_doc.Snap();
    g_entDirty = false;
    g_tEnt.Start([snap, gen](Task& t) { RunEntropy(t, snap, gen); });
}
static void RebuildInfo() {
    BuildInfo(g_doc.R(), g_doc.path, g_info);
    g_type = g_info.size() ? L"" : L"";
    for (auto& r : g_info) if (r.k == L"Tipo") g_type = r.v;
    if (g_entTotal >= 0) g_info.insert(g_info.begin() + std::min<size_t>(g_info.size(), 4),
                                       InfoRow{ L"Entropía", Fmt(L"%.3f / 8  \u00b7  %s", g_entTotal, EntropyVerdict(g_entTotal, g_entZeroFrac).c_str()) });
    SendMessageW(g_hInfo, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_hInfo);
    for (size_t i = 0; i < g_info.size(); ++i) {
        LVITEMW it = {};
        it.mask = LVIF_TEXT | LVIF_PARAM;
        it.iItem = (int)i;
        it.lParam = (LPARAM)i;
        it.pszText = (LPWSTR)g_info[i].k.c_str();
        ListView_InsertItem(g_hInfo, &it);
        ListView_SetItemText(g_hInfo, (int)i, 1, (LPWSTR)g_info[i].v.c_str());
    }
    SendMessageW(g_hInfo, WM_SETREDRAW, TRUE, 0);
}
static void RefreshAnalysis(bool strings) {
    StartEntropy();
    RebuildInfo();
    if (strings) StartStrings();
    else { g_tStrings.Stop(); g_strs.clear(); g_strDone = false; RebuildStrView(); UpdateStrTab(); }
}

// ---------------------------------------------------------------------
//  Dash (tarjetas de arriba)
// ---------------------------------------------------------------------
static void PaintDash(HDC dc, int W, int H) {
    FillSolid(dc, { 0, 0, W, H }, K_BG);
    int gap = S(8), cw = (W - 3 * gap) / 4;
    RECT rc[4];
    for (int i = 0; i < 4; ++i) rc[i] = { i * (cw + gap), 0, i == 3 ? W : i * (cw + gap) + cw, H };
    uint64_t size = Size();

    RECT in = Card(dc, rc[0], g_doc.Dirty() ? L"ARCHIVO  \u25CF modificado" : L"ARCHIVO", g_doc.Dirty() ? K_ORANGE : K_CYAN);
    std::wstring name = g_doc.path.empty() ? L"(nuevo)" : FileNameOf(g_doc.path);
    int lh = S(18);
    TextIn(dc, { in.left, in.top, in.right, in.top + S(22) }, name, K_TEXT, g_hFontBold);
    TextIn(dc, { in.left, in.top + S(22), in.right, in.top + S(22) + lh }, FormatBytes((double)size) + L"  \u00b7  " + Num(size) + L" bytes", K_TEXT2, g_hFontSmall);
    TextIn(dc, { in.left, in.top + S(22) + lh, in.right, in.top + S(22) + 2 * lh }, g_type, K_AQUA, g_hFontSmall);

    in = Card(dc, rc[1], L"CURSOR", K_YELLOW);
    uint64_t p = g_caret;
    int w = TextAt(dc, in.left, in.top - S(1), Fmt(L"0x%llX", (unsigned long long)p), K_YELLOW, g_hFontBig);
    TextAt(dc, in.left + w + S(8), in.top + S(8), Fmt(L"%s  \u00b7  %.1f%%", Num(p).c_str(), size ? p * 100.0 / size : 0.0), K_TEXT2, g_hFontSmall);
    int cb = p < size ? g_doc.R().Byte(p) : -1;
    std::wstring bs = cb < 0 ? L"fin del archivo" : Fmt(L"byte %02X  =  %u  =  '%c'", cb, cb, cb >= 0x20 && cb < 0x7F ? cb : L'.');
    TextIn(dc, { in.left, in.top + S(30), in.right, in.top + S(30) + lh }, bs, K_TEXT, g_hFontSmall);
    TextIn(dc, { in.left, in.top + S(30) + lh, in.right, in.top + S(30) + 2 * lh }, g_insert ? L"Modo INSERTAR (Ins cambia)" : L"Modo SOBRESCRIBIR (Ins cambia)", g_insert ? K_ORANGE : K_DIM, g_hFontSmall);

    in = Card(dc, rc[2], L"SELECCIÓN", K_ACCENT);
    if (HasSel()) {
        w = TextAt(dc, in.left, in.top - S(1), Num(SelLen()), K_ACCENT, g_hFontBig);
        TextAt(dc, in.left + w + S(6), in.top + S(8), L"bytes  (" + FormatBytes((double)SelLen()) + L")", K_TEXT2, g_hFontSmall);
        TextIn(dc, { in.left, in.top + S(30), in.right, in.top + S(30) + lh },
               Fmt(L"0x%llX \u2192 0x%llX", (unsigned long long)SelStart(), (unsigned long long)(SelEnd() - 1)), K_TEXT, g_hFontSmall);
        if (g_selEnt >= 0) TextIn(dc, { in.left, in.top + S(30) + lh, in.right, in.top + S(30) + 2 * lh },
                                  Fmt(L"entropía %.2f  \u00b7  %s", g_selEnt, EntropyVerdict(g_selEnt, 0).c_str()), EntColor(g_selEnt, false), g_hFontSmall);
    } else {
        TextAt(dc, in.left, in.top - S(1), L"\u2014", K_DIM, g_hFontBig);
        TextIn(dc, { in.left, in.top + S(30), in.right, in.top + S(30) + lh }, L"Shift+flechas o arrastra con el ratón", K_DIM, g_hFontSmall);
        TextIn(dc, { in.left, in.top + S(30) + lh, in.right, in.top + S(30) + 2 * lh }, L"Clic derecho: copiar como C, Base64, hashes...", K_DIM, g_hFontSmall);
    }

    COLORREF ec = g_entTotal >= 0 ? EntColor(g_entTotal, false) : K_DIM;
    in = Card(dc, rc[3], L"ENTROPÍA", ec);
    if (g_entTotal >= 0) {
        TextIn(dc, { in.left + S(80), rc[3].top + S(3), in.right, rc[3].top + S(23) }, Fmt(L"%.2f / 8", g_entTotal), ec, g_hFontBold, DT_RIGHT);
        TextIn(dc, { in.left, in.top, in.right, in.top + lh }, EntropyVerdict(g_entTotal, g_entZeroFrac), K_TEXT, g_hFontSmall);
    } else TextIn(dc, { in.left, in.top, in.right, in.top + lh }, size ? L"Calculando..." : L"\u2014", K_DIM, g_hFontSmall);
    g_entGraphRc = { in.left, in.top + lh + S(2), in.right, in.bottom };
    RECT gr = g_entGraphRc;
    FillAlpha(dc, gr, RGB(6, 8, 12), 170);
    if (!g_ent.empty() && gr.right - gr.left > 4) {
        int gw = gr.right - gr.left, gh = gr.bottom - gr.top, nb = (int)g_ent.size();
        for (int x = 0; x < gw; ++x) {
            int b0 = (int)((int64_t)x * nb / gw), b1 = std::max(b0 + 1, (int)((int64_t)(x + 1) * nb / gw));
            float e = 0;
            bool z = true;
            for (int b = b0; b < b1 && b < nb; ++b) { e = std::max(e, g_ent[b]); z = z && g_entZero[b]; }
            int bh = std::max(1, (int)(gh * e / 8.0));
            FillSolid(dc, { gr.left + x, gr.bottom - bh, gr.left + x + 1, gr.bottom }, EntColor(e, z));
        }
        if (size) { int xc = gr.left + (int)(gw * ((double)g_caret / size)); FillSolid(dc, { xc, gr.top, xc + 1, gr.bottom }, K_YELLOW); }
    }
    Frame(dc, gr, RGB(44, 52, 66));
}
static LRESULT CALLBACK DashProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) return BufferedPaint(h, PaintDash);
    if (m == WM_LBUTTONDOWN) {   // clic en la gráfica de entropía: salta ahí
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (PtInRect(&g_entGraphRc, pt) && Size()) {
            uint64_t pos = (uint64_t)((double)(pt.x - g_entGraphRc.left) / (g_entGraphRc.right - g_entGraphRc.left) * Size());
            g_caret = g_anchor = std::min(pos, Size());
            CenterOn(g_caret);
            UpdateAll();
            SetFocus(g_hView);
        }
        return 0;
    }
    if (m == WM_SETCURSOR) {
        POINT pt;
        GetCursorPos(&pt);
        ScreenToClient(h, &pt);
        SetCursor(LoadCursor(nullptr, PtInRect(&g_entGraphRc, pt) ? IDC_HAND : IDC_ARROW));
        return TRUE;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Refresco general
// ---------------------------------------------------------------------
static void UpdateTitle() {
    std::wstring n = g_doc.path.empty() ? L"sin título" : FileNameOf(g_doc.path);
    std::wstring t = (g_doc.Dirty() ? L"\u25CF " : L"") + n + L" \u2014 EditorHex   \u00b7   " + kCredit;
    wchar_t cur[1024] = {};
    GetWindowTextW(g_hWnd, cur, 1024);
    if (t != cur) SetWindowTextW(g_hWnd, t.c_str());
}
static void UpdateStatus() {
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    set(0, Fmt(L"Offset 0x%llX", (unsigned long long)g_caret));
    set(1, HasSel() ? Fmt(L"Sel. %s bytes", Num(SelLen()).c_str()) : L"Sin selección");
    set(2, FormatBytes((double)Size()));
    set(3, g_insert ? L"INSERTAR" : L"SOBRESCRIBIR");
    std::wstring m = g_msg;
    if (g_tSearch.running) m = Fmt(L"Buscando... %.0f%%  (Esc cancela)", g_tSearch.prog.load() * 100);
    else if (g_tStrings.running) m = Fmt(L"Extrayendo cadenas... %.0f%%", g_tStrings.prog.load() * 100) + (g_msg.empty() ? L"" : L"   \u00b7   " + g_msg);
    if (!g_modal) set(4, m);
    set(5, kCredit);
    EnableWindow(g_hUndo, !g_doc.undo.empty());
    EnableWindow(g_hRedo, !g_doc.redo.empty());
    EnableWindow(g_hSave, g_doc.Dirty() || g_doc.path.empty());
    SetWindowTextW(g_hMode, g_insert ? L"Modo: INSERTAR" : L"Modo: SOBRESCRIBIR");
}
static void UpdateSelEntropy() {
    if (!HasSel()) { g_selEnt = -1; return; }
    if (g_selEntKey0 == SelStart() && g_selEntKey1 == SelEnd() && g_selEntId == g_doc.curId) return;
    g_selEntKey0 = SelStart();
    g_selEntKey1 = SelEnd();
    g_selEntId = g_doc.curId;
    g_selEnt = SelLen() >= 16 ? EntropyRange(g_doc.R(), SelStart(), SelLen(), 2u << 20) : -1;
}
static void UpdateAll() {
    UpdateScroll();
    UpdateSelEntropy();
    InvalidateRect(g_hView, nullptr, FALSE);
    InvalidateRect(g_hDash, nullptr, FALSE);
    UpdateInspector();
    UpdateStatus();
    UpdateTitle();
}

// ---------------------------------------------------------------------
//  Menú contextual
// ---------------------------------------------------------------------
static void DoMenuCmd(int cmd) {
    switch (cmd) {
    case IDM_COPY: case IDM_COPYHEX: case IDM_COPYC: case IDM_COPYPY: case IDM_COPYB64: case IDM_COPYTEXT: case IDM_COPYOFF: CopyAs(cmd); break;
    case IDM_CUT: if (HasSel()) { CopyAs(IDM_COPY); DeleteSel(); } break;
    case IDM_PASTE: Paste(1); break;
    case IDM_PASTEOVR: Paste(2); break;
    case IDM_DELETE: DeleteSel(); break;
    case IDM_SELALL: g_anchor = 0; g_caret = Size(); UpdateAll(); break;
    case IDM_FILL: FillSel(); break;
    case IDM_INSERT: InsertBytes(); break;
    case IDM_EXPORT: ExportSel(); break;
    case IDM_HASH: HashSel(); break;
    case IDM_SEARCHSEL: {
        std::vector<uint8_t> d;
        if (!HasSel() || SelLen() > 256 || !SelBytes(d)) { g_msg = L"Selecciona hasta 256 bytes para buscarlos"; break; }
        std::wstring s;
        for (size_t i = 0; i < d.size(); ++i) { if (i) s += L' '; s += kHexTxt[d[i]][0]; s += kHexTxt[d[i]][1]; }
        SendMessageW(g_hFindType, CB_SETCURSEL, 2, 0);
        SetWindowTextW(g_hFind, s.c_str());
        StartSearch(1);
        break;
    }
    case IDM_SELECTRANGE: {
        std::wstring v = Fmt(L"0x%llX 0x%llX", (unsigned long long)SelStart(), (unsigned long long)SelLen());
        if (!Prompt(L"Seleccionar bloque", L"Inicio y longitud (hex con 0x o decimal).\nEj.: «0x400 0x200»  \u00b7  «1024 512»", v)) break;
        std::wstring t = TrimSpaces(v);
    if (t.empty()) return;
        size_t sp = t.find_first_of(L" \t,");
        uint64_t a, n;
        if (sp == std::wstring::npos || !ParseOffset(t.substr(0, sp), a)) { g_msg = L"Formato: inicio longitud"; break; }
        n = _wcstoui64(TrimSpaces(t.substr(sp + 1)).c_str(), nullptr, 0);
        SelectRange(a, n);
        break;
    }
    }
    UpdateAll();
}
static void ShowMenu(POINT pt) {
    HMENU m = CreatePopupMenu(), cp = CreatePopupMenu();
    bool sel = HasSel();
    AppendMenuW(cp, MF_STRING, IDM_COPYHEX, L"Hex sin espacios  (4D5A90)");
    AppendMenuW(cp, MF_STRING, IDM_COPYC, L"Array de C  { 0x4D, 0x5A }");
    AppendMenuW(cp, MF_STRING, IDM_COPYPY, L"Bytes de Python  b\"\\x4d\\x5a\"");
    AppendMenuW(cp, MF_STRING, IDM_COPYB64, L"Base64");
    AppendMenuW(cp, MF_STRING, IDM_COPYTEXT, L"Texto");
    AppendMenuW(cp, MF_STRING, IDM_COPYOFF, L"Offset del cursor");
    AppendMenuW(m, MF_STRING, IDM_COPY, L"Copiar (hex)\tCtrl+C");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)cp, L"Copiar como");
    AppendMenuW(m, MF_STRING | (sel ? 0 : MF_GRAYED), IDM_CUT, L"Cortar\tCtrl+X");
    AppendMenuW(m, MF_STRING, IDM_PASTE, L"Pegar insertando\tCtrl+V (en modo insertar)");
    AppendMenuW(m, MF_STRING, IDM_PASTEOVR, L"Pegar sobrescribiendo\tCtrl+V (en modo sobrescribir)");
    AppendMenuW(m, MF_STRING | (sel ? 0 : MF_GRAYED), IDM_DELETE, L"Eliminar bytes\tSupr");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (sel ? 0 : MF_GRAYED), IDM_FILL, L"Rellenar selección...");
    AppendMenuW(m, MF_STRING, IDM_INSERT, L"Insertar bytes...");
    AppendMenuW(m, MF_STRING, IDM_SELECTRANGE, L"Seleccionar bloque (inicio, longitud)...");
    AppendMenuW(m, MF_STRING, IDM_SELALL, L"Seleccionar todo\tCtrl+A");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (sel ? 0 : MF_GRAYED), IDM_SEARCHSEL, L"Buscar estos bytes");
    AppendMenuW(m, MF_STRING, IDM_HASH, sel ? L"Hashes de la selección (MD5, SHA-256...)" : L"Hashes del archivo (MD5, SHA-256...)");
    AppendMenuW(m, MF_STRING | (sel ? 0 : MF_GRAYED), IDM_EXPORT, L"Exportar selección a archivo...");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    if (cmd) DoMenuCmd(cmd);
}

// ---------------------------------------------------------------------
//  Teclado y ratón de la vista
// ---------------------------------------------------------------------
static void OnViewKey(WPARAM k) {
    bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    Geo g = GetGeo();
    uint64_t size = Size(), c = g_caret, bpr = g_bpr;
    auto mv = [&](uint64_t p) { g_textRunEnd = UINT64_MAX; SetCaret(p, shift); };
    switch (k) {
    case VK_LEFT:
        if (!shift && g_pane == 0 && g_nib == 1) { g_nib = 0; UpdateAll(); return; }
        if (!shift && HasSel()) { mv(SelStart()); return; }
        mv(c ? c - 1 : 0);
        return;
    case VK_RIGHT:
        if (!shift && HasSel()) { mv(SelEnd()); return; }
        mv(std::min(c + 1, size));
        return;
    case VK_UP: if (ctrl) { if (g_top) g_top--; UpdateAll(); return; } mv(c >= bpr ? c - bpr : c); return;
    case VK_DOWN: if (ctrl) { if (g_top < MaxTop(g)) g_top++; UpdateAll(); return; } mv(c + bpr <= size ? c + bpr : c); return;
    case VK_PRIOR: { uint64_t d = bpr * g.rows; g_top = g_top > (uint64_t)g.rows ? g_top - g.rows : 0; mv(c >= d ? c - d : c % bpr); return; }
    case VK_NEXT: { uint64_t d = bpr * g.rows; g_top = std::min(g_top + g.rows, MaxTop(g)); mv(c + d <= size ? c + d : size); return; }
    case VK_HOME: mv(ctrl ? 0 : c - c % bpr); return;
    case VK_END: mv(ctrl ? size : std::min(size, c - c % bpr + bpr - 1)); return;
    case VK_TAB: g_pane ^= 1; g_nib = 0; UpdateAll(); return;
    case VK_INSERT: g_insert = !g_insert; g_msg = g_insert ? L"Modo insertar: lo que escribes se mete entre los bytes" : L"Modo sobrescribir: lo que escribes reemplaza bytes"; UpdateAll(); return;
    case VK_DELETE:
        if (HasSel()) DeleteSel();
        else if (c < size) { g_doc.Splice(c, 1, nullptr, 0, c); g_nib = 0; AfterEdit(); }
        return;
    case VK_BACK:
        if (HasSel()) { DeleteSel(); return; }
        if (g_insert || c == size) {
            if (c) { g_doc.Splice(c - 1, 1, nullptr, 0, c); g_caret = g_anchor = c - 1; g_nib = 0; EnsureVisible(g_caret); AfterEdit(); }
        } else mv(c ? c - 1 : 0);
        return;
    case VK_ESCAPE:
        if (g_tSearch.running) { g_tSearch.Stop(); g_msg = L"Búsqueda cancelada"; }
        else if (HasSel()) g_anchor = g_caret;
        else if (g_patOn) { g_patOn = false; g_msg = L"Resaltado de búsqueda quitado"; }
        UpdateAll();
        return;
    }
    if (ctrl) {
        switch (k) {
        case 'Z': DoUndo(false); return;
        case 'Y': DoUndo(true); return;
        case 'C': CopyAs(IDM_COPY); UpdateAll(); return;
        case 'X': if (HasSel()) { CopyAs(IDM_COPY); DeleteSel(); } return;
        case 'V': Paste(0); UpdateAll(); return;
        case 'A': g_anchor = 0; g_caret = size; UpdateAll(); return;
        }
    }
}
static void OnViewChar(wchar_t ch) {
    if (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) return;
    if (ch < 0x20) return;
    if (g_pane == 0) {
        int v = ch >= L'0' && ch <= L'9' ? ch - L'0' : ch >= L'a' && ch <= L'f' ? ch - L'a' + 10 : ch >= L'A' && ch <= L'F' ? ch - L'A' + 10 : -1;
        if (v < 0) { g_msg = L"En la zona hex solo 0-9 y A-F (Tab cambia a la zona de texto)"; MessageBeep(MB_OK); UpdateStatus(); return; }
        g_textRunEnd = UINT64_MAX;
        if (g_insert && g_nib == 1 && !HasSel()) TypeHexInsertSecond(v);
        else TypeHex(v);
    } else TypeChar(ch);
}

static void ScrollTo(uint64_t top) {
    Geo g = GetGeo();
    g_top = std::min(top, MaxTop(g));
    UpdateScroll();
    InvalidateRect(g_hView, nullptr, FALSE);
    InvalidateRect(g_hDash, nullptr, FALSE);
}
static void MapJump(int y) {
    Geo g = GetGeo();
    int mh = g.H - g.hdr;
    if (mh <= 0 || !Size()) return;
    double f = std::max(0.0, std::min(1.0, (double)(y - g.hdr) / mh));
    uint64_t row = (uint64_t)(f * TotalRows());
    ScrollTo(row > (uint64_t)g.rows / 2 ? row - g.rows / 2 : 0);
}

static LRESULT CALLBACK ViewProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: return BufferedPaint(h, PaintView);
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS | DLGC_WANTCHARS | DLGC_WANTARROWS | DLGC_WANTTAB;
    case WM_SETFOCUS: case WM_KILLFOCUS: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_SIZE: UpdateScroll(); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_KEYDOWN: OnViewKey(wp); return 0;
    case WM_CHAR: OnViewChar((wchar_t)wp); return 0;
    case WM_VSCROLL: {
        Geo g = GetGeo();
        uint64_t mt = MaxTop(g);
        bool scaled = mt + g.rows >= 0x7FFF0000ULL;
        SCROLLINFO si = { sizeof(si), SIF_ALL };
        GetScrollInfo(h, SB_VERT, &si);
        uint64_t t = g_top;
        switch (LOWORD(wp)) {
        case SB_LINEUP: t = t ? t - 1 : 0; break;
        case SB_LINEDOWN: t++; break;
        case SB_PAGEUP: t = t > (uint64_t)g.rows ? t - g.rows : 0; break;
        case SB_PAGEDOWN: t += g.rows; break;
        case SB_TOP: t = 0; break;
        case SB_BOTTOM: t = mt; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION:
            t = scaled ? (uint64_t)((double)si.nTrackPos / kScrollScale * mt) : (uint64_t)si.nTrackPos;
            break;
        }
        ScrollTo(t);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        if (GetKeyState(VK_CONTROL) < 0) {   // zoom de la letra
            extern void SetHexFont(int px);
            SetHexFont(g_fontPx + (d > 0 ? 1 : -1));
            return 0;
        }
        int lines = -d / WHEEL_DELTA * 3;
        if (!lines) lines = d > 0 ? -1 : 1;
        ScrollTo(lines < 0 ? (g_top > (uint64_t)-lines ? g_top + lines : 0) : g_top + lines);
        return 0;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        SetFocus(h);
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        Geo g = GetGeo();
        if (x >= g.mapX) { g_mapDrag = true; SetCapture(h); MapJump(y); return 0; }
        if (y < g.hdr) return 0;
        uint64_t pos;
        int pane, nib;
        HitTest(x, y, pos, pane, nib);
        g_pane = pane;
        g_textRunEnd = UINT64_MAX;
        if (m == WM_LBUTTONDBLCLK && pos < Size()) {   // doble clic: selecciona la palabra/cadena de texto
            Reader R = g_doc.R();
            if (PrintableA((uint8_t)R.Byte(pos))) {
                uint64_t a = pos, b = pos;
                while (a > 0 && pos - a < 4096 && PrintableA((uint8_t)R.Byte(a - 1))) a--;
                while (b < Size() && b - pos < 4096 && PrintableA((uint8_t)R.Byte(b))) b++;
                SelectRange(a, b - a, false);
                return 0;
            }
        }
        if (GetKeyState(VK_SHIFT) < 0) {
            uint64_t a = g_anchor;
            g_caret = pos >= a ? std::min(pos + 1, Size()) : pos;
        } else {
            g_caret = g_anchor = pos;
            g_nib = pane == 0 ? nib : 0;
        }
        g_dragByte = pos;
        g_drag = true;
        SetCapture(h);
        UpdateAll();
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (g_mapDrag) { MapJump(y); return 0; }
        if (!g_drag) return 0;
        Geo g = GetGeo();
        if (y < g.hdr && g_top) ScrollTo(g_top - 1);
        else if (y > g.H && g_top < MaxTop(g)) ScrollTo(g_top + 1);
        uint64_t pos;
        int pane, nib;
        HitTest(x, std::min(std::max(y, g.hdr), g.H - 1), pos, pane, nib);
        if (pos == g_dragByte && g_anchor == g_caret) return 0;
        if (pos >= g_dragByte) { g_anchor = g_dragByte; g_caret = std::min(pos + 1, Size()); }
        else { g_anchor = std::min(g_dragByte + 1, Size()); g_caret = pos; }
        g_nib = 0;
        UpdateAll();
        return 0;
    }
    case WM_LBUTTONUP: g_drag = false; g_mapDrag = false; ReleaseCapture(); return 0;
    case WM_RBUTTONDOWN: {
        SetFocus(h);
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        Geo g = GetGeo();
        if (x < g.mapX && y >= g.hdr) {
            uint64_t pos;
            int pane, nib;
            HitTest(x, y, pos, pane, nib);
            if (!(HasSel() && pos >= SelStart() && pos < SelEnd())) { g_caret = g_anchor = pos; g_pane = pane; g_nib = 0; UpdateAll(); }
        }
        return 0;
    }
    case WM_CONTEXTMENU: { POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }; if (pt.x == -1) GetCursorPos(&pt); ShowMenu(pt); return 0; }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            Geo g = GetGeo();
            SetCursor(LoadCursor(nullptr, pt.x >= g.mapX ? IDC_HAND : pt.y < g.hdr ? IDC_ARROW : IDC_IBEAM));
            return TRUE;
        }
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void SetHexFont(int px) {
    px = std::max(10, std::min(32, px));
    g_fontPx = px;
    if (g_hHex) DeleteObject(g_hHex);
    if (g_hHexB) DeleteObject(g_hHexB);
    g_hHex = CreateFontW(-S(px), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    g_hHexB = CreateFontW(-S(px), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    HDC dc = GetDC(nullptr);
    HGDIOBJ o = SelectObject(dc, g_hHex);
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    SIZE sz;
    GetTextExtentPoint32W(dc, L"0", 1, &sz);
    g_cw = sz.cx;
    g_ch = tm.tmHeight + S(2);
    SelectObject(dc, o);
    ReleaseDC(nullptr, dc);
    SaveSettings();
    if (g_hView) { EnsureVisible(g_caret); UpdateAll(); }
}

// ---------------------------------------------------------------------
//  Listas (inspector, cadenas, info) con el fondo del kit
// ---------------------------------------------------------------------
static LRESULT ListCD(NMLVCUSTOMDRAW* cd, HWND lv) {
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT: DrawListLogo(cd->nmcd); return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT:
        DrawRowBg(cd->nmcd);
        cd->clrTextBk = g_logoBg ? CLR_NONE : K_PANEL;
        if (lv == g_hInfo) {
            int i = (int)cd->nmcd.lItemlParam;
            if (i >= 0 && i < (int)g_info.size() && g_info[i].k.compare(0, 2, L"\u2500\u2500") == 0) { cd->clrText = K_ACCENT; return CDRF_NEWFONT | CDRF_NOTIFYSUBITEMDRAW; }
        }
        return CDRF_NOTIFYSUBITEMDRAW;
    case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
        int c = cd->iSubItem, i = (int)cd->nmcd.dwItemSpec;
        if (lv == g_hInsp) cd->clrText = c == 0 ? K_DIM : (i >= IN_I8 && i <= IN_F64 ? K_CYAN : K_TEXT);
        else if (lv == g_hStrList) cd->clrText = c == 0 ? RGB(96, 128, 190) : c == 1 ? K_MAGENTA : c == 2 ? K_DIM : K_TEXT;
        else {
            int k = (int)cd->nmcd.lItemlParam;
            bool head = k >= 0 && k < (int)g_info.size() && g_info[k].k.compare(0, 2, L"\u2500\u2500") == 0;
            bool jump = k >= 0 && k < (int)g_info.size() && g_info[k].off >= 0;
            bool warn = k >= 0 && k < (int)g_info.size() && g_info[k].v.find(L"\u26A0") != std::wstring::npos;
            cd->clrText = head ? K_ACCENT : c == 0 ? K_TEXT2 : warn ? K_ORANGE : jump ? K_AQUA : K_TEXT;
        }
        return CDRF_NEWFONT;
    }
    }
    return CDRF_DODEFAULT;
}

static void StrDispInfo(NMLVDISPINFOW* di) {
    if (!(di->item.mask & LVIF_TEXT)) return;
    int i = di->item.iItem;
    if (i < 0 || i >= (int)g_strView.size()) return;
    const StrHit& s = g_strs[g_strView[i]];
    std::wstring t;
    switch (di->item.iSubItem) {
    case 0: t = Fmt(L"%08llX", (unsigned long long)s.off); break;
    case 1: t = s.wide ? L"UTF-16" : L"ASCII"; break;
    case 2: t = std::to_wstring(s.wide ? s.len / 2 : s.len); break;
    case 3: t = Utf8ToW(s.txt); if (s.txt.size() >= 300) t += L"\u2026"; break;
    }
    lstrcpynW(di->item.pszText, t.c_str(), di->item.cchTextMax);
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static int g_tab = 0;
static void ShowTab(int t) {
    g_tab = t;
    ShowWindow(g_hBE, t == 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hInsp, t == 0 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hStrFilter, t == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hStrMin, t == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hStrExtract, t == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hStrList, t == 1 ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hInfo, t == 2 ? SW_SHOW : SW_HIDE);
}

static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}
static HWND MakeList(int id, std::initializer_list<std::pair<const wchar_t*, int>> cols, DWORD extra = 0) {
    HWND h = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL | WS_TABSTOP | extra, id);
    ListView_SetExtendedListViewStyle(h, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    int i = 0;
    for (auto& c : cols) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH;
        lc.pszText = (LPWSTR)c.first;
        lc.cx = S(c.second);
        ListView_InsertColumn(h, i++, &lc);
    }
    SetListLogo(h, K_PANEL, 0, 0);
    return h;
}

static void CreateControls() {
    g_hOpen = MakeChild(L"BUTTON", L"\U0001F4C2 Abrir...", BS_PUSHBUTTON, IDC_OPEN);
    g_hNew = MakeChild(L"BUTTON", L"Nuevo", BS_PUSHBUTTON, IDC_NEW);
    g_hSave = MakeChild(L"BUTTON", L"\U0001F4BE Guardar", BS_PUSHBUTTON, IDC_SAVE);
    g_hSaveAs = MakeChild(L"BUTTON", L"Guardar como...", BS_PUSHBUTTON, IDC_SAVEAS);
    g_hUndo = MakeChild(L"BUTTON", L"\u21B6 Deshacer", BS_PUSHBUTTON, IDC_UNDO);
    g_hRedo = MakeChild(L"BUTTON", L"\u21B7 Rehacer", BS_PUSHBUTTON, IDC_REDO);
    g_hLblCols = MakeChild(L"STATIC", L"Columnas:", SS_RIGHT, IDC_LBLCOLS);
    g_hCols = MakeChild(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL, IDC_COLS);
    for (const wchar_t* s : { L"8", L"16", L"24", L"32", L"Auto" }) SendMessageW(g_hCols, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hCols, CB_SETCURSEL, g_bprSetting == 0 ? 4 : g_bprSetting / 8 - 1, 0);
    g_hMode = MakeChild(L"BUTTON", L"Modo: SOBRESCRIBIR", BS_PUSHBUTTON, IDC_MODE);
    g_hHelp = MakeChild(L"BUTTON", L"?", BS_PUSHBUTTON, IDC_HELPBTN);

    g_hLblFind = MakeChild(L"STATIC", L"Buscar:", SS_LEFT, IDC_LBLFIND);
    g_hFind = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_FIND, WS_EX_CLIENTEDGE);
    SendMessageW(g_hFind, EM_SETCUEBANNER, TRUE, (LPARAM)L"texto, o hex: 4D 5A ?? 00   (Ctrl+F, F3)");
    g_hFindType = MakeChild(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_FINDTYPE);
    for (const wchar_t* s : { L"Texto (UTF-8)", L"Texto UTF-16", L"Hex (?? = cualquiera)", L"Entero 32 bits", L"Entero 64 bits", L"Entero 16 bits" })
        SendMessageW(g_hFindType, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hFindType, CB_SETCURSEL, 0, 0);
    g_hICase = MakeChild(L"BUTTON", L"Ignorar mayúsculas", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_ICASE);
    SendMessageW(g_hICase, BM_SETCHECK, BST_CHECKED, 0);
    g_hPrev = MakeChild(L"BUTTON", L"\u25C0", BS_PUSHBUTTON, IDC_PREV);
    g_hNext = MakeChild(L"BUTTON", L"Siguiente \u25B6", BS_PUSHBUTTON, IDC_NEXT);
    g_hCount = MakeChild(L"BUTTON", L"Contar", BS_PUSHBUTTON, IDC_COUNT);
    g_hLblGoto = MakeChild(L"STATIC", L"Ir a:", SS_RIGHT, IDC_LBLGOTO);
    g_hGoto = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_GOTO, WS_EX_CLIENTEDGE);
    SendMessageW(g_hGoto, EM_SETCUEBANNER, TRUE, (LPARAM)L"0x1F00 \u00b7 7936 \u00b7 +16 \u00b7 50%");
    g_hGo = MakeChild(L"BUTTON", L"Ir", BS_PUSHBUTTON, IDC_GO);

    g_hDash = CreateWindowExW(0, L"EHDash", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_DASH, g_hInst, nullptr);
    g_hView = CreateWindowExW(0, L"EHView", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_VIEW, g_hInst, nullptr);
    if (g_kBuild >= 17763) SetWindowTheme(g_hView, L"DarkMode_Explorer", nullptr);   // barra de desplazamiento oscura

    g_hTabs = MakeChild(WC_TABCONTROLW, L"", WS_TABSTOP, IDC_TABS);
    const wchar_t* tabs[] = { L"Inspector", L"Cadenas", L"Info / PE" };
    for (int i = 0; i < 3; ++i) { TCITEMW ti = {}; ti.mask = TCIF_TEXT; ti.pszText = (LPWSTR)tabs[i]; TabCtrl_InsertItem(g_hTabs, i, &ti); }
    g_hBE = MakeChild(L"BUTTON", L"Big-endian (orden de red / Motorola)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_BE);
    SendMessageW(g_hBE, BM_SETCHECK, g_be ? BST_CHECKED : BST_UNCHECKED, 0);
    g_hInsp = MakeList(IDC_INSP, { { L"Tipo", 120 }, { L"Valor  (doble clic en un número para cambiarlo)", 300 } });
    for (int i = 0; i < kInspN; ++i) {
        LVITEMW it = {};
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = (LPWSTR)kInspName[i];
        ListView_InsertItem(g_hInsp, &it);
    }
    g_hStrFilter = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_STRFILTER, WS_EX_CLIENTEDGE);
    SendMessageW(g_hStrFilter, EM_SETCUEBANNER, TRUE, (LPARAM)L"filtrar: http, .dll, password...");
    g_hStrMin = MakeChild(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_STRMIN);
    for (const wchar_t* s : { L"mín. 4", L"mín. 5", L"mín. 6", L"mín. 8", L"mín. 10", L"mín. 16" }) SendMessageW(g_hStrMin, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hStrMin, CB_SETCURSEL, 1, 0);
    g_hStrExtract = MakeChild(L"BUTTON", L"Extraer", BS_PUSHBUTTON, IDC_STREXTRACT);
    g_hStrList = MakeList(IDC_STRLIST, { { L"Offset", 86 }, { L"Tipo", 58 }, { L"Largo", 50 }, { L"Texto", 600 } }, LVS_OWNERDATA);
    g_hInfo = MakeList(IDC_INFO, { { L"Campo", 130 }, { L"Valor  (doble clic: ir al offset)", 520 } });
    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    ShowTab(0);
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom, pad = S(10), bh = S(30), gap = S(6);
    int x = pad, y = pad;
    auto put = [&](HWND h, int w, int hh = 0, int dy = 0) { MoveWindow(h, x, y + dy, S(w), hh ? hh : bh, TRUE); x += S(w) + gap; };
    put(g_hOpen, 108); put(g_hNew, 72); put(g_hSave, 108); put(g_hSaveAs, 128);
    x += S(10);
    put(g_hUndo, 104); put(g_hRedo, 96);
    x += S(10);
    put(g_hLblCols, 72, S(22), S(6)); put(g_hCols, 72, S(200), S(2));
    put(g_hMode, 170);
    MoveWindow(g_hHelp, W - pad - S(34), y, S(34), bh, TRUE);
    y += bh + gap + S(2);
    x = pad;
    put(g_hLblFind, 52, S(22), S(6));
    int fw = std::max(160, std::min(380, (int)((W - S(900)) / g_scale) + 220));
    put(g_hFind, fw, S(30));
    put(g_hFindType, 168, S(240), S(2));
    put(g_hICase, 150, S(26), S(2));
    put(g_hPrev, 36); put(g_hNext, 104); put(g_hCount, 70);
    int gx = W - pad - S(46);
    MoveWindow(g_hGo, gx, y, S(46), bh, TRUE);
    MoveWindow(g_hGoto, gx - gap - S(170), y, S(170), S(30), TRUE);
    MoveWindow(g_hLblGoto, gx - gap - S(170) - S(44), y + S(6), S(40), S(22), TRUE);
    y += bh + gap + S(2);
    int dashH = S(96);
    MoveWindow(g_hDash, pad, y, W - 2 * pad, dashH, TRUE);
    y += dashH + gap + S(2);
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int stH = sr.bottom - sr.top, bottom = H - stH - S(6);
    int rpw = std::min(S(430), std::max(S(300), (W - 2 * pad) * 32 / 100));
    int vw = W - 2 * pad - rpw - gap;
    MoveWindow(g_hView, pad, y, vw, bottom - y, TRUE);
    int rx = pad + vw + gap, ry = y;
    MoveWindow(g_hTabs, rx, ry, rpw, S(30), TRUE);
    ry += S(34);
    MoveWindow(g_hBE, rx, ry, rpw, S(24), TRUE);
    MoveWindow(g_hInsp, rx, ry + S(28), rpw, bottom - ry - S(28), TRUE);
    MoveWindow(g_hStrFilter, rx, ry, rpw - S(96) - S(76) - 2 * gap, S(28), TRUE);
    MoveWindow(g_hStrMin, rx + rpw - S(96) - S(76) - gap, ry, S(76), S(200), TRUE);
    MoveWindow(g_hStrExtract, rx + rpw - S(96), ry - S(1), S(96), S(30), TRUE);
    MoveWindow(g_hStrList, rx, ry + S(34), rpw, bottom - ry - S(34), TRUE);
    MoveWindow(g_hInfo, rx, ry, rpw, bottom - ry, TRUE);
    int parts[6];
    parts[0] = S(160);
    parts[1] = parts[0] + S(170);
    parts[2] = parts[1] + S(90);
    parts[3] = parts[2] + S(120);
    parts[4] = std::max(parts[3] + S(100), W - S(240));
    parts[5] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 6, (LPARAM)parts);
}

static void ShowHelp() {
    MessageBoxW(g_hWnd,
        L"EDITAR\n"
        L"  Escribe 0-9 A-F en la zona hex, o letras en la zona de texto (Tab cambia).\n"
        L"  Ins: SOBRESCRIBIR (reemplaza)  /  INSERTAR (mete bytes en medio).\n"
        L"  Supr / Retroceso borran bytes. Lo cambiado sale en amarillo.\n"
        L"  Ctrl+Z deshacer, Ctrl+Y rehacer. Ctrl+S guarda.\n\n"
        L"MOVERSE\n"
        L"  Flechas, RePág/AvPág, Inicio/Fin, Ctrl+Inicio/Fin. Ctrl+G: ir a offset\n"
        L"  (0x1F00, 1F00h, 7936, +16, -0x10, 50%).  Ctrl+rueda: tamaño de letra.\n"
        L"  La barra de colores de la derecha es la entropía: clic para saltar.\n"
        L"  Azul = texto/ceros, verde = código, amarillo/rojo = comprimido o cifrado.\n\n"
        L"SELECCIONAR Y COPIAR\n"
        L"  Shift+flechas o arrastrar. Doble clic selecciona un texto.\n"
        L"  Ctrl+C copia en hex; clic derecho: como C, Python, Base64, texto;\n"
        L"  hashes, rellenar, insertar bytes, exportar.\n\n"
        L"BUSCAR (Ctrl+F, F3 siguiente, Shift+F3 anterior)\n"
        L"  Texto, UTF-16, hex con comodines (4D 5A ?? 00) o números.\n"
        L"  Las coincidencias en pantalla se marcan en verde.\n\n"
        L"PANEL DERECHO\n"
        L"  Inspector: el valor bajo el cursor como int, float, fechas, GUID...\n"
        L"  Cadenas: textos dentro del archivo (como strings.exe). Clic = ir.\n"
        L"  Info / PE: tipo de archivo y, en .exe/.dll, secciones con entropía,\n"
        L"  firma digital y overlay.\n\n"
        L"Archivos de varios GB abren al instante (se leen del disco según se ven).",
        L"EditorHex \u2014 ayuda", MB_ICONINFORMATION);
}

static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_OPEN: OpenDialog(); break;
    case IDC_NEW: NewFile(); break;
    case IDC_SAVE: Save(); break;
    case IDC_SAVEAS: SaveAsDialog(); break;
    case IDC_UNDO: DoUndo(false); SetFocus(g_hView); break;
    case IDC_REDO: DoUndo(true); SetFocus(g_hView); break;
    case IDC_MODE: g_insert = !g_insert; SetFocus(g_hView); break;
    case IDC_HELPBTN: ShowHelp(); break;
    case IDC_COLS:
        if (code == CBN_SELCHANGE) {
            int s = (int)SendMessageW(g_hCols, CB_GETCURSEL, 0, 0);
            g_bprSetting = s == 4 ? 0 : (s + 1) * 8;
            SaveSettings();
            GetGeo();
            EnsureVisible(g_caret);
            SetFocus(g_hView);
        }
        break;
    case IDC_PREV: StartSearch(-1); break;
    case IDC_NEXT: StartSearch(1); break;
    case IDC_COUNT: StartSearch(0); break;
    case IDC_GO: GoTo(); break;
    case IDC_FINDTYPE: case IDC_ICASE: if (g_patOn) { Pat P; std::wstring e; if (BuildPattern(P, e)) g_pat = P; InvalidateRect(g_hView, nullptr, FALSE); } break;
    case IDC_BE: if (code == BN_CLICKED) { g_be = Checked(g_hBE); SaveSettings(); } break;
    case IDC_STREXTRACT: StartStrings(); break;
    case IDC_STRFILTER: if (code == EN_CHANGE) { g_strFilter = Lower(GetText(g_hStrFilter)); RebuildStrView(); } return;
    case IDC_STRMIN: if (code == CBN_SELCHANGE) StartStrings(); break;
    }
    UpdateAll();
}

static LRESULT OnNotify(NMHDR* nh) {
    if (nh->hwndFrom == g_hTabs && nh->code == TCN_SELCHANGE) { ShowTab(TabCtrl_GetCurSel(g_hTabs)); return 0; }
    if (nh->code == NM_CUSTOMDRAW && (nh->hwndFrom == g_hInsp || nh->hwndFrom == g_hStrList || nh->hwndFrom == g_hInfo))
        return ListCD((NMLVCUSTOMDRAW*)nh, nh->hwndFrom);
    if (nh->hwndFrom == g_hStrList) {
        if (nh->code == LVN_GETDISPINFOW) { StrDispInfo((NMLVDISPINFOW*)nh); return 0; }
        if (nh->code == LVN_ITEMCHANGED) {
            auto* lv = (NMLISTVIEW*)nh;
            if ((lv->uNewState & LVIS_SELECTED) && lv->iItem >= 0 && lv->iItem < (int)g_strView.size()) {
                const StrHit& s = g_strs[g_strView[lv->iItem]];
                g_pane = 1;
                SelectRange(s.off, s.len);
            }
            return 0;
        }
        if (nh->code == LVN_ODFINDITEMW) return -1;
    }
    if (nh->hwndFrom == g_hInsp && nh->code == NM_DBLCLK) { EditInspector(((NMITEMACTIVATE*)nh)->iItem); UpdateAll(); return 0; }
    if (nh->hwndFrom == g_hInfo && (nh->code == NM_DBLCLK || nh->code == NM_CLICK)) {
        int i = ((NMITEMACTIVATE*)nh)->iItem;
        if (i >= 0) {
            LVITEMW it = {};
            it.mask = LVIF_PARAM;
            it.iItem = i;
            ListView_GetItem(g_hInfo, &it);
            int k = (int)it.lParam;
            if (k >= 0 && k < (int)g_info.size() && g_info[k].off >= 0 && (nh->code == NM_DBLCLK || true))
                SelectRange((uint64_t)g_info[k].off, std::min<uint64_t>(g_info[k].len, Size() - std::min<uint64_t>(Size(), g_info[k].off)));
        }
        return 0;
    }
    return 0;
}

static bool PreTranslate(MSG& m) {
    if (g_modal) return false;
    if (m.message != WM_KEYDOWN && m.message != WM_SYSKEYDOWN) return false;
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    WPARAM k = m.wParam;
    if (ctrl && k == 'O') { OpenDialog(); UpdateAll(); return true; }
    if (ctrl && k == 'N') { NewFile(); return true; }
    if (ctrl && k == 'S') { if (shift) SaveAsDialog(); else Save(); UpdateAll(); return true; }
    if (ctrl && k == 'F') { SetFocus(g_hFind); SendMessageW(g_hFind, EM_SETSEL, 0, -1); return true; }
    if (ctrl && k == 'G') { SetFocus(g_hGoto); SendMessageW(g_hGoto, EM_SETSEL, 0, -1); return true; }
    if (k == VK_F3) { StartSearch(shift ? -1 : 1); return true; }
    if (ctrl && (k == VK_OEM_PLUS || k == VK_ADD)) { SetHexFont(g_fontPx + 1); return true; }
    if (ctrl && (k == VK_OEM_MINUS || k == VK_SUBTRACT)) { SetHexFont(g_fontPx - 1); return true; }
    if (k == VK_RETURN) {
        if (m.hwnd == g_hFind) { StartSearch(shift ? -1 : 1); return true; }
        if (m.hwnd == g_hGoto) { GoTo(); return true; }
    }
    if (k == VK_ESCAPE && m.hwnd != g_hView && (m.hwnd == g_hFind || m.hwnd == g_hGoto || m.hwnd == g_hStrFilter)) { SetFocus(g_hView); return true; }
    if (ctrl && k == 'A') {
        wchar_t cls[16] = {};
        GetClassNameW(m.hwnd, cls, 16);
        if (!lstrcmpiW(cls, L"Edit")) { SendMessageW(m.hwnd, EM_SETSEL, 0, -1); return true; }
    }
    return false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        DragAcceptFiles(h, TRUE);
        SetTimer(h, TIMER_UI, 300, nullptr);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(1100); mm->ptMinTrackSize.y = S(600); return 0; }
    case WM_TIMER:
        if (wp == TIMER_ENT) {
            KillTimer(h, TIMER_ENT);
            if (g_entDirty) { StartEntropy(); }
            return 0;
        }
        if (g_tSearch.running || g_tStrings.running) UpdateStatus();
        return 0;
    case WM_APP_FOUND: {
        std::unique_ptr<FindRes> r((FindRes*)lp);
        if ((int)wp != g_genSearch) return 0;
        if (r->cancelled) g_msg = L"Búsqueda cancelada";
        else if (r->mode == 0) {
            g_msg = r->count ? Fmt(L"%s coincidencias", Num(r->count).c_str()) : L"No se encontró";
            if (r->count) {
                std::wstring list;
                for (size_t i = 0; i < r->firsts.size() && i < 12; ++i) list += Fmt(L"0x%llX  ", (unsigned long long)r->firsts[i]);
                g_msg += L":  " + list + (r->count > 12 ? L"..." : L"");
                SelectRange(r->firsts[0], g_pat.Len());
            }
        } else if (r->pos == UINT64_MAX) { g_msg = L"No se encontró \u00ab" + GetText(g_hFind) + L"\u00bb"; MessageBeep(MB_ICONASTERISK); }
        else {
            SelectRange(r->pos, g_pat.Len());
            g_msg = Fmt(L"Encontrado en 0x%llX (%s)", (unsigned long long)r->pos, Num(r->pos).c_str()) + (r->wrapped ? L"  \u00b7  dio la vuelta al archivo" : L"");
        }
        UpdateAll();
        return 0;
    }
    case WM_APP_STRINGS: {
        std::unique_ptr<StrBatch> b((StrBatch*)lp);
        if ((int)wp != g_genStrings) return 0;
        size_t old = g_strs.size();
        for (auto& s : b->v) g_strs.push_back(std::move(s));
        for (size_t i = old; i < g_strs.size(); ++i) if (StrMatch(g_strs[i])) g_strView.push_back((uint32_t)i);
        ListView_SetItemCountEx(g_hStrList, (int)g_strView.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
        if (b->done) { g_strDone = true; g_strCapped = b->capped; }
        UpdateStrTab();
        return 0;
    }
    case WM_APP_ENTROPY: {
        std::unique_ptr<EntRes> r((EntRes*)lp);
        if ((int)wp != g_genEnt) return 0;
        bool first = g_entTotal < 0;
        g_ent = r->e;
        g_entZero = r->zero;
        g_entTotal = r->total;
        g_entZeroFrac = r->zeroFrac;
        if (first) RebuildInfo();
        else for (size_t i = 0; i < g_info.size(); ++i) if (g_info[i].k == L"Entropía") {
            g_info[i].v = Fmt(L"%.3f / 8  \u00b7  %s", g_entTotal, EntropyVerdict(g_entTotal, g_entZeroFrac).c_str());
            ListView_SetItemText(g_hInfo, (int)i, 1, (LPWSTR)g_info[i].v.c_str());
        }
        InvalidateRect(g_hView, nullptr, FALSE);
        InvalidateRect(g_hDash, nullptr, FALSE);
        return 0;
    }
    case WM_APP_TASKEND: UpdateStrTab(); UpdateStatus(); return 0;
    case WM_DROPFILES: {
        HDROP d = (HDROP)wp;
        wchar_t p[MAX_PATH * 2] = {};
        DragQueryFileW(d, 0, p, MAX_PATH * 2);
        DragFinish(d);
        DWORD a = GetFileAttributesW(p);
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY) && ConfirmDiscard()) OpenFile(p);
        return 0;
    }
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY: return OnNotify((NMHDR*)lp);
    case WM_COMMAND: OnCommand(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_CLOSE:
        if (g_modal) return 0;
        if (!ConfirmDiscard()) return 0;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        StopAll();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Modo prueba del motor (sin ventana):
//  EditorHex.exe /selftest informe.txt archivo
//  Hace ediciones aleatorias en el documento y en una copia en memoria,
//  las compara, prueba deshacer/rehacer, guardar, buscar, cadenas y tipo.
// ---------------------------------------------------------------------
static int SelfTest(const std::wstring& report, const std::wstring& file) {
    std::wstring o;
    int fails = 0;
    auto check = [&](bool ok, const std::wstring& what) { o += (ok ? L"OK    " : L"FALLA ") + what + L"\r\n"; if (!ok) fails++; };
    std::wstring err;
    if (!g_doc.Open(file, err)) { o = L"no abre: " + err; fails = 1; }
    else {
        std::vector<uint8_t> ref((size_t)g_doc.Size());
        g_doc.R().Read(0, ref.data(), ref.size());
        auto same = [&]() {
            if (g_doc.Size() != ref.size()) return false;
            std::vector<uint8_t> cur(ref.size());
            g_doc.R().Read(0, cur.data(), cur.size());
            return cur == ref;
        };
        check(same(), Fmt(L"lectura inicial (%llu bytes)", (unsigned long long)ref.size()));
        uint32_t seed = 12345;
        auto rnd = [&]() { seed = seed * 1103515245u + 12345u; return (seed >> 8) & 0xFFFFFF; };
        std::vector<std::vector<uint8_t>> hist;
        hist.push_back(ref);
        bool allOk = true;
        for (int i = 0; i < 1000; ++i) {
            uint64_t pos = ref.empty() ? 0 : rnd() % (ref.size() + 1);
            int op = rnd() % 3;
            size_t n = 1 + rnd() % 40;
            std::vector<uint8_t> d(n);
            for (auto& b : d) b = (uint8_t)rnd();
            if (op == 0) {   // sobrescribir
                uint64_t del = std::min<uint64_t>(n, ref.size() - pos);
                g_doc.Splice(pos, del, d.data(), n, 0);
                ref.erase(ref.begin() + pos, ref.begin() + pos + del);
                ref.insert(ref.begin() + pos, d.begin(), d.end());
            } else if (op == 1) {   // insertar
                g_doc.Splice(pos, 0, d.data(), n, 0);
                ref.insert(ref.begin() + pos, d.begin(), d.end());
            } else {   // borrar
                uint64_t del = std::min<uint64_t>(n, ref.size() - pos);
                if (!del) continue;
                g_doc.Splice(pos, del, nullptr, 0, 0);
                ref.erase(ref.begin() + pos, ref.begin() + pos + del);
            }
            if (i < 200) hist.push_back(ref);
            if (i % 250 == 0 && !same()) allOk = false;
        }
        check(allOk && same(), Fmt(L"1000 ediciones aleatorias iguales a la copia en memoria (%llu trozos)", (unsigned long long)g_doc.ps.p.size()));
        // Nibbles: 2 escrituras al mismo byte con mergeKey = 1 paso de deshacer
        size_t undoBefore = g_doc.undo.size();
        uint8_t a = 0xA0, b = 0xAB;
        g_doc.Splice(0, 1, &a, 1, 0, 777);
        g_doc.Splice(0, 1, &b, 1, 0, 777);
        if (!ref.empty()) ref[0] = 0xAB; else ref.push_back(0xAB);
        check(same() && g_doc.undo.size() == undoBefore + 1, L"dos nibbles del mismo byte = un solo paso de deshacer");
        uint64_t c = 0;
        g_doc.Undo(c);
        // Deshacer todo hasta el principio
        while (g_doc.Undo(c)) {}
        ref = hist[0];
        check(same(), L"deshacer todo devuelve el archivo original");
        int redos = 0;
        while (g_doc.Redo(c)) redos++;
        check(redos > 0, Fmt(L"rehacer %d pasos", redos));
        // Guardar con tamaño distinto (reemplazo)
        std::wstring tmp = file + L".selftest.bin";
        std::vector<uint8_t> cur(g_doc.Size());
        g_doc.R().Read(0, cur.data(), cur.size());
        CopyFileW(file.c_str(), tmp.c_str(), FALSE);
        g_doc.Open(tmp, err);
        uint8_t x[3] = { 1, 2, 3 };
        g_doc.Splice(5, 0, x, 3, 0);
        // (sin ventana: guardado directo igual que SaveTo)
        {
            std::wstring t2 = tmp + L".ehtmp";
            HANDLE f = CreateFileW(t2.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            std::atomic<double> p{ 0 };
            std::atomic<bool> cn{ false };
            auto snap = g_doc.Snap();
            WriteRange(snap->R(), 0, snap->ps.size, f, p, cn, err);
            CloseHandle(f);
            g_doc.CloseMap();
            BOOL ok = ReplaceFileW(tmp.c_str(), t2.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr);
            g_doc.Open(tmp, err);
            std::vector<uint8_t> orig2(hist[0]);
            orig2.insert(orig2.begin() + std::min<size_t>(5, orig2.size()), x, x + 3);
            std::vector<uint8_t> disk(g_doc.Size());
            g_doc.R().Read(0, disk.data(), disk.size());
            check(ok && disk == orig2, L"guardar insertando 3 bytes (archivo nuevo + reemplazo)");
        }
        // Guardar en el sitio (mismo tamaño)
        {
            uint8_t y[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
            g_doc.Splice(10, 4, y, 4, 0);
            HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
            auto snap = g_doc.Snap();
            for (size_t i = 0; i < snap->ps.p.size(); ++i) {
                if (!snap->ps.p[i].src) continue;
                LARGE_INTEGER li;
                li.QuadPart = (LONGLONG)snap->ps.st[i];
                SetFilePointerEx(f, li, nullptr, FILE_BEGIN);
                DWORD w;
                WriteFile(f, snap->add.data() + snap->ps.p[i].off, (DWORD)snap->ps.p[i].len, &w, nullptr);
            }
            CloseHandle(f);
            g_doc.Open(tmp, err);
            uint8_t z[4] = {};
            g_doc.R().Read(10, z, 4);
            check(!memcmp(y, z, 4), L"guardar en el sitio (mismo tamaño) escribe DE AD BE EF en 0x0A");
        }
        g_doc.CloseMap();
        DeleteFileW(tmp.c_str());
        // Búsqueda
        g_doc.Open(file, err);
        Task t;
        {
            Pat P;
            const char* s = "This program cannot be run in DOS mode";
            P.b.assign(s, s + strlen(s));
            P.m.assign(P.b.size(), 0xFF);
            P.icase = true;
            for (auto& ch : P.b) ch = (uint8_t)toupper(ch);
            PatPrepare(P);
            uint64_t r = SearchRange(g_doc.R(), P, 0, g_doc.Size(), true, t, 0, 1);
            check(r != UINT64_MAX, Fmt(L"buscar texto sin distinguir mayúsculas: 0x%llX", (unsigned long long)r));
            std::vector<uint8_t> hb, hm;
            ParseHex(L"50 45 ?? 00", hb, &hm);
            P.b = hb;
            P.m = hm;
            P.icase = false;
            PatPrepare(P);
            uint64_t r2 = SearchRange(g_doc.R(), P, 0, g_doc.Size(), true, t, 0, 1);
            uint8_t h[0x40];
            g_doc.R().Read(0, h, 0x40);
            check(r2 == U32(h + 0x3C), Fmt(L"buscar hex con comodín 50 45 ?? 00 = cabecera PE en 0x%llX", (unsigned long long)r2));
            uint64_t r3 = SearchRange(g_doc.R(), P, 0, g_doc.Size(), false, t, 0, 1);
            check(r3 != UINT64_MAX && r3 >= r2, Fmt(L"buscar hacia atrás: última en 0x%llX", (unsigned long long)r3));
        }
        o += L"Tipo: " + DetectType(g_doc.R()) + L"\r\n";
        std::vector<InfoRow> info;
        BuildInfo(g_doc.R(), file, info);
        for (auto& r : info) o += L"   " + r.k + L" = " + r.v + (r.off >= 0 ? Fmt(L"   [0x%llX]", (unsigned long long)r.off) : L"") + L"\r\n";
        o += Fmt(L"Entropía total del archivo: %.3f\r\n", EntropyRange(g_doc.R(), 0, g_doc.Size()));
    }
    o = Fmt(L"Fallos: %d\r\n", fails) + o;
    std::string u = WToUtf8(o);
    HANDLE f = CreateFileW(report.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
    return fails;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    CrcInit();
    InitTables();
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 4 && EqualsI(argv[1], L"/selftest")) ExitProcess((UINT)SelfTest(argv[2], argv[3]));
    std::wstring startFile = argv && argc >= 2 ? argv[1] : L"";
    if (argv) LocalFree(argv);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES };
    InitCommonControlsEx(&icc);
    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);
    LoadSettings();
    g_cfBytes = RegisterClipboardFormatW(L"EditorHex.Bytes");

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
    SetHexFont(g_fontPx);

    DarkInit();
    LoadWallpaper();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"EditorHexMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW c2 = {};
    c2.cbSize = sizeof(c2);
    c2.hInstance = hInst;
    c2.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c2.lpfnWndProc = DashProc;
    c2.lpszClassName = L"EHDash";
    RegisterClassExW(&c2);
    c2.lpfnWndProc = ViewProc;
    c2.lpszClassName = L"EHView";
    c2.style = CS_DBLCLKS;
    c2.hCursor = LoadCursor(nullptr, IDC_IBEAM);
    RegisterClassExW(&c2);
    c2.lpfnWndProc = PromptProc;
    c2.lpszClassName = L"EHPrompt";
    c2.style = 0;
    c2.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c2.hIcon = wc.hIconSm;
    RegisterClassExW(&c2);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1400), (int)(wa.right - wa.left)), ht = std::min(S(860), (int)(wa.bottom - wa.top));
    HWND hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, wc.lpszClassName, L"EditorHex", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    g_doc.New();
    RefreshAnalysis(false);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    if (!startFile.empty()) OpenFile(startFile);
    else { g_msg = L"Abre un archivo (Ctrl+O o arrastrándolo) o escribe para crear uno"; }
    UpdateAll();
    SetFocus(g_hView);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (PreTranslate(msg)) continue;
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    StopAll();
    ExitProcess((UINT)msg.wParam);
}
