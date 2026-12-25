// =====================================================================
//  Grabador - capturas y grabación de pantalla (tipo OBS)
//  Pantalla, ventana o región -> MP4 (H.264 + AAC) o PNG, con el audio
//  del escritorio y del micrófono, vista previa en vivo, mezclador con
//  vúmetros, atajos globales y marca de agua @tio.sistemas.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include <windowsx.h>
#include "ui_oscuro.h"
#include "motor.h"
#include "selector.h"
#include <propsys.h>

enum {
    IDC_PREVIEW = 100, IDC_LIST, IDC_STATUS,
    IDC_RMON, IDC_CMON, IDC_RWIN, IDC_CWIN, IDC_WREFRESH, IDC_RREG, IDC_BREG, IDC_LREG,
    IDC_PRINTWIN, IDC_CURSOR, IDC_WATERMARK, IDC_HIDESELF,
    IDC_DESKON, IDC_DESKDEV, IDC_DESKMETER, IDC_DESKVOL, IDC_DESKPCT,
    IDC_MICON, IDC_MICDEV, IDC_MICMETER, IDC_MICVOL, IDC_MICPCT,
    IDC_LFPS, IDC_FPS, IDC_LQUAL, IDC_QUAL, IDC_LSCALE, IDC_SCALE, IDC_LDIR, IDC_DIR, IDC_DIRBTN, IDC_COUNT, IDC_OUTINFO,
    IDC_REC, IDC_PAUSE, IDC_SHOT, IDC_REGSHOT, IDC_OPENDIR, IDC_TIME,
    IDM_OPEN = 300, IDM_SHOW, IDM_COPYPATH, IDM_DELETE, IDM_REFRESH
};
enum { HK_REC = 1, HK_PAUSE, HK_SHOT, HK_REGSHOT };

static HWND g_hPreview, g_hList, g_hStatus;
static HWND g_hRMon, g_hCMon, g_hRWin, g_hCWin, g_hWRefresh, g_hRReg, g_hBReg, g_hLReg, g_hPrintWin, g_hCursor, g_hWatermark, g_hHideSelf;
static HWND g_hDeskOn, g_hDeskDev, g_hDeskMeter, g_hDeskVol, g_hDeskPct, g_hMicOn, g_hMicDev, g_hMicMeter, g_hMicVol, g_hMicPct;
static HWND g_hLFps, g_hFps, g_hLQual, g_hQual, g_hLScale, g_hScale, g_hLDir, g_hDir, g_hDirBtn, g_hCount, g_hOutInfo;
static HWND g_hRec, g_hPause, g_hShot, g_hRegShot, g_hOpenDir, g_hTime;
static HWND g_hBorder;
static HFONT g_hFontBig, g_hFontHuge;
static RECT g_cPrev, g_cList, g_cSrc, g_cMix, g_cOut, g_cCtl;
static std::vector<WinInfo> g_wins;
static std::vector<AudioDev> g_outDevs, g_inDevs;
static std::wstring g_msg, g_hotkeyErr;
static int g_countdown = 0;
static bool g_saving = false;
static ULONG_PTR g_gdipTok = 0;
static const int kFpsList[] = { 15, 24, 30, 60 };
static const int kScaleList[] = { 100, 75, 66, 50 };

struct FileItem { std::wstring path, name; bool video; ULONGLONG size; FILETIME t; double secs; };
static std::vector<FileItem> g_files;

// ---------------------------------------------------------------------
//  Utilidades
// ---------------------------------------------------------------------
static const wchar_t* kReg = L"Software\\tio.sistemas\\Grabador";
static DWORD RegGet(const wchar_t* n, DWORD def) {
    DWORD v = def, sz = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, kReg, n, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS ? v : def;
}
static void RegSet(const wchar_t* n, DWORD v) { RegSetKeyValueW(HKEY_CURRENT_USER, kReg, n, REG_DWORD, &v, sizeof(v)); }
static std::wstring RegGetS(const wchar_t* n) { return ReadRegStr(HKEY_CURRENT_USER, kReg, n); }
static void RegSetS(const wchar_t* n, const std::wstring& v) { RegSetKeyValueW(HKEY_CURRENT_USER, kReg, n, REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * 2)); }
static std::wstring GetText(HWND h) { int n = GetWindowTextLengthW(h); std::wstring s(n + 1, 0); GetWindowTextW(h, &s[0], n + 1); s.resize(n); return s; }
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static void Check(HWND h, bool on) { SendMessageW(h, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }
static int CbSel(HWND h) { return (int)SendMessageW(h, CB_GETCURSEL, 0, 0); }

static std::wstring DefaultDir() {
    PWSTR p = nullptr;
    std::wstring d;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &p)) && p) d = p;
    if (p) CoTaskMemFree(p);
    if (d.empty()) d = ExpandEnv(L"%USERPROFILE%\\Videos");
    return d + L"\\Grabador";
}
static std::wstring OutDir() {
    std::wstring d = TrimSpaces(GetText(g_hDir));
    if (d.empty()) d = DefaultDir();
    SHCreateDirectoryExW(nullptr, d.c_str(), nullptr);
    return d;
}
static std::wstring FmtTime(double s) {
    int t = (int)s;
    return Fmt(L"%02d:%02d:%02d", t / 3600, (t / 60) % 60, t % 60);
}

// ---------------------------------------------------------------------
//  Fuente y ajustes -> motor
// ---------------------------------------------------------------------
static RECT g_region = {};
static void UpdateBorder();
static void ApplySource() {
    Source s;
    s.kind = Checked(g_hRWin) ? SRC_WINDOW : Checked(g_hRReg) ? SRC_REGION : SRC_MONITOR;
    s.monitor = std::max(0, CbSel(g_hCMon));
    int wi = CbSel(g_hCWin);
    s.wnd = wi >= 0 && wi < (int)g_wins.size() ? g_wins[wi].h : nullptr;
    s.region = g_region;
    s.printWindow = Checked(g_hPrintWin);
    Settings st;
    st.fps = kFpsList[std::max(0, CbSel(g_hFps))];
    st.quality = std::max(0, CbSel(g_hQual));
    st.scalePct = kScaleList[std::max(0, CbSel(g_hScale))];
    st.cursor = Checked(g_hCursor);
    st.watermark = Checked(g_hWatermark);
    {
        std::lock_guard<std::mutex> lk(g_eng.cfgMx);
        if (!g_eng.recording) { g_eng.src = s; g_eng.set = st; }
        else { g_eng.set.cursor = st.cursor; g_eng.set.watermark = st.watermark; }   // grabando: la fuente y el formato no cambian
    }
    RegSet(L"Fuente", s.kind);
    RegSet(L"Pantalla", s.monitor);
    RegSet(L"Tapada", s.printWindow);
    RegSet(L"Fps", CbSel(g_hFps));
    RegSet(L"Calidad", CbSel(g_hQual));
    RegSet(L"Escala", CbSel(g_hScale));
    RegSet(L"Cursor", st.cursor);
    RegSet(L"Marca", st.watermark);
    UpdateBorder();
}

static void FillMonitors() {
    int sel = std::max(0, CbSel(g_hCMon));
    SendMessageW(g_hCMon, CB_RESETCONTENT, 0, 0);
    auto mons = ListMonitors();
    for (size_t i = 0; i < mons.size(); ++i) {
        auto& m = mons[i];
        std::wstring t = Fmt(L"Pantalla %d:  %d × %d", (int)i + 1, m.rc.right - m.rc.left, m.rc.bottom - m.rc.top) + (m.primary ? L"  (principal)" : L"");
        SendMessageW(g_hCMon, CB_ADDSTRING, 0, (LPARAM)t.c_str());
    }
    SendMessageW(g_hCMon, CB_SETCURSEL, std::min<int>(sel, (int)mons.size() - 1), 0);
}
static void FillWindows() {
    HWND cur = nullptr;
    int i = CbSel(g_hCWin);
    if (i >= 0 && i < (int)g_wins.size()) cur = g_wins[i].h;
    g_wins = ListWindows(g_hWnd);
    SendMessageW(g_hCWin, CB_RESETCONTENT, 0, 0);
    int sel = g_wins.empty() ? -1 : 0;
    for (size_t k = 0; k < g_wins.size(); ++k) {
        std::wstring t = g_wins[k].title.size() > 90 ? g_wins[k].title.substr(0, 90) + L"…" : g_wins[k].title;
        SendMessageW(g_hCWin, CB_ADDSTRING, 0, (LPARAM)t.c_str());
        if (g_wins[k].h == cur) sel = (int)k;
    }
    SendMessageW(g_hCWin, CB_SETCURSEL, sel, 0);
}
static void FillAudioDevices() {
    g_outDevs = ListAudioDevices(false);
    g_inDevs = ListAudioDevices(true);
    auto fill = [](HWND cb, const std::vector<AudioDev>& v, const std::wstring& saved) {
        SendMessageW(cb, CB_RESETCONTENT, 0, 0);
        SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)L"Predeterminado de Windows");
        int sel = 0;
        for (size_t i = 0; i < v.size(); ++i) {
            SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)v[i].name.c_str());
            if (v[i].id == saved) sel = (int)i + 1;
        }
        SendMessageW(cb, CB_SETCURSEL, sel, 0);
        return sel;
    };
    int a = fill(g_hDeskDev, g_outDevs, RegGetS(L"DispSalida"));
    int b = fill(g_hMicDev, g_inDevs, RegGetS(L"DispMicro"));
    g_eng.desk.SetDevice(a > 0 ? g_outDevs[a - 1].id : L"");
    g_eng.mic.SetDevice(b > 0 ? g_inDevs[b - 1].id : L"");
}

// ---------------------------------------------------------------------
//  Borde rojo alrededor de la región (no sale en la grabación)
// ---------------------------------------------------------------------
static LRESULT CALLBACK BorderProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH key = CreateSolidBrush(RGB(255, 0, 255));
        FillRect(dc, &rc, key);
        DeleteObject(key);
        COLORREF c = g_eng.recording ? (g_eng.paused ? K_YELLOW : RGB(255, 60, 60)) : K_ACCENT;
        HPEN pen = CreatePen(PS_SOLID, S(3), c);
        HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, 1, 1, rc.right - 1, rc.bottom - 1);
        SelectObject(dc, op);
        SelectObject(dc, ob);
        DeleteObject(pen);
        EndPaint(h, &ps);
        return 0;
    }
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(h, m, wp, lp);
}
static void UpdateBorder() {
    bool show = Checked(g_hRReg) && !IsRectEmpty(&g_region);
    if (!show) { if (g_hBorder) ShowWindow(g_hBorder, SW_HIDE); return; }
    if (!g_hBorder) {
        g_hBorder = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"GBBorder", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, g_hInst, nullptr);
        SetLayeredWindowAttributes(g_hBorder, RGB(255, 0, 255), 0, LWA_COLORKEY);
        SetWindowDisplayAffinity(g_hBorder, 0x11 /*WDA_EXCLUDEFROMCAPTURE*/);
    }
    int b = S(4);
    SetWindowPos(g_hBorder, HWND_TOPMOST, g_region.left - b, g_region.top - b, g_region.right - g_region.left + 2 * b, g_region.bottom - g_region.top + 2 * b, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_hBorder, nullptr, TRUE);
}
static void SetRegionLabel() {
    std::wstring t = IsRectEmpty(&g_region) ? L"(sin elegir)" : Fmt(L"%d,%d  ·  %d × %d", g_region.left, g_region.top, g_region.right - g_region.left, g_region.bottom - g_region.top);
    SetWindowTextW(g_hLReg, t.c_str());
}

// ---------------------------------------------------------------------
//  Lista de grabaciones y capturas
// ---------------------------------------------------------------------
static const PROPERTYKEY kPKEY_Media_Duration = { { 0x64440490, 0x4C8B, 0x11D1, { 0x8B, 0x70, 0x08, 0x00, 0x36, 0xB1, 0x1A, 0x03 } }, 3 };
static double DurationOf(const std::wstring& path) {
    IPropertyStore* ps = nullptr;
    double r = -1;
    if (SUCCEEDED(SHGetPropertyStoreFromParsingName(path.c_str(), nullptr, GPS_DEFAULT, __uuidof(IPropertyStore), (void**)&ps)) && ps) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(ps->GetValue(kPKEY_Media_Duration, &pv)) && pv.vt == VT_UI8) r = pv.uhVal.QuadPart / 1e7;
        PropVariantClear(&pv);
        ps->Release();
    }
    return r;
}
static void RefreshFiles() {
    g_files.clear();
    std::wstring dir = OutDir();
    for (const wchar_t* pat : { L"\\*.mp4", L"\\*.png" }) {
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileW((dir + pat).c_str(), &fd);
        if (f == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            FileItem it;
            it.name = fd.cFileName;
            it.path = dir + L"\\" + fd.cFileName;
            it.video = EqualsI(it.name.substr(it.name.size() - 4), L".mp4");
            it.size = ((ULONGLONG)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            it.t = fd.ftLastWriteTime;
            it.secs = -1;
            g_files.push_back(it);
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    std::sort(g_files.begin(), g_files.end(), [](const FileItem& a, const FileItem& b) { return CompareFileTime(&a.t, &b.t) > 0; });
    if (g_files.size() > 300) g_files.resize(300);
    for (size_t i = 0; i < g_files.size() && i < 60; ++i) if (g_files[i].video) g_files[i].secs = DurationOf(g_files[i].path);
    ListView_SetItemCountEx(g_hList, (int)g_files.size(), 0);
    InvalidateRect(g_hList, nullptr, FALSE);
}
static int SelFile() { return ListView_GetNextItem(g_hList, -1, LVNI_SELECTED); }
static void FileMenu(POINT pt) {
    int i = SelFile();
    HMENU m = CreatePopupMenu();
    UINT g = i < 0 ? MF_GRAYED : 0;
    AppendMenuW(m, MF_STRING | g, IDM_OPEN, L"Abrir");
    AppendMenuW(m, MF_STRING | g, IDM_SHOW, L"Mostrar en la carpeta");
    AppendMenuW(m, MF_STRING | g, IDM_COPYPATH, L"Copiar la ruta");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | g, IDM_DELETE, L"Enviar a la papelera");
    AppendMenuW(m, MF_STRING, IDM_REFRESH, L"Actualizar la lista");
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hWnd, nullptr);
    DestroyMenu(m);
    if (cmd == IDM_REFRESH) { RefreshFiles(); return; }
    if (i < 0 || i >= (int)g_files.size()) return;
    std::wstring p = g_files[i].path;
    if (cmd == IDM_OPEN) ShellExecuteW(g_hWnd, L"open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else if (cmd == IDM_SHOW) OpenInExplorer(p);
    else if (cmd == IDM_COPYPATH) { CopyToClipboard(p); g_msg = L"Ruta copiada"; }
    else if (cmd == IDM_DELETE) {
        std::wstring from = p + L'\0';
        SHFILEOPSTRUCTW op = {};
        op.hwnd = g_hWnd;
        op.wFunc = FO_DELETE;
        op.pFrom = from.c_str();
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT;
        if (SHFileOperationW(&op) == 0) g_msg = L"Enviado a la papelera: " + g_files[i].name;
        RefreshFiles();
    }
}

// ---------------------------------------------------------------------
//  Grabar, pausar, capturas
// ---------------------------------------------------------------------
static void UpdateButtons();
static void DoStartRecording() {
    ApplySource();
    std::wstring file = OutDir() + L"\\Grabacion_" + NowStamp() + L".mp4";
    std::wstring err;
    if (!g_eng.StartRecording(file, err)) {
        g_msg = L"No se pudo grabar: " + err;
        MessageBoxW(g_hWnd, (L"No se pudo empezar a grabar:\n\n" + err).c_str(), L"Grabador", MB_ICONWARNING);
    } else {
        std::lock_guard<std::mutex> lk(g_eng.infoMx);
        g_msg = L"Grabando en " + FileNameOf(file);
        SetWindowTextW(g_hOutInfo, g_eng.outInfo.c_str());
    }
    UpdateBorder();
    UpdateButtons();
}
static void ToggleRecord() {
    if (g_saving) return;
    if (g_countdown > 0) { g_countdown = 0; KillTimer(g_hWnd, 2); g_msg = L"Cuenta atrás cancelada"; UpdateButtons(); return; }
    if (g_eng.recording) {
        g_saving = true;
        g_eng.StopRecording(g_hWnd);
        g_msg = L"Guardando el vídeo...";
        UpdateBorder();
        UpdateButtons();
        return;
    }
    if (Checked(g_hCount)) {
        g_countdown = 3;
        SetTimer(g_hWnd, 2, 1000, nullptr);
        MessageBeep(MB_OK);
        UpdateButtons();
        InvalidateRect(g_hPreview, nullptr, FALSE);
        return;
    }
    DoStartRecording();
}
static void TogglePause() {
    if (!g_eng.recording) return;
    g_eng.SetPaused(!g_eng.paused);
    g_msg = g_eng.paused ? L"En pausa (F10 para seguir)" : L"Grabando";
    UpdateBorder();
    UpdateButtons();
}
static void SaveShot(Dib& d, const wchar_t* what) {
    std::wstring file = OutDir() + L"\\Captura_" + NowStamp() + L".png";
    if (SavePng(d, file)) {
        bool clip = CopyImageToClipboard(d, g_hWnd);
        g_msg = std::wstring(what) + L" guardada: " + FileNameOf(file) + Fmt(L"  (%d × %d)", d.w, d.h) + (clip ? L" · copiada al portapapeles" : L"");
        MessageBeep(MB_OK);
        RefreshFiles();
    } else g_msg = L"No se pudo guardar la captura";
}
static void RegionShot() {
    bool hide = !Checked(g_hHideSelf) && IsWindowVisible(g_hWnd) && !IsIconic(g_hWnd);
    if (hide) { ShowWindow(g_hWnd, SW_HIDE); Sleep(250); }
    RECT r;
    Dib crop;
    bool ok = SelectRegion(g_hWnd, r, &crop);
    if (hide) ShowWindow(g_hWnd, SW_SHOW);
    if (!ok) { g_msg = L"Captura de región cancelada"; return; }
    if (Checked(g_hWatermark)) { Watermark w; w.Draw(crop); }
    SaveShot(crop, L"Captura de región");
}
static void ChooseRegion() {
    bool hide = !Checked(g_hHideSelf) && IsWindowVisible(g_hWnd);
    if (hide) { ShowWindow(g_hWnd, SW_HIDE); Sleep(250); }
    RECT r;
    bool ok = SelectRegion(g_hWnd, r, nullptr);
    if (hide) ShowWindow(g_hWnd, SW_SHOW);
    SetForegroundWindow(g_hWnd);
    if (!ok) return;
    g_region = r;
    RegSet(L"RegX", r.left); RegSet(L"RegY", r.top); RegSet(L"RegW", r.right - r.left); RegSet(L"RegH", r.bottom - r.top);
    Check(g_hRMon, false); Check(g_hRWin, false); Check(g_hRReg, true);
    SetRegionLabel();
    ApplySource();
}
static void SetHideSelf() {
    bool on = Checked(g_hHideSelf);
    if (!SetWindowDisplayAffinity(g_hWnd, on ? 0x11 : 0 /*WDA_NONE*/) && on) {
        Check(g_hHideSelf, false);
        g_msg = L"Esta versión de Windows no permite ocultar ventanas de la captura (hace falta Windows 10 2004+)";
    }
    RegSet(L"Ocultarme", Checked(g_hHideSelf));
}

// ---------------------------------------------------------------------
//  Vista previa
// ---------------------------------------------------------------------
static LRESULT CALLBACK PreviewProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: g_eng.prevW = LOWORD(lp); g_eng.prevH = HIWORD(lp); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        Dib buf;
        if (buf.Make(rc.right, rc.bottom)) {
            {
                std::lock_guard<std::mutex> lk(g_eng.prevMx);
                if (g_eng.prev.px && g_eng.prev.w == rc.right && g_eng.prev.h == rc.bottom) memcpy(buf.px, g_eng.prev.px, (size_t)buf.w * buf.h * 4);
                else buf.Clear(0xFF0B0D11);
            }
            SetBkMode(buf.dc, TRANSPARENT);
            auto pill = [&](int x, int y, const std::wstring& t, COLORREF bg, COLORREF fg, HFONT f) {
                HGDIOBJ of = SelectObject(buf.dc, f);
                SIZE sz;
                GetTextExtentPoint32W(buf.dc, t.c_str(), (int)t.size(), &sz);
                RECT r = { x, y, x + sz.cx + S(20), y + sz.cy + S(8) };
                if (x < 0) OffsetRect(&r, rc.right + x - (r.right - r.left) - x - S(10) + 0, 0);
                HBRUSH b = CreateSolidBrush(bg);
                HPEN p = CreatePen(PS_SOLID, 1, bg);
                HGDIOBJ ob = SelectObject(buf.dc, b), op = SelectObject(buf.dc, p);
                RoundRect(buf.dc, r.left, r.top, r.right, r.bottom, S(10), S(10));
                SelectObject(buf.dc, ob);
                SelectObject(buf.dc, op);
                DeleteObject(b);
                DeleteObject(p);
                SetTextColor(buf.dc, fg);
                DrawTextW(buf.dc, t.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(buf.dc, of);
            };
            if (g_eng.recording) {
                bool blink = (GetTickCount64() / 500) % 2 == 0;
                std::wstring t = (g_eng.paused ? L"❚❚  PAUSA  " : (blink ? L"●  REC  " : L"    REC  ")) + FmtTime(g_eng.Elapsed());
                pill(S(10), S(10), t, g_eng.paused ? RGB(120, 90, 20) : RGB(170, 30, 40), RGB(255, 255, 255), g_hFontBold);
            } else if (g_saving) pill(S(10), S(10), L"Guardando el vídeo...", RGB(40, 60, 110), RGB(255, 255, 255), g_hFontBold);
            else pill(S(10), S(10), L"VISTA PREVIA", RGB(30, 34, 44), K_TEXT2, g_hFontBold);
            std::wstring info, note, method;
            int sw, sh;
            {
                std::lock_guard<std::mutex> lk(g_eng.infoMx);
                note = g_eng.note; method = g_eng.method; sw = g_eng.srcW; sh = g_eng.srcH;
                info = g_eng.recording ? g_eng.outInfo : L"";
            }
            if (info.empty() && sw > 0) info = Fmt(L"Fuente %d × %d  ·  captura %s", sw, sh, method.c_str());
            if (!info.empty()) pill(-1, S(10), info, RGB(30, 34, 44), K_TEXT2, g_hFont);
            if (!note.empty()) pill(S(10), rc.bottom - S(44), L"⚠ " + note, RGB(110, 60, 20), RGB(255, 230, 200), g_hFont);
            if (g_countdown > 0) {
                HGDIOBJ of = SelectObject(buf.dc, g_hFontHuge);
                SetTextColor(buf.dc, RGB(255, 80, 90));
                std::wstring n = std::to_wstring(g_countdown);
                DrawTextW(buf.dc, n.c_str(), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                SelectObject(buf.dc, of);
            }
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, buf.dc, 0, 0, SRCCOPY);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDBLCLK: ToggleRecord(); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Vúmetro
// ---------------------------------------------------------------------
struct MeterState { AudioSrc* src; float level = 0, hold = 0; ULONGLONG holdT = 0; };
static MeterState g_mDesk = { &g_eng.desk }, g_mMic = { &g_eng.mic };
static LRESULT CALLBACK MeterProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        auto* ms = (MeterState*)GetWindowLongPtrW(h, GWLP_USERDATA);
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        Dib b;
        if (b.Make(rc.right, rc.bottom) && ms) {
            b.Clear(0xFF000000 | ((K_BG & 0xFF) << 16) | (K_BG & 0xFF00) | ((K_BG >> 16) & 0xFF));
            auto pos = [&](float lin) { float db = lin > 1e-5f ? 20 * log10f(lin) : -60; db = std::max(-60.0f, std::min(0.0f, db)); return (int)((db + 60) / 60 * rc.right); };
            int lv = pos(ms->level), hd = pos(ms->hold);
            bool on = ms->src->enabled && ms->src->active;
            int seg = S(4), gap = 1;
            for (int x = 0; x < rc.right; x += seg + gap) {
                float db = (float)x / rc.right * 60 - 60;
                COLORREF c = db > -9 ? RGB(255, 80, 80) : db > -20 ? RGB(255, 205, 90) : RGB(80, 220, 130);
                if (x >= lv || !on) c = RGB(GetRValue(c) / 5 + 20, GetGValue(c) / 5 + 20, GetBValue(c) / 5 + 24);
                RECT r = { x, S(2), std::min<int>(x + seg, rc.right), rc.bottom - S(2) };
                HBRUSH br = CreateSolidBrush(c);
                FillRect(b.dc, &r, br);
                DeleteObject(br);
            }
            if (on && hd > 2) { RECT r = { hd - 2, 0, hd, rc.bottom }; HBRUSH br = CreateSolidBrush(RGB(255, 255, 255)); FillRect(b.dc, &r, br); DeleteObject(br); }
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, b.dc, 0, 0, SRCCOPY);
        }
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void TickMeters() {
    for (auto* ms : { &g_mDesk, &g_mMic }) {
        float p = ms->src->peak.exchange(0.0f);
        ms->level = std::max(p, ms->level * 0.80f);
        ULONGLONG t = GetTickCount64();
        if (p >= ms->hold || t - ms->holdT > 1500) { ms->hold = p > ms->hold ? p : ms->hold * 0.9f; if (p >= ms->hold) { ms->hold = p; ms->holdT = t; } }
    }
    InvalidateRect(g_hDeskMeter, nullptr, FALSE);
    InvalidateRect(g_hMicMeter, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Ventana principal
// ---------------------------------------------------------------------
static HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    return h;
}
static HWND MakeCombo(int id, std::initializer_list<const wchar_t*> items, int sel) {
    HWND h = Make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, id);
    for (auto* s : items) SendMessageW(h, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(h, CB_SETCURSEL, sel, 0);
    return h;
}
static void UpdateButtons() {
    bool rec = g_eng.recording;
    SetWindowTextW(g_hRec, g_countdown > 0 ? L"✕  Cancelar cuenta atrás" : rec ? L"■  Detener grabación   (F9)" : g_saving ? L"Guardando..." : L"●  Iniciar grabación   (F9)");
    SetWindowTextW(g_hPause, g_eng.paused ? L"▶  Seguir   (F10)" : L"❚❚  Pausar   (F10)");
    EnableWindow(g_hRec, !g_saving);
    EnableWindow(g_hPause, rec);
    for (HWND h : { g_hFps, g_hQual, g_hScale, g_hDir, g_hDirBtn, g_hRMon, g_hRWin, g_hRReg, g_hCMon, g_hCWin, g_hBReg, g_hWRefresh, g_hDeskOn, g_hMicOn })
        EnableWindow(h, !rec && !g_saving);
    InvalidateRect(g_hRec, nullptr, FALSE);
    InvalidateRect(g_hPause, nullptr, FALSE);
    if (g_hBorder) InvalidateRect(g_hBorder, nullptr, TRUE);
}

static void CreateControls() {
    g_hPreview = CreateWindowExW(0, L"GBPreview", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_PREVIEW, g_hInst, nullptr);
    g_hList = Make(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_TABSTOP, IDC_LIST, 0);
    ListView_SetExtendedListViewStyle(g_hList, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    const wchar_t* cols[] = { L"Archivo", L"Duración", L"Tamaño", L"Fecha" };
    int cw[] = { 230, 70, 70, 95 };
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW c = {};
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        c.fmt = i == 1 || i == 2 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        c.cx = S(cw[i]);
        c.pszText = (LPWSTR)cols[i];
        ListView_InsertColumn(g_hList, i, &c);
    }

    // Fuente
    g_hRMon = Make(L"BUTTON", L"Pantalla", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, IDC_RMON);
    g_hCMon = Make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMON);
    g_hRWin = Make(L"BUTTON", L"Ventana", BS_AUTORADIOBUTTON, IDC_RWIN);
    g_hCWin = Make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CWIN);
    g_hWRefresh = Make(L"BUTTON", L"↻", BS_PUSHBUTTON, IDC_WREFRESH);
    g_hRReg = Make(L"BUTTON", L"Región", BS_AUTORADIOBUTTON, IDC_RREG);
    g_hBReg = Make(L"BUTTON", L"Elegir región...", BS_PUSHBUTTON | WS_TABSTOP, IDC_BREG);
    g_hLReg = Make(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS, IDC_LREG);
    g_hPrintWin = Make(L"BUTTON", L"Capturar la ventana aunque esté tapada", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_PRINTWIN);
    g_hCursor = Make(L"BUTTON", L"Mostrar el cursor", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CURSOR);
    g_hWatermark = Make(L"BUTTON", L"Marca de agua @tio.sistemas", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_WATERMARK);
    g_hHideSelf = Make(L"BUTTON", L"No mostrar el Grabador en la grabación", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_HIDESELF);

    // Mezclador
    g_hDeskOn = Make(L"BUTTON", L"Audio del escritorio", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_DESKON);
    g_hDeskDev = Make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_DESKDEV);
    g_hDeskMeter = CreateWindowExW(0, L"GBMeter", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_DESKMETER, g_hInst, nullptr);
    SetWindowLongPtrW(g_hDeskMeter, GWLP_USERDATA, (LONG_PTR)&g_mDesk);
    g_hDeskVol = Make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, IDC_DESKVOL);
    g_hDeskPct = Make(L"STATIC", L"100%", SS_RIGHT | SS_CENTERIMAGE, IDC_DESKPCT);
    g_hMicOn = Make(L"BUTTON", L"Micrófono", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_MICON);
    g_hMicDev = Make(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_MICDEV);
    g_hMicMeter = CreateWindowExW(0, L"GBMeter", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)IDC_MICMETER, g_hInst, nullptr);
    SetWindowLongPtrW(g_hMicMeter, GWLP_USERDATA, (LONG_PTR)&g_mMic);
    g_hMicVol = Make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, IDC_MICVOL);
    g_hMicPct = Make(L"STATIC", L"100%", SS_RIGHT | SS_CENTERIMAGE, IDC_MICPCT);
    for (HWND t : { g_hDeskVol, g_hMicVol }) { SendMessageW(t, TBM_SETRANGE, TRUE, MAKELONG(0, 200)); SendMessageW(t, TBM_SETPAGESIZE, 0, 10); }

    // Ajustes
    g_hLFps = Make(L"STATIC", L"Fotogramas", SS_LEFT | SS_CENTERIMAGE, IDC_LFPS);
    g_hFps = MakeCombo(IDC_FPS, { L"15 fps", L"24 fps", L"30 fps", L"60 fps" }, (int)RegGet(L"Fps", 2));
    g_hLQual = Make(L"STATIC", L"Calidad", SS_LEFT | SS_CENTERIMAGE, IDC_LQUAL);
    g_hQual = MakeCombo(IDC_QUAL, { L"Normal (archivo pequeño)", L"Alta", L"Muy alta (texto nítido)" }, (int)RegGet(L"Calidad", 1));
    g_hLScale = Make(L"STATIC", L"Resolución", SS_LEFT | SS_CENTERIMAGE, IDC_LSCALE);
    g_hScale = MakeCombo(IDC_SCALE, { L"100%  (original)", L"75%", L"66%", L"50%" }, (int)RegGet(L"Escala", 0));
    g_hLDir = Make(L"STATIC", L"Carpeta", SS_LEFT | SS_CENTERIMAGE, IDC_LDIR);
    std::wstring dir = RegGetS(L"Carpeta");
    g_hDir = Make(L"EDIT", (dir.empty() ? DefaultDir() : dir).c_str(), ES_AUTOHSCROLL | WS_TABSTOP, IDC_DIR, WS_EX_CLIENTEDGE);
    g_hDirBtn = Make(L"BUTTON", L"...", BS_PUSHBUTTON, IDC_DIRBTN);
    g_hCount = Make(L"BUTTON", L"Cuenta atrás de 3 s antes de grabar", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_COUNT);
    g_hOutInfo = Make(L"STATIC", L"", SS_LEFT, IDC_OUTINFO);

    // Controles
    g_hTime = Make(L"STATIC", L"00:00:00", SS_CENTER | SS_CENTERIMAGE, IDC_TIME);
    SendMessageW(g_hTime, WM_SETFONT, (WPARAM)g_hFontBig, TRUE);
    g_hRec = Make(L"BUTTON", L"", BS_OWNERDRAW, IDC_REC);
    g_hPause = Make(L"BUTTON", L"", BS_OWNERDRAW, IDC_PAUSE);
    g_hShot = Make(L"BUTTON", L"📷  Captura de pantalla   (F8)", BS_OWNERDRAW, IDC_SHOT);
    g_hRegShot = Make(L"BUTTON", L"✂  Captura de una región   (Ctrl+F8)", BS_OWNERDRAW, IDC_REGSHOT);
    g_hOpenDir = Make(L"BUTTON", L"📁  Abrir la carpeta", BS_OWNERDRAW, IDC_OPENDIR);

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);

    // valores guardados
    int kind = (int)RegGet(L"Fuente", 0);
    g_region = { (LONG)RegGet(L"RegX", 0), (LONG)RegGet(L"RegY", 0), 0, 0 };
    g_region.right = g_region.left + (LONG)RegGet(L"RegW", 0);
    g_region.bottom = g_region.top + (LONG)RegGet(L"RegH", 0);
    if (kind == SRC_WINDOW) kind = SRC_MONITOR;   // las ventanas cambian entre sesiones
    if (kind == SRC_REGION && IsRectEmpty(&g_region)) kind = SRC_MONITOR;
    Check(g_hRMon, kind == SRC_MONITOR);
    Check(g_hRReg, kind == SRC_REGION);
    FillMonitors();
    SendMessageW(g_hCMon, CB_SETCURSEL, std::min<int>((int)RegGet(L"Pantalla", 0), (int)SendMessageW(g_hCMon, CB_GETCOUNT, 0, 0) - 1), 0);
    FillWindows();
    SetRegionLabel();
    Check(g_hPrintWin, RegGet(L"Tapada", 1) != 0);
    Check(g_hCursor, RegGet(L"Cursor", 1) != 0);
    Check(g_hWatermark, RegGet(L"Marca", 1) != 0);
    Check(g_hHideSelf, RegGet(L"Ocultarme", 1) != 0);
    Check(g_hCount, RegGet(L"CuentaAtras", 0) != 0);
    Check(g_hDeskOn, RegGet(L"AudioEscritorio", 1) != 0);
    Check(g_hMicOn, RegGet(L"AudioMicro", 0) != 0);
    SendMessageW(g_hDeskVol, TBM_SETPOS, TRUE, RegGet(L"VolEscritorio", 100));
    SendMessageW(g_hMicVol, TBM_SETPOS, TRUE, RegGet(L"VolMicro", 100));
}

static void Card(HDC dc, const RECT& r, const wchar_t* title) {
    HBRUSH b = CreateSolidBrush(K_BG);
    HPEN p = CreatePen(PS_SOLID, 1, K_BORDER);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, S(12), S(12));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
    HGDIOBJ of = SelectObject(dc, g_hFontBold);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, K_ACCENT);
    RECT t = { r.left + S(12), r.top + S(6), r.right - S(12), r.top + S(26) };
    DrawTextW(dc, title, -1, &t, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, of);
}

static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom, pad = S(10), gap = S(10), rh = S(28), th = S(30);
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int bottom = H - (sr.bottom - sr.top) - pad;
    int dockH = S(262);
    int topB = bottom - dockH - gap;
    int listW = std::max(S(300), W * 28 / 100);
    g_cPrev = { pad, pad, W - pad - listW - gap, topB };
    g_cList = { W - pad - listW, pad, W - pad, topB };
    int cw = (W - 2 * pad - 3 * gap) / 4;
    g_cSrc = { pad, topB + gap, pad + cw, bottom };
    g_cMix = { g_cSrc.right + gap, topB + gap, g_cSrc.right + gap + cw, bottom };
    g_cOut = { g_cMix.right + gap, topB + gap, g_cMix.right + gap + cw, bottom };
    g_cCtl = { g_cOut.right + gap, topB + gap, W - pad, bottom };
    auto inner = [&](const RECT& c) { RECT r = { c.left + S(12), c.top + th, c.right - S(12), c.bottom - S(10) }; return r; };
    RECT p = inner(g_cPrev);
    MoveWindow(g_hPreview, p.left - S(4), p.top, p.right - p.left + S(8), p.bottom - p.top + S(2), TRUE);
    RECT l = inner(g_cList);
    MoveWindow(g_hList, l.left - S(4), l.top, l.right - l.left + S(8), l.bottom - l.top + S(2), TRUE);

    RECT s = inner(g_cSrc);
    int x = s.left, y = s.top, w = s.right - s.left, lw = S(86);
    MoveWindow(g_hRMon, x, y, lw, rh, TRUE);
    MoveWindow(g_hCMon, x + lw, y + S(1), w - lw, S(300), TRUE); y += rh + S(3);
    MoveWindow(g_hRWin, x, y, lw, rh, TRUE);
    MoveWindow(g_hCWin, x + lw, y + S(1), w - lw - S(34), S(400), TRUE);
    MoveWindow(g_hWRefresh, s.right - S(30), y, S(30), S(26), TRUE); y += rh + S(3);
    MoveWindow(g_hRReg, x, y, lw, rh, TRUE);
    MoveWindow(g_hBReg, x + lw, y, S(120), S(26), TRUE);
    MoveWindow(g_hLReg, x + lw + S(126), y, w - lw - S(126), S(26), TRUE); y += rh + S(8);
    for (HWND hh : { g_hPrintWin, g_hCursor, g_hWatermark, g_hHideSelf }) { MoveWindow(hh, x, y, w, S(24), TRUE); y += S(26); }

    RECT m = inner(g_cMix);
    x = m.left; y = m.top; w = m.right - m.left;
    for (int k = 0; k < 2; ++k) {
        HWND on = k ? g_hMicOn : g_hDeskOn, dev = k ? g_hMicDev : g_hDeskDev, met = k ? g_hMicMeter : g_hDeskMeter, vol = k ? g_hMicVol : g_hDeskVol, pct = k ? g_hMicPct : g_hDeskPct;
        int cbx = x + S(150);
        MoveWindow(on, x, y, S(148), rh, TRUE);
        MoveWindow(dev, cbx, y + S(1), w - (cbx - x), S(300), TRUE); y += rh + S(4);
        MoveWindow(met, x, y, w, S(14), TRUE); y += S(18);
        MoveWindow(vol, x - S(4), y, w - S(46), S(26), TRUE);
        MoveWindow(pct, x + w - S(46), y, S(46), S(26), TRUE); y += S(26) + S(14);
    }

    RECT o = inner(g_cOut);
    x = o.left; y = o.top; w = o.right - o.left; lw = S(84);
    struct { HWND l, c; } rows[] = { { g_hLFps, g_hFps }, { g_hLQual, g_hQual }, { g_hLScale, g_hScale } };
    for (auto& r : rows) { MoveWindow(r.l, x, y, lw, rh, TRUE); MoveWindow(r.c, x + lw, y + S(1), w - lw, S(300), TRUE); y += rh + S(4); }
    MoveWindow(g_hLDir, x, y, lw, rh, TRUE);
    MoveWindow(g_hDir, x + lw, y + S(1), w - lw - S(36), S(26), TRUE);
    MoveWindow(g_hDirBtn, o.right - S(32), y + S(1), S(32), S(26), TRUE); y += rh + S(6);
    MoveWindow(g_hCount, x, y, w, S(24), TRUE); y += S(28);
    MoveWindow(g_hOutInfo, x, y, w, o.bottom - y, TRUE);

    RECT c = inner(g_cCtl);
    x = c.left; y = c.top - S(4); w = c.right - c.left;
    MoveWindow(g_hTime, x, y, w, S(40), TRUE); y += S(42);
    int bh = (c.bottom - y - 4 * S(6)) / 5;
    for (HWND hh : { g_hRec, g_hPause, g_hShot, g_hRegShot, g_hOpenDir }) { MoveWindow(hh, x, y, w, bh, TRUE); y += bh + S(6); }

    int parts[5] = { S(260), S(470), S(680), std::max(S(780), W - S(250)), -1 };
    SendMessageW(g_hStatus, SB_SETPARTS, 5, (LPARAM)parts);
    InvalidateRect(g_hWnd, nullptr, TRUE);
}

static void DrawButton(DRAWITEMSTRUCT* d) {
    int id = (int)d->CtlID;
    bool en = !(d->itemState & ODS_DISABLED), down = (d->itemState & ODS_SELECTED) != 0, focus = (d->itemState & ODS_FOCUS) != 0;
    COLORREF bg = RGB(38, 43, 56), fg = K_TEXT;
    if (id == IDC_REC) bg = g_eng.recording ? RGB(200, 45, 55) : g_countdown > 0 ? RGB(150, 90, 20) : RGB(150, 30, 45);
    if (id == IDC_PAUSE && g_eng.paused) bg = RGB(150, 115, 25);
    if (id == IDC_SHOT || id == IDC_REGSHOT) bg = RGB(70, 45, 110);
    if (!en) { bg = RGB(30, 33, 42); fg = K_DIM; }
    if (down) bg = RGB(GetRValue(bg) * 3 / 4, GetGValue(bg) * 3 / 4, GetBValue(bg) * 3 / 4);
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    FillRect(dc, &r, g_kBg);
    HBRUSH b = CreateSolidBrush(bg);
    HPEN p = CreatePen(PS_SOLID, 1, focus ? K_ACCENT : bg);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, S(10), S(10));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
    wchar_t t[128];
    GetWindowTextW(d->hwndItem, t, 128);
    HGDIOBJ of = SelectObject(dc, g_hFontBold);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    DrawTextW(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, of);
}

static LRESULT TrackDraw(NMCUSTOMDRAW* cd) {
    if (cd->dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (cd->dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
    HDC dc = cd->hdc;
    if (cd->dwItemSpec == TBCD_CHANNEL) {
        RECT r = cd->rc;
        int cy = (r.top + r.bottom) / 2;
        RECT ch = { r.left, cy - S(2), r.right, cy + S(2) };
        HBRUSH b = CreateSolidBrush(K_BORDER);
        FillRect(dc, &ch, b);
        DeleteObject(b);
        RECT th;
        SendMessageW(cd->hdr.hwndFrom, TBM_GETTHUMBRECT, 0, (LPARAM)&th);
        RECT fill = { r.left, cy - S(2), (th.left + th.right) / 2, cy + S(2) };
        HBRUSH a = CreateSolidBrush(K_ACCENT);
        FillRect(dc, &fill, a);
        DeleteObject(a);
        return CDRF_SKIPDEFAULT;
    }
    if (cd->dwItemSpec == TBCD_THUMB) {
        RECT r = cd->rc;
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, rr = S(7);
        HBRUSH b = CreateSolidBrush(RGB(235, 225, 255));
        HPEN p = CreatePen(PS_SOLID, 1, K_ACCENT);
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

static double g_cpuLast = 0;
static void UpdateStatus() {
    auto set = [](int i, const std::wstring& s) {
        wchar_t cur[512] = {};
        SendMessageW(g_hStatus, SB_GETTEXTW, i, (LPARAM)cur);
        if (s != cur) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)s.c_str());
    };
    static FILETIME pi, pk, pu;
    FILETIME i, k, u;
    if (GetSystemTimes(&i, &k, &u)) {
        auto v = [](FILETIME f) { return ((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime; };
        ULONGLONG di = v(i) - v(pi), dk = v(k) - v(pk), du = v(u) - v(pu);
        if (dk + du > 0 && v(pi)) g_cpuLast = 100.0 * (double)(dk + du - di) / (dk + du);
        pi = i; pk = k; pu = u;
    }
    if (g_eng.recording) {
        double el = g_eng.Elapsed();
        std::wstring file;
        { std::lock_guard<std::mutex> lk(g_eng.infoMx); file = g_eng.lastFile; }
        WIN32_FILE_ATTRIBUTE_DATA fa = {};
        double size = GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &fa) ? (double)(((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) : 0;
        set(0, (g_eng.paused ? L"❚❚ En pausa  " : L"● Grabando  ") + FmtTime(el));
        set(1, Fmt(L"%.1f fps  ·  %d perdidos", (double)g_eng.realFps, (int)g_eng.dropped));
        set(2, FormatBytes(size) + (el > 1 ? L"  ·  " + FormatMbps(size / el) : L""));
        SetWindowTextW(g_hTime, FmtTime(el).c_str());
    } else {
        set(0, g_saving ? L"Guardando el vídeo..." : g_countdown > 0 ? Fmt(L"Empieza en %d...", g_countdown) : L"Listo  ·  F9 grabar  ·  F8 captura");
        std::wstring m;
        { std::lock_guard<std::mutex> lk(g_eng.infoMx); m = g_eng.method; }
        set(1, L"Captura: " + (m.empty() ? std::wstring(L"—") : m));
        set(2, Fmt(L"%d archivos", (int)g_files.size()));
    }
    set(3, Fmt(L"CPU %.0f%%  ·  ", g_cpuLast) + g_msg);
    set(4, kCredit);
    // resumen de salida (antes de grabar)
    if (!g_eng.recording && !g_saving) {
        int sw, sh;
        { std::lock_guard<std::mutex> lk(g_eng.infoMx); sw = g_eng.srcW; sh = g_eng.srcH; }
        if (sw > 0) {
            int sc = kScaleList[std::max(0, CbSel(g_hScale))], fps = kFpsList[std::max(0, CbSel(g_hFps))];
            int w = (sw * sc / 100) & ~1, h = (sh * sc / 100) & ~1;
            bool au = Checked(g_hDeskOn) || Checked(g_hMicOn);
            std::wstring t = Fmt(L"Saldrá: %d × %d · %d fps · ~%.1f Mbps\nMP4 (H.264", w, h, fps, KbpsFor(w, h, fps, std::max(0, CbSel(g_hQual))) / 1000.0) + (au ? L" + audio AAC)" : L", sin audio)");
            if (!g_hotkeyErr.empty()) t += L"\n" + g_hotkeyErr;
            if (GetText(g_hOutInfo) != t) SetWindowTextW(g_hOutInfo, t.c_str());
        }
    }
}

static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_RMON: case IDC_RWIN: case IDC_RREG:
        if (id == IDC_RREG && IsRectEmpty(&g_region)) { ChooseRegion(); break; }
        if (id == IDC_RWIN && g_wins.empty()) FillWindows();
        ApplySource();
        break;
    case IDC_CMON: if (code == CBN_SELCHANGE) { Check(g_hRMon, true); Check(g_hRWin, false); Check(g_hRReg, false); ApplySource(); } break;
    case IDC_CWIN:
        if (code == CBN_DROPDOWN) FillWindows();
        if (code == CBN_SELCHANGE) { Check(g_hRMon, false); Check(g_hRWin, true); Check(g_hRReg, false); ApplySource(); }
        break;
    case IDC_WREFRESH: FillWindows(); FillMonitors(); ApplySource(); break;
    case IDC_BREG: ChooseRegion(); break;
    case IDC_PRINTWIN: case IDC_CURSOR: case IDC_WATERMARK: ApplySource(); break;
    case IDC_FPS: case IDC_QUAL: case IDC_SCALE: if (code == CBN_SELCHANGE) ApplySource(); break;
    case IDC_HIDESELF: SetHideSelf(); break;
    case IDC_COUNT: RegSet(L"CuentaAtras", Checked(g_hCount)); break;
    case IDC_DESKON: g_eng.desk.enabled = Checked(g_hDeskOn); RegSet(L"AudioEscritorio", Checked(g_hDeskOn)); break;
    case IDC_MICON: g_eng.mic.enabled = Checked(g_hMicOn); RegSet(L"AudioMicro", Checked(g_hMicOn)); break;
    case IDC_DESKDEV: case IDC_MICDEV:
        if (code == CBN_SELCHANGE) {
            bool d = id == IDC_DESKDEV;
            int i = CbSel(d ? g_hDeskDev : g_hMicDev);
            auto& v = d ? g_outDevs : g_inDevs;
            std::wstring dev = i > 0 && i - 1 < (int)v.size() ? v[i - 1].id : L"";
            (d ? g_eng.desk : g_eng.mic).SetDevice(dev);
            RegSetS(d ? L"DispSalida" : L"DispMicro", dev);
        }
        break;
    case IDC_DIRBTN: {
        BROWSEINFOW bi = {};
        bi.hwndOwner = g_hWnd;
        bi.lpszTitle = L"Carpeta donde guardar vídeos y capturas";
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        PIDLIST_ABSOLUTE pid = SHBrowseForFolderW(&bi);
        if (pid) {
            wchar_t p[MAX_PATH];
            if (SHGetPathFromIDListW(pid, p)) { SetWindowTextW(g_hDir, p); RegSetS(L"Carpeta", p); RefreshFiles(); }
            CoTaskMemFree(pid);
        }
        break;
    }
    case IDC_DIR: if (code == EN_KILLFOCUS) { RegSetS(L"Carpeta", TrimSpaces(GetText(g_hDir))); RefreshFiles(); } break;
    case IDC_REC: ToggleRecord(); break;
    case IDC_PAUSE: TogglePause(); break;
    case IDC_SHOT: g_eng.shotReq = true; break;
    case IDC_REGSHOT: RegionShot(); break;
    case IDC_OPENDIR: ShellExecuteW(g_hWnd, L"open", OutDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    }
}

static void OnVolume(HWND tb) {
    int v = (int)SendMessageW(tb, TBM_GETPOS, 0, 0);
    bool d = tb == g_hDeskVol;
    (d ? g_eng.desk : g_eng.mic).vol = v / 100.0f;
    SetWindowTextW(d ? g_hDeskPct : g_hMicPct, Fmt(L"%d%%", v).c_str());
    RegSet(d ? L"VolEscritorio" : L"VolMicro", v);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        SetTimer(h, 1, 100, nullptr);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(1150); mm->ptMinTrackSize.y = S(700); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        Dib b;
        if (b.Make(rc.right, rc.bottom)) {
            if (HBITMAP wb = WallFor(hdc, rc.right, rc.bottom)) {
                HDC m = CreateCompatibleDC(hdc);
                HGDIOBJ o = SelectObject(m, wb);
                BitBlt(b.dc, 0, 0, rc.right, rc.bottom, m, 0, 0, SRCCOPY);
                SelectObject(m, o);
                DeleteDC(m);
                Dib black;
                black.Make(1, 1);
                black.Clear(0xFF000000);
                BLENDFUNCTION bf = { AC_SRC_OVER, 0, 150, 0 };
                AlphaBlend(b.dc, 0, 0, rc.right, rc.bottom, black.dc, 0, 0, 1, 1, bf);
            } else FillRect(b.dc, &rc, g_kBg);
            Card(b.dc, g_cPrev, L"VISTA PREVIA   (doble clic = grabar / parar)");
            Card(b.dc, g_cList, L"GRABACIONES Y CAPTURAS");
            Card(b.dc, g_cSrc, L"FUENTE");
            Card(b.dc, g_cMix, L"MEZCLADOR DE AUDIO");
            Card(b.dc, g_cOut, L"AJUSTES DE SALIDA");
            Card(b.dc, g_cCtl, L"CONTROLES");
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, b.dc, 0, 0, SRCCOPY);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        if (wp == 1) {
            TickMeters();
            static int n = 0;
            if (++n % 5 == 0) UpdateStatus();
            if (g_eng.recording) InvalidateRect(g_hPreview, nullptr, FALSE);
        } else if (wp == 2) {
            if (--g_countdown <= 0) { KillTimer(h, 2); g_countdown = 0; DoStartRecording(); }
            else MessageBeep(MB_OK);
            InvalidateRect(g_hPreview, nullptr, FALSE);
            UpdateButtons();
        }
        return 0;
    case WM_HOTKEY:
        if (wp == HK_REC) ToggleRecord();
        else if (wp == HK_PAUSE) TogglePause();
        else if (wp == HK_SHOT) g_eng.shotReq = true;
        else if (wp == HK_REGSHOT) RegionShot();
        UpdateStatus();
        return 0;
    case WM_APP_PREVIEW: g_eng.prevPending = false; InvalidateRect(g_hPreview, nullptr, FALSE); return 0;
    case WM_APP_SHOT: {
        Dib d;
        { std::lock_guard<std::mutex> lk(g_eng.prevMx); d.CopyFrom(g_eng.shot); }
        SaveShot(d, L"Captura");
        UpdateStatus();
        return 0;
    }
    case WM_APP_SAVED: {
        std::unique_ptr<std::wstring> f((std::wstring*)lp);
        g_saving = false;
        if (wp) {
            WIN32_FILE_ATTRIBUTE_DATA fa = {};
            double size = GetFileAttributesExW(f->c_str(), GetFileExInfoStandard, &fa) ? (double)(((ULONGLONG)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) : 0;
            g_msg = L"Vídeo guardado: " + FileNameOf(*f) + L"  (" + FormatBytes(size) + L")";
            MessageBeep(MB_OK);
        } else g_msg = L"Error al cerrar el vídeo";
        SetWindowTextW(g_hTime, L"00:00:00");
        RefreshFiles();
        UpdateButtons();
        UpdateStatus();
        return 0;
    }
    case WM_DRAWITEM: DrawButton((DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_HSCROLL: if ((HWND)lp == g_hDeskVol || (HWND)lp == g_hMicVol) OnVolume((HWND)lp); return 0;
    case WM_CTLCOLORSTATIC:
        if ((HWND)lp == g_hTime) { SetTextColor((HDC)wp, g_eng.recording ? (g_eng.paused ? K_YELLOW : RGB(255, 90, 100)) : K_TEXT2); SetBkColor((HDC)wp, K_BG); return (LRESULT)g_kBg; }
        if ((HWND)lp == g_hOutInfo || (HWND)lp == g_hLReg) { SetTextColor((HDC)wp, K_CYAN); SetBkColor((HDC)wp, K_BG); return (LRESULT)g_kBg; }
        return DarkCtlColor(msg, wp, lp);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(msg, wp, lp);
    case WM_NOTIFY: {
        auto* nh = (NMHDR*)lp;
        if (nh->code == NM_CUSTOMDRAW && (nh->hwndFrom == g_hDeskVol || nh->hwndFrom == g_hMicVol)) return TrackDraw((NMCUSTOMDRAW*)lp);
        if (nh->hwndFrom == g_hList) {
            if (nh->code == LVN_GETDISPINFOW) {
                auto* di = (NMLVDISPINFOW*)lp;
                int i = di->item.iItem;
                if (i < 0 || i >= (int)g_files.size() || !(di->item.mask & LVIF_TEXT)) return 0;
                static std::wstring s;
                auto& f = g_files[i];
                switch (di->item.iSubItem) {
                case 0: s = (f.video ? L"🎬  " : L"🖼  ") + f.name; break;
                case 1: s = f.video ? (f.secs >= 0 ? FmtTime(f.secs) : L"…") : L"imagen"; break;
                case 2: s = FormatBytes((double)f.size); break;
                case 3: s = FileTimeLocalText(f.t, L"%02d/%02d %02d:%02d"); break;
                }
                di->item.pszText = (LPWSTR)s.c_str();
                return 0;
            }
            if (nh->code == NM_DBLCLK) { int i = SelFile(); if (i >= 0) ShellExecuteW(h, L"open", g_files[i].path.c_str(), nullptr, nullptr, SW_SHOWNORMAL); return 0; }
            if (nh->code == NM_RCLICK) { POINT pt; GetCursorPos(&pt); FileMenu(pt); UpdateStatus(); return 0; }
            if (nh->code == NM_CUSTOMDRAW) {
                auto* cd = (NMLVCUSTOMDRAW*)lp;
                if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) return CDRF_NOTIFYSUBITEMDRAW;
                if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                    int i = (int)cd->nmcd.dwItemSpec;
                    bool v = i >= 0 && i < (int)g_files.size() && g_files[i].video;
                    cd->clrText = cd->iSubItem == 0 ? (v ? K_TEXT : K_AQUA) : cd->iSubItem == 1 ? K_YELLOW : K_TEXT2;
                    return CDRF_DODEFAULT;
                }
            }
        }
        return 0;
    }
    case WM_COMMAND: OnCommand(LOWORD(wp), HIWORD(wp)); UpdateStatus(); return 0;
    case WM_DISPLAYCHANGE: FillMonitors(); ApplySource(); return 0;
    case WM_CLOSE:
        if (g_saving) { MessageBoxW(h, L"Espera un momento: se está guardando el vídeo.", L"Grabador", MB_ICONINFORMATION); return 0; }
        if (g_eng.recording) {
            if (MessageBoxW(h, L"Estás grabando. ¿Parar, guardar el vídeo y salir?", L"Grabador", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
            g_eng.StopRecording(nullptr);   // cierra el archivo antes de salir
        }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        for (int i = HK_REC; i <= HK_REGSHOT; ++i) UnregisterHotKey(h, i);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Modos sin ventana (para pruebas)
//   Grabador.exe /grabar salida.mp4 SEGUNDOS [fps] [escala%] [sinaudio]
//   Grabador.exe /captura salida.png
//   Grabador.exe /miniatura video.mp4 salida.png [segundo]   (+ salida.png.txt con la info)
// ---------------------------------------------------------------------
static void WriteUtf8(const std::wstring& path, const std::wstring& text) {
    std::string u = WToUtf8(text);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD w;
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, u.data(), (DWORD)u.size(), &w, nullptr); CloseHandle(f); }
}
static int Headless(int argc, LPWSTR* argv) {
    std::wstring mode = argv[1];
    if (EqualsI(mode, L"/miniatura") && argc >= 4) {
        Dib d;
        VideoProbe p = ProbeVideo(argv[2], argc >= 5 ? _wtof(argv[4]) : 1.0, &d);
        double pk = 0, rms = 0, as = 0;
        ProbeAudio(argv[2], pk, rms, as);
        WriteUtf8(std::wstring(argv[3]) + L".txt", Fmt(L"ok=%d duracion=%.3f tamano=%dx%d audio=%d err=%s\r\naudio: segundos=%.3f pico=%.3f rms=%.4f\r\n", p.ok, p.secs, p.w, p.h, p.audio, p.err.c_str(), as, pk, rms));
        if (d.px) SavePng(d, argv[3]);
        return p.ok ? 0 : 1;
    }
    if (EqualsI(mode, L"/captura") && argc >= 3) {
        Capturer c;
        Dib d;
        Source s;
        std::wstring n;
        bool ok = c.Grab(s, d, true, n);
        if (ok) { Watermark w; w.Draw(d); ok = SavePng(d, argv[2]); }
        WriteUtf8(std::wstring(argv[2]) + L".txt", Fmt(L"ok=%d metodo=%s %dx%d nota=%s\r\n", ok, c.method.c_str(), d.w, d.h, n.c_str()));
        return ok ? 0 : 1;
    }
    if (EqualsI(mode, L"/grabar") && argc >= 4) {
        double secs = _wtof(argv[3]);
        {
            std::lock_guard<std::mutex> lk(g_eng.cfgMx);
            if (argc >= 5) g_eng.set.fps = _wtoi(argv[4]);
            if (argc >= 6) g_eng.set.scalePct = _wtoi(argv[5]);
        }
        bool noAudio = argc >= 7 && EqualsI(argv[6], L"sinaudio");
        g_eng.desk.enabled = !noAudio;
        g_eng.mic.enabled = !noAudio;
        HWND dummy = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, g_hInst, nullptr);
        g_eng.Start(dummy);
        Sleep(800);   // que arranquen captura y audio
        std::wstring err;
        if (!g_eng.StartRecording(argv[2], err)) { WriteUtf8(std::wstring(argv[2]) + L".txt", L"ERROR " + err + L"\r\n"); g_eng.Shutdown(); return 2; }
        ULONGLONG t0 = GetTickCount64();
        while (GetTickCount64() - t0 < (ULONGLONG)(secs * 1000)) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            Sleep(20);
        }
        std::wstring info;
        int fr = g_eng.frames, dr = g_eng.dropped;
        double fps = g_eng.realFps;
        { std::lock_guard<std::mutex> lk(g_eng.infoMx); info = g_eng.outInfo + L"  captura=" + g_eng.method; }
        std::wstring dn = g_eng.desk.devName + (g_eng.desk.active ? L" (activo)" : L" (inactivo) " + g_eng.desk.err), mn = g_eng.mic.devName + (g_eng.mic.active ? L" (activo)" : L" (inactivo) " + g_eng.mic.err);
        ULONGLONG ts = GetTickCount64();
        g_eng.StopRecording(nullptr);
        ULONGLONG tc = GetTickCount64() - ts;
        g_eng.Shutdown();
        VideoProbe p = ProbeVideo(argv[2], 0, nullptr);
        WriteUtf8(std::wstring(argv[2]) + L".txt", info + Fmt(L"\r\nfotogramas=%d perdidos=%d fps_real=%.1f cierre_ms=%u  ms: captura=%.1f componer=%.1f codificar=%.1f entregar=%.1f\r\n", fr, dr, fps, (unsigned)tc, (double)g_eng.msGrab, (double)g_eng.msCompose, (double)g_eng.msEncode, (double)g_eng.msHandoff) +
                  L"escritorio=" + dn + L"\r\nmicro=" + mn + Fmt(L"\r\nleido: ok=%d duracion=%.3f %dx%d audio=%d %s\r\n", p.ok, p.secs, p.w, p.h, p.audio, p.err.c_str()));
        return 0;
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
        ExitProcess((UINT)r);
    }
    // una sola instancia (los atajos globales son de una)
    HANDLE single = CreateMutexW(nullptr, TRUE, L"tio.sistemas.Grabador");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND o = FindWindowW(L"GrabadorMain", nullptr)) { ShowWindow(o, SW_RESTORE); SetForegroundWindow(o); }
        return 0;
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
    lf.lfHeight = -S(26);
    g_hFontBig = CreateFontIndirectW(&lf);
    lf.lfHeight = -S(160);
    g_hFontHuge = CreateFontIndirectW(&lf);
    DarkInit();
    LoadWallpaper();

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"GrabadorMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW c2 = {};
    c2.cbSize = sizeof(c2);
    c2.hInstance = hInst;
    c2.hCursor = LoadCursor(nullptr, IDC_ARROW);
    c2.style = CS_DBLCLKS;
    c2.lpfnWndProc = PreviewProc;
    c2.lpszClassName = L"GBPreview";
    RegisterClassExW(&c2);
    c2.style = 0;
    c2.lpfnWndProc = MeterProc;
    c2.lpszClassName = L"GBMeter";
    RegisterClassExW(&c2);
    c2.lpfnWndProc = BorderProc;
    c2.lpszClassName = L"GBBorder";
    RegisterClassExW(&c2);

    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1400), (int)(wa.right - wa.left)), ht = std::min(S(900), (int)(wa.bottom - wa.top));
    std::wstring title = L"Grabador \u2014 capturas y vídeo de pantalla   \u00b7   " + std::wstring(kCredit);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wa.left + ((wa.right - wa.left) - w) / 2, wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    // valores del motor
    g_eng.desk.enabled = Checked(g_hDeskOn);
    g_eng.mic.enabled = Checked(g_hMicOn);
    g_eng.desk.vol = (float)SendMessageW(g_hDeskVol, TBM_GETPOS, 0, 0) / 100.0f;
    g_eng.mic.vol = (float)SendMessageW(g_hMicVol, TBM_GETPOS, 0, 0) / 100.0f;
    OnVolume(g_hDeskVol);
    OnVolume(g_hMicVol);
    FillAudioDevices();
    ApplySource();
    SetHideSelf();
    g_eng.Start(hwnd);
    // atajos globales
    struct { int id; UINT mod, vk; const wchar_t* n; } hk[] = { { HK_REC, 0, VK_F9, L"F9" }, { HK_PAUSE, 0, VK_F10, L"F10" }, { HK_SHOT, 0, VK_F8, L"F8" }, { HK_REGSHOT, MOD_CONTROL, VK_F8, L"Ctrl+F8" } };
    for (auto& k : hk) if (!RegisterHotKey(hwnd, k.id, k.mod | 0x4000 /*MOD_NOREPEAT*/, k.vk)) g_hotkeyErr += std::wstring(g_hotkeyErr.empty() ? L"Atajo ocupado por otro programa: " : L", ") + k.n;
    RefreshFiles();
    UpdateButtons();
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    g_msg = L"Listo. F9 graba, F8 hace una captura.";
    UpdateStatus();
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    g_eng.Shutdown();
    if (g_hBorder) DestroyWindow(g_hBorder);
    MFShutdown();
    if (single) CloseHandle(single);
    ExitProcess((UINT)msg.wParam);
}
