// =====================================================================
//  EditorVideo - editor de vídeo tipo CapCut
//  Biblioteca · vista previa con sonido · línea de tiempo (vídeo, textos,
//  música) · cortar, recortar, velocidad, filtros, transiciones, textos
//  animados · exportar MP4 (H.264 + AAC) vertical para TikTok.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include <windowsx.h>
#include "ui_oscuro.h"
#include "reproductor.h"

// ---------------------------------------------------------------------
//  Identificadores
// ---------------------------------------------------------------------
enum {
    IDC_NEW = 100, IDC_OPEN, IDC_SAVE, IDC_UNDO, IDC_REDO, IDC_FORMAT, IDC_EXPORT,
    IDC_IMPORT, IDC_ADDTEXT, IDC_ADDOVER, IDC_LIB,
    IDC_PREVIEW, IDC_TOSTART, IDC_PLAY, IDC_TOEND, IDC_TIME,
    IDC_PROPS, IDC_SPLIT, IDC_DUP, IDC_DEL, IDC_ZOOMOUT, IDC_ZOOMIN, IDC_ZOOMFIT, IDC_SNAP,
    IDC_TIMELINE, IDC_STATUS,
    // propiedades
    P_FORMAT = 300, P_FPS, P_BG, P_WM, P_INFO,
    C_NAME, C_VOL, C_MUTE, C_SPEED, C_FIT, C_ZOOM, C_PX, C_PY, C_ROT, C_RESET, C_PRESET, C_BRI, C_CON, C_SAT, C_WARM, C_VIG,
    C_TRANS, C_TDUR, C_TNOTE, C_SPLIT, C_DUP, C_DEL,
    T_EDIT, T_FONT, T_SIZE, T_COLOR, T_BOLD, T_OUT, T_BOX, T_ANIM, T_X, T_Y, T_INFO, T_DUP, T_DEL,
    A_NAME, A_VOL, A_FIN, A_FOUT, A_DUP, A_DEL,
    O_NAME, O_SCALE, O_X, O_Y, O_OPA, O_ROT, O_RESET, O_FRONT, O_BACK, O_BORDER, O_ANIM, O_CHROMA, O_TOL, O_SPEED, O_VOL, O_MUTE, O_TOMAIN, O_SPLIT, O_DUP, O_DEL,
    T_SW0 = 400,   // muestras de color 400..409
    VAL_OFFSET = 1000,
    IDM_ADDTL = 2000, IDM_SHOWFILE, IDM_REMOVEMEDIA, IDM_SPLIT, IDM_DUP, IDM_DEL, IDM_MUTE, IDM_ADDOVER, IDM_TOOVER
};
enum { SEL_NONE, SEL_CLIP, SEL_TEXT, SEL_AUDIO, SEL_OVER };
enum { M_PROJ = 1, M_CLIP = 2, M_TEXT = 4, M_AUDIO = 8, M_OVER = 16 };

static const double kSpeeds[] = { 0.25, 0.5, 0.75, 1, 1.25, 1.5, 2, 3, 4 };
static const COLORREF kSwatch[10] = { RGB(255, 255, 255), RGB(20, 20, 20), RGB(255, 221, 0), RGB(255, 59, 48), RGB(255, 149, 0), RGB(52, 199, 89), RGB(90, 200, 250), RGB(0, 122, 255), RGB(255, 45, 85), RGB(190, 110, 255) };

// ---------------------------------------------------------------------
//  Estado
// ---------------------------------------------------------------------
static Project g_proj;
static std::vector<Project> g_undo, g_redo;
static ULONGLONG g_lastUndoT = 0;
static int g_lastUndoKey = 0;
static Player g_player;
static Loader g_loader;
static int g_selType = SEL_NONE, g_selIdx = -1;
static std::wstring g_projPath, g_msg;
static bool g_dirty = false, g_syncing = false;
static std::vector<int> g_pendingAdd;     // medios que se añaden en cuanto terminen de cargar
static int g_dragMedia = 0;
static ULONG_PTR g_gdipTok = 0;
static ULONG_PTR g_mfOk = 0;

static HWND g_hAddOver;
static HWND g_hNew, g_hOpen, g_hSave, g_hUndo, g_hRedo, g_hFormat, g_hExport, g_hImport, g_hAddText, g_hLib;
static HWND g_hPreview, g_hToStart, g_hPlay, g_hToEnd, g_hTime, g_hProps, g_hSplit, g_hDup, g_hDel, g_hZoomOut, g_hZoomIn, g_hZoomFit, g_hSnap, g_hTimeline, g_hStatus;
static HIMAGELIST g_hImgs;
static HFONT g_hFontBig, g_hFontTitle;
static RECT g_cLib, g_cPrev, g_cProps, g_cTl;
static RECT g_frameRc;
static int g_propScroll = 0, g_propTotal = 0, g_propMode = M_PROJ;

static void Changed(bool syncProps = true);
static void SyncProps();
static void UpdateStatus();
static void LayoutProps();

static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static HWND PC(int id) { return GetDlgItem(g_hProps, id); }

// ---------------------------------------------------------------------
//  Deshacer / rehacer
// ---------------------------------------------------------------------
static void PushUndo(int key = 0) {
    ULONGLONG now = GetTickCount64();
    if (key && key == g_lastUndoKey && now - g_lastUndoT < 1200) { g_lastUndoT = now; return; }
    g_undo.push_back(g_proj);
    if (g_undo.size() > 120) g_undo.erase(g_undo.begin());
    g_redo.clear();
    g_lastUndoKey = key;
    g_lastUndoT = now;
}
static void FixSelection() {
    int n = g_selType == SEL_CLIP ? (int)g_proj.clips.size() : g_selType == SEL_TEXT ? (int)g_proj.texts.size() : g_selType == SEL_AUDIO ? (int)g_proj.audios.size() : g_selType == SEL_OVER ? (int)g_proj.overlays.size() : 0;
    if (g_selIdx < 0 || g_selIdx >= n) { g_selType = SEL_NONE; g_selIdx = -1; }
}
static void Undo() {
    if (g_undo.empty()) return;
    g_redo.push_back(g_proj);
    g_proj = g_undo.back();
    g_undo.pop_back();
    g_lastUndoKey = 0;
    FixSelection();
    g_msg = L"Deshecho";
    Changed();
}
static void Redo() {
    if (g_redo.empty()) return;
    g_undo.push_back(g_proj);
    g_proj = g_redo.back();
    g_redo.pop_back();
    g_lastUndoKey = 0;
    FixSelection();
    g_msg = L"Rehecho";
    Changed();
}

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
static COLORREF Mix(COLORREF a, COLORREF b, int k) {   // k/256 de b
    return RGB((GetRValue(a) * (256 - k) + GetRValue(b) * k) >> 8, (GetGValue(a) * (256 - k) + GetGValue(b) * k) >> 8, (GetBValue(a) * (256 - k) + GetBValue(b) * k) >> 8);
}
static HDC g_blackDc = nullptr;
static void Darken(HDC dc, const RECT& r, BYTE alpha) {
    if (!g_blackDc) {
        static Dib black;
        black.Make(1, 1);
        black.Clear(0xFF000000);
        g_blackDc = black.dc;
    }
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, alpha, 0 };
    AlphaBlend(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, g_blackDc, 0, 0, 1, 1, bf);
}
static void PaintBackdrop(HDC dc, HWND child, int w, int h) {
    RECT mc;
    GetClientRect(g_hWnd, &mc);
    POINT o = { 0, 0 };
    if (child) MapWindowPoints(child, g_hWnd, &o, 1);
    RECT r = { 0, 0, w, h };
    if (HBITMAP wb = WallFor(dc, mc.right, mc.bottom)) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(m, wb);
        BitBlt(dc, 0, 0, w, h, m, o.x, o.y, SRCCOPY);
        SelectObject(m, old);
        DeleteDC(m);
        Darken(dc, r, 160);
    } else FillRect(dc, &r, g_kBg);
}

// Deslizador oscuro (igual que en el Grabador)
static LRESULT TrackDraw(NMCUSTOMDRAW* cd) {
    if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (cd->dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
    HDC dc = cd->hdc;
    bool en = IsWindowEnabled(cd->hdr.hwndFrom) != FALSE;
    if (cd->dwItemSpec == TBCD_CHANNEL) {
        RECT r = cd->rc;
        RECT full;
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

// Botones dibujados a mano
static void DrawButton(DRAWITEMSTRUCT* d) {
    int id = (int)d->CtlID;
    bool en = !(d->itemState & ODS_DISABLED), down = (d->itemState & ODS_SELECTED) != 0;
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    FillRect(dc, &r, g_kBg);
    if (id >= T_SW0 && id < T_SW0 + 10) {
        COLORREF c = kSwatch[id - T_SW0];
        bool sel = g_selType == SEL_TEXT && g_selIdx >= 0 && g_selIdx < (int)g_proj.texts.size() && g_proj.texts[g_selIdx].color == c;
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
    COLORREF bg = RGB(38, 43, 56);
    if (id == IDC_EXPORT || id == 12) bg = RGB(120, 60, 190);
    else if (id == IDC_PLAY) bg = RGB(40, 120, 80);
    else if (id == IDC_IMPORT) bg = RGB(70, 45, 110);
    else if (id == IDC_ADDOVER) bg = RGB(120, 72, 30);
    else if (id == C_DEL || id == T_DEL || id == A_DEL || id == O_DEL || id == IDC_DEL) bg = RGB(110, 35, 45);
    if (!en) bg = RGB(28, 31, 40);
    if (down) bg = Mix(bg, RGB(255, 255, 255), 30);
    RoundBox(dc, r, bg, (d->itemState & ODS_FOCUS) ? K_ACCENT : bg, S(9));
    wchar_t t[128];
    GetWindowTextW(d->hwndItem, t, 128);
    Txt(dc, t, r, en ? K_TEXT : K_DIM, id == IDC_PLAY || id == IDC_EXPORT ? g_hFontBold : g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// ---------------------------------------------------------------------
//  Biblioteca
// ---------------------------------------------------------------------
static HBITMAP IconBitmap(const MediaP& m) {
    Dib tmp;
    tmp.Make(160, 90);
    if (m->ready && m->icon.px) tmp.CopyFrom(m->icon);
    else tmp.Clear(0xFF161A22);
    SetBkMode(tmp.dc, TRANSPARENT);
    RECT r = { 0, 0, 160, 90 };
    if (!m->ready) Txt(tmp.dc, m->failed ? L"✖ error" : L"cargando…", r, m->failed ? K_RED : K_DIM, g_hFont, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    else if (m->kind == MK_AUDIO) {
        for (int x = 0; x < 160; ++x) {   // forma de onda
            size_t b = m->wave.empty() ? 0 : (size_t)x * m->wave.size() / 160;
            int h = m->wave.empty() ? 2 : std::max(2, m->wave[b] * 30 / 255);
            RECT l = { x, 45 - h, x + 1, 45 + h };
            FillR(tmp.dc, l, RGB(60, 190, 130));
        }
        RECT t = { 0, 0, 160, 30 };
        Txt(tmp.dc, L"♫", t, K_TEXT, g_hFontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    if (m->ready && m->kind != MK_IMAGE) {
        std::wstring d = FmtTC(m->dur, false);
        RECT b = { 160 - 50, 90 - 20, 160 - 4, 90 - 4 };
        Darken(tmp.dc, b, 150);
        Txt(tmp.dc, d, b, RGB(255, 255, 255), g_hFontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    if (m->ready && m->kind == MK_IMAGE) { RECT b = { 4, 90 - 20, 40, 90 - 4 }; Darken(tmp.dc, b, 150); Txt(tmp.dc, L"FOTO", b, RGB(255, 255, 255), g_hFontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
    // copia que no esté metida en un DC (lo pide ImageList)
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = 160;
    bi.bmiHeader.biHeight = -90;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP hb = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    for (int i = 0; i < 160 * 90; ++i) tmp.px[i] |= 0xFF000000;   // GDI deja alfa 0: opaco para la lista
    if (hb) memcpy(bits, tmp.px, 160 * 90 * 4);
    return hb;
}
static int LibIndexOf(int id) {
    int n = ListView_GetItemCount(g_hLib);
    for (int i = 0; i < n; ++i) {
        LVITEMW it = {};
        it.mask = LVIF_PARAM;
        it.iItem = i;
        ListView_GetItem(g_hLib, &it);
        if ((int)it.lParam == id) return i;
    }
    return -1;
}
static void LibUpdate(const MediaP& m) {
    int i = LibIndexOf(m->id);
    HBITMAP hb = IconBitmap(m);
    int img;
    LVITEMW it = {};
    if (i >= 0) {
        it.mask = LVIF_IMAGE;
        it.iItem = i;
        ListView_GetItem(g_hLib, &it);
        ImageList_Replace(g_hImgs, it.iImage, hb, nullptr);
        img = it.iImage;
        ListView_RedrawItems(g_hLib, i, i);
    } else {
        img = ImageList_Add(g_hImgs, hb, nullptr);
        it.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        it.iItem = ListView_GetItemCount(g_hLib);
        it.pszText = (LPWSTR)m->name.c_str();
        it.iImage = img;
        it.lParam = m->id;
        ListView_InsertItem(g_hLib, &it);
    }
    if (hb) DeleteObject(hb);
}
static void ImportFiles(const std::vector<std::wstring>& files) {
    bool emptyProject = g_proj.clips.empty() && g_proj.audios.empty();
    int added = 0, skipped = 0;
    for (auto& f : files) {
        MediaP m = NewMedia(f);
        if (!m) { ++skipped; continue; }
        if (LibIndexOf(m->id) < 0) {
            LibUpdate(m);
            if (!m->ready && !m->failed) g_loader.Add(m);
        }
        if (emptyProject && m->kind != MK_AUDIO) g_pendingAdd.push_back(m->id);
        ++added;
    }
    g_msg = Fmt(L"Importados %d archivo(s)", added) + (skipped ? Fmt(L" · %d no soportados", skipped) : L"") + (emptyProject && added ? L" · se añaden solos a la línea de tiempo" : L"");
    UpdateStatus();
}
static void ImportDialog() {
    std::vector<wchar_t> buf(64 * 1024, 0);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Vídeos, fotos y audio\0*.mp4;*.mov;*.m4v;*.mkv;*.avi;*.wmv;*.webm;*.3gp;*.ts;*.mts;*.mpg;*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff;*.mp3;*.wav;*.m4a;*.aac;*.wma;*.flac\0"
                     L"Vídeos\0*.mp4;*.mov;*.m4v;*.mkv;*.avi;*.wmv;*.webm;*.3gp;*.ts;*.mts;*.mpg\0Fotos\0*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff\0Música y audio\0*.mp3;*.wav;*.m4a;*.aac;*.wma;*.flac\0Todos\0*.*\0";
    of.lpstrFile = buf.data();
    of.nMaxFile = (DWORD)buf.size();
    of.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    of.lpstrTitle = L"Importar vídeos, fotos o música";
    if (!GetOpenFileNameW(&of)) return;
    std::vector<std::wstring> files;
    std::wstring first = buf.data();
    const wchar_t* p = buf.data() + first.size() + 1;
    if (!*p) files.push_back(first);
    else for (; *p; p += wcslen(p) + 1) files.push_back(first + L"\\" + p);
    ImportFiles(files);
}

// ---------------------------------------------------------------------
//  Línea de tiempo: añadir, dividir, duplicar, borrar
// ---------------------------------------------------------------------
static double Playhead() { return g_player.Now(); }
static void Select(int type, int idx) { g_selType = type; g_selIdx = idx; FixSelection(); SyncProps(); InvalidateRect(g_hTimeline, nullptr, FALSE); InvalidateRect(g_hPreview, nullptr, FALSE); }

static bool AddMedia(int id, int clipIndex = -1, double atTime = -1) {
    MediaP m = MediaById(id);
    if (!m) return false;
    if (m->failed) { g_msg = m->name + L": " + m->err; UpdateStatus(); return false; }
    if (!m->ready) {
        if (std::find(g_pendingAdd.begin(), g_pendingAdd.end(), id) == g_pendingAdd.end()) g_pendingAdd.push_back(id);
        g_msg = m->name + L": se añadirá cuando termine de cargar";
        UpdateStatus();
        return false;
    }
    PushUndo();
    if (m->kind == MK_AUDIO) {
        AudioItem a;
        a.media = id;
        a.start = atTime >= 0 ? atTime : Playhead();
        a.out = m->dur;
        g_proj.audios.push_back(a);
        g_selType = SEL_AUDIO;
        g_selIdx = (int)g_proj.audios.size() - 1;
    } else {
        VClip c;
        c.media = id;
        c.out = m->kind == MK_IMAGE ? 4.0 : m->dur;
        if (m->kind == MK_IMAGE) c.fit = 0;
        int at = clipIndex < 0 || clipIndex > (int)g_proj.clips.size() ? (int)g_proj.clips.size() : clipIndex;
        g_proj.clips.insert(g_proj.clips.begin() + at, c);
        g_selType = SEL_CLIP;
        g_selIdx = at;
    }
    g_msg = L"Añadido: " + m->name;
    Changed();
    return true;
}
static bool AddOverlay(int id, double atTime = -1) {
    MediaP m = MediaById(id);
    if (!m) return false;
    if (m->kind == MK_AUDIO) { g_msg = L"La superposición es para vídeos y fotos"; UpdateStatus(); return false; }
    if (m->failed) { g_msg = m->name + L": " + m->err; UpdateStatus(); return false; }
    if (!m->ready) { g_msg = m->name + L": espera a que termine de cargar"; UpdateStatus(); return false; }
    PushUndo();
    Overlay o;
    o.media = id;
    o.start = atTime >= 0 ? atTime : std::max(0.0, Playhead());
    o.out = m->kind == MK_IMAGE ? 4.0 : m->dur;
    if (g_proj.W < g_proj.H) { o.scale = 0.6f; o.y = 0.3f; } else { o.scale = 0.35f; o.x = 0.75f; o.y = 0.3f; }
    g_proj.overlays.push_back(o);
    g_selType = SEL_OVER;
    g_selIdx = (int)g_proj.overlays.size() - 1;
    g_msg = L"Superposición añadida: muévela y cambia su tamaño en la vista previa (arrastra la esquina)";
    Changed();
    return true;
}
static int LibSelected() {
    int i = ListView_GetNextItem(g_hLib, -1, LVNI_SELECTED);
    if (i < 0) return 0;
    LVITEMW it = {};
    it.mask = LVIF_PARAM;
    it.iItem = i;
    ListView_GetItem(g_hLib, &it);
    return (int)it.lParam;
}
static void AddText() {
    PushUndo();
    TextItem t;
    t.start = std::max(0.0, Playhead());
    double d = g_proj.Duration();
    if (d > 0 && t.start >= d - 0.2) t.start = std::max(0.0, d - 3);
    g_proj.texts.push_back(t);
    g_selType = SEL_TEXT;
    g_selIdx = (int)g_proj.texts.size() - 1;
    g_msg = L"Texto añadido: escríbelo a la derecha y arrástralo en la vista previa";
    Changed();
    SetFocus(PC(T_EDIT));
    SendMessageW(PC(T_EDIT), EM_SETSEL, 0, -1);
}
static void SplitAtPlayhead() {
    double t = Playhead();
    if (g_selType == SEL_TEXT && g_selIdx >= 0) {
        TextItem a = g_proj.texts[g_selIdx];
        if (t > a.start + 0.05 && t < a.start + a.dur - 0.05) {
            PushUndo();
            TextItem b = a;
            g_proj.texts[g_selIdx].dur = t - a.start;
            b.start = t;
            b.dur = a.start + a.dur - t;
            g_proj.texts.insert(g_proj.texts.begin() + g_selIdx + 1, b);
            g_msg = L"Texto dividido";
            Changed();
            return;
        }
    }
    if (g_selType == SEL_AUDIO && g_selIdx >= 0) {
        AudioItem a = g_proj.audios[g_selIdx];
        if (t > a.start + 0.05 && t < a.start + a.Dur() - 0.05) {
            PushUndo();
            AudioItem b = a;
            g_proj.audios[g_selIdx].out = a.in + (t - a.start);
            g_proj.audios[g_selIdx].fadeOut = 0;
            b.start = t;
            b.in = a.in + (t - a.start);
            b.fadeIn = 0;
            g_proj.audios.insert(g_proj.audios.begin() + g_selIdx + 1, b);
            g_msg = L"Audio dividido";
            Changed();
            return;
        }
    }
    if (g_selType == SEL_OVER && g_selIdx >= 0) {
        Overlay a = g_proj.overlays[g_selIdx];
        if (t > a.start + 0.05 && t < a.start + a.Dur() - 0.05) {
            PushUndo();
            Overlay b = a;
            double cut = a.in + (t - a.start) * a.speed;
            g_proj.overlays[g_selIdx].out = cut;
            b.start = t;
            b.in = cut;
            g_proj.overlays.insert(g_proj.overlays.begin() + g_selIdx + 1, b);
            g_msg = L"Superposición dividida";
            Changed();
            return;
        }
    }
    double lt = 0;
    int i = g_proj.ClipAt(t, &lt);
    if (i < 0) { g_msg = L"Pon el cabezal encima de un clip para dividirlo"; UpdateStatus(); return; }
    VClip& c = g_proj.clips[i];
    if (lt < 0.05 || c.Dur() - lt < 0.05) { g_msg = L"Demasiado cerca del borde del clip"; UpdateStatus(); return; }
    PushUndo();
    VClip b = g_proj.clips[i];
    double cut = c.in + lt * c.speed;
    g_proj.clips[i].out = cut;
    b.in = cut;
    b.trans = TR_NONE;
    g_proj.clips.insert(g_proj.clips.begin() + i + 1, b);
    g_selType = SEL_CLIP;
    g_selIdx = i + 1;
    g_msg = L"Clip dividido en " + FmtTC(t);
    Changed();
}
static void DuplicateSel() {
    if (g_selType == SEL_NONE) return;
    PushUndo();
    if (g_selType == SEL_CLIP) { VClip c = g_proj.clips[g_selIdx]; g_proj.clips.insert(g_proj.clips.begin() + g_selIdx + 1, c); ++g_selIdx; }
    else if (g_selType == SEL_TEXT) { TextItem t = g_proj.texts[g_selIdx]; t.start += t.dur; g_proj.texts.push_back(t); g_selIdx = (int)g_proj.texts.size() - 1; }
    else if (g_selType == SEL_OVER) { Overlay o = g_proj.overlays[g_selIdx]; o.start += o.Dur(); g_proj.overlays.push_back(o); g_selIdx = (int)g_proj.overlays.size() - 1; }
    else { AudioItem a = g_proj.audios[g_selIdx]; a.start += a.Dur(); g_proj.audios.push_back(a); g_selIdx = (int)g_proj.audios.size() - 1; }
    g_msg = L"Duplicado";
    Changed();
}
static void DeleteSel() {
    if (g_selType == SEL_NONE) return;
    PushUndo();
    if (g_selType == SEL_CLIP) g_proj.clips.erase(g_proj.clips.begin() + g_selIdx);
    else if (g_selType == SEL_TEXT) g_proj.texts.erase(g_proj.texts.begin() + g_selIdx);
    else if (g_selType == SEL_OVER) g_proj.overlays.erase(g_proj.overlays.begin() + g_selIdx);
    else g_proj.audios.erase(g_proj.audios.begin() + g_selIdx);
    g_selType = SEL_NONE;
    g_selIdx = -1;
    g_msg = L"Eliminado (Ctrl+Z para deshacer)";
    Changed();
}

// ---------------------------------------------------------------------
//  Línea de tiempo: dibujo e interacción
// ---------------------------------------------------------------------
struct TLState {
    double pps = 40, scroll = 0;
    int vscroll = 0;
    int drag = 0;            // 0 nada, 1 cabezal, 2 mover clip, 3 recortar izq, 4 recortar der, 5 mover texto/audio
    int dType = 0, dIdx = -1;
    POINT down = {};
    bool moved = false;
    double downT = 0;
    VClip oClip;
    TextItem oText;
    AudioItem oAudio;
    Overlay oOver;
    int dropIndex = -1;
    int snapX = -1;
    int extDropX = -1, extDropY = -1;
    int hovType = 0, hovIdx = -1, hovEdge = 0;
    bool hovTrans = false;
} g_tl;

static int TL_Header() { return S(104); }
static int TL_Ruler() { return S(26); }
static int TL_RowV() { return S(66); }
static int TL_LaneT() { return S(28); }
static int TL_LaneA() { return S(38); }
static int TL_LaneO() { return S(46); }
static int TX(double t) { return TL_Header() + (int)floor((t - g_tl.scroll) * g_tl.pps); }
static double TT(int x) { return g_tl.scroll + (x - TL_Header()) / g_tl.pps; }

static std::vector<int> LanesFor(const std::vector<std::pair<double, double>>& it, int& count) {
    std::vector<int> idx(it.size()), lane(it.size(), 0);
    for (size_t i = 0; i < it.size(); ++i) idx[i] = (int)i;
    std::sort(idx.begin(), idx.end(), [&](int a, int b) { return it[a].first < it[b].first; });
    std::vector<double> ends;
    for (int i : idx) {
        int l = 0;
        while (l < (int)ends.size() && ends[l] > it[i].first + 1e-6) ++l;
        if (l == (int)ends.size()) ends.push_back(0);
        ends[l] = it[i].first + it[i].second;
        lane[i] = l;
    }
    count = std::max(1, (int)ends.size());
    return lane;
}
struct TLGeo { int yV, yO, yT, yA, nO, nT, nA; std::vector<int> laneO, laneT, laneA; };
static TLGeo Geo() {
    TLGeo g;
    std::vector<std::pair<double, double>> t, a, o;
    for (auto& x : g_proj.overlays) o.push_back({ x.start, x.Dur() });
    g.laneO = LanesFor(o, g.nO);
    for (auto& x : g_proj.texts) t.push_back({ x.start, x.dur });
    for (auto& x : g_proj.audios) a.push_back({ x.start, x.Dur() });
    g.laneT = LanesFor(t, g.nT);
    g.laneA = LanesFor(a, g.nA);
    g.yV = TL_Ruler() + S(6) - g_tl.vscroll;
    g.yO = g.yV + TL_RowV() + S(6);
    g.yT = g.yO + g.nO * TL_LaneO() + S(6);
    g.yA = g.yT + g.nT * TL_LaneT() + S(6);
    return g;
}
static RECT ItemRect(const TLGeo& g, int type, int i) {
    if (type == SEL_CLIP) { double s = g_proj.ClipStart(i); return { TX(s), g.yV, TX(s + g_proj.clips[i].Dur()), g.yV + TL_RowV() }; }
    if (type == SEL_TEXT) { auto& t = g_proj.texts[i]; int y = g.yT + g.laneT[i] * TL_LaneT(); return { TX(t.start), y + S(2), TX(t.start + t.dur), y + TL_LaneT() - S(2) }; }
    if (type == SEL_OVER) { auto& o = g_proj.overlays[i]; int y = g.yO + g.laneO[i] * TL_LaneO(); return { TX(o.start), y + S(2), TX(o.start + o.Dur()), y + TL_LaneO() - S(2) }; }
    auto& a = g_proj.audios[i];
    int y = g.yA + g.laneA[i] * TL_LaneA();
    return { TX(a.start), y + S(2), TX(a.start + a.Dur()), y + TL_LaneA() - S(2) };
}

static void DrawWave(HDC dc, const Media& m, double in, double out, RECT r, COLORREF col) {
    if (m.wave.empty() || r.right <= r.left) return;
    int mid = (r.top + r.bottom) / 2, half = (r.bottom - r.top) / 2;
    HPEN p = CreatePen(PS_SOLID, 1, col);
    HGDIOBJ op = SelectObject(dc, p);
    RECT cl;
    GetClipBox(dc, &cl);
    int x0 = std::max((int)r.left, (int)cl.left), x1 = std::min((int)r.right, (int)cl.right);
    for (int x = x0; x < x1; ++x) {
        double ta = in + (out - in) * (x - r.left) / (double)(r.right - r.left);
        double tb = in + (out - in) * (x + 1 - r.left) / (double)(r.right - r.left);
        size_t a = (size_t)std::max(0.0, ta * 100), b = std::max(a + 1, (size_t)std::max(0.0, tb * 100));
        int pk = 0;
        for (size_t k = a; k < b && k < m.wave.size(); ++k) pk = std::max(pk, (int)m.wave[k]);
        int h = std::max(1, pk * half / 255);
        MoveToEx(dc, x, mid - h, nullptr);
        LineTo(dc, x, mid + h);
    }
    SelectObject(dc, op);
    DeleteObject(p);
}

static void PaintTimeline(HDC hdc) {
    RECT rc;
    GetClientRect(g_hTimeline, &rc);
    HDC dc = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
    HGDIOBJ ob = SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);
    FillR(dc, rc, RGB(13, 15, 20));
    TLGeo g = Geo();
    int H0 = TL_Header();
    // pistas
    RECT rv = { H0, g.yV, rc.right, g.yV + TL_RowV() };
    FillR(dc, rv, RGB(19, 22, 29));
    for (int l = 0; l < g.nO; ++l) { RECT r = { H0, g.yO + l * TL_LaneO(), rc.right, g.yO + (l + 1) * TL_LaneO() - 1 }; FillR(dc, r, RGB(19, 22, 29)); }
    if (g_proj.overlays.empty()) { RECT r = { H0 + S(10), g.yO, rc.right, g.yO + TL_LaneO() }; Txt(dc, L"Superposición: arrastra aquí un vídeo o foto para ponerlo encima (o botón «▣ Encima»)", r, RGB(70, 78, 92), g_hFontSmall); }
    for (int l = 0; l < g.nT; ++l) { RECT r = { H0, g.yT + l * TL_LaneT(), rc.right, g.yT + (l + 1) * TL_LaneT() - 1 }; FillR(dc, r, RGB(19, 22, 29)); }
    for (int l = 0; l < g.nA; ++l) { RECT r = { H0, g.yA + l * TL_LaneA(), rc.right, g.yA + (l + 1) * TL_LaneA() - 1 }; FillR(dc, r, RGB(19, 22, 29)); }
    if (g_proj.texts.empty()) { RECT r = { H0 + S(10), g.yT, rc.right, g.yT + TL_LaneT() }; Txt(dc, L"Textos: botón «T Texto» o tecla T", r, RGB(70, 78, 92), g_hFontSmall); }
    if (g_proj.audios.empty()) { RECT r = { H0 + S(10), g.yA, rc.right, g.yA + TL_LaneA() }; Txt(dc, L"Música: importa un MP3/WAV y arrástralo aquí", r, RGB(70, 78, 92), g_hFontSmall); }
    if (g_proj.clips.empty()) { RECT r = { H0 + S(10), g.yV, rc.right, g.yV + TL_RowV() }; Txt(dc, L"Arrastra vídeos y fotos desde la biblioteca (o doble clic en ellos)", r, RGB(80, 88, 104), g_hFont); }
    // regla
    RECT ruler = { 0, 0, rc.right, TL_Ruler() };
    FillR(dc, ruler, RGB(22, 25, 33));
    static const double steps[] = { 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600 };
    double step = 600;
    for (double s : steps) if (s * g_tl.pps >= S(70)) { step = s; break; }
    double t0 = std::max(0.0, floor(TT(H0) / step) * step);
    HPEN tp = CreatePen(PS_SOLID, 1, RGB(70, 78, 92));
    HGDIOBJ op = SelectObject(dc, tp);
    for (double t = t0; TX(t) < rc.right; t += step / 5) {
        int x = TX(t);
        if (x < H0) continue;
        bool major = fabs(fmod(t + 1e-6, step)) < 1e-3;
        MoveToEx(dc, x, major ? S(12) : S(19), nullptr);
        LineTo(dc, x, TL_Ruler());
        if (major) { RECT lr = { x + S(3), 0, x + S(80), S(14) }; Txt(dc, step < 1 ? FmtTC(t) : FmtTC(t, false), lr, K_DIM, g_hFontSmall, DT_LEFT | DT_TOP | DT_SINGLELINE); }
    }
    SelectObject(dc, op);
    DeleteObject(tp);
    int saveTracks = SaveDC(dc);
    IntersectClipRect(dc, 0, TL_Ruler(), rc.right, rc.bottom);   // que nada tape la regla
    // clips de vídeo
    double s = 0;
    for (int i = 0; i < (int)g_proj.clips.size(); ++i) {
        const VClip& c = g_proj.clips[i];
        double d = c.Dur();
        RECT r = { TX(s), g.yV + S(2), TX(s + d), g.yV + TL_RowV() - S(2) };
        s += d;
        if (r.right < H0 || r.left > rc.right) continue;
        bool sel = g_selType == SEL_CLIP && g_selIdx == i;
        bool dragging = g_tl.drag == 2 && g_tl.dIdx == i && g_tl.moved;
        MediaP m = MediaById(c.media);
        int save = SaveDC(dc);
        IntersectClipRect(dc, std::max((int)r.left, H0), r.top, r.right - 1, r.bottom);
        FillR(dc, r, RGB(35, 45, 70));
        if (m && m->ready && !m->thumbs.empty()) {
            int ih = r.bottom - r.top;
            const Dib& t0d = *m->thumbs[0];
            int tw = t0d.px ? std::max(8, ih * t0d.w / std::max(1, t0d.h)) : ih;
            SetStretchBltMode(dc, HALFTONE);
            for (int x = r.left; x < r.right; x += tw) {
                if (x + tw < H0) continue;
                double tt = (TT(x) - (s - d)) * c.speed + c.in;
                size_t k = m->kind == MK_IMAGE ? 0 : (size_t)std::max(0.0, std::min((double)m->thumbs.size() - 1, tt / std::max(0.01, m->dur) * m->thumbs.size()));
                const Dib& th = *m->thumbs[k];
                if (th.px) StretchBlt(dc, x, r.top, tw, ih, th.dc, 0, 0, th.w, th.h, SRCCOPY);
            }
            if (m->hasAudio && !m->wave.empty()) {
                RECT wr = { r.left, r.bottom - S(14), r.right, r.bottom };
                Darken(dc, wr, 140);
                DrawWave(dc, *m, c.in, c.out, wr, c.mute ? RGB(90, 90, 100) : RGB(120, 220, 170));
            }
        }
        RECT lab = { r.left, r.top, r.right, r.top + S(17) };
        Darken(dc, lab, 150);
        std::wstring name = (m ? m->name : L"?") + L"  ·  " + FmtTC(d);
        if (c.speed != 1) name = Fmt(L"%gx  ", c.speed) + name;
        if (c.mute) name = L"🔇 " + name;
        if (c.flt.Any()) name += L"  ·  ✨";
        RECT lt = { r.left + S(5), r.top, r.right - S(3), r.top + S(17) };
        Txt(dc, name, lt, RGB(235, 238, 245), g_hFontSmall);
        RestoreDC(dc, save);
        if (dragging) Darken(dc, r, 120);
        HBRUSH nb = (HBRUSH)GetStockObject(NULL_BRUSH);
        HPEN bp = CreatePen(PS_SOLID, sel ? S(2) : 1, sel ? RGB(255, 255, 255) : RGB(60, 75, 110));
        HGDIOBJ o1 = SelectObject(dc, nb), o2 = SelectObject(dc, bp);
        RoundRect(dc, std::max((int)r.left, H0 - S(2)), r.top, r.right, r.bottom, S(6), S(6));
        SelectObject(dc, o1);
        SelectObject(dc, o2);
        DeleteObject(bp);
        if (sel) {   // asas para recortar
            RECT hl = { r.left, r.top + S(18), r.left + S(5), r.bottom - S(4) }, hr = { r.right - S(5), r.top + S(18), r.right, r.bottom - S(4) };
            if (hl.left >= H0) FillR(dc, hl, RGB(255, 255, 255));
            FillR(dc, hr, RGB(255, 255, 255));
        }
    }
    // marcas de transición entre clips
    for (int k = 1; k < (int)g_proj.clips.size(); ++k) {
        int x = TX(g_proj.ClipStart(k)), y = g.yV + TL_RowV() / 2;
        if (x < H0 || x > rc.right) continue;
        bool has = g_proj.clips[k].trans != TR_NONE;
        bool hov = g_tl.hovTrans && g_tl.hovIdx == k;
        RECT b = { x - S(9), y - S(9), x + S(9), y + S(9) };
        RoundBox(dc, b, has ? K_ACCENT : hov ? RGB(70, 80, 100) : RGB(30, 34, 44), RGB(255, 255, 255), S(5));
        Txt(dc, has ? L"⧓" : L"+", b, RGB(255, 255, 255), g_hFontSmall, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    // textos
    for (int i = 0; i < (int)g_proj.texts.size(); ++i) {
        RECT r = ItemRect(g, SEL_TEXT, i);
        if (r.right < H0 || r.left > rc.right) continue;
        bool sel = g_selType == SEL_TEXT && g_selIdx == i;
        RECT rr = r;
        rr.left = std::max((int)rr.left, H0);
        RoundBox(dc, rr, RGB(105, 60, 165), sel ? RGB(255, 255, 255) : RGB(140, 90, 200), S(6));
        std::wstring t = g_proj.texts[i].text;
        size_t nl = t.find_first_of(L"\r\n");
        if (nl != std::wstring::npos) t = t.substr(0, nl) + L"…";
        RECT lt = { rr.left + S(6), r.top, r.right - S(4), r.bottom };
        Txt(dc, L"T  " + t, lt, RGB(245, 240, 255), g_hFontSmall);
        if (sel) {
            RECT hr = { r.right - S(4), r.top + S(3), r.right, r.bottom - S(3) };
            FillR(dc, hr, RGB(255, 255, 255));
            if (r.left >= H0) { RECT hl = { r.left, r.top + S(3), r.left + S(4), r.bottom - S(3) }; FillR(dc, hl, RGB(255, 255, 255)); }
        }
    }
    // superposiciones
    for (int i = 0; i < (int)g_proj.overlays.size(); ++i) {
        RECT r = ItemRect(g, SEL_OVER, i);
        if (r.right < H0 || r.left > rc.right) continue;
        const Overlay& o = g_proj.overlays[i];
        bool sel = g_selType == SEL_OVER && g_selIdx == i;
        RECT rr = r;
        rr.left = std::max((int)rr.left, H0);
        MediaP m = MediaById(o.media);
        int save = SaveDC(dc);
        IntersectClipRect(dc, rr.left, r.top, r.right, r.bottom);
        FillR(dc, r, RGB(120, 70, 20));
        if (m && m->ready && !m->thumbs.empty()) {
            int ih = r.bottom - r.top;
            const Dib& t0d = *m->thumbs[0];
            int tw = t0d.px ? std::max(8, ih * t0d.w / std::max(1, t0d.h)) : ih;
            SetStretchBltMode(dc, HALFTONE);
            for (int x = r.left; x < r.right; x += tw) {
                if (x + tw < H0) continue;
                double tt = (TT(x) - o.start) * o.speed + o.in;
                size_t k = m->kind == MK_IMAGE ? 0 : (size_t)std::max(0.0, std::min((double)m->thumbs.size() - 1, tt / std::max(0.01, m->dur) * m->thumbs.size()));
                const Dib& th = *m->thumbs[k];
                if (th.px) StretchBlt(dc, x, r.top, tw, ih, th.dc, 0, 0, th.w, th.h, SRCCOPY);
            }
        }
        RECT lab = { r.left, r.top, r.right, r.top + S(16) };
        Darken(dc, lab, 150);
        std::wstring nm = L"▣  " + (m ? m->name : L"?") + L"  ·  " + FmtTC(o.Dur());
        if (o.chroma) nm += L"  ·  croma";
        RECT lt2 = { rr.left + S(5), r.top, r.right - S(3), r.top + S(16) };
        Txt(dc, nm, lt2, RGB(255, 235, 210), g_hFontSmall);
        RestoreDC(dc, save);
        HBRUSH nb = (HBRUSH)GetStockObject(NULL_BRUSH);
        HPEN bp = CreatePen(PS_SOLID, sel ? S(2) : 1, sel ? RGB(255, 255, 255) : RGB(230, 140, 50));
        HGDIOBJ o1 = SelectObject(dc, nb), o2 = SelectObject(dc, bp);
        RoundRect(dc, rr.left, r.top, r.right, r.bottom, S(6), S(6));
        SelectObject(dc, o1);
        SelectObject(dc, o2);
        DeleteObject(bp);
        if (sel) {
            RECT hr = { r.right - S(5), r.top + S(17), r.right, r.bottom - S(3) };
            FillR(dc, hr, RGB(255, 255, 255));
            if (r.left >= H0) { RECT hl = { r.left, r.top + S(17), r.left + S(5), r.bottom - S(3) }; FillR(dc, hl, RGB(255, 255, 255)); }
        }
    }
    // audio
    for (int i = 0; i < (int)g_proj.audios.size(); ++i) {
        RECT r = ItemRect(g, SEL_AUDIO, i);
        if (r.right < H0 || r.left > rc.right) continue;
        const AudioItem& a = g_proj.audios[i];
        bool sel = g_selType == SEL_AUDIO && g_selIdx == i;
        RECT rr = r;
        rr.left = std::max((int)rr.left, H0);
        RoundBox(dc, rr, RGB(22, 85, 62), sel ? RGB(255, 255, 255) : RGB(40, 130, 95), S(6));
        MediaP m = MediaById(a.media);
        int save = SaveDC(dc);
        IntersectClipRect(dc, rr.left + 1, r.top + 1, r.right - 1, r.bottom - 1);
        if (m) DrawWave(dc, *m, a.in, a.out, { r.left, r.top + S(12), r.right, r.bottom - S(2) }, RGB(120, 230, 170));
        RECT lt = { rr.left + S(6), r.top, r.right - S(4), r.top + S(14) };
        Txt(dc, L"♫  " + (m ? m->name : L"?"), lt, RGB(225, 255, 240), g_hFontSmall);
        HPEN fp = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
        HGDIOBJ o = SelectObject(dc, fp);
        if (a.fadeIn > 0) { MoveToEx(dc, r.left, r.bottom, nullptr); LineTo(dc, TX(a.start + a.fadeIn), r.top + S(12)); }
        if (a.fadeOut > 0) { MoveToEx(dc, TX(a.start + a.Dur() - a.fadeOut), r.top + S(12), nullptr); LineTo(dc, r.right, r.bottom); }
        SelectObject(dc, o);
        DeleteObject(fp);
        RestoreDC(dc, save);
    }
    // soltar / reordenar
    if (g_tl.drag == 2 && g_tl.moved && g_tl.dropIndex >= 0) {
        int x = TX(g_proj.ClipStart(g_tl.dropIndex));
        RECT l = { x - S(2), g.yV - S(3), x + S(2), g.yV + TL_RowV() + S(3) };
        FillR(dc, l, RGB(255, 255, 255));
    }
    if (g_tl.extDropX >= 0) { RECT l = { g_tl.extDropX - S(1), TL_Ruler(), g_tl.extDropX + S(2), rc.bottom }; FillR(dc, l, RGB(255, 220, 90)); }
    if (g_tl.snapX >= 0) { RECT l = { g_tl.snapX, TL_Ruler(), g_tl.snapX + 1, rc.bottom }; FillR(dc, l, K_YELLOW); }
    RestoreDC(dc, saveTracks);
    // cabecera de pistas
    RECT hd = { 0, TL_Ruler(), H0, rc.bottom };
    FillR(dc, hd, RGB(22, 25, 33));
    RECT hv = { S(10), g.yV, H0, g.yV + TL_RowV() };
    Txt(dc, L"🎬  Vídeo", hv, K_TEXT2, g_hFontBold);
    RECT ho = { S(10), g.yO, H0, g.yO + TL_LaneO() };
    Txt(dc, L"▣   Encima", ho, RGB(240, 170, 90), g_hFontBold);
    RECT ht = { S(10), g.yT, H0, g.yT + TL_LaneT() };
    Txt(dc, L"T   Textos", ht, K_TEXT2, g_hFontBold);
    RECT ha = { S(10), g.yA, H0, g.yA + TL_LaneA() };
    Txt(dc, L"♫   Música", ha, K_TEXT2, g_hFontBold);
    RECT corner = { 0, 0, H0, TL_Ruler() };
    FillR(dc, corner, RGB(22, 25, 33));
    Txt(dc, FmtTC(g_proj.Duration()), { S(10), 0, H0, TL_Ruler() }, K_DIM, g_hFontSmall);
    // cabezal
    int px = TX(Playhead());
    if (px >= H0 && px < rc.right) {
        RECT pl = { px - 1, S(4), px + 1, rc.bottom };
        FillR(dc, pl, K_ACCENT);
        POINT tri[3] = { { px - S(6), 0 }, { px + S(6), 0 }, { px, S(9) } };
        HBRUSH ab = CreateSolidBrush(K_ACCENT);
        HPEN ap = CreatePen(PS_SOLID, 1, K_ACCENT);
        HGDIOBJ o1 = SelectObject(dc, ab), o2 = SelectObject(dc, ap);
        Polygon(dc, tri, 3);
        SelectObject(dc, o1);
        SelectObject(dc, o2);
        DeleteObject(ab);
        DeleteObject(ap);
    }
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static void TL_UpdateScroll() {
    RECT rc;
    GetClientRect(g_hTimeline, &rc);
    double vis = (rc.right - TL_Header()) / g_tl.pps;
    double total = std::max(g_proj.Duration() + vis * 0.5, vis);
    g_tl.scroll = std::max(0.0, std::min(g_tl.scroll, std::max(0.0, total - vis)));
    SCROLLINFO si = { sizeof(si), SIF_RANGE | SIF_PAGE | SIF_POS, 0, (int)(total * 100), (UINT)(vis * 100), (int)(g_tl.scroll * 100), 0 };
    SetScrollInfo(g_hTimeline, SB_HORZ, &si, TRUE);
    // vertical: cuando las pistas no caben
    TLGeo g = Geo();
    int totalV = g.yA + g.nA * TL_LaneA() + S(8) + g_tl.vscroll;
    int maxV = std::max(0, totalV - (int)rc.bottom);
    if (g_tl.vscroll > maxV) g_tl.vscroll = maxV;
    SCROLLINFO sv = { sizeof(sv), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL, 0, totalV, (UINT)rc.bottom, g_tl.vscroll, 0 };
    SetScrollInfo(g_hTimeline, SB_VERT, &sv, TRUE);
}
static void TL_Fit() {
    RECT rc;
    GetClientRect(g_hTimeline, &rc);
    double d = std::max(5.0, g_proj.Duration());
    g_tl.pps = std::max(2.0, std::min(400.0, (rc.right - TL_Header() - S(40)) / d));
    g_tl.scroll = 0;
    TL_UpdateScroll();
    InvalidateRect(g_hTimeline, nullptr, FALSE);
}
static void TL_Zoom(double f, int aroundX = -1) {
    RECT rc;
    GetClientRect(g_hTimeline, &rc);
    if (aroundX < 0) aroundX = TX(Playhead());
    double t = TT(aroundX);
    g_tl.pps = std::max(2.0, std::min(600.0, g_tl.pps * f));
    g_tl.scroll = std::max(0.0, t - (aroundX - TL_Header()) / g_tl.pps);
    TL_UpdateScroll();
    InvalidateRect(g_hTimeline, nullptr, FALSE);
}

// Imán: ajusta t a bordes cercanos (cabezal, clips, textos, audio)
static double SnapTime(double t, int exType, int exIdx) {
    g_tl.snapX = -1;
    if (!Checked(g_hSnap)) return t;
    std::vector<double> pts = { 0, Playhead() };
    for (int k = 0; k <= (int)g_proj.clips.size(); ++k) pts.push_back(g_proj.ClipStart(k));
    for (int i = 0; i < (int)g_proj.texts.size(); ++i) if (!(exType == SEL_TEXT && exIdx == i)) { pts.push_back(g_proj.texts[i].start); pts.push_back(g_proj.texts[i].start + g_proj.texts[i].dur); }
    for (int i = 0; i < (int)g_proj.overlays.size(); ++i) if (!(exType == SEL_OVER && exIdx == i)) { pts.push_back(g_proj.overlays[i].start); pts.push_back(g_proj.overlays[i].start + g_proj.overlays[i].Dur()); }
    for (int i = 0; i < (int)g_proj.audios.size(); ++i) if (!(exType == SEL_AUDIO && exIdx == i)) { pts.push_back(g_proj.audios[i].start); pts.push_back(g_proj.audios[i].start + g_proj.audios[i].Dur()); }
    double best = t, bd = S(8) / g_tl.pps;
    for (double p : pts) if (fabs(p - t) < bd) { bd = fabs(p - t); best = p; g_tl.snapX = TX(p); }
    return best;
}

struct THit { int type = 0, idx = -1, edge = 0; bool trans = false, ruler = false; };
static THit TL_Hit(int x, int y) {
    THit h;
    if (x < TL_Header()) return h;
    if (y < TL_Ruler()) { h.ruler = true; return h; }
    TLGeo g = Geo();
    int ew = S(7);
    if (y >= g.yV && y < g.yV + TL_RowV()) {
        for (int k = 1; k < (int)g_proj.clips.size(); ++k) {
            int bx = TX(g_proj.ClipStart(k)), by = g.yV + TL_RowV() / 2;
            if (abs(x - bx) <= S(10) && abs(y - by) <= S(10)) { h.type = SEL_CLIP; h.idx = k; h.trans = true; return h; }
        }
        for (int i = 0; i < (int)g_proj.clips.size(); ++i) {
            RECT r = ItemRect(g, SEL_CLIP, i);
            if (x >= r.left && x < r.right) {
                h.type = SEL_CLIP; h.idx = i;
                if (x < r.left + ew && r.right - r.left > 3 * ew) h.edge = 1;
                else if (x >= r.right - ew) h.edge = 2;
                return h;
            }
        }
        return h;
    }
    for (int type : { SEL_OVER, SEL_TEXT, SEL_AUDIO }) {
        int n = type == SEL_TEXT ? (int)g_proj.texts.size() : type == SEL_OVER ? (int)g_proj.overlays.size() : (int)g_proj.audios.size();
        for (int i = n - 1; i >= 0; --i) {
            RECT r = ItemRect(g, type, i);
            if (x >= r.left - 2 && x < r.right + 2 && y >= r.top && y < r.bottom) {
                h.type = type; h.idx = i;
                if (x < r.left + ew && r.right - r.left > 3 * ew) h.edge = 1;
                else if (x >= r.right - ew) h.edge = 2;
                return h;
            }
        }
    }
    return h;
}
// Índice donde caería un clip soltado en x
static int DropIndexAt(int x, int exclude) {
    double t = TT(x), s = 0;
    int idx = 0;
    for (int i = 0; i < (int)g_proj.clips.size(); ++i) {
        double d = g_proj.clips[i].Dur();
        if (i != exclude && t > s + d / 2) idx = i + 1;
        s += d;
    }
    return idx;
}

// Clip principal <-> superposición (como en CapCut)
static void MoveBetweenTracks() {
    double t = Playhead();
    if (g_selType == SEL_CLIP) {
        VClip c = g_proj.clips[g_selIdx];
        double start = g_proj.ClipStart(g_selIdx);
        PushUndo();
        Overlay o;
        o.media = c.media; o.in = c.in; o.out = c.out; o.speed = c.speed; o.vol = c.vol; o.mute = c.mute; o.rotate = c.rotate;
        o.start = start;
        if (g_proj.W < g_proj.H) { o.scale = 0.6f; o.y = 0.3f; } else { o.scale = 0.35f; o.x = 0.75f; o.y = 0.3f; }
        g_proj.clips.erase(g_proj.clips.begin() + g_selIdx);
        g_proj.overlays.push_back(o);
        g_selType = SEL_OVER;
        g_selIdx = (int)g_proj.overlays.size() - 1;
        g_msg = L"Pasado a superposición";
    } else if (g_selType == SEL_OVER) {
        Overlay o = g_proj.overlays[g_selIdx];
        PushUndo();
        VClip c;
        c.media = o.media; c.in = o.in; c.out = o.out; c.speed = o.speed; c.vol = o.vol; c.mute = o.mute; c.rotate = o.rotate;
        double lt = 0;
        int at = g_proj.ClipAt(t, &lt);
        if (at < 0) at = (int)g_proj.clips.size();
        else if (lt > g_proj.clips[at].Dur() / 2) ++at;
        g_proj.overlays.erase(g_proj.overlays.begin() + g_selIdx);
        g_proj.clips.insert(g_proj.clips.begin() + at, c);
        g_selType = SEL_CLIP;
        g_selIdx = at;
        g_msg = L"Pasado a la pista principal";
    } else return;
    Changed();
}
static void TL_ContextMenu(POINT pt, const THit& h) {
    if (h.type == SEL_NONE) return;
    Select(h.type, h.idx);
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_SPLIT, L"Dividir en el cabezal\tCtrl+B");
    AppendMenuW(m, MF_STRING, IDM_DUP, L"Duplicar\tCtrl+D");
    if (h.type == SEL_CLIP) AppendMenuW(m, MF_STRING, IDM_MUTE, g_proj.clips[h.idx].mute ? L"Quitar el silencio" : L"Silenciar el clip");
    if (h.type == SEL_CLIP) AppendMenuW(m, MF_STRING, IDM_TOOVER, L"Pasar a superposición (encima)");
    if (h.type == SEL_OVER) AppendMenuW(m, MF_STRING, IDM_TOOVER, L"Pasar a la pista principal");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_DEL, L"Eliminar\tSupr");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    if (cmd == IDM_SPLIT) SplitAtPlayhead();
    else if (cmd == IDM_DUP) DuplicateSel();
    else if (cmd == IDM_DEL) DeleteSel();
    else if (cmd == IDM_MUTE) { PushUndo(); g_proj.clips[h.idx].mute = !g_proj.clips[h.idx].mute; Changed(); }
    else if (cmd == IDM_TOOVER) MoveBetweenTracks();
}

static void ScrollPropsTo(int id);
static LRESULT CALLBACK TimelineProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintTimeline(dc); EndPaint(h, &ps); return 0; }
    case WM_SIZE: TL_UpdateScroll(); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_HSCROLL: {
        SCROLLINFO si = { sizeof(si), SIF_ALL };
        GetScrollInfo(h, SB_HORZ, &si);
        double pos = g_tl.scroll, page = si.nPage / 100.0;
        switch (LOWORD(wp)) {
        case SB_LINELEFT: pos -= page / 10; break;
        case SB_LINERIGHT: pos += page / 10; break;
        case SB_PAGELEFT: pos -= page; break;
        case SB_PAGERIGHT: pos += page; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos / 100.0; break;
        }
        g_tl.scroll = pos;
        TL_UpdateScroll();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_VSCROLL: {
        SCROLLINFO si = { sizeof(si), SIF_ALL };
        GetScrollInfo(h, SB_VERT, &si);
        int pos = g_tl.vscroll;
        switch (LOWORD(wp)) {
        case SB_LINEUP: pos -= S(30); break;
        case SB_LINEDOWN: pos += S(30); break;
        case SB_PAGEUP: pos -= (int)si.nPage; break;
        case SB_PAGEDOWN: pos += (int)si.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: pos = si.nTrackPos; break;
        }
        g_tl.vscroll = std::max(0, pos);
        TL_UpdateScroll();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &pt);
        if (pt.x < TL_Header() && !(GET_KEYSTATE_WPARAM(wp) & MK_CONTROL)) { g_tl.vscroll = std::max(0, g_tl.vscroll - d * S(40) / WHEEL_DELTA); TL_UpdateScroll(); InvalidateRect(h, nullptr, FALSE); return 0; }
        if (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) TL_Zoom(d > 0 ? 1.25 : 0.8, pt.x);
        else if (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT) { g_tl.vscroll = std::max(0, g_tl.vscroll - d / 4); TL_UpdateScroll(); InvalidateRect(h, nullptr, FALSE); }
        else { g_tl.scroll -= d / 120.0 * S(80) / g_tl.pps; TL_UpdateScroll(); InvalidateRect(h, nullptr, FALSE); }
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            THit t = TL_Hit(pt.x, pt.y);
            if (t.edge || g_tl.drag == 3 || g_tl.drag == 4) { SetCursor(LoadCursor(nullptr, IDC_SIZEWE)); return TRUE; }
            if (t.trans) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; }
        }
        break;
    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (!g_tl.drag) {
            THit t = TL_Hit(x, y);
            bool ht = t.trans;
            if (ht != g_tl.hovTrans || t.idx != g_tl.hovIdx) { g_tl.hovTrans = ht; g_tl.hovIdx = t.idx; InvalidateRect(h, nullptr, FALSE); }
            return 0;
        }
        if (abs(x - g_tl.down.x) > S(3) || abs(y - g_tl.down.y) > S(3)) {
            if (!g_tl.moved && g_tl.drag >= 3) PushUndo();
            g_tl.moved = true;
        }
        if (!g_tl.moved && g_tl.drag != 1) return 0;
        double dt = TT(x) - g_tl.downT;
        switch (g_tl.drag) {
        case 1: g_player.Seek(std::max(0.0, TT(x))); break;
        case 2: g_tl.dropIndex = DropIndexAt(x, g_tl.dIdx); break;
        case 3: case 4: {
            if (g_tl.dType == SEL_CLIP) {
                VClip& c = g_proj.clips[g_tl.dIdx];
                MediaP md = MediaById(c.media);
                double maxOut = md && md->kind == MK_VIDEO ? md->dur : 3600;
                double minLen = 0.1 * c.speed;
                if (g_tl.drag == 3) {
                    if (md && md->kind == MK_IMAGE) c.out = std::max(minLen, g_tl.oClip.out - dt * c.speed);
                    else c.in = std::max(0.0, std::min(c.out - minLen, g_tl.oClip.in + dt * c.speed));
                } else {
                    double start = g_proj.ClipStart(g_tl.dIdx);
                    double endT = SnapTime(start + (g_tl.oClip.out - g_tl.oClip.in) / c.speed + dt, SEL_CLIP, g_tl.dIdx);
                    c.out = std::max(c.in + minLen, std::min(maxOut, c.in + (endT - start) * c.speed));
                }
            } else if (g_tl.dType == SEL_TEXT) {
                TextItem& t = g_proj.texts[g_tl.dIdx];
                double end0 = g_tl.oText.start + g_tl.oText.dur;
                if (g_tl.drag == 3) { t.start = std::max(0.0, std::min(end0 - 0.2, SnapTime(g_tl.oText.start + dt, SEL_TEXT, g_tl.dIdx))); t.dur = end0 - t.start; }
                else t.dur = std::max(0.2, SnapTime(end0 + dt, SEL_TEXT, g_tl.dIdx) - t.start);
            } else if (g_tl.dType == SEL_OVER) {
                Overlay& o = g_proj.overlays[g_tl.dIdx];
                const Overlay& oo = g_tl.oOver;
                MediaP md = MediaById(o.media);
                bool img = md && md->kind == MK_IMAGE;
                double mdur = md && !img ? md->dur : 3600;
                double minLen = 0.1;
                if (g_tl.drag == 3) {
                    double ns = SnapTime(oo.start + dt, SEL_OVER, g_tl.dIdx);
                    double d2 = std::min(oo.Dur() - minLen, ns - oo.start);
                    if (!img) d2 = std::max(-oo.in / oo.speed, d2);
                    if (oo.start + d2 < 0) d2 = -oo.start;
                    o.start = oo.start + d2;
                    if (img) o.out = oo.out - d2 * oo.speed; else o.in = oo.in + d2 * oo.speed;
                } else {
                    double ne = SnapTime(oo.start + oo.Dur() + dt, SEL_OVER, g_tl.dIdx);
                    o.out = std::max(o.in + minLen * o.speed, std::min(mdur, o.in + (ne - o.start) * o.speed));
                }
            } else {
                AudioItem& a = g_proj.audios[g_tl.dIdx];
                MediaP md = MediaById(a.media);
                double mdur = md ? md->dur : 3600;
                if (g_tl.drag == 3) {
                    double ns = SnapTime(g_tl.oAudio.start + dt, SEL_AUDIO, g_tl.dIdx);
                    double d2 = std::max(-g_tl.oAudio.in, std::min(g_tl.oAudio.out - g_tl.oAudio.in - 0.2, ns - g_tl.oAudio.start));
                    a.in = g_tl.oAudio.in + d2;
                    a.start = g_tl.oAudio.start + d2;
                    if (a.start < 0) { a.in -= a.start; a.start = 0; }
                } else {
                    double ne = SnapTime(g_tl.oAudio.start + g_tl.oAudio.Dur() + dt, SEL_AUDIO, g_tl.dIdx);
                    a.out = std::max(a.in + 0.2, std::min(mdur, a.in + (ne - a.start)));
                }
            }
            g_player.SetProject(g_proj);
            break;
        }
        case 5: {
            if (!g_tl.moved) break;
            if (g_tl.dType == SEL_TEXT) {
                TextItem& t = g_proj.texts[g_tl.dIdx];
                double ns = std::max(0.0, g_tl.oText.start + dt);
                double s1 = SnapTime(ns, SEL_TEXT, g_tl.dIdx);
                if (g_tl.snapX < 0) { double e1 = SnapTime(ns + t.dur, SEL_TEXT, g_tl.dIdx); if (g_tl.snapX >= 0) s1 = e1 - t.dur; }
                t.start = std::max(0.0, s1);
            } else if (g_tl.dType == SEL_OVER) {
                Overlay& o = g_proj.overlays[g_tl.dIdx];
                double ns = std::max(0.0, g_tl.oOver.start + dt);
                double s1 = SnapTime(ns, SEL_OVER, g_tl.dIdx);
                if (g_tl.snapX < 0) { double e1 = SnapTime(ns + o.Dur(), SEL_OVER, g_tl.dIdx); if (g_tl.snapX >= 0) s1 = e1 - o.Dur(); }
                o.start = std::max(0.0, s1);
            } else {
                AudioItem& a = g_proj.audios[g_tl.dIdx];
                double ns = std::max(0.0, g_tl.oAudio.start + dt);
                double s1 = SnapTime(ns, SEL_AUDIO, g_tl.dIdx);
                if (g_tl.snapX < 0) { double e1 = SnapTime(ns + a.Dur(), SEL_AUDIO, g_tl.dIdx); if (g_tl.snapX >= 0) s1 = e1 - a.Dur(); }
                a.start = std::max(0.0, s1);
            }
            g_player.SetProject(g_proj);
            break;
        }
        }
        // desplazar si se arrastra cerca del borde
        RECT rc;
        GetClientRect(h, &rc);
        if (x > rc.right - S(20)) { g_tl.scroll += S(15) / g_tl.pps; TL_UpdateScroll(); }
        else if (x < TL_Header() + S(10) && g_tl.scroll > 0) { g_tl.scroll -= S(15) / g_tl.pps; TL_UpdateScroll(); }
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        SetFocus(g_hWnd);
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        THit t = TL_Hit(x, y);
        g_tl.down = { x, y };
        g_tl.downT = TT(x);
        g_tl.moved = false;
        g_tl.dropIndex = -1;
        SetCapture(h);
        if (t.trans) { Select(SEL_CLIP, t.idx); ScrollPropsTo(C_TRANS); g_tl.drag = 0; ReleaseCapture(); return 0; }
        if (t.type == SEL_NONE) {
            g_tl.drag = 1;
            if (!t.ruler && x >= TL_Header()) Select(SEL_NONE, -1);
            if (x >= TL_Header()) g_player.Seek(std::max(0.0, TT(x)));
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        if (g_selType != t.type || g_selIdx != t.idx) Select(t.type, t.idx);
        g_tl.dType = t.type;
        g_tl.dIdx = t.idx;
        if (t.type == SEL_CLIP) g_tl.oClip = g_proj.clips[t.idx];
        else if (t.type == SEL_TEXT) g_tl.oText = g_proj.texts[t.idx];
        else if (t.type == SEL_OVER) g_tl.oOver = g_proj.overlays[t.idx];
        else g_tl.oAudio = g_proj.audios[t.idx];
        g_tl.drag = t.edge == 1 ? 3 : t.edge == 2 ? 4 : t.type == SEL_CLIP ? 2 : 5;
        if (g_tl.drag == 5) PushUndo();
        return 0;
    }
    case WM_LBUTTONUP: {
        if (GetCapture() == h) ReleaseCapture();
        int drag = g_tl.drag;
        g_tl.drag = 0;
        g_tl.snapX = -1;
        if (drag == 2 && g_tl.moved && g_tl.dropIndex >= 0) {
            int from = g_tl.dIdx, to = g_tl.dropIndex;
            if (to > from) --to;
            if (to != from) {
                PushUndo();
                VClip c = g_proj.clips[from];
                g_proj.clips.erase(g_proj.clips.begin() + from);
                g_proj.clips.insert(g_proj.clips.begin() + to, c);
                g_selIdx = to;
                g_msg = L"Clip movido";
            }
        } else if (drag == 1 && !g_tl.moved) {
            int x = GET_X_LPARAM(lp);
            if (x >= TL_Header()) g_player.Seek(std::max(0.0, TT(x)));
        }
        g_tl.dropIndex = -1;
        if (drag >= 2 && (g_tl.moved || drag == 5)) {
            if (drag == 5 && !g_tl.moved && !g_undo.empty()) g_undo.pop_back();   // fue un simple clic
            Changed();
        }
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        THit t = TL_Hit(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        if (t.type == SEL_TEXT) { Select(SEL_TEXT, t.idx); SetFocus(PC(T_EDIT)); SendMessageW(PC(T_EDIT), EM_SETSEL, 0, -1); }
        return 0;
    }
    case WM_RBUTTONUP: {
        THit t = TL_Hit(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ClientToScreen(h, &pt);
        TL_ContextMenu(pt, t);
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Vista previa (y mover textos con el ratón)
// ---------------------------------------------------------------------
static bool g_prevDrag = false;
static POINT g_prevDown;
static float g_prevOx = 0, g_prevOy = 0, g_prevOs = 1;
static int g_prevMode = 0;   // 1 texto, 2 mover capa, 3 tamaño de capa
static double g_prevD0 = 1;
static RECT OverScreenRect(int i) {
    RectD b = OverlayBoundsN(g_proj.overlays[i], g_proj.W, g_proj.H);
    int fw = g_frameRc.right - g_frameRc.left, fh = g_frameRc.bottom - g_frameRc.top;
    return { g_frameRc.left + (int)(b.x * fw), g_frameRc.top + (int)(b.y * fh), g_frameRc.left + (int)((b.x + b.w) * fw), g_frameRc.top + (int)((b.y + b.h) * fh) };
}
// ¿qué esquina de la capa seleccionada hay bajo el ratón?
static bool OverCornerAt(int x, int y) {
    if (g_selType != SEL_OVER || g_selIdx < 0) return false;
    RECT r = OverScreenRect(g_selIdx);
    int k = S(9);
    POINT cs[4] = { { r.left, r.top }, { r.right, r.top }, { r.left, r.bottom }, { r.right, r.bottom } };
    for (auto& p : cs) if (abs(x - p.x) <= k && abs(y - p.y) <= k) return true;
    return false;
}
static int OverAtPreview(int x, int y) {
    double t = Playhead();
    POINT pt = { x, y };
    if (g_selType == SEL_OVER && g_selIdx >= 0) { RECT r = OverScreenRect(g_selIdx); if (PtInRect(&r, pt)) return g_selIdx; }
    for (int i = (int)g_proj.overlays.size() - 1; i >= 0; --i) {
        auto& o = g_proj.overlays[i];
        if (t < o.start || t >= o.start + o.Dur()) continue;
        RECT r = OverScreenRect(i);
        if (PtInRect(&r, pt)) return i;
    }
    return -1;
}
static void PreviewResize() {
    RECT rc;
    GetClientRect(g_hPreview, &rc);
    int aw = rc.right - S(8), ah = rc.bottom - S(8);
    if (aw < 16 || ah < 16) return;
    double ar = (double)g_proj.W / g_proj.H;
    int w, h;
    if ((double)aw / ah > ar) { h = ah; w = (int)(h * ar); } else { w = aw; h = (int)(w / ar); }
    w &= ~1; h &= ~1;
    g_frameRc = { (rc.right - w) / 2, (rc.bottom - h) / 2, (rc.right - w) / 2 + w, (rc.bottom - h) / 2 + h };
    g_player.pw = w;
    g_player.ph = h;
    g_player.Refresh();
}
static int TextAtPreview(int x, int y) {
    double t = Playhead();
    int fw = g_frameRc.right - g_frameRc.left, fh = g_frameRc.bottom - g_frameRc.top;
    if (fw <= 0) return -1;
    double nx = (x - g_frameRc.left) / (double)fw, ny = (y - g_frameRc.top) / (double)fh;
    for (int i = (int)g_proj.texts.size() - 1; i >= 0; --i) {
        auto& ti = g_proj.texts[i];
        bool visible = t >= ti.start && t < ti.start + ti.dur;
        if (!visible && !(g_selType == SEL_TEXT && g_selIdx == i)) continue;
        RectD b = TextBounds(ti, g_proj.W, g_proj.H);
        if (nx >= b.x && nx <= b.x + b.w && ny >= b.y && ny <= b.y + b.h) return i;
    }
    return -1;
}
static LRESULT CALLBACK PreviewProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: PreviewResize(); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC dc = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HGDIOBJ ob = SelectObject(dc, bmp);
        FillR(dc, rc, RGB(8, 9, 12));
        {
            std::lock_guard<std::mutex> lk(g_player.outMx);
            const Dib& o = g_player.out;
            int fw = g_frameRc.right - g_frameRc.left, fh = g_frameRc.bottom - g_frameRc.top;
            if (o.px) {
                if (o.w == fw && o.h == fh) BitBlt(dc, g_frameRc.left, g_frameRc.top, fw, fh, o.dc, 0, 0, SRCCOPY);
                else { SetStretchBltMode(dc, HALFTONE); StretchBlt(dc, g_frameRc.left, g_frameRc.top, fw, fh, o.dc, 0, 0, o.w, o.h, SRCCOPY); }
            }
        }
        if (g_proj.clips.empty() && g_proj.texts.empty()) {
            Txt(dc, L"＋  Importa vídeos, fotos o música\n(botón «Importar» o arrastra archivos a la ventana)", g_frameRc, K_DIM, g_hFont, DT_CENTER | DT_VCENTER | DT_WORDBREAK);
            RECT t = g_frameRc;
            t.top = (t.top + t.bottom) / 2 - S(60);
            t.bottom = t.top + S(30);
            Txt(dc, L"🎬", t, K_ACCENT, g_hFontTitle, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (g_selType == SEL_OVER && g_selIdx >= 0) {   // marco de la capa con esquinas para cambiar el tamaño
            RECT r = OverScreenRect(g_selIdx);
            HPEN p = CreatePen(PS_SOLID, S(2), K_ACCENT);
            HGDIOBJ op = SelectObject(dc, p), obb = SelectObject(dc, GetStockObject(NULL_BRUSH));
            Rectangle(dc, r.left, r.top, r.right, r.bottom);
            SelectObject(dc, op);
            SelectObject(dc, obb);
            DeleteObject(p);
            int k = S(5);
            POINT cs[4] = { { r.left, r.top }, { r.right, r.top }, { r.left, r.bottom }, { r.right, r.bottom } };
            for (auto& q : cs) { RECT hb = { q.x - k, q.y - k, q.x + k, q.y + k }; RoundBox(dc, hb, RGB(255, 255, 255), K_ACCENT, S(3)); }
        }
        if (g_selType == SEL_TEXT && g_selIdx >= 0) {   // marco del texto seleccionado
            RectD b = TextBounds(g_proj.texts[g_selIdx], g_proj.W, g_proj.H);
            int fw = g_frameRc.right - g_frameRc.left, fh = g_frameRc.bottom - g_frameRc.top;
            RECT r = { g_frameRc.left + (int)(b.x * fw), g_frameRc.top + (int)(b.y * fh), g_frameRc.left + (int)((b.x + b.w) * fw), g_frameRc.top + (int)((b.y + b.h) * fh) };
            HPEN p = CreatePen(PS_DOT, 1, K_ACCENT);
            HGDIOBJ op = SelectObject(dc, p), obb = SelectObject(dc, GetStockObject(NULL_BRUSH));
            SetBkMode(dc, TRANSPARENT);
            Rectangle(dc, r.left, r.top, r.right, r.bottom);
            SelectObject(dc, op);
            SelectObject(dc, obb);
            DeleteObject(p);
        }
        BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, ob);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        SetFocus(g_hWnd);
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        g_prevDown = { x, y };
        if (OverCornerAt(x, y)) {   // cambiar tamaño desde una esquina
            auto& o = g_proj.overlays[g_selIdx];
            RECT r = OverScreenRect(g_selIdx);
            double cx = (r.left + r.right) / 2.0, cy = (r.top + r.bottom) / 2.0;
            g_prevD0 = std::max(4.0, hypot(x - cx, y - cy));
            g_prevOs = o.scale;
            g_prevMode = 3;
            g_prevDrag = true;
            PushUndo();
            SetCapture(h);
            return 0;
        }
        int i = TextAtPreview(x, y);
        if (i >= 0) {
            Select(SEL_TEXT, i);
            g_prevDrag = true;
            g_prevMode = 1;
            g_prevOx = g_proj.texts[i].x;
            g_prevOy = g_proj.texts[i].y;
            PushUndo();
            SetCapture(h);
            return 0;
        }
        int k = OverAtPreview(x, y);
        if (k >= 0) {
            if (g_selType != SEL_OVER || g_selIdx != k) Select(SEL_OVER, k);
            g_prevDrag = true;
            g_prevMode = 2;
            g_prevOx = g_proj.overlays[k].x;
            g_prevOy = g_proj.overlays[k].y;
            g_prevOs = g_proj.overlays[k].scale;
            PushUndo();
            SetCapture(h);
            return 0;
        }
        if (g_selType == SEL_TEXT || g_selType == SEL_OVER) Select(SEL_NONE, -1);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_prevDrag && g_selType == SEL_OVER && (g_prevMode == 2 || g_prevMode == 3)) {
            int fw = std::max(1, (int)(g_frameRc.right - g_frameRc.left)), fh = std::max(1, (int)(g_frameRc.bottom - g_frameRc.top));
            auto& o = g_proj.overlays[g_selIdx];
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (g_prevMode == 2) {
                o.x = std::max(-0.5f, std::min(1.5f, g_prevOx + (x - g_prevDown.x) / (float)fw));
                o.y = std::max(-0.5f, std::min(1.5f, g_prevOy + (y - g_prevDown.y) / (float)fh));
                if (fabs(o.x - 0.5f) < 0.012f) o.x = 0.5f;   // imán al centro
                if (fabs(o.y - 0.5f) < 0.008f) o.y = 0.5f;
            } else {
                double cx = g_frameRc.left + o.x * fw, cy = g_frameRc.top + o.y * fh;
                o.scale = (float)std::max(0.05, std::min(3.0, g_prevOs * hypot(x - cx, y - cy) / g_prevD0));
            }
            g_player.SetProject(g_proj);
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        if (g_prevDrag && g_selType == SEL_TEXT) {
            int fw = std::max(1, (int)(g_frameRc.right - g_frameRc.left)), fh = std::max(1, (int)(g_frameRc.bottom - g_frameRc.top));
            auto& t = g_proj.texts[g_selIdx];
            t.x = std::max(0.0f, std::min(1.0f, g_prevOx + (GET_X_LPARAM(lp) - g_prevDown.x) / (float)fw));
            t.y = std::max(0.0f, std::min(1.0f, g_prevOy + (GET_Y_LPARAM(lp) - g_prevDown.y) / (float)fh));
            if (fabs(t.x - 0.5f) < 0.012f) t.x = 0.5f;   // imán al centro
            g_player.SetProject(g_proj);
            InvalidateRect(h, nullptr, FALSE);
        } else {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (OverCornerAt(x, y)) { SetCursor(LoadCursor(nullptr, IDC_SIZENWSE)); return 0; }
            bool hit = TextAtPreview(x, y) >= 0 || OverAtPreview(x, y) >= 0;
            SetCursor(LoadCursor(nullptr, hit ? IDC_SIZEALL : IDC_ARROW));
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_prevDrag) {
            g_prevDrag = false;
            ReleaseCapture();
            bool same = false;
            if (g_prevMode == 1 && g_selType == SEL_TEXT) same = g_proj.texts[g_selIdx].x == g_prevOx && g_proj.texts[g_selIdx].y == g_prevOy;
            if (g_prevMode >= 2 && g_selType == SEL_OVER) { auto& o = g_proj.overlays[g_selIdx]; same = o.x == g_prevOx && o.y == g_prevOy && o.scale == g_prevOs; if (g_prevMode == 3) same = o.scale == g_prevOs; }
            if (same && !g_undo.empty()) g_undo.pop_back();
            g_prevMode = 0;
            Changed();
        }
        return 0;
    case WM_LBUTTONDBLCLK: if (g_player.playing) g_player.Pause(); else g_player.Play(); return 0;
    case WM_MOUSEWHEEL:   // rueda encima de la capa seleccionada = tamaño
        if (g_selType == SEL_OVER && g_selIdx >= 0) {
            PushUndo(9001);
            auto& o = g_proj.overlays[g_selIdx];
            o.scale = (float)std::max(0.05, std::min(3.0, o.scale * (GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1.08 : 1 / 1.08)));
            Changed();
        }
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Panel de propiedades (cambia según lo seleccionado)
// ---------------------------------------------------------------------
enum RowKind { RK_HEAD, RK_COMBO, RK_SLIDER, RK_CHECK, RK_CHECKS, RK_BUTTONS, RK_EDIT, RK_INFO, RK_SWATCH };
struct PRow { int modes; RowKind kind; std::vector<HWND> w; int h; int id; };
static std::vector<PRow> g_rows;
static std::set<HWND> g_heads, g_vals;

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
    PRow r = { modes, RK_SWATCH, {}, S(30), T_SW0 };
    for (int i = 0; i < 10; ++i) r.w.push_back(PMake(L"BUTTON", L"", BS_OWNERDRAW, T_SW0 + i));
    g_rows.push_back(r);
}

static void BuildProps() {
    std::vector<std::wstring> formats, speeds, presets, trans, fonts, anims;
    for (int i = 0; i < kFormatCount; ++i) formats.push_back(kFormats[i].name);
    for (double s : kSpeeds) speeds.push_back(Fmt(L"%gx", s) + (s == 1 ? L"  (normal)" : s < 1 ? L"  (cámara lenta)" : L""));
    for (int i = 0; i < kPresetCount; ++i) presets.push_back(kPresets[i].name);
    for (int i = 0; i < TR_COUNT; ++i) trans.push_back(kTransNames[i]);
    for (int i = 0; i < kFontCount; ++i) fonts.push_back(kFonts[i]);
    for (int i = 0; i < AN_COUNT; ++i) anims.push_back(kAnimNames[i]);
    // proyecto
    RHead(M_PROJ, L"PROYECTO");
    RCombo(M_PROJ, L"Formato", P_FORMAT, formats);
    RCombo(M_PROJ, L"Fotogramas", P_FPS, { L"24 fps", L"30 fps", L"60 fps" });
    RCombo(M_PROJ, L"Fondo", P_BG, { L"Negro", L"Desenfocado (rellena)", L"Blanco" });
    RCheck(M_PROJ, L"Marca de agua @tio.sistemas", P_WM);
    RInfo(M_PROJ, P_INFO, S(250));
    // clip
    RHead(M_CLIP, L"CLIP");
    RInfo(M_CLIP, C_NAME, S(36));
    RSlider(M_CLIP, L"Volumen", C_VOL, 0, 200);
    RCheck(M_CLIP, L"Silenciar este clip", C_MUTE);
    RCombo(M_CLIP, L"Velocidad", C_SPEED, speeds);
    RCombo(M_CLIP, L"Encuadre", C_FIT, { L"Encajar (entero)", L"Rellenar (recortar)" });
    RSlider(M_CLIP, L"Zoom", C_ZOOM, 50, 300);
    RSlider(M_CLIP, L"Posición X", C_PX, -100, 100);
    RSlider(M_CLIP, L"Posición Y", C_PY, -100, 100);
    RButtons(M_CLIP, { { L"⟳ Girar 90°", C_ROT }, { L"Restablecer", C_RESET } });
    RHead(M_CLIP, L"FILTROS Y AJUSTES");
    RCombo(M_CLIP, L"Estilo", C_PRESET, presets);
    RSlider(M_CLIP, L"Brillo", C_BRI, -100, 100);
    RSlider(M_CLIP, L"Contraste", C_CON, -100, 100);
    RSlider(M_CLIP, L"Saturación", C_SAT, -100, 100);
    RSlider(M_CLIP, L"Temperatura", C_WARM, -100, 100);
    RSlider(M_CLIP, L"Viñeta", C_VIG, 0, 100);
    RHead(M_CLIP, L"TRANSICIÓN DE ENTRADA");
    RCombo(M_CLIP, L"Tipo", C_TRANS, trans);
    RSlider(M_CLIP, L"Duración", C_TDUR, 2, 30);
    RInfo(M_CLIP, C_TNOTE, S(22));
    RButtons(M_CLIP, { { L"✂ Dividir", C_SPLIT }, { L"⧉ Duplicar", C_DUP }, { L"🗑 Eliminar", C_DEL } });
    // texto
    RHead(M_TEXT, L"TEXTO");
    REdit(M_TEXT, T_EDIT, S(70));
    RCombo(M_TEXT, L"Fuente", T_FONT, fonts);
    RSlider(M_TEXT, L"Tamaño", T_SIZE, 20, 200);
    RSwatch(M_TEXT);
    RButtons(M_TEXT, { { L"🎨 Otro color...", T_COLOR } });
    RChecks(M_TEXT, { { L"Negrita", T_BOLD }, { L"Contorno", T_OUT }, { L"Fondo", T_BOX } });
    RCombo(M_TEXT, L"Animación", T_ANIM, anims);
    RSlider(M_TEXT, L"Posición X", T_X, 0, 100);
    RSlider(M_TEXT, L"Posición Y", T_Y, 0, 100);
    RInfo(M_TEXT, T_INFO, S(40));
    RButtons(M_TEXT, { { L"⧉ Duplicar", T_DUP }, { L"🗑 Eliminar", T_DEL } });
    // superposición
    std::vector<std::wstring> oanims, chromas;
    for (int i = 0; i < OA_COUNT; ++i) oanims.push_back(kOverAnimNames[i]);
    for (int i = 0; i < CK_COUNT; ++i) chromas.push_back(kChromaNames[i]);
    RHead(M_OVER, L"SUPERPOSICIÓN (ENCIMA)");
    RInfo(M_OVER, O_NAME, S(36));
    RSlider(M_OVER, L"Tamaño", O_SCALE, 5, 200);
    RSlider(M_OVER, L"Posición X", O_X, -20, 120);
    RSlider(M_OVER, L"Posición Y", O_Y, -20, 120);
    RSlider(M_OVER, L"Opacidad", O_OPA, 0, 100);
    RButtons(M_OVER, { { L"⟳ Girar 90°", O_ROT }, { L"Centrar", O_RESET } });
    RButtons(M_OVER, { { L"⬆ Al frente", O_FRONT }, { L"⬇ Atrás", O_BACK } });
    RCheck(M_OVER, L"Borde blanco", O_BORDER);
    RCombo(M_OVER, L"Entrada", O_ANIM, oanims);
    RHead(M_OVER, L"QUITAR FONDO");
    RCombo(M_OVER, L"Croma", O_CHROMA, chromas);
    RSlider(M_OVER, L"Tolerancia", O_TOL, 0, 120);
    RHead(M_OVER, L"VÍDEO Y SONIDO");
    RCombo(M_OVER, L"Velocidad", O_SPEED, speeds);
    RSlider(M_OVER, L"Volumen", O_VOL, 0, 200);
    RCheck(M_OVER, L"Silenciar esta capa", O_MUTE);
    RButtons(M_OVER, { { L"⇩ Pasar a la pista principal", O_TOMAIN } });
    RButtons(M_OVER, { { L"✂ Dividir", O_SPLIT }, { L"⧉ Duplicar", O_DUP }, { L"🗑 Eliminar", O_DEL } });
    // audio
    RHead(M_AUDIO, L"MÚSICA / AUDIO");
    RInfo(M_AUDIO, A_NAME, S(36));
    RSlider(M_AUDIO, L"Volumen", A_VOL, 0, 200);
    RSlider(M_AUDIO, L"Aparecer", A_FIN, 0, 100);
    RSlider(M_AUDIO, L"Desvanecer", A_FOUT, 0, 100);
    RButtons(M_AUDIO, { { L"⧉ Duplicar", A_DUP }, { L"🗑 Eliminar", A_DEL } });
}

static void LayoutProps() {
    RECT rc;
    GetClientRect(g_hProps, &rc);
    int W = rc.right, pad = S(10), lw = S(88), vw = S(46), gap = S(5);
    int y = S(6) - g_propScroll;
    HDWP dw = BeginDeferWindowPos((int)g_rows.size() * 3);
    for (auto& r : g_rows) {
        bool vis = (r.modes & g_propMode) != 0;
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
            int n = (int)r.w.size(), g2 = r.kind == RK_SWATCH ? S(2) : S(6);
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
    InvalidateRect(g_hProps, nullptr, TRUE);
}
static void SetPropScroll(int v) {
    RECT rc;
    GetClientRect(g_hProps, &rc);
    v = std::max(0, std::min(v, g_propTotal - (int)rc.bottom));
    if (v == g_propScroll) return;
    g_propScroll = v;
    LayoutProps();
}
static void ScrollPropsTo(int id) {
    int y = 0;
    for (auto& r : g_rows) {
        if (!(r.modes & g_propMode)) continue;
        if (r.id == id) break;
        y += r.h + S(5);
    }
    SetPropScroll(std::max(0, y - S(60)));
}

static void SetSl(int id, int v) {
    SendMessageW(PC(id), TBM_SETPOS, TRUE, v);
    InvalidateRect(PC(id), nullptr, FALSE);
}
static int GetSl(int id) { return (int)SendMessageW(PC(id), TBM_GETPOS, 0, 0); }
static void SetVal(int id, const std::wstring& s) { SetWindowTextW(PC(id + VAL_OFFSET), s.c_str()); }
static void SetCombo(int id, int i) { SendMessageW(PC(id), CB_SETCURSEL, i, 0); }
static void SetChk(int id, bool on) { SendMessageW(PC(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }

static void UpdateValueLabels() {
    SetVal(C_VOL, Fmt(L"%d%%", GetSl(C_VOL)));
    SetVal(C_ZOOM, Fmt(L"%d%%", GetSl(C_ZOOM)));
    SetVal(C_PX, Fmt(L"%d", GetSl(C_PX)));
    SetVal(C_PY, Fmt(L"%d", GetSl(C_PY)));
    for (int id : { C_BRI, C_CON, C_SAT, C_WARM, C_VIG }) SetVal(id, Fmt(L"%+d", GetSl(id)));
    SetVal(C_VIG, Fmt(L"%d", GetSl(C_VIG)));
    SetVal(C_TDUR, Fmt(L"%.1f s", GetSl(C_TDUR) / 10.0));
    SetVal(T_SIZE, Fmt(L"%d", GetSl(T_SIZE)));
    SetVal(T_X, Fmt(L"%d%%", GetSl(T_X)));
    SetVal(T_Y, Fmt(L"%d%%", GetSl(T_Y)));
    SetVal(A_VOL, Fmt(L"%d%%", GetSl(A_VOL)));
    SetVal(O_SCALE, Fmt(L"%d%%", GetSl(O_SCALE)));
    SetVal(O_X, Fmt(L"%d%%", GetSl(O_X)));
    SetVal(O_Y, Fmt(L"%d%%", GetSl(O_Y)));
    SetVal(O_OPA, Fmt(L"%d%%", GetSl(O_OPA)));
    SetVal(O_TOL, Fmt(L"%d", GetSl(O_TOL)));
    SetVal(O_VOL, Fmt(L"%d%%", GetSl(O_VOL)));
    SetVal(A_FIN, Fmt(L"%.1f s", GetSl(A_FIN) / 10.0));
    SetVal(A_FOUT, Fmt(L"%.1f s", GetSl(A_FOUT) / 10.0));
}

static void SyncProps() {
    g_syncing = true;
    int mode = g_selType == SEL_CLIP ? M_CLIP : g_selType == SEL_TEXT ? M_TEXT : g_selType == SEL_AUDIO ? M_AUDIO : g_selType == SEL_OVER ? M_OVER : M_PROJ;
    if (mode != g_propMode) { g_propMode = mode; g_propScroll = 0; }
    if (mode == M_PROJ) {
        SetCombo(P_FORMAT, g_proj.FormatIndex());
        SetCombo(P_FPS, g_proj.fps <= 24 ? 0 : g_proj.fps <= 30 ? 1 : 2);
        SetCombo(P_BG, g_proj.bg);
        SetChk(P_WM, g_proj.watermark);
        int vids = 0, photos = 0;
        for (auto& c : g_proj.clips) { MediaP m = MediaById(c.media); if (m && m->kind == MK_IMAGE) ++photos; else ++vids; }
        std::wstring info = Fmt(L"Duración: %s\r\n%d vídeo(s) · %d foto(s) · %d encima · %d texto(s) · %d audio(s)\r\n\r\n", FmtTC(g_proj.Duration()).c_str(), vids, photos, (int)g_proj.overlays.size(), (int)g_proj.texts.size(), (int)g_proj.audios.size());
        info += L"CÓMO SE USA\r\n"
                L"1. «Importar» (o arrastra archivos a la ventana).\r\n"
                L"2. Doble clic o arrastra a la línea de tiempo.\r\n"
                L"3. Clic en un clip para editarlo aquí.\r\n"
                L"4. Ctrl+B corta en el cabezal · Supr borra.\r\n"
                L"5. «T Texto» para títulos; muévelos en la vista previa.\r\n"
                L"   «▣ Encima» pone un vídeo/foto sobre el principal.\r\n"
                L"6. «Exportar» cuando esté listo.\r\n\r\n"
                L"Espacio = reproducir · ←/→ = fotograma · Ctrl+Z deshacer";
        SetWindowTextW(PC(P_INFO), info.c_str());
    } else if (mode == M_CLIP) {
        const VClip& c = g_proj.clips[g_selIdx];
        MediaP m = MediaById(c.media);
        SetWindowTextW(PC(C_NAME), ((m ? m->name : L"?") + Fmt(L"\r\nClip %d de %d · ", g_selIdx + 1, (int)g_proj.clips.size()) + FmtTC(c.Dur()) + (m && m->kind == MK_VIDEO ? L" (de " + FmtTC(m->dur) + L")" : L"")).c_str());
        SetSl(C_VOL, (int)(c.vol * 100));
        SetChk(C_MUTE, c.mute);
        int si = 3;
        for (int i = 0; i < 9; ++i) if (fabs(kSpeeds[i] - c.speed) < 1e-3) si = i;
        SetCombo(C_SPEED, si);
        SetCombo(C_FIT, c.fit);
        SetSl(C_ZOOM, (int)(c.zoom * 100));
        SetSl(C_PX, (int)(c.px * 200));
        SetSl(C_PY, (int)(c.py * 200));
        SetCombo(C_PRESET, c.flt.preset);
        SetSl(C_BRI, c.flt.bright);
        SetSl(C_CON, c.flt.contrast);
        SetSl(C_SAT, c.flt.sat);
        SetSl(C_WARM, c.flt.warmth);
        SetSl(C_VIG, c.flt.vignette);
        SetCombo(C_TRANS, c.trans);
        SetSl(C_TDUR, (int)(c.transDur * 10 + 0.5));
        bool first = g_selIdx == 0;
        EnableWindow(PC(C_TRANS), !first);
        EnableWindow(PC(C_TDUR), !first && c.trans != TR_NONE);
        SetWindowTextW(PC(C_TNOTE), first ? L"El primer clip no tiene clip anterior" : L"Se mezcla con el final del clip anterior");
        bool hasAudio = m && m->hasAudio;
        EnableWindow(PC(C_VOL), hasAudio);
        EnableWindow(PC(C_MUTE), hasAudio);
    } else if (mode == M_TEXT) {
        const TextItem& t = g_proj.texts[g_selIdx];
        wchar_t cur[4096];
        GetWindowTextW(PC(T_EDIT), cur, 4096);
        if (t.text != cur) SetWindowTextW(PC(T_EDIT), t.text.c_str());
        SetCombo(T_FONT, t.font);
        SetSl(T_SIZE, (int)(t.size * 1000 + 0.5));
        SetChk(T_BOLD, t.bold);
        SetChk(T_OUT, t.outline);
        SetChk(T_BOX, t.box);
        SetCombo(T_ANIM, t.anim);
        SetSl(T_X, (int)(t.x * 100 + 0.5));
        SetSl(T_Y, (int)(t.y * 100 + 0.5));
        SetWindowTextW(PC(T_INFO), (L"Desde " + FmtTC(t.start) + L" durante " + FmtTC(t.dur) + L"\r\nAlarga o mueve el texto en la línea de tiempo").c_str());
        for (int i = 0; i < 10; ++i) InvalidateRect(PC(T_SW0 + i), nullptr, FALSE);
    } else if (mode == M_OVER) {
        const Overlay& o = g_proj.overlays[g_selIdx];
        MediaP m = MediaById(o.media);
        SetWindowTextW(PC(O_NAME), ((m ? m->name : L"?") + L"\r\nDesde " + FmtTC(o.start) + L" · dura " + FmtTC(o.Dur()) + Fmt(L" · capa %d de %d", g_selIdx + 1, (int)g_proj.overlays.size())).c_str());
        SetSl(O_SCALE, (int)(o.scale * 100 + 0.5));
        SetSl(O_X, (int)(o.x * 100 + 0.5));
        SetSl(O_Y, (int)(o.y * 100 + 0.5));
        SetSl(O_OPA, (int)(o.opacity * 100 + 0.5));
        SetChk(O_BORDER, o.border);
        SetCombo(O_ANIM, o.anim);
        SetCombo(O_CHROMA, o.chroma);
        SetSl(O_TOL, o.tol);
        EnableWindow(PC(O_TOL), o.chroma != CK_NONE);
        int si = 3;
        for (int i = 0; i < 9; ++i) if (fabs(kSpeeds[i] - o.speed) < 1e-3) si = i;
        SetCombo(O_SPEED, si);
        SetSl(O_VOL, (int)(o.vol * 100));
        SetChk(O_MUTE, o.mute);
        bool hasAudio = m && m->hasAudio;
        EnableWindow(PC(O_VOL), hasAudio);
        EnableWindow(PC(O_MUTE), hasAudio);
        EnableWindow(PC(O_SPEED), m && m->kind == MK_VIDEO);
        EnableWindow(PC(O_FRONT), g_selIdx < (int)g_proj.overlays.size() - 1);
        EnableWindow(PC(O_BACK), g_selIdx > 0);
    } else {
        const AudioItem& a = g_proj.audios[g_selIdx];
        MediaP m = MediaById(a.media);
        SetWindowTextW(PC(A_NAME), ((m ? m->name : L"?") + L"\r\nDesde " + FmtTC(a.start) + L" · dura " + FmtTC(a.Dur())).c_str());
        SetSl(A_VOL, (int)(a.vol * 100));
        SetSl(A_FIN, (int)(a.fadeIn * 10 + 0.5));
        SetSl(A_FOUT, (int)(a.fadeOut * 10 + 0.5));
    }
    UpdateValueLabels();
    LayoutProps();
    g_syncing = false;
}

static void OnPropChange(int id, int code) {
    if (g_syncing) return;
    bool resync = false;
    if (g_propMode == M_PROJ) {
        if (id == P_FORMAT && code == CBN_SELCHANGE) { PushUndo(); int f = std::max(0, (int)SendMessageW(PC(P_FORMAT), CB_GETCURSEL, 0, 0)); g_proj.W = kFormats[f].w; g_proj.H = kFormats[f].h; SetCombo(P_FORMAT, f); SendMessageW(g_hFormat, CB_SETCURSEL, f, 0); PreviewResize(); }
        else if (id == P_FPS && code == CBN_SELCHANGE) { PushUndo(); static const int f[] = { 24, 30, 60 }; g_proj.fps = f[std::max(0, (int)SendMessageW(PC(P_FPS), CB_GETCURSEL, 0, 0))]; }
        else if (id == P_BG && code == CBN_SELCHANGE) { PushUndo(); g_proj.bg = std::max(0, (int)SendMessageW(PC(P_BG), CB_GETCURSEL, 0, 0)); }
        else if (id == P_WM) { PushUndo(); g_proj.watermark = Checked(PC(P_WM)); }
        else return;
        Changed(false);
        return;
    }
    if (g_propMode == M_CLIP && g_selType == SEL_CLIP) {
        VClip& c = g_proj.clips[g_selIdx];
        switch (id) {
        case C_VOL: PushUndo(id); c.vol = GetSl(C_VOL) / 100.0f; break;
        case C_MUTE: PushUndo(); c.mute = Checked(PC(C_MUTE)); break;
        case C_SPEED: if (code != CBN_SELCHANGE) return; PushUndo(); c.speed = kSpeeds[std::max(0, (int)SendMessageW(PC(C_SPEED), CB_GETCURSEL, 0, 0))]; resync = true; break;
        case C_FIT: if (code != CBN_SELCHANGE) return; PushUndo(); c.fit = (int)SendMessageW(PC(C_FIT), CB_GETCURSEL, 0, 0); break;
        case C_ZOOM: PushUndo(id); c.zoom = GetSl(C_ZOOM) / 100.0f; break;
        case C_PX: PushUndo(id); c.px = GetSl(C_PX) / 200.0f; break;
        case C_PY: PushUndo(id); c.py = GetSl(C_PY) / 200.0f; break;
        case C_ROT: PushUndo(); c.rotate = (c.rotate + 90) % 360; break;
        case C_RESET: PushUndo(); c.zoom = 1; c.px = c.py = 0; c.rotate = 0; resync = true; break;
        case C_PRESET: {
            if (code != CBN_SELCHANGE) return;
            PushUndo();
            int p = std::max(0, (int)SendMessageW(PC(C_PRESET), CB_GETCURSEL, 0, 0));
            c.flt = { kPresets[p].bright, kPresets[p].contrast, kPresets[p].sat, kPresets[p].warmth, kPresets[p].vignette, p };
            resync = true;
            break;
        }
        case C_BRI: PushUndo(id); c.flt.bright = GetSl(id); break;
        case C_CON: PushUndo(id); c.flt.contrast = GetSl(id); break;
        case C_SAT: PushUndo(id); c.flt.sat = GetSl(id); break;
        case C_WARM: PushUndo(id); c.flt.warmth = GetSl(id); break;
        case C_VIG: PushUndo(id); c.flt.vignette = GetSl(id); break;
        case C_TRANS: if (code != CBN_SELCHANGE) return; PushUndo(); c.trans = (int)SendMessageW(PC(C_TRANS), CB_GETCURSEL, 0, 0); resync = true; break;
        case C_TDUR: PushUndo(id); c.transDur = GetSl(id) / 10.0; break;
        case C_SPLIT: SplitAtPlayhead(); return;
        case C_DUP: DuplicateSel(); return;
        case C_DEL: DeleteSel(); return;
        default: return;
        }
    } else if (g_propMode == M_TEXT && g_selType == SEL_TEXT) {
        TextItem& t = g_proj.texts[g_selIdx];
        if (id >= T_SW0 && id < T_SW0 + 10) { PushUndo(); t.color = kSwatch[id - T_SW0]; for (int i = 0; i < 10; ++i) InvalidateRect(PC(T_SW0 + i), nullptr, FALSE); }
        else switch (id) {
        case T_EDIT: {
            if (code != EN_CHANGE) return;
            int n = GetWindowTextLengthW(PC(T_EDIT));
            std::wstring s(n + 1, 0);
            GetWindowTextW(PC(T_EDIT), &s[0], n + 1);
            s.resize(n);
            if (s == t.text) return;
            PushUndo(id);
            t.text = s;
            break;
        }
        case T_FONT: if (code != CBN_SELCHANGE) return; PushUndo(); t.font = (int)SendMessageW(PC(T_FONT), CB_GETCURSEL, 0, 0); break;
        case T_SIZE: PushUndo(id); t.size = GetSl(T_SIZE) / 1000.0f; break;
        case T_COLOR: {
            static COLORREF custom[16] = {};
            CHOOSECOLORW cc = { sizeof(cc) };
            cc.hwndOwner = g_hWnd;
            cc.rgbResult = t.color;
            cc.lpCustColors = custom;
            cc.Flags = CC_FULLOPEN | CC_RGBINIT;
            if (!ChooseColorW(&cc)) return;
            PushUndo();
            g_proj.texts[g_selIdx].color = cc.rgbResult;
            break;
        }
        case T_BOLD: PushUndo(); t.bold = Checked(PC(T_BOLD)); break;
        case T_OUT: PushUndo(); t.outline = Checked(PC(T_OUT)); break;
        case T_BOX: PushUndo(); t.box = Checked(PC(T_BOX)); break;
        case T_ANIM: if (code != CBN_SELCHANGE) return; PushUndo(); t.anim = (int)SendMessageW(PC(T_ANIM), CB_GETCURSEL, 0, 0); break;
        case T_X: PushUndo(id); t.x = GetSl(T_X) / 100.0f; break;
        case T_Y: PushUndo(id); t.y = GetSl(T_Y) / 100.0f; break;
        case T_DUP: DuplicateSel(); return;
        case T_DEL: DeleteSel(); return;
        default: return;
        }
    } else if (g_propMode == M_OVER && g_selType == SEL_OVER) {
        Overlay& o = g_proj.overlays[g_selIdx];
        switch (id) {
        case O_SCALE: PushUndo(id); o.scale = GetSl(O_SCALE) / 100.0f; break;
        case O_X: PushUndo(id); o.x = GetSl(O_X) / 100.0f; break;
        case O_Y: PushUndo(id); o.y = GetSl(O_Y) / 100.0f; break;
        case O_OPA: PushUndo(id); o.opacity = GetSl(O_OPA) / 100.0f; break;
        case O_ROT: PushUndo(); o.rotate = (o.rotate + 90) % 360; break;
        case O_RESET: PushUndo(); o.x = 0.5f; o.y = 0.5f; o.rotate = 0; resync = true; break;
        case O_FRONT: case O_BACK: {
            int j = g_selIdx + (id == O_FRONT ? 1 : -1);
            if (j < 0 || j >= (int)g_proj.overlays.size()) return;
            PushUndo();
            std::swap(g_proj.overlays[g_selIdx], g_proj.overlays[j]);
            g_selIdx = j;
            g_msg = id == O_FRONT ? L"Capa al frente" : L"Capa hacia atrás";
            resync = true;
            break;
        }
        case O_BORDER: PushUndo(); o.border = Checked(PC(O_BORDER)); break;
        case O_ANIM: if (code != CBN_SELCHANGE) return; PushUndo(); o.anim = (int)SendMessageW(PC(O_ANIM), CB_GETCURSEL, 0, 0); break;
        case O_CHROMA: if (code != CBN_SELCHANGE) return; PushUndo(); o.chroma = (int)SendMessageW(PC(O_CHROMA), CB_GETCURSEL, 0, 0); resync = true; break;
        case O_TOL: PushUndo(id); o.tol = GetSl(O_TOL); break;
        case O_SPEED: if (code != CBN_SELCHANGE) return; PushUndo(); o.speed = kSpeeds[std::max(0, (int)SendMessageW(PC(O_SPEED), CB_GETCURSEL, 0, 0))]; resync = true; break;
        case O_VOL: PushUndo(id); o.vol = GetSl(O_VOL) / 100.0f; break;
        case O_MUTE: PushUndo(); o.mute = Checked(PC(O_MUTE)); break;
        case O_TOMAIN: MoveBetweenTracks(); return;
        case O_SPLIT: SplitAtPlayhead(); return;
        case O_DUP: DuplicateSel(); return;
        case O_DEL: DeleteSel(); return;
        default: return;
        }
    } else if (g_propMode == M_AUDIO && g_selType == SEL_AUDIO) {
        AudioItem& a = g_proj.audios[g_selIdx];
        switch (id) {
        case A_VOL: PushUndo(id); a.vol = GetSl(A_VOL) / 100.0f; break;
        case A_FIN: PushUndo(id); a.fadeIn = std::min(GetSl(A_FIN) / 10.0, a.Dur() / 2); break;
        case A_FOUT: PushUndo(id); a.fadeOut = std::min(GetSl(A_FOUT) / 10.0, a.Dur() / 2); break;
        case A_DUP: DuplicateSel(); return;
        case A_DEL: DeleteSel(); return;
        default: return;
        }
    } else return;
    UpdateValueLabels();
    Changed(resync);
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
    case WM_COMMAND: OnPropChange(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_HSCROLL: if (lp) OnPropChange(GetDlgCtrlID((HWND)lp), 0); return 0;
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
        if (GetDlgCtrlID(c) == C_NAME || GetDlgCtrlID(c) == A_NAME || GetDlgCtrlID(c) == O_NAME) { SetTextColor(dc, K_TEXT); SetBkColor(dc, K_BG); return (LRESULT)g_kBg; }
        return DarkCtlColor(m, wp, lp);
    }
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(m, wp, lp);
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Guardar / abrir / nuevo
// ---------------------------------------------------------------------
static void UpdateTitle() {
    std::wstring name = g_projPath.empty() ? L"Proyecto sin título" : FileNameOf(g_projPath);
    std::wstring t = L"Editor de vídeo \u2014 " + name + (g_dirty ? L" *" : L"") + L"   \u00b7   " + kCredit;
    SetWindowTextW(g_hWnd, t.c_str());
}
static bool SaveProject(bool saveAs) {
    std::wstring path = g_projPath;
    if (saveAs || path.empty()) {
        wchar_t buf[MAX_PATH * 2] = L"Mi video.evproj";
        OPENFILENAMEW of = { sizeof(of) };
        of.hwndOwner = g_hWnd;
        of.lpstrFilter = L"Proyecto del Editor (*.evproj)\0*.evproj\0";
        of.lpstrFile = buf;
        of.nMaxFile = MAX_PATH * 2;
        of.lpstrDefExt = L"evproj";
        of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        if (!GetSaveFileNameW(&of)) return false;
        path = buf;
    }
    std::string u = "\xEF\xBB\xBF" + WToUtf8(SaveProjectText(g_proj));
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr) && w == u.size();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (!ok) { MessageBoxW(g_hWnd, L"No se pudo guardar el proyecto.", L"Editor de vídeo", MB_ICONWARNING); return false; }
    g_projPath = path;
    g_dirty = false;
    g_msg = L"Proyecto guardado: " + FileNameOf(path);
    UpdateTitle();
    UpdateStatus();
    return true;
}
static bool AskSave() {
    if (!g_dirty || (g_proj.clips.empty() && g_proj.texts.empty() && g_proj.audios.empty())) return true;
    int r = MessageBoxW(g_hWnd, L"¿Guardar los cambios del proyecto?", L"Editor de vídeo", MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return false;
    if (r == IDYES) return SaveProject(false);
    return true;
}
static void LoadProjectFile(const std::wstring& path) {
    std::wstring text = ReadTextFile(path), err;
    Project p;
    std::vector<MediaP> load;
    if (!LoadProjectText(text, p, load, err)) { MessageBoxW(g_hWnd, (L"No se pudo abrir: " + err).c_str(), L"Editor de vídeo", MB_ICONWARNING); return; }
    for (auto& m : load) { LibUpdate(m); g_loader.Add(m); }
    { std::lock_guard<std::mutex> lk(g_mediaMx); for (auto& m : g_media) if (LibIndexOf(m->id) < 0) LibUpdate(m); }
    g_proj = p;
    g_undo.clear();
    g_redo.clear();
    g_projPath = path;
    g_selType = SEL_NONE;
    g_selIdx = -1;
    SendMessageW(g_hFormat, CB_SETCURSEL, g_proj.FormatIndex(), 0);
    PreviewResize();
    g_player.Seek(0);
    Changed();
    g_dirty = false;
    UpdateTitle();
    TL_Fit();
    if (!err.empty()) MessageBoxW(g_hWnd, err.c_str(), L"Faltan archivos", MB_ICONWARNING);
    g_msg = L"Proyecto abierto: " + FileNameOf(path);
    UpdateStatus();
}
static void OpenProjectDialog() {
    if (!AskSave()) return;
    wchar_t buf[MAX_PATH * 2] = L"";
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = L"Proyecto del Editor (*.evproj)\0*.evproj\0";
    of.lpstrFile = buf;
    of.nMaxFile = MAX_PATH * 2;
    of.Flags = OFN_FILEMUSTEXIST;
    if (GetOpenFileNameW(&of)) LoadProjectFile(buf);
}
static void NewProject() {
    if (!AskSave()) return;
    int W = g_proj.W, H = g_proj.H;
    g_proj = Project();
    g_proj.W = W;
    g_proj.H = H;
    g_undo.clear();
    g_redo.clear();
    g_projPath.clear();
    g_selType = SEL_NONE;
    g_selIdx = -1;
    g_player.Seek(0);
    Changed();
    g_dirty = false;
    UpdateTitle();
    g_msg = L"Proyecto nuevo";
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  Exportar (ventana con progreso)
// ---------------------------------------------------------------------
struct ExportUI { HWND dlg, quality, path, browse, go, cancel, open, folder, status; ExportJob* job; std::thread th; bool running, finished; RECT bar; } g_ex;
static std::wstring DefaultExportPath() {
    PWSTR p = nullptr;
    std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &p)) && p) d = p;
    if (p) CoTaskMemFree(p);
    if (d.empty()) d = ExpandEnv(L"%USERPROFILE%\\Videos");
    d += L"\\EditorVideo";
    SHCreateDirectoryExW(nullptr, d.c_str(), nullptr);
    std::wstring base = g_projPath.empty() ? L"Video" : StripExe(FileNameOf(g_projPath)).substr(0, FileNameOf(g_projPath).rfind(L'.'));
    return d + L"\\" + base + L"_" + NowStamp() + L".mp4";
}
static LRESULT CALLBACK ExportProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: { RECT rc; GetClientRect(h, &rc); FillRect((HDC)wp, &rc, g_kBg); return 1; }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT b = g_ex.bar;
        RoundBox(dc, b, K_INPUT, K_BORDER, S(8));
        if (g_ex.job && g_ex.job->total > 0) {
            double f = (double)g_ex.job->frame / g_ex.job->total;
            RECT fr = b;
            fr.right = b.left + (int)((b.right - b.left) * f);
            if (fr.right > fr.left + S(4)) RoundBox(dc, fr, g_ex.finished && !g_ex.job->ok ? K_RED : K_ACCENT, K_ACCENT, S(8));
            Txt(dc, Fmt(L"%.0f%%", f * 100), b, RGB(255, 255, 255), g_hFontBold, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        if (g_ex.job) {
            InvalidateRect(h, &g_ex.bar, FALSE);
            if (g_ex.running && !g_ex.finished) {
                int f = g_ex.job->frame, t = g_ex.job->total;
                static ULONGLONG t0 = 0;
                if (f <= 1) t0 = GetTickCount64();
                double el = (GetTickCount64() - t0) / 1000.0, eta = f > 5 ? el / f * (t - f) : 0;
                SetWindowTextW(g_ex.status, Fmt(L"Fotograma %d de %d   ·   quedan unos %s", f, t, FmtTC(eta, false).c_str()).c_str());
            }
            if (g_ex.running && g_ex.job->done) {
                g_ex.running = false;
                g_ex.finished = true;
                if (g_ex.th.joinable()) g_ex.th.join();
                WIN32_FILE_ATTRIBUTE_DATA fa = {};
                double size = GetFileAttributesExW(g_ex.job->file.c_str(), GetFileExInfoStandard, &fa) ? (double)(((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) : 0;
                if (g_ex.job->ok) {
                    SetWindowTextW(g_ex.status, (L"✔ Listo en " + FmtTC(g_ex.job->secs, false) + L"  ·  " + FormatBytes(size) + L"  ·  " + g_ex.job->codec).c_str());
                    ShowWindow(g_ex.open, SW_SHOW);
                    ShowWindow(g_ex.folder, SW_SHOW);
                    MessageBeep(MB_OK);
                    g_msg = L"Exportado: " + FileNameOf(g_ex.job->file);
                } else SetWindowTextW(g_ex.status, (L"✖ No se pudo exportar: " + g_ex.job->err).c_str());
                SetWindowTextW(g_ex.cancel, L"Cerrar");
                EnableWindow(g_ex.go, TRUE);
                SetWindowTextW(g_ex.go, L"Exportar otra vez");
            }
        }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case 11: {   // examinar
            wchar_t buf[MAX_PATH * 2];
            GetWindowTextW(g_ex.path, buf, MAX_PATH * 2);
            OPENFILENAMEW of = { sizeof(of) };
            of.hwndOwner = h;
            of.lpstrFilter = L"Vídeo MP4 (*.mp4)\0*.mp4\0";
            of.lpstrFile = buf;
            of.nMaxFile = MAX_PATH * 2;
            of.lpstrDefExt = L"mp4";
            of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
            if (GetSaveFileNameW(&of)) SetWindowTextW(g_ex.path, buf);
            return 0;
        }
        case 12: {   // exportar
            if (g_ex.running) return 0;
            wchar_t buf[MAX_PATH * 2];
            GetWindowTextW(g_ex.path, buf, MAX_PATH * 2);
            std::wstring file = TrimSpaces(buf);
            if (file.empty()) return 0;
            if (file.size() < 4 || !EqualsI(file.substr(file.size() - 4), L".mp4")) file += L".mp4";
            SHCreateDirectoryExW(nullptr, DirOf(file).c_str(), nullptr);
            delete g_ex.job;
            g_ex.job = new ExportJob();
            g_ex.job->p = g_proj;
            g_ex.job->file = file;
            g_ex.job->quality = std::max(0, (int)SendMessageW(g_ex.quality, CB_GETCURSEL, 0, 0));
            g_ex.running = true;
            g_ex.finished = false;
            EnableWindow(g_ex.go, FALSE);
            ShowWindow(g_ex.open, SW_HIDE);
            ShowWindow(g_ex.folder, SW_HIDE);
            SetWindowTextW(g_ex.cancel, L"Cancelar");
            SetWindowTextW(g_ex.status, L"Preparando...");
            g_ex.th = std::thread(RunExport, g_ex.job);
            return 0;
        }
        case 13: case IDCANCEL:
            if (g_ex.running) { g_ex.job->cancel = true; SetWindowTextW(g_ex.status, L"Cancelando..."); return 0; }
            PostMessageW(h, WM_CLOSE, 0, 0);
            return 0;
        case 14: if (g_ex.job) ShellExecuteW(h, L"open", g_ex.job->file.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return 0;
        case 15: if (g_ex.job) OpenInExplorer(g_ex.job->file); return 0;
        }
        return 0;
    case WM_DRAWITEM: DrawButton((DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_CTLCOLORSTATIC: if ((HWND)lp == g_ex.status) { SetTextColor((HDC)wp, K_CYAN); SetBkColor((HDC)wp, K_BG); return (LRESULT)g_kBg; } return DarkCtlColor(m, wp, lp);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(m, wp, lp);
    case WM_CLOSE:
        if (g_ex.running) { g_ex.job->cancel = true; if (g_ex.th.joinable()) g_ex.th.join(); g_ex.running = false; }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: g_ex.dlg = nullptr; return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void ExportDialog() {
    if (g_proj.Duration() <= 0) { MessageBoxW(g_hWnd, L"Añade algún clip, texto o música antes de exportar.", L"Exportar", MB_ICONINFORMATION); return; }
    g_player.Pause();
    int W = S(560), H = S(300);
    RECT mr;
    GetWindowRect(g_hWnd, &mr);
    g_ex = {};
    g_ex.dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"EVExport", L"Exportar vídeo", WS_POPUP | WS_CAPTION | WS_SYSMENU, (mr.left + mr.right - W) / 2, (mr.top + mr.bottom - H) / 2, W, H, g_hWnd, nullptr, g_hInst, nullptr);
    RECT cr;
    GetClientRect(g_ex.dlg, &cr);
    int p = S(16), w = cr.right - 2 * p, y = p;
    auto mk = [&](const wchar_t* cls, const wchar_t* t, DWORD style, int id, int x, int yy, int cw, int ch, DWORD ex = 0) {
        HWND c = CreateWindowExW(ex, cls, t, WS_CHILD | WS_VISIBLE | style, x, yy, cw, ch, g_ex.dlg, (HMENU)(INT_PTR)id, g_hInst, nullptr);
        SendMessageW(c, WM_SETFONT, (WPARAM)g_hFont, TRUE);
        return c;
    };
    std::wstring info = Fmt(L"%d × %d  ·  %d fps  ·  duración %s  ·  H.264 + AAC", g_proj.W, g_proj.H, g_proj.fps, FmtTC(g_proj.Duration()).c_str()) + (g_proj.watermark ? L"  ·  con marca de agua" : L"");
    mk(L"STATIC", info.c_str(), SS_LEFT, 0, p, y, w, S(20));
    y += S(30);
    mk(L"STATIC", L"Calidad", SS_LEFT | SS_CENTERIMAGE, 0, p, y, S(80), S(28));
    g_ex.quality = mk(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 10, p + S(80), y, w - S(80), S(200));
    for (int q = 0; q < 3; ++q)
        SendMessageW(g_ex.quality, CB_ADDSTRING, 0, (LPARAM)(Fmt(L"%s  (~%.1f Mbps)", q == 0 ? L"Normal" : q == 1 ? L"Alta (recomendada para TikTok)" : L"Muy alta", KbpsFor(g_proj.W, g_proj.H, g_proj.fps, q) / 1000.0)).c_str());
    SendMessageW(g_ex.quality, CB_SETCURSEL, 1, 0);
    y += S(36);
    mk(L"STATIC", L"Guardar en", SS_LEFT | SS_CENTERIMAGE, 0, p, y, S(80), S(28));
    g_ex.path = mk(L"EDIT", DefaultExportPath().c_str(), ES_AUTOHSCROLL | WS_TABSTOP, 0, p + S(80), y, w - S(80) - S(40), S(28), WS_EX_CLIENTEDGE);
    g_ex.browse = mk(L"BUTTON", L"...", BS_OWNERDRAW, 11, cr.right - p - S(34), y, S(34), S(28));
    y += S(42);
    g_ex.bar = { p, y, cr.right - p, y + S(26) };
    y += S(34);
    g_ex.status = mk(L"STATIC", L"Pulsa «Exportar». El vídeo queda listo para subir a TikTok.", SS_LEFT | SS_ENDELLIPSIS, 0, p, y, w, S(22));
    int by = cr.bottom - p - S(34);
    g_ex.open = mk(L"BUTTON", L"▶ Abrir el vídeo", BS_OWNERDRAW, 14, p, by, S(130), S(34));
    g_ex.folder = mk(L"BUTTON", L"📁 Mostrar en la carpeta", BS_OWNERDRAW, 15, p + S(136), by, S(170), S(34));
    ShowWindow(g_ex.open, SW_HIDE);
    ShowWindow(g_ex.folder, SW_HIDE);
    g_ex.go = mk(L"BUTTON", L"⬆ Exportar", BS_OWNERDRAW, 12, cr.right - p - S(220), by, S(110), S(34));
    g_ex.cancel = mk(L"BUTTON", L"Cerrar", BS_OWNERDRAW, 13, cr.right - p - S(104), by, S(104), S(34));
    DarkApply(g_ex.dlg);
    SetTimer(g_ex.dlg, 1, 150, nullptr);
    EnableWindow(g_hWnd, FALSE);
    ShowWindow(g_ex.dlg, SW_SHOW);
    MSG msg;
    while (g_ex.dlg && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(g_ex.dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(g_hWnd, TRUE);
    SetForegroundWindow(g_hWnd);
    if (g_ex.th.joinable()) g_ex.th.join();
    delete g_ex.job;
    g_ex.job = nullptr;
    UpdateStatus();
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static void Changed(bool syncProps) {
    g_dirty = true;
    FixSelection();
    g_player.SetProject(g_proj);
    TL_UpdateScroll();
    InvalidateRect(g_hTimeline, nullptr, FALSE);
    InvalidateRect(g_hPreview, nullptr, FALSE);
    if (syncProps) SyncProps();
    UpdateTitle();
    UpdateStatus();
    EnableWindow(g_hUndo, !g_undo.empty());
    EnableWindow(g_hRedo, !g_redo.empty());
}
static void UpdateStatus() {
    if (!g_hStatus) return;
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)g_msg.c_str());
    std::wstring d = L"Duración " + FmtTC(g_proj.Duration()) + Fmt(L"  ·  %d clips  ·  %d textos  ·  %d audios", (int)g_proj.clips.size(), (int)g_proj.texts.size(), (int)g_proj.audios.size());
    SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)d.c_str());
    int loading = 0;
    { std::lock_guard<std::mutex> lk(g_mediaMx); for (auto& m : g_media) if (!m->ready && !m->failed) ++loading; }
    std::wstring f = Fmt(L"%d×%d · %d fps", g_proj.W, g_proj.H, g_proj.fps) + (loading ? Fmt(L"  ·  cargando %d...", loading) : L"");
    SendMessageW(g_hStatus, SB_SETTEXTW, 2, (LPARAM)f.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 3, (LPARAM)kCredit);
}
static void UpdateTime() {
    double t = Playhead(), d = g_proj.Duration();
    std::wstring s = FmtTC(t) + L"  /  " + FmtTC(d);
    wchar_t cur[64];
    GetWindowTextW(g_hTime, cur, 64);
    if (s != cur) SetWindowTextW(g_hTime, s.c_str());
    SetWindowTextW(g_hPlay, g_player.playing ? L"❚❚  Pausa" : L"▶  Reproducir");
}

static HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}
static void CreateControls() {
    g_hNew = Make(L"BUTTON", L"📄 Nuevo", BS_OWNERDRAW, IDC_NEW);
    g_hOpen = Make(L"BUTTON", L"📂 Abrir", BS_OWNERDRAW, IDC_OPEN);
    g_hSave = Make(L"BUTTON", L"💾 Guardar", BS_OWNERDRAW, IDC_SAVE);
    g_hUndo = Make(L"BUTTON", L"↶ Deshacer", BS_OWNERDRAW, IDC_UNDO);
    g_hRedo = Make(L"BUTTON", L"↷ Rehacer", BS_OWNERDRAW, IDC_REDO);
    g_hFormat = Make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_FORMAT);
    for (int i = 0; i < kFormatCount; ++i) SendMessageW(g_hFormat, CB_ADDSTRING, 0, (LPARAM)kFormats[i].name);
    SendMessageW(g_hFormat, CB_SETCURSEL, 0, 0);
    g_hExport = Make(L"BUTTON", L"⬆  Exportar", BS_OWNERDRAW, IDC_EXPORT);
    g_hImport = Make(L"BUTTON", L"＋  Importar", BS_OWNERDRAW, IDC_IMPORT);
    g_hAddText = Make(L"BUTTON", L"T  Texto", BS_OWNERDRAW, IDC_ADDTEXT);
    g_hAddOver = Make(L"BUTTON", L"▣  Encima", BS_OWNERDRAW, IDC_ADDOVER);
    g_hLib = Make(WC_LISTVIEWW, L"", LVS_ICON | LVS_SINGLESEL | LVS_AUTOARRANGE | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LIB);
    g_hImgs = ImageList_Create(160, 90, ILC_COLOR32, 16, 16);
    ListView_SetImageList(g_hLib, g_hImgs, LVSIL_NORMAL);
    ListView_SetIconSpacing(g_hLib, 160 + S(14), 90 + S(40));
    g_hPreview = CreateWindowExW(0, L"EVPreview", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_PREVIEW, g_hInst, nullptr);
    g_hToStart = Make(L"BUTTON", L"⏮", BS_OWNERDRAW, IDC_TOSTART);
    g_hPlay = Make(L"BUTTON", L"▶  Reproducir", BS_OWNERDRAW, IDC_PLAY);
    g_hToEnd = Make(L"BUTTON", L"⏭", BS_OWNERDRAW, IDC_TOEND);
    g_hTime = Make(L"STATIC", L"00:00.0  /  00:00.0", SS_CENTER | SS_CENTERIMAGE, IDC_TIME);
    SendMessageW(g_hTime, WM_SETFONT, (WPARAM)g_hFontBig, TRUE);
    g_hProps = CreateWindowExW(WS_EX_CONTROLPARENT, L"EVProps", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_PROPS, g_hInst, nullptr);
    BuildProps();
    g_hSplit = Make(L"BUTTON", L"✂ Dividir  (Ctrl+B)", BS_OWNERDRAW, IDC_SPLIT);
    g_hDup = Make(L"BUTTON", L"⧉ Duplicar", BS_OWNERDRAW, IDC_DUP);
    g_hDel = Make(L"BUTTON", L"🗑 Eliminar", BS_OWNERDRAW, IDC_DEL);
    g_hZoomOut = Make(L"BUTTON", L"－", BS_OWNERDRAW, IDC_ZOOMOUT);
    g_hZoomIn = Make(L"BUTTON", L"＋", BS_OWNERDRAW, IDC_ZOOMIN);
    g_hZoomFit = Make(L"BUTTON", L"Ajustar", BS_OWNERDRAW, IDC_ZOOMFIT);
    g_hSnap = Make(L"BUTTON", L"Imán", BS_AUTOCHECKBOX, IDC_SNAP);
    SendMessageW(g_hSnap, BM_SETCHECK, BST_CHECKED, 0);
    g_hTimeline = CreateWindowExW(0, L"EVTimeline", L"", WS_CHILD | WS_VISIBLE | WS_HSCROLL | WS_VSCROLL, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_TIMELINE, g_hInst, nullptr);
    SetWindowTheme(g_hTimeline, L"DarkMode_Explorer", nullptr);   // barras de desplazamiento oscuras
    SetWindowTheme(g_hProps, L"DarkMode_Explorer", nullptr);
    SetWindowTheme(g_hLib, L"DarkMode_Explorer", nullptr);
    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
}

static void Card(HDC dc, const RECT& r, const wchar_t* title) {
    RoundBox(dc, r, K_BG, K_BORDER, S(12));
    RECT t = { r.left + S(12), r.top + S(5), r.right - S(12), r.top + S(25) };
    Txt(dc, title, t, K_ACCENT, g_hFontBold);
}
static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int W = rc.right, H = rc.bottom - (sr.bottom - sr.top), pad = S(10), gap = S(10), th = S(30);
    // barra superior
    int y = pad, bh = S(32), x = pad + S(170);
    for (HWND b : { g_hNew, g_hOpen, g_hSave }) { MoveWindow(b, x, y, S(92), bh, TRUE); x += S(98); }
    x += S(10);
    for (HWND b : { g_hUndo, g_hRedo }) { MoveWindow(b, x, y, S(100), bh, TRUE); x += S(106); }
    MoveWindow(g_hExport, W - pad - S(140), y, S(140), bh, TRUE);
    MoveWindow(g_hFormat, W - pad - S(140) - S(10) - S(330), y + S(3), S(330), S(300), TRUE);
    int top = y + bh + pad;
    int tlH = std::max(S(250), (H - top) * 41 / 100);
    int midB = H - pad - tlH - gap;
    int libW = std::max(S(250), W * 21 / 100), propW = std::max(S(300), W * 24 / 100);
    g_cLib = { pad, top, pad + libW, midB };
    g_cProps = { W - pad - propW, top, W - pad, midB };
    g_cPrev = { g_cLib.right + gap, top, g_cProps.left - gap, midB };
    g_cTl = { pad, midB + gap, W - pad, H - pad };
    // biblioteca
    int ix = g_cLib.left + S(10), iw = libW - S(20), iy = g_cLib.top + th;
    {
        int bw3 = (iw - S(12)) / 3;
        MoveWindow(g_hImport, ix, iy, bw3 + S(10), S(32), TRUE);
        MoveWindow(g_hAddText, ix + bw3 + S(16), iy, bw3 - S(5), S(32), TRUE);
        MoveWindow(g_hAddOver, ix + 2 * bw3 + S(17), iy, iw - (2 * bw3 + S(17)), S(32), TRUE);
    }
    MoveWindow(g_hLib, ix - S(4), iy + S(40), iw + S(8), g_cLib.bottom - iy - S(40) - S(8), TRUE);
    // vista previa
    int cx = g_cPrev.left + S(10), cw = g_cPrev.right - g_cPrev.left - S(20);
    int ctlY = g_cPrev.bottom - S(44);
    MoveWindow(g_hPreview, cx - S(4), g_cPrev.top + th, cw + S(8), ctlY - g_cPrev.top - th - S(6), TRUE);
    int mid = (g_cPrev.left + g_cPrev.right) / 2;
    MoveWindow(g_hToStart, mid - S(130), ctlY, S(44), S(34), TRUE);
    MoveWindow(g_hPlay, mid - S(80), ctlY, S(160), S(34), TRUE);
    MoveWindow(g_hToEnd, mid + S(86), ctlY, S(44), S(34), TRUE);
    MoveWindow(g_hTime, cx, ctlY, std::max(10, mid - S(140) - cx), S(34), TRUE);
    // propiedades
    MoveWindow(g_hProps, g_cProps.left + S(4), g_cProps.top + th, propW - S(8), g_cProps.bottom - g_cProps.top - th - S(8), TRUE);
    // barra de la línea de tiempo
    int ty = g_cTl.top + S(6), tx = g_cTl.left + S(160);
    MoveWindow(g_hSplit, tx, ty, S(150), S(28), TRUE); tx += S(156);
    MoveWindow(g_hDup, tx, ty, S(100), S(28), TRUE); tx += S(106);
    MoveWindow(g_hDel, tx, ty, S(100), S(28), TRUE); tx += S(120);
    MoveWindow(g_hSnap, tx, ty, S(70), S(28), TRUE);
    int zx = g_cTl.right - S(10) - S(80);
    MoveWindow(g_hZoomFit, zx, ty, S(80), S(28), TRUE);
    MoveWindow(g_hZoomIn, zx - S(40), ty, S(34), S(28), TRUE);
    MoveWindow(g_hZoomOut, zx - S(80), ty, S(34), S(28), TRUE);
    MoveWindow(g_hTimeline, g_cTl.left + S(6), g_cTl.top + S(40), g_cTl.right - g_cTl.left - S(12), g_cTl.bottom - g_cTl.top - S(46), TRUE);
    int parts[4] = { std::max(S(300), W - S(900)), std::max(S(600), W - S(520)), std::max(S(800), W - S(270)), -1 };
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
    PaintBackdrop(dc, nullptr, rc.right, rc.bottom);
    RECT t = { S(14), S(10), S(180), S(42) };
    Txt(dc, L"🎬 Editor", t, K_TEXT, g_hFontTitle);
    Card(dc, g_cLib, L"BIBLIOTECA");
    Card(dc, g_cPrev, L"VISTA PREVIA");
    Card(dc, g_cProps, L"PROPIEDADES");
    Card(dc, g_cTl, L"LÍNEA DE TIEMPO");
    BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, ob);
    DeleteObject(bmp);
    DeleteDC(dc);
}

static bool HandleKey(const MSG& msg) {
    if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return false;
    HWND f = GetFocus();
    wchar_t cls[32] = {};
    if (f) GetClassNameW(f, cls, 32);
    bool inEdit = !lstrcmpiW(cls, L"Edit");
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    UINT k = (UINT)msg.wParam;
    if (ctrl) {
        switch (k) {
        case 'S': SaveProject(shift); return true;
        case 'O': OpenProjectDialog(); return true;
        case 'N': NewProject(); return true;
        case 'E': ExportDialog(); return true;
        case 'I': ImportDialog(); return true;
        }
        if (inEdit) return false;
        switch (k) {
        case 'Z': if (shift) Redo(); else Undo(); return true;
        case 'Y': Redo(); return true;
        case 'B': SplitAtPlayhead(); return true;
        case 'D': DuplicateSel(); return true;
        case VK_OEM_PLUS: case VK_ADD: TL_Zoom(1.25); return true;
        case VK_OEM_MINUS: case VK_SUBTRACT: TL_Zoom(0.8); return true;
        }
        return false;
    }
    if (inEdit || !lstrcmpiW(cls, WC_COMBOBOXW)) return false;
    double fr = 1.0 / g_proj.fps;
    switch (k) {
    case VK_SPACE: if (g_player.playing) g_player.Pause(); else g_player.Play(); UpdateTime(); return true;
    case VK_DELETE: case VK_BACK: DeleteSel(); return true;
    case VK_LEFT: g_player.Pause(); g_player.Seek(std::max(0.0, Playhead() - (shift ? 1 : fr))); InvalidateRect(g_hTimeline, nullptr, FALSE); return true;
    case VK_RIGHT: g_player.Pause(); g_player.Seek(Playhead() + (shift ? 1 : fr)); InvalidateRect(g_hTimeline, nullptr, FALSE); return true;
    case VK_HOME: g_player.Seek(0); InvalidateRect(g_hTimeline, nullptr, FALSE); return true;
    case VK_END: g_player.Seek(g_proj.Duration()); InvalidateRect(g_hTimeline, nullptr, FALSE); return true;
    case 'T': AddText(); return true;
    case 'S': SplitAtPlayhead(); return true;
    case VK_ESCAPE: Select(SEL_NONE, -1); return true;
    }
    return false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        DragAcceptFiles(h, TRUE);
        SetTimer(h, 1, 30, nullptr);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_MOUSEWHEEL: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        HWND u = WindowFromPoint(pt);
        if (u == g_hPreview || u == g_hTimeline || u == g_hProps) return SendMessageW(u, msg, wp, lp);
        if (u && GetParent(u) == g_hProps) return SendMessageW(g_hProps, msg, wp, lp);
        return 0;
    }
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(1200); mm->ptMinTrackSize.y = S(760); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); PaintMain(dc); EndPaint(h, &ps); return 0; }
    case WM_TIMER: {
        static double lastT = -1;
        double t = Playhead();
        if (t != lastT) {
            lastT = t;
            UpdateTime();
            if (g_player.playing) {   // que el cabezal no se salga de la vista
                RECT rc;
                GetClientRect(g_hTimeline, &rc);
                int x = TX(t);
                if (x > rc.right - S(30) || x < TL_Header()) { g_tl.scroll = std::max(0.0, t - (rc.right - TL_Header()) * 0.15 / g_tl.pps); TL_UpdateScroll(); }
            }
            InvalidateRect(g_hTimeline, nullptr, FALSE);
        }
        return 0;
    }
    case WM_APP_FRAME: g_player.framePending = false; InvalidateRect(g_hPreview, nullptr, FALSE); return 0;
    case WM_APP_ENDED: UpdateTime(); return 0;
    case WM_APP_MEDIA: {
        MediaP m = MediaById((int)wp);
        if (!m) return 0;
        LibUpdate(m);
        if (m->failed) g_msg = L"No se pudo cargar " + m->name + L": " + m->err;
        else g_msg = L"Listo: " + m->name;
        auto it = std::find(g_pendingAdd.begin(), g_pendingAdd.end(), m->id);
        if (it != g_pendingAdd.end()) {
            // se añaden en el orden en que se importaron: espera a los anteriores
            while (!g_pendingAdd.empty()) {
                MediaP f = MediaById(g_pendingAdd.front());
                if (!f || f->failed) { g_pendingAdd.erase(g_pendingAdd.begin()); continue; }
                if (!f->ready) break;
                g_pendingAdd.erase(g_pendingAdd.begin());
                AddMedia(f->id);
                if (g_proj.clips.size() == 1) TL_Fit();
            }
            if (g_pendingAdd.empty()) TL_Fit();
        }
        g_player.SetProject(g_proj);   // por si el proyecto ya lo usaba (al abrir)
        InvalidateRect(g_hTimeline, nullptr, FALSE);
        UpdateStatus();
        return 0;
    }
    case WM_DROPFILES: {
        HDROP d = (HDROP)wp;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::wstring> files;
        std::wstring proj;
        for (UINT i = 0; i < n; ++i) {
            wchar_t p[MAX_PATH * 2];
            DragQueryFileW(d, i, p, MAX_PATH * 2);
            std::wstring s = p;
            if (s.size() > 7 && EqualsI(s.substr(s.size() - 7), L".evproj")) proj = s;
            else files.push_back(s);
        }
        DragFinish(d);
        if (!proj.empty()) { if (AskSave()) LoadProjectFile(proj); }
        else ImportFiles(files);
        return 0;
    }
    case WM_NOTIFY: {
        auto* nh = (NMHDR*)lp;
        if (nh->hwndFrom == g_hLib) {
            if (nh->code == NM_DBLCLK) {
                int i = ListView_GetNextItem(g_hLib, -1, LVNI_SELECTED);
                if (i >= 0) { LVITEMW it = {}; it.mask = LVIF_PARAM; it.iItem = i; ListView_GetItem(g_hLib, &it); AddMedia((int)it.lParam, -1, -1); }
                return 0;
            }
            if (nh->code == LVN_BEGINDRAG) {
                auto* nv = (NMLISTVIEW*)lp;
                LVITEMW it = {};
                it.mask = LVIF_PARAM;
                it.iItem = nv->iItem;
                ListView_GetItem(g_hLib, &it);
                g_dragMedia = (int)it.lParam;
                SetCapture(h);
                SetCursor(LoadCursor(nullptr, IDC_HAND));
                return 0;
            }
            if (nh->code == NM_RCLICK) {
                int i = ListView_GetNextItem(g_hLib, -1, LVNI_SELECTED);
                if (i < 0) return 0;
                LVITEMW it = {};
                it.mask = LVIF_PARAM;
                it.iItem = i;
                ListView_GetItem(g_hLib, &it);
                int id = (int)it.lParam;
                bool used = false;
                for (auto& c : g_proj.clips) used |= c.media == id;
                for (auto& a : g_proj.audios) used |= a.media == id;
                HMENU m = CreatePopupMenu();
                AppendMenuW(m, MF_STRING, IDM_ADDTL, L"Añadir a la línea de tiempo");
                if (MediaById(id) && MediaById(id)->kind != MK_AUDIO) AppendMenuW(m, MF_STRING, IDM_ADDOVER, L"Poner encima (superposición)");
                AppendMenuW(m, MF_STRING, IDM_SHOWFILE, L"Mostrar en la carpeta");
                AppendMenuW(m, MF_STRING | (used ? MF_GRAYED : 0), IDM_REMOVEMEDIA, used ? L"Quitar (se está usando)" : L"Quitar de la biblioteca");
                POINT pt;
                GetCursorPos(&pt);
                int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr);
                DestroyMenu(m);
                MediaP md = MediaById(id);
                if (cmd == IDM_ADDTL) AddMedia(id);
                else if (cmd == IDM_ADDOVER) AddOverlay(id);
                else if (cmd == IDM_SHOWFILE && md) OpenInExplorer(md->path);
                else if (cmd == IDM_REMOVEMEDIA) ListView_DeleteItem(g_hLib, i);
                return 0;
            }
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (g_dragMedia) {
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ClientToScreen(h, &pt);
            RECT tr;
            GetWindowRect(g_hTimeline, &tr);
            int ox = g_tl.extDropX;
            if (PtInRect(&tr, pt)) {
                POINT c = pt;
                ScreenToClient(g_hTimeline, &c);
                MediaP m = MediaById(g_dragMedia);
                TLGeo gg = Geo();
                bool onOver = m && m->kind != MK_AUDIO && c.y >= gg.yO - S(3) && c.y < gg.yT;
                if ((m && m->kind == MK_AUDIO) || onOver) g_tl.extDropX = std::max(TL_Header(), (int)c.x);
                else { int di = DropIndexAt(c.x, -1); g_tl.extDropX = TX(g_proj.ClipStart(di)); }
            } else g_tl.extDropX = -1;
            if (ox != g_tl.extDropX) InvalidateRect(g_hTimeline, nullptr, FALSE);
            SetCursor(LoadCursor(nullptr, IDC_HAND));
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_dragMedia) {
            int id = g_dragMedia;
            g_dragMedia = 0;
            ReleaseCapture();
            g_tl.extDropX = -1;
            POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ClientToScreen(h, &pt);
            RECT tr, pr;
            GetWindowRect(g_hTimeline, &tr);
            GetWindowRect(g_hPreview, &pr);
            if (PtInRect(&tr, pt)) {
                POINT c = pt;
                ScreenToClient(g_hTimeline, &c);
                MediaP m = MediaById(id);
                TLGeo gg = Geo();
                bool onOver = m && m->kind != MK_AUDIO && c.y >= gg.yO - S(3) && c.y < gg.yT;
                if (m && m->kind == MK_AUDIO) AddMedia(id, -1, std::max(0.0, TT(c.x)));
                else if (onOver) AddOverlay(id, std::max(0.0, TT(c.x)));
                else AddMedia(id, DropIndexAt(c.x, -1), -1);
            } else if (PtInRect(&pr, pt)) {   // soltar en la vista previa: encima si ya hay vídeo
                MediaP m = MediaById(id);
                if (m && m->kind != MK_AUDIO && !g_proj.clips.empty()) AddOverlay(id); else AddMedia(id);
            }
            InvalidateRect(g_hTimeline, nullptr, FALSE);
        }
        return 0;
    case WM_DRAWITEM: DrawButton((DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_hTime) { SetTextColor((HDC)wp, K_TEXT); SetBkColor((HDC)wp, K_BG); return (LRESULT)g_kBg; }
        return DarkCtlColor(msg, wp, lp);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(msg, wp, lp);
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_NEW: NewProject(); break;
        case IDC_OPEN: OpenProjectDialog(); break;
        case IDC_SAVE: SaveProject(false); break;
        case IDC_UNDO: Undo(); break;
        case IDC_REDO: Redo(); break;
        case IDC_FORMAT:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                PushUndo();
                int f = std::max(0, (int)SendMessageW(g_hFormat, CB_GETCURSEL, 0, 0));
                g_proj.W = kFormats[f].w;
                g_proj.H = kFormats[f].h;
                PreviewResize();
                Changed();
            }
            break;
        case IDC_EXPORT: ExportDialog(); break;
        case IDC_IMPORT: ImportDialog(); break;
        case IDC_ADDTEXT: AddText(); break;
        case IDC_ADDOVER: {
            int id = LibSelected();
            if (!id) { g_msg = L"Elige un vídeo o foto en la biblioteca y pulsa «▣ Encima» (o arrástralo a la pista Encima)"; UpdateStatus(); }
            else AddOverlay(id);
            break;
        }
        case IDC_TOSTART: g_player.Seek(0); break;
        case IDC_PLAY: if (g_player.playing) g_player.Pause(); else g_player.Play(); UpdateTime(); break;
        case IDC_TOEND: g_player.Pause(); g_player.Seek(g_proj.Duration()); break;
        case IDC_SPLIT: SplitAtPlayhead(); break;
        case IDC_DUP: DuplicateSel(); break;
        case IDC_DEL: DeleteSel(); break;
        case IDC_ZOOMIN: TL_Zoom(1.4); break;
        case IDC_ZOOMOUT: TL_Zoom(1 / 1.4); break;
        case IDC_ZOOMFIT: TL_Fit(); break;
        }
        if (LOWORD(wp) != IDC_FORMAT && HIWORD(wp) == BN_CLICKED && GetFocus() && GetParent(GetFocus()) == h) SetFocus(h);
        return 0;
    case WM_CLOSE:
        if (!AskSave()) return 0;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Modos sin ventana (pruebas)
//   EditorVideo.exe /exportar proyecto.evproj salida.mp4 [calidad 0-2]
//   EditorVideo.exe /fotograma proyecto.evproj segundo salida.png
//   EditorVideo.exe /miniatura video.mp4 salida.png [segundo]
//   EditorVideo.exe proyecto.evproj            (abre el proyecto)
// ---------------------------------------------------------------------
static void WriteUtf8(const std::wstring& path, const std::wstring& text) {
    std::string u = WToUtf8(text);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
}
static bool LoadProjectSync(const std::wstring& path, Project& p, std::wstring& log) {
    std::vector<MediaP> load;
    std::wstring err;
    if (!LoadProjectText(ReadTextFile(path), p, load, err)) { log += L"ERROR " + err + L"\r\n"; return false; }
    for (auto& m : load) {
        LONGLONG t0 = QpcNow();
        LoadMedia(m);
        log += Fmt(L"medio %s: %s  %.2fs  %dx%d rot=%d audio=%d dur=%.2f %s\r\n", m->name.c_str(), m->ready ? L"ok" : L"FALLO", (QpcNow() - t0) / QpcFreq(), m->w, m->h, m->rot, m->hasAudio, m->dur, m->err.c_str());
    }
    if (!err.empty()) log += err;
    return true;
}
static int Headless(int argc, LPWSTR* argv) {
    std::wstring mode = argv[1];
    if (EqualsI(mode, L"/exportar") && argc >= 4) {
        std::wstring log;
        Project p;
        if (!LoadProjectSync(argv[2], p, log)) { WriteUtf8(std::wstring(argv[3]) + L".txt", log); return 2; }
        ExportJob j;
        j.p = p;
        j.file = argv[3];
        j.quality = argc >= 5 ? _wtoi(argv[4]) : 1;
        RunExport(&j);
        log += Fmt(L"exportar: ok=%d fotogramas=%d/%d tiempo=%.2fs codec=%s err=%s\r\n", j.ok, (int)j.frame, (int)j.total, j.secs, j.codec.c_str(), j.err.c_str());
        log += Fmt(L"proyecto: %dx%d %dfps duracion=%.3f clips=%d textos=%d audios=%d\r\n", p.W, p.H, p.fps, p.Duration(), (int)p.clips.size(), (int)p.texts.size(), (int)p.audios.size());
        VideoProbe v = ProbeVideo(argv[3], 0, nullptr);
        double pk = 0, rms = 0, as = 0;
        ProbeAudio(argv[3], pk, rms, as);
        log += Fmt(L"leido: ok=%d duracion=%.3f %dx%d audio=%d  audio_seg=%.3f pico=%.3f rms=%.4f\r\n", v.ok, v.secs, v.w, v.h, v.audio, as, pk, rms);
        WriteUtf8(std::wstring(argv[3]) + L".txt", log);
        return j.ok ? 0 : 1;
    }
    if (EqualsI(mode, L"/fotograma") && argc >= 5) {
        std::wstring log;
        Project p;
        if (!LoadProjectSync(argv[2], p, log)) { WriteUtf8(std::wstring(argv[4]) + L".txt", log); return 2; }
        Composer cp;
        Dib f;
        f.Make(p.W, p.H);
        LONGLONG t0 = QpcNow();
        Compose(p, _wtof(argv[3]), f, cp, true);
        log += Fmt(L"componer: %.1f ms\r\n", (QpcNow() - t0) / QpcFreq() * 1000);
        bool ok = SavePng(f, argv[4]);
        WriteUtf8(std::wstring(argv[4]) + L".txt", log + Fmt(L"png=%d\r\n", ok));
        return ok ? 0 : 1;
    }
    if (EqualsI(mode, L"/miniatura") && argc >= 4) {
        Dib d;
        VideoProbe p = ProbeVideo(argv[2], argc >= 5 ? _wtof(argv[4]) : 1.0, &d);
        double pk = 0, rms = 0, as = 0;
        ProbeAudio(argv[2], pk, rms, as);
        WriteUtf8(std::wstring(argv[3]) + L".txt", Fmt(L"ok=%d duracion=%.3f %dx%d audio=%d audio_seg=%.3f pico=%.3f rms=%.4f\r\n", p.ok, p.secs, p.w, p.h, p.audio, as, pk, rms));
        VDecoder vd;
        const Dib* fr = vd.Open(argv[2], 0) ? vd.Get(argc >= 5 ? _wtof(argv[4]) : 1.0) : nullptr;
        if (fr) SavePng(*fr, argv[3]);
        else if (d.px) SavePng(d, argv[3]);
        return p.ok ? 0 : 1;
    }
    return 1;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MFStartup(MF_VERSION);
    Gdiplus::GdiplusStartupInput gsi;
    Gdiplus::GdiplusStartup(&g_gdipTok, &gsi, nullptr);
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 3 && argv[1][0] == L'/') {
        int r = Headless(argc, argv);
        MFShutdown();
        TerminateProcess(GetCurrentProcess(), (UINT)r);   // todo cerrado: sin destructores globales (GDI ya no está)
        return r;
    }
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES };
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
    lf.lfHeight = -S(17);
    g_hFontBig = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = -S(11);
    g_hFontSmall = CreateFontIndirectW(&lf);
    DarkInit();
    LoadWallpaper();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"EditorVideoMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW c2 = {};
    c2.cbSize = sizeof(c2);
    c2.hInstance = hInst;
    c2.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c2.style = CS_DBLCLKS;
    c2.lpfnWndProc = PreviewProc;
    c2.lpszClassName = L"EVPreview";
    RegisterClassExW(&c2);
    c2.lpfnWndProc = TimelineProc;
    c2.lpszClassName = L"EVTimeline";
    RegisterClassExW(&c2);
    c2.style = 0;
    c2.lpfnWndProc = PropsProc;
    c2.lpszClassName = L"EVProps";
    RegisterClassExW(&c2);
    c2.lpfnWndProc = ExportProc;
    c2.lpszClassName = L"EVExport";
    c2.hIcon = wc.hIconSm;
    RegisterClassExW(&c2);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1500), (int)(wa.right - wa.left)), ht = std::min(S(940), (int)(wa.bottom - wa.top));
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Editor de vídeo", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    g_player.SetProject(g_proj);
    g_player.Start(hwnd);
    g_loader.Start(hwnd, WM_APP_MEDIA);
    g_msg = L"Listo. Importa vídeos, fotos o música para empezar.";
    SyncProps();
    UpdateTitle();
    Layout();
    PreviewResize();
    TL_Fit();
    EnableWindow(g_hUndo, FALSE);
    EnableWindow(g_hRedo, FALSE);
    ShowWindow(hwnd, nCmdShow == SW_SHOWMINIMIZED ? SW_SHOWNORMAL : SW_SHOWMAXIMIZED);
    UpdateWindow(hwnd);
    if (argv && argc >= 2) {   // abrir con: proyecto o archivos
        std::wstring a1 = argv[1];
        if (a1.size() > 7 && EqualsI(a1.substr(a1.size() - 7), L".evproj")) LoadProjectFile(a1);
        else { std::vector<std::wstring> f; for (int i = 1; i < argc; ++i) f.push_back(argv[i]); ImportFiles(f); }
    }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (HandleKey(msg)) continue;
        if (!IsDialogMessageW(hwnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    g_player.Stop();
    g_loader.Stop();
    MFShutdown();
    TerminateProcess(GetCurrentProcess(), (UINT)msg.wParam);
    return (int)msg.wParam;
}
