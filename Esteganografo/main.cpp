// =====================================================================
//  Esteganografo - Oculta mensajes y archivos dentro de imágenes, audio
//  y video, y cifra archivos con contraseña (AES-256) o con llave
//  pública / privada (RSA).
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#include "comun.h"
#include "ui_oscuro.h"
#include "cripto.h"
#include "estego.h"
#include <windowsx.h>

enum { P_HIDE, P_EXTRACT, P_CRYPT, P_KEYS, P_ANALYZE, NPAGES };
enum {
    IDC_TAB = 100, IDC_STATUS, IDC_PREVIEW,
    // ocultar
    IDC_CARRIER, IDC_CARRIER_BTN, IDC_RB_TEXT, IDC_RB_FILE, IDC_MSG, IDC_PAYFILE, IDC_PAYFILE_BTN, IDC_SEAL, IDC_PW, IDC_PWSHOW, IDC_RECIP, IDC_METHOD, IDC_HIDE,
    // extraer
    IDC_EXFILE, IDC_EXFILE_BTN, IDC_EXPW, IDC_EXPWSHOW, IDC_EXTRACT, IDC_EXCOPY, IDC_EXSAVE,
    // cifrar
    IDC_FLIST, IDC_FADD, IDC_FREMOVE, IDC_FCLEAR, IDC_FSEAL, IDC_FPW, IDC_FPW2, IDC_FRECIP, IDC_FWIPE, IDC_FENC, IDC_FDEC, IDC_FCANCEL, IDC_FPROG,
    // llaves
    IDC_KLIST, IDC_KNAME, IDC_KBITS, IDC_KPW, IDC_KCREATE, IDC_KEXPORT, IDC_KCOPY, IDC_KIMPORT, IDC_KPASTE, IDC_KBACKUP, IDC_KDELETE, IDC_KFOLDER, IDC_KSIGN, IDC_KVERIFY,
    // analizar
    IDC_ANFILE, IDC_ANFILE_BTN, IDC_ANPW, IDC_ANALYZE,
};
static const UINT WM_JOBDONE = WM_APP + 10;

static HWND g_hTab, g_hStatus, g_hPreview;
static HFONT g_hFontMono, g_hFontHead;
static int g_page = 0;
static std::vector<HWND> g_pageCtl[NPAGES];
static std::vector<std::pair<HWND, int>> g_labels;   // etiqueta -> color (0 normal, 1 título, 2 info)
// ocultar
static HWND hCarrier, hCarrierBtn, hCarrierInfo, hRbText, hRbFile, hMsg, hPayFile, hPayFileBtn, hSeal, hPw, hPwShow, hPwMeter, hRecip, hMethod, hHide, hHideOut;
static HWND hLblQue, hLblProt, hLblMet, hLblPort, hLblPw, hLblRecip;
// extraer
static HWND hExFile, hExFileBtn, hExPw, hExPwShow, hExtract, hExReport, hExText, hExCopy, hExSave, hLblEx1, hLblEx2;
// cifrar
static HWND hFList, hFAdd, hFRemove, hFClear, hFSeal, hFPw, hFPw2, hFRecip, hFWipe, hFEnc, hFDec, hFCancel, hFProg, hFInfo, hLblFPw, hLblFPw2, hLblFRecip, hLblFProt;
// llaves
static HWND hKList, hKName, hKBits, hKPw, hKCreate, hKExport, hKCopy, hKImport, hKPaste, hKBackup, hKDelete, hKFolder, hKSign, hKVerify, hKInfo, hLblKNew, hLblKName, hLblKPw;
// analizar
static HWND hAnFile, hAnFileBtn, hAnPw, hAnalyze, hAnReport, hLblAn1, hLblAn2;

static std::atomic<bool> g_busy{ false }, g_cancel{ false };
static std::atomic<uint64_t> g_progDone{ 0 }, g_progTotal{ 0 };
static std::wstring g_msg;
static Payload g_extracted;
static bool g_hasExtracted = false;
static std::vector<std::wstring> g_files;
static std::vector<std::wstring> g_fileState;
// vista previa
static Image g_prevImg;
static std::wstring g_prevCaption, g_prevEmpty = L"Arrastra aqu\u00ed una imagen, audio o video";

// ---------------------------------------------------------------------
//  Utilidades de interfaz
// ---------------------------------------------------------------------
static std::wstring GetText(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}
static void WipeEdit(HWND h) { int n = GetWindowTextLengthW(h); if (n) { std::wstring z(n, L' '); SetWindowTextW(h, z.c_str()); } SetWindowTextW(h, L""); }
static bool Checked(HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }
static int ComboSel(HWND h) { return (int)SendMessageW(h, CB_GETCURSEL, 0, 0); }
static HWND Make(int page, const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0, HFONT font = nullptr) {
    HWND h = CreateWindowExW(ex, cls, text, WS_CHILD | style, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)id, g_hInst, nullptr);
    SendMessageW(h, WM_SETFONT, (WPARAM)(font ? font : g_hFont), TRUE);
    if (page >= 0) g_pageCtl[page].push_back(h);
    return h;
}
static HWND Label(int page, const wchar_t* text, int kind = 0) {
    HWND h = Make(page, L"STATIC", text, SS_LEFT | SS_NOPREFIX, -1, 0, kind == 1 ? g_hFontHead : kind == 2 ? g_hFontSmall : g_hFont);
    g_labels.push_back({ h, kind });
    return h;
}
static HWND Button(int page, const wchar_t* text, int id) { return Make(page, L"BUTTON", text, BS_PUSHBUTTON | WS_TABSTOP, id); }
static HWND Edit(int page, int id, DWORD extra = 0, HFONT f = nullptr) { return Make(page, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP | extra, id, WS_EX_CLIENTEDGE, f); }
static HWND Combo(int page, int id, std::initializer_list<const wchar_t*> items, int sel = 0) {
    HWND h = Make(page, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, id);
    for (auto* s : items) SendMessageW(h, CB_ADDSTRING, 0, (LPARAM)s);
    SendMessageW(h, CB_SETCURSEL, sel, 0);
    return h;
}
static HWND ReadOnly(int page, HFONT f = nullptr) { return Make(page, L"EDIT", L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL | WS_TABSTOP, -1, WS_EX_CLIENTEDGE, f); }
static void SetStatus() {
    SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)(g_busy ? L"\u23F3 Trabajando\u2026" : L"Listo"));
    SendMessageW(g_hStatus, SB_SETTEXTW, 1, (LPARAM)g_msg.c_str());
    SendMessageW(g_hStatus, SB_SETTEXTW, 2, (LPARAM)kCredit);
}
static void Msg(const std::wstring& m) { g_msg = m; SetStatus(); }
static std::wstring PickOpen(const wchar_t* filter, const wchar_t* title) {
    wchar_t file[MAX_PATH * 4] = L"";
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = filter;
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 4;
    of.lpstrTitle = title;
    of.Flags = OFN_FILEMUSTEXIST | OFN_EXPLORER;
    return GetOpenFileNameW(&of) ? file : L"";
}
static std::vector<std::wstring> PickOpenMany(const wchar_t* filter, const wchar_t* title) {
    std::vector<wchar_t> buf(65536, 0);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    of.lpstrFilter = filter;
    of.lpstrFile = buf.data();
    of.nMaxFile = (DWORD)buf.size();
    of.lpstrTitle = title;
    of.Flags = OFN_FILEMUSTEXIST | OFN_EXPLORER | OFN_ALLOWMULTISELECT;
    std::vector<std::wstring> r;
    if (!GetOpenFileNameW(&of)) return r;
    std::wstring dir = buf.data();
    const wchar_t* p = buf.data() + dir.size() + 1;
    if (!*p) { r.push_back(dir); return r; }
    while (*p) { r.push_back(dir + L"\\" + p); p += wcslen(p) + 1; }
    return r;
}
static std::wstring PickSave(const std::wstring& suggested, const wchar_t* filter, const wchar_t* defExt, const wchar_t* title) {
    wchar_t file[MAX_PATH * 4];
    size_t sl = suggested.find_last_of(L"\\/");
    std::wstring initDir = sl == std::wstring::npos ? L"" : suggested.substr(0, sl);
    lstrcpynW(file, (sl == std::wstring::npos ? suggested : suggested.substr(sl + 1)).c_str(), MAX_PATH * 4);
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_hWnd;
    if (!initDir.empty()) of.lpstrInitialDir = initDir.c_str();
    of.lpstrFilter = filter;
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH * 4;
    of.lpstrDefExt = defExt;
    of.lpstrTitle = title;
    of.Flags = OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOREADONLYRETURN;
    return GetSaveFileNameW(&of) ? file : L"";
}

// Fuerza de la contraseña (aprox.: entropía por tipos de caracteres)
static std::wstring PwStrength(const std::wstring& pw, COLORREF& col) {
    if (pw.empty()) { col = K_DIM; return L""; }
    int lo = 0, up = 0, dg = 0, sy = 0;
    for (wchar_t c : pw) { if (iswlower(c)) lo = 1; else if (iswupper(c)) up = 1; else if (iswdigit(c)) dg = 1; else sy = 1; }
    int pool = lo * 26 + up * 26 + dg * 10 + sy * 33;
    double bits = pw.size() * std::log2(std::max(2, pool));
    if (bits < 40) { col = K_RED; return Fmt(L"d\u00e9bil (~%.0f bits)", bits); }
    if (bits < 65) { col = K_YELLOW; return Fmt(L"media (~%.0f bits)", bits); }
    col = K_GREEN;
    return Fmt(L"fuerte (~%.0f bits)", bits);
}
static COLORREF g_meterCol = K_DIM;
static void UpdateMeter() {
    std::wstring s = PwStrength(GetText(hPw), g_meterCol);
    SetWindowTextW(hPwMeter, s.c_str());
    InvalidateRect(hPwMeter, nullptr, TRUE);
}

// ---------------------------------------------------------------------
//  Trabajos en segundo plano
// ---------------------------------------------------------------------
struct Job { std::function<void()> work, done; };
static void EnableWork(bool on);
static void RunJob(std::function<void()> work, std::function<void()> done) {
    if (g_busy) { Msg(L"Espera a que termine lo anterior"); return; }
    g_busy = true;
    g_cancel = false;
    g_progDone = 0;
    g_progTotal = 0;
    EnableWork(false);
    SetStatus();
    auto* j = new Job{ std::move(work), std::move(done) };
    std::thread([j]() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        j->work();
        CoUninitialize();
        PostMessageW(g_hWnd, WM_JOBDONE, 0, (LPARAM)j);
    }).detach();
}

// ---------------------------------------------------------------------
//  Vista previa
// ---------------------------------------------------------------------
static void SetPreview(Image&& im, const std::wstring& caption) {
    // reducir para no guardar fotos enormes en memoria
    if (im.w > 1600 || im.h > 1600) {
        double sc = 1600.0 / std::max(im.w, im.h);
        Image s;
        s.w = std::max(1, (int)(im.w * sc));
        s.h = std::max(1, (int)(im.h * sc));
        s.px.resize((size_t)s.w * s.h * 4);
        for (int y = 0; y < s.h; ++y)
            for (int x = 0; x < s.w; ++x) memcpy(&s.px[((size_t)y * s.w + x) * 4], &im.px[((size_t)(y * im.h / s.h) * im.w + (x * im.w / s.w)) * 4], 4);
        im = std::move(s);
    }
    g_prevImg = std::move(im);
    g_prevCaption = caption;
    InvalidateRect(g_hPreview, nullptr, FALSE);
}
static void ClearPreview(const std::wstring& empty) {
    g_prevImg = Image();
    g_prevCaption.clear();
    g_prevEmpty = empty;
    InvalidateRect(g_hPreview, nullptr, FALSE);
}
static void PaintPreview(HDC dc, int W, int H) {
    RECT rc = { 0, 0, W, H };
    HBITMAP wall = WallFor(dc, W, H);
    if (wall) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, wall);
        BitBlt(dc, 0, 0, W, H, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
    } else FillRect(dc, &rc, g_kPanel);
    // capa oscura
    BITMAPINFO bi1 = {};
    bi1.bmiHeader = { sizeof(BITMAPINFOHEADER), 1, 1, 1, 32, BI_RGB };
    uint32_t dark = 0x000A0C12;
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 150, 0 };
    {
        void* bits = nullptr;
        HBITMAP b = CreateDIBSection(dc, &bi1, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (b) {
            *(uint32_t*)bits = dark;
            HDC m = CreateCompatibleDC(dc);
            HGDIOBJ o = SelectObject(m, b);
            AlphaBlend(dc, 0, 0, W, H, m, 0, 0, 1, 1, bf);
            SelectObject(m, o);
            DeleteDC(m);
            DeleteObject(b);
        }
    }
    SetBkMode(dc, TRANSPARENT);
    int capH = S(26);
    if (!g_prevImg.px.empty()) {
        int aw = W - S(20), ah = H - S(20) - capH;
        double sc = std::min((double)aw / g_prevImg.w, (double)ah / g_prevImg.h);
        if (sc > 4) sc = 4;
        int dw = std::max(1, (int)(g_prevImg.w * sc)), dh = std::max(1, (int)(g_prevImg.h * sc));
        int x = (W - dw) / 2, y = S(10) + (ah - dh) / 2;
        // tablero para la transparencia
        for (int yy = y; yy < y + dh; yy += S(8))
            for (int xx = x; xx < x + dw; xx += S(8)) {
                RECT c = { xx, yy, std::min(xx + S(8), x + dw), std::min(yy + S(8), y + dh) };
                HBRUSH b = CreateSolidBrush((((xx - x) / S(8) + (yy - y) / S(8)) & 1) ? RGB(60, 64, 72) : RGB(44, 48, 56));
                FillRect(dc, &c, b);
                DeleteObject(b);
            }
        BITMAPINFO bi = {};
        bi.bmiHeader = { sizeof(BITMAPINFOHEADER), g_prevImg.w, -g_prevImg.h, 1, 32, BI_RGB };
        if (g_prevImg.alpha) {
            void* bits = nullptr;
            HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (b) {
                uint8_t* d = (uint8_t*)bits;
                for (size_t i = 0; i < g_prevImg.px.size(); i += 4) {   // premultiplicar
                    int a = g_prevImg.px[i + 3];
                    d[i] = (uint8_t)(g_prevImg.px[i] * a / 255); d[i + 1] = (uint8_t)(g_prevImg.px[i + 1] * a / 255); d[i + 2] = (uint8_t)(g_prevImg.px[i + 2] * a / 255); d[i + 3] = (uint8_t)a;
                }
                HDC m = CreateCompatibleDC(dc);
                HGDIOBJ o = SelectObject(m, b);
                BLENDFUNCTION ab = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
                SetStretchBltMode(dc, HALFTONE);
                AlphaBlend(dc, x, y, dw, dh, m, 0, 0, g_prevImg.w, g_prevImg.h, ab);
                SelectObject(m, o);
                DeleteDC(m);
                DeleteObject(b);
            }
        } else {
            SetStretchBltMode(dc, sc < 1 ? HALFTONE : COLORONCOLOR);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchDIBits(dc, x, y, dw, dh, 0, 0, g_prevImg.w, g_prevImg.h, g_prevImg.px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        }
        RECT fr = { x - 1, y - 1, x + dw + 1, y + dh + 1 };
        HBRUSH b = CreateSolidBrush(K_BORDER);
        FrameRect(dc, &fr, b);
        DeleteObject(b);
        RECT cr = { S(10), H - capH - S(4), W - S(10), H - S(4) };
        SelectObject(dc, g_hFontSmall);
        SetTextColor(dc, K_TEXT2);
        DrawTextW(dc, g_prevCaption.c_str(), -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    } else {
        RECT cr = { S(20), 0, W - S(20), H };
        SelectObject(dc, g_hFontHead);
        SetTextColor(dc, K_TEXT2);
        std::wstring t = L"\U0001F441\r\n\r\n" + g_prevEmpty;
        RECT m = cr;
        DrawTextW(dc, t.c_str(), -1, &m, DT_CENTER | DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
        cr.top = (H - (m.bottom - m.top)) / 2;
        DrawTextW(dc, t.c_str(), -1, &cr, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    }
    HBRUSH b = CreateSolidBrush(K_BORDER);
    FrameRect(dc, &rc, b);
    DeleteObject(b);
}
static LRESULT CALLBACK PreviewProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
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
            PaintPreview(dc, rc.right, rc.bottom);
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, ob);
            DeleteObject(bmp);
            DeleteDC(dc);
        }
        EndPaint(h, &ps);
        return 0;
    }
    if (msg == WM_SIZE) { InvalidateRect(h, nullptr, FALSE); return 0; }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Llaves en los combos y la lista
// ---------------------------------------------------------------------
static std::vector<int> g_recipIdx, g_frecipIdx;   // combo -> índice en g_keys
static void FillRecipients(HWND cb, std::vector<int>& idx) {
    int prev = ComboSel(cb);
    std::wstring prevText;
    if (prev >= 0 && prev < (int)idx.size()) { std::lock_guard<std::mutex> l(g_keysMx); if (idx[prev] < (int)g_keys.size()) prevText = g_keys[idx[prev]].name; }
    SendMessageW(cb, CB_RESETCONTENT, 0, 0);
    idx.clear();
    std::lock_guard<std::mutex> l(g_keysMx);
    int sel = 0;
    for (int i = 0; i < (int)g_keys.size(); ++i) {
        std::wstring t = g_keys[i].name + (g_keys[i].mine ? L"   (m\u00eda)" : L"   (contacto)") + L"   " + g_keys[i].FpText().substr(0, 14);
        SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)t.c_str());
        if (g_keys[i].name == prevText) sel = (int)idx.size();
        idx.push_back(i);
    }
    if (idx.empty()) SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)L"(no hay llaves: cr\u00e9alas o imp\u00f3rtalas en la pesta\u00f1a Llaves)");
    SendMessageW(cb, CB_SETCURSEL, sel, 0);
}
static RsaKey* SelectedRecipient(HWND cb, const std::vector<int>& idx) {
    int s = ComboSel(cb);
    if (s < 0 || s >= (int)idx.size() || idx[s] >= (int)g_keys.size()) return nullptr;
    return &g_keys[idx[s]];
}
static void FillKeyList() {
    ListView_DeleteAllItems(hKList);
    std::lock_guard<std::mutex> l(g_keysMx);
    for (int i = 0; i < (int)g_keys.size(); ++i) {
        RsaKey& k = g_keys[i];
        LVITEMW it = {};
        it.mask = LVIF_TEXT | LVIF_PARAM;
        it.iItem = i;
        it.pszText = (LPWSTR)k.name.c_str();
        it.lParam = i;
        ListView_InsertItem(hKList, &it);
        std::wstring t = k.mine ? (k.sealedPriv.size() && k.sealedPriv[0] == SEAL_PASS ? L"\U0001F511 M\u00eda (p\u00fablica + privada con contrase\u00f1a)" : L"\U0001F511 M\u00eda (privada SIN contrase\u00f1a)") : L"\U0001F464 Contacto (solo p\u00fablica)";
        ListView_SetItemText(hKList, i, 1, (LPWSTR)t.c_str());
        std::wstring b = Fmt(L"RSA-%d", k.bits);
        ListView_SetItemText(hKList, i, 2, (LPWSTR)b.c_str());
        std::wstring fp = k.FpText();
        ListView_SetItemText(hKList, i, 3, (LPWSTR)fp.c_str());
        ListView_SetItemText(hKList, i, 4, (LPWSTR)k.created.c_str());
    }
}
static void RefreshKeys() {
    LoadKeys();
    FillKeyList();
    FillRecipients(hRecip, g_recipIdx);
    FillRecipients(hFRecip, g_frecipIdx);
}
static int SelectedKeyIndex() { int i = ListView_GetNextItem(hKList, -1, LVNI_SELECTED); return i >= 0 && i < (int)g_keys.size() ? i : -1; }

// ---------------------------------------------------------------------
//  Ventanita para pedir una contraseña
// ---------------------------------------------------------------------
static std::wstring g_askResult;
static bool g_askOk = false, g_askDone = false;
static HWND g_askEdit;
static LRESULT CALLBACK AskProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            g_askOk = LOWORD(wp) == IDOK;
            if (g_askOk) g_askResult = GetText(g_askEdit);
            WipeEdit(g_askEdit);
            g_askDone = true;
            DestroyWindow(h);
        }
        return 0;
    case WM_CLOSE: g_askDone = true; DestroyWindow(h); return 0;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORBTN: return DarkCtlColor(m, wp, lp);
    }
    return DefWindowProcW(h, m, wp, lp);
}
static bool AskPassword(const std::wstring& title, const std::wstring& text, std::wstring& out) {
    int w = S(440), hh = S(170);
    RECT pr;
    GetWindowRect(g_hWnd, &pr);
    HWND d = CreateWindowExW(WS_EX_DLGMODALFRAME, L"EstAsk", title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU, pr.left + (pr.right - pr.left - w) / 2, pr.top + (pr.bottom - pr.top - hh) / 2, w, hh,
                             g_hWnd, nullptr, g_hInst, nullptr);
    HWND l = CreateWindowExW(0, L"STATIC", text.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT, S(14), S(12), w - S(40), S(36), d, nullptr, g_hInst, nullptr);
    g_askEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_PASSWORD | ES_AUTOHSCROLL | WS_TABSTOP, S(14), S(54), w - S(44), S(26), d, nullptr, g_hInst, nullptr);
    HWND ok = CreateWindowExW(0, L"BUTTON", L"Aceptar", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON | WS_TABSTOP, w - S(222), S(92), S(96), S(28), d, (HMENU)IDOK, g_hInst, nullptr);
    HWND cn = CreateWindowExW(0, L"BUTTON", L"Cancelar", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, w - S(118), S(92), S(96), S(28), d, (HMENU)IDCANCEL, g_hInst, nullptr);
    for (HWND c : { l, g_askEdit, ok, cn }) SendMessageW(c, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    DarkApply(d);
    ShowWindow(d, SW_SHOW);
    SetFocus(g_askEdit);
    EnableWindow(g_hWnd, FALSE);
    g_askDone = g_askOk = false;
    g_askResult.clear();
    MSG msg;
    while (!g_askDone && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(d, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    EnableWindow(g_hWnd, TRUE);
    SetForegroundWindow(g_hWnd);
    out = g_askResult;
    if (!g_askResult.empty()) Wipe(&g_askResult[0], g_askResult.size() * 2);
    g_askResult.clear();
    return g_askOk;
}
// Desbloquea una llave mía, pidiendo su contraseña si hace falta
static bool EnsureUnlocked(RsaKey& k) {
    std::wstring err;
    if (!k.locked && k.priv) return true;
    if (!k.sealedPriv.empty() && k.sealedPriv[0] == SEAL_NONE) return UnlockKey(k, L"", err);
    for (int tries = 0; tries < 3; ++tries) {
        std::wstring pw;
        if (!AskPassword(L"Contrase\u00f1a de la llave", L"Escribe la contrase\u00f1a de tu llave privada \u00ab" + k.name + L"\u00bb:", pw)) return false;
        bool ok = UnlockKey(k, pw, err);
        if (!pw.empty()) Wipe(&pw[0], pw.size() * 2);
        if (ok) return true;
        MessageBoxW(g_hWnd, err.c_str(), L"Llave", MB_ICONWARNING);
    }
    return false;
}

// ---------------------------------------------------------------------
//  Pestaña OCULTAR
// ---------------------------------------------------------------------
static void UpdateHideUi() {
    bool file = Checked(hRbFile);
    if (g_page == P_HIDE) {
        ShowWindow(hMsg, file ? SW_HIDE : SW_SHOW);
        ShowWindow(hPayFile, file ? SW_SHOW : SW_HIDE);
        ShowWindow(hPayFileBtn, file ? SW_SHOW : SW_HIDE);
        int seal = ComboSel(hSeal);
        for (HWND h : { hPw, hPwShow, hPwMeter, hLblPw }) ShowWindow(h, seal == 0 ? SW_SHOW : SW_HIDE);
        for (HWND h : { hRecip, hLblRecip }) ShowWindow(h, seal == 1 ? SW_SHOW : SW_HIDE);
    }
}
static void LoadCarrier(const std::wstring& path) {
    SetWindowTextW(hCarrier, path.c_str());
    SetWindowTextW(hCarrierInfo, L"Revisando el portador\u2026");
    if (path.empty()) return;
    auto info = std::make_shared<CarrierInfo>();
    auto prev = std::make_shared<Image>();
    RunJob([=]() {
        *info = InspectCarrier(path);
        std::wstring e;
        if (info->kind == CK_IMAGE) LoadImage(path, *prev, e);
    }, [=]() {
        SetWindowTextW(hCarrierInfo, info->text.c_str());
        if (!prev->px.empty()) SetPreview(std::move(*prev), L"Portador: " + FileNameOf(path));
        else ClearPreview(std::wstring(info->kind == CK_AUDIO ? L"\U0001F3B5 " : L"\U0001F3AC ") + FileNameOf(path) + L"\r\n" + KindName(info->kind));
    });
}
static void DoHide() {
    HideJob j;
    j.carrier = GetText(hCarrier);
    if (j.carrier.empty() || !FileExists(j.carrier)) { MessageBoxW(g_hWnd, L"Primero elige el portador: la imagen, audio o video donde se va a esconder.", L"Ocultar", MB_ICONINFORMATION); return; }
    j.method = ComboSel(hMethod);
    int seal = ComboSel(hSeal);
    j.seal = seal == 0 ? SEAL_PASS : seal == 1 ? SEAL_RSA : SEAL_NONE;
    if (j.seal == SEAL_PASS) {
        j.pw = GetText(hPw);
        if (j.pw.empty()) { MessageBoxW(g_hWnd, L"Escribe una contrase\u00f1a (o elige otra protecci\u00f3n).", L"Ocultar", MB_ICONINFORMATION); SetFocus(hPw); return; }
    } else if (j.seal == SEAL_RSA) {
        j.to = SelectedRecipient(hRecip, g_recipIdx);
        if (!j.to) { MessageBoxW(g_hWnd, L"No hay llaves. Crea la tuya o importa la llave p\u00fablica de quien lo va a recibir (pesta\u00f1a Llaves).", L"Ocultar", MB_ICONINFORMATION); return; }
    } else if (MessageBoxW(g_hWnd, L"Sin cifrar, cualquiera que tenga este programa puede sacar lo oculto.\n\n\u00bfSeguir sin cifrar?", L"Ocultar", MB_YESNO | MB_ICONWARNING) != IDYES) return;
    std::wstring payPath;
    if (Checked(hRbFile)) {
        payPath = GetText(hPayFile);
        if (payPath.empty() || !FileExists(payPath)) { MessageBoxW(g_hWnd, L"Elige el archivo que quieres esconder.", L"Ocultar", MB_ICONINFORMATION); return; }
        j.pay.type = PAY_FILE;
        j.pay.name = FileNameOf(payPath);
    } else {
        std::wstring t = GetText(hMsg);
        if (t.empty()) { MessageBoxW(g_hWnd, L"Escribe el mensaje que quieres esconder.", L"Ocultar", MB_ICONINFORMATION); SetFocus(hMsg); return; }
        std::string u = WToUtf8(t);
        j.pay.type = PAY_TEXT;
        j.pay.data.assign(u.begin(), u.end());
    }
    int kind = KindOf(j.carrier);
    int m = j.method == METH_AUTO ? (kind == CK_OTHER ? METH_APPEND : METH_LSB1) : j.method;
    if (m != METH_APPEND && kind == CK_OTHER) { MessageBoxW(g_hWnd, L"Los bits menos significativos solo sirven en im\u00e1genes y audio. Para video u otros archivos usa \u00abAutom\u00e1tico\u00bb o \u00abAdjuntar al final\u00bb.", L"Ocultar", MB_ICONINFORMATION); return; }
    std::wstring sug = SuggestOut(j.carrier, m), ext = ExtOf(sug);
    std::wstring filter = ext == L".png" ? std::wstring(L"Imagen PNG (*.png)\0*.png\0Imagen BMP (*.bmp)\0*.bmp\0", 46) : ext == L".bmp" ? std::wstring(L"Imagen BMP (*.bmp)\0*.bmp\0", 26)
                          : ext == L".wav" ? std::wstring(L"Audio WAV (*.wav)\0*.wav\0", 25) : std::wstring(L"Mismo tipo\0*") + ext + std::wstring(L"\0", 1);
    filter += std::wstring(L"\0", 1);
    j.out = PickSave(sug, filter.c_str(), ext.c_str() + (ext.empty() ? 0 : 1), L"Guardar el archivo con los datos ocultos");
    if (j.out.empty()) return;
    if (EqualsI(j.out, j.carrier)) { MessageBoxW(g_hWnd, L"Elige otro nombre: no se sobrescribe el original.", L"Ocultar", MB_ICONINFORMATION); return; }
    auto job = std::make_shared<HideJob>(std::move(j));
    auto report = std::make_shared<std::wstring>(), err = std::make_shared<std::wstring>();
    auto ok = std::make_shared<bool>(false);
    auto prev = std::make_shared<Image>();
    SetWindowTextW(hHideOut, L"Ocultando\u2026");
    RunJob([=]() {
        std::wstring e;
        if (!payPath.empty() && !ReadFileBytes(payPath, job->pay.data, 512ull << 20, e)) { *err = e; return; }
        *ok = Hide(*job, *report, *err);
        Wipe(job->pay.data.data(), job->pay.data.size());
        if (!job->pw.empty()) Wipe(&job->pw[0], job->pw.size() * 2);
        if (*ok && KindOf(job->out) == CK_IMAGE) LoadImage(job->out, *prev, e);
    }, [=]() {
        if (*ok) {
            SetWindowTextW(hHideOut, (*report + L"\r\nGuardado en: " + job->out).c_str());
            Msg(L"Oculto en " + FileNameOf(job->out));
            if (!prev->px.empty()) SetPreview(std::move(*prev), L"Resultado (se ve igual): " + FileNameOf(job->out));
        } else {
            SetWindowTextW(hHideOut, (L"\u2716 " + *err).c_str());
            Msg(L"No se pudo ocultar");
        }
    });
}

// ---------------------------------------------------------------------
//  Pestaña EXTRAER
// ---------------------------------------------------------------------
static void DoExtract() {
    std::wstring path = GetText(hExFile);
    if (path.empty() || !FileExists(path)) { MessageBoxW(g_hWnd, L"Elige el archivo que tiene los datos ocultos.", L"Extraer", MB_ICONINFORMATION); return; }
    std::wstring pw = GetText(hExPw);
    // si hay llaves mías con contraseña y el usuario no escribió nada, se intentará con las que no tienen
    auto pay = std::make_shared<Payload>();
    auto report = std::make_shared<std::wstring>(), err = std::make_shared<std::wstring>();
    auto ok = std::make_shared<bool>(false);
    auto prev = std::make_shared<Image>();
    g_hasExtracted = false;
    SetWindowTextW(hExReport, L"Buscando\u2026");
    SetWindowTextW(hExText, L"");
    RunJob([=]() {
        *ok = Extract(path, pw, *pay, *report, *err);
        std::wstring e;
        if (*ok && pay->type == PAY_FILE && KindOf(pay->name) == CK_IMAGE) {   // si es una imagen, mostrarla
            wchar_t tmp[MAX_PATH], tf[MAX_PATH];
            GetTempPathW(MAX_PATH, tmp);
            GetTempFileNameW(tmp, L"est", 0, tf);
            if (WriteFileBytes(tf, pay->data)) LoadImage(tf, *prev, e);
            DeleteFileW(tf);
        }
    }, [=]() {
        EnableWindow(hExCopy, FALSE);
        EnableWindow(hExSave, FALSE);
        if (!*ok) { SetWindowTextW(hExReport, (L"\u2716 " + *err).c_str()); Msg(L"No se encontr\u00f3 nada"); return; }
        SetWindowTextW(hExReport, report->c_str());
        g_extracted = std::move(*pay);
        g_hasExtracted = true;
        if (g_extracted.type == PAY_TEXT) {
            std::wstring t = Utf8ToW(std::string(g_extracted.data.begin(), g_extracted.data.end()));
            std::wstring crlf;
            for (size_t i = 0; i < t.size(); ++i) { if (t[i] == L'\n' && (i == 0 || t[i - 1] != L'\r')) crlf += L'\r'; crlf += t[i]; }
            SetWindowTextW(hExText, crlf.c_str());
            EnableWindow(hExCopy, TRUE);
            ClearPreview(L"\U0001F4AC Mensaje encontrado");
        } else {
            SetWindowTextW(hExText, (L"Archivo oculto: " + g_extracted.name + L"  (" + FormatBytes((double)g_extracted.data.size()) + L")\r\nPulsa \u00abGuardar archivo\u2026\u00bb.").c_str());
            EnableWindow(hExSave, TRUE);
            if (!prev->px.empty()) SetPreview(std::move(*prev), L"Archivo oculto: " + g_extracted.name);
            else ClearPreview(L"\U0001F4C4 " + g_extracted.name);
        }
        Msg(L"\u00a1Encontrado!");
    });
}

// ---------------------------------------------------------------------
//  Pestaña CIFRAR
// ---------------------------------------------------------------------
static void FillFileList() {
    ListView_DeleteAllItems(hFList);
    for (int i = 0; i < (int)g_files.size(); ++i) {
        LVITEMW it = {};
        it.mask = LVIF_TEXT;
        it.iItem = i;
        std::wstring n = FileNameOf(g_files[i]);
        it.pszText = (LPWSTR)n.c_str();
        ListView_InsertItem(hFList, &it);
        WIN32_FILE_ATTRIBUTE_DATA fa = {};
        GetFileAttributesExW(g_files[i].c_str(), GetFileExInfoStandard, &fa);
        std::wstring sz = FormatBytes((double)(((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow));
        ListView_SetItemText(hFList, i, 1, (LPWSTR)sz.c_str());
        FileHead fh = PeekEncrypted(g_files[i]);
        std::wstring kind = fh.ok ? (fh.mode == SEAL_PASS ? L"\U0001F512 cifrado (contrase\u00f1a)" : L"\U0001F512 cifrado (llave " + HexOf(fh.fp, 4, true) + L")") : L"normal";
        ListView_SetItemText(hFList, i, 2, (LPWSTR)kind.c_str());
        std::wstring st = i < (int)g_fileState.size() ? g_fileState[i] : L"";
        ListView_SetItemText(hFList, i, 3, (LPWSTR)st.c_str());
        std::wstring dir = DirOf(g_files[i]);
        ListView_SetItemText(hFList, i, 4, (LPWSTR)dir.c_str());
    }
    std::wstring info = g_files.empty() ? L"Agrega archivos (o arr\u00e1stralos aqu\u00ed). Se cifran a \u00abnombre.ext.tio\u00bb junto al original." : Fmt(L"%d archivo(s).", (int)g_files.size());
    SetWindowTextW(hFInfo, info.c_str());
}
static void AddFiles(const std::vector<std::wstring>& v) {
    for (auto& f : v) {
        DWORD a = GetFileAttributesW(f.c_str());
        if (a == INVALID_FILE_ATTRIBUTES) continue;
        if (a & FILE_ATTRIBUTE_DIRECTORY) {   // carpeta: sus archivos (sin subcarpetas)
            WIN32_FIND_DATAW fd;
            HANDLE h = FindFirstFileW((f + L"\\*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) g_files.push_back(f + L"\\" + fd.cFileName); } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            continue;
        }
        bool dup = false;
        for (auto& o : g_files) if (EqualsI(o, f)) dup = true;
        if (!dup) g_files.push_back(f);
    }
    g_fileState.assign(g_files.size(), L"");
    FillFileList();
}
static void UpdateCryptUi() {
    if (g_page != P_CRYPT) return;
    bool pass = ComboSel(hFSeal) == 0;
    for (HWND h : { hFPw, hFPw2, hLblFPw, hLblFPw2 }) ShowWindow(h, pass ? SW_SHOW : SW_HIDE);
    for (HWND h : { hFRecip, hLblFRecip }) ShowWindow(h, pass ? SW_HIDE : SW_SHOW);
}
static bool WipeAndDelete(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_WRITE_THROUGH, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    GetFileSizeEx(f, &sz);
    Bytes z(1 << 20);
    uint64_t left = (uint64_t)sz.QuadPart;
    DWORD w;
    while (left) {
        RandomBytes(z.data(), z.size());
        DWORD n = (DWORD)std::min<uint64_t>(left, z.size());
        if (!WriteFile(f, z.data(), n, &w, nullptr)) break;
        left -= n;
    }
    FlushFileBuffers(f);
    CloseHandle(f);
    return DeleteFileW(path.c_str()) != FALSE;
}
static void DoCrypt(bool encrypt) {
    if (g_files.empty()) { MessageBoxW(g_hWnd, L"Agrega archivos primero.", L"Cifrar", MB_ICONINFORMATION); return; }
    std::vector<std::wstring> files;
    for (auto& f : g_files) { bool isEnc = PeekEncrypted(f).ok; if (isEnc == encrypt) continue; files.push_back(f); }
    if (files.empty()) { MessageBoxW(g_hWnd, encrypt ? L"Todos los archivos de la lista ya est\u00e1n cifrados." : L"No hay archivos cifrados (.tio) en la lista.", L"Cifrar", MB_ICONINFORMATION); return; }
    int mode = ComboSel(hFSeal) == 0 ? SEAL_PASS : SEAL_RSA;
    std::wstring pw;
    RsaKey* to = nullptr;
    bool wipe = Checked(hFWipe);
    if (encrypt) {
        if (mode == SEAL_PASS) {
            pw = GetText(hFPw);
            if (pw.empty()) { MessageBoxW(g_hWnd, L"Escribe una contrase\u00f1a.", L"Cifrar", MB_ICONINFORMATION); SetFocus(hFPw); return; }
            if (pw != GetText(hFPw2)) { MessageBoxW(g_hWnd, L"Las dos contrase\u00f1as no coinciden.", L"Cifrar", MB_ICONWARNING); SetFocus(hFPw2); return; }
        } else {
            to = SelectedRecipient(hFRecip, g_frecipIdx);
            if (!to) { MessageBoxW(g_hWnd, L"Elige la llave p\u00fablica de quien lo va a abrir (o crea/importa una en la pesta\u00f1a Llaves).", L"Cifrar", MB_ICONINFORMATION); return; }
        }
        if (wipe && MessageBoxW(g_hWnd, Fmt(L"Se van a BORRAR para siempre los %d archivo(s) originales despu\u00e9s de cifrarlos (se sobrescriben, no van a la papelera).\n\nSi olvidas la contrase\u00f1a o pierdes la llave, no hay forma de recuperarlos.\n\n\u00bfSeguir?", (int)files.size()).c_str(),
                                L"Borrar originales", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    } else {
        // ¿alguno es para una llave mía con contraseña? pedirla antes
        pw = GetText(hFPw);
        for (auto& f : files) {
            FileHead fh = PeekEncrypted(f);
            if (fh.mode != SEAL_RSA) continue;
            std::lock_guard<std::mutex> l(g_keysMx);
            for (auto& k : g_keys) if (k.mine && !memcmp(k.fp, fh.fp, 8) && k.locked) { g_keysMx.unlock(); bool ok = EnsureUnlocked(k); g_keysMx.lock(); if (!ok) return; }
        }
        bool needPw = false;
        for (auto& f : files) if (PeekEncrypted(f).mode == SEAL_PASS) needPw = true;
        if (needPw && pw.empty()) { MessageBoxW(g_hWnd, L"Escribe la contrase\u00f1a con la que se cifraron.", L"Descifrar", MB_ICONINFORMATION); SetFocus(hFPw); return; }
    }
    auto states = std::make_shared<std::vector<std::pair<std::wstring, std::wstring>>>();
    auto okCount = std::make_shared<int>(0);
    uint64_t totalBytes = 0;
    for (auto& f : files) { WIN32_FILE_ATTRIBUTE_DATA fa = {}; GetFileAttributesExW(f.c_str(), GetFileExInfoStandard, &fa); totalBytes += ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow; }
    SendMessageW(hFProg, PBM_SETPOS, 0, 0);
    RunJob([=]() {
        g_progTotal = std::max<uint64_t>(1, totalBytes);
        uint64_t base = 0;
        for (auto& f : files) {
            if (g_cancel) { states->push_back({ f, L"cancelado" }); continue; }
            WIN32_FILE_ATTRIBUTE_DATA fa = {};
            GetFileAttributesExW(f.c_str(), GetFileExInfoStandard, &fa);
            uint64_t sz = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
            Progress pr = [&](uint64_t d, uint64_t) { g_progDone = base + d; return !g_cancel; };
            std::wstring err, outPath;
            bool ok;
            if (encrypt) {
                outPath = f + L".tio";
                for (int i = 2; FileExists(outPath); ++i) outPath = f + Fmt(L" (%d).tio", i);
                ok = EncryptFile(f, outPath, mode, pw, to, pr, err);
                if (ok && wipe) { if (!WipeAndDelete(f)) err = L"(no se pudo borrar el original)"; }
            } else ok = DecryptFile(f, DirOf(f), pw, pr, outPath, err);
            base += sz;
            g_progDone = base;
            if (ok) ++*okCount;
            states->push_back({ f, ok ? L"\u2714 " + FileNameOf(outPath) + (err.empty() ? L"" : L" " + err) : L"\u2716 " + err });
        }
    }, [=]() {
        for (auto& s : *states)
            for (size_t i = 0; i < g_files.size(); ++i) if (g_files[i] == s.first) g_fileState[i] = s.second;
        FillFileList();
        SendMessageW(hFProg, PBM_SETPOS, 1000, 0);
        Msg(Fmt(L"%s: %d de %d correctos", encrypt ? L"Cifrado" : L"Descifrado", *okCount, (int)files.size()));
        if (encrypt) { WipeEdit(hFPw); WipeEdit(hFPw2); }
    });
}

// ---------------------------------------------------------------------
//  Pestaña LLAVES
// ---------------------------------------------------------------------
static void DoCreateKey() {
    std::wstring name = TrimSpaces(GetText(hKName)), pw = GetText(hKPw);
    if (name.empty()) { MessageBoxW(g_hWnd, L"Ponle un nombre a tu llave (por ejemplo tu nombre).", L"Llaves", MB_ICONINFORMATION); SetFocus(hKName); return; }
    if (pw.empty() && MessageBoxW(g_hWnd, L"Sin contrase\u00f1a, cualquiera que copie tu llave privada podr\u00e1 abrir lo que te manden.\n\n\u00bfCrearla sin contrase\u00f1a?", L"Llaves", MB_YESNO | MB_ICONWARNING) != IDYES) return;
    int bits = ComboSel(hKBits) == 0 ? 2048 : ComboSel(hKBits) == 2 ? 4096 : 3072;
    auto err = std::make_shared<std::wstring>();
    auto ok = std::make_shared<bool>(false);
    Msg(Fmt(L"Generando llave RSA de %d bits\u2026", bits));
    RunJob([=]() { *ok = CreateKeyPair(name, bits, pw, *err); }, [=]() {
        if (*ok) { RefreshKeys(); WipeEdit(hKPw); SetWindowTextW(hKName, L""); Msg(L"Llave \u00ab" + name + L"\u00bb creada. Comparte tu llave P\u00daBLICA; la privada nunca."); }
        else MessageBoxW(g_hWnd, err->c_str(), L"Llaves", MB_ICONERROR);
    });
}
static void KeyAction(int id) {
    int i = SelectedKeyIndex();
    if (id == IDC_KFOLDER) { ShellExecuteW(nullptr, L"open", KeysDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL); return; }
    if (id == IDC_KIMPORT) {
        std::wstring f = PickOpen(L"Llaves (*.pem;*.pub;*.tiokey;*.txt;*.sig)\0*.pem;*.pub;*.tiokey;*.txt;*.sig;*.asc;*.key\0Todos\0*.*\0", L"Importar llave");
        if (f.empty()) return;
        std::wstring err, nm;
        std::wstring base = FileNameOf(f);
        base = base.substr(0, base.find_last_of(L'.'));
        if (ImportKeyText(ReadAllA(f), LineValue(ReadAllA(f), "Nombre:").empty() ? base : L"", err, &nm)) { RefreshKeys(); Msg(L"Llave importada: " + nm); }
        else MessageBoxW(g_hWnd, err.c_str(), L"Importar", MB_ICONWARNING);
        return;
    }
    if (id == IDC_KPASTE) {
        std::string t;
        if (OpenClipboard(g_hWnd)) {
            if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) { if (auto* p = (const wchar_t*)GlobalLock(h)) { t = WToUtf8(p); GlobalUnlock(h); } }
            CloseClipboard();
        }
        std::wstring err, nm;
        if (ImportKeyText(t, L"", err, &nm)) { RefreshKeys(); Msg(L"Llave importada: " + nm); }
        else MessageBoxW(g_hWnd, (L"En el portapapeles no hay una llave p\u00fablica.\n\n" + err).c_str(), L"Pegar llave", MB_ICONWARNING);
        return;
    }
    if (id == IDC_KVERIFY) {
        std::wstring f = PickOpen(L"Todos los archivos\0*.*\0", L"\u00bfQu\u00e9 archivo quieres verificar?");
        if (f.empty()) return;
        std::wstring sig = f + L".sig";
        if (!FileExists(sig)) sig = PickOpen(L"Firma (*.sig)\0*.sig\0Todos\0*.*\0", L"Elige la firma (.sig)");
        if (sig.empty()) return;
        std::wstring rep;
        bool ok = VerifyFile(f, sig, rep);
        MessageBoxW(g_hWnd, rep.c_str(), L"Verificar firma", ok ? MB_ICONINFORMATION : MB_ICONERROR);
        return;
    }
    if (i < 0) { MessageBoxW(g_hWnd, L"Selecciona una llave de la lista.", L"Llaves", MB_ICONINFORMATION); return; }
    RsaKey& k = g_keys[i];
    if (id == IDC_KEXPORT || id == IDC_KCOPY) {
        std::string pem = "Nombre: " + WToUtf8(k.name) + "\r\n" + Pem(k.spki, "PUBLIC KEY");
        if (id == IDC_KCOPY) { CopyToClipboard(Utf8ToW(pem)); Msg(L"Llave p\u00fablica de \u00ab" + k.name + L"\u00bb copiada: p\u00e9gala en un chat o correo"); return; }
        std::wstring out = PickSave(SafeName(k.name) + L"_publica.pem", L"Llave p\u00fablica (*.pem)\0*.pem\0", L"pem", L"Exportar llave p\u00fablica");
        if (!out.empty() && WriteAllA(out, pem.data(), pem.size())) Msg(L"Exportada: " + FileNameOf(out) + L" (esta s\u00ed la puedes compartir)");
        return;
    }
    if (id == IDC_KBACKUP) {
        if (!k.mine) { MessageBoxW(g_hWnd, L"De un contacto solo tienes la llave p\u00fablica.", L"Respaldo", MB_ICONINFORMATION); return; }
        if (MessageBoxW(g_hWnd, L"El respaldo contiene tu llave PRIVADA (cifrada con su contrase\u00f1a si le pusiste).\nGu\u00e1rdalo en un lugar seguro y NO lo compartas.\n\n\u00bfExportar?", L"Respaldo",
                        MB_YESNO | MB_ICONWARNING) != IDYES) return;
        std::wstring out = PickSave(SafeName(k.name) + L".tiokey", L"Llave privada (*.tiokey)\0*.tiokey\0", L"tiokey", L"Respaldar llave privada");
        if (!out.empty() && CopyFileW(k.file.c_str(), out.c_str(), FALSE)) Msg(L"Respaldo guardado: " + FileNameOf(out));
        return;
    }
    if (id == IDC_KDELETE) {
        std::wstring q = k.mine ? L"\u00bfBorrar tu llave \u00ab" + k.name + L"\u00bb?\n\nSi no tienes respaldo, NUNCA m\u00e1s podr\u00e1s abrir lo que te hayan cifrado con ella."
                                : L"\u00bfBorrar la llave del contacto \u00ab" + k.name + L"\u00bb?";
        if (MessageBoxW(g_hWnd, q.c_str(), L"Borrar llave", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
        std::wstring file = k.file;
        if (DeleteFileW(file.c_str())) { RefreshKeys(); Msg(L"Llave borrada"); }
        return;
    }
    if (id == IDC_KSIGN) {
        if (!k.mine) { MessageBoxW(g_hWnd, L"Para firmar necesitas una llave tuya (con privada).", L"Firmar", MB_ICONINFORMATION); return; }
        std::wstring f = PickOpen(L"Todos los archivos\0*.*\0", L"\u00bfQu\u00e9 archivo quieres firmar?");
        if (f.empty() || !EnsureUnlocked(k)) return;
        std::wstring sig, err;
        if (SignFile(f, k, L"", sig, err)) MessageBoxW(g_hWnd, (L"Firmado. Se cre\u00f3:\n" + sig + L"\n\nManda el archivo junto con el .sig: quien tenga tu llave p\u00fablica puede comprobar que es tuyo y que nadie lo cambi\u00f3.").c_str(), L"Firmar", MB_ICONINFORMATION);
        else MessageBoxW(g_hWnd, err.c_str(), L"Firmar", MB_ICONERROR);
    }
}

// ---------------------------------------------------------------------
//  Pestaña ANALIZAR
// ---------------------------------------------------------------------
static void DoAnalyze() {
    std::wstring path = GetText(hAnFile);
    if (path.empty() || !FileExists(path)) { MessageBoxW(g_hWnd, L"Elige el archivo a analizar.", L"Analizar", MB_ICONINFORMATION); return; }
    std::wstring pw = GetText(hAnPw);
    auto a = std::make_shared<Analysis>();
    SetWindowTextW(hAnReport, L"Analizando\u2026");
    RunJob([=]() { AnalyzeFile(path, pw, *a); }, [=]() {
        SetWindowTextW(hAnReport, a->text.c_str());
        if (!a->lsb.px.empty()) SetPreview(std::move(a->lsb), L"Plano de bits bajos (LSB) de " + FileNameOf(path));
        else ClearPreview(L"(sin vista: no es una imagen)");
        Msg(a->suspicious ? L"\u26A0 Hay se\u00f1ales de datos ocultos" : L"Sin se\u00f1ales claras");
    });
}

// ---------------------------------------------------------------------
//  Ventana
// ---------------------------------------------------------------------
static void EnableWork(bool on) {
    for (HWND h : { hHide, hExtract, hFEnc, hFDec, hKCreate, hAnalyze, hCarrierBtn, hExFileBtn, hAnFileBtn, hKSign }) EnableWindow(h, on);
    EnableWindow(hFCancel, !on);
}
static void ShowPage(int p) {
    g_page = p;
    TabCtrl_SetCurSel(g_hTab, p);
    for (int i = 0; i < NPAGES; ++i)
        for (HWND h : g_pageCtl[i]) ShowWindow(h, i == p ? SW_SHOW : SW_HIDE);
    bool prev = p == P_HIDE || p == P_EXTRACT || p == P_ANALYZE;
    ShowWindow(g_hPreview, prev ? SW_SHOW : SW_HIDE);
    UpdateHideUi();
    UpdateCryptUi();
    if (p == P_HIDE) { if (g_prevImg.px.empty()) ClearPreview(L"Arrastra aqu\u00ed el portador:\r\nimagen, audio o video"); }
    else if (p == P_EXTRACT) ClearPreview(L"Arrastra aqu\u00ed el archivo\r\ncon datos ocultos");
    else if (p == P_ANALYZE) ClearPreview(L"Arrastra aqu\u00ed un archivo\r\npara ver si esconde algo");
    InvalidateRect(g_hWnd, nullptr, TRUE);
}
static void Place(HWND h, int x, int y, int w, int hh) { MoveWindow(h, x, y, w, hh, TRUE); }
static void Layout() {
    RECT rc;
    GetClientRect(g_hWnd, &rc);
    int W = rc.right, H = rc.bottom, pad = S(14);
    if (W <= 0) return;
    Place(g_hTab, pad, S(8), W - 2 * pad, S(32));
    SendMessageW(g_hStatus, WM_SIZE, 0, 0);
    RECT sr;
    GetWindowRect(g_hStatus, &sr);
    int stH = sr.bottom - sr.top;
    int top = S(50), bottom = H - stH - S(10);
    int prevW = std::max(S(320), (W - 2 * pad) * 38 / 100);
    int lw = W - 2 * pad - prevW - S(14);   // ancho de la columna izquierda
    Place(g_hPreview, W - pad - prevW, top, prevW, bottom - top);
    int lh = S(20), eh = S(28), bw = S(110), gap = S(8);
    int x = pad, y;
    // ---- Ocultar
    y = top;
    Place(hLblPort, x, y, lw, lh + S(4)); y += lh + S(6);
    Place(hCarrier, x, y, lw - bw - gap, eh); Place(hCarrierBtn, x + lw - bw, y, bw, eh); y += eh + S(4);
    Place(hCarrierInfo, x, y, lw, S(36)); y += S(40);
    Place(hLblQue, x, y, lw, lh + S(4)); y += lh + S(6);
    Place(hRbText, x, y, S(150), S(24)); Place(hRbFile, x + S(160), y, S(150), S(24)); y += S(28);
    int msgH = std::max(S(70), (bottom - y) - S(300));
    Place(hMsg, x, y, lw, msgH);
    Place(hPayFile, x, y, lw - bw - gap, eh); Place(hPayFileBtn, x + lw - bw, y, bw, eh);
    y += msgH + S(10);
    Place(hLblProt, x, y, S(220), lh + S(4)); Place(hLblMet, x + lw / 2 + gap, y, lw / 2, lh + S(4)); y += lh + S(6);
    Place(hSeal, x, y, lw / 2 - gap, S(300)); Place(hMethod, x + lw / 2 + gap, y, lw / 2 - gap, S(300)); y += eh + S(8);
    Place(hLblPw, x, y + S(4), S(90), lh); Place(hPw, x + S(95), y, lw - S(95) - S(80) - S(150), eh); Place(hPwShow, x + lw - S(80) - S(150) + gap, y + S(2), S(70), S(24));
    Place(hPwMeter, x + lw - S(150) + gap, y + S(4), S(150) - gap, lh);
    Place(hLblRecip, x, y + S(4), S(90), lh); Place(hRecip, x + S(95), y, lw - S(95), S(300)); y += eh + S(12);
    Place(hHide, x, y, lw, S(40)); y += S(48);
    Place(hHideOut, x, y, lw, std::max(S(60), bottom - y));
    // ---- Extraer
    y = top;
    Place(hLblEx1, x, y, lw, lh + S(4)); y += lh + S(6);
    Place(hExFile, x, y, lw - bw - gap, eh); Place(hExFileBtn, x + lw - bw, y, bw, eh); y += eh + S(12);
    Place(hLblEx2, x, y, lw, lh + S(4)); y += lh + S(6);
    Place(hExPw, x, y, lw - S(80), eh); Place(hExPwShow, x + lw - S(72), y + S(2), S(72), S(24)); y += eh + S(12);
    Place(hExtract, x, y, lw, S(40)); y += S(48);
    Place(hExReport, x, y, lw, S(84)); y += S(92);
    Place(hExCopy, x, bottom - eh, (lw - gap) / 2, eh); Place(hExSave, x + (lw + gap) / 2, bottom - eh, (lw - gap) / 2, eh);
    Place(hExText, x, y, lw, std::max(S(60), bottom - eh - S(8) - y));
    // ---- Cifrar
    int fw = W - 2 * pad;
    y = top;
    Place(hFInfo, x, y, fw - 3 * (bw + gap), lh + S(4));
    Place(hFAdd, x + fw - 3 * bw - 2 * gap, y - S(4), bw, eh); Place(hFRemove, x + fw - 2 * bw - gap, y - S(4), bw, eh); Place(hFClear, x + fw - bw, y - S(4), bw, eh);
    y += eh + S(4);
    int listH = std::max(S(120), bottom - y - S(170));
    Place(hFList, x, y, fw, listH); y += listH + S(10);
    Place(hLblFProt, x, y + S(4), S(90), lh); Place(hFSeal, x + S(95), y, S(300), S(300));
    Place(hFWipe, x + S(410), y + S(2), fw - S(410), S(24)); y += eh + S(8);
    Place(hLblFPw, x, y + S(4), S(90), lh); Place(hFPw, x + S(95), y, S(300), eh); Place(hLblFPw2, x + S(410), y + S(4), S(80), lh); Place(hFPw2, x + S(495), y, S(300), eh);
    Place(hLblFRecip, x, y + S(4), S(90), lh); Place(hFRecip, x + S(95), y, S(700), S(300)); y += eh + S(10);
    Place(hFEnc, x, y, S(220), S(40)); Place(hFDec, x + S(230), y, S(220), S(40)); Place(hFCancel, x + S(460), y, S(110), S(40));
    Place(hFProg, x + S(580), y + S(12), fw - S(580), S(16));
    // ---- Llaves
    y = top;
    int kbw = S(190);
    int klw = fw - kbw - S(12);
    Place(hKInfo, x, y, klw, S(58)); y += S(62);
    int kListH = std::max(S(140), bottom - y - S(80));
    Place(hKList, x, y, klw, kListH);
    int by = y;
    for (HWND h : { hKCopy, hKExport, hKPaste, hKImport, hKBackup, hKDelete, hKFolder }) { Place(h, x + klw + S(12), by, kbw, eh); by += eh + S(6); }
    by += S(10);
    Place(hKSign, x + klw + S(12), by, kbw, eh); by += eh + S(6);
    Place(hKVerify, x + klw + S(12), by, kbw, eh);
    y += kListH + S(10);
    Place(hLblKNew, x, y, fw, lh + S(4)); y += lh + S(8);
    Place(hLblKName, x, y + S(4), S(60), lh); Place(hKName, x + S(62), y, S(220), eh); Place(hKBits, x + S(292), y, S(190), S(300));
    Place(hLblKPw, x + S(492), y + S(4), S(170), lh); Place(hKPw, x + S(665), y, std::max(S(120), fw - S(665) - S(150) - gap), eh);
    Place(hKCreate, x + fw - S(150), y, S(150), eh);
    // ---- Analizar
    y = top;
    Place(hLblAn1, x, y, lw, lh + S(4)); y += lh + S(6);
    Place(hAnFile, x, y, lw - bw - gap, eh); Place(hAnFileBtn, x + lw - bw, y, bw, eh); y += eh + S(10);
    Place(hLblAn2, x, y + S(4), S(280), lh); Place(hAnPw, x + S(285), y, lw - S(285), eh); y += eh + S(10);
    Place(hAnalyze, x, y, lw, S(40)); y += S(48);
    Place(hAnReport, x, y, lw, bottom - y);
    int parts[3] = { S(130), std::max(S(400), W - S(260)), -1 };
    SendMessageW(g_hStatus, SB_SETPARTS, 3, (LPARAM)parts);
}
static HWND MakeList(int page, int id, std::initializer_list<std::pair<const wchar_t*, int>> cols) {
    HWND lv = Make(page, WC_LISTVIEWW, L"", LVS_REPORT | LVS_SHOWSELALWAYS | LVS_SINGLESEL | WS_TABSTOP, id, WS_EX_CLIENTEDGE);
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_INFOTIP);
    int i = 0;
    for (auto& c : cols) {
        LVCOLUMNW lc = {};
        lc.mask = LVCF_TEXT | LVCF_WIDTH;
        lc.pszText = (LPWSTR)c.first;
        lc.cx = S(c.second);
        ListView_InsertColumn(lv, i++, &lc);
    }
    SetListLogo(lv, K_PANEL, 0, 0);
    return lv;
}
static void CreateControls() {
    g_hTab = Make(-1, WC_TABCONTROLW, L"", TCS_FOCUSNEVER | WS_CLIPSIBLINGS | WS_VISIBLE, IDC_TAB, 0, g_hFontBold);
    const wchar_t* tabs[NPAGES] = { L"   \U0001F648 Ocultar   ", L"   \U0001F50D Extraer   ", L"   \U0001F512 Cifrar archivos   ", L"   \U0001F511 Llaves   ", L"   \U0001F9EA Analizar   " };
    for (int i = 0; i < NPAGES; ++i) { TCITEMW ti = {}; ti.mask = TCIF_TEXT; ti.pszText = (LPWSTR)tabs[i]; TabCtrl_InsertItem(g_hTab, i, &ti); }
    g_hPreview = CreateWindowExW(0, L"EstPreview", L"", WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, g_hWnd, (HMENU)(INT_PTR)IDC_PREVIEW, g_hInst, nullptr);

    // Ocultar
    hLblPort = Label(P_HIDE, L"1.  Portador: la imagen, audio o video donde se va a esconder", 1);
    hCarrier = Edit(P_HIDE, IDC_CARRIER);
    SendMessageW(hCarrier, EM_SETCUEBANNER, TRUE, (LPARAM)L"Arrastra un archivo o pulsa \u00abElegir\u2026\u00bb");
    hCarrierBtn = Button(P_HIDE, L"Elegir\u2026", IDC_CARRIER_BTN);
    hCarrierInfo = Label(P_HIDE, L"PNG/BMP/JPG \u2192 en los p\u00edxeles \u00b7 WAV/MP3 \u2192 en el sonido \u00b7 MP4/MKV/AVI/cualquier archivo \u2192 adjunto al final", 2);
    hLblQue = Label(P_HIDE, L"2.  Qu\u00e9 esconder", 1);
    hRbText = Make(P_HIDE, L"BUTTON", L"Un mensaje", BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, IDC_RB_TEXT);
    hRbFile = Make(P_HIDE, L"BUTTON", L"Un archivo", BS_AUTORADIOBUTTON, IDC_RB_FILE);
    SendMessageW(hRbText, BM_SETCHECK, BST_CHECKED, 0);
    hMsg = Make(P_HIDE, L"EDIT", L"", ES_MULTILINE | ES_WANTRETURN | WS_VSCROLL | ES_AUTOVSCROLL | WS_TABSTOP, IDC_MSG, WS_EX_CLIENTEDGE);
    hPayFile = Edit(P_HIDE, IDC_PAYFILE);
    SendMessageW(hPayFile, EM_SETCUEBANNER, TRUE, (LPARAM)L"El archivo a esconder (PDF, ZIP, foto, lo que sea)");
    hPayFileBtn = Button(P_HIDE, L"Elegir\u2026", IDC_PAYFILE_BTN);
    hLblProt = Label(P_HIDE, L"3.  Protecci\u00f3n", 1);
    hSeal = Combo(P_HIDE, IDC_SEAL, { L"Contrase\u00f1a (AES-256)", L"Llave p\u00fablica de alguien (RSA)", L"Sin cifrar" });
    hLblMet = Label(P_HIDE, L"4.  M\u00e9todo", 1);
    hMethod = Combo(P_HIDE, IDC_METHOD, { L"Autom\u00e1tico (recomendado)", L"Bits bajos: 1 bit (invisible)", L"Bits bajos: 2 bits (cabe el doble)", L"Adjuntar al final (no toca el contenido)" });
    hLblPw = Label(P_HIDE, L"Contrase\u00f1a:");
    hPw = Edit(P_HIDE, IDC_PW, ES_PASSWORD);
    hPwShow = Make(P_HIDE, L"BUTTON", L"Ver", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_PWSHOW);
    hPwMeter = Label(P_HIDE, L"", 2);
    hLblRecip = Label(P_HIDE, L"Para:");
    hRecip = Combo(P_HIDE, IDC_RECIP, {});
    hHide = Button(P_HIDE, L"\U0001F648  Ocultar y guardar\u2026", IDC_HIDE);
    SendMessageW(hHide, WM_SETFONT, (WPARAM)g_hFontBold, TRUE);
    hHideOut = ReadOnly(P_HIDE);

    // Extraer
    hLblEx1 = Label(P_EXTRACT, L"Archivo que tiene algo escondido", 1);
    hExFile = Edit(P_EXTRACT, IDC_EXFILE);
    SendMessageW(hExFile, EM_SETCUEBANNER, TRUE, (LPARAM)L"Arrastra el archivo aqu\u00ed o pulsa \u00abElegir\u2026\u00bb");
    hExFileBtn = Button(P_EXTRACT, L"Elegir\u2026", IDC_EXFILE_BTN);
    hLblEx2 = Label(P_EXTRACT, L"Contrase\u00f1a (si se escondi\u00f3 con contrase\u00f1a) \u2014 con llave RSA se usan tus llaves solas", 1);
    hExPw = Edit(P_EXTRACT, IDC_EXPW, ES_PASSWORD);
    hExPwShow = Make(P_EXTRACT, L"BUTTON", L"Ver", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_EXPWSHOW);
    hExtract = Button(P_EXTRACT, L"\U0001F50D  Buscar y extraer", IDC_EXTRACT);
    SendMessageW(hExtract, WM_SETFONT, (WPARAM)g_hFontBold, TRUE);
    hExReport = ReadOnly(P_EXTRACT);
    hExText = ReadOnly(P_EXTRACT, g_hFontMono);
    hExCopy = Button(P_EXTRACT, L"Copiar mensaje", IDC_EXCOPY);
    hExSave = Button(P_EXTRACT, L"Guardar archivo\u2026", IDC_EXSAVE);
    EnableWindow(hExCopy, FALSE);
    EnableWindow(hExSave, FALSE);

    // Cifrar
    hFInfo = Label(P_CRYPT, L"", 1);
    hFAdd = Button(P_CRYPT, L"Agregar\u2026", IDC_FADD);
    hFRemove = Button(P_CRYPT, L"Quitar", IDC_FREMOVE);
    hFClear = Button(P_CRYPT, L"Limpiar", IDC_FCLEAR);
    hFList = MakeList(P_CRYPT, IDC_FLIST, { { L"Archivo", 260 }, { L"Tama\u00f1o", 90 }, { L"Tipo", 230 }, { L"Resultado", 300 }, { L"Carpeta", 400 } });
    hLblFProt = Label(P_CRYPT, L"Protecci\u00f3n:");
    hFSeal = Combo(P_CRYPT, IDC_FSEAL, { L"Contrase\u00f1a (AES-256-GCM)", L"Llave p\u00fablica (RSA + AES-256)" });
    hFWipe = Make(P_CRYPT, L"BUTTON", L"Borrar los originales al cifrar (sobrescritos, sin papelera)", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_FWIPE);
    hLblFPw = Label(P_CRYPT, L"Contrase\u00f1a:");
    hFPw = Edit(P_CRYPT, IDC_FPW, ES_PASSWORD);
    hLblFPw2 = Label(P_CRYPT, L"Repetir:");
    hFPw2 = Edit(P_CRYPT, IDC_FPW2, ES_PASSWORD);
    hLblFRecip = Label(P_CRYPT, L"Para:");
    hFRecip = Combo(P_CRYPT, IDC_FRECIP, {});
    hFEnc = Button(P_CRYPT, L"\U0001F512  Cifrar", IDC_FENC);
    hFDec = Button(P_CRYPT, L"\U0001F513  Descifrar (.tio)", IDC_FDEC);
    hFCancel = Button(P_CRYPT, L"Cancelar", IDC_FCANCEL);
    for (HWND h : { hFEnc, hFDec }) SendMessageW(h, WM_SETFONT, (WPARAM)g_hFontBold, TRUE);
    hFProg = Make(P_CRYPT, PROGRESS_CLASSW, L"", PBS_SMOOTH, IDC_FPROG);
    SendMessageW(hFProg, PBM_SETRANGE32, 0, 1000);
    EnableWindow(hFCancel, FALSE);

    // Llaves
    hKInfo = Label(P_KEYS, L"Llave p\u00fablica = candado que repartes a tus contactos: con ella te cifran cosas.  Llave privada = la \u00fanica que las abre: nunca la compartas.\r\n"
                           L"Para mandarle algo a otra persona, importa SU llave p\u00fablica y cifra \u00abPara\u00bb ella. Compara la huella por otro medio para evitar enga\u00f1os.", 2);
    hKList = MakeList(P_KEYS, IDC_KLIST, { { L"Nombre", 200 }, { L"Tipo", 290 }, { L"Tama\u00f1o", 80 }, { L"Huella (comp\u00e1rala con tu contacto)", 300 }, { L"Creada", 140 } });
    hKCopy = Button(P_KEYS, L"Copiar p\u00fablica", IDC_KCOPY);
    hKExport = Button(P_KEYS, L"Exportar p\u00fablica (.pem)\u2026", IDC_KEXPORT);
    hKPaste = Button(P_KEYS, L"Pegar llave de contacto", IDC_KPASTE);
    hKImport = Button(P_KEYS, L"Importar llave\u2026", IDC_KIMPORT);
    hKBackup = Button(P_KEYS, L"Respaldar mi privada\u2026", IDC_KBACKUP);
    hKDelete = Button(P_KEYS, L"Borrar llave", IDC_KDELETE);
    hKFolder = Button(P_KEYS, L"Abrir carpeta", IDC_KFOLDER);
    hKSign = Button(P_KEYS, L"\u270D Firmar archivo\u2026", IDC_KSIGN);
    hKVerify = Button(P_KEYS, L"\u2714 Verificar firma\u2026", IDC_KVERIFY);
    hLblKNew = Label(P_KEYS, L"Crear mi par de llaves", 1);
    hLblKName = Label(P_KEYS, L"Nombre:");
    hKName = Edit(P_KEYS, IDC_KNAME);
    hKBits = Combo(P_KEYS, IDC_KBITS, { L"RSA 2048 (r\u00e1pida)", L"RSA 3072 (recomendada)", L"RSA 4096 (m\u00e1xima)" }, 1);
    hLblKPw = Label(P_KEYS, L"Contrase\u00f1a de la privada:");
    hKPw = Edit(P_KEYS, IDC_KPW, ES_PASSWORD);
    hKCreate = Button(P_KEYS, L"\U0001F511 Crear llaves", IDC_KCREATE);
    SendMessageW(hKCreate, WM_SETFONT, (WPARAM)g_hFontBold, TRUE);

    // Analizar
    hLblAn1 = Label(P_ANALYZE, L"Archivo a revisar (\u00bfesconde algo?)", 1);
    hAnFile = Edit(P_ANALYZE, IDC_ANFILE);
    SendMessageW(hAnFile, EM_SETCUEBANNER, TRUE, (LPARAM)L"Arrastra una imagen, audio, video o lo que sea");
    hAnFileBtn = Button(P_ANALYZE, L"Elegir\u2026", IDC_ANFILE_BTN);
    hLblAn2 = Label(P_ANALYZE, L"Contrase\u00f1a a probar (opcional):");
    hAnPw = Edit(P_ANALYZE, IDC_ANPW, ES_PASSWORD);
    hAnalyze = Button(P_ANALYZE, L"\U0001F9EA  Analizar", IDC_ANALYZE);
    SendMessageW(hAnalyze, WM_SETFONT, (WPARAM)g_hFontBold, TRUE);
    hAnReport = ReadOnly(P_ANALYZE, g_hFontMono);

    g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, L"", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_hWnd, (HMENU)(INT_PTR)IDC_STATUS, g_hInst, nullptr);
    SendMessageW(g_hStatus, WM_SETFONT, (WPARAM)g_hFont, TRUE);
    FillFileList();
}
static void TogglePwShow(HWND edit, HWND chk) {
    SendMessageW(edit, EM_SETPASSWORDCHAR, Checked(chk) ? 0 : (WPARAM)L'\u25CF', 0);
    InvalidateRect(edit, nullptr, TRUE);
}
static void OnCommand(int id, int code) {
    switch (id) {
    case IDC_CARRIER_BTN: {
        std::wstring f = PickOpen(L"Im\u00e1genes, audio y video\0*.png;*.bmp;*.jpg;*.jpeg;*.gif;*.tif;*.tiff;*.webp;*.wav;*.mp3;*.m4a;*.flac;*.wma;*.ogg;*.mp4;*.mov;*.mkv;*.avi;*.webm;*.m4v;*.3gp\0Todos los archivos\0*.*\0",
                                  L"Elige el portador");
        if (!f.empty()) LoadCarrier(f);
        break;
    }
    case IDC_CARRIER: if (code == EN_KILLFOCUS) { std::wstring f = GetText(hCarrier); if (FileExists(f)) LoadCarrier(f); } break;
    case IDC_PAYFILE_BTN: { std::wstring f = PickOpen(L"Todos los archivos\0*.*\0", L"Archivo a esconder"); if (!f.empty()) SetWindowTextW(hPayFile, f.c_str()); break; }
    case IDC_RB_TEXT: case IDC_RB_FILE: case IDC_SEAL: UpdateHideUi(); break;
    case IDC_PW: if (code == EN_CHANGE) UpdateMeter(); break;
    case IDC_PWSHOW: TogglePwShow(hPw, hPwShow); break;
    case IDC_EXPWSHOW: TogglePwShow(hExPw, hExPwShow); break;
    case IDC_HIDE: DoHide(); break;
    case IDC_EXFILE_BTN: { std::wstring f = PickOpen(L"Todos los archivos\0*.*\0", L"Archivo con datos ocultos"); if (!f.empty()) SetWindowTextW(hExFile, f.c_str()); break; }
    case IDC_EXTRACT: DoExtract(); break;
    case IDC_EXCOPY: if (g_hasExtracted) { CopyToClipboard(GetText(hExText)); Msg(L"Mensaje copiado"); } break;
    case IDC_EXSAVE:
        if (g_hasExtracted && g_extracted.type == PAY_FILE) {
            std::wstring dir = DirOf(GetText(hExFile));
            std::wstring out = PickSave(dir + L"\\" + SafeName(g_extracted.name), L"Todos los archivos\0*.*\0", L"", L"Guardar el archivo oculto");
            if (!out.empty()) { if (WriteFileBytes(out, g_extracted.data)) Msg(L"Guardado: " + FileNameOf(out)); else Msg(L"No se pudo guardar"); }
        }
        break;
    case IDC_FADD: AddFiles(PickOpenMany(L"Todos los archivos\0*.*\0Cifrados (*.tio)\0*.tio\0", L"Archivos a cifrar o descifrar")); break;
    case IDC_FREMOVE: {
        int i = ListView_GetNextItem(hFList, -1, LVNI_SELECTED);
        if (i >= 0 && i < (int)g_files.size()) { g_files.erase(g_files.begin() + i); g_fileState.erase(g_fileState.begin() + i); FillFileList(); }
        break;
    }
    case IDC_FCLEAR: g_files.clear(); g_fileState.clear(); FillFileList(); break;
    case IDC_FSEAL: UpdateCryptUi(); break;
    case IDC_FENC: DoCrypt(true); break;
    case IDC_FDEC: DoCrypt(false); break;
    case IDC_FCANCEL: g_cancel = true; Msg(L"Cancelando\u2026"); break;
    case IDC_KCREATE: DoCreateKey(); break;
    case IDC_KEXPORT: case IDC_KCOPY: case IDC_KIMPORT: case IDC_KPASTE: case IDC_KBACKUP: case IDC_KDELETE: case IDC_KFOLDER: case IDC_KSIGN: case IDC_KVERIFY: KeyAction(id); break;
    case IDC_ANFILE_BTN: { std::wstring f = PickOpen(L"Todos los archivos\0*.*\0", L"Archivo a analizar"); if (!f.empty()) { SetWindowTextW(hAnFile, f.c_str()); DoAnalyze(); } break; }
    case IDC_ANALYZE: DoAnalyze(); break;
    }
}
static void OnDrop(HDROP d) {
    std::vector<std::wstring> v;
    UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < n; ++i) { wchar_t p[MAX_PATH * 2]; if (DragQueryFileW(d, i, p, MAX_PATH * 2)) v.push_back(p); }
    POINT pt;
    DragQueryPoint(d, &pt);
    DragFinish(d);
    if (v.empty()) return;
    switch (g_page) {
    case P_HIDE: {
        RECT r;
        GetWindowRect(Checked(hRbFile) ? hPayFile : hMsg, &r);
        MapWindowPoints(nullptr, g_hWnd, (POINT*)&r, 2);
        if (PtInRect(&r, pt)) { SendMessageW(hRbFile, BM_SETCHECK, BST_CHECKED, 0); SendMessageW(hRbText, BM_SETCHECK, BST_UNCHECKED, 0); SetWindowTextW(hPayFile, v[0].c_str()); UpdateHideUi(); }
        else LoadCarrier(v[0]);
        break;
    }
    case P_EXTRACT: SetWindowTextW(hExFile, v[0].c_str()); DoExtract(); break;
    case P_CRYPT: AddFiles(v); break;
    case P_KEYS: {
        std::wstring err, nm;
        if (ImportKeyText(ReadAllA(v[0]), L"", err, &nm)) { RefreshKeys(); Msg(L"Llave importada: " + nm); }
        else MessageBoxW(g_hWnd, err.c_str(), L"Importar", MB_ICONWARNING);
        break;
    }
    case P_ANALYZE: SetWindowTextW(hAnFile, v[0].c_str()); DoAnalyze(); break;
    }
}
static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hWnd = h;
        CreateControls();
        DragAcceptFiles(h, TRUE);
        SetTimer(h, 1, 150, nullptr);
        return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_GETMINMAXINFO: { auto* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(1100); mm->ptMinTrackSize.y = S(700); return 0; }
    case WM_TIMER:
        if (g_busy && g_progTotal) SendMessageW(hFProg, PBM_SETPOS, (WPARAM)(g_progDone * 1000 / std::max<uint64_t>(1, g_progTotal)), 0);
        return 0;
    case WM_JOBDONE: {
        auto* j = (Job*)lp;
        g_busy = false;
        EnableWork(true);
        if (j->done) j->done();
        delete j;
        SetStatus();
        return 0;
    }
    case WM_DROPFILES: OnDrop((HDROP)wp); return 0;
    case WM_NOTIFY: {
        auto* nh = (NMHDR*)lp;
        if (nh->hwndFrom == g_hTab && nh->code == TCN_SELCHANGE) ShowPage(TabCtrl_GetCurSel(g_hTab));
        else if ((nh->hwndFrom == hKList || nh->hwndFrom == hFList) && nh->code == NM_CUSTOMDRAW) {
            auto* cd = (NMLVCUSTOMDRAW*)lp;
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) { DrawListLogo(cd->nmcd); return CDRF_NOTIFYITEMDRAW; }
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                DrawRowBg(cd->nmcd);
                cd->clrTextBk = CLR_NONE;
                int i = (int)cd->nmcd.dwItemSpec;
                cd->clrText = K_TEXT;
                if (nh->hwndFrom == hKList && i < (int)g_keys.size()) cd->clrText = g_keys[i].mine ? K_GREEN : K_CYAN;
                if (nh->hwndFrom == hFList && i < (int)g_fileState.size()) {
                    if (g_fileState[i].rfind(L"\u2714", 0) == 0) cd->clrText = K_GREEN;
                    else if (g_fileState[i].rfind(L"\u2716", 0) == 0) cd->clrText = K_RED;
                    else if (i < (int)g_files.size() && ExtOf(g_files[i]) == L".tio") cd->clrText = K_YELLOW;
                }
                return CDRF_DODEFAULT;
            }
        }
        return 0;
    }
    case WM_COMMAND: OnCommand(LOWORD(wp), HIWORD(wp)); return 0;
    case WM_CTLCOLORSTATIC: {
        HWND c = (HWND)lp;
        wchar_t cls[16] = {};
        GetClassNameW(c, cls, 16);
        if (!lstrcmpiW(cls, L"Edit")) { SetTextColor((HDC)wp, K_TEXT); SetBkColor((HDC)wp, K_INPUT); return (LRESULT)g_kInput; }
        LRESULT r = DarkCtlColor(msg, wp, lp);
        if (c == hPwMeter) SetTextColor((HDC)wp, g_meterCol);
        else if (c == hCarrierInfo) SetTextColor((HDC)wp, K_CYAN);
        else for (auto& l : g_labels) if (l.first == c) { SetTextColor((HDC)wp, l.second == 1 ? K_ACCENT : l.second == 2 ? K_TEXT2 : K_TEXT); break; }
        return r;
    }
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN: return DarkCtlColor(msg, wp, lp);
    case WM_CLOSE:
        if (g_busy && MessageBoxW(h, L"Hay un trabajo en curso. \u00bfSalir igual?", L"Esteganografo", MB_YESNO | MB_ICONQUESTION) != IDYES) return 0;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

// ---------------------------------------------------------------------
//  Prueba sin ventana:  Esteganografo.exe /selftest carpeta
//  (usa un llavero temporal dentro de la carpeta, no el tuyo)
// ---------------------------------------------------------------------
static void SelfTest(const std::wstring& dir) {
    std::wstring o;
    int pass = 0, fail = 0;
    auto check = [&](bool ok, const std::wstring& what) { o += (ok ? L"OK    " : L"FALLA ") + what + L"\r\n"; (ok ? pass : fail)++; };
    CreateDirectoryW(dir.c_str(), nullptr);
    g_keysDirOverride = dir + L"\\llaves";
    std::wstring err, rep;
    // --- llaves
    bool k1 = CreateKeyPair(L"Prueba Yo", 2048, L"clave-de-mi-llave", err);
    check(k1, L"crear par RSA-2048 con contrase\u00f1a " + err);
    LoadKeys();
    RsaKey* me = g_keys.empty() ? nullptr : &g_keys[0];
    check(me && me->mine && me->locked, L"llave cargada y bloqueada");
    if (me) {
        std::string pem = Pem(me->spki, "PUBLIC KEY");
        WriteAllA(dir + L"\\yo_publica.pem", pem.data(), pem.size());
        std::wstring e2;
        check(!UnlockKey(*me, L"mala", e2), L"desbloquear con contrase\u00f1a mala falla");
    }
    // --- sellado en memoria
    Bytes msg(5000);
    RandomBytes(msg.data(), msg.size());
    Bytes s1, back;
    check(SealBytes(SEAL_PASS, L"hola123", nullptr, msg, s1, err) && OpenSealed(s1, L"hola123", back, err) && back == msg, L"sellar/abrir con contrase\u00f1a");
    check(!OpenSealed(s1, L"otra", back, err), L"contrase\u00f1a incorrecta rechazada: " + err);
    s1[s1.size() / 2] ^= 1;
    check(!OpenSealed(s1, L"hola123", back, err), L"datos modificados rechazados");
    if (me) {
        Bytes s2;
        check(SealBytes(SEAL_RSA, L"", me, msg, s2, err) && OpenSealed(s2, L"clave-de-mi-llave", back, err) && back == msg, L"sellar/abrir con RSA (desbloquea con su contrase\u00f1a) " + err);
    }
    // --- archivos
    std::wstring big = dir + L"\\datos.bin";
    Bytes bigData(3 * 1024 * 1024 + 12345);
    RandomBytes(bigData.data(), bigData.size());
    WriteFileBytes(big, bigData);
    std::wstring outP;
    bool e1 = EncryptFile(big, big + L".tio", SEAL_PASS, L"Secreta#1", nullptr, nullptr, err);
    check(e1, L"cifrar 3 MB con contrase\u00f1a");
    std::wstring dec = dir + L"\\dec";
    CreateDirectoryW(dec.c_str(), nullptr);
    Bytes got;
    bool d1 = DecryptFile(big + L".tio", dec, L"Secreta#1", nullptr, outP, err) && ReadFileBytes(outP, got, 1ull << 30, err) && got == bigData;
    check(d1, L"descifrar y comparar: " + FileNameOf(outP));
    check(!DecryptFile(big + L".tio", dec, L"mala", nullptr, outP, err), L"descifrar con contrase\u00f1a mala falla: " + err);
    {   // archivo cortado
        Bytes enc;
        ReadFileBytes(big + L".tio", enc, 1ull << 30, err);
        Bytes cut(enc.begin(), enc.begin() + enc.size() - 100);
        WriteFileBytes(dir + L"\\cortado.tio", cut);
        check(!DecryptFile(dir + L"\\cortado.tio", dec, L"Secreta#1", nullptr, outP, err), L"archivo cortado detectado: " + err);
        enc[enc.size() / 2] ^= 0x40;
        WriteFileBytes(dir + L"\\cambiado.tio", enc);
        check(!DecryptFile(dir + L"\\cambiado.tio", dec, L"Secreta#1", nullptr, outP, err), L"archivo modificado detectado: " + err);
    }
    if (me) {
        check(EncryptFile(big, dir + L"\\rsa.tio", SEAL_RSA, L"", me, nullptr, err), L"cifrar con llave p\u00fablica");
        Bytes g2;
        check(DecryptFile(dir + L"\\rsa.tio", dec, L"", nullptr, outP, err) && ReadFileBytes(outP, g2, 1ull << 30, err) && g2 == bigData, L"descifrar con llave privada " + err);
        std::wstring sig;
        check(SignFile(big, *me, L"", sig, err), L"firmar archivo");
        check(VerifyFile(big, sig, rep), L"verificar firma: " + rep.substr(0, 60));
        bigData[10] ^= 1;
        WriteFileBytes(big, bigData);
        check(!VerifyFile(big, sig, rep), L"firma de archivo modificado rechazada");
    }
    // --- imagen sintética (degradado + ruido)
    Image im;
    im.w = 640; im.h = 480;
    im.px.resize((size_t)im.w * im.h * 4);
    uint32_t r = 12345;
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
            r = r * 1103515245 + 12345;
            uint8_t* p = &im.px[((size_t)y * im.w + x) * 4];
            p[0] = (uint8_t)(x * 255 / im.w); p[1] = (uint8_t)(y * 255 / im.h); p[2] = (uint8_t)((x + y) / 5 + ((r >> 16) & 15)); p[3] = 255;
        }
    std::wstring png = dir + L"\\portador.png";
    check(SaveImage(png, im, err), L"crear imagen de prueba 640x480");
    Payload pl, out;
    pl.type = PAY_TEXT;
    std::string text = "Mensaje secreto de prueba \xC3\xB1 \xF0\x9F\x91\x81 " + std::string(2000, 'x');
    pl.data.assign(text.begin(), text.end());
    HideJob j;
    j.carrier = png; j.out = dir + L"\\oculto.png"; j.pw = L"gato"; j.seal = SEAL_PASS; j.method = METH_AUTO; j.pay = pl;
    check(Hide(j, rep, err), L"ocultar texto en PNG (contrase\u00f1a, al azar)");
    check(Extract(j.out, L"gato", out, rep, err) && out.data == pl.data, L"extraer texto de PNG: " + rep.substr(0, 70));
    check(!Extract(j.out, L"perro", out, rep, err), L"contrase\u00f1a mala no encuentra nada");
    {
        Image a, b;
        LoadImage(png, a, err);
        LoadImage(j.out, b, err);
        size_t diff = 0;
        int maxd = 0;
        for (size_t i = 0; i < a.px.size(); ++i) if (a.px[i] != b.px[i]) { diff++; maxd = std::max(maxd, std::abs(a.px[i] - b.px[i])); }
        check(maxd <= 1, Fmt(L"la imagen casi no cambia: %.2f%% de bytes con diferencia m\u00e1x. %d", 100.0 * diff / a.px.size(), maxd));
    }
    j.out = dir + L"\\oculto2.bmp"; j.method = METH_LSB2; j.seal = SEAL_NONE; j.pw.clear();
    pl.type = PAY_FILE; pl.name = L"datos.bin"; pl.data.assign(bigData.begin(), bigData.begin() + 150000); j.pay = pl;
    check(Hide(j, rep, err), L"ocultar archivo 150 KB en BMP 2 bits sin cifrar " + err);
    check(Extract(j.out, L"", out, rep, err) && out.data == pl.data && out.name == L"datos.bin", L"extraer archivo de BMP");
    j.out = dir + L"\\nocabe.png"; j.method = METH_LSB1; pl.data.assign(bigData.begin(), bigData.end()); j.pay = pl;
    check(!Hide(j, rep, err), L"aviso si no cabe: " + err.substr(0, 60));
    if (me) {
        j.out = dir + L"\\rsa.png"; j.seal = SEAL_RSA; j.to = me; j.method = METH_AUTO;
        pl.type = PAY_TEXT; pl.data.assign(text.begin(), text.begin() + 100); j.pay = pl;
        check(Hide(j, rep, err) && Extract(j.out, L"", out, rep, err) && out.data == pl.data, L"PNG con llave p\u00fablica (al azar seg\u00fan la llave) " + err);
    }
    // --- audio sintético (WAV 16 bits)
    Bytes pcm(44100 * 2 * 2 * 3);
    for (size_t i = 0; i < pcm.size() / 2; ++i) { int16_t v = (int16_t)(8000 * std::sin(i / 2 * 2 * 3.14159 * 440 / 44100)); memcpy(&pcm[i * 2], &v, 2); }
    std::wstring wav = dir + L"\\tono.wav";
    WriteFileBytes(wav, BuildWav(pcm, 44100, 2));
    j = HideJob();
    j.carrier = wav; j.out = dir + L"\\tono_oculto.wav"; j.pw = L"musica"; j.seal = SEAL_PASS;
    pl.type = PAY_FILE; pl.name = L"secreto.bin"; pl.data.assign(bigData.begin(), bigData.begin() + 30000); j.pay = pl;
    check(Hide(j, rep, err), L"ocultar 30 KB en WAV " + err);
    check(Extract(j.out, L"musica", out, rep, err) && out.data == pl.data, L"extraer de WAV: " + rep.substr(0, 60));
    // --- video / cualquier archivo (adjuntar)
    Bytes mp4 = { 0, 0, 0, 0x18, 'f', 't', 'y', 'p', 'i', 's', 'o', 'm', 0, 0, 2, 0, 'i', 's', 'o', 'm', 'm', 'p', '4', '1' };
    Bytes mdat = { 0, 0, 0, 16, 'm', 'd', 'a', 't' };
    Append(mp4, mdat.data(), mdat.size());
    Append(mp4, bigData.data(), 8);
    WriteFileBytes(dir + L"\\video.mp4", mp4);
    j = HideJob();
    j.carrier = dir + L"\\video.mp4"; j.out = dir + L"\\video_oculto.mp4"; j.pw = L"peli"; j.seal = SEAL_PASS;
    pl.type = PAY_TEXT; pl.data.assign(text.begin(), text.end()); j.pay = pl;
    check(Hide(j, rep, err), L"ocultar en MP4 (caja free) " + err);
    check(Extract(j.out, L"peli", out, rep, err) && out.data == pl.data, L"extraer de MP4");
    {
        Bytes v;
        ReadFileBytes(j.out, v, 1 << 30, err);
        check(LogicalEnd(v, L"MP4 / MOV (ISO)") == v.size(), L"el MP4 sigue siendo v\u00e1lido (cajas completas hasta el final)");
        check(memcmp(&v[v.size() - 8], kTail, 8) != 0, L"con contrase\u00f1a la marca final no es fija");
    }
    // --- análisis
    Analysis an;
    AnalyzeFile(dir + L"\\oculto2.bmp", L"", an);
    check(an.suspicious, L"analizar BMP con datos sin cifrar: detectado");
    AnalyzeFile(png, L"", an);
    o += L"      (an\u00e1lisis del portador limpio: " + std::wstring(an.suspicious ? L"sospechoso" : L"limpio") + L")\r\n";
    {   // zip pegado a un png
        Bytes p2;
        ReadFileBytes(png, p2, 1 << 30, err);
        const char z[] = "PK\x03\x04zipfalso";
        Append(p2, z, sizeof(z));
        WriteFileBytes(dir + L"\\conzip.png", p2);
        AnalyzeFile(dir + L"\\conzip.png", L"", an);
        check(an.suspicious && an.text.find(L"ZIP") != std::wstring::npos, L"analizar PNG con ZIP pegado: detectado");
    }
    o += Fmt(L"\r\nRESULTADO: %d OK, %d FALLAS\r\n", pass, fail);
    { std::string u = "\xEF\xBB\xBF" + WToUtf8(o); WriteAllA(dir + L"\\informe.txt", u.data(), u.size()); }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    g_hInst = hInst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MfInit();
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_PROGRESS_CLASS };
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
    lf.lfHeight = (LONG)(lf.lfHeight * 1.12);
    lf.lfWeight = FW_SEMIBOLD;
    g_hFontHead = CreateFontIndirectW(&lf);
    lf = ncm.lfMessageFont;
    lf.lfHeight = (LONG)(lf.lfHeight * 0.92);
    g_hFontSmall = CreateFontIndirectW(&lf);
    g_hFontMono = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas");
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc >= 3 && EqualsI(argv[1], L"/selftest")) { SelfTest(argv[2]); TerminateProcess(GetCurrentProcess(), 0); }
        if (argv) LocalFree(argv);
    }
    DarkInit();
    LoadWallpaper();
    LoadKeys();
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(K_BG);
    wc.lpszClassName = L"EsteganografoMain";
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    RegisterClassExW(&wc);
    WNDCLASSEXW pc = wc;
    pc.lpfnWndProc = PreviewProc;
    pc.lpszClassName = L"EstPreview";
    pc.hIcon = pc.hIconSm = nullptr;
    RegisterClassExW(&pc);
    WNDCLASSEXW ac = wc;
    ac.lpfnWndProc = AskProc;
    ac.lpszClassName = L"EstAsk";
    RegisterClassExW(&ac);
    std::wstring title = std::wstring(L"Esteganografo \u2014 ocultar y cifrar   \u00B7   ") + kCredit;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = std::min(S(1320), (int)(wa.right - wa.left)), ht = std::min(S(860), (int)(wa.bottom - wa.top));
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, wa.left + ((wa.right - wa.left) - w) / 2,
                                wa.top + ((wa.bottom - wa.top) - ht) / 2, w, ht, nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return 1;
    DarkApply(hwnd);
    SetWindowTheme(hFProg, L"", L"");
    SendMessageW(hFProg, PBM_SETBARCOLOR, 0, (LPARAM)K_ACCENT);
    SendMessageW(hFProg, PBM_SETBKCOLOR, 0, (LPARAM)K_INPUT);
    RefreshKeys();
    ShowPage(P_HIDE);
    Msg(L"Arrastra archivos a la ventana. Nada sale de tu PC: todo se hace aqu\u00ed.");
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    TerminateProcess(GetCurrentProcess(), (UINT)msg.wParam);
    return 0;
}
