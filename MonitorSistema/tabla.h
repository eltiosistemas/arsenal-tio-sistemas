// =====================================================================
//  tabla.h - Listas genéricas: columnas, filtro, orden y colores por celda
//  Cada pestaña llena un vector<Row> y la tabla se encarga del resto.
// =====================================================================
#pragma once
#include "comun.h"
#include "ui_oscuro.h"

struct ColDef {
    std::wstring name;
    int w = 100;
    int fmt = LVCFMT_LEFT;
    bool descFirst = false;     // números: mayor primero al ordenar
    COLORREF bar = 0;           // color de la barra bajo la celda (0 = sin barra)
};

struct Row {
    std::vector<std::wstring> t;      // texto por columna
    std::vector<double> n;            // clave numérica para ordenar (NAN = usar el texto)
    std::vector<COLORREF> fg;         // color del texto (CLR_DEF = normal)
    std::vector<float> bar;           // 0..1 = barra; negativo = sin barra
    COLORREF bk = CLR_NONE;           // fondo de la fila (CLR_NONE = transparente)
    bool bold = false;
    std::wstring key;                 // para conservar la selección al refrescar
    int order = 0;                    // orden natural
    std::wstring hay;                 // texto de búsqueda (minúsculas)
    // Datos para las acciones del menú contextual
    DWORD pid = 0;
    std::vector<DWORD> pids;
    std::wstring path, extra, hash;
};

// Constructor cómodo de filas
struct RowB {
    Row r;
    explicit RowB(int ncols) {
        r.t.resize(ncols);
        r.n.assign(ncols, NAN);
        r.fg.assign(ncols, CLR_DEF);
        r.bar.assign(ncols, -1.0f);
    }
    RowB& s(int c, const std::wstring& txt, COLORREF col = CLR_DEF) { r.t[c] = txt; r.fg[c] = col; return *this; }
    RowB& v(int c, const std::wstring& txt, double num, COLORREF col = CLR_DEF) { r.t[c] = txt; r.n[c] = num; r.fg[c] = col; return *this; }
    RowB& b(int c, double frac) { r.bar[c] = (float)std::max(0.0, std::min(1.0, frac)); return *this; }
};

struct Table {
    HWND lv = nullptr;
    std::vector<ColDef> cols;
    std::vector<Row> all, view;
    int sortCol = 0;
    bool asc = true;
    bool sortable = true;
    bool hasBars = false;
};

static Table g_tbl[NTABS];
static std::vector<std::wstring> g_terms;   // términos del cuadro "Buscar" (-texto excluye)

static void UpdateSortArrow(Table& t) {
    HWND hdr = ListView_GetHeader(t.lv);
    int n = Header_GetItemCount(hdr);
    for (int i = 0; i < n; ++i) {
        HDITEMW hi = {};
        hi.mask = HDI_FORMAT;
        Header_GetItem(hdr, i, &hi);
        hi.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
        if (t.sortable && i == t.sortCol) hi.fmt |= t.asc ? HDF_SORTUP : HDF_SORTDOWN;
        Header_SetItem(hdr, i, &hi);
    }
}

// Cambia las columnas de la lista (se reutilizan las que ya hay)
static void SetColumns(Table& t, const std::vector<ColDef>& cols, int sortCol = 0, bool asc = true) {
    HWND hdr = ListView_GetHeader(t.lv);
    int old = Header_GetItemCount(hdr);
    SendMessageW(t.lv, WM_SETREDRAW, FALSE, 0);
    for (int i = 0; i < (int)cols.size(); ++i) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        lc.pszText = (LPWSTR)cols[i].name.c_str();
        lc.cx = S(cols[i].w);
        lc.fmt = i == 0 ? LVCFMT_LEFT : cols[i].fmt;
        if (i < old) ListView_SetColumn(t.lv, i, &lc);
        else ListView_InsertColumn(t.lv, i, &lc);
    }
    for (int i = old - 1; i >= (int)cols.size(); --i) ListView_DeleteColumn(t.lv, i);
    std::vector<int> order(cols.size());
    for (int i = 0; i < (int)cols.size(); ++i) order[i] = i;
    ListView_SetColumnOrderArray(t.lv, (int)order.size(), order.data());
    t.cols = cols;
    t.hasBars = false;
    for (auto& c : cols) if (c.bar) t.hasBars = true;
    t.sortCol = sortCol;
    t.asc = asc;
    t.all.clear();
    t.view.clear();
    ListView_SetItemCountEx(t.lv, 0, 0);
    SendMessageW(t.lv, WM_SETREDRAW, TRUE, 0);
    UpdateSortArrow(t);
    InvalidateRect(t.lv, nullptr, TRUE);
}

static bool RowMatches(const Row& r) {
    for (const auto& term : g_terms) {
        if (term.size() > 1 && term[0] == L'-') {
            if (r.hay.find(term.substr(1)) != std::wstring::npos) return false;
        } else if (r.hay.find(term) == std::wstring::npos) return false;
    }
    return true;
}

static int SelectedIndex(const Table& t) {
    return t.lv ? ListView_GetNextItem(t.lv, -1, LVNI_SELECTED) : -1;
}

static const Row* SelectedRow(const Table& t) {
    int i = SelectedIndex(t);
    return (i >= 0 && i < (int)t.view.size()) ? &t.view[i] : nullptr;
}

static void ApplyView(Table& t) {
    if (!t.lv) return;
    std::wstring sel;
    if (const Row* r = SelectedRow(t)) sel = r->key;

    t.view.clear();
    t.view.reserve(t.all.size());
    for (const auto& r : t.all) if (RowMatches(r)) t.view.push_back(r);

    if (t.sortable && t.sortCol >= 0 && t.sortCol < (int)t.cols.size()) {
        const int c = t.sortCol;
        const bool asc = t.asc;
        std::stable_sort(t.view.begin(), t.view.end(), [c, asc](const Row& a, const Row& b) {
            int r = 0;
            double x = a.n[c], y = b.n[c];
            if (!std::isnan(x) && !std::isnan(y)) r = x < y ? -1 : (x > y ? 1 : 0);
            else if (!std::isnan(x)) r = 1;
            else if (!std::isnan(y)) r = -1;
            else r = lstrcmpiW(a.t[c].c_str(), b.t[c].c_str());
            if (r == 0) return a.order < b.order;
            return asc ? r < 0 : r > 0;
        });
    }

    ListView_SetItemCountEx(t.lv, (int)t.view.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    int want = -1;
    if (!sel.empty())
        for (int i = 0; i < (int)t.view.size(); ++i)
            if (t.view[i].key == sel) { want = i; break; }
    int cur = SelectedIndex(t);
    if (want != cur) {
        ListView_SetItemState(t.lv, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        if (want >= 0) ListView_SetItemState(t.lv, want, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    InvalidateRect(t.lv, nullptr, FALSE);
}

static void SetRows(Table& t, std::vector<Row>&& rows) {
    for (int i = 0; i < (int)rows.size(); ++i) {
        Row& r = rows[i];
        r.order = i;
        std::wstring h;
        for (auto& s : r.t) { h += s; h += L'|'; }
        h += r.path;
        r.hay = Lower(h);
        if (r.key.empty()) r.key = r.t.empty() ? L"" : r.t[0];
    }
    t.all = std::move(rows);
    ApplyView(t);
}

static void OnColumnClick(Table& t, int c) {
    if (!t.sortable || c < 0 || c >= (int)t.cols.size()) return;
    if (c == t.sortCol) t.asc = !t.asc;
    else { t.sortCol = c; t.asc = !t.cols[c].descFirst; }
    UpdateSortArrow(t);
    ApplyView(t);
}

static void TableDispInfo(Table& t, NMLVDISPINFOW* di) {
    int i = di->item.iItem, c = di->item.iSubItem;
    if ((di->item.mask & LVIF_TEXT) && i >= 0 && i < (int)t.view.size() && c >= 0 && c < (int)t.view[i].t.size())
        lstrcpynW(di->item.pszText, t.view[i].t[c].c_str(), di->item.cchTextMax);
}

static LRESULT TableCustomDraw(Table& t, NMLVCUSTOMDRAW* cd) {
    DWORD stage = cd->nmcd.dwDrawStage;
    if (stage == CDDS_PREPAINT) {
        DrawListLogo(cd->nmcd);
        return CDRF_NOTIFYITEMDRAW;
    }
    int i = (int)cd->nmcd.dwItemSpec;
    if (i < 0 || i >= (int)t.view.size()) return CDRF_DODEFAULT;
    const Row& r = t.view[i];
    COLORREF bk = r.bk != CLR_NONE ? r.bk : (g_logoBg ? CLR_NONE : K_PANEL);
    if (stage == CDDS_ITEMPREPAINT) {
        DrawRowBg(cd->nmcd);
        cd->clrTextBk = bk;
        if (r.bold) SelectObject(cd->nmcd.hdc, g_hFontBold);
        return CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT | (t.hasBars ? CDRF_NOTIFYPOSTPAINT : 0);
    }
    if (stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
        int c = cd->iSubItem;
        COLORREF fg = (c >= 0 && c < (int)r.fg.size()) ? r.fg[c] : CLR_DEF;
        cd->clrText = fg == CLR_DEF ? K_TEXT : fg;
        cd->clrTextBk = bk;
        SelectObject(cd->nmcd.hdc, r.bold ? g_hFontBold : g_hFont);
        return CDRF_NEWFONT;
    }
    if (stage == CDDS_ITEMPOSTPAINT && t.hasBars) {
        for (int c = 1; c < (int)t.cols.size() && c < (int)r.bar.size(); ++c) {
            if (!t.cols[c].bar || r.bar[c] < 0) continue;
            RECT rc;
            if (!ListView_GetSubItemRect(t.lv, i, c, LVIR_BOUNDS, &rc)) continue;
            int full = (rc.right - rc.left) - S(12);
            if (full < 4) continue;
            RECT track = { rc.left + S(6), rc.bottom - S(5), rc.left + S(6) + full, rc.bottom - S(2) };
            HBRUSH tb = CreateSolidBrush(RGB(38, 44, 56));
            FillRect(cd->nmcd.hdc, &track, tb);
            DeleteObject(tb);
            int w = (int)(full * r.bar[c]);
            if (r.bar[c] > 0 && w < S(2)) w = S(2);
            if (w > 0) {
                RECT fill = track;
                fill.right = fill.left + w;
                COLORREF col = t.cols[c].bar;
                if (col == 1) {   // 1 = color según el nivel (verde → rojo)
                    float f = r.bar[c];
                    col = f >= 0.9f ? K_RED : f >= 0.75f ? K_ORANGE : f >= 0.5f ? K_YELLOW : K_GREEN;
                }
                HBRUSH fb = CreateSolidBrush(col);
                FillRect(cd->nmcd.hdc, &fill, fb);
                DeleteObject(fb);
            }
        }
    }
    return CDRF_DODEFAULT;
}

static std::wstring RowText(const Row& r) {
    std::wstring s;
    for (size_t i = 0; i < r.t.size(); ++i) {
        if (i) s += L"\t";
        s += r.t[i];
    }
    return s;
}

// Tabla en texto con columnas alineadas (para el reporte .txt)
static std::wstring TableText(const Table& t, size_t maxRows = 100000) {
    if (t.cols.empty()) return L"";
    std::vector<size_t> w(t.cols.size());
    for (size_t c = 0; c < t.cols.size(); ++c) w[c] = t.cols[c].name.size();
    size_t n = std::min(maxRows, t.view.size());
    for (size_t i = 0; i < n; ++i)
        for (size_t c = 0; c < t.cols.size() && c < t.view[i].t.size(); ++c)
            w[c] = std::max(w[c], std::min<size_t>(70, t.view[i].t[c].size()));
    auto line = [&](const std::vector<std::wstring>& cells) {
        std::wstring s;
        for (size_t c = 0; c < t.cols.size(); ++c) {
            std::wstring v = c < cells.size() ? cells[c] : L"";
            if (v.size() > 70) v = v.substr(0, 67) + L"...";
            bool right = c > 0 && t.cols[c].fmt == LVCFMT_RIGHT;
            std::wstring pad(w[c] > v.size() ? w[c] - v.size() : 0, L' ');
            s += right ? pad + v : v + pad;
            if (c + 1 < t.cols.size()) s += L"  ";
        }
        while (!s.empty() && s.back() == L' ') s.pop_back();
        return s + L"\r\n";
    };
    std::vector<std::wstring> hdr;
    for (auto& c : t.cols) hdr.push_back(c.name);
    std::wstring out = line(hdr);
    size_t total = 0;
    for (auto x : w) total += x + 2;
    out += std::wstring(std::min<size_t>(total, 200), L'-') + L"\r\n";
    for (size_t i = 0; i < n; ++i) out += line(t.view[i].t);
    return out;
}
