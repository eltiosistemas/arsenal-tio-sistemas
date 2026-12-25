// =====================================================================
//  reproductor.h - Vista previa en vivo (vídeo + sonido) y exportación
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "proyecto.h"
#include <mmdeviceapi.h>
#include <audioclient.h>

enum { WM_APP_FRAME = WM_APP + 60, WM_APP_ENDED, WM_APP_MEDIA, WM_APP_EXPORTED };

static LONGLONG QpcNow() { LARGE_INTEGER n; QueryPerformanceCounter(&n); return n.QuadPart; }
static double QpcFreq() { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return (double)f.QuadPart; }

struct Player {
    std::thread vth, ath;
    std::mutex mx;
    std::condition_variable cv;
    Project proj;
    long version = 0;
    bool dirty = true, quit = false;
    std::atomic<bool> playing{ false };
    double reqT = 0;            // posición cuando está parado
    double playStart = 0;       // posición al darle a reproducir
    LONGLONG qpcStart = 0;
    long playToken = 0;         // cambia en cada play/seek (para el hilo de audio)
    std::atomic<int> pw{ 360 }, ph{ 640 };
    std::mutex outMx;
    Dib out;
    double outT = 0;
    std::atomic<bool> framePending{ false };
    HWND notify = nullptr;
    double freq = QpcFreq();

    double Now() {
        std::lock_guard<std::mutex> lk(mx);
        return NowLocked();
    }
    double NowLocked() { return playing ? playStart + (QpcNow() - qpcStart) / freq : reqT; }

    void Start(HWND w) {
        notify = w;
        vth = std::thread([this] { VideoLoop(); });
        ath = std::thread([this] { AudioLoop(); });
    }
    void Stop() {
        { std::lock_guard<std::mutex> lk(mx); quit = true; }
        cv.notify_all();
        if (vth.joinable()) vth.join();
        if (ath.joinable()) ath.join();
    }
    void SetProject(const Project& p) {
        { std::lock_guard<std::mutex> lk(mx); proj = p; ++version; dirty = true; }
        cv.notify_all();
    }
    void Seek(double t) {
        {
            std::lock_guard<std::mutex> lk(mx);
            reqT = std::max(0.0, t);
            if (playing) { playStart = reqT; qpcStart = QpcNow(); ++playToken; }
            dirty = true;
        }
        cv.notify_all();
    }
    void Play() {
        {
            std::lock_guard<std::mutex> lk(mx);
            if (playing) return;
            if (reqT >= proj.Duration() - 0.05) reqT = 0;
            playStart = reqT;
            qpcStart = QpcNow();
            ++playToken;
            playing = true;
            dirty = true;
        }
        cv.notify_all();
    }
    void Pause() {
        {
            std::lock_guard<std::mutex> lk(mx);
            if (!playing) return;
            reqT = NowLocked();
            playing = false;
            ++playToken;
            dirty = true;
        }
        cv.notify_all();
    }
    void Refresh() { { std::lock_guard<std::mutex> lk(mx); dirty = true; } cv.notify_all(); }

    void VideoLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        Composer cp;
        Project local;
        long localVer = -1;
        Dib frame;
        for (;;) {
            double t;
            bool play;
            {
                std::unique_lock<std::mutex> lk(mx);
                cv.wait_for(lk, std::chrono::milliseconds(playing ? 2 : 50), [this] { return quit || dirty || playing; });
                if (quit) break;
                if (!playing && !dirty) continue;
                dirty = false;
                if (version != localVer) { local = proj; localVer = version; }
                play = playing;
                t = NowLocked();
                double d = local.Duration();
                if (play && t >= d) {
                    playing = false;
                    reqT = d;
                    t = d;
                    play = false;
                    ++playToken;
                    PostMessageW(notify, WM_APP_ENDED, 0, 0);
                }
            }
            int W = pw, H = ph;
            if (W < 8 || H < 8 || !frame.Make(W, H)) continue;
            // al final exacto se ve el último fotograma
            double d = local.Duration();
            double tt = (t >= d && d > 0) ? std::max(0.0, d - 0.5 / local.fps) : t;
            Compose(local, tt, frame, cp, true);
            {
                std::lock_guard<std::mutex> lk(outMx);
                out.CopyFrom(frame);
                outT = t;
            }
            if (!framePending.exchange(true)) PostMessageW(notify, WM_APP_FRAME, 0, 0);
            if (play) {   // espera al siguiente fotograma
                double next = (floor(t * local.fps) + 1) / local.fps;
                for (int i = 0; i < 100; ++i) {
                    double now = Now();
                    if (now >= next || !playing) break;
                    std::unique_lock<std::mutex> lk(mx);
                    if (dirty || quit) break;
                    cv.wait_for(lk, std::chrono::microseconds((LONGLONG)std::max(500.0, (next - now) * 1e6)));
                }
            }
        }
        CoUninitialize();
    }

    // Sonido: WASAPI compartido. Escribe el audio del proyecto al ritmo del reloj.
    void AudioLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IMMDeviceEnumerator* en = nullptr;
        IMMDevice* dev = nullptr;
        IAudioClient* ac = nullptr;
        IAudioRenderClient* rc = nullptr;
        bool isFloat = false;
        int devCh = 2;
        UINT32 bufFrames = 0, devRate = 48000;
        auto open = [&]() -> bool {
            if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en))) return false;
            if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev))) return false;
            if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac))) return false;
            WAVEFORMATEX wf = {};
            wf.wFormatTag = WAVE_FORMAT_PCM;
            wf.nChannels = 2;
            wf.nSamplesPerSec = 48000;
            wf.wBitsPerSample = 16;
            wf.nBlockAlign = 4;
            wf.nAvgBytesPerSec = 192000;
            HRESULT hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, 0x80000000 /*AUTOCONVERTPCM*/ | 0x08000000 /*SRC_DEFAULT_QUALITY*/, 600000, 0, &wf, nullptr);
            if (FAILED(hr)) {   // con el formato del dispositivo
                ac->Release();
                ac = nullptr;
                if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac))) return false;
                WAVEFORMATEX* mf = nullptr;
                if (FAILED(ac->GetMixFormat(&mf))) return false;
                devRate = mf->nSamplesPerSec;
                devCh = mf->nChannels;
                isFloat = mf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT || (mf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mf->wBitsPerSample == 32);
                hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 600000, 0, mf, nullptr);
                CoTaskMemFree(mf);
                if (FAILED(hr)) return false;
            }
            ac->GetBufferSize(&bufFrames);
            return SUCCEEDED(ac->GetService(__uuidof(IAudioRenderClient), (void**)&rc));
        };
        bool ok = open();
        Project local;
        long localVer = -1, token = -1;
        double aPos = 0;
        bool running = false;
        std::vector<int16_t> mix;
        while (true) {
            Sleep(5);
            bool play;
            {
                std::lock_guard<std::mutex> lk(mx);
                if (quit) break;
                play = playing;
                if (version != localVer) { local = proj; localVer = version; }
                if (play && token != playToken) {   // play o salto: empezar de nuevo
                    token = playToken;
                    aPos = NowLocked();
                    if (ok && running) { ac->Stop(); ac->Reset(); running = false; }
                }
                if (!play) token = -1;
            }
            if (!ok) continue;
            if (!play) { if (running) { ac->Stop(); ac->Reset(); running = false; } continue; }
            UINT32 pad = 0;
            if (FAILED(ac->GetCurrentPadding(&pad))) continue;
            UINT32 target = std::min(bufFrames, devRate / 20);   // ~50 ms por delante
            if (pad >= target) { if (!running) { ac->Start(); running = true; } continue; }
            UINT32 n = target - pad;
            BYTE* data = nullptr;
            if (FAILED(rc->GetBuffer(n, &data))) continue;
            int srcFrames = (int)ceil(n * 48000.0 / devRate) + 1;
            mix.resize((size_t)srcFrames * 2);
            MixAudio(local, aPos, srcFrames, mix.data());
            if (!isFloat && devCh == 2 && devRate == 48000) memcpy(data, mix.data(), (size_t)n * 4);
            else {
                for (UINT32 i = 0; i < n; ++i) {
                    double sp = i * 48000.0 / devRate;
                    size_t a = std::min((size_t)sp, (size_t)srcFrames - 1);
                    for (int c = 0; c < devCh; ++c) {
                        float v = c < 2 ? mix[a * 2 + c] / 32768.0f : 0.0f;
                        if (isFloat) ((float*)data)[i * devCh + c] = v;
                        else ((int16_t*)data)[i * devCh + c] = (int16_t)(v * 32767);
                    }
                }
            }
            rc->ReleaseBuffer(n, 0);
            aPos += n / (double)devRate;
            if (!running) { ac->Start(); running = true; }
        }
        if (ac && running) ac->Stop();
        if (rc) rc->Release();
        if (ac) ac->Release();
        if (dev) dev->Release();
        if (en) en->Release();
        CoUninitialize();
    }
};

// ---------------------------------------------------------------------
//  Exportar a MP4
// ---------------------------------------------------------------------
struct ExportJob {
    Project p;
    std::wstring file;
    int quality = 1;
    std::atomic<int> frame{ 0 }, total{ 0 };
    std::atomic<bool> cancel{ false }, done{ false };
    bool ok = false;
    std::wstring err, codec;
    double secs = 0;
};

static void RunExport(ExportJob* j) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    LONGLONG t0 = QpcNow();
    const Project& p = j->p;
    double dur = p.Duration();
    int N = std::max(1, (int)ceil(dur * p.fps - 0.001));
    j->total = N;
    Encoder enc;
    if (dur <= 0) j->err = L"el proyecto está vacío";
    else if (!enc.Open(j->file, p.W, p.H, p.fps, KbpsFor(p.W, p.H, p.fps, j->quality), true, j->err)) {}
    else {
        j->codec = enc.codecName;
        Composer cp;
        Dib f;
        f.Make(p.W, p.H);
        std::vector<int16_t> pcm(4800 * 2);
        long long aDone = 0, aTotal = (long long)(N * 48000LL / p.fps);
        bool fail = false;
        for (int n = 0; n < N && !j->cancel; ++n) {
            double t = (double)n / p.fps;
            Compose(p, t, f, cp, true);
            if (!enc.WriteVideo(f, (LONGLONG)n * 10000000LL / p.fps, 10000000LL / p.fps)) { j->err = L"falló el codificador de vídeo"; fail = true; break; }
            long long aTarget = std::min(aTotal, (long long)((n + 1) * 48000LL / p.fps));
            while (aDone < aTarget) {
                int chunk = (int)std::min<long long>(4800, aTarget - aDone);
                MixAudio(p, aDone / 48000.0, chunk, pcm.data());
                enc.WriteAudio(pcm.data(), chunk, aDone * 10000000LL / 48000);
                aDone += chunk;
            }
            j->frame = n + 1;
        }
        bool closed = enc.Close();
        if (j->cancel) { DeleteFileW(j->file.c_str()); j->err = L"cancelado"; }
        else if (!fail && closed) j->ok = true;
        else if (!fail) j->err = L"no se pudo cerrar el archivo";
    }
    j->secs = (QpcNow() - t0) / QpcFreq();
    j->done = true;
    CoUninitialize();
}
