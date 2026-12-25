// =====================================================================
//  Explorador - explorador de archivos con pestañas, vista previa
//  y buscador recursivo (nombre, tipo, tamaño, fecha y contenido).
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include <windowsx.h>
#include <dbt.h>
#include <sstream>
#include "ui_oscuro.h"
#include "vista.h"

enum {
    IDC_TABS = 100, IDC_BACK, IDC_FWD, IDC_UP, IDC_REFRESH, IDC_CRUMB, IDC_ADDR, IDC_SEARCH, IDC_FILTER, IDC_VIEW, IDC_NEWDIR,
    IDC_SIDE, IDC_LIST, IDC_PREV, IDC_PREVTEXT, IDC_STATUS,
    TM_PREVIEW = 1, TM_REFRESH, TM_SEARCHUI, TM_DRIVES,
    // menús
    ID_OPENTAB = 1, ID_COPYPATH, ID_OPENLOC, ID_FAVADD, ID_FAVDEL, ID_NEWDIR, ID_NEWTXT, ID_PASTE, ID_TERMINAL, ID_WINEXP, ID_PROPS, ID_REFRESH,
    ID_SELALL, ID_OPEN, ID_CUT, ID_COPY, ID_DELETE, ID_RENAME,
    ID_VIEW0 = 50, ID_VIEW1, ID_VIEW2, ID_HIDDEN, ID_PREVIEW,
    ID_F_TYPE0 = 100, ID_F_SIZE0 = 120, ID_F_DATE0 = 140, ID_F_CONTENT = 160, ID_F_HIDDEN, ID_F_CASE, ID_F_FILES, ID_F_DIRS, ID_F_HELP, ID_F_CLEAR
};
static const UINT WM_SEARCHRES = WM_APP + 5, WM_DIRCHANGE = WM_APP + 4, WM_SELNOEXT = WM_APP + 6;

// ---------------------------------------------------------------------
//  Estado
// ---------------------------------------------------------------------
struct Tab {
    int id = 0;
    std::wstring path;
    std::vector<std::wstring> back, fwd;
    std::vector<Item> items;
    bool search = false, searchDone = true, content = false;
    std::wstring query;
    std::wstring searchRoot;
    ULONGLONG searchT0 = 0, searchMs = 0;
    std::wstring selName;
    int top = 0;
    std::wstring err;
    int icon = -1;
};
static std::vector<std::unique_ptr<Tab>> g_tabs;
static int g_cur = 0, g_nextTabId = 1;
static int g_sortKey = COL_NAME;
static bool g_asc = true, g_hidden = false, g_showPreview = true, g_fCase = false, g_fFiles = false, g_fDirs = false, g_fHidden = false;
static int g_view = 0;
static std::vector<std::wstring> g_favs;
static std::wstring g_msg;
static Tab& T() { return *g_tabs[g_cur]; }

static HWND g_hTabs, g_hBack, g_hFwd, g_hUp, g_hRefresh, g_hCrumb, g_hAddr, g_hSearch, g_hFilter, g_hViewBtn, g_hNewDir, g_hSide, g_hList, g_hPrev, g_hPrevText, g_hStatus;
static HFONT g_hFontTitle, g_hFontMono, g_hFontBig;
static RECT g_cSide, g_cList, g_cPrev;
static PreviewResult* g_pv = nullptr;
static DropFwd g_drop;
static int g_dropRow = -1;

static void Navigate(const std::wstring& path, bool history = true, const std::wstring& select = L"");
static void Reload(bool keepSel = true);
static void SwitchTab(int i);
static void UpdateStatus();
static void UpdateChrome();
static void SchedulePreview();
static void SaveConfig();

// ---------------------------------------------------------------------
//  Dibujo común
// ---------------------------------------------------------------------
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
static void FillR(HDC dc, RECT r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }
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
static void Darken(HDC dc, const RECT& r, BYTE alpha) {
    static HDC bdc = nullptr;
    if (!bdc) {
        void* bits;
        bdc = CreateCompatibleDC(nullptr);
        HBITMAP b = MakeDib(1, 1, &bits);
        *(uint32_t*)bits = 0xFF000000;
        SelectObject(bdc, b);
    }
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, alpha, 0 };
    AlphaBlend(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, bdc, 0, 0, 1, 1, bf);
}
static void PaintBackdrop(HDC dc, int w, int h) {
    RECT r = { 0, 0, w, h };
    if (HBITMAP wb = WallFor(dc, w, h)) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(m, wb);
        BitBlt(dc, 0, 0, w, h, m, 0, 0, SRCCOPY);
        SelectObject(m, old);
        DeleteDC(m);
        Darken(dc, r, 160);
    } else FillRect(dc, &r, g_kBg);
}
static void Card(HDC dc, const RECT& r, const wchar_t* title) {
    RoundBox(dc, r, K_BG, K_BORDER, S(12));
    if (title) { RECT t = { r.left + S(12), r.top + S(5), r.right - S(12), r.top + S(25) }; Txt(dc, title, t, K_ACCENT, g_hFontBold); }
}
static COLORREF TypeColor(int t) {
    switch (t) {
    case FT_DIR: return K_YELLOW;
    case FT_IMAGE: return K_MAGENTA;
    case FT_VIDEO: return K_ORANGE;
    case FT_AUDIO: return K_AQUA;
    case FT_DOC: return K_BLUE;
    case FT_CODE: return K_CYAN;
    case FT_ARCHIVE: return K_RED;
    case FT_EXE: return K_GREEN;
    }
    return K_TEXT;
}
static void DrawButton(DRAWITEMSTRUCT* d) {
    bool en = !(d->itemState & ODS_DISABLED), down = (d->itemState & ODS_SELECTED) != 0;
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    FillRect(dc, &r, g_kBg);
    COLORREF bg = en ? RGB(38, 43, 56) : RGB(26, 29, 37);
    if (d->CtlID == IDC_NEWDIR) bg = en ? RGB(95, 55, 150) : bg;
    if (down) bg = Mix(bg, RGB(255, 255, 255), 30);
    RoundBox(dc, r, bg, bg, S(9));
    wchar_t t[64];
    GetWindowTextW(d->hwndItem, t, 64);
    Txt(dc, t, r, en ? K_TEXT : K_DIM, g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// ---------------------------------------------------------------------
//  Configuración (%APPDATA%\Explorador\config.txt)
// ---------------------------------------------------------------------
static std::wstring ConfigPath() {
    std::wstring d = ExpandEnv(L"%APPDATA%\\Explorador");
    CreateDirectoryW(d.c_str(), nullptr);
    return d + L"\\config.txt";
}
static std::wstring KnownDir(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) r = p;
    if (p) CoTaskMemFree(p);
    return r;
}
static void SaveConfig() {
    std::wstring s;
    for (size_t i = 0; i < g_tabs.size(); ++i) s += L"tab=" + (g_tabs[i]->search ? g_tabs[i]->searchRoot : g_tabs[i]->path) + L"\n";
    s += Fmt(L"cur=%d\nhidden=%d\npreview=%d\nview=%d\nsort=%d,%d\n", g_cur, g_hidden, g_showPreview, g_view, g_sortKey, g_asc);
    for (auto& f : g_favs) s += L"fav=" + f + L"\n";
    std::string u = WToUtf8(s);
    HANDLE h = CreateFileW(ConfigPath().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD w;
    WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr);
    CloseHandle(h);
}
static std::vector<std::wstring> LoadConfig(int& cur) {
    std::vector<std::wstring> tabs;
    cur = 0;
    for (auto& l : SplitLines(ReadTextFile(ConfigPath()))) {
        size_t e = l.find(L'=');
        if (e == std::wstring::npos) continue;
        std::wstring k = l.substr(0, e), v = l.substr(e + 1);
        if (k == L"tab") tabs.push_back(v);
        else if (k == L"cur") cur = _wtoi(v.c_str());
        else if (k == L"hidden") g_hidden = v == L"1";
        else if (k == L"preview") g_showPreview = v != L"0";
        else if (k == L"view") g_view = std::max(0, std::min(2, _wtoi(v.c_str())));
        else if (k == L"sort") { g_sortKey = std::max(0, std::min(NCOLS - 1, _wtoi(v.c_str()))); g_asc = v.find(L",0") == std::wstring::npos; }
        else if (k == L"fav" && !v.empty()) g_favs.push_back(v);
    }
    return tabs;
}

// ---------------------------------------------------------------------
//  Vigilante de la carpeta abierta (refresca solo al cambiar algo)
// ---------------------------------------------------------------------
static std::thread g_watchTh;
static HANDLE g_watchStop = nullptr;
static std::wstring g_watchPath;
static void StopWatch() {
    if (g_watchTh.joinable()) { SetEvent(g_watchStop); g_watchTh.join(); }
    g_watchPath.clear();
}
static void StartWatch(const std::wstring& path) {
    if (EqualsI(path, g_watchPath) && g_watchTh.joinable()) return;
    StopWatch();
    if (path.empty() || path == kThisPC) return;
    HANDLE ch = FindFirstChangeNotificationW(path.c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_ATTRIBUTES);
    if (ch == INVALID_HANDLE_VALUE) return;
    if (!g_watchStop) g_watchStop = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ResetEvent(g_watchStop);
    g_watchPath = path;
    HWND notify = g_hWnd;
    g_watchTh = std::thread([ch, notify]() {
        HANDLE hs[2] = { g_watchStop, ch };
        for (;;) {
            DWORD r = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
            if (r != WAIT_OBJECT_0 + 1) break;
            PostMessageW(notify, WM_DIRCHANGE, 0, 0);
            if (!FindNextChangeNotification(ch)) break;
        }
        FindCloseChangeNotification(ch);
    });
}

// ---------------------------------------------------------------------
//  Lista
// ---------------------------------------------------------------------
static std::vector<int> SelectedIdx() {
    std::vector<int> v;
    int i = -1;
    while ((i = ListView_GetNextItem(g_hList, i, LVNI_SELECTED)) >= 0) if (i < (int)T().items.size()) v.push_back(i);
    return v;
}
static std::vector<std::wstring> SelectedPaths() {
    std::vector<std::wstring> v;
    for (int i : SelectedIdx()) v.push_back(T().items[i].path);
    return v;
}
static bool CanWriteHere() { return !T().search && T().path != kThisPC; }
static void SetColumns() {
    bool s = T().search;
    int dirW = s ? S(330) : 0, matchW = (s && T().content) ? S(320) : 0;
    if (ListView_GetColumnWidth(g_hList, COL_DIR) != dirW) ListView_SetColumnWidth(g_hList, COL_DIR, dirW);
    if (ListView_GetColumnWidth(g_hList, COL_MATCH) != matchW) ListView_SetColumnWidth(g_hList, COL_MATCH, matchW);
    LVCOLUMNW lc = {};
    lc.mask = LVCF_TEXT;
    lc.pszText = (LPWSTR)(T().path == kThisPC ? L"Total" : L"Tamaño");
    ListView_SetColumn(g_hList, COL_SIZE, &lc);
    lc.pszText = (LPWSTR)(T().path == kThisPC ? L"Espacio" : L"Tipo");
    ListView_SetColumn(g_hList, COL_TYPE, &lc);
    HWND hdr = ListView_GetHeader(g_hList);
    for (int i = 0; i < NCOLS; ++i) {
        HDITEMW hi = {};
        hi.mask = HDI_FORMAT;
        Header_GetItem(hdr, i, &hi);
        hi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == g_sortKey) hi.fmt |= g_asc ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(hdr, i, &hi);
    }
}
static void SelectByName(const std::wstring& name, bool ensure) {
    if (name.empty()) return;
    auto& v = T().items;
    for (size_t i = 0; i < v.size(); ++i)
        if (EqualsI(v[i].name, name) || EqualsI(v[i].path, name)) {
            ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED);
            ListView_SetItemState(g_hList, (int)i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_SetSelectionMark(g_hList, (int)i);
            if (ensure) ListView_EnsureVisible(g_hList, (int)i, FALSE);
            return;
        }
}
static void FillList(bool keepSel, int top = -1) {
    std::set<std::wstring> sel;
    std::wstring focus;
    if (keepSel) {
        for (auto& p : SelectedPaths()) sel.insert(Lower(p));
        int f = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED);
        if (f >= 0 && f < (int)T().items.size()) focus = T().items[f].path;
    }
    SendMessageW(g_hList, WM_SETREDRAW, FALSE, 0);
    ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemCountEx(g_hList, (int)T().items.size(), 0);
    SetColumns();
    if (keepSel && !sel.empty()) {
        auto& v = T().items;
        for (size_t i = 0; i < v.size(); ++i) {
            if (sel.count(Lower(v[i].path))) ListView_SetItemState(g_hList, (int)i, LVIS_SELECTED, LVIS_SELECTED);
            if (EqualsI(v[i].path, focus)) ListView_SetItemState(g_hList, (int)i, LVIS_FOCUSED, LVIS_FOCUSED);
        }
    }
    if (top > 0 && g_view == 0) {
        RECT r;
        if (ListView_GetItemRect(g_hList, 0, &r, LVIR_BOUNDS)) ListView_Scroll(g_hList, 0, top * (r.bottom - r.top));
    } else if (top == 0) ListView_EnsureVisible(g_hList, 0, FALSE);
    SendMessageW(g_hList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_hList, nullptr, TRUE);
}
static void Reload(bool keepSel) {
    Tab& t = T();
    if (t.search) return;
    int top = ListView_GetTopIndex(g_hList);
    std::vector<Item> items;
    DWORD err = 0;
    if (!LoadFolder(t.path, g_hidden, items, err)) {
        if (GetFileAttributesW(t.path.c_str()) == INVALID_FILE_ATTRIBUTES) {   // la carpeta ya no existe: subir
            std::wstring p = t.path;
            while (p != kThisPC && GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) p = ParentOf(p);
            t.path = p;
            LoadFolder(t.path, g_hidden, items, err);
        }
    }
    SortItems(items, g_sortKey, g_asc);
    t.items = std::move(items);
    FillList(keepSel, keepSel ? top : 0);
    UpdateStatus();
    UpdateChrome();
}
static void Navigate(const std::wstring& path0, bool history, const std::wstring& select) {
    std::wstring path = path0;
    if (path.empty()) path = kThisPC;
    if (path != kThisPC) {
        path = ExpandEnv(path);
        if (path.size() == 2 && path[1] == L':') path += L'\\';
        wchar_t full[32768];
        if (GetFullPathNameW(path.c_str(), 32768, full, nullptr)) path = full;
        if (path.size() > 3 && path.back() == L'\\') path.pop_back();
        DWORD a = GetFileAttributesW(path.c_str());
        if (a == INVALID_FILE_ATTRIBUTES) { g_msg = L"No existe: " + path; MessageBeep(MB_ICONWARNING); UpdateStatus(); return; }
        if (!(a & FILE_ATTRIBUTE_DIRECTORY)) { Navigate(ParentOf(path), history, FileNameOf(path)); return; }
    }
    std::vector<Item> items;
    DWORD err = 0;
    if (!LoadFolder(path, g_hidden, items, err)) {
        g_msg = (err == ERROR_ACCESS_DENIED ? L"Sin permiso para abrir " : L"No se pudo abrir ") + DisplayName(path) + Fmt(L" (error %lu)", err);
        MessageBeep(MB_ICONWARNING);
        UpdateStatus();
        return;
    }
    Tab& t = T();
    if (t.search && t.id == g_search.tabId) StopSearch();
    std::wstring prev = t.search ? t.searchRoot : t.path;
    std::wstring fromChild = (!select.empty() || prev.empty()) ? select : L"";
    if (select.empty() && !prev.empty() && EqualsI(ParentOf(prev), path)) fromChild = prev;   // al subir, deja marcada la carpeta de la que vienes
    if (history && !prev.empty() && !EqualsI(prev, path)) { t.back.push_back(prev); t.fwd.clear(); if (t.back.size() > 100) t.back.erase(t.back.begin()); }
    t.path = path;
    t.search = false;
    t.query.clear();
    t.err.clear();
    t.icon = -1;
    SortItems(items, g_sortKey, g_asc);
    t.items = std::move(items);
    SetWindowTextW(g_hSearch, L"");
    FillList(false, 0);
    if (!fromChild.empty()) SelectByName(fromChild, true);
    StartWatch(path);
    g_msg.clear();
    UpdateStatus();
    UpdateChrome();
    SchedulePreview();
}
static void GoBack() { Tab& t = T(); if (t.back.empty()) return; std::wstring p = t.back.back(); t.back.pop_back(); t.fwd.push_back(t.search ? t.searchRoot : t.path); Navigate(p, false); }
static void GoFwd() { Tab& t = T(); if (t.fwd.empty()) return; std::wstring p = t.fwd.back(); t.fwd.pop_back(); t.back.push_back(t.search ? t.searchRoot : t.path); Navigate(p, false); }
static void GoUp() {
    Tab& t = T();
    if (t.search) { Navigate(t.searchRoot); return; }
    if (t.path == kThisPC) return;
    Navigate(ParentOf(t.path));
}

// ---------------------------------------------------------------------
//  Pestañas
// ---------------------------------------------------------------------
static void SaveTabView() {
    if (g_tabs.empty() || g_cur >= (int)g_tabs.size()) return;
    T().top = ListView_GetTopIndex(g_hList);
    int f = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED);
    T().selName = f >= 0 && f < (int)T().items.size() ? T().items[f].path : L"";
}
static void NewTab(const std::wstring& path, bool activate = true) {
    auto t = std::make_unique<Tab>();
    t->id = g_nextTabId++;
    t->path = L"";
    int idx = g_tabs.empty() ? 0 : g_cur + 1;
    g_tabs.insert(g_tabs.begin() + idx, std::move(t));
    if (activate || g_tabs.size() == 1) {
        SaveTabView();
        g_cur = idx;
        Navigate(path, false);
        if (T().path.empty()) { T().path = kThisPC; Reload(false); }
    } else {
        Tab& n = *g_tabs[idx];
        n.path = path;
        DWORD err;
        LoadFolder(path, g_hidden, n.items, err);
        SortItems(n.items, g_sortKey, g_asc);
    }
    InvalidateRect(g_hTabs, nullptr, FALSE);
}
static void SwitchTab(int i) {
    if (i < 0 || i >= (int)g_tabs.size()) return;
    if (i != g_cur) SaveTabView();
    g_cur = i;
    Tab& t = T();
    if (!t.search) {   // refresca al volver
        std::vector<Item> items;
        DWORD err;
        if (LoadFolder(t.path, g_hidden, items, err)) { SortItems(items, g_sortKey, g_asc); t.items = std::move(items); }
    }
    SetWindowTextW(g_hSearch, t.query.c_str());
    FillList(false);
    if (t.top > 0) { RECT r; if (ListView_GetItemRect(g_hList, 0, &r, LVIR_BOUNDS) && g_view == 0) ListView_Scroll(g_hList, 0, t.top * (r.bottom - r.top)); }
    SelectByName(t.selName, false);
    StartWatch(t.search ? L"" : t.path);
    UpdateChrome();
    UpdateStatus();
    SchedulePreview();
    InvalidateRect(g_hTabs, nullptr, FALSE);
}
static void CloseTab(int i) {
    if (i < 0 || i >= (int)g_tabs.size()) return;
    if (g_tabs.size() == 1) { Navigate(KnownDir(FOLDERID_Desktop)); return; }
    if (g_tabs[i]->id == g_search.tabId) StopSearch();
    if (i == g_cur) {
        g_tabs.erase(g_tabs.begin() + i);
        g_cur = std::min(i, (int)g_tabs.size() - 1);
        SwitchTab(g_cur);
    } else {
        g_tabs.erase(g_tabs.begin() + i);
        if (i < g_cur) --g_cur;
    }
    InvalidateRect(g_hTabs, nullptr, FALSE);
}
static std::wstring TabTitle(const Tab& t) {
    if (t.search) return L"🔍 " + t.query;
    return DisplayName(t.path);
}
// Tira de pestañas dibujada a mano
static int g_tabHover = -1, g_tabHoverClose = -1, g_tabDrag = -1;
static bool g_tabPlusHover = false;
static POINT g_tabDown;
static void TabRects(std::vector<RECT>& rs, RECT& plus) {
    RECT rc;
    GetClientRect(g_hTabs, &rc);
    int n = (int)g_tabs.size(), plusW = S(36);
    int avail = rc.right - plusW - S(6);
    int w = n ? std::max(S(90), std::min(S(230), avail / n)) : S(200);
    rs.clear();
    int x = 0;
    for (int i = 0; i < n; ++i) { rs.push_back({ x, S(3), std::min(x + w, avail), rc.bottom }); x += w + S(3); }
    x = std::min(x, avail);
    plus = { x + S(2), S(5), x + S(2) + plusW, rc.bottom - S(2) };
}
static RECT CloseRect(const RECT& r) { int s = S(18); return { r.right - s - S(8), (r.top + r.bottom - s) / 2, r.right - S(8), (r.top + r.bottom + s) / 2 }; }
static void PaintTabs(HDC hdc) {
    RECT rc;
    GetClientRect(g_hTabs, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    FillR(dc, rc, RGB(12, 13, 18));
    std::vector<RECT> rs;
    RECT plus;
    TabRects(rs, plus);
    for (int i = 0; i < (int)g_tabs.size(); ++i) {
        RECT r = rs[i];
        bool act = i == g_cur, hov = i == g_tabHover;
        RECT box = { r.left, r.top, r.right, r.bottom + S(10) };
        RoundBox(dc, box, act ? K_BG : hov ? RGB(30, 33, 42) : RGB(20, 22, 29), act ? K_BORDER : RGB(20, 22, 29), S(12));
        if (act) { RECT ac = { r.left + S(10), r.top, r.right - S(10), r.top + S(2) }; FillR(dc, ac, K_ACCENT); }
        Tab& t = *g_tabs[i];
        if (t.icon < 0) t.icon = t.search ? -2 : IconOfPath(t.path == kThisPC ? L"C:\\" : t.path);
        int ix = r.left + S(10), iy = (r.top + r.bottom - 16) / 2;
        if (t.icon >= 0) ImageList_Draw(g_imgSmall, t.icon, dc, ix, iy, ILD_TRANSPARENT);
        RECT tr = { ix + S(22), r.top, r.right - S(30), r.bottom };
        Txt(dc, TabTitle(t), tr, act ? K_TEXT : K_TEXT2, act ? g_hFontBold : g_hFont);
        if (t.search && !t.searchDone) { RECT dot = { r.right - S(40), r.top + S(8), r.right - S(34), r.top + S(14) }; RoundBox(dc, dot, K_YELLOW, K_YELLOW, S(6)); }
        if (act || hov) {
            RECT cr = CloseRect(r);
            if (g_tabHoverClose == i) RoundBox(dc, cr, RGB(150, 45, 60), RGB(150, 45, 60), S(6));
            Txt(dc, L"✕", cr, K_TEXT2, g_hFontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
    RoundBox(dc, plus, g_tabPlusHover ? RGB(60, 40, 95) : RGB(24, 27, 35), g_tabPlusHover ? K_ACCENT : RGB(24, 27, 35), S(10));
    Txt(dc, L"+", plus, K_TEXT, g_hFontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static LRESULT CALLBACK TabsProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintTabs(dc); EndPaint(h, &ps); return 0; }
    case WM_MOUSEMOVE: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        std::vector<RECT> rs;
        RECT plus;
        TabRects(rs, plus);
        int hov = -1, hc = -1;
        for (int i = 0; i < (int)rs.size(); ++i) if (PtInRect(&rs[i], p)) { hov = i; RECT cr = CloseRect(rs[i]); if (PtInRect(&cr, p)) hc = i; }
        bool ph = PtInRect(&plus, p) != 0;
        if (g_tabDrag >= 0 && abs(p.x - g_tabDown.x) > S(8) && hov >= 0 && hov != g_tabDrag) {   // reordenar arrastrando
            std::swap(g_tabs[hov], g_tabs[g_tabDrag]);
            if (g_cur == g_tabDrag) g_cur = hov; else if (g_cur == hov) g_cur = g_tabDrag;
            g_tabDrag = hov;
        }
        if (hov != g_tabHover || hc != g_tabHoverClose || ph != g_tabPlusHover || g_tabDrag >= 0) {
            g_tabHover = hov; g_tabHoverClose = hc; g_tabPlusHover = ph;
            InvalidateRect(h, nullptr, FALSE);
        }
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: g_tabHover = g_tabHoverClose = -1; g_tabPlusHover = false; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        std::vector<RECT> rs;
        RECT plus;
        TabRects(rs, plus);
        if (PtInRect(&plus, p)) { NewTab(T().search ? T().searchRoot : T().path); return 0; }
        for (int i = 0; i < (int)rs.size(); ++i)
            if (PtInRect(&rs[i], p)) {
                RECT cr = CloseRect(rs[i]);
                if (PtInRect(&cr, p)) { CloseTab(i); return 0; }
                if (i != g_cur) SwitchTab(i);
                g_tabDrag = i;
                g_tabDown = p;
                SetCapture(h);
                return 0;
            }
        return 0;
    }
    case WM_LBUTTONUP: if (GetCapture() == h) ReleaseCapture(); g_tabDrag = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDBLCLK: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        std::vector<RECT> rs;
        RECT plus;
        TabRects(rs, plus);
        for (auto& r : rs) if (PtInRect(&r, p)) return 0;
        NewTab(T().search ? T().searchRoot : T().path);
        return 0;
    }
    case WM_MBUTTONUP: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        std::vector<RECT> rs;
        RECT plus;
        TabRects(rs, plus);
        for (int i = 0; i < (int)rs.size(); ++i) if (PtInRect(&rs[i], p)) { CloseTab(i); return 0; }
        return 0;
    }
    case WM_RBUTTONUP: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        std::vector<RECT> rs;
        RECT plus;
        TabRects(rs, plus);
        int idx = -1;
        for (int i = 0; i < (int)rs.size(); ++i) if (PtInRect(&rs[i], p)) idx = i;
        if (idx < 0) return 0;
        HMENU mn = CreatePopupMenu();
        AppendMenuW(mn, MF_STRING, 1, L"Duplicar pestaña");
        AppendMenuW(mn, MF_STRING, 2, L"Cerrar pestaña\tCtrl+W");
        AppendMenuW(mn, MF_STRING | (g_tabs.size() > 1 ? 0 : MF_GRAYED), 3, L"Cerrar las demás");
        AppendMenuW(mn, MF_STRING | (idx < (int)g_tabs.size() - 1 ? 0 : MF_GRAYED), 4, L"Cerrar las de la derecha");
        ClientToScreen(h, &p);
        int c = TrackPopupMenu(mn, TPM_RETURNCMD, p.x, p.y, 0, g_hWnd, nullptr);
        DestroyMenu(mn);
        if (c == 1) { SwitchTab(idx); NewTab(T().search ? T().searchRoot : T().path); }
        else if (c == 2) CloseTab(idx);
        else if (c == 3 || c == 4) {
            int keep = g_tabs[idx]->id;
            SwitchTab(idx);
            for (int i = (int)g_tabs.size() - 1; i >= 0; --i) if (g_tabs[i]->id != keep && (c == 3 || i > idx)) { if (g_tabs[i]->id == g_search.tabId) StopSearch(); g_tabs.erase(g_tabs.begin() + i); }
            for (int i = 0; i < (int)g_tabs.size(); ++i) if (g_tabs[i]->id == keep) g_cur = i;
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Barra de ruta (migas de pan) que se vuelve campo de texto
// ---------------------------------------------------------------------
struct Crumb { std::wstring text, path; RECT r; };
static std::vector<Crumb> g_crumbs;
static int g_crumbHover = -1;
static void BuildCrumbs() {
    g_crumbs.clear();
    Tab& t = T();
    std::wstring p = t.search ? t.searchRoot : t.path;
    std::vector<std::wstring> chain;
    for (std::wstring q = p; !q.empty(); q = ParentOf(q)) { chain.push_back(q); if (q == kThisPC) break; }
    std::reverse(chain.begin(), chain.end());
    for (auto& c : chain) g_crumbs.push_back({ c == kThisPC ? L"💻 Este equipo" : DisplayName(c), c, {} });
    if (t.search) g_crumbs.push_back({ L"🔍 «" + t.query + L"»", L"", {} });
}
static void PaintCrumb(HDC hdc) {
    RECT rc;
    GetClientRect(g_hCrumb, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    FillR(dc, rc, K_BG);
    RoundBox(dc, rc, K_INPUT, K_BORDER, S(10));
    BuildCrumbs();
    int sep = TextW(dc, L"  ›  ", g_hFont), x = S(10), avail = rc.right - S(20);
    std::vector<int> w;
    int total = 0;
    for (auto& c : g_crumbs) { w.push_back(TextW(dc, c.text, g_hFont) + S(10)); total += w.back() + sep; }
    size_t first = 0;
    while (total > avail && first + 1 < g_crumbs.size()) { total -= w[first] + sep; ++first; }
    if (first > 0) { RECT r = { x, 0, x + S(20), rc.bottom }; Txt(dc, L"…", r, K_DIM, g_hFont); x += S(20); }
    for (size_t i = 0; i < g_crumbs.size(); ++i) {
        if (i < first) { g_crumbs[i].r = {}; continue; }
        RECT r = { x, S(4), x + w[i], rc.bottom - S(4) };
        g_crumbs[i].r = r;
        bool last = i + 1 == g_crumbs.size();
        if ((int)i == g_crumbHover && !g_crumbs[i].path.empty()) RoundBox(dc, r, RGB(50, 40, 75), RGB(50, 40, 75), S(8));
        Txt(dc, g_crumbs[i].text, r, last ? K_TEXT : K_TEXT2, last ? g_hFontBold : g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        x += w[i];
        if (!last) { RECT s = { x, 0, x + sep, rc.bottom }; Txt(dc, L"  ›  ", s, K_DIM, g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE); x += sep; }
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static void EditAddress() {
    RECT rc;
    GetClientRect(g_hCrumb, &rc);
    Tab& t = T();
    std::wstring p = t.search ? t.searchRoot : t.path;
    SetWindowTextW(g_hAddr, p == kThisPC ? L"Este equipo" : p.c_str());
    MoveWindow(g_hAddr, S(8), (rc.bottom - S(22)) / 2, rc.right - S(16), S(22), TRUE);
    ShowWindow(g_hAddr, SW_SHOW);
    SetFocus(g_hAddr);
    SendMessageW(g_hAddr, EM_SETSEL, 0, -1);
}
static LRESULT CALLBACK AddrProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_ESCAPE)) {
        if (wp == VK_RETURN) {
            wchar_t b[32768];
            GetWindowTextW(h, b, 32768);
            std::wstring s = TrimSpaces(b);
            if (!s.empty() && s.front() == L'"' && s.back() == L'"' && s.size() > 1) s = s.substr(1, s.size() - 2);
            ShowWindow(h, SW_HIDE);
            SetFocus(g_hList);
            if (EqualsI(s, L"Este equipo") || EqualsI(s, L"equipo")) Navigate(kThisPC);
            else if (!s.empty()) Navigate(s);
        } else { ShowWindow(h, SW_HIDE); SetFocus(g_hList); }
        return 0;
    }
    if (m == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) return 0;
    if (m == WM_KILLFOCUS) ShowWindow(h, SW_HIDE);
    return DefSubclassProc(h, m, wp, lp);
}
static LRESULT CALLBACK CrumbProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintCrumb(dc); EndPaint(h, &ps); return 0; }
    case WM_MOUSEMOVE: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hov = -1;
        for (int i = 0; i < (int)g_crumbs.size(); ++i) if (PtInRect(&g_crumbs[i].r, p)) hov = i;
        if (hov != g_crumbHover) { g_crumbHover = hov; InvalidateRect(h, nullptr, FALSE); }
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: g_crumbHover = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONUP: case WM_MBUTTONUP: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        for (auto& c : g_crumbs)
            if (PtInRect(&c.r, p) && !c.path.empty()) {
                if (m == WM_MBUTTONUP) NewTab(c.path, false); else Navigate(c.path);
                return 0;
            }
        if (m == WM_LBUTTONUP) EditAddress();
        return 0;
    }
    case WM_CTLCOLOREDIT: SetTextColor((HDC)wp, K_TEXT); SetBkColor((HDC)wp, K_INPUT); return (LRESULT)g_kInput;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Barra lateral: accesos rápidos, favoritos y unidades
// ---------------------------------------------------------------------
struct SideEntry { int kind; std::wstring text, path; int icon; uint64_t freeB, total; RECT r; };   // 0 cabecera, 1 lugar, 2 unidad, 3 favorito
static std::vector<SideEntry> g_side;
static int g_sideHover = -1, g_sideScroll = 0;
static void BuildSide() {
    g_side.clear();
    g_side.push_back({ 0, L"ACCESO RÁPIDO", L"", -1, 0, 0, {} });
    struct { REFKNOWNFOLDERID id; const wchar_t* n; } places[] = { { FOLDERID_Desktop, L"Escritorio" }, { FOLDERID_Downloads, L"Descargas" }, { FOLDERID_Documents, L"Documentos" },
                                                                 { FOLDERID_Pictures, L"Imágenes" }, { FOLDERID_Videos, L"Vídeos" }, { FOLDERID_Music, L"Música" }, { FOLDERID_Profile, L"Mi carpeta" } };
    for (auto& p : places) { std::wstring d = KnownDir(p.id); if (!d.empty()) g_side.push_back({ 1, p.n, d, IconOfPath(d), 0, 0, {} }); }
    std::wstring tools = ExpandEnv(L"%USERPROFILE%\\Desktop\\herramientas");
    if (GetFileAttributesW(tools.c_str()) != INVALID_FILE_ATTRIBUTES) g_side.push_back({ 1, L"Herramientas", tools, IconOfPath(tools), 0, 0, {} });
    if (!g_favs.empty()) {
        g_side.push_back({ 0, L"FAVORITOS", L"", -1, 0, 0, {} });
        for (auto& f : g_favs) g_side.push_back({ 3, DisplayName(f), f, IconOfPath(f), 0, 0, {} });
    }
    g_side.push_back({ 0, L"ESTE EQUIPO", L"", -1, 0, 0, {} });
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i)
        if (mask & (1u << i)) {
            std::wstring root = std::wstring(1, (wchar_t)(L'A' + i)) + L":\\";
            UINT dt = GetDriveTypeW(root.c_str());
            if (dt == DRIVE_NO_ROOT_DIR) continue;
            ULARGE_INTEGER fr = {}, tot = {};
            GetDiskFreeSpaceExW(root.c_str(), &fr, &tot, nullptr);
            g_side.push_back({ 2, DisplayName(root), root, IconOfPath(root), fr.QuadPart, tot.QuadPart, {} });
        }
    InvalidateRect(g_hSide, nullptr, FALSE);
}
static int SideRowH(const SideEntry& e) { return e.kind == 0 ? S(30) : e.kind == 2 ? S(44) : S(30); }
static void PaintSide(HDC hdc) {
    RECT rc;
    GetClientRect(g_hSide, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    FillR(dc, rc, K_BG);
    std::wstring cur = T().search ? T().searchRoot : T().path;
    int y = -g_sideScroll;
    for (int i = 0; i < (int)g_side.size(); ++i) {
        auto& e = g_side[i];
        int h = SideRowH(e);
        e.r = { 0, y, rc.right, y + h };
        if (y + h > 0 && y < rc.bottom) {
            if (e.kind == 0) { RECT t = { S(8), y + S(8), rc.right, y + h }; Txt(dc, e.text, t, K_DIM, g_hFontSmall); }
            else {
                bool sel = EqualsI(e.path, cur) || (e.kind == 2 && cur.size() >= 3 && EqualsI(e.path, cur) );
                RECT box = { S(2), y + S(1), rc.right - S(2), y + h - S(1) };
                if (sel) RoundBox(dc, box, RGB(60, 40, 95), K_ACCENT, S(8));
                else if (i == g_sideHover) RoundBox(dc, box, RGB(30, 33, 42), RGB(30, 33, 42), S(8));
                if (e.icon >= 0) ImageList_Draw(g_imgSmall, e.icon, dc, S(10), y + (e.kind == 2 ? S(6) : (h - 16) / 2), ILD_TRANSPARENT);
                RECT t = { S(34), y, rc.right - S(6), e.kind == 2 ? y + S(26) : y + h };
                Txt(dc, e.text, t, sel ? K_TEXT : K_TEXT2, sel ? g_hFontBold : g_hFont);
                if (e.kind == 2 && e.total) {
                    double used = 1.0 - (double)e.freeB / e.total;
                    RECT bar = { S(34), y + S(27), rc.right - S(10), y + S(32) };
                    FillR(dc, bar, RGB(40, 44, 56));
                    RECT f = bar;
                    f.right = bar.left + (LONG)((bar.right - bar.left) * used);
                    FillR(dc, f, used > 0.9 ? K_RED : used > 0.75 ? K_ORANGE : K_ACCENT);
                    RECT tt = { S(34), y + S(31), rc.right - S(6), y + h };
                    Txt(dc, Fmt(L"%s libres de %s", FormatBytes((double)e.freeB).c_str(), FormatBytes((double)e.total).c_str()), tt, K_DIM, g_hFontSmall);
                }
            }
        }
        y += h;
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static int SideAt(POINT p) { for (int i = 0; i < (int)g_side.size(); ++i) if (g_side[i].kind && PtInRect(&g_side[i].r, p)) return i; return -1; }
static LRESULT CALLBACK SideProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintSide(dc); EndPaint(h, &ps); return 0; }
    case WM_MOUSEMOVE: {
        int i = SideAt({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        if (i != g_sideHover) { g_sideHover = i; InvalidateRect(h, nullptr, FALSE); }
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: g_sideHover = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_MOUSEWHEEL: {
        RECT rc;
        GetClientRect(h, &rc);
        int total = 0;
        for (auto& e : g_side) total += SideRowH(e);
        g_sideScroll = std::max(0, std::min(std::max(0, total - (int)rc.bottom), g_sideScroll - GET_WHEEL_DELTA_WPARAM(wp) * S(40) / WHEEL_DELTA));
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: case WM_MBUTTONUP: {
        int i = SideAt({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        if (i < 0) return 0;
        if (m == WM_MBUTTONUP || GetKeyState(VK_CONTROL) < 0) NewTab(g_side[i].path, false);
        else Navigate(g_side[i].path);
        SetFocus(g_hList);
        return 0;
    }
    case WM_RBUTTONUP: {
        int i = SideAt({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        if (i < 0) return 0;
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ClientToScreen(h, &p);
        std::vector<MenuExtra> ex = { { ID_OPENTAB, L"Abrir en pestaña nueva", false, true } };
        if (g_side[i].kind == 3) ex.push_back({ ID_FAVDEL, L"★ Quitar de favoritos", false, true });
        int r = ShellContextMenu(g_hWnd, { g_side[i].path }, p, ex, g_side[i].path);
        if (r == ID_OPENTAB) NewTab(g_side[i].path, false);
        else if (r == ID_FAVDEL) {
            g_favs.erase(std::remove_if(g_favs.begin(), g_favs.end(), [&](const std::wstring& f) { return EqualsI(f, g_side[i].path); }), g_favs.end());
            BuildSide();
            SaveConfig();
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Vista previa
// ---------------------------------------------------------------------
static RECT PrevImageBox() {
    RECT rc;
    GetClientRect(g_hPrev, &rc);
    int pad = S(12);
    return { pad, S(40), rc.right - pad, S(40) + std::max(S(120), (int)(rc.bottom * 52 / 100)) };
}
static void SchedulePreview() { if (g_showPreview) SetTimer(g_hWnd, TM_PREVIEW, 110, nullptr); }
static void StartPreview() {
    KillTimer(g_hWnd, TM_PREVIEW);
    if (!g_showPreview) return;
    PvRequest rq;
    for (int i : SelectedIdx()) { rq.items.push_back(T().items[i]); if (rq.items.size() > 2000) break; }
    rq.folder = T().search ? T().searchRoot : T().path;
    rq.folderCount = T().items.size();
    for (auto& it : T().items) if (!it.IsDir()) rq.folderBytes += it.size;
    RECT b = PrevImageBox();
    rq.boxW = std::max(32, (int)(b.right - b.left));
    rq.boxH = std::max(32, (int)(b.bottom - b.top));
    rq.notify = g_hWnd;
    RequestPreview(rq);
}
static void PaintPrev(HDC hdc) {
    RECT rc;
    GetClientRect(g_hPrev, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    FillR(dc, rc, K_BG);
    int pad = S(12);
    PreviewResult* r = g_pv;
    if (!r) { Txt(dc, L"Elige un archivo para verlo aquí", rc, K_DIM, g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
    else {
        RECT tt = { pad, S(6), rc.right - pad, S(34) };
        Txt(dc, r->title, tt, K_TEXT, g_hFontTitle);
        RECT box = PrevImageBox();
        int y = box.bottom + S(10);
        if (r->kind == PV_TEXT) {
            // el cuadro de texto ocupa el área
        } else if (r->bmp) {
            int bw = r->bw, bh = r->bh;
            double s = std::min(1.0, std::min((double)(box.right - box.left) / bw, (double)(box.bottom - box.top) / bh));
            int dw = std::max(1, (int)(bw * s)), dh = std::max(1, (int)(bh * s));
            int x0 = (box.left + box.right - dw) / 2, y0 = (box.top + box.bottom - dh) / 2;
            if (r->kind == PV_IMAGE) {   // damero para la transparencia
                RECT im = { x0, y0, x0 + dw, y0 + dh };
                FillR(dc, im, RGB(60, 60, 66));
                int c = S(8);
                for (int yy = im.top; yy < im.bottom; yy += c)
                    for (int xx = im.left + ((((yy - im.top) / c) & 1) ? c : 0); xx < im.right; xx += 2 * c) { RECT q = { xx, yy, std::min(xx + c, (int)im.right), std::min(yy + c, (int)im.bottom) }; FillR(dc, q, RGB(84, 84, 92)); }
            }
            HDC m = CreateCompatibleDC(dc);
            HGDIOBJ o = SelectObject(m, r->bmp);
            BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            SetStretchBltMode(dc, HALFTONE);
            AlphaBlend(dc, x0, y0, dw, dh, m, 0, 0, bw, bh, bf);
            SelectObject(m, o);
            DeleteDC(m);
            if (!r->badge.empty()) { RECT bd = { x0 + dw - S(44), y0 + dh - S(26), x0 + dw + S(4), y0 + dh + S(2) }; RoundBox(dc, bd, K_ACCENT, K_ACCENT, S(10)); Txt(dc, r->badge, bd, RGB(255, 255, 255), g_hFontBold, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
        } else if (r->kind == PV_FOLDER && T().path == kThisPC) {
            Txt(dc, L"💻", box, K_ACCENT, g_hFontBig, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (r->kind != PV_TEXT || true) {
            int lw = S(110);
            for (auto& kv : r->info) {
                if (y > rc.bottom - S(18)) break;
                RECT l = { pad, y, pad + lw, y + S(20) };
                Txt(dc, kv.first, l, K_DIM, g_hFontSmall);
                RECT v = { pad + lw, y, rc.right - pad, rc.bottom };
                bool wrap = kv.first == L"Ruta" || kv.first == L"Destino" || kv.first == L"Copyright";
                HGDIOBJ of = SelectObject(dc, g_hFont);
                RECT calc = v;
                DrawTextW(dc, kv.second.c_str(), -1, &calc, (wrap ? DT_WORDBREAK | DT_EDITCONTROL : DT_SINGLELINE) | DT_CALCRECT | DT_NOPREFIX);
                SelectObject(dc, of);
                COLORREF c = kv.first == L"Tamaño" || kv.first == L"Tamaño total" ? K_CYAN : kv.first == L"Dimensiones" || kv.first == L"Resolución" || kv.first == L"Duración" ? K_YELLOW : K_TEXT;
                Txt(dc, kv.second, v, c, g_hFont, wrap ? DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL : DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_TOP);
                y += std::max(S(22), (int)(calc.bottom - calc.top) + S(6));
            }
        }
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static void ApplyPreview(PreviewResult* r) {
    if (r->seq != g_pvSeq) { delete r; return; }
    if (g_pv) delete g_pv;
    g_pv = r;
    if (r->kind == PV_TEXT) {
        RECT b = PrevImageBox();
        SetWindowTextW(g_hPrevText, r->text.c_str());
        MoveWindow(g_hPrevText, b.left, b.top, b.right - b.left, b.bottom - b.top, TRUE);
        ShowWindow(g_hPrevText, SW_SHOWNA);
    } else ShowWindow(g_hPrevText, SW_HIDE);
    InvalidateRect(g_hPrev, nullptr, FALSE);
}
static LRESULT CALLBACK PrevProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintPrev(dc); EndPaint(h, &ps); return 0; }
    case WM_SIZE: SchedulePreview(); return 0;
    case WM_LBUTTONDBLCLK: { auto s = SelectedPaths(); if (s.size() == 1) OpenWithShell(g_hWnd, s[0]); return 0; }
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: SetTextColor((HDC)wp, K_TEXT); SetBkColor((HDC)wp, K_INPUT); return (LRESULT)g_kInput;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Acciones sobre archivos
// ---------------------------------------------------------------------
static std::wstring Unique(const std::wstring& dir, const std::wstring& base, const std::wstring& ext) {
    std::wstring p = JoinPath(dir, base + ext);
    for (int i = 2; GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; ++i) p = JoinPath(dir, base + Fmt(L" (%d)", i) + ext);
    return p;
}
static void RenameAfterCreate(const std::wstring& path) {
    Reload(false);
    SelectByName(FileNameOf(path), true);
    SetFocus(g_hList);
    int f = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED);
    if (f >= 0) ListView_EditLabel(g_hList, f);
}
static void NewFolder() {
    if (!CanWriteHere()) return;
    std::wstring p = Unique(T().path, L"Nueva carpeta", L"");
    if (!CreateDirectoryW(p.c_str(), nullptr)) { g_msg = Fmt(L"No se pudo crear la carpeta (error %lu)", GetLastError()); UpdateStatus(); return; }
    RenameAfterCreate(p);
}
static void NewTextFile() {
    if (!CanWriteHere()) return;
    std::wstring p = Unique(T().path, L"Nuevo documento de texto", L".txt");
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { g_msg = Fmt(L"No se pudo crear el archivo (error %lu)", GetLastError()); UpdateStatus(); return; }
    CloseHandle(h);
    RenameAfterCreate(p);
}
static void OpenItem(int i, bool newTab) {
    if (i < 0 || i >= (int)T().items.size()) return;
    Item it = T().items[i];
    if (it.IsDir()) { if (newTab) NewTab(it.path, false); else Navigate(it.path); return; }
    if (EqualsI(ExtOfName(it.name), L"lnk")) {
        std::wstring d = ResolveLinkDir(it.path);
        if (!d.empty()) { if (newTab) NewTab(d, false); else Navigate(d); return; }
    }
    if (!OpenWithShell(g_hWnd, it.path)) { g_msg = L"No se pudo abrir " + it.name; UpdateStatus(); }
}
static void OpenSelected(bool newTab) {
    auto s = SelectedIdx();
    if (s.empty()) return;
    int dirs = 0;
    for (int i : s) dirs += T().items[i].IsDir();
    if (s.size() == 1 || (dirs == 0 && s.size() <= 15)) { for (int i : s) { OpenItem(i, newTab); if (!newTab && T().items.size() && dirs) break; } return; }
    if (dirs && newTab) { for (int i : s) if (T().items[i].IsDir()) NewTab(T().items[i].path, false); return; }
    OpenItem(s[0], newTab);
}
static void CopyCut(bool cut) {
    auto s = SelectedPaths();
    if (s.empty() || T().path == kThisPC) return;
    if (ClipSetFiles(g_hWnd, s, cut)) g_msg = Fmt(L"%s %d elemento(s) — pega con Ctrl+V aquí o en el Explorador de Windows", cut ? L"✂ Cortado(s)" : L"⧉ Copiado(s)", (int)s.size());
    UpdateStatus();
}
static void Paste() {
    if (!CanWriteHere()) { g_msg = L"Abre una carpeta para pegar"; UpdateStatus(); return; }
    std::vector<std::wstring> files;
    bool cut = false;
    if (!ClipGetFiles(g_hWnd, files, cut)) { g_msg = L"No hay archivos copiados"; UpdateStatus(); return; }
    std::wstring dest = T().path;
    if (ShellFileOp(g_hWnd, cut ? FO_MOVEX : FO_COPYX, files, dest)) {
        if (cut && OpenClipboard(g_hWnd)) { EmptyClipboard(); CloseClipboard(); }
        g_msg = Fmt(L"✔ %s %d elemento(s)", cut ? L"Movido(s)" : L"Pegado(s)", (int)files.size());
    }
    Reload(true);
    if (!files.empty()) SelectByName(FileNameOf(files[0]), true);
}
static void DeleteSelected(bool permanent) {
    auto s = SelectedPaths();
    if (s.empty() || T().path == kThisPC) return;
    int f = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED);
    if (ShellFileOp(g_hWnd, FO_DELETEX, s, L"", !permanent)) g_msg = Fmt(L"🗑 %d elemento(s) %s", (int)s.size(), permanent ? L"eliminados para siempre" : L"enviados a la papelera");
    if (T().search) {
        auto& v = T().items;
        v.erase(std::remove_if(v.begin(), v.end(), [](const Item& it) { return GetFileAttributesW(it.path.c_str()) == INVALID_FILE_ATTRIBUTES; }), v.end());
        FillList(false);
    } else Reload(false);
    int n = (int)T().items.size();
    if (n) { f = std::min(std::max(0, f), n - 1); ListView_SetItemState(g_hList, f, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); }
    UpdateStatus();
}
static void CopyPaths() {
    auto s = SelectedPaths();
    if (s.empty()) s.push_back(T().search ? T().searchRoot : T().path);
    std::wstring t;
    for (auto& p : s) t += (t.empty() ? L"" : L"\r\n") + p;
    CopyToClipboard(t);
    g_msg = s.size() == 1 ? L"Ruta copiada: " + s[0] : Fmt(L"%d rutas copiadas", (int)s.size());
    UpdateStatus();
}
static void AddFavorite(const std::wstring& p) {
    if (p.empty() || p == kThisPC) return;
    for (auto& f : g_favs) if (EqualsI(f, p)) return;
    g_favs.push_back(p);
    BuildSide();
    SaveConfig();
    g_msg = L"★ Añadido a favoritos: " + DisplayName(p);
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  Búsqueda
// ---------------------------------------------------------------------
static void RunSearch() {
    wchar_t b[2048];
    GetWindowTextW(g_hSearch, b, 2048);
    std::wstring q = TrimSpaces(b);
    Tab& t = T();
    if (q.empty()) { if (t.search) Navigate(t.searchRoot, false); return; }
    std::wstring root = t.search ? t.searchRoot : t.path;
    if (root == kThisPC) root = L"C:\\";
    SearchOpts o;
    o.root = root;
    o.raw = q;
    o.hidden = g_fHidden || g_hidden;
    o.matchCase = g_fCase;
    o.onlyFiles = g_fFiles;
    o.onlyDirs = g_fDirs;
    ParseSearch(o);
    if (!t.search) { t.back.push_back(t.path); t.fwd.clear(); }
    t.search = true;
    t.searchDone = false;
    t.searchRoot = root;
    t.query = q;
    t.content = !o.content.empty();
    t.items.clear();
    t.icon = -1;
    t.searchT0 = GetTickCount64();
    StopWatch();
    FillList(false, 0);
    StartSearch(o, t.id, g_hWnd, WM_SEARCHRES);
    SetTimer(g_hWnd, TM_SEARCHUI, 200, nullptr);
    UpdateChrome();
    UpdateStatus();
    InvalidateRect(g_hTabs, nullptr, FALSE);
}
static Tab* TabById(int id) { for (auto& t : g_tabs) if (t->id == id) return t.get(); return nullptr; }
static void OnSearchResults(bool done, uint64_t seq) {
    std::vector<Item> got;
    {
        std::lock_guard<std::mutex> l(g_search.mu);
        if (seq != g_search.seq) return;
        got.swap(g_search.pending);
    }
    Tab* t = TabById(g_search.tabId);
    if (!t || !t->search) return;
    for (auto& it : got) t->items.push_back(std::move(it));
    if (done) {
        t->searchDone = true;
        t->searchMs = GetTickCount64() - t->searchT0;
        if (g_sortKey != COL_NAME || !g_asc) SortItems(t->items, g_sortKey, g_asc);
        InvalidateRect(g_hTabs, nullptr, FALSE);
    }
    if (t == &T()) {
        ListView_SetItemCountEx(g_hList, (int)t->items.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
        InvalidateRect(g_hList, nullptr, FALSE);
        UpdateStatus();
    }
}
static void FilterMenu() {
    HMENU m = CreatePopupMenu(), mt = CreatePopupMenu(), ms = CreatePopupMenu(), md = CreatePopupMenu();
    static const wchar_t* types[] = { L"🖼 Imágenes", L"🎬 Vídeos", L"🎵 Audio", L"📄 Documentos", L"💻 Código", L"📦 Comprimidos", L"⚙ Programas", L"📁 Carpetas" };
    for (int i = 0; i < 8; ++i) AppendMenuW(mt, MF_STRING, ID_F_TYPE0 + i, types[i]);
    static const wchar_t* sizes[] = { L"Más de 1 MB", L"Más de 100 MB", L"Más de 1 GB", L"Menos de 100 KB" };
    for (int i = 0; i < 4; ++i) AppendMenuW(ms, MF_STRING, ID_F_SIZE0 + i, sizes[i]);
    static const wchar_t* dates[] = { L"Hoy", L"Ayer", L"Última semana", L"Último mes", L"Último año" };
    for (int i = 0; i < 5; ++i) AppendMenuW(md, MF_STRING, ID_F_DATE0 + i, dates[i]);
    AppendMenuW(m, MF_POPUP, (UINT_PTR)mt, L"Tipo");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)ms, L"Tamaño");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)md, L"Fecha de modificación");
    AppendMenuW(m, MF_STRING, ID_F_CONTENT, L"🔎 Buscar texto DENTRO de los archivos...");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_fFiles ? MF_CHECKED : 0), ID_F_FILES, L"Solo archivos");
    AppendMenuW(m, MF_STRING | (g_fDirs ? MF_CHECKED : 0), ID_F_DIRS, L"Solo carpetas");
    AppendMenuW(m, MF_STRING | ((g_fHidden || g_hidden) ? MF_CHECKED : 0), ID_F_HIDDEN, L"Incluir ocultos y de sistema");
    AppendMenuW(m, MF_STRING | (g_fCase ? MF_CHECKED : 0), ID_F_CASE, L"Distinguir mayúsculas");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, ID_F_CLEAR, L"Quitar filtros");
    AppendMenuW(m, MF_STRING, ID_F_HELP, L"Cómo buscar (ayuda)");
    RECT r;
    GetWindowRect(g_hFilter, &r);
    int c = TrackPopupMenu(m, TPM_RETURNCMD, r.left, r.bottom, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    if (!c) return;
    wchar_t b[2048];
    GetWindowTextW(g_hSearch, b, 2048);
    std::wstring q = TrimSpaces(b);
    auto addTok = [&](const std::wstring& prefix, const std::wstring& tok) {   // reemplaza el filtro del mismo tipo
        std::wstring out;
        std::wstringstream ss(q);
        std::wstring w;
        while (ss >> w) if (Lower(w).rfind(prefix, 0) != 0) out += (out.empty() ? L"" : L" ") + w;
        q = TrimSpaces(out + L" " + tok);
    };
    static const wchar_t* tw[] = { L"tipo:imagen", L"tipo:video", L"tipo:audio", L"tipo:documento", L"tipo:codigo", L"tipo:comprimido", L"tipo:programa", L"tipo:carpeta" };
    static const wchar_t* sw[] = { L"tam:>1mb", L"tam:>100mb", L"tam:>1gb", L"tam:<100kb" };
    static const wchar_t* dw[] = { L"fecha:hoy", L"fecha:ayer", L"fecha:semana", L"fecha:mes", L"fecha:año" };
    if (c >= ID_F_TYPE0 && c < ID_F_TYPE0 + 8) addTok(L"tipo:", tw[c - ID_F_TYPE0]);
    else if (c >= ID_F_SIZE0 && c < ID_F_SIZE0 + 4) addTok(L"tam:", sw[c - ID_F_SIZE0]);
    else if (c >= ID_F_DATE0 && c < ID_F_DATE0 + 5) addTok(L"fecha:", dw[c - ID_F_DATE0]);
    else if (c == ID_F_CONTENT) {
        addTok(L"contiene:", L"contiene:\"\"");
        SetWindowTextW(g_hSearch, q.c_str());
        SetFocus(g_hSearch);
        int n = (int)q.size() - 1;
        SendMessageW(g_hSearch, EM_SETSEL, n, n);
        g_msg = L"Escribe entre las comillas el texto que buscas dentro de los archivos y pulsa Enter";
        UpdateStatus();
        return;
    } else if (c == ID_F_FILES) { g_fFiles = !g_fFiles; if (g_fFiles) g_fDirs = false; }
    else if (c == ID_F_DIRS) { g_fDirs = !g_fDirs; if (g_fDirs) g_fFiles = false; }
    else if (c == ID_F_HIDDEN) g_fHidden = !g_fHidden;
    else if (c == ID_F_CASE) g_fCase = !g_fCase;
    else if (c == ID_F_CLEAR) {
        std::wstring out;
        std::wstringstream ss(q);
        std::wstring w;
        while (ss >> w) if (w.find(L':') == std::wstring::npos) out += (out.empty() ? L"" : L" ") + w;
        q = out;
        g_fFiles = g_fDirs = g_fHidden = g_fCase = false;
    } else if (c == ID_F_HELP) {
        MessageBoxW(g_hWnd,
            L"Escribe y pulsa Enter: busca en la carpeta abierta y en todas sus subcarpetas.\n\n"
            L"Palabras sueltas:  factura 2026   (el nombre debe tener todas)\n"
            L"Comodines:  *.pdf   foto_??.jpg\n"
            L"ext:pdf,docx        solo esas extensiones\n"
            L"tipo:imagen | video | audio | documento | codigo | comprimido | programa | carpeta\n"
            L"tam:>100mb   tam:<50kb   tam:2gb\n"
            L"fecha:hoy | ayer | semana | mes | año | 2025\n"
            L"contiene:\"texto\"   busca DENTRO de los archivos (txt, código, docs de texto...)\n\n"
            L"Se pueden juntar:  informe ext:pdf fecha:mes tam:>1mb\n"
            L"Esc o el botón ⟵ vuelve a la carpeta.",
            L"Cómo buscar", MB_ICONINFORMATION);
        return;
    }
    SetWindowTextW(g_hSearch, q.c_str());
    if (!q.empty()) RunSearch();
}
static LRESULT CALLBACK SearchEditProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN && wp == VK_RETURN) { RunSearch(); SetFocus(g_hList); return 0; }
    if (m == WM_KEYDOWN && wp == VK_ESCAPE) {
        SetWindowTextW(h, L"");
        if (T().search) { if (g_search.tabId == T().id) StopSearch(); Navigate(T().searchRoot, false); }
        SetFocus(g_hList);
        return 0;
    }
    if (m == WM_KEYDOWN && wp == VK_DOWN) { SetFocus(g_hList); return 0; }
    if (m == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE)) return 0;
    return DefSubclassProc(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Lista: notificaciones
// ---------------------------------------------------------------------
static std::wstring CellText(int i, int col) {
    Item& it = T().items[i];
    switch (col) {
    case COL_NAME: return it.name;
    case COL_DIR: return DirOf(it.path);
    case COL_SIZE: return it.drive ? FormatBytes((double)it.total) : it.IsDir() ? L"" : FormatBytes((double)it.size);
    case COL_TYPE: return TypeName(it);
    case COL_DATE: return DateText(it.mtime);
    case COL_MATCH: return it.match;
    }
    return L"";
}
// Fila seleccionada dibujada entera a mano (vista Detalles)
static void DrawSelectedRow(HDC dc, int i, COLORREF bg) {
    RECT r;
    ListView_GetItemRect(g_hList, i, &r, LVIR_BOUNDS);
    FillR(dc, r, bg);
    const Item& it = T().items[i];
    COLORREF nameC = TypeColor(TypeOf(it));
    for (int col = 0; col < NCOLS; ++col) {
        RECT cr;
        if (!ListView_GetSubItemRect(g_hList, i, col, col == 0 ? LVIR_LABEL : LVIR_BOUNDS, &cr) || cr.right - cr.left < 4) continue;
        if (col == 0) {
            RECT ir;
            ListView_GetSubItemRect(g_hList, i, 0, LVIR_ICON, &ir);
            Item& m = T().items[i];
            ImageList_Draw(g_imgSmall, IconOf(m), dc, ir.left, (ir.top + ir.bottom - 16) / 2, ILD_TRANSPARENT);
        }
        COLORREF c = col == COL_NAME ? nameC : col == COL_SIZE ? K_CYAN : col == COL_MATCH ? K_YELLOW : col == COL_TYPE ? Mix(K_DIM, K_TEXT, 90) : K_TEXT2;
        RECT tr = { cr.left + (col == 0 ? S(2) : S(6)), cr.top, cr.right - S(6), cr.bottom };
        Txt(dc, CellText(i, col), tr, c, g_hFont, (col == COL_SIZE ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}
static COLORREF g_rowColor = K_TEXT;
static bool g_rowDim = false;
static LRESULT ListCustomDraw(NMLVCUSTOMDRAW* cd) {
    DWORD stage = cd->nmcd.dwDrawStage;
    if (stage == CDDS_PREPAINT) { DrawListLogo(cd->nmcd); return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT; }
    if (stage == CDDS_POSTPAINT) {
        if (T().items.empty()) {
            RECT rc;
            GetClientRect(g_hList, &rc);
            HWND hdr = ListView_GetHeader(g_hList);
            RECT hr = {};
            if (hdr && IsWindowVisible(hdr)) GetWindowRect(hdr, &hr);
            rc.top += hr.bottom - hr.top;
            int mid = (rc.top + rc.bottom) / 2;
            std::wstring a, b;
            if (T().search) {
                if (!T().searchDone) { a = L"Buscando…"; b = L"Los resultados aparecen mientras se recorren las carpetas"; }
                else { a = L"Sin resultados"; b = L"Prueba con menos palabras, otro filtro o busca más arriba en la ruta"; }
            } else { a = L"Esta carpeta está vacía"; b = g_hidden ? L"" : L"(puede tener archivos ocultos: Ctrl+H para verlos)"; }
            RECT r1 = { rc.left, mid - S(30), rc.right, mid }, r2 = { rc.left, mid + S(2), rc.right, mid + S(26) };
            Txt(cd->nmcd.hdc, a, r1, K_TEXT, g_hFontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            Txt(cd->nmcd.hdc, b, r2, K_DIM, g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        return CDRF_DODEFAULT;
    }
    if (stage == CDDS_ITEMPREPAINT) {
        int i = (int)cd->nmcd.dwItemSpec;
        bool selRow = ListView_GetItemState(g_hList, i, LVIS_SELECTED) != 0;
        if (i == g_dropRow || selRow) {   // selección propia (la del tema borra el texto sobre el fondo)
            RECT r;
            ListView_GetItemRect(g_hList, i, &r, g_view == 0 ? LVIR_BOUNDS : LVIR_SELECTBOUNDS);
            COLORREF bg = i == g_dropRow ? RGB(95, 55, 150) : (GetFocus() == g_hList ? RGB(70, 45, 115) : RGB(50, 40, 75));
            if (g_view == 0 && i < (int)T().items.size()) { DrawSelectedRow(cd->nmcd.hdc, i, bg); return CDRF_SKIPDEFAULT; }
            if (g_view != 0) DrawRowBg(cd->nmcd);
            FillR(cd->nmcd.hdc, r, bg);
            cd->clrTextBk = bg;
            cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);
        } else {
            DrawRowBg(cd->nmcd);
            cd->clrTextBk = g_logoBg ? CLR_NONE : K_PANEL;
        }
        g_rowColor = K_TEXT;
        g_rowDim = false;
        if (i >= 0 && i < (int)T().items.size()) {
            const Item& it = T().items[i];
            g_rowColor = TypeColor(TypeOf(it));
            g_rowDim = (it.attr & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
        }
        cd->clrText = g_rowDim ? Mix(g_rowColor, K_BG, 110) : g_rowColor;
        return g_view == 0 ? CDRF_NOTIFYSUBITEMDRAW : CDRF_DODEFAULT;
    }
    if (stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
        int si = (int)cd->nmcd.dwItemSpec;
        if (si == g_dropRow || ListView_GetItemState(g_hList, si, LVIS_SELECTED)) { cd->clrTextBk = si == g_dropRow ? RGB(95, 55, 150) : (GetFocus() == g_hList ? RGB(70, 45, 115) : RGB(50, 40, 75)); cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS); }
        else cd->clrTextBk = g_logoBg ? CLR_NONE : K_PANEL;
        switch (cd->iSubItem) {
        case COL_NAME: cd->clrText = g_rowDim ? Mix(g_rowColor, K_BG, 110) : g_rowColor; break;
        case COL_DIR: cd->clrText = K_TEXT2; break;
        case COL_SIZE: cd->clrText = K_CYAN; break;
        case COL_TYPE: cd->clrText = K_DIM; break;
        case COL_DATE: cd->clrText = K_TEXT2; break;
        case COL_MATCH: cd->clrText = K_YELLOW; break;
        }
        return CDRF_DODEFAULT;
    }
    return CDRF_DODEFAULT;
}
static void ItemContextMenu(POINT pt, bool keyboard) {
    auto idx = SelectedIdx();
    std::wstring here = T().search ? T().searchRoot : T().path;
    if (keyboard) {
        int f = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED);
        RECT r;
        if (f >= 0 && ListView_GetItemRect(g_hList, f, &r, LVIR_LABEL)) { pt = { r.left + S(20), r.bottom }; ClientToScreen(g_hList, &pt); }
        else { GetWindowRect(g_hList, &r); pt = { r.left + S(40), r.top + S(40) }; }
    }
    if (idx.empty()) {   // fondo de la carpeta
        HMENU m = CreatePopupMenu(), mn = CreatePopupMenu();
        bool w = CanWriteHere();
        AppendMenuW(mn, MF_STRING | (w ? 0 : MF_GRAYED), ID_NEWDIR, L"📁 Carpeta\tCtrl+Mayús+N");
        AppendMenuW(mn, MF_STRING | (w ? 0 : MF_GRAYED), ID_NEWTXT, L"📄 Documento de texto");
        AppendMenuW(m, MF_POPUP | (w ? 0 : MF_GRAYED), (UINT_PTR)mn, L"Nuevo");
        AppendMenuW(m, MF_STRING | (w && ClipHasFiles() ? 0 : MF_GRAYED), ID_PASTE, L"Pegar\tCtrl+V");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING | (here != kThisPC ? 0 : MF_GRAYED), ID_TERMINAL, L"Abrir terminal aquí");
        AppendMenuW(m, MF_STRING, ID_WINEXP, L"Abrir en el Explorador de Windows");
        AppendMenuW(m, MF_STRING | (here != kThisPC ? 0 : MF_GRAYED), ID_FAVADD, L"☆ Añadir a favoritos");
        AppendMenuW(m, MF_STRING, ID_COPYPATH, L"Copiar ruta de la carpeta");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(m, MF_STRING, ID_SELALL, L"Seleccionar todo\tCtrl+A");
        AppendMenuW(m, MF_STRING, ID_REFRESH, L"Actualizar\tF5");
        AppendMenuW(m, MF_STRING | (here != kThisPC ? 0 : MF_GRAYED), ID_PROPS, L"Propiedades");
        int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
        DestroyMenu(m);
        switch (c) {
        case ID_NEWDIR: NewFolder(); break;
        case ID_NEWTXT: NewTextFile(); break;
        case ID_PASTE: Paste(); break;
        case ID_TERMINAL: OpenTerminalAt(here); break;
        case ID_WINEXP: ShellExecuteW(g_hWnd, L"open", L"explorer.exe", here == kThisPC ? L"shell:MyComputerFolder" : (L"\"" + here + L"\"").c_str(), nullptr, SW_SHOWNORMAL); break;
        case ID_FAVADD: AddFavorite(here); break;
        case ID_COPYPATH: CopyToClipboard(here); g_msg = L"Ruta copiada: " + here; UpdateStatus(); break;
        case ID_SELALL: ListView_SetItemState(g_hList, -1, LVIS_SELECTED, LVIS_SELECTED); break;
        case ID_REFRESH: Reload(true); break;
        case ID_PROPS: ShowProperties(g_hWnd, { here }); break;
        }
        return;
    }
    auto paths = SelectedPaths();
    bool oneDir = idx.size() == 1 && T().items[idx[0]].IsDir();
    std::vector<MenuExtra> ex;
    if (oneDir) ex.push_back({ ID_OPENTAB, L"Abrir en pestaña nueva\tClic central", false, true });
    if (T().search) ex.push_back({ ID_OPENLOC, L"📂 Abrir la carpeta que lo contiene", false, idx.size() == 1 });
    ex.push_back({ ID_COPYPATH, idx.size() > 1 ? L"Copiar rutas\tCtrl+Mayús+C" : L"Copiar ruta\tCtrl+Mayús+C", false, true });
    if (oneDir) ex.push_back({ ID_FAVADD, L"☆ Añadir a favoritos", false, true });
    if (oneDir) ex.push_back({ ID_TERMINAL, L"Abrir terminal aquí", false, true });
    int r = ShellContextMenu(g_hWnd, paths, pt, ex, here == kThisPC ? L"" : here);
    switch (r) {
    case ID_OPENTAB: NewTab(paths[0], false); break;
    case ID_OPENLOC: NewTab(ParentOf(paths[0])); SelectByName(FileNameOf(paths[0]), true); break;
    case ID_COPYPATH: CopyPaths(); break;
    case ID_FAVADD: AddFavorite(paths[0]); break;
    case ID_TERMINAL: OpenTerminalAt(paths[0]); break;
    case -2: { int f = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED); if (f < 0) f = idx[0]; ListView_EditLabel(g_hList, f); break; }
    case -1: SetTimer(g_hWnd, TM_REFRESH, 600, nullptr); break;
    }
}
static LRESULT OnListNotify(NMHDR* nh) {
    switch (nh->code) {
    case LVN_GETDISPINFOW: {
        auto* di = (NMLVDISPINFOW*)nh;
        int i = di->item.iItem;
        if (i < 0 || i >= (int)T().items.size()) return 0;
        Item& it = T().items[i];
        if (di->item.mask & LVIF_IMAGE) di->item.iImage = IconOf(it);
        if (di->item.mask & LVIF_TEXT) {
            static std::wstring s;
            s = CellText(i, di->item.iSubItem);
            wcsncpy(di->item.pszText, s.c_str(), di->item.cchTextMax - 1);
            di->item.pszText[di->item.cchTextMax - 1] = 0;
        }
        return 0;
    }
    case LVN_ODFINDITEMW: {   // escribir letras salta al nombre
        auto* fi = (NMLVFINDITEMW*)nh;
        if (!(fi->lvfi.flags & (LVFI_STRING | LVFI_PARTIAL)) || !fi->lvfi.psz) return -1;
        size_t n = wcslen(fi->lvfi.psz), cnt = T().items.size();
        for (size_t k = 0; k < cnt; ++k) {
            size_t i = (fi->iStart + k) % cnt;
            if (_wcsnicmp(T().items[i].name.c_str(), fi->lvfi.psz, n) == 0) return (LRESULT)i;
        }
        return -1;
    }
    case NM_CUSTOMDRAW: return ListCustomDraw((NMLVCUSTOMDRAW*)nh);
    case LVN_ITEMCHANGED: {
        auto* lv = (NMLISTVIEW*)nh;
        if ((lv->uChanged & LVIF_STATE) && ((lv->uNewState ^ lv->uOldState) & LVIS_SELECTED)) { SchedulePreview(); UpdateStatus(); }
        return 0;
    }
    case LVN_ODSTATECHANGED: SchedulePreview(); UpdateStatus(); return 0;
    case NM_DBLCLK: { auto* ia = (NMITEMACTIVATE*)nh; if (ia->iItem >= 0) OpenItem(ia->iItem, GetKeyState(VK_CONTROL) < 0); return 0; }
    case NM_RETURN: OpenSelected(GetKeyState(VK_CONTROL) < 0); return 0;
    case NM_RCLICK: { POINT p; GetCursorPos(&p); ItemContextMenu(p, false); return 0; }
    case LVN_COLUMNCLICK: {
        int c = ((NMLISTVIEW*)nh)->iSubItem;
        if (c == g_sortKey) g_asc = !g_asc; else { g_sortKey = c; g_asc = c != COL_DATE && c != COL_SIZE; }
        auto sel = SelectedPaths();
        SortItems(T().items, g_sortKey, g_asc);
        FillList(false);
        for (auto& p : sel) SelectByName(p, false);
        return 0;
    }
    case LVN_BEGINDRAG: case LVN_BEGINRDRAG: { auto p = SelectedPaths(); if (!p.empty() && T().path != kThisPC) DragOut(g_hWnd, p); SetTimer(g_hWnd, TM_REFRESH, 500, nullptr); return 0; }
    case LVN_BEGINLABELEDITW: {
        auto* di = (NMLVDISPINFOW*)nh;
        int i = di->item.iItem;
        if (i < 0 || i >= (int)T().items.size() || T().items[i].drive) return TRUE;
        if (!T().items[i].IsDir()) PostMessageW(g_hWnd, WM_SELNOEXT, (WPARAM)ListView_GetEditControl(g_hList), (LPARAM)i);
        return FALSE;
    }
    case LVN_ENDLABELEDITW: {
        auto* di = (NMLVDISPINFOW*)nh;
        int i = di->item.iItem;
        if (!di->item.pszText || i < 0 || i >= (int)T().items.size()) return FALSE;
        std::wstring nn = TrimSpaces(di->item.pszText);
        Item& it = T().items[i];
        if (nn.empty() || nn == it.name) return FALSE;
        if (nn.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) { g_msg = L"Un nombre no puede tener  \\ / : * ? \" < > |"; MessageBeep(MB_ICONWARNING); UpdateStatus(); return FALSE; }
        std::wstring oldPath = it.path;
        if (ShellFileOp(g_hWnd, FO_RENAMEX, { oldPath }, L"", true, nn)) {
            g_msg = L"✏ Renombrado a " + nn;
            if (T().search) { it.name = nn; it.path = JoinPath(ParentOf(oldPath), nn); InvalidateRect(g_hList, nullptr, FALSE); }
            else { Reload(false); SelectByName(nn, true); }
        }
        UpdateStatus();
        return FALSE;
    }
    case LVN_KEYDOWN: return 0;
    }
    return 0;
}
static LRESULT CALLBACK ListSubProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (m == WM_MBUTTONUP) {   // clic central en una carpeta = pestaña nueva
        LVHITTESTINFO ht = {};
        ht.pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int i = ListView_HitTest(h, &ht);
        if (i >= 0 && i < (int)T().items.size()) OpenItem(i, true);
        return 0;
    }
    return DefSubclassProc(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static void UpdateChrome() {
    Tab& t = T();
    EnableWindow(g_hBack, !t.back.empty());
    EnableWindow(g_hFwd, !t.fwd.empty());
    EnableWindow(g_hUp, t.search || t.path != kThisPC);
    EnableWindow(g_hNewDir, CanWriteHere());
    std::wstring here = t.search ? t.searchRoot : t.path;
    std::wstring cue = L"🔍 Buscar en " + DisplayName(here == kThisPC ? L"C:\\" : here) + L"   (Ctrl+F)";
    SendMessageW(g_hSearch, EM_SETCUEBANNER, TRUE, (LPARAM)cue.c_str());
    SetWindowTextW(g_hWnd, (L"Explorador \u2014 " + TabTitle(t) + L"   \u00b7   " + kCredit).c_str());
    t.icon = -1;
    InvalidateRect(g_hCrumb, nullptr, FALSE);
    InvalidateRect(g_hTabs, nullptr, FALSE);
    InvalidateRect(g_hSide, nullptr, FALSE);
}
static void UpdateStatus() {
    if (!g_hStatus) return;
    Tab& t = T();
    int dirs = 0;
    for (auto& it : t.items) dirs += it.IsDir();
    std::wstring a = Fmt(L"%d elementos", (int)t.items.size()) + (dirs && !t.items.empty() ? Fmt(L"  (%d carpetas)", dirs) : L"");
    auto sel = SelectedIdx();
    std::wstring b;
    if (!sel.empty()) {
        uint64_t bytes = 0;
        for (int i : sel) if (!t.items[i].IsDir()) bytes += t.items[i].size;
        b = Fmt(L"%d seleccionado(s)", (int)sel.size()) + (bytes ? L" · " + FormatBytes((double)bytes) : L"");
    }
    std::wstring c = g_msg;
    if (t.search) {
        if (!t.searchDone) {
            std::wstring dir;
            { std::lock_guard<std::mutex> l(g_search.mu); dir = g_search.curDir; }
            c = Fmt(L"⏳ Buscando… %llu revisados · %d encontrados · ", (unsigned long long)g_search.scanned.load(), (int)t.items.size()) + dir;
        } else if (g_msg.empty()) c = Fmt(L"✔ %d resultado(s) en %.1f s", (int)t.items.size(), t.searchMs / 1000.0) + (t.items.size() >= 300000 ? L" (límite)" : L"");
    } else if (c.empty() && t.path != kThisPC) {
        ULARGE_INTEGER fr = {}, tot = {};
        if (GetDiskFreeSpaceExW(t.path.c_str(), &fr, &tot, nullptr)) c = Fmt(L"Disco: %s libres de %s", FormatBytes((double)fr.QuadPart).c_str(), FormatBytes((double)tot.QuadPart).c_str());
    }
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)a.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)b.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 2, (LPARAM)c.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 3, (LPARAM)kCredit);
}
static void ApplyView() {
    static const DWORD v[3] = { LV_VIEW_DETAILS, LV_VIEW_ICON, LV_VIEW_LIST };
    ListView_SetView(g_hList, v[g_view]);
    if (g_view == 1) ListView_SetIconSpacing(g_hList, S(110), S(100));
    InvalidateRect(g_hList, nullptr, TRUE);
}
static void ViewMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | (g_view == 0 ? MF_CHECKED : 0), ID_VIEW0, L"Detalles");
    AppendMenuW(m, MF_STRING | (g_view == 1 ? MF_CHECKED : 0), ID_VIEW1, L"Iconos grandes");
    AppendMenuW(m, MF_STRING | (g_view == 2 ? MF_CHECKED : 0), ID_VIEW2, L"Lista");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_showPreview ? MF_CHECKED : 0), ID_PREVIEW, L"Panel de vista previa\tAlt+P");
    AppendMenuW(m, MF_STRING | (g_hidden ? MF_CHECKED : 0), ID_HIDDEN, L"Mostrar ocultos y de sistema\tCtrl+H");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (CanWriteHere() ? 0 : MF_GRAYED), ID_TERMINAL, L"Abrir terminal aquí");
    AppendMenuW(m, MF_STRING, ID_WINEXP, L"Abrir en el Explorador de Windows");
    RECT r;
    GetWindowRect(g_hViewBtn, &r);
    int c = TrackPopupMenu(m, TPM_RETURNCMD, r.left, r.bottom, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    void Layout();
    std::wstring here = T().search ? T().searchRoot : T().path;
    switch (c) {
    case ID_VIEW0: case ID_VIEW1: case ID_VIEW2: g_view = c - ID_VIEW0; ApplyView(); SaveConfig(); break;
    case ID_PREVIEW: g_showPreview = !g_showPreview; Layout(); SchedulePreview(); SaveConfig(); break;
    case ID_HIDDEN: g_hidden = !g_hidden; Reload(true); SaveConfig(); break;
    case ID_TERMINAL: OpenTerminalAt(here); break;
    case ID_WINEXP: ShellExecuteW(g_hWnd, L"open", L"explorer.exe", here == kThisPC ? L"shell:MyComputerFolder" : (L"\"" + here + L"\"").c_str(), nullptr, SW_SHOWNORMAL); break;
    }
}
static HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}
static HWND g_hTip;
static void Tip(HWND h, const wchar_t* t) {
    TOOLINFOW ti = { sizeof(ti) };
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = g_hWnd;
    ti.uId = (UINT_PTR)h;
    ti.lpszText = (LPWSTR)t;
    SendMessageW(g_hTip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
}
static void CreateControls() {
    g_hTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, g_hWnd, nullptr, g_hInst, nullptr);
    g_hTabs = CreateWindowExW(0, L"EXTabs", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_TABS, g_hInst, nullptr);
    g_hBack = Make(L"BUTTON", L"←", BS_OWNERDRAW, IDC_BACK);
    g_hFwd = Make(L"BUTTON", L"→", BS_OWNERDRAW, IDC_FWD);
    g_hUp = Make(L"BUTTON", L"↑", BS_OWNERDRAW, IDC_UP);
    g_hRefresh = Make(L"BUTTON", L"↻", BS_OWNERDRAW, IDC_REFRESH);
    Tip(g_hBack, L"Atrás (Alt+←, botón lateral del ratón)");
    Tip(g_hFwd, L"Adelante (Alt+→)");
    Tip(g_hUp, L"Subir un nivel (Alt+↑ o Retroceso)");
    Tip(g_hRefresh, L"Actualizar (F5)");
    g_hCrumb = CreateWindowExW(0, L"EXCrumb", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_CRUMB, g_hInst, nullptr);
    g_hAddr = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, g_hCrumb, (HMENU)IDC_ADDR, g_hInst, nullptr);
    SendMessageW(g_hAddr, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    SetWindowSubclass(g_hAddr, AddrProc, 1, 0);
    SHAutoComplete(g_hAddr, SHACF_FILESYS_DIRS | SHACF_AUTOSUGGEST_FORCE_ON);
    g_hSearch = Make(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_SEARCH, WS_EX_CLIENTEDGE);
    SetWindowSubclass(g_hSearch, SearchEditProc, 1, 0);
    g_hFilter = Make(L"BUTTON", L"Filtros ▾", BS_OWNERDRAW, IDC_FILTER);
    g_hViewBtn = Make(L"BUTTON", L"Ver ▾", BS_OWNERDRAW, IDC_VIEW);
    g_hNewDir = Make(L"BUTTON", L"＋ Carpeta", BS_OWNERDRAW, IDC_NEWDIR);
    Tip(g_hFilter, L"Filtros de búsqueda: tipo, tamaño, fecha, texto dentro de los archivos");
    Tip(g_hNewDir, L"Carpeta nueva (Ctrl+Mayús+N)");
    g_hSide = CreateWindowExW(0, L"EXSide", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_SIDE, g_hInst, nullptr);
    g_hList = Make(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | LVS_EDITLABELS | WS_TABSTOP, IDC_LIST);
    ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP | LVS_EX_INFOTIP);
    ListView_SetImageList(g_hList, g_imgSmall, LVSIL_SMALL);
    if (g_imgBig) ListView_SetImageList(g_hList, g_imgBig, LVSIL_NORMAL);
    struct { const wchar_t* n; int w; int fmt; } cols[NCOLS] = { { L"Nombre", 380, LVCFMT_LEFT }, { L"Carpeta", 0, LVCFMT_LEFT }, { L"Tamaño", 95, LVCFMT_RIGHT },
                                                                 { L"Tipo", 190, LVCFMT_LEFT }, { L"Modificado", 140, LVCFMT_LEFT }, { L"Texto encontrado", 0, LVCFMT_LEFT } };
    for (int i = 0; i < NCOLS; ++i) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lc.pszText = (LPWSTR)cols[i].n;
        lc.cx = S(cols[i].w);
        lc.fmt = cols[i].fmt;
        ListView_InsertColumn(g_hList, i, &lc);
    }
    SetListLogo(g_hList, K_PANEL, 0, 0);
    SetWindowSubclass(g_hList, ListSubProc, 7, 0);
    g_hPrev = CreateWindowExW(0, L"EXPrev", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_PREV, g_hInst, nullptr);
    g_hPrevText = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_MULTILINE | ES_READONLY | ES_AUTOHSCROLL | ES_AUTOVSCROLL | WS_VSCROLL | WS_HSCROLL, 0, 0, 10, 10, g_hPrev, (HMENU)IDC_PREVTEXT, g_hInst, nullptr);
    SendMessageW(g_hPrevText, WM_SETFONT, (WPARAM)g_hFontMono, TRUE);
    SendMessageW(g_hPrevText, EM_SETLIMITTEXT, 0, 0);
    SetWindowTheme(g_hPrevText, L"DarkMode_Explorer", nullptr);
    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    // soltar archivos
    g_drop.list = g_hList;
    g_drop.targetAt = [](POINT scr) -> std::wstring {
        POINT p = scr;
        ScreenToClient(g_hList, &p);
        LVHITTESTINFO ht = {};
        ht.pt = p;
        int i = ListView_HitTest(g_hList, &ht);
        int row = -1;
        std::wstring target;
        if (i >= 0 && i < (int)T().items.size() && T().items[i].IsDir() && (ht.flags & LVHT_ONITEM)) { row = i; target = T().items[i].path; }
        else if (CanWriteHere()) target = T().path;
        if (row != g_dropRow) { g_dropRow = row; InvalidateRect(g_hList, nullptr, FALSE); }
        return target;
    };
    g_drop.hover = [](int r) { if (r != g_dropRow) { g_dropRow = r; InvalidateRect(g_hList, nullptr, FALSE); } };
    g_drop.dropped = []() { SetTimer(g_hWnd, TM_REFRESH, 400, nullptr); };
    RegisterDragDrop(g_hList, &g_drop);
}
void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int W = rc.right, H = rc.bottom - (sr.bottom - sr.top), pad = S(10), gap = S(10);
    int titleW = S(170);
    MoveWindow(g_hTabs, titleW, S(6), W - titleW - pad, S(36), TRUE);
    int y = S(48), bh = S(34), x = pad;
    for (HWND b : { g_hBack, g_hFwd, g_hUp, g_hRefresh }) { MoveWindow(b, x, y, S(38), bh, TRUE); x += S(42); }
    int right = W - pad;
    MoveWindow(g_hNewDir, right - S(110), y, S(110), bh, TRUE);
    right -= S(116);
    MoveWindow(g_hViewBtn, right - S(80), y, S(80), bh, TRUE);
    right -= S(86);
    MoveWindow(g_hFilter, right - S(96), y, S(96), bh, TRUE);
    right -= S(102);
    int sw = std::max(S(220), W * 24 / 100);
    MoveWindow(g_hSearch, right - sw, y + S(2), sw, bh - S(4), TRUE);
    right -= sw + S(8);
    MoveWindow(g_hCrumb, x + S(4), y, right - x - S(4), bh, TRUE);
    int top = y + bh + gap;
    int sideW = S(230), prevW = g_showPreview ? std::max(S(300), W * 27 / 100) : 0;
    g_cSide = { pad, top, pad + sideW, H - pad };
    g_cPrev = { W - pad - prevW, top, W - pad, H - pad };
    g_cList = { g_cSide.right + gap, top, g_showPreview ? g_cPrev.left - gap : W - pad, H - pad };
    MoveWindow(g_hSide, g_cSide.left + S(6), g_cSide.top + S(8), sideW - S(12), g_cSide.bottom - g_cSide.top - S(16), TRUE);
    MoveWindow(g_hList, g_cList.left + S(6), g_cList.top + S(6), g_cList.right - g_cList.left - S(12), g_cList.bottom - g_cList.top - S(12), TRUE);
    ShowWindow(g_hPrev, g_showPreview ? SW_SHOW : SW_HIDE);
    if (g_showPreview) MoveWindow(g_hPrev, g_cPrev.left + S(4), g_cPrev.top + S(6), prevW - S(8), g_cPrev.bottom - g_cPrev.top - S(12), TRUE);
    int parts[4] = { S(230), S(470), std::max(S(700), W - S(270)), -1 };
    SendMessageW(g_hStatus, SB_SETPARTS, 4, (LPARAM)parts);
    InvalidateRect(g_hWnd, nullptr, FALSE);
}
static void PaintMain(HDC hdc) {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    PaintBackdrop(dc, rc.right, rc.bottom);
    RECT t = { S(14), S(8), S(170), S(42) };
    Txt(dc, L"🗂 Explorador", t, K_TEXT, g_hFontTitle);
    Card(dc, g_cSide, nullptr);
    Card(dc, g_cList, nullptr);
    if (g_showPreview) Card(dc, g_cPrev, nullptr);
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static bool HandleKey(const MSG& msg) {
    if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return false;
    if (GetAncestor(msg.hwnd, GA_ROOT) != g_hWnd) return false;
    HWND f = GetFocus();
    wchar_t cls[32] = {};
    if (f) GetClassNameW(f, cls, 32);
    bool inEdit = !lstrcmpiW(cls, L"Edit");
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
    UINT k = (UINT)msg.wParam;
    if (alt && !ctrl) {
        switch (k) {
        case VK_LEFT: GoBack(); return true;
        case VK_RIGHT: GoFwd(); return true;
        case VK_UP: GoUp(); return true;
        case 'D': EditAddress(); return true;
        case 'P': g_showPreview = !g_showPreview; Layout(); SchedulePreview(); SaveConfig(); return true;
        case VK_RETURN: ShowProperties(g_hWnd, SelectedPaths().empty() ? std::vector<std::wstring>{ T().path } : SelectedPaths()); return true;
        }
        return false;
    }
    if (ctrl) {
        switch (k) {
        case 'T': NewTab(T().search ? T().searchRoot : T().path); return true;
        case 'W': CloseTab(g_cur); return true;
        case VK_TAB: SwitchTab((g_cur + (shift ? -1 : 1) + (int)g_tabs.size()) % (int)g_tabs.size()); return true;
        case 'F': case 'E': SetFocus(g_hSearch); SendMessageW(g_hSearch, EM_SETSEL, 0, -1); return true;
        case 'L': EditAddress(); return true;
        case 'H': g_hidden = !g_hidden; Reload(true); g_msg = g_hidden ? L"Mostrando ocultos y de sistema" : L"Ocultos escondidos"; UpdateStatus(); SaveConfig(); return true;
        }
        if (k >= '1' && k <= '9') { int i = k == '9' ? (int)g_tabs.size() - 1 : (int)(k - '1'); SwitchTab(i); return true; }
        if (inEdit) return false;
        switch (k) {
        case 'C': if (shift) CopyPaths(); else CopyCut(false); return true;
        case 'X': CopyCut(true); return true;
        case 'V': Paste(); return true;
        case 'A': ListView_SetItemState(g_hList, -1, LVIS_SELECTED, LVIS_SELECTED); return true;
        case 'N': if (shift) NewFolder(); return true;
        }
        return false;
    }
    if (k == VK_F5) { if (T().search) RunSearch(); else { Reload(true); BuildSide(); } return true; }
    if (k == VK_F3) { SetFocus(g_hSearch); SendMessageW(g_hSearch, EM_SETSEL, 0, -1); return true; }
    if (k == VK_F4) { EditAddress(); return true; }
    if (inEdit) return false;
    if (f != g_hList) return false;
    switch (k) {
    case VK_BACK: GoUp(); return true;
    case VK_DELETE: DeleteSelected(shift); return true;
    case VK_F2: { int i = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED); if (i >= 0) ListView_EditLabel(g_hList, i); return true; }
    case VK_APPS: ItemContextMenu({}, true); return true;
    case VK_F10: if (shift) { ItemContextMenu({}, true); return true; } break;
    case VK_ESCAPE: if (T().search) { if (g_search.tabId == T().id) StopSearch(); Navigate(T().searchRoot, false); } return true;
    }
    return false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_cm2 || g_cm3) {   // submenús del menú contextual de Windows
        if (msg == WM_INITMENUPOPUP || msg == WM_MENUCHAR || ((msg == WM_DRAWITEM || msg == WM_MEASUREITEM) && wp == 0)) {
            LRESULT r = 0;
            if (ForwardMenuMsg(msg, wp, lp, r)) return msg == WM_INITMENUPOPUP ? 0 : (msg == WM_MENUCHAR ? r : TRUE);
        }
    }
    switch (msg) {
    case WM_CREATE: g_hWnd = h; CreateControls(); return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(1000); mm->ptMinTrackSize.y = S(600); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintMain(dc); EndPaint(h, &ps); return 0; }
    case WM_DRAWITEM: DrawButton((DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_NOTIFY: {
        auto* nh = (NMHDR*)lp;
        if (nh->hwndFrom == g_hList) return OnListNotify(nh);
        return 0;
    }
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(msg, wp, lp);
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_BACK: GoBack(); break;
        case IDC_FWD: GoFwd(); break;
        case IDC_UP: GoUp(); break;
        case IDC_REFRESH: if (T().search) RunSearch(); else { Reload(true); BuildSide(); } break;
        case IDC_FILTER: FilterMenu(); break;
        case IDC_VIEW: ViewMenu(); break;
        case IDC_NEWDIR: NewFolder(); break;
        default: return 0;
        }
        if (GetFocus() && GetParent(GetFocus()) == h && GetFocus() != g_hSearch) SetFocus(g_hList);
        return 0;
    case WM_APPCOMMAND: {
        int c = GET_APPCOMMAND_LPARAM(lp);
        if (c == APPCOMMAND_BROWSER_BACKWARD) { GoBack(); return TRUE; }
        if (c == APPCOMMAND_BROWSER_FORWARD) { GoFwd(); return TRUE; }
        if (c == APPCOMMAND_BROWSER_REFRESH) { Reload(true); return TRUE; }
        break;
    }
    case WM_MOUSEWHEEL: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        HWND u = WindowFromPoint(pt);
        if (u == g_hSide || u == g_hTabs) return SendMessageW(u, msg, wp, lp);
        return 0;
    }
    case WM_TIMER:
        switch (wp) {
        case TM_PREVIEW: StartPreview(); break;
        case TM_REFRESH: KillTimer(h, TM_REFRESH); if (!T().search) Reload(true); break;
        case TM_SEARCHUI: UpdateStatus(); if (!g_search.running) KillTimer(h, TM_SEARCHUI); break;
        case TM_DRIVES: BuildSide(); break;
        }
        return 0;
    case WM_DIRCHANGE: SetTimer(h, TM_REFRESH, 300, nullptr); return 0;
    case WM_SEARCHRES: OnSearchResults(wp == 1, (uint64_t)lp); return 0;
    case WM_PREVIEW: ApplyPreview((PreviewResult*)lp); return 0;
    case WM_SELNOEXT: {   // al renombrar, seleccionar el nombre sin la extensión
        HWND e = (HWND)wp;
        int i = (int)lp;
        if (IsWindow(e) && i < (int)T().items.size()) { size_t d = T().items[i].name.find_last_of(L'.'); if (d != std::wstring::npos && d > 0) SendMessageW(e, EM_SETSEL, 0, d); }
        return 0;
    }
    case WM_DEVICECHANGE:
        if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) { BuildSide(); if (T().path == kThisPC) Reload(true); }
        return TRUE;
    case WM_ACTIVATE: if (LOWORD(wp) != WA_INACTIVE) SetFocus(g_hList); return 0;
    case WM_CLOSE:
        SaveTabView();
        SaveConfig();
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: RevokeDragDrop(g_hList); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Prueba sin ventana:  Explorador.exe /buscar CARPETA "consulta" salida.txt
// ---------------------------------------------------------------------
static int HeadlessSearch(const std::wstring& root, const std::wstring& q, const std::wstring& out) {
    HWND sink = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_hInst, nullptr);
    SearchOpts o;
    o.root = root;
    o.raw = q;
    ParseSearch(o);
    ULONGLONG t0 = GetTickCount64();
    StartSearch(o, 1, sink, WM_SEARCHRES);
    if (g_searchThread.joinable()) g_searchThread.join();
    ULONGLONG ms = GetTickCount64() - t0;
    std::wstring s = Fmt(L"consulta: %s\r\nraiz: %s\r\nrevisados: %llu  carpetas: %llu  resultados: %d  tiempo: %llu ms\r\n\r\n", q.c_str(), root.c_str(),
                         (unsigned long long)g_search.scanned.load(), (unsigned long long)g_search.folders.load(), (int)g_search.pending.size(), ms);
    int n = 0;
    for (auto& it : g_search.pending) {
        if (++n > 200) break;
        s += Fmt(L"%-60s %12s  %s", it.path.c_str(), it.IsDir() ? L"<carpeta>" : FormatBytes((double)it.size).c_str(), DateText(it.mtime).c_str());
        if (!it.match.empty()) s += L"   «" + it.match.substr(0, 80) + L"»";
        s += L"\r\n";
    }
    std::string u = WToUtf8(s);
    HANDLE h = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (h != INVALID_HANDLE_VALUE) { WriteFile(h, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(h); }
    return (int)g_search.pending.size();
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    OleInitialize(nullptr);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TAB_CLASSES };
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
    g_hFontMono = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    g_hFontBig = CreateFontW(-S(64), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI Emoji");

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 5 && EqualsI(argv[1], L"/buscar")) {
        int r = HeadlessSearch(argv[2], argv[3], argv[4]);
        TerminateProcess(GetCurrentProcess(), (UINT)r);
        return r;
    }
    DarkInit();
    LoadWallpaper();
    InitShellImages();
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"ExploradorMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW c2 = {};
    c2.cbSize = sizeof(c2);
    c2.hInstance = hInst;
    c2.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c2.style = CS_DBLCLKS;
    c2.lpfnWndProc = TabsProc; c2.lpszClassName = L"EXTabs"; RegisterClassExW(&c2);
    c2.lpfnWndProc = SideProc; c2.lpszClassName = L"EXSide"; RegisterClassExW(&c2);
    c2.lpfnWndProc = PrevProc; c2.lpszClassName = L"EXPrev"; RegisterClassExW(&c2);
    c2.hCursor = LoadCursor(nullptr, IDC_HAND);
    c2.lpfnWndProc = CrumbProc; c2.lpszClassName = L"EXCrumb"; RegisterClassExW(&c2);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1500), (int)(wa.right - wa.left)), ht = std::min(S(920), (int)(wa.bottom - wa.top));
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Explorador", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    // pestañas guardadas (+ la carpeta pasada por línea de comandos)
    int cur = 0;
    auto saved = LoadConfig(cur);
    std::vector<std::wstring> start;
    for (auto& s : saved) if (s == kThisPC || GetFileAttributesW(s.c_str()) != INVALID_FILE_ATTRIBUTES) start.push_back(s);
    if (start.empty()) start.push_back(KnownDir(FOLDERID_Desktop)), cur = 0;
    if (argv && argc >= 2) { start.push_back(argv[1]); cur = (int)start.size() - 1; }
    g_tabs.clear();
    for (size_t i = 0; i < start.size(); ++i) {
        auto t = std::make_unique<Tab>();
        t->id = g_nextTabId++;
        t->path = start[i];
        g_tabs.push_back(std::move(t));
    }
    g_cur = std::max(0, std::min(cur, (int)g_tabs.size() - 1));
    BuildSide();
    ApplyView();
    Layout();
    {   // abrir la pestaña activa (Navigate resuelve archivos y rutas relativas)
        std::wstring p = T().path;
        T().path.clear();
        Navigate(p, false);
        if (T().path.empty()) { T().path = KnownDir(FOLDERID_Desktop); Reload(false); }
    }
    for (auto& t : g_tabs) if (t.get() != &T()) { DWORD e; LoadFolder(t->path, g_hidden, t->items, e); SortItems(t->items, g_sortKey, g_asc); }
    SetTimer(hwnd, TM_DRIVES, 30000, nullptr);
    ShowWindow(hwnd, nCmdShow == SW_SHOWMINIMIZED ? SW_SHOWNORMAL : SW_SHOWMAXIMIZED);
    UpdateWindow(hwnd);
    SetFocus(g_hList);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (HandleKey(msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    StopSearch();
    StopWatch();
    TerminateProcess(GetCurrentProcess(), (UINT)msg.wParam);
    return (int)msg.wParam;
}
