// =====================================================================
//  EditorImagen - editor de imágenes con capas
//  Mover · Selección · Pincel · Borrador · Cubeta · Quitar fondo ·
//  Cuentagotas · Texto · Formas · Censurar · Mano · Ajustes de color.
//  Abrir / pegar / exportar PNG-JPG con marca de agua.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include <windowsx.h>
#include <shlwapi.h>
#include "ui_oscuro.h"
#include "imagen.h"

// ---------------------------------------------------------------------
//  Identificadores
// ---------------------------------------------------------------------
enum {
    IDC_NEW = 100, IDC_OPEN, IDC_PASTE, IDC_ADDIMG, IDC_UNDO, IDC_REDO, IDC_IMGMENU, IDC_LAYMENU, IDC_WM, IDC_EXPORT,
    IDC_CANVAS, IDC_ZOOMOUT, IDC_ZOOMLBL, IDC_ZOOMIN, IDC_FIT, IDC_100, IDC_PROPS, IDC_LAYERS,
    IDC_LOPA, IDC_LBLEND, IDC_LADD, IDC_LDUP, IDC_LDEL, IDC_LUP, IDC_LDOWN, IDC_LMERGE, IDC_STATUS,
    IDC_TOOL0 = 150,   // 150..161
    // propiedades
    P_INFO = 300, P_CENTER, P_FIT, P_FILL, P_LROT, P_LFLIPH, P_LFLIPV, P_LSCALE,
    P_CROP, P_COPY, P_CLEAR, P_FILLSEL, P_PIXSEL, P_BLURSEL, P_ALL, P_NONE,
    P_SIZE, P_HARD, P_OPA, P_COLOR, P_TOL, P_CONTIG, P_FEATHER, P_AUTOBG, P_TRIM,
    P_TEXT, P_FONT, P_TSIZE, P_BOLD, P_OUTLINE, P_SHADOW, P_BOX, P_ALIGN, P_NEWTEXT,
    P_SHAPE, P_SFILL, P_STROKE, P_CMODE, P_CSTR,
    P_PRESET, P_BRI, P_CON, P_SAT, P_WARM, P_SHARP, P_BLUR, P_VIG, P_APPLY, P_CANCEL,
    P_SW0 = 400,       // 400..411 muestras de color
    VAL_OFFSET = 1000,
    IDM_ROTR = 2000, IDM_ROTL, IDM_ROT180, IDM_FLIPH, IDM_FLIPV, IDM_RESIZE, IDM_CANVAS, IDM_CROPSEL, IDM_TRIM, IDM_COPYALL,
    IDM_LNEW, IDM_LDUP, IDM_LDEL, IDM_LMERGE, IDM_LFLAT, IDM_LFROMSEL
};
enum { T_MOVE, T_SELECT, T_BRUSH, T_ERASER, T_FILL, T_WAND, T_PICK, T_TEXT, T_SHAPE, T_CENSOR, T_HAND, T_ADJUST, T_COUNT };
static const wchar_t* kToolGlyph[T_COUNT] = { L"✥", L"⬚", L"🖌", L"🧽", L"💧", L"✨", L"🎯", L"T", L"⬛", L"▦", L"✋", L"🎚" };
static const wchar_t* kToolName[T_COUNT] = { L"Mover", L"Selec.", L"Pincel", L"Borrar", L"Cubeta", L"Fondo", L"Color", L"Texto", L"Formas", L"Censura", L"Mano", L"Ajustes" };
static const wchar_t* kToolTip[T_COUNT] = { L"Mover capas (V)", L"Selección rectangular (M)", L"Pincel (B)", L"Borrador (E)", L"Cubeta de relleno (G)", L"Quitar fondo (W)",
                                            L"Cuentagotas (I)", L"Texto (T)", L"Formas y flechas (U)", L"Censurar: pixelar / desenfocar (X)", L"Mano: mover la vista (H o Espacio)", L"Ajustes de color y filtros (A)" };
static const char kToolKey[T_COUNT] = { 'V', 'M', 'B', 'E', 'G', 'W', 'I', 'T', 'U', 'X', 'H', 'A' };
static const COLORREF kSwatch[12] = { RGB(255, 255, 255), RGB(0, 0, 0), RGB(128, 128, 128), RGB(255, 59, 48), RGB(255, 149, 0), RGB(255, 221, 0), RGB(52, 199, 89), RGB(90, 200, 250), RGB(0, 122, 255), RGB(175, 82, 222), RGB(255, 45, 85), RGB(190, 110, 255) };

// ---------------------------------------------------------------------
//  Estado
// ---------------------------------------------------------------------
static Doc g_doc;
static std::vector<Doc> g_undo, g_redo;
static int g_lastUndoKey = 0;
static ULONGLONG g_lastUndoT = 0;
static Px g_comp;
static Dib g_disp;
static RECT g_dirty = { 0, 0, 0, 0 };
static int g_cellUsed = -1;
static double g_zoom = 1, g_ox = 0, g_oy = 0;   // canvas (x,y) -> pantalla (g_ox + x*zoom, g_oy + y*zoom)
static int g_tool = T_MOVE;
static uint32_t g_color = 0xFFFFFFFF;
static std::wstring g_docPath, g_msg;
static bool g_dirtyDoc = false, g_syncing = false, g_space = false;
static ULONG_PTR g_gdipTok = 0;

struct ToolCfg {
    int size = 30, hard = 70, opa = 100, tol = 32, feather = 10, stroke = 8, shapeOpa = 100, censorMode = 0, censorStr = 24, shape = 4;
    bool contig = true, sfill = false;
} g_cfg;
// Operación en vivo (ajustes / escala de capa): se ve mientras mueves el deslizador
struct Live { int kind = 0, layer = -1; PxP base; int w = 0, h = 0, x = 0, y = 0; Adjust adj; int scale = 100; } g_live;

static HWND g_hNew, g_hOpen, g_hPaste, g_hAddImg, g_hUndo, g_hRedo, g_hImgMenu, g_hLayMenu, g_hWM, g_hExport;
static HWND g_hCanvas, g_hZoomOut, g_hZoomLbl, g_hZoomIn, g_hFit, g_h100, g_hProps, g_hLayers, g_hLOpa, g_hLBlend, g_hLAdd, g_hLDup, g_hLDel, g_hLUp, g_hLDown, g_hLMerge, g_hStatus;
static HWND g_hTools[T_COUNT], g_hTip;
static HFONT g_hFontTitle, g_hFontGlyph;
static RECT g_cTools, g_cCanvas, g_cProps, g_cLayers;
static int g_propScroll = 0, g_propTotal = 0;
static POINT g_mouseCv = { -1, -1 };

static void Changed(bool props = true);
static void SyncProps();
static void UpdateStatus();
static void UpdateTitle();
static void LayoutProps();
static void MarkAll();
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static HWND PC(int id) { return GetDlgItem(g_hProps, id); }
static bool HasDoc() { return g_doc.W > 0 && g_doc.H > 0; }
static Layer* Cur() { return g_doc.cur >= 0 && g_doc.cur < (int)g_doc.layers.size() ? &g_doc.layers[g_doc.cur] : nullptr; }

// ---------------------------------------------------------------------
//  Deshacer / rehacer y operaciones en vivo
// ---------------------------------------------------------------------
static void ResetLiveSliders();
static void CommitLive() {
    if (!g_live.kind) return;
    g_live = Live();
    ResetLiveSliders();
}
static void PushUndoRaw(int key = 0) {
    ULONGLONG now = GetTickCount64();
    if (key && key == g_lastUndoKey && now - g_lastUndoT < 1200) { g_lastUndoT = now; return; }
    g_undo.push_back(g_doc);
    if (g_undo.size() > 60) g_undo.erase(g_undo.begin());
    g_redo.clear();
    g_lastUndoKey = key;
    g_lastUndoT = now;
}
static void PushUndo(int key = 0) { CommitLive(); PushUndoRaw(key); }
static void Undo() {
    CommitLive();
    if (g_undo.empty()) return;
    g_redo.push_back(g_doc);
    g_doc = g_undo.back();
    g_undo.pop_back();
    g_lastUndoKey = 0;
    g_msg = L"Deshecho";
    MarkAll();
    Changed();
}
static void Redo() {
    CommitLive();
    if (g_redo.empty()) return;
    g_undo.push_back(g_doc);
    g_doc = g_redo.back();
    g_redo.pop_back();
    g_lastUndoKey = 0;
    g_msg = L"Rehecho";
    MarkAll();
    Changed();
}

// ---------------------------------------------------------------------
//  Composición en pantalla
// ---------------------------------------------------------------------
static void MarkAll() { g_dirty = { 0, 0, g_doc.W, g_doc.H }; }
static void MarkRect(RECT r) {
    if (g_dirty.right <= g_dirty.left) g_dirty = r;
    else UnionRect(&g_dirty, &g_dirty, &r);
}
static void MarkLayer(const Layer& l) { MarkRect({ l.x, l.y, l.x + l.w, l.y + l.h }); }
static int CellFor() { return std::max(1, (int)lround(9 / g_zoom)); }
static void UpdateComposite() {
    if (!HasDoc()) return;
    int cell = CellFor();
    if ((int)g_comp.size() != g_doc.W * g_doc.H || !g_disp.px || g_disp.w != g_doc.W || g_disp.h != g_doc.H) { MarkAll(); g_cellUsed = -1; }
    RECT all = { 0, 0, g_doc.W, g_doc.H };
    if (g_dirty.right > g_dirty.left) {
        Composite(g_doc, g_dirty, g_comp);
        ToDisplay(g_comp, g_doc.W, g_doc.H, cell != g_cellUsed ? all : g_dirty, cell, g_disp);
        g_dirty = { 0, 0, 0, 0 };
        g_cellUsed = cell;
    } else if (cell != g_cellUsed) {
        ToDisplay(g_comp, g_doc.W, g_doc.H, all, cell, g_disp);
        g_cellUsed = cell;
    }
}
static void RefreshCanvas() { InvalidateRect(g_hCanvas, nullptr, FALSE); }

// ---------------------------------------------------------------------
//  Dibujo común (igual que en el resto de herramientas)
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
static COLORREF Mix(COLORREF a, COLORREF b, int k) {
    return RGB((GetRValue(a) * (256 - k) + GetRValue(b) * k) >> 8, (GetGValue(a) * (256 - k) + GetGValue(b) * k) >> 8, (GetBValue(a) * (256 - k) + GetBValue(b) * k) >> 8);
}
static void Darken(HDC dc, const RECT& r, BYTE alpha) {
    static Dib black;
    if (!black.px) { black.Make(1, 1); black.Clear(0xFF000000); }
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, alpha, 0 };
    AlphaBlend(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, black.dc, 0, 0, 1, 1, bf);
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
static LRESULT TrackDraw(NMCUSTOMDRAW* cd) {
    if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (cd->dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
    HDC dc = cd->hdc;
    bool en = IsWindowEnabled(cd->hdr.hwndFrom) != FALSE;
    if (cd->dwItemSpec == TBCD_CHANNEL) {
        RECT r = cd->rc, full;
        GetClientRect(cd->hdr.hwndFrom, &full);
        FillRect(dc, &full, g_kBg);
        int cy = (r.top + r.bottom) / 2;
        RECT ch = { r.left, cy - S(2), r.right, cy + S(2) };
        FillR(dc, ch, K_BORDER);
        RECT th;
        SendMessageW(cd->hdr.hwndFrom, TBM_GETTHUMBRECT, 0, (LPARAM)&th);
        RECT fill = { r.left, cy - S(2), (th.left + th.right) / 2, cy + S(2) };
        FillR(dc, fill, en ? K_ACCENT : K_DIM);
        return CDRF_SKIPDEFAULT;
    }
    if (cd->dwItemSpec == TBCD_THUMB) {
        RECT r = cd->rc;
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, rr = S(7);
        HBRUSH b = CreateSolidBrush(en ? RGB(235, 225, 255) : K_DIM);
        HPEN p = CreatePen(PS_SOLID, 1, en ? K_ACCENT : K_BORDER);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
        Ellipse(dc, cx - rr, cy - rr, cx + rr, cy + rr);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        DeleteObject(p);
        return CDRF_SKIPDEFAULT;
    }
    return CDRF_SKIPDEFAULT;
}
static void DrawButton(DRAWITEMSTRUCT* d) {
    int id = (int)d->CtlID;
    bool en = !(d->itemState & ODS_DISABLED), down = (d->itemState & ODS_SELECTED) != 0;
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    FillRect(dc, &r, g_kBg);
    if (id >= P_SW0 && id < P_SW0 + 12) {
        COLORREF c = kSwatch[id - P_SW0];
        bool sel = (g_color & 0xFFFFFF) == ((uint32_t)GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c));
        int sz = std::min(r.right - r.left, r.bottom - r.top) - S(4);
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        HBRUSH b = CreateSolidBrush(c);
        HPEN p = CreatePen(PS_SOLID, sel ? S(3) : 1, sel ? K_ACCENT : K_BORDER);
        HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
        Ellipse(dc, cx - sz / 2, cy - sz / 2, cx + sz / 2, cy + sz / 2);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(b);
        DeleteObject(p);
        return;
    }
    if (id >= IDC_TOOL0 && id < IDC_TOOL0 + T_COUNT) {
        int t = id - IDC_TOOL0;
        bool sel = t == g_tool;
        RECT rr = r;
        InflateRect(&rr, -S(2), -S(2));
        RoundBox(dc, rr, sel ? RGB(95, 55, 150) : down ? RGB(48, 54, 70) : RGB(30, 34, 44), sel ? K_ACCENT : RGB(30, 34, 44), S(10));
        RECT g = { rr.left, rr.top + S(3), rr.right, rr.bottom - S(14) };
        Txt(dc, kToolGlyph[t], g, sel ? RGB(255, 255, 255) : K_TEXT, g_hFontGlyph, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT l = { rr.left, rr.bottom - S(16), rr.right, rr.bottom - S(2) };
        Txt(dc, kToolName[t], l, sel ? RGB(235, 225, 255) : K_DIM, g_hFontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    COLORREF bg = RGB(38, 43, 56);
    if (id == IDC_EXPORT) bg = RGB(120, 60, 190);
    else if (id == P_APPLY) bg = RGB(40, 120, 80);
    else if (id == P_AUTOBG) bg = RGB(95, 55, 150);
    else if (id == IDC_LDEL || id == P_CLEAR) bg = RGB(110, 35, 45);
    if (!en) bg = RGB(28, 31, 40);
    if (down) bg = Mix(bg, RGB(255, 255, 255), 30);
    RoundBox(dc, r, bg, (d->itemState & ODS_FOCUS) ? K_ACCENT : bg, S(9));
    wchar_t t[128];
    GetWindowTextW(d->hwndItem, t, 128);
    if (id == P_COLOR) {   // botón de color con muestra del color actual
        RECT sw = { r.left + S(8), r.top + S(6), r.left + S(8) + (r.bottom - r.top - S(12)), r.bottom - S(6) };
        RoundBox(dc, sw, RGB(R_(g_color), G_(g_color), B_(g_color)), K_BORDER, S(5));
        RECT tr = r;
        tr.left = sw.right + S(6);
        Txt(dc, t, tr, en ? K_TEXT : K_DIM, g_hFont, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    Txt(dc, t, r, en ? K_TEXT : K_DIM, id == IDC_EXPORT || id == P_APPLY ? g_hFontBold : g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// ---------------------------------------------------------------------
//  Documento
// ---------------------------------------------------------------------
static void ZoomFit() {
    if (!HasDoc()) return;
    RECT rc;
    GetClientRect(g_hCanvas, &rc);
    double z = std::min((rc.right - S(40)) / (double)g_doc.W, (rc.bottom - S(40)) / (double)g_doc.H);
    g_zoom = std::max(0.01, std::min(z, 1.0 * std::max(1.0, std::min(8.0, z))));
    if (z > 1) g_zoom = std::min(z, 4.0);
    g_ox = (rc.right - g_doc.W * g_zoom) / 2;
    g_oy = (rc.bottom - g_doc.H * g_zoom) / 2;
    RefreshCanvas();
    UpdateStatus();
}
static void SetZoom(double z, int sx, int sy) {
    if (!HasDoc()) return;
    z = std::max(0.02, std::min(32.0, z));
    double cx = (sx - g_ox) / g_zoom, cy = (sy - g_oy) / g_zoom;
    g_zoom = z;
    g_ox = sx - cx * z;
    g_oy = sy - cy * z;
    RefreshCanvas();
    UpdateStatus();
}
static void SetDoc(Doc d, const std::wstring& path) {
    CommitLive();
    g_doc = std::move(d);
    g_undo.clear();
    g_redo.clear();
    g_docPath = path;
    g_dirtyDoc = false;
    g_comp.clear();
    MarkAll();
    ZoomFit();
    Changed();
    g_dirtyDoc = false;
    UpdateTitle();
}
static void UpdateTitle() {
    std::wstring name = !HasDoc() ? L"sin imagen" : g_docPath.empty() ? L"Imagen sin título" : FileNameOf(g_docPath);
    if (HasDoc()) name += Fmt(L"  (%d × %d)", g_doc.W, g_doc.H);
    SetWindowTextW(g_hWnd, (L"Editor de imágenes \u2014 " + name + (g_dirtyDoc ? L" *" : L"") + L"   \u00b7   " + kCredit).c_str());
}
static bool AskSaveChanges();
static void OpenImageFile(const std::wstring& path) {
    Px p;
    int w = 0, h = 0;
    if (!LoadImagePx(path, p, w, h)) { MessageBoxW(g_hWnd, (L"No se pudo abrir la imagen:\n" + path + L"\n\n(WebP y HEIC necesitan sus extensiones de la Microsoft Store)").c_str(), L"Editor de imágenes", MB_ICONWARNING); return; }
    Doc d;
    d.W = w;
    d.H = h;
    Layer l = NewLayer(FileNameOf(path), w, h);
    l.px = std::make_shared<Px>(std::move(p));
    d.layers.push_back(l);
    d.cur = 0;
    SetDoc(std::move(d), path);
    g_msg = Fmt(L"Abierta: %s  (%d × %d)", FileNameOf(path).c_str(), w, h);
    UpdateStatus();
}
// Añade una imagen como capa nueva (encajada si es más grande que el lienzo)
static void AddImageLayer(Px p, int w, int h, const std::wstring& name) {
    if (!HasDoc()) {
        Doc d;
        d.W = w; d.H = h;
        Layer l = NewLayer(name, w, h);
        l.px = std::make_shared<Px>(std::move(p));
        d.layers.push_back(l);
        d.cur = 0;
        SetDoc(std::move(d), L"");
        g_msg = Fmt(L"Imagen nueva desde «%s» (%d × %d)", name.c_str(), w, h);
        UpdateStatus();
        return;
    }
    PushUndo();
    Layer l = NewLayer(name, w, h);
    l.px = std::make_shared<Px>(std::move(p));
    double sc = std::min(1.0, std::min(g_doc.W * 0.9 / w, g_doc.H * 0.9 / h));
    if (sc < 1) {
        int nw = std::max(1, (int)(w * sc)), nh = std::max(1, (int)(h * sc));
        l.px = ResizePx(*l.px, w, h, nw, nh);
        l.w = nw; l.h = nh;
    }
    l.x = (g_doc.W - l.w) / 2;
    l.y = (g_doc.H - l.h) / 2;
    g_doc.layers.insert(g_doc.layers.begin() + g_doc.cur + 1, l);
    ++g_doc.cur;
    MarkLayer(l);
    g_msg = L"Capa añadida: " + name + (sc < 1 ? Fmt(L"  (reducida al %d%% para que quepa)", (int)(sc * 100)) : L"");
    Changed();
}
static void PasteImage() {
    Px p;
    int w = 0, h = 0;
    if (!ClipboardImage(g_hWnd, p, w, h)) { g_msg = L"No hay ninguna imagen en el portapapeles (copia una o haz una captura con Win+Mayús+S)"; UpdateStatus(); return; }
    AddImageLayer(std::move(p), w, h, L"Pegado");
}
static std::vector<std::wstring> OpenDialog(bool multi, const wchar_t* title) {
    std::vector<wchar_t> buf(32 * 1024, 0);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Imágenes\0*.png;*.jpg;*.jpeg;*.jfif;*.bmp;*.gif;*.tif;*.tiff;*.ico;*.webp;*.heic;*.dds\0Todos\0*.*\0";
    of.lpstrFile = buf.data();
    of.nMaxFile = (DWORD)buf.size();
    of.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | (multi ? OFN_ALLOWMULTISELECT : 0);
    of.lpstrTitle = title;
    std::vector<std::wstring> files;
    if (!GetOpenFileNameW(&of)) return files;
    std::wstring first = buf.data();
    const wchar_t* p = buf.data() + first.size() + 1;
    if (!*p) files.push_back(first);
    else for (; *p; p += wcslen(p) + 1) files.push_back(first + L"\\" + p);
    return files;
}
static void AddImageFiles(const std::vector<std::wstring>& files) {
    for (auto& f : files) {
        Px p;
        int w, h;
        if (LoadImagePx(f, p, w, h)) AddImageLayer(std::move(p), w, h, FileNameOf(f));
        else { g_msg = L"No se pudo abrir " + FileNameOf(f); UpdateStatus(); }
    }
}
static Px FlattenForExport(bool watermark) {
    UpdateComposite();
    RECT all = { 0, 0, g_doc.W, g_doc.H };
    Px out;
    Composite(g_doc, all, out);
    if (watermark) WatermarkPx(out, g_doc.W, g_doc.H);
    return out;
}
static bool ExportImage() {
    if (!HasDoc()) return false;
    CommitLive();
    PWSTR pp = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pp)) && pp) dir = pp;
    if (pp) CoTaskMemFree(pp);
    if (dir.empty()) dir = ExpandEnv(L"%USERPROFILE%\\Pictures");
    dir += L"\\EditorImagen";
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    std::wstring base = g_docPath.empty() ? L"Imagen" : FileNameOf(g_docPath).substr(0, FileNameOf(g_docPath).rfind(L'.'));
    std::wstring def = dir + L"\\" + base + L"_" + NowStamp() + L".png";
    wchar_t buf[MAX_PATH * 2];
    wcsncpy(buf, def.c_str(), MAX_PATH * 2 - 1);
    buf[MAX_PATH * 2 - 1] = 0;
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"PNG (con transparencia)\0*.png\0JPG (más ligero)\0*.jpg\0BMP\0*.bmp\0GIF\0*.gif\0TIFF\0*.tif\0";
    of.lpstrFile = buf;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrDefExt = L"png";
    of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    of.lpstrTitle = L"Exportar imagen";
    if (!GetSaveFileNameW(&of)) return false;
    std::wstring path = buf;
    static const wchar_t* exts[] = { L".png", L".jpg", L".bmp", L".gif", L".tif" };
    if (path.find_last_of(L'.') == std::wstring::npos || path.find_last_of(L'.') < path.find_last_of(L'\\')) path += exts[std::max(0, (int)of.nFilterIndex - 1) % 5];
    bool ok = SaveImagePx(path, FlattenForExport(Checked(g_hWM)), g_doc.W, g_doc.H, 92);
    WIN32_FILE_ATTRIBUTE_DATA fa = {};
    double size = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa) ? (double)(((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) : 0;
    if (ok) { g_msg = L"✔ Exportada: " + path + L"  (" + FormatBytes(size) + L")"; g_dirtyDoc = false; UpdateTitle(); }
    else MessageBoxW(g_hWnd, L"No se pudo guardar la imagen.", L"Exportar", MB_ICONWARNING);
    UpdateStatus();
    return ok;
}
static bool AskSaveChanges() {
    if (!g_dirtyDoc || !HasDoc()) return true;
    int r = MessageBoxW(g_hWnd, L"La imagen tiene cambios sin exportar.\n¿Exportarla antes?", L"Editor de imágenes", MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return false;
    if (r == IDYES) return ExportImage();
    return true;
}

// ---------------------------------------------------------------------
//  Diálogo de tamaño (imagen nueva / cambiar tamaño / tamaño del lienzo)
// ---------------------------------------------------------------------
struct AskState { int mode, w, h, bg; bool ok, keep, busy; double ratio; HWND dlg, ew, eh, keepc, combo, bgc; };
static AskState g_ask;
static const struct { const wchar_t* n; int w, h; } kNewPresets[] = {
    { L"Personalizado", 0, 0 }, { L"TikTok / Reels / historia  (1080×1920)", 1080, 1920 }, { L"Post cuadrado  (1080×1080)", 1080, 1080 },
    { L"Post vertical 4:5  (1080×1350)", 1080, 1350 }, { L"Miniatura de YouTube  (1280×720)", 1280, 720 }, { L"Full HD 16:9  (1920×1080)", 1920, 1080 },
    { L"Foto de perfil  (800×800)", 800, 800 }, { L"A4 a 150 ppp  (1240×1754)", 1240, 1754 },
};
static int EditInt(HWND e) { wchar_t b[32]; GetWindowTextW(e, b, 32); return _wtoi(b); }
static LRESULT CALLBACK AskProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: { RECT rc; GetClientRect(h, &rc); FillRect((HDC)wp, &rc, g_kBg); return 1; }
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (g_ask.busy) return 0;
        g_ask.busy = true;
        if ((id == 11 || id == 12) && code == EN_CHANGE && Checked(g_ask.keepc) && g_ask.ratio > 0) {
            if (id == 11) SetWindowTextW(g_ask.eh, std::to_wstring(std::max(1, (int)lround(EditInt(g_ask.ew) / g_ask.ratio))).c_str());
            else SetWindowTextW(g_ask.ew, std::to_wstring(std::max(1, (int)lround(EditInt(g_ask.eh) * g_ask.ratio))).c_str());
        }
        if (id == 14 && code == CBN_SELCHANGE) {
            int i = (int)SendMessageW(g_ask.combo, CB_GETCURSEL, 0, 0);
            if (i > 0) { SetWindowTextW(g_ask.ew, std::to_wstring(kNewPresets[i].w).c_str()); SetWindowTextW(g_ask.eh, std::to_wstring(kNewPresets[i].h).c_str()); }
        }
        g_ask.busy = false;
        if (id == IDOK && code == BN_CLICKED) {
            int w = EditInt(g_ask.ew), hh = EditInt(g_ask.eh);
            if (w < 1 || hh < 1 || w > 16000 || hh > 16000) { MessageBoxW(h, L"El tamaño debe estar entre 1 y 16000 píxeles.", L"Tamaño", MB_ICONINFORMATION); return 0; }
            g_ask.w = w; g_ask.h = hh; g_ask.ok = true;
            if (g_ask.bgc) g_ask.bg = (int)SendMessageW(g_ask.bgc, CB_GETCURSEL, 0, 0);
            DestroyWindow(h);
        } else if (id == IDCANCEL) DestroyWindow(h);
        return 0;
    }
    case WM_DRAWITEM: DrawButton((DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(m, wp, lp);
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: g_ask.dlg = nullptr; return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
// mode 0 = nueva, 1 = cambiar tamaño, 2 = lienzo
static bool AskSize(int mode, int& w, int& h, int& bg) {
    const wchar_t* title = mode == 0 ? L"Imagen nueva" : mode == 1 ? L"Cambiar el tamaño de la imagen" : L"Tamaño del lienzo";
    int W = S(440), H = mode == 0 ? S(290) : S(220);
    RECT mr;
    GetWindowRect(g_hWnd, &mr);
    g_ask = {};
    g_ask.mode = mode;
    g_ask.ratio = h > 0 ? (double)w / h : 0;
    g_ask.dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"EIAsk", title, WS_POPUP | WS_CAPTION | WS_SYSMENU, (mr.left + mr.right - W) / 2, (mr.top + mr.bottom - H) / 2, W, H, g_hWnd, nullptr, g_hInst, nullptr);
    RECT cr;
    GetClientRect(g_ask.dlg, &cr);
    int p = S(16), y = p, lw = S(110);
    auto mk = [&](const wchar_t* cls, const wchar_t* t, DWORD style, int id, int x, int yy, int cw, int ch, DWORD ex = 0) {
        HWND c = CreateWindowExW(ex, cls, t, WS_CHILD | WS_VISIBLE | style, x, yy, cw, ch, g_ask.dlg, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        SendMessageW(c, WM_SETFONT, (WPARAM)g_hFont, TRUE);
        return c;
    };
    if (mode == 0) {
        mk(L"STATIC", L"Plantilla", SS_LEFT | SS_CENTERIMAGE, 0, p, y, lw, S(28));
        g_ask.combo = mk(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 14, p + lw, y, cr.right - 2 * p - lw, S(300));
        for (auto& np : kNewPresets) SendMessageW(g_ask.combo, CB_ADDSTRING, 0, (LPARAM)np.n);
        SendMessageW(g_ask.combo, CB_SETCURSEL, 1, 0);
        y += S(38);
    }
    mk(L"STATIC", L"Ancho (px)", SS_LEFT | SS_CENTERIMAGE, 0, p, y, lw, S(28));
    g_ask.ew = mk(L"EDIT", std::to_wstring(w).c_str(), ES_NUMBER | WS_TABSTOP, 11, p + lw, y, S(110), S(28), WS_EX_CLIENTEDGE);
    y += S(36);
    mk(L"STATIC", L"Alto (px)", SS_LEFT | SS_CENTERIMAGE, 0, p, y, lw, S(28));
    g_ask.eh = mk(L"EDIT", std::to_wstring(h).c_str(), ES_NUMBER | WS_TABSTOP, 12, p + lw, y, S(110), S(28), WS_EX_CLIENTEDGE);
    g_ask.keepc = mk(L"BUTTON", L"Mantener proporción", BS_AUTOCHECKBOX | WS_TABSTOP, 13, p + lw + S(124), y - S(18), S(170), S(28));
    SendMessageW(g_ask.keepc, BM_SETCHECK, mode == 1 ? BST_CHECKED : BST_UNCHECKED, 0);
    if (mode == 0) ShowWindow(g_ask.keepc, SW_HIDE);
    y += S(38);
    if (mode == 0) {
        mk(L"STATIC", L"Fondo", SS_LEFT | SS_CENTERIMAGE, 0, p, y, lw, S(28));
        g_ask.bgc = mk(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP, 15, p + lw, y, S(200), S(200));
        for (auto* s : { L"Blanco", L"Negro", L"Transparente" }) SendMessageW(g_ask.bgc, CB_ADDSTRING, 0, (LPARAM)s);
        SendMessageW(g_ask.bgc, CB_SETCURSEL, 0, 0);
    } else if (mode == 2) mk(L"STATIC", L"El contenido queda centrado.", SS_LEFT, 0, p, y - S(6), S(300), S(20));
    int by = cr.bottom - p - S(34);
    mk(L"BUTTON", L"Aceptar", BS_OWNERDRAW | WS_TABSTOP, IDOK, cr.right - p - S(220), by, S(104), S(34));
    mk(L"BUTTON", L"Cancelar", BS_OWNERDRAW | WS_TABSTOP, IDCANCEL, cr.right - p - S(108), by, S(108), S(34));
    DarkApply(g_ask.dlg);
    EnableWindow(g_hWnd, FALSE);
    ShowWindow(g_ask.dlg, SW_SHOW);
    SetFocus(g_ask.ew);
    SendMessageW(g_ask.ew, EM_SETSEL, 0, -1);
    MSG msg;
    while (g_ask.dlg && GetMessageW(&msg, nullptr, 0, 0) > 0)
        if (!IsDialogMessageW(g_ask.dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    EnableWindow(g_hWnd, TRUE);
    SetForegroundWindow(g_hWnd);
    if (g_ask.ok) { w = g_ask.w; h = g_ask.h; bg = g_ask.bg; }
    return g_ask.ok;
}
static void NewImage() {
    if (!AskSaveChanges()) return;
    int w = 1080, h = 1920, bg = 0;
    if (!AskSize(0, w, h, bg)) return;
    Doc d;
    d.W = w; d.H = h;
    d.layers.push_back(NewLayer(L"Fondo", w, h, bg == 0 ? 0xFFFFFFFF : bg == 1 ? 0xFF000000 : 0));
    d.cur = 0;
    SetDoc(std::move(d), L"");
    g_msg = Fmt(L"Imagen nueva de %d × %d", w, h);
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  Operaciones de imagen y de capa
// ---------------------------------------------------------------------
static void RotateImage(int deg) {
    if (!HasDoc()) return;
    PushUndo();
    int W = g_doc.W, H = g_doc.H;
    for (auto& l : g_doc.layers) {
        l.px = RotatePx(*l.px, l.w, l.h, deg);
        int nx, ny;
        if (deg == 90) { nx = H - (l.y + l.h); ny = l.x; }
        else if (deg == 270) { nx = l.y; ny = W - (l.x + l.w); }
        else { nx = W - (l.x + l.w); ny = H - (l.y + l.h); }
        if (deg != 180) std::swap(l.w, l.h);
        l.x = nx; l.y = ny;
        if (l.kind == LK_TEXT && deg != 0) l.kind = LK_IMAGE;   // el texto girado pasa a ser imagen
    }
    if (deg != 180) std::swap(g_doc.W, g_doc.H);
    g_doc.hasSel = false;
    MarkAll();
    ZoomFit();
    g_msg = Fmt(L"Imagen girada %d°", deg);
    Changed();
}
static void FlipImage(bool horiz) {
    if (!HasDoc()) return;
    PushUndo();
    for (auto& l : g_doc.layers) {
        Detach(l);
        FlipPx(*l.px, l.w, l.h, horiz);
        if (horiz) l.x = g_doc.W - (l.x + l.w); else l.y = g_doc.H - (l.y + l.h);
        if (l.kind == LK_TEXT) l.kind = LK_IMAGE;
    }
    MarkAll();
    g_msg = horiz ? L"Volteada en horizontal" : L"Volteada en vertical";
    Changed();
}
static void ResizeImage() {
    if (!HasDoc()) return;
    int w = g_doc.W, h = g_doc.H, bg = 0;
    if (!AskSize(1, w, h, bg) || (w == g_doc.W && h == g_doc.H)) return;
    PushUndo();
    double sx = (double)w / g_doc.W, sy = (double)h / g_doc.H;
    for (auto& l : g_doc.layers) {
        int nw = std::max(1, (int)lround(l.w * sx)), nh = std::max(1, (int)lround(l.h * sy));
        if (l.kind == LK_TEXT) { l.tp.size = (float)(l.tp.size * std::min(sx, sy)); double cx = (l.x + l.w / 2.0) * sx, cy = (l.y + l.h / 2.0) * sy; RenderText(l, false); l.x = (int)lround(cx - l.w / 2.0); l.y = (int)lround(cy - l.h / 2.0); continue; }
        l.px = ResizePx(*l.px, l.w, l.h, nw, nh);
        l.x = (int)lround(l.x * sx); l.y = (int)lround(l.y * sy);
        l.w = nw; l.h = nh;
    }
    g_doc.W = w; g_doc.H = h;
    g_doc.hasSel = false;
    MarkAll();
    ZoomFit();
    g_msg = Fmt(L"Nuevo tamaño: %d × %d", w, h);
    Changed();
}
static void CanvasSize() {
    if (!HasDoc()) return;
    int w = g_doc.W, h = g_doc.H, bg = 0;
    if (!AskSize(2, w, h, bg) || (w == g_doc.W && h == g_doc.H)) return;
    PushUndo();
    int dx = (w - g_doc.W) / 2, dy = (h - g_doc.H) / 2;
    for (auto& l : g_doc.layers) { l.x += dx; l.y += dy; }
    g_doc.W = w; g_doc.H = h;
    g_doc.hasSel = false;
    MarkAll();
    ZoomFit();
    g_msg = Fmt(L"Lienzo: %d × %d", w, h);
    Changed();
}
static void CropTo(RECT r) {
    r.left = std::max(0L, r.left); r.top = std::max(0L, r.top);
    r.right = std::min((LONG)g_doc.W, r.right); r.bottom = std::min((LONG)g_doc.H, r.bottom);
    if (r.right - r.left < 1 || r.bottom - r.top < 1) return;
    PushUndo();
    for (auto& l : g_doc.layers) { l.x -= r.left; l.y -= r.top; }
    g_doc.W = r.right - r.left;
    g_doc.H = r.bottom - r.top;
    g_doc.hasSel = false;
    MarkAll();
    ZoomFit();
    g_msg = Fmt(L"Recortada a %d × %d", g_doc.W, g_doc.H);
    Changed();
}
static void TrimTransparent() {
    if (!HasDoc()) return;
    RECT all = { 0, 0, g_doc.W, g_doc.H };
    Px c;
    Composite(g_doc, all, c);
    CropTo(OpaqueBounds(c, g_doc.W, g_doc.H));
}
// La capa actual cubre todo el lienzo (para pintar fuera de sus bordes)
static void EnsureCover(Layer& l) {
    int x0 = std::min(l.x, 0), y0 = std::min(l.y, 0), x1 = std::max(l.x + l.w, g_doc.W), y1 = std::max(l.y + l.h, g_doc.H);
    if (x0 == l.x && y0 == l.y && x1 == l.x + l.w && y1 == l.y + l.h) { Detach(l); return; }
    auto np = std::make_shared<Px>((size_t)(x1 - x0) * (y1 - y0), 0);
    for (int y = 0; y < l.h; ++y) memcpy(np->data() + (size_t)(y + l.y - y0) * (x1 - x0) + (l.x - x0), l.px->data() + (size_t)y * l.w, (size_t)l.w * 4);
    l.px = np;
    l.x = x0; l.y = y0; l.w = x1 - x0; l.h = y1 - y0;
}
static Layer* RasterLayer(bool createIfText) {
    Layer* l = Cur();
    if (!l) return nullptr;
    if (l->kind == LK_TEXT) {
        if (!createIfText) { g_msg = L"Elige una capa de imagen (esta es de texto)"; UpdateStatus(); return nullptr; }
        Layer n = NewLayer(L"Capa", g_doc.W, g_doc.H);
        g_doc.layers.insert(g_doc.layers.begin() + g_doc.cur + 1, n);
        ++g_doc.cur;
        l = Cur();
    }
    return l;
}
static void LayerNew() {
    if (!HasDoc()) return;
    PushUndo();
    Layer n = NewLayer(Fmt(L"Capa %d", (int)g_doc.layers.size() + 1), g_doc.W, g_doc.H);
    g_doc.layers.insert(g_doc.layers.begin() + g_doc.cur + 1, n);
    ++g_doc.cur;
    g_msg = L"Capa vacía añadida";
    Changed();
}
static void LayerDup() {
    Layer* l = Cur();
    if (!l) return;
    PushUndo();
    Layer c = *l;
    c.name += L" (copia)";
    if (c.kind == LK_TEXT) c.name = l->name;
    c.x += std::max(10, g_doc.W / 50);
    c.y += std::max(10, g_doc.H / 50);
    g_doc.layers.insert(g_doc.layers.begin() + g_doc.cur + 1, c);
    ++g_doc.cur;
    MarkLayer(c);
    g_msg = L"Capa duplicada";
    Changed();
}
static void LayerDel() {
    Layer* l = Cur();
    if (!l) return;
    if (g_doc.layers.size() == 1) { g_msg = L"Es la única capa: no se puede quitar"; UpdateStatus(); return; }
    PushUndo();
    MarkLayer(*l);
    g_doc.layers.erase(g_doc.layers.begin() + g_doc.cur);
    g_doc.cur = std::min(g_doc.cur, (int)g_doc.layers.size() - 1);
    g_msg = L"Capa eliminada (Ctrl+Z para deshacer)";
    Changed();
}
static void LayerMove(int dir) {
    int i = g_doc.cur, j = i + dir;
    if (i < 0 || j < 0 || j >= (int)g_doc.layers.size()) return;
    PushUndo();
    std::swap(g_doc.layers[i], g_doc.layers[j]);
    g_doc.cur = j;
    MarkLayer(g_doc.layers[i]);
    MarkLayer(g_doc.layers[j]);
    Changed();
}
static Layer MergeLayers(const std::vector<const Layer*>& ls, const std::wstring& name) {
    int x0 = INT_MAX, y0 = INT_MAX, x1 = INT_MIN, y1 = INT_MIN;
    for (auto* l : ls) { x0 = std::min(x0, l->x); y0 = std::min(y0, l->y); x1 = std::max(x1, l->x + l->w); y1 = std::max(y1, l->y + l->h); }
    Doc tmp;
    tmp.W = x1 - x0; tmp.H = y1 - y0;
    for (auto* l : ls) { Layer c = *l; c.x -= x0; c.y -= y0; tmp.layers.push_back(c); }
    Layer out = NewLayer(name, tmp.W, tmp.H);
    RECT all = { 0, 0, tmp.W, tmp.H };
    Composite(tmp, all, *out.px);
    out.x = x0; out.y = y0;
    return out;
}
static void LayerMergeDown() {
    int i = g_doc.cur;
    if (i <= 0) { g_msg = L"No hay capa debajo para combinar"; UpdateStatus(); return; }
    PushUndo();
    Layer m = MergeLayers({ &g_doc.layers[i - 1], &g_doc.layers[i] }, g_doc.layers[i - 1].kind == LK_TEXT ? L"Combinada" : g_doc.layers[i - 1].name);
    g_doc.layers.erase(g_doc.layers.begin() + i);
    g_doc.layers[i - 1] = m;
    g_doc.cur = i - 1;
    MarkAll();
    g_msg = L"Capas combinadas";
    Changed();
}
static void Flatten() {
    if (g_doc.layers.size() < 2) return;
    PushUndo();
    Layer f = NewLayer(L"Imagen", g_doc.W, g_doc.H);
    RECT all = { 0, 0, g_doc.W, g_doc.H };
    Composite(g_doc, all, *f.px);
    g_doc.layers.assign(1, f);
    g_doc.cur = 0;
    MarkAll();
    g_msg = L"Todo junto en una sola capa";
    Changed();
}
// Rectángulo de la selección en coordenadas de la capa actual
static bool SelInLayer(const Layer& l, RECT& r) {
    if (!g_doc.hasSel) { r = { 0, 0, l.w, l.h }; return true; }
    r = { g_doc.sel.left - l.x, g_doc.sel.top - l.y, g_doc.sel.right - l.x, g_doc.sel.bottom - l.y };
    r.left = std::max(0L, r.left); r.top = std::max(0L, r.top);
    r.right = std::min((LONG)l.w, r.right); r.bottom = std::min((LONG)l.h, r.bottom);
    return r.right > r.left && r.bottom > r.top;
}
enum { RO_CLEAR, RO_FILL, RO_PIXEL, RO_BLUR, RO_BLACK };
static void RegionOp(int op, RECT canvasR, int strength) {
    Layer* l = RasterLayer(false);
    if (!l) return;
    PushUndo();
    l = Cur();
    Detach(*l);
    RECT r = { canvasR.left - l->x, canvasR.top - l->y, canvasR.right - l->x, canvasR.bottom - l->y };
    r.left = std::max(0L, r.left); r.top = std::max(0L, r.top);
    r.right = std::min((LONG)l->w, r.right); r.bottom = std::min((LONG)l->h, r.bottom);
    if (r.right <= r.left || r.bottom <= r.top) { g_undo.pop_back(); g_msg = L"La zona está fuera de la capa actual"; UpdateStatus(); return; }
    Px& p = *l->px;
    int rw = r.right - r.left, rh = r.bottom - r.top;
    switch (op) {
    case RO_CLEAR: for (int y = r.top; y < r.bottom; ++y) std::fill(p.begin() + (size_t)y * l->w + r.left, p.begin() + (size_t)y * l->w + r.right, 0u); g_msg = L"Zona borrada"; break;
    case RO_FILL: for (int y = r.top; y < r.bottom; ++y) for (int x = r.left; x < r.right; ++x) p[(size_t)y * l->w + x] = Over(p[(size_t)y * l->w + x], g_color, 256, BM_NORMAL); g_msg = L"Zona rellenada"; break;
    case RO_BLACK: for (int y = r.top; y < r.bottom; ++y) std::fill(p.begin() + (size_t)y * l->w + r.left, p.begin() + (size_t)y * l->w + r.right, 0xFF000000u); g_msg = L"Zona tapada"; break;
    case RO_PIXEL: Pixelate(p, l->w, l->h, r, std::max(3, std::max(rw, rh) * strength / 400 + 2)); g_msg = L"Zona pixelada"; break;
    case RO_BLUR: BoxBlur(p, l->w, l->h, r, std::max(2, std::max(rw, rh) * strength / 600 + 2)); g_msg = L"Zona desenfocada"; break;
    }
    MarkRect({ r.left + l->x, r.top + l->y, r.right + l->x, r.bottom + l->y });
    Changed(false);
}
static void CopySelection() {
    if (!HasDoc()) return;
    UpdateComposite();
    RECT r = g_doc.hasSel ? g_doc.sel : RECT{ 0, 0, g_doc.W, g_doc.H };
    int w = r.right - r.left, h = r.bottom - r.top;
    Px out((size_t)w * h);
    for (int y = 0; y < h; ++y) memcpy(out.data() + (size_t)y * w, g_comp.data() + (size_t)(y + r.top) * g_doc.W + r.left, (size_t)w * 4);
    if (SetClipboardImagePx(g_hWnd, out, w, h)) g_msg = Fmt(L"Copiado al portapapeles (%d × %d)", w, h);
    UpdateStatus();
}
// Escala de la capa (en vivo)
static void LiveScale(int pct) {
    Layer* l = Cur();
    if (!l || l->kind == LK_TEXT) return;
    if (g_live.kind != 2 || g_live.layer != g_doc.cur) {
        CommitLive();
        PushUndoRaw();
        g_live.kind = 2; g_live.layer = g_doc.cur; g_live.base = l->px; g_live.w = l->w; g_live.h = l->h; g_live.x = l->x; g_live.y = l->y;
    }
    g_live.scale = pct;
    int nw = std::max(1, g_live.w * pct / 100), nh = std::max(1, g_live.h * pct / 100);
    MarkLayer(*l);
    l->px = pct == 100 ? g_live.base : ResizePx(*g_live.base, g_live.w, g_live.h, nw, nh);
    l->x = g_live.x + (g_live.w - nw) / 2;
    l->y = g_live.y + (g_live.h - nh) / 2;
    l->w = nw; l->h = nh;
    MarkLayer(*l);
    g_dirtyDoc = true;
    RefreshCanvas();
}
static void FitLayer(bool cover) {
    Layer* l = Cur();
    if (!l) return;
    PushUndo();
    l = Cur();
    if (l->kind == LK_TEXT) { l->x = (g_doc.W - l->w) / 2; l->y = (g_doc.H - l->h) / 2; MarkAll(); Changed(false); return; }
    double sc = cover ? std::max((double)g_doc.W / l->w, (double)g_doc.H / l->h) : std::min((double)g_doc.W / l->w, (double)g_doc.H / l->h);
    int nw = std::max(1, (int)lround(l->w * sc)), nh = std::max(1, (int)lround(l->h * sc));
    l->px = ResizePx(*l->px, l->w, l->h, nw, nh);
    l->w = nw; l->h = nh;
    l->x = (g_doc.W - nw) / 2; l->y = (g_doc.H - nh) / 2;
    MarkAll();
    g_msg = cover ? L"La capa cubre todo el lienzo" : L"La capa cabe entera en el lienzo";
    Changed(false);
}
static void LayerTransform(int what) {   // 0 girar 90, 1 voltear H, 2 voltear V
    Layer* l = Cur();
    if (!l) return;
    PushUndo();
    l = Cur();
    MarkLayer(*l);
    if (l->kind == LK_TEXT) l->kind = LK_IMAGE;
    if (what == 0) {
        double cx = l->x + l->w / 2.0, cy = l->y + l->h / 2.0;
        l->px = RotatePx(*l->px, l->w, l->h, 90);
        std::swap(l->w, l->h);
        l->x = (int)lround(cx - l->w / 2.0); l->y = (int)lround(cy - l->h / 2.0);
    } else { Detach(*l); FlipPx(*l->px, l->w, l->h, what == 1); }
    MarkLayer(*l);
    Changed(false);
}
// Ajustes de color (en vivo sobre la capa actual)
static void LiveAdjust(const Adjust& a) {
    Layer* l = Cur();
    if (!l) return;
    if (g_live.kind != 1 || g_live.layer != g_doc.cur) {
        CommitLive();
        PushUndoRaw();
        g_live.kind = 1; g_live.layer = g_doc.cur; g_live.base = l->px; g_live.w = l->w; g_live.h = l->h;
    }
    g_live.adj = a;
    auto np = std::make_shared<Px>();
    ApplyAdjust(*g_live.base, *np, l->w, l->h, a);
    l->px = np;
    if (l->kind == LK_TEXT && a.Any()) l->kind = LK_IMAGE;
    MarkLayer(*l);
    g_dirtyDoc = true;
    RefreshCanvas();
}
static void CancelLive() {
    if (!g_live.kind) return;
    Layer* l = g_live.layer >= 0 && g_live.layer < (int)g_doc.layers.size() ? &g_doc.layers[g_live.layer] : nullptr;
    if (l && !g_undo.empty()) { MarkLayer(*l); g_doc = g_undo.back(); g_undo.pop_back(); MarkAll(); }
    g_live = Live();
    ResetLiveSliders();
    Changed();
}
// Quitar fondo / cubeta
static void ZoneAt(int cx, int cy, bool erase) {
    Layer* l = RasterLayer(false);
    if (!l) return;
    int lx = cx - l->x, ly = cy - l->y;
    if (lx < 0 || ly < 0 || lx >= l->w || ly >= l->h) { g_msg = L"Haz clic encima de la capa actual"; UpdateStatus(); return; }
    PushUndo();
    l = Cur();
    Detach(*l);
    std::vector<uint8_t> w;
    uint32_t ref = (*l->px)[(size_t)ly * l->w + lx];
    ZoneMask(*l->px, l->w, l->h, { { lx, ly } }, ref, g_cfg.tol, erase ? g_cfg.feather : 6, g_cfg.contig, w);
    if (erase) { int n = EraseZone(*l->px, w); g_msg = Fmt(L"Fondo quitado: %d píxeles transparentes", n); }
    else { FillZone(*l->px, w, g_color, g_cfg.opa * 256 / 100); g_msg = L"Zona rellenada"; }
    MarkLayer(*l);
    Changed(false);
}
static void AutoRemoveBg() {
    Layer* l = RasterLayer(false);
    if (!l) return;
    PushUndo();
    l = Cur();
    Detach(*l);
    uint32_t ref = BorderColor(*l->px, l->w, l->h);
    if (A_(ref) < 10) { g_undo.pop_back(); g_msg = L"El borde ya es transparente"; UpdateStatus(); return; }
    std::vector<uint8_t> w;
    int tol = std::max(g_cfg.tol, 24);
    ZoneMask(*l->px, l->w, l->h, BorderSeeds(*l->px, l->w, l->h, ref, tol), ref, tol, g_cfg.feather, true, w);
    int n = EraseZone(*l->px, w);
    MarkLayer(*l);
    g_msg = Fmt(L"Fondo automático quitado (color #%06X): %d píxeles", ref & 0xFFFFFF, n);
    Changed(false);
}

// ---------------------------------------------------------------------
//  Lienzo: dibujo e interacción
// ---------------------------------------------------------------------
struct CvState {
    int drag = 0;        // 1 pan, 2 mover capa, 3 rectángulo (selección/censura/forma), 4 pincel
    POINT down = {}, last = {};
    double dcx = 0, dcy = 0, lcx = 0, lcy = 0;   // canvas
    int lx0 = 0, ly0 = 0;
    bool moved = false;
    double ox0 = 0, oy0 = 0;
    RECT stroke = {};
} g_cv;
static void ToCanvas(int sx, int sy, double& cx, double& cy) { cx = (sx - g_ox) / g_zoom; cy = (sy - g_oy) / g_zoom; }
static RECT DragRectCanvas() {
    double x0 = std::min(g_cv.dcx, g_cv.lcx), y0 = std::min(g_cv.dcy, g_cv.lcy), x1 = std::max(g_cv.dcx, g_cv.lcx), y1 = std::max(g_cv.dcy, g_cv.lcy);
    RECT r = { (LONG)floor(x0), (LONG)floor(y0), (LONG)ceil(x1), (LONG)ceil(y1) };
    r.left = std::max(0L, r.left); r.top = std::max(0L, r.top);
    r.right = std::min((LONG)g_doc.W, r.right); r.bottom = std::min((LONG)g_doc.H, r.bottom);
    return r;
}
static RECT ScreenRect(RECT c) { return { (LONG)lround(g_ox + c.left * g_zoom), (LONG)lround(g_oy + c.top * g_zoom), (LONG)lround(g_ox + c.right * g_zoom), (LONG)lround(g_oy + c.bottom * g_zoom) }; }
static int LayerAt(int cx, int cy) {
    for (int i = (int)g_doc.layers.size() - 1; i >= 0; --i) {
        const Layer& l = g_doc.layers[i];
        if (!l.visible || cx < l.x || cy < l.y || cx >= l.x + l.w || cy >= l.y + l.h) continue;
        if (A_((*l.px)[(size_t)(cy - l.y) * l.w + (cx - l.x)]) > 16) return i;
    }
    return -1;
}
static void DashRect(HDC dc, RECT r, COLORREF a, COLORREF b) {
    HPEN p1 = CreatePen(PS_SOLID, 1, a), p2 = CreatePen(PS_DOT, 1, b);
    HGDIOBJ op = SelectObject(dc, p1), obr = SelectObject(dc, GetStockObject(NULL_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, p2);
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, op);
    SelectObject(dc, obr);
    DeleteObject(p1);
    DeleteObject(p2);
}
static void PaintCanvas(HDC hdc) {
    RECT rc;
    GetClientRect(g_hCanvas, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    FillR(dc, rc, RGB(11, 12, 16));
    SetBkMode(dc, TRANSPARENT);
    if (!HasDoc()) {
        RECT t = rc;
        t.bottom = rc.bottom / 2 - S(10);
        t.top = t.bottom - S(60);
        HFONT big = CreateFontW(-S(46), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI Emoji");
        Txt(dc, L"🖼", t, K_ACCENT, big, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DeleteObject(big);
        RECT m = rc;
        m.top = rc.bottom / 2;
        m.bottom = m.top + S(80);
        Txt(dc, L"Abre una imagen (Ctrl+O), pégala (Ctrl+V) o crea una nueva (Ctrl+N)\nTambién puedes arrastrar fotos a la ventana", m, K_DIM, g_hFont, DT_CENTER | DT_TOP | DT_WORDBREAK);
    } else {
        UpdateComposite();
        double W = g_doc.W * g_zoom, H = g_doc.H * g_zoom;
        RECT shadow = { (LONG)g_ox + S(5), (LONG)g_oy + S(5), (LONG)(g_ox + W) + S(5), (LONG)(g_oy + H) + S(5) };
        FillR(dc, shadow, RGB(4, 4, 6));
        int vx0 = std::max(0, (int)floor(g_ox)), vy0 = std::max(0, (int)floor(g_oy));
        int vx1 = std::min((int)rc.right, (int)ceil(g_ox + W)), vy1 = std::min((int)rc.bottom, (int)ceil(g_oy + H));
        if (vx0 < vx1 && vy0 < vy1) {
            int sx0 = std::max(0, (int)floor((vx0 - g_ox) / g_zoom)), sy0 = std::max(0, (int)floor((vy0 - g_oy) / g_zoom));
            int sx1 = std::min(g_doc.W, (int)ceil((vx1 - g_ox) / g_zoom)), sy1 = std::min(g_doc.H, (int)ceil((vy1 - g_oy) / g_zoom));
            int dx0 = (int)lround(g_ox + sx0 * g_zoom), dy0 = (int)lround(g_oy + sy0 * g_zoom);
            int dx1 = (int)lround(g_ox + sx1 * g_zoom), dy1 = (int)lround(g_oy + sy1 * g_zoom);
            SetStretchBltMode(dc, g_zoom < 1 ? HALFTONE : COLORONCOLOR);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchBlt(dc, dx0, dy0, dx1 - dx0, dy1 - dy0, g_disp.dc, sx0, sy0, sx1 - sx0, sy1 - sy0, SRCCOPY);
        }
        // contorno de la capa actual
        if (Layer* l = Cur()) if (g_tool == T_MOVE || g_tool == T_TEXT) {
            RECT lr = ScreenRect({ l->x, l->y, l->x + l->w, l->y + l->h });
            HPEN p = CreatePen(PS_DOT, 1, K_ACCENT);
            HGDIOBJ op = SelectObject(dc, p), obr = SelectObject(dc, GetStockObject(NULL_BRUSH));
            Rectangle(dc, lr.left, lr.top, lr.right, lr.bottom);
            SelectObject(dc, op);
            SelectObject(dc, obr);
            DeleteObject(p);
        }
        if (g_doc.hasSel) DashRect(dc, ScreenRect(g_doc.sel), RGB(0, 0, 0), RGB(255, 255, 255));
        if (g_cv.drag == 3 && g_cv.moved) {
            RECT r = ScreenRect(DragRectCanvas());
            if (g_tool == T_SHAPE) {
                POINT a = { (LONG)lround(g_ox + g_cv.dcx * g_zoom), (LONG)lround(g_oy + g_cv.dcy * g_zoom) }, b = { (LONG)lround(g_ox + g_cv.lcx * g_zoom), (LONG)lround(g_oy + g_cv.lcy * g_zoom) };
                HPEN p = CreatePen(PS_SOLID, std::max(1, (int)(g_cfg.stroke * g_zoom)), RGB(R_(g_color), G_(g_color), B_(g_color)));
                HGDIOBJ op = SelectObject(dc, p), obr = SelectObject(dc, GetStockObject(NULL_BRUSH));
                if (g_cfg.shape == SH_LINE || g_cfg.shape == SH_ARROW) { MoveToEx(dc, a.x, a.y, nullptr); LineTo(dc, b.x, b.y); }
                else if (g_cfg.shape == SH_ELLIPSE) Ellipse(dc, std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y));
                else Rectangle(dc, std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y));
                SelectObject(dc, op);
                SelectObject(dc, obr);
                DeleteObject(p);
            } else DashRect(dc, r, g_tool == T_CENSOR ? RGB(255, 80, 80) : RGB(0, 0, 0), RGB(255, 255, 255));
        }
        // círculo del pincel
        if ((g_tool == T_BRUSH || g_tool == T_ERASER) && g_mouseCv.x >= 0 && g_cv.drag != 1) {
            int r = std::max(2, (int)(g_cfg.size / 2.0 * g_zoom));
            HPEN p1 = CreatePen(PS_SOLID, 1, RGB(0, 0, 0)), p2 = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
            HGDIOBJ op = SelectObject(dc, p1), obr = SelectObject(dc, GetStockObject(NULL_BRUSH));
            Ellipse(dc, g_mouseCv.x - r - 1, g_mouseCv.y - r - 1, g_mouseCv.x + r + 1, g_mouseCv.y + r + 1);
            SelectObject(dc, p2);
            Ellipse(dc, g_mouseCv.x - r, g_mouseCv.y - r, g_mouseCv.x + r, g_mouseCv.y + r);
            SelectObject(dc, op);
            SelectObject(dc, obr);
            DeleteObject(p1);
            DeleteObject(p2);
        }
        if (g_live.kind) { RECT t = { S(10), S(8), rc.right - S(10), S(28) }; Txt(dc, L"Vista previa: pulsa «Aplicar» o sigue editando para confirmar", t, K_YELLOW, g_hFontSmall); }
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static void BrushTo(double cx, double cy) {
    Layer* l = Cur();
    if (!l) return;
    double rad = std::max(0.5, g_cfg.size / 2.0);
    double dx = cx - g_cv.lcx, dy = cy - g_cv.lcy, dist = hypot(dx, dy);
    double step = std::max(0.5, rad * 0.22);
    int n = std::max(1, (int)(dist / step));
    uint32_t col = (g_color & 0x00FFFFFF) | 0xFF000000;
    for (int i = 1; i <= n; ++i) {
        double px = g_cv.lcx + dx * i / n - l->x, py = g_cv.lcy + dy * i / n - l->y;
        Stamp(*l->px, l->w, l->h, px, py, rad, g_cfg.hard, col, g_cfg.opa * 256 / 100, g_tool == T_ERASER);
    }
    RECT r = { (LONG)floor(std::min(cx, g_cv.lcx) - rad - 2), (LONG)floor(std::min(cy, g_cv.lcy) - rad - 2), (LONG)ceil(std::max(cx, g_cv.lcx) + rad + 2), (LONG)ceil(std::max(cy, g_cv.lcy) + rad + 2) };
    MarkRect(r);
    g_cv.lcx = cx;
    g_cv.lcy = cy;
}
static void SelectLayer(int i);
static void NewTextAt(double cx, double cy) {
    PushUndo();
    Layer l;
    l.tp.color = RGB(R_(g_color), G_(g_color), B_(g_color));
    l.tp.size = (float)std::max(24, std::min(g_doc.W, g_doc.H) / 10);
    l.w = 0;
    RenderText(l, false);
    l.x = (int)lround(cx - l.w / 2.0);
    l.y = (int)lround(cy - l.h / 2.0);
    g_doc.layers.insert(g_doc.layers.begin() + g_doc.cur + 1, l);
    ++g_doc.cur;
    MarkLayer(l);
    g_msg = L"Texto añadido: escríbelo a la derecha y arrástralo para moverlo";
    Changed();
    SetFocus(PC(P_TEXT));
    SendMessageW(PC(P_TEXT), EM_SETSEL, 0, -1);
}
static LRESULT CALLBACK CanvasProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintCanvas(dc); EndPaint(h, &ps); return 0; }
    case WM_SIZE: if (HasDoc() && g_zoom > 0) RefreshCanvas(); return 0;
    case WM_MOUSEWHEEL: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &pt);
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        if (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) { g_ox += d / 2.0; RefreshCanvas(); return 0; }
        SetZoom(g_zoom * (d > 0 ? 1.15 : 1 / 1.15), pt.x, pt.y);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            LPCWSTR c = IDC_ARROW;
            if (g_space || g_tool == T_HAND || g_cv.drag == 1) c = IDC_SIZEALL;
            else if (!HasDoc()) c = IDC_ARROW;
            else if (g_tool == T_MOVE) c = IDC_SIZEALL;
            else if (g_tool == T_TEXT) c = IDC_IBEAM;
            else if (g_tool == T_BRUSH || g_tool == T_ERASER) { SetCursor(nullptr); return TRUE; }
            else if (g_tool == T_SELECT || g_tool == T_SHAPE || g_tool == T_CENSOR || g_tool == T_FILL || g_tool == T_WAND || g_tool == T_PICK) c = IDC_CROSS;
            SetCursor(LoadCursor(nullptr, c));
            return TRUE;
        }
        break;
    case WM_MBUTTONDOWN: case WM_LBUTTONDOWN: {
        SetFocus(g_hWnd);
        if (!HasDoc()) { if (m == WM_LBUTTONDOWN) { auto f = OpenDialog(false, L"Abrir imagen"); if (!f.empty()) OpenImageFile(f[0]); } return 0; }
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        double cx, cy;
        ToCanvas(x, y, cx, cy);
        g_cv.down = g_cv.last = { x, y };
        g_cv.dcx = g_cv.lcx = cx;
        g_cv.dcy = g_cv.lcy = cy;
        g_cv.moved = false;
        SetCapture(h);
        if (m == WM_MBUTTONDOWN || g_space || g_tool == T_HAND) { g_cv.drag = 1; g_cv.ox0 = g_ox; g_cv.oy0 = g_oy; return 0; }
        int ix = (int)floor(cx), iy = (int)floor(cy);
        switch (g_tool) {
        case T_MOVE: case T_TEXT: {
            int hit = LayerAt(ix, iy);
            if (g_tool == T_TEXT && (hit < 0 || g_doc.layers[hit].kind != LK_TEXT)) { ReleaseCapture(); if (ix >= -50 && iy >= -50 && ix < g_doc.W + 50 && iy < g_doc.H + 50) NewTextAt(cx, cy); return 0; }
            if (hit >= 0 && hit != g_doc.cur) SelectLayer(hit);
            Layer* l = Cur();
            if (!l) { ReleaseCapture(); return 0; }
            PushUndo();
            g_cv.drag = 2;
            g_cv.lx0 = l->x;
            g_cv.ly0 = l->y;
            return 0;
        }
        case T_SELECT: case T_SHAPE: case T_CENSOR: g_cv.drag = 3; return 0;
        case T_BRUSH: case T_ERASER: {
            if (!Cur()) { ReleaseCapture(); return 0; }
            PushUndo();
            Layer* l = RasterLayer(g_tool == T_BRUSH);
            if (!l) { g_undo.pop_back(); ReleaseCapture(); return 0; }
            EnsureCover(*l);
            g_cv.drag = 4;
            g_cv.lcx = cx - 0.01;
            BrushTo(cx, cy);
            RefreshCanvas();
            return 0;
        }
        case T_FILL: ReleaseCapture(); ZoneAt(ix, iy, false); return 0;
        case T_WAND: ReleaseCapture(); ZoneAt(ix, iy, true); return 0;
        case T_PICK: {
            ReleaseCapture();
            UpdateComposite();
            if (ix >= 0 && iy >= 0 && ix < g_doc.W && iy < g_doc.H) {
                uint32_t c = g_comp[(size_t)iy * g_doc.W + ix];
                if (A_(c) > 0) { g_color = c | 0xFF000000; g_msg = Fmt(L"Color elegido: #%06X  (R %d, G %d, B %d)", g_color & 0xFFFFFF, R_(c), G_(c), B_(c)); SyncProps(); UpdateStatus(); }
            }
            return 0;
        }
        }
        ReleaseCapture();
        return 0;
    }
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        g_mouseCv = { x, y };
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, h, 0 };
        TrackMouseEvent(&tme);
        double cx, cy;
        ToCanvas(x, y, cx, cy);
        if (abs(x - g_cv.down.x) > 2 || abs(y - g_cv.down.y) > 2) g_cv.moved = true;
        switch (g_cv.drag) {
        case 1: g_ox = g_cv.ox0 + (x - g_cv.down.x); g_oy = g_cv.oy0 + (y - g_cv.down.y); break;
        case 2: if (Layer* l = Cur()) {
            MarkLayer(*l);
            int nx = g_cv.lx0 + (int)lround(cx - g_cv.dcx), ny = g_cv.ly0 + (int)lround(cy - g_cv.dcy);
            int snap = std::max(2, (int)(6 / g_zoom));   // imán al centro y a los bordes
            if (abs(nx + l->w / 2 - g_doc.W / 2) < snap) nx = g_doc.W / 2 - l->w / 2;
            if (abs(ny + l->h / 2 - g_doc.H / 2) < snap) ny = g_doc.H / 2 - l->h / 2;
            if (abs(nx) < snap) nx = 0;
            if (abs(ny) < snap) ny = 0;
            if (abs(nx + l->w - g_doc.W) < snap) nx = g_doc.W - l->w;
            if (abs(ny + l->h - g_doc.H) < snap) ny = g_doc.H - l->h;
            l->x = nx; l->y = ny;
            MarkLayer(*l);
            g_dirtyDoc = true;
        } break;
        case 3: g_cv.lcx = cx; g_cv.lcy = cy;
            if (GetKeyState(VK_SHIFT) < 0 && g_tool != T_SELECT) {   // Mayús = proporción 1:1
                double dx = g_cv.lcx - g_cv.dcx, dy = g_cv.lcy - g_cv.dcy, s = std::max(fabs(dx), fabs(dy));
                if (g_cfg.shape == SH_LINE || g_cfg.shape == SH_ARROW) { if (fabs(dx) > fabs(dy)) g_cv.lcy = g_cv.dcy; else g_cv.lcx = g_cv.dcx; }
                else { g_cv.lcx = g_cv.dcx + (dx < 0 ? -s : s); g_cv.lcy = g_cv.dcy + (dy < 0 ? -s : s); }
            }
            break;
        case 4: BrushTo(cx, cy); break;
        }
        RefreshCanvas();
        UpdateStatus();
        return 0;
    }
    case WM_MOUSELEAVE: g_mouseCv = { -1, -1 }; RefreshCanvas(); return 0;
    case WM_MBUTTONUP: case WM_LBUTTONUP: {
        if (GetCapture() == h) ReleaseCapture();
        int drag = g_cv.drag;
        g_cv.drag = 0;
        if (drag == 2) {
            if (!g_cv.moved && !g_undo.empty()) g_undo.pop_back();
            else Changed(false);
        } else if (drag == 3) {
            RECT r = DragRectCanvas();
            bool big = g_cv.moved && r.right - r.left > 1 && r.bottom - r.top > 1;
            if (g_tool == T_SELECT) {
                g_doc.hasSel = big;
                if (big) { g_doc.sel = r; g_msg = Fmt(L"Selección %d × %d  ·  Enter = recortar, Ctrl+C = copiar, Supr = borrar", r.right - r.left, r.bottom - r.top); }
                else g_msg = L"Sin selección";
                SyncProps();
                UpdateStatus();
            } else if (g_tool == T_CENSOR && big) RegionOp(g_cfg.censorMode == 0 ? RO_PIXEL : g_cfg.censorMode == 1 ? RO_BLUR : RO_BLACK, r, g_cfg.censorStr);
            else if (g_tool == T_SHAPE && g_cv.moved && hypot(g_cv.lcx - g_cv.dcx, g_cv.lcy - g_cv.dcy) > 2) {
                PushUndo();
                uint32_t col = (g_color & 0x00FFFFFF) | ((uint32_t)(255 * g_cfg.shapeOpa / 100) << 24);
                Layer sl = MakeShape(g_cfg.shape, g_cv.dcx, g_cv.dcy, g_cv.lcx, g_cv.lcy, col, g_cfg.sfill, (float)g_cfg.stroke);
                g_doc.layers.insert(g_doc.layers.begin() + g_doc.cur + 1, sl);
                ++g_doc.cur;
                MarkLayer(sl);
                g_msg = std::wstring(kShapeNames[g_cfg.shape]) + L" añadido como capa nueva (muévelo con «Mover»)";
                Changed();
            }
        } else if (drag == 4) { g_dirtyDoc = true; Changed(false); }
        RefreshCanvas();
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        if (!HasDoc()) return 0;
        double cx, cy;
        ToCanvas(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), cx, cy);
        int hit = LayerAt((int)floor(cx), (int)floor(cy));
        if (hit >= 0 && g_doc.layers[hit].kind == LK_TEXT) {   // doble clic en un texto = editarlo
            SelectLayer(hit);
            g_tool = T_TEXT;
            for (auto t : g_hTools) InvalidateRect(t, nullptr, FALSE);
            SyncProps();
            SetFocus(PC(P_TEXT));
            SendMessageW(PC(P_TEXT), EM_SETSEL, 0, -1);
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Panel de capas
// ---------------------------------------------------------------------
static int g_layScroll = 0, g_layDragFrom = -1, g_layDropAt = -1;
static POINT g_layDown;
static int LayRowH() { return S(48); }
static int LayRowAt(int y) {   // índice de capa (de abajo arriba) bajo y
    int row = (y + g_layScroll) / LayRowH();
    int n = (int)g_doc.layers.size();
    if (row < 0 || row >= n) return -1;
    return n - 1 - row;
}
static void SelectLayer(int i) {
    if (i == g_doc.cur || i < 0 || i >= (int)g_doc.layers.size()) return;
    CommitLive();
    g_doc.cur = i;
    SyncProps();
    InvalidateRect(g_hLayers, nullptr, FALSE);
    RefreshCanvas();
}
static void PaintLayers(HDC hdc) {
    RECT rc;
    GetClientRect(g_hLayers, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    FillR(dc, rc, K_BG);
    SetBkMode(dc, TRANSPARENT);
    int n = (int)g_doc.layers.size(), rh = LayRowH();
    if (!n) { Txt(dc, L"Sin capas", rc, K_DIM, g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
    static Dib thumb;
    for (int row = 0; row < n; ++row) {
        int i = n - 1 - row;
        const Layer& l = g_doc.layers[i];
        RECT r = { 0, row * rh - g_layScroll, rc.right, (row + 1) * rh - g_layScroll - S(3) };
        if (r.bottom < 0 || r.top > rc.bottom) continue;
        bool sel = i == g_doc.cur;
        RoundBox(dc, r, sel ? RGB(60, 40, 95) : RGB(24, 27, 35), sel ? K_ACCENT : RGB(34, 38, 48), S(8));
        // ojo
        RECT eye = { r.left + S(4), r.top, r.left + S(30), r.bottom };
        Txt(dc, l.visible ? L"👁" : L"–", eye, l.visible ? K_TEXT : K_DIM, g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        // miniatura con damero
        int tw = S(48), th = rh - S(11);
        RECT tr = { r.left + S(32), r.top + S(4), r.left + S(32) + tw, r.top + S(4) + th };
        if (thumb.Make(tw, th)) {
            double sc = std::min((double)tw / std::max(1, l.w), (double)th / std::max(1, l.h));
            int dw = std::max(1, (int)(l.w * sc)), dh = std::max(1, (int)(l.h * sc)), ox = (tw - dw) / 2, oy = (th - dh) / 2;
            for (int y = 0; y < th; ++y)
                for (int x = 0; x < tw; ++x) {
                    int bg = (((x / 5) + (y / 5)) & 1) ? 90 : 60;
                    uint32_t o = ARGB(255, bg, bg, bg);
                    if (x >= ox && y >= oy && x < ox + dw && y < oy + dh) {
                        int sx = std::min(l.w - 1, (int)((x - ox) / sc)), sy = std::min(l.h - 1, (int)((y - oy) / sc));
                        uint32_t p = (*l.px)[(size_t)sy * l.w + sx];
                        int a = A_(p);
                        o = ARGB(255, (R_(p) * a + bg * (255 - a)) / 255, (G_(p) * a + bg * (255 - a)) / 255, (B_(p) * a + bg * (255 - a)) / 255);
                    }
                    thumb.px[(size_t)y * tw + x] = o;
                }
            BitBlt(dc, tr.left, tr.top, tw, th, thumb.dc, 0, 0, SRCCOPY);
        }
        RECT nt = { tr.right + S(8), r.top + S(4), r.right - S(6), r.top + rh / 2 };
        Txt(dc, l.name, nt, l.visible ? K_TEXT : K_DIM, sel ? g_hFontBold : g_hFont);
        std::wstring info = (l.kind == LK_TEXT ? L"Texto" : Fmt(L"%d × %d", l.w, l.h));
        if (l.opacity < 0.999f) info += Fmt(L" · %d%%", (int)(l.opacity * 100 + 0.5));
        if (l.blend) info += std::wstring(L" · ") + kBlendNames[l.blend];
        RECT it = { tr.right + S(8), r.top + rh / 2 - S(2), r.right - S(6), r.bottom - S(2) };
        Txt(dc, info, it, K_DIM, g_hFontSmall);
    }
    if (g_layDropAt >= 0) {
        int y = (n - g_layDropAt) * rh - g_layScroll - S(2);
        RECT l = { S(4), y - S(1), rc.right - S(4), y + S(2) };
        FillR(dc, l, K_YELLOW);
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static LRESULT CALLBACK LayersProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintLayers(dc); EndPaint(h, &ps); return 0; }
    case WM_MOUSEWHEEL: {
        RECT rc;
        GetClientRect(h, &rc);
        int total = (int)g_doc.layers.size() * LayRowH();
        g_layScroll = std::max(0, std::min(std::max(0, total - (int)rc.bottom), g_layScroll - GET_WHEEL_DELTA_WPARAM(wp) * S(40) / WHEEL_DELTA));
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        SetFocus(g_hWnd);
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        int i = LayRowAt(y);
        if (i < 0) return 0;
        if (x < S(32)) {   // ojo
            PushUndo();
            g_doc.layers[i].visible = !g_doc.layers[i].visible;
            MarkLayer(g_doc.layers[i]);
            Changed(false);
            return 0;
        }
        SelectLayer(i);
        g_layDragFrom = i;
        g_layDown = { x, y };
        SetCapture(h);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_layDragFrom >= 0 && abs(GET_Y_LPARAM(lp) - g_layDown.y) > S(6)) {
            int n = (int)g_doc.layers.size();
            int row = (GET_Y_LPARAM(lp) + g_layScroll + LayRowH() / 2) / LayRowH();
            g_layDropAt = std::max(0, std::min(n, n - row));   // posición de inserción (índice)
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h) ReleaseCapture();
        if (g_layDragFrom >= 0 && g_layDropAt >= 0) {
            int from = g_layDragFrom, to = g_layDropAt;
            if (to > from) --to;
            if (to != from) {
                PushUndo();
                Layer l = g_doc.layers[from];
                g_doc.layers.erase(g_doc.layers.begin() + from);
                g_doc.layers.insert(g_doc.layers.begin() + to, l);
                g_doc.cur = to;
                MarkAll();
                g_msg = L"Orden de capas cambiado";
                Changed();
            }
        }
        g_layDragFrom = g_layDropAt = -1;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDBLCLK: {
        int i = LayRowAt(GET_Y_LPARAM(lp));
        if (i >= 0 && g_doc.layers[i].kind == LK_TEXT) { SelectLayer(i); g_tool = T_TEXT; for (auto t : g_hTools) InvalidateRect(t, nullptr, FALSE); SyncProps(); SetFocus(PC(P_TEXT)); }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Panel de propiedades (según la herramienta)
// ---------------------------------------------------------------------
enum RowKind { RK_HEAD, RK_COMBO, RK_SLIDER, RK_CHECK, RK_CHECKS, RK_BUTTONS, RK_EDIT, RK_INFO, RK_SWATCH };
struct PRow { int modes; RowKind kind; std::vector<HWND> w; int h; int id; };
static std::vector<PRow> g_rows;
static std::set<HWND> g_heads, g_vals;
#define TM(t) (1 << (t))
static const int M_COLOR = TM(T_BRUSH) | TM(T_FILL) | TM(T_TEXT) | TM(T_SHAPE) | TM(T_SELECT) | TM(T_PICK);

static HWND PMake(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | style, 0, 0, 10, 10, g_hProps, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}
static void RHead(int modes, const wchar_t* t) {
    HWND h = PMake(L"STATIC", t, SS_LEFT | SS_CENTERIMAGE, 0);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFontBold, TRUE);
    g_heads.insert(h);
    g_rows.push_back({ modes, RK_HEAD, { h }, S(28), 0 });
}
static void RCombo(int modes, const wchar_t* label, int id, std::vector<std::wstring> items) {
    HWND l = PMake(L"STATIC", label, SS_LEFT | SS_CENTERIMAGE, 0);
    HWND c = PMake(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, id);
    for (auto& s : items) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)s.c_str());
    g_rows.push_back({ modes, RK_COMBO, { l, c }, S(30), id });
}
static void RSlider(int modes, const wchar_t* label, int id, int lo, int hi) {
    HWND l = PMake(L"STATIC", label, SS_LEFT | SS_CENTERIMAGE, 0);
    HWND t = PMake(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, id);
    SendMessageW(t, TBM_SETRANGE, TRUE, MAKELONG(lo, hi));
    HWND v = PMake(L"STATIC", L"", SS_RIGHT | SS_CENTERIMAGE, id + VAL_OFFSET);
    g_vals.insert(v);
    g_rows.push_back({ modes, RK_SLIDER, { l, t, v }, S(28), id });
}
static void RCheck(int modes, const wchar_t* text, int id) { g_rows.push_back({ modes, RK_CHECK, { PMake(L"BUTTON", text, BS_AUTOCHECKBOX | WS_TABSTOP, id) }, S(26), id }); }
static void RChecks(int modes, std::vector<std::pair<const wchar_t*, int>> it) {
    PRow r = { modes, RK_CHECKS, {}, S(26), it[0].second };
    for (auto& p : it) r.w.push_back(PMake(L"BUTTON", p.first, BS_AUTOCHECKBOX | WS_TABSTOP, p.second));
    g_rows.push_back(r);
}
static void RButtons(int modes, std::vector<std::pair<const wchar_t*, int>> it) {
    PRow r = { modes, RK_BUTTONS, {}, S(32), it[0].second };
    for (auto& p : it) r.w.push_back(PMake(L"BUTTON", p.first, BS_OWNERDRAW | WS_TABSTOP, p.second));
    g_rows.push_back(r);
}
static void REdit(int modes, int id, int h) { g_rows.push_back({ modes, RK_EDIT, { PMake(L"EDIT", L"", ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, id, WS_EX_CLIENTEDGE) }, h, id }); }
static void RInfo(int modes, int id, int h) { g_rows.push_back({ modes, RK_INFO, { PMake(L"STATIC", L"", SS_LEFT, id) }, h, id }); }
static void RSwatch(int modes) {
    PRow r = { modes, RK_SWATCH, {}, S(26), P_SW0 };
    for (int i = 0; i < 12; ++i) r.w.push_back(PMake(L"BUTTON", L"", BS_OWNERDRAW, P_SW0 + i));
    g_rows.push_back(r);
}
static void BuildProps() {
    std::vector<std::wstring> fonts, shapes, presets;
    for (int i = 0; i < kFontCount; ++i) fonts.push_back(kFonts[i]);
    for (int i = 0; i < SH_COUNT; ++i) shapes.push_back(kShapeNames[i]);
    for (int i = 0; i < kAPresetCount; ++i) presets.push_back(kAPresets[i].name);
    int ALL = 0xFFFF;
    RHead(ALL, L"");   // el título cambia con la herramienta
    RInfo(ALL, P_INFO, S(54));
    // mover
    RButtons(TM(T_MOVE), { { L"Centrar", P_CENTER }, { L"Encajar", P_FIT }, { L"Cubrir", P_FILL } });
    RSlider(TM(T_MOVE), L"Escala", P_LSCALE, 10, 400);
    RButtons(TM(T_MOVE), { { L"⟳ Girar 90°", P_LROT }, { L"⇋ Voltear", P_LFLIPH }, { L"⇅ Voltear", P_LFLIPV } });
    // selección
    RButtons(TM(T_SELECT), { { L"✂ Recortar imagen", P_CROP }, { L"⧉ Copiar", P_COPY } });
    RButtons(TM(T_SELECT), { { L"🗑 Borrar zona", P_CLEAR }, { L"Rellenar", P_FILLSEL } });
    RButtons(TM(T_SELECT), { { L"▦ Pixelar", P_PIXSEL }, { L"Desenfocar", P_BLURSEL } });
    RButtons(TM(T_SELECT), { { L"Seleccionar todo", P_ALL }, { L"Quitar selección", P_NONE } });
    // pincel / borrador
    RSlider(TM(T_BRUSH) | TM(T_ERASER), L"Tamaño", P_SIZE, 1, 400);
    RSlider(TM(T_BRUSH) | TM(T_ERASER), L"Dureza", P_HARD, 0, 100);
    RSlider(TM(T_BRUSH) | TM(T_ERASER) | TM(T_FILL), L"Opacidad", P_OPA, 1, 100);
    // cubeta / quitar fondo
    RSlider(TM(T_FILL) | TM(T_WAND), L"Tolerancia", P_TOL, 0, 160);
    RSlider(TM(T_WAND), L"Borde suave", P_FEATHER, 0, 60);
    RCheck(TM(T_FILL) | TM(T_WAND), L"Solo la zona conectada (si no, todo ese color)", P_CONTIG);
    RButtons(TM(T_WAND), { { L"✨ Quitar fondo automático", P_AUTOBG } });
    RButtons(TM(T_WAND), { { L"✂ Recortar bordes vacíos", P_TRIM } });
    // texto
    REdit(TM(T_TEXT), P_TEXT, S(66));
    RCombo(TM(T_TEXT), L"Fuente", P_FONT, fonts);
    RSlider(TM(T_TEXT), L"Tamaño", P_TSIZE, 8, 800);
    RChecks(TM(T_TEXT), { { L"Negrita", P_BOLD }, { L"Contorno", P_OUTLINE } });
    RChecks(TM(T_TEXT), { { L"Sombra", P_SHADOW }, { L"Fondo", P_BOX } });
    RCombo(TM(T_TEXT), L"Alinear", P_ALIGN, { L"Izquierda", L"Centro", L"Derecha" });
    RButtons(TM(T_TEXT), { { L"＋ Texto nuevo en el centro", P_NEWTEXT } });
    // formas
    RCombo(TM(T_SHAPE), L"Forma", P_SHAPE, shapes);
    RSlider(TM(T_SHAPE), L"Grosor", P_STROKE, 1, 120);
    RCheck(TM(T_SHAPE), L"Rellena (si no, solo el borde)", P_SFILL);
    // censurar
    RCombo(TM(T_CENSOR), L"Modo", P_CMODE, { L"Pixelar", L"Desenfocar", L"Tapar en negro" });
    RSlider(TM(T_CENSOR), L"Fuerza", P_CSTR, 2, 100);
    // color
    RHead(M_COLOR, L"COLOR");
    RSwatch(M_COLOR);
    RButtons(M_COLOR, { { L"Otro color...", P_COLOR } });
    // ajustes
    RCombo(TM(T_ADJUST), L"Estilo", P_PRESET, presets);
    RSlider(TM(T_ADJUST), L"Brillo", P_BRI, -100, 100);
    RSlider(TM(T_ADJUST), L"Contraste", P_CON, -100, 100);
    RSlider(TM(T_ADJUST), L"Saturación", P_SAT, -100, 100);
    RSlider(TM(T_ADJUST), L"Temperatura", P_WARM, -100, 100);
    RSlider(TM(T_ADJUST), L"Nitidez", P_SHARP, 0, 100);
    RSlider(TM(T_ADJUST), L"Desenfoque", P_BLUR, 0, 100);
    RSlider(TM(T_ADJUST), L"Viñeta", P_VIG, 0, 100);
    RButtons(TM(T_ADJUST), { { L"✔ Aplicar", P_APPLY }, { L"↺ Quitar", P_CANCEL } });
}
static void LayoutProps() {
    RECT rc;
    GetClientRect(g_hProps, &rc);
    int W = rc.right, pad = S(10), lw = S(86), vw = S(46), gap = S(5);
    int y = S(4) - g_propScroll;
    int mode = TM(g_tool);
    HDWP dw = BeginDeferWindowPos((int)g_rows.size() * 3);
    for (auto& r : g_rows) {
        bool vis = (r.modes & mode) != 0;
        for (HWND h : r.w) if ((IsWindowVisible(h) != 0) != vis) ShowWindow(h, vis ? SW_SHOWNA : SW_HIDE);
        if (!vis) continue;
        int x = pad, w = W - 2 * pad;
        switch (r.kind) {
        case RK_HEAD: case RK_CHECK: case RK_EDIT: case RK_INFO:
            dw = DeferWindowPos(dw, r.w[0], nullptr, x, y + (r.kind == RK_HEAD ? S(4) : 0), w, r.h - (r.kind == RK_HEAD ? S(4) : 0), SWP_NOZORDER | SWP_NOACTIVATE);
            break;
        case RK_COMBO:
            dw = DeferWindowPos(dw, r.w[0], nullptr, x, y, lw, r.h, SWP_NOZORDER | SWP_NOACTIVATE);
            dw = DeferWindowPos(dw, r.w[1], nullptr, x + lw, y + S(2), w - lw, S(300), SWP_NOZORDER | SWP_NOACTIVATE);
            break;
        case RK_SLIDER:
            dw = DeferWindowPos(dw, r.w[0], nullptr, x, y, lw, r.h, SWP_NOZORDER | SWP_NOACTIVATE);
            dw = DeferWindowPos(dw, r.w[1], nullptr, x + lw - S(4), y, w - lw - vw + S(4), r.h, SWP_NOZORDER | SWP_NOACTIVATE);
            dw = DeferWindowPos(dw, r.w[2], nullptr, x + w - vw, y, vw, r.h, SWP_NOZORDER | SWP_NOACTIVATE);
            break;
        case RK_CHECKS: case RK_BUTTONS: case RK_SWATCH: {
            int n = (int)r.w.size(), g2 = r.kind == RK_SWATCH ? S(1) : S(6);
            int bw = (w - g2 * (n - 1)) / n;
            for (int i = 0; i < n; ++i) dw = DeferWindowPos(dw, r.w[i], nullptr, x + i * (bw + g2), y, bw, r.h, SWP_NOZORDER | SWP_NOACTIVATE);
            break;
        }
        }
        y += r.h + gap;
    }
    EndDeferWindowPos(dw);
    g_propTotal = y + g_propScroll + S(10);
    SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, g_propTotal, (UINT)rc.bottom, g_propScroll, 0 };
    SetScrollInfo(g_hProps, SB_VERT, &si, TRUE);
    static int depth = 0;
    RECT rc2;
    GetClientRect(g_hProps, &rc2);
    if (rc2.right != W && depth == 0) { ++depth; LayoutProps(); --depth; return; }
    RedrawWindow(g_hProps, nullptr, nullptr, RDW_ERASE | RDW_INVALIDATE | RDW_ALLCHILDREN);
}
static void SetPropScroll(int v) {
    RECT rc;
    GetClientRect(g_hProps, &rc);
    v = std::max(0, std::min(v, g_propTotal - (int)rc.bottom));
    if (v == g_propScroll) return;
    g_propScroll = v;
    LayoutProps();
}
static void SetSl(int id, int v) { SendMessageW(PC(id), TBM_SETPOS, TRUE, v); InvalidateRect(PC(id), nullptr, FALSE); }
static int GetSl(int id) { return (int)SendMessageW(PC(id), TBM_GETPOS, 0, 0); }
static void SetVal(int id, const std::wstring& s) { SetWindowTextW(PC(id + VAL_OFFSET), s.c_str()); }
static void SetCombo(int id, int i) { SendMessageW(PC(id), CB_SETCURSEL, i, 0); }
static void SetChk(int id, bool on) { SendMessageW(PC(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }
static void UpdateValueLabels() {
    SetVal(P_SIZE, Fmt(L"%d px", GetSl(P_SIZE)));
    SetVal(P_HARD, Fmt(L"%d%%", GetSl(P_HARD)));
    SetVal(P_OPA, Fmt(L"%d%%", GetSl(P_OPA)));
    SetVal(P_TOL, Fmt(L"%d", GetSl(P_TOL)));
    SetVal(P_FEATHER, Fmt(L"%d", GetSl(P_FEATHER)));
    SetVal(P_TSIZE, Fmt(L"%d px", GetSl(P_TSIZE)));
    SetVal(P_STROKE, Fmt(L"%d px", GetSl(P_STROKE)));
    SetVal(P_CSTR, Fmt(L"%d", GetSl(P_CSTR)));
    SetVal(P_LSCALE, Fmt(L"%d%%", GetSl(P_LSCALE)));
    for (int id : { P_BRI, P_CON, P_SAT, P_WARM }) SetVal(id, Fmt(L"%+d", GetSl(id)));
    for (int id : { P_SHARP, P_BLUR, P_VIG }) SetVal(id, Fmt(L"%d", GetSl(id)));
}
static void ResetLiveSliders() {
    if (!g_hProps) return;
    g_syncing = true;
    for (int id : { P_BRI, P_CON, P_SAT, P_WARM, P_SHARP, P_BLUR, P_VIG }) SetSl(id, 0);
    SetCombo(P_PRESET, 0);
    SetSl(P_LSCALE, 100);
    UpdateValueLabels();
    g_syncing = false;
}
static void SyncProps() {
    if (!g_hProps) return;
    g_syncing = true;
    static int lastTool = -1;
    if (lastTool != g_tool) { g_propScroll = 0; lastTool = g_tool; }
    SetWindowTextW(g_rows[0].w[0], (std::wstring(kToolTip[g_tool])).c_str());
    static const wchar_t* help[T_COUNT] = {
        L"Arrastra para mover la capa (se elige sola la que hay debajo del ratón). Flechas = 1 px, Mayús+flechas = 10 px.",
        L"Arrastra para seleccionar. Enter recorta, Ctrl+C copia, Supr borra la zona de la capa actual.",
        L"Pinta en la capa actual. [ y ] cambian el tamaño. Mayús+clic hace una línea recta.",
        L"Borra (deja transparente) en la capa actual. [ y ] cambian el tamaño.",
        L"Haz clic para rellenar una zona del mismo color en la capa actual.",
        L"Haz clic en el fondo para quitarlo (queda transparente). Guarda en PNG para conservar la transparencia.",
        L"Haz clic en la imagen para tomar ese color.",
        L"Clic en la imagen = texto nuevo. Clic en un texto = elegirlo y moverlo. Doble clic = editarlo.",
        L"Arrastra para dibujar. Mayús = cuadrado, círculo o línea recta. Cada forma es una capa nueva.",
        L"Arrastra sobre lo que quieras ocultar (caras, nombres, datos) en la capa actual.",
        L"Arrastra para mover la vista. También: Espacio + arrastrar o botón central del ratón. Rueda = zoom.",
        L"Mueve los deslizadores para ver el cambio en la capa actual y pulsa «Aplicar».",
    };
    SetWindowTextW(PC(P_INFO), help[g_tool]);
    SetSl(P_SIZE, g_cfg.size); SetSl(P_HARD, g_cfg.hard); SetSl(P_OPA, g_cfg.opa); SetSl(P_TOL, g_cfg.tol); SetSl(P_FEATHER, g_cfg.feather);
    SetChk(P_CONTIG, g_cfg.contig);
    SetCombo(P_SHAPE, g_cfg.shape); SetSl(P_STROKE, g_cfg.stroke); SetChk(P_SFILL, g_cfg.sfill);
    SetCombo(P_CMODE, g_cfg.censorMode); SetSl(P_CSTR, g_cfg.censorStr);
    Layer* l = Cur();
    bool isText = l && l->kind == LK_TEXT;
    for (int id : { P_FONT, P_TSIZE, P_BOLD, P_OUTLINE, P_SHADOW, P_BOX, P_ALIGN, P_TEXT }) EnableWindow(PC(id), isText);
    if (isText) {
        const TextProps& t = l->tp;
        wchar_t cur[4096];
        GetWindowTextW(PC(P_TEXT), cur, 4096);
        if (t.text != cur) SetWindowTextW(PC(P_TEXT), t.text.c_str());
        SetCombo(P_FONT, t.font); SetSl(P_TSIZE, (int)t.size); SetChk(P_BOLD, t.bold); SetChk(P_OUTLINE, t.outline); SetChk(P_SHADOW, t.shadow); SetChk(P_BOX, t.box); SetCombo(P_ALIGN, t.align);
    } else if (g_tool == T_TEXT) SetWindowTextW(PC(P_TEXT), L"(haz clic en la imagen para crear un texto)");
    bool sel = g_doc.hasSel;
    for (int id : { P_CROP, P_CLEAR, P_FILLSEL, P_PIXSEL, P_BLURSEL, P_NONE }) EnableWindow(PC(id), sel);
    EnableWindow(PC(P_LSCALE), l && !isText);
    if (!g_live.kind) { for (int id : { P_BRI, P_CON, P_SAT, P_WARM, P_SHARP, P_BLUR, P_VIG }) SetSl(id, 0); SetCombo(P_PRESET, 0); SetSl(P_LSCALE, 100); }
    for (int i = 0; i < 12; ++i) InvalidateRect(PC(P_SW0 + i), nullptr, FALSE);
    InvalidateRect(PC(P_COLOR), nullptr, FALSE);
    UpdateValueLabels();
    LayoutProps();
    // capas: opacidad y mezcla de la actual
    if (l) {
        SendMessageW(g_hLOpa, TBM_SETPOS, TRUE, (int)(l->opacity * 100 + 0.5));
        SendMessageW(g_hLBlend, CB_SETCURSEL, l->blend, 0);
    }
    for (HWND hh : { g_hLOpa, g_hLBlend, g_hLDup, g_hLDel, g_hLUp, g_hLDown, g_hLMerge, g_hLAdd }) EnableWindow(hh, l != nullptr);
    if (l) { EnableWindow(g_hLUp, g_doc.cur < (int)g_doc.layers.size() - 1); EnableWindow(g_hLDown, g_doc.cur > 0); EnableWindow(g_hLMerge, g_doc.cur > 0); EnableWindow(g_hLDel, g_doc.layers.size() > 1); }
    InvalidateRect(g_hLOpa, nullptr, FALSE);
    g_syncing = false;
}
static Adjust AdjFromSliders() {
    Adjust a;
    a.bright = GetSl(P_BRI); a.contrast = GetSl(P_CON); a.sat = GetSl(P_SAT); a.warmth = GetSl(P_WARM);
    a.sharpen = GetSl(P_SHARP); a.blur = GetSl(P_BLUR); a.vignette = GetSl(P_VIG);
    int p = (int)SendMessageW(PC(P_PRESET), CB_GETCURSEL, 0, 0);
    if (p > 0) { a.sepia = kAPresets[p].a.sepia; a.invert = kAPresets[p].a.invert; }
    return a;
}
static void TextChanged(int undoKey) {
    Layer* l = Cur();
    if (!l || l->kind != LK_TEXT) return;
    PushUndo(undoKey);
    l = Cur();
    MarkLayer(*l);
    RenderText(*l, true);
    MarkLayer(*l);
    g_dirtyDoc = true;
    InvalidateRect(g_hLayers, nullptr, FALSE);
    RefreshCanvas();
    UpdateTitle();
}
static void SetColor(uint32_t c) {
    g_color = c | 0xFF000000;
    if (g_tool == T_TEXT) if (Layer* l = Cur()) if (l->kind == LK_TEXT) { l = Cur(); TextChanged(0); l = Cur(); l->tp.color = RGB(R_(g_color), G_(g_color), B_(g_color)); RenderText(*l, true); MarkLayer(*l); RefreshCanvas(); }
    for (int i = 0; i < 12; ++i) InvalidateRect(PC(P_SW0 + i), nullptr, FALSE);
    InvalidateRect(PC(P_COLOR), nullptr, FALSE);
}
static void OnProp(int id, int code) {
    if (g_syncing) return;
    Layer* l = Cur();
    if (id >= P_SW0 && id < P_SW0 + 12) { COLORREF c = kSwatch[id - P_SW0]; SetColor(FromColorRef(c)); return; }
    switch (id) {
    case P_CENTER: FitLayer(false); if (Cur()) { PushUndo(); Layer* c = Cur(); MarkLayer(*c); } return;
    case P_FIT: FitLayer(false); return;
    case P_FILL: FitLayer(true); return;
    case P_LROT: LayerTransform(0); return;
    case P_LFLIPH: LayerTransform(1); return;
    case P_LFLIPV: LayerTransform(2); return;
    case P_LSCALE: LiveScale(GetSl(P_LSCALE)); UpdateValueLabels(); return;
    case P_CROP: if (g_doc.hasSel) CropTo(g_doc.sel); return;
    case P_COPY: CopySelection(); return;
    case P_CLEAR: if (g_doc.hasSel) RegionOp(RO_CLEAR, g_doc.sel, 0); return;
    case P_FILLSEL: if (g_doc.hasSel) RegionOp(RO_FILL, g_doc.sel, 0); return;
    case P_PIXSEL: if (g_doc.hasSel) RegionOp(RO_PIXEL, g_doc.sel, g_cfg.censorStr); return;
    case P_BLURSEL: if (g_doc.hasSel) RegionOp(RO_BLUR, g_doc.sel, g_cfg.censorStr); return;
    case P_ALL: if (HasDoc()) { g_doc.hasSel = true; g_doc.sel = { 0, 0, g_doc.W, g_doc.H }; SyncProps(); RefreshCanvas(); } return;
    case P_NONE: g_doc.hasSel = false; SyncProps(); RefreshCanvas(); return;
    case P_SIZE: g_cfg.size = GetSl(P_SIZE); break;
    case P_HARD: g_cfg.hard = GetSl(P_HARD); break;
    case P_OPA: g_cfg.opa = GetSl(P_OPA); break;
    case P_TOL: g_cfg.tol = GetSl(P_TOL); break;
    case P_FEATHER: g_cfg.feather = GetSl(P_FEATHER); break;
    case P_CONTIG: g_cfg.contig = Checked(PC(P_CONTIG)); break;
    case P_AUTOBG: AutoRemoveBg(); return;
    case P_TRIM: TrimTransparent(); return;
    case P_SHAPE: if (code == CBN_SELCHANGE) g_cfg.shape = (int)SendMessageW(PC(P_SHAPE), CB_GETCURSEL, 0, 0); return;
    case P_STROKE: g_cfg.stroke = GetSl(P_STROKE); break;
    case P_SFILL: g_cfg.sfill = Checked(PC(P_SFILL)); break;
    case P_CMODE: if (code == CBN_SELCHANGE) g_cfg.censorMode = (int)SendMessageW(PC(P_CMODE), CB_GETCURSEL, 0, 0); return;
    case P_CSTR: g_cfg.censorStr = GetSl(P_CSTR); break;
    case P_COLOR: {
        static COLORREF custom[16] = {};
        CHOOSECOLORW cc = { sizeof(cc) };
        cc.hwndOwner = g_hWnd;
        cc.rgbResult = RGB(R_(g_color), G_(g_color), B_(g_color));
        cc.lpCustColors = custom;
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (ChooseColorW(&cc)) SetColor(FromColorRef(cc.rgbResult));
        return;
    }
    case P_NEWTEXT: if (HasDoc()) NewTextAt(g_doc.W / 2.0, g_doc.H / 2.0); return;
    case P_PRESET: {
        if (code != CBN_SELCHANGE) return;
        int p = std::max(0, (int)SendMessageW(PC(P_PRESET), CB_GETCURSEL, 0, 0));
        const Adjust& a = kAPresets[p].a;
        g_syncing = true;
        SetSl(P_BRI, a.bright); SetSl(P_CON, a.contrast); SetSl(P_SAT, a.sat); SetSl(P_WARM, a.warmth); SetSl(P_SHARP, a.sharpen); SetSl(P_BLUR, a.blur); SetSl(P_VIG, a.vignette);
        g_syncing = false;
        UpdateValueLabels();
        LiveAdjust(AdjFromSliders());
        return;
    }
    case P_BRI: case P_CON: case P_SAT: case P_WARM: case P_SHARP: case P_BLUR: case P_VIG:
        UpdateValueLabels();
        LiveAdjust(AdjFromSliders());
        return;
    case P_APPLY: if (g_live.kind) { CommitLive(); g_msg = L"Ajustes aplicados"; Changed(); } return;
    case P_CANCEL: CancelLive(); g_msg = L"Ajustes quitados"; UpdateStatus(); return;
    }
    if (l && l->kind == LK_TEXT) {
        TextProps old = l->tp;
        TextProps t = old;
        switch (id) {
        case P_TEXT: {
            if (code != EN_CHANGE) return;
            int n = GetWindowTextLengthW(PC(P_TEXT));
            std::wstring s(n + 1, 0);
            GetWindowTextW(PC(P_TEXT), &s[0], n + 1);
            s.resize(n);
            t.text = s;
            break;
        }
        case P_FONT: if (code != CBN_SELCHANGE) return; t.font = (int)SendMessageW(PC(P_FONT), CB_GETCURSEL, 0, 0); break;
        case P_TSIZE: t.size = (float)GetSl(P_TSIZE); break;
        case P_BOLD: t.bold = Checked(PC(P_BOLD)); break;
        case P_OUTLINE: t.outline = Checked(PC(P_OUTLINE)); break;
        case P_SHADOW: t.shadow = Checked(PC(P_SHADOW)); break;
        case P_BOX: t.box = Checked(PC(P_BOX)); break;
        case P_ALIGN: if (code != CBN_SELCHANGE) return; t.align = (int)SendMessageW(PC(P_ALIGN), CB_GETCURSEL, 0, 0); break;
        default: UpdateValueLabels(); return;
        }
        if (t.text == old.text && t.font == old.font && t.size == old.size && t.bold == old.bold && t.outline == old.outline && t.shadow == old.shadow && t.box == old.box && t.align == old.align) { UpdateValueLabels(); return; }
        PushUndo(id);
        l = Cur();
        MarkLayer(*l);
        l->tp = t;
        RenderText(*l, true);
        MarkLayer(*l);
        g_dirtyDoc = true;
        UpdateValueLabels();
        InvalidateRect(g_hLayers, nullptr, FALSE);
        RefreshCanvas();
        UpdateTitle();
        return;
    }
    UpdateValueLabels();
    RefreshCanvas();
}
static LRESULT CALLBACK PropsProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: { RECT rc; GetClientRect(h, &rc); FillRect((HDC)wp, &rc, g_kBg); return 1; }
    case WM_SIZE: LayoutProps(); return 0;
    case WM_VSCROLL: {
        SCROLLINFO si = { sizeof(si), SIF_ALL };
        GetScrollInfo(h, SB_VERT, &si);
        int pos = g_propScroll;
        switch (LOWORD(wp)) {
        case SB_LINEUP: pos -= S(30); break;
        case SB_LINEDOWN: pos += S(30); break;
        case SB_PAGEUP: pos -= (int)si.nPage; break;
        case SB_PAGEDOWN: pos += (int)si.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        }
        SetPropScroll(pos);
        return 0;
    }
    case WM_MOUSEWHEEL: SetPropScroll(g_propScroll - GET_WHEEL_DELTA_WPARAM(wp) * S(60) / WHEEL_DELTA); return 0;
    case WM_COMMAND: OnProp(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_HSCROLL: if (lp) OnProp(GetDlgCtrlID((HWND)lp), 0); return 0;
    case WM_NOTIFY: {
        auto* nh = (NMHDR*)lp;
        if (nh->code == NM_CUSTOMDRAW) {
            wchar_t cls[32];
            GetClassNameW(nh->hwndFrom, cls, 32);
            if (!lstrcmpiW(cls, TRACKBAR_CLASSW)) return TrackDraw((NMCUSTOMDRAW*)lp);
        }
        return 0;
    }
    case WM_DRAWITEM: DrawButton((DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_CTLCOLORSTATIC: {
        HWND c = (HWND)lp;
        HDC dc = (HDC)wp;
        if (g_heads.count(c)) { SetTextColor(dc, K_ACCENT); SetBkColor(dc, K_BG); return (LRESULT)g_kBg; }
        if (g_vals.count(c)) { SetTextColor(dc, K_CYAN); SetBkColor(dc, K_BG); return (LRESULT)g_kBg; }
        if (GetDlgCtrlID(c) == P_INFO) { SetTextColor(dc, K_TEXT2); SetBkColor(dc, K_BG); return (LRESULT)g_kBg; }
        return DarkCtlColor(m, wp, lp);
    }
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(m, wp, lp);
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static void Changed(bool props) {
    g_dirtyDoc = true;
    if (g_doc.cur >= (int)g_doc.layers.size()) g_doc.cur = (int)g_doc.layers.size() - 1;
    RefreshCanvas();
    InvalidateRect(g_hLayers, nullptr, FALSE);
    if (props) SyncProps();
    else { if (Layer* l = Cur()) { SendMessageW(g_hLOpa, TBM_SETPOS, TRUE, (int)(l->opacity * 100 + 0.5)); } }
    UpdateTitle();
    UpdateStatus();
    EnableWindow(g_hUndo, !g_undo.empty() || g_live.kind);
    EnableWindow(g_hRedo, !g_redo.empty());
}
static void UpdateStatus() {
    if (!g_hStatus) return;
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)g_msg.c_str());
    std::wstring a = HasDoc() ? Fmt(L"%d × %d px  ·  %d capa(s)", g_doc.W, g_doc.H, (int)g_doc.layers.size()) : L"";
    SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)a.c_str());
    std::wstring b;
    if (HasDoc() && g_mouseCv.x >= 0) {
        double cx, cy;
        ToCanvas(g_mouseCv.x, g_mouseCv.y, cx, cy);
        int ix = (int)floor(cx), iy = (int)floor(cy);
        if (ix >= 0 && iy >= 0 && ix < g_doc.W && iy < g_doc.H && (int)g_comp.size() == g_doc.W * g_doc.H) {
            uint32_t c = g_comp[(size_t)iy * g_doc.W + ix];
            b = Fmt(L"x %d  y %d  ·  #%06X", ix, iy, c & 0xFFFFFF) + (A_(c) < 255 ? Fmt(L" (%d%%)", A_(c) * 100 / 255) : L"");
        }
    }
    SendMessageW(g_hStatus, SB_SETTEXTW, 2, (LPARAM)b.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 3, (LPARAM)kCredit);
    SetWindowTextW(g_hZoomLbl, HasDoc() ? Fmt(L"%d%%", (int)lround(g_zoom * 100)).c_str() : L"—");
}
static void SetTool(int t) {
    if (t == g_tool) return;
    CommitLive();
    g_tool = t;
    for (auto h : g_hTools) InvalidateRect(h, nullptr, FALSE);
    SyncProps();
    RefreshCanvas();
}
static HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}
static void CreateControls() {
    g_hNew = Make(L"BUTTON", L"📄 Nueva", BS_OWNERDRAW, IDC_NEW);
    g_hOpen = Make(L"BUTTON", L"📂 Abrir", BS_OWNERDRAW, IDC_OPEN);
    g_hPaste = Make(L"BUTTON", L"📋 Pegar", BS_OWNERDRAW, IDC_PASTE);
    g_hAddImg = Make(L"BUTTON", L"＋ Imagen como capa", BS_OWNERDRAW, IDC_ADDIMG);
    g_hUndo = Make(L"BUTTON", L"↶ Deshacer", BS_OWNERDRAW, IDC_UNDO);
    g_hRedo = Make(L"BUTTON", L"↷ Rehacer", BS_OWNERDRAW, IDC_REDO);
    g_hImgMenu = Make(L"BUTTON", L"Imagen ▾", BS_OWNERDRAW, IDC_IMGMENU);
    g_hLayMenu = Make(L"BUTTON", L"Capa ▾", BS_OWNERDRAW, IDC_LAYMENU);
    g_hWM = Make(L"BUTTON", L"Marca de agua", BS_AUTOCHECKBOX, IDC_WM);
    SendMessageW(g_hWM, BM_SETCHECK, BST_CHECKED, 0);
    g_hExport = Make(L"BUTTON", L"⬆  Exportar", BS_OWNERDRAW, IDC_EXPORT);
    g_hTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, g_hWnd, nullptr, g_hInst, nullptr);
    for (int i = 0; i < T_COUNT; ++i) {
        g_hTools[i] = Make(L"BUTTON", kToolName[i], BS_OWNERDRAW, IDC_TOOL0 + i);
        TOOLINFOW ti = { sizeof(ti) };
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = g_hWnd;
        ti.uId = (UINT_PTR)g_hTools[i];
        ti.lpszText = (LPWSTR)kToolTip[i];
        SendMessageW(g_hTip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }
    g_hCanvas = CreateWindowExW(0, L"EICanvas", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_CANVAS, g_hInst, nullptr);
    g_hZoomOut = Make(L"BUTTON", L"－", BS_OWNERDRAW, IDC_ZOOMOUT);
    g_hZoomLbl = Make(L"STATIC", L"—", SS_CENTER | SS_CENTERIMAGE, IDC_ZOOMLBL);
    g_hZoomIn = Make(L"BUTTON", L"＋", BS_OWNERDRAW, IDC_ZOOMIN);
    g_hFit = Make(L"BUTTON", L"Ajustar", BS_OWNERDRAW, IDC_FIT);
    g_h100 = Make(L"BUTTON", L"100%", BS_OWNERDRAW, IDC_100);
    g_hProps = CreateWindowExW(WS_EX_CONTROLPARENT, L"EIProps", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_PROPS, g_hInst, nullptr);
    SetWindowTheme(g_hProps, L"DarkMode_Explorer", nullptr);
    BuildProps();
    g_hLayers = CreateWindowExW(0, L"EILayers", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_LAYERS, g_hInst, nullptr);
    g_hLOpa = Make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, IDC_LOPA);
    SendMessageW(g_hLOpa, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
    SendMessageW(g_hLOpa, TBM_SETPOS, TRUE, 100);
    g_hLBlend = Make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL, IDC_LBLEND);
    for (auto* n : kBlendNames) SendMessageW(g_hLBlend, CB_ADDSTRING, 0, (LPARAM)n);
    SendMessageW(g_hLBlend, CB_SETCURSEL, 0, 0);
    g_hLAdd = Make(L"BUTTON", L"＋", BS_OWNERDRAW, IDC_LADD);
    g_hLDup = Make(L"BUTTON", L"⧉", BS_OWNERDRAW, IDC_LDUP);
    g_hLUp = Make(L"BUTTON", L"▲", BS_OWNERDRAW, IDC_LUP);
    g_hLDown = Make(L"BUTTON", L"▼", BS_OWNERDRAW, IDC_LDOWN);
    g_hLMerge = Make(L"BUTTON", L"⤓", BS_OWNERDRAW, IDC_LMERGE);
    g_hLDel = Make(L"BUTTON", L"🗑", BS_OWNERDRAW, IDC_LDEL);
    struct { HWND h; const wchar_t* t; } tips[] = { { g_hLAdd, L"Capa vacía nueva" }, { g_hLDup, L"Duplicar capa (Ctrl+J)" }, { g_hLUp, L"Subir capa" }, { g_hLDown, L"Bajar capa" },
                                                     { g_hLMerge, L"Combinar con la de abajo (Ctrl+E)" }, { g_hLDel, L"Eliminar capa" }, { g_hLOpa, L"Opacidad de la capa" }, { g_hLBlend, L"Modo de mezcla" } };
    for (auto& t : tips) {
        TOOLINFOW ti = { sizeof(ti) };
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = g_hWnd;
        ti.uId = (UINT_PTR)t.h;
        ti.lpszText = (LPWSTR)t.t;
        SendMessageW(g_hTip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    }
    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}
static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int W = rc.right, H = rc.bottom - (sr.bottom - sr.top), pad = S(10), gap = S(10), th = S(30);
    int y = pad, bh = S(32), x = pad + S(170);
    struct { HWND h; int w; } top[] = { { g_hNew, 90 }, { g_hOpen, 90 }, { g_hPaste, 90 }, { g_hAddImg, 160 }, { g_hUndo, 100 }, { g_hRedo, 100 }, { g_hImgMenu, 96 }, { g_hLayMenu, 90 } };
    for (auto& b : top) { MoveWindow(b.h, x, y, S(b.w), bh, TRUE); x += S(b.w) + S(6); if (b.h == g_hAddImg || b.h == g_hRedo) x += S(8); }
    MoveWindow(g_hExport, W - pad - S(140), y, S(140), bh, TRUE);
    MoveWindow(g_hWM, W - pad - S(140) - S(10) - S(130), y, S(130), bh, TRUE);
    int top0 = y + bh + pad;
    int toolsW = S(76), rightW = std::max(S(300), W * 23 / 100);
    g_cTools = { pad, top0, pad + toolsW, H - pad };
    int rx = W - pad - rightW;
    int layH = std::max(S(250), (H - top0 - pad) * 33 / 100);
    g_cProps = { rx, top0, W - pad, H - pad - layH - gap };
    g_cLayers = { rx, H - pad - layH, W - pad, H - pad };
    g_cCanvas = { g_cTools.right + gap, top0, rx - gap, H - pad };
    // herramientas
    int bw = toolsW - S(12), bhh = std::min(S(54), (int)(g_cTools.bottom - g_cTools.top - S(12)) / T_COUNT);
    for (int i = 0; i < T_COUNT; ++i) MoveWindow(g_hTools[i], g_cTools.left + S(6), g_cTools.top + S(6) + i * bhh, bw, bhh, TRUE);
    // lienzo y zoom
    int zy = g_cCanvas.bottom - S(40);
    MoveWindow(g_hCanvas, g_cCanvas.left + S(6), g_cCanvas.top + th, g_cCanvas.right - g_cCanvas.left - S(12), zy - g_cCanvas.top - th - S(4), TRUE);
    int zx = g_cCanvas.right - S(10) - S(300);
    MoveWindow(g_hZoomOut, zx, zy, S(34), S(30), TRUE);
    MoveWindow(g_hZoomLbl, zx + S(38), zy, S(66), S(30), TRUE);
    MoveWindow(g_hZoomIn, zx + S(108), zy, S(34), S(30), TRUE);
    MoveWindow(g_hFit, zx + S(150), zy, S(80), S(30), TRUE);
    MoveWindow(g_h100, zx + S(236), zy, S(64), S(30), TRUE);
    // propiedades
    MoveWindow(g_hProps, g_cProps.left + S(4), g_cProps.top + th, g_cProps.right - g_cProps.left - S(8), g_cProps.bottom - g_cProps.top - th - S(8), TRUE);
    // capas
    int lx = g_cLayers.left + S(8), lw = g_cLayers.right - g_cLayers.left - S(16);
    int by = g_cLayers.bottom - S(40);
    int nb = 6, bgap = S(5), bbw = (lw - bgap * (nb - 1)) / nb;
    HWND lb[] = { g_hLAdd, g_hLDup, g_hLUp, g_hLDown, g_hLMerge, g_hLDel };
    for (int i = 0; i < nb; ++i) MoveWindow(lb[i], lx + i * (bbw + bgap), by, bbw, S(32), TRUE);
    int oy = by - S(34);
    MoveWindow(g_hLOpa, lx, oy, lw * 55 / 100, S(28), TRUE);
    MoveWindow(g_hLBlend, lx + lw * 55 / 100 + S(6), oy + S(2), lw - lw * 55 / 100 - S(6), S(240), TRUE);
    MoveWindow(g_hLayers, lx, g_cLayers.top + th, lw, oy - g_cLayers.top - th - S(6), TRUE);
    int parts[4] = { std::max(S(300), W - S(820)), std::max(S(500), W - S(560)), std::max(S(700), W - S(270)), -1 };
    SendMessageW(g_hStatus, SB_SETPARTS, 4, (LPARAM)parts);
    UpdateStatus();
    InvalidateRect(g_hWnd, nullptr, FALSE);
}
static void PaintMain(HDC hdc) {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);
    PaintBackdrop(dc, rc.right, rc.bottom);
    RECT t = { S(14), S(10), S(180), S(42) };
    Txt(dc, L"🖼 Editor", t, K_TEXT, g_hFontTitle);
    Card(dc, g_cTools, nullptr);
    Card(dc, g_cCanvas, L"LIENZO");
    Card(dc, g_cProps, L"PROPIEDADES");
    Card(dc, g_cLayers, L"CAPAS");
    if (HasDoc()) {   // pista de opacidad
        RECT o;
        GetWindowRect(g_hLOpa, &o);
        MapWindowPoints(nullptr, g_hWnd, (POINT*)&o, 2);
        RECT l = { o.left, o.top - S(16), o.right, o.top };
        Txt(dc, L"Opacidad · Mezcla", l, K_DIM, g_hFontSmall);
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}
static void PopupImageMenu() {
    HMENU m = CreatePopupMenu();
    UINT en = HasDoc() ? 0 : MF_GRAYED;
    AppendMenuW(m, MF_STRING | en, IDM_ROTR, L"Girar 90° a la derecha");
    AppendMenuW(m, MF_STRING | en, IDM_ROTL, L"Girar 90° a la izquierda");
    AppendMenuW(m, MF_STRING | en, IDM_ROT180, L"Girar 180°");
    AppendMenuW(m, MF_STRING | en, IDM_FLIPH, L"Voltear en horizontal (espejo)");
    AppendMenuW(m, MF_STRING | en, IDM_FLIPV, L"Voltear en vertical");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | en, IDM_RESIZE, L"Cambiar tamaño...");
    AppendMenuW(m, MF_STRING | en, IDM_CANVAS, L"Tamaño del lienzo...");
    AppendMenuW(m, MF_STRING | (g_doc.hasSel ? 0 : MF_GRAYED), IDM_CROPSEL, L"Recortar a la selección\tEnter");
    AppendMenuW(m, MF_STRING | en, IDM_TRIM, L"Recortar bordes transparentes");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | en, IDM_COPYALL, L"Copiar la imagen entera\tCtrl+Mayús+C");
    RECT r;
    GetWindowRect(g_hImgMenu, &r);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD, r.left, r.bottom, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
    case IDM_ROTR: RotateImage(90); break;
    case IDM_ROTL: RotateImage(270); break;
    case IDM_ROT180: RotateImage(180); break;
    case IDM_FLIPH: FlipImage(true); break;
    case IDM_FLIPV: FlipImage(false); break;
    case IDM_RESIZE: ResizeImage(); break;
    case IDM_CANVAS: CanvasSize(); break;
    case IDM_CROPSEL: if (g_doc.hasSel) CropTo(g_doc.sel); break;
    case IDM_TRIM: TrimTransparent(); break;
    case IDM_COPYALL: { bool s = g_doc.hasSel; g_doc.hasSel = false; CopySelection(); g_doc.hasSel = s; break; }
    }
}
static void PopupLayerMenu() {
    HMENU m = CreatePopupMenu();
    UINT en = Cur() ? 0 : MF_GRAYED;
    AppendMenuW(m, MF_STRING | (HasDoc() ? 0 : MF_GRAYED), IDM_LNEW, L"Capa vacía nueva");
    AppendMenuW(m, MF_STRING | en, IDM_LDUP, L"Duplicar capa\tCtrl+J");
    AppendMenuW(m, MF_STRING | ((Cur() && g_doc.hasSel) ? 0 : MF_GRAYED), IDM_LFROMSEL, L"Copiar la selección a una capa nueva");
    AppendMenuW(m, MF_STRING | (g_doc.cur > 0 ? 0 : MF_GRAYED), IDM_LMERGE, L"Combinar con la de abajo\tCtrl+E");
    AppendMenuW(m, MF_STRING | (g_doc.layers.size() > 1 ? 0 : MF_GRAYED), IDM_LFLAT, L"Juntar todas las capas");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_doc.layers.size() > 1 ? 0 : MF_GRAYED), IDM_LDEL, L"Eliminar capa");
    RECT r;
    GetWindowRect(g_hLayMenu, &r);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD, r.left, r.bottom, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    switch (cmd) {
    case IDM_LNEW: LayerNew(); break;
    case IDM_LDUP: LayerDup(); break;
    case IDM_LMERGE: LayerMergeDown(); break;
    case IDM_LFLAT: Flatten(); break;
    case IDM_LDEL: LayerDel(); break;
    case IDM_LFROMSEL: {
        Layer* l = Cur();
        RECT r2;
        if (!l || !SelInLayer(*l, r2)) break;
        PushUndo();
        l = Cur();
        int w = r2.right - r2.left, h = r2.bottom - r2.top;
        Layer n = NewLayer(L"Recorte", w, h);
        for (int y = 0; y < h; ++y) memcpy(n.px->data() + (size_t)y * w, l->px->data() + (size_t)(y + r2.top) * l->w + r2.left, (size_t)w * 4);
        n.x = l->x + r2.left;
        n.y = l->y + r2.top;
        g_doc.layers.insert(g_doc.layers.begin() + g_doc.cur + 1, n);
        ++g_doc.cur;
        g_doc.hasSel = false;
        g_msg = L"Selección copiada a una capa nueva";
        Changed();
        break;
    }
    }
}

static bool HandleKey(const MSG& msg) {
    if (msg.message == WM_KEYUP && msg.wParam == VK_SPACE) { if (g_space) { g_space = false; RefreshCanvas(); } return false; }
    if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return false;
    if (GetAncestor(msg.hwnd, GA_ROOT) != g_hWnd) return false;
    HWND f = GetFocus();
    wchar_t cls[32] = {};
    if (f) GetClassNameW(f, cls, 32);
    bool inEdit = !lstrcmpiW(cls, L"Edit");
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    UINT k = (UINT)msg.wParam;
    if (ctrl) {
        switch (k) {
        case 'O': { if (AskSaveChanges()) { auto fl = OpenDialog(false, L"Abrir imagen"); if (!fl.empty()) OpenImageFile(fl[0]); } return true; }
        case 'N': NewImage(); return true;
        case 'S': ExportImage(); return true;
        case 'V': if (inEdit) return false; PasteImage(); return true;
        case '0': ZoomFit(); return true;
        case '1': { RECT rc; GetClientRect(g_hCanvas, &rc); SetZoom(1, rc.right / 2, rc.bottom / 2); return true; }
        case VK_OEM_PLUS: case VK_ADD: { RECT rc; GetClientRect(g_hCanvas, &rc); SetZoom(g_zoom * 1.25, rc.right / 2, rc.bottom / 2); return true; }
        case VK_OEM_MINUS: case VK_SUBTRACT: { RECT rc; GetClientRect(g_hCanvas, &rc); SetZoom(g_zoom / 1.25, rc.right / 2, rc.bottom / 2); return true; }
        }
        if (inEdit) return false;
        switch (k) {
        case 'Z': if (shift) Redo(); else Undo(); return true;
        case 'Y': Redo(); return true;
        case 'C': if (shift) { bool s = g_doc.hasSel; g_doc.hasSel = false; CopySelection(); g_doc.hasSel = s; } else CopySelection(); return true;
        case 'A': if (HasDoc()) { g_doc.hasSel = true; g_doc.sel = { 0, 0, g_doc.W, g_doc.H }; SyncProps(); RefreshCanvas(); } return true;
        case 'D': g_doc.hasSel = false; SyncProps(); RefreshCanvas(); return true;
        case 'J': LayerDup(); return true;
        case 'E': LayerMergeDown(); return true;
        }
        return false;
    }
    if (inEdit || !lstrcmpiW(cls, WC_COMBOBOXW)) return false;
    if (k == VK_SPACE) { if (!g_space) { g_space = true; SetCursor(LoadCursor(nullptr, IDC_SIZEALL)); } return true; }
    for (int t = 0; t < T_COUNT; ++t) if (k == (UINT)kToolKey[t]) { SetTool(t); return true; }
    switch (k) {
    case VK_OEM_4: g_cfg.size = std::max(1, (int)(g_cfg.size / 1.2)); SyncProps(); RefreshCanvas(); return true;     // [
    case VK_OEM_6: g_cfg.size = std::min(400, (int)(g_cfg.size * 1.2) + 1); SyncProps(); RefreshCanvas(); return true; // ]
    case VK_DELETE: case VK_BACK: if (g_doc.hasSel) RegionOp(RO_CLEAR, g_doc.sel, 0); else LayerDel(); return true;
    case VK_RETURN: if (g_doc.hasSel) CropTo(g_doc.sel); else if (g_live.kind) { CommitLive(); Changed(); } return true;
    case VK_ESCAPE: if (g_live.kind) CancelLive(); else { g_doc.hasSel = false; SyncProps(); RefreshCanvas(); } return true;
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
        if (Layer* l = Cur()) {
            PushUndo(77);
            l = Cur();
            MarkLayer(*l);
            int s = shift ? 10 : 1;
            if (k == VK_LEFT) l->x -= s; else if (k == VK_RIGHT) l->x += s; else if (k == VK_UP) l->y -= s; else l->y += s;
            MarkLayer(*l);
            Changed(false);
        }
        return true;
    }
    return false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        DragAcceptFiles(h, TRUE);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(1150); mm->ptMinTrackSize.y = S(720); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintMain(dc); EndPaint(h, &ps); return 0; }
    case WM_MOUSEWHEEL: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        HWND u = WindowFromPoint(pt);
        if (u == g_hCanvas || u == g_hLayers || u == g_hProps) return SendMessageW(u, msg, wp, lp);
        if (u && GetParent(u) == g_hProps) return SendMessageW(g_hProps, msg, wp, lp);
        return 0;
    }
    case WM_DROPFILES: {
        HDROP d = (HDROP)wp;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::wstring> files;
        for (UINT i = 0; i < n; ++i) { wchar_t p[MAX_PATH * 2]; DragQueryFileW(d, i, p, MAX_PATH * 2); files.push_back(p); }
        DragFinish(d);
        if (files.empty()) return 0;
        if (!HasDoc()) { OpenImageFile(files[0]); files.erase(files.begin()); }
        AddImageFiles(files);
        return 0;
    }
    case WM_DRAWITEM: DrawButton((DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_NOTIFY: {
        auto* nh = (NMHDR*)lp;
        if (nh->code == NM_CUSTOMDRAW && nh->hwndFrom == g_hLOpa) return TrackDraw((NMCUSTOMDRAW*)lp);
        return 0;
    }
    case WM_HSCROLL:
        if ((HWND)lp == g_hLOpa && !g_syncing) if (Layer* l = Cur()) {
            PushUndo(5000);
            l = Cur();
            l->opacity = (int)SendMessageW(g_hLOpa, TBM_GETPOS, 0, 0) / 100.0f;
            MarkLayer(*l);
            g_dirtyDoc = true;
            RefreshCanvas();
            InvalidateRect(g_hLayers, nullptr, FALSE);
        }
        return 0;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_hZoomLbl) { SetTextColor((HDC)wp, K_TEXT); SetBkColor((HDC)wp, K_BG); return (LRESULT)g_kBg; }
        return DarkCtlColor(msg, wp, lp);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(msg, wp, lp);
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id >= IDC_TOOL0 && id < IDC_TOOL0 + T_COUNT) { SetTool(id - IDC_TOOL0); SetFocus(h); return 0; }
        switch (id) {
        case IDC_NEW: NewImage(); break;
        case IDC_OPEN: if (AskSaveChanges()) { auto f = OpenDialog(false, L"Abrir imagen"); if (!f.empty()) OpenImageFile(f[0]); } break;
        case IDC_PASTE: PasteImage(); break;
        case IDC_ADDIMG: AddImageFiles(OpenDialog(true, L"Añadir imágenes como capas")); break;
        case IDC_UNDO: Undo(); break;
        case IDC_REDO: Redo(); break;
        case IDC_IMGMENU: PopupImageMenu(); break;
        case IDC_LAYMENU: PopupLayerMenu(); break;
        case IDC_EXPORT: ExportImage(); break;
        case IDC_ZOOMIN: case IDC_ZOOMOUT: { RECT rc; GetClientRect(g_hCanvas, &rc); SetZoom(g_zoom * (id == IDC_ZOOMIN ? 1.25 : 0.8), rc.right / 2, rc.bottom / 2); break; }
        case IDC_FIT: ZoomFit(); break;
        case IDC_100: { RECT rc; GetClientRect(g_hCanvas, &rc); SetZoom(1, rc.right / 2, rc.bottom / 2); break; }
        case IDC_LADD: LayerNew(); break;
        case IDC_LDUP: LayerDup(); break;
        case IDC_LDEL: LayerDel(); break;
        case IDC_LUP: LayerMove(1); break;
        case IDC_LDOWN: LayerMove(-1); break;
        case IDC_LMERGE: LayerMergeDown(); break;
        case IDC_LBLEND:
            if (HIWORD(wp) == CBN_SELCHANGE && !g_syncing) if (Layer* l = Cur()) {
                PushUndo();
                l = Cur();
                l->blend = (int)SendMessageW(g_hLBlend, CB_GETCURSEL, 0, 0);
                MarkLayer(*l);
                Changed(false);
            }
            return 0;
        }
        if (HIWORD(wp) == BN_CLICKED && GetFocus() && GetParent(GetFocus()) == h) SetFocus(h);
        return 0;
    }
    case WM_CLOSE:
        if (!AskSaveChanges()) return 0;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Modo guion (pruebas sin ventana)
//   EditorImagen.exe /guion pasos.txt
//   Pasos (uno por línea):
//     abrir RUTA | nueva W H blanco|negro|transparente | capa RUTA [x y escala%]
//     texto X Y TAMAÑO RRGGBB TEXTO | forma rect|elipse|linea|flecha X0 Y0 X1 Y1 RRGGBB GROSOR [relleno]
//     pixelar X Y W H FUERZA | desenfocar X Y W H FUERZA | quitarfondo auto|X Y [tol]
//     estilo N | girar 90|180|270 | voltear h|v | tamano W H | recortar X Y W H
//     capa# N (elige capa) | opacidad P | mezcla N | aplanar | guardar RUTA [sinmarca]
// ---------------------------------------------------------------------
static std::wstring g_log;
static int RunScript(const std::wstring& file) {
    auto lines = SplitLines(ReadTextFile(file));
    std::wstring logPath = file + L".log.txt";
    int errors = 0;
    for (auto& raw : lines) {
        std::wstring l = TrimSpaces(raw);
        if (l.empty() || l[0] == L'#') continue;
        std::wstring cmd = l.substr(0, l.find(L' ')), rest = l.size() > cmd.size() ? TrimSpaces(l.substr(cmd.size())) : L"";
        LONGLONG t0 = 0, f = 1;
        QueryPerformanceCounter((LARGE_INTEGER*)&t0);
        QueryPerformanceFrequency((LARGE_INTEGER*)&f);
        bool ok = true;
        if (cmd == L"abrir") { OpenImageFile(rest); ok = HasDoc(); }
        else if (cmd == L"nueva") {
            int w = 0, h = 0; wchar_t bg[32] = L"blanco";
            swscanf(rest.c_str(), L"%d %d %31ls", &w, &h, bg);
            Doc d; d.W = w; d.H = h;
            d.layers.push_back(NewLayer(L"Fondo", w, h, !wcscmp(bg, L"negro") ? 0xFF000000 : !wcscmp(bg, L"transparente") ? 0 : 0xFFFFFFFF));
            d.cur = 0;
            SetDoc(std::move(d), L"");
        } else if (cmd == L"capa") {
            std::wstring path = rest;
            int x = INT_MIN, y = 0, sc = 100;
            size_t q = rest.rfind(L'"');
            if (!rest.empty() && rest[0] == L'"' && q > 0) { path = rest.substr(1, q - 1); swscanf(rest.c_str() + q + 1, L"%d %d %d", &x, &y, &sc); }
            Px p; int w, h;
            ok = LoadImagePx(path, p, w, h);
            if (ok) {
                AddImageLayer(std::move(p), w, h, FileNameOf(path));
                Layer* c = Cur();
                if (x != INT_MIN && c) {
                    if (sc != 100) { int nw = std::max(1, c->w * sc / 100), nh = std::max(1, c->h * sc / 100); c->px = ResizePx(*c->px, c->w, c->h, nw, nh); c->w = nw; c->h = nh; }
                    c->x = x; c->y = y;
                }
            }
        } else if (cmd == L"texto") {
            int x = 0, y = 0, sz = 80, n = 0; unsigned col = 0xFFFFFF;
            swscanf(rest.c_str(), L"%d %d %d %x %n", &x, &y, &sz, &col, &n);
            g_color = 0xFF000000 | col;
            NewTextAt(x, y);
            Layer* c = Cur();
            c->tp.text = rest.substr(n);
            c->tp.size = (float)sz;
            RenderText(*c, true);
            MarkAll();
        } else if (cmd == L"forma") {
            wchar_t k[32] = {}, fill[32] = {}; double x0, y0, x1, y1; unsigned col = 0; int st = 8;
            swscanf(rest.c_str(), L"%31ls %lf %lf %lf %lf %x %d %31ls", k, &x0, &y0, &x1, &y1, &col, &st, fill);
            int sh = !wcscmp(k, L"elipse") ? SH_ELLIPSE : !wcscmp(k, L"linea") ? SH_LINE : !wcscmp(k, L"flecha") ? SH_ARROW : !wcscmp(k, L"redondo") ? SH_ROUND : SH_RECT;
            PushUndo();
            Layer s = MakeShape(sh, x0, y0, x1, y1, 0xFF000000 | col, !wcscmp(fill, L"relleno"), (float)st);
            g_doc.layers.insert(g_doc.layers.begin() + g_doc.cur + 1, s);
            ++g_doc.cur;
            MarkAll();
        } else if (cmd == L"pixelar" || cmd == L"desenfocar") {
            int x, y, w, h, s = 30;
            swscanf(rest.c_str(), L"%d %d %d %d %d", &x, &y, &w, &h, &s);
            RegionOp(cmd == L"pixelar" ? RO_PIXEL : RO_BLUR, { x, y, x + w, y + h }, s);
        } else if (cmd == L"quitarfondo") {
            int x = 0, y = 0, t = 32;
            if (rest.rfind(L"auto", 0) == 0) { swscanf(rest.c_str() + 4, L"%d", &t); g_cfg.tol = t; AutoRemoveBg(); }
            else { swscanf(rest.c_str(), L"%d %d %d", &x, &y, &t); g_cfg.tol = t; ZoneAt(x, y, true); }
        } else if (cmd == L"estilo") { int n = _wtoi(rest.c_str()); if (n > 0 && n < kAPresetCount) { LiveAdjust(kAPresets[n].a); CommitLive(); } }
        else if (cmd == L"girar") RotateImage(_wtoi(rest.c_str()));
        else if (cmd == L"voltear") FlipImage(rest == L"h");
        else if (cmd == L"tamano") {
            int w, h;
            swscanf(rest.c_str(), L"%d %d", &w, &h);
            PushUndo();
            double sx = (double)w / g_doc.W, sy = (double)h / g_doc.H;
            for (auto& L : g_doc.layers) { int nw = std::max(1, (int)lround(L.w * sx)), nh = std::max(1, (int)lround(L.h * sy)); L.px = ResizePx(*L.px, L.w, L.h, nw, nh); L.x = (int)lround(L.x * sx); L.y = (int)lround(L.y * sy); L.w = nw; L.h = nh; if (L.kind == LK_TEXT) L.kind = LK_IMAGE; }
            g_doc.W = w; g_doc.H = h;
            MarkAll();
        } else if (cmd == L"recortar") { int x, y, w, h; swscanf(rest.c_str(), L"%d %d %d %d", &x, &y, &w, &h); CropTo({ x, y, x + w, y + h }); }
        else if (cmd == L"capa#") { int n = _wtoi(rest.c_str()); if (n >= 0 && n < (int)g_doc.layers.size()) g_doc.cur = n; }
        else if (cmd == L"opacidad") { if (Layer* c = Cur()) c->opacity = _wtoi(rest.c_str()) / 100.0f; MarkAll(); }
        else if (cmd == L"mezcla") { if (Layer* c = Cur()) c->blend = std::max(0, std::min(BM_COUNT - 1, _wtoi(rest.c_str()))); MarkAll(); }
        else if (cmd == L"aplanar") Flatten();
        else if (cmd == L"guardar") {
            bool wm = rest.find(L" sinmarca") == std::wstring::npos;
            std::wstring path = wm ? rest : rest.substr(0, rest.find(L" sinmarca"));
            ok = SaveImagePx(path, FlattenForExport(wm), g_doc.W, g_doc.H, 92);
        } else ok = false;
        LONGLONG t1;
        QueryPerformanceCounter((LARGE_INTEGER*)&t1);
        g_log += Fmt(L"%s  %-12s %7.1f ms  %s  | doc %dx%d capas=%d  %s\r\n", ok ? L"ok   " : L"FALLO", cmd.c_str(), (t1 - t0) * 1000.0 / f, rest.substr(0, 60).c_str(), g_doc.W, g_doc.H, (int)g_doc.layers.size(), g_msg.c_str());
        if (!ok) ++errors;
    }
    std::string u = WToUtf8(g_log);
    HANDLE fh = CreateFileW(logPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD wr;
    if (fh != INVALID_HANDLE_VALUE) { WriteFile(fh, u.data(), (DWORD)u.size(), &wr, nullptr); CloseHandle(fh); }
    return errors;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&g_gdipTok, &gsi, nullptr);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES };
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
    lf.lfHeight = -S(20);
    g_hFontTitle = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = -S(11);
    g_hFontSmall = CreateFontIndirectW(&lf);
    g_hFontGlyph = CreateFontW(-S(19), 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI Emoji");

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 3 && EqualsI(argv[1], L"/guion")) {
        int r = RunScript(argv[2]);
        TerminateProcess(GetCurrentProcess(), (UINT)r);   // todo guardado: sin destructores globales
        return r;
    }
    DarkInit();
    LoadWallpaper();
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"EditorImagenMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW c2 = {};
    c2.cbSize = sizeof(c2);
    c2.hInstance = hInst;
    c2.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c2.style = CS_DBLCLKS;
    c2.lpfnWndProc = CanvasProc;
    c2.lpszClassName = L"EICanvas";
    RegisterClassExW(&c2);
    c2.lpfnWndProc = LayersProc;
    c2.lpszClassName = L"EILayers";
    RegisterClassExW(&c2);
    c2.style = 0;
    c2.lpfnWndProc = PropsProc;
    c2.lpszClassName = L"EIProps";
    RegisterClassExW(&c2);
    c2.lpfnWndProc = AskProc;
    c2.lpszClassName = L"EIAsk";
    c2.hIcon = wc.hIconSm;
    RegisterClassExW(&c2);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1500), (int)(wa.right - wa.left)), ht = std::min(S(940), (int)(wa.bottom - wa.top));
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Editor de imágenes", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    g_msg = L"Listo. Abre una imagen, pégala con Ctrl+V o crea una nueva.";
    SyncProps();
    UpdateTitle();
    Layout();
    EnableWindow(g_hUndo, FALSE);
    EnableWindow(g_hRedo, FALSE);
    ShowWindow(hwnd, nCmdShow == SW_SHOWMINIMIZED ? SW_SHOWNORMAL : SW_SHOWMAXIMIZED);
    UpdateWindow(hwnd);
    if (argv && argc >= 2) {
        OpenImageFile(argv[1]);
        std::vector<std::wstring> more;
        for (int i = 2; i < argc; ++i) more.push_back(argv[i]);
        AddImageFiles(more);
    }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (HandleKey(msg)) continue;
        if (!IsDialogMessageW(hwnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    TerminateProcess(GetCurrentProcess(), (UINT)msg.wParam);
    return (int)msg.wParam;
}
