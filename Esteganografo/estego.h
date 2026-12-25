// =====================================================================
//  estego.h - Esteganografía
//    · Imágenes (PNG/BMP/JPG/GIF/TIFF/WebP...): bits menos significativos
//      de R, G y B (1 o 2 bits). Salida PNG o BMP (sin pérdida).
//    · Audio WAV (8/16/24/32 bits) en el sitio; MP3/M4A/FLAC... se
//      convierten a WAV y se ocultan ahí.
//    · Video y cualquier archivo: se adjunta al final del contenedor
//      (en MP4/MOV dentro de una caja «free» estándar): se sigue viendo
//      y reproduciendo igual.
//    · Con contraseña o llave, las posiciones se reparten al azar (Feistel
//      con la llave) y la marca del final también depende de la llave.
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "cripto.h"
#include <wincodec.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <shlwapi.h>
#include <cmath>

// ---------------------------------------------------------------------
//  Lo que se oculta
// ---------------------------------------------------------------------
enum { PAY_TEXT = 1, PAY_FILE = 2 };
struct Payload { int type = PAY_TEXT; std::wstring name; Bytes data; };
static Bytes PackPayload(const Payload& p) {
    Bytes b;
    b.push_back((uint8_t)p.type);
    std::string n = WToUtf8(p.name);
    PutU16(b, (uint32_t)std::min<size_t>(n.size(), 1000));
    Append(b, n.data(), std::min<size_t>(n.size(), 1000));
    Append(b, p.data.data(), p.data.size());
    return b;
}
static bool UnpackPayload(const Bytes& b, Payload& p) {
    if (b.size() < 3 || (b[0] != PAY_TEXT && b[0] != PAY_FILE)) return false;
    size_t nl = GetU16(&b[1]);
    if (3 + nl > b.size()) return false;
    p.type = b[0];
    p.name = Utf8ToW(std::string((const char*)&b[3], nl));
    p.data.assign(b.begin() + 3 + nl, b.end());
    return true;
}
static bool ReadFileBytes(const std::wstring& path, Bytes& out, uint64_t maxLen, std::wstring& err) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) { err = L"No se pudo abrir " + FileNameOf(path); return false; }
    LARGE_INTEGER sz = {};
    GetFileSizeEx(f, &sz);
    if ((uint64_t)sz.QuadPart > maxLen) { CloseHandle(f); err = FileNameOf(path) + L" es demasiado grande (" + FormatBytes((double)sz.QuadPart) + L")"; return false; }
    out.resize((size_t)sz.QuadPart);
    size_t got = 0;
    DWORD rd = 0;
    while (got < out.size() && ReadFile(f, out.data() + got, (DWORD)std::min<size_t>(out.size() - got, 1 << 24), &rd, nullptr) && rd) got += rd;
    CloseHandle(f);
    if (got != out.size()) { err = L"No se pudo leer " + FileNameOf(path); return false; }
    return true;
}
static bool WriteFileBytes(const std::wstring& path, const Bytes& b) { return WriteAllA(path, b.data(), b.size()); }

// ---------------------------------------------------------------------
//  Permutación de posiciones (Feistel de 4 rondas + "cycle walking")
// ---------------------------------------------------------------------
struct Perm {
    bool on = false;
    uint64_t N = 0, mask = 0, k[4] = {};
    int half = 1;
    void Init(uint64_t n, const Bytes& seed) {
        N = n;
        on = !seed.empty();
        int bits = 2;
        while ((1ull << bits) < n && bits < 62) ++bits;
        half = (bits + 1) / 2;
        mask = (1ull << half) - 1;
        if (on) for (int r = 0; r < 4; ++r) { k[r] = 0; for (int i = 0; i < 8; ++i) k[r] = (k[r] << 8) | seed[r * 8 + i]; }
    }
    uint64_t F(int r, uint64_t x) const {
        uint64_t z = x + k[r] + 0x9E3779B97F4A7C15ULL * (r + 1);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return (z ^ (z >> 31)) & mask;
    }
    uint64_t Enc(uint64_t x) const {
        uint64_t L = x >> half, R = x & mask;
        for (int r = 0; r < 4; ++r) { uint64_t t = L ^ F(r, R); L = R; R = t; }
        return (L << half) | R;
    }
    uint64_t operator()(uint64_t i) const {
        if (!on) return i;
        uint64_t y = Enc(i);
        while (y >= N) y = Enc(y);
        return y;
    }
};
static Bytes SeedFor(const std::string& tag, const std::wstring& secret) {
    std::string s = tag + WToUtf8(secret);
    return Sha256Of(s.data(), s.size());
}

// Ranuras: el byte bajo de cada canal (imagen BGRA: B,G,R; audio: cada muestra)
struct Slots {
    uint8_t* base = nullptr;
    uint64_t N = 0;
    int stride = 0;   // 0 = imagen BGRA (3 de cada 4 bytes), si no bytes por muestra
    uint8_t* At(uint64_t i) const { return stride == 0 ? base + (i / 3) * 4 + (i % 3) : base + i * stride; }
};
static void PutBits(const Slots& s, int k, const Perm& P, const Bytes& data) {
    uint64_t nb = (uint64_t)data.size() * 8;
    for (uint64_t j = 0; j < nb; ++j) {
        uint8_t* b = s.At(P(j / k));
        int bit = (data[j >> 3] >> (7 - (j & 7))) & 1, pos = (int)(j % k);
        *b = (uint8_t)((*b & ~(1 << pos)) | (bit << pos));
    }
}
static void GetBits(const Slots& s, int k, const Perm& P, uint64_t byteOff, size_t n, Bytes& out) {
    out.assign(n, 0);
    for (uint64_t j = 0; j < (uint64_t)n * 8; ++j) {
        uint64_t g = byteOff * 8 + j;
        int bit = (*s.At(P(g / k)) >> (g % k)) & 1;
        out[j >> 3] |= (uint8_t)(bit << (7 - (j & 7)));
    }
}
static const char kLsbMagic[4] = { 'T', 'S', 'G', '1' };
static uint64_t LsbCapacity(uint64_t N, int k) { uint64_t b = N * k / 8; return b > 8 ? b - 8 : 0; }
static bool LsbEmbed(const Slots& s, int k, const Bytes& seed, const Bytes& sealed, std::wstring& err) {
    if ((uint64_t)sealed.size() > LsbCapacity(s.N, k)) {
        err = Fmt(L"No cabe: necesitas %s y el portador admite %s con %d bit(s). Usa un portador m\u00e1s grande, 2 bits, o el modo \u00abadjuntar\u00bb.",
                  FormatBytes((double)sealed.size()).c_str(), FormatBytes((double)LsbCapacity(s.N, k)).c_str(), k);
        return false;
    }
    Bytes frame(kLsbMagic, kLsbMagic + 4);
    PutU32(frame, (uint32_t)sealed.size());
    Append(frame, sealed.data(), sealed.size());
    Perm P;
    P.Init(s.N, seed);
    PutBits(s, k, P, frame);
    return true;
}
static bool LsbFind(const Slots& s, int k, const Bytes& seed, Bytes& sealed) {
    if (s.N * k < 64) return false;
    Perm P;
    P.Init(s.N, seed);
    Bytes h;
    GetBits(s, k, P, 0, 8, h);
    if (memcmp(h.data(), kLsbMagic, 4) != 0) return false;
    uint64_t len = GetU32(&h[4]);
    if (len == 0 || len > LsbCapacity(s.N, k)) return false;
    GetBits(s, k, P, 8, (size_t)len, sealed);
    return true;
}

// ---------------------------------------------------------------------
//  Imágenes (WIC)
// ---------------------------------------------------------------------
struct Image { Bytes px; int w = 0, h = 0; bool alpha = false; bool animated = false; };
static IWICImagingFactory* NewWic() {
    IWICImagingFactory* f = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&f);
    return f;
}
static bool LoadImage(const std::wstring& path, Image& im, std::wstring& err) {
    IWICImagingFactory* f = NewWic();
    if (!f) { err = L"WIC no disponible"; return false; }
    IWICBitmapDecoder* dec = nullptr;
    bool ok = false;
    if (SUCCEEDED(f->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) {
        UINT frames = 0;
        dec->GetFrameCount(&frames);
        im.animated = frames > 1;
        IWICBitmapFrameDecode* fr = nullptr;
        IWICFormatConverter* cv = nullptr;
        UINT W = 0, H = 0;
        if (SUCCEEDED(dec->GetFrame(0, &fr)) && SUCCEEDED(f->CreateFormatConverter(&cv)) &&
            SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) && SUCCEEDED(cv->GetSize(&W, &H)) &&
            W && H && (uint64_t)W * H <= 200000000ull) {
            im.px.resize((size_t)W * H * 4);
            ok = SUCCEEDED(cv->CopyPixels(nullptr, W * 4, (UINT)im.px.size(), im.px.data()));
            im.w = (int)W;
            im.h = (int)H;
        }
        if (cv) cv->Release();
        if (fr) fr->Release();
        dec->Release();
    }
    f->Release();
    if (!ok) { err = L"No es una imagen que Windows sepa abrir"; return false; }
    im.alpha = false;
    for (size_t i = 3; i < im.px.size(); i += 4) if (im.px[i] != 255) { im.alpha = true; break; }
    return true;
}
// PNG (con o sin alfa) o BMP de 24 bits: sin pérdida, los bits quedan intactos
static bool SaveImage(const std::wstring& path, const Image& im, std::wstring& err) {
    std::wstring ext = Lower(path.substr(path.find_last_of(L'.') == std::wstring::npos ? path.size() : path.find_last_of(L'.')));
    bool bmp = ext == L".bmp";
    if (bmp && im.alpha) { err = L"Esta imagen tiene transparencia: gu\u00e1rdala como PNG"; return false; }
    IWICImagingFactory* f = NewWic();
    if (!f) { err = L"WIC no disponible"; return false; }
    bool ok = false;
    IWICStream* st = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* fr = nullptr;
    IPropertyBag2* props = nullptr;
    WICPixelFormatGUID fmt = im.alpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR;
    Bytes rgb;
    const Bytes* data = &im.px;
    UINT stride = (UINT)im.w * 4;
    if (!im.alpha) {
        stride = (UINT)((im.w * 3 + 3) & ~3);
        rgb.assign((size_t)stride * im.h, 0);
        for (int y = 0; y < im.h; ++y)
            for (int x = 0; x < im.w; ++x) memcpy(&rgb[(size_t)y * stride + x * 3], &im.px[((size_t)y * im.w + x) * 4], 3);
        data = &rgb;
    }
    if (SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(f->CreateEncoder(bmp ? GUID_ContainerFormatBmp : GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(enc->CreateNewFrame(&fr, &props)) && SUCCEEDED(fr->Initialize(props)) && SUCCEEDED(fr->SetSize(im.w, im.h))) {
        WICPixelFormatGUID want = fmt;
        if (SUCCEEDED(fr->SetPixelFormat(&want)) && IsEqualGUID(want, fmt) && SUCCEEDED(fr->WritePixels(im.h, stride, (UINT)data->size(), (BYTE*)data->data())) &&
            SUCCEEDED(fr->Commit()) && SUCCEEDED(enc->Commit()))
            ok = true;
    }
    if (props) props->Release();
    if (fr) fr->Release();
    if (enc) enc->Release();
    if (st) st->Release();
    f->Release();
    if (!ok) { DeleteFileW(path.c_str()); err = L"No se pudo guardar la imagen"; }
    return ok;
}

// ---------------------------------------------------------------------
//  Audio
// ---------------------------------------------------------------------
struct Wav { size_t dataOff = 0, dataLen = 0; int ch = 0, rate = 0, bits = 0, tag = 0; };
static bool ParseWav(const Bytes& f, Wav& w) {
    if (f.size() < 44 || memcmp(f.data(), "RIFF", 4) || memcmp(f.data() + 8, "WAVE", 4)) return false;
    size_t p = 12;
    bool fmt = false;
    while (p + 8 <= f.size()) {
        uint32_t len = f[p + 4] | (f[p + 5] << 8) | (f[p + 6] << 16) | ((uint32_t)f[p + 7] << 24);
        if (!memcmp(&f[p], "fmt ", 4) && len >= 16 && p + 8 + 16 <= f.size()) {
            const uint8_t* q = &f[p + 8];
            w.tag = q[0] | (q[1] << 8);
            w.ch = q[2] | (q[3] << 8);
            w.rate = q[4] | (q[5] << 8) | (q[6] << 16) | (q[7] << 24);
            w.bits = q[14] | (q[15] << 8);
            if (w.tag == 0xFFFE && len >= 40 && p + 8 + 26 <= f.size()) w.tag = q[24] | (q[25] << 8);
            fmt = true;
        } else if (!memcmp(&f[p], "data", 4)) {
            w.dataOff = p + 8;
            w.dataLen = std::min<size_t>(len, f.size() - w.dataOff);
            return fmt && (w.tag == 1 || w.tag == 3) && w.bits >= 8 && w.bits % 8 == 0 && w.ch > 0;
        }
        p += 8 + len + (len & 1);
    }
    return false;
}
static bool g_mfOk = false;
static void MfInit() { static std::once_flag o; std::call_once(o, [] { g_mfOk = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE)); }); }
static IMFSourceReader* OpenAudioReader(const std::wstring& path) {
    MfInit();
    IMFSourceReader* rd = nullptr;
    if (!g_mfOk || FAILED(MFCreateSourceReaderFromURL(path.c_str(), nullptr, &rd))) return nullptr;
    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (FAILED(rd->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE))) { rd->Release(); return nullptr; }
    IMFMediaType* mt = nullptr;
    MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    mt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    mt->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    HRESULT hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, mt);
    mt->Release();
    if (FAILED(hr)) { rd->Release(); return nullptr; }
    return rd;
}
static bool AudioFormatOf(IMFSourceReader* rd, int& rate, int& ch) {
    IMFMediaType* cur = nullptr;
    if (FAILED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &cur))) return false;
    UINT32 r = 0, c = 0;
    cur->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &r);
    cur->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &c);
    cur->Release();
    rate = (int)r;
    ch = (int)c;
    return r && c;
}
// Cualquier audio que Windows sepa leer -> PCM 16 bits (frecuencia y canales originales)
static bool DecodeAudio(const std::wstring& path, Bytes& pcm, int& rate, int& ch, std::wstring& err) {
    IMFSourceReader* rd = OpenAudioReader(path);
    if (!rd) { err = L"Windows no sabe leer el audio de este archivo"; return false; }
    if (!AudioFormatOf(rd, rate, ch)) { rd->Release(); err = L"Formato de audio desconocido"; return false; }
    pcm.clear();
    for (;;) {
        DWORD flags = 0;
        IMFSample* s = nullptr;
        if (FAILED(rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &s)) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) { if (s) s->Release(); break; }
        if (!s) continue;
        IMFMediaBuffer* b = nullptr;
        if (SUCCEEDED(s->ConvertToContiguousBuffer(&b))) {
            BYTE* p = nullptr;
            DWORD len = 0;
            if (SUCCEEDED(b->Lock(&p, nullptr, &len))) { Append(pcm, p, len); b->Unlock(); }
            b->Release();
        }
        s->Release();
        if (pcm.size() > (1ull << 31)) { rd->Release(); err = L"Audio demasiado largo"; return false; }
    }
    rd->Release();
    if (pcm.empty()) { err = L"El audio est\u00e1 vac\u00edo"; return false; }
    return true;
}
static Bytes BuildWav(const Bytes& pcm, int rate, int ch) {
    Bytes w;
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) w.push_back((uint8_t)(v >> (8 * i))); };
    auto u16 = [&](uint32_t v) { w.push_back((uint8_t)v); w.push_back((uint8_t)(v >> 8)); };
    Append(w, "RIFF", 4); u32((uint32_t)(36 + pcm.size())); Append(w, "WAVE", 4);
    Append(w, "fmt ", 4); u32(16); u16(1); u16(ch); u32(rate); u32(rate * ch * 2); u16(ch * 2); u16(16);
    Append(w, "data", 4); u32((uint32_t)pcm.size());
    Append(w, pcm.data(), pcm.size());
    if (pcm.size() & 1) w.push_back(0);
    return w;
}
// Duración y formato sin decodificar todo (para la capacidad)
static bool AudioInfo(const std::wstring& path, double& secs, int& rate, int& ch) {
    IMFSourceReader* rd = OpenAudioReader(path);
    if (!rd) return false;
    PROPVARIANT v;
    PropVariantInit(&v);
    secs = 0;
    if (SUCCEEDED(rd->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &v))) { secs = (double)v.uhVal.QuadPart / 1e7; PropVariantClear(&v); }
    bool ok = AudioFormatOf(rd, rate, ch);
    rd->Release();
    return ok && secs > 0;
}

// ---------------------------------------------------------------------
//  Modo "adjuntar": [datos][len 8][marca 8] al final (MP4/MOV: caja «free»)
// ---------------------------------------------------------------------
static const char kTail[8] = { 'T', 'I', 'O', 'S', 'T', 'E', 'G', '!' };
static void TailMagic(int seal, const std::wstring& secret, uint8_t out[8]) {
    if (seal == SEAL_NONE) { memcpy(out, kTail, 8); return; }
    Bytes h = SeedFor("TIO-STEG-TAIL:", secret);
    memcpy(out, h.data(), 8);
}
static bool IsIsoBmff(const Bytes& head) { return head.size() >= 12 && !memcmp(&head[4], "ftyp", 4); }
static bool HideAppend(const std::wstring& src, const std::wstring& dst, const Bytes& sealed, const uint8_t magic[8], std::wstring& err, bool* boxed = nullptr) {
    if (!EqualsI(src, dst) && !CopyFileW(src.c_str(), dst.c_str(), FALSE)) { err = L"No se pudo copiar el portador"; return false; }
    std::string head = ReadAllA(dst, 16);
    Bytes hb(head.begin(), head.end());
    HANDLE f = CreateFileW(dst.c_str(), FILE_APPEND_DATA, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) { err = L"No se pudo escribir la salida"; return false; }
    Bytes t;
    bool box = IsIsoBmff(hb) && sealed.size() + 24 < 0xFFFFFFF0ull;
    if (box) { PutU32(t, (uint32_t)(8 + sealed.size() + 16)); Append(t, "free", 4); }
    if (boxed) *boxed = box;
    Append(t, sealed.data(), sealed.size());
    PutU64(t, sealed.size());
    Append(t, magic, 8);
    DWORD w = 0;
    bool ok = WriteFile(f, t.data(), (DWORD)t.size(), &w, nullptr) && w == t.size();
    CloseHandle(f);
    if (!ok) err = L"Error al escribir";
    return ok;
}
// Busca un bloque adjunto con alguna de las marcas
static bool FindAppended(const std::wstring& path, const std::vector<std::pair<Bytes, int>>& magics, Bytes& sealed, int& which, uint64_t* pos = nullptr) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    GetFileSizeEx(f, &sz);
    bool ok = false;
    if (sz.QuadPart >= 17) {
        LARGE_INTEGER at;
        at.QuadPart = sz.QuadPart - 16;
        uint8_t t[16];
        DWORD rd = 0;
        if (SetFilePointerEx(f, at, nullptr, FILE_BEGIN) && ReadFile(f, t, 16, &rd, nullptr) && rd == 16) {
            for (size_t i = 0; i < magics.size(); ++i) {
                if (memcmp(t + 8, magics[i].first.data(), 8) != 0) continue;
                uint64_t len = GetU64(t);
                if (len == 0 || len > (uint64_t)sz.QuadPart - 16 || len > (1ull << 31)) break;
                at.QuadPart = sz.QuadPart - 16 - (LONGLONG)len;
                sealed.resize((size_t)len);
                size_t got = 0;
                SetFilePointerEx(f, at, nullptr, FILE_BEGIN);
                while (got < sealed.size() && ReadFile(f, sealed.data() + got, (DWORD)std::min<size_t>(sealed.size() - got, 1 << 24), &rd, nullptr) && rd) got += rd;
                ok = got == sealed.size();
                which = magics[i].second;
                if (pos) *pos = (uint64_t)at.QuadPart;
                break;
            }
        }
    }
    CloseHandle(f);
    return ok;
}

// ---------------------------------------------------------------------
//  Tipos de portador
// ---------------------------------------------------------------------
enum { CK_IMAGE, CK_AUDIO, CK_OTHER };
static std::wstring ExtOf(const std::wstring& p) {
    size_t d = p.find_last_of(L'.'), s = p.find_last_of(L"\\/");
    return (d == std::wstring::npos || (s != std::wstring::npos && d < s)) ? L"" : Lower(p.substr(d));
}
static int KindOf(const std::wstring& path) {
    std::wstring e = ExtOf(path);
    for (const wchar_t* x : { L".png", L".bmp", L".jpg", L".jpeg", L".jfif", L".gif", L".tif", L".tiff", L".webp", L".heic", L".ico", L".dib" }) if (e == x) return CK_IMAGE;
    for (const wchar_t* x : { L".wav", L".mp3", L".m4a", L".aac", L".wma", L".flac", L".ogg", L".opus", L".aif", L".aiff" }) if (e == x) return CK_AUDIO;
    return CK_OTHER;
}
static const wchar_t* KindName(int k) { return k == CK_IMAGE ? L"imagen" : k == CK_AUDIO ? L"audio" : L"archivo / video"; }

enum { METH_AUTO, METH_LSB1, METH_LSB2, METH_APPEND };
// Nombre de salida sugerido
static std::wstring SuggestOut(const std::wstring& carrier, int method) {
    int kind = KindOf(carrier);
    std::wstring dir = DirOf(carrier), name = FileNameOf(carrier), stem = name.substr(0, name.find_last_of(L'.') == std::wstring::npos ? name.size() : name.find_last_of(L'.'));
    std::wstring ext = ExtOf(carrier);
    if (method != METH_APPEND) {
        if (kind == CK_IMAGE) ext = ext == L".bmp" ? L".bmp" : L".png";
        else if (kind == CK_AUDIO) ext = L".wav";
    }
    return dir + L"\\" + stem + L"_oculto" + ext;
}

// Información y capacidad del portador
struct CarrierInfo { bool ok = false; int kind = CK_OTHER; uint64_t cap1 = 0, cap2 = 0, size = 0; std::wstring text; };
static CarrierInfo InspectCarrier(const std::wstring& path) {
    CarrierInfo ci;
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) { ci.text = L"No existe el archivo"; return ci; }
    ci.size = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    ci.kind = KindOf(path);
    std::wstring err;
    if (ci.kind == CK_IMAGE) {
        Image im;
        if (LoadImage(path, im, err)) {
            uint64_t N = (uint64_t)im.w * im.h * 3;
            ci.cap1 = LsbCapacity(N, 1);
            ci.cap2 = LsbCapacity(N, 2);
            ci.text = Fmt(L"Imagen %d \u00d7 %d%s  \u00b7  %s.  Caben %s (1 bit) o %s (2 bits).", im.w, im.h, im.alpha ? L" con transparencia" : L"",
                          FormatBytes((double)ci.size).c_str(), FormatBytes((double)ci.cap1).c_str(), FormatBytes((double)ci.cap2).c_str());
            if (im.animated) ci.text += L"  (GIF animado: solo se usa el primer cuadro)";
            if (ExtOf(path) != L".png" && ExtOf(path) != L".bmp") ci.text += L"  La salida ser\u00e1 PNG (sin p\u00e9rdida).";
            ci.ok = true;
        } else ci.text = err;
    } else if (ci.kind == CK_AUDIO) {
        Bytes f;
        Wav w;
        bool wav = ExtOf(path) == L".wav" && ReadFileBytes(path, f, 1ull << 31, err) && ParseWav(f, w);
        if (wav) {
            uint64_t N = w.dataLen / (w.bits / 8);
            ci.cap1 = LsbCapacity(N, 1);
            ci.cap2 = LsbCapacity(N, 2);
            ci.text = Fmt(L"WAV %d Hz \u00b7 %d canal(es) \u00b7 %d bits \u00b7 %.1f s.  Caben %s (1 bit) o %s (2 bits).", w.rate, w.ch, w.bits,
                          (double)N / std::max(1, w.rate * w.ch), FormatBytes((double)ci.cap1).c_str(), FormatBytes((double)ci.cap2).c_str());
            ci.ok = true;
        } else {
            double secs = 0;
            int rate = 0, ch = 0;
            if (AudioInfo(path, secs, rate, ch)) {
                uint64_t N = (uint64_t)(secs * rate * ch);
                ci.cap1 = LsbCapacity(N, 1);
                ci.cap2 = LsbCapacity(N, 2);
                ci.text = Fmt(L"Audio %d Hz \u00b7 %d canal(es) \u00b7 %.1f s.  Se convertir\u00e1 a WAV.  Caben ~%s (1 bit) o ~%s (2 bits).", rate, ch, secs,
                              FormatBytes((double)ci.cap1).c_str(), FormatBytes((double)ci.cap2).c_str());
                ci.ok = true;
            } else ci.text = L"Windows no sabe leer este audio. Puedes usar el modo \u00abadjuntar al final\u00bb.";
        }
    } else {
        ci.cap1 = ci.cap2 = 512ull << 20;
        ci.text = FormatBytes((double)ci.size) + L".  Se oculta adjunto al final: el archivo se sigue abriendo/reproduciendo igual. Caben hasta 512 MB.";
        ci.ok = true;
    }
    return ci;
}

// ---------------------------------------------------------------------
//  Ocultar
// ---------------------------------------------------------------------
struct HideJob {
    std::wstring carrier, out, pw;
    int method = METH_AUTO, seal = SEAL_PASS;
    RsaKey* to = nullptr;
    Payload pay;
};
static bool Hide(const HideJob& j, std::wstring& report, std::wstring& err) {
    Bytes sealed;
    Bytes packed = PackPayload(j.pay);
    if (!SealBytes(j.seal, j.pw, j.to, packed, sealed, err)) return false;
    Wipe(packed.data(), packed.size());
    std::wstring secret = j.seal == SEAL_PASS ? j.pw : j.seal == SEAL_RSA && j.to ? HexOf(j.to->fp, 32) : L"";
    Bytes seed = j.seal == SEAL_NONE ? Bytes() : SeedFor("TIO-STEG-POS:", secret);
    int kind = KindOf(j.carrier);
    int method = j.method;
    if (method == METH_AUTO) method = kind == CK_OTHER ? METH_APPEND : METH_LSB1;
    std::wstring how = j.seal == SEAL_PASS ? L"AES-256-GCM con contrase\u00f1a" : j.seal == SEAL_RSA ? L"RSA-" + std::to_wstring(j.to ? j.to->bits : 0) + L" para \u00ab" + (j.to ? j.to->name : L"") + L"\u00bb + AES-256-GCM" : L"SIN cifrar";
    if (method == METH_APPEND) {
        uint8_t magic[8];
        TailMagic(j.seal, secret, magic);
        bool boxed = false;
        if (!HideAppend(j.carrier, j.out, sealed, magic, err, &boxed)) return false;
        report = Fmt(L"\u2714 Oculto: %s adjuntos al final", FormatBytes((double)sealed.size()).c_str()) + (boxed ? L" (dentro de una caja \u00abfree\u00bb de MP4)" : L"") +
                 L".\r\nCifrado: " + how + L"\r\nEl archivo se sigue abriendo igual.";
        return true;
    }
    int k = method == METH_LSB2 ? 2 : 1;
    if (kind == CK_IMAGE) {
        Image im;
        if (!LoadImage(j.carrier, im, err)) return false;
        Slots s;
        s.base = im.px.data();
        s.N = (uint64_t)im.w * im.h * 3;
        if (!LsbEmbed(s, k, seed, sealed, err)) return false;
        if (!SaveImage(j.out, im, err)) return false;
        report = Fmt(L"\u2714 Oculto en la imagen (%d\u00d7%d): %s usando %d bit(s) por color, %.2f%% de la capacidad", im.w, im.h, FormatBytes((double)sealed.size()).c_str(), k,
                     100.0 * sealed.size() / std::max<uint64_t>(1, LsbCapacity(s.N, k))) +
                 (seed.empty() ? L", en orden." : L", repartido al azar seg\u00fan la llave.") + L"\r\nCifrado: " + how +
                 L"\r\nIMPORTANTE: comparte el archivo tal cual (como documento). WhatsApp, Facebook o TikTok recomprimen las fotos y borran lo oculto.";
        return true;
    }
    if (kind == CK_AUDIO) {
        Bytes f;
        Wav w;
        bool inPlace = ExtOf(j.carrier) == L".wav" && ReadFileBytes(j.carrier, f, 1ull << 31, err) && ParseWav(f, w);
        if (!inPlace) {
            Bytes pcm;
            int rate = 0, ch = 0;
            if (!DecodeAudio(j.carrier, pcm, rate, ch, err)) return false;
            f = BuildWav(pcm, rate, ch);
            if (!ParseWav(f, w)) { err = L"No se pudo crear el WAV"; return false; }
        }
        Slots s;
        s.base = f.data() + w.dataOff;
        s.stride = w.bits / 8;
        s.N = w.dataLen / s.stride;
        if (!LsbEmbed(s, k, seed, sealed, err)) return false;
        if (!WriteFileBytes(j.out, f)) { err = L"No se pudo guardar el WAV"; return false; }
        report = Fmt(L"\u2714 Oculto en el audio (%d Hz, %d canales, %d bits): %s usando %d bit(s) por muestra, %.2f%% de la capacidad.", w.rate, w.ch, w.bits,
                     FormatBytes((double)sealed.size()).c_str(), k, 100.0 * sealed.size() / std::max<uint64_t>(1, LsbCapacity(s.N, k))) +
                 (inPlace ? L"" : L"\r\nSe convirti\u00f3 a WAV (un MP3 recomprimido borrar\u00eda los datos).") + L"\r\nCifrado: " + how +
                 L"\r\nEl cambio no se oye: modifica el bit m\u00e1s bajo de cada muestra.";
        return true;
    }
    err = L"Para este tipo de archivo usa el modo \u00abadjuntar al final\u00bb";
    return false;
}

// ---------------------------------------------------------------------
//  Extraer (prueba todos los métodos)
// ---------------------------------------------------------------------
struct Secret { int seal; std::wstring secret; std::wstring label; };
static std::vector<Secret> SecretsToTry(const std::wstring& pw) {
    std::vector<Secret> v;
    if (!pw.empty()) v.push_back({ SEAL_PASS, pw, L"contrase\u00f1a" });
    std::lock_guard<std::mutex> l(g_keysMx);
    for (auto& k : g_keys) if (k.mine) v.push_back({ SEAL_RSA, HexOf(k.fp, 32), L"llave \u00ab" + k.name + L"\u00bb" });
    v.push_back({ SEAL_NONE, L"", L"" });
    return v;
}
static bool Extract(const std::wstring& path, const std::wstring& pw, Payload& out, std::wstring& report, std::wstring& err) {
    auto secrets = SecretsToTry(pw);
    Bytes sealed;
    std::wstring where;
    // 1) adjunto al final
    std::vector<std::pair<Bytes, int>> magics;
    for (size_t i = 0; i < secrets.size(); ++i) { uint8_t m[8]; TailMagic(secrets[i].seal, secrets[i].secret, m); magics.push_back({ Bytes(m, m + 8), (int)i }); }
    int which = -1;
    if (FindAppended(path, magics, sealed, which)) where = L"adjunto al final del archivo";
    // 2) bits menos significativos
    auto tryLsb = [&](const Slots& s, const wchar_t* what) {
        for (int k = 1; k <= 2 && where.empty(); ++k)
            for (size_t i = 0; i < secrets.size() && where.empty(); ++i) {
                Bytes seed = secrets[i].seal == SEAL_NONE ? Bytes() : SeedFor("TIO-STEG-POS:", secrets[i].secret);
                if (LsbFind(s, k, seed, sealed)) where = Fmt(L"%s, %d bit(s) por %s%s", what, k, s.stride ? L"muestra" : L"color", seed.empty() ? L", en orden" : L", posiciones al azar");
            }
    };
    std::wstring e2;
    if (where.empty() && KindOf(path) == CK_IMAGE) {
        Image im;
        if (LoadImage(path, im, e2)) { Slots s; s.base = im.px.data(); s.N = (uint64_t)im.w * im.h * 3; tryLsb(s, L"en los p\u00edxeles"); }
    }
    if (where.empty() && ExtOf(path) == L".wav") {
        Bytes f;
        Wav w;
        if (ReadFileBytes(path, f, 1ull << 31, e2) && ParseWav(f, w)) { Slots s; s.base = f.data() + w.dataOff; s.stride = w.bits / 8; s.N = w.dataLen / s.stride; tryLsb(s, L"en las muestras de audio"); }
    }
    if (where.empty()) {
        err = pw.empty() ? L"No se encontr\u00f3 nada oculto. Si se ocult\u00f3 con contrase\u00f1a, escr\u00edbela (sin ella ni siquiera se puede encontrar)."
                         : L"No se encontr\u00f3 nada con esa contrase\u00f1a ni con tus llaves. Revisa la contrase\u00f1a o que el archivo no haya sido recomprimido.";
        return false;
    }
    Bytes packed;
    std::wstring how;
    if (!OpenSealed(sealed, pw, packed, err, &how)) return false;
    if (!UnpackPayload(packed, out)) { err = L"Los datos est\u00e1n da\u00f1ados"; return false; }
    Wipe(packed.data(), packed.size());
    report = L"\u2714 Encontrado " + where + L".\r\nCifrado: " + how + L"\r\n" +
             (out.type == PAY_TEXT ? Fmt(L"Es un MENSAJE de texto (%s).", FormatBytes((double)out.data.size()).c_str())
                                   : L"Es un ARCHIVO: \u00ab" + out.name + L"\u00bb (" + FormatBytes((double)out.data.size()) + L").");
    return true;
}

// ---------------------------------------------------------------------
//  Analizar: ¿este archivo esconde algo?
// ---------------------------------------------------------------------
static double LogGamma(double x) {
    static const double c[6] = { 76.18009172947146, -86.50532032941677, 24.01409824083091, -1.231739572450155, 0.1208650973866179e-2, -0.5395239384953e-5 };
    double y = x, t = x + 5.5;
    t -= (x + 0.5) * std::log(t);
    double s = 1.000000000190015;
    for (int j = 0; j < 6; ++j) s += c[j] / ++y;
    return -t + std::log(2.5066282746310005 * s / x);
}
static double GammaP(double a, double x) {   // P(a,x) regularizada
    if (x <= 0) return 0;
    if (x < a + 1) {
        double ap = a, sum = 1.0 / a, del = sum;
        for (int n = 0; n < 500; ++n) { ap += 1; del *= x / ap; sum += del; if (std::fabs(del) < std::fabs(sum) * 1e-12) break; }
        return sum * std::exp(-x + a * std::log(x) - LogGamma(a));
    }
    double b = x + 1 - a, c = 1e300, d = 1 / b, h = d;
    for (int i = 1; i < 500; ++i) {
        double an = -i * (i - a);
        b += 2;
        d = an * d + b; if (std::fabs(d) < 1e-300) d = 1e-300;
        c = b + an / c; if (std::fabs(c) < 1e-300) c = 1e-300;
        d = 1 / d;
        double del = d * c;
        h *= del;
        if (std::fabs(del - 1) < 1e-12) break;
    }
    return 1 - std::exp(-x + a * std::log(x) - LogGamma(a)) * h;
}
// Ataque chi-cuadrado (Westfeld-Pfitzmann): ~100% = los pares de valores están igualados (típico de LSB)
template <class G> static double ChiSquareLsb(const G& get, size_t n) {
    uint64_t h[256] = {};
    for (size_t i = 0; i < n; ++i) h[get(i)]++;
    double chi = 0;
    int dof = 0;
    for (int i = 0; i < 128; ++i) {
        double e = (h[2 * i] + h[2 * i + 1]) / 2.0;
        if (e < 5) continue;
        chi += (h[2 * i] - e) * (h[2 * i] - e) / e;
        dof++;
    }
    if (dof < 2) return 0;
    return 1.0 - GammaP((dof - 1) / 2.0, chi / 2.0);
}
struct Analysis { std::wstring text; Image lsb; bool suspicious = false; };
static std::wstring FileTypeOf(const Bytes& h) {
    auto is = [&](const char* s, size_t off = 0) { size_t n = strlen(s); return h.size() >= off + n && !memcmp(&h[off], s, n); };
    if (is("\x89PNG")) return L"PNG";
    if (h.size() > 3 && h[0] == 0xFF && h[1] == 0xD8 && h[2] == 0xFF) return L"JPEG";
    if (is("GIF8")) return L"GIF";
    if (is("BM")) return L"BMP";
    if (is("RIFF") && is("WAVE", 8)) return L"WAV";
    if (is("RIFF") && is("AVI ", 8)) return L"AVI";
    if (is("RIFF") && is("WEBP", 8)) return L"WebP";
    if (is("ftyp", 4)) return L"MP4 / MOV (ISO)";
    if (is("\x1A\x45\xDF\xA3")) return L"MKV / WebM";
    if (is("ID3") || (h.size() > 2 && h[0] == 0xFF && (h[1] & 0xE0) == 0xE0)) return L"MP3";
    if (is("fLaC")) return L"FLAC";
    if (is("OggS")) return L"OGG";
    if (is("PK\x03\x04")) return L"ZIP / Office";
    if (is("%PDF")) return L"PDF";
    if (is("MZ")) return L"Ejecutable de Windows";
    if (is("TIOCRYP1")) return L"Archivo cifrado por Esteganografo (.tio)";
    return L"desconocido";
}
// Dónde termina "de verdad" el archivo (para ver si hay algo pegado después)
static uint64_t LogicalEnd(const Bytes& f, const std::wstring& type) {
    if (type == L"PNG") {
        size_t p = 8;
        while (p + 12 <= f.size()) {
            uint32_t len = GetU32(&f[p]);
            if ((uint64_t)p + 12 + len > f.size()) return f.size();
            bool end = !memcmp(&f[p + 4], "IEND", 4);
            p += 12 + len;
            if (end) return p;
        }
        return f.size();
    }
    if (type == L"JPEG") {
        size_t p = 2;
        while (p + 4 <= f.size()) {
            if (f[p] != 0xFF) return f.size();
            uint8_t m = f[p + 1];
            if (m == 0xD9) return p + 2;
            if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01 || m == 0xFF) { p += m == 0xFF ? 1 : 2; continue; }
            size_t len = GetU16(&f[p + 2]);
            p += 2 + len;
            if (m == 0xDA) {   // datos comprimidos hasta el siguiente marcador
                while (p + 1 < f.size()) {
                    if (f[p] == 0xFF && f[p + 1] != 0x00 && !(f[p + 1] >= 0xD0 && f[p + 1] <= 0xD7)) break;
                    ++p;
                }
            }
        }
        return f.size();
    }
    if (type == L"GIF") {
        for (size_t p = f.size(); p > 0; --p) if (f[p - 1] == 0x3B) return p;   // aproximado: último trailer
        return f.size();
    }
    if (type == L"MP4 / MOV (ISO)") {
        uint64_t p = 0;
        while (p + 8 <= f.size()) {
            uint64_t len = GetU32(&f[(size_t)p]);
            if (len == 1 && p + 16 <= f.size()) len = GetU64(&f[(size_t)p + 8]);
            if (len < 8 || p + len > f.size()) return p;
            p += len;
        }
        return p;
    }
    return f.size();
}
static void AnalyzeFile(const std::wstring& path, const std::wstring& pw, Analysis& a) {
    std::wstring err;
    Bytes f;
    a = Analysis();
    if (!ReadFileBytes(path, f, 1ull << 31, err)) { a.text = err; return; }
    std::wstring type = FileTypeOf(f), o;
    o += L"Archivo: " + FileNameOf(path) + L"\r\nTipo real: " + type + L"   \u00b7   " + FormatBytes((double)f.size()) + L"\r\n";
    std::wstring ext = ExtOf(path);
    if ((type == L"PNG" && ext != L".png") || (type == L"JPEG" && ext != L".jpg" && ext != L".jpeg" && ext != L".jfif") || (type == L"Ejecutable de Windows" && ext != L".exe" && ext != L".dll"))
        { o += L"\u26A0 La extensi\u00f3n (" + ext + L") no coincide con el contenido real.\r\n"; a.suspicious = true; }
    // ¿algo de este programa?
    Payload p;
    std::wstring rep, e;
    if (Extract(path, pw, p, rep, e)) { o += L"\u2714 CONTIENE DATOS OCULTOS de Esteganografo y se pudieron abrir:\r\n   " + rep + L"\r\n"; a.suspicious = true; }
    else if (e.find(L"Contrase\u00f1a incorrecta") != std::wstring::npos || e.find(L"llave") != std::wstring::npos) { o += L"\u26A0 Tiene datos de Esteganografo, pero: " + e + L"\r\n"; a.suspicious = true; }
    else if (f.size() > 16 && !memcmp(&f[f.size() - 8], kTail, 8)) { o += L"\u26A0 Tiene la marca de datos adjuntos de Esteganografo al final.\r\n"; a.suspicious = true; }
    // datos pegados después del final
    uint64_t end = LogicalEnd(f, type);
    if (end < f.size()) {
        uint64_t extra = f.size() - end;
        o += Fmt(L"\u26A0 Hay %s DESPU\u00c9S del final real del %s (byte %llu).", FormatBytes((double)extra).c_str(), type.c_str(), (unsigned long long)end);
        Bytes tail(f.begin() + (size_t)end, f.begin() + (size_t)std::min<uint64_t>(f.size(), end + 64));
        std::wstring t2 = FileTypeOf(tail);
        if (t2 != L"desconocido") o += L" \u00a1Parece un " + t2 + L" escondido!";
        o += L"\r\n";
        a.suspicious = true;
    } else if (type == L"PNG" || type == L"JPEG" || type == L"MP4 / MOV (ISO)") o += L"No hay nada pegado despu\u00e9s del final del " + type + L".\r\n";
    // firmas de otros archivos metidas dentro
    static const struct { const char* sig; size_t n; const wchar_t* name; } sigs[] = { { "PK\x03\x04", 4, L"ZIP" }, { "Rar!\x1A\x07", 6, L"RAR" }, { "7z\xBC\xAF\x27\x1C", 6, L"7-Zip" },
                                                                                       { "%PDF-", 5, L"PDF" }, { "TIOCRYP1", 8, L"archivo .tio cifrado" } };
    for (auto& s : sigs) {
        if ((type == L"ZIP / Office" && s.n == 4) || (type == L"PDF" && s.n == 5)) continue;
        for (size_t i = 16; i + s.n <= f.size(); ++i)
            if (f[i] == (uint8_t)s.sig[0] && !memcmp(&f[i], s.sig, s.n)) { o += Fmt(L"\u26A0 Hay una firma de %s dentro del archivo (byte %llu).\r\n", s.name, (unsigned long long)i); a.suspicious = true; break; }
    }
    // análisis estadístico
    auto lsbStats = [&](auto get, size_t n, const wchar_t* what) {
        if (n < 1000) return;
        size_t ones = 0;
        for (size_t i = 0; i < n; ++i) ones += get(i) & 1;
        double p5 = ChiSquareLsb(get, std::max<size_t>(1000, n / 20)), p25 = ChiSquareLsb(get, n / 4), p100 = ChiSquareLsb(get, n);
        o += Fmt(L"\r\nAn\u00e1lisis de bits menos significativos (%s):\r\n   unos en el LSB: %.2f%%  (aleatorio = 50%%)\r\n", what, 100.0 * ones / n);
        o += Fmt(L"   chi-cuadrado (probabilidad de LSB rellenado en orden):  primer 5%%: %.1f%%   primer 25%%: %.1f%%   todo: %.1f%%\r\n", 100 * p5, 100 * p25, 100 * p100);
        if (p5 > 0.95) { o += L"   \u26A0 El principio tiene los pares de valores igualados: muy t\u00edpico de datos ocultos en orden.\r\n"; a.suspicious = true; }
        else o += L"   (Si se ocult\u00f3 con contrase\u00f1a y repartido al azar, este an\u00e1lisis casi no lo detecta.)\r\n";
    };
    Image im;
    if (KindOf(path) == CK_IMAGE || type == L"PNG" || type == L"BMP" || type == L"GIF" || type == L"JPEG") {
        if (LoadImage(path, im, err)) {
            const uint8_t* px = im.px.data();
            lsbStats([px](size_t i) { return px[(i / 3) * 4 + i % 3]; }, (size_t)im.w * im.h * 3, Fmt(L"imagen %d\u00d7%d", im.w, im.h).c_str());
            if (type == L"JPEG") o += L"   (En un JPEG los bits bajos de los p\u00edxeles no sirven para ocultar: se pierden al comprimir.)\r\n";
            // plano LSB para verlo
            int step = 1;
            while ((uint64_t)(im.w / step) * (im.h / step) > 4000000ull) ++step;
            a.lsb.w = im.w / step;
            a.lsb.h = im.h / step;
            a.lsb.px.resize((size_t)a.lsb.w * a.lsb.h * 4);
            for (int y = 0; y < a.lsb.h; ++y)
                for (int x = 0; x < a.lsb.w; ++x) {
                    const uint8_t* s = &im.px[((size_t)(y * step) * im.w + x * step) * 4];
                    uint8_t* d = &a.lsb.px[((size_t)y * a.lsb.w + x) * 4];
                    d[0] = (s[0] & 1) ? 255 : 0; d[1] = (s[1] & 1) ? 255 : 0; d[2] = (s[2] & 1) ? 255 : 0; d[3] = 255;
                }
            o += L"   La vista de la derecha es el plano de bits bajos: en una foto normal se ven formas; el ruido uniforme puede ser datos.\r\n";
        }
    }
    Wav w;
    if (type == L"WAV" && ParseWav(f, w)) {
        size_t st = w.bits / 8, n = w.dataLen / st;
        const uint8_t* d = f.data() + w.dataOff;
        lsbStats([d, st](size_t i) { return d[i * st]; }, n, Fmt(L"audio %d Hz, %d bits", w.rate, w.bits).c_str());
    }
    o += a.suspicious ? L"\r\nRESULTADO: \u26A0 hay se\u00f1ales de datos ocultos." : L"\r\nRESULTADO: no se encontraron se\u00f1ales claras de datos ocultos.";
    a.text = o;
}
