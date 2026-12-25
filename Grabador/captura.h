// =====================================================================
//  captura.h - Captura de pantalla, ventana o región
//  - Pantallas y regiones: DXGI Desktop Duplication (la GPU entrega el
//    escritorio ya compuesto; muy rápido, sirve para 60 fps).
//  - Ventanas: PrintWindow(PW_RENDERFULLCONTENT) -> se captura aunque esté
//    tapada por otras, o recortando la pantalla si se prefiere.
//  - Si DXGI no está disponible (escritorio remoto, Windows 7...): GDI BitBlt.
// =====================================================================
#pragma once
#include "comun.h"
#include <d3d11.h>
#include <dxgi1_2.h>
#include <dwmapi.h>
#include <mutex>
#include <thread>

// ---------------------------------------------------------------------
//  Mapa de bits en memoria (BGRA, filas de arriba abajo) con su DC
// ---------------------------------------------------------------------
struct Dib {
    HDC dc = nullptr;
    HBITMAP bmp = nullptr;
    HGDIOBJ old = nullptr;
    uint32_t* px = nullptr;
    int w = 0, h = 0;
    Dib() = default;
    Dib(const Dib&) = delete;
    Dib& operator=(const Dib&) = delete;
    ~Dib() { Free(); }
    void Free() {
        if (dc) { SelectObject(dc, old); DeleteDC(dc); }
        if (bmp) DeleteObject(bmp);
        dc = nullptr; bmp = nullptr; px = nullptr; w = h = 0;
    }
    bool Make(int nw, int nh) {
        if (nw <= 0 || nh <= 0) return false;
        if (bmp && nw == w && nh == h) return true;
        Free();
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = nw;
        bi.bmiHeader.biHeight = -nh;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HDC s = GetDC(nullptr);
        dc = CreateCompatibleDC(s);
        bmp = CreateDIBSection(s, &bi, DIB_RGB_COLORS, (void**)&px, nullptr, 0);
        ReleaseDC(nullptr, s);
        if (!bmp || !dc) { Free(); return false; }
        old = SelectObject(dc, bmp);
        w = nw;
        h = nh;
        return true;
    }
    void Clear(uint32_t c = 0xFF000000) { if (px) std::fill(px, px + (size_t)w * h, c); }
    void CopyFrom(const Dib& o) { if (Make(o.w, o.h)) memcpy(px, o.px, (size_t)w * h * 4); }
};

// ---------------------------------------------------------------------
//  Pantallas y ventanas
// ---------------------------------------------------------------------
struct MonitorInfo {
    HMONITOR hm;
    RECT rc;
    bool primary;
    std::wstring device;
};
static BOOL CALLBACK MonEnum(HMONITOR hm, HDC, LPRECT, LPARAM lp) {
    MONITORINFOEXW mi = {};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hm, &mi)) ((std::vector<MonitorInfo>*)lp)->push_back({ hm, mi.rcMonitor, (mi.dwFlags & MONITORINFOF_PRIMARY) != 0, mi.szDevice });
    return TRUE;
}
static std::vector<MonitorInfo> ListMonitors() {
    std::vector<MonitorInfo> v;
    EnumDisplayMonitors(nullptr, nullptr, MonEnum, (LPARAM)&v);
    std::stable_sort(v.begin(), v.end(), [](const MonitorInfo& a, const MonitorInfo& b) { return a.primary > b.primary; });   // la principal primero
    return v;
}

static bool IsCloaked(HWND h) {
    DWORD c = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, 14 /*DWMWA_CLOAKED*/, &c, sizeof(c))) && c;
}
// Rectángulo visible de la ventana (sin los bordes invisibles de Windows 10)
static RECT VisibleRect(HWND h) {
    RECT r = {};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) || IsRectEmpty(&r)) GetWindowRect(h, &r);
    return r;
}
struct WinInfo { HWND h; std::wstring title; };
struct ListWinCtx { std::vector<WinInfo>* v; HWND self; };
// función normal con CALLBACK (stdcall): en 32 bits una lambda no sirve aquí
static BOOL CALLBACK ListWindowsProc(HWND h, LPARAM lp) {
        auto* c = (ListWinCtx*)lp;
        if (h == c->self || !IsWindowVisible(h) || IsCloaked(h)) return TRUE;
        LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
        if ((ex & WS_EX_TOOLWINDOW) && !(ex & WS_EX_APPWINDOW)) return TRUE;
        if (GetWindow(h, GW_OWNER) && !(ex & WS_EX_APPWINDOW)) return TRUE;
        wchar_t t[256] = {};
        if (!GetWindowTextW(h, t, 256) || !t[0]) return TRUE;
        RECT r = VisibleRect(h);
        if (r.right - r.left < 40 || r.bottom - r.top < 30) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        std::wstring exe = StripExe(FileNameOf(ProcessPathOf(pid)));
        c->v->push_back({ h, (exe.empty() ? L"" : L"[" + exe + L"]  ") + t });
        return TRUE;
}
static std::vector<WinInfo> ListWindows(HWND self) {
    std::vector<WinInfo> v;
    ListWinCtx ctx = { &v, self };
    EnumWindows(ListWindowsProc, (LPARAM)&ctx);
    return v;
}

// ---------------------------------------------------------------------
//  DXGI Desktop Duplication de una pantalla
// ---------------------------------------------------------------------
template <class T> static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

struct Dupl {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGIOutputDuplication* dup = nullptr;
    ID3D11Texture2D* last = nullptr;    // copia en la GPU del último escritorio
    ID3D11Texture2D* stage = nullptr;   // recorte legible por la CPU
    int stW = 0, stH = 0;
    RECT outRc = {};
    HMONITOR mon = nullptr;
    bool haveFrame = false;
    std::wstring adapter;

    void Close() {
        SafeRelease(stage); SafeRelease(last); SafeRelease(dup); SafeRelease(ctx); SafeRelease(dev);
        stW = stH = 0; haveFrame = false; mon = nullptr;
    }
    ~Dupl() { Close(); }

    bool Open(HMONITOR hm, std::wstring& err) {
        Close();
        IDXGIFactory1* fac = nullptr;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&fac))) { err = L"DXGI no disponible"; return false; }
        IDXGIAdapter1* ad = nullptr;
        IDXGIOutput* out = nullptr;
        for (UINT i = 0; !out && fac->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i) {
            IDXGIOutput* o = nullptr;
            for (UINT j = 0; ad->EnumOutputs(j, &o) != DXGI_ERROR_NOT_FOUND; ++j) {
                DXGI_OUTPUT_DESC d;
                if (SUCCEEDED(o->GetDesc(&d)) && d.Monitor == hm) {
                    if (d.Rotation != DXGI_MODE_ROTATION_IDENTITY && d.Rotation != DXGI_MODE_ROTATION_UNSPECIFIED) { o->Release(); err = L"pantalla girada"; break; }
                    out = o;
                    outRc = d.DesktopCoordinates;
                    DXGI_ADAPTER_DESC1 ad1;
                    if (SUCCEEDED(ad->GetDesc1(&ad1))) adapter = ad1.Description;
                    break;
                }
                o->Release();
            }
            if (!out) SafeRelease(ad);
        }
        fac->Release();
        if (!out) { if (err.empty()) err = L"no encontré la salida DXGI de esa pantalla"; SafeRelease(ad); return false; }
        D3D_FEATURE_LEVEL fl;
        HRESULT hr = D3D11CreateDevice(ad, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &dev, &fl, &ctx);
        ad->Release();
        if (FAILED(hr)) { out->Release(); err = Fmt(L"D3D11CreateDevice 0x%08X", (unsigned)hr); return false; }
        IDXGIOutput1* o1 = nullptr;
        hr = out->QueryInterface(__uuidof(IDXGIOutput1), (void**)&o1);
        out->Release();
        if (FAILED(hr)) { Close(); err = L"DXGI 1.2 no disponible (Windows 8 o superior)"; return false; }
        hr = o1->DuplicateOutput(dev, &dup);
        o1->Release();
        if (FAILED(hr)) { Close(); err = Fmt(L"DuplicateOutput 0x%08X", (unsigned)hr); return false; }
        mon = hm;
        return true;
    }

    // Lee el recorte 'crop' (coordenadas de escritorio) en dst. -1 = hay que reabrir.
    int Grab(const RECT& crop, std::vector<uint32_t>& dst, int& dw, int& dh) {
        DXGI_OUTDUPL_FRAME_INFO fi;
        IDXGIResource* res = nullptr;
        HRESULT hr = dup->AcquireNextFrame(haveFrame ? 0 : 200, &fi, &res);
        if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) return -1;
        if (SUCCEEDED(hr)) {
            ID3D11Texture2D* tex = nullptr;
            if (SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex))) {
                if (!last) {
                    D3D11_TEXTURE2D_DESC d;
                    tex->GetDesc(&d);
                    d.Usage = D3D11_USAGE_DEFAULT;
                    d.BindFlags = 0;
                    d.CPUAccessFlags = 0;
                    d.MiscFlags = 0;
                    d.MipLevels = 1;
                    d.ArraySize = 1;
                    dev->CreateTexture2D(&d, nullptr, &last);
                }
                if (last) { ctx->CopyResource(last, tex); haveFrame = true; }
                tex->Release();
            }
            res->Release();
            dup->ReleaseFrame();
        } else if (hr != DXGI_ERROR_WAIT_TIMEOUT) return -1;
        if (!haveFrame || !last) return 0;
        int w = crop.right - crop.left, h = crop.bottom - crop.top;
        if (w <= 0 || h <= 0) return 0;
        if (!stage || stW != w || stH != h) {
            SafeRelease(stage);
            D3D11_TEXTURE2D_DESC d = {};
            d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1;
            d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            d.SampleDesc.Count = 1;
            d.Usage = D3D11_USAGE_STAGING;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(dev->CreateTexture2D(&d, nullptr, &stage))) return -1;
            stW = w; stH = h;
        }
        D3D11_BOX box = { (UINT)(crop.left - outRc.left), (UINT)(crop.top - outRc.top), 0, (UINT)(crop.right - outRc.left), (UINT)(crop.bottom - outRc.top), 1 };
        ctx->CopySubresourceRegion(stage, 0, 0, 0, 0, last, 0, &box);
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(ctx->Map(stage, 0, D3D11_MAP_READ, 0, &m))) return -1;
        dst.resize((size_t)w * h);
        for (int y = 0; y < h; ++y) memcpy(&dst[(size_t)y * w], (BYTE*)m.pData + (size_t)y * m.RowPitch, (size_t)w * 4);
        ctx->Unmap(stage, 0);
        dw = w; dh = h;
        return 1;
    }
};

// ---------------------------------------------------------------------
//  Fuente de captura y capturador
// ---------------------------------------------------------------------
enum { SRC_MONITOR = 0, SRC_WINDOW = 1, SRC_REGION = 2 };
struct Source {
    int kind = SRC_MONITOR;
    int monitor = 0;
    HWND wnd = nullptr;
    RECT region = {};
    bool printWindow = true;   // ventana aunque esté tapada
};

struct CursorCache { HCURSOR c = nullptr; POINT hot = {}; };

struct Capturer {
    Dupl dup;
    std::vector<uint32_t> buf;
    ULONGLONG dxgiRetryAt = 0;
    std::wstring method, lastErr;
    Dib tmp;
    CursorCache cc;
    HWND pwBroken = nullptr;   // ventana que PrintWindow devuelve en negro (Chromium, juegos...)
    int pwBlack = 0;

    static bool AllBlack(const Dib& d) {
        if (!d.px) return true;
        for (int y = 0; y < d.h; y += std::max(1, d.h / 24))
            for (int x = 0; x < d.w; x += std::max(1, d.w / 24))
                if (d.px[(size_t)y * d.w + x] & 0x00FFFFFF) return false;
        return true;
    }

    // Rectángulo a capturar ahora mismo (coordenadas de escritorio)
    static bool RectOf(const Source& s, RECT& r, bool& minimized) {
        minimized = false;
        if (s.kind == SRC_MONITOR) {
            auto mons = ListMonitors();
            if (mons.empty()) return false;
            r = mons[std::min<int>(s.monitor, (int)mons.size() - 1)].rc;
            return true;
        }
        if (s.kind == SRC_REGION) { r = s.region; return !IsRectEmpty(&r); }
        if (!s.wnd || !IsWindow(s.wnd)) return false;
        if (IsIconic(s.wnd)) { minimized = true; return true; }
        r = VisibleRect(s.wnd);
        return !IsRectEmpty(&r);
    }

    void DrawCursor(Dib& d, const RECT& r) {
        CURSORINFO ci = { sizeof(ci) };
        if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return;
        if (ci.hCursor != cc.c) {
            ICONINFO ii = {};
            if (!GetIconInfo(ci.hCursor, &ii)) return;
            cc.c = ci.hCursor;
            cc.hot = { (LONG)ii.xHotspot, (LONG)ii.yHotspot };
            if (ii.hbmMask) DeleteObject(ii.hbmMask);
            if (ii.hbmColor) DeleteObject(ii.hbmColor);
        }
        int x = ci.ptScreenPos.x - r.left - cc.hot.x, y = ci.ptScreenPos.y - r.top - cc.hot.y;
        if (x > d.w || y > d.h || x < -64 || y < -64) return;
        DrawIconEx(d.dc, x, y, ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
    }

    bool GrabRect(const RECT& r, Dib& d) {
        int w = r.right - r.left, h = r.bottom - r.top;
        if (!d.Make(w, h)) return false;
        HMONITOR hm = MonitorFromRect(&r, MONITOR_DEFAULTTONULL);
        MONITORINFO mi = { sizeof(mi) };
        bool inside = hm && GetMonitorInfoW(hm, &mi) && r.left >= mi.rcMonitor.left && r.top >= mi.rcMonitor.top && r.right <= mi.rcMonitor.right && r.bottom <= mi.rcMonitor.bottom;
        if (inside && GetTickCount64() >= dxgiRetryAt) {
            if (dup.mon != hm) {
                std::wstring err;
                if (!dup.Open(hm, err)) { lastErr = err; dxgiRetryAt = GetTickCount64() + 3000; }
            }
            if (dup.mon == hm) {
                int bw = 0, bh = 0;
                int g = dup.Grab(r, buf, bw, bh);
                if (g < 0) { dup.Close(); dxgiRetryAt = GetTickCount64() + 300; }
                else if (g > 0 && bw == w && bh == h) {
                    memcpy(d.px, buf.data(), (size_t)w * h * 4);
                    method = L"DXGI";
                    return true;
                } else if (g == 0 && dup.haveFrame == false) { /* aún sin imagen: GDI esta vez */ }
                else if (g == 0) return true;   // sin cambios, pero no debería pasar (Grab siempre copia)
            }
        }
        HDC s = GetDC(nullptr);
        BOOL ok = BitBlt(d.dc, 0, 0, w, h, s, r.left, r.top, SRCCOPY | CAPTUREBLT);
        ReleaseDC(nullptr, s);
        method = L"GDI";
        return ok != FALSE;
    }

    // Captura la fuente en d (tamaño = tamaño de la fuente). false si ya no existe.
    bool Grab(const Source& s, Dib& d, bool cursor, std::wstring& note) {
        RECT r;
        bool mini;
        note.clear();
        if (!RectOf(s, r, mini)) { note = s.kind == SRC_WINDOW ? L"la ventana ya no existe" : L"fuente no disponible"; return false; }
        if (mini) { note = L"ventana minimizada"; return d.w > 0; }
        if (s.wnd != pwBroken) pwBlack = 0;
        if (s.kind == SRC_WINDOW && s.printWindow && s.wnd != pwBroken) {
            RECT wr;
            GetWindowRect(s.wnd, &wr);
            int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
            if (ww <= 0 || wh <= 0 || !tmp.Make(ww, wh)) return false;
            tmp.Clear();
            if (PrintWindow(s.wnd, tmp.dc, 2 /*PW_RENDERFULLCONTENT*/)) {
                int ox = r.left - wr.left, oy = r.top - wr.top, w = r.right - r.left, h = r.bottom - r.top;
                ox = std::max(0, ox); oy = std::max(0, oy);
                w = std::min(w, ww - ox); h = std::min(h, wh - oy);
                if (w > 0 && h > 0 && AllBlack(tmp)) {
                    if (++pwBlack >= 3) pwBroken = s.wnd;   // esta ventana no se deja: se recorta de la pantalla
                } else if (w > 0 && h > 0 && d.Make(w, h)) {
                    pwBlack = 0;
                    BitBlt(d.dc, 0, 0, w, h, tmp.dc, ox, oy, SRCCOPY);
                    method = L"PrintWindow";
                    if (cursor) DrawCursor(d, r);
                    return true;
                }
            }
        }
        // limita la región al escritorio virtual
        RECT vs = { GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0 };
        vs.right = vs.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        vs.bottom = vs.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
        RECT c;
        if (!IntersectRect(&c, &r, &vs)) { note = L"fuera de la pantalla"; return d.w > 0; }
        if (!GrabRect(c, d)) return false;
        if (s.kind == SRC_WINDOW && s.printWindow && s.wnd == pwBroken) note = L"esta ventana no se deja capturar tapada: se recorta de la pantalla (déjala delante)";
        if (cursor) DrawCursor(d, c);
        return true;
    }
};

// Captura única de todo el escritorio virtual (para el selector de región)
static bool GrabVirtualScreen(Dib& d, RECT& vs) {
    vs.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    vs.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    vs.right = vs.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    vs.bottom = vs.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (!d.Make(vs.right - vs.left, vs.bottom - vs.top)) return false;
    HDC s = GetDC(nullptr);
    BOOL ok = BitBlt(d.dc, 0, 0, d.w, d.h, s, vs.left, vs.top, SRCCOPY | CAPTUREBLT);
    ReleaseDC(nullptr, s);
    return ok != FALSE;
}
