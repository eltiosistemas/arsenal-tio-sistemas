// =====================================================================
//  audio.h - Audio del escritorio (lo que suena) y micrófono, con WASAPI
//  Cada fuente se convierte a 48 kHz estéreo float y se guarda en un
//  búfer circular; el mezclador lo lee al ritmo del reloj de la grabación.
// =====================================================================
#pragma once
#include "comun.h"
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mutex>
#include <thread>

static const PROPERTYKEY kPKEY_FriendlyName = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };

struct AudioDev { std::wstring id, name; };
static std::vector<AudioDev> ListAudioDevices(bool capture) {
    std::vector<AudioDev> v;
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en))) return v;
    IMMDeviceCollection* col = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(capture ? eCapture : eRender, DEVICE_STATE_ACTIVE, &col))) {
        UINT n = 0;
        col->GetCount(&n);
        for (UINT i = 0; i < n; ++i) {
            IMMDevice* d = nullptr;
            if (FAILED(col->Item(i, &d))) continue;
            LPWSTR id = nullptr;
            d->GetId(&id);
            std::wstring name;
            IPropertyStore* ps = nullptr;
            if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps))) {
                PROPVARIANT pv;
                PropVariantInit(&pv);
                if (SUCCEEDED(ps->GetValue(kPKEY_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) name = pv.pwszVal;
                PropVariantClear(&pv);
                ps->Release();
            }
            if (id) { v.push_back({ id, name.empty() ? id : name }); CoTaskMemFree(id); }
            d->Release();
        }
        col->Release();
    }
    en->Release();
    return v;
}

struct AudioSrc {
    bool loopback = false;
    std::wstring devId;                 // vacío = predeterminado de Windows (cambiar con SetDevice)
    std::mutex idMx;
    std::atomic<int> devVer{ 0 };
    void SetDevice(const std::wstring& id) { { std::lock_guard<std::mutex> lk(idMx); devId = id; } ++devVer; }
    std::atomic<float> vol{ 1.0f };
    std::atomic<bool> mute{ false };
    std::atomic<bool> enabled{ true };
    std::atomic<float> peak{ 0 };       // pico desde la última lectura (para el vúmetro)
    std::atomic<bool> stop{ false }, active{ false };
    std::wstring devName, err;
    std::thread th;
    std::mutex mx;
    std::vector<float> ring;            // estéreo intercalado
    size_t rHead = 0, rCount = 0;       // en fotogramas estéreo
    static const size_t kCap = 48000;   // 1 s
    // remuestreo lineal
    double pos = 0;
    float lastL = 0, lastR = 0;

    void Push(const float* lr, size_t frames) {
        std::lock_guard<std::mutex> lk(mx);
        if (ring.size() != kCap * 2) { ring.assign(kCap * 2, 0); rHead = rCount = 0; }
        for (size_t i = 0; i < frames; ++i) {
            size_t tail = (rHead + rCount) % kCap;
            ring[tail * 2] = lr[i * 2];
            ring[tail * 2 + 1] = lr[i * 2 + 1];
            if (rCount < kCap) ++rCount; else rHead = (rHead + 1) % kCap;
        }
        // no dejar que el retraso pase de 150 ms (los relojes de las tarjetas derivan)
        size_t maxLag = 48000 * 15 / 100;
        if (rCount > maxLag) { size_t drop = rCount - maxLag / 2; rHead = (rHead + drop) % kCap; rCount -= drop; }
    }
    // Saca 'frames' fotogramas (lo que falte, silencio). Devuelve cuántos había.
    size_t Pull(float* out, size_t frames) {
        std::lock_guard<std::mutex> lk(mx);
        size_t got = std::min(frames, rCount);
        for (size_t i = 0; i < got; ++i) {
            out[i * 2] = ring[rHead * 2];
            out[i * 2 + 1] = ring[rHead * 2 + 1];
            rHead = (rHead + 1) % kCap;
        }
        rCount -= got;
        for (size_t i = got; i < frames; ++i) out[i * 2] = out[i * 2 + 1] = 0;
        return got;
    }
    void Flush() { std::lock_guard<std::mutex> lk(mx); rHead = rCount = 0; }

    void Run() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        while (!stop) {
            if (!enabled) { active = false; Sleep(100); continue; }
            std::wstring e;
            RunDevice(e);
            active = false;
            if (!e.empty()) err = e;
            for (int i = 0; i < 20 && !stop; ++i) Sleep(50);   // reintenta (dispositivo desconectado, cambiado...)
        }
        CoUninitialize();
    }

    void RunDevice(std::wstring& e) {
        IMMDeviceEnumerator* en = nullptr;
        IMMDevice* dev = nullptr;
        IAudioClient* ac = nullptr;
        IAudioCaptureClient* cc = nullptr;
        WAVEFORMATEX* wf = nullptr;
        std::wstring myId;
        { std::lock_guard<std::mutex> lk(idMx); myId = devId; }
        int myVer = devVer;
        auto cleanup = [&]() {
            if (ac) ac->Stop();
            if (cc) cc->Release();
            if (ac) ac->Release();
            if (dev) dev->Release();
            if (en) en->Release();
            if (wf) CoTaskMemFree(wf);
        };
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en);
        if (SUCCEEDED(hr)) hr = myId.empty() ? en->GetDefaultAudioEndpoint(loopback ? eRender : eCapture, eConsole, &dev) : en->GetDevice(myId.c_str(), &dev);
        if (FAILED(hr) || !dev) { e = loopback ? L"no hay salida de audio" : L"no hay micrófono"; cleanup(); return; }
        IPropertyStore* ps = nullptr;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps))) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(ps->GetValue(kPKEY_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) devName = pv.pwszVal;
            PropVariantClear(&pv);
            ps->Release();
        }
        hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac);
        if (SUCCEEDED(hr)) hr = ac->GetMixFormat(&wf);
        if (SUCCEEDED(hr)) hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0, 2000000, 0, wf, nullptr);
        if (SUCCEEDED(hr)) hr = ac->GetService(__uuidof(IAudioCaptureClient), (void**)&cc);
        if (SUCCEEDED(hr)) hr = ac->Start();
        if (FAILED(hr)) { e = Fmt(L"no se pudo abrir el audio (0x%08X)", (unsigned)hr); cleanup(); return; }
        err.clear();
        active = true;
        int ch = wf->nChannels, bits = wf->wBitsPerSample, rate = wf->nSamplesPerSec;
        bool isFloat = wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
            auto* x = (WAVEFORMATEXTENSIBLE*)wf;
            isFloat = x->SubFormat.Data1 == 3;
            if (x->Samples.wValidBitsPerSample) bits = wf->wBitsPerSample;
        }
        double step = rate / 48000.0;
        pos = 0;
        std::vector<float> st, out;
        while (!stop && enabled && myVer == devVer) {
            Sleep(10);
            UINT32 n = 0;
            for (;;) {
                hr = cc->GetNextPacketSize(&n);
                if (FAILED(hr)) { e = L"dispositivo de audio desconectado"; cleanup(); return; }
                if (n == 0) break;
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                if (FAILED(cc->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                // a estéreo float
                st.resize((size_t)frames * 2);
                for (UINT32 i = 0; i < frames; ++i) {
                    float l = 0, r = 0;
                    if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                        auto sample = [&](int c) -> float {
                            const BYTE* p = data + ((size_t)i * ch + c) * (bits / 8);
                            if (isFloat && bits == 32) return *(const float*)p;
                            if (bits == 16) return *(const int16_t*)p / 32768.0f;
                            if (bits == 24) return (int32_t)((p[0] << 8) | (p[1] << 16) | (p[2] << 24)) / 2147483648.0f;
                            if (bits == 32) return *(const int32_t*)p / 2147483648.0f;
                            return 0.0f;
                        };
                        l = sample(0);
                        r = ch > 1 ? sample(1) : l;
                        if (ch == 1) r = l;
                    }
                    st[i * 2] = l;
                    st[i * 2 + 1] = r;
                }
                cc->ReleaseBuffer(frames);
                // remuestreo lineal a 48 kHz
                out.clear();
                if (rate == 48000) out = st;
                else {
                    while (pos < frames) {
                        int i0 = (int)floor(pos);
                        double f = pos - i0;
                        float l0 = i0 == 0 ? lastL : st[(i0 - 1) * 2], r0 = i0 == 0 ? lastR : st[(i0 - 1) * 2 + 1];
                        float l1 = st[i0 * 2], r1 = st[i0 * 2 + 1];
                        out.push_back((float)(l0 + (l1 - l0) * f));
                        out.push_back((float)(r0 + (r1 - r0) * f));
                        pos += step;
                    }
                    pos -= frames;
                    if (frames) { lastL = st[(frames - 1) * 2]; lastR = st[(frames - 1) * 2 + 1]; }
                }
                // volumen, silencio y pico
                float v = mute ? 0.0f : (float)vol;
                float pk = 0;
                for (auto& s : out) { s *= v; float a = fabsf(s); if (a > pk) pk = a; }
                float prev = peak;
                if (pk > prev) peak = pk;
                Push(out.data(), out.size() / 2);
            }
        }
        cleanup();
    }

    void Start() { stop = false; th = std::thread([this] { Run(); }); }
    void Stop() { stop = true; if (th.joinable()) th.join(); }
};
