// =====================================================================
//  avatar.h - Avatares animados (GDI+): siguen tu cabeza, abren la boca
//  con tu voz y parpadean solos.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "comun.h"
#include <algorithm>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>

using namespace Gdiplus;

enum { AV_HACKER, AV_ROBOT, AV_GATO, AV_ALIEN, AV_CALAVERA, AV_FANTASMA, AV_OJO, AV_CUSTOM, AV_COUNT };
static const wchar_t* kAvatarNames[AV_COUNT] = { L"Hacker", L"Robot", L"Gato", L"Alien", L"Calavera", L"Fantasma", L"Ojo Tío", L"Mis imágenes" };
enum { BG_VERDE, BG_AZUL, BG_WALL, BG_CAMBLUR, BG_CAMARA, BG_NEGRO, BG_MORADO, BG_COUNT };
static const wchar_t* kBgNames[BG_COUNT] = { L"Verde croma (para OBS)", L"Azul croma", L"Wallpaper Tío Sistemas", L"Mi cámara difuminada",
                                              L"Mi cámara (máscara sobre la cara)", L"Negro", L"Degradado morado" };

struct AvatarState {
    float mouth = 0;      // 0..1
    float blink = 0;      // 0 abierto .. 1 cerrado
    float lookX = 0, lookY = 0;
    float t = 0;          // segundos
    float level = 0;      // voz 0..1
};

static Color C(COLORREF c, BYTE a = 255) { return Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }
static Color CA(int r, int g, int b, int a = 255) { return Color((BYTE)a, (BYTE)r, (BYTE)g, (BYTE)b); }

static void Glow(Graphics& g, float x, float y, float rx, float ry, Color c, int layers = 5) {
    for (int i = layers; i >= 1; --i) {
        float k = 1 + i * 0.35f;
        SolidBrush b(Color((BYTE)(c.GetA() * 0.12f), c.GetR(), c.GetG(), c.GetB()));
        g.FillEllipse(&b, x - rx * k, y - ry * k, 2 * rx * k, 2 * ry * k);
    }
    SolidBrush b(c);
    g.FillEllipse(&b, x - rx, y - ry, 2 * rx, 2 * ry);
}
static void RoundRect(GraphicsPath& p, float x, float y, float w, float h, float r) {
    p.AddArc(x, y, 2 * r, 2 * r, 180, 90);
    p.AddArc(x + w - 2 * r, y, 2 * r, 2 * r, 270, 90);
    p.AddArc(x + w - 2 * r, y + h - 2 * r, 2 * r, 2 * r, 0, 90);
    p.AddArc(x, y + h - 2 * r, 2 * r, 2 * r, 90, 90);
    p.CloseFigure();
}
static float Eq(float t, int i, float lv) {   // altura de barra tipo ecualizador
    return std::max(0.08f, lv * (0.55f + 0.45f * sinf(t * 17 + i * 1.7f) * sinf(t * 7.3f + i * 0.9f)));
}

// Imágenes del avatar personalizado y del logo
static Bitmap* g_logoBmp = nullptr;
static Bitmap* g_custom[3] = {};   // 0 boca cerrada, 1 boca abierta, 2 ojos cerrados

static void DrawHacker(Graphics& g, const AvatarState& s) {
    // hombros
    GraphicsPath body;
    body.AddBezier(-240.f, 330.f, -230.f, 210.f, -120.f, 175.f, 0.f, 175.f);
    body.AddBezier(0.f, 175.f, 120.f, 175.f, 230.f, 210.f, 240.f, 330.f);
    body.CloseFigure();
    LinearGradientBrush bb(PointF(0, 170), PointF(0, 330), CA(34, 37, 46), CA(10, 11, 15));
    g.FillPath(&bb, &body);
    // capucha
    GraphicsPath hood;
    hood.AddBezier(0.f, -215.f, 150.f, -215.f, 205.f, -80.f, 195.f, 60.f);
    hood.AddBezier(195.f, 60.f, 188.f, 160.f, 120.f, 215.f, 0.f, 220.f);
    hood.AddBezier(0.f, 220.f, -120.f, 215.f, -188.f, 160.f, -195.f, 60.f);
    hood.AddBezier(-195.f, 60.f, -205.f, -80.f, -150.f, -215.f, 0.f, -215.f);
    LinearGradientBrush hb(PointF(-200, -200), PointF(200, 220), CA(48, 52, 64), CA(14, 15, 20));
    g.FillPath(&hb, &hood);
    Pen hp(CA(70, 76, 92), 3);
    g.DrawPath(&hp, &hood);
    // hueco oscuro de la cara
    GraphicsPath face;
    face.AddEllipse(-122.f, -125.f, 244.f, 285.f);
    PathGradientBrush fb(&face);
    fb.SetCenterColor(CA(3, 4, 6));
    Color sc[1] = { CA(18, 20, 26) };
    int n = 1;
    fb.SetSurroundColors(sc, &n);
    g.FillPath(&fb, &face);
    // ojos LED
    float eh = 15 * (1 - s.blink) + 2;
    Color green = CA(80, 255, 140);
    for (int k = -1; k <= 1; k += 2) Glow(g, k * 50 + s.lookX * 14, -10 + s.lookY * 10, 27, eh, green, 6);
    // boca: ecualizador
    for (int i = 0; i < 9; ++i) {
        float h = 6 + 46 * Eq(s.t, i, s.mouth);
        SolidBrush b(CA(80, 255, 140, 230));
        g.FillRectangle(&b, -63 + i * 14.f, 80 - h / 2, 9.f, h);
    }
}
static void DrawRobot(Graphics& g, const AvatarState& s) {
    // cuello y antena
    SolidBrush neck(CA(70, 78, 92));
    g.FillRectangle(&neck, -50.f, 120.f, 100.f, 70.f);
    Pen ant(CA(150, 160, 175), 7);
    g.DrawLine(&ant, 0.f, -150.f, 0.f, -205.f);
    Glow(g, 0, -215, 16, 16, CA(255, 70, 90, (BYTE)(160 + 95 * std::min(1.0f, s.level * 3))), 5);
    // cabeza
    GraphicsPath head;
    RoundRect(head, -165, -155, 330, 285, 48);
    LinearGradientBrush hb(PointF(0, -155), PointF(0, 130), CA(190, 198, 210), CA(95, 104, 120));
    g.FillPath(&hb, &head);
    Pen hp(CA(45, 50, 60), 5);
    g.DrawPath(&hp, &head);
    // orejas / tornillos
    SolidBrush bolt(CA(120, 128, 142));
    g.FillEllipse(&bolt, -195.f, -40.f, 34.f, 70.f);
    g.FillEllipse(&bolt, 161.f, -40.f, 34.f, 70.f);
    // visor
    GraphicsPath vis;
    RoundRect(vis, -130, -100, 260, 110, 40);
    SolidBrush vb(CA(18, 22, 30));
    g.FillPath(&vb, &vis);
    Color cyan = CA(90, 215, 255);
    for (int k = -1; k <= 1; k += 2) {
        float x = k * 62.f + s.lookX * 16, y = -45 + s.lookY * 10;
        float ry = 30 * (1 - s.blink) + 3;
        Glow(g, x, y, 30, ry, cyan, 5);
        SolidBrush pu(CA(230, 250, 255));
        if (s.blink < 0.5f) g.FillEllipse(&pu, x - 9, y - 9, 18.f, 18.f);
    }
    // boca: rejilla
    GraphicsPath mo;
    RoundRect(mo, -90, 35, 180, 62, 14);
    SolidBrush mb(CA(25, 28, 36));
    g.FillPath(&mb, &mo);
    for (int i = 0; i < 8; ++i) {
        float h = 8 + 44 * Eq(s.t, i, s.mouth);
        SolidBrush b(CA(90, 215, 255, 235));
        g.FillRectangle(&b, -78 + i * 20.f, 66 - h / 2, 12.f, h);
    }
}
static void DrawGato(Graphics& g, const AvatarState& s) {
    Color fur = CA(240, 160, 64), dark = CA(190, 110, 30), pink = CA(255, 150, 170);
    SolidBrush fb(fur), db(dark), pb(pink);
    PointF earL[3] = { PointF(-150, -60), PointF(-125, -215), PointF(-40, -125) };
    PointF earR[3] = { PointF(150, -60), PointF(125, -215), PointF(40, -125) };
    g.FillPolygon(&fb, earL, 3); g.FillPolygon(&fb, earR, 3);
    PointF inL[3] = { PointF(-128, -85), PointF(-118, -175), PointF(-65, -122) };
    PointF inR[3] = { PointF(128, -85), PointF(118, -175), PointF(65, -122) };
    g.FillPolygon(&pb, inL, 3); g.FillPolygon(&pb, inR, 3);
    GraphicsPath head;
    head.AddEllipse(-175.f, -150.f, 350.f, 300.f);
    PathGradientBrush hg(&head);
    hg.SetCenterColor(CA(255, 190, 100));
    Color sc[1] = { fur };
    int n = 1;
    hg.SetSurroundColors(sc, &n);
    g.FillPath(&hg, &head);
    // rayas
    Pen st(dark, 10);
    st.SetStartCap(LineCapRound); st.SetEndCap(LineCapRound);
    g.DrawLine(&st, 0.f, -145.f, 0.f, -100.f);
    g.DrawLine(&st, -40.f, -140.f, -30.f, -105.f);
    g.DrawLine(&st, 40.f, -140.f, 30.f, -105.f);
    // hocico
    SolidBrush mz(CA(255, 225, 190));
    g.FillEllipse(&mz, -85.f, 20.f, 90.f, 75.f);
    g.FillEllipse(&mz, -5.f, 20.f, 90.f, 75.f);
    // ojos
    for (int k = -1; k <= 1; k += 2) {
        float x = k * 68.f, y = -30;
        float ry = 34 * (1 - s.blink) + 2;
        SolidBrush eb(CA(120, 220, 90));
        g.FillEllipse(&eb, x - 34, y - ry, 68.f, 2 * ry);
        if (s.blink < 0.6f) {
            SolidBrush pu(CA(15, 15, 15));
            g.FillEllipse(&pu, x - 8 + s.lookX * 12, y - ry * 0.85f, 16.f, 2 * ry * 0.85f);
            SolidBrush hl(CA(255, 255, 255, 220));
            g.FillEllipse(&hl, x + 8, y - 18, 10.f, 10.f);
        }
        Pen lid(dark, 4);
        g.DrawEllipse(&lid, x - 34, y - ry, 68.f, 2 * ry);
    }
    // nariz y boca
    PointF nose[3] = { PointF(-18, 22), PointF(18, 22), PointF(0, 40) };
    g.FillPolygon(&pb, nose, 3);
    float mo = s.mouth;
    if (mo > 0.06f) {
        SolidBrush m(CA(120, 30, 40));
        g.FillEllipse(&m, -28.f, 48.f, 56.f, 12 + 60 * mo);
        SolidBrush tg(CA(255, 120, 140));
        g.FillEllipse(&tg, -18.f, 48 + 30 * mo, 36.f, 8 + 26 * mo);
    }
    Pen mp(CA(90, 40, 20), 4);
    mp.SetStartCap(LineCapRound); mp.SetEndCap(LineCapRound);
    g.DrawArc(&mp, -40.f, 30.f, 40.f, 34.f, 10, 160);
    g.DrawArc(&mp, 0.f, 30.f, 40.f, 34.f, 10, 160);
    // bigotes
    Pen wh(CA(255, 255, 255, 210), 3);
    for (int k = -1; k <= 1; k += 2)
        for (int i = 0; i < 3; ++i) g.DrawLine(&wh, k * 85.f, 55.f + i * 14, k * 185.f, 35.f + i * 26);
}
static void DrawAlien(Graphics& g, const AvatarState& s) {
    GraphicsPath head;
    head.AddBezier(0.f, -200.f, 170.f, -200.f, 205.f, -60.f, 150.f, 40.f);
    head.AddBezier(150.f, 40.f, 100.f, 130.f, 40.f, 190.f, 0.f, 190.f);
    head.AddBezier(0.f, 190.f, -40.f, 190.f, -100.f, 130.f, -150.f, 40.f);
    head.AddBezier(-150.f, 40.f, -205.f, -60.f, -170.f, -200.f, 0.f, -200.f);
    LinearGradientBrush hb(PointF(-150, -200), PointF(150, 190), CA(150, 240, 130), CA(60, 160, 80));
    g.FillPath(&hb, &head);
    Pen hp(CA(30, 90, 45), 4);
    g.DrawPath(&hp, &head);
    for (int k = -1; k <= 1; k += 2) {
        GraphicsState st = g.Save();
        g.TranslateTransform(k * 72.f + s.lookX * 8, -10.f + s.lookY * 6);
        g.RotateTransform(k * 28.f);
        float ry = 58 * (1 - s.blink) + 3;
        SolidBrush eb(CA(8, 10, 14));
        g.FillEllipse(&eb, -36.f, -ry, 72.f, 2 * ry);
        if (s.blink < 0.5f) {
            SolidBrush hl(CA(255, 255, 255, 200));
            g.FillEllipse(&hl, -18.f, -ry * 0.6f, 16.f, 22.f);
            SolidBrush hl2(CA(160, 255, 200, 90));
            g.FillEllipse(&hl2, -10.f, ry * 0.2f, 20.f, 14.f);
        }
        g.Restore(st);
    }
    SolidBrush m(CA(25, 60, 30));
    float mh = 6 + 46 * s.mouth;
    g.FillEllipse(&m, -22.f, 118 - mh / 2, 44.f, mh);
}
static void DrawCalavera(Graphics& g, const AvatarState& s) {
    Color bone = CA(236, 230, 214);
    SolidBrush bb(bone);
    GraphicsPath cr;
    cr.AddEllipse(-165.f, -195.f, 330.f, 290.f);
    LinearGradientBrush cg(PointF(0, -195), PointF(0, 100), CA(250, 246, 235), CA(200, 192, 172));
    g.FillPath(&cg, &cr);
    g.FillRectangle(&bb, -105.f, 40.f, 210.f, 60.f);
    // mandíbula (baja con la voz)
    float jd = 48 * s.mouth;
    GraphicsPath jaw;
    RoundRect(jaw, -100, 95 + jd, 200, 85, 30);
    g.FillPath(&cg, &jaw);
    SolidBrush gap(CA(10, 8, 8));
    g.FillRectangle(&gap, -95.f, 95.f, 190.f, jd + 4);
    Pen tooth(CA(120, 110, 95), 3);
    for (int i = -3; i <= 3; ++i) { g.DrawLine(&tooth, i * 26.f, 72.f, i * 26.f, 100.f); g.DrawLine(&tooth, i * 26.f, 95 + jd, i * 26.f, 125 + jd); }
    g.DrawLine(&tooth, -95.f, 98.f, 95.f, 98.f);
    // cuencas
    SolidBrush hole(CA(15, 10, 12));
    for (int k = -1; k <= 1; k += 2) {
        GraphicsPath eye;
        eye.AddEllipse(k * 62.f - 45, -70.f, 90.f, 82 * (1 - 0.7f * s.blink) + 10);
        g.FillPath(&hole, &eye);
        if (s.blink < 0.6f) Glow(g, k * 62.f + s.lookX * 12, -30 + s.lookY * 8, 9, 9, CA(255, 60, 60), 6);
    }
    PointF nose[4] = { PointF(0, 20), PointF(-20, 55), PointF(0, 48), PointF(20, 55) };
    g.FillPolygon(&hole, nose, 4);
}
static void DrawFantasma(Graphics& g, const AvatarState& s) {
    GraphicsPath p;
    p.StartFigure();
    p.AddArc(-160.f, -210.f, 320.f, 320.f, 180, 180);
    float yb = 190;
    int waves = 5;
    float wdt = 320.f / waves;
    p.AddLine(160.f, -50.f, 160.f, yb);
    for (int i = 0; i < waves; ++i) {
        float x0 = 160 - i * wdt, x1 = x0 - wdt;
        float off = 18 * sinf(s.t * 3 + i);
        p.AddBezier(x0, yb + off, x0 - wdt * 0.3f, yb + 45 + off, x1 + wdt * 0.3f, yb + 45 - off, x1, yb - off);
    }
    p.AddLine(-160.f, yb, -160.f, -50.f);
    p.CloseFigure();
    PathGradientBrush gb(&p);
    gb.SetCenterColor(CA(255, 255, 255, 245));
    Color sc[1] = { CA(205, 215, 255, 215) };
    int n = 1;
    gb.SetSurroundColors(sc, &n);
    for (int i = 4; i >= 1; --i) {
        Pen gl(CA(190, 210, 255, 25), i * 10.f);
        g.DrawPath(&gl, &p);
    }
    g.FillPath(&gb, &p);
    SolidBrush blk(CA(25, 25, 40));
    for (int k = -1; k <= 1; k += 2) {
        float ry = 34 * (1 - s.blink) + 3;
        g.FillEllipse(&blk, k * 58.f - 24 + s.lookX * 10, -55 - ry + s.lookY * 8, 48.f, 2 * ry);
    }
    float mh = 14 + 80 * s.mouth;
    g.FillEllipse(&blk, -28.f, 40.f, 56.f, mh);
}
static void DrawOjo(Graphics& g, const AvatarState& s) {
    float pulse = 1 + 0.12f * std::min(1.0f, s.mouth);
    int nb = 48;
    for (int i = 0; i < nb; ++i) {
        float a = i * 2 * 3.14159f / nb + s.t * 0.4f;
        float h = 14 + 70 * Eq(s.t, i, s.mouth);
        float r0 = 185 * pulse;
        Pen p(CA(190, 110, 255, 200), 7);
        p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
        g.DrawLine(&p, cosf(a) * r0, sinf(a) * r0, cosf(a) * (r0 + h), sinf(a) * (r0 + h));
    }
    for (int i = 5; i >= 1; --i) {
        SolidBrush gl(CA(190, 110, 255, 18));
        float r = 175 * pulse + i * 10;
        g.FillEllipse(&gl, -r, -r, 2 * r, 2 * r);
    }
    GraphicsPath c;
    float r = 170 * pulse;
    c.AddEllipse(-r, -r, 2 * r, 2 * r);
    SolidBrush bg(CA(15, 10, 25));
    g.FillPath(&bg, &c);
    if (g_logoBmp) {
        Region old;
        g.GetClip(&old);
        g.SetClip(&c);
        g.DrawImage(g_logoBmp, -r, -r, 2 * r, 2 * r);
        g.SetClip(&old);
    }
    Pen ring(CA(190, 110, 255), 6);
    g.DrawEllipse(&ring, -r, -r, 2 * r, 2 * r);
    if (s.blink > 0.05f) {   // párpado
        SolidBrush lid(CA(15, 10, 25, (BYTE)(230 * s.blink)));
        g.FillEllipse(&lid, -r, -r, 2 * r, 2 * r);
    }
}
static void DrawCustom(Graphics& g, const AvatarState& s) {
    Bitmap* b = g_custom[0];
    if (s.mouth > 0.18f && g_custom[1]) b = g_custom[1];
    if (s.blink > 0.5f && g_custom[2] && !(s.mouth > 0.18f && g_custom[1])) b = g_custom[2];
    if (!b) {
        Pen p(CA(190, 110, 255), 6);
        p.SetDashStyle(DashStyleDash);
        g.DrawEllipse(&p, -170.f, -170.f, 340.f, 340.f);
        FontFamily ff(L"Segoe UI");
        Font f(&ff, 30, FontStyleBold, UnitPixel);
        SolidBrush tb(CA(226, 231, 239));
        StringFormat sf;
        sf.SetAlignment(StringAlignmentCenter);
        sf.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(L"Carga tus PNG\n(boca cerrada,\nboca abierta)", -1, &f, RectF(-170, -170, 340, 340), &sf, &tb);
        return;
    }
    float w = (float)b->GetWidth(), h = (float)b->GetHeight();
    float sc = 400 / std::max(w, h);
    float bounce = -10 * s.mouth;
    g.DrawImage(b, -w * sc / 2, -h * sc / 2 + bounce, w * sc, h * sc);
}
static void DrawAvatar(Graphics& g, int kind, float cx, float cy, float size, float rollRad, const AvatarState& s) {
    GraphicsState st = g.Save();
    g.TranslateTransform(cx, cy);
    g.RotateTransform(rollRad * 57.2958f);
    float k = size / 400.0f;
    g.ScaleTransform(k, k);
    switch (kind) {
    case AV_HACKER: DrawHacker(g, s); break;
    case AV_ROBOT: DrawRobot(g, s); break;
    case AV_GATO: DrawGato(g, s); break;
    case AV_ALIEN: DrawAlien(g, s); break;
    case AV_CALAVERA: DrawCalavera(g, s); break;
    case AV_FANTASMA: DrawFantasma(g, s); break;
    case AV_OJO: DrawOjo(g, s); break;
    default: DrawCustom(g, s); break;
    }
    g.Restore(st);
}

// ---------------------------------------------------------------------
//  Escena completa: fondo + avatar
// ---------------------------------------------------------------------
struct SceneIn {
    int avatar = AV_HACKER, bg = BG_VERDE;
    const Frame* cam = nullptr;     // cuadro de la cámara (ya en espejo si corresponde)
    bool mirror = true;
    bool faceFound = false;
    float faceX = 0.5f, faceY = 0.5f, faceSize = 0.3f, roll = 0;   // del seguimiento
    float calX = 0.5f, calY = 0.45f, calSize = 0.3f;
    float move = 1.0f, scale = 1.0f;
    bool credit = true;
    AvatarState st;
};
static Bitmap* g_wallBmp = nullptr;
static Bitmap* BitmapFromFrame(const Frame& f, bool mirror, int maxW) {
    int step = std::max(1, f.w / std::max(1, maxW));
    int w = f.w / step, h = f.h / step;
    Bitmap* b = new Bitmap(w, h, PixelFormat32bppRGB);
    BitmapData d;
    Rect r(0, 0, w, h);
    if (b->LockBits(&r, ImageLockModeWrite, PixelFormat32bppRGB, &d) == Ok) {
        for (int y = 0; y < h; ++y) {
            uint32_t* dst = (uint32_t*)((BYTE*)d.Scan0 + (size_t)y * d.Stride);
            const uint32_t* src = (const uint32_t*)&f.px[(size_t)(y * step) * f.w * 4];
            for (int x = 0; x < w; ++x) dst[x] = src[(mirror ? (w - 1 - x) : x) * step];
        }
        b->UnlockBits(&d);
    }
    return b;
}
static void DrawCover(Graphics& g, Image* img, int W, int H, RectF* outRect = nullptr) {
    float iw = (float)img->GetWidth(), ih = (float)img->GetHeight();
    float sc = std::max(W / iw, H / ih);
    RectF r((W - iw * sc) / 2, (H - ih * sc) / 2, iw * sc, ih * sc);
    g.DrawImage(img, r);
    if (outRect) *outRect = r;
}
static void RenderScene(Graphics& g, int W, int H, const SceneIn& in) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetInterpolationMode(InterpolationModeBilinear);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    RectF camRect(0, 0, (float)W, (float)H);
    bool haveCam = in.cam && !in.cam->px.empty();
    switch (in.bg) {
    case BG_VERDE: g.Clear(CA(0, 255, 0)); break;
    case BG_AZUL: g.Clear(CA(0, 71, 187)); break;
    case BG_NEGRO: g.Clear(CA(0, 0, 0)); break;
    case BG_MORADO: { LinearGradientBrush b(PointF(0, 0), PointF((float)W, (float)H), CA(40, 14, 70), CA(8, 10, 24)); g.FillRectangle(&b, 0, 0, W, H); break; }
    case BG_WALL:
        if (g_wallBmp) { g.SetInterpolationMode(InterpolationModeHighQualityBilinear); DrawCover(g, g_wallBmp, W, H); SolidBrush d(CA(0, 0, 0, 90)); g.FillRectangle(&d, 0, 0, W, H); }
        else g.Clear(CA(15, 17, 22));
        break;
    case BG_CAMBLUR:
        if (haveCam) {
            Bitmap* sm = BitmapFromFrame(*in.cam, in.mirror, 48);
            g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
            DrawCover(g, sm, W, H);
            delete sm;
            SolidBrush d(CA(0, 0, 0, 70));
            g.FillRectangle(&d, 0, 0, W, H);
        } else g.Clear(CA(15, 17, 22));
        break;
    case BG_CAMARA:
        if (haveCam) {
            Bitmap* b = BitmapFromFrame(*in.cam, in.mirror, 960);
            DrawCover(g, b, W, H, &camRect);
            delete b;
        } else g.Clear(CA(15, 17, 22));
        break;
    }
    g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
    float base = std::min(W, H) * 0.54f * in.scale;
    float cx, cy, size;
    if (in.bg == BG_CAMARA && haveCam) {   // máscara pegada a la cara
        cx = camRect.X + in.faceX * camRect.Width;
        cy = camRect.Y + in.faceY * camRect.Height;
        size = in.faceSize * camRect.Width * 1.75f * in.scale;
    } else {
        float dx = in.faceFound ? (in.faceX - in.calX) : 0, dy = in.faceFound ? (in.faceY - in.calY) : 0;
        float zs = in.faceFound && in.calSize > 0.01f ? std::max(0.7f, std::min(1.45f, in.faceSize / in.calSize)) : 1.0f;
        cx = W / 2.0f + dx * W * 1.1f * in.move;
        cy = H * 0.52f + dy * H * 1.1f * in.move;
        size = base * (1 + (zs - 1) * 0.6f);
    }
    cy += sinf(in.st.t * 1.6f) * size * 0.012f - in.st.mouth * size * 0.02f;
    AvatarState s = in.st;
    if (in.faceFound) { s.lookX = std::max(-1.0f, std::min(1.0f, (in.faceX - in.calX) * 4)); s.lookY = std::max(-1.0f, std::min(1.0f, (in.faceY - in.calY) * 4)); }
    DrawAvatar(g, in.avatar, cx, cy, size, in.faceFound ? in.roll * in.move : sinf(in.st.t * 0.9f) * 0.04f, s);
    if (in.credit) {
        FontFamily ff(L"Segoe UI Semibold");
        Font f(&ff, std::max(12.0f, H * 0.022f), FontStyleRegular, UnitPixel);
        StringFormat sf;
        sf.SetAlignment(StringAlignmentFar);
        SolidBrush sh(CA(0, 0, 0, 140)), tb(CA(235, 225, 255, 230));
        RectF r(0, H - H * 0.05f, W - W * 0.02f, H * 0.05f);
        RectF r2 = r; r2.X += 2; r2.Y += 2;
        g.DrawString(L"Created by @tio.sistemas (TikTok)", -1, &f, r2, &sf, &sh);
        g.DrawString(L"Created by @tio.sistemas (TikTok)", -1, &f, r, &sf, &tb);
    }
}
