// =====================================================================
//  base.h - Imágenes en memoria (Dib), escalado, fundidos, marca de agua
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "comun.h"
#include <thread>
#include <mutex>
#include <functional>
#include <gdiplus.h>

// Imagen BGRA de arriba abajo con su DC (se puede pintar con GDI encima)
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
    void CopyFrom(const Dib& o) { if (o.px && Make(o.w, o.h)) memcpy(px, o.px, (size_t)w * h * 4); }
};

// Reparte filas entre varios núcleos (solo si la imagen es grande)
static void ParallelRows(int y0, int y1, size_t work, const std::function<void(int, int)>& fn) {
    static const int n = std::max(1, std::min(6, (int)std::thread::hardware_concurrency()));
    int rows = y1 - y0;
    if (n <= 1 || work < 300000 || rows < 16) { fn(y0, y1); return; }
    std::vector<std::thread> ts;
    int band = (rows + n - 1) / n;
    for (int i = 1; i < n; ++i) {
        int a = y0 + i * band, b = std::min(y1, a + band);
        if (a < b) ts.emplace_back(fn, a, b);
    }
    fn(y0, std::min(y1, y0 + band));
    for (auto& t : ts) t.join();
}

// Dibuja el rectángulo (sx,sy,sw,sh) de src escalado (bilineal) en (dx,dy,dw,dh) de dst.
// alpha 0..256: 256 = opaco
static void DrawScaled(const Dib& src, double sx, double sy, double sw, double sh, Dib& dst, double dx, double dy, double dw, double dh, int alpha = 256) {
    if (!src.px || !dst.px || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0 || alpha <= 0) return;
    int x0 = std::max(0, (int)floor(dx)), x1 = std::min(dst.w, (int)ceil(dx + dw));
    int y0 = std::max(0, (int)floor(dy)), y1 = std::min(dst.h, (int)ceil(dy + dh));
    if (x0 >= x1 || y0 >= y1) return;
    std::vector<int> xi(x1 - x0), xf(x1 - x0);
    for (int x = x0; x < x1; ++x) {
        double u = sx + ((x + 0.5 - dx) / dw) * sw - 0.5;
        u = std::max(0.0, std::min((double)src.w - 1.001, u));
        int i = (int)u;
        xi[x - x0] = i;
        xf[x - x0] = src.w > 1 ? (int)((u - i) * 256) : 0;
    }
    int lastX = src.w - 1;
    ParallelRows(y0, y1, (size_t)(x1 - x0) * (y1 - y0), [&](int ya, int yb) {
        for (int y = ya; y < yb; ++y) {
            double v = sy + ((y + 0.5 - dy) / dh) * sh - 0.5;
            v = std::max(0.0, std::min((double)src.h - 1.001, v));
            int j = (int)v, fy = src.h > 1 ? (int)((v - j) * 256) : 0;
            const uint32_t* r0 = src.px + (size_t)j * src.w;
            const uint32_t* r1 = src.px + (size_t)std::min(j + 1, src.h - 1) * src.w;
            uint32_t* o = dst.px + (size_t)y * dst.w;
            for (int x = x0; x < x1; ++x) {
                int i = xi[x - x0], fx = xf[x - x0], i2 = std::min(i + 1, lastX);
                uint32_t a = r0[i], b = r0[i2], c = r1[i], d = r1[i2];
                int w00 = (256 - fx) * (256 - fy), w01 = fx * (256 - fy), w10 = (256 - fx) * fy, w11 = fx * fy;
                int R = (((a >> 16) & 255) * w00 + ((b >> 16) & 255) * w01 + ((c >> 16) & 255) * w10 + ((d >> 16) & 255) * w11) >> 16;
                int G = (((a >> 8) & 255) * w00 + ((b >> 8) & 255) * w01 + ((c >> 8) & 255) * w10 + ((d >> 8) & 255) * w11) >> 16;
                int B = ((a & 255) * w00 + (b & 255) * w01 + (c & 255) * w10 + (d & 255) * w11) >> 16;
                if (alpha < 256) {
                    uint32_t q = o[x];
                    R = (R * alpha + (int)((q >> 16) & 255) * (256 - alpha)) >> 8;
                    G = (G * alpha + (int)((q >> 8) & 255) * (256 - alpha)) >> 8;
                    B = (B * alpha + (int)(q & 255) * (256 - alpha)) >> 8;
                }
                o[x] = 0xFF000000 | (R << 16) | (G << 8) | B;
            }
        }
    });
}

// Reducción por promedio de áreas (para miniaturas y el fondo desenfocado)
static void AreaDownscale(const Dib& src, Dib& dst, int W, int H) {
    if (!src.px || !dst.Make(W, H)) return;
    for (int y = 0; y < H; ++y) {
        int sy0 = y * src.h / H, sy1 = std::max(sy0 + 1, (y + 1) * src.h / H);
        for (int x = 0; x < W; ++x) {
            int sx0 = x * src.w / W, sx1 = std::max(sx0 + 1, (x + 1) * src.w / W);
            unsigned r = 0, g = 0, b = 0, n = 0;
            int stepY = std::max(1, (sy1 - sy0) / 8), stepX = std::max(1, (sx1 - sx0) / 8);
            for (int yy = sy0; yy < sy1; yy += stepY)
                for (int xx = sx0; xx < sx1; xx += stepX) {
                    uint32_t p = src.px[(size_t)yy * src.w + xx];
                    r += (p >> 16) & 255; g += (p >> 8) & 255; b += p & 255; ++n;
                }
            dst.px[(size_t)y * W + x] = 0xFF000000 | ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
    }
}

// Encaja (fit) o cubre (fill) un rectángulo de w×h en W×H, con zoom y desplazamiento
struct RectD { double x, y, w, h; };
static RectD PlaceRect(int w, int h, int W, int H, bool fill, double zoom = 1, double ox = 0, double oy = 0) {
    double sc = fill ? std::max((double)W / w, (double)H / h) : std::min((double)W / w, (double)H / h);
    sc *= zoom;
    double dw = w * sc, dh = h * sc;
    return { (W - dw) / 2 + ox * W, (H - dh) / 2 + oy * H, dw, dh };
}

// Fondo desenfocado: la imagen cubriendo todo, muy borrosa y algo oscura
static void DrawBlurCover(const Dib& src, Dib& dst) {
    if (!src.px) return;
    Dib small, small2;
    int sw = 64, sh = std::max(1, sw * src.h / std::max(1, src.w));
    AreaDownscale(src, small, sw, sh);
    AreaDownscale(small, small2, std::max(2, sw / 2), std::max(2, sh / 2));
    RectD r = PlaceRect(small2.w, small2.h, dst.w, dst.h, true, 1.08);
    DrawScaled(small2, 0, 0, small2.w, small2.h, dst, r.x, r.y, r.w, r.h);
    for (size_t i = 0, n = (size_t)dst.w * dst.h; i < n; ++i) {
        uint32_t p = dst.px[i];
        dst.px[i] = 0xFF000000 | ((((p >> 16) & 255) * 205 >> 8) << 16) | ((((p >> 8) & 255) * 205 >> 8) << 8) | ((p & 255) * 205 >> 8);
    }
}

// out = a*(1-t) + b*t   (t 0..1)
static void BlendInto(Dib& out, const Dib& a, const Dib& b, double t) {
    int k = std::max(0, std::min(256, (int)(t * 256)));
    size_t n = (size_t)out.w * out.h;
    for (size_t i = 0; i < n; ++i) {
        uint32_t p = a.px[i], q = b.px[i];
        int R = (((p >> 16) & 255) * (256 - k) + ((q >> 16) & 255) * k) >> 8;
        int G = (((p >> 8) & 255) * (256 - k) + ((q >> 8) & 255) * k) >> 8;
        int B = ((p & 255) * (256 - k) + (q & 255) * k) >> 8;
        out.px[i] = 0xFF000000 | (R << 16) | (G << 8) | B;
    }
}
static void Dim(Dib& d, double f) {
    int k = std::max(0, std::min(256, (int)(f * 256)));
    for (size_t i = 0, n = (size_t)d.w * d.h; i < n; ++i) {
        uint32_t p = d.px[i];
        d.px[i] = 0xFF000000 | ((((p >> 16) & 255) * k >> 8) << 16) | ((((p >> 8) & 255) * k >> 8) << 8) | ((p & 255) * k >> 8);
    }
}

// Gira 90/180/270 grados (vídeos de móvil grabados en vertical)
static void Rotate(const Dib& src, Dib& dst, int deg) {
    deg = ((deg % 360) + 360) % 360;
    if (deg == 0) { dst.CopyFrom(src); return; }
    int W = deg == 180 ? src.w : src.h, H = deg == 180 ? src.h : src.w;
    if (!dst.Make(W, H)) return;
    for (int y = 0; y < src.h; ++y)
        for (int x = 0; x < src.w; ++x) {
            uint32_t p = src.px[(size_t)y * src.w + x];
            int nx, ny;
            if (deg == 90) { nx = src.h - 1 - y; ny = x; }
            else if (deg == 180) { nx = src.w - 1 - x; ny = src.h - 1 - y; }
            else { nx = y; ny = src.w - 1 - x; }
            dst.px[(size_t)ny * W + nx] = p;
        }
}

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
    int forH = -1, forW = -1;
    void Build(int frameW, int frameH) {
        if (frameH == forH && frameW == forW && d.px) return;
        forH = frameH;
        forW = frameW;
        LoadEye();
        using namespace Gdiplus;
        float H = std::max(18.0f, std::min(frameH, frameW * 16 / 9) * 0.045f);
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
        Build(f.w, f.h);
        if (!d.px || d.w > f.w || d.h > f.h) return;
        int m = std::max(6, std::min(f.w, f.h) / 40);
        BLENDFUNCTION bf = { AC_SRC_OVER, 0, 235, AC_SRC_ALPHA };
        AlphaBlend(f.dc, f.w - d.w - m, f.h - d.h - m, d.w, d.h, d.dc, 0, 0, d.w, d.h, bf);
    }
};

// ---------------------------------------------------------------------
//  PNG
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
    for (auto& p : copy) p |= 0xFF000000;
    Gdiplus::Bitmap b(d.w, d.h, d.w * 4, PixelFormat32bppARGB, (BYTE*)copy.data());
    CLSID id;
    return PngClsid(id) && b.Save(path.c_str(), &id, nullptr) == Gdiplus::Ok;
}

static int KbpsFor(int w, int h, int fps, int quality) {
    double mp = w * (double)h / 1e6;
    double perMp = quality == 0 ? 4000 : quality == 1 ? 7000 : 12000;
    double f = fps >= 50 ? 1.5 : fps >= 24 ? 1.0 : 0.7;
    return (int)std::min(80000.0, std::max(1500.0, mp * perMp * f));
}

static std::wstring FmtTC(double s, bool tenths = true) {
    if (s < 0) s = 0;
    int m = (int)(s / 60);
    double sec = s - m * 60;
    return tenths ? Fmt(L"%02d:%04.1f", m, sec) : Fmt(L"%02d:%02d", m, (int)sec);
}
