// =====================================================================
//  camara.h - Webcam (Media Foundation) y seguimiento de la cara
//  El seguimiento es CamShift: aprende el color de tu cara al calibrar
//  y la sigue cuadro a cuadro (posición, tamaño e inclinación).
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "comun.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

struct CamDev { std::wstring name, link; };
static std::vector<CamDev> ListCameras() {
    std::vector<CamDev> v;
    IMFAttributes* a = nullptr;
    if (FAILED(MFCreateAttributes(&a, 1))) return v;
    a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devs = nullptr;
    UINT32 n = 0;
    if (SUCCEEDED(MFEnumDeviceSources(a, &devs, &n))) {
        for (UINT32 i = 0; i < n; ++i) {
            WCHAR* s = nullptr;
            UINT32 len = 0;
            CamDev d;
            if (SUCCEEDED(devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &s, &len))) { d.name = s; CoTaskMemFree(s); }
            if (SUCCEEDED(devs[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &s, &len))) { d.link = s; CoTaskMemFree(s); }
            v.push_back(d);
            devs[i]->Release();
        }
        CoTaskMemFree(devs);
    }
    a->Release();
    return v;
}

struct Frame { std::vector<uint8_t> px; int w = 0, h = 0; };   // BGRA, de arriba hacia abajo

struct Camera {
    std::wstring link, name, err;
    std::atomic<bool> stop{ false }, running{ false };
    std::atomic<int> frames{ 0 };
    std::mutex mx;
    Frame last;
    int lastId = 0;
    std::thread th;
    void Start(const std::wstring& lnk) { Stop(); link = lnk; stop = false; err.clear(); th = std::thread([this] { Run(); }); }
    void Stop() { stop = true; if (th.joinable()) th.join(); running = false; }
    bool Get(Frame& f, int& id) {
        std::lock_guard<std::mutex> l(mx);
        if (lastId == id || last.px.empty()) return false;
        f = last;
        id = lastId;
        return true;
    }
    void Run() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IMFAttributes* a = nullptr;
        IMFMediaSource* src = nullptr;
        IMFSourceReader* rd = nullptr;
        auto done = [&]() {
            if (rd) rd->Release();
            if (src) { src->Shutdown(); src->Release(); }
            if (a) a->Release();
            running = false;
            CoUninitialize();
        };
        MFCreateAttributes(&a, 2);
        a->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
        a->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link.c_str());
        if (FAILED(MFCreateDeviceSource(a, &src))) { err = L"No se pudo abrir la c\u00e1mara (\u00bfla usa otro programa o est\u00e1 bloqueada en Privacidad?)"; done(); return; }
        IMFAttributes* ra = nullptr;
        MFCreateAttributes(&ra, 1);
        ra->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        HRESULT hr = MFCreateSourceReaderFromMediaSource(src, ra, &rd);
        ra->Release();
        if (FAILED(hr)) { err = L"La c\u00e1mara no se pudo leer"; done(); return; }
        // el formato nativo más cercano a 640x480
        DWORD best = 0;
        double bestScore = 1e18;
        for (DWORD i = 0;; ++i) {
            IMFMediaType* t = nullptr;
            if (FAILED(rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, i, &t))) break;
            UINT32 w = 0, h = 0, fn = 0, fd = 1;
            MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &w, &h);
            MFGetAttributeRatio(t, MF_MT_FRAME_RATE, &fn, &fd);
            double fps = fd ? (double)fn / fd : 0;
            double sc = fabs((double)w * h - 640.0 * 480) / 1000 + (fps < 20 ? 500 : 0) + (fps > 31 ? 50 : 0);
            if (sc < bestScore) { bestScore = sc; best = i; }
            t->Release();
        }
        IMFMediaType* nt = nullptr;
        if (SUCCEEDED(rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, best, &nt))) { rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, nt); nt->Release(); }
        IMFMediaType* ot = nullptr;
        MFCreateMediaType(&ot);
        ot->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        ot->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, ot);
        ot->Release();
        if (FAILED(hr)) { err = L"La c\u00e1mara no da un formato compatible"; done(); return; }
        UINT32 W = 0, H = 0;
        IMFMediaType* ct = nullptr;
        if (SUCCEEDED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &ct))) { MFGetAttributeSize(ct, MF_MT_FRAME_SIZE, &W, &H); ct->Release(); }
        if (!W || !H) { err = L"Tama\u00f1o de video desconocido"; done(); return; }
        running = true;
        Frame f;
        f.w = W; f.h = H;
        f.px.resize((size_t)W * H * 4);
        while (!stop) {
            DWORD fl = 0;
            IMFSample* s = nullptr;
            hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &fl, nullptr, &s);
            if (FAILED(hr) || (fl & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) { err = L"La c\u00e1mara se desconect\u00f3"; if (s) s->Release(); break; }
            if (!s) continue;
            IMFMediaBuffer* b = nullptr;
            if (SUCCEEDED(s->GetBufferByIndex(0, &b))) {
                IMF2DBuffer* b2 = nullptr;
                BYTE* p = nullptr;
                LONG pitch = 0;
                bool ok = false;
                if (SUCCEEDED(b->QueryInterface(IID_PPV_ARGS(&b2))) && SUCCEEDED(b2->Lock2D(&p, &pitch))) {
                    for (UINT32 y = 0; y < H; ++y) memcpy(&f.px[(size_t)y * W * 4], p + (LONG_PTR)y * pitch, (size_t)W * 4);
                    b2->Unlock2D();
                    ok = true;
                } else {
                    DWORD len = 0;
                    if (SUCCEEDED(b->Lock(&p, nullptr, &len))) {
                        if (len >= (DWORD)W * H * 4) for (UINT32 y = 0; y < H; ++y) memcpy(&f.px[(size_t)y * W * 4], p + (size_t)(H - 1 - y) * W * 4, (size_t)W * 4);
                        b->Unlock();
                        ok = true;
                    }
                }
                if (b2) b2->Release();
                b->Release();
                if (ok) {
                    for (size_t i = 3; i < f.px.size(); i += 4) f.px[i] = 255;
                    std::lock_guard<std::mutex> l(mx);
                    last = f;
                    ++lastId;
                    ++frames;
                }
            }
            s->Release();
        }
        done();
    }
};

// ---------------------------------------------------------------------
//  Seguimiento de la cara (CamShift sobre tono y saturación)
// ---------------------------------------------------------------------
struct FaceTracker {
    static const int HB = 30, SB = 8;
    float hist[HB][SB] = {};
    bool calibrated = false, found = false;
    int sw = 0, sh = 0, step = 1;
    std::vector<uint8_t> bin, prob;     // índice de bin por píxel (255 = sin color), probabilidad
    float wx = 0, wy = 0, ww = 0, wh = 0; // ventana de búsqueda (en píxeles reducidos)
    // salida suavizada (0..1 del cuadro)
    float cx = 0.5f, cy = 0.5f, size = 0.3f, roll = 0;
    float calSize = 0.3f, calX = 0.5f, calY = 0.5f;
    int lostFrames = 0;

    void Bins(const Frame& f, bool mirror) {
        step = std::max(1, f.w / 160);
        sw = f.w / step; sh = f.h / step;
        bin.assign((size_t)sw * sh, 255);
        for (int y = 0; y < sh; ++y)
            for (int x = 0; x < sw; ++x) {
                int sx = mirror ? (sw - 1 - x) : x;
                const uint8_t* p = &f.px[((size_t)(y * step) * f.w + sx * step) * 4];
                int b = p[0], g = p[1], r = p[2];
                int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b)), d = mx - mn;
                if (mx < 45 || d < 18) continue;
                int s = d * 255 / mx;
                int hue;
                if (mx == r) hue = 60 * (g - b) / d;
                else if (mx == g) hue = 120 + 60 * (b - r) / d;
                else hue = 240 + 60 * (r - g) / d;
                if (hue < 0) hue += 360;
                bin[(size_t)y * sw + x] = (uint8_t)((hue * HB / 360) * SB + std::min(SB - 1, s * SB / 256));
            }
    }
    // Aprende el color de la caja central (donde debe estar la cara)
    void Calibrate(const Frame& f, bool mirror) {
        Bins(f, mirror);
        float face[HB * SB] = {}, all[HB * SB] = {};
        int x0 = sw * 37 / 100, x1 = sw * 63 / 100, y0 = sh * 28 / 100, y1 = sh * 66 / 100;
        for (int y = 0; y < sh; ++y)
            for (int x = 0; x < sw; ++x) {
                uint8_t k = bin[(size_t)y * sw + x];
                if (k == 255) continue;
                all[k] += 1;
                if (x >= x0 && x < x1 && y >= y0 && y < y1) face[k] += 1;
            }
        float mx = 0;
        for (int k = 0; k < HB * SB; ++k) {
            float r = all[k] > 0 ? face[k] / all[k] : 0;   // histograma de razón: quita colores del fondo
            if (face[k] < 3) r = 0;
            ((float*)hist)[k] = r;
            mx = std::max(mx, r);
        }
        if (mx > 0) for (int k = 0; k < HB * SB; ++k) ((float*)hist)[k] /= mx;
        wx = (float)x0; wy = (float)y0; ww = (float)(x1 - x0); wh = (float)(y1 - y0);
        calibrated = true;
        found = true;
        cx = calX = 0.5f; cy = calY = (y0 + y1) / 2.0f / sh; size = calSize = ww / sw; roll = 0;
        lostFrames = 0;
    }
    void Update(const Frame& f, bool mirror) {
        if (!calibrated) return;
        Bins(f, mirror);
        prob.assign(bin.size(), 0);
        for (size_t i = 0; i < bin.size(); ++i)
            if (bin[i] != 255) { float h = ((float*)hist)[bin[i]]; prob[i] = h < 0.15f ? 0 : (uint8_t)(h * 255); }
        if (lostFrames > 8) { wx = 0; wy = 0; ww = (float)sw; wh = (float)sh; }   // perdido: buscar en todo
        double m00 = 0, m10 = 0, m01 = 0;
        for (int it = 0; it < 10; ++it) {
            int x0 = std::max(0, (int)wx), y0 = std::max(0, (int)wy), x1 = std::min(sw, (int)(wx + ww)), y1 = std::min(sh, (int)(wy + wh));
            m00 = m10 = m01 = 0;
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x) { double p = prob[(size_t)y * sw + x]; m00 += p; m10 += p * x; m01 += p * y; }
            if (m00 < 1) break;
            float ncx = (float)(m10 / m00), ncy = (float)(m01 / m00);
            float dx = ncx - (wx + ww / 2), dy = ncy - (wy + wh / 2);
            wx += dx; wy += dy;
            if (fabsf(dx) < 0.5f && fabsf(dy) < 0.5f) break;
        }
        double minMass = 255.0 * sw * sh * 0.008;
        if (m00 < minMass) { found = false; ++lostFrames; return; }
        // tamaño y orientación con los momentos en una ventana un poco más grande
        float ex = ww * 0.25f, ey = wh * 0.25f;
        int x0 = std::max(0, (int)(wx - ex)), y0 = std::max(0, (int)(wy - ey)), x1 = std::min(sw, (int)(wx + ww + ex)), y1 = std::min(sh, (int)(wy + wh + ey));
        double M00 = 0, M10 = 0, M01 = 0, M20 = 0, M02 = 0, M11 = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                double p = prob[(size_t)y * sw + x];
                if (!p) continue;
                M00 += p; M10 += p * x; M01 += p * y; M20 += p * x * x; M02 += p * y * y; M11 += p * x * y;
            }
        if (M00 < minMass) { found = false; ++lostFrames; return; }
        double mx = M10 / M00, my = M01 / M00;
        double a = M20 / M00 - mx * mx, b = M11 / M00 - mx * my, c = M02 / M00 - my * my;
        double theta = 0.5 * atan2(2 * b, a - c);                 // eje mayor respecto a la horizontal
        double r = atan2(sin(theta - 3.14159265 / 2), cos(theta - 3.14159265 / 2));   // respecto a la vertical
        if (r > 1.5708) r -= 3.14159265; else if (r < -1.5708) r += 3.14159265;
        double l1 = (a + c) / 2 + sqrt(b * b + (a - c) * (a - c) / 4), l2 = (a + c) / 2 - sqrt(b * b + (a - c) * (a - c) / 4);
        double fw = 2 * sqrt(std::max(1.0, l2)) * 1.9, fh = 2 * sqrt(std::max(1.0, l1)) * 1.9;
        fw = std::max(8.0, std::min((double)sw, fw));
        fh = std::max(10.0, std::min((double)sh, std::max(fh, fw * 1.1)));
        ww = (float)fw; wh = (float)fh;
        wx = (float)(mx - fw / 2); wy = (float)(my - fh / 2);
        found = true;
        lostFrames = 0;
        float k = 0.35f;
        cx += ((float)(mx / sw) - cx) * k;
        cy += ((float)(my / sh) - cy) * k;
        size += ((float)(fw / sw) - size) * 0.2f;
        float rr = (float)std::max(-0.6, std::min(0.6, r));
        roll += (rr - roll) * 0.25f;
    }
};
