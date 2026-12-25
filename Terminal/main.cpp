// =====================================================================
//  Terminal - terminal avanzada tipo Terminator para Windows
//  Paneles divididos · pestañas · esquemas de color · transmitir a todos
//  buscar en el historial · PowerShell / CMD / WSL / Git Bash (ConPTY)
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include <windowsx.h>
#include "ui_oscuro.h"
#include "vt.h"
#include "pty.h"
#include "esquemas.h"

enum { WM_PTYDATA = WM_APP + 10, WM_PTYEXIT = WM_APP + 11 };
enum { TM_BLINK = 1, TM_AUTOSCROLL = 2, TM_STATUS = 3 };
enum { IDC_FIND = 500 };

// ---------------------------------------------------------------------
//  Ajustes
// ---------------------------------------------------------------------
static int g_scheme = 0;
static std::wstring g_fontName = L"Cascadia Mono";
static int g_fontPt = 12;
static int g_cursorStyle = 0;          // 0 bloque, 1 subrayado, 2 barra
static bool g_cursorBlink = true;
static bool g_useWall = true;
static int g_bgAlpha = 225;            // cuánto tapa el color del esquema al wallpaper (255 = sólido)
static int g_winAlpha = 255;           // transparencia de toda la ventana
static bool g_copyOnSelect = false;
static bool g_closeOnExit = true;
static bool g_pasteWarn = true;
static bool g_boldBright = true;
static int g_sbLines = 10000;
static int g_defProfile = 0;
static bool g_topmost = false;

static HFONT g_tf[4];                  // normal, negrita, cursiva, negrita cursiva
static int g_cw = 8, g_ch = 16;        // tamaño de celda
static HFONT g_hFontTitle, g_hFontIcon;
static HWND g_hTop, g_hStatus;
static bool g_fullscreen = false;
static WINDOWPLACEMENT g_wpPrev = { sizeof(g_wpPrev) };
static bool g_blinkOn = true;
static bool g_eatChar = false;
static wchar_t g_hiSur = 0;

static int PAD() { return S(6); }
static int SBW() { return S(8); }

// ---------------------------------------------------------------------
//  Dibujo común
// ---------------------------------------------------------------------
static void FillR(HDC dc, RECT r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }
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
static void Txt(HDC dc, const std::wstring& t, RECT r, COLORREF c, HFONT f, UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS) {
    HGDIOBJ of = SelectObject(dc, f);
    SetTextColor(dc, c);
    SetBkMode(dc, TRANSPARENT);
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
static COLORREF Mix(COLORREF a, COLORREF b, int k) {
    return RGB((GetRValue(a) * (256 - k) + GetRValue(b) * k) >> 8, (GetGValue(a) * (256 - k) + GetGValue(b) * k) >> 8, (GetBValue(a) * (256 - k) + GetBValue(b) * k) >> 8);
}
static void BlendFill(HDC dc, const RECT& r, COLORREF c, BYTE alpha) {
    static HDC bdc = nullptr;
    static uint32_t* bits = nullptr;
    if (!bdc) {
        BITMAPINFO bi = {};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), 1, 1, 1, 32, BI_RGB };
        HBITMAP b = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
        bdc = CreateCompatibleDC(nullptr);
        SelectObject(bdc, b);
    }
    *bits = 0xFF000000u | (GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c);
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, alpha, 0 };
    AlphaBlend(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, bdc, 0, 0, 1, 1, bf);
}

// ---------------------------------------------------------------------
//  Paneles, árbol de divisiones y pestañas
// ---------------------------------------------------------------------
struct Tab;
struct Match { int64_t line; int col, len; };
struct Pane {
    int id = 0;
    HWND hwnd = nullptr;
    Tab* tab = nullptr;
    Term term;
    std::shared_ptr<Pty> pty;
    int profile = 0;
    std::wstring startDir;
    int scroll = 0;                       // líneas hacia atrás en el historial (0 = en vivo)
    bool sel = false, selecting = false, selBlock = false;
    int64_t saL = 0, sbL = 0;             // selección: líneas (id estable) y columnas
    int saC = 0, sbC = 0;
    bool exited = false;
    DWORD exitCode = 0;
    int scheme = -1;                      // -1 = el global
    HWND find = nullptr;
    std::vector<Match> matches;
    int matchIdx = -1;
    std::wstring findText;
    ULONGLONG sizeUntil = 0;
    HBITMAP bg = nullptr;
    int bgW = 0, bgH = 0, bgKey = -1;
    ULONGLONG lastClick = 0;
    int clicks = 0;
    POINT clickPt = {};
    ULONGLONG bellUntil = 0;
    int64_t sbSeen = 0;
    bool mouseDown = false;
    int lastMouseCell = -1;
};
struct Node {
    Node* parent = nullptr;
    std::unique_ptr<Node> a, b;
    Pane* pane = nullptr;
    bool horiz = true;                    // true: hijos lado a lado (divisor vertical)
    double ratio = 0.5;
    RECT rc = {};
    bool Leaf() const { return pane != nullptr; }
};
struct Tab {
    int id = 0;
    std::unique_ptr<Node> root;
    std::vector<std::unique_ptr<Pane>> panes;
    Pane* focus = nullptr;
    Pane* zoom = nullptr;
    bool broadcast = false;
    bool bell = false;
    std::wstring name;                    // nombre puesto a mano
};
static std::vector<std::unique_ptr<Tab>> g_tabs;
static int g_cur = 0;
static int g_nextId = 1;
static Tab& T() { return *g_tabs[g_cur]; }
static Pane* FP() { return g_tabs.empty() ? nullptr : T().focus; }

static void Layout();
static void UpdateTitle();
static void SaveConfig();
static void ClosePane(Pane* p);
static void SwitchTab(int i);
static void SplitPane(Pane* p, bool horiz, int profile = -1);
static void NewTab(int profile, const std::wstring& dir = L"");

static const Scheme& SchemeOf(const Pane& p) { return kSchemes[(p.scheme >= 0 && p.scheme < kSchemeCount) ? p.scheme : g_scheme]; }
static Pane* PaneById(int id) {
    for (auto& t : g_tabs) for (auto& p : t->panes) if (p->id == id) return p.get();
    return nullptr;
}

// ---------------------------------------------------------------------
//  Fuente
// ---------------------------------------------------------------------
static void MakeFonts() {
    for (auto& f : g_tf) if (f) { DeleteObject(f); f = nullptr; }
    HDC dc = GetDC(nullptr);
    int h = -MulDiv(g_fontPt, GetDeviceCaps(dc, LOGPIXELSY), 72);
    for (int i = 0; i < 4; ++i)
        g_tf[i] = CreateFontW(h, 0, 0, 0, (i & 1) ? FW_BOLD : FW_NORMAL, (i & 2) ? TRUE : FALSE, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, g_fontName.c_str());
    HGDIOBJ o = SelectObject(dc, g_tf[0]);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    SIZE s;
    GetTextExtentPoint32W(dc, L"MMMMMMMMMM", 10, &s);
    g_cw = std::max(4, (int)((s.cx + 5) / 10));
    g_ch = std::max(8, (int)tm.tmHeight + (int)tm.tmExternalLeading);
    SelectObject(dc, o);
    ReleaseDC(nullptr, dc);
}

// ---------------------------------------------------------------------
//  Entrada hacia la shell
// ---------------------------------------------------------------------
static void ScrollToBottom(Pane* p) { if (p->scroll) { p->scroll = 0; InvalidateRect(p->hwnd, nullptr, FALSE); } }
static void SendRaw(Pane* p, const std::string& s) {
    if (!p || s.empty()) return;
    if (p->pty && !p->exited) p->pty->Write(s);
}
static void SendInput(Pane* p, const std::string& s) {
    if (!p) return;
    g_blinkOn = true;
    if (p->tab && p->tab->broadcast) {
        for (auto& q : p->tab->panes) { SendRaw(q.get(), s); ScrollToBottom(q.get()); }
    } else {
        SendRaw(p, s);
        ScrollToBottom(p);
    }
    if (p->sel && !p->selecting) { p->sel = false; InvalidateRect(p->hwnd, nullptr, FALSE); }
}
static void RestartPane(Pane* p);

// ---------------------------------------------------------------------
//  Coordenadas: líneas con id estable (no cambian al crecer el historial)
// ---------------------------------------------------------------------
static int64_t BaseId(const Term& t) { return (int64_t)t.sbPushed - (int64_t)t.sb.size(); }
static int TopIdx(const Pane& p) { return (int)p.term.sb.size() - p.scroll; }
static bool CellFromPt(Pane* p, int x, int y, int64_t& line, int& col, bool clamp = true) {
    int c = (x - PAD() + g_cw / 2 - (g_cw / 2)) / std::max(1, g_cw);
    if (x < PAD()) c = 0;
    int r = (y - PAD()) / std::max(1, g_ch);
    if (y < PAD()) r = -1;
    if (clamp) { c = std::max(0, std::min(c, p->term.cols - 1)); }
    int idx = TopIdx(*p) + r;
    idx = std::max(0, std::min(idx, p->term.TotalLines() - 1));
    line = BaseId(p->term) + idx;
    col = c;
    return true;
}
static void SelNorm(const Pane& p, int64_t& l1, int& c1, int64_t& l2, int& c2) {
    l1 = p.saL; c1 = p.saC; l2 = p.sbL; c2 = p.sbC;
    if (l2 < l1 || (l2 == l1 && c2 < c1)) { std::swap(l1, l2); std::swap(c1, c2); }
}
static bool InSel(const Pane& p, int64_t line, int col) {
    if (!p.sel) return false;
    int64_t l1, l2;
    int c1, c2;
    SelNorm(p, l1, c1, l2, c2);
    if (line < l1 || line > l2) return false;
    if (p.selBlock) { int a = std::min(p.saC, p.sbC), b = std::max(p.saC, p.sbC); return col >= a && col <= b; }
    if (l1 == l2) return col >= c1 && col <= c2;
    if (line == l1) return col >= c1;
    if (line == l2) return col <= c2;
    return true;
}
static std::wstring SelText(const Pane& p) {
    if (!p.sel) return L"";
    int64_t l1, l2;
    int c1, c2;
    SelNorm(p, l1, c1, l2, c2);
    const Term& t = p.term;
    int64_t base = BaseId(t);
    std::wstring s;
    for (int64_t l = std::max(l1, base); l <= l2; ++l) {
        int idx = (int)(l - base);
        if (idx >= t.TotalLines()) break;
        int a = 0, b = t.cols;
        if (p.selBlock) { a = std::min(p.saC, p.sbC); b = std::max(p.saC, p.sbC) + 1; }
        else { if (l == l1) a = c1; if (l == l2) b = c2 + 1; }
        s += t.LineText(idx, a, b, true);
        bool wrapped = !p.selBlock && t.LineAt(idx).wrapped && l != l2;
        if (l != l2 && !wrapped) s += L"\r\n";
    }
    return s;
}
static void CopySel(Pane* p) {
    std::wstring s = SelText(*p);
    if (!s.empty()) CopyToClipboard(s);
}
static std::wstring ClipText() {
    std::wstring s;
    if (!OpenClipboard(g_hWnd)) return s;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) { if (auto* w = (const wchar_t*)GlobalLock(h)) { s = w; GlobalUnlock(h); } }
    CloseClipboard();
    return s;
}
static void Paste(Pane* p, std::wstring s = L"") {
    if (!p) return;
    if (s.empty()) s = ClipText();
    if (s.empty()) return;
    std::wstring n;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\r') { if (i + 1 < s.size() && s[i + 1] == L'\n') ++i; n += L'\r'; }
        else if (s[i] == L'\n') n += L'\r';
        else n += s[i];
    }
    if (g_pasteWarn && !p->term.bracketPaste) {
        size_t lines = std::count(n.begin(), n.end(), L'\r');
        if (lines >= 1 && !(lines == 1 && n.back() == L'\r')) {
            std::wstring m = Fmt(L"Vas a pegar %d líneas. La shell las ejecutará una por una.\n\n¿Pegar de todas formas?", (int)lines + (n.back() == L'\r' ? 0 : 1));
            if (MessageBoxW(g_hWnd, m.c_str(), L"Pegar varias líneas", MB_YESNO | MB_ICONWARNING) != IDYES) return;
        }
    }
    std::string u = WToUtf8(n);
    if (p->term.bracketPaste) u = "\x1b[200~" + u + "\x1b[201~";
    SendInput(p, u);
}

// ---------------------------------------------------------------------
//  Buscar en el historial
// ---------------------------------------------------------------------
static void EnsureVisible(Pane* p, int64_t line) {
    int idx = (int)(line - BaseId(p->term));
    int top = TopIdx(*p);
    if (idx < top || idx >= top + p->term.rows) {
        int want = idx - p->term.rows / 2;
        want = std::max(0, std::min(want, (int)p->term.sb.size()));
        p->scroll = (int)p->term.sb.size() - want;
    }
}
static void RunFind(Pane* p, bool keepIdx = false) {
    p->matches.clear();
    std::wstring q = Lower(p->findText);
    if (!q.empty()) {
        const Term& t = p->term;
        int64_t base = BaseId(t);
        for (int i = 0; i < t.TotalLines(); ++i) {
            // columna por carácter (los anchos ocupan 2 celdas)
            const Line& l = t.LineAt(i);
            std::wstring s;
            std::vector<int> colOf;
            for (int x = 0; x < (int)l.c.size(); ++x) {
                if (l.c[x].at & AT_WCONT) continue;
                uint32_t ch = l.c[x].ch ? l.c[x].ch : L' ';
                s += (wchar_t)(ch < 0x10000 ? towlower((wint_t)ch) : L'?');
                colOf.push_back(x);
            }
            for (size_t pos = s.find(q); pos != std::wstring::npos; pos = s.find(q, pos + 1)) {
                int c0 = colOf[pos], c1 = colOf[std::min(pos + q.size() - 1, colOf.size() - 1)];
                p->matches.push_back({ base + i, c0, c1 - c0 + 1 });
                if (p->matches.size() > 20000) break;
            }
        }
    }
    if (!keepIdx || p->matchIdx >= (int)p->matches.size()) p->matchIdx = p->matches.empty() ? -1 : (int)p->matches.size() - 1;
    if (p->matchIdx >= 0) EnsureVisible(p, p->matches[p->matchIdx].line);
    InvalidateRect(p->hwnd, nullptr, FALSE);
}
static void FindStep(Pane* p, int d) {
    if (p->matches.empty()) return;
    p->matchIdx = (p->matchIdx + d + (int)p->matches.size()) % (int)p->matches.size();
    EnsureVisible(p, p->matches[p->matchIdx].line);
    InvalidateRect(p->hwnd, nullptr, FALSE);
}
static void LayoutFind(Pane* p) {
    if (!p->find) return;
    RECT rc;
    GetClientRect(p->hwnd, &rc);
    int w = S(230), h = S(26);
    MoveWindow(p->find, rc.right - w - S(110) - SBW(), S(8), w, h, TRUE);
}
static WNDPROC g_findOld;
static LRESULT CALLBACK FindProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    Pane* p = PaneById((int)GetWindowLongPtrW(h, GWLP_USERDATA));
    if (p) {
        if (m == WM_KEYDOWN) {
            if (wp == VK_RETURN) { FindStep(p, GetKeyState(VK_SHIFT) < 0 ? 1 : -1); return 0; }
            if (wp == VK_ESCAPE) { DestroyWindow(h); p->find = nullptr; p->matches.clear(); p->findText.clear(); InvalidateRect(p->hwnd, nullptr, FALSE); SetFocus(p->hwnd); return 0; }
            if (wp == VK_UP) { FindStep(p, -1); return 0; }
            if (wp == VK_DOWN) { FindStep(p, 1); return 0; }
        }
        if (m == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) return 0;
    }
    return CallWindowProcW(g_findOld, h, m, wp, lp);
}
static void OpenFind(Pane* p) {
    if (!p) return;
    if (!p->find) {
        p->find = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, p->hwnd, (HMENU)IDC_FIND, g_hInst, nullptr);
        SendMessageW(p->find, WM_SETFONT, (WPARAM)g_hFont, TRUE);
        SendMessageW(p->find, EM_SETCUEBANNER, TRUE, (LPARAM)L"Buscar en el historial…");
        SendMessageW(p->find, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(S(6), S(6)));
        SetWindowLongPtrW(p->find, GWLP_USERDATA, p->id);
        g_findOld = (WNDPROC)SetWindowLongPtrW(p->find, GWLP_WNDPROC, (LONG_PTR)FindProc);
        // texto seleccionado = búsqueda inicial
        std::wstring s = SelText(*p);
        if (!s.empty() && s.find(L'\n') == std::wstring::npos && s.size() < 200) SetWindowTextW(p->find, s.c_str());
        LayoutFind(p);
    }
    SetFocus(p->find);
    SendMessageW(p->find, EM_SETSEL, 0, -1);
}

// ---------------------------------------------------------------------
//  Teclado: tecla → secuencia VT
// ---------------------------------------------------------------------
static std::string KeySeq(Pane* p, UINT vk, bool shift, bool ctrl, bool alt) {
    int m = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);
    std::string ms = std::to_string(m);
    auto csiLetter = [&](char L) -> std::string {
        if (m > 1) return "\x1b[1;" + ms + L;
        return std::string(p->term.appCursor ? "\x1bO" : "\x1b[") + L;
    };
    auto tilde = [&](int n) -> std::string { return m > 1 ? "\x1b[" + std::to_string(n) + ";" + ms + "~" : "\x1b[" + std::to_string(n) + "~"; };
    switch (vk) {
    case VK_UP: return csiLetter('A');
    case VK_DOWN: return csiLetter('B');
    case VK_RIGHT: return csiLetter('C');
    case VK_LEFT: return csiLetter('D');
    case VK_HOME: return csiLetter('H');
    case VK_END: return csiLetter('F');
    case VK_INSERT: return tilde(2);
    case VK_DELETE: return tilde(3);
    case VK_PRIOR: return tilde(5);
    case VK_NEXT: return tilde(6);
    case VK_F1: return m > 1 ? "\x1b[1;" + ms + "P" : "\x1bOP";
    case VK_F2: return m > 1 ? "\x1b[1;" + ms + "Q" : "\x1bOQ";
    case VK_F3: return m > 1 ? "\x1b[1;" + ms + "R" : "\x1bOR";
    case VK_F4: return m > 1 ? "\x1b[1;" + ms + "S" : "\x1bOS";
    case VK_F5: return tilde(15);
    case VK_F6: return tilde(17);
    case VK_F7: return tilde(18);
    case VK_F8: return tilde(19);
    case VK_F9: return tilde(20);
    case VK_F10: return tilde(21);
    case VK_F11: return tilde(23);
    case VK_F12: return tilde(24);
    }
    return "";
}

// ---------------------------------------------------------------------
//  Dibujo de la terminal
// ---------------------------------------------------------------------
static COLORREF g_pal[256];
static int g_palScheme = -1;
static COLORREF Resolve(uint32_t c, COLORREF def) {
    if (c == COL_DEFAULT) return def;
    if (ColIsPal(c)) return g_pal[c & 255];
    return RGB((c >> 16) & 255, (c >> 8) & 255, c & 255);
}
// Líneas de caja y bloques dibujados a mano (sin huecos entre filas)
static bool BoxSpec(uint32_t ch, int& u, int& d, int& l, int& r) {
    u = d = l = r = 0;
    switch (ch) {
    case 0x2500: l = r = 1; return true;
    case 0x2501: l = r = 2; return true;
    case 0x2502: u = d = 1; return true;
    case 0x2503: u = d = 2; return true;
    case 0x250C: case 0x256D: d = r = 1; return true;
    case 0x250F: d = r = 2; return true;
    case 0x2510: case 0x256E: d = l = 1; return true;
    case 0x2513: d = l = 2; return true;
    case 0x2514: case 0x2570: u = r = 1; return true;
    case 0x2517: u = r = 2; return true;
    case 0x2518: case 0x256F: u = l = 1; return true;
    case 0x251B: u = l = 2; return true;
    case 0x251C: u = d = r = 1; return true;
    case 0x2523: u = d = r = 2; return true;
    case 0x2524: u = d = l = 1; return true;
    case 0x252B: u = d = l = 2; return true;
    case 0x252C: d = l = r = 1; return true;
    case 0x2533: d = l = r = 2; return true;
    case 0x2534: u = l = r = 1; return true;
    case 0x253B: u = l = r = 2; return true;
    case 0x253C: u = d = l = r = 1; return true;
    case 0x254B: u = d = l = r = 2; return true;
    case 0x2550: l = r = 3; return true;
    case 0x2551: u = d = 3; return true;
    case 0x2554: d = r = 3; return true;
    case 0x2557: d = l = 3; return true;
    case 0x255A: u = r = 3; return true;
    case 0x255D: u = l = 3; return true;
    case 0x2560: u = d = r = 3; return true;
    case 0x2563: u = d = l = 3; return true;
    case 0x2566: d = l = r = 3; return true;
    case 0x2569: u = l = r = 3; return true;
    case 0x256C: u = d = l = r = 3; return true;
    case 0x2574: l = 1; return true;
    case 0x2575: u = 1; return true;
    case 0x2576: r = 1; return true;
    case 0x2577: d = 1; return true;
    }
    return false;
}
static bool DrawSpecial(HDC dc, uint32_t ch, int x, int y, int w, int h, COLORREF fg, COLORREF bg) {
    if (ch >= 0x2580 && ch <= 0x2595) {
        RECT r = { x, y, x + w, y + h };
        if (ch == 0x2580) r.bottom = y + h / 2;
        else if (ch >= 0x2581 && ch <= 0x2588) r.top = y + h - h * (int)(ch - 0x2580) / 8;
        else if (ch >= 0x2589 && ch <= 0x258F) r.right = x + w * (int)(8 - (ch - 0x2588)) / 8;
        else if (ch == 0x2590) r.left = x + w / 2;
        else if (ch >= 0x2591 && ch <= 0x2593) { FillR(dc, r, Mix(bg, fg, (int)(ch - 0x2590) * 64)); return true; }
        else if (ch == 0x2594) r.bottom = y + std::max(1, h / 8);
        else if (ch == 0x2595) r.left = x + w - std::max(1, w / 8);
        FillR(dc, r, fg);
        return true;
    }
    int u, d, l, rr;
    if (!BoxSpec(ch, u, d, l, rr)) return false;
    int t = std::max(1, (int)((h + 8) / 17));
    int cx = x + (w - t) / 2, cy = y + (h - t) / 2;
    bool dbl = u == 3 || d == 3 || l == 3 || rr == 3;
    HBRUSH b = CreateSolidBrush(fg);
    auto rect = [&](int a, int b2, int c, int e) { RECT q = { a, b2, c, e }; if (q.right > q.left && q.bottom > q.top) FillRect(dc, &q, b); };
    if (!dbl) {
        auto th = [&](int v) { return v == 2 ? t * 2 : t; };
        if (l) rect(x, cy - (th(l) - t) / 2, cx + th(l), cy - (th(l) - t) / 2 + th(l));
        if (rr) rect(cx, cy - (th(rr) - t) / 2, x + w, cy - (th(rr) - t) / 2 + th(rr));
        if (u) rect(cx - (th(u) - t) / 2, y, cx - (th(u) - t) / 2 + th(u), cy + th(u));
        if (d) rect(cx - (th(d) - t) / 2, cy, cx - (th(d) - t) / 2 + th(d), y + h);
    } else {
        int g = std::max(2, t * 2);   // separación de las dos líneas
        int mx = x + w / 2, my = y + h / 2;
        bool U = u != 0, D = d != 0, L = l != 0, R = rr != 0;
        if (R) {
            int s1 = U ? mx + g : (L ? mx : mx - g), s2 = D ? mx + g : (L ? mx : mx - g);
            rect(s1, my - g, x + w, my - g + t); rect(s2, my + g - t + 1, x + w, my + g + 1);
        }
        if (L) {
            int e1 = U ? mx - g + t : (R ? mx : mx + g + 1), e2 = D ? mx - g + t : (R ? mx : mx + g + 1);
            rect(x, my - g, e1, my - g + t); rect(x, my + g - t + 1, e2, my + g + 1);
        }
        if (D) {
            int s1 = L ? my + g : (U ? my : my - g), s2 = R ? my + g : (U ? my : my - g);
            rect(mx - g, s1, mx - g + t, y + h); rect(mx + g - t + 1, s2, mx + g + 1, y + h);
        }
        if (U) {
            int e1 = L ? my - g + t : (D ? my : my + g + 1), e2 = R ? my - g + t : (D ? my : my + g + 1);
            rect(mx - g, y, mx - g + t, e1); rect(mx + g - t + 1, y, mx + g + 1, e2);
        }
    }
    DeleteObject(b);
    return true;
}
static void EnsurePaneBg(Pane* p, HDC ref, int w, int h) {
    const Scheme& s = SchemeOf(*p);
    int key = (int)((s.bg & 0xFFFFFF) ^ (g_bgAlpha << 24) ^ (g_useWall ? 0x40000000 : 0));
    POINT org = { 0, 0 };
    MapWindowPoints(p->hwnd, g_hWnd, &org, 1);
    key ^= org.x * 7919 + org.y * 104729;
    if (p->bg && p->bgW == w && p->bgH == h && p->bgKey == key) return;
    if (p->bg) DeleteObject(p->bg);
    p->bg = CreateCompatibleBitmap(ref, w, h);
    p->bgW = w; p->bgH = h; p->bgKey = key;
    HDC m = CreateCompatibleDC(ref);
    HGDIOBJ o = SelectObject(m, p->bg);
    RECT r = { 0, 0, w, h };
    RECT mc;
    GetClientRect(g_hWnd, &mc);
    HBITMAP wall = g_useWall && g_bgAlpha < 255 ? WallFor(ref, mc.right, mc.bottom) : nullptr;
    if (wall) {
        HDC wd = CreateCompatibleDC(ref);
        HGDIOBJ ow = SelectObject(wd, wall);
        BitBlt(m, 0, 0, w, h, wd, org.x, org.y, SRCCOPY);
        SelectObject(wd, ow);
        DeleteDC(wd);
        BlendFill(m, r, s.bg, (BYTE)g_bgAlpha);
    } else FillR(m, r, s.bg);
    SelectObject(m, o);
    DeleteDC(m);
}
static bool IsDark(COLORREF c) { return GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114 < 128000; }

static void PaintPane(Pane* p, HDC hdc) {
    RECT rc;
    GetClientRect(p->hwnd, &rc);
    int W = rc.right, Hh = rc.bottom;
    if (W <= 0 || Hh <= 0) return;
    const Scheme& sc = SchemeOf(*p);
    int si = (int)(&sc - kSchemes);
    if (g_palScheme != si) { BuildPalette(sc, g_pal); g_palScheme = si; }
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, W, Hh);
    HGDIOBJ ob = SelectObject(dc, bmp);
    EnsurePaneBg(p, hdc, W, Hh);
    {
        HDC m = CreateCompatibleDC(hdc);
        HGDIOBJ o = SelectObject(m, p->bg);
        BitBlt(dc, 0, 0, W, Hh, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
    }
    Term& t = p->term;
    if (t.alt) p->scroll = 0;
    p->scroll = std::max(0, std::min(p->scroll, (int)t.sb.size()));
    int top = TopIdx(*p);
    int64_t base = BaseId(t);
    bool focused = GetFocus() == p->hwnd || (p->find && GetFocus() == p->find);
    bool rv = t.reverseVideo;
    COLORREF defFg = rv ? sc.bg : sc.fg, defBg = rv ? sc.fg : sc.bg;
    SetBkMode(dc, TRANSPARENT);
    std::vector<wchar_t> buf;
    std::vector<INT> dx;
    // búsqueda: índice rápido por línea
    std::unordered_map<int64_t, std::vector<int>> mByLine;
    for (int i = 0; i < (int)p->matches.size(); ++i) mByLine[p->matches[i].line].push_back(i);
    for (int row = 0; row < t.rows; ++row) {
        int idx = top + row;
        if (idx < 0 || idx >= t.TotalLines()) continue;
        const Line& ln = t.LineAt(idx);
        int64_t lid = base + idx;
        int y = PAD() + row * g_ch;
        int n = std::min((int)ln.c.size(), t.cols);
        auto mit = mByLine.find(lid);
        // color de cada celda
        struct CC { COLORREF fg, bg; bool bgSet; int font; uint16_t at; };
        std::vector<CC> cc(n);
        for (int x = 0; x < n; ++x) {
            const Cell& ce = ln.c[x];
            uint32_t f = ce.fg;
            if (g_boldBright && (ce.at & AT_BOLD) && ColIsPal(f) && (f & 255) < 8) f = ColPal((f & 255) + 8);
            COLORREF fg = Resolve(f, defFg), bg = Resolve(ce.bg, defBg);
            bool bgSet = ce.bg != COL_DEFAULT;
            if (ce.at & AT_INVERSE) { std::swap(fg, bg); bgSet = true; }
            if (ce.at & AT_DIM) fg = Mix(fg, bg, 110);
            if (ce.at & AT_HIDDEN) fg = bg;
            int xx = (ce.at & AT_WCONT) && x > 0 ? x - 1 : x;
            if (InSel(*p, lid, xx)) { bg = sc.sel; bgSet = true; }
            if (mit != mByLine.end())
                for (int mi : mit->second) {
                    const Match& m = p->matches[mi];
                    if (xx >= m.col && xx < m.col + m.len) { bool cur = mi == p->matchIdx; bg = cur ? RGB(255, 150, 50) : RGB(140, 110, 30); fg = cur ? RGB(10, 10, 10) : RGB(255, 245, 210); bgSet = true; }
                }
            cc[x] = { fg, bg, bgSet, ((ce.at & AT_BOLD) ? 1 : 0) | ((ce.at & AT_ITALIC) ? 2 : 0), ce.at };
        }
        // fondos
        for (int x = 0; x < n;) {
            if (!cc[x].bgSet || cc[x].bg == defBg) { if (!(rv && cc[x].bgSet)) { ++x; continue; } }
            int e = x + 1;
            while (e < n && cc[e].bgSet && cc[e].bg == cc[x].bg) ++e;
            RECT r = { PAD() + x * g_cw, y, PAD() + e * g_cw, y + g_ch };
            if (e == t.cols) r.right = W - SBW();
            FillR(dc, r, cc[x].bg);
            x = e;
        }
        if (rv) { RECT r = { PAD(), y, PAD() + n * g_cw, y + g_ch }; (void)r; }
        // texto por tramos del mismo estilo
        for (int x = 0; x < n;) {
            const Cell& ce = ln.c[x];
            if ((ce.at & AT_WCONT) || ce.ch == 0 || ce.ch == L' ') {
                // subrayado/tachado sobre espacios
                if (ce.at & (AT_UNDER | AT_DUNDER | AT_STRIKE)) {
                    RECT ur = { PAD() + x * g_cw, y + g_ch - std::max(1, g_ch / 14) - 1, PAD() + (x + 1) * g_cw, y + g_ch - 1 };
                    if (ce.at & (AT_UNDER | AT_DUNDER)) FillR(dc, ur, cc[x].fg);
                }
                ++x;
                continue;
            }
            int sx, sy;
            (void)sx; (void)sy;
            int cw = (ce.at & AT_WIDE) ? 2 : 1;
            if (DrawSpecial(dc, ce.ch, PAD() + x * g_cw, y, g_cw * cw, g_ch, cc[x].fg, cc[x].bg)) { x += cw; continue; }
            int e = x;
            buf.clear();
            dx.clear();
            while (e < n) {
                const Cell& c2 = ln.c[e];
                if (c2.at & AT_WCONT) { if (!dx.empty()) dx.back() += g_cw; ++e; continue; }
                if (c2.ch == 0 || c2.ch == L' ') {
                    if (cc[e].fg != cc[x].fg || cc[e].font != cc[x].font) break;
                    buf.push_back(L' '); dx.push_back(g_cw); ++e; continue;
                }
                if (cc[e].fg != cc[x].fg || cc[e].font != cc[x].font || ((c2.at ^ ce.at) & (AT_UNDER | AT_DUNDER | AT_STRIKE))) break;
                int u2, d2, l2, r2;
                if ((c2.ch >= 0x2580 && c2.ch <= 0x2595) || BoxSpec(c2.ch, u2, d2, l2, r2)) break;
                uint32_t ch = c2.ch;
                if (ch >= 0x10000) { ch -= 0x10000; buf.push_back((wchar_t)(0xD800 + (ch >> 10))); dx.push_back(g_cw); buf.push_back((wchar_t)(0xDC00 + (ch & 0x3FF))); dx.push_back(0); }
                else { buf.push_back((wchar_t)ch); dx.push_back(g_cw); }
                ++e;
            }
            // quitar espacios del final del tramo
            while (!buf.empty() && buf.back() == L' ') { buf.pop_back(); dx.pop_back(); }
            if (!buf.empty()) {
                SelectObject(dc, g_tf[cc[x].font]);
                SetTextColor(dc, cc[x].fg);
                RECT clip = { PAD() + x * g_cw, y, PAD() + e * g_cw + g_cw, y + g_ch };
                ExtTextOutW(dc, PAD() + x * g_cw, y, ETO_CLIPPED, &clip, buf.data(), (UINT)buf.size(), dx.data());
            }
            if (ce.at & (AT_UNDER | AT_DUNDER | AT_STRIKE)) {
                int th = std::max(1, g_ch / 14);
                if (ce.at & (AT_UNDER | AT_DUNDER)) { RECT ur = { PAD() + x * g_cw, y + g_ch - th - 1, PAD() + e * g_cw, y + g_ch - 1 }; FillR(dc, ur, cc[x].fg); }
                if (ce.at & AT_DUNDER) { RECT ur = { PAD() + x * g_cw, y + g_ch - 3 * th - 1, PAD() + e * g_cw, y + g_ch - 2 * th - 1 }; FillR(dc, ur, cc[x].fg); }
                if (ce.at & AT_STRIKE) { RECT ur = { PAD() + x * g_cw, y + g_ch / 2, PAD() + e * g_cw, y + g_ch / 2 + th }; FillR(dc, ur, cc[x].fg); }
            }
            x = std::max(e, x + 1);
        }
    }
    // cursor
    if (p->scroll == 0 && t.cursorVisible && !p->exited) {
        int x = PAD() + t.cx * g_cw, y = PAD() + t.cy * g_ch;
        const Cell& ce = t.scr[t.cy].c[t.cx];
        int cw = (ce.at & AT_WIDE) ? 2 : 1;
        int style = g_cursorStyle;
        if (t.cursorShape >= 1) style = t.cursorShape <= 2 ? 0 : t.cursorShape <= 4 ? 1 : 2;
        bool show = !focused || !g_cursorBlink || g_blinkOn;
        COLORREF cc = sc.cursor;
        if (!focused) {
            HBRUSH b = CreateSolidBrush(cc);
            RECT r = { x, y, x + g_cw * cw, y + g_ch };
            FrameRect(dc, &r, b);
            DeleteObject(b);
        } else if (show) {
            if (style == 0) {
                RECT r = { x, y, x + g_cw * cw, y + g_ch };
                FillR(dc, r, cc);
                if (ce.ch && ce.ch != L' ') {
                    COLORREF tc = IsDark(cc) ? RGB(255, 255, 255) : RGB(10, 10, 14);
                    if (!DrawSpecial(dc, ce.ch, x, y, g_cw * cw, g_ch, tc, cc)) {
                        SelectObject(dc, g_tf[((ce.at & AT_BOLD) ? 1 : 0) | ((ce.at & AT_ITALIC) ? 2 : 0)]);
                        SetTextColor(dc, tc);
                        wchar_t w[2];
                        int nw = 1;
                        uint32_t ch = ce.ch;
                        if (ch >= 0x10000) { ch -= 0x10000; w[0] = (wchar_t)(0xD800 + (ch >> 10)); w[1] = (wchar_t)(0xDC00 + (ch & 0x3FF)); nw = 2; }
                        else w[0] = (wchar_t)ch;
                        ExtTextOutW(dc, x, y, ETO_CLIPPED, &r, w, nw, nullptr);
                    }
                }
            } else if (style == 1) {
                RECT r = { x, y + g_ch - std::max(2, g_ch / 8), x + g_cw * cw, y + g_ch };
                FillR(dc, r, cc);
            } else {
                RECT r = { x, y, x + std::max(2, S(2)), y + g_ch };
                FillR(dc, r, cc);
            }
        }
    }
    // barra de desplazamiento
    {
        int total = t.TotalLines();
        RECT tr = { W - SBW(), 0, W, Hh };
        if ((int)t.sb.size() > 0) {
            int th = std::max(S(24), Hh * t.rows / std::max(1, total));
            int ty = (int)((int64_t)(Hh - th) * top / std::max(1, total - t.rows));
            RECT th_r = { W - SBW() + S(2), ty + S(2), W - S(2), ty + th - S(2) };
            COLORREF c = p->scroll ? Mix(sc.bg, sc.fg, 140) : Mix(sc.bg, sc.fg, 60);
            RoundBox(dc, th_r, c, c, S(6));
        }
        (void)tr;
    }
    // aviso: viendo el historial
    if (p->scroll > 0) {
        std::wstring s = Fmt(L"  ↑ historial: %d líneas arriba  ·  Mayús+Fin para volver  ", p->scroll);
        int w = TextW(dc, s, g_hFontSmall) + S(10);
        RECT r = { W - SBW() - w - S(10), Hh - S(30), W - SBW() - S(10), Hh - S(8) };
        RoundBox(dc, r, RGB(60, 40, 95), K_ACCENT, S(10));
        Txt(dc, s, r, K_TEXT, g_hFontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    // tamaño al redimensionar
    if (GetTickCount64() < p->sizeUntil) {
        std::wstring s = Fmt(L"%d × %d", t.cols, t.rows);
        RECT r = { W / 2 - S(60), Hh / 2 - S(22), W / 2 + S(60), Hh / 2 + S(22) };
        RoundBox(dc, r, RGB(30, 24, 48), K_ACCENT, S(12));
        Txt(dc, s, r, K_TEXT, g_hFontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    // buscador: contador
    if (p->find) {
        RECT er;
        GetWindowRect(p->find, &er);
        MapWindowPoints(nullptr, p->hwnd, (POINT*)&er, 2);
        RECT box = { er.left - S(6), er.top - S(5), W - SBW() - S(8), er.bottom + S(5) };
        RoundBox(dc, box, RGB(28, 32, 41), K_ACCENT, S(10));
        std::wstring s = p->matches.empty() ? (p->findText.empty() ? L"" : L"sin resultados") : Fmt(L"%d de %d", (int)p->matches.size() - p->matchIdx, (int)p->matches.size());
        RECT r = { er.right + S(6), er.top, box.right - S(6), er.bottom };
        Txt(dc, s, r, p->matches.empty() ? K_DIM : K_YELLOW, g_hFontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    // proceso terminado
    if (p->exited) {
        std::wstring s = Fmt(L"El proceso terminó (código %lu)  ·  Enter = reiniciar  ·  Ctrl+Mayús+W = cerrar", p->exitCode);
        int w = TextW(dc, s, g_hFont) + S(30);
        RECT r = { (W - w) / 2, Hh - S(44), (W + w) / 2, Hh - S(14) };
        RoundBox(dc, r, RGB(70, 24, 30), K_RED, S(12));
        Txt(dc, s, r, K_TEXT, g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    BitBlt(hdc, 0, 0, W, Hh, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}

// ---------------------------------------------------------------------
//  Tamaño del panel → filas/columnas
// ---------------------------------------------------------------------
static void FitPane(Pane* p, bool showSize) {
    RECT rc;
    GetClientRect(p->hwnd, &rc);
    int cols = std::max(10, (int)((rc.right - 2 * PAD() - SBW()) / g_cw));
    int rows = std::max(3, (int)((rc.bottom - 2 * PAD()) / g_ch));
    if (cols != p->term.cols || rows != p->term.rows) {
        p->term.Resize(cols, rows);
        if (p->pty) p->pty->Resize(cols, rows);
        if (showSize) { p->sizeUntil = GetTickCount64() + 1100; SetTimer(g_hWnd, TM_STATUS, 400, nullptr); }
    }
    LayoutFind(p);
}

// ---------------------------------------------------------------------
//  Arrancar la shell de un panel
// ---------------------------------------------------------------------
static void StartShell(Pane* p) {
    p->exited = false;
    p->exitCode = 0;
    if (p->profile < 0 || p->profile >= (int)g_profiles.size()) p->profile = 0;
    const Profile& pr = g_profiles[p->profile];
    p->pty = std::make_shared<Pty>();
    // CMD: prompt con colores y aviso de carpeta
    wchar_t oldPrompt[1024] = {};
    DWORD hadPrompt = GetEnvironmentVariableW(L"PROMPT", oldPrompt, 1024);
    if (g_fancyPrompt && ContainsI(pr.cmd, L"cmd.exe")) SetEnvironmentVariableW(L"PROMPT", ExpandEnv(kCmdPrompt).c_str());
    SetEnvironmentVariableW(L"COLORTERM", L"truecolor");
    SetEnvironmentVariableW(L"TERM_PROGRAM", L"TerminalTio");
    bool ok = p->pty->Start(pr.cmd, p->startDir, p->term.cols, p->term.rows, g_hWnd, WM_PTYDATA, WM_PTYEXIT, p->id);
    SetEnvironmentVariableW(L"PROMPT", hadPrompt ? oldPrompt : nullptr);
    if (!ok) {
        std::string m = "\x1b[1;31m" + WToUtf8(p->pty->err) + "\x1b[0m\r\n";
        p->term.Feed(m.data(), m.size());
        p->exited = true;
        p->exitCode = 1;
        p->pty.reset();
    }
}
static void RestartPane(Pane* p) {
    if (p->pty) { p->pty->Close(); p->pty.reset(); }
    std::string sep = "\r\n\x1b[38;2;125;135;150m──── reiniciado ────\x1b[0m\r\n";
    p->term.Feed(sep.data(), sep.size());
    if (!p->term.cwd.empty()) p->startDir = p->term.cwd;
    StartShell(p);
    InvalidateRect(p->hwnd, nullptr, FALSE);
}

static Pane* CreatePane(Tab* t, int profile, const std::wstring& dir) {
    auto up = std::make_unique<Pane>();
    Pane* p = up.get();
    p->id = g_nextId++;
    p->tab = t;
    p->profile = profile >= 0 ? profile : g_defProfile;
    p->startDir = dir;
    p->term.sbMax = g_sbLines;
    p->hwnd = CreateWindowExW(0, L"TTPane", L"", WS_CHILD | WS_CLIPCHILDREN, 0, 0, 100, 100, g_hWnd, nullptr, g_hInst, nullptr);
    SetWindowLongPtrW(p->hwnd, GWLP_USERDATA, p->id);
    t->panes.push_back(std::move(up));
    return p;
}
static void Start(Pane* p) {
    FitPane(p, false);
    StartShell(p);
}

// ---------------------------------------------------------------------
//  Árbol de divisiones
// ---------------------------------------------------------------------
static Node* FindNode(Node* n, Pane* p) {
    if (!n) return nullptr;
    if (n->Leaf()) return n->pane == p ? n : nullptr;
    if (Node* r = FindNode(n->a.get(), p)) return r;
    return FindNode(n->b.get(), p);
}
static void CollectLeaves(Node* n, std::vector<Node*>& out) {
    if (!n) return;
    if (n->Leaf()) { out.push_back(n); return; }
    CollectLeaves(n->a.get(), out);
    CollectLeaves(n->b.get(), out);
}
static int GAP() { return S(6); }
static void LayoutNode(Node* n, RECT r) {
    n->rc = r;
    if (n->Leaf()) return;
    int g = GAP();
    if (n->horiz) {
        int w = r.right - r.left - g;
        int a = (int)(w * n->ratio);
        LayoutNode(n->a.get(), { r.left, r.top, r.left + a, r.bottom });
        LayoutNode(n->b.get(), { r.left + a + g, r.top, r.right, r.bottom });
    } else {
        int h = r.bottom - r.top - g;
        int a = (int)(h * n->ratio);
        LayoutNode(n->a.get(), { r.left, r.top, r.right, r.top + a });
        LayoutNode(n->b.get(), { r.left, r.top + a + g, r.right, r.bottom });
    }
}
static RECT TermArea() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int top = S(46), bot = S(26);
    return { rc.left + S(8), rc.top + top, rc.right - S(8), rc.bottom - bot };
}
static void Layout() {
    if (!g_hWnd) return;
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    if (g_hTop) MoveWindow(g_hTop, 0, 0, rc.right, S(42), TRUE);
    if (g_hStatus) MoveWindow(g_hStatus, 0, rc.bottom - S(24), rc.right, S(24), TRUE);
    if (g_tabs.empty()) return;
    RECT area = TermArea();
    HDWP dw = BeginDeferWindowPos(16);
    for (int i = 0; i < (int)g_tabs.size(); ++i) {
        Tab& t = *g_tabs[i];
        bool vis = i == g_cur;
        if (vis) LayoutNode(t.root.get(), area);
        for (auto& p : t.panes) {
            bool show = vis && (!t.zoom || t.zoom == p.get());
            if (show) {
                Node* n = FindNode(t.root.get(), p.get());
                RECT r = t.zoom ? area : n->rc;
                InflateRect(&r, -S(2), -S(2));   // espacio para el borde de foco
                dw = DeferWindowPos(dw, p->hwnd, nullptr, r.left, r.top, std::max(1L, r.right - r.left), std::max(1L, r.bottom - r.top), SWP_NOZORDER | SWP_SHOWWINDOW | SWP_NOACTIVATE);
            } else if (IsWindowVisible(p->hwnd)) dw = DeferWindowPos(dw, p->hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_HIDEWINDOW | SWP_NOACTIVATE);
        }
    }
    EndDeferWindowPos(dw);
    for (auto& p : T().panes) if (IsWindowVisible(p->hwnd)) FitPane(p.get(), true);
    InvalidateRect(g_hWnd, nullptr, FALSE);
    InvalidateRect(g_hTop, nullptr, FALSE);
    InvalidateRect(g_hStatus, nullptr, FALSE);
}
static void FocusPane(Pane* p) {
    if (!p) return;
    Tab* t = p->tab;
    t->focus = p;
    if (t->zoom && t->zoom != p) { t->zoom = nullptr; Layout(); }
    SetFocus(p->hwnd);
    InvalidateRect(g_hWnd, nullptr, FALSE);
    InvalidateRect(g_hStatus, nullptr, FALSE);
    UpdateTitle();
}
static void SplitPane(Pane* p, bool horiz, int profile) {
    if (!p) return;
    Tab* t = p->tab;
    t->zoom = nullptr;
    Node* n = FindNode(t->root.get(), p);
    std::wstring dir = !p->term.cwd.empty() ? p->term.cwd : p->startDir;
    Pane* np = CreatePane(t, profile >= 0 ? profile : p->profile, dir);
    auto a = std::make_unique<Node>();
    auto b = std::make_unique<Node>();
    a->pane = p; a->parent = n;
    b->pane = np; b->parent = n;
    n->pane = nullptr;
    n->horiz = horiz;
    n->ratio = 0.5;
    n->a = std::move(a);
    n->b = std::move(b);
    Layout();
    Start(np);
    FocusPane(np);
}
static void DestroyPaneObj(Tab* t, Pane* p) {
    if (p->pty) { p->pty->Close(); p->pty.reset(); }
    if (p->bg) DeleteObject(p->bg);
    DestroyWindow(p->hwnd);
    for (size_t i = 0; i < t->panes.size(); ++i) if (t->panes[i].get() == p) { t->panes.erase(t->panes.begin() + i); break; }
}
static void CloseTabAt(int i);
static void ClosePane(Pane* p) {
    if (!p) return;
    Tab* t = p->tab;
    Node* n = FindNode(t->root.get(), p);
    if (t->zoom == p) t->zoom = nullptr;
    if (!n->parent) {   // último panel de la pestaña
        for (int i = 0; i < (int)g_tabs.size(); ++i) if (g_tabs[i].get() == t) { CloseTabAt(i); return; }
        return;
    }
    Node* par = n->parent;
    std::unique_ptr<Node> keep = std::move(par->a.get() == n ? par->b : par->a);
    // el hermano ocupa el lugar del padre
    Node* gp = par->parent;
    par->pane = keep->pane;
    par->horiz = keep->horiz;
    par->ratio = keep->ratio;
    std::unique_ptr<Node> ka = std::move(keep->a), kb = std::move(keep->b);
    par->a = std::move(ka);
    par->b = std::move(kb);
    if (par->a) par->a->parent = par;
    if (par->b) par->b->parent = par;
    par->parent = gp;
    DestroyPaneObj(t, p);
    // foco al panel más cercano
    std::vector<Node*> leaves;
    CollectLeaves(par, leaves);
    if (t->focus == p || !t->focus) t->focus = leaves.empty() ? t->panes.front().get() : leaves.front()->pane;
    Layout();
    if (t == &T()) FocusPane(t->focus);
}
static void CloseTabAt(int i) {
    if (i < 0 || i >= (int)g_tabs.size()) return;
    Tab* t = g_tabs[i].get();
    while (!t->panes.empty()) DestroyPaneObj(t, t->panes.back().get());
    g_tabs.erase(g_tabs.begin() + i);
    if (g_tabs.empty()) { PostMessageW(g_hWnd, WM_CLOSE, 0, 0); return; }
    if (g_cur >= (int)g_tabs.size()) g_cur = (int)g_tabs.size() - 1;
    else if (i < g_cur) --g_cur;
    SwitchTab(g_cur);
}
static void NewTab(int profile, const std::wstring& dir) {
    auto t = std::make_unique<Tab>();
    t->id = g_nextId++;
    Tab* tp = t.get();
    int at = g_tabs.empty() ? 0 : g_cur + 1;
    g_tabs.insert(g_tabs.begin() + at, std::move(t));
    g_cur = at;
    Pane* p = CreatePane(tp, profile, dir);
    tp->root = std::make_unique<Node>();
    tp->root->pane = p;
    tp->focus = p;
    Layout();
    Start(p);
    FocusPane(p);
}
static void SwitchTab(int i) {
    if (g_tabs.empty()) return;
    g_cur = std::max(0, std::min(i, (int)g_tabs.size() - 1));
    T().bell = false;
    Layout();
    FocusPane(T().focus ? T().focus : T().panes.front().get());
}
// Panel vecino en una dirección (para Alt+flechas)
static Pane* Neighbor(Pane* p, int dx, int dy) {
    Tab* t = p->tab;
    Node* n = FindNode(t->root.get(), p);
    RECT a = n->rc;
    POINT c = { (a.left + a.right) / 2, (a.top + a.bottom) / 2 };
    Pane* best = nullptr;
    long bestD = LONG_MAX;
    std::vector<Node*> leaves;
    CollectLeaves(t->root.get(), leaves);
    for (Node* l : leaves) {
        if (l->pane == p) continue;
        RECT b = l->rc;
        bool ok = (dx > 0 && b.left >= a.right - 1) || (dx < 0 && b.right <= a.left + 1) || (dy > 0 && b.top >= a.bottom - 1) || (dy < 0 && b.bottom <= a.top + 1);
        if (!ok) continue;
        // debe solaparse en el otro eje
        bool ov = dx ? (b.top < a.bottom && b.bottom > a.top) : (b.left < a.right && b.right > a.left);
        POINT d = { (b.left + b.right) / 2, (b.top + b.bottom) / 2 };
        long dist = labs(d.x - c.x) + labs(d.y - c.y) + (ov ? 0 : 100000);
        if (dist < bestD) { bestD = dist; best = l->pane; }
    }
    return best;
}
// Agrandar/achicar el panel (Ctrl+Mayús+flechas)
static void ResizePane(Pane* p, int dx, int dy) {
    Node* n = FindNode(p->tab->root.get(), p);
    for (Node* c = n; c->parent; c = c->parent) {
        Node* par = c->parent;
        if ((dx && par->horiz) || (dy && !par->horiz)) {
            double step = 0.04 * (dx ? dx : dy);
            par->ratio = std::max(0.08, std::min(0.92, par->ratio + step));
            Layout();
            return;
        }
    }
}
static void Equalize(Node* n) {
    if (!n || n->Leaf()) return;
    std::vector<Node*> la, lb;
    CollectLeaves(n->a.get(), la);
    CollectLeaves(n->b.get(), lb);
    n->ratio = 0.5;
    // si una rama tiene más paneles en la misma dirección, darle más espacio
    auto countDir = [&](Node* x, bool h, auto& self) -> int { if (!x || x->Leaf() || x->horiz != h) return 1; return self(x->a.get(), h, self) + self(x->b.get(), h, self); };
    int ca = countDir(n->a.get(), n->horiz, countDir), cb = countDir(n->b.get(), n->horiz, countDir);
    n->ratio = (double)ca / (ca + cb);
    Equalize(n->a.get());
    Equalize(n->b.get());
}
// Divisor bajo el ratón (para arrastrar)
static Node* g_dragSplit = nullptr;
static Node* SplitAt(Node* n, POINT pt) {
    if (!n || n->Leaf()) return nullptr;
    RECT a = n->a->rc, b = n->b->rc;
    RECT gap = n->horiz ? RECT{ a.right - S(2), n->rc.top, b.left + S(2), n->rc.bottom } : RECT{ n->rc.left, a.bottom - S(2), n->rc.right, b.top + S(2) };
    if (PtInRect(&gap, pt)) return n;
    if (Node* r = SplitAt(n->a.get(), pt)) return r;
    return SplitAt(n->b.get(), pt);
}
// Diseños prearmados
static void ApplyLayout(int kind) {
    int prof = FP() ? FP()->profile : g_defProfile;
    std::wstring dir = FP() && !FP()->term.cwd.empty() ? FP()->term.cwd : L"";
    NewTab(prof, dir);
    Pane* a = FP();
    switch (kind) {
    case 1: SplitPane(a, true); break;
    case 2: SplitPane(a, false); break;
    case 3: { SplitPane(a, true); Pane* b = FP(); SplitPane(b, true); Equalize(T().root.get()); Layout(); break; }
    case 4: { SplitPane(a, true); Pane* b = FP(); SplitPane(a, false); SplitPane(b, false); break; }
    case 5: { SplitPane(a, true); Pane* b = FP(); SplitPane(b, false); break; }
    case 6: { SplitPane(a, false); Node* r = T().root.get(); r->ratio = 0.7; Layout(); break; }
    }
    FocusPane(T().panes.front().get());
}

// ---------------------------------------------------------------------
//  Título, barra de estado
// ---------------------------------------------------------------------
static std::wstring PaneTitle(const Pane* p) {
    std::wstring prof = g_profiles.empty() ? L"" : g_profiles[std::min(p->profile, (int)g_profiles.size() - 1)].name;
    size_t par = prof.find(L" (");
    std::wstring shortProf = par != std::wstring::npos ? prof.substr(0, par) : prof;
    if (!p->term.cwd.empty()) {
        std::wstring d = p->term.cwd;
        while (d.size() > 3 && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
        std::wstring n = FileNameOf(d);
        if (n.empty()) n = d;
        return n;
    }
    std::wstring t = p->term.title;
    if (!t.empty() && (t.find(L":\\") != std::wstring::npos || ContainsI(t, L".exe"))) t = StripExe(FileNameOf(t));
    return t.empty() ? shortProf : t;
}
static std::wstring TabTitle(const Tab& t) {
    if (!t.name.empty()) return t.name;
    Pane* p = t.focus ? t.focus : t.panes.front().get();
    std::wstring s = PaneTitle(p);
    if (t.panes.size() > 1) s += Fmt(L"  ⊞%d", (int)t.panes.size());
    return s;
}
static void UpdateTitle() {
    if (g_tabs.empty()) return;
    std::wstring s = L"Terminal — " + TabTitle(T()) + L"   ·   " + kCredit;
    SetWindowTextW(g_hWnd, s.c_str());
    InvalidateRect(g_hTop, nullptr, FALSE);
    InvalidateRect(g_hStatus, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Configuración (%APPDATA%\TerminalTio\config.txt)
// ---------------------------------------------------------------------
static std::wstring ConfigPath() {
    std::wstring d = ExpandEnv(L"%APPDATA%\\TerminalTio");
    CreateDirectoryW(d.c_str(), nullptr);
    return d + L"\\config.txt";
}
static void SaveConfig() {
    std::wstring s = Fmt(L"scheme=%d\nfont=%s\nsize=%d\ncursor=%d\nblink=%d\nwall=%d\nbgalpha=%d\nwinalpha=%d\ncopysel=%d\ncloseexit=%d\npastewarn=%d\nboldbright=%d\nsb=%d\nprofile=%d\nprompt=%d\ntopmost=%d\n",
                         g_scheme, g_fontName.c_str(), g_fontPt, g_cursorStyle, g_cursorBlink, g_useWall, g_bgAlpha, g_winAlpha, g_copyOnSelect, g_closeOnExit, g_pasteWarn, g_boldBright, g_sbLines, g_defProfile, g_fancyPrompt, g_topmost);
    WINDOWPLACEMENT wp = { sizeof(wp) };
    if (!g_fullscreen && GetWindowPlacement(g_hWnd, &wp)) s += Fmt(L"win=%d,%d,%d,%d,%d\n", (int)wp.rcNormalPosition.left, (int)wp.rcNormalPosition.top, (int)wp.rcNormalPosition.right, (int)wp.rcNormalPosition.bottom, wp.showCmd == SW_SHOWMAXIMIZED ? 1 : 0);
    std::string u = WToUtf8(s);
    HANDLE h = CreateFileW(ConfigPath().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(h); }
}
static RECT g_winRc = {};
static bool g_winMax = false;
static void LoadConfig() {
    for (auto& l : SplitLines(ReadTextFile(ConfigPath()))) {
        size_t e = l.find(L'=');
        if (e == std::wstring::npos) continue;
        std::wstring k = l.substr(0, e), v = l.substr(e + 1);
        int n = _wtoi(v.c_str());
        if (k == L"scheme") g_scheme = std::max(0, std::min(n, kSchemeCount - 1));
        else if (k == L"font" && !v.empty()) g_fontName = v;
        else if (k == L"size") g_fontPt = std::max(6, std::min(n, 40));
        else if (k == L"cursor") g_cursorStyle = std::max(0, std::min(n, 2));
        else if (k == L"blink") g_cursorBlink = n != 0;
        else if (k == L"wall") g_useWall = n != 0;
        else if (k == L"bgalpha") g_bgAlpha = std::max(120, std::min(n, 255));
        else if (k == L"winalpha") g_winAlpha = std::max(150, std::min(n, 255));
        else if (k == L"copysel") g_copyOnSelect = n != 0;
        else if (k == L"closeexit") g_closeOnExit = n != 0;
        else if (k == L"pastewarn") g_pasteWarn = n != 0;
        else if (k == L"boldbright") g_boldBright = n != 0;
        else if (k == L"sb") g_sbLines = std::max(1000, std::min(n, 200000));
        else if (k == L"profile") g_defProfile = std::max(0, n);
        else if (k == L"prompt") g_fancyPrompt = n != 0;
        else if (k == L"topmost") g_topmost = n != 0;
        else if (k == L"win") { int a, b, c, d, m; if (swscanf(v.c_str(), L"%d,%d,%d,%d,%d", &a, &b, &c, &d, &m) == 5) { g_winRc = { a, b, c, d }; g_winMax = m != 0; } }
    }
}

// ---------------------------------------------------------------------
//  Cambios globales de aspecto
// ---------------------------------------------------------------------
static void RepaintAll() {
    for (auto& t : g_tabs) for (auto& p : t->panes) { p->bgKey = -1; InvalidateRect(p->hwnd, nullptr, FALSE); }
    InvalidateRect(g_hWnd, nullptr, FALSE);
}
static void ApplyFont() {
    MakeFonts();
    for (auto& t : g_tabs) for (auto& p : t->panes) p->bgKey = -1;
    Layout();
    for (auto& t : g_tabs) for (auto& p : t->panes) { FitPane(p.get(), true); InvalidateRect(p->hwnd, nullptr, FALSE); }
    SaveConfig();
}
static void ApplyWinAlpha() {
    LONG ex = GetWindowLongW(g_hWnd, GWL_EXSTYLE);
    if (g_winAlpha < 255) { SetWindowLongW(g_hWnd, GWL_EXSTYLE, ex | WS_EX_LAYERED); SetLayeredWindowAttributes(g_hWnd, 0, (BYTE)g_winAlpha, LWA_ALPHA); }
    else if (ex & WS_EX_LAYERED) SetWindowLongW(g_hWnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
    RedrawWindow(g_hWnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
}
static void ToggleFullscreen() {
    DWORD st = GetWindowLongW(g_hWnd, GWL_STYLE);
    if (!g_fullscreen) {
        MONITORINFO mi = { sizeof(mi) };
        if (GetWindowPlacement(g_hWnd, &g_wpPrev) && GetMonitorInfoW(MonitorFromWindow(g_hWnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongW(g_hWnd, GWL_STYLE, st & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(g_hWnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            g_fullscreen = true;
        }
    } else {
        SetWindowLongW(g_hWnd, GWL_STYLE, st | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(g_hWnd, &g_wpPrev);
        SetWindowPos(g_hWnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_fullscreen = false;
    }
}
static void ClearPane(Pane* p) {
    p->term.sb.clear();
    p->scroll = 0;
    p->sel = false;
    SendInput(p, "\x0c");   // Ctrl+L: la shell redibuja el prompt arriba
    InvalidateRect(p->hwnd, nullptr, FALSE);
}
static void SelectAll(Pane* p) {
    p->sel = true;
    p->selBlock = false;
    p->saL = BaseId(p->term);
    p->saC = 0;
    // hasta la última línea con texto
    int last = p->term.TotalLines() - 1;
    while (last > 0 && p->term.LineText(last).empty()) --last;
    p->sbL = BaseId(p->term) + last;
    p->sbC = p->term.cols - 1;
    InvalidateRect(p->hwnd, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Menús
// ---------------------------------------------------------------------
enum {
    CM_COPY = 1, CM_PASTE, CM_SPLITH, CM_SPLITV, CM_CLOSE, CM_ZOOM, CM_BROADCAST, CM_FIND, CM_CLEAR, CM_SELALL, CM_EXPLORER, CM_RESTART, CM_EQUAL,
    CM_NEWTAB, CM_COPYPATH, CM_FULL, CM_HELP,
    CM_SCHEME0 = 100, CM_PSCHEME0 = 200, CM_PROFILE0 = 300, CM_SPLITPROF0 = 340, CM_SPLITPROFV0 = 380, CM_LAYOUT0 = 420, CM_ADMIN0 = 440,
    CM_FONT0 = 500, CM_SIZE0 = 540, CM_CURSOR0 = 580, CM_BLINK = 590, CM_WALL = 591, CM_BGA0 = 600, CM_WINA0 = 620, CM_COPYSEL = 640, CM_CLOSEEXIT,
    CM_PASTEWARN, CM_BOLDBRIGHT, CM_PROMPT, CM_TOPMOST, CM_SB0 = 660, CM_DEFPROF0 = 680,
};
static const wchar_t* kFonts[] = { L"Cascadia Mono", L"Cascadia Code", L"Consolas", L"Lucida Console", L"Courier New" };
static const int kSizes[] = { 9, 10, 11, 12, 13, 14, 16, 18, 20, 24 };
static const int kBgA[] = { 255, 245, 235, 225, 210, 190, 165 };
static const int kWinA[] = { 255, 245, 230, 215, 200, 180 };
static const int kSbs[] = { 2000, 10000, 50000, 200000 };

static HMENU SchemeMenu(int base, int checked, bool withGlobal) {
    HMENU m = CreatePopupMenu();
    if (withGlobal) { AppendMenuW(m, MF_STRING | (checked < 0 ? MF_CHECKED : 0), base + 99, L"Igual que el resto (global)"); AppendMenuW(m, MF_SEPARATOR, 0, nullptr); }
    for (int i = 0; i < kSchemeCount; ++i) AppendMenuW(m, MF_STRING | (i == checked ? MF_CHECKED : 0), base + i, kSchemes[i].name);
    return m;
}
static HMENU ProfileMenu(int base) {
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < (int)g_profiles.size() && i < 40; ++i) AppendMenuW(m, MF_STRING, base + i, (g_profiles[i].icon + L"  " + g_profiles[i].name).c_str());
    return m;
}
static void HelpBox() {
    MessageBoxW(g_hWnd,
                L"PANELES (como Terminator)\n"
                L"  Ctrl+Mayús+E   dividir lado a lado          Ctrl+Mayús+O   dividir arriba/abajo\n"
                L"  Alt+flechas   moverse entre paneles        Ctrl+Mayús+flechas   cambiar tamaño\n"
                L"  Ctrl+Mayús+X   ampliar / restaurar panel    Ctrl+Mayús+W   cerrar panel\n"
                L"  Ctrl+Mayús+B   transmitir lo que escribes a todos los paneles\n"
                L"  Arrastra los separadores con el ratón para cambiar el tamaño.\n\n"
                L"PESTAÑAS\n"
                L"  Ctrl+Mayús+T   pestaña nueva     Ctrl+Tab / Ctrl+RePág / Ctrl+AvPág   cambiar\n"
                L"  Alt+1…9   ir a la pestaña     Doble clic en la pestaña   renombrar\n\n"
                L"TEXTO\n"
                L"  Seleccionar con el ratón (Alt = bloque, doble clic = palabra, triple = línea)\n"
                L"  Ctrl+C copia si hay selección (si no, interrumpe)    Ctrl+V o Ctrl+Mayús+V pegar\n"
                L"  Clic central pega    Ctrl+clic abre enlaces    Ctrl+Mayús+F buscar en el historial\n"
                L"  Mayús+RePág/AvPág/Inicio/Fin   moverse por el historial    Ctrl+Mayús+K limpiar\n\n"
                L"ASPECTO\n"
                L"  Ctrl+Mayús+S   siguiente esquema de color    Ctrl + rueda, Ctrl+= / Ctrl+-   tamaño de letra\n"
                L"  F11 o Alt+Enter   pantalla completa\n\n"
                L"Created by @tio.sistemas (TikTok)",
                L"Atajos de Terminal", MB_OK | MB_ICONINFORMATION);
}
static void LaunchAdmin(int profile) {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring args = Fmt(L"/perfil %d", profile);
    SHELLEXECUTEINFOW sei = { sizeof(sei) };
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.lpParameters = args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&sei);
}
static void SettingsMenuItems(HMENU m) {
    HMENU f = CreatePopupMenu();
    for (int i = 0; i < 5; ++i) AppendMenuW(f, MF_STRING | (EqualsI(g_fontName, kFonts[i]) ? MF_CHECKED : 0), CM_FONT0 + i, kFonts[i]);
    HMENU sz = CreatePopupMenu();
    for (int i = 0; i < 10; ++i) AppendMenuW(sz, MF_STRING | (g_fontPt == kSizes[i] ? MF_CHECKED : 0), CM_SIZE0 + i, Fmt(L"%d pt", kSizes[i]).c_str());
    HMENU cu = CreatePopupMenu();
    const wchar_t* cn[] = { L"█  Bloque", L"▁  Subrayado", L"▏  Barra" };
    for (int i = 0; i < 3; ++i) AppendMenuW(cu, MF_STRING | (g_cursorStyle == i ? MF_CHECKED : 0), CM_CURSOR0 + i, cn[i]);
    AppendMenuW(cu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(cu, MF_STRING | (g_cursorBlink ? MF_CHECKED : 0), CM_BLINK, L"Parpadeo");
    HMENU bg = CreatePopupMenu();
    AppendMenuW(bg, MF_STRING | (g_useWall ? MF_CHECKED : 0), CM_WALL, L"Wallpaper detrás del texto");
    AppendMenuW(bg, MF_SEPARATOR, 0, nullptr);
    const wchar_t* bn[] = { L"Sólido (sin wallpaper)", L"Casi sólido", L"Muy oscuro", L"Oscuro (normal)", L"Medio", L"Se ve el wallpaper", L"Mucho wallpaper" };
    for (int i = 0; i < 7; ++i) AppendMenuW(bg, MF_STRING | (g_bgAlpha == kBgA[i] ? MF_CHECKED : 0) | (g_useWall || i == 0 ? 0 : MF_GRAYED), CM_BGA0 + i, bn[i]);
    HMENU wa = CreatePopupMenu();
    for (int i = 0; i < 6; ++i) AppendMenuW(wa, MF_STRING | (g_winAlpha == kWinA[i] ? MF_CHECKED : 0), CM_WINA0 + i, i == 0 ? L"Opaca" : Fmt(L"%d %%", kWinA[i] * 100 / 255).c_str());
    HMENU sb = CreatePopupMenu();
    for (int i = 0; i < 4; ++i) AppendMenuW(sb, MF_STRING | (g_sbLines == kSbs[i] ? MF_CHECKED : 0), CM_SB0 + i, Fmt(L"%d líneas", kSbs[i]).c_str());
    HMENU dp = CreatePopupMenu();
    for (int i = 0; i < (int)g_profiles.size() && i < 20; ++i) AppendMenuW(dp, MF_STRING | (g_defProfile == i ? MF_CHECKED : 0), CM_DEFPROF0 + i, g_profiles[i].name.c_str());
    AppendMenuW(m, MF_POPUP, (UINT_PTR)f, L"Fuente");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sz, L"Tamaño de letra");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)cu, L"Cursor");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)bg, L"Fondo");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)wa, L"Transparencia de la ventana");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)sb, L"Historial");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)dp, L"Shell por defecto");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_fancyPrompt ? MF_CHECKED : 0), CM_PROMPT, L"Prompt con colores (PowerShell y CMD)");
    AppendMenuW(m, MF_STRING | (g_copyOnSelect ? MF_CHECKED : 0), CM_COPYSEL, L"Copiar al seleccionar");
    AppendMenuW(m, MF_STRING | (g_pasteWarn ? MF_CHECKED : 0), CM_PASTEWARN, L"Avisar al pegar varias líneas");
    AppendMenuW(m, MF_STRING | (g_closeOnExit ? MF_CHECKED : 0), CM_CLOSEEXIT, L"Cerrar el panel al escribir exit");
    AppendMenuW(m, MF_STRING | (g_boldBright ? MF_CHECKED : 0), CM_BOLDBRIGHT, L"Negrita en colores brillantes");
    AppendMenuW(m, MF_STRING | (g_topmost ? MF_CHECKED : 0), CM_TOPMOST, L"Siempre encima");
    AppendMenuW(m, MF_STRING, CM_FULL, L"Pantalla completa\tF11");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, CM_HELP, L"Atajos de teclado…");
}
static void DoCommand(int c, Pane* p) {
    if (!p) p = FP();
    if (c == CM_COPY && p) { CopySel(p); p->sel = false; InvalidateRect(p->hwnd, nullptr, FALSE); }
    else if (c == CM_PASTE) Paste(p);
    else if (c == CM_SPLITH) SplitPane(p, true);
    else if (c == CM_SPLITV) SplitPane(p, false);
    else if (c == CM_CLOSE) ClosePane(p);
    else if (c == CM_ZOOM && p) { p->tab->zoom = p->tab->zoom ? nullptr : (p->tab->panes.size() > 1 ? p : nullptr); Layout(); FocusPane(p); }
    else if (c == CM_BROADCAST && p) { p->tab->broadcast = !p->tab->broadcast; InvalidateRect(g_hWnd, nullptr, FALSE); InvalidateRect(g_hStatus, nullptr, FALSE); }
    else if (c == CM_FIND) OpenFind(p);
    else if (c == CM_CLEAR && p) ClearPane(p);
    else if (c == CM_SELALL && p) SelectAll(p);
    else if (c == CM_EXPLORER && p) OpenInExplorer(!p->term.cwd.empty() ? p->term.cwd : (!p->startDir.empty() ? p->startDir : ExpandEnv(L"%USERPROFILE%")));
    else if (c == CM_COPYPATH && p) CopyToClipboard(!p->term.cwd.empty() ? p->term.cwd : p->startDir);
    else if (c == CM_RESTART && p) RestartPane(p);
    else if (c == CM_EQUAL && p) { Equalize(p->tab->root.get()); Layout(); }
    else if (c == CM_NEWTAB) NewTab(-1, p && !p->term.cwd.empty() ? p->term.cwd : L"");
    else if (c == CM_FULL) ToggleFullscreen();
    else if (c == CM_HELP) HelpBox();
    else if (c >= CM_SCHEME0 && c < CM_SCHEME0 + kSchemeCount) { g_scheme = c - CM_SCHEME0; RepaintAll(); SaveConfig(); }
    else if (c >= CM_PSCHEME0 && c < CM_PSCHEME0 + 100 && p) { p->scheme = c == CM_PSCHEME0 + 99 ? -1 : c - CM_PSCHEME0; p->bgKey = -1; InvalidateRect(p->hwnd, nullptr, FALSE); }
    else if (c >= CM_PROFILE0 && c < CM_PROFILE0 + 40) NewTab(c - CM_PROFILE0, p && !p->term.cwd.empty() ? p->term.cwd : L"");
    else if (c >= CM_SPLITPROF0 && c < CM_SPLITPROF0 + 40) SplitPane(p, true, c - CM_SPLITPROF0);
    else if (c >= CM_SPLITPROFV0 && c < CM_SPLITPROFV0 + 40) SplitPane(p, false, c - CM_SPLITPROFV0);
    else if (c >= CM_LAYOUT0 && c < CM_LAYOUT0 + 10) ApplyLayout(c - CM_LAYOUT0);
    else if (c >= CM_ADMIN0 && c < CM_ADMIN0 + 40) LaunchAdmin(c - CM_ADMIN0);
    else if (c >= CM_FONT0 && c < CM_FONT0 + 5) { g_fontName = kFonts[c - CM_FONT0]; ApplyFont(); }
    else if (c >= CM_SIZE0 && c < CM_SIZE0 + 10) { g_fontPt = kSizes[c - CM_SIZE0]; ApplyFont(); }
    else if (c >= CM_CURSOR0 && c < CM_CURSOR0 + 3) { g_cursorStyle = c - CM_CURSOR0; RepaintAll(); SaveConfig(); }
    else if (c == CM_BLINK) { g_cursorBlink = !g_cursorBlink; g_blinkOn = true; RepaintAll(); SaveConfig(); }
    else if (c == CM_WALL) { g_useWall = !g_useWall; if (g_useWall && g_bgAlpha == 255) g_bgAlpha = 225; RepaintAll(); SaveConfig(); }
    else if (c >= CM_BGA0 && c < CM_BGA0 + 7) { g_bgAlpha = kBgA[c - CM_BGA0]; g_useWall = g_bgAlpha < 255; RepaintAll(); SaveConfig(); }
    else if (c >= CM_WINA0 && c < CM_WINA0 + 6) { g_winAlpha = kWinA[c - CM_WINA0]; ApplyWinAlpha(); SaveConfig(); }
    else if (c >= CM_SB0 && c < CM_SB0 + 4) { g_sbLines = kSbs[c - CM_SB0]; for (auto& t : g_tabs) for (auto& q : t->panes) q->term.sbMax = g_sbLines; SaveConfig(); }
    else if (c >= CM_DEFPROF0 && c < CM_DEFPROF0 + 20) { g_defProfile = c - CM_DEFPROF0; SaveConfig(); }
    else if (c == CM_COPYSEL) { g_copyOnSelect = !g_copyOnSelect; SaveConfig(); }
    else if (c == CM_PASTEWARN) { g_pasteWarn = !g_pasteWarn; SaveConfig(); }
    else if (c == CM_CLOSEEXIT) { g_closeOnExit = !g_closeOnExit; SaveConfig(); }
    else if (c == CM_BOLDBRIGHT) { g_boldBright = !g_boldBright; RepaintAll(); SaveConfig(); }
    else if (c == CM_PROMPT) {
        g_fancyPrompt = !g_fancyPrompt;
        DetectProfiles();
        SaveConfig();
        MessageBoxW(g_hWnd, L"Se aplica a los paneles y pestañas nuevos.", L"Prompt con colores", MB_OK | MB_ICONINFORMATION);
    } else if (c == CM_TOPMOST) { g_topmost = !g_topmost; SetWindowPos(g_hWnd, g_topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); SaveConfig(); }
    if (FP() && GetFocus() != (FP()->find ? FP()->find : nullptr)) SetFocus(FP()->hwnd);
}
static void PaneContextMenu(Pane* p, POINT scr) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (p->sel ? 0 : MF_GRAYED), CM_COPY, L"Copiar\tCtrl+Mayús+C");
    AppendMenuW(m, MF_STRING, CM_PASTE, L"Pegar\tCtrl+Mayús+V");
    AppendMenuW(m, MF_STRING, CM_SELALL, L"Seleccionar todo");
    AppendMenuW(m, MF_STRING, CM_FIND, L"Buscar…\tCtrl+Mayús+F");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, CM_SPLITH, L"Dividir lado a lado\tCtrl+Mayús+E");
    AppendMenuW(m, MF_STRING, CM_SPLITV, L"Dividir arriba / abajo\tCtrl+Mayús+O");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)ProfileMenu(CM_SPLITPROF0), L"Dividir lado a lado con…");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)ProfileMenu(CM_SPLITPROFV0), L"Dividir arriba / abajo con…");
    AppendMenuW(m, MF_STRING | (p->tab->panes.size() > 1 ? 0 : MF_GRAYED) | (p->tab->zoom ? MF_CHECKED : 0), CM_ZOOM, L"Ampliar este panel\tCtrl+Mayús+X");
    AppendMenuW(m, MF_STRING | (p->tab->broadcast ? MF_CHECKED : 0), CM_BROADCAST, L"Transmitir a todos los paneles\tCtrl+Mayús+B");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)SchemeMenu(CM_PSCHEME0, p->scheme, true), L"Esquema de este panel");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, CM_EXPLORER, L"Abrir esta carpeta en el Explorador");
    AppendMenuW(m, MF_STRING, CM_COPYPATH, L"Copiar la ruta de la carpeta");
    AppendMenuW(m, MF_STRING, CM_CLEAR, L"Limpiar pantalla e historial\tCtrl+Mayús+K");
    AppendMenuW(m, MF_STRING, CM_RESTART, L"Reiniciar la shell");
    AppendMenuW(m, MF_STRING, CM_CLOSE, L"Cerrar panel\tCtrl+Mayús+W");
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, scr.x, scr.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    if (c) DoCommand(c, p);
}

// ---------------------------------------------------------------------
//  Atajos globales
// ---------------------------------------------------------------------
static bool Shortcut(Pane* p, UINT vk, bool ctrl, bool shift, bool alt) {
    if (ctrl && shift && !alt) {
        switch (vk) {
        case 'T': DoCommand(CM_NEWTAB, p); return true;
        case 'W': ClosePane(p); return true;
        case 'E': SplitPane(p, true); return true;
        case 'O': SplitPane(p, false); return true;
        case 'X': case 'Z': DoCommand(CM_ZOOM, p); return true;
        case 'B': DoCommand(CM_BROADCAST, p); return true;
        case 'C': DoCommand(CM_COPY, p); return true;
        case 'V': Paste(p); return true;
        case 'F': OpenFind(p); return true;
        case 'K': ClearPane(p); return true;
        case 'A': SelectAll(p); return true;
        case 'S': g_scheme = (g_scheme + 1) % kSchemeCount; RepaintAll(); SaveConfig(); UpdateTitle(); return true;
        case 'R': RestartPane(p); return true;
        case 'N': { wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); ShellExecuteW(nullptr, nullptr, exe, nullptr, nullptr, SW_SHOWNORMAL); return true; }
        case VK_LEFT: ResizePane(p, -1, 0); return true;
        case VK_RIGHT: ResizePane(p, 1, 0); return true;
        case VK_UP: ResizePane(p, 0, -1); return true;
        case VK_DOWN: ResizePane(p, 0, 1); return true;
        case VK_TAB: SwitchTab((g_cur + (int)g_tabs.size() - 1) % (int)g_tabs.size()); return true;
        case VK_PRIOR: if (g_cur > 0) { std::swap(g_tabs[g_cur], g_tabs[g_cur - 1]); --g_cur; InvalidateRect(g_hTop, nullptr, FALSE); } return true;
        case VK_NEXT: if (g_cur + 1 < (int)g_tabs.size()) { std::swap(g_tabs[g_cur], g_tabs[g_cur + 1]); ++g_cur; InvalidateRect(g_hTop, nullptr, FALSE); } return true;
        case VK_OEM_PLUS: case VK_ADD: SplitPane(p, true); return true;
        case VK_OEM_MINUS: case VK_SUBTRACT: SplitPane(p, false); return true;
        }
    }
    if (ctrl && !shift && !alt) {
        switch (vk) {
        case VK_TAB: SwitchTab((g_cur + 1) % (int)g_tabs.size()); return true;
        case VK_PRIOR: SwitchTab((g_cur + (int)g_tabs.size() - 1) % (int)g_tabs.size()); return true;
        case VK_NEXT: SwitchTab((g_cur + 1) % (int)g_tabs.size()); return true;
        case VK_OEM_PLUS: case VK_ADD: g_fontPt = std::min(40, g_fontPt + 1); ApplyFont(); return true;
        case VK_OEM_MINUS: case VK_SUBTRACT: g_fontPt = std::max(6, g_fontPt - 1); ApplyFont(); return true;
        case '0': case VK_NUMPAD0: g_fontPt = 12; ApplyFont(); return true;
        case 'C': if (p->sel) { DoCommand(CM_COPY, p); return true; } return false;
        case 'V': Paste(p); return true;
        }
    }
    if (alt && !ctrl) {
        if (!shift) {
            switch (vk) {
            case VK_LEFT: if (Pane* n = Neighbor(p, -1, 0)) FocusPane(n); return true;
            case VK_RIGHT: if (Pane* n = Neighbor(p, 1, 0)) FocusPane(n); return true;
            case VK_UP: if (Pane* n = Neighbor(p, 0, -1)) FocusPane(n); return true;
            case VK_DOWN: if (Pane* n = Neighbor(p, 0, 1)) FocusPane(n); return true;
            case VK_RETURN: ToggleFullscreen(); return true;
            }
            if (vk >= '1' && vk <= '9') { int i = vk == '9' ? (int)g_tabs.size() - 1 : (int)(vk - '1'); if (i < (int)g_tabs.size()) SwitchTab(i); return true; }
        } else {
            if (vk == VK_OEM_PLUS || vk == VK_ADD) { SplitPane(p, true); return true; }
            if (vk == VK_OEM_MINUS || vk == VK_SUBTRACT) { SplitPane(p, false); return true; }
        }
    }
    if (!ctrl && !alt && vk == VK_F11) { ToggleFullscreen(); return true; }
    if (shift && !ctrl && !alt && !p->term.alt) {
        int page = std::max(1, p->term.rows - 1);
        switch (vk) {
        case VK_PRIOR: p->scroll = std::min((int)p->term.sb.size(), p->scroll + page); InvalidateRect(p->hwnd, nullptr, FALSE); return true;
        case VK_NEXT: p->scroll = std::max(0, p->scroll - page); InvalidateRect(p->hwnd, nullptr, FALSE); return true;
        case VK_HOME: p->scroll = (int)p->term.sb.size(); InvalidateRect(p->hwnd, nullptr, FALSE); return true;
        case VK_END: p->scroll = 0; InvalidateRect(p->hwnd, nullptr, FALSE); return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------
//  Ratón en el panel
// ---------------------------------------------------------------------
static void SendMouse(Pane* p, int button, int col, int row, bool press, bool motion, int mods) {
    int cb = button + (motion ? 32 : 0) + mods;
    if (p->term.mouseSgr) {
        std::string s = "\x1b[<" + std::to_string(cb) + ";" + std::to_string(col + 1) + ";" + std::to_string(row + 1) + (press ? "M" : "m");
        SendRaw(p, s);
    } else {
        if (!press) cb = 3 + (motion ? 32 : 0) + mods;
        if (col > 222 || row > 222) return;
        std::string s = "\x1b[M";
        s += (char)(32 + cb); s += (char)(33 + col); s += (char)(33 + row);
        SendRaw(p, s);
    }
}
static bool IsWordCh(uint32_t c) {
    if (c == 0 || c == L' ' || c == L'\t') return false;
    static const wchar_t* stop = L"\"'`()[]{}<>|;,";
    return c > 0xFFFF || !wcschr(stop, (wchar_t)c);
}
static std::wstring UrlAt(Pane* p, int64_t line, int col) {
    int idx = (int)(line - BaseId(p->term));
    if (idx < 0 || idx >= p->term.TotalLines()) return L"";
    std::wstring s = p->term.LineText(idx, 0, -1, false);
    // índice de carácter ≈ columna (las celdas anchas lo desplazan, se ignora)
    if (col >= (int)s.size()) return L"";
    int a = col, b = col;
    auto ok = [&](wchar_t c) { return c > 32 && !wcschr(L"\"'<>`|{}^", c); };
    if (!ok(s[col])) return L"";
    while (a > 0 && ok(s[a - 1])) --a;
    while (b + 1 < (int)s.size() && ok(s[b + 1])) ++b;
    std::wstring u = s.substr(a, b - a + 1);
    size_t h = u.find(L"http://");
    if (h == std::wstring::npos) h = u.find(L"https://");
    if (h == std::wstring::npos) { if (StartsWithI(u, L"www.")) u = L"https://" + u; else return L""; }
    else u = u.substr(h);
    while (!u.empty() && wcschr(L".,;:)]!?", u.back())) u.pop_back();
    return u;
}

static LRESULT CALLBACK PaneProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    Pane* p = PaneById((int)GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!p) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintPane(p, dc); EndPaint(h, &ps); return 0; }
    case WM_SIZE: FitPane(p, true); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_SETFOCUS:
        if (p->tab->focus != p) { p->tab->focus = p; InvalidateRect(g_hWnd, nullptr, FALSE); UpdateTitle(); }
        g_blinkOn = true;
        if (p->term.focusReport) SendRaw(p, "\x1b[I");
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_KILLFOCUS:
        if (p->term.focusReport) SendRaw(p, "\x1b[O");
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_FIND && HIWORD(wp) == EN_CHANGE && p->find) {
            wchar_t b[512];
            GetWindowTextW(p->find, b, 512);
            p->findText = b;
            RunFind(p);
        }
        return 0;
    case WM_CTLCOLOREDIT: return DarkCtlColor(m, wp, lp);
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS | DLGC_WANTCHARS | DLGC_WANTARROWS | DLGC_WANTTAB;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
        bool altGr = GetKeyState(VK_RMENU) < 0 && ctrl;
        g_eatChar = false;
        if (wp == VK_SHIFT || wp == VK_CONTROL || wp == VK_MENU) return 0;
        if (!altGr && Shortcut(p, (UINT)wp, ctrl, shift, alt)) { g_eatChar = true; return 0; }
        if (m == WM_SYSKEYDOWN && wp == VK_F4) return DefWindowProcW(h, m, wp, lp);
        if (p->exited && wp == VK_RETURN) { RestartPane(p); g_eatChar = true; return 0; }
        if (altGr) return 0;
        if (wp == VK_TAB && shift && !ctrl) { SendInput(p, "\x1b[Z"); g_eatChar = true; return 0; }
        if (wp == VK_SPACE && ctrl) { SendInput(p, std::string(1, '\0')); g_eatChar = true; return 0; }
        if (ctrl && !alt && (wp == '2' || wp == VK_OEM_3)) {}   // Ctrl+@ etc: se dejan
        std::string s = KeySeq(p, (UINT)wp, shift, ctrl, alt);
        if (!s.empty()) { SendInput(p, s); g_eatChar = true; return 0; }
        if (m == WM_SYSKEYDOWN) return 0;
        return 0;
    }
    case WM_SYSKEYUP: if (wp == VK_MENU || wp == VK_F10) return 0; break;
    case WM_CHAR: case WM_SYSCHAR: {
        if (g_eatChar) { g_eatChar = false; return 0; }
        if (p->exited) return 0;
        wchar_t c = (wchar_t)wp;
        if (m == WM_SYSCHAR && c == L' ') return DefWindowProcW(h, m, wp, lp);
        std::string pre = m == WM_SYSCHAR ? "\x1b" : "";
        if (c >= 0xD800 && c <= 0xDBFF) { g_hiSur = c; return 0; }
        std::wstring w;
        if (c >= 0xDC00 && c <= 0xDFFF) { if (!g_hiSur) return 0; w += g_hiSur; w += c; g_hiSur = 0; }
        else if (c == 0x08) { SendInput(p, pre + "\x7f"); return 0; }   // Retroceso
        else if (c == 0x7F) { SendInput(p, pre + "\x08"); return 0; }   // Ctrl+Retroceso
        else w = c;
        SendInput(p, pre + WToUtf8(w));
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) { g_fontPt = std::max(6, std::min(40, g_fontPt + (d > 0 ? 1 : -1))); ApplyFont(); return 0; }
        int lines = 3 * (d / WHEEL_DELTA ? d / WHEEL_DELTA : (d > 0 ? 1 : -1));
        if (p->term.mouseMode && !(GET_KEYSTATE_WPARAM(wp) & MK_SHIFT)) {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(h, &pt);
            int col = std::max(0, std::min((int)(pt.x - PAD()) / g_cw, p->term.cols - 1)), row = std::max(0, std::min((int)(pt.y - PAD()) / g_ch, p->term.rows - 1));
            for (int i = 0; i < abs(lines) / 3 + 1; ++i) SendMouse(p, d > 0 ? 64 : 65, col, row, true, false, 0);
            return 0;
        }
        if (p->term.alt) {   // programas a pantalla completa sin ratón: flechas
            std::string k = d > 0 ? (p->term.appCursor ? "\x1bOA" : "\x1b[A") : (p->term.appCursor ? "\x1bOB" : "\x1b[B");
            std::string s;
            for (int i = 0; i < abs(lines); ++i) s += k;
            SendRaw(p, s);
            return 0;
        }
        p->scroll = std::max(0, std::min((int)p->term.sb.size(), p->scroll + lines));
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        SetFocus(h);
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT rc;
        GetClientRect(h, &rc);
        bool shift = (wp & MK_SHIFT) != 0, ctrl = (wp & MK_CONTROL) != 0, alt = GetKeyState(VK_MENU) < 0;
        if (pt.x >= rc.right - SBW() - S(2) && p->term.sb.size()) {   // barra de desplazamiento
            p->mouseDown = true;
            SetCapture(h);
            int total = p->term.TotalLines();
            int top = (int)((int64_t)pt.y * (total - p->term.rows) / std::max(1L, rc.bottom));
            p->scroll = std::max(0, std::min((int)p->term.sb.size(), (int)p->term.sb.size() - top));
            p->lastMouseCell = -2;
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        int64_t line;
        int col;
        CellFromPt(p, pt.x, pt.y, line, col);
        if (p->term.mouseMode && !shift) {
            int row = (int)(line - BaseId(p->term)) - TopIdx(*p);
            SendMouse(p, 0, col, row, true, false, (ctrl ? 16 : 0));
            p->mouseDown = true;
            SetCapture(h);
            return 0;
        }
        if (ctrl) { std::wstring u = UrlAt(p, line, col); if (!u.empty()) { ShellExecuteW(nullptr, L"open", u.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return 0; } }
        ULONGLONG now = GetTickCount64();
        if (now - p->lastClick < GetDoubleClickTime() && abs(pt.x - p->clickPt.x) < S(6) && abs(pt.y - p->clickPt.y) < S(6)) ++p->clicks;
        else p->clicks = 1;
        p->lastClick = now;
        p->clickPt = pt;
        if (shift && p->sel) { p->sbL = line; p->sbC = col; p->selecting = true; }
        else if (p->clicks == 2) {   // palabra
            int idx = (int)(line - BaseId(p->term));
            const Line& l = p->term.LineAt(idx);
            int a = col, b = col;
            if (col < (int)l.c.size() && IsWordCh(l.c[col].ch)) {
                while (a > 0 && (IsWordCh(l.c[a - 1].ch) || (l.c[a - 1].at & AT_WCONT))) --a;
                while (b + 1 < (int)l.c.size() && (IsWordCh(l.c[b + 1].ch) || (l.c[b + 1].at & AT_WCONT))) ++b;
            }
            p->sel = true; p->selBlock = false; p->saL = p->sbL = line; p->saC = a; p->sbC = b; p->selecting = false;
            if (g_copyOnSelect) CopySel(p);
        } else if (p->clicks >= 3) {   // línea (con sus continuaciones)
            int idx = (int)(line - BaseId(p->term));
            int a = idx, b = idx;
            while (a > 0 && p->term.LineAt(a - 1).wrapped) --a;
            while (b + 1 < p->term.TotalLines() && p->term.LineAt(b).wrapped) ++b;
            p->sel = true; p->selBlock = false; p->saL = BaseId(p->term) + a; p->sbL = BaseId(p->term) + b; p->saC = 0; p->sbC = p->term.cols - 1; p->selecting = false;
            if (g_copyOnSelect) CopySel(p);
        } else {
            p->sel = false;
            p->selecting = true;
            p->selBlock = alt;
            p->saL = p->sbL = line;
            p->saC = p->sbC = col;
        }
        p->mouseDown = true;
        SetCapture(h);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (p->mouseDown && p->lastMouseCell == -2) {   // arrastrando la barra
            RECT rc;
            GetClientRect(h, &rc);
            int total = p->term.TotalLines();
            int top = (int)((int64_t)std::max(0L, (LONG)pt.y) * (total - p->term.rows) / std::max(1L, rc.bottom));
            p->scroll = std::max(0, std::min((int)p->term.sb.size(), (int)p->term.sb.size() - top));
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        if (p->term.mouseMode && !(wp & MK_SHIFT) && !p->selecting) {
            int col = std::max(0, std::min((int)(pt.x - PAD()) / g_cw, p->term.cols - 1)), row = std::max(0, std::min((int)(pt.y - PAD()) / g_ch, p->term.rows - 1));
            int cell = row * 1000 + col;
            if (cell != p->lastMouseCell) {
                p->lastMouseCell = cell;
                if ((p->term.mouseMode == 1002 && (wp & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON))) || p->term.mouseMode == 1003)
                    SendMouse(p, (wp & MK_LBUTTON) ? 0 : (wp & MK_MBUTTON) ? 1 : (wp & MK_RBUTTON) ? 2 : 3, col, row, true, true, 0);
            }
            return 0;
        }
        if (p->selecting && (wp & MK_LBUTTON)) {
            int64_t line;
            int col;
            CellFromPt(p, pt.x, pt.y, line, col);
            if (line != p->sbL || col != p->sbC || !p->sel) {
                p->sbL = line; p->sbC = col;
                if (p->sbL != p->saL || p->sbC != p->saC) p->sel = true;
                InvalidateRect(h, nullptr, FALSE);
            }
            RECT rc;
            GetClientRect(h, &rc);
            if (pt.y < 0 || pt.y > rc.bottom) SetTimer(h, TM_AUTOSCROLL, 50, nullptr); else KillTimer(h, TM_AUTOSCROLL);
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == TM_AUTOSCROLL) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            RECT rc;
            GetClientRect(h, &rc);
            if (!p->selecting) { KillTimer(h, TM_AUTOSCROLL); return 0; }
            if (pt.y < 0) p->scroll = std::min((int)p->term.sb.size(), p->scroll + 1 + (int)(-pt.y) / g_ch);
            else if (pt.y > rc.bottom) p->scroll = std::max(0, p->scroll - 1 - (int)(pt.y - rc.bottom) / g_ch);
            int64_t line;
            int col;
            CellFromPt(p, pt.x, std::max(0L, std::min(pt.y, rc.bottom - 1)), line, col);
            p->sbL = line; p->sbC = col; p->sel = true;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP: {
        KillTimer(h, TM_AUTOSCROLL);
        if (GetCapture() == h) ReleaseCapture();
        if (p->lastMouseCell == -2) { p->lastMouseCell = -1; p->mouseDown = false; return 0; }
        if (p->term.mouseMode && !(wp & MK_SHIFT) && !p->selecting) {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            int col = std::max(0, std::min((int)(pt.x - PAD()) / g_cw, p->term.cols - 1)), row = std::max(0, std::min((int)(pt.y - PAD()) / g_ch, p->term.rows - 1));
            SendMouse(p, 0, col, row, false, false, 0);
            p->mouseDown = false;
            return 0;
        }
        p->mouseDown = false;
        if (p->selecting) {
            p->selecting = false;
            if (p->sel && g_copyOnSelect) CopySel(p);
        }
        return 0;
    }
    case WM_RBUTTONDOWN: SetFocus(h); return 0;
    case WM_RBUTTONUP: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (p->term.mouseMode && !(wp & MK_SHIFT)) {
            int col = std::max(0, std::min((int)(pt.x - PAD()) / g_cw, p->term.cols - 1)), row = std::max(0, std::min((int)(pt.y - PAD()) / g_ch, p->term.rows - 1));
            SendMouse(p, 2, col, row, true, false, 0);
            SendMouse(p, 2, col, row, false, false, 0);
            return 0;
        }
        ClientToScreen(h, &pt);
        PaneContextMenu(p, pt);
        return 0;
    }
    case WM_MBUTTONUP: if (!p->term.mouseMode) Paste(p, p->sel ? SelText(*p) : L""); return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            RECT rc;
            GetClientRect(h, &rc);
            SetCursor(LoadCursor(nullptr, pt.x >= rc.right - SBW() - S(2) ? IDC_ARROW : IDC_IBEAM));
            return TRUE;
        }
        break;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Barra superior: marca, pestañas y botones
// ---------------------------------------------------------------------
struct TopBtn { RECT r; int id; std::wstring text; };
static std::vector<RECT> g_tabRc;
static std::vector<TopBtn> g_topBtns;
static RECT g_plusRc, g_profRc;
static int g_tabHover = -1, g_tabHoverClose = -1, g_tabDrag = -1, g_btnHover = -1;
static POINT g_tabDown;
static HICON g_appIcon;
static HWND g_renameEdit;
static int g_renameTab = -1;
enum { TB_SPLIT = 1, TB_SCHEME, TB_SETTINGS };
static void TopLayout(HDC dc) {
    RECT rc;
    GetClientRect(g_hTop, &rc);
    g_topBtns.clear();
    int x = rc.right - S(8);
    const wchar_t* names[] = { L"⚙  Ajustes ▾", L"🎨  Esquema ▾", L"⊞  Paneles ▾" };
    int ids[] = { TB_SETTINGS, TB_SCHEME, TB_SPLIT };
    for (int i = 0; i < 3; ++i) {
        int w = TextW(dc, names[i], g_hFont) + S(26);
        g_topBtns.push_back({ { x - w, S(7), x, rc.bottom - S(5) }, ids[i], names[i] });
        x -= w + S(6);
    }
    int right = x - S(10);
    int left = S(130);
    int n = (int)g_tabs.size();
    int plusW = S(30), profW = S(24);
    int avail = right - left - plusW - profW - S(8);
    int w = n ? std::max(S(90), std::min(S(220), avail / n)) : S(200);
    g_tabRc.clear();
    int tx = left;
    for (int i = 0; i < n; ++i) { g_tabRc.push_back({ tx, S(6), std::min(tx + w, left + avail), rc.bottom }); tx += w + S(3); }
    tx = std::min(tx, left + avail);
    g_plusRc = { tx + S(2), S(8), tx + S(2) + plusW, rc.bottom - S(4) };
    g_profRc = { g_plusRc.right, S(8), g_plusRc.right + profW, rc.bottom - S(4) };
}
static RECT TabCloseRc(const RECT& r) { int s = S(18); return { r.right - s - S(8), (r.top + r.bottom - s) / 2, r.right - S(8), (r.top + r.bottom + s) / 2 }; }
static void PaintTop(HDC hdc) {
    RECT rc;
    GetClientRect(g_hTop, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    FillR(dc, rc, RGB(12, 13, 18));
    TopLayout(dc);
    if (g_appIcon) DrawIconEx(dc, S(12), (rc.bottom - S(22)) / 2 + S(1), g_appIcon, S(22), S(22), 0, nullptr, DI_NORMAL);
    RECT br = { S(40), 0, S(128), rc.bottom };
    Txt(dc, L"Terminal", br, K_TEXT, g_hFontTitle);
    for (int i = 0; i < (int)g_tabs.size() && i < (int)g_tabRc.size(); ++i) {
        RECT r = g_tabRc[i];
        bool act = i == g_cur, hov = i == g_tabHover;
        Tab& t = *g_tabs[i];
        RECT box = { r.left, r.top, r.right, r.bottom + S(10) };
        RoundBox(dc, box, act ? K_BG : hov ? RGB(30, 33, 42) : RGB(20, 22, 29), act ? K_BORDER : RGB(20, 22, 29), S(12));
        if (act) { RECT ac = { r.left + S(10), r.top, r.right - S(10), r.top + S(2) }; FillR(dc, ac, t.broadcast ? K_ORANGE : K_ACCENT); }
        Pane* fp = t.focus ? t.focus : t.panes.front().get();
        const Profile* pr = fp->profile < (int)g_profiles.size() ? &g_profiles[fp->profile] : nullptr;
        RECT ir = { r.left + S(8), r.top, r.left + S(28), r.bottom };
        if (pr) Txt(dc, pr->icon, ir, pr->color, g_hFontIcon, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT tr = { r.left + S(30), r.top, r.right - S(30), r.bottom };
        COLORREF tc = t.bell ? K_YELLOW : act ? K_TEXT : K_TEXT2;
        Txt(dc, TabTitle(t), tr, tc, act ? g_hFontBold : g_hFont);
        if (t.broadcast) { RECT dot = { r.right - S(40), r.top + S(9), r.right - S(33), r.top + S(16) }; RoundBox(dc, dot, K_ORANGE, K_ORANGE, S(7)); }
        if (act || hov) {
            RECT cr = TabCloseRc(r);
            if (g_tabHoverClose == i) RoundBox(dc, cr, RGB(150, 45, 60), RGB(150, 45, 60), S(6));
            Txt(dc, L"✕", cr, K_TEXT2, g_hFontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
    bool ph = g_btnHover == 100, prh = g_btnHover == 101;
    RoundBox(dc, g_plusRc, ph ? RGB(60, 40, 95) : RGB(24, 27, 35), ph ? K_ACCENT : RGB(24, 27, 35), S(10));
    Txt(dc, L"+", g_plusRc, K_TEXT, g_hFontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    RoundBox(dc, g_profRc, prh ? RGB(60, 40, 95) : RGB(24, 27, 35), prh ? K_ACCENT : RGB(24, 27, 35), S(10));
    Txt(dc, L"▾", g_profRc, K_TEXT2, g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    for (auto& b : g_topBtns) {
        bool hv = g_btnHover == b.id;
        COLORREF bg = hv ? RGB(60, 40, 95) : RGB(30, 33, 43);
        RoundBox(dc, b.r, bg, hv ? K_ACCENT : bg, S(10));
        Txt(dc, b.text, b.r, K_TEXT, g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static void ShowTopMenu(int id, RECT r) {
    POINT pt = { r.left, r.bottom + S(2) };
    ClientToScreen(g_hTop, &pt);
    HMENU m = CreatePopupMenu();
    Pane* p = FP();
    if (id == TB_SPLIT) {
        AppendMenuW(m, MF_STRING, CM_SPLITH, L"Dividir lado a lado\tCtrl+Mayús+E");
        AppendMenuW(m, MF_STRING, CM_SPLITV, L"Dividir arriba / abajo\tCtrl+Mayús+O");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)ProfileMenu(CM_SPLITPROF0), L"Dividir lado a lado con…");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)ProfileMenu(CM_SPLITPROFV0), L"Dividir arriba / abajo con…");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        HMENU lay = CreatePopupMenu();
        AppendMenuW(lay, MF_STRING, CM_LAYOUT0 + 1, L"▯▯   2 columnas");
        AppendMenuW(lay, MF_STRING, CM_LAYOUT0 + 2, L"▭▭   2 filas");
        AppendMenuW(lay, MF_STRING, CM_LAYOUT0 + 3, L"▯▯▯   3 columnas");
        AppendMenuW(lay, MF_STRING, CM_LAYOUT0 + 4, L"⊞   Cuadrícula 2 × 2");
        AppendMenuW(lay, MF_STRING, CM_LAYOUT0 + 5, L"◧   1 grande + 2 a la derecha");
        AppendMenuW(lay, MF_STRING, CM_LAYOUT0 + 6, L"⬓   Principal + consola abajo");
        AppendMenuW(m, MF_POPUP, (UINT_PTR)lay, L"Diseño en pestaña nueva");
        AppendMenuW(m, MF_STRING | (p && p->tab->panes.size() > 1 ? 0 : MF_GRAYED) | (p && p->tab->zoom ? MF_CHECKED : 0), CM_ZOOM, L"Ampliar panel actual\tCtrl+Mayús+X");
        AppendMenuW(m, MF_STRING | (p && p->tab->panes.size() > 1 ? 0 : MF_GRAYED), CM_EQUAL, L"Igualar tamaños");
        AppendMenuW(m, MF_STRING | (p && p->tab->broadcast ? MF_CHECKED : 0), CM_BROADCAST, L"Transmitir a todos los paneles\tCtrl+Mayús+B");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, CM_CLOSE, L"Cerrar panel actual\tCtrl+Mayús+W");
    } else if (id == TB_SCHEME) {
        DestroyMenu(m);
        m = SchemeMenu(CM_SCHEME0, g_scheme, false);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        if (p) AppendMenuW(m, MF_POPUP, (UINT_PTR)SchemeMenu(CM_PSCHEME0, p->scheme, true), L"Solo el panel actual");
    } else if (id == TB_SETTINGS) {
        SettingsMenuItems(m);
    } else if (id == 101) {
        DestroyMenu(m);
        m = ProfileMenu(CM_PROFILE0);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        HMENU adm = ProfileMenu(CM_ADMIN0);
        AppendMenuW(m, MF_POPUP, (UINT_PTR)adm, L"🛡  Como administrador (ventana nueva)");
    }
    int c = TrackPopupMenu(m, TPM_RETURNCMD, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    if (c) DoCommand(c, p);
    else if (FP()) SetFocus(FP()->hwnd);
}
static WNDPROC g_renameOld;
static void EndRename(bool ok) {
    if (!g_renameEdit) return;
    if (ok && g_renameTab >= 0 && g_renameTab < (int)g_tabs.size()) {
        wchar_t b[256];
        GetWindowTextW(g_renameEdit, b, 256);
        g_tabs[g_renameTab]->name = TrimSpaces(b);
    }
    HWND e = g_renameEdit;
    g_renameEdit = nullptr;
    DestroyWindow(e);
    UpdateTitle();
    if (FP()) SetFocus(FP()->hwnd);
}
static LRESULT CALLBACK RenameProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_KEYDOWN && wp == VK_RETURN) { EndRename(true); return 0; }
    if (m == WM_KEYDOWN && wp == VK_ESCAPE) { EndRename(false); return 0; }
    if (m == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) return 0;
    if (m == WM_KILLFOCUS) { LRESULT r = CallWindowProcW(g_renameOld, h, m, wp, lp); PostMessageW(g_hTop, WM_APP + 50, 0, 0); return r; }
    return CallWindowProcW(g_renameOld, h, m, wp, lp);
}
static LRESULT CALLBACK TopProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintTop(dc); EndPaint(h, &ps); return 0; }
    case WM_APP + 50: EndRename(true); return 0;
    case WM_CTLCOLOREDIT: return DarkCtlColor(m, wp, lp);
    case WM_MOUSEMOVE: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hov = -1, hc = -1, bh = -1;
        for (int i = 0; i < (int)g_tabRc.size(); ++i) if (PtInRect(&g_tabRc[i], p)) { hov = i; RECT cr = TabCloseRc(g_tabRc[i]); if (PtInRect(&cr, p)) hc = i; }
        if (PtInRect(&g_plusRc, p)) bh = 100;
        if (PtInRect(&g_profRc, p)) bh = 101;
        for (auto& b : g_topBtns) if (PtInRect(&b.r, p)) bh = b.id;
        if (g_tabDrag >= 0 && abs(p.x - g_tabDown.x) > S(8) && hov >= 0 && hov != g_tabDrag) {
            std::swap(g_tabs[hov], g_tabs[g_tabDrag]);
            if (g_cur == g_tabDrag) g_cur = hov; else if (g_cur == hov) g_cur = g_tabDrag;
            g_tabDrag = hov;
        }
        if (hov != g_tabHover || hc != g_tabHoverClose || bh != g_btnHover || g_tabDrag >= 0) {
            g_tabHover = hov; g_tabHoverClose = hc; g_btnHover = bh;
            InvalidateRect(h, nullptr, FALSE);
        }
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: g_tabHover = g_tabHoverClose = g_btnHover = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (PtInRect(&g_plusRc, p)) { DoCommand(CM_NEWTAB, FP()); return 0; }
        if (PtInRect(&g_profRc, p)) { ShowTopMenu(101, g_profRc); return 0; }
        for (auto& b : g_topBtns) if (PtInRect(&b.r, p)) { RECT r = b.r; int id = b.id; ShowTopMenu(id, r); return 0; }
        for (int i = 0; i < (int)g_tabRc.size(); ++i)
            if (PtInRect(&g_tabRc[i], p)) {
                RECT cr = TabCloseRc(g_tabRc[i]);
                if (PtInRect(&cr, p)) { CloseTabAt(i); return 0; }
                if (i != g_cur) SwitchTab(i);
                g_tabDrag = i;
                g_tabDown = p;
                SetCapture(h);
                return 0;
            }
        // arrastrar la ventana desde la zona vacía
        ReleaseCapture();
        SendMessageW(g_hWnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return 0;
    }
    case WM_LBUTTONUP: if (GetCapture() == h) ReleaseCapture(); g_tabDrag = -1; InvalidateRect(h, nullptr, FALSE); if (FP()) SetFocus(FP()->hwnd); return 0;
    case WM_LBUTTONDBLCLK: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        for (int i = 0; i < (int)g_tabRc.size(); ++i)
            if (PtInRect(&g_tabRc[i], p)) {   // renombrar
                RECT r = g_tabRc[i];
                g_renameTab = i;
                g_renameEdit = CreateWindowExW(0, L"EDIT", TabTitle(*g_tabs[i]).c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, r.left + S(28), r.top + S(7), r.right - r.left - S(60), r.bottom - r.top - S(12), h, nullptr, g_hInst, nullptr);
                SendMessageW(g_renameEdit, WM_SETFONT, (WPARAM)g_hFont, TRUE);
                g_renameOld = (WNDPROC)SetWindowLongPtrW(g_renameEdit, GWLP_WNDPROC, (LONG_PTR)RenameProc);
                SetFocus(g_renameEdit);
                SendMessageW(g_renameEdit, EM_SETSEL, 0, -1);
                return 0;
            }
        if (PtInRect(&g_plusRc, p) || PtInRect(&g_profRc, p)) return 0;
        for (auto& b : g_topBtns) if (PtInRect(&b.r, p)) return 0;
        ShowWindow(g_hWnd, IsZoomed(g_hWnd) ? SW_RESTORE : SW_MAXIMIZE);
        return 0;
    }
    case WM_MBUTTONUP: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        for (int i = 0; i < (int)g_tabRc.size(); ++i) if (PtInRect(&g_tabRc[i], p)) { CloseTabAt(i); return 0; }
        return 0;
    }
    case WM_RBUTTONUP: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int idx = -1;
        for (int i = 0; i < (int)g_tabRc.size(); ++i) if (PtInRect(&g_tabRc[i], p)) idx = i;
        if (idx < 0) return 0;
        HMENU mn = CreatePopupMenu();
        AppendMenuW(mn, MF_STRING, 1, L"Duplicar pestaña");
        AppendMenuW(mn, MF_STRING, 5, L"Renombrar…");
        AppendMenuW(mn, MF_STRING, 2, L"Cerrar pestaña");
        AppendMenuW(mn, MF_STRING | (g_tabs.size() > 1 ? 0 : MF_GRAYED), 3, L"Cerrar las demás");
        ClientToScreen(h, &p);
        int c = TrackPopupMenu(mn, TPM_RETURNCMD, p.x, p.y, 0, g_hWnd, nullptr);
        DestroyMenu(mn);
        if (c == 1) { SwitchTab(idx); Pane* fp = T().focus; NewTab(fp->profile, !fp->term.cwd.empty() ? fp->term.cwd : fp->startDir); }
        else if (c == 2) CloseTabAt(idx);
        else if (c == 3) { Tab* keep = g_tabs[idx].get(); for (int i = (int)g_tabs.size() - 1; i >= 0; --i) if (g_tabs[i].get() != keep) CloseTabAt(i); }
        else if (c == 5) { POINT q = { (g_tabRc[idx].left + g_tabRc[idx].right) / 2, (g_tabRc[idx].top + g_tabRc[idx].bottom) / 2 }; SendMessageW(h, WM_LBUTTONDBLCLK, 0, MAKELPARAM(q.x, q.y)); }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Barra de estado
// ---------------------------------------------------------------------
static LRESULT CALLBACK StatusProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC dc = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HGDIOBJ ob = SelectObject(dc, bmp);
        FillR(dc, rc, RGB(11, 12, 16));
        Pane* p = FP();
        int x = S(12);
        if (p) {
            const Profile* pr = p->profile < (int)g_profiles.size() ? &g_profiles[p->profile] : nullptr;
            std::wstring s = (pr ? pr->icon + L" " + pr->name : L"") + Fmt(L"   ·   %d × %d", p->term.cols, p->term.rows);
            std::wstring dir = !p->term.cwd.empty() ? p->term.cwd : L"";
            if (!dir.empty()) s += L"   ·   📁 " + dir;
            RECT r = { x, 0, rc.right / 2 + S(120), rc.bottom };
            Txt(dc, s, r, K_TEXT2, g_hFontSmall);
            std::wstring mid;
            COLORREF mc = K_DIM;
            if (p->tab->broadcast) { mid = Fmt(L"📡 TRANSMITIENDO A %d PANELES", (int)p->tab->panes.size()); mc = K_ORANGE; }
            else if (p->tab->zoom) { mid = L"🔍 Panel ampliado (Ctrl+Mayús+X para volver)"; mc = K_CYAN; }
            else mid = L"🎨 " + std::wstring(SchemeOf(*p).name);
            RECT r2 = { rc.right / 2 + S(130), 0, rc.right - S(260), rc.bottom };
            Txt(dc, mid, r2, mc, g_hFontSmall);
        }
        RECT cr = { rc.right - S(260), 0, rc.right - S(12), rc.bottom };
        Txt(dc, kCredit, cr, K_ACCENT, g_hFontSmall, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static void PaintMain(HDC hdc) {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    if (HBITMAP wb = WallFor(dc, rc.right, rc.bottom)) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, wb);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
        BlendFill(dc, rc, RGB(8, 9, 13), 215);
    } else FillR(dc, rc, RGB(10, 11, 15));
    if (!g_tabs.empty()) {
        Tab& t = T();
        // bordes de los paneles: el activo en morado, transmitiendo en naranja
        for (auto& p : t.panes) {
            if (!IsWindowVisible(p->hwnd)) continue;
            RECT r;
            GetWindowRect(p->hwnd, &r);
            MapWindowPoints(nullptr, g_hWnd, (POINT*)&r, 2);
            InflateRect(&r, S(2), S(2));
            bool f = p.get() == t.focus;
            COLORREF c = t.broadcast ? (f ? K_ORANGE : RGB(150, 85, 40)) : (f && t.panes.size() > 1 ? K_ACCENT : RGB(38, 42, 54));
            RoundBox(dc, r, c, c, S(8));
        }
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static void OnPtyData(int id) {
    Pane* p = PaneById(id);
    if (!p || !p->pty) return;
    std::string d = p->pty->Take();
    if (d.empty()) return;
    uint64_t before = p->term.sbPushed;
    size_t sbBefore = p->term.sb.size();
    p->term.Feed(d.data(), d.size());
    if (!p->term.reply.empty()) { SendRaw(p, p->term.reply); p->term.reply.clear(); }
    if (p->scroll > 0) {   // mirando el historial: que no se mueva la vista
        int added = (int)(p->term.sbPushed - before);
        int dropped = (int)(sbBefore + added - p->term.sb.size());
        p->scroll = std::min((int)p->term.sb.size(), p->scroll + added - dropped + dropped);
    }
    if (p->term.titleChanged || p->term.cwdChanged) { p->term.titleChanged = p->term.cwdChanged = false; UpdateTitle(); }
    if (p->term.bell) {
        p->term.bell = false;
        if (p->tab != &T() || GetForegroundWindow() != g_hWnd) { p->tab->bell = true; FLASHWINFO fi = { sizeof(fi), g_hWnd, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0 }; FlashWindowEx(&fi); InvalidateRect(g_hTop, nullptr, FALSE); }
    }
    if (!p->findText.empty() && p->find) RunFind(p, true);
    InvalidateRect(p->hwnd, nullptr, FALSE);
}
static void OnPtyExit(int id) {
    Pane* p = PaneById(id);
    if (!p || !p->pty) return;
    OnPtyData(id);
    p->exited = true;
    p->exitCode = p->pty->exitCode;
    if (g_closeOnExit && p->exitCode == 0) { ClosePane(p); return; }
    InvalidateRect(p->hwnd, nullptr, FALSE);
}
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: g_hWnd = h; return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(640); mm->ptMinTrackSize.y = S(360); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintMain(dc); EndPaint(h, &ps); return 0; }
    case WM_PTYDATA: OnPtyData((int)lp); return 0;
    case WM_PTYEXIT: OnPtyExit((int)lp); return 0;
    case WM_SETFOCUS: if (FP()) SetFocus(FP()->hwnd); return 0;
    case WM_ACTIVATE: if (LOWORD(wp) != WA_INACTIVE && FP()) { SetFocus(FP()->find ? FP()->find : FP()->hwnd); } return 0;
    case WM_TIMER:
        if (wp == TM_BLINK) {
            g_blinkOn = !g_blinkOn;
            if (Pane* p = FP()) if (g_cursorBlink && GetFocus() == p->hwnd && p->scroll == 0) {
                RECT r = { PAD() + p->term.cx * g_cw - 2, PAD() + p->term.cy * g_ch, PAD() + (p->term.cx + 2) * g_cw + 2, PAD() + (p->term.cy + 1) * g_ch };
                InvalidateRect(p->hwnd, &r, FALSE);
            }
        } else if (wp == TM_STATUS) {
            bool any = false;
            ULONGLONG now = GetTickCount64();
            for (auto& p : T().panes) if (p->sizeUntil) { if (now >= p->sizeUntil) { p->sizeUntil = 0; InvalidateRect(p->hwnd, nullptr, FALSE); } else any = true; }
            if (!any) KillTimer(h, TM_STATUS);
        }
        return 0;
    case WM_SETCURSOR:
        if ((HWND)wp == h && LOWORD(lp) == HTCLIENT && !g_tabs.empty()) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            if (!T().zoom) if (Node* n = SplitAt(T().root.get(), pt)) { SetCursor(LoadCursor(nullptr, n->horiz ? IDC_SIZEWE : IDC_SIZENS)); return TRUE; }
        }
        break;
    case WM_LBUTTONDOWN: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (!g_tabs.empty() && !T().zoom) if (Node* n = SplitAt(T().root.get(), pt)) { g_dragSplit = n; SetCapture(h); }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_dragSplit && (wp & MK_LBUTTON)) {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            RECT r = g_dragSplit->rc;
            double v = g_dragSplit->horiz ? (double)(pt.x - r.left) / std::max(1L, r.right - r.left) : (double)(pt.y - r.top) / std::max(1L, r.bottom - r.top);
            g_dragSplit->ratio = std::max(0.08, std::min(0.92, v));
            Layout();
            UpdateWindow(h);
        }
        return 0;
    case WM_LBUTTONUP: if (g_dragSplit) { g_dragSplit = nullptr; ReleaseCapture(); if (FP()) SetFocus(FP()->hwnd); } return 0;
    case WM_LBUTTONDBLCLK: {   // doble clic en un separador: igualar
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (!g_tabs.empty()) if (Node* n = SplitAt(T().root.get(), pt)) { n->ratio = 0.5; Layout(); }
        return 0;
    }
    case WM_CTLCOLOREDIT: return DarkCtlColor(msg, wp, lp);
    case WM_CLOSE: {
        int n = 0;
        for (auto& t : g_tabs) n += (int)t->panes.size();
        if (n > 1) {
            std::wstring m = Fmt(L"Hay %d paneles abiertos. ¿Cerrar todos?", n);
            if (MessageBoxW(h, m.c_str(), L"Cerrar Terminal", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        }
        SaveConfig();
        for (auto& t : g_tabs) for (auto& p : t->panes) if (p->pty && p->pty->pi.hProcess) TerminateProcess(p->pty->pi.hProcess, 0);
        DestroyWindow(h);
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Pruebas sin ventana
//    Terminal.exe /vt entrada.bin salida.txt [cols filas]
//    Terminal.exe /ejecutar "comando" salida.txt
// ---------------------------------------------------------------------
static std::wstring DumpTerm(const Term& t) {
    std::wstring s = Fmt(L"cols=%d filas=%d cursor=%d,%d historial=%d alt=%d titulo=[%s] carpeta=[%s]\r\n", t.cols, t.rows, t.cx, t.cy, (int)t.sb.size(), t.alt, t.title.c_str(), t.cwd.c_str());
    int colored = 0, bold = 0, wide = 0;
    for (int i = 0; i < t.TotalLines(); ++i)
        for (auto& c : t.LineAt(i).c) { if (c.fg != COL_DEFAULT || c.bg != COL_DEFAULT) ++colored; if (c.at & AT_BOLD) ++bold; if (c.at & AT_WIDE) ++wide; }
    s += Fmt(L"celdas con color=%d negrita=%d anchas=%d\r\n----\r\n", colored, bold, wide);
    int last = t.TotalLines() - 1;
    while (last > 0 && t.LineText(last).empty()) --last;
    for (int i = 0; i <= last; ++i) s += Fmt(L"%s%s\r\n", i < (int)t.sb.size() ? L"h|" : L" |", t.LineText(i).c_str());
    return s;
}
static void WriteUtf8(const std::wstring& path, const std::wstring& s) {
    std::string u = WToUtf8(s);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(h); }
}
static int HeadlessVt(const std::wstring& in, const std::wstring& out, int cols, int rows) {
    HANDLE h = CreateFileW(in.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 2;
    std::string d;
    char b[65536];
    DWORD got;
    while (ReadFile(h, b, sizeof(b), &got, nullptr) && got) d.append(b, got);
    CloseHandle(h);
    Term t;
    t.Resize(cols, rows);
    t.Feed(d.data(), d.size());
    WriteUtf8(out, DumpTerm(t) + L"----\r\nrespuestas: " + Utf8ToW(t.reply.substr(0, 200)) + L"\r\n");
    return 0;
}
static int HeadlessRun(const std::wstring& cmd, const std::wstring& out, const std::wstring& keys = L"") {
    HWND sink = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_hInst, nullptr);
    auto pty = std::make_shared<Pty>();
    Term t;
    t.Resize(120, 30);
    std::wstring real = cmd;
    if (StartsWithI(cmd, L"perfil:")) { int i = _wtoi(cmd.c_str() + 7); if (i >= 0 && i < (int)g_profiles.size()) real = g_profiles[i].cmd; if (ContainsI(real, L"cmd.exe")) SetEnvironmentVariableW(L"PROMPT", ExpandEnv(kCmdPrompt).c_str()); }
    if (!pty->Start(real, L"", 120, 30, sink, WM_PTYDATA, WM_PTYEXIT, 1)) { WriteUtf8(out, L"ERROR: " + pty->err); return 3; }
    ULONGLONG t0 = GetTickCount64(), exitAt = 0;
    // teclas: \r = Enter, \e = Esc; se mandan de a una línea cada 1,5 s
    std::vector<std::string> pending;
    { std::wstring k = keys, cur; for (size_t i = 0; i < k.size(); ++i) { if (k[i] == L'\\' && i + 1 < k.size() && k[i + 1] == L'r') { cur += L'\r'; pending.push_back(WToUtf8(cur)); cur.clear(); ++i; } else if (k[i] == L'\\' && i + 1 < k.size() && k[i + 1] == L'e') { cur += L'\x1b'; ++i; } else cur += k[i]; } if (!cur.empty()) pending.push_back(WToUtf8(cur)); }
    size_t nextKey = 0;
    ULONGLONG lastKey = t0 + 1500;
    while (GetTickCount64() - t0 < 20000) {
        if (nextKey < pending.size() && GetTickCount64() > lastKey + 1500) { pty->Write(pending[nextKey++]); lastKey = GetTickCount64(); }
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.message == WM_PTYDATA) { std::string d = pty->Take(); t.Feed(d.data(), d.size()); if (!t.reply.empty()) { pty->Write(t.reply); t.reply.clear(); } }
            else if (m.message == WM_PTYEXIT && !exitAt) exitAt = GetTickCount64();
        }
        if (exitAt && GetTickCount64() - exitAt > 500) break;
        Sleep(10);
    }
    std::string d = pty->Take();
    t.Feed(d.data(), d.size());
    WriteUtf8(out, Fmt(L"salida=%lu tiempo=%llu ms\r\n", pty->exitCode, GetTickCount64() - t0) + DumpTerm(t));
    pty->Close();
    Sleep(300);
    return (int)pty->exitCode;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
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
    lf.lfHeight = -S(18);
    g_hFontTitle = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = -S(11);
    g_hFontSmall = CreateFontIndirectW(&lf);
    g_hFontIcon = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI Emoji");

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    LoadConfig();
    DetectProfiles();
    if (argv && argc >= 4 && EqualsI(argv[1], L"/vt")) {
        int r = HeadlessVt(argv[2], argv[3], argc >= 6 ? _wtoi(argv[4]) : 80, argc >= 6 ? _wtoi(argv[5]) : 24);
        TerminateProcess(GetCurrentProcess(), (UINT)r);
    }
    if (argv && argc >= 4 && EqualsI(argv[1], L"/ejecutar")) {
        int r = HeadlessRun(argv[2], argv[3], argc >= 5 ? argv[4] : L"");
        TerminateProcess(GetCurrentProcess(), (UINT)r);
    }
    int startProfile = -1, startLayout = 0;
    std::wstring startDir;
    for (int i = 1; argv && i < argc; ++i) {
        if (EqualsI(argv[i], L"/perfil") && i + 1 < argc) startProfile = _wtoi(argv[++i]);
        else if (EqualsI(argv[i], L"/diseno") && i + 1 < argc) startLayout = _wtoi(argv[++i]);
        else if (GetFileAttributesW(argv[i]) != INVALID_FILE_ATTRIBUTES) startDir = argv[i];
    }
    if (g_defProfile >= (int)g_profiles.size()) g_defProfile = 0;
    DarkInit();
    LoadWallpaper();
    MakeFonts();
    g_appIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, S(22), S(22), 0);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"TerminalTioMain";
    wc.style = CS_DBLCLKS;
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW c2 = {};
    c2.cbSize = sizeof(c2);
    c2.hInstance = hInst;
    c2.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c2.style = CS_DBLCLKS;
    c2.lpfnWndProc = TopProc; c2.lpszClassName = L"TTTop"; RegisterClassExW(&c2);
    c2.lpfnWndProc = StatusProc; c2.lpszClassName = L"TTStatus"; RegisterClassExW(&c2);
    c2.style = 0;
    c2.hCursor = LoadCursor(nullptr, IDC_IBEAM);
    c2.lpfnWndProc = PaneProc; c2.lpszClassName = L"TTPane"; RegisterClassExW(&c2);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1280), (int)(wa.right - wa.left)), ht = std::min(S(780), (int)(wa.bottom - wa.top));
    RECT wr = { wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, 0, 0 };
    wr.right = wr.left + w; wr.bottom = wr.top + ht;
    if (g_winRc.right - g_winRc.left > S(400) && g_winRc.bottom - g_winRc.top > S(250)) {
        RECT x;
        if (IntersectRect(&x, &g_winRc, &wa)) wr = g_winRc;
    }
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Terminal", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    g_hTop = CreateWindowExW(0, L"TTTop", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 10, 10, hwnd, nullptr, hInst, nullptr);
    g_hStatus = CreateWindowExW(0, L"TTStatus", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, hwnd, nullptr, hInst, nullptr);
    DarkApply(hwnd);
    if (g_winAlpha < 255) ApplyWinAlpha();
    if (g_topmost) SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    ShowWindow(hwnd, g_winMax ? SW_SHOWMAXIMIZED : nCmdShow);
    UpdateWindow(hwnd);
    if (!ConPtyAvailable()) MessageBoxW(hwnd, L"Esta versión de Windows no tiene ConPTY.\nHace falta Windows 10 (1809) o más nuevo.", L"Terminal", MB_OK | MB_ICONERROR);
    NewTab(startProfile >= 0 && startProfile < (int)g_profiles.size() ? startProfile : g_defProfile, startDir);
    if (startLayout >= 1 && startLayout <= 6) { ApplyLayout(startLayout); CloseTabAt(0); }
    SetTimer(hwnd, TM_BLINK, 530, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}
