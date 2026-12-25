// =====================================================================
//  VozAvatar - Cambia tu voz en tiempo real y tu apariencia por un avatar
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "voz.h"
#include "camara.h"
#include "avatar.h"
#include <windowsx.h>

enum {
    IDC_MIC = 100, IDC_OUT, IDC_MONCHK, IDC_MON, IDC_VOZON, IDC_REC, IDC_BYPASS, IDC_REFRESH,
    IDC_PRESET0 = 200,
    IDC_SL0 = 300,
    IDC_CAM = 400, IDC_CAMON, IDC_CALIB, IDC_MIRROR, IDC_BG, IDC_MOVE, IDC_AVSIZE, IDC_OBS, IDC_PNG, IDC_SNAP, IDC_CREDIT,
    IDC_AV0 = 500,
    IDM_OBS_169 = 700, IDM_OBS_916, IDM_OBS_11, IDM_OBS_BORDER, IDM_OBS_TOP, IDM_OBS_CLOSE,
};
enum { SL_PITCH, SL_ROBOT, SL_DIST, SL_RADIO, SL_ECHO, SL_REVERB, SL_TREM, SL_VOL, SL_GATE, SL_COUNT };
static const wchar_t* kSlNames[SL_COUNT] = { L"Tono", L"Robot", L"Distorsi\u00f3n", L"Radio", L"Eco", L"Cueva", L"Fantasma", L"Volumen", L"Quitar ruido" };

static HFONT g_hFontHead, g_hFontBig;
static HWND g_hStatus, hMic, hOut, hMonChk, hMon, hVozOn, hRec, hBypass, hRefresh, hMeter, hVozInfo;
static HWND hPreset[kNumPresets], hSl[SL_COUNT], hSlLbl[SL_COUNT];
static HWND hCam, hCamOn, hCalib, hMirror, hBg, hMove, hSize, hObsBtn, hPng, hSnap, hCredit, hAv[AV_COUNT], hPreview;
static HWND hLblVoz, hLblMic, hLblOut, hLblPresets, hLblFine, hLblAv, hLblCam, hLblBg, hLblMove, hLblSize, hLblHint;
static std::vector<std::pair<HWND, int>> g_labels;
static HWND g_hObs = nullptr;
static bool g_obsBorderless = false, g_obsTop = false;

static std::vector<AudioDev> g_mics, g_outs;
static std::vector<CamDev> g_cams;
static VoiceEngine g_engine;
static Camera g_cam;
static FaceTracker g_tracker;
static Frame g_frame;
static int g_frameId = 0;
static int g_preset = 0, g_avatar = AV_HACKER, g_bg = BG_VERDE;
static bool g_mirror = true, g_credit = true;
static AvatarState g_av;
static DWORD g_t0 = 0, g_nextBlink = 0, g_blinkStart = 0, g_calibAt = 0;
static float g_mouthSm = 0;
static std::wstring g_msg;
static ULONG_PTR g_gdipTok = 0;

// ---------------------------------------------------------------------
//  Utilidades
// ---------------------------------------------------------------------
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static int ComboSel(HWND h) { return (int)SendMessageW(h, CB_GETCURSEL, 0, 0); }
static HWND Make(const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0, HFONT font = nullptr, HWND parent = nullptr) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, parent ? parent : g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)(font ? font : g_hFont), TRUE);
    return h;
}
static HWND Label(const wchar_t* text, int kind = 0) {
    HWND h = Make(L"STATIC", text, SS_LEFT | SS_NOPREFIX, -1, 0, kind == 1 ? g_hFontHead : kind == 2 ? g_hFontSmall : g_hFont);
    g_labels.push_back({ h, kind });
    return h;
}
static HWND Button(const wchar_t* text, int id) { return Make(L"BUTTON", text, BS_PUSHBUTTON | WS_TABSTOP, id); }
static HWND Chip(const wchar_t* text, int id) { return Make(L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, id); }
static HWND Check(const wchar_t* text, int id, bool on) { HWND h = Make(L"BUTTON", text, BS_AUTOCHECKBOX | WS_TABSTOP, id); SendMessageW(h, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); return h; }
static HWND Combo(int id) { return Make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, id); }
static HWND Slider(int id, int lo, int hi, int val) {
    HWND h = Make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, id);
    SendMessageW(h, TBM_SETRANGEMIN, FALSE, lo);
    SendMessageW(h, TBM_SETRANGEMAX, FALSE, hi);
    SendMessageW(h, TBM_SETPOS, TRUE, val);
    return h;
}
static void SetStatus() {
    std::wstring v = g_engine.running ? L"\U0001F534 Voz encendida" : L"Voz apagada";
    if (g_cam.running) v += L"  \u00B7  \U0001F4F7 c\u00e1mara";
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)v.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)g_msg.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 2, (LPARAM)kCredit);
}
static void Msg(const std::wstring& m) { g_msg = m; SetStatus(); }
static std::wstring PickSave(const std::wstring& name, const wchar_t* filter, const wchar_t* ext, const wchar_t* title) {
    wchar_t file[MAX_PATH * 2];
    lstrcpynW(file, name.c_str(), MAX_PATH * 2);
    wchar_t docs[MAX_PATH] = L"";
    SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, docs);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrInitialDir = docs;
    of.lpstrFilter = filter;
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrDefExt = ext;
    of.lpstrTitle = title;
    of.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOREADONLYRETURN;
    return GetSaveFileNameW(&of) ? file : L"";
}
static std::wstring PickOpen(const wchar_t* filter, const wchar_t* title) {
    wchar_t file[MAX_PATH * 2] = L"";
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = filter;
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 2;
    of.lpstrTitle = title;
    of.Flags = OFN_FILEMUSTEXIST | OFN_EXPLORER;
    return GetOpenFileNameW(&of) ? file : L"";
}
static bool PngClsid(CLSID& id) {
    UINT n = 0, sz = 0;
    GetImageEncodersSize(&n, &sz);
    if (!sz) return false;
    std::vector<BYTE> buf(sz);
    auto* enc = (ImageCodecInfo*)buf.data();
    GetImageEncoders(n, sz, enc);
    for (UINT i = 0; i < n; ++i) if (!wcscmp(enc[i].MimeType, L"image/png")) { id = enc[i].Clsid; return true; }
    return false;
}
static bool SavePng(Bitmap& b, const std::wstring& path) { CLSID id; return PngClsid(id) && b.Save(path.c_str(), &id, nullptr) == Ok; }
static Bitmap* LoadBitmapCopy(const std::wstring& path) {
    Bitmap src(path.c_str());
    if (src.GetLastStatus() != Ok || !src.GetWidth()) return nullptr;
    auto* b = new Bitmap(src.GetWidth(), src.GetHeight(), PixelFormat32bppARGB);
    Graphics g(b);
    g.DrawImage(&src, 0, 0, src.GetWidth(), src.GetHeight());
    return b;
}
// El ojo del icono como imagen con transparencia
static Bitmap* LogoBitmap() {
    HICON hi = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 256, 256, 0);
    if (!hi) return nullptr;
    ICONINFO ii = {};
    Bitmap* out = nullptr;
    if (GetIconInfo(hi, &ii) && ii.hbmColor) {
        BITMAP bm = {};
        GetObjectW(ii.hbmColor, sizeof(bm), &bm);
        int w = bm.bmWidth, h = bm.bmHeight;
        std::vector<uint32_t> px((size_t)w * h);
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        HDC dc = GetDC(nullptr);
        GetDIBits(dc, ii.hbmColor, 0, h, px.data(), &bi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        bool anyA = false;
        for (auto p : px) if (p >> 24) { anyA = true; break; }
        if (!anyA) for (auto& p : px) p |= 0xFF000000;
        out = new Bitmap(w, h, PixelFormat32bppARGB);
        BitmapData d;
        Rect r(0, 0, w, h);
        if (out->LockBits(&r, ImageLockModeWrite, PixelFormat32bppARGB, &d) == Ok) {
            for (int y = 0; y < h; ++y) memcpy((BYTE*)d.Scan0 + (size_t)y * d.Stride, &px[(size_t)y * w], (size_t)w * 4);
            out->UnlockBits(&d);
        }
    }
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    DestroyIcon(hi);
    return out;
}

// ---------------------------------------------------------------------
//  Voz
// ---------------------------------------------------------------------
static float SlVal(int i) { return (float)SendMessageW(hSl[i], TBM_GETPOS, 0, 0); }
static VoiceParams ParamsFromSliders() {
    VoiceParams p;
    p.pitch = SlVal(SL_PITCH) / 10.0f;
    p.robot = SlVal(SL_ROBOT) / 100.0f;
    p.robotHz = g_preset >= 0 ? kPresets[g_preset].p.robotHz : 70;
    p.dist = SlVal(SL_DIST) / 100.0f;
    p.radio = SlVal(SL_RADIO) / 100.0f;
    p.echo = SlVal(SL_ECHO) / 100.0f;
    p.reverb = SlVal(SL_REVERB) / 100.0f;
    p.trem = SlVal(SL_TREM) / 100.0f;
    p.vol = SlVal(SL_VOL) / 100.0f;
    p.gate = SlVal(SL_GATE) / 100.0f;
    p.bypass = Checked(hBypass);
    return p;
}
static void UpdateSliderLabels() {
    for (int i = 0; i < SL_COUNT; ++i) {
        float v = SlVal(i);
        std::wstring t;
        if (i == SL_PITCH) t = Fmt(L"%s: %+.1f", kSlNames[i], v / 10.0f);
        else t = Fmt(L"%s: %d%%", kSlNames[i], (int)v);
        SetWindowTextW(hSlLbl[i], t.c_str());
    }
}
static void ApplyParams() {
    static VoiceParams last;
    VoiceParams p = ParamsFromSliders();
    static float lastRobotHz = 70;
    if (g_preset < 0) p.robotHz = lastRobotHz; else lastRobotHz = p.robotHz;
    g_engine.SetParams(p);
    last = p;
    UpdateSliderLabels();
}
static void SetPreset(int k) {
    g_preset = k;
    const VoiceParams& p = kPresets[k].p;
    SendMessageW(hSl[SL_PITCH], TBM_SETPOS, TRUE, (LPARAM)lround(p.pitch * 10));
    SendMessageW(hSl[SL_ROBOT], TBM_SETPOS, TRUE, (LPARAM)lround(p.robot * 100));
    SendMessageW(hSl[SL_DIST], TBM_SETPOS, TRUE, (LPARAM)lround(p.dist * 100));
    SendMessageW(hSl[SL_RADIO], TBM_SETPOS, TRUE, (LPARAM)lround(p.radio * 100));
    SendMessageW(hSl[SL_ECHO], TBM_SETPOS, TRUE, (LPARAM)lround(p.echo * 100));
    SendMessageW(hSl[SL_REVERB], TBM_SETPOS, TRUE, (LPARAM)lround(p.reverb * 100));
    SendMessageW(hSl[SL_TREM], TBM_SETPOS, TRUE, (LPARAM)lround(p.trem * 100));
    for (int i = 0; i < kNumPresets; ++i) InvalidateRect(hPreset[i], nullptr, FALSE);
    ApplyParams();
    Msg(Fmt(L"Voz: %s", kPresets[k].name));
}
static void FillDevices() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::wstring curMic, curOut, curMon;
    int s = ComboSel(hMic);
    if (s > 0 && s - 1 < (int)g_mics.size()) curMic = g_mics[s - 1].id;
    s = ComboSel(hOut);
    bool hadOut = s >= 0;
    if (s >= 2 && s - 2 < (int)g_outs.size()) curOut = g_outs[s - 2].id;
    int outSel = s;
    s = ComboSel(hMon);
    if (s > 0 && s - 1 < (int)g_outs.size()) curMon = g_outs[s - 1].id;
    g_mics = ListAudioDevices(true);
    g_outs = ListAudioDevices(false);
    SendMessageW(hMic, CB_RESETCONTENT, 0, 0);
    SendMessageW(hOut, CB_RESETCONTENT, 0, 0);
    SendMessageW(hMon, CB_RESETCONTENT, 0, 0);
    SendMessageW(hMic, CB_ADDSTRING, 0, (LPARAM)L"Micr\u00f3fono predeterminado de Windows");
    SendMessageW(hOut, CB_ADDSTRING, 0, (LPARAM)L"Ninguna (solo mover la boca del avatar)");
    SendMessageW(hOut, CB_ADDSTRING, 0, (LPARAM)L"Altavoces / aud\u00edfonos predeterminados");
    SendMessageW(hMon, CB_ADDSTRING, 0, (LPARAM)L"Salida predeterminada de Windows");
    int micSel = 0, monSel = 0, cable = -1;
    for (size_t i = 0; i < g_mics.size(); ++i) {
        SendMessageW(hMic, CB_ADDSTRING, 0, (LPARAM)g_mics[i].name.c_str());
        if (g_mics[i].id == curMic) micSel = (int)i + 1;
    }
    int newOut = -1;
    for (size_t i = 0; i < g_outs.size(); ++i) {
        bool vc = IsVirtualCable(g_outs[i].name);
        std::wstring n = (vc ? L"\u2605 " : L"") + g_outs[i].name + (vc ? L"  (para Discord / OBS / Zoom)" : L"");
        SendMessageW(hOut, CB_ADDSTRING, 0, (LPARAM)n.c_str());
        SendMessageW(hMon, CB_ADDSTRING, 0, (LPARAM)g_outs[i].name.c_str());
        if (vc && cable < 0 && ContainsI(g_outs[i].name, L"input")) cable = (int)i;
        if (vc && cable < 0) cable = (int)i;
        if (g_outs[i].id == curOut) newOut = (int)i + 2;
        if (g_outs[i].id == curMon) monSel = (int)i + 1;
    }
    if (newOut < 0) newOut = hadOut && outSel <= 1 ? outSel : (cable >= 0 ? cable + 2 : 0);
    SendMessageW(hMic, CB_SETCURSEL, micSel, 0);
    SendMessageW(hOut, CB_SETCURSEL, newOut, 0);
    SendMessageW(hMon, CB_SETCURSEL, monSel, 0);
    std::wstring hint = cable >= 0 ? L"\u2714 Hay un cable virtual: elige \u2605 en Salida y en Discord/OBS/Zoom pon como micr\u00f3fono su \"CABLE Output\"."
                                   : L"Para usar la voz en Discord, OBS o Zoom instala un cable virtual (VB-CABLE, gratis). Lee REQUISITOS.txt.";
    SetWindowTextW(hLblHint, hint.c_str());
}
static void VoiceStart() {
    g_engine.Stop();
    int s = ComboSel(hMic);
    g_engine.inId = s > 0 && s - 1 < (int)g_mics.size() ? g_mics[s - 1].id : L"";
    s = ComboSel(hOut);
    g_engine.outOn = s >= 1;
    g_engine.outId = s >= 2 && s - 2 < (int)g_outs.size() ? g_outs[s - 2].id : L"";
    g_engine.monitorOn = Checked(hMonChk);
    s = ComboSel(hMon);
    g_engine.monId = s > 0 && s - 1 < (int)g_outs.size() ? g_outs[s - 1].id : L"";
    if (g_engine.monitorOn && g_engine.outOn && g_engine.monId == g_engine.outId && s >= 0 && ComboSel(hOut) >= 2 && s > 0) g_engine.monitorOn = false;
    ApplyParams();
    g_engine.Start();
    for (int i = 0; i < 40 && !g_engine.running && g_engine.err.empty(); ++i) Sleep(25);
    if (!g_engine.err.empty()) { Msg(L"\u2716 " + g_engine.err); g_engine.Stop(); }
    else {
        std::wstring m = L"Voz encendida: " + g_engine.inName;
        if (g_engine.outOn) m += L"  \u2192  " + g_engine.outName;
        if (g_engine.monitorOn) m += L"  (te escuchas en " + g_engine.monName + L")";
        Msg(m);
    }
    SetWindowTextW(hVozOn, g_engine.running || g_engine.err.empty() ? L"\u23F9  Apagar voz" : L"\u25B6  Encender voz");
    if (!g_engine.err.empty()) SetWindowTextW(hVozOn, L"\u25B6  Encender voz");
}
static void VoiceStop() {
    if (g_engine.recording) SendMessageW(g_hWnd, WM_COMMAND, IDC_REC, 0);
    g_engine.Stop();
    SetWindowTextW(hVozOn, L"\u25B6  Encender voz");
    Msg(L"Voz apagada.");
}
static void RestartIfRunning() { if (g_engine.running) VoiceStart(); }

// ---------------------------------------------------------------------
//  Cámara
// ---------------------------------------------------------------------
static void FillCameras() {
    g_cams = ListCameras();
    SendMessageW(hCam, CB_RESETCONTENT, 0, 0);
    SendMessageW(hCam, CB_ADDSTRING, 0, (LPARAM)L"Sin c\u00e1mara (el avatar sigue al rat\u00f3n)");
    for (auto& c : g_cams) SendMessageW(hCam, CB_ADDSTRING, 0, (LPARAM)c.name.c_str());
    SendMessageW(hCam, CB_SETCURSEL, g_cams.empty() ? 0 : 1, 0);
}
static void CamStart() {
    int s = ComboSel(hCam);
    if (s <= 0 || s - 1 >= (int)g_cams.size()) { Msg(L"Elige una c\u00e1mara en la lista."); return; }
    g_cam.Start(g_cams[s - 1].link);
    for (int i = 0; i < 80 && !g_cam.running && g_cam.err.empty(); ++i) Sleep(25);
    if (!g_cam.err.empty()) { Msg(L"\u2716 " + g_cam.err); g_cam.Stop(); return; }
    g_tracker.calibrated = false;
    g_tracker.found = false;
    SetWindowTextW(hCamOn, L"\u23F9  Apagar c\u00e1mara");
    Msg(L"C\u00e1mara encendida. Pon tu cara dentro del recuadro y pulsa \U0001F3AF Calibrar cara.");
}
static void CamStop() {
    g_cam.Stop();
    g_tracker.calibrated = false;
    g_tracker.found = false;
    g_frame = Frame();
    g_frameId = 0;
    SetWindowTextW(hCamOn, L"\U0001F4F7  Encender c\u00e1mara");
    Msg(L"C\u00e1mara apagada.");
}

// ---------------------------------------------------------------------
//  Animación (cada ~33 ms)
// ---------------------------------------------------------------------
static SceneIn BuildScene() {
    SceneIn in;
    in.avatar = g_avatar;
    in.bg = g_bg;
    in.cam = g_frame.px.empty() ? nullptr : &g_frame;
    in.mirror = g_mirror;
    in.faceFound = g_tracker.calibrated && g_tracker.found;
    in.faceX = g_tracker.cx; in.faceY = g_tracker.cy; in.faceSize = g_tracker.size; in.roll = g_tracker.roll;
    in.calX = g_tracker.calX; in.calY = g_tracker.calY; in.calSize = g_tracker.calSize;
    in.move = SendMessageW(hMove, TBM_GETPOS, 0, 0) / 100.0f;
    in.scale = SendMessageW(hSize, TBM_GETPOS, 0, 0) / 100.0f;
    in.credit = g_credit;
    in.st = g_av;
    return in;
}
static void Tick() {
    DWORD now = GetTickCount();
    g_av.t = (now - g_t0) / 1000.0f;
    // boca con la voz
    float lv = g_engine.running ? (float)g_engine.level : 0.0f;
    float db = lv > 1e-6f ? 20 * log10f(lv) : -120;
    float target = std::max(0.0f, std::min(1.0f, (db + 46) / 26));
    g_mouthSm += (target - g_mouthSm) * (target > g_mouthSm ? 0.65f : 0.25f);
    g_av.mouth = g_mouthSm;
    g_av.level = std::min(1.0f, lv * 6);
    // parpadeo
    if (!g_nextBlink) g_nextBlink = now + 2000;
    if (now >= g_nextBlink && !g_blinkStart) { g_blinkStart = now; }
    if (g_blinkStart) {
        float k = (now - g_blinkStart) / 160.0f;
        g_av.blink = k < 0.5f ? k * 2 : std::max(0.0f, 2 - k * 2);
        if (k >= 1) { g_blinkStart = 0; g_av.blink = 0; g_nextBlink = now + 1800 + (DWORD)(rand() % 4200); }
    }
    // sin cámara: los ojos siguen al ratón
    if (!(g_tracker.calibrated && g_tracker.found)) {
        POINT p;
        GetCursorPos(&p);
        RECT r;
        GetWindowRect(hPreview, &r);
        float cx = (r.left + r.right) / 2.0f, cy = (r.top + r.bottom) / 2.0f;
        float tx = std::max(-1.0f, std::min(1.0f, (p.x - cx) / std::max(1.0f, (r.right - r.left) / 1.5f)));
        float ty = std::max(-1.0f, std::min(1.0f, (p.y - cy) / std::max(1.0f, (r.bottom - r.top) / 1.5f)));
        g_av.lookX += (tx - g_av.lookX) * 0.2f;
        g_av.lookY += (ty - g_av.lookY) * 0.2f;
    }
    // cámara y seguimiento
    if (g_cam.running) {
        if (g_cam.Get(g_frame, g_frameId)) {
            if (g_calibAt && now >= g_calibAt) {
                g_calibAt = 0;
                g_tracker.Calibrate(g_frame, g_mirror);
                for (int i = 0; i < 12; ++i) g_tracker.Update(g_frame, g_mirror);
                g_tracker.calX = g_tracker.cx; g_tracker.calY = g_tracker.cy; g_tracker.calSize = g_tracker.size;
                Msg(g_tracker.found ? L"\u2714 Cara calibrada. Mu\u00e9vete: el avatar te sigue." : L"No encontr\u00e9 tu cara: m\u00e1s luz y la cara dentro del recuadro.");
            } else g_tracker.Update(g_frame, g_mirror);
        }
    } else if (!g_cam.err.empty() && g_cam.th.joinable()) {
        Msg(L"\u2716 " + g_cam.err);
        CamStop();
    }
    if (!g_engine.err.empty() && !g_engine.running && g_engine.th.joinable()) {
        std::wstring e = g_engine.err;
        g_engine.Stop();
        SetWindowTextW(hVozOn, L"\u25B6  Encender voz");
        Msg(L"\u2716 " + e);
    }
    InvalidateRect(hPreview, nullptr, FALSE);
    if (g_hObs) InvalidateRect(g_hObs, nullptr, FALSE);
    InvalidateRect(hMeter, nullptr, FALSE);
}

// ---------------------------------------------------------------------
//  Dibujo de la escena en una ventana (vista previa u OBS)
// ---------------------------------------------------------------------
static void PaintScene(HWND h, bool preview) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    int W = std::max(1, (int)rc.right), H = std::max(1, (int)rc.bottom);
    HDC mem = CreateCompatibleDC(dc);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ ob = SelectObject(mem, bmp);
    {
        Graphics g(mem);
        SceneIn in = BuildScene();
        RenderScene(g, W, H, in);
        if (preview) {
            FontFamily ff(L"Segoe UI");
            Font f(&ff, (REAL)S(13), FontStyleBold, UnitPixel);
            // miniatura de la cámara con el recuadro de calibración
            if (in.cam && in.bg != BG_CAMARA) {
                float tw = (float)S(200), th = tw * in.cam->h / std::max(1, in.cam->w);
                RectF r((REAL)S(10), H - th - S(10), tw, th);
                Bitmap* b = BitmapFromFrame(*in.cam, g_mirror, 320);
                g.DrawImage(b, r);
                delete b;
                Pen border(CA(190, 110, 255), 2);
                g.DrawRectangle(&border, r);
                if (!g_tracker.calibrated || g_calibAt) {
                    Pen dash(CA(255, 230, 90), 2);
                    dash.SetDashStyle(DashStyleDash);
                    g.DrawRectangle(&dash, r.X + r.Width * 0.37f, r.Y + r.Height * 0.28f, r.Width * 0.26f, r.Height * 0.38f);
                } else if (g_tracker.found) {
                    Pen ep(CA(80, 255, 140), 2);
                    GraphicsState st = g.Save();
                    g.TranslateTransform(r.X + g_tracker.cx * r.Width, r.Y + g_tracker.cy * r.Height);
                    g.RotateTransform(g_tracker.roll * 57.3f);
                    float ew = g_tracker.size * r.Width, eh = ew * 1.25f;
                    g.DrawEllipse(&ep, -ew / 2, -eh / 2, ew, eh);
                    g.Restore(st);
                }
            }
            std::wstring hint;
            if (g_calibAt) hint = Fmt(L"\U0001F3AF Calibrando en %d\u2026 quieto, cara dentro del recuadro amarillo", (int)((g_calibAt - GetTickCount() + 999) / 1000));
            else if (g_cam.running && !g_tracker.calibrated) hint = L"Pon tu cara en el recuadro amarillo y pulsa \U0001F3AF Calibrar cara";
            else if (g_cam.running && !g_tracker.found) hint = L"\u26A0 Cara perdida: vuelve al centro o calibra otra vez";
            if (!g_engine.running) hint += std::wstring(hint.empty() ? L"" : L"\n") + L"Enciende la voz para que la boca del avatar se mueva al hablar";
            if (!hint.empty()) {
                RectF lay((REAL)S(10), (REAL)S(8), (REAL)W - S(20), (REAL)S(60));
                RectF bb;
                g.MeasureString(hint.c_str(), -1, &f, lay, &bb);
                SolidBrush bg(CA(0, 0, 0, 150));
                g.FillRectangle(&bg, bb.X - 6, bb.Y - 3, bb.Width + 12, bb.Height + 6);
                SolidBrush tb(CA(255, 240, 200));
                g.DrawString(hint.c_str(), -1, &f, lay, nullptr, &tb);
            }
        }
    }
    BitBlt(dc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, ob);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(h, &ps);
}
static LRESULT CALLBACK PreviewProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) { PaintScene(h, true); return 0; }
    return DefWindowProcW(h, m, wp, lp);
}
// Vúmetro: entrada (gris) y salida (morado)
static LRESULT CALLBACK MeterProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        static float shownIn = 0, shownOut = 0;
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ ob = SelectObject(mem, bmp);
        FillRect(mem, &rc, g_kInput);
        float pi = g_engine.inPeak.exchange(0), po = g_engine.outPeak.exchange(0);
        shownIn = std::max(pi, shownIn * 0.85f);
        shownOut = std::max(po, shownOut * 0.85f);
        auto bar = [&](float v, int y0, int y1, COLORREF c) {
            float db = v > 1e-5f ? 20 * log10f(v) : -100;
            float k = std::max(0.0f, std::min(1.0f, (db + 60) / 60));
            RECT r = { S(2), y0, S(2) + (int)((rc.right - S(4)) * k), y1 };
            HBRUSH b = CreateSolidBrush(db > -3 ? K_RED : c);
            FillRect(mem, &r, b);
            DeleteObject(b);
        };
        int mid = rc.bottom / 2;
        bar(shownIn, S(3), mid - 1, RGB(120, 130, 150));
        bar(shownOut, mid + 1, rc.bottom - S(3), K_ACCENT);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, ob);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ---------------------------------------------------------------------
//  Ventana para OBS
// ---------------------------------------------------------------------
static void ObsSetClient(int w, int h) {
    if (!g_hObs) return;
    RECT r = { 0, 0, w, h };
    DWORD st = (DWORD)GetWindowLongW(g_hObs, GWL_STYLE), ex = (DWORD)GetWindowLongW(g_hObs, GWL_EXSTYLE);
    AdjustWindowRectEx(&r, st, FALSE, ex);
    SetWindowPos(g_hObs, nullptr, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static void ObsBorder(bool borderless) {
    RECT cr;
    GetClientRect(g_hObs, &cr);
    g_obsBorderless = borderless;
    LONG st = GetWindowLongW(g_hObs, GWL_STYLE);
    st = borderless ? (st & ~WS_OVERLAPPEDWINDOW) | WS_POPUP : (st & ~WS_POPUP) | WS_OVERLAPPEDWINDOW;
    SetWindowLongW(g_hObs, GWL_STYLE, st);
    SetWindowPos(g_hObs, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    ObsSetClient(cr.right, cr.bottom);
}
static void ObsMenu(HWND h) {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_OBS_169, L"Tama\u00f1o 1280 \u00d7 720 (horizontal)");
    AppendMenuW(m, MF_STRING, IDM_OBS_916, L"Tama\u00f1o 720 \u00d7 1280 (vertical, TikTok)");
    AppendMenuW(m, MF_STRING, IDM_OBS_11, L"Tama\u00f1o 1080 \u00d7 1080 (cuadrado)");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (g_obsBorderless ? MF_CHECKED : 0), IDM_OBS_BORDER, L"Sin bordes (doble clic)");
    AppendMenuW(m, MF_STRING | (g_obsTop ? MF_CHECKED : 0), IDM_OBS_TOP, L"Siempre encima");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDM_OBS_CLOSE, L"Cerrar");
    POINT p;
    GetCursorPos(&p);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, h, nullptr);
    DestroyMenu(m);
    switch (c) {
    case IDM_OBS_169: ObsSetClient(1280, 720); break;
    case IDM_OBS_916: ObsSetClient(720, 1280); break;
    case IDM_OBS_11: ObsSetClient(1080, 1080); break;
    case IDM_OBS_BORDER: ObsBorder(!g_obsBorderless); break;
    case IDM_OBS_TOP: g_obsTop = !g_obsTop; SetWindowPos(h, g_obsTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); break;
    case IDM_OBS_CLOSE: DestroyWindow(h); break;
    }
}
static LRESULT CALLBACK ObsProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: PaintScene(h, false); return 0;
    case WM_NCHITTEST: {
        LRESULT r = DefWindowProcW(h, m, wp, lp);
        if (g_obsBorderless && r == HTCLIENT) return HTCAPTION;   // se arrastra desde cualquier parte
        return r;
    }
    case WM_NCLBUTTONDBLCLK: if (g_obsBorderless) { ObsBorder(false); return 0; } break;
    case WM_LBUTTONDBLCLK: ObsBorder(true); return 0;
    case WM_NCRBUTTONUP: if (g_obsBorderless) { ObsMenu(h); return 0; } break;
    case WM_RBUTTONUP: ObsMenu(h); return 0;
    case WM_DESTROY: g_hObs = nullptr; g_obsBorderless = false; return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static void OpenObs() {
    if (g_hObs) { ShowWindow(g_hObs, SW_SHOWNORMAL); SetForegroundWindow(g_hObs); return; }
    RECT r = { 0, 0, 720, 720 };
    AdjustWindowRectEx(&r, WS_OVERLAPPEDWINDOW, FALSE, 0);
    g_hObs = CreateWindowExW(0, L"VozAvatarOBS", L"VozAvatar - Avatar (capturar con OBS)", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, g_hInst, nullptr);
    DarkTitle(g_hObs);
    ShowWindow(g_hObs, SW_SHOWNORMAL);
    Msg(L"Ventana para OBS abierta. En OBS: Fuente \u2192 Captura de ventana \u2192 \"VozAvatar - Avatar\". Clic derecho: tama\u00f1os y sin bordes.");
}

// ---------------------------------------------------------------------
//  Controles
// ---------------------------------------------------------------------
static void CreateControls() {
    hLblVoz = Label(L"\U0001F399  VOZ EN TIEMPO REAL", 1);
    hLblMic = Label(L"Micr\u00f3fono");
    hMic = Combo(IDC_MIC);
    hLblOut = Label(L"Salida");
    hOut = Combo(IDC_OUT);
    hMonChk = Check(L"Escucharme en:", IDC_MONCHK, false);
    hMon = Combo(IDC_MON);
    hRefresh = Button(L"\u21BB", IDC_REFRESH);
    hVozOn = Make(L"BUTTON", L"\u25B6  Encender voz", BS_PUSHBUTTON | WS_TABSTOP, IDC_VOZON, 0, g_hFontBig);
    hMeter = Make(L"VAMeter", L"", 0, -1);
    hVozInfo = Label(L"", 2);
    hLblHint = Label(L"", 2);
    hLblPresets = Label(L"Voces", 1);
    for (int i = 0; i < kNumPresets; ++i) hPreset[i] = Chip((std::wstring(kPresets[i].icon) + L" " + kPresets[i].name).c_str(), IDC_PRESET0 + i);
    hLblFine = Label(L"Ajuste fino", 1);
    for (int i = 0; i < SL_COUNT; ++i) {
        hSlLbl[i] = Label(L"");
        if (i == SL_PITCH) hSl[i] = Slider(IDC_SL0 + i, -120, 120, 0);
        else if (i == SL_VOL) hSl[i] = Slider(IDC_SL0 + i, 0, 200, 100);
        else if (i == SL_GATE) hSl[i] = Slider(IDC_SL0 + i, 0, 100, 50);
        else hSl[i] = Slider(IDC_SL0 + i, 0, 100, 0);
    }
    hBypass = Check(L"O\u00edr mi voz original (sin efecto)", IDC_BYPASS, false);
    hRec = Button(L"\u23FA  Grabar mi voz (WAV)", IDC_REC);

    hLblAv = Label(L"\U0001F9D1  AVATAR", 1);
    hLblCam = Label(L"C\u00e1mara");
    hCam = Combo(IDC_CAM);
    hCamOn = Button(L"\U0001F4F7  Encender c\u00e1mara", IDC_CAMON);
    hCalib = Button(L"\U0001F3AF  Calibrar cara", IDC_CALIB);
    hMirror = Check(L"Espejo", IDC_MIRROR, true);
    for (int i = 0; i < AV_COUNT; ++i) hAv[i] = Chip(kAvatarNames[i], IDC_AV0 + i);
    hLblBg = Label(L"Fondo");
    hBg = Combo(IDC_BG);
    for (int i = 0; i < BG_COUNT; ++i) SendMessageW(hBg, CB_ADDSTRING, 0, (LPARAM)kBgNames[i]);
    SendMessageW(hBg, CB_SETCURSEL, g_bg, 0);
    hLblMove = Label(L"Movimiento");
    hMove = Slider(IDC_MOVE, 0, 200, 100);
    hLblSize = Label(L"Tama\u00f1o");
    hSize = Slider(IDC_AVSIZE, 40, 160, 100);
    hObsBtn = Button(L"\U0001F4FA  Ventana para OBS", IDC_OBS);
    hPng = Button(L"\U0001F5BC  Mis im\u00e1genes PNG", IDC_PNG);
    hSnap = Button(L"\U0001F4F8  Foto PNG", IDC_SNAP);
    hCredit = Check(L"Firma", IDC_CREDIT, true);
    hPreview = Make(L"VAPreview", L"", 0, -1);
    g_hStatus = Make(STATUSCLASSNAMEW, L"", SBARS_SIZEGRIP, -1);
    int parts[3] = { S(230), S(900), -1 };
    SendMessageW(g_hStatus, SB_SETPARTS, 3, (LPARAM)parts);
}
static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int sbH = sr.bottom - sr.top;
    int pad = S(14), lw = S(430), x = pad, y = S(10), rowH = S(24), gap = S(6);
    auto mv = [](HWND h, int X, int Y, int W, int H) { MoveWindow(h, X, Y, W, H, FALSE); };
    // --- voz ---
    mv(hLblVoz, x, y, lw, S(24)); y += S(28);
    mv(hLblMic, x, y + S(3), S(120), rowH); mv(hMic, x + S(125), y, lw - S(125) - S(34), S(300)); mv(hRefresh, x + lw - S(30), y, S(30), rowH); y += rowH + gap;
    mv(hLblOut, x, y + S(3), S(120), rowH); mv(hOut, x + S(125), y, lw - S(125), S(300)); y += rowH + gap;
    mv(hMonChk, x, y, S(122), rowH); mv(hMon, x + S(125), y, lw - S(125), S(300)); y += rowH + gap;
    mv(hLblHint, x, y, lw, S(30)); y += S(32);
    mv(hVozOn, x, y, S(170), S(36)); mv(hMeter, x + S(180), y + S(4), lw - S(180), S(28)); y += S(40);
    mv(hVozInfo, x, y, lw, S(18)); y += S(22);
    mv(hLblPresets, x, y, lw, S(22)); y += S(26);
    int cols = 4, cw = (lw - (cols - 1) * S(6)) / cols, ch = S(28);
    for (int i = 0; i < kNumPresets; ++i) mv(hPreset[i], x + (i % cols) * (cw + S(6)), y + (i / cols) * (ch + S(6)), cw, ch);
    y += ((kNumPresets + cols - 1) / cols) * (ch + S(6)) + S(2);
    mv(hLblFine, x, y, lw, S(22)); y += S(24);
    int slH = S(25);
    for (int i = 0; i < SL_COUNT; ++i) {
        int col = i % 2, cx = x + col * (lw / 2 + S(4)), w = lw / 2 - S(4);
        int yy = y + (i / 2) * (slH * 2);
        mv(hSlLbl[i], cx, yy, w, S(18));
        mv(hSl[i], cx - S(4), yy + S(17), w + S(8), S(26));
    }
    y += ((SL_COUNT + 1) / 2) * (slH * 2) + S(4);
    mv(hBypass, x, y, S(240), rowH); mv(hRec, x + lw - S(180), y - S(2), S(180), S(28));
    // --- avatar ---
    int ax = x + lw + S(22), aw = rc.right - ax - pad;
    y = S(10);
    mv(hLblAv, ax, y, aw, S(24)); y += S(28);
    mv(hLblCam, ax, y + S(3), S(60), rowH);
    int bw1 = S(160), bw2 = S(140), chkw = S(80);
    int comboW = std::max(S(150), aw - S(64) - bw1 - bw2 - chkw - S(18));
    mv(hCam, ax + S(64), y, comboW, S(300));
    int bx = ax + S(64) + comboW + S(6);
    mv(hCamOn, bx, y - S(2), bw1, S(28)); bx += bw1 + S(6);
    mv(hCalib, bx, y - S(2), bw2, S(28)); bx += bw2 + S(6);
    mv(hMirror, bx, y, chkw, rowH);
    y += rowH + S(10);
    int avw = (aw - (AV_COUNT - 1) * S(6)) / AV_COUNT;
    for (int i = 0; i < AV_COUNT; ++i) mv(hAv[i], ax + i * (avw + S(6)), y, avw, S(30));
    y += S(38);
    mv(hLblBg, ax, y + S(3), S(50), rowH);
    mv(hBg, ax + S(54), y, S(260), S(300));
    int sx = ax + S(330);
    int slw = std::max(S(80), (aw - S(330) - S(170)) / 2);
    mv(hLblMove, sx, y + S(3), S(80), rowH); mv(hMove, sx + S(80), y, slw, S(26));
    sx += S(80) + slw + S(10);
    mv(hLblSize, sx, y + S(3), S(60), rowH); mv(hSize, sx + S(60), y, std::max(S(60), ax + aw - sx - S(60)), S(26));
    y += rowH + S(10);
    bx = ax;
    mv(hObsBtn, bx, y, S(190), S(30)); bx += S(196);
    mv(hPng, bx, y, S(190), S(30)); bx += S(196);
    mv(hSnap, bx, y, S(130), S(30)); bx += S(136);
    mv(hCredit, bx + S(6), y + S(3), S(90), rowH);
    y += S(40);
    mv(hPreview, ax, y, aw, std::max(S(100), (int)rc.bottom - sbH - y - S(10)));
    InvalidateRect(g_hWnd, nullptr, TRUE);
}
static void DrawChip(DRAWITEMSTRUCT* di) {
    int id = (int)di->CtlID;
    bool sel = (id >= IDC_PRESET0 && id < IDC_PRESET0 + kNumPresets && id - IDC_PRESET0 == g_preset) || (id >= IDC_AV0 && id < IDC_AV0 + AV_COUNT && id - IDC_AV0 == g_avatar);
    bool down = (di->itemState & ODS_SELECTED) != 0, focus = (di->itemState & ODS_FOCUS) != 0;
    HDC dc = di->hDC;
    RECT r = di->rcItem;
    FillRect(dc, &r, g_kBg);
    HBRUSH b = CreateSolidBrush(sel ? K_ACCENT : down ? K_BORDER : K_INPUT);
    HPEN p = CreatePen(PS_SOLID, 1, sel ? RGB(220, 170, 255) : focus ? K_ACCENT : K_BORDER);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, S(10), S(10));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
    wchar_t t[128];
    GetWindowTextW(di->hwndItem, t, 128);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, sel ? RGB(255, 255, 255) : K_TEXT);
    HGDIOBJ of = SelectObject(dc, sel ? g_hFontBold : g_hFont);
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
        RECT chn = { r.left, cy - S(2), r.right, cy + S(2) };
        HBRUSH b = CreateSolidBrush(K_BORDER);
        FillRect(dc, &chn, b);
        DeleteObject(b);
        RECT th;
        SendMessageW(cd->hdr.hwndFrom, TBM_GETTHUMBRECT, 0, (LPARAM)&th);
        int from = r.left;
        if (cd->hdr.hwndFrom == hSl[SL_PITCH]) from = (r.left + r.right) / 2;   // el tono parte del centro
        int to = (th.left + th.right) / 2;
        RECT fill = { std::min(from, to), cy - S(2), std::max(from, to), cy + S(2) };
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
    return CDRF_DODEFAULT;
}
static void OnCommand(int id, int code) {
    if (id >= IDC_PRESET0 && id < IDC_PRESET0 + kNumPresets) { SetPreset(id - IDC_PRESET0); return; }
    if (id >= IDC_AV0 && id < IDC_AV0 + AV_COUNT) {
        g_avatar = id - IDC_AV0;
        for (auto h : hAv) InvalidateRect(h, nullptr, FALSE);
        if (g_avatar == AV_CUSTOM && !g_custom[0]) Msg(L"Pulsa \U0001F5BC Mis im\u00e1genes PNG para cargar tu personaje (boca cerrada y boca abierta).");
        else Msg(Fmt(L"Avatar: %s", kAvatarNames[g_avatar]));
        return;
    }
    switch (id) {
    case IDC_VOZON: if (g_engine.running) VoiceStop(); else VoiceStart(); SetStatus(); break;
    case IDC_REFRESH: FillDevices(); FillCameras(); Msg(L"Dispositivos actualizados."); break;
    case IDC_MIC: case IDC_OUT: case IDC_MON: if (code == CBN_SELCHANGE) RestartIfRunning(); break;
    case IDC_MONCHK:
        if (Checked(hMonChk) && ComboSel(hOut) == 1 && ComboSel(hMon) == 0) Msg(L"Ojo: la salida ya son tus altavoces; no hace falta \"Escucharme\".");
        else if (Checked(hMonChk)) Msg(L"Usa aud\u00edfonos: con altavoces el micr\u00f3fono se escucha a s\u00ed mismo y pita.");
        RestartIfRunning();
        break;
    case IDC_BYPASS: ApplyParams(); break;
    case IDC_REC:
        if (g_engine.recording) {
            auto s = g_engine.StopRec();
            SetWindowTextW(hRec, L"\u23FA  Grabar mi voz (WAV)");
            if (s.empty()) { Msg(L"No se grab\u00f3 nada."); break; }
            std::wstring p = PickSave(L"mi_voz_" + NowStamp() + L".wav", L"Audio WAV\0*.wav\0", L"wav", L"Guardar la voz cambiada");
            if (p.empty()) { Msg(L"Grabaci\u00f3n descartada."); break; }
            Msg(SaveWav16(p, s, kRate) ? Fmt(L"\u2714 Guardado: %s (%.1f s)", FileNameOf(p).c_str(), s.size() / (double)kRate) : L"\u2716 No se pudo guardar el WAV");
        } else {
            if (!g_engine.running) { Msg(L"Primero enciende la voz."); break; }
            g_engine.StartRec();
            SetWindowTextW(hRec, L"\u23F9  Parar y guardar");
            Msg(L"\U0001F534 Grabando la voz cambiada\u2026");
        }
        break;
    case IDC_CAMON: if (g_cam.running) CamStop(); else CamStart(); SetStatus(); break;
    case IDC_CALIB:
        if (!g_cam.running) { Msg(L"Primero enciende la c\u00e1mara."); break; }
        g_calibAt = GetTickCount() + 2000;
        g_tracker.calibrated = false;
        break;
    case IDC_MIRROR: g_mirror = Checked(hMirror); g_tracker.calibrated = false; if (g_cam.running) Msg(L"Calibra otra vez la cara."); break;
    case IDC_CREDIT: g_credit = Checked(hCredit); break;
    case IDC_BG: if (code == CBN_SELCHANGE) { g_bg = ComboSel(hBg); if ((g_bg == BG_CAMARA || g_bg == BG_CAMBLUR) && !g_cam.running) Msg(L"Ese fondo usa la c\u00e1mara: enci\u00e9ndela."); } break;
    case IDC_OBS: OpenObs(); break;
    case IDC_PNG: {
        std::wstring a = PickOpen(L"Im\u00e1genes\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0", L"Tu personaje con la BOCA CERRADA (PNG con fondo transparente)");
        if (a.empty()) break;
        Bitmap* b0 = LoadBitmapCopy(a);
        if (!b0) { Msg(L"\u2716 No pude abrir esa imagen."); break; }
        std::wstring bpath = PickOpen(L"Im\u00e1genes\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0", L"Ahora con la BOCA ABIERTA (Cancelar si no tienes)");
        Bitmap* b1 = bpath.empty() ? nullptr : LoadBitmapCopy(bpath);
        for (auto& c : g_custom) { delete c; c = nullptr; }
        g_custom[0] = b0;
        g_custom[1] = b1;
        g_avatar = AV_CUSTOM;
        for (auto h : hAv) InvalidateRect(h, nullptr, FALSE);
        Msg(b1 ? L"\u2714 Tu personaje est\u00e1 listo: abre la boca al hablar." : L"\u2714 Tu personaje est\u00e1 listo (sin imagen de boca abierta: rebota al hablar).");
        break;
    }
    case IDC_SNAP: {
        std::wstring p = PickSave(L"avatar_" + NowStamp() + L".png", L"Imagen PNG\0*.png\0", L"png", L"Guardar foto del avatar");
        if (p.empty()) break;
        Bitmap b(1080, 1080, PixelFormat32bppARGB);
        Graphics g(&b);
        RenderScene(g, 1080, 1080, BuildScene());
        Msg(SavePng(b, p) ? L"\u2714 Foto guardada: " + FileNameOf(p) : L"\u2716 No se pudo guardar");
        break;
    }
    }
}
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        SetTimer(h, 1, 33, nullptr);
        SetTimer(h, 2, 500, nullptr);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(1150); mm->ptMinTrackSize.y = S(760); return 0; }
    case WM_TIMER:
        if (wp == 1) Tick();
        else {
            std::wstring info;
            if (g_engine.running) {
                info = g_engine.outOn ? Fmt(L"Retraso aprox. %d ms", (int)g_engine.latencyMs) : L"Solo mide tu voz (no sale por ning\u00fan lado)";
                if (g_engine.recording) info += Fmt(L"   \u00B7   \U0001F534 grabando %.0f s", g_engine.RecSeconds());
            } else info = L"Barra gris: micr\u00f3fono  \u00B7  barra morada: voz cambiada";
            wchar_t old[256];
            GetWindowTextW(hVozInfo, old, 256);
            if (info != old) SetWindowTextW(hVozInfo, info.c_str());
            SetStatus();
        }
        return 0;
    case WM_HSCROLL:
        if ((HWND)lp == hMove || (HWND)lp == hSize) return 0;
        for (int i = 0; i < SL_COUNT; ++i)
            if ((HWND)lp == hSl[i]) {
                if (i != SL_VOL && i != SL_GATE && g_preset >= 0) { g_preset = -1; for (auto hp : hPreset) InvalidateRect(hp, nullptr, FALSE); }
                ApplyParams();
            }
        return 0;
    case WM_DRAWITEM: DrawChip((DRAWITEMSTRUCT*)lp); return TRUE;
    case WM_NOTIFY: {
        auto* nh = (NMHDR*)lp;
        if (nh->code == NM_CUSTOMDRAW) {
            wchar_t cls[32] = {};
            GetClassNameW(nh->hwndFrom, cls, 32);
            if (!lstrcmpiW(cls, TRACKBAR_CLASSW)) return TrackDraw((NMCUSTOMDRAW*)lp);
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        FillRect(dc, &ps.rcPaint, g_kBg);
        RECT rc;
        GetClientRect(h, &rc);
        RECT sep = { S(14) + S(430) + S(10), S(12), S(14) + S(430) + S(11), rc.bottom - S(30) };
        HBRUSH b = CreateSolidBrush(K_BORDER);
        FillRect(dc, &sep, b);
        DeleteObject(b);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_COMMAND: OnCommand(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_CTLCOLORSTATIC: {
        HWND c = (HWND)lp;
        LRESULT r = DarkCtlColor(msg, wp, lp);
        if (c == hLblHint) SetTextColor((HDC)wp, K_CYAN);
        else for (auto& l : g_labels) if (l.first == c) { SetTextColor((HDC)wp, l.second == 1 ? K_ACCENT : l.second == 2 ? K_TEXT2 : K_TEXT); break; }
        return r;
    }
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(msg, wp, lp);
    case WM_DEVICECHANGE: return TRUE;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY:
        KillTimer(h, 1);
        g_engine.Stop();
        g_cam.Stop();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Prueba sin ventana:  VozAvatar.exe /selftest carpeta
//  (no graba tu voz ni toma fotos: solo cuenta dispositivos y mide niveles)
// ---------------------------------------------------------------------
static double PeakFreq(const std::vector<float>& x, size_t from, double f0, double f1, double step) {
    double best = 0, bestF = 0;
    for (double f = f0; f <= f1; f += step) {
        double w = 2 * kPi * f / kRate, c = 2 * cos(w), s1 = 0, s2 = 0;
        for (size_t i = from; i < x.size(); ++i) { double s0 = x[i] + c * s1 - s2; s2 = s1; s1 = s0; }
        double p = s1 * s1 + s2 * s2 - c * s1 * s2;
        if (p > best) { best = p; bestF = f; }
    }
    return bestF;
}
static Frame SynthFrame(int fx, int fy, float angDeg, bool face, unsigned seed) {
    Frame f;
    f.w = 640; f.h = 480;
    f.px.resize((size_t)f.w * f.h * 4);
    srand(seed);
    float a = angDeg * 3.14159f / 180, ca = cosf(a), sa = sinf(a);
    for (int y = 0; y < f.h; ++y)
        for (int x = 0; x < f.w; ++x) {
            uint8_t* p = &f.px[((size_t)y * f.w + x) * 4];
            int n = rand() % 21 - 10;
            int r = 70 + n, g = 95 + n, b = 150 + n;                     // pared azulada
            if (x > 470 && y > 260) { r = 40 + n; g = 120 + n; b = 60 + n; }   // planta verde
            if (y > 420) { r = 90 + n; g = 90 + n; b = 95 + n; }          // mesa gris
            if (face) {
                float dx = (float)(x - fx), dy = (float)(y - fy);
                float u = dx * ca + dy * sa, v = -dx * sa + dy * ca;     // v = eje largo
                if ((u * u) / (70.0f * 70) + (v * v) / (95.0f * 95) <= 1) { r = 210 + n; g = 155 + n; b = 125 + n; }
            }
            p[0] = (uint8_t)std::max(0, std::min(255, b));
            p[1] = (uint8_t)std::max(0, std::min(255, g));
            p[2] = (uint8_t)std::max(0, std::min(255, r));
            p[3] = 255;
        }
    return f;
}
static void SelfTest(const std::wstring& dir) {
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring log;
    int ok = 0, total = 0;
    auto check = [&](bool c, const std::wstring& what) { ++total; if (c) ++ok; log += (c ? L"[OK]   " : L"[FAIL] ") + what + L"\r\n"; };
    // 1) tono
    auto pitchTest = [&](float semis, double expect) {
        std::vector<float> x(kRate * 2);
        for (size_t i = 0; i < x.size(); ++i) x[i] = 0.4f * (float)sin(2 * kPi * 440 * i / kRate);
        VoiceFx fx;
        fx.Init();
        VoiceParams p;
        p.pitch = semis; p.gate = 0;
        fx.Process(x.data(), (int)x.size(), p);
        double f = PeakFreq(x, kRate, 100, 2000, 2);
        check(fabs(f - expect) < expect * 0.03, Fmt(L"Tono %+.0f semitonos: 440 Hz -> %.0f Hz (esperado %.0f)", semis, f, expect));
    };
    pitchTest(12, 880);
    pitchTest(-12, 220);
    pitchTest(7, 440 * pow(2.0, 7 / 12.0));
    pitchTest(0, 440);
    // 2) cada voz: sin explotar, sin silencio, sin pasar de 1
    for (int k = 0; k < kNumPresets; ++k) {
        std::vector<float> x(kRate);
        for (size_t i = 0; i < x.size(); ++i) x[i] = 0.5f * (float)(sin(2 * kPi * 180 * i / kRate) + 0.5 * sin(2 * kPi * 720 * i / kRate)) * (0.6f + 0.4f * (float)sin(2 * kPi * 3 * i / kRate));
        VoiceFx fx;
        fx.Init();
        VoiceParams p = kPresets[k].p;
        p.gate = 0;
        fx.Process(x.data(), (int)x.size(), p);
        double pk = 0, rms = 0;
        bool finite = true;
        for (float s : x) { if (!std::isfinite(s)) finite = false; pk = std::max(pk, (double)fabsf(s)); rms += (double)s * s; }
        rms = sqrt(rms / x.size());
        check(finite && pk <= 1.0 && rms > 0.02, Fmt(L"Voz %-12s pico %.2f  rms %.3f", kPresets[k].name, pk, rms));
    }
    // 3) puerta de ruido
    {
        std::vector<float> x(kRate);
        srand(1);
        for (auto& s : x) s = (rand() / (float)RAND_MAX - 0.5f) * 0.0004f;   // ruido de fondo ~ -70 dB
        VoiceFx fx;
        fx.Init();
        VoiceParams p;
        p.gate = 0.5f;
        fx.Process(x.data(), (int)x.size(), p);
        double rms = 0;
        for (size_t i = kRate / 2; i < x.size(); ++i) rms += (double)x[i] * x[i];
        rms = sqrt(rms / (kRate / 2));
        check(rms < 0.00002, Fmt(L"Quitar ruido: ruido de fondo silenciado (rms %.6f)", rms));
    }
    // 4) seguimiento de cara (cuadros sintéticos)
    {
        FaceTracker t;
        Frame f0 = SynthFrame(320, 230, 0, true, 7);
        t.Calibrate(f0, false);
        for (int i = 0; i < 12; ++i) t.Update(f0, false);
        check(t.found && fabs(t.cx - 0.5f) < 0.04f && fabs(t.cy - 230 / 480.0f) < 0.05f, Fmt(L"Calibrar: cara en (%.2f, %.2f), esperado (0.50, 0.48)", t.cx, t.cy));
        for (int s = 1; s <= 20; ++s) { Frame f = SynthFrame(320 - s * 6, 230 - s * 2, 0, true, 7 + s); t.Update(f, false); }
        for (int i = 0; i < 10; ++i) { Frame f = SynthFrame(200, 190, 0, true, 100 + i); t.Update(f, false); }
        check(t.found && fabs(t.cx - 200 / 640.0f) < 0.04f && fabs(t.cy - 190 / 480.0f) < 0.05f, Fmt(L"Seguir: cara movida a (%.2f, %.2f), esperado (0.31, 0.40)", t.cx, t.cy));
        for (int i = 0; i < 25; ++i) { Frame f = SynthFrame(200, 190, 22, true, 200 + i); t.Update(f, false); }
        float rollR = t.roll;
        for (int i = 0; i < 25; ++i) { Frame f = SynthFrame(200, 190, -22, true, 300 + i); t.Update(f, false); }
        float rollL = t.roll;
        check(rollR > 0.15f && rollL < -0.15f, Fmt(L"Inclinaci\u00f3n: %+.0f\u00b0 y %+.0f\u00b0 (cara girada \u00b122\u00b0)", rollR * 57.3f, rollL * 57.3f));
        Frame fe = SynthFrame(0, 0, 0, false, 999);
        for (int i = 0; i < 3; ++i) t.Update(fe, false);
        check(!t.found, L"Sin cara en el cuadro: se marca como perdida");
        Frame fb = SynthFrame(430, 280, 0, true, 1234);
        for (int i = 0; i < 25; ++i) t.Update(fb, false);
        check(t.found && fabs(t.cx - 430 / 640.0f) < 0.05f, Fmt(L"Vuelve a encontrar la cara en (%.2f, %.2f)", t.cx, t.cy));
        // espejo
        FaceTracker tm;
        tm.Calibrate(f0, true);
        Frame fm = SynthFrame(200, 230, 0, true, 55);
        for (int i = 0; i < 25; ++i) tm.Update(fm, true);
        check(tm.found && fabs(tm.cx - (1 - 200 / 640.0f)) < 0.05f, Fmt(L"Espejo: cara a la izquierda se ve a la derecha (%.2f)", tm.cx));
    }
    // 5) avatares a PNG
    {
        int cell = 360;
        Bitmap sheet(cell * 4, cell * 2, PixelFormat32bppARGB);
        Graphics gs(&sheet);
        for (int i = 0; i < AV_COUNT; ++i) {
            Bitmap b(cell, cell, PixelFormat32bppARGB);
            Graphics g(&b);
            SceneIn in;
            in.avatar = i;
            in.bg = i % 2 ? BG_MORADO : BG_WALL;
            in.st.mouth = i % 3 == 0 ? 0.0f : 0.8f;
            in.st.t = 1.3f + i;
            in.st.lookX = 0.4f;
            RenderScene(g, cell, cell, in);
            gs.DrawImage(&b, (i % 4) * cell, (i / 4) * cell, cell, cell);
        }
        check(SavePng(sheet, dir + L"\\avatares.png"), L"Avatares dibujados -> avatares.png");
        Bitmap s2(cell * 4, cell * 2, PixelFormat32bppARGB);
        Graphics g2(&s2);
        Frame cam = SynthFrame(330, 220, 0, true, 5);
        for (int i = 0; i < BG_COUNT && i < 8; ++i) {
            Bitmap b(cell, cell, PixelFormat32bppARGB);
            Graphics g(&b);
            SceneIn in;
            in.avatar = (i + 1) % (AV_COUNT - 1);
            in.bg = i;
            in.cam = &cam;
            in.mirror = false;
            in.faceFound = true;
            in.faceX = 0.52f; in.faceY = 0.46f; in.faceSize = 0.22f; in.roll = 0.15f;
            in.calX = 0.5f; in.calY = 0.45f; in.calSize = 0.22f;
            in.st.mouth = 0.5f;
            RenderScene(g, cell, cell, in);
            g2.DrawImage(&b, (i % 4) * cell, (i / 4) * cell, cell, cell);
        }
        check(SavePng(s2, dir + L"\\fondos.png"), L"Fondos dibujados -> fondos.png");
        DWORD t0 = GetTickCount();
        Bitmap big(1280, 720, PixelFormat32bppARGB);
        Graphics gb(&big);
        SceneIn in;
        in.avatar = AV_ROBOT; in.bg = BG_WALL;
        for (int i = 0; i < 30; ++i) { in.st.t = i / 30.0f; in.st.mouth = (i % 10) / 10.0f; RenderScene(gb, 1280, 720, in); }
        DWORD ms = GetTickCount() - t0;
        check(ms < 30 * 33, Fmt(L"Velocidad: %.1f ms por cuadro a 1280x720 (m\u00e1x. 33)", ms / 30.0));
    }
    // 6) WAV
    {
        std::vector<int16_t> s(kRate / 10, 1000);
        std::wstring p = dir + L"\\prueba.wav";
        bool w = SaveWav16(p, s, kRate);
        WIN32_FILE_ATTRIBUTE_DATA fa = {};
        GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa);
        check(w && fa.nFileSizeLow == 44 + s.size() * 2, Fmt(L"Guardar WAV (%u bytes)", fa.nFileSizeLow));
        DeleteFileW(p.c_str());
    }
    // 7) dispositivos (solo cuántos hay)
    {
        auto mics = ListAudioDevices(true), outs = ListAudioDevices(false);
        auto cams = ListCameras();
        int cables = 0;
        for (auto& o : outs) if (IsVirtualCable(o.name)) ++cables;
        log += Fmt(L"[INFO] Micr\u00f3fonos: %d  \u00B7  salidas: %d (cables virtuales: %d)  \u00B7  c\u00e1maras: %d\r\n", (int)mics.size(), (int)outs.size(), cables, (int)cams.size());
    }
    log = Fmt(L"VozAvatar selftest: %d/%d\r\n", ok, total) + log;
    std::string u = WToUtf8(log);
    FILE* f = _wfopen((dir + L"\\selftest.txt").c_str(), L"wb");
    if (f) { fwrite(u.data(), 1, u.size(), f); fclose(f); }
}
// Abre el micrófono 2 s sin salida y solo informa si llegó audio (no guarda nada)
static void MicTest(const std::wstring& dir) {
    VoiceEngine e;
    e.outOn = false;
    VoiceParams p;
    e.SetParams(p);
    e.Start();
    float pk = 0;
    std::wstring seq;
    for (int i = 0; i < 40; ++i) {
        Sleep(50);
        float v = e.inPeak.exchange(0);
        if (i >= 6) pk = std::max(pk, v);
        seq += Fmt(L"%.0f ", v > 0 ? 20 * log10f(v) : -120.0f);
    }
    bool run = e.running;
    std::wstring err = e.err, name = e.inName;
    e.Stop();
    std::wstring log = Fmt(L"Micr\u00f3fono abierto: %s\r\nNombre: %s\r\nPico de nivel: %.1f dBFS\r\n%s\r\n", run ? L"s\u00ed" : L"no", name.c_str(),
                           pk > 0 ? 20 * log10f(pk) : -120.0f, err.c_str());
    log += L"Por 50 ms (dB): " + seq + L"\r\n";
    Camera c;
    auto cams = ListCameras();
    if (!cams.empty()) {
        c.Start(cams[0].link);
        for (int i = 0; i < 60 && c.frames < 10 && c.err.empty(); ++i) Sleep(50);
        int fr = c.frames;
        Frame fr0;
        int id = 0;
        c.Get(fr0, id);
        c.Stop();
        log += Fmt(L"C\u00e1mara: %d cuadros en ~3 s, tama\u00f1o %dx%d %s\r\n", fr, fr0.w, fr0.h, c.err.c_str());
    } else log += L"C\u00e1mara: ninguna\r\n";
    std::string u = WToUtf8(log);
    FILE* f = _wfopen((dir + L"\\mictest.txt").c_str(), L"wb");
    if (f) { fwrite(u.data(), 1, u.size(), f); fclose(f); }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);
    GdiplusStartupInput gsi;
    GdiplusStartup(&g_gdipTok, &gsi, nullptr);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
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
    lf.lfHeight = (LONG)(lf.lfHeight * 1.15);
    lf.lfWeight = FW_SEMIBOLD;
    g_hFontHead = CreateFontIndirectW(&lf);
    lf.lfHeight = (LONG)(ncm.lfMessageFont.lfHeight * 1.2);
    lf.lfWeight = FW_BOLD;
    g_hFontBig = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.92);
    g_hFontSmall = CreateFontIndirectW(&lf);
    LoadWallpaper();
    if (g_wallSrc) g_wallBmp = Bitmap::FromHBITMAP(g_wallSrc, nullptr);
    g_logoBmp = LogoBitmap();
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc >= 3 && EqualsI(argv[1], L"/selftest")) { SelfTest(argv[2]); TerminateProcess(GetCurrentProcess(), 0); }
        if (argv && argc >= 3 && EqualsI(argv[1], L"/mictest")) { MicTest(argv[2]); TerminateProcess(GetCurrentProcess(), 0); }
        if (argv) LocalFree(argv);
    }
    DarkInit();
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"VozAvatarMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW pc = wc;
    pc.lpfnWndProc = PreviewProc;
    pc.lpszClassName = L"VAPreview";
    pc.hIcon = pc.hIconSm = nullptr;
    RegisterClassExW(&pc);
    WNDCLASSEXW mc = pc;
    mc.lpfnWndProc = MeterProc;
    mc.lpszClassName = L"VAMeter";
    RegisterClassExW(&mc);
    WNDCLASSEXW oc = wc;
    oc.lpfnWndProc = ObsProc;
    oc.lpszClassName = L"VozAvatarOBS";
    oc.style = CS_DBLCLKS;
    RegisterClassExW(&oc);
    g_t0 = GetTickCount();
    srand(g_t0);
    std::wstring title = std::wstring(L"VozAvatar \u2014 cambia tu voz y tu cara   \u00B7   ") + kCredit;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1400), (int)(wa.right - wa.left)), ht = std::min(S(880), (int)(wa.bottom - wa.top));
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, wa.left + ((wa.right - wa.left) - w) / 2,
                                wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    FillDevices();
    FillCameras();
    SetPreset(0);
    UpdateSliderLabels();
    Msg(L"1) Enciende la voz y elige una voz.  2) Elige un avatar.  3) Abre la Ventana para OBS para usarlo en directos.");
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    TerminateProcess(GetCurrentProcess(), (UINT)msg.wParam);
    return 0;
}
