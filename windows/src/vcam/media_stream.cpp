#include "vcam.h"
#include "../common/sw_log.h"
#include <propvarutil.h>

// Pixel-format codes for MFCreate2DMediaBuffer. They are written out as numbers because the MAKEFOURCC macro is no
// longer pulled in by the MinGW-w64 headers used here (it was in older ones); the static_assert pins the value.
static constexpr DWORD kFourccNv12 = 0x3231564E;     // the four letters 'N' 'V' '1' '2', first letter in the lowest byte
static constexpr DWORD kD3dFmtX8R8G8B8 = 22;         // D3DFMT_X8R8G8B8
static_assert(kFourccNv12 == (DWORD('N') | (DWORD('V') << 8) | (DWORD('1') << 16) | (DWORD('2') << 24)), "NV12 fourcc");

MediaStream::MediaStream()
    : m_ref(1), m_lock(SRWLOCK_INIT), m_id(0), m_state(MF_STREAM_STATE_STOPPED), m_format(GUID_NULL), m_source(nullptr),
      m_allocatorReady(false), m_frameCount(0), m_thread(nullptr), m_wakeEvent(nullptr),
      m_exitEvent(nullptr), m_timer(nullptr), m_nextDue(0)
{
    InterlockedIncrement(&g_objectCount);
}

MediaStream::~MediaStream()
{
    StopDeliveryThread();
    ClearPending();
    if (m_wakeEvent) CloseHandle(m_wakeEvent);
    if (m_exitEvent) CloseHandle(m_exitEvent);
    if (m_timer) CloseHandle(m_timer);
    InterlockedDecrement(&g_objectCount);
}

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

void MediaStream::ClearPending()
{
    SrwGuard g(&m_lock);
    for (IUnknown* t : m_pending)
        if (t) t->Release();
    m_pending.clear();
}

void MediaStream::StopDeliveryThread()
{
    if (!m_thread) return;
    SetEvent(m_exitEvent);
    if (WaitForSingleObject(m_thread, 3000) != WAIT_OBJECT_0)
        SWLOG(L"MediaStream: delivery thread did not stop in time");
    CloseHandle(m_thread);
    m_thread = nullptr;
}

DWORD WINAPI MediaStream::DeliveryThreadProc(LPVOID self)
{
    static_cast<MediaStream*>(self)->DeliveryLoop();
    return 0;
}

void MediaStream::DeliveryLoop()
{
    const LONGLONG period = 10000000LL * m_cfg.fpsDen / m_cfg.fpsNum;
    for (;;)
    {
        bool havePending;
        {
            SrwGuard g(&m_lock);
            havePending = !m_pending.empty();
        }
        if (!havePending)
        {
            HANDLE h[2] = { m_exitEvent, m_wakeEvent };
            if (WaitForMultipleObjects(2, h, FALSE, INFINITE) == WAIT_OBJECT_0) return;
            continue;
        }

        // Wait until the next frame slot.
        LONGLONG now = MFGetSystemTime();
        if (m_nextDue < now - period) m_nextDue = now; // fell behind or first frame
        if (m_nextDue > now)
        {
            LARGE_INTEGER due;
            due.QuadPart = -(m_nextDue - now); // relative, 100 ns units
            if (SetWaitableTimer(m_timer, &due, 0, nullptr, nullptr, FALSE))
            {
                HANDLE h[2] = { m_exitEvent, m_timer };
                if (WaitForMultipleObjects(2, h, FALSE, INFINITE) == WAIT_OBJECT_0) return;
            }
            else if (WaitForSingleObject(m_exitEvent, (DWORD)((m_nextDue - now) / 10000)) == WAIT_OBJECT_0)
                return;
        }
        m_nextDue += period;

        SrwGuard g(&m_lock);
        if (m_pending.empty()) continue;
        IUnknown* token = m_pending.front();
        m_pending.pop_front();
        if (m_queue && m_state == MF_STREAM_STATE_RUNNING)
        {
            ComPtr<IMFSample> sample;
            HRESULT hr = BuildSample(&sample);
            if (SUCCEEDED(hr))
            {
                if (token) sample->SetUnknown(MFSampleExtension_Token, token);
                hr = m_queue->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
                if (++m_frameCount == 1 || m_frameCount % 900 == 0)
                    SWLOG(L"Delivered %lld frames (%ls)", m_frameCount, m_format == MFVideoFormat_NV12 ? L"NV12" : L"RGB32");
            }
            if (FAILED(hr))
            {
                SWLOG(L"Delivery failed 0x%08lX", (unsigned long)hr);
                m_queue->QueueEventParamVar(MEError, GUID_NULL, hr, nullptr);
            }
        }
        if (token) token->Release();
    }
}

HRESULT MediaStream::Initialize(MediaSource* source, DWORD id, const SwOutputConfig& cfg)
{
    m_source = source;
    m_id = id;
    m_cfg = cfg;
    m_frame.resize((size_t)cfg.width * cfg.height * 3 / 2);
    SW_RETURN_IF_FAILED(InitAttributes(4));
    SW_RETURN_IF_FAILED(SetGUID(SW_MF_DEVICESTREAM_STREAM_CATEGORY, SW_PINNAME_VIDEO_CAPTURE));
    SW_RETURN_IF_FAILED(SetUINT32(SW_MF_DEVICESTREAM_STREAM_ID, id));
    SW_RETURN_IF_FAILED(SetUINT32(SW_MF_DEVICESTREAM_FRAMESERVER_SHARED, 1));
    SW_RETURN_IF_FAILED(SetUINT32(SW_MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color));
    SW_RETURN_IF_FAILED(MFCreateEventQueue(&m_queue));

    m_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    m_exitEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!m_timer) m_timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    if (!m_wakeEvent || !m_exitEvent || !m_timer) return HRESULT_FROM_WIN32(GetLastError());
    m_thread = CreateThread(nullptr, 0, DeliveryThreadProc, this, 0, nullptr);
    if (!m_thread) return HRESULT_FROM_WIN32(GetLastError());

    // NV12 first (native format of the frame pipeline), RGB32 for apps that want it.
    IMFMediaType* types[2] = {};
    const GUID subtypes[2] = { MFVideoFormat_NV12, MFVideoFormat_RGB32 };
    const UINT32 W = m_cfg.width, H = m_cfg.height;
    const UINT64 fps1000 = (UINT64)m_cfg.fpsNum * 1000 / m_cfg.fpsDen;
    HRESULT hr = S_OK;
    for (int i = 0; i < 2 && SUCCEEDED(hr); ++i)
    {
        hr = MFCreateMediaType(&types[i]);
        if (FAILED(hr)) break;
        IMFMediaType* t = types[i];
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        t->SetGUID(MF_MT_SUBTYPE, subtypes[i]);
        MFSetAttributeSize(t, MF_MT_FRAME_SIZE, W, H);
        MFSetAttributeRatio(t, MF_MT_FRAME_RATE, m_cfg.fpsNum, m_cfg.fpsDen);
        MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        t->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
        if (subtypes[i] == MFVideoFormat_RGB32)
        {
            t->SetUINT32(MF_MT_DEFAULT_STRIDE, W * 4);
            t->SetUINT32(MF_MT_AVG_BITRATE, (UINT32)((UINT64)W * H * 32 * fps1000 / 1000));
        }
        else
        {
            t->SetUINT32(MF_MT_DEFAULT_STRIDE, W);
            t->SetUINT32(MF_MT_AVG_BITRATE, (UINT32)((UINT64)W * H * 12 * fps1000 / 1000));
        }
    }
    if (SUCCEEDED(hr)) hr = MFCreateStreamDescriptor(id, 2, types, &m_descriptor);
    if (SUCCEEDED(hr))
    {
        ComPtr<IMFMediaTypeHandler> handler;
        hr = m_descriptor->GetMediaTypeHandler(&handler);
        if (SUCCEEDED(hr)) hr = handler->SetCurrentMediaType(types[0]);
    }
    for (IMFMediaType* t : types)
        if (t) t->Release();
    SW_RETURN_IF_FAILED(hr);
    return S_OK;
}

STDMETHODIMP MediaStream::QueryInterface(REFIID riid, void** ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == __uuidof(IMFMediaEventGenerator) || riid == __uuidof(IMFMediaStream) ||
        riid == __uuidof(IMFMediaStream2))
        *ppv = static_cast<IMFMediaStream2*>(this);
    else if (riid == __uuidof(IMFAttributes))
        *ppv = static_cast<IMFAttributes*>(this);
    else if (riid == SW_IID_IKsControl)
        *ppv = static_cast<SwIKsControl*>(this);
    else
        return E_NOINTERFACE;
    AddRef();
    return S_OK;
}

// ---- IMFMediaEventGenerator
STDMETHODIMP MediaStream::BeginGetEvent(IMFAsyncCallback* cb, IUnknown* state)
{
    SrwGuard g(&m_lock);
    if (!m_queue) return MF_E_SHUTDOWN;
    return m_queue->BeginGetEvent(cb, state);
}

STDMETHODIMP MediaStream::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** ev)
{
    if (!ev) return E_POINTER;
    *ev = nullptr;
    SrwGuard g(&m_lock);
    if (!m_queue) return MF_E_SHUTDOWN;
    return m_queue->EndGetEvent(result, ev);
}

STDMETHODIMP MediaStream::GetEvent(DWORD flags, IMFMediaEvent** ev)
{
    if (!ev) return E_POINTER;
    *ev = nullptr;
    // GetEvent may block, so don't hold the lock while waiting.
    ComPtr<IMFMediaEventQueue> q;
    {
        SrwGuard g(&m_lock);
        q = m_queue.Get();
    }
    if (!q) return MF_E_SHUTDOWN;
    return q->GetEvent(flags, ev);
}

STDMETHODIMP MediaStream::QueueEvent(MediaEventType met, REFGUID ext, HRESULT status, const PROPVARIANT* value)
{
    SrwGuard g(&m_lock);
    if (!m_queue) return MF_E_SHUTDOWN;
    return m_queue->QueueEventParamVar(met, ext, status, value);
}

// ---- IMFMediaStream
STDMETHODIMP MediaStream::GetMediaSource(IMFMediaSource** source)
{
    if (!source) return E_POINTER;
    *source = nullptr;
    SrwGuard g(&m_lock);
    if (!m_source || !m_queue) return MF_E_SHUTDOWN;
    *source = m_source;
    m_source->AddRef();
    return S_OK;
}

STDMETHODIMP MediaStream::GetStreamDescriptor(IMFStreamDescriptor** desc)
{
    if (!desc) return E_POINTER;
    *desc = nullptr;
    SrwGuard g(&m_lock);
    if (!m_descriptor) return MF_E_SHUTDOWN;
    *desc = m_descriptor.Get();
    (*desc)->AddRef();
    return S_OK;
}

HRESULT MediaStream::BuildSample(IMFSample** out)
{
    *out = nullptr;
    ComPtr<IMFSample> sample;
    ComPtr<IMFMediaBuffer> buffer;
    const bool nv12 = (m_format == MFVideoFormat_NV12);

    const UINT32 W = m_cfg.width, H = m_cfg.height;
    if (m_allocator && m_allocatorReady)
    {
        SW_RETURN_IF_FAILED(m_allocator->AllocateSample(&sample));
        SW_RETURN_IF_FAILED(sample->GetBufferByIndex(0, &buffer));
    }
    else
    {
        // No allocator from Frame Server (e.g. loaded in a test harness).
        SW_RETURN_IF_FAILED(MFCreateSample(&sample));
        SW_RETURN_IF_FAILED(MFCreate2DMediaBuffer(W, H, nv12 ? kFourccNv12 : kD3dFmtX8R8G8B8,
                                                  FALSE, &buffer));
        SW_RETURN_IF_FAILED(sample->AddBuffer(buffer.Get()));
    }

    m_feed.Fetch(m_frame.data(), W, H);

    auto write = [&](BYTE* dst, LONG pitch) {
        if (nv12) CopyNv12(m_frame.data(), dst, pitch, W, H);
        else ConvertNv12ToRgb32(m_frame.data(), dst, pitch, W, H);
    };
    BYTE* scan0 = nullptr;
    LONG pitch = 0;
    ComPtr<IMF2DBuffer2> b2;
    ComPtr<IMF2DBuffer> b1;
    if (SUCCEEDED(buffer->QueryInterface(__uuidof(IMF2DBuffer2), (void**)&b2)))
    {
        BYTE* start = nullptr;
        DWORD len = 0;
        SW_RETURN_IF_FAILED(b2->Lock2DSize(MF2DBuffer_LockFlags_Write, &scan0, &pitch, &start, &len));
        write(scan0, pitch);
        b2->Unlock2D();
    }
    else if (SUCCEEDED(buffer->QueryInterface(__uuidof(IMF2DBuffer), (void**)&b1)))
    {
        SW_RETURN_IF_FAILED(b1->Lock2D(&scan0, &pitch));
        write(scan0, pitch);
        b1->Unlock2D();
    }
    else
    {
        BYTE* data = nullptr;
        DWORD maxLen = 0;
        SW_RETURN_IF_FAILED(buffer->Lock(&data, &maxLen, nullptr));
        write(data, nv12 ? (LONG)W : (LONG)W * 4);
        buffer->Unlock();
    }
    buffer->SetCurrentLength(nv12 ? W * H * 3 / 2 : W * H * 4);

    SW_RETURN_IF_FAILED(sample->SetSampleTime(MFGetSystemTime()));
    SW_RETURN_IF_FAILED(sample->SetSampleDuration(10000000LL * m_cfg.fpsDen / m_cfg.fpsNum));
    *out = sample.Detach();
    return S_OK;
}

STDMETHODIMP MediaStream::RequestSample(IUnknown* token)
{
    SrwGuard g(&m_lock);
    if (!m_queue) return MF_E_SHUTDOWN;
    if (m_state != MF_STREAM_STATE_RUNNING) return MF_E_INVALIDREQUEST;
    if (token) token->AddRef();
    m_pending.push_back(token);
    SetEvent(m_wakeEvent);
    return S_OK;
}

// ---- IMFMediaStream2
STDMETHODIMP MediaStream::SetStreamState(MF_STREAM_STATE value)
{
    SWLOG(L"MediaStream::SetStreamState %d -> %d", (int)m_state, (int)value);
    if (m_state == value) return S_OK; // VCamSample has '=' here, which is a bug
    switch (value)
    {
    case MF_STREAM_STATE_PAUSED:
        if (m_state != MF_STREAM_STATE_RUNNING) return MF_E_INVALID_STATE_TRANSITION;
        m_state = value;
        return S_OK;
    case MF_STREAM_STATE_RUNNING:
        return Start(nullptr);
    case MF_STREAM_STATE_STOPPED:
        return Stop();
    default:
        return MF_E_INVALID_STATE_TRANSITION;
    }
}

STDMETHODIMP MediaStream::GetStreamState(MF_STREAM_STATE* value)
{
    if (!value) return E_POINTER;
    *value = m_state;
    return S_OK;
}

// ---- IKsControl: no camera controls exposed.
LONG STDMETHODCALLTYPE MediaStream::KsProperty(void*, ULONG, LPVOID, ULONG, ULONG* returned)
{
    if (returned) *returned = 0;
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
LONG STDMETHODCALLTYPE MediaStream::KsMethod(void*, ULONG, LPVOID, ULONG, ULONG* returned)
{
    if (returned) *returned = 0;
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
LONG STDMETHODCALLTYPE MediaStream::KsEvent(void*, ULONG, LPVOID, ULONG, ULONG* returned)
{
    if (returned) *returned = 0;
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

// ---- control from MediaSource
HRESULT MediaStream::Start(IMFMediaType* type)
{
    SrwGuard g(&m_lock);
    if (!m_queue) return MF_E_SHUTDOWN;
    if (type) type->GetGUID(MF_MT_SUBTYPE, &m_format);
    if (m_format == GUID_NULL) m_format = MFVideoFormat_RGB32;

    if (m_allocator && m_allocatorReady) m_allocator->UninitializeSampleAllocator(); // restart
    m_allocatorReady = false;
    m_nextDue = 0;
    if (m_allocator)
    {
        ComPtr<IMFMediaType> current;
        IMFMediaType* t = type;
        if (!t)
        {
            ComPtr<IMFMediaTypeHandler> handler;
            if (SUCCEEDED(m_descriptor->GetMediaTypeHandler(&handler)) && SUCCEEDED(handler->GetCurrentMediaType(&current)))
                t = current.Get();
        }
        HRESULT hr = t ? m_allocator->InitializeSampleAllocator(10, t) : E_UNEXPECTED;
        if (SUCCEEDED(hr)) m_allocatorReady = true;
        else SWLOG(L"MediaStream::Start InitializeSampleAllocator failed 0x%08lX, using own samples", (unsigned long)hr);
    }
    SWLOG(L"MediaStream::Start format %ls, allocator %ls", m_format == MFVideoFormat_NV12 ? L"NV12" : L"RGB32",
          m_allocatorReady ? L"frame server" : L"own");
    SW_RETURN_IF_FAILED(m_queue->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr));
    m_state = MF_STREAM_STATE_RUNNING;
    return S_OK;
}

HRESULT MediaStream::Stop()
{
    SrwGuard g(&m_lock);
    if (!m_queue) return MF_E_SHUTDOWN;
    if (m_allocator && m_allocatorReady) m_allocator->UninitializeSampleAllocator();
    m_allocatorReady = false;
    for (IUnknown* t : m_pending)
        if (t) t->Release();
    m_pending.clear();
    SW_RETURN_IF_FAILED(m_queue->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr));
    m_state = MF_STREAM_STATE_STOPPED;
    SWLOG(L"MediaStream::Stop after %lld frames", m_frameCount);
    return S_OK;
}

void MediaStream::Shutdown()
{
    StopDeliveryThread(); // must not hold m_lock here: the thread takes it
    ClearPending();
    SrwGuard g(&m_lock);
    if (m_queue) m_queue->Shutdown();
    m_queue.Reset();
    m_descriptor.Reset();
    m_allocator.Reset();
    m_source = nullptr;
}

HRESULT MediaStream::SetAllocator(IUnknown* allocator)
{
    if (!allocator) return E_POINTER;
    SrwGuard g(&m_lock);
    m_allocator.Reset();
    m_allocatorReady = false;
    return allocator->QueryInterface(__uuidof(IMFVideoSampleAllocatorEx), (void**)&m_allocator);
}
