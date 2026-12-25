// =====================================================================
//  medios.h - Vídeos, fotos y audio importados
//  - Al importar: duración, tamaño, giro (vídeos de móvil), tira de
//    miniaturas, el audio entero en memoria (48 kHz estéreo 16 bits) y
//    su forma de onda.
//  - VDecoder: da el fotograma de cualquier instante (lee en orden y solo
//    salta cuando hace falta).
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "codificador.h"
#include <condition_variable>
#include <deque>

static const GUID kMF_MT_VIDEO_ROTATION = { 0xc380465d, 0x2271, 0x428c, { 0x9b, 0x83, 0xec, 0xea, 0x3b, 0x4a, 0x85, 0xc1 } };

enum MediaKind { MK_VIDEO, MK_IMAGE, MK_AUDIO };

struct Media {
    int id = 0;
    std::wstring path, name;
    MediaKind kind = MK_VIDEO;
    double dur = 0;          // segundos (fotos: 0 = sin límite)
    int w = 0, h = 0, rot = 0;
    bool hasAudio = false;
    std::atomic<bool> ready{ false }, failed{ false };
    std::wstring err;
    std::vector<int16_t> pcm;        // audio entero, 48 kHz estéreo
    std::vector<uint8_t> wave;       // pico cada 1/100 s (0..255)
    std::vector<std::unique_ptr<Dib>> thumbs;   // tira de miniaturas (alto 72)
    Dib image;                       // la foto completa
    Dib icon;                        // 160×90 para la biblioteca
    double Frames() const { return pcm.size() / 2.0; }
};
using MediaP = std::shared_ptr<Media>;

static std::mutex g_mediaMx;
static std::vector<MediaP> g_media;
static int g_nextMediaId = 1;

static MediaP MediaById(int id) {
    std::lock_guard<std::mutex> lk(g_mediaMx);
    for (auto& m : g_media) if (m->id == id) return m;
    return nullptr;
}
static MediaP MediaByPath(const std::wstring& p) {
    std::lock_guard<std::mutex> lk(g_mediaMx);
    for (auto& m : g_media) if (EqualsI(m->path, p)) return m;
    return nullptr;
}

static bool KindOf(const std::wstring& path, MediaKind& k) {
    std::wstring e = Lower(path.substr(path.find_last_of(L'.') == std::wstring::npos ? path.size() : path.find_last_of(L'.')));
    static const wchar_t* vids[] = { L".mp4", L".mov", L".m4v", L".mkv", L".avi", L".wmv", L".webm", L".3gp", L".ts", L".mts", L".m2ts", L".mpg", L".mpeg", L".flv" };
    static const wchar_t* imgs[] = { L".jpg", L".jpeg", L".png", L".bmp", L".gif", L".tif", L".tiff", L".jfif" };
    static const wchar_t* auds[] = { L".mp3", L".wav", L".m4a", L".aac", L".wma", L".flac", L".opus", L".ogg" };
    for (auto* x : vids) if (e == x) { k = MK_VIDEO; return true; }
    for (auto* x : imgs) if (e == x) { k = MK_IMAGE; return true; }
    for (auto* x : auds) if (e == x) { k = MK_AUDIO; return true; }
    return false;
}

// ---------------------------------------------------------------------
//  Decodificador de vídeo con búsqueda
// ---------------------------------------------------------------------
struct VDecoder {
    IMFSourceReader* rd = nullptr;
    int w = 0, h = 0, rot = 0;       // tamaño visible
    UINT32 allocH = 0;               // alto real del búfer (p. ej. 1088)
    LONG stride = 0;
    bool nv12 = false, bt709 = true;
    LONGLONG curTs = -1, curEnd = -1;
    bool eof = false;
    Dib raw, frame;
    VDecoder() = default;
    VDecoder(const VDecoder&) = delete;
    VDecoder& operator=(const VDecoder&) = delete;
    ~VDecoder() { if (rd) rd->Release(); }

    void ReadType() {
        IMFMediaType* cur = nullptr;
        if (FAILED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur))) return;
        UINT32 W = 0, H = 0;
        MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &W, &H);
        allocH = H;
        w = W; h = H;
        MFVideoArea ap = {};
        if (SUCCEEDED(cur->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, (UINT8*)&ap, sizeof(ap), nullptr)) && ap.Area.cx > 0 && ap.Area.cy > 0) { w = ap.Area.cx; h = ap.Area.cy; }
        UINT32 st = 0;
        stride = SUCCEEDED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &st)) ? (LONG)st : 0;
        if (!stride) stride = nv12 ? (LONG)W : (LONG)W * 4;
        UINT32 mtx = 0;
        bt709 = SUCCEEDED(cur->GetUINT32(MF_MT_YUV_MATRIX, &mtx)) ? mtx != MFVideoTransferMatrix_BT601 : h >= 720;
        cur->Release();
    }

    bool Open(const std::wstring& path, int rotation) {
        IMFAttributes* at = nullptr;
        MFCreateAttributes(&at, 2);
        at->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
        HRESULT hr = MFCreateSourceReaderFromURL(path.c_str(), at, &rd);
        at->Release();
        if (FAILED(hr)) { rd = nullptr; return false; }
        rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
        rd->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
        // NV12 es lo que da el decodificador: sin conversión en cada fotograma
        for (int pass = 0; pass < 2; ++pass) {
            IMFMediaType* mt = nullptr;
            MFCreateMediaType(&mt);
            mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            mt->SetGUID(MF_MT_SUBTYPE, pass == 0 ? MFVideoFormat_NV12 : MFVideoFormat_RGB32);
            hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, mt);
            mt->Release();
            if (SUCCEEDED(hr)) { nv12 = pass == 0; break; }
        }
        if (FAILED(hr)) { rd->Release(); rd = nullptr; return false; }
        rot = rotation;
        ReadType();
        return w > 0 && h > 0;
    }

    void FromNV12(const BYTE* p, LONG pitch, Dib& t) {
        const BYTE* Y = p;
        const BYTE* UV = p + (size_t)pitch * allocH;
        const int cr = bt709 ? 459 : 409, cgu = bt709 ? 55 : 100, cgv = bt709 ? 136 : 208, cb = bt709 ? 541 : 516;
        ParallelRows(0, h, (size_t)w * h, [&](int ya, int yb) {
            for (int y = ya; y < yb; ++y) {
                const BYTE* yr = Y + (size_t)pitch * y;
                const BYTE* uvr = UV + (size_t)pitch * (y >> 1);
                uint32_t* o = t.px + (size_t)y * w;
                for (int x = 0; x < w; ++x) {
                    int c = (yr[x] - 16) * 298, d = uvr[x & ~1] - 128, e = uvr[(x & ~1) + 1] - 128;
                    int r = (c + cr * e + 128) >> 8, g = (c - cgu * d - cgv * e + 128) >> 8, b = (c + cb * d + 128) >> 8;
                    r = r < 0 ? 0 : r > 255 ? 255 : r;
                    g = g < 0 ? 0 : g > 255 ? 255 : g;
                    b = b < 0 ? 0 : b > 255 ? 255 : b;
                    o[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
                }
            }
        });
    }

    bool Convert(IMFSample* s) {
        IMFMediaBuffer* b = nullptr;
        if (FAILED(s->GetBufferByIndex(0, &b))) return false;
        bool ok = false;
        Dib& target = rot ? raw : frame;
        if (target.Make(w, h)) {
            IMF2DBuffer* b2 = nullptr;
            BYTE* p = nullptr;
            LONG pitch = 0;
            bool locked2d = SUCCEEDED(b->QueryInterface(__uuidof(IMF2DBuffer), (void**)&b2)) && b2 && SUCCEEDED(b2->Lock2D(&p, &pitch));
            DWORD len = 0;
            if (!locked2d && SUCCEEDED(b->Lock(&p, nullptr, &len))) pitch = stride;
            else if (!locked2d) p = nullptr;
            if (p) {
                if (nv12) {
                    if (locked2d || (DWORD)(pitch * allocH * 3 / 2) <= len) { FromNV12(p, pitch, target); ok = true; }
                } else {
                    BYTE* base = pitch < 0 ? p + (size_t)(-pitch) * (h - 1) : p;
                    if (locked2d) base = p;
                    if (locked2d || (DWORD)(std::abs(pitch) * h) <= len) {
                        for (int y = 0; y < h; ++y) memcpy(target.px + (size_t)y * w, base + (LONGLONG)pitch * y, (size_t)w * 4);
                        for (size_t i = 0, n = (size_t)w * h; i < n; ++i) target.px[i] |= 0xFF000000;
                        ok = true;
                    }
                }
                if (locked2d) b2->Unlock2D(); else b->Unlock();
            }
            if (b2) b2->Release();
        }
        b->Release();
        if (ok && rot) Rotate(raw, frame, rot);
        return ok;
    }
    // Fotograma que se ve en el segundo t
    const Dib* Get(double t, bool keyOnly = false) {
        if (!rd) return nullptr;
        LONGLONG T = (LONGLONG)(std::max(0.0, t) * 1e7);
        if (frame.px && curTs >= 0 && T >= curTs && (T < curEnd || eof)) return &frame;
        bool seek = keyOnly || curTs < 0 || T < curTs || T > curEnd + 20000000;   // atrás o más de 2 s adelante
        if (seek) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            pv.vt = VT_I8;
            pv.hVal.QuadPart = T;
            rd->SetCurrentPosition(GUID_NULL, pv);
            eof = false;
        }
        IMFSample* held = nullptr;
        LONGLONG heldTs = 0, heldDur = 0;
        for (int i = 0; i < 2000; ++i) {
            DWORD flags = 0;
            LONGLONG ts = 0;
            IMFSample* s = nullptr;
            if (FAILED(rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &s)) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                if (s) s->Release();
                eof = true;
                break;
            }
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) ReadType();
            if (!s) continue;
            LONGLONG dur = 0;
            s->GetSampleDuration(&dur);
            if (dur <= 0) dur = 333333;
            if (ts + dur > T || (keyOnly && seek)) {   // este fotograma cubre T (o ya lo pasamos)
                if (held && ts > T + dur && heldTs <= T) { s->Release(); s = held; ts = heldTs; dur = heldDur; held = nullptr; }
                if (Convert(s)) { curTs = ts; curEnd = ts + dur; }
                s->Release();
                if (held) held->Release();
                return frame.px ? &frame : nullptr;
            }
            if (held) held->Release();
            held = s;
            heldTs = ts;
            heldDur = dur;
        }
        if (held) {   // fin del vídeo: el último fotograma
            if (Convert(held)) { curTs = heldTs; curEnd = heldTs + heldDur; }
            held->Release();
        }
        if (eof && frame.px && curTs < 0) curTs = 0;
        return frame.px ? &frame : nullptr;
    }
};

// ---------------------------------------------------------------------
//  Audio completo en memoria
// ---------------------------------------------------------------------
static bool DecodeAudio(const std::wstring& path, std::vector<int16_t>& out) {
    out.clear();
    IMFSourceReader* rd = nullptr;
    if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &rd))) return false;
    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (FAILED(rd->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE))) { rd->Release(); return false; }
    IMFMediaType* mt = nullptr;
    MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    mt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    mt->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    mt->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
    mt->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    mt->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
    mt->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 192000);
    HRESULT hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, mt);
    mt->Release();
    if (FAILED(hr)) {   // el lector no convierte: PCM tal cual y lo convertimos aquí
        MFCreateMediaType(&mt);
        mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        mt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        mt->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, mt);
        mt->Release();
        if (FAILED(hr)) { rd->Release(); return false; }
    }
    UINT32 rate = 48000, ch = 2;
    IMFMediaType* cur = nullptr;
    if (SUCCEEDED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &cur))) {
        cur->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
        cur->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
        cur->Release();
    }
    if (!ch) ch = 2;
    std::vector<int16_t> tmp;
    std::vector<int16_t>& dst = (rate == 48000 && ch == 2) ? out : tmp;
    for (;;) {
        DWORD flags = 0;
        IMFSample* s = nullptr;
        if (FAILED(rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &s)) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) { if (s) s->Release(); break; }
        if (!s) continue;
        IMFMediaBuffer* b = nullptr;
        if (SUCCEEDED(s->ConvertToContiguousBuffer(&b))) {
            BYTE* p = nullptr;
            DWORD len = 0;
            b->Lock(&p, nullptr, &len);
            dst.insert(dst.end(), (int16_t*)p, (int16_t*)p + len / 2);
            b->Unlock();
            b->Release();
        }
        s->Release();
        if (dst.size() > (size_t)48000 * 2 * 60 * 90) break;   // máx. 90 minutos
    }
    rd->Release();
    if (&dst == &tmp && !tmp.empty()) {   // a 48 kHz estéreo (lineal)
        size_t inFrames = tmp.size() / ch, outFrames = (size_t)((double)inFrames * 48000 / rate);
        out.resize(outFrames * 2);
        for (size_t i = 0; i < outFrames; ++i) {
            double pos = (double)i * rate / 48000;
            size_t a = (size_t)pos, b2 = std::min(a + 1, inFrames - 1);
            double f = pos - a;
            for (int c = 0; c < 2; ++c) {
                int sc = (int)std::min<UINT32>(c, ch - 1);
                out[i * 2 + c] = (int16_t)(tmp[a * ch + sc] * (1 - f) + tmp[b2 * ch + sc] * f);
            }
        }
    }
    return !out.empty();
}

// ---------------------------------------------------------------------
//  Fotos (con la orientación EXIF de los móviles)
// ---------------------------------------------------------------------
static bool LoadImageFile(const std::wstring& path, Dib& out) {
    using namespace Gdiplus;
    Bitmap src(path.c_str());
    if (src.GetLastStatus() != Ok || !src.GetWidth()) return false;
    UINT sz = src.GetPropertyItemSize(0x0112);
    if (sz) {
        std::vector<BYTE> buf(sz);
        auto* pi = (PropertyItem*)buf.data();
        if (src.GetPropertyItem(0x0112, sz, pi) == Ok && pi->value) {
            int o = *(USHORT*)pi->value;
            RotateFlipType rf = o == 3 ? Rotate180FlipNone : o == 6 ? Rotate90FlipNone : o == 8 ? Rotate270FlipNone : o == 2 ? RotateNoneFlipX : o == 4 ? Rotate180FlipX : o == 5 ? Rotate90FlipX : o == 7 ? Rotate270FlipX : RotateNoneFlipNone;
            if (rf != RotateNoneFlipNone) src.RotateFlip(rf);
        }
    }
    int W = src.GetWidth(), H = src.GetHeight();
    double sc = std::min(1.0, 2160.0 / std::max(W, H));
    int w = std::max(2, (int)(W * sc)) & ~1, h = std::max(2, (int)(H * sc)) & ~1;
    if (!out.Make(w, h)) return false;
    out.Clear(0xFF000000);
    Bitmap dst(w, h, w * 4, PixelFormat32bppRGB, (BYTE*)out.px);
    Graphics g(&dst);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.DrawImage(&src, Rect(0, 0, w, h));
    for (size_t i = 0, n = (size_t)w * h; i < n; ++i) out.px[i] |= 0xFF000000;
    return true;
}

static void MakeIcon(const Dib* frame, Dib& icon, MediaKind k) {
    icon.Make(160, 90);
    icon.Clear(0xFF161A22);
    if (frame && frame->px) {
        RectD r = PlaceRect(frame->w, frame->h, 160, 90, true);
        DrawScaled(*frame, 0, 0, frame->w, frame->h, icon, r.x, r.y, r.w, r.h);
    }
}

// Carga todo lo de un archivo (se llama en un hilo aparte)
static void LoadMedia(const MediaP& m) {
    if (m->kind == MK_IMAGE) {
        if (!LoadImageFile(m->path, m->image)) { m->err = L"no se pudo abrir la imagen"; m->failed = true; return; }
        m->w = m->image.w;
        m->h = m->image.h;
        m->dur = 0;
        auto t = std::make_unique<Dib>();
        int th = 72, tw = std::max(8, th * m->w / m->h);
        AreaDownscale(m->image, *t, tw, th);
        m->thumbs.push_back(std::move(t));
        MakeIcon(&m->image, m->icon, m->kind);
        m->ready = true;
        return;
    }
    // duración, tamaño y giro
    IMFSourceReader* rd = nullptr;
    if (FAILED(MFCreateSourceReaderFromURL(m->path.c_str(), nullptr, &rd))) { m->err = L"Windows no sabe abrir este archivo"; m->failed = true; return; }
    PROPVARIANT pv;
    PropVariantInit(&pv);
    if (SUCCEEDED(rd->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &pv))) m->dur = pv.uhVal.QuadPart / 1e7;
    PropVariantClear(&pv);
    IMFMediaType* nt = nullptr;
    bool hasVideo = false;
    if (SUCCEEDED(rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &nt))) {
        hasVideo = true;
        UINT32 W = 0, H = 0, r = 0;
        MFGetAttributeSize(nt, MF_MT_FRAME_SIZE, &W, &H);
        if (SUCCEEDED(nt->GetUINT32(kMF_MT_VIDEO_ROTATION, &r))) m->rot = (int)r;
        m->w = (m->rot == 90 || m->rot == 270) ? H : W;
        m->h = (m->rot == 90 || m->rot == 270) ? W : H;
        nt->Release();
    }
    IMFMediaType* na = nullptr;
    if (SUCCEEDED(rd->GetNativeMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &na))) { m->hasAudio = true; na->Release(); }
    rd->Release();
    if (m->kind == MK_VIDEO && !hasVideo) m->kind = MK_AUDIO;
    if (m->kind == MK_VIDEO && m->dur <= 0) { m->err = L"no se pudo leer la duración"; m->failed = true; return; }
    // miniaturas
    if (m->kind == MK_VIDEO) {
        VDecoder dec;
        if (!dec.Open(m->path, m->rot)) { m->err = L"no hay decodificador para este vídeo"; m->failed = true; return; }
        int n = std::max(1, std::min(24, (int)(m->dur / 1.5) + 1));
        for (int k = 0; k < n; ++k) {
            const Dib* f = dec.Get((k + 0.5) * m->dur / n, true);
            auto t = std::make_unique<Dib>();
            if (f) {
                int th = 72, tw = std::max(8, th * f->w / f->h);
                AreaDownscale(*f, *t, tw, th);
                if (k == 0) MakeIcon(f, m->icon, m->kind);
            }
            m->thumbs.push_back(std::move(t));
        }
        if (!m->icon.px) MakeIcon(nullptr, m->icon, m->kind);
    } else MakeIcon(nullptr, m->icon, m->kind);
    // audio
    if (m->hasAudio && DecodeAudio(m->path, m->pcm)) {
        size_t frames = m->pcm.size() / 2, blocks = frames / 480 + 1;
        m->wave.assign(blocks, 0);
        for (size_t b = 0; b < blocks; ++b) {
            int pk = 0;
            for (size_t i = b * 480; i < std::min(frames, (b + 1) * 480); ++i) pk = std::max(pk, std::max(std::abs((int)m->pcm[i * 2]), std::abs((int)m->pcm[i * 2 + 1])));
            m->wave[b] = (uint8_t)std::min(255.0, sqrt(pk / 32768.0) * 255);
        }
        if (m->kind == MK_AUDIO) m->dur = std::max(m->dur, frames / 48000.0);
    } else m->hasAudio = false;
    if (m->kind == MK_AUDIO && !m->hasAudio) { m->err = L"no se pudo leer el audio"; m->failed = true; return; }
    m->ready = true;
}

// Cola de carga: un hilo que va cargando lo importado
struct Loader {
    std::thread th;
    std::mutex mx;
    std::condition_variable cv;
    std::deque<MediaP> q;
    bool quit = false;
    HWND notify = nullptr;
    UINT msg = 0;
    void Start(HWND w, UINT m) {
        notify = w;
        msg = m;
        th = std::thread([this] {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            for (;;) {
                MediaP m;
                {
                    std::unique_lock<std::mutex> lk(mx);
                    cv.wait(lk, [this] { return quit || !q.empty(); });
                    if (quit) break;
                    m = q.front();
                    q.pop_front();
                }
                LoadMedia(m);
                if (!m->ready) m->failed = true;
                PostMessageW(notify, msg, (WPARAM)m->id, 0);
            }
            CoUninitialize();
        });
    }
    void Add(const MediaP& m) { { std::lock_guard<std::mutex> lk(mx); q.push_back(m); } cv.notify_one(); }
    void Stop() { { std::lock_guard<std::mutex> lk(mx); quit = true; } cv.notify_all(); if (th.joinable()) th.join(); }
};

// Registra un archivo (sin cargarlo todavía)
static MediaP NewMedia(const std::wstring& path) {
    if (MediaP old = MediaByPath(path)) return old;
    MediaKind k;
    if (!KindOf(path, k)) return nullptr;
    auto m = std::make_shared<Media>();
    m->path = path;
    m->name = FileNameOf(path);
    m->kind = k;
    std::lock_guard<std::mutex> lk(g_mediaMx);
    m->id = g_nextMediaId++;
    g_media.push_back(m);
    return m;
}
