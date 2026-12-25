// =====================================================================
//  imagen.h - Motor del Editor de imágenes
//  Capas (con transparencia, opacidad y modos de mezcla), composición,
//  ajustes de color, desenfoque, pixelado, relleno / quitar fondo,
//  textos, formas, abrir / guardar / portapapeles.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "base.h"
#include <wincodec.h>

using Px = std::vector<uint32_t>;          // ARGB "recto" (0xAARRGGBB), como GDI+ PixelFormat32bppARGB
using PxP = std::shared_ptr<Px>;

enum { LK_IMAGE, LK_TEXT };
enum { BM_NORMAL, BM_MULTIPLY, BM_SCREEN, BM_OVERLAY, BM_DARKEN, BM_LIGHTEN, BM_COUNT };
static const wchar_t* kBlendNames[BM_COUNT] = { L"Normal", L"Multiplicar", L"Trama (aclarar)", L"Superponer", L"Oscurecer", L"Aclarar" };
static const wchar_t* kFonts[] = { L"Segoe UI", L"Impact", L"Arial Black", L"Comic Sans MS", L"Georgia", L"Consolas", L"Segoe Script", L"Times New Roman", L"Bahnschrift", L"Courier New" };
static const int kFontCount = 10;

struct TextProps {
    std::wstring text = L"Tu texto";
    int font = 1;
    float size = 90;            // píxeles
    COLORREF color = RGB(255, 255, 255);
    bool bold = true, outline = true, shadow = true, box = false;
    int align = 1;              // 0 izq, 1 centro, 2 der
};

struct Layer {
    std::wstring name;
    int kind = LK_IMAGE;
    PxP px;
    int w = 0, h = 0, x = 0, y = 0;
    float opacity = 1;
    bool visible = true;
    int blend = BM_NORMAL;
    TextProps tp;
};
struct Doc {
    int W = 0, H = 0;
    std::vector<Layer> layers;
    int cur = -1;
    bool hasSel = false;
    RECT sel = {};
};

static void Detach(Layer& l) { if (l.px && l.px.use_count() > 1) l.px = std::make_shared<Px>(*l.px); }
static Layer NewLayer(const std::wstring& name, int w, int h, uint32_t fill = 0) {
    Layer l;
    l.name = name;
    l.w = w;
    l.h = h;
    l.px = std::make_shared<Px>((size_t)w * h, fill);
    return l;
}
static inline int A_(uint32_t p) { return p >> 24; }
static inline int R_(uint32_t p) { return (p >> 16) & 255; }
static inline int G_(uint32_t p) { return (p >> 8) & 255; }
static inline int B_(uint32_t p) { return p & 255; }
static inline uint32_t ARGB(int a, int r, int g, int b) { return ((uint32_t)a << 24) | (r << 16) | (g << 8) | b; }
static inline int Clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static uint32_t FromColorRef(COLORREF c, int a = 255) { return ARGB(a, GetRValue(c), GetGValue(c), GetBValue(c)); }

// ---------------------------------------------------------------------
//  Composición
// ---------------------------------------------------------------------
static inline int BlendCh(int s, int d, int mode) {
    switch (mode) {
    case BM_MULTIPLY: return s * d / 255;
    case BM_SCREEN: return 255 - (255 - s) * (255 - d) / 255;
    case BM_OVERLAY: return d < 128 ? 2 * s * d / 255 : 255 - 2 * (255 - s) * (255 - d) / 255;
    case BM_DARKEN: return std::min(s, d);
    case BM_LIGHTEN: return std::max(s, d);
    }
    return s;
}
// s encima de d (alfa recto). op 0..256 = opacidad de la capa
static inline uint32_t Over(uint32_t d, uint32_t s, int op, int mode) {
    int sa = A_(s) * op >> 8;
    if (sa <= 0) return d;
    int da = A_(d);
    int sr = R_(s), sg = G_(s), sb = B_(s);
    if (mode != BM_NORMAL && da > 0) {
        int dr = R_(d), dg = G_(d), db = B_(d);
        sr = (sr * (255 - da) + BlendCh(sr, dr, mode) * da) / 255;
        sg = (sg * (255 - da) + BlendCh(sg, dg, mode) * da) / 255;
        sb = (sb * (255 - da) + BlendCh(sb, db, mode) * da) / 255;
    }
    if (sa >= 255 || da == 0) return sa >= 255 ? ARGB(255, sr, sg, sb) : ARGB(sa, sr, sg, sb);
    int k = da * (255 - sa) / 255;
    int oa = sa + k;
    return ARGB(oa, (sr * sa + R_(d) * k) / oa, (sg * sa + G_(d) * k) / oa, (sb * sa + B_(d) * k) / oa);
}
// Junta todas las capas visibles en out (W×H) dentro del rectángulo r
static void Composite(const Doc& d, RECT r, Px& out) {
    if ((int)out.size() != d.W * d.H) out.assign((size_t)d.W * d.H, 0);
    r.left = std::max(0L, r.left); r.top = std::max(0L, r.top);
    r.right = std::min((LONG)d.W, r.right); r.bottom = std::min((LONG)d.H, r.bottom);
    if (r.left >= r.right || r.top >= r.bottom) return;
    ParallelRows(r.top, r.bottom, (size_t)(r.right - r.left) * (r.bottom - r.top) * std::max<size_t>(1, d.layers.size()), [&](int ya, int yb) {
        for (int y = ya; y < yb; ++y) std::fill(out.begin() + (size_t)y * d.W + r.left, out.begin() + (size_t)y * d.W + r.right, 0u);
        for (const Layer& L : d.layers) {
            if (!L.visible || !L.px || L.opacity <= 0) continue;
            int op = (int)(L.opacity * 256 + 0.5);
            int x0 = std::max((int)r.left, L.x), x1 = std::min((int)r.right, L.x + L.w);
            int y0 = std::max(ya, L.y), y1 = std::min(yb, L.y + L.h);
            for (int y = y0; y < y1; ++y) {
                const uint32_t* s = L.px->data() + (size_t)(y - L.y) * L.w - L.x;
                uint32_t* o = out.data() + (size_t)y * d.W;
                for (int x = x0; x < x1; ++x) if (s[x] >> 24) o[x] = Over(o[x], s[x], op, L.blend);
            }
        }
    });
}
// La composición encima de un damero (para ver la transparencia) en un Dib
static void ToDisplay(const Px& comp, int W, int H, RECT r, int cell, Dib& disp) {
    if (!disp.Make(W, H)) return;
    r.left = std::max(0L, r.left); r.top = std::max(0L, r.top);
    r.right = std::min((LONG)W, r.right); r.bottom = std::min((LONG)H, r.bottom);
    cell = std::max(1, cell);
    ParallelRows(r.top, r.bottom, (size_t)(r.right - r.left) * (r.bottom - r.top), [&](int ya, int yb) {
        for (int y = ya; y < yb; ++y) {
            const uint32_t* c = comp.data() + (size_t)y * W;
            uint32_t* o = disp.px + (size_t)y * W;
            for (int x = r.left; x < r.right; ++x) {
                uint32_t p = c[x];
                int a = A_(p);
                int bg = (((x / cell) + (y / cell)) & 1) ? 86 : 62;
                if (a == 255) o[x] = p;
                else o[x] = ARGB(255, (R_(p) * a + bg * (255 - a)) / 255, (G_(p) * a + bg * (255 - a)) / 255, (B_(p) * a + (bg + 6) * (255 - a)) / 255);
            }
        }
    });
}

// ---------------------------------------------------------------------
//  Desenfoque, nitidez, pixelado (sobre una región de un búfer)
// ---------------------------------------------------------------------
static void BoxBlur(Px& p, int w, int h, RECT r, int rad) {
    r.left = std::max(0L, r.left); r.top = std::max(0L, r.top);
    r.right = std::min((LONG)w, r.right); r.bottom = std::min((LONG)h, r.bottom);
    int rw = r.right - r.left, rh = r.bottom - r.top;
    if (rw <= 0 || rh <= 0 || rad < 1) return;
    // premultiplicado en flotantes no: enteros por canal
    std::vector<int> buf((size_t)rw * rh * 4), tmp((size_t)rw * rh * 4);
    for (int y = 0; y < rh; ++y)
        for (int x = 0; x < rw; ++x) {
            uint32_t q = p[(size_t)(y + r.top) * w + x + r.left];
            int a = A_(q);
            int* o = &buf[((size_t)y * rw + x) * 4];
            o[0] = a; o[1] = R_(q) * a; o[2] = G_(q) * a; o[3] = B_(q) * a;
        }
    for (int pass = 0; pass < 3; ++pass) {
        // horizontal
        ParallelRows(0, rh, (size_t)rw * rh, [&](int ya, int yb) {
            for (int y = ya; y < yb; ++y) {
                const int* row = &buf[(size_t)y * rw * 4];
                int* out = &tmp[(size_t)y * rw * 4];
                long long s[4] = { 0, 0, 0, 0 };
                int n = 0;
                for (int x = -rad; x <= rad; ++x) { int xx = std::max(0, std::min(rw - 1, x)); for (int c = 0; c < 4; ++c) s[c] += row[xx * 4 + c]; ++n; }
                for (int x = 0; x < rw; ++x) {
                    for (int c = 0; c < 4; ++c) out[x * 4 + c] = (int)(s[c] / n);
                    int xo = std::max(0, std::min(rw - 1, x - rad)), xi = std::max(0, std::min(rw - 1, x + rad + 1));
                    for (int c = 0; c < 4; ++c) s[c] += row[xi * 4 + c] - row[xo * 4 + c];
                }
            }
        });
        // vertical
        ParallelRows(0, rw, (size_t)rw * rh, [&](int xa, int xb) {
            for (int x = xa; x < xb; ++x) {
                long long s[4] = { 0, 0, 0, 0 };
                int n = 0;
                for (int y = -rad; y <= rad; ++y) { int yy = std::max(0, std::min(rh - 1, y)); for (int c = 0; c < 4; ++c) s[c] += tmp[((size_t)yy * rw + x) * 4 + c]; ++n; }
                for (int y = 0; y < rh; ++y) {
                    for (int c = 0; c < 4; ++c) buf[((size_t)y * rw + x) * 4 + c] = (int)(s[c] / n);
                    int yo = std::max(0, std::min(rh - 1, y - rad)), yi = std::max(0, std::min(rh - 1, y + rad + 1));
                    for (int c = 0; c < 4; ++c) s[c] += tmp[((size_t)yi * rw + x) * 4 + c] - tmp[((size_t)yo * rw + x) * 4 + c];
                }
            }
        });
    }
    for (int y = 0; y < rh; ++y)
        for (int x = 0; x < rw; ++x) {
            const int* q = &buf[((size_t)y * rw + x) * 4];
            int a = q[0];
            p[(size_t)(y + r.top) * w + x + r.left] = a ? ARGB(a, Clamp255(q[1] / a), Clamp255(q[2] / a), Clamp255(q[3] / a)) : 0;
        }
}
static void Pixelate(Px& p, int w, int h, RECT r, int block) {
    r.left = std::max(0L, r.left); r.top = std::max(0L, r.top);
    r.right = std::min((LONG)w, r.right); r.bottom = std::min((LONG)h, r.bottom);
    block = std::max(2, block);
    for (int by = r.top; by < r.bottom; by += block)
        for (int bx = r.left; bx < r.right; bx += block) {
            int ex = std::min((int)r.right, bx + block), ey = std::min((int)r.bottom, by + block);
            long long sa = 0, sr = 0, sg = 0, sb = 0, n = 0;
            for (int y = by; y < ey; ++y)
                for (int x = bx; x < ex; ++x) { uint32_t q = p[(size_t)y * w + x]; int a = A_(q); sa += a; sr += R_(q) * a; sg += G_(q) * a; sb += B_(q) * a; ++n; }
            uint32_t c = sa ? ARGB((int)(sa / n), (int)(sr / sa), (int)(sg / sa), (int)(sb / sa)) : 0;
            for (int y = by; y < ey; ++y) std::fill(p.begin() + (size_t)y * w + bx, p.begin() + (size_t)y * w + ex, c);
        }
}

// ---------------------------------------------------------------------
//  Ajustes de color
// ---------------------------------------------------------------------
struct Adjust {
    int bright = 0, contrast = 0, sat = 0, warmth = 0, sharpen = 0, blur = 0, vignette = 0;
    bool sepia = false, invert = false;
    bool Any() const { return bright || contrast || sat || warmth || sharpen || blur || vignette || sepia || invert; }
};
struct APreset { const wchar_t* name; Adjust a; };
static const APreset kAPresets[] = {
    { L"Ninguno", {} },
    { L"Vivo", { 4, 12, 35, 0, 15, 0, 0, false, false } },
    { L"Cálido", { 3, 5, 10, 35, 0, 0, 15, false, false } },
    { L"Frío", { 0, 8, -5, -35, 0, 0, 10, false, false } },
    { L"Blanco y negro", { 0, 15, -100, 0, 10, 0, 20, false, false } },
    { L"Sepia", { 4, 0, 0, 0, 0, 0, 25, true, false } },
    { L"Vintage", { 5, -12, -30, 25, 0, 0, 45, false, false } },
    { L"Cine", { -4, 22, -15, -8, 10, 0, 35, false, false } },
    { L"Dramático", { -8, 38, -20, 0, 25, 0, 55, false, false } },
    { L"Brillante", { 18, 5, 15, 5, 0, 0, 0, false, false } },
    { L"Invertir colores", { 0, 0, 0, 0, 0, 0, 0, false, true } },
};
static const int kAPresetCount = 11;

static void ApplyAdjust(const Px& src, Px& dst, int w, int h, const Adjust& a) {
    dst = src;
    if (!a.Any()) return;
    RECT all = { 0, 0, w, h };
    if (a.blur > 0) BoxBlur(dst, w, h, all, std::max(1, a.blur * std::max(w, h) / 2000 + a.blur / 10));
    if (a.sharpen > 0) {   // máscara de enfoque
        Px bl = dst;
        BoxBlur(bl, w, h, all, 1);
        int k = a.sharpen * 256 / 50;
        ParallelRows(0, h, (size_t)w * h, [&](int ya, int yb) {
            for (int y = ya; y < yb; ++y)
                for (int x = 0; x < w; ++x) {
                    size_t i = (size_t)y * w + x;
                    uint32_t q = dst[i], b = bl[i];
                    dst[i] = ARGB(A_(q), Clamp255(R_(q) + ((R_(q) - R_(b)) * k >> 8)), Clamp255(G_(q) + ((G_(q) - G_(b)) * k >> 8)), Clamp255(B_(q) + ((B_(q) - B_(b)) * k >> 8)));
                }
        });
    }
    uint8_t lr[256], lg[256], lb[256];
    double c = (100.0 + a.contrast) / 100.0;
    for (int v = 0; v < 256; ++v) {
        double x = (v - 128) * c + 128 + a.bright * 1.28;
        lr[v] = (uint8_t)Clamp255((int)(x + a.warmth * 0.45));
        lg[v] = (uint8_t)Clamp255((int)(x + a.warmth * 0.08));
        lb[v] = (uint8_t)Clamp255((int)(x - a.warmth * 0.45));
    }
    int s = std::max(0, 256 + a.sat * 256 / 100);
    double cx = w / 2.0, cy = h / 2.0, vk = a.vignette / 100.0;
    ParallelRows(0, h, (size_t)w * h, [&](int ya, int yb) {
        for (int y = ya; y < yb; ++y)
            for (int x = 0; x < w; ++x) {
                size_t i = (size_t)y * w + x;
                uint32_t q = dst[i];
                int r = lr[R_(q)], g = lg[G_(q)], b = lb[B_(q)];
                if (s != 256) {
                    int l = (r * 77 + g * 150 + b * 29) >> 8;
                    r = Clamp255(l + (((r - l) * s) >> 8)); g = Clamp255(l + (((g - l) * s) >> 8)); b = Clamp255(l + (((b - l) * s) >> 8));
                }
                if (a.sepia) {
                    int R = (r * 101 + g * 197 + b * 48) >> 8, G = (r * 89 + g * 176 + b * 43) >> 8, B = (r * 70 + g * 137 + b * 34) >> 8;
                    r = Clamp255(R); g = Clamp255(G); b = Clamp255(B);
                }
                if (a.invert) { r = 255 - r; g = 255 - g; b = 255 - b; }
                if (vk > 0) {
                    double dx = (x - cx) / cx, dy = (y - cy) / cy, rr = sqrt(dx * dx + dy * dy) / 1.4142;
                    double t = std::max(0.0, std::min(1.0, (rr - 0.35) / 0.65));
                    int k = (int)(256 * (1 - vk * 0.85 * t * t * (3 - 2 * t)));
                    r = r * k >> 8; g = g * k >> 8; b = b * k >> 8;
                }
                dst[i] = ARGB(A_(q), r, g, b);
            }
    });
}

// ---------------------------------------------------------------------
//  Relleno (cubeta) y quitar fondo: zona parecida al color elegido
//  weight 0..255 = cuánto pertenece cada píxel a la zona (bordes suaves)
// ---------------------------------------------------------------------
static inline int ColorDiff(uint32_t a, uint32_t b) {
    int da = abs(A_(a) - A_(b));
    if (A_(a) < 8 && A_(b) < 8) return 0;
    return std::max({ abs(R_(a) - R_(b)), abs(G_(a) - G_(b)), abs(B_(a) - B_(b)), da });
}
static void ZoneMask(const Px& p, int w, int h, const std::vector<POINT>& seeds, uint32_t ref, int tol, int feather, bool contiguous, std::vector<uint8_t>& wgt) {
    wgt.assign((size_t)w * h, 0);
    int lim = tol + feather;
    auto weight = [&](uint32_t q) -> int {
        int d = ColorDiff(q, ref);
        if (d <= tol) return 255;
        if (d > lim || feather <= 0) return 0;
        return 255 * (lim - d) / feather;
    };
    if (!contiguous) {
        ParallelRows(0, h, (size_t)w * h, [&](int ya, int yb) { for (int y = ya; y < yb; ++y) for (int x = 0; x < w; ++x) wgt[(size_t)y * w + x] = (uint8_t)weight(p[(size_t)y * w + x]); });
        return;
    }
    std::vector<uint8_t> seen((size_t)w * h, 0);
    std::vector<int> st;
    for (auto& s : seeds) if (s.x >= 0 && s.y >= 0 && s.x < w && s.y < h) st.push_back(s.y * w + s.x);
    while (!st.empty()) {
        int i = st.back();
        st.pop_back();
        if (seen[i]) continue;
        seen[i] = 1;
        int wv = weight(p[i]);
        if (!wv) continue;
        wgt[i] = (uint8_t)wv;
        if (wv < 255) continue;   // los bordes suaves no siguen creciendo
        int x = i % w, y = i / w;
        if (x > 0 && !seen[i - 1]) st.push_back(i - 1);
        if (x < w - 1 && !seen[i + 1]) st.push_back(i + 1);
        if (y > 0 && !seen[i - w]) st.push_back(i - w);
        if (y < h - 1 && !seen[i + w]) st.push_back(i + w);
    }
}
static void FillZone(Px& p, const std::vector<uint8_t>& wgt, uint32_t color, int op256) {
    for (size_t i = 0; i < p.size(); ++i) if (wgt[i]) p[i] = Over(p[i], color, wgt[i] * op256 / 255, BM_NORMAL);
}
static int EraseZone(Px& p, const std::vector<uint8_t>& wgt) {
    int n = 0;
    for (size_t i = 0; i < p.size(); ++i)
        if (wgt[i]) {
            int a = A_(p[i]) * (255 - wgt[i]) / 255;
            p[i] = (p[i] & 0x00FFFFFF) | ((uint32_t)a << 24);
            if (wgt[i] == 255) ++n;
        }
    return n;
}
// Color más repetido del borde (para quitar el fondo automáticamente)
static uint32_t BorderColor(const Px& p, int w, int h) {
    std::map<uint32_t, int> cnt;
    auto add = [&](int x, int y) { uint32_t q = p[(size_t)y * w + x]; cnt[q & 0xF0F0F0F0]++; };
    for (int x = 0; x < w; x += std::max(1, w / 200)) { add(x, 0); add(x, h - 1); }
    for (int y = 0; y < h; y += std::max(1, h / 200)) { add(0, y); add(w - 1, y); }
    uint32_t best = 0;
    int bn = -1;
    for (auto& kv : cnt) if (kv.second > bn) { bn = kv.second; best = kv.first; }
    // promedio real de los píxeles de ese grupo
    long long sa = 0, sr = 0, sg = 0, sb = 0, n = 0;
    auto acc = [&](int x, int y) { uint32_t q = p[(size_t)y * w + x]; if ((q & 0xF0F0F0F0) == best) { sa += A_(q); sr += R_(q); sg += G_(q); sb += B_(q); ++n; } };
    for (int x = 0; x < w; ++x) { acc(x, 0); acc(x, h - 1); }
    for (int y = 0; y < h; ++y) { acc(0, y); acc(w - 1, y); }
    return n ? ARGB((int)(sa / n), (int)(sr / n), (int)(sg / n), (int)(sb / n)) : best;
}
static std::vector<POINT> BorderSeeds(const Px& p, int w, int h, uint32_t ref, int tol) {
    std::vector<POINT> s;
    for (int x = 0; x < w; ++x) { if (ColorDiff(p[x], ref) <= tol) s.push_back({ x, 0 }); if (ColorDiff(p[(size_t)(h - 1) * w + x], ref) <= tol) s.push_back({ x, h - 1 }); }
    for (int y = 0; y < h; ++y) { if (ColorDiff(p[(size_t)y * w], ref) <= tol) s.push_back({ 0, y }); if (ColorDiff(p[(size_t)y * w + w - 1], ref) <= tol) s.push_back({ w - 1, y }); }
    return s;
}

// ---------------------------------------------------------------------
//  Pincel: estampa un círculo suave en (cx, cy) del búfer de la capa
// ---------------------------------------------------------------------
static void Stamp(Px& p, int w, int h, double cx, double cy, double rad, int hard, uint32_t color, int op256, bool erase) {
    int x0 = std::max(0, (int)floor(cx - rad - 1)), x1 = std::min(w, (int)ceil(cx + rad + 1));
    int y0 = std::max(0, (int)floor(cy - rad - 1)), y1 = std::min(h, (int)ceil(cy + rad + 1));
    double inner = rad * hard / 100.0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            double d = hypot(x + 0.5 - cx, y + 0.5 - cy);
            if (d > rad + 0.5) continue;
            double k = d <= inner ? 1.0 : std::max(0.0, std::min(1.0, (rad + 0.5 - d) / std::max(0.75, rad + 0.5 - inner)));
            int a = (int)(k * op256);
            if (a <= 0) continue;
            uint32_t& q = p[(size_t)y * w + x];
            if (erase) {
                int na = A_(q) * (256 - std::min(256, a)) >> 8;
                // el borrado no se acumula por encima de la opacidad pedida dentro del trazo: aproximación sencilla
                q = (q & 0x00FFFFFF) | ((uint32_t)na << 24);
            } else {
                // dentro de un trazo no oscurecer de más: máximo entre lo que hay y el color
                uint32_t c = (color & 0x00FFFFFF) | ((uint32_t)std::min(255, A_(color) * a >> 8) << 24);
                if (A_(q) >= A_(c) && (q & 0xFFFFFF) == (color & 0xFFFFFF)) continue;
                q = Over(q, c, 256, BM_NORMAL);
            }
        }
}

// ---------------------------------------------------------------------
//  Cambiar tamaño (GDI+ bicúbico), girar, voltear
// ---------------------------------------------------------------------
static PxP ResizePx(const Px& src, int w, int h, int nw, int nh) {
    auto out = std::make_shared<Px>((size_t)nw * nh, 0);
    using namespace Gdiplus;
    Bitmap s(w, h, w * 4, PixelFormat32bppARGB, (BYTE*)src.data());
    Bitmap d(nw, nh, nw * 4, PixelFormat32bppARGB, (BYTE*)out->data());
    Graphics g(&d);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetCompositingMode(CompositingModeSourceCopy);
    ImageAttributes ia;
    ia.SetWrapMode(WrapModeTileFlipXY);
    g.DrawImage(&s, Rect(0, 0, nw, nh), 0, 0, w, h, UnitPixel, &ia);
    return out;
}
static PxP RotatePx(const Px& s, int w, int h, int deg) {
    auto o = std::make_shared<Px>(s.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint32_t q = s[(size_t)y * w + x];
            if (deg == 90) (*o)[(size_t)x * h + (h - 1 - y)] = q;
            else if (deg == 270) (*o)[(size_t)(w - 1 - x) * h + y] = q;
            else (*o)[(size_t)(h - 1 - y) * w + (w - 1 - x)] = q;
        }
    return o;
}
static void FlipPx(Px& p, int w, int h, bool horiz) {
    if (horiz) { for (int y = 0; y < h; ++y) std::reverse(p.begin() + (size_t)y * w, p.begin() + (size_t)y * w + w); }
    else for (int y = 0; y < h / 2; ++y) std::swap_ranges(p.begin() + (size_t)y * w, p.begin() + (size_t)y * w + w, p.begin() + (size_t)(h - 1 - y) * w);
}

// ---------------------------------------------------------------------
//  Texto y formas → capas
// ---------------------------------------------------------------------
static void RenderText(Layer& l, bool keepCenter) {
    using namespace Gdiplus;
    const TextProps& t = l.tp;
    double cx = l.x + l.w / 2.0, cy = l.y + l.h / 2.0;
    FontFamily ff(kFonts[std::max(0, std::min(kFontCount - 1, t.font))]);
    FontFamily fb(L"Segoe UI");
    const FontFamily* fam = ff.IsAvailable() ? &ff : &fb;
    int style = t.bold ? FontStyleBold : FontStyleRegular;
    if (!fam->IsStyleAvailable(style)) style = FontStyleRegular;
    StringFormat sf;
    sf.SetAlignment(t.align == 0 ? StringAlignmentNear : t.align == 2 ? StringAlignmentFar : StringAlignmentCenter);
    GraphicsPath path;
    std::wstring txt = t.text.empty() ? L" " : t.text;
    path.AddString(txt.c_str(), -1, fam, style, std::max(4.0f, t.size), RectF(0, 0, 20000, 20000), &sf);
    RectF b;
    path.GetBounds(&b);
    if (b.Width <= 0 || b.Height <= 0) b = RectF(0, 0, t.size, t.size);
    float ow = t.outline ? std::max(2.0f, t.size * 0.12f) : 0, sh = t.shadow ? std::max(2.0f, t.size * 0.06f) : 0;
    float pad = ow + sh + (t.box ? t.size * 0.3f : 0) + 4;
    int W = (int)ceil(b.Width + 2 * pad), H = (int)ceil(b.Height + 2 * pad);
    W = std::max(4, std::min(16000, W));
    H = std::max(4, std::min(16000, H));
    Matrix m;
    m.Translate(pad - b.X, pad - b.Y);
    path.Transform(&m);
    l.px = std::make_shared<Px>((size_t)W * H, 0);
    {
        Bitmap bmp(W, H, W * 4, PixelFormat32bppARGB, (BYTE*)l.px->data());
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        if (t.box) {
            REAL bp = t.size * 0.25f, r = t.size * 0.3f;
            RectF bx(pad - bp, pad - bp, b.Width + 2 * bp, b.Height + 2 * bp);
            GraphicsPath rp;
            rp.AddArc(bx.X, bx.Y, 2 * r, 2 * r, 180, 90);
            rp.AddArc(bx.GetRight() - 2 * r, bx.Y, 2 * r, 2 * r, 270, 90);
            rp.AddArc(bx.GetRight() - 2 * r, bx.GetBottom() - 2 * r, 2 * r, 2 * r, 0, 90);
            rp.AddArc(bx.X, bx.GetBottom() - 2 * r, 2 * r, 2 * r, 90, 90);
            rp.CloseFigure();
            SolidBrush bb(Color(180, 0, 0, 0));
            g.FillPath(&bb, &rp);
        }
        if (t.shadow) {
            GraphicsPath* s2 = path.Clone();
            Matrix ms;
            ms.Translate(sh * 0.7f, sh);
            s2->Transform(&ms);
            SolidBrush sb(Color(130, 0, 0, 0));
            if (t.outline) { Pen sp(Color(130, 0, 0, 0), ow); sp.SetLineJoin(LineJoinRound); g.DrawPath(&sp, s2); }
            g.FillPath(&sb, s2);
            delete s2;
        }
        if (t.outline) {
            Pen pen(Color(255, 0, 0, 0), ow);
            pen.SetLineJoin(LineJoinRound);
            g.DrawPath(&pen, &path);
        }
        SolidBrush fill(Color(255, GetRValue(t.color), GetGValue(t.color), GetBValue(t.color)));
        g.FillPath(&fill, &path);
    }
    if (keepCenter && l.w > 0) { l.x = (int)lround(cx - W / 2.0); l.y = (int)lround(cy - H / 2.0); }
    l.w = W;
    l.h = H;
    l.kind = LK_TEXT;
    std::wstring nm = t.text.substr(0, t.text.find_first_of(L"\r\n"));
    if (nm.size() > 24) nm = nm.substr(0, 24) + L"…";
    l.name = L"T  " + nm;
}

enum { SH_RECT, SH_ROUND, SH_ELLIPSE, SH_LINE, SH_ARROW, SH_COUNT };
static const wchar_t* kShapeNames[SH_COUNT] = { L"Rectángulo", L"Rectángulo redondeado", L"Elipse / círculo", L"Línea", L"Flecha" };
static Layer MakeShape(int shape, double x0, double y0, double x1, double y1, uint32_t color, bool fill, float stroke) {
    using namespace Gdiplus;
    float m = stroke * 2 + (shape == SH_ARROW ? stroke * 3 : 0) + 4;
    int L = (int)floor(std::min(x0, x1) - m), T = (int)floor(std::min(y0, y1) - m);
    int W = (int)ceil(fabs(x1 - x0) + 2 * m) + 1, H = (int)ceil(fabs(y1 - y0) + 2 * m) + 1;
    Layer l = NewLayer(kShapeNames[shape], std::max(2, W), std::max(2, H));
    l.x = L;
    l.y = T;
    Bitmap bmp(l.w, l.h, l.w * 4, PixelFormat32bppARGB, (BYTE*)l.px->data());
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    Color c((BYTE)A_(color), (BYTE)R_(color), (BYTE)G_(color), (BYTE)B_(color));
    REAL ax = (REAL)(x0 - L), ay = (REAL)(y0 - T), bx = (REAL)(x1 - L), by = (REAL)(y1 - T);
    RectF rc(std::min(ax, bx), std::min(ay, by), fabs(bx - ax), fabs(by - ay));
    Pen pen(c, stroke);
    pen.SetLineJoin(LineJoinRound);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    SolidBrush br(c);
    if (shape == SH_LINE) g.DrawLine(&pen, ax, ay, bx, by);
    else if (shape == SH_ARROW) {
        AdjustableArrowCap cap(4, 4, TRUE);
        pen.SetCustomEndCap(&cap);
        g.DrawLine(&pen, ax, ay, bx, by);
    } else if (shape == SH_ELLIPSE) { if (fill) g.FillEllipse(&br, rc); else g.DrawEllipse(&pen, rc); }
    else if (shape == SH_ROUND) {
        REAL r = std::max(2.0f, std::min(rc.Width, rc.Height) * 0.18f);
        GraphicsPath rp;
        rp.AddArc(rc.X, rc.Y, 2 * r, 2 * r, 180, 90);
        rp.AddArc(rc.GetRight() - 2 * r, rc.Y, 2 * r, 2 * r, 270, 90);
        rp.AddArc(rc.GetRight() - 2 * r, rc.GetBottom() - 2 * r, 2 * r, 2 * r, 0, 90);
        rp.AddArc(rc.X, rc.GetBottom() - 2 * r, 2 * r, 2 * r, 90, 90);
        rp.CloseFigure();
        if (fill) g.FillPath(&br, &rp); else g.DrawPath(&pen, &rp);
    } else { if (fill) g.FillRectangle(&br, rc); else g.DrawRectangle(&pen, rc); }
    return l;
}

// ---------------------------------------------------------------------
//  Abrir (WIC: JPG, PNG, BMP, GIF, TIFF, ICO, WebP/HEIC si están instalados)
// ---------------------------------------------------------------------
static IWICImagingFactory* Wic() {
    static IWICImagingFactory* f = nullptr;
    if (!f) CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&f);
    return f;
}
static bool DecodeWic(IWICBitmapDecoder* dec, Px& out, int& w, int& h) {
    IWICBitmapFrameDecode* fr = nullptr;
    if (FAILED(dec->GetFrame(0, &fr))) return false;
    int orient = 1;
    IWICMetadataQueryReader* q = nullptr;
    if (SUCCEEDED(fr->GetMetadataQueryReader(&q)) && q) {
        PROPVARIANT v;
        PropVariantInit(&v);
        for (const wchar_t* key : { L"/app1/ifd/{ushort=274}", L"/ifd/{ushort=274}" })
            if (SUCCEEDED(q->GetMetadataByName(key, &v))) { if (v.vt == VT_UI2) orient = v.uiVal; PropVariantClear(&v); break; }
        q->Release();
    }
    IWICFormatConverter* cv = nullptr;
    bool ok = false;
    UINT W = 0, H = 0;
    if (SUCCEEDED(Wic()->CreateFormatConverter(&cv)) && SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) && SUCCEEDED(cv->GetSize(&W, &H)) && W && H && (UINT64)W * H < 400000000ULL) {
        out.assign((size_t)W * H, 0);
        ok = SUCCEEDED(cv->CopyPixels(nullptr, W * 4, W * H * 4, (BYTE*)out.data()));
    }
    if (cv) cv->Release();
    fr->Release();
    if (!ok) return false;
    w = W; h = H;
    if (orient == 3 || orient == 6 || orient == 8) {
        auto r = RotatePx(out, w, h, orient == 3 ? 180 : orient == 6 ? 90 : 270);
        out.swap(*r);
        if (orient != 3) std::swap(w, h);
    } else if (orient == 2) FlipPx(out, w, h, true);
    else if (orient == 4) FlipPx(out, w, h, false);
    return true;
}
static bool LoadImagePx(const std::wstring& path, Px& out, int& w, int& h) {
    if (!Wic()) return false;
    IWICBitmapDecoder* dec = nullptr;
    if (FAILED(Wic()->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) return false;
    bool ok = DecodeWic(dec, out, w, h);
    dec->Release();
    return ok;
}
static bool DecodeMemory(const void* data, size_t len, Px& out, int& w, int& h) {
    if (!Wic() || !len) return false;
    IStream* st = SHCreateMemStream((const BYTE*)data, (UINT)len);
    if (!st) return false;
    IWICBitmapDecoder* dec = nullptr;
    bool ok = false;
    if (SUCCEEDED(Wic()->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &dec))) { ok = DecodeWic(dec, out, w, h); dec->Release(); }
    st->Release();
    return ok;
}

// ---------------------------------------------------------------------
//  Guardar (GDI+): PNG con transparencia, JPG con calidad, BMP, GIF, TIFF
// ---------------------------------------------------------------------
static bool EncoderClsid(const wchar_t* mime, CLSID& id) {
    UINT n = 0, sz = 0;
    Gdiplus::GetImageEncodersSize(&n, &sz);
    if (!sz) return false;
    std::vector<BYTE> buf(sz);
    auto* enc = (Gdiplus::ImageCodecInfo*)buf.data();
    Gdiplus::GetImageEncoders(n, sz, enc);
    for (UINT i = 0; i < n; ++i) if (!wcscmp(enc[i].MimeType, mime)) { id = enc[i].Clsid; return true; }
    return false;
}
static void FlattenOn(Px& p, uint32_t bg) {
    for (auto& q : p) { int a = A_(q); if (a < 255) q = ARGB(255, (R_(q) * a + R_(bg) * (255 - a)) / 255, (G_(q) * a + G_(bg) * (255 - a)) / 255, (B_(q) * a + B_(bg) * (255 - a)) / 255); }
}
static bool SaveImagePx(const std::wstring& path, Px p, int w, int h, int jpgQuality) {
    std::wstring e = Lower(path.substr(path.find_last_of(L'.') == std::wstring::npos ? path.size() : path.find_last_of(L'.')));
    const wchar_t* mime = L"image/png";
    bool alpha = true;
    if (e == L".jpg" || e == L".jpeg" || e == L".jfif") { mime = L"image/jpeg"; alpha = false; }
    else if (e == L".bmp") { mime = L"image/bmp"; alpha = false; }
    else if (e == L".gif") mime = L"image/gif";
    else if (e == L".tif" || e == L".tiff") mime = L"image/tiff";
    if (!alpha) FlattenOn(p, 0xFFFFFFFF);
    CLSID id;
    if (!EncoderClsid(mime, id)) return false;
    Gdiplus::Bitmap b(w, h, w * 4, PixelFormat32bppARGB, (BYTE*)p.data());
    if (wcscmp(mime, L"image/jpeg") == 0) {
        Gdiplus::EncoderParameters ep;
        ep.Count = 1;
        ep.Parameter[0].Guid = Gdiplus::EncoderQuality;
        ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
        ep.Parameter[0].NumberOfValues = 1;
        ULONG q = (ULONG)std::max(10, std::min(100, jpgQuality));
        ep.Parameter[0].Value = &q;
        return b.Save(path.c_str(), &id, &ep) == Gdiplus::Ok;
    }
    return b.Save(path.c_str(), &id, nullptr) == Gdiplus::Ok;
}

// Marca de agua sobre un búfer con transparencia (abajo a la derecha)
static void WatermarkPx(Px& p, int w, int h) {
    static Watermark wm;
    wm.forH = wm.forW = -1;
    wm.Build(w, h);
    if (!wm.d.px || wm.d.w > w || wm.d.h > h) return;
    int m = std::max(6, std::min(w, h) / 40), ox = w - wm.d.w - m, oy = h - wm.d.h - m;
    for (int y = 0; y < wm.d.h; ++y)
        for (int x = 0; x < wm.d.w; ++x) {
            uint32_t s = wm.d.px[(size_t)y * wm.d.w + x];   // premultiplicado
            int sa = A_(s) * 235 / 255;
            if (!sa) continue;
            uint32_t& d = p[(size_t)(y + oy) * w + x + ox];
            int da = A_(d), k = da * (255 - sa) / 255, oa = sa + k;
            int sr = R_(s) * 235 / 255, sg = G_(s) * 235 / 255, sb = B_(s) * 235 / 255;   // ya multiplicados por su alfa
            d = ARGB(oa, Clamp255((sr * 255 + R_(d) * k) / oa), Clamp255((sg * 255 + G_(d) * k) / oa), Clamp255((sb * 255 + B_(d) * k) / oa));
        }
}

// ---------------------------------------------------------------------
//  Portapapeles
// ---------------------------------------------------------------------
static bool ClipboardImage(HWND owner, Px& out, int& w, int& h) {
    if (!OpenClipboard(owner)) return false;
    bool ok = false;
    UINT png = RegisterClipboardFormatW(L"PNG");
    if (HANDLE hp = GetClipboardData(png)) {   // con transparencia (navegadores, recortes)
        if (void* d = GlobalLock(hp)) { ok = DecodeMemory(d, GlobalSize(hp), out, w, h); GlobalUnlock(hp); }
    }
    if (!ok) if (HBITMAP hb = (HBITMAP)GetClipboardData(CF_BITMAP)) {
        BITMAP bm = {};
        GetObjectW(hb, sizeof(bm), &bm);
        if (bm.bmWidth > 0 && bm.bmHeight > 0) {
            w = bm.bmWidth; h = bm.bmHeight;
            out.assign((size_t)w * h, 0);
            BITMAPINFO bi = {};
            bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
            bi.bmiHeader.biWidth = w;
            bi.bmiHeader.biHeight = -h;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            HDC dc = GetDC(nullptr);
            ok = GetDIBits(dc, hb, 0, h, out.data(), &bi, DIB_RGB_COLORS) == h;
            ReleaseDC(nullptr, dc);
            for (auto& q : out) q |= 0xFF000000;
        }
    }
    if (!ok) {   // archivos copiados en el Explorador
        if (HDROP hd = (HDROP)GetClipboardData(CF_HDROP)) {
            wchar_t f[MAX_PATH * 2];
            if (DragQueryFileW(hd, 0, f, MAX_PATH * 2)) ok = LoadImagePx(f, out, w, h);
        }
    }
    CloseClipboard();
    return ok;
}
static bool SetClipboardImagePx(HWND owner, const Px& p, int w, int h) {
    // DIB opaco (sobre blanco) para cualquier programa + PNG con transparencia
    Px flat = p;
    FlattenOn(flat, 0xFFFFFFFF);
    size_t bytes = (size_t)w * h * 4;
    HGLOBAL hd = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + bytes);
    if (!hd) return false;
    auto* bih = (BITMAPINFOHEADER*)GlobalLock(hd);
    *bih = {};
    bih->biSize = sizeof(BITMAPINFOHEADER);
    bih->biWidth = w;
    bih->biHeight = h;   // de abajo arriba
    bih->biPlanes = 1;
    bih->biBitCount = 32;
    bih->biCompression = BI_RGB;
    uint32_t* dst = (uint32_t*)(bih + 1);
    for (int y = 0; y < h; ++y) memcpy(dst + (size_t)(h - 1 - y) * w, flat.data() + (size_t)y * w, (size_t)w * 4);
    GlobalUnlock(hd);
    HGLOBAL hp = nullptr;
    {
        IStream* st = nullptr;
        CLSID id;
        if (SUCCEEDED(CreateStreamOnHGlobal(nullptr, FALSE, &st)) && EncoderClsid(L"image/png", id)) {
            Px copy = p;
            Gdiplus::Bitmap b(w, h, w * 4, PixelFormat32bppARGB, (BYTE*)copy.data());
            if (b.Save(st, &id, nullptr) == Gdiplus::Ok) GetHGlobalFromStream(st, &hp);
        }
        if (st) st->Release();
    }
    if (!OpenClipboard(owner)) { GlobalFree(hd); if (hp) GlobalFree(hp); return false; }
    EmptyClipboard();
    SetClipboardData(CF_DIB, hd);
    if (hp) SetClipboardData(RegisterClipboardFormatW(L"PNG"), hp);
    CloseClipboard();
    return true;
}

// Rectángulo que ocupa lo no transparente de un búfer
static RECT OpaqueBounds(const Px& p, int w, int h) {
    RECT r = { w, h, 0, 0 };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (A_(p[(size_t)y * w + x]) > 4) { r.left = std::min(r.left, (LONG)x); r.top = std::min(r.top, (LONG)y); r.right = std::max(r.right, (LONG)x + 1); r.bottom = std::max(r.bottom, (LONG)y + 1); }
    if (r.left >= r.right) r = { 0, 0, w, h };
    return r;
}
