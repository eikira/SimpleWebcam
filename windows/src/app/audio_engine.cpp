#include "audio_engine.h"
#include <algorithm>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <tlhelp32.h>
#include <math.h>
#include <string.h>

#include "../../../common/duck.h"
#include <set>
#include <map>
#include "../common/sw_log.h"

#define ALOG(fmt, ...) swlog::Write(L"app", L"[audio] " fmt, ##__VA_ARGS__)

extern "C" HRESULT WINAPI ActivateAudioInterfaceAsync(LPCWSTR path, REFIID riid, PROPVARIANT* params,
                                                      IActivateAudioInterfaceCompletionHandler* handler,
                                                      IActivateAudioInterfaceAsyncOperation** op);

namespace
{
constexpr int kRate = 48000;
constexpr size_t kPrefill = 960;   // 20 ms collected before a stream starts playing
constexpr size_t kMaxExtra = 4800; // more than 100 ms ahead: skip forward
constexpr size_t kTarget = 1920;   // ... to about 40 ms ahead

// process loopback activation (header is not in MinGW)
struct SwLoopbackParams
{
    DWORD TargetProcessId;
    int ProcessLoopbackMode; // 0 = include target process tree
};
struct SwActivationParams
{
    int ActivationType; // 1 = process loopback
    SwLoopbackParams loop;
};
static const IID kIidAgile = { 0x94ea2b94, 0xe9cc, 0x49e0, { 0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90 } };

template <class T> void Rel(T*& p)
{
    if (p) { p->Release(); p = nullptr; }
}

// ------------------------------------------------------------ ring buffer (stereo float frames)
struct Ring
{
    SRWLOCK lk = SRWLOCK_INIT;
    std::vector<float> buf;
    size_t cap, head = 0, count = 0;
    explicit Ring(size_t frames = kRate) : buf(frames * 2, 0.f), cap(frames) {}
    void Write(const float* in, size_t n)
    {
        AcquireSRWLockExclusive(&lk);
        if (n > cap) { in += (n - cap) * 2; n = cap; }
        if (count + n > cap) // overflow: drop the oldest
        {
            size_t drop = count + n - cap;
            head = (head + drop) % cap;
            count -= drop;
        }
        size_t tail = (head + count) % cap;
        for (size_t i = 0; i < n; ++i)
        {
            buf[tail * 2] = in[i * 2];
            buf[tail * 2 + 1] = in[i * 2 + 1];
            if (++tail == cap) tail = 0;
        }
        count += n;
        ReleaseSRWLockExclusive(&lk);
    }
    size_t Avail()
    {
        AcquireSRWLockShared(&lk);
        size_t c = count;
        ReleaseSRWLockShared(&lk);
        return c;
    }
    void Drop(size_t n)
    {
        AcquireSRWLockExclusive(&lk);
        if (n > count) n = count;
        head = (head + n) % cap;
        count -= n;
        ReleaseSRWLockExclusive(&lk);
    }
    size_t Read(float* out, size_t n)
    {
        AcquireSRWLockExclusive(&lk);
        if (n > count) n = count;
        for (size_t i = 0; i < n; ++i)
        {
            out[i * 2] = buf[head * 2];
            out[i * 2 + 1] = buf[head * 2 + 1];
            if (++head == cap) head = 0;
        }
        count -= n;
        ReleaseSRWLockExclusive(&lk);
        return n;
    }
};

// One consumer of a ring: waits until a little is collected, keeps the delay short.
struct Cons
{
    Ring* r = nullptr;
    bool primed = false;
    size_t Read(float* out, size_t n)
    {
        size_t av = r->Avail();
        if (!primed)
        {
            if (av < kPrefill) return 0;
            primed = true;
        }
        if (av > n + kMaxExtra) r->Drop(av - n - kTarget);
        size_t got = r->Read(out, n);
        if (got < n) primed = false;
        return got;
    }
};

WAVEFORMATEX Fmt48kFloat()
{
    WAVEFORMATEX f = {};
    f.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    f.nChannels = 2;
    f.nSamplesPerSec = kRate;
    f.wBitsPerSample = 32;
    f.nBlockAlign = 8;
    f.nAvgBytesPerSec = kRate * 8;
    return f;
}
WAVEFORMATEX Fmt48k16()
{
    WAVEFORMATEX f = {};
    f.wFormatTag = WAVE_FORMAT_PCM;
    f.nChannels = 2;
    f.nSamplesPerSec = kRate;
    f.wBitsPerSample = 16;
    f.nBlockAlign = 4;
    f.nAvgBytesPerSec = kRate * 4;
    return f;
}

// ------------------------------------------------------------ device helpers
std::wstring Prop(IMMDevice* d, const PROPERTYKEY& key)
{
    std::wstring out;
    IPropertyStore* ps = nullptr;
    if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && ps)
    {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(ps->GetValue(key, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) out = pv.pwszVal;
        PropVariantClear(&pv);
        ps->Release();
    }
    return out;
}

bool IsCable(IMMDevice* d)
{
    std::wstring a = Prop(d, PKEY_DeviceInterface_FriendlyName);
    for (auto& c : a) c = (wchar_t)towlower(c);
    return a.find(L"virtual cable") != std::wstring::npos;
}

std::wstring IdOf(IMMDevice* d)
{
    std::wstring s;
    LPWSTR id = nullptr;
    if (d && SUCCEEDED(d->GetId(&id)) && id) s = id;
    CoTaskMemFree(id);
    return s;
}

// id of the first active VB-CABLE endpoint of that direction
std::wstring FindCable(IMMDeviceEnumerator* en, EDataFlow flow)
{
    std::wstring found;
    IMMDeviceCollection* col = nullptr;
    if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col)) || !col) return found;
    UINT n = 0;
    col->GetCount(&n);
    for (UINT i = 0; i < n && found.empty(); ++i)
    {
        IMMDevice* d = nullptr;
        if (SUCCEEDED(col->Item(i, &d)) && d)
        {
            if (IsCable(d)) found = IdOf(d);
            d->Release();
        }
    }
    col->Release();
    return found;
}

std::wstring DefaultId(IMMDeviceEnumerator* en, EDataFlow flow)
{
    IMMDevice* d = nullptr;
    std::wstring id;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(flow, eConsole, &d)) && d)
    {
        id = IdOf(d);
        d->Release();
    }
    return id;
}

// The default microphone, but never the virtual cable (that would feed itself).
std::wstring DefaultMic(IMMDeviceEnumerator* en)
{
    IMMDevice* d = nullptr;
    std::wstring id;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(eCapture, eConsole, &d)) && d)
    {
        if (!IsCable(d)) id = IdOf(d);
        d->Release();
    }
    if (!id.empty()) return id;
    IMMDeviceCollection* col = nullptr;
    if (SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col)) && col)
    {
        UINT n = 0;
        col->GetCount(&n);
        for (UINT i = 0; i < n && id.empty(); ++i)
        {
            IMMDevice* x = nullptr;
            if (SUCCEEDED(col->Item(i, &x)) && x)
            {
                if (!IsCable(x)) id = IdOf(x);
                x->Release();
            }
        }
        col->Release();
    }
    return id;
}

bool DeviceActive(IMMDeviceEnumerator* en, const std::wstring& id)
{
    IMMDevice* d = nullptr;
    bool ok = false;
    if (SUCCEEDED(en->GetDevice(id.c_str(), &d)) && d)
    {
        DWORD st = 0;
        ok = SUCCEEDED(d->GetState(&st)) && st == DEVICE_STATE_ACTIVE;
        d->Release();
    }
    return ok;
}

std::vector<DWORD> ProcessTree(DWORD root)
{
    std::map<DWORD, std::vector<DWORD>> kids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32W pe = { sizeof(pe) };
        if (Process32FirstW(snap, &pe))
            do kids[pe.th32ParentProcessID].push_back(pe.th32ProcessID);
            while (Process32NextW(snap, &pe));
        CloseHandle(snap);
    }
    std::vector<DWORD> all = { root };
    for (size_t i = 0; i < all.size() && all.size() < 512; ++i)
    {
        auto it = kids.find(all[i]);
        if (it != kids.end())
            for (DWORD k : it->second) all.push_back(k);
    }
    return all;
}

// The browser's own output is made (almost) inaudible by turning its audio sessions down to kQuietVol. A real mute
// would also silence the process loopback capture, because that capture is taken after the session volume; the
// capture is therefore boosted by 1/kQuietVol again. quiet=false restores full volume.
const float kQuietVol = 0.003f;
int MuteBrowserSessions(IMMDeviceEnumerator* en, DWORD root, bool quiet)
{
    int n = 0;
    IMMDevice* dev = nullptr;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) return 0;
    IAudioSessionManager2* mgr = nullptr;
    if (SUCCEEDED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr)) && mgr)
    {
        std::vector<DWORD> t = ProcessTree(root);
        std::set<DWORD> tree(t.begin(), t.end());
        IAudioSessionEnumerator* se = nullptr;
        if (SUCCEEDED(mgr->GetSessionEnumerator(&se)) && se)
        {
            int count = 0;
            se->GetCount(&count);
            for (int i = 0; i < count; ++i)
            {
                IAudioSessionControl* sc = nullptr;
                if (FAILED(se->GetSession(i, &sc)) || !sc) continue;
                IAudioSessionControl2* sc2 = nullptr;
                DWORD pid = 0;
                if (SUCCEEDED(sc->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&sc2)) && sc2)
                {
                    sc2->GetProcessId(&pid);
                    sc2->Release();
                }
                if (pid && tree.count(pid))
                {
                    ISimpleAudioVolume* v = nullptr;
                    if (SUCCEEDED(sc->QueryInterface(__uuidof(ISimpleAudioVolume), (void**)&v)) && v)
                    {
                        BOOL cur = FALSE;
                        v->GetMute(&cur);
                        if (cur) v->SetMute(FALSE, nullptr);
                        float vol = 1.f;
                        v->GetMasterVolume(&vol);
                        const float want = quiet ? kQuietVol : 1.0f;
                        if (fabsf(vol - want) > 0.0005f) v->SetMasterVolume(want, nullptr);
                        v->Release();
                        ++n;
                    }
                }
                sc->Release();
            }
            se->Release();
        }
        mgr->Release();
    }
    dev->Release();
    return n;
}

// completion handler for ActivateAudioInterfaceAsync; it is called on another thread, so it must be agile
struct ActHandler final : IActivateAudioInterfaceCompletionHandler
{
    LONG ref = 1;
    HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT hr = E_FAIL;
    IAudioClient* client = nullptr;
    ~ActHandler() { if (ev) CloseHandle(ev); }
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == __uuidof(IActivateAudioInterfaceCompletionHandler) || riid == kIidAgile)
        {
            *ppv = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&ref); }
    STDMETHODIMP_(ULONG) Release() override
    {
        LONG r = InterlockedDecrement(&ref);
        if (!r) delete this;
        return (ULONG)r;
    }
    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override
    {
        HRESULT act = E_FAIL;
        IUnknown* u = nullptr;
        if (SUCCEEDED(op->GetActivateResult(&act, &u)) && SUCCEEDED(act) && u)
            u->QueryInterface(__uuidof(IAudioClient), (void**)&client);
        hr = act;
        if (u) u->Release();
        SetEvent(ev);
        return S_OK;
    }
};

} // namespace

// ================================================================== engine

struct Stream
{
    HANDLE thread = nullptr;
    std::atomic<bool> stop{ false }, alive{ false };
    std::wstring id;
    DWORD pid = 0;
    void Join()
    {
        stop = true;
        if (thread)
        {
            WaitForSingleObject(thread, 3000);
            CloseHandle(thread);
            thread = nullptr;
        }
        alive = false;
    }
};

struct AudioEngine::Impl
{
    Ring micV, micM, ovV, ovM; // microphone / overlay, for the virtual mic and for the monitor
    AudioMix* mix = nullptr;

    SRWLOCK lk = SRWLOCK_INIT;
    std::wstring micSel;
    DWORD ovPid = 0;

    HANDLE ctl = nullptr;
    std::atomic<bool> quit{ false };

    Stream mic, ov, vmic, mon;
    std::atomic<bool> cable{ false }, micOk{ false }, ovOk{ false }, vmicOk{ false }, monOk{ false };
    std::atomic<float> micPeak{ 0 }, ovPeak{ 0 };
    std::atomic<float> ovWinMax{ 0 };               // loudest overlay sample since the control loop last looked
    std::atomic<long> micPk{ 0 }, micSil{ 0 }, ovPk{ 0 }, ovSil{ 0 }; // capture packets (all / flagged silent)
    std::atomic<float> ovComp{ 1.f };               // gain that undoes the quiet browser volume in the capture
    std::atomic<bool> ovFix{ false };               // capture saw a session that is not quiet yet: re-apply now
    std::atomic<bool> ovMonSuppress{ true };        // overlay monitor path off while the browser's own sound is audible
    std::atomic<int> ovMode{ 0 };                   // 0 probing, 1 browser muted + monitor, 2 direct (muting breaks capture), 3 testing
    std::atomic<int> winMic{ -1 };
    std::atomic<float> duckGain{ 1.f };             // current ducking gain of the overlay in the virtual mic (1 = not lowered)

    struct CapCtx
    {
        Impl* s;
        Stream* st;
        IAudioClient* client;
        HANDLE ev;
        bool is16;
        bool overlay;
    };
    struct RenCtx
    {
        Impl* s;
        Stream* st;
        IAudioClient* client;
        HANDLE ev;
        bool monitor;
    };

    static DWORD WINAPI CapProc(void* p);
    static DWORD WINAPI RenProc(void* p);
    static DWORD WINAPI CtlProc(void* p);
    void Control();
    bool StartMic(IMMDeviceEnumerator* en, const std::wstring& id);
    bool StartOverlay(DWORD pid);
    bool StartRender(IMMDeviceEnumerator* en, Stream& st, const std::wstring& id, bool monitor);
    void MixInto(bool monitor, Cons& cm, Cons& co, float& gm, float& go, Duck* dk, float* out, UINT32 n, std::vector<float>& a,
                 std::vector<float>& b);
};

DWORD WINAPI AudioEngine::Impl::CapProc(void* p)
{
    CapCtx* c = static_cast<CapCtx*>(p);
    Impl* s = c->s;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IAudioCaptureClient* cap = nullptr;
    HRESULT hr = c->client->GetService(__uuidof(IAudioCaptureClient), (void**)&cap);
    if (SUCCEEDED(hr) && SUCCEEDED(c->client->Start()))
    {
        std::vector<float> tmp;
        std::atomic<float>& peak = c->overlay ? s->ovPeak : s->micPeak;
        while (!c->st->stop)
        {
            DWORD w = WaitForSingleObject(c->ev, 200);
            if (w == WAIT_FAILED) break;
            bool bad = false;
            UINT32 n = 0;
            while (SUCCEEDED(cap->GetNextPacketSize(&n)) && n)
            {
                BYTE* d = nullptr;
                UINT32 fr = 0;
                DWORD fl = 0;
                if (FAILED(cap->GetBuffer(&d, &fr, &fl, nullptr, nullptr))) { bad = true; break; }
                ((c->overlay ? s->ovPk : s->micPk))++;
                if (fl & AUDCLNT_BUFFERFLAGS_SILENT) ((c->overlay ? s->ovSil : s->micSil))++;
                tmp.assign((size_t)fr * 2, 0.f);
                if (!(fl & AUDCLNT_BUFFERFLAGS_SILENT) && d)
                {
                    if (c->is16)
                    {
                        const int16_t* in = (const int16_t*)d;
                        for (size_t i = 0; i < (size_t)fr * 2; ++i) tmp[i] = in[i] / 32768.0f;
                    }
                    else
                        memcpy(tmp.data(), d, (size_t)fr * 8);
                }
                cap->ReleaseBuffer(fr);
                float pk = 0;
                for (float v : tmp) pk = fmaxf(pk, fabsf(v));
                if (c->overlay)
                {
                    const float comp = s->ovComp.load();
                    if (comp > 1.5f)
                    {
                        if (pk > 0.05f) // far louder than a quiet session can be: that session is not turned down yet
                        {
                            std::fill(tmp.begin(), tmp.end(), 0.f);
                            pk = 0;
                            s->ovFix = true;
                        }
                        else
                        {
                            for (float& v : tmp) v = fmaxf(-1.f, fminf(1.f, v * comp));
                            pk *= comp;
                            if (pk > 1.f) pk = 1.f;
                        }
                    }
                }
                peak = fmaxf(pk, peak.load() * 0.9f);
                if (c->overlay && pk > s->ovWinMax.load()) s->ovWinMax = pk;
                if (c->overlay) { s->ovV.Write(tmp.data(), fr); s->ovM.Write(tmp.data(), fr); }
                else { s->micV.Write(tmp.data(), fr); s->micM.Write(tmp.data(), fr); }
            }
            if (bad) break;
            if (w == WAIT_TIMEOUT) peak = peak.load() * 0.9f;
        }
        c->client->Stop();
    }
    else
        ALOG(L"capture start failed 0x%08lX", (unsigned long)hr);
    Rel(cap);
    Rel(c->client);
    CloseHandle(c->ev);
    c->st->alive = false;
    (c->overlay ? s->ovOk : s->micOk) = false;
    delete c;
    CoUninitialize();
    return 0;
}

void AudioEngine::Impl::MixInto(bool monitor, Cons& cm, Cons& co, float& gm, float& go, Duck* dk, float* out, UINT32 n,
                                std::vector<float>& a, std::vector<float>& b)
{
    a.assign((size_t)n * 2, 0.f);
    b.assign((size_t)n * 2, 0.f);
    cm.Read(a.data(), n);
    co.Read(b.data(), n);
    const float tm = monitor ? (mix->micMonMute ? 0.f : mix->micMon.load()) : (mix->micOutMute ? 0.f : mix->micOut.load());
    const float to = monitor ? ((mix->ovMonMute || ovMonSuppress) ? 0.f : mix->ovMon.load()) : (mix->ovOutMute ? 0.f : mix->ovOut.load());

    // Ducking (duck.h): only for the virtual microphone, and not while the microphone is muted towards it.
    const bool duck = dk && mix->duckOn && !mix->micOutMute;
    const DuckParams dp(mix->duckThr, mix->duckTo);

    for (UINT32 i = 0; i < n; ++i)
    {
        float k = (float)(i + 1) / (float)n; // short ramp to the new value, no clicks
        float g1 = gm + (tm - gm) * k, g2 = go + (to - go) * k;
        if (dk) g2 *= DuckStep(*dk, dp, fmaxf(fabsf(a[i * 2]), fabsf(a[i * 2 + 1])), duck);
        for (int ch = 0; ch < 2; ++ch)
        {
            float v = a[i * 2 + ch] * g1 + b[i * 2 + ch] * g2;
            out[i * 2 + ch] = v > 1.f ? 1.f : (v < -1.f ? -1.f : v);
        }
    }
    gm = tm;
    go = to;
    if (dk) duckGain = dk->g;
}

DWORD WINAPI AudioEngine::Impl::RenProc(void* p)
{
    RenCtx* c = static_cast<RenCtx*>(p);
    Impl* s = c->s;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IAudioRenderClient* rc = nullptr;
    UINT32 total = 0;
    HRESULT hr = c->client->GetService(__uuidof(IAudioRenderClient), (void**)&rc);
    if (SUCCEEDED(hr)) hr = c->client->GetBufferSize(&total);
    if (SUCCEEDED(hr))
    {
        BYTE* d = nullptr;
        if (SUCCEEDED(rc->GetBuffer(total, &d))) rc->ReleaseBuffer(total, AUDCLNT_BUFFERFLAGS_SILENT);
        Cons cm, co;
        cm.r = c->monitor ? &s->micM : &s->micV;
        co.r = c->monitor ? &s->ovM : &s->ovV;
        float gm = 0, go = 0;
        Duck duck;
        std::vector<float> a, b;
        if (SUCCEEDED(c->client->Start()))
        {
            while (!c->st->stop)
            {
                if (WaitForSingleObject(c->ev, 100) == WAIT_FAILED) break;
                UINT32 pad = 0;
                if (FAILED(c->client->GetCurrentPadding(&pad))) break;
                UINT32 n = total - pad;
                if (!n) continue;
                BYTE* out = nullptr;
                if (FAILED(rc->GetBuffer(n, &out))) break;
                s->MixInto(c->monitor, cm, co, gm, go, c->monitor ? nullptr : &duck, (float*)out, n, a, b);
                rc->ReleaseBuffer(n, 0);
            }
            c->client->Stop();
        }
    }
    else
        ALOG(L"render start failed 0x%08lX", (unsigned long)hr);
    Rel(rc);
    Rel(c->client);
    CloseHandle(c->ev);
    c->st->alive = false;
    (c->monitor ? s->monOk : s->vmicOk) = false;
    delete c;
    CoUninitialize();
    return 0;
}

bool AudioEngine::Impl::StartMic(IMMDeviceEnumerator* en, const std::wstring& id)
{
    mic.Join();
    mic.stop = false;
    mic.id = id;
    IMMDevice* dev = nullptr;
    if (FAILED(en->GetDevice(id.c_str(), &dev)) || !dev) return false;
    IAudioClient* cl = nullptr;
    HRESULT hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&cl);
    std::wstring name = Prop(dev, PKEY_Device_FriendlyName);
    dev->Release();
    if (FAILED(hr) || !cl) { ALOG(L"microphone activate failed 0x%08lX", (unsigned long)hr); return false; }
    WAVEFORMATEX f = Fmt48kFloat();
    hr = cl->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                        0, 0, &f, nullptr);
    if (FAILED(hr)) { ALOG(L"microphone initialize failed 0x%08lX", (unsigned long)hr); cl->Release(); return false; }
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    cl->SetEventHandle(ev);
    CapCtx* c = new CapCtx{ this, &mic, cl, ev, false, false };
    mic.alive = true;
    micOk = true;
    mic.thread = CreateThread(nullptr, 0, CapProc, c, 0, nullptr);
    if (!mic.thread) { mic.alive = false; micOk = false; cl->Release(); CloseHandle(ev); delete c; return false; }
    ALOG(L"microphone: %ls", name.c_str());
    return true;
}

bool AudioEngine::Impl::StartOverlay(DWORD pid)
{
    ov.Join();
    ov.stop = false;
    ov.pid = pid;
    if (!pid) return false;
    SwActivationParams ap = {};
    ap.ActivationType = 1;
    ap.loop.TargetProcessId = pid;
    ap.loop.ProcessLoopbackMode = 0;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(ap);
    pv.blob.pBlobData = (BYTE*)&ap;
    ActHandler* h = new ActHandler();
    IActivateAudioInterfaceAsyncOperation* op = nullptr;
    HRESULT hr = ActivateAudioInterfaceAsync(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &pv, h, &op);
    bool ok = false;
    if (SUCCEEDED(hr) && WaitForSingleObject(h->ev, 5000) == WAIT_OBJECT_0 && SUCCEEDED(h->hr) && h->client)
    {
        IAudioClient* cl = h->client;
        h->client = nullptr;
        const DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                            AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        bool is16 = false;
        WAVEFORMATEX f = Fmt48kFloat();
        hr = cl->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, &f, nullptr);
        if (FAILED(hr))
        {
            // some systems only accept 16 bit for the loopback device: ask the object again with that format
            ALOG(L"overlay loopback float format refused 0x%08lX, trying 16 bit", (unsigned long)hr);
            cl->Release();
            cl = nullptr;
            ActHandler* h2 = new ActHandler();
            IActivateAudioInterfaceAsyncOperation* op2 = nullptr;
            hr = ActivateAudioInterfaceAsync(L"VAD\\Process_Loopback", __uuidof(IAudioClient), &pv, h2, &op2);
            if (SUCCEEDED(hr) && WaitForSingleObject(h2->ev, 5000) == WAIT_OBJECT_0 && SUCCEEDED(h2->hr) && h2->client)
            {
                cl = h2->client;
                h2->client = nullptr;
                WAVEFORMATEX f2 = Fmt48k16();
                is16 = true;
                hr = cl->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, &f2, nullptr);
                if (FAILED(hr)) { cl->Release(); cl = nullptr; }
            }
            Rel(op2);
            h2->Release();
        }
        if (cl && SUCCEEDED(hr))
        {
            HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
            cl->SetEventHandle(ev);
            CapCtx* c = new CapCtx{ this, &ov, cl, ev, is16, true };
            ov.alive = true;
            ovOk = true;
            ov.thread = CreateThread(nullptr, 0, CapProc, c, 0, nullptr);
            if (ov.thread) { ok = true; ALOG(L"overlay sound capture on (browser process %lu, %ls)", (unsigned long)pid, is16 ? L"16 bit" : L"float"); }
            else { ov.alive = false; ovOk = false; cl->Release(); CloseHandle(ev); delete c; }
        }
        else
            ALOG(L"overlay loopback initialize failed 0x%08lX", (unsigned long)hr);
    }
    else
        ALOG(L"overlay loopback activation failed 0x%08lX (result 0x%08lX)", (unsigned long)hr, (unsigned long)h->hr);
    Rel(op);
    if (h->client) h->client->Release();
    h->Release();
    return ok;
}

bool AudioEngine::Impl::StartRender(IMMDeviceEnumerator* en, Stream& st, const std::wstring& id, bool monitor)
{
    st.Join();
    st.stop = false;
    st.id = id;
    IMMDevice* dev = nullptr;
    if (FAILED(en->GetDevice(id.c_str(), &dev)) || !dev) return false;
    IAudioClient* cl = nullptr;
    HRESULT hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&cl);
    std::wstring name = Prop(dev, PKEY_Device_FriendlyName);
    dev->Release();
    if (FAILED(hr) || !cl) return false;
    WAVEFORMATEX f = Fmt48kFloat();
    hr = cl->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                        0, 0, &f, nullptr);
    if (FAILED(hr)) { ALOG(L"%ls initialize failed 0x%08lX", monitor ? L"monitor" : L"virtual mic", (unsigned long)hr); cl->Release(); return false; }
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    cl->SetEventHandle(ev);
    RenCtx* c = new RenCtx{ this, &st, cl, ev, monitor };
    st.alive = true;
    (monitor ? monOk : vmicOk) = true;
    st.thread = CreateThread(nullptr, 0, RenProc, c, 0, nullptr);
    if (!st.thread) { st.alive = false; (monitor ? monOk : vmicOk) = false; cl->Release(); CloseHandle(ev); delete c; return false; }
    ALOG(L"%ls output: %ls", monitor ? L"monitor" : L"virtual microphone", name.c_str());
    return true;
}

DWORD WINAPI AudioEngine::Impl::CtlProc(void* p)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    static_cast<Impl*>(p)->Control();
    CoUninitialize();
    return 0;
}

void AudioEngine::Impl::Control()
{
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en)
    {
        ALOG(L"no audio device enumerator");
        return;
    }
    DWORD lastMute = 0, lastLog = 0, lastLevel = 0;
    DWORD mutedFor = 0, modePid = 0, modeStart = 0;
    int mutedCount = 0, modeFails = 0;
    float testMax = 0;
    std::wstring monWanted;
    while (!quit)
    {
        // ---- virtual cable
        std::wstring cableRender = FindCable(en, eRender);
        std::wstring cableCap = FindCable(en, eCapture);
        cable = !cableRender.empty() && !cableCap.empty();

        // ---- microphone
        AcquireSRWLockShared(&lk);
        std::wstring sel = micSel;
        DWORD pid = ovPid;
        ReleaseSRWLockShared(&lk);
        std::wstring micId = sel;
        if (micId.empty() || !DeviceActive(en, micId)) micId = DefaultMic(en);
        if (!micId.empty() && (!mic.alive || micId != mic.id))
            if (!StartMic(en, micId)) micOk = false;
        if (micId.empty() && mic.alive) { mic.Join(); micOk = false; }

        // ---- virtual microphone (write side of the cable)
        if (cableRender.empty())
        {
            if (vmic.alive) vmic.Join();
            vmicOk = false;
        }
        else if (!vmic.alive || vmic.id != cableRender)
            StartRender(en, vmic, cableRender, false);

        // ---- monitor: the Windows default playback device, never the cable itself
        std::wstring defRender = DefaultId(en, eRender);
        if (defRender.empty() || defRender == cableRender)
        {
            if (mon.alive) mon.Join();
            monOk = false;
        }
        else if (!mon.alive || mon.id != defRender)
            StartRender(en, mon, defRender, true);

        // ---- overlay sound
        if (!pid)
        {
            if (ov.alive || ov.thread) { ov.Join(); ovOk = false; }
        }
        else if (!ov.alive || ov.pid != pid)
            StartOverlay(pid);

        DWORD now = GetTickCount();
        // ---- the browser's own sound: turn it down to kQuietVol and boost our capture to compensate.
        // Probe first (browser audible, monitor path off, nothing doubled). Once the page makes sound, turn the
        // browser's sessions down and check, a second later, that the capture still delivers the sound. If not,
        // restore the volume and stay in "direct" mode: the page is heard directly and the overlay monitor
        // controls are inactive.
        {
            float wm = ovWinMax.exchange(0.f);
            if (!ov.alive || !pid)
            {
                if (mutedFor) MuteBrowserSessions(en, mutedFor, false);
                mutedFor = 0;
                mutedCount = 0;
                ovMode = 0;
                ovComp = 1.f;
                modePid = 0;
                modeFails = 0;
                ovMonSuppress = true;
            }
            else
            {
                if (modePid != pid)
                {
                    modePid = pid;
                    modeFails = 0;
                    ovMode = 0;
                    ovComp = 1.f;
                    ovMonSuppress = true;
                    MuteBrowserSessions(en, pid, false); // clears a change left behind by an earlier run
                    mutedFor = pid;
                    ALOG(L"overlay sound: probing (browser audible until the page makes sound)");
                }
                const int mode = ovMode.load();
                if (mode == 0 && wm > 0.003f)
                {
                    ovComp = 1.f / kQuietVol;
                    mutedCount = MuteBrowserSessions(en, pid, true);
                    mutedFor = pid;
                    lastMute = now;
                    modeStart = now;
                    testMax = 0;
                    ovMode = 3;
                    ALOG(L"overlay sound: turning the browser down (%d sessions), level before %.3f", mutedCount, wm);
                }
                else if (mode == 3)
                {
                    if (now - modeStart >= 1000) testMax = fmaxf(testMax, wm); // evidence only from after the volume change settled
                    if (testMax > 0.003f && now - modeStart >= 1600)
                    {
                        ovMode = 1;
                        ovMonSuppress = false;
                        ALOG(L"overlay sound: capture survives the turn-down (level %.3f), monitor path on", testMax);
                    }
                    else if (now - modeStart > 4000)
                    {
                        ovComp = 1.f;
                        MuteBrowserSessions(en, pid, false);
                        if (++modeFails >= 2)
                        {
                            ovMode = 2;
                            ALOG(L"overlay sound: turning the browser down silences the capture, using direct sound (monitor controls inactive)");
                        }
                        else
                        {
                            ovMode = 0;
                            ALOG(L"overlay sound: capture silent after turn-down, retrying");
                        }
                    }
                }
                if ((ovMode == 1 || ovMode == 3) && (now - lastMute > 150 || ovFix.exchange(false)))
                {
                    lastMute = now;
                    mutedCount = MuteBrowserSessions(en, pid, true);
                }
            }
        }

        // ---- Windows' own level of the chosen microphone (shown read only)
        if (now - lastLevel > 1000)
        {
            lastLevel = now;
            int pct = -1;
            IMMDevice* d = nullptr;
            if (!micId.empty() && SUCCEEDED(en->GetDevice(micId.c_str(), &d)) && d)
            {
                IAudioEndpointVolume* ev = nullptr;
                if (SUCCEEDED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&ev)) && ev)
                {
                    float lv = 0;
                    if (SUCCEEDED(ev->GetMasterVolumeLevelScalar(&lv))) pct = (int)(lv * 100.f + 0.5f);
                    ev->Release();
                }
                d->Release();
            }
            winMic = pct;
        }
        if (now - lastLog > 5000)
        {
            lastLog = now;
            if (pid)
                ALOG(L"levels: mic %.3f, overlay %.3f (mode %d, quiet sessions %d, cable %d, vmic %d, monitor %d; packets mic %ld/%ld silent, overlay %ld/%ld silent)",
                     micPeak.load(), ovPeak.load(), ovMode.load(), mutedCount, (int)cable.load(), (int)vmicOk.load(), (int)monOk.load(),
                     micSil.load(), micPk.load(), ovSil.load(), ovPk.load());
        }
        Sleep(ovMode.load() == 1 || ovMode.load() == 3 ? 100 : 250);
    }
    if (mutedFor) MuteBrowserSessions(en, mutedFor, false);
    mic.Join();
    ov.Join();
    vmic.Join();
    mon.Join();
    en->Release();
}

// ------------------------------------------------------------------ public API

void AudioEngine::Start()
{
    if (m) return;
    m = new Impl();
    m->mix = &mix;
    m->ctl = CreateThread(nullptr, 0, Impl::CtlProc, m, 0, nullptr);
}

void AudioEngine::Stop()
{
    if (!m) return;
    m->quit = true;
    if (m->ctl)
    {
        WaitForSingleObject(m->ctl, 8000);
        CloseHandle(m->ctl);
    }
    delete m;
    m = nullptr;
}

void AudioEngine::SetMicDevice(const std::wstring& id)
{
    if (!m) return;
    AcquireSRWLockExclusive(&m->lk);
    m->micSel = id;
    ReleaseSRWLockExclusive(&m->lk);
}

void AudioEngine::SetOverlayPid(DWORD pid)
{
    if (!m) return;
    AcquireSRWLockExclusive(&m->lk);
    m->ovPid = pid;
    ReleaseSRWLockExclusive(&m->lk);
}

AudioEngine::Status AudioEngine::GetStatus()
{
    Status s;
    if (!m) return s;
    s.cableFound = m->cable;
    s.micOk = m->micOk;
    s.overlayOk = m->ovOk;
    s.vmicOk = m->vmicOk;
    s.monitorOk = m->monOk;
    s.micPeak = m->micPeak;
    s.overlayPeak = m->ovPeak;
    s.windowsMicPercent = m->winMic;
    s.overlayDirect = m->ovMode == 2;
    s.overlayLowered = m->duckGain < 0.98f;
    return s;
}

std::vector<AudioDevice> AudioEngine::ListMics()
{
    std::vector<AudioDevice> out;
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) && en)
    {
        IMMDeviceCollection* col = nullptr;
        if (SUCCEEDED(en->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &col)) && col)
        {
            UINT n = 0;
            col->GetCount(&n);
            for (UINT i = 0; i < n; ++i)
            {
                IMMDevice* d = nullptr;
                if (SUCCEEDED(col->Item(i, &d)) && d)
                {
                    if (!IsCable(d)) out.push_back({ IdOf(d), Prop(d, PKEY_Device_FriendlyName) });
                    d->Release();
                }
            }
            col->Release();
        }
        en->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return out;
}

bool AudioEngine::CableInstalled()
{
    bool ok = false;
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* en = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) && en)
    {
        ok = !FindCable(en, eRender).empty() && !FindCable(en, eCapture).empty();
        en->Release();
    }
    if (SUCCEEDED(init)) CoUninitialize();
    return ok;
}
