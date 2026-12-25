// =====================================================================
//  motor.h - El motor del grabador
//  - Un hilo captura sin parar (15 fps para la vista previa; los fps
//    elegidos mientras graba), compone cursor + marca de agua, escribe
//    el vídeo y prepara la vista previa.
//  - Otro hilo mezcla el audio (escritorio + micro) al ritmo del reloj.
// =====================================================================
#pragma once
#include "codificador.h"
#include "audio.h"
#include <gdiplus.h>
#include <mmsystem.h>
#include <condition_variable>

enum { WM_APP_PREVIEW = WM_APP + 40, WM_APP_SHOT, WM_APP_SAVED };

// ---------------------------------------------------------------------
//  Marca de agua: ojo + "Created by @tio.sistemas (TikTok)"
// ---------------------------------------------------------------------
static std::vector<uint32_t> g_eyePx;
static int g_eyeW = 0, g_eyeH = 0;
static void LoadEye() {
    if (g_eyeW) return;
    HICON ic = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 256, 256, 0);
    if (!ic) return;
    ICONINFO ii = {};
    if (GetIconInfo(ic, &ii) && ii.hbmColor) {
        BITMAP bm = {};
        GetObjectW(ii.hbmColor, sizeof(bm), &bm);
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = bm.bmWidth;
        bi.bmiHeader.biHeight = -bm.bmHeight;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        g_eyePx.resize((size_t)bm.bmWidth * bm.bmHeight);
        HDC dc = GetDC(nullptr);
        GetDIBits(dc, ii.hbmColor, 0, bm.bmHeight, g_eyePx.data(), &bi, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        bool alpha = false;
        for (auto p : g_eyePx) if (p >> 24) { alpha = true; break; }
        if (!alpha) for (auto& p : g_eyePx) p |= 0xFF000000;
        g_eyeW = bm.bmWidth;
        g_eyeH = bm.bmHeight;
    }
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    DestroyIcon(ic);
}

struct Watermark {
    Dib d;
    int forH = -1;
    void Build(int frameH) {
        if (frameH == forH && d.px) return;
        forH = frameH;
        LoadEye();
        using namespace Gdiplus;
        float H = std::max(26.0f, frameH * 0.045f);
        float pad = H * 0.22f, icon = H - pad * 1.2f, fs = H * 0.36f;
        FontFamily ff(L"Segoe UI");
        Font fR(&ff, fs, FontStyleRegular, UnitPixel), fB(&ff, fs, FontStyleBold, UnitPixel);
        const wchar_t* t1 = L"Created by ";
        const wchar_t* t2 = L"@tio.sistemas";
        const wchar_t* t3 = L" (TikTok)";
        Bitmap probe(1, 1, PixelFormat32bppPARGB);
        Graphics gm(&probe);
        StringFormat sf(StringFormat::GenericTypographic());
        sf.SetFormatFlags(sf.GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces);
        RectF b1, b2, b3;
        gm.MeasureString(t1, -1, &fR, PointF(0, 0), &sf, &b1);
        gm.MeasureString(t2, -1, &fB, PointF(0, 0), &sf, &b2);
        gm.MeasureString(t3, -1, &fR, PointF(0, 0), &sf, &b3);
        int W = (int)(pad + icon + pad * 0.8f + b1.Width + b2.Width + b3.Width + pad * 1.4f);
        int Hh = (int)H;
        if (!d.Make(W, Hh)) return;
        d.Clear(0);
        Bitmap bmp(W, Hh, W * 4, PixelFormat32bppPARGB, (BYTE*)d.px);
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        GraphicsPath path;
        float r = Hh * 0.5f;
        path.AddArc(0.0f, 0.0f, 2 * r, (REAL)Hh - 1, 90, 180);
        path.AddArc(W - 2 * r - 1, 0.0f, 2 * r, (REAL)Hh - 1, 270, 180);
        path.CloseFigure();
        SolidBrush bg(Color(160, 10, 12, 18));
        g.FillPath(&bg, &path);
        Pen border(Color(170, 190, 110, 255), std::max(1.0f, H * 0.04f));
        g.DrawPath(&border, &path);
        if (g_eyeW) {
            Bitmap eye(g_eyeW, g_eyeH, g_eyeW * 4, PixelFormat32bppARGB, (BYTE*)g_eyePx.data());
            g.DrawImage(&eye, RectF(pad, (Hh - icon) / 2, icon, icon));
        }
        float x = pad + icon + pad * 0.8f, y = (Hh - b1.Height) / 2;
        SolidBrush white(Color(240, 235, 238, 245)), accent(Color(255, 200, 130, 255));
        g.DrawString(t1, -1, &fR, PointF(x, y), &sf, &white);
        x += b1.Width;
        g.DrawString(t2, -1, &fB, PointF(x, y), &sf, &accent);
        x += b2.Width;
        g.DrawString(t3, -1, &fR, PointF(x, y), &sf, &white);
    }
    void Draw(Dib& f) {
        Build(f.h);
        if (!d.px || d.w > f.w || d.h > f.h) return;
        int m = std::max(8, f.h / 50);
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 235, AC_SRC_ALPHA };
        AlphaBlend(f.dc, f.w - d.w - m, f.h - d.h - m, d.w, d.h, d.dc, 0, 0, d.w, d.h, bf);
    }
};

// ---------------------------------------------------------------------
//  PNG y portapapeles
// ---------------------------------------------------------------------
static bool PngClsid(CLSID& id) {
    UINT n = 0, sz = 0;
    Gdiplus::GetImageEncodersSize(&n, &sz);
    if (!sz) return false;
    std::vector<BYTE> buf(sz);
    auto* enc = (Gdiplus::ImageCodecInfo*)buf.data();
    Gdiplus::GetImageEncoders(n, sz, enc);
    for (UINT i = 0; i < n; ++i) if (!wcscmp(enc[i].MimeType, L"image/png")) { id = enc[i].Clsid; return true; }
    return false;
}
static bool SavePng(const Dib& d, const std::wstring& path) {
    if (!d.px) return false;
    std::vector<uint32_t> copy(d.px, d.px + (size_t)d.w * d.h);
    for (auto& p : copy) p |= 0xFF000000;   // opaco
    Gdiplus::Bitmap b(d.w, d.h, d.w * 4, PixelFormat32bppARGB, (BYTE*)copy.data());
    CLSID id;
    return PngClsid(id) && b.Save(path.c_str(), &id, nullptr) == Gdiplus::Ok;
}
static bool CopyImageToClipboard(const Dib& d, HWND owner) {
    if (!d.px || !OpenClipboard(owner)) return false;
    EmptyClipboard();
    size_t bytes = sizeof(BITMAPINFOHEADER) + (size_t)d.w * d.h * 4;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (h) {
        BYTE* p = (BYTE*)GlobalLock(h);
        BITMAPINFOHEADER bh = {};
        bh.biSize = sizeof(bh);
        bh.biWidth = d.w;
        bh.biHeight = d.h;   // de abajo arriba, lo más compatible
        bh.biPlanes = 1;
        bh.biBitCount = 32;
        bh.biCompression = BI_RGB;
        memcpy(p, &bh, sizeof(bh));
        uint32_t* dst = (uint32_t*)(p + sizeof(bh));
        for (int y = 0; y < d.h; ++y) memcpy(dst + (size_t)(d.h - 1 - y) * d.w, d.px + (size_t)y * d.w, (size_t)d.w * 4);
        GlobalUnlock(h);
        ok = SetClipboardData(CF_DIB, h) != nullptr;
        if (!ok) GlobalFree(h);
    }
    CloseClipboard();
    return ok;
}

// Encaja src en dst manteniendo la proporción (bandas negras si hace falta)
static void FitInto(const Dib& src, Dib& dst, bool smooth) {
    if (src.w == dst.w && src.h == dst.h) { memcpy(dst.px, src.px, (size_t)src.w * src.h * 4); return; }
    double sc = std::min((double)dst.w / src.w, (double)dst.h / src.h);
    int w = std::max(1, (int)(src.w * sc + 0.5)), h = std::max(1, (int)(src.h * sc + 0.5));
    int x = (dst.w - w) / 2, y = (dst.h - h) / 2;
    if (w != dst.w || h != dst.h) dst.Clear();
    SetStretchBltMode(dst.dc, smooth ? HALFTONE : COLORONCOLOR);
    SetBrushOrgEx(dst.dc, 0, 0, nullptr);
    StretchBlt(dst.dc, x, y, w, h, src.dc, 0, 0, src.w, src.h, SRCCOPY);
}

// ---------------------------------------------------------------------
//  Grabador
// ---------------------------------------------------------------------
struct Settings {
    int fps = 30;
    int quality = 1;        // 0 normal, 1 alta, 2 muy alta
    int scalePct = 100;
    bool cursor = true;
    bool watermark = true;
};

static int KbpsFor(int w, int h, int fps, int quality) {
    double mp = w * (double)h / 1e6;
    double perMp = quality == 0 ? 4000 : quality == 1 ? 7000 : 12000;   // kbps por megapíxel a 30 fps
    double f = fps >= 50 ? 1.5 : fps >= 24 ? 1.0 : 0.7;
    return (int)std::min(80000.0, std::max(1500.0, mp * perMp * f));
}

struct Engine {
    // configuración (la cambia la ventana)
    std::mutex cfgMx;
    Source src;
    Settings set;
    // estado
    std::atomic<bool> quit{ false }, recording{ false }, paused{ false };
    std::atomic<bool> shotReq{ false };
    std::atomic<int> prevW{ 640 }, prevH{ 360 };
    HWND notify = nullptr;
    std::thread th, mixTh;
    Capturer cap;
    Encoder enc;
    Watermark wm;
    AudioSrc desk, mic;
    // reloj de la grabación
    LARGE_INTEGER qf = {}, t0 = {}, pauseAt = {};
    std::atomic<LONGLONG> pausedTicks{ 0 };
    // estadísticas
    std::atomic<int> frames{ 0 }, dropped{ 0 };
    std::atomic<double> realFps{ 0 };
    std::wstring method, note, outInfo, lastFile;
    std::mutex infoMx;
    int outW = 0, outH = 0, outFps = 30, outKbps = 0;
    // imágenes compartidas con la ventana
    std::mutex prevMx;
    Dib prev, shot;
    std::atomic<bool> prevPending{ false };
    int srcW = 0, srcH = 0;
    // vista previa en su propio hilo (el reescalado suave es lento)
    std::thread prevTh;
    std::mutex hoMx;
    std::condition_variable hoCv;
    Dib handoff;
    bool hoReady = false;
    // tiempos medios por paso (ms), para diagnóstico
    std::atomic<double> msGrab{ 0 }, msCompose{ 0 }, msEncode{ 0 }, msHandoff{ 0 };

    LONGLONG Now() { LARGE_INTEGER n; QueryPerformanceCounter(&n); return n.QuadPart; }
    // segundos grabados (sin contar las pausas)
    double Elapsed() {
        if (!recording) return 0;
        LONGLONG n = paused ? pauseAt.QuadPart : Now();
        return (double)(n - t0.QuadPart - pausedTicks) / qf.QuadPart;
    }

    void Start(HWND wnd) {
        notify = wnd;
        QueryPerformanceFrequency(&qf);
        desk.loopback = true;
        desk.Start();
        mic.Start();
        th = std::thread([this] { Loop(); });
        prevTh = std::thread([this] { PreviewLoop(); });
    }
    void Shutdown() {
        if (recording) StopRecording(nullptr);
        quit = true;
        if (th.joinable()) th.join();
        { std::lock_guard<std::mutex> lk(hoMx); hoReady = true; }
        hoCv.notify_all();
        if (prevTh.joinable()) prevTh.join();
        desk.Stop();
        mic.Stop();
    }

    // ---------------- hilo de captura ----------------
    void Loop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        timeBeginPeriod(1);
        Dib frame, out;
        LONGLONG nextTick = Now();
        LONGLONG nextIdx = 0;
        LONGLONG lastPrev = 0;
        int fpsCount = 0;
        LONGLONG fpsT = Now();
        while (!quit) {
            Source s;
            Settings st;
            { std::lock_guard<std::mutex> lk(cfgMx); s = src; st = set; }
            bool rec = recording && !paused;
            int fps = rec ? outFps : 15;
            LONGLONG period = qf.QuadPart / fps;
            LONGLONG now = Now();
            if (now < nextTick) {
                LONGLONG ms = (nextTick - now) * 1000 / qf.QuadPart;
                if (ms > 1) Sleep((DWORD)(ms - 1));
                while (Now() < nextTick) Sleep(0);
            }
            nextTick += period;
            if (Now() - nextTick > period * 4) nextTick = Now();   // nos quedamos atrás: no recuperar a lo loco

            std::wstring n;
            LONGLONG tA = Now();
            bool ok = cap.Grab(s, frame, st.cursor, n);
            LONGLONG tB = Now();
            {
                std::lock_guard<std::mutex> lk(infoMx);
                note = n;
                method = cap.method;
                srcW = frame.w;
                srcH = frame.h;
            }
            if (!frame.px) continue;

            // salida: tamaño fijo durante la grabación; si no, el de la fuente escalado
            int ow, oh;
            if (recording) { ow = outW; oh = outH; }
            else {
                ow = std::max(2, frame.w * st.scalePct / 100) & ~1;
                oh = std::max(2, frame.h * st.scalePct / 100) & ~1;
            }
            if (!out.Make(ow, oh)) continue;
            FitInto(frame, out, !rec || outFps <= 30);   // a 60 fps el escalado suave no da tiempo
            if (st.watermark) wm.Draw(out);
            LONGLONG tC = Now();
            auto avg = [&](std::atomic<double>& a, LONGLONG d) { a = a * 0.95 + (d * 1000.0 / qf.QuadPart) * 0.05; };
            avg(msGrab, tB - tA);
            avg(msCompose, tC - tB);

            if (rec && ok) {
                double el = Elapsed();
                LONGLONG idx = (LONGLONG)(el * outFps);
                if (idx >= nextIdx) {
                    if (idx > nextIdx) dropped += (int)(idx - nextIdx);
                    LONGLONG dur = 10000000LL / outFps;
                    LONGLONG tE = Now();
                    enc.WriteVideo(out, idx * 10000000LL / outFps, dur);
                    avg(msEncode, Now() - tE);
                    nextIdx = idx + 1;
                    ++frames;
                    ++fpsCount;
                }
            } else if (!recording) nextIdx = 0;

            LONGLONG t = Now();
            if (t - fpsT >= qf.QuadPart) { realFps = fpsCount * (double)qf.QuadPart / (t - fpsT); fpsCount = 0; fpsT = t; }

            if (shotReq.exchange(false)) {
                { std::lock_guard<std::mutex> lk(prevMx); shot.CopyFrom(out); }
                PostMessageW(notify, WM_APP_SHOT, 0, 0);
            }
            // vista previa: como mucho 24 por segundo
            if (t - lastPrev >= qf.QuadPart / 24) {
                lastPrev = t;
                LONGLONG tH = Now();
                {
                    std::unique_lock<std::mutex> lk(hoMx, std::try_to_lock);
                    if (lk.owns_lock() && !hoReady) { handoff.CopyFrom(out); hoReady = true; }
                }
                hoCv.notify_one();
                avg(msHandoff, Now() - tH);
            }
        }
        timeEndPeriod(1);
        CoUninitialize();
    }

    // ---------------- hilo de la vista previa ----------------
    void PreviewLoop() {
        Dib local;
        while (!quit) {
            {
                std::unique_lock<std::mutex> lk(hoMx);
                hoCv.wait(lk, [this] { return hoReady || quit; });
                if (quit) break;
                local.CopyFrom(handoff);
                hoReady = false;
            }
            int pw = prevW, ph = prevH;
            if (pw > 8 && ph > 8 && local.px) {
                Dib scaled;
                if (scaled.Make(pw, ph)) {
                    scaled.Clear(0xFF0B0D11);
                    FitInto(local, scaled, true);
                    std::lock_guard<std::mutex> lk(prevMx);
                    prev.CopyFrom(scaled);
                }
            }
            if (!prevPending.exchange(true)) PostMessageW(notify, WM_APP_PREVIEW, 0, 0);
        }
    }

    // ---------------- mezclador de audio ----------------
    void MixLoop() {
        std::vector<float> a(480 * 2), b(480 * 2);
        std::vector<int16_t> pcm(480 * 2);
        LONGLONG written = 0;   // fotogramas de audio escritos
        desk.Flush();
        mic.Flush();
        while (recording) {
            Sleep(5);
            if (paused) {   // durante la pausa se tira lo que llega
                desk.Pull(a.data(), 480);
                mic.Pull(b.data(), 480);
                continue;
            }
            LONGLONG due = (LONGLONG)(Elapsed() * 48000);
            while (written + 480 <= due && recording) {
                bool ud = desk.enabled, um = mic.enabled;
                if (ud) desk.Pull(a.data(), 480); else std::fill(a.begin(), a.end(), 0.0f);
                if (um) mic.Pull(b.data(), 480); else std::fill(b.begin(), b.end(), 0.0f);
                for (int i = 0; i < 960; ++i) {
                    float s = a[i] + b[i];
                    s = std::max(-1.0f, std::min(1.0f, s));
                    pcm[i] = (int16_t)lrintf(s * 32767.0f);
                }
                enc.WriteAudio(pcm.data(), 480, written * 10000000LL / 48000);
                written += 480;
            }
        }
    }

    // ---------------- grabar / pausar / parar ----------------
    bool StartRecording(const std::wstring& file, std::wstring& err) {
        if (recording) return false;
        Source s;
        Settings st;
        { std::lock_guard<std::mutex> lk(cfgMx); s = src; st = set; }
        RECT r;
        bool mini;
        if (!Capturer::RectOf(s, r, mini) || mini) { err = mini ? L"la ventana está minimizada" : L"elige una fuente válida"; return false; }
        int w = r.right - r.left, h = r.bottom - r.top;
        if (s.kind == SRC_WINDOW && s.printWindow) { std::lock_guard<std::mutex> lk(infoMx); if (srcW > 0) { w = srcW; h = srcH; } }
        w = w * st.scalePct / 100;
        h = h * st.scalePct / 100;
        double lim = std::min(1.0, std::min(4096.0 / w, 2304.0 / h));   // límite del H.264 nivel 5.1
        w = std::max(16, (int)(w * lim)) & ~1;
        h = std::max(16, (int)(h * lim)) & ~1;
        bool withAudio = desk.enabled || mic.enabled;
        int kbps = KbpsFor(w, h, st.fps, st.quality);
        if (!enc.Open(file, w, h, st.fps, kbps, withAudio, err)) return false;
        outW = w; outH = h; outFps = st.fps; outKbps = kbps;
        {
            std::lock_guard<std::mutex> lk(infoMx);
            lastFile = file;
            outInfo = Fmt(L"%d×%d · %d fps · %.1f Mbps · ", w, h, st.fps, kbps / 1000.0) + enc.codecName + (withAudio ? L" + AAC" : L"");
        }
        frames = 0;
        dropped = 0;
        pausedTicks = 0;
        paused = false;
        QueryPerformanceCounter(&t0);
        recording = true;
        if (withAudio) mixTh = std::thread([this] { MixLoop(); });
        return true;
    }
    void SetPaused(bool p) {
        if (!recording || p == paused) return;
        if (p) { QueryPerformanceCounter(&pauseAt); paused = true; }
        else { pausedTicks += Now() - pauseAt.QuadPart; paused = false; }
    }
    // Para y cierra el archivo en segundo plano; avisa con WM_APP_SAVED (lParam = std::wstring* ruta)
    void StopRecording(HWND wnd) {
        if (!recording) return;
        recording = false;
        paused = false;
        if (mixTh.joinable()) mixTh.join();
        std::wstring file;
        { std::lock_guard<std::mutex> lk(infoMx); file = lastFile; }
        if (wnd) {
            std::thread([this, wnd, file] {
                CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                bool ok = enc.Close();
                CoUninitialize();
                PostMessageW(wnd, WM_APP_SAVED, ok, (LPARAM) new std::wstring(file));
            }).detach();
        } else enc.Close();
    }
};
static Engine g_eng;
