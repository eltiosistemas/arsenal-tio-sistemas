// =====================================================================
//  codificador.h - Escribe MP4 (H.264 + AAC) con Media Foundation
//  - Vídeo: BGRA -> NV12 (BT.709) hecho aquí, y el codificador H.264 de
//    Windows (por hardware si la gráfica lo tiene: Intel QSV, NVENC, AMD).
//  - Audio: PCM 16 bits 48 kHz estéreo -> AAC 192 kbps.
// =====================================================================
#pragma once
#include "captura.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <strmif.h>

static const IID kIID_ICodecAPI = { 0x901db4c7, 0x31ce, 0x41a2, { 0x85, 0xdc, 0x8f, 0xa0, 0xbf, 0x41, 0xb8, 0xda } };
static const GUID kCODECAPI_AVEncMPVGOPSize = { 0x95f31b26, 0x95a4, 0x41aa, { 0x93, 0x03, 0x24, 0x6a, 0x7f, 0xc6, 0xee, 0xf1 } };

// BGRA (arriba-abajo) -> NV12, BT.709 rango limitado. w y h pares. (filas yFrom..yTo, pares)
static void BgraToNv12Rows(const uint32_t* src, int w, int h, int srcStride, BYTE* dst, int yFrom, int yTo) {
    BYTE* Y = dst;
    BYTE* UV = dst + (size_t)w * h;
    for (int y = yFrom; y < yTo; y += 2) {
        const uint32_t* r0 = src + (size_t)y * srcStride;
        const uint32_t* r1 = r0 + srcStride;
        BYTE* y0 = Y + (size_t)y * w;
        BYTE* y1 = y0 + w;
        BYTE* uv = UV + (size_t)(y / 2) * w;
        for (int x = 0; x < w; x += 2) {
            uint32_t p[4] = { r0[x], r0[x + 1], r1[x], r1[x + 1] };
            int sr = 0, sg = 0, sb = 0;
            for (int k = 0; k < 4; ++k) {
                int b = p[k] & 0xFF, g = (p[k] >> 8) & 0xFF, r = (p[k] >> 16) & 0xFF;
                int yy = 16 + ((47 * r + 157 * g + 16 * b + 128) >> 8);
                BYTE* t = k == 0 ? &y0[x] : k == 1 ? &y0[x + 1] : k == 2 ? &y1[x] : &y1[x + 1];
                *t = (BYTE)yy;
                sr += r; sg += g; sb += b;
            }
            sr >>= 2; sg >>= 2; sb >>= 2;
            int u = 128 + ((-26 * sr - 87 * sg + 112 * sb + 128) >> 8);
            int v = 128 + ((112 * sr - 102 * sg - 10 * sb + 128) >> 8);
            uv[x] = (BYTE)std::min(255, std::max(0, u));
            uv[x + 1] = (BYTE)std::min(255, std::max(0, v));
        }
    }
}

// Reparte la conversión entre varios núcleos
static void BgraToNv12(const uint32_t* src, int w, int h, int srcStride, BYTE* dst) {
    static const int n = std::max(1, std::min(4, (int)std::thread::hardware_concurrency() - 1));
    if (n <= 1 || h < 64) { BgraToNv12Rows(src, w, h, srcStride, dst, 0, h); return; }
    std::vector<std::thread> ts;
    int band = ((h / n) + 1) & ~1;
    for (int i = 1; i < n; ++i) {
        int a = i * band, b = std::min(h, (i + 1) * band);
        if (i == n - 1) b = h;
        if (a < b) ts.emplace_back(BgraToNv12Rows, src, w, h, srcStride, dst, a, b);
    }
    BgraToNv12Rows(src, w, h, srcStride, dst, 0, std::min(h, band));
    for (auto& t : ts) t.join();
}

struct Encoder {
    IMFSinkWriter* sw = nullptr;
    DWORD vs = 0, as = 0;
    bool audio = false;
    int w = 0, h = 0, fps = 30;
    std::wstring codecName, path;
    std::mutex mx;

    bool IsOpen() const { return sw != nullptr; }

    bool TryOpen(const std::wstring& file, int W, int H, int FPS, int kbps, bool withAudio, bool hw, UINT32 profile, std::wstring& err) {
        IMFAttributes* at = nullptr;
        MFCreateAttributes(&at, 4);
        at->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, hw ? TRUE : FALSE);
        at->SetGUID(MF_TRANSCODE_CONTAINERTYPE, MFTranscodeContainerType_MPEG4);
        HRESULT hr = MFCreateSinkWriterFromURL(file.c_str(), nullptr, at, &sw);
        at->Release();
        if (FAILED(hr)) { err = Fmt(L"no pude crear el archivo (0x%08X)", (unsigned)hr); sw = nullptr; return false; }
        auto fail = [&](const wchar_t* what) { err = Fmt(L"%s (0x%08X)", what, (unsigned)hr); sw->Release(); sw = nullptr; DeleteFileW(file.c_str()); return false; };

        IMFMediaType* out = nullptr;
        MFCreateMediaType(&out);
        out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        out->SetUINT32(MF_MT_AVG_BITRATE, (UINT32)kbps * 1000);
        out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        out->SetUINT32(MF_MT_MPEG2_PROFILE, profile);
        out->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        out->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        MFSetAttributeSize(out, MF_MT_FRAME_SIZE, W, H);
        MFSetAttributeRatio(out, MF_MT_FRAME_RATE, FPS, 1);
        MFSetAttributeRatio(out, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = sw->AddStream(out, &vs);
        out->Release();
        if (FAILED(hr)) return fail(L"el codificador H.264 no acepta ese tamaño");

        IMFMediaType* in = nullptr;
        MFCreateMediaType(&in);
        in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        in->SetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32)W);
        in->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        in->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        MFSetAttributeSize(in, MF_MT_FRAME_SIZE, W, H);
        MFSetAttributeRatio(in, MF_MT_FRAME_RATE, FPS, 1);
        MFSetAttributeRatio(in, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        hr = sw->SetInputMediaType(vs, in, nullptr);
        in->Release();
        if (FAILED(hr)) return fail(L"el codificador H.264 no acepta NV12");

        // Un fotograma clave cada 2 s: se puede saltar a cualquier punto del vídeo
        ICodecAPI* api = nullptr;
        if (SUCCEEDED(sw->GetServiceForStream(vs, GUID_NULL, kIID_ICodecAPI, (void**)&api)) && api) {
            VARIANT v;
            VariantInit(&v);
            v.vt = VT_UI4;
            v.ulVal = (ULONG)FPS * 2;
            api->SetValue(&kCODECAPI_AVEncMPVGOPSize, &v);
            api->Release();
        }

        audio = withAudio;
        if (audio) {
            IMFMediaType* ao = nullptr;
            MFCreateMediaType(&ao);
            ao->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            ao->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
            ao->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            ao->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
            ao->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
            ao->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);   // 192 kbps
            hr = sw->AddStream(ao, &as);
            ao->Release();
            if (FAILED(hr)) return fail(L"el codificador AAC no está disponible");
            IMFMediaType* ai = nullptr;
            MFCreateMediaType(&ai);
            ai->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            ai->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
            ai->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            ai->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
            ai->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
            ai->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
            ai->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 192000);
            hr = sw->SetInputMediaType(as, ai, nullptr);
            ai->Release();
            if (FAILED(hr)) return fail(L"el codificador AAC no acepta PCM");
        }
        hr = sw->BeginWriting();
        if (FAILED(hr)) return fail(L"no se pudo empezar a escribir");

        // Nombre del codificador que Windows eligió
        codecName = hw ? L"H.264" : L"H.264 (software)";
        IMFSinkWriterEx* ex = nullptr;
        if (SUCCEEDED(sw->QueryInterface(__uuidof(IMFSinkWriterEx), (void**)&ex)) && ex) {
            for (DWORD i = 0;; ++i) {
                GUID cat;
                IMFTransform* t = nullptr;
                if (FAILED(ex->GetTransformForStream(vs, i, &cat, &t)) || !t) break;
                if (cat == MFT_CATEGORY_VIDEO_ENCODER) {
                    IMFAttributes* ta = nullptr;
                    if (SUCCEEDED(t->GetAttributes(&ta)) && ta) {
                        wchar_t name[256] = {};
                        if (SUCCEEDED(ta->GetString(MFT_FRIENDLY_NAME_Attribute, name, 256, nullptr)) && name[0]) codecName = name;
                        else {
                            UINT32 len = 0;
                            codecName = SUCCEEDED(ta->GetStringLength(MFT_ENUM_HARDWARE_URL_Attribute, &len)) ? L"H.264 por hardware" : L"H.264 de Windows (software)";
                        }
                        ta->Release();
                    }
                }
                t->Release();
            }
            ex->Release();
        }
        w = W; h = H; fps = FPS; path = file;
        return true;
    }

    bool Open(const std::wstring& file, int W, int H, int FPS, int kbps, bool withAudio, std::wstring& err) {
        std::wstring e1;
        if (TryOpen(file, W, H, FPS, kbps, withAudio, true, 100 /*High*/, e1)) return true;
        if (TryOpen(file, W, H, FPS, kbps, withAudio, false, 100, err)) return true;
        if (TryOpen(file, W, H, FPS, kbps, withAudio, false, 77 /*Main*/, err)) return true;
        if (err.empty()) err = e1;
        return false;
    }

    bool WriteVideo(const Dib& f, LONGLONG t, LONGLONG dur) {
        std::lock_guard<std::mutex> lk(mx);
        if (!sw || f.w < w || f.h < h) return false;
        IMFMediaBuffer* b = nullptr;
        DWORD size = (DWORD)(w * h * 3 / 2);
        if (FAILED(MFCreateMemoryBuffer(size, &b))) return false;
        BYTE* p = nullptr;
        b->Lock(&p, nullptr, nullptr);
        BgraToNv12(f.px, w, h, f.w, p);
        b->Unlock();
        b->SetCurrentLength(size);
        IMFSample* s = nullptr;
        MFCreateSample(&s);
        s->AddBuffer(b);
        s->SetSampleTime(t);
        s->SetSampleDuration(dur);
        HRESULT hr = sw->WriteSample(vs, s);
        s->Release();
        b->Release();
        return SUCCEEDED(hr);
    }

    bool WriteAudio(const int16_t* pcm, int frames, LONGLONG t) {
        std::lock_guard<std::mutex> lk(mx);
        if (!sw || !audio) return false;
        IMFMediaBuffer* b = nullptr;
        DWORD size = (DWORD)frames * 4;
        if (FAILED(MFCreateMemoryBuffer(size, &b))) return false;
        BYTE* p = nullptr;
        b->Lock(&p, nullptr, nullptr);
        memcpy(p, pcm, size);
        b->Unlock();
        b->SetCurrentLength(size);
        IMFSample* s = nullptr;
        MFCreateSample(&s);
        s->AddBuffer(b);
        s->SetSampleTime(t);
        s->SetSampleDuration((LONGLONG)frames * 10000000LL / 48000);
        HRESULT hr = sw->WriteSample(as, s);
        s->Release();
        b->Release();
        return SUCCEEDED(hr);
    }

    // Cierra el MP4 (escribe el índice). Puede tardar un poco.
    bool Close() {
        IMFSinkWriter* s;
        {
            std::lock_guard<std::mutex> lk(mx);
            s = sw;
            sw = nullptr;
        }
        if (!s) return false;
        HRESULT hr = s->Finalize();
        s->Release();
        return SUCCEEDED(hr);
    }
};

// ---------------------------------------------------------------------
//  Leer un vídeo: duración, tamaño y un fotograma (para pruebas y listas)
// ---------------------------------------------------------------------
struct VideoProbe { bool ok = false; double secs = 0; int w = 0, h = 0; bool audio = false; std::wstring err; };
static VideoProbe ProbeVideo(const std::wstring& file, double atSec, Dib* frame) {
    VideoProbe r;
    IMFAttributes* at = nullptr;
    MFCreateAttributes(&at, 1);
    at->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    IMFSourceReader* rd = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL(file.c_str(), at, &rd);
    at->Release();
    if (FAILED(hr)) { r.err = Fmt(L"no se pudo abrir (0x%08X)", (unsigned)hr); return r; }
    PROPVARIANT pv;
    PropVariantInit(&pv);
    if (SUCCEEDED(rd->GetPresentationAttribute((DWORD)MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &pv))) r.secs = pv.uhVal.QuadPart / 1e7;
    PropVariantClear(&pv);
    IMFMediaType* at2 = nullptr;
    if (SUCCEEDED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &at2))) { r.audio = true; at2->Release(); }
    IMFMediaType* mt = nullptr;
    MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, mt);
    mt->Release();
    IMFMediaType* cur = nullptr;
    UINT32 W = 0, H = 0;
    if (SUCCEEDED(rd->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur))) { MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &W, &H); cur->Release(); }
    r.w = W; r.h = H;
    if (frame && SUCCEEDED(hr) && W && H) {
        PropVariantInit(&pv);
        pv.vt = VT_I8;
        pv.hVal.QuadPart = (LONGLONG)(atSec * 1e7);
        rd->SetCurrentPosition(GUID_NULL, pv);
        for (int tries = 0; tries < 400; ++tries) {
            DWORD flags = 0;
            LONGLONG ts = 0;
            IMFSample* s = nullptr;
            if (FAILED(rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &s)) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) break;
            if (!s) continue;
            bool done = false;
            if (ts + 1 >= (LONGLONG)(atSec * 1e7) || tries > 300) {
                IMFMediaBuffer* b = nullptr;
                if (SUCCEEDED(s->ConvertToContiguousBuffer(&b))) {
                    BYTE* p = nullptr;
                    DWORD len = 0;
                    b->Lock(&p, nullptr, &len);
                    if (len >= W * H * 4 && frame->Make(W, H)) {
                        memcpy(frame->px, p, (size_t)W * H * 4);   // el lector entrega RGB32 de arriba abajo
                        done = true;
                    }
                    b->Unlock();
                    b->Release();
                }
            }
            s->Release();
            if (done) break;
        }
    }
    rd->Release();
    r.ok = true;
    return r;
}

// Pico y nivel medio de la pista de audio (para comprobar que se grabó sonido)
static bool ProbeAudio(const std::wstring& file, double& peak, double& rms, double& secs) {
    peak = rms = secs = 0;
    IMFSourceReader* rd = nullptr;
    if (FAILED(MFCreateSourceReaderFromURL(file.c_str(), nullptr, &rd))) return false;
    IMFMediaType* mt = nullptr;
    MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    mt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    mt->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    HRESULT hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, mt);
    mt->Release();
    if (FAILED(hr)) { rd->Release(); return false; }
    double sum = 0;
    unsigned long long n = 0;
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
            const int16_t* v = (const int16_t*)p;
            for (DWORD i = 0; i < len / 2; ++i) { double a = fabs(v[i] / 32768.0); if (a > peak) peak = a; sum += a * a; }
            n += len / 2;
            b->Unlock();
            b->Release();
        }
        s->Release();
    }
    rd->Release();
    rms = n ? sqrt(sum / n) : 0;
    secs = n / 2.0 / 48000.0;
    return true;
}
