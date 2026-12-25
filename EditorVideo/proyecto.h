// =====================================================================
//  proyecto.h - El proyecto (clips, textos, música), cómo se compone
//  cada fotograma y cómo se mezcla el audio. Guardar / abrir.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "medios.h"

struct Filter {
    int bright = 0, contrast = 0, sat = 0, warmth = 0, vignette = 0, preset = 0;
    bool Any() const { return bright || contrast || sat || warmth || vignette; }
};

enum { TR_NONE, TR_FADEBLACK, TR_CROSS, TR_SLIDE, TR_ZOOM, TR_COUNT };
static const wchar_t* kTransNames[TR_COUNT] = { L"Ninguna", L"Fundido a negro", L"Fundido cruzado", L"Deslizar", L"Zoom" };

struct VClip {
    int media = 0;
    double in = 0, out = 3;      // trozo del archivo (segundos)
    double speed = 1;
    float vol = 1;
    bool mute = false;
    int fit = 0;                 // 0 encajar, 1 rellenar
    float zoom = 1, px = 0, py = 0;
    int rotate = 0;
    Filter flt;
    int trans = TR_NONE;         // transición de entrada (con el clip anterior)
    double transDur = 0.5;
    double Dur() const { return (out - in) / speed; }
};

enum { AN_NONE, AN_FADE, AN_POP, AN_TYPE, AN_SLIDE, AN_COUNT };
static const wchar_t* kAnimNames[AN_COUNT] = { L"Ninguna", L"Aparecer (fundido)", L"Rebote", L"Máquina de escribir", L"Subir" };
static const wchar_t* kFonts[] = { L"Segoe UI", L"Impact", L"Arial Black", L"Comic Sans MS", L"Georgia", L"Consolas", L"Segoe Script", L"Times New Roman" };
static const int kFontCount = 8;

struct TextItem {
    std::wstring text = L"Tu texto";
    double start = 0, dur = 3;
    int font = 0;
    float size = 0.065f;         // alto de letra / alto del vídeo
    COLORREF color = RGB(255, 255, 255);
    bool bold = true, outline = true, box = false;
    float x = 0.5f, y = 0.72f;   // centro, 0..1
    int anim = AN_FADE;
};

struct AudioItem {
    int media = 0;
    double start = 0, in = 0, out = 10;
    float vol = 1;
    double fadeIn = 0, fadeOut = 0;
    double Dur() const { return out - in; }
};

// Superposición: vídeo o foto encima del vídeo principal (imagen en imagen)
enum { OA_NONE, OA_FADE, OA_ZOOM, OA_SLIDE, OA_COUNT };
static const wchar_t* kOverAnimNames[OA_COUNT] = { L"Ninguna", L"Aparecer (fundido)", L"Zoom", L"Deslizar desde un lado" };
enum { CK_NONE, CK_GREEN, CK_BLUE, CK_COUNT };
static const wchar_t* kChromaNames[CK_COUNT] = { L"No", L"Fondo verde (croma)", L"Fondo azul (croma)" };
struct Overlay {
    int media = 0;
    double start = 0, in = 0, out = 3, speed = 1;
    float vol = 1;
    bool mute = false;
    float x = 0.5f, y = 0.35f;     // centro (0..1)
    float scale = 0.5f;            // ancho / ancho del vídeo
    float opacity = 1;
    int rotate = 0;
    int anim = OA_FADE;
    int chroma = CK_NONE, tol = 40;
    bool border = false;
    double Dur() const { return (out - in) / speed; }
};

enum { BG_BLACK, BG_BLUR, BG_WHITE };
struct Format { const wchar_t* name; int w, h; };
static const Format kFormats[] = {
    { L"9:16  TikTok / Reels / Shorts  (1080×1920)", 1080, 1920 },
    { L"16:9  YouTube  (1920×1080)", 1920, 1080 },
    { L"1:1  Cuadrado  (1080×1080)", 1080, 1080 },
    { L"4:5  Instagram  (1080×1350)", 1080, 1350 },
};
static const int kFormatCount = 4;

struct Project {
    int W = 1080, H = 1920, fps = 30;
    int bg = BG_BLUR;
    bool watermark = true;
    std::vector<VClip> clips;
    std::vector<TextItem> texts;
    std::vector<AudioItem> audios;
    std::vector<Overlay> overlays;

    double ClipStart(int i) const { double s = 0; for (int k = 0; k < i && k < (int)clips.size(); ++k) s += clips[k].Dur(); return s; }
    double VideoEnd() const { return ClipStart((int)clips.size()); }
    double Duration() const {
        double d = VideoEnd();
        for (auto& t : texts) d = std::max(d, t.start + t.dur);
        for (auto& a : audios) d = std::max(d, a.start + a.Dur());
        for (auto& o : overlays) d = std::max(d, o.start + o.Dur());
        return d;
    }
    int ClipAt(double t, double* local = nullptr) const {
        double s = 0;
        for (int i = 0; i < (int)clips.size(); ++i) {
            double d = clips[i].Dur();
            if (t < s + d) { if (local) *local = t - s; return i; }
            s += d;
        }
        return -1;
    }
    int FormatIndex() const { for (int i = 0; i < kFormatCount; ++i) if (kFormats[i].w == W && kFormats[i].h == H) return i; return 0; }
};

// ---------------------------------------------------------------------
//  Filtros de color
// ---------------------------------------------------------------------
struct Preset { const wchar_t* name; int bright, contrast, sat, warmth, vignette; };
static const Preset kPresets[] = {
    { L"Ninguno", 0, 0, 0, 0, 0 },
    { L"Vivo", 4, 12, 35, 0, 0 },
    { L"Cálido", 3, 5, 10, 35, 10 },
    { L"Frío", 0, 8, -5, -35, 10 },
    { L"Blanco y negro", 0, 15, -100, 0, 20 },
    { L"Vintage", 5, -12, -30, 25, 45 },
    { L"Cine", -4, 22, -15, -8, 35 },
    { L"Dramático", -8, 38, -20, 0, 55 },
    { L"Brillante", 18, 5, 15, 5, 0 },
};
static const int kPresetCount = 9;

static void ApplyFilter(Dib& d, const Filter& f) {
    if (!f.Any() || !d.px) return;
    uint8_t lr[256], lg[256], lb[256];
    double c = (100.0 + f.contrast) / 100.0;
    for (int v = 0; v < 256; ++v) {
        double x = (v - 128) * c + 128 + f.bright * 1.28;
        auto cl = [](double y) { return (uint8_t)std::max(0.0, std::min(255.0, y)); };
        lr[v] = cl(x + f.warmth * 0.45);
        lg[v] = cl(x + f.warmth * 0.08);
        lb[v] = cl(x - f.warmth * 0.45);
    }
    int s = std::max(0, 256 + f.sat * 256 / 100);
    // viñeta: factor por píxel (se guarda por tamaño)
    static std::vector<uint16_t> vig;
    static int vw = 0, vh = 0, vv = -1;
    if (f.vignette && (vw != d.w || vh != d.h || vv != f.vignette)) {
        vw = d.w; vh = d.h; vv = f.vignette;
        vig.resize((size_t)vw * vh);
        double cx = vw / 2.0, cy = vh / 2.0, k = f.vignette / 100.0;
        for (int y = 0; y < vh; ++y)
            for (int x = 0; x < vw; ++x) {
                double dx = (x - cx) / cx, dy = (y - cy) / cy, r = sqrt(dx * dx + dy * dy) / 1.4142;
                double t = std::max(0.0, std::min(1.0, (r - 0.35) / 0.65));
                vig[(size_t)y * vw + x] = (uint16_t)(256 * (1 - k * 0.85 * t * t * (3 - 2 * t)));
            }
    }
    bool useVig = f.vignette != 0;
    ParallelRows(0, d.h, (size_t)d.w * d.h, [&](int ya, int yb) {
        for (int y = ya; y < yb; ++y) {
            uint32_t* p = d.px + (size_t)y * d.w;
            const uint16_t* vr = useVig ? vig.data() + (size_t)y * d.w : nullptr;
            for (int x = 0; x < d.w; ++x) {
                uint32_t q = p[x];
                int r = lr[(q >> 16) & 255], g = lg[(q >> 8) & 255], b = lb[q & 255];
                if (s != 256) {
                    int l = (r * 77 + g * 150 + b * 29) >> 8;
                    r = l + (((r - l) * s) >> 8); g = l + (((g - l) * s) >> 8); b = l + (((b - l) * s) >> 8);
                    r = std::max(0, std::min(255, r)); g = std::max(0, std::min(255, g)); b = std::max(0, std::min(255, b));
                }
                if (vr) { int k = vr[x]; r = r * k >> 8; g = g * k >> 8; b = b * k >> 8; }
                p[x] = 0xFF000000 | (r << 16) | (g << 8) | b;
            }
        }
    });
}

// ---------------------------------------------------------------------
//  Decodificadores (uno por medio y "ranura": dos clips a la vez en las transiciones)
// ---------------------------------------------------------------------
struct DecoderSet {
    std::map<std::pair<int, int>, std::unique_ptr<VDecoder>> d;
    Dib rot;
    const Dib* Frame(const Media& m, int slot, double t) {
        if (m.kind == MK_IMAGE) return m.image.px ? &m.image : nullptr;
        if (m.kind != MK_VIDEO) return nullptr;
        auto& p = d[{ m.id, slot }];
        if (!p) { p = std::make_unique<VDecoder>(); if (!p->Open(m.path, m.rot)) { p.reset(); return nullptr; } }
        return p->Get(std::min(t, std::max(0.0, m.dur - 0.02)));
    }
};

static uint32_t BgColor(const Project& p) { return p.bg == BG_WHITE ? 0xFFFFFFFF : 0xFF000000; }

// Un clip solo, en su instante local lt
static void ComposeClip(const Project& p, int i, double lt, Dib& out, DecoderSet& ds, int slot) {
    out.Clear(BgColor(p));
    if (i < 0 || i >= (int)p.clips.size()) return;
    const VClip& c = p.clips[i];
    MediaP m = MediaById(c.media);
    if (!m || !m->ready) return;
    double st = c.in + std::max(0.0, lt) * c.speed;
    const Dib* f = ds.Frame(*m, slot, st);
    if (!f || !f->px) return;
    if (c.rotate) { Rotate(*f, ds.rot, c.rotate); f = &ds.rot; }
    RectD r = PlaceRect(f->w, f->h, out.w, out.h, c.fit == 1, c.zoom, c.px, c.py);
    bool covers = r.x <= 0.5 && r.y <= 0.5 && r.x + r.w >= out.w - 0.5 && r.y + r.h >= out.h - 0.5;
    if (p.bg == BG_BLUR && !covers) DrawBlurCover(*f, out);
    DrawScaled(*f, 0, 0, f->w, f->h, out, r.x, r.y, r.w, r.h);
    ApplyFilter(out, c.flt);
}

// ---------------------------------------------------------------------
//  Textos
// ---------------------------------------------------------------------
static const wchar_t* FontName(int i) { return kFonts[std::max(0, std::min(kFontCount - 1, i))]; }

// Contorno del texto ya colocado (en píxeles de una imagen W×H)
static bool TextPath(const TextItem& ti, const std::wstring& txt, int W, int H, double scale, double dy, Gdiplus::GraphicsPath& path, Gdiplus::RectF* boundsOut) {
    using namespace Gdiplus;
    FontFamily ff(FontName(ti.font));
    FontFamily fb(L"Segoe UI");
    const FontFamily* fam = ff.IsAvailable() ? &ff : &fb;
    double base = std::min(H, W * 16 / 9);
    REAL em = (REAL)std::max(4.0, ti.size * base);
    int style = ti.bold ? FontStyleBold : FontStyleRegular;
    if (!fam->IsStyleAvailable(style)) style = FontStyleRegular;
    StringFormat sf;
    sf.SetAlignment(StringAlignmentCenter);
    path.AddString(txt.c_str(), -1, fam, style, em, RectF(0, 0, (REAL)(W * 0.92), (REAL)(H * 4)), &sf);
    RectF b;
    path.GetBounds(&b);
    if (b.Width <= 0) return false;
    REAL cx = (REAL)(ti.x * W), cy = (REAL)(ti.y * H + dy);
    Matrix mtx;
    mtx.Translate(cx, cy);
    mtx.Scale((REAL)scale, (REAL)scale);
    mtx.Translate(-(b.X + b.Width / 2), -(b.Y + b.Height / 2));
    path.Transform(&mtx);
    if (boundsOut) path.GetBounds(boundsOut);
    return true;
}

// Rectángulo del texto (sin animación) en coordenadas 0..1, para seleccionarlo en la vista previa
static RectD TextBounds(const TextItem& ti, int W, int H) {
    Gdiplus::GraphicsPath path;
    Gdiplus::RectF b;
    if (!TextPath(ti, ti.text.empty() ? L" " : ti.text, W, H, 1, 0, path, &b)) return { ti.x - 0.05, ti.y - 0.02, 0.1, 0.04 };
    double pad = ti.size * std::min(H, W * 16 / 9) * 0.3;
    return { (b.X - pad) / W, (b.Y - pad) / H, (b.Width + 2 * pad) / W, (b.Height + 2 * pad) / H };
}

static void DrawTextItem(const TextItem& ti, double t, Dib& out) {
    using namespace Gdiplus;
    double lt = t - ti.start;
    if (lt < 0 || lt >= ti.dur || ti.text.empty()) return;
    double a = 1, sc = 1, dy = 0;
    std::wstring txt = ti.text;
    double ai = std::min(0.35, ti.dur / 3), ao = std::min(0.25, ti.dur / 4);
    double outA = std::min(1.0, (ti.dur - lt) / std::max(0.01, ao));
    switch (ti.anim) {
    case AN_FADE: a = std::min(std::min(1.0, lt / ai), outA); break;
    case AN_POP: {
        double k = std::min(1.0, lt / ai);
        sc = k < 0.7 ? 0.4 + 0.75 * (k / 0.7) : 1.15 - 0.15 * ((k - 0.7) / 0.3);
        a = std::min(std::min(1.0, k * 2.5), outA);
        break;
    }
    case AN_TYPE: {
        double k = std::min(1.0, lt / std::min(1.6, ti.dur * 0.6));
        txt = ti.text.substr(0, (size_t)std::ceil(ti.text.size() * k));
        a = outA;
        break;
    }
    case AN_SLIDE: {
        double k = std::min(1.0, lt / ai);
        dy = (1 - k) * (1 - k) * 0.06 * out.h;
        a = std::min(k, outA);
        break;
    }
    }
    if (txt.empty() || a <= 0.01) return;
    GraphicsPath path;
    RectF b;
    if (!TextPath(ti, txt, out.w, out.h, sc, dy, path, &b)) return;
    Bitmap bmp(out.w, out.h, out.w * 4, PixelFormat32bppRGB, (BYTE*)out.px);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    double em = ti.size * std::min(out.h, out.w * 16 / 9) * sc;
    BYTE A = (BYTE)(a * 255);
    if (ti.box) {
        REAL pad = (REAL)(em * 0.28), r = (REAL)(em * 0.3);
        RectF bx(b.X - pad, b.Y - pad, b.Width + 2 * pad, b.Height + 2 * pad);
        GraphicsPath rp;
        rp.AddArc(bx.X, bx.Y, 2 * r, 2 * r, 180, 90);
        rp.AddArc(bx.GetRight() - 2 * r, bx.Y, 2 * r, 2 * r, 270, 90);
        rp.AddArc(bx.GetRight() - 2 * r, bx.GetBottom() - 2 * r, 2 * r, 2 * r, 0, 90);
        rp.AddArc(bx.X, bx.GetBottom() - 2 * r, 2 * r, 2 * r, 90, 90);
        rp.CloseFigure();
        SolidBrush bb(Color((BYTE)(a * 175), 0, 0, 0));
        g.FillPath(&bb, &rp);
    } else {   // sombra suave
        GraphicsPath* sh = path.Clone();
        Matrix m;
        m.Translate((REAL)(em * 0.04), (REAL)(em * 0.06));
        sh->Transform(&m);
        SolidBrush sb(Color((BYTE)(a * 110), 0, 0, 0));
        g.FillPath(&sb, sh);
        delete sh;
    }
    if (ti.outline) {
        Pen pen(Color(A, 0, 0, 0), (REAL)std::max(1.5, em * 0.13));
        pen.SetLineJoin(LineJoinRound);
        g.DrawPath(&pen, &path);
    }
    SolidBrush fill(Color(A, GetRValue(ti.color), GetGValue(ti.color), GetBValue(ti.color)));
    g.FillPath(&fill, &path);
}

// ---------------------------------------------------------------------
//  Fotograma completo en el instante t
// ---------------------------------------------------------------------
// Rectángulo de la capa (sin animación) en píxeles de un vídeo W×H
static RectD OverlayRect(const Overlay& o, int fw, int fh, int W, int H) {
    bool sw = o.rotate == 90 || o.rotate == 270;
    int iw = sw ? fh : fw, ih = sw ? fw : fh;
    double w = std::max(4.0, (double)o.scale * W), h = w * ih / std::max(1, iw);
    return { o.x * W - w / 2, o.y * H - h / 2, w, h };
}
static RectD OverlayBoundsN(const Overlay& o, int W, int H) {   // en 0..1
    MediaP m = MediaById(o.media);
    int fw = m && m->w ? m->w : 16, fh = m && m->h ? m->h : 9;
    RectD r = OverlayRect(o, fw, fh, W, H);
    return { r.x / W, r.y / H, r.w / W, r.h / H };
}
// Pega src (ya escalado) en dst con opacidad y croma
static void BlendLayer(Dib& dst, const Dib& src, int dx, int dy, int alpha, int chroma, int tol) {
    int x0 = std::max(0, dx), y0 = std::max(0, dy), x1 = std::min(dst.w, dx + src.w), y1 = std::min(dst.h, dy + src.h);
    if (x0 >= x1 || y0 >= y1 || alpha <= 0) return;
    int t0 = tol, t1 = tol + 40;
    ParallelRows(y0, y1, (size_t)(x1 - x0) * (y1 - y0), [&](int ya, int yb) {
        for (int y = ya; y < yb; ++y) {
            uint32_t* d = dst.px + (size_t)y * dst.w;
            const uint32_t* s = src.px + (size_t)(y - dy) * src.w - dx;
            for (int x = x0; x < x1; ++x) {
                uint32_t q = s[x];
                int r = (q >> 16) & 255, g = (q >> 8) & 255, b = q & 255;
                int a = alpha;
                if (chroma) {
                    int key = chroma == CK_GREEN ? g - std::max(r, b) : b - std::max(r, g);   // cuánto domina el color de fondo
                    if (key > t0) {
                        int k = key >= t1 ? 0 : 256 - (key - t0) * 256 / (t1 - t0);
                        a = a * k >> 8;
                        if (chroma == CK_GREEN) g = std::max(r, b); else b = std::max(r, g);   // quita el halo verde/azul
                    }
                }
                if (a <= 0) continue;
                uint32_t p = d[x];
                if (a >= 256) { d[x] = 0xFF000000 | (r << 16) | (g << 8) | b; continue; }
                int R = (((p >> 16) & 255) * (256 - a) + r * a) >> 8, G = (((p >> 8) & 255) * (256 - a) + g * a) >> 8, B = ((p & 255) * (256 - a) + b * a) >> 8;
                d[x] = 0xFF000000 | (R << 16) | (G << 8) | B;
            }
        }
    });
}
static void DrawOverlay(const Overlay& o, int idx, double t, Dib& out, DecoderSet& ds, Dib& tmp, Dib& rot) {
    double lt = t - o.start, d = o.Dur();
    if (lt < 0 || lt >= d) return;
    MediaP m = MediaById(o.media);
    if (!m || !m->ready || m->kind == MK_AUDIO) return;
    const Dib* f = ds.Frame(*m, 100 + idx, o.in + lt * o.speed);
    if (!f || !f->px) return;
    if (o.rotate) { Rotate(*f, rot, o.rotate); f = &rot; }
    RectD r = OverlayRect(o, f->w, f->h, out.w, out.h);
    double a = o.opacity, ai = std::min(0.4, d / 3), ao = std::min(0.3, d / 4);
    double kin = std::min(1.0, lt / std::max(0.01, ai)), kout = std::min(1.0, (d - lt) / std::max(0.01, ao));
    double e = kin * kin * (3 - 2 * kin);
    switch (o.anim) {
    case OA_FADE: a *= std::min(e, kout); break;
    case OA_ZOOM: { double s = 0.5 + 0.5 * e; r = { r.x + r.w * (1 - s) / 2, r.y + r.h * (1 - s) / 2, r.w * s, r.h * s }; a *= std::min(e, kout); break; }
    case OA_SLIDE: r.x -= (1 - e) * (r.x + r.w + 4); a *= kout; break;
    }
    int w = (int)std::lround(r.w), h = (int)std::lround(r.h);
    if (w < 2 || h < 2 || a <= 0.004) return;
    if (!tmp.Make(w, h)) return;
    DrawScaled(*f, 0, 0, f->w, f->h, tmp, 0, 0, w, h);
    if (o.border) {   // borde blanco
        int bw = std::max(2, w / 80);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (x < bw || y < bw || x >= w - bw || y >= h - bw) tmp.px[(size_t)y * w + x] = 0xFFFFFFFF;
    }
    BlendLayer(out, tmp, (int)std::lround(r.x), (int)std::lround(r.y), (int)(a * 256), o.chroma, o.tol);
}

struct Composer {
    Dib ovTmp, ovRot;
    DecoderSet ds;
    Dib a, b;
    Watermark wm;
};

static void Compose(const Project& p, double t, Dib& out, Composer& cp, bool watermark = true) {
    out.Clear(BgColor(p));
    double lt = 0;
    int i = p.ClipAt(t, &lt);
    int n = (int)p.clips.size();
    // ¿estamos dentro de una transición? (la tiene el clip que entra)
    int tk = -1;
    double prog = 0;
    for (int k : { i, i + 1 }) {
        if (k <= 0 || k >= n || p.clips[k].trans == TR_NONE) continue;
        double cut = p.ClipStart(k);
        double d = std::min({ p.clips[k].transDur, p.clips[k - 1].Dur(), p.clips[k].Dur() });
        if (d > 0.04 && t >= cut - d / 2 && t < cut + d / 2) { tk = k; prog = (t - (cut - d / 2)) / d; break; }
    }
    if (tk > 0) {
        cp.a.Make(out.w, out.h);
        cp.b.Make(out.w, out.h);
        ComposeClip(p, tk - 1, t - p.ClipStart(tk - 1), cp.a, cp.ds, (tk - 1) & 1);
        ComposeClip(p, tk, t - p.ClipStart(tk), cp.b, cp.ds, tk & 1);
        double e = prog * prog * (3 - 2 * prog);   // suavizado
        switch (p.clips[tk].trans) {
        case TR_FADEBLACK:
            if (prog < 0.5) { out.CopyFrom(cp.a); Dim(out, 1 - prog * 2); }
            else { out.CopyFrom(cp.b); Dim(out, prog * 2 - 1); }
            break;
        case TR_CROSS: BlendInto(out, cp.a, cp.b, e); break;
        case TR_SLIDE:
            DrawScaled(cp.a, 0, 0, cp.a.w, cp.a.h, out, -e * out.w, 0, out.w, out.h);
            DrawScaled(cp.b, 0, 0, cp.b.w, cp.b.h, out, (1 - e) * out.w, 0, out.w, out.h);
            break;
        case TR_ZOOM: {
            double z = 1 + 0.5 * e;
            out.Clear(BgColor(p));
            DrawScaled(cp.a, 0, 0, cp.a.w, cp.a.h, out, (out.w - out.w * z) / 2, (out.h - out.h * z) / 2, out.w * z, out.h * z);
            DrawScaled(cp.b, 0, 0, cp.b.w, cp.b.h, out, 0, 0, out.w, out.h, (int)(e * 256));
            break;
        }
        }
    } else if (i >= 0) {
        ComposeClip(p, i, lt, out, cp.ds, i & 1);
    }
    for (int k = 0; k < (int)p.overlays.size(); ++k) DrawOverlay(p.overlays[k], k, t, out, cp.ds, cp.ovTmp, cp.ovRot);
    for (auto& ti : p.texts) DrawTextItem(ti, t, out);
    if (watermark && p.watermark) cp.wm.Draw(out);
}

// ---------------------------------------------------------------------
//  Audio: mezcla de los clips y la música en [t0, t0 + frames/48000)
// ---------------------------------------------------------------------
static void MixAudio(const Project& p, double t0, int frames, int16_t* out) {
    std::vector<float> acc((size_t)frames * 2, 0.0f);
    double t1 = t0 + frames / 48000.0, s = 0;
    for (auto& c : p.clips) {
        double d = c.Dur(), e = s + d;
        if (e > t0 && s < t1 && !c.mute && c.vol > 0) {
            MediaP m = MediaById(c.media);
            if (m && m->ready && m->hasAudio && !m->pcm.empty()) {
                size_t total = m->pcm.size() / 2;
                for (int f = 0; f < frames; ++f) {
                    double t = t0 + f / 48000.0;
                    if (t < s || t >= e) continue;
                    size_t idx = (size_t)((c.in + (t - s) * c.speed) * 48000);
                    if (idx >= total) continue;
                    double g = c.vol * std::min(1.0, std::min((t - s) / 0.006, (e - t) / 0.006));
                    acc[f * 2] += (float)(m->pcm[idx * 2] * g);
                    acc[f * 2 + 1] += (float)(m->pcm[idx * 2 + 1] * g);
                }
            }
        }
        s = e;
    }
    for (auto& o : p.overlays) {
        double st = o.start, e = o.start + o.Dur();
        if (e <= t0 || st >= t1 || o.mute || o.vol <= 0) continue;
        MediaP m = MediaById(o.media);
        if (!m || !m->ready || !m->hasAudio || m->pcm.empty()) continue;
        size_t total = m->pcm.size() / 2;
        for (int f = 0; f < frames; ++f) {
            double t = t0 + f / 48000.0;
            if (t < st || t >= e) continue;
            size_t idx = (size_t)((o.in + (t - st) * o.speed) * 48000);
            if (idx >= total) continue;
            double g = o.vol * std::min(1.0, std::min((t - st) / 0.006, (e - t) / 0.006));
            acc[f * 2] += (float)(m->pcm[idx * 2] * g);
            acc[f * 2 + 1] += (float)(m->pcm[idx * 2 + 1] * g);
        }
    }
    for (auto& a : p.audios) {
        double st = a.start, e = a.start + a.Dur();
        if (e <= t0 || st >= t1 || a.vol <= 0) continue;
        MediaP m = MediaById(a.media);
        if (!m || !m->ready || m->pcm.empty()) continue;
        size_t total = m->pcm.size() / 2;
        for (int f = 0; f < frames; ++f) {
            double t = t0 + f / 48000.0;
            if (t < st || t >= e) continue;
            size_t idx = (size_t)((a.in + (t - st)) * 48000);
            if (idx >= total) continue;
            double g = a.vol * std::min(1.0, std::min((t - st) / 0.006, (e - t) / 0.006));
            if (a.fadeIn > 0) g *= std::min(1.0, (t - st) / a.fadeIn);
            if (a.fadeOut > 0) g *= std::min(1.0, (e - t) / a.fadeOut);
            acc[f * 2] += (float)(m->pcm[idx * 2] * g);
            acc[f * 2 + 1] += (float)(m->pcm[idx * 2 + 1] * g);
        }
    }
    for (size_t i = 0; i < acc.size(); ++i) {
        float v = acc[i];
        if (v > 30000 || v < -30000) v = (float)(32767 * tanh(v / 32767.0));   // recorte suave
        out[i] = (int16_t)std::max(-32768.0f, std::min(32767.0f, v));
    }
}

// ---------------------------------------------------------------------
//  Guardar / abrir (.evproj, texto UTF-8)
// ---------------------------------------------------------------------
static std::wstring EscapeText(const std::wstring& s) {
    std::wstring r;
    for (wchar_t c : s) { if (c == L'\\') r += L"\\\\"; else if (c == L'\n') r += L"\\n"; else if (c == L'\r') continue; else r += c; }
    return r;
}
static std::wstring UnescapeText(const std::wstring& s) {
    std::wstring r;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\\' && i + 1 < s.size()) { ++i; r += s[i] == L'n' ? L"\r\n" : std::wstring(1, s[i]); }
        else r += s[i];
    }
    return r;
}
static std::wstring SaveProjectText(const Project& p) {
    std::wstring o = L"EVPROJ 1\n";
    o += Fmt(L"proyecto %d %d %d %d %d\n", p.W, p.H, p.fps, p.bg, p.watermark ? 1 : 0);
    std::set<int> used;
    for (auto& c : p.clips) used.insert(c.media);
    for (auto& a : p.audios) used.insert(a.media);
    for (auto& o : p.overlays) used.insert(o.media);
    for (int id : used) if (MediaP m = MediaById(id)) o += Fmt(L"medio %d ", id) + m->path + L"\n";
    for (auto& c : p.clips)
        o += Fmt(L"clip %d %.4f %.4f %.4f %.3f %d %d %.4f %.4f %.4f %d %d %d %d %d %d %d %d %.3f\n", c.media, c.in, c.out, c.speed, c.vol, c.mute, c.fit, c.zoom, c.px, c.py, c.rotate,
                 c.flt.bright, c.flt.contrast, c.flt.sat, c.flt.warmth, c.flt.vignette, c.flt.preset, c.trans, c.transDur);
    for (auto& t : p.texts)
        o += Fmt(L"texto %.4f %.4f %d %.4f %u %d %d %d %.4f %.4f %d ", t.start, t.dur, t.font, t.size, (unsigned)t.color, t.bold, t.outline, t.box, t.x, t.y, t.anim) + EscapeText(t.text) + L"\n";
    for (auto& v : p.overlays)
        o += Fmt(L"superpos %d %.4f %.4f %.4f %.4f %.3f %d %.4f %.4f %.4f %.3f %d %d %d %d %d\n", v.media, v.start, v.in, v.out, v.speed, v.vol, v.mute, v.x, v.y, v.scale, v.opacity, v.rotate, v.anim, v.chroma, v.tol, v.border);
    for (auto& a : p.audios) o += Fmt(L"audio %d %.4f %.4f %.4f %.3f %.3f %.3f\n", a.media, a.start, a.in, a.out, a.vol, a.fadeIn, a.fadeOut);
    return o;
}
// ids: id del archivo en el proyecto -> MediaP registrado (sin cargar)
static bool LoadProjectText(const std::wstring& text, Project& p, std::vector<MediaP>& toLoad, std::wstring& err) {
    p = Project();
    std::map<int, int> remap;
    auto lines = SplitLines(text);
    if (lines.empty() || lines[0].rfind(L"EVPROJ", 0) != 0) { err = L"no es un proyecto del Editor"; return false; }
    for (auto& l : lines) {
        if (l.rfind(L"proyecto ", 0) == 0) { int wm = 1; swscanf(l.c_str() + 9, L"%d %d %d %d %d", &p.W, &p.H, &p.fps, &p.bg, &wm); p.watermark = wm != 0; }
        else if (l.rfind(L"medio ", 0) == 0) {
            int id = 0, pos = 0;
            if (swscanf(l.c_str() + 6, L"%d %n", &id, &pos) >= 1) {
                std::wstring path = l.substr(6 + pos);
                if (MediaP m = NewMedia(path)) { remap[id] = m->id; if (!m->ready && !m->failed) toLoad.push_back(m); }
                else err += L"No se encontró: " + path + L"\n";
            }
        } else if (l.rfind(L"clip ", 0) == 0) {
            VClip c;
            int mute = 0;
            swscanf(l.c_str() + 5, L"%d %lf %lf %lf %f %d %d %f %f %f %d %d %d %d %d %d %d %d %lf", &c.media, &c.in, &c.out, &c.speed, &c.vol, &mute, &c.fit, &c.zoom, &c.px, &c.py, &c.rotate,
                    &c.flt.bright, &c.flt.contrast, &c.flt.sat, &c.flt.warmth, &c.flt.vignette, &c.flt.preset, &c.trans, &c.transDur);
            c.mute = mute != 0;
            if (remap.count(c.media)) { c.media = remap[c.media]; if (c.speed <= 0) c.speed = 1; p.clips.push_back(c); }
        } else if (l.rfind(L"texto ", 0) == 0) {
            TextItem t;
            int b = 1, o = 1, bx = 0, pos = 0;
            unsigned col = 0xFFFFFF;
            if (swscanf(l.c_str() + 6, L"%lf %lf %d %f %u %d %d %d %f %f %d %n", &t.start, &t.dur, &t.font, &t.size, &col, &b, &o, &bx, &t.x, &t.y, &t.anim, &pos) >= 11) {
                t.color = col; t.bold = b != 0; t.outline = o != 0; t.box = bx != 0;
                t.text = UnescapeText(l.substr(6 + pos));
                p.texts.push_back(t);
            }
        } else if (l.rfind(L"superpos ", 0) == 0) {
            Overlay v;
            int mute = 0, border = 0;
            swscanf(l.c_str() + 9, L"%d %lf %lf %lf %lf %f %d %f %f %f %f %d %d %d %d %d", &v.media, &v.start, &v.in, &v.out, &v.speed, &v.vol, &mute, &v.x, &v.y, &v.scale, &v.opacity, &v.rotate, &v.anim, &v.chroma, &v.tol, &border);
            v.mute = mute != 0; v.border = border != 0;
            if (v.speed <= 0) v.speed = 1;
            if (remap.count(v.media)) { v.media = remap[v.media]; p.overlays.push_back(v); }
        } else if (l.rfind(L"audio ", 0) == 0) {
            AudioItem a;
            swscanf(l.c_str() + 6, L"%d %lf %lf %lf %f %lf %lf", &a.media, &a.start, &a.in, &a.out, &a.vol, &a.fadeIn, &a.fadeOut);
            if (remap.count(a.media)) { a.media = remap[a.media]; p.audios.push_back(a); }
        }
    }
    if (p.W < 16 || p.H < 16 || p.W > 4096 || p.H > 4096) { p.W = 1080; p.H = 1920; }
    p.W &= ~1; p.H &= ~1;
    if (p.fps < 10 || p.fps > 120) p.fps = 30;
    return true;
}
