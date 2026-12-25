// =====================================================================
//  Buscador - Búsqueda instantánea de archivos (mejor que la de Windows)
//  Created by @tio.sistemas (TikTok)
//
//  - Indexa todos los discos leyendo la MFT de NTFS (segundos, no minutos).
//  - Resultados al escribir, ordenados por nombre, ruta, tamaño o fecha.
//  - Filtros: ext:, size:, dm:, tipo:, comodines, regex, ruta.
//  - Se actualiza solo con el diario USN (archivos nuevos/borrados al instante).
//  - Busca texto DENTRO de los archivos encontrados.
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "busqueda.h"

enum {
    IDC_SEARCH = 101, IDC_TYPE, IDC_DRIVE, IDC_HELPBTN, IDC_CASE, IDC_REGEX, IDC_PATH, IDC_HIDE,
    IDC_CONTENT, IDC_CONTENTBTN, IDC_EXPORT, IDC_DASH, IDC_LIST, IDC_INFO, IDC_STATUS,
};
enum { IDM_OPEN = 1000, IDM_OPENLOC, IDM_OPENWITH, IDM_COPYPATH, IDM_COPYNAME, IDM_CONSOLE, IDM_PROPS, IDM_RECYCLE, IDM_SELALL };
enum { TIMER_SEARCH = 1, TIMER_LIVE, TIMER_UI };
enum { COL_NAME, COL_PATH, COL_SIZE, COL_DATE, COL_EXT, COL_MATCH, NCOLS };

static HWND g_hSearch, g_hType, g_hDrive, g_hHelp, g_hCase, g_hRegex, g_hPath, g_hHide;
static HWND g_hContent, g_hContentBtn, g_hExport, g_hDash, g_hList, g_hInfo, g_hStatus;
static HFONT g_hFontBig, g_hFontSearch;
static HIMAGELIST g_sysImages;

// Resultados que se muestran
static std::vector<Id> g_res;
static SearchResult g_stats;            // (sin ids) números de la última búsqueda
static bool g_haveResult = false, g_liveRefresh = false;
static int g_sortKey = SK_NAME;
static bool g_asc = true;
static std::wstring g_lastText;

// Búsqueda dentro de archivos
static bool g_contentMode = false, g_contentRunning = false;
static std::vector<ContentHit> g_cres;
static size_t g_cDone = 0, g_cTotal = 0;
static uint64_t g_cBytes = 0;
static ULONGLONG g_cStart = 0;
static std::wstring g_cText;

static std::deque<double> g_liveHist(60, 0.0);
static std::wstring g_msg;

// ---------------------------------------------------------------------
//  Utilidades de texto
// ---------------------------------------------------------------------
static std::wstring Num(uint64_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, L".");
    return s;
}
static std::wstring NumShort(uint64_t n) {
    if (n >= 1000000) return Fmt(L"%.2f M", n / 1e6);
    if (n >= 10000) return Fmt(L"%.0f mil", n / 1e3);
    return Num(n);
}
static std::wstring DateText(uint64_t ft) {
    if (!ft) return L"";
    FILETIME f, lf;
    f.dwLowDateTime = (DWORD)ft;
    f.dwHighDateTime = (DWORD)(ft >> 32);
    SYSTEMTIME st;
    if (!FileTimeToLocalFileTime(&f, &lf) || !FileTimeToSystemTime(&lf, &st)) return L"";
    return Fmt(L"%04d-%02d-%02d %02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
}
static std::wstring GetText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }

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
    HPEN grid = CreatePen(PS_SOLID, 1, RGB(38, 46, 60));
    HGDIOBJ op = SelectObject(dc, grid);
    for (int k = 1; k < 3; ++k) { int y = r.top + (r.bottom - r.top) * k / 3; MoveToEx(dc, r.left, y, nullptr); LineTo(dc, r.right, y); }
    int n = (int)a.size();
    std::vector<POINT> pa(n + 2);
    for (int i = 0; i < n; ++i)
        pa[i] = { r.left + (int)((double)(r.right - r.left - 1) * i / std::max(1, n - 1)),
                  r.bottom - 1 - (int)((r.bottom - r.top - 2) * std::min(1.0, a[i] / maxV)) };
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
    SelectObject(dc, op);
    DeleteObject(grid);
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
//  Estado del índice
// ---------------------------------------------------------------------
static void IndexTotals(uint64_t& files, uint64_t& dirs, int& done, double& secs, bool& anyLive, bool& anyMft) {
    files = dirs = 0;
    done = 0;
    secs = 0;
    anyLive = anyMft = false;
    for (auto& v : g_vols) {
        if (!v->done) continue;
        done++;
        files += v->files;
        dirs += v->dirs;
        secs = std::max(secs, v->secs);
        if (v->live) anyLive = true;
        if (v->mft) anyMft = true;
    }
}

static std::wstring SortName() {
    static const wchar_t* n[] = { L"nombre", L"carpeta", L"tama\u00f1o", L"fecha", L"tipo" };
    return std::wstring(L"orden: ") + n[g_sortKey] + (g_asc ? L" \u25B2" : L" \u25BC");
}

static COLORREF TypeColor(int tg) {
    switch (tg) {
    case TG_DIRS: return K_YELLOW;
    case TG_DOCS: return K_CYAN;
    case TG_IMG: return K_MAGENTA;
    case TG_VIDEO: return K_ORANGE;
    case TG_AUDIO: return K_AQUA;
    case TG_ARCH: return K_RED;
    case TG_EXE: return K_GREEN;
    case TG_CODE: return K_BLUE;
    }
    return K_TEXT;
}

// ---------------------------------------------------------------------
//  Tarjetas de arriba
// ---------------------------------------------------------------------
static void PaintDash(HDC dc, int W, int H) {
    FillSolid(dc, { 0, 0, W, H }, K_BG);
    uint64_t files, dirs;
    int done;
    double secs;
    bool anyLive, anyMft;
    {
        RLock l;
        IndexTotals(files, dirs, done, secs, anyLive, anyMft);
    }
    int gap = S(8), x = 0;
    auto next = [&](int w) { RECT r = { x, 0, x + w, H }; x += w + gap; return r; };
    {
        RECT c = Card(dc, next(S(270)), L"INDEXADO", K_CYAN);
        TextAt(dc, c.left, c.top, NumShort(files + dirs), K_CYAN, g_hFontBig);
        int y = c.top + FontH(dc, g_hFontBig);
        TextAt(dc, c.left, y, Num(files) + L" archivos  \u00b7  " + Num(dirs) + L" carpetas", K_TEXT2, g_hFontSmall);
        y += FontH(dc, g_hFontSmall) + S(1);
        std::wstring s;
        if (done < (int)g_vols.size()) {
            for (auto& v : g_vols) {
                if (v->done) continue;
                uint64_t tot = v->recs.size();
                if (v->mft || (tot && v->progress <= tot && tot > 1000))
                    s += v->root + Fmt(L" %.0f%%  ", tot ? 100.0 * v->progress / tot : 0.0);
                else s += v->root + L" " + NumShort(v->progress) + L"  ";
            }
            s = L"indexando " + s;
        } else {
            for (auto& v : g_vols) s += v->root + L" " + Fmt(L"%.1fs", v->secs) + (v->mft ? L" MFT  " : L" escaneo  ");
        }
        TextAt(dc, c.left, y, s, done < (int)g_vols.size() ? K_YELLOW : K_DIM, g_hFontSmall);
    }
    {
        RECT c = Card(dc, next(S(270)), g_contentMode ? L"COINCIDENCIAS (DENTRO)" : L"RESULTADOS", K_GREEN);
        std::wstring big, l2, l3;
        if (g_contentMode) {
            big = Num(g_cres.size());
            l2 = Fmt(L"revisados %s de %s", Num(g_cDone).c_str(), Num(g_cTotal).c_str());
            double el = std::max(0.001, ((g_contentRunning ? GetTickCount64() : g_cStart) - g_cStart) / 1000.0);
            l3 = g_contentRunning ? L"leyendo " + FormatBytes((double)g_cBytes) + L"  \u00b7  " + FormatRate(g_cBytes / el)
                                  : L"le\u00eddo " + FormatBytes((double)g_cBytes);
        } else if (g_haveResult) {
            big = Num(g_res.size());
            l2 = Num(g_stats.nFiles) + L" archivos  \u00b7  " + Num(g_stats.nDirs) + L" carpetas";
            l3 = L"en total " + FormatBytes((double)g_stats.totalSize);
        } else {
            big = L"\u2014";
            l2 = L"esperando el \u00edndice...";
        }
        TextAt(dc, c.left, c.top, big, K_GREEN, g_hFontBig);
        int y = c.top + FontH(dc, g_hFontBig);
        TextAt(dc, c.left, y, l2, K_TEXT2, g_hFontSmall);
        y += FontH(dc, g_hFontSmall) + S(1);
        TextAt(dc, c.left, y, l3, K_DIM, g_hFontSmall);
    }
    {
        RECT c = Card(dc, next(S(210)), L"B\u00daSQUEDA", K_YELLOW);
        std::wstring big = g_haveResult ? (g_stats.ms < 10 ? Fmt(L"%.1f ms", g_stats.ms) : Fmt(L"%.0f ms", g_stats.ms)) : L"\u2014";
        TextAt(dc, c.left, c.top, big, K_YELLOW, g_hFontBig);
        int y = c.top + FontH(dc, g_hFontBig);
        TextAt(dc, c.left, y, SortName(), K_TEXT2, g_hFontSmall);
        y += FontH(dc, g_hFontSmall) + S(1);
        TextAt(dc, c.left, y, Fmt(L"%u hilos en paralelo", std::thread::hardware_concurrency()), K_DIM, g_hFontSmall);
    }
    {
        RECT r = { x, 0, W, H };
        if (r.right - r.left > S(160)) {
            RECT c = Card(dc, r, L"EN VIVO", anyLive ? K_ACCENT : K_DIM);
            std::wstring t = anyLive ? Num(g_liveTotal) + L" cambios" : (anyMft ? L"sin diario USN" : L"apagado (sin admin)");
            TextAt(dc, c.left + S(76), c.top - FontH(dc, g_hFontBold) - S(1), t, anyLive ? K_ACCENT : K_DIM, g_hFontBold);
            double mx = 5;
            for (double v : g_liveHist) mx = std::max(mx, v);
            DrawGraph(dc, c, g_liveHist, mx * 1.15, K_ACCENT, RGB(52, 30, 74));
        }
    }
}
static LRESULT CALLBACK DashProc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return BufferedProc(h, m, wp, lp, PaintDash); }

// ---------------------------------------------------------------------
//  Lista de resultados
// ---------------------------------------------------------------------
static size_t ViewCount() { return g_contentMode ? g_cres.size() : g_res.size(); }
static bool ViewId(size_t i, Id& id) {
    if (g_contentMode) { if (i >= g_cres.size()) return false; id = g_cres[i].id; return true; }
    if (i >= g_res.size()) return false;
    id = g_res[i];
    return true;
}

static std::unordered_map<std::wstring, int> g_iconCache;
static int IconFor(const wchar_t* lname, size_t n, bool dir) {
    std::wstring key;
    if (dir) key = L"<dir>";
    else {
        size_t el;
        const wchar_t* e = ExtOf(lname, n, el);
        key = e ? std::wstring(e, el) : L"";
        if (key == L"exe" || key == L"lnk" || key == L"ico") key = L"." + key;   // genérico (el real cuesta leer el archivo)
    }
    auto it = g_iconCache.find(key);
    if (it != g_iconCache.end()) return it->second;
    SHFILEINFOW sfi = {};
    std::wstring fake = dir ? L"carpeta" : L"x." + (key.size() && key[0] == L'.' ? key.substr(1) : key);
    SHGetFileInfoW(fake.c_str(), dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi),
                   SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES);
    g_iconCache[key] = sfi.iIcon;
    return sfi.iIcon;
}

static void ListDispInfo(NMLVDISPINFOW* di) {
    Id id;
    if (!ViewId((size_t)di->item.iItem, id)) return;
    int c = di->item.iSubItem;
    std::wstring s;
    {
        RLock l;
        Volume& v = VolOf(id);
        uint32_t r = (uint32_t)id;
        if (r >= v.recs.size()) return;
        const Rec& e = v.recs[r];
        bool valid = (e.flags & RF_VALID) != 0, dir = (e.flags & RF_DIR) != 0;
        if (di->item.mask & LVIF_IMAGE) di->item.iImage = valid ? IconFor(&v.lnames[e.nameOff], e.nameLen, dir) : -1;
        if (!(di->item.mask & LVIF_TEXT)) return;
        if (!valid) { s = c == COL_NAME ? L"(ya no existe)" : L""; }
        else switch (c) {
        case COL_NAME: s.assign(&v.names[e.nameOff], e.nameLen); break;
        case COL_PATH: s = FolderOf(id); break;
        case COL_SIZE: if (!dir) s = FormatBytes((double)e.size); break;
        case COL_DATE: s = DateText(e.mtime); break;
        case COL_EXT: {
            if (dir) s = L"Carpeta";
            else {
                size_t el;
                const wchar_t* ex = ExtOf(&v.lnames[e.nameOff], e.nameLen, el);
                if (ex) { s.assign(ex, el); CharUpperBuffW(&s[0], (DWORD)s.size()); }
            }
            break;
        }
        case COL_MATCH:
            if (g_contentMode && (size_t)di->item.iItem < g_cres.size()) {
                const ContentHit& h = g_cres[di->item.iItem];
                s = Fmt(L"l\u00ednea %llu:  ", (unsigned long long)h.line) + h.snippet;
            }
            break;
        }
    }
    if (di->item.mask & LVIF_TEXT) lstrcpynW(di->item.pszText, s.c_str(), di->item.cchTextMax);
}

static COLORREF g_rowColor = K_TEXT;
static bool g_rowDim = false;

static LRESULT ListCustomDraw(NMLVCUSTOMDRAW* cd) {
    DWORD stage = cd->nmcd.dwDrawStage;
    if (stage == CDDS_PREPAINT) {
        DrawListLogo(cd->nmcd);
        return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    }
    if (stage == CDDS_POSTPAINT) {
        if (ViewCount() == 0) {
            RECT rc;
            GetClientRect(g_hList, &rc);
            HWND hdr = ListView_GetHeader(g_hList);
            RECT hr = {};
            if (hdr) GetWindowRect(hdr, &hr);
            rc.top += hr.bottom - hr.top;
            SetBkMode(cd->nmcd.hdc, TRANSPARENT);
            std::wstring a, b;
            if (g_volsPending > 0) { a = L"Indexando los discos..."; b = L"Con administrador lee la MFT: tarda unos segundos."; }
            else if (g_contentMode) { a = g_contentRunning ? L"Buscando dentro de los archivos..." : L"Ning\u00fan archivo contiene ese texto"; }
            else if (g_haveResult) { a = L"Sin resultados"; b = g_stats.error.empty() ? L"Prueba con menos palabras o quita filtros" : g_stats.error; }
            int mid = (rc.top + rc.bottom) / 2;
            HFONT big = CreateFontW(-S(22), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            TextIn(cd->nmcd.hdc, { rc.left, mid - S(30), rc.right, mid }, a, K_TEXT, big, DT_CENTER);
            TextIn(cd->nmcd.hdc, { rc.left, mid + S(2), rc.right, mid + S(26) }, b, K_TEXT2, g_hFont, DT_CENTER);
            DeleteObject(big);
        }
        return CDRF_DODEFAULT;
    }
    if (stage == CDDS_ITEMPREPAINT) {
        DrawRowBg(cd->nmcd);
        cd->clrTextBk = g_logoBg ? CLR_NONE : K_PANEL;
        Id id;
        g_rowColor = K_TEXT;
        g_rowDim = false;
        if (ViewId((size_t)cd->nmcd.dwItemSpec, id)) {
            RLock l;
            Volume& v = VolOf(id);
            if ((uint32_t)id < v.recs.size()) {
                const Rec& e = v.recs[(uint32_t)id];
                if (!(e.flags & RF_VALID)) g_rowColor = K_DIM;
                else {
                    g_rowColor = TypeColor(TypeOfName(&v.lnames[e.nameOff], e.nameLen, (e.flags & RF_DIR) != 0));
                    g_rowDim = (e.attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
                }
            }
        }
        return CDRF_NOTIFYSUBITEMDRAW;
    }
    if (stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
        cd->clrTextBk = g_logoBg ? CLR_NONE : K_PANEL;
        switch (cd->iSubItem) {
        case COL_NAME: cd->clrText = g_rowDim ? RGB(GetRValue(g_rowColor) * 3 / 5, GetGValue(g_rowColor) * 3 / 5, GetBValue(g_rowColor) * 3 / 5) : g_rowColor; break;
        case COL_PATH: cd->clrText = K_TEXT2; break;
        case COL_SIZE: cd->clrText = K_CYAN; break;
        case COL_DATE: cd->clrText = K_TEXT2; break;
        case COL_EXT: cd->clrText = K_DIM; break;
        case COL_MATCH: cd->clrText = K_YELLOW; break;
        }
        return CDRF_DODEFAULT;
    }
    return CDRF_DODEFAULT;
}

static void UpdateSortArrows() {
    HWND hdr = ListView_GetHeader(g_hList);
    int n = Header_GetItemCount(hdr);
    for (int i = 0; i < n; ++i) {
        HDITEMW hi = {};
        hi.mask = HDI_FORMAT;
        Header_GetItem(hdr, i, &hi);
        hi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (i == g_sortKey) hi.fmt |= g_asc ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(hdr, i, &hi);
    }
}

static void SetMatchColumn(bool on) {
    // Con coincidencias, la carpeta se estrecha para que se vea el texto encontrado
    static int savedPathW = 0;
    if (on) {
        savedPathW = ListView_GetColumnWidth(g_hList, COL_PATH);
        ListView_SetColumnWidth(g_hList, COL_PATH, std::min(savedPathW, S(260)));
    } else if (savedPathW) {
        ListView_SetColumnWidth(g_hList, COL_PATH, savedPathW);
        savedPathW = 0;
    }
    ListView_SetColumnWidth(g_hList, COL_MATCH, on ? S(560) : 0);
}

static std::vector<Id> SelectedIds(size_t max = SIZE_MAX) {
    std::vector<Id> out;
    int i = -1;
    while ((i = ListView_GetNextItem(g_hList, i, LVNI_SELECTED)) >= 0 && out.size() < max) {
        Id id;
        if (ViewId((size_t)i, id)) out.push_back(id);
    }
    return out;
}

static std::vector<std::wstring> SelectedPaths(size_t max = SIZE_MAX) {
    std::vector<std::wstring> out;
    auto ids = SelectedIds(max);
    RLock l;
    for (Id id : ids) if (RecOf(id).flags & RF_VALID) out.push_back(FullPathOf(id));
    return out;
}

// ---------------------------------------------------------------------
//  Búsqueda
// ---------------------------------------------------------------------
static Query BuildQuery() {
    Query q;
    q.text = GetText(g_hSearch);
    q.matchCase = Checked(g_hCase);
    q.useRegex = Checked(g_hRegex);
    q.fullPath = Checked(g_hPath);
    q.hideSys = Checked(g_hHide);
    q.typeGroup = (int)SendMessageW(g_hType, CB_GETCURSEL, 0, 0);
    if (q.typeGroup < 0) q.typeGroup = 0;
    int d = (int)SendMessageW(g_hDrive, CB_GETCURSEL, 0, 0);
    q.vol = d <= 0 ? -1 : d - 1;
    q.sortKey = g_sortKey;
    q.asc = g_asc;
    return q;
}

static void StopContent() {
    if (g_contentRunning) g_contentJob++;
    g_contentRunning = false;
    SetWindowTextW(g_hContentBtn, L"Buscar dentro");
}

static void DoSearch(bool live) {
    if (g_contentMode && !live) {
        StopContent();
        g_contentMode = false;
        g_cres.clear();
        SetMatchColumn(false);
    }
    if (g_contentMode) return;
    g_liveRefresh = live;
    RequestSearch(BuildQuery());
}

static void OnResults(SearchResult* r) {
    std::unique_ptr<SearchResult> own(r);
    if (r->seq != g_searchSeq || g_contentMode) return;
    // Conservar la selección si es una actualización en vivo
    Id focusId = 0;
    bool keep = false;
    int focus = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED);
    if (g_liveRefresh && focus >= 0) keep = ViewId((size_t)focus, focusId);
    int top = ListView_GetTopIndex(g_hList);
    g_res.swap(r->ids);
    g_stats.ms = r->ms;
    g_stats.nFiles = r->nFiles;
    g_stats.nDirs = r->nDirs;
    g_stats.totalSize = r->totalSize;
    g_stats.error = r->error;
    g_haveResult = true;
    SendMessageW(g_hList, WM_SETREDRAW, FALSE, 0);
    ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemCountEx(g_hList, (int)g_res.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    if (keep) {
        for (size_t i = 0; i < g_res.size(); ++i)
            if (g_res[i] == focusId) { ListView_SetItemState(g_hList, (int)i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); break; }
        (void)top;
    } else if (!g_res.empty()) {
        ListView_EnsureVisible(g_hList, 0, FALSE);
    }
    SendMessageW(g_hList, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_hList, nullptr, FALSE);
    InvalidateRect(g_hDash, nullptr, FALSE);
    InvalidateRect(g_hInfo, nullptr, FALSE);
    g_msg = r->error.empty() ? L"" : r->error;
}

// ---------------------------------------------------------------------
//  Buscar dentro de los archivos
// ---------------------------------------------------------------------
static void StartContent() {
    if (g_contentRunning) { StopContent(); InvalidateRect(g_hDash, nullptr, FALSE); return; }
    std::wstring text = GetText(g_hContent);
    if (text.empty()) {
        MessageBoxW(g_hWnd, L"Escribe el texto que quieres encontrar DENTRO de los archivos.\n\nSe busca en los archivos que salen ahora en la lista "
                            L"(primero filtra por nombre, por ejemplo: ext:txt;docx;cs  o  *.log).", L"Buscador", MB_ICONINFORMATION);
        SetFocus(g_hContent);
        return;
    }
    std::vector<Id> files;
    uint64_t bytes = 0;
    {
        RLock l;
        const std::vector<Id>& src = g_res;
        for (Id id : src) {
            const Rec& e = RecOf(id);
            if ((e.flags & RF_VALID) && !(e.flags & RF_DIR) && e.size) { files.push_back(id); bytes += e.size; }
        }
    }
    if (files.empty()) { MessageBoxW(g_hWnd, L"No hay archivos en la lista donde buscar.", L"Buscador", MB_ICONINFORMATION); return; }
    if (files.size() > 50000 || bytes > (20ull << 30)) {
        std::wstring m = Fmt(L"Vas a buscar dentro de %s archivos (%s).\nPuede tardar bastante. Consejo: filtra antes por nombre o extensi\u00f3n.\n\n\u00bfSeguir?",
                             Num(files.size()).c_str(), FormatBytes((double)bytes).c_str());
        if (MessageBoxW(g_hWnd, m.c_str(), L"Buscador", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    }
    auto* j = new ContentJob();
    j->job = ++g_contentJob;
    j->ids = std::move(files);
    j->text = text;
    j->matchCase = Checked(g_hCase);
    j->maxSize = 512ull << 20;
    j->skipBinary = true;
    g_contentMode = true;
    g_contentRunning = true;
    g_cres.clear();
    g_cDone = 0;
    g_cTotal = j->ids.size();
    g_cBytes = 0;
    g_cStart = GetTickCount64();
    g_cText = text;
    SetMatchColumn(true);
    ListView_SetItemState(g_hList, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_SetItemCountEx(g_hList, 0, 0);
    SetWindowTextW(g_hContentBtn, L"Detener");
    CloseHandle(CreateThread(nullptr, 0, ContentThread, j, 0, nullptr));
    InvalidateRect(g_hDash, nullptr, FALSE);
}

static void OnContentBatch(ContentBatch* b) {
    std::unique_ptr<ContentBatch> own(b);
    if (b->job != g_contentJob || !g_contentMode) return;
    g_cDone = b->done;
    g_cTotal = b->total;
    g_cBytes = b->bytes;
    for (auto& h : b->hits) g_cres.push_back(std::move(h));
    ListView_SetItemCountEx(g_hList, (int)g_cres.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    if (b->finished) {
        g_contentRunning = false;
        g_cStart = GetTickCount64() - (GetTickCount64() - g_cStart);
        SetWindowTextW(g_hContentBtn, L"Buscar dentro");
        g_msg = Fmt(L"\u00ab%s\u00bb est\u00e1 en %s de %s archivos", g_cText.c_str(), Num(g_cres.size()).c_str(), Num(g_cTotal).c_str());
        MessageBeep(MB_OK);
    }
    InvalidateRect(g_hList, nullptr, FALSE);
    InvalidateRect(g_hDash, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Acciones sobre los resultados
// ---------------------------------------------------------------------
static void OpenSelected(bool location) {
    auto paths = SelectedPaths(location ? 1 : 15);
    for (auto& p : paths) {
        if (location) OpenInExplorer(p);
        else ShellExecuteW(g_hWnd, nullptr, p.c_str(), nullptr, DirOf(p).c_str(), SW_SHOWNORMAL);
    }
}

static void CopySelected(bool names) {
    auto paths = SelectedPaths();
    std::wstring s;
    for (auto& p : paths) { s += names ? FileNameOf(p) : p; s += L"\r\n"; }
    if (s.size() >= 2) s.resize(s.size() - 2);
    if (!s.empty()) { CopyToClipboard(s); g_msg = Fmt(L"Copiado: %d", (int)paths.size()); }
}

static void RecycleSelected() {
    auto paths = SelectedPaths();
    if (paths.empty()) return;
    std::wstring dbl;
    for (auto& p : paths) { dbl += p; dbl += L'\0'; }
    dbl += L'\0';
    SHFILEOPSTRUCTW op = {};
    op.hwnd = g_hWnd;
    op.wFunc = FO_DELETE;
    op.pFrom = dbl.c_str();
    op.fFlags = FOF_ALLOWUNDO;   // a la papelera; Windows pregunta antes
    SHFileOperationW(&op);
}

static void ShowProps() {
    auto paths = SelectedPaths(1);
    if (!paths.empty()) SHObjectProperties(g_hWnd, SHOP_FILEPATH, paths[0].c_str(), nullptr);
}

static void Export() {
    if (ViewCount() == 0) { MessageBoxW(g_hWnd, L"No hay resultados que exportar.", L"Buscador", MB_ICONINFORMATION); return; }
    wchar_t file[MAX_PATH * 2] = L"resultados.csv";
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"CSV para Excel (*.csv)\0*.csv\0Lista de rutas (*.txt)\0*.txt\0";
    of.lpstrDefExt = L"csv";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrTitle = L"Exportar resultados";
    of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&of)) return;
    bool csv = of.nFilterIndex == 1;
    std::wstring out = csv ? L"Nombre;Carpeta;Tama\u00f1o (bytes);Modificado;Tipo" + std::wstring(g_contentMode ? L";L\u00ednea;Texto" : L"") + L"\r\n" : L"";
    auto q = [](const std::wstring& s) {
        std::wstring r = L"\"";
        for (wchar_t c : s) { if (c == L'"') r += L'"'; r += c; }
        return r + L"\"";
    };
    size_t n = ViewCount();
    {
        RLock l;
        for (size_t i = 0; i < n; ++i) {
            Id id;
            ViewId(i, id);
            const Rec& e = RecOf(id);
            if (!(e.flags & RF_VALID)) continue;
            Volume& v = VolOf(id);
            std::wstring name(&v.names[e.nameOff], e.nameLen);
            if (!csv) { out += FullPathOf(id) + L"\r\n"; continue; }
            bool dir = (e.flags & RF_DIR) != 0;
            size_t el;
            const wchar_t* ex = ExtOf(&v.lnames[e.nameOff], e.nameLen, el);
            out += q(name) + L";" + q(FolderOf(id)) + L";" + (dir ? L"" : std::to_wstring(e.size)) + L";" + DateText(e.mtime) + L";" +
                   (dir ? std::wstring(L"Carpeta") : ex ? std::wstring(ex, el) : std::wstring());
            if (g_contentMode) out += L";" + std::to_wstring(g_cres[i].line) + L";" + q(g_cres[i].snippet);
            out += L"\r\n";
        }
    }
    std::string u = "\xEF\xBB\xBF" + WToUtf8(out);
    HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD w = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr) && w == u.size();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (ok) { g_msg = Fmt(L"Exportados %s resultados", Num(n).c_str()); OpenInExplorer(file); }
    else MessageBoxW(g_hWnd, L"No se pudo guardar el archivo.", L"Buscador", MB_ICONERROR);
}

static void ShowContextMenu(POINT pt) {
    if (ListView_GetSelectedCount(g_hList) == 0) return;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING | MF_DEFAULT, IDM_OPEN, L"Abrir\tEnter");
    AppendMenuW(m, MF_STRING, IDM_OPENLOC, L"Abrir ubicaci\u00f3n\tCtrl+Enter");
    AppendMenuW(m, MF_STRING, IDM_OPENWITH, L"Abrir con...");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_COPYPATH, L"Copiar ruta completa\tCtrl+C");
    AppendMenuW(m, MF_STRING, IDM_COPYNAME, L"Copiar nombre");
    AppendMenuW(m, MF_STRING, IDM_CONSOLE, L"Abrir consola aqu\u00ed");
    AppendMenuW(m, MF_STRING, IDM_PROPS, L"Propiedades\tAlt+Enter");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_SELALL, L"Seleccionar todo\tCtrl+A");
    AppendMenuW(m, MF_STRING, IDM_RECYCLE, L"Enviar a la papelera\tSupr");
    if (pt.x == -1 && pt.y == -1) {
        int i = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED);
        RECT r = {};
        ListView_GetItemRect(g_hList, std::max(0, i), &r, LVIR_LABEL);
        pt = { r.left + S(20), r.bottom };
        ClientToScreen(g_hList, &pt);
    }
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
}

static void Reindex() {
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    ShellExecuteW(nullptr, L"open", exe, nullptr, nullptr, SW_SHOWNORMAL);
    PostMessageW(g_hWnd, WM_CLOSE, 0, 0);
}

static void ShowHelp() {
    MessageBoxW(g_hWnd,
        L"C\u00d3MO BUSCAR\n\n"
        L"factura 2026\t\ttodas las palabras, en cualquier orden\n"
        L"!temp\t\t\tque NO contenga \u00abtemp\u00bb\n"
        L"\"mis fotos\"\t\tfrase con espacio\n"
        L"*.pdf    foto??.jpg\tcomodines (todo el nombre)\n"
        L"\\descargas\\ *.zip\tcon \\ busca en la ruta completa\n"
        L"ruta:proyectos\t\tpalabra en la ruta\n"
        L"ext:jpg;png;gif\t\textensiones\n"
        L"size:>100mb\t\ttama\u00f1o (kb, mb, gb)  \u00b7  size:1mb..10mb\n"
        L"dm:hoy  dm:ayer  dm:semana  dm:mes  dm:a\u00f1o\n"
        L"dm:2026-12   dm:2026-01-01..2026-03-31\n"
        L"tipo:carpeta   tipo:archivo\n\n"
        L"Ejemplo: ext:mp4 size:>1gb dm:a\u00f1o\n\n"
        L"TECLAS\n"
        L"Ctrl+F / F3 buscar  \u00b7  \u2193 / Enter ir a la lista  \u00b7  Esc borrar\n"
        L"Enter abrir  \u00b7  Ctrl+Enter abrir ubicaci\u00f3n  \u00b7  Ctrl+C copiar ruta\n"
        L"Alt+Enter propiedades  \u00b7  Supr papelera  \u00b7  Ctrl+S exportar  \u00b7  F5 reindexar\n\n"
        L"Clic en una columna para ordenar. \u00abBuscar dentro\u00bb busca el texto en los archivos de la lista.",
        L"Buscador \u2014 ayuda", MB_ICONINFORMATION);
}

// ---------------------------------------------------------------------
//  Línea de información (abajo)
// ---------------------------------------------------------------------
static void PaintInfo(HDC dc, int W, int H) {
    FillSolid(dc, { 0, 0, W, H }, K_BG);
    RECT card = { 0, 0, W, H };
    FillAlpha(dc, card, RGB(10, 12, 18), 230);
    Frame(dc, card, RGB(52, 60, 78));
    int i = ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED);
    if (i < 0) i = ListView_GetNextItem(g_hList, -1, LVNI_SELECTED);
    Id id;
    std::wstring l1, l2;
    COLORREF c1 = K_TEXT2;
    if (i >= 0 && ViewId((size_t)i, id)) {
        RLock l;
        const Rec& e = RecOf(id);
        if (e.flags & RF_VALID) {
            l1 = FullPathOf(id);
            c1 = K_TEXT;
            bool dir = (e.flags & RF_DIR) != 0;
            std::wstring at;
            if (e.attrs & FILE_ATTRIBUTE_HIDDEN) at += L"oculto ";
            if (e.attrs & FILE_ATTRIBUTE_SYSTEM) at += L"sistema ";
            if (e.attrs & FILE_ATTRIBUTE_READONLY) at += L"solo-lectura ";
            if (e.attrs & FILE_ATTRIBUTE_COMPRESSED) at += L"comprimido ";
            if (e.attrs & FILE_ATTRIBUTE_ENCRYPTED) at += L"cifrado ";
            if (e.attrs & FILE_ATTRIBUTE_REPARSE_POINT) at += L"enlace ";
            l2 = dir ? L"Carpeta" : FormatBytes((double)e.size) + L"  (" + Num(e.size) + L" bytes)";
            l2 += L"   \u00b7   modificado " + DateText(e.mtime);
            if (!at.empty()) l2 += L"   \u00b7   " + TrimSpaces(at);
            int n = ListView_GetSelectedCount(g_hList);
            if (n > 1) l2 += Fmt(L"   \u00b7   %d seleccionados", n);
        }
    }
    if (l1.empty()) {
        l1 = L"Escribe arriba para buscar al instante.  Ej:  *.pdf factura    ext:mp4 size:>1gb    dm:semana    \\descargas\\ *.zip";
        l2 = L"Pulsa \u00ab?\u00bb para ver toda la sintaxis. Doble clic abre, clic derecho para m\u00e1s opciones.";
    }
    int lh = FontH(dc, g_hFontBold);
    TextIn(dc, { S(12), S(5), W - S(12), S(5) + lh }, l1, c1, g_hFontBold, DT_PATH_ELLIPSIS);
    TextIn(dc, { S(12), S(7) + lh, W - S(12), H - S(4) }, l2, K_DIM, g_hFontSmall);
}
static LRESULT CALLBACK InfoProc(HWND h, UINT m, WPARAM wp, LPARAM lp) { return BufferedProc(h, m, wp, lp, PaintInfo); }

// ---------------------------------------------------------------------
//  Barra de estado
// ---------------------------------------------------------------------
static void UpdateStatus() {
    uint64_t files, dirs;
    int done;
    double secs;
    bool anyLive, anyMft;
    {
        RLock l;
        IndexTotals(files, dirs, done, secs, anyLive, anyMft);
    }
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    std::wstring mode = !g_elevated ? L"Modo normal (sin admin)" : anyMft ? (anyLive ? L"MFT \u00b7 en vivo" : L"MFT") : L"Escaneo";
    set(0, mode);
    set(1, done < (int)g_vols.size() ? Fmt(L"Indexando %d de %d discos...", done, (int)g_vols.size())
                                     : Num(files + dirs) + Fmt(L" objetos en %.1f s", secs));
    set(2, g_contentMode ? (g_contentRunning ? L"Buscando dentro..." : L"Dentro de archivos") : g_haveResult ? Num(ViewCount()) + L" resultados" : L"");
    set(3, g_msg.empty() ? (!g_elevated ? std::wstring(L"Abre como administrador para indexar en segundos y ver cambios en vivo") : std::wstring(L"Listo")) : g_msg);
    set(4, kCredit);
}

// ---------------------------------------------------------------------
//  Ventana
// ---------------------------------------------------------------------
static HWND MakeChild(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom, pad = S(10);
    int x = pad, y = pad;
    int sh = S(34), typeW = S(160), driveW = S(170), helpW = S(36);
    MoveWindow(g_hSearch, x, y, W - 2 * pad - typeW - driveW - helpW - 3 * S(8), sh, TRUE);
    MoveWindow(g_hType, W - pad - helpW - driveW - typeW - 2 * S(8), y + S(4), typeW, S(300), TRUE);
    MoveWindow(g_hDrive, W - pad - helpW - driveW - S(8), y + S(4), driveW, S(300), TRUE);
    MoveWindow(g_hHelp, W - pad - helpW, y + S(2), helpW, sh - S(4), TRUE);
    y += sh + S(8);
    int ch = S(26);
    MoveWindow(g_hCase, x, y, S(150), ch, TRUE);
    MoveWindow(g_hRegex, x + S(158), y, S(80), ch, TRUE);
    MoveWindow(g_hPath, x + S(246), y, S(160), ch, TRUE);
    MoveWindow(g_hHide, x + S(414), y, S(200), ch, TRUE);
    int rx = W - pad;
    MoveWindow(g_hExport, rx - S(100), y - S(1), S(100), ch + S(2), TRUE);
    rx -= S(100) + S(8);
    MoveWindow(g_hContentBtn, rx - S(120), y - S(1), S(120), ch + S(2), TRUE);
    rx -= S(120) + S(6);
    int cw = std::max(S(120), std::min(S(300), rx - (x + S(622))));
    MoveWindow(g_hContent, rx - cw, y, cw, ch, TRUE);
    ShowWindow(g_hHide, rx - cw > x + S(614) ? SW_SHOW : SW_HIDE);
    y += ch + S(8);
    int dashH = S(92);
    MoveWindow(g_hDash, pad, y, W - 2 * pad, dashH, TRUE);
    y += dashH + S(8);
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int stH = sr.bottom - sr.top, infoH = S(46);
    int listH = std::max(S(120), H - stH - pad - infoH - S(6) - y);
    MoveWindow(g_hList, pad, y, W - 2 * pad, listH, TRUE);
    MoveWindow(g_hInfo, pad, y + listH + S(6), W - 2 * pad, infoH, TRUE);
    int parts[5];
    parts[0] = S(170);
    parts[1] = parts[0] + S(230);
    parts[2] = parts[1] + S(170);
    parts[3] = std::max(parts[2] + S(100), W - S(240));
    parts[4] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, 5, (LPARAM)parts);
}

static void CreateControls() {
    g_hSearch = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_SEARCH, WS_EX_CLIENTEDGE);
    SendMessageW(g_hSearch, WM_SETFONT, (WPARAM)g_hFontSearch, TRUE);
    SendMessageW(g_hSearch, EM_SETCUEBANNER, TRUE, (LPARAM)L"\U0001F50D  Escribe para buscar...   (ej:  *.pdf factura   ext:mp4 size:>1gb   dm:semana)");
    g_hType = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_TYPE);
    for (const wchar_t* s : { L"Todo", L"Carpetas", L"Solo archivos", L"Documentos", L"Im\u00e1genes", L"V\u00eddeo", L"Audio", L"Comprimidos", L"Programas", L"C\u00f3digo" })
        SendMessageW(g_hType, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(g_hType, CB_SETCURSEL, 0, 0);
    g_hDrive = MakeChild(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, IDC_DRIVE);
    SendMessageW(g_hDrive, CB_ADDSTRING, 0, (LPARAM)L"Todos los discos");
    for (auto& v : g_vols) SendMessageW(g_hDrive, CB_ADDSTRING, 0, (LPARAM)(v->root + L"   (" + v->fs + L")").c_str());
    SendMessageW(g_hDrive, CB_SETCURSEL, 0, 0);
    g_hHelp = MakeChild(L"BUTTON", L"?", BS_PUSHBUTTON | WS_TABSTOP, IDC_HELPBTN);
    g_hCase = MakeChild(L"BUTTON", L"May\u00fasculas/min\u00fasculas", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CASE);
    g_hRegex = MakeChild(L"BUTTON", L"Regex", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_REGEX);
    g_hPath = MakeChild(L"BUTTON", L"Buscar en la ruta", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_PATH);
    g_hHide = MakeChild(L"BUTTON", L"Ocultar ocultos y de sistema", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_HIDE);
    g_hContent = MakeChild(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, IDC_CONTENT, WS_EX_CLIENTEDGE);
    SendMessageW(g_hContent, EM_SETCUEBANNER, TRUE, (LPARAM)L"texto DENTRO de los archivos...");
    g_hContentBtn = MakeChild(L"BUTTON", L"Buscar dentro", BS_PUSHBUTTON | WS_TABSTOP, IDC_CONTENTBTN);
    g_hExport = MakeChild(L"BUTTON", L"Exportar...", BS_PUSHBUTTON | WS_TABSTOP, IDC_EXPORT);

    g_hDash = CreateWindowExW(0, L"BuscadorDash", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_DASH, g_hInst, nullptr);

    g_hList = MakeChild(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LIST);
    ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    SHFILEINFOW sfi = {};
    g_sysImages = (HIMAGELIST)SHGetFileInfoW(L"x.txt", FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES);
    if (g_sysImages) ListView_SetImageList(g_hList, g_sysImages, LVSIL_SMALL);
    struct { const wchar_t* n; int w; int fmt; } cols[NCOLS] = {
        { L"Nombre", 320, LVCFMT_LEFT }, { L"Carpeta", 460, LVCFMT_LEFT }, { L"Tama\u00f1o", 90, LVCFMT_RIGHT },
        { L"Modificado", 130, LVCFMT_LEFT }, { L"Tipo", 70, LVCFMT_LEFT }, { L"Coincidencia (texto encontrado)", 0, LVCFMT_LEFT } };
    for (int i = 0; i < NCOLS; ++i) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lc.pszText = (LPWSTR)cols[i].n;
        lc.cx = cols[i].w ? S(cols[i].w) : 0;
        lc.fmt = cols[i].fmt;
        ListView_InsertColumn(g_hList, i, &lc);
    }
    SetListLogo(g_hList, K_PANEL, 0, 0);
    UpdateSortArrows();

    g_hInfo = CreateWindowExW(0, L"BuscadorInfo", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_INFO, g_hInst, nullptr);
    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}

static void OnColumnClick(int col) {
    if (col < 0 || col >= SK_COUNT) return;
    if (col == g_sortKey) g_asc = !g_asc;
    else { g_sortKey = col; g_asc = !(col == SK_SIZE || col == SK_DATE); }
    UpdateSortArrows();
    if (g_contentMode) {
        int key = g_sortKey;
        bool asc = g_asc;
        {
            RLock l;
            if (key == SK_PATH) for (auto& v : g_vols) if (v->done) EnsureDirPaths(*v);
            std::stable_sort(g_cres.begin(), g_cres.end(), [key, asc](const ContentHit& a, const ContentHit& b) {
                return asc ? LessBy(key, a.id, b.id) : LessBy(key, b.id, a.id);
            });
        }
        InvalidateRect(g_hList, nullptr, FALSE);
    } else {
        g_msg = g_sortKey == SK_NAME ? L"" : L"Ordenando...";
        UpdateStatus();
        DoSearch(false);
    }
    InvalidateRect(g_hDash, nullptr, FALSE);
}

static LRESULT OnNotify(NMHDR* nh) {
    if (nh->hwndFrom != g_hList) return 0;
    switch (nh->code) {
    case LVN_GETDISPINFOW: ListDispInfo((NMLVDISPINFOW*)nh); return 0;
    case NM_CUSTOMDRAW: return ListCustomDraw((NMLVCUSTOMDRAW*)nh);
    case LVN_COLUMNCLICK: OnColumnClick(((NMLISTVIEW*)nh)->iSubItem); return 0;
    case NM_DBLCLK: OpenSelected(false); return 0;
    case NM_RCLICK: { POINT pt; GetCursorPos(&pt); ShowContextMenu(pt); return 0; }
    case LVN_ITEMCHANGED: case LVN_ODSTATECHANGED: InvalidateRect(g_hInfo, nullptr, FALSE); return 0;
    case LVN_ODFINDITEMW: return -1;
    }
    return 0;
}

static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_SEARCH:
        if (code == EN_CHANGE) { KillTimer(g_hWnd, TIMER_SEARCH); SetTimer(g_hWnd, TIMER_SEARCH, 40, nullptr); }
        break;
    case IDC_TYPE: case IDC_DRIVE:
        if (code == CBN_SELCHANGE) DoSearch(false);
        break;
    case IDC_CASE: case IDC_REGEX: case IDC_PATH: case IDC_HIDE:
        if (code == BN_CLICKED) DoSearch(false);
        break;
    case IDC_HELPBTN: ShowHelp(); break;
    case IDC_CONTENTBTN: StartContent(); break;
    case IDC_EXPORT: Export(); break;
    case IDM_OPEN: OpenSelected(false); break;
    case IDM_OPENLOC: OpenSelected(true); break;
    case IDM_OPENWITH: {
        auto p = SelectedPaths(1);
        if (!p.empty()) ShellExecuteW(g_hWnd, L"openas", p[0].c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    }
    case IDM_COPYPATH: CopySelected(false); break;
    case IDM_COPYNAME: CopySelected(true); break;
    case IDM_CONSOLE: {
        auto ids = SelectedIds(1);
        if (ids.empty()) break;
        std::wstring dir;
        {
            RLock l;
            dir = (RecOf(ids[0]).flags & RF_DIR) ? FullPathOf(ids[0]) : FolderOf(ids[0]);
        }
        ShellExecuteW(g_hWnd, L"open", L"cmd.exe", nullptr, dir.c_str(), SW_SHOWNORMAL);
        break;
    }
    case IDM_PROPS: ShowProps(); break;
    case IDM_RECYCLE: RecycleSelected(); break;
    case IDM_SELALL: ListView_SetItemState(g_hList, -1, LVIS_SELECTED, LVIS_SELECTED); break;
    }
    UpdateStatus();
}

// Teclas antes de que lleguen a los controles
static bool PreTranslate(MSG& m) {
    if (m.message == WM_CHAR && (m.hwnd == g_hSearch || m.hwnd == g_hContent) && (m.wParam == VK_RETURN || m.wParam == VK_ESCAPE)) return true;
    if (m.message == WM_SYSKEYDOWN && m.wParam == VK_RETURN && m.hwnd == g_hList) { ShowProps(); return true; }
    if (m.message != WM_KEYDOWN) return false;
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    WPARAM k = m.wParam;
    if (k == VK_F3 || (ctrl && k == 'F')) { SetFocus(g_hSearch); SendMessageW(g_hSearch, EM_SETSEL, 0, -1); return true; }
    if (k == VK_F5) { Reindex(); return true; }
    if (ctrl && k == 'S') { Export(); return true; }
    if (m.hwnd == g_hSearch) {
        if (k == VK_DOWN || k == VK_RETURN) {
            SetFocus(g_hList);
            if (ListView_GetSelectedCount(g_hList) == 0 && ViewCount() > 0)
                ListView_SetItemState(g_hList, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            return true;
        }
        if (k == VK_ESCAPE) { SetWindowTextW(g_hSearch, L""); return true; }
        if (ctrl && k == 'A') { SendMessageW(g_hSearch, EM_SETSEL, 0, -1); return true; }
    }
    if (m.hwnd == g_hContent) {
        if (k == VK_RETURN) { StartContent(); return true; }
        if (ctrl && k == 'A') { SendMessageW(g_hContent, EM_SETSEL, 0, -1); return true; }
    }
    if (m.hwnd == g_hList) {
        if (k == VK_RETURN) { OpenSelected(ctrl); return true; }
        if (k == VK_DELETE) { RecycleSelected(); return true; }
        if (ctrl && k == 'C') { CopySelected(false); UpdateStatus(); return true; }
        if (ctrl && k == 'A') { ListView_SetItemState(g_hList, -1, LVIS_SELECTED, LVIS_SELECTED); return true; }
        if (k == VK_UP && ListView_GetNextItem(g_hList, -1, LVNI_FOCUSED) <= 0) { SetFocus(g_hSearch); return true; }
    }
    return false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        SetTimer(h, TIMER_UI, 1000, nullptr);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = S(980);
        mm->ptMinTrackSize.y = S(600);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_SEARCH) { KillTimer(h, TIMER_SEARCH); DoSearch(false); }
        else if (wp == TIMER_LIVE) { KillTimer(h, TIMER_LIVE); DoSearch(true); }
        else if (wp == TIMER_UI) {
            g_liveHist.pop_front();
            g_liveHist.push_back((double)g_liveChanges.exchange(0));
            InvalidateRect(g_hDash, nullptr, FALSE);
            UpdateStatus();
        }
        return 0;
    case WM_APP_INDEXED:
        DoSearch(true);
        InvalidateRect(g_hDash, nullptr, FALSE);
        InvalidateRect(g_hList, nullptr, FALSE);
        UpdateStatus();
        return 0;
    case WM_APP_RESULTS: OnResults((SearchResult*)lp); UpdateStatus(); return 0;
    case WM_APP_LIVE:
        if (!g_contentMode) SetTimer(h, TIMER_LIVE, 800, nullptr);   // agrupa los cambios
        return 0;
    case WM_APP_CONTENT: OnContentBatch((ContentBatch*)lp); UpdateStatus(); return 0;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
        return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY: return OnNotify((NMHDR*)lp);
    case WM_CONTEXTMENU:
        if ((HWND)wp == g_hList) { POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }; ShowContextMenu(pt); return 0; }
        break;
    case WM_COMMAND: OnCommand(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    HDC sdc = GetDC(nullptr);
    g_scale = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0;
    ReleaseDC(nullptr, sdc);
    g_elevated = IsElevated();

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
    lf.lfHeight = -S(17);
    g_hFontSearch = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.92);
    g_hFontSmall = CreateFontIndirectW(&lf);

    // Modo prueba sin ventana:  Buscador.exe /selftest informe.txt carpeta "consulta 1" "consulta 2" ...
    // Escribe: tiempo de indexado por disco, los archivos de "carpeta" según el índice
    // (para compararlos con el disco) y cuánto tarda cada búsqueda.
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc >= 4 && EqualsI(argv[1], L"/selftest")) {
            std::wstring rep;
            ULONGLONG t0 = GetTickCount64();
            EnumVolumes();
            std::vector<HANDLE> th;
            for (size_t i = 0; i < g_vols.size(); ++i) th.push_back(CreateThread(nullptr, 0, IndexThread, (void*)i, 0, nullptr));
            WaitForMultipleObjects((DWORD)th.size(), th.data(), TRUE, INFINITE);
            rep += Fmt(L"elevado=%d  total=%.2fs\r\n", g_elevated ? 1 : 0, (GetTickCount64() - t0) / 1000.0);
            for (auto& v : g_vols)
                rep += Fmt(L"%s %s modo=%s live=%d secs=%.2f files=%llu dirs=%llu recs=%llu nombres=%llu KB\r\n", v->root.c_str(), v->fs.c_str(), v->note.c_str(),
                           v->live ? 1 : 0, v->secs, (unsigned long long)v->files, (unsigned long long)v->dirs, (unsigned long long)v->recs.size(),
                           (unsigned long long)(v->names.size() * 2 / 1024));
            std::wstring folder = Lower(argv[3]);
            while (!folder.empty() && folder.back() == L'\\') folder.pop_back();
            rep += L"--- contenido de " + folder + L"\r\n";
            {
                RLock l;
                std::vector<std::wstring> lines;
                for (size_t vi = 0; vi < g_vols.size(); ++vi) {
                    Volume& v = *g_vols[vi];
                    EnsureDirPaths(v);
                    for (uint32_t r = 0; r < (uint32_t)v.recs.size(); ++r) {
                        const Rec& e = v.recs[r];
                        if ((e.flags & (RF_VALID | RF_NAMED)) != (RF_VALID | RF_NAMED) || r == v.rootRec) continue;
                        std::wstring p = FullPathOf(MakeId(vi, r));
                        std::wstring pl = Lower(p);
                        if (pl.size() > folder.size() && pl.compare(0, folder.size() + 1, folder + L"\\") == 0)
                            lines.push_back(p.substr(folder.size() + 1) + L"|" + ((e.flags & RF_DIR) ? L"D" : std::to_wstring(e.size)) + L"|" + DateText(e.mtime));
                    }
                }
                std::sort(lines.begin(), lines.end(), [](const std::wstring& a, const std::wstring& b) { return Lower(a) < Lower(b); });
                for (auto& s : lines) rep += s + L"\r\n";
            }
            for (int i = 4; i < argc; ++i) {
                Query q;
                q.text = argv[i];
                for (int pass = 0; pass < 2; ++pass) {   // la 1ª incluye ordenar el índice
                    SearchResult* r = RunSearch(q, g_searchSeq);
                    if (!r) continue;
                    rep += Fmt(L"--- [%s] pasada %d: %llu resultados en %.1f ms  %s\r\n", argv[i], pass + 1, (unsigned long long)r->ids.size(), r->ms, r->error.c_str());
                    if (pass == 1) {
                        RLock l;
                        for (size_t k = 0; k < r->ids.size() && k < 8; ++k) rep += L"    " + FullPathOf(r->ids[k]) + L"\r\n";
                    }
                    delete r;
                }
            }
            std::string u = "\xEF\xBB\xBF" + WToUtf8(rep);
            HANDLE f = CreateFileW(argv[2], GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
            DWORD w;
            if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
            ExitProcess(0);
        }
        if (argv) LocalFree(argv);
    }

    DarkInit();
    LoadWallpaper();
    g_qEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    CloseHandle(CreateThread(nullptr, 0, SearchThread, nullptr, 0, nullptr));

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"BuscadorMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW dc = {};
    dc.cbSize = sizeof(dc);
    dc.hInstance = hInst;
    dc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    dc.lpfnWndProc = DashProc;
    dc.lpszClassName = L"BuscadorDash";
    RegisterClassExW(&dc);
    dc.lpfnWndProc = InfoProc;
    dc.lpszClassName = L"BuscadorInfo";
    RegisterClassExW(&dc);

    // Los discos se conocen antes de crear la ventana (para la lista de discos);
    // la indexación empieza justo después de crearla.
    EnumVolumes();
    std::wstring title = L"Buscador \u2014 archivos al instante";
    if (g_elevated) title += L"  [Administrador]";
    title += std::wstring(L"   \u00B7   ") + kCredit;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1280), (int)(wa.right - wa.left)), ht = std::min(S(820), (int)(wa.bottom - wa.top));

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht,
                                nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    LaunchIndexing();   // un hilo por disco (avisan con WM_APP_INDEXED)
    DarkApply(hwnd);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    SetFocus(g_hSearch);
    UpdateStatus();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (PreTranslate(msg)) continue;
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    ExitProcess((UINT)msg.wParam);   // sin esperar a los hilos del diario USN
}
