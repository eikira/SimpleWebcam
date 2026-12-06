#include "overlay.h"
#include "webview2_min.h"
#include "wgc_min.h"
#include <d3d11.h>
#include <d3d11_4.h>
#include <dxgi.h>
#include <winstring.h>
#include <windowsx.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <string.h>
#include "../common/sw_log.h"

#define OVLOG(fmt, ...) swlog::Write(L"app", L"[overlay] " fmt, ##__VA_ARGS__)

namespace
{
#ifndef INTERNET_MAX_URL_LENGTH
#define INTERNET_MAX_URL_LENGTH 2084
#endif
constexpr UINT WM_OV_APPLY = WM_APP + 10;
constexpr UINT WM_OV_INTERACT = WM_APP + 11;
struct SwDQOptions { DWORD dwSize; int threadType; int apartmentType; };
constexpr UINT_PTR TIMER_CAPTURE = 1;
constexpr UINT OVERLAY_W = 1920, OVERLAY_H = 1080; // fixed overlay resolution

template <class T> void SafeRelease(T*& p)
{
    if (p) { p->Release(); p = nullptr; }
}

inline int Clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
inline int Mul255(int v, int a)
{
    int t = v * a + 128;
    return (t + (t >> 8)) >> 8;
}
} // namespace

// GPU capture state: the browser draws into a composition visual, Windows.Graphics.Capture
// hands us that visual's pixels (with alpha) straight from the GPU.
struct WgcCtx
{
    HMODULE combase = nullptr, coremsg = nullptr, d3d11dll = nullptr;
    HRESULT(WINAPI* RoActivateInstance)(HSTRING, IInspectable**) = nullptr;
    HRESULT(WINAPI* RoGetActivationFactory)(HSTRING, REFIID, void**) = nullptr;
    HRESULT(WINAPI* WindowsCreateString)(PCNZWCH, UINT32, HSTRING*) = nullptr;
    HRESULT(WINAPI* WindowsDeleteString)(HSTRING) = nullptr;
    HRESULT(WINAPI* CreateDirect3D11DeviceFromDXGIDevice)(IDXGIDevice*, IInspectable**) = nullptr;
    // lives as long as the overlay thread
    bool baseOk = false;
    IUnknown* dq = nullptr;
    IWrtCompositor* compositor = nullptr;
    IUnknown* target = nullptr;
    IWrtContainerVisual* capCont = nullptr;
    IWrtVisual* capVis = nullptr;
    IWrtContainerVisual* webCont = nullptr;
    IWrtVisual* webVis = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IInspectable* winrtDev = nullptr;
    // per browser instance
    IInspectable* item = nullptr;
    IWrtFramePool* pool = nullptr;
    IWrtSession* session = nullptr;
    HANDLE thread = nullptr;
    volatile LONG stop = 0, frames = 0, noAlpha = 0;
    ULONGLONG startedAt = 0;
};

struct Overlay::Impl
{
    // ---- shared with other threads (guarded by lock) ----
    SRWLOCK lock = SRWLOCK_INIT;
    std::wstring source;
    bool enabled = false;
    UINT32 outW = 1280, outH = 720;
    bool reloadReq = false;
    Status status;
    std::shared_ptr<const OverlayFrame> frame;

    // ---- overlay thread only ----
    HANDLE thread = nullptr;
    HANDLE ready = nullptr;
    HWND host = nullptr;
    HMODULE loader = nullptr;
    IWv2Environment* env = nullptr;
    IWv2Controller* controller = nullptr;
    IWv2WebView* web = nullptr;
    IWICImagingFactory* wic = nullptr;
    IStream* stream = nullptr;
    bool creating = false, capturing = false;
    unsigned generation = 0; // bumps when the browser is torn down, so late callbacks are ignored
    UINT32 ow = 0, oh = 0;
    std::wstring curUrl;
    unsigned failCount = 0;
    ULONGLONG fpsStart = 0;
    ULONGLONG capStart = 0;
    bool interactive = false;
    bool stopping = false;
    bool useCdp = true, cdpWorked = false;
    unsigned cdpFails = 0;
    unsigned capMsTotal = 0, capCount = 0, logRounds = 0;
    // decode worker (PNG -> NV12 planes) so the browser thread never waits for it
    HANDLE worker = nullptr, workEvent = nullptr;
    SRWLOCK jobLock = SRWLOCK_INIT;
    std::vector<uint8_t> job;
    bool hasJob = false, quitWorker = false;
    volatile LONG published = 0;
    volatile LONG decodeMs = 0;
    volatile LONG lastAllOpaque = 0;
    volatile LONG browserPid = 0;
    // GPU capture
    bool useWgc = true;
    WgcCtx wgc;
    IWv2CompositionController* compCtl = nullptr;

    void SetStatus(State s, const std::wstring& msg = L"")
    {
        AcquireSRWLockExclusive(&lock);
        status.state = s;
        status.message = msg;
        if (s != State::Running) status.fps = 0;
        if (s != State::Running) status.interactive = false;
        ReleaseSRWLockExclusive(&lock);
    }
    void Publish(std::shared_ptr<const OverlayFrame> f)
    {
        AcquireSRWLockExclusive(&lock);
        frame = std::move(f);
        ReleaseSRWLockExclusive(&lock);
    }

    static DWORD WINAPI ThreadProc(void* p);
    static LRESULT CALLBACK HostProc(HWND, UINT, WPARAM, LPARAM);
    void Run();
    void Apply();
    void CreateBrowser();
    void DestroyBrowser();
    void OnEnvironment(HRESULT hr, IWv2Environment* e);
    void OnController(HRESULT hr, IWv2Controller* c);
    void Tick();
    void OnCaptured(HRESULT hr);
    void OnDevTools(HRESULT hr, LPCWSTR json);
    void DecodeStream(IWICImagingFactory* wic, IStream* stream);
    void Submit(std::vector<uint8_t>&& png);
    void UpdateFps();
    void NoteFailure(HRESULT hr);
    void SetInteractive(bool on);
    void ResizeHost();
    static DWORD WINAPI WorkerProc(void* p);
    void ConvertPixels(const uint8_t* px, UINT w, UINT h, UINT stride);
    bool WgcInitBase();
    bool WgcStart();
    void WgcStop();
    void WgcShutdown();
    void SetVisualSize(UINT w, UINT h);
    static DWORD WINAPI WgcThreadProc(void* p);
    void FallbackToCdp(const wchar_t* why);
    void OnCompController(HRESULT hr, IWv2CompositionController* cc);
    void ForwardMouse(UINT msg, WPARAM wp, LPARAM lp);
};

// ---------------------------------------------------------------- callbacks

#define SW_COM_BASE(Iface)                                                          \
    LONG m_ref = 1;                                                                 \
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override                   \
    {                                                                               \
        if (!ppv) return E_POINTER;                                                 \
        if (riid == IID_IUnknown || riid == __uuidof(Iface)) { *ppv = static_cast<Iface*>(this); AddRef(); return S_OK; } \
        *ppv = nullptr;                                                             \
        return E_NOINTERFACE;                                                       \
    }                                                                               \
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&m_ref); } \
    STDMETHODIMP_(ULONG) Release() override                                         \
    {                                                                               \
        LONG r = InterlockedDecrement(&m_ref);                                      \
        if (r == 0) delete this;                                                    \
        return (ULONG)r;                                                            \
    }

struct EnvHandler final : IWv2EnvironmentCompletedHandler
{
    SW_COM_BASE(IWv2EnvironmentCompletedHandler)
    Overlay::Impl* impl;
    unsigned gen;
    EnvHandler(Overlay::Impl* i) : impl(i), gen(i->generation) {}
    STDMETHODIMP Invoke(HRESULT hr, IWv2Environment* env) override
    {
        if (gen == impl->generation) impl->OnEnvironment(hr, env);
        return S_OK;
    }
};

struct ControllerHandler final : IWv2ControllerCompletedHandler
{
    SW_COM_BASE(IWv2ControllerCompletedHandler)
    Overlay::Impl* impl;
    unsigned gen;
    ControllerHandler(Overlay::Impl* i) : impl(i), gen(i->generation) {}
    STDMETHODIMP Invoke(HRESULT hr, IWv2Controller* c) override
    {
        if (gen == impl->generation) impl->OnController(hr, c);
        return S_OK;
    }
};

struct CaptureHandler final : IWv2CaptureCompletedHandler
{
    SW_COM_BASE(IWv2CaptureCompletedHandler)
    Overlay::Impl* impl;
    unsigned gen;
    CaptureHandler(Overlay::Impl* i) : impl(i), gen(i->generation) {}
    STDMETHODIMP Invoke(HRESULT hr) override
    {
        if (gen == impl->generation) impl->OnCaptured(hr);
        return S_OK;
    }
};

struct CompControllerHandler final : IWv2CompControllerCompletedHandler
{
    SW_COM_BASE(IWv2CompControllerCompletedHandler)
    Overlay::Impl* impl;
    unsigned gen;
    CompControllerHandler(Overlay::Impl* i) : impl(i), gen(i->generation) {}
    STDMETHODIMP Invoke(HRESULT hr, IWv2CompositionController* c) override
    {
        if (gen == impl->generation) impl->OnCompController(hr, c);
        return S_OK;
    }
};

struct DevToolsHandler final : IWv2DevToolsCompletedHandler
{
    SW_COM_BASE(IWv2DevToolsCompletedHandler)
    Overlay::Impl* impl;
    unsigned gen;
    DevToolsHandler(Overlay::Impl* i) : impl(i), gen(i->generation) {}
    STDMETHODIMP Invoke(HRESULT hr, LPCWSTR json) override
    {
        if (gen == impl->generation) impl->OnDevTools(hr, json);
        return S_OK;
    }
};

// ---------------------------------------------------------------- overlay thread

DWORD WINAPI Overlay::Impl::ThreadProc(void* p)
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    static_cast<Impl*>(p)->Run();
    CoUninitialize();
    return 0;
}

LRESULT CALLBACK Overlay::Impl::HostProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    Impl* self = (Impl*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg)
    {
    case WM_NCCREATE:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lp)->lpCreateParams);
        break;
    case WM_OV_APPLY:
        if (self) self->Apply();
        return 0;
    case WM_OV_INTERACT:
        if (self) self->SetInteractive(wp != 0);
        return 0;
    case WM_TIMER:
        if (self && wp == TIMER_CAPTURE) self->Tick();
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
    case WM_MBUTTONDOWN:
    case WM_MBUTTONUP:
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
    case WM_MOUSELEAVE:
        if (self && self->interactive && self->compCtl)
        {
            self->ForwardMouse(msg, wp, lp);
            return 0;
        }
        break;
    case WM_MOUSEACTIVATE:
        if (self && self->interactive) break;
        return MA_NOACTIVATE;
    case WM_CLOSE:
        if (self && self->interactive && !self->stopping)
        {
            self->SetInteractive(false); // the X of the interaction window just ends the interaction
            return 0;
        }
        if (self)
        {
            self->DestroyBrowser();
            self->WgcShutdown();
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void Overlay::Impl::Run()
{
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = HostProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"SimpleWebcamOverlayHost";
    wc.hbrBackground = (HBRUSH)GetStockObject(GRAY_BRUSH); // what a transparent page shows in the interaction window
    RegisterClassExW(&wc);
    // Shown but far off-screen: the browser keeps rendering, nothing is visible,
    // and there is no taskbar button.
    host = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"SimpleWebcam overlay", WS_POPUP, -32000, -32000,
                           1280, 720, nullptr, nullptr, wc.hInstance, this);
    if (host) ShowWindow(host, SW_SHOWNOACTIVATE);
    workEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    worker = CreateThread(nullptr, 0, WorkerProc, this, 0, nullptr);
    SetEvent(ready);
    if (!host) return;

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (worker)
    {
        AcquireSRWLockExclusive(&jobLock);
        quitWorker = true;
        ReleaseSRWLockExclusive(&jobLock);
        SetEvent(workEvent);
        WaitForSingleObject(worker, 5000);
        CloseHandle(worker);
        worker = nullptr;
    }
    if (workEvent) CloseHandle(workEvent);
    workEvent = nullptr;
}

DWORD WINAPI Overlay::Impl::WorkerProc(void* p)
{
    Impl* s = static_cast<Impl*>(p);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* wicf = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wicf));
    for (;;)
    {
        WaitForSingleObject(s->workEvent, INFINITE);
        std::vector<uint8_t> data;
        bool quit;
        AcquireSRWLockExclusive(&s->jobLock);
        quit = s->quitWorker;
        if (s->hasJob)
        {
            data.swap(s->job);
            s->hasJob = false;
        }
        ReleaseSRWLockExclusive(&s->jobLock);
        if (quit) break;
        if (data.empty() || !wicf) continue;
        DWORD t0 = GetTickCount();
        IStream* st = SHCreateMemStream(data.data(), (UINT)data.size());
        if (st)
        {
            s->DecodeStream(wicf, st);
            st->Release();
        }
        InterlockedExchangeAdd(&s->decodeMs, (LONG)(GetTickCount() - t0));
        InterlockedIncrement(&s->published);
    }
    SafeRelease(wicf);
    CoUninitialize();
    return 0;
}

void Overlay::Impl::Submit(std::vector<uint8_t>&& png)
{
    AcquireSRWLockExclusive(&jobLock);
    job = std::move(png); // only the newest picture matters
    hasJob = true;
    ReleaseSRWLockExclusive(&jobLock);
    SetEvent(workEvent);
}

void Overlay::Impl::SetInteractive(bool on)
{
    if (on == interactive) return;
    IWv2Controller3* c3 = nullptr;
    if (controller) controller->QueryInterface(__uuidof(IWv2Controller3), (void**)&c3);
    if (on)
    {
        if (!controller || !web)
        {
            SafeRelease(c3);
            return;
        }
        interactive = true;
        RECT wa = {};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        double availW = (wa.right - wa.left) - 40.0, availH = (wa.bottom - wa.top) - 100.0;
        double sc = 1.0;
        if (availW / ow < sc) sc = availW / ow;
        if (availH / oh < sc) sc = availH / oh;
        if (sc < 0.1) sc = 0.1;
        int cw = (int)(ow * sc), ch = (int)(oh * sc);
        const LONG_PTR style = WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
        const LONG_PTR ex = WS_EX_TOPMOST | WS_EX_APPWINDOW;
        SetWindowLongPtrW(host, GWL_STYLE, style);
        SetWindowLongPtrW(host, GWL_EXSTYLE, ex);
        RECT r = { 0, 0, cw, ch };
        AdjustWindowRectEx(&r, (DWORD)style, FALSE, (DWORD)ex);
        int W = r.right - r.left, H = r.bottom - r.top;
        int x = wa.left + ((wa.right - wa.left) - W) / 2, y = wa.top + ((wa.bottom - wa.top) - H) / 2;
        SetWindowTextW(host, L"SimpleWebcam overlay - click what you need, then close this window");
        SetWindowPos(host, HWND_TOPMOST, x, y, W, H, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        if (c3) c3->put_RasterizationScale(sc);
        RECT b = { 0, 0, cw, ch };
        controller->put_Bounds(b);
        SetVisualSize((UINT)cw, (UINT)ch);
        SetForegroundWindow(host);
        OVLOG(L"Interaction window on (scale %.2f)", sc);
    }
    else
    {
        interactive = false;
        SetWindowLongPtrW(host, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowLongPtrW(host, GWL_EXSTYLE, WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE);
        SetWindowPos(host, HWND_NOTOPMOST, -32000, -32000, (int)ow, (int)oh, SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        if (c3) c3->put_RasterizationScale(1.0);
        if (controller)
        {
            RECT b = { 0, 0, (LONG)ow, (LONG)oh };
            controller->put_Bounds(b);
            SetVisualSize(ow, oh);
        }
        OVLOG(L"Interaction window off");
    }
    SafeRelease(c3);
    AcquireSRWLockExclusive(&lock);
    status.interactive = interactive;
    ReleaseSRWLockExclusive(&lock);
}

void Overlay::Impl::ResizeHost()
{
    if (interactive) SetInteractive(false);
    SetWindowPos(host, nullptr, -32000, -32000, (int)ow, (int)oh, SWP_NOACTIVATE | SWP_NOZORDER);
    if (controller)
    {
        RECT r = { 0, 0, (LONG)ow, (LONG)oh };
        controller->put_Bounds(r);
    }
    SetVisualSize(ow, oh);
}

void Overlay::Impl::Apply()
{
    AcquireSRWLockExclusive(&lock);
    std::wstring src = source;
    bool on = enabled;
    UINT32 W = outW, H = outH;
    bool reload = reloadReq;
    reloadReq = false;
    ReleaseSRWLockExclusive(&lock);

    // The overlay page is always laid out and rendered at 1920x1080 and stretched over the whole output.
    (void)W;
    (void)H;
    UINT32 nw = OVERLAY_W, nh = OVERLAY_H;
    bool sizeChanged = (nw != ow || nh != oh);
    ow = nw;
    oh = nh;

    if (!on)
    {
        DestroyBrowser();
        Publish(nullptr);
        SetStatus(State::Off);
        return;
    }

    std::wstring err;
    std::wstring url = Overlay::ResolveSource(src, &err);
    if (url.empty())
    {
        DestroyBrowser();
        Publish(nullptr);
        if (err.empty()) SetStatus(State::Off); // nothing typed yet
        else SetStatus(State::Error, err);
        return;
    }

    if (sizeChanged) ResizeHost();
    if (!env && !creating)
    {
        curUrl = url;
        CreateBrowser();
        return;
    }
    if (creating) { curUrl = url; return; } // will navigate when ready
    if (web && (url != curUrl || reload))
    {
        bool same = (url == curUrl);
        curUrl = url;
        OVLOG(L"Navigate %ls", url.c_str());
        if (same) web->Reload();
        else web->Navigate(url.c_str());
    }
}

void Overlay::Impl::CreateBrowser()
{
    SetStatus(State::Starting);
    creating = true;
    failCount = 0;

    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    wchar_t* slash = wcsrchr(exe, L'\\');
    if (slash) *(slash + 1) = 0;
    std::wstring dll = std::wstring(exe) + L"WebView2Loader.dll";
    if (!loader) loader = LoadLibraryW(dll.c_str());
    auto create = loader ? (PFN_CreateCoreWebView2EnvironmentWithOptions)GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions")
                         : nullptr;
    if (!create)
    {
        creating = false;
        OVLOG(L"WebView2Loader.dll not usable (%ls)", dll.c_str());
        SetStatus(State::Error, L"WebView2Loader.dll is missing. Reinstall SimpleWebcam.");
        return;
    }

    // Keep rendering although the window is off-screen; allow autoplay of media.
    SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",
                            L"--disable-features=CalculateNativeWinOcclusion --disable-renderer-backgrounding "
                            L"--disable-background-timer-throttling --disable-backgrounding-occluded-windows "
                            L"--autoplay-policy=no-user-gesture-required --hide-scrollbars");

    wchar_t* local = nullptr;
    std::wstring userData;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
    {
        userData = std::wstring(local) + L"\\SimpleWebcam\\WebView2";
        SHCreateDirectoryExW(nullptr, userData.c_str(), nullptr);
    }
    CoTaskMemFree(local);

    EnvHandler* h = new EnvHandler(this);
    HRESULT hr = create(nullptr, userData.empty() ? nullptr : userData.c_str(), nullptr, h);
    h->Release();
    if (FAILED(hr))
    {
        creating = false;
        OnEnvironment(hr, nullptr);
    }
}

void Overlay::Impl::OnEnvironment(HRESULT hr, IWv2Environment* e)
{
    if (SUCCEEDED(hr) && e)
    {
        env = e;
        env->AddRef();
        bool comp = false;
        if (useWgc && WgcInitBase())
        {
            IWv2Environment3* e3 = nullptr;
            if (SUCCEEDED(env->QueryInterface(__uuidof(IWv2Environment3), (void**)&e3)) && e3)
            {
                CompControllerHandler* ch = new CompControllerHandler(this);
                hr = e3->CreateCoreWebView2CompositionController(host, ch);
                ch->Release();
                e3->Release();
                comp = SUCCEEDED(hr);
                if (!comp) OVLOG(L"Composition controller refused (0x%08lX)", (unsigned long)hr);
            }
        }
        if (!comp)
        {
            if (useWgc) OVLOG(L"GPU capture not available, using screenshots");
            useWgc = false;
            ControllerHandler* h = new ControllerHandler(this);
            hr = env->CreateCoreWebView2Controller(host, h);
            h->Release();
        }
    }
    if (FAILED(hr))
    {
        creating = false;
        OVLOG(L"WebView2 environment failed 0x%08lX", (unsigned long)hr);
        wchar_t b[200];
        if (hr == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || hr == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND))
            lstrcpyW(b, L"The Microsoft Edge WebView2 Runtime is not installed.");
        else
            swprintf(b, 200, L"The overlay browser could not start (0x%08lX).", (unsigned long)hr);
        SetStatus(State::Error, b);
        DestroyBrowser();
    }
}

void Overlay::Impl::OnController(HRESULT hr, IWv2Controller* c)
{
    creating = false;
    if (FAILED(hr) || !c)
    {
        OVLOG(L"WebView2 controller failed 0x%08lX", (unsigned long)hr);
        wchar_t b[200];
        swprintf(b, 200, L"The overlay browser could not start (0x%08lX).", (unsigned long)hr);
        SetStatus(State::Error, b);
        DestroyBrowser();
        return;
    }
    controller = c;
    controller->AddRef();

    IWv2Controller2* c2 = nullptr;
    if (SUCCEEDED(controller->QueryInterface(__uuidof(IWv2Controller2), (void**)&c2)))
    {
        c2->put_DefaultBackgroundColor(Wv2Color{ 0, 0, 0, 0 }); // fully transparent
        c2->Release();
    }
    IWv2Controller3* c3 = nullptr;
    if (SUCCEEDED(controller->QueryInterface(__uuidof(IWv2Controller3), (void**)&c3)))
    {
        // CSS pixels = real pixels, whatever the Windows display scaling is.
        c3->put_ShouldDetectMonitorScaleChanges(FALSE);
        c3->put_RasterizationScale(1.0);
        c3->Release();
    }
    controller->put_IsVisible(TRUE);
    RECT r = { 0, 0, (LONG)ow, (LONG)oh };
    controller->put_Bounds(r);
    controller->get_CoreWebView2(&web);
    if (!web)
    {
        SetStatus(State::Error, L"The overlay browser could not start.");
        DestroyBrowser();
        return;
    }
    {
        UINT32 pid = 0;
        if (SUCCEEDED(web->get_BrowserProcessId(&pid))) InterlockedExchange(&browserPid, (LONG)pid);
        OVLOG(L"Browser process %u", pid);
    }
    OVLOG(L"Browser ready (%ls), %ux%u, navigating to %ls", compCtl ? L"GPU capture" : L"screenshots", ow, oh, curUrl.c_str());
    web->Navigate(curUrl.c_str());
    if (compCtl && !WgcStart())
    {
        FallbackToCdp(L"capture could not start");
        return;
    }
    fpsStart = GetTickCount64();
    published = 0; decodeMs = 0; capCount = 0; capMsTotal = 0;
    SetStatus(State::Running);
    SetTimer(host, TIMER_CAPTURE, 16, nullptr);
}

void Overlay::Impl::DestroyBrowser()
{
    if (interactive) SetInteractive(false);
    generation++;
    KillTimer(host, TIMER_CAPTURE);
    creating = false;
    capturing = false;
    InterlockedExchange(&browserPid, 0);
    WgcStop();
    SafeRelease(stream);
    SafeRelease(web);
    if (controller)
    {
        controller->Close();
        SafeRelease(controller);
    }
    SafeRelease(compCtl);
    SafeRelease(env);
    curUrl.clear();
}

void Overlay::Impl::UpdateFps()
{
    ULONGLONG now = GetTickCount64();
    if (now - fpsStart < 1000) return;
    LONG pub = InterlockedExchange(&published, 0);
    LONG dms = InterlockedExchange(&decodeMs, 0);
    double fps = pub * 1000.0 / (double)(now - fpsStart);
    AcquireSRWLockExclusive(&lock);
    status.fps = fps;
    status.gpu = compCtl != nullptr;
    ReleaseSRWLockExclusive(&lock);
    ++logRounds;
    if (logRounds % 5 == 0 && compCtl)
        OVLOG(L"%.1f fps, convert avg %ld ms (GPU capture)", fps, pub ? dms / pub : 0L);
    else if (logRounds % 5 == 0 && capCount)
        OVLOG(L"%.1f fps, screenshot avg %u ms, decode avg %ld ms (%ls)", fps, capMsTotal / capCount, pub ? dms / pub : 0L,
              useCdp ? L"DevTools" : L"CapturePreview");
    capMsTotal = 0;
    capCount = 0;
    fpsStart = now;
}

void Overlay::Impl::Tick()
{
    if (!web) return;
    UpdateFps();
    if (compCtl)
    {
        // GPU capture runs on its own thread; this timer only watches that it actually works.
        if (wgc.noAlpha) FallbackToCdp(L"no transparency in the captured picture");
        else if (wgc.frames == 0 && GetTickCount64() - wgc.startedAt > 5000) FallbackToCdp(L"no frames arrived");
        return;
    }
    if (capturing) return;
    capturing = true;
    capStart = GetTickCount64();
    HRESULT hr;
    if (useCdp)
    {
        // Same screenshot the browser itself takes, but asking for the fastest PNG compression.
        DevToolsHandler* h = new DevToolsHandler(this);
        hr = web->CallDevToolsProtocolMethod(L"Page.captureScreenshot", L"{\"format\":\"png\",\"optimizeForSpeed\":true}", h);
        h->Release();
        if (FAILED(hr))
        {
            capturing = false;
            OnDevTools(hr, nullptr);
        }
        return;
    }
    SafeRelease(stream);
    stream = SHCreateMemStream(nullptr, 0);
    if (!stream)
    {
        capturing = false;
        return;
    }
    CaptureHandler* h = new CaptureHandler(this);
    hr = web->CapturePreview(0 /* PNG */, stream, h);
    h->Release();
    if (FAILED(hr))
    {
        capturing = false;
        OnCaptured(hr);
    }
}

void Overlay::Impl::NoteFailure(HRESULT hr)
{
    if (++failCount == 30)
    {
        OVLOG(L"Capture keeps failing (0x%08lX), restarting the overlay browser", (unsigned long)hr);
        std::wstring url = curUrl;
        DestroyBrowser();
        curUrl = url;
        CreateBrowser();
    }
}

static bool Base64Decode(const wchar_t* in, size_t n, std::vector<uint8_t>& out)
{
    static signed char tab[256];
    static bool init = false;
    if (!init)
    {
        for (int i = 0; i < 256; ++i) tab[i] = -1;
        const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) tab[(unsigned char)a[i]] = (signed char)i;
        init = true;
    }
    out.clear();
    out.reserve(n / 4 * 3 + 3);
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; ++i)
    {
        wchar_t c = in[i];
        if (c == L'=') break;
        if (c > 255 || tab[c] < 0) continue; // also skips stray "\n"
        acc = (acc << 6) | (uint32_t)tab[c];
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out.push_back((uint8_t)((acc >> bits) & 0xFF));
        }
    }
    return !out.empty();
}

void Overlay::Impl::OnDevTools(HRESULT hr, LPCWSTR json)
{
    capturing = false;
    if (SUCCEEDED(hr) && json)
    {
        const wchar_t* d = wcsstr(json, L"\"data\":\"");
        if (d)
        {
            d += 8;
            const wchar_t* e = wcschr(d, L'"');
            std::vector<uint8_t> bytes;
            if (e && Base64Decode(d, (size_t)(e - d), bytes) && bytes.size() > 8)
            {
                if (!cdpWorked) OVLOG(L"DevTools screenshots work");
                cdpWorked = true;
                cdpFails = 0;
                failCount = 0;
                capMsTotal += (unsigned)(GetTickCount64() - capStart);
                ++capCount;
                Submit(std::move(bytes));
                Tick(); // next screenshot right away, no waiting for the timer
                return;
            }
        }
    }
    // Not a usable answer. If this path has never worked, fall back to the older one.
    if (!cdpWorked && ++cdpFails >= 8)
    {
        useCdp = false;
        OVLOG(L"DevTools screenshot unusable (0x%08lX), using CapturePreview instead", (unsigned long)hr);
    }
    NoteFailure(hr);
}

void Overlay::Impl::OnCaptured(HRESULT hr)
{
    capturing = false;
    if (FAILED(hr) || !stream)
    {
        NoteFailure(hr);
        return;
    }
    failCount = 0;
    STATSTG st = {};
    std::vector<uint8_t> bytes;
    if (SUCCEEDED(stream->Stat(&st, STATFLAG_NONAME)) && st.cbSize.QuadPart > 8 && st.cbSize.QuadPart < (1ull << 28))
    {
        bytes.resize((size_t)st.cbSize.QuadPart);
        LARGE_INTEGER zero = {};
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        ULONG got = 0;
        stream->Read(bytes.data(), (ULONG)bytes.size(), &got);
        bytes.resize(got);
    }
    SafeRelease(stream);
    capMsTotal += (unsigned)(GetTickCount64() - capStart);
    ++capCount;
    if (!bytes.empty()) Submit(std::move(bytes));
    Tick();
}

void Overlay::Impl::ConvertPixels(const uint8_t* px, UINT w, UINT h, UINT stride)
{
    if (w < 2 || h < 2) return;
    auto f = std::make_shared<OverlayFrame>();
    const UINT32 fw = w & ~1u, fh = h & ~1u;
    f->w = fw;
    f->h = fh;
    f->y.assign((size_t)fw * fh, 0);
    f->a.assign((size_t)fw * fh, 0);
    f->uv.assign((size_t)fw * fh / 2, 0);
    f->aHalf.assign((size_t)fw * fh / 4, 0);
    UINT32 bx0 = fw, by0 = fh, bx1 = 0, by1 = 0;
    uint64_t opaque = 0;
    for (UINT32 y = 0; y < fh; ++y)
    {
        const uint8_t* p = px + (size_t)y * stride;
        uint8_t* yo = f->y.data() + (size_t)y * fw;
        uint8_t* ao = f->a.data() + (size_t)y * fw;
        for (UINT32 x = 0; x < fw; ++x, p += 4)
        {
            int a = p[3];
            if (!a) continue;
            int b = p[0], g = p[1], r = p[2];
            yo[x] = (uint8_t)Clamp255(((66 * r + 129 * g + 25 * b + 128) >> 8) + (16 * a + 127) / 255);
            ao[x] = (uint8_t)a;
            opaque += (a == 255);
            if (x < bx0) bx0 = x;
            if (x >= bx1) bx1 = x + 1;
            if (y < by0) by0 = y;
            by1 = y + 1;
        }
    }
    for (UINT32 y = 0; y < fh; y += 2)
    {
        const uint8_t* p0 = px + (size_t)y * stride;
        const uint8_t* p1 = p0 + stride;
        uint8_t* uvo = f->uv.data() + (size_t)(y / 2) * fw;
        uint8_t* ao = f->aHalf.data() + (size_t)(y / 2) * (fw / 2);
        for (UINT32 x = 0; x < fw; x += 2)
        {
            const uint8_t* a = p0 + x * 4;
            const uint8_t* c = p1 + x * 4;
            int al = (a[3] + a[7] + c[3] + c[7] + 2) >> 2;
            if (!al) continue;
            int b = (a[0] + a[4] + c[0] + c[4] + 2) >> 2;
            int g = (a[1] + a[5] + c[1] + c[5] + 2) >> 2;
            int r = (a[2] + a[6] + c[2] + c[6] + 2) >> 2;
            uvo[x] = (uint8_t)Clamp255(((-38 * r - 74 * g + 112 * b + 128) >> 8) + (128 * al + 127) / 255);
            uvo[x + 1] = (uint8_t)Clamp255(((112 * r - 94 * g - 18 * b + 128) >> 8) + (128 * al + 127) / 255);
            ao[x / 2] = (uint8_t)al;
        }
    }
    f->x0 = bx0; f->y0 = by0; f->x1 = bx1; f->y1 = by1;
    lastAllOpaque = (opaque == (uint64_t)fw * fh) ? 1 : 0;
    Publish(std::move(f));
}

void Overlay::Impl::DecodeStream(IWICImagingFactory* wic, IStream* stream)
{
    if (!wic || !stream) return;
    LARGE_INTEGER zero = {};
    stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICBitmapSource* conv = nullptr;
    HRESULT hr = wic->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &dec);
    if (SUCCEEDED(hr)) hr = dec->GetFrame(0, &fr);
    if (SUCCEEDED(hr)) hr = WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, fr, &conv);
    UINT w = 0, h = 0;
    if (SUCCEEDED(hr)) hr = conv->GetSize(&w, &h);
    if (SUCCEEDED(hr) && w >= 2 && h >= 2)
    {
        std::vector<uint8_t> px((size_t)w * h * 4);
        hr = conv->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data());
        if (SUCCEEDED(hr)) ConvertPixels(px.data(), w, h, w * 4);
    }
    SafeRelease(conv);
    SafeRelease(fr);
    SafeRelease(dec);
}

// ---------------------------------------------------------------- GPU capture

static HSTRING MakeHs(WgcCtx& w, const wchar_t* t)
{
    HSTRING hs = nullptr;
    if (w.WindowsCreateString) w.WindowsCreateString(t, (UINT32)wcslen(t), &hs);
    return hs;
}

void Overlay::Impl::SetVisualSize(UINT w, UINT h)
{
    WrtVec2 v = { (float)w, (float)h };
    if (wgc.capVis) wgc.capVis->SetSize(v);
    if (wgc.webVis) wgc.webVis->SetSize(v);
}

bool Overlay::Impl::WgcInitBase()
{
    if (wgc.baseOk) return true;
    auto fail = [&](const wchar_t* what, HRESULT hr) {
        OVLOG(L"GPU capture setup failed at %ls (0x%08lX)", what, (unsigned long)hr);
        WgcShutdown();
        return false;
    };
    WgcCtx& w = wgc;
    w.combase = LoadLibraryW(L"combase.dll");
    w.coremsg = LoadLibraryW(L"coremessaging.dll");
    w.d3d11dll = LoadLibraryW(L"d3d11.dll");
    if (!w.combase || !w.coremsg || !w.d3d11dll) return fail(L"loading system libraries", E_FAIL);
    w.RoActivateInstance = (decltype(w.RoActivateInstance))GetProcAddress(w.combase, "RoActivateInstance");
    w.RoGetActivationFactory = (decltype(w.RoGetActivationFactory))GetProcAddress(w.combase, "RoGetActivationFactory");
    w.WindowsCreateString = (decltype(w.WindowsCreateString))GetProcAddress(w.combase, "WindowsCreateString");
    w.WindowsDeleteString = (decltype(w.WindowsDeleteString))GetProcAddress(w.combase, "WindowsDeleteString");
    w.CreateDirect3D11DeviceFromDXGIDevice =
        (decltype(w.CreateDirect3D11DeviceFromDXGIDevice))GetProcAddress(w.d3d11dll, "CreateDirect3D11DeviceFromDXGIDevice");
    auto cdq = (HRESULT(WINAPI*)(SwDQOptions, IUnknown**))GetProcAddress(w.coremsg, "CreateDispatcherQueueController");
    if (!w.RoActivateInstance || !w.RoGetActivationFactory || !w.WindowsCreateString || !w.WindowsDeleteString ||
        !w.CreateDirect3D11DeviceFromDXGIDevice || !cdq)
        return fail(L"looking up system functions", E_FAIL);

    SwDQOptions o = { sizeof(o), 2 /* DQTYPE_THREAD_CURRENT */, 0 /* DQTAT_COM_NONE */ };
    HRESULT hr = cdq(o, &w.dq);
    if (FAILED(hr)) return fail(L"dispatcher queue", hr);

    HSTRING hs = MakeHs(w, L"Windows.UI.Composition.Compositor");
    IInspectable* insp = nullptr;
    hr = w.RoActivateInstance(hs, &insp);
    w.WindowsDeleteString(hs);
    if (FAILED(hr) || !insp) return fail(L"compositor", hr);
    hr = insp->QueryInterface(IID_WrtCompositor, (void**)&w.compositor);
    insp->Release();
    if (FAILED(hr)) return fail(L"compositor interface", hr);

    IWrtCompositorDesktopInterop* interop = nullptr;
    hr = w.compositor->QueryInterface(IID_WrtCompositorDesktopInterop, (void**)&interop);
    if (FAILED(hr)) return fail(L"desktop interop", hr);
    hr = interop->CreateDesktopWindowTarget(host, FALSE, &w.target);
    interop->Release();
    if (FAILED(hr) || !w.target) return fail(L"window target", hr);

    hr = w.compositor->CreateContainerVisual(&w.capCont);
    if (SUCCEEDED(hr)) hr = w.compositor->CreateContainerVisual(&w.webCont);
    if (FAILED(hr)) return fail(L"visuals", hr);
    hr = w.capCont->QueryInterface(IID_WrtVisual, (void**)&w.capVis);
    if (SUCCEEDED(hr)) hr = w.webCont->QueryInterface(IID_WrtVisual, (void**)&w.webVis);
    if (FAILED(hr)) return fail(L"visual interface", hr);
    SetVisualSize(ow, oh);
    IWrtVisualCollection* kids = nullptr;
    hr = w.capCont->get_Children(&kids);
    if (SUCCEEDED(hr) && kids)
    {
        hr = kids->InsertAtTop(w.webVis);
        kids->Release();
    }
    if (FAILED(hr)) return fail(L"visual tree", hr);
    IWrtCompositionTarget* ct = nullptr;
    hr = w.target->QueryInterface(IID_WrtCompositionTarget, (void**)&ct);
    if (SUCCEEDED(hr))
    {
        hr = ct->put_Root(w.capVis);
        ct->Release();
    }
    if (FAILED(hr)) return fail(L"target root", hr);

    D3D_FEATURE_LEVEL fl;
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                           &w.dev, &fl, &w.ctx);
    if (FAILED(hr)) return fail(L"D3D11 device", hr);
    ID3D11Multithread* mt = nullptr;
    if (SUCCEEDED(w.dev->QueryInterface(__uuidof(ID3D11Multithread), (void**)&mt)) && mt)
    {
        mt->SetMultithreadProtected(TRUE);
        mt->Release();
    }
    IDXGIDevice* dxgi = nullptr;
    hr = w.dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgi);
    if (SUCCEEDED(hr))
    {
        hr = w.CreateDirect3D11DeviceFromDXGIDevice(dxgi, &w.winrtDev);
        dxgi->Release();
    }
    if (FAILED(hr)) return fail(L"WinRT device", hr);
    w.baseOk = true;
    OVLOG(L"GPU capture ready");
    return true;
}

bool Overlay::Impl::WgcStart()
{
    WgcCtx& w = wgc;
    auto fail = [&](const wchar_t* what, HRESULT hr) {
        OVLOG(L"GPU capture start failed at %ls (0x%08lX)", what, (unsigned long)hr);
        WgcStop();
        return false;
    };
    HSTRING hs = MakeHs(w, L"Windows.Graphics.Capture.GraphicsCaptureItem");
    IWrtCaptureItemStatics* st = nullptr;
    HRESULT hr = w.RoGetActivationFactory(hs, IID_WrtCaptureItemStatics, (void**)&st);
    w.WindowsDeleteString(hs);
    if (FAILED(hr) || !st) return fail(L"capture item factory", hr);
    hr = st->CreateFromVisual(w.capVis, &w.item);
    st->Release();
    if (FAILED(hr) || !w.item) return fail(L"capture item", hr);

    hs = MakeHs(w, L"Windows.Graphics.Capture.Direct3D11CaptureFramePool");
    IWrtFramePoolStatics2* ps = nullptr;
    hr = w.RoGetActivationFactory(hs, IID_WrtFramePoolStatics2, (void**)&ps);
    w.WindowsDeleteString(hs);
    if (FAILED(hr) || !ps) return fail(L"frame pool factory", hr);
    WrtSizeInt32 sz = { (INT32)OVERLAY_W, (INT32)OVERLAY_H };
    hr = ps->CreateFreeThreaded(w.winrtDev, 87 /* B8G8R8A8UIntNormalized */, 3, sz, &w.pool);
    ps->Release();
    if (FAILED(hr) || !w.pool) return fail(L"frame pool", hr);
    hr = w.pool->CreateCaptureSession(w.item, &w.session);
    if (FAILED(hr) || !w.session) return fail(L"capture session", hr);
    IWrtSession2* s2 = nullptr;
    if (SUCCEEDED(w.session->QueryInterface(IID_WrtSession2, (void**)&s2)) && s2)
    {
        s2->put_IsCursorCaptureEnabled(FALSE);
        s2->Release();
    }
    hr = w.session->StartCapture();
    if (FAILED(hr)) return fail(L"StartCapture", hr);
    w.frames = 0;
    w.noAlpha = 0;
    w.stop = 0;
    w.startedAt = GetTickCount64();
    w.thread = CreateThread(nullptr, 0, WgcThreadProc, this, 0, nullptr);
    if (!w.thread) return fail(L"capture thread", GetLastError());
    return true;
}

void Overlay::Impl::WgcStop()
{
    WgcCtx& w = wgc;
    if (w.thread)
    {
        InterlockedExchange(&w.stop, 1);
        WaitForSingleObject(w.thread, 3000);
        CloseHandle(w.thread);
        w.thread = nullptr;
    }
    auto closeIt = [](IInspectable*& p) {
        if (!p) return;
        IWrtClosable* c = nullptr;
        if (SUCCEEDED(p->QueryInterface(IID_WrtClosable, (void**)&c)) && c)
        {
            c->Close();
            c->Release();
        }
        p->Release();
        p = nullptr;
    };
    if (w.session) { IInspectable* i = w.session; w.session = nullptr; closeIt(i); }
    if (w.pool) { IInspectable* i = w.pool; w.pool = nullptr; closeIt(i); }
    if (w.item) { w.item->Release(); w.item = nullptr; }
}

void Overlay::Impl::WgcShutdown()
{
    WgcCtx& w = wgc;
    WgcStop();
    SafeRelease(w.winrtDev);
    SafeRelease(w.ctx);
    SafeRelease(w.dev);
    SafeRelease(w.webVis);
    SafeRelease(w.webCont);
    SafeRelease(w.capVis);
    SafeRelease(w.capCont);
    SafeRelease(w.target);
    SafeRelease(w.compositor);
    SafeRelease(w.dq);
    w.baseOk = false;
}

DWORD WINAPI Overlay::Impl::WgcThreadProc(void* p)
{
    Impl* s = static_cast<Impl*>(p);
    WgcCtx& w = s->wgc;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HMODULE winmm = LoadLibraryW(L"winmm.dll");
    auto tbp = winmm ? (UINT(WINAPI*)(UINT))GetProcAddress(winmm, "timeBeginPeriod") : nullptr;
    auto tep = winmm ? (UINT(WINAPI*)(UINT))GetProcAddress(winmm, "timeEndPeriod") : nullptr;
    if (tbp) tbp(1); // short sleeps, so 60 fps polling is not rounded up to 15 ms steps
    ID3D11Texture2D* staging = nullptr;
    UINT sw = 0, sh = 0;
    while (!w.stop)
    {
        IWrtFrame* latest = nullptr;
        for (;;)
        {
            IWrtFrame* f = nullptr;
            HRESULT hr = w.pool->TryGetNextFrame(&f);
            if (FAILED(hr) || !f) break;
            if (latest) latest->Release();
            latest = f; // only the newest picture matters
        }
        if (!latest)
        {
            Sleep(1);
            continue;
        }
        InterlockedIncrement(&w.frames);
        DWORD t0 = GetTickCount();
        WrtSizeInt32 cs = { 0, 0 };
        latest->get_ContentSize(&cs);
        IInspectable* surf = nullptr;
        if (SUCCEEDED(latest->get_Surface(&surf)) && surf)
        {
            IWrtDxgiInterfaceAccess* acc = nullptr;
            if (SUCCEEDED(surf->QueryInterface(IID_WrtDxgiInterfaceAccess, (void**)&acc)) && acc)
            {
                ID3D11Texture2D* tex = nullptr;
                if (SUCCEEDED(acc->GetInterface(__uuidof(ID3D11Texture2D), (void**)&tex)) && tex)
                {
                    D3D11_TEXTURE2D_DESC d;
                    tex->GetDesc(&d);
                    if (!staging || d.Width != sw || d.Height != sh)
                    {
                        SafeRelease(staging);
                        D3D11_TEXTURE2D_DESC sd = d;
                        sd.Usage = D3D11_USAGE_STAGING;
                        sd.BindFlags = 0;
                        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                        sd.MiscFlags = 0;
                        sd.MipLevels = 1;
                        sd.ArraySize = 1;
                        sd.SampleDesc.Count = 1;
                        sd.SampleDesc.Quality = 0;
                        if (SUCCEEDED(w.dev->CreateTexture2D(&sd, nullptr, &staging)))
                        {
                            sw = d.Width;
                            sh = d.Height;
                        }
                    }
                    if (staging)
                    {
                        w.ctx->CopyResource(staging, tex);
                        D3D11_MAPPED_SUBRESOURCE mp = {};
                        if (SUCCEEDED(w.ctx->Map(staging, 0, D3D11_MAP_READ, 0, &mp)))
                        {
                            UINT cw = (cs.Width > 1 && (UINT)cs.Width <= d.Width) ? (UINT)cs.Width : d.Width;
                            UINT ch = (cs.Height > 1 && (UINT)cs.Height <= d.Height) ? (UINT)cs.Height : d.Height;
                            s->ConvertPixels((const uint8_t*)mp.pData, cw, ch, mp.RowPitch);
                            w.ctx->Unmap(staging, 0);
                            if (w.frames <= 10 && s->lastAllOpaque) InterlockedExchange(&w.noAlpha, 1);
                        }
                    }
                    tex->Release();
                }
                acc->Release();
            }
            surf->Release();
        }
        latest->Release();
        InterlockedExchangeAdd(&s->decodeMs, (LONG)(GetTickCount() - t0));
        InterlockedIncrement(&s->published);
    }
    SafeRelease(staging);
    if (tep) tep(1);
    CoUninitialize();
    return 0;
}

void Overlay::Impl::FallbackToCdp(const wchar_t* why)
{
    OVLOG(L"GPU capture unusable (%ls), switching to screenshots", why);
    useWgc = false;
    std::wstring url = curUrl;
    DestroyBrowser();
    WgcShutdown(); // the empty composition target must not cover the classic browser window
    curUrl = url;
    CreateBrowser();
}

void Overlay::Impl::OnCompController(HRESULT hr, IWv2CompositionController* cc)
{
    if (FAILED(hr) || !cc)
    {
        OVLOG(L"Composition controller failed 0x%08lX", (unsigned long)hr);
        creating = false;
        FallbackToCdp(L"browser refused visual hosting");
        return;
    }
    compCtl = cc;
    compCtl->AddRef();
    compCtl->put_RootVisualTarget(wgc.webCont);
    IWv2Controller* c = nullptr;
    if (FAILED(cc->QueryInterface(__uuidof(IWv2Controller), (void**)&c)) || !c)
    {
        creating = false;
        FallbackToCdp(L"controller interface missing");
        return;
    }
    OnController(S_OK, c);
    c->Release();
}

void Overlay::Impl::ForwardMouse(UINT msg, WPARAM wp, LPARAM lp)
{
    if (!compCtl) return;
    POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
    UINT data = 0;
    int keys = (int)(wp & 0x7F); // MK_* flags
    int kind = (int)msg;
    if (msg == WM_MOUSEWHEEL || msg == WM_MOUSEHWHEEL)
    {
        ScreenToClient(host, &pt); // wheel messages carry screen coordinates
        data = (UINT)(int)GET_WHEEL_DELTA_WPARAM(wp);
        keys = (int)GET_KEYSTATE_WPARAM(wp);
    }
    else if (msg == WM_MOUSELEAVE)
    {
        pt = { 0, 0 };
        keys = 0;
    }
    else if (msg == WM_MOUSEMOVE)
    {
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, host, 0 };
        TrackMouseEvent(&t);
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN) SetCapture(host);
    if (msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP) ReleaseCapture();
    compCtl->SendMouseInput(kind, keys, data, pt);
}

// ---------------------------------------------------------------- public API

void Overlay::Start()
{
    if (m) return;
    m = new Impl();
    m->ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m->thread = CreateThread(nullptr, 0, Impl::ThreadProc, m, 0, nullptr);
    if (m->thread) WaitForSingleObject(m->ready, 5000);
}

void Overlay::Stop()
{
    if (!m) return;
    m->stopping = true;
    if (m->host) PostMessageW(m->host, WM_CLOSE, 0, 0);
    if (m->thread)
    {
        if (WaitForSingleObject(m->thread, 8000) != WAIT_OBJECT_0) OVLOG(L"overlay thread did not stop in time");
        CloseHandle(m->thread);
    }
    if (m->ready) CloseHandle(m->ready);
    delete m;
    m = nullptr;
}

void Overlay::Configure(const std::wstring& source, bool enabled, UINT32 outW, UINT32 outH)
{
    if (!m) return;
    AcquireSRWLockExclusive(&m->lock);
    m->source = source;
    m->enabled = enabled;
    m->outW = outW;
    m->outH = outH;
    ReleaseSRWLockExclusive(&m->lock);
    if (m->host) PostMessageW(m->host, WM_OV_APPLY, 0, 0);
}

void Overlay::Reload()
{
    if (!m) return;
    AcquireSRWLockExclusive(&m->lock);
    m->reloadReq = true;
    ReleaseSRWLockExclusive(&m->lock);
    if (m->host) PostMessageW(m->host, WM_OV_APPLY, 0, 0);
}

void Overlay::SetInteractive(bool on)
{
    if (m && m->host) PostMessageW(m->host, WM_OV_INTERACT, on ? 1 : 0, 0);
}

DWORD Overlay::BrowserPid()
{
    return m ? (DWORD)m->browserPid : 0;
}

Overlay::Status Overlay::GetStatus()
{
    Status s;
    if (!m) return s;
    AcquireSRWLockShared(&m->lock);
    s = m->status;
    ReleaseSRWLockShared(&m->lock);
    return s;
}

std::wstring Overlay::ResolveSource(const std::wstring& textIn, std::wstring* error)
{
    if (error) error->clear();
    std::wstring t = textIn;
    while (!t.empty() && (t.front() == L' ' || t.front() == L'"' || t.front() == L'\t')) t.erase(t.begin());
    while (!t.empty() && (t.back() == L' ' || t.back() == L'"' || t.back() == L'\t' || t.back() == L'\r' || t.back() == L'\n')) t.pop_back();
    if (t.empty()) return L"";

    auto starts = [&](const wchar_t* p) { return _wcsnicmp(t.c_str(), p, wcslen(p)) == 0; };
    if (starts(L"http://") || starts(L"https://") || starts(L"file://") || starts(L"about:") || starts(L"data:")) return t;

    DWORD attr = GetFileAttributesW(t.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY))
    {
        wchar_t url[INTERNET_MAX_URL_LENGTH];
        DWORD len = ARRAYSIZE(url);
        if (SUCCEEDED(UrlCreateFromPathW(t.c_str(), url, &len, 0))) return url;
    }
    if (t.find(L' ') == std::wstring::npos && t.find(L'.') != std::wstring::npos && t.find(L'\\') == std::wstring::npos &&
        t.find(L':') == std::wstring::npos)
        return L"https://" + t;
    if (error) *error = L"Overlay file not found: " + t;
    return L"";
}

void Overlay::Composite(uint8_t* nv12, UINT32 W, UINT32 H)
{
    if (!m) return;
    std::shared_ptr<const OverlayFrame> f;
    AcquireSRWLockShared(&m->lock);
    f = m->frame;
    ReleaseSRWLockShared(&m->lock);
    if (!f || f->x1 <= f->x0 || f->y1 <= f->y0 || !W || !H) return;

    const UINT32 ow = f->w, oh = f->h;
    const uint32_t xs = (uint32_t)(((uint64_t)ow << 16) / W);
    const uint32_t ys = (uint32_t)(((uint64_t)oh << 16) / H);

    // Output area covered by the overlay's non-transparent bounding box (even-aligned).
    UINT32 ox0 = (UINT32)((uint64_t)f->x0 * W / ow) & ~1u;
    UINT32 oy0 = (UINT32)((uint64_t)f->y0 * H / oh) & ~1u;
    UINT32 ox1 = (UINT32)(((uint64_t)f->x1 * W + ow - 1) / ow) + 2;
    UINT32 oy1 = (UINT32)(((uint64_t)f->y1 * H + oh - 1) / oh) + 2;
    ox1 = (ox1 + 1) & ~1u;
    oy1 = (oy1 + 1) & ~1u;
    if (ox1 > W) ox1 = W;
    if (oy1 > H) oy1 = H;

    uint8_t* yPlane = nv12;
    uint8_t* uvPlane = nv12 + (size_t)W * H;
    for (UINT32 y = oy0; y < oy1; ++y)
    {
        UINT32 sy = (UINT32)(((uint64_t)y * ys) >> 16);
        if (sy >= oh) sy = oh - 1;
        const uint8_t* ar = f->a.data() + (size_t)sy * ow;
        const uint8_t* yr = f->y.data() + (size_t)sy * ow;
        uint8_t* d = yPlane + (size_t)y * W;
        for (UINT32 x = ox0; x < ox1; ++x)
        {
            UINT32 sx = (UINT32)(((uint64_t)x * xs) >> 16);
            if (sx >= ow) sx = ow - 1;
            int a = ar[sx];
            if (!a) continue;
            d[x] = a == 255 ? yr[sx] : (uint8_t)Clamp255(Mul255(d[x], 255 - a) + yr[sx]);
        }
    }
    const UINT32 hw = ow / 2, hh = oh / 2;
    for (UINT32 y = oy0; y < oy1; y += 2)
    {
        UINT32 sy = (UINT32)(((uint64_t)y * ys) >> 16) / 2;
        if (sy >= hh) sy = hh - 1;
        const uint8_t* ar = f->aHalf.data() + (size_t)sy * hw;
        const uint8_t* uvr = f->uv.data() + (size_t)sy * ow;
        uint8_t* d = uvPlane + (size_t)(y / 2) * W;
        for (UINT32 x = ox0; x < ox1; x += 2)
        {
            UINT32 sx = ((UINT32)(((uint64_t)x * xs) >> 16)) / 2;
            if (sx >= hw) sx = hw - 1;
            int a = ar[sx];
            if (!a) continue;
            if (a == 255)
            {
                d[x] = uvr[sx * 2];
                d[x + 1] = uvr[sx * 2 + 1];
            }
            else
            {
                d[x] = (uint8_t)Clamp255(Mul255(d[x], 255 - a) + uvr[sx * 2]);
                d[x + 1] = (uint8_t)Clamp255(Mul255(d[x + 1], 255 - a) + uvr[sx * 2 + 1]);
            }
        }
    }
}
