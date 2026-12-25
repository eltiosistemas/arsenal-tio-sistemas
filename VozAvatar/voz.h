// =====================================================================
//  voz.h - Cambiador de voz en tiempo real
//    Micrófono (WASAPI) -> efectos a 48 kHz -> salida (otra tarjeta,
//    audífonos o un cable virtual tipo VB-CABLE para Discord/Zoom/OBS).
//  Created by @tio.sistemas (TikTok)
// =====================================================================
#pragma once
#include "comun.h"
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <mmsystem.h>

static const PROPERTYKEY kPKEY_FriendlyName = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };
static const double kPi = 3.14159265358979323846;
static const int kRate = 48000;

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
static bool IsVirtualCable(const std::wstring& name) {
    std::wstring l = Lower(name);
    return l.find(L"cable") != std::wstring::npos || l.find(L"voicemeeter") != std::wstring::npos || l.find(L"virtual") != std::wstring::npos;
}

// ---------------------------------------------------------------------
//  Efectos
// ---------------------------------------------------------------------
struct VoiceParams {
    float pitch = 0;      // semitonos -12..+12
    float robot = 0;      // 0..1
    float robotHz = 70;   // frecuencia del modulador
    float dist = 0;       // 0..1
    float radio = 0;      // 0..1
    float echo = 0;       // 0..1
    float reverb = 0;     // 0..1
    float trem = 0;       // 0..1 (fantasma)
    float vol = 1.0f;     // 0..2
    float gate = 0.35f;   // 0..1 puerta de ruido
    bool bypass = false;
};
struct Preset { const wchar_t* name; const wchar_t* icon; VoiceParams p; };
static VoiceParams VP(float pitch, float robot, float robotHz, float dist, float radio, float echo, float reverb, float trem) {
    VoiceParams v; v.pitch = pitch; v.robot = robot; v.robotHz = robotHz; v.dist = dist; v.radio = radio; v.echo = echo; v.reverb = reverb; v.trem = trem; return v;
}
static const Preset kPresets[] = {
    { L"Normal",      L"\U0001F642", VP(0, 0, 70, 0, 0, 0, 0, 0) },
    { L"Monstruo",    L"\U0001F479", VP(-8, 0, 70, 0.25f, 0, 0, 0.25f, 0) },
    { L"Ardilla",     L"\U0001F43F", VP(8, 0, 70, 0, 0, 0, 0, 0) },
    { L"Robot",       L"\U0001F916", VP(0, 0.85f, 70, 0.1f, 0, 0.1f, 0.1f, 0) },
    { L"Alien",       L"\U0001F47D", VP(5, 0.45f, 28, 0, 0, 0.15f, 0.25f, 0.3f) },
    { L"Villano",     L"\U0001F608", VP(-5, 0.12f, 45, 0.2f, 0, 0, 0.35f, 0) },
    { L"Hacker",      L"\U0001F576", VP(-4, 0.35f, 55, 0.08f, 0.45f, 0, 0.1f, 0) },
    { L"Gigante",     L"\U0001F98D", VP(-11, 0, 70, 0.1f, 0, 0.2f, 0.55f, 0) },
    { L"Fantasma",    L"\U0001F47B", VP(3, 0, 70, 0, 0, 0.35f, 0.7f, 0.6f) },
    { L"Cueva",       L"\U0001F3D4", VP(0, 0, 70, 0, 0, 0.45f, 0.8f, 0) },
    { L"Tel\u00e9fono", L"\U0001F4DE", VP(0, 0, 70, 0.15f, 1.0f, 0, 0, 0) },
    { L"Meg\u00e1fono", L"\U0001F4E2", VP(0, 0, 70, 0.55f, 0.75f, 0.12f, 0.1f, 0) },
    { L"M\u00e1s aguda", L"\u2B06", VP(4, 0, 70, 0, 0, 0, 0, 0) },
    { L"M\u00e1s grave", L"\u2B07", VP(-4, 0, 70, 0, 0, 0, 0.05f, 0) },
};
static const int kNumPresets = sizeof(kPresets) / sizeof(kPresets[0]);

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void Set(bool high, double f, double q = 0.707) {
        double w = 2 * kPi * f / kRate, c = cos(w), s = sin(w), al = s / (2 * q), a0 = 1 + al;
        if (high) { b0 = (1 + c) / 2; b1 = -(1 + c); b2 = (1 + c) / 2; }
        else { b0 = (1 - c) / 2; b1 = 1 - c; b2 = (1 - c) / 2; }
        a1 = -2 * c; a2 = 1 - al;
        b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
    }
    float Run(float x) { double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return (float)y; }
};
// Cambio de tono con dos lecturas de una línea de retardo que se cruzan (baja latencia)
// Cada lectura, al reiniciarse, se alinea con la otra por correlación
// (así no hay saltos de fase y el tono sale exacto).
struct PitchShifter {
    static const int N = 8192, L = 640, M = 240;
    float buf[N] = {};
    int w = 0;
    const double win = 2048;   // ~43 ms
    double c[2] = { 0, 1024 };
    int o[2] = { 0, 0 };
    float Read(double d) {
        double pos = w - 2 - d;
        while (pos < 0) pos += N;
        int i0 = (int)pos;
        double f = pos - i0;
        return (float)(buf[i0 % N] * (1 - f) + buf[(i0 + 1) % N] * f);
    }
    float At(int d) { int i = w - 2 - d; while (i < 0) i += N; return buf[i % N]; }
    int Align(int i) {
        int j = 1 - i;
        int dj = (int)(c[j] + o[j]), base = (int)c[i];
        double best = -1e30;
        int bo = 0;
        for (int off = 0; off <= L; off += 2) {
            double s = 0, e = 1e-9;
            for (int k = 0; k < M; k += 2) { float a = At(base + off + k); s += a * At(dj + k); e += a * a; }
            double sc = s / sqrt(e);
            if (sc > best) { best = sc; bo = off; }
        }
        return bo;
    }
    float Run(float x, double ratio) {
        buf[w] = x;
        float y;
        if (fabs(ratio - 1) < 1e-4) y = Read(0);
        else {
            double acc = 0;
            for (int i = 0; i < 2; ++i) {
                c[i] += 1 - ratio;
                bool reset = false;
                if (c[i] < 0) { c[i] += win; reset = true; }
                else if (c[i] >= win) { c[i] -= win; reset = true; }
                if (reset) o[i] = Align(i);
                double g = sin(kPi * c[i] / win);
                acc += Read(c[i] + o[i]) * g * g;
            }
            y = (float)acc;
        }
        w = (w + 1) % N;
        return y;
    }
};
struct Comb {
    std::vector<float> b; int i = 0; float store = 0;
    void Init(int n) { b.assign(n, 0); i = 0; store = 0; }
    float Run(float x, float fb, float damp) {
        float o = b[i];
        store = o * (1 - damp) + store * damp;
        b[i] = x + store * fb;
        if (++i >= (int)b.size()) i = 0;
        return o;
    }
};
struct Allpass {
    std::vector<float> b; int i = 0;
    void Init(int n) { b.assign(n, 0); i = 0; }
    float Run(float x) {
        float o = b[i];
        b[i] = x + o * 0.5f;
        if (++i >= (int)b.size()) i = 0;
        return o - x;
    }
};
struct VoiceFx {
    Biquad hp80, radHp, radLp;
    PitchShifter ps;
    Comb comb[4];
    Allpass ap[2];
    std::vector<float> echoBuf, robBuf;
    int echoI = 0, robI = 0;
    double t = 0;
    float env = 0, gateG = 0;
    void Init() {
        hp80.Set(true, 80);
        radHp.Set(true, 450, 0.8);
        radLp.Set(false, 3000, 0.8);
        const int cl[4] = { 1215, 1293, 1390, 1476 };
        for (int k = 0; k < 4; ++k) comb[k].Init(cl[k]);
        ap[0].Init(605); ap[1].Init(480);
        echoBuf.assign(kRate * 3 / 10, 0);
        robBuf.assign(kRate / 100, 0);
        echoI = robI = 0;
        t = 0;
    }
    // Procesa n muestras en el sitio. Devuelve el nivel de voz (RMS tras la puerta).
    float Process(float* x, int n, const VoiceParams& p) {
        double ratio = pow(2.0, p.pitch / 12.0);
        float thr = (float)pow(10.0, (-72 + 44 * p.gate) / 20.0);   // -72..-28 dB
        double sum = 0;
        for (int i = 0; i < n; ++i) {
            float s = hp80.Run(x[i]);
            // puerta de ruido
            float a = fabsf(s);
            env = a > env ? env + (a - env) * 0.2f : env + (a - env) * 0.0015f;
            float tg = (p.gate <= 0.01f || env > thr) ? 1.0f : 0.0f;
            gateG += (tg - gateG) * (tg > gateG ? 0.05f : 0.0008f);
            s *= gateG;
            sum += (double)s * s;
            if (!p.bypass) {
                s = ps.Run(s, ratio);
                if (p.robot > 0.001f) {
                    float car = (float)sin(2 * kPi * p.robotHz * t);
                    float rm = s * car * 1.6f;
                    float o = robBuf[robI];
                    robBuf[robI] = s + o * 0.55f;
                    if (++robI >= (int)robBuf.size()) robI = 0;
                    float metal = (rm + o * 0.6f) * 0.8f;
                    s = s * (1 - p.robot) + metal * p.robot;
                }
                if (p.dist > 0.001f) {
                    float d = 1 + 24 * p.dist;
                    s = (float)(tanh(s * d) / tanh(d)) * (0.6f + 0.4f * (1 - p.dist)) * p.dist + s * (1 - p.dist);
                }
                if (p.radio > 0.001f) { float r = radLp.Run(radHp.Run(s)) * 1.6f; s = s * (1 - p.radio) + r * p.radio; }
                if (p.trem > 0.001f) s *= 1 - p.trem * 0.45f * (1 + (float)sin(2 * kPi * 5.5 * t));
                if (p.echo > 0.001f) {
                    float e = echoBuf[echoI];
                    echoBuf[echoI] = s + e * (0.25f + 0.4f * p.echo);
                    if (++echoI >= (int)echoBuf.size()) echoI = 0;
                    s += e * (0.35f + 0.4f * p.echo) * std::min(1.0f, p.echo * 3);
                }
                if (p.reverb > 0.001f) {
                    float in = s * 0.15f, r = 0;
                    float fb = 0.78f + 0.17f * p.reverb;
                    for (int k = 0; k < 4; ++k) r += comb[k].Run(in, fb, 0.25f);
                    r = ap[1].Run(ap[0].Run(r));
                    s = s * (1 - 0.35f * p.reverb) + r * (0.9f * p.reverb + 0.2f);
                }
            }
            s *= p.vol;
            if (s > 0.9f) s = 0.9f + 0.1f * tanhf((s - 0.9f) * 10);
            else if (s < -0.9f) s = -0.9f + 0.1f * tanhf((s + 0.9f) * 10);
            x[i] = s;
            t += 1.0 / kRate;
            if (t > 1000) t -= 1000;
        }
        return (float)sqrt(sum / std::max(1, n));
    }
};

// ---------------------------------------------------------------------
//  Abrir un dispositivo (formato 48 kHz float, Windows convierte)
// ---------------------------------------------------------------------
struct WasapiStream {
    IMMDevice* dev = nullptr;
    IAudioClient* ac = nullptr;
    IAudioCaptureClient* cap = nullptr;
    IAudioRenderClient* ren = nullptr;
    UINT32 bufFrames = 0;
    int ch = 1;
    std::wstring name;
    bool Open(const std::wstring& id, bool capture, int channels, std::wstring& err) {
        IMMDeviceEnumerator* en = nullptr;
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en);
        if (SUCCEEDED(hr)) hr = id.empty() ? en->GetDefaultAudioEndpoint(capture ? eCapture : eRender, eCommunications, &dev) : en->GetDevice(id.c_str(), &dev);
        if (en) en->Release();
        if (FAILED(hr) || !dev) { err = capture ? L"No hay micr\u00f3fono" : L"No hay salida de audio"; return false; }
        IPropertyStore* ps = nullptr;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &ps))) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(ps->GetValue(kPKEY_FriendlyName, &pv)) && pv.vt == VT_LPWSTR) name = pv.pwszVal;
            PropVariantClear(&pv);
            ps->Release();
        }
        hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac);
        if (FAILED(hr)) { err = L"No se pudo abrir " + name; return false; }
        WAVEFORMATEXTENSIBLE wf = {};
        wf.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        wf.Format.nChannels = (WORD)channels;
        wf.Format.nSamplesPerSec = kRate;
        wf.Format.wBitsPerSample = 32;
        wf.Format.nBlockAlign = (WORD)(4 * channels);
        wf.Format.nAvgBytesPerSec = kRate * wf.Format.nBlockAlign;
        wf.Format.cbSize = 22;
        wf.Samples.wValidBitsPerSample = 32;
        wf.dwChannelMask = channels == 1 ? SPEAKER_FRONT_CENTER : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
        wf.SubFormat = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };   // IEEE float
        DWORD flags = 0x80000000 /*AUTOCONVERTPCM*/ | 0x08000000 /*SRC_DEFAULT_QUALITY*/;
        hr = ac->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, capture ? 200000 : 400000, 0, (WAVEFORMATEX*)&wf, nullptr);
        if (FAILED(hr)) { err = Fmt(L"%s no acepta el formato (0x%08X)", name.c_str(), (unsigned)hr); return false; }
        ch = channels;
        ac->GetBufferSize(&bufFrames);
        hr = capture ? ac->GetService(__uuidof(IAudioCaptureClient), (void**)&cap) : ac->GetService(__uuidof(IAudioRenderClient), (void**)&ren);
        if (SUCCEEDED(hr)) hr = ac->Start();
        if (FAILED(hr)) { err = L"No se pudo iniciar " + name; return false; }
        return true;
    }
    void Close() {
        if (ac) ac->Stop();
        if (cap) cap->Release();
        if (ren) ren->Release();
        if (ac) ac->Release();
        if (dev) dev->Release();
        cap = nullptr; ren = nullptr; ac = nullptr; dev = nullptr;
    }
    // escribe hasta n muestras mono (duplicadas a estéreo); devuelve las escritas
    int Write(const float* m, int n, int targetFrames) {
        UINT32 pad = 0;
        if (FAILED(ac->GetCurrentPadding(&pad))) return -1;
        int room = (int)std::min<UINT32>(bufFrames - pad, (UINT32)std::max(0, targetFrames - (int)pad));
        int k = std::min(room, n);
        if (k <= 0) return 0;
        BYTE* d = nullptr;
        if (FAILED(ren->GetBuffer(k, &d))) return -1;
        float* f = (float*)d;
        for (int i = 0; i < k; ++i) for (int c = 0; c < ch; ++c) f[i * ch + c] = m[i];
        ren->ReleaseBuffer(k, 0);
        return k;
    }
    int Padding() { UINT32 p = 0; ac->GetCurrentPadding(&p); return (int)p; }
};

// ---------------------------------------------------------------------
//  Motor
// ---------------------------------------------------------------------
struct VoiceEngine {
    std::wstring inId, outId, monId;   // vacío = predeterminado; monId vacío = sin escucharme
    bool monitorOn = false, outOn = true;   // outOn=false: solo se mide la voz (boca del avatar)
    std::mutex pmx;
    VoiceParams params;
    std::atomic<bool> running{ false }, stop{ false };
    std::atomic<float> inPeak{ 0 }, outPeak{ 0 }, level{ 0 };
    std::atomic<int> latencyMs{ 0 };
    std::wstring err, inName, outName, monName;
    std::mutex wmx;
    std::vector<float> scope = std::vector<float>(1024, 0.0f);   // últimas muestras de salida
    int scopeI = 0;
    // grabación
    std::mutex rmx;
    bool recording = false;
    std::vector<int16_t> rec;
    std::thread th;

    void SetParams(const VoiceParams& p) { std::lock_guard<std::mutex> l(pmx); params = p; }
    VoiceParams GetParams() { std::lock_guard<std::mutex> l(pmx); return params; }
    void Start() {
        Stop();
        stop = false;
        err.clear();
        th = std::thread([this] { Run(); });
    }
    void Stop() { stop = true; if (th.joinable()) th.join(); running = false; }
    void StartRec() { std::lock_guard<std::mutex> l(rmx); rec.clear(); recording = true; }
    std::vector<int16_t> StopRec() { std::lock_guard<std::mutex> l(rmx); recording = false; std::vector<int16_t> r; r.swap(rec); return r; }
    float RecSeconds() { std::lock_guard<std::mutex> l(rmx); return rec.size() / (float)kRate; }

    void Run() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        timeBeginPeriod(1);
        DWORD task = 0;
        HANDLE av = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
        WasapiStream in, out, mon;
        std::wstring e;
        if (!in.Open(inId, true, 1, e) || (outOn && !out.Open(outId, false, 2, e)) || (monitorOn && !mon.Open(monId, false, 2, e))) {
            err = e;
            in.Close(); out.Close(); mon.Close();
            if (av) AvRevertMmThreadCharacteristics(av);
            timeEndPeriod(1);
            CoUninitialize();
            return;
        }
        inName = in.name; outName = outOn ? out.name : L""; monName = monitorOn ? mon.name : L"";
        VoiceFx fx;
        fx.Init();
        std::vector<float> fifo, fifoM, blk;
        const int target = kRate * 30 / 1000;     // 30 ms en la salida
        running = true;
        while (!stop) {
            Sleep(2);
            UINT32 n = 0;
            bool fail = false;
            for (;;) {
                if (FAILED(in.cap->GetNextPacketSize(&n))) { fail = true; break; }
                if (!n) break;
                BYTE* d = nullptr;
                UINT32 frames = 0;
                DWORD fl = 0;
                if (FAILED(in.cap->GetBuffer(&d, &frames, &fl, nullptr, nullptr))) { fail = true; break; }
                blk.assign(frames, 0.0f);
                if (!(fl & AUDCLNT_BUFFERFLAGS_SILENT)) memcpy(blk.data(), d, frames * sizeof(float));
                in.cap->ReleaseBuffer(frames);
                float pk = 0;
                for (float s : blk) pk = std::max(pk, fabsf(s));
                if (pk > inPeak) inPeak = pk;
                VoiceParams p = GetParams();
                float lv = fx.Process(blk.data(), (int)blk.size(), p);
                level = level * 0.6f + lv * 0.4f;
                pk = 0;
                for (float s : blk) pk = std::max(pk, fabsf(s));
                if (pk > outPeak) outPeak = pk;
                fifo.insert(fifo.end(), blk.begin(), blk.end());
                if (monitorOn) fifoM.insert(fifoM.end(), blk.begin(), blk.end());
                {
                    std::lock_guard<std::mutex> l(wmx);
                    for (float s : blk) { scope[scopeI] = s; scopeI = (scopeI + 1) % (int)scope.size(); }
                }
                {
                    std::lock_guard<std::mutex> l(rmx);
                    if (recording && rec.size() < (size_t)kRate * 60 * 30)
                        for (float s : blk) rec.push_back((int16_t)std::max(-32767.0f, std::min(32767.0f, s * 32767)));
                }
            }
            if (fail) { err = L"El micr\u00f3fono se desconect\u00f3"; break; }
            // no acumular retraso: si sobra más de 80 ms se descarta lo viejo
            auto feed = [&](WasapiStream& s, std::vector<float>& q) -> bool {
                if ((int)q.size() > kRate * 8 / 100) q.erase(q.begin(), q.end() - kRate * 3 / 100);
                if (q.empty()) return true;
                int w = s.Write(q.data(), (int)q.size(), target);
                if (w < 0) return false;
                q.erase(q.begin(), q.begin() + w);
                return true;
            };
            if (!outOn) fifo.clear();
            else if (!feed(out, fifo)) { err = L"La salida de audio se desconect\u00f3"; break; }
            if (monitorOn && !feed(mon, fifoM)) { err = L"Los aud\u00edfonos se desconectaron"; break; }
            latencyMs = outOn ? (int)((out.Padding() + fifo.size()) * 1000 / kRate) + 25 : 0;
        }
        running = false;
        in.Close(); out.Close(); mon.Close();
        if (av) AvRevertMmThreadCharacteristics(av);
        timeEndPeriod(1);
        CoUninitialize();
    }
};

static bool SaveWav16(const std::wstring& path, const std::vector<int16_t>& s, int rate) {
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return false;
    uint32_t data = (uint32_t)(s.size() * 2), riff = 36 + data, sr = rate, br = rate * 2, fmtLen = 16;
    uint16_t pcm = 1, ch = 1, ba = 2, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmtLen, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
    fwrite(s.data(), 2, s.size(), f);
    fclose(f);
    return true;
}
