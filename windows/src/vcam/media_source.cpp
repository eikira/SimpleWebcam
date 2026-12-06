#include "vcam.h"
#include "../common/sw_log.h"
#include <propvarutil.h>

MediaSource::MediaSource() : m_ref(1), m_lock(SRWLOCK_INIT)
{
    InterlockedIncrement(&g_objectCount);
}

MediaSource::~MediaSource()
{
    for (MediaStream* s : m_streams)
        if (s) s->Release();
    InterlockedDecrement(&g_objectCount);
}

static void AddSensorProfiles(IMFAttributes* attrs, const SwOutputConfig& cfg)
{
    // Optional (VCamSample does this). Failure is logged, not fatal.
    HMODULE dll = GetModuleHandleW(L"mfsensorgroup.dll");
    if (!dll) dll = LoadLibraryW(L"mfsensorgroup.dll");
    if (!dll) return;
    auto createCollection = (PFN_MFCreateSensorProfileCollection)GetProcAddress(dll, "MFCreateSensorProfileCollection");
    auto createProfile = (PFN_MFCreateSensorProfile)GetProcAddress(dll, "MFCreateSensorProfile");
    if (!createCollection || !createProfile) return;

    ComPtr<IMFSensorProfileCollection> collection;
    ComPtr<IMFSensorProfile> profile;
    HRESULT hr = createCollection(&collection);
    if (SUCCEEDED(hr)) hr = createProfile(SW_KSCAMERAPROFILE_Legacy, 0, nullptr, &profile);
    wchar_t filter[96];
    _snwprintf(filter, 96, L"((RES==;FRT<=%u,%u;SUT==))", cfg.fpsNum, cfg.fpsDen);
    filter[95] = 0;
    if (SUCCEEDED(hr)) hr = profile->AddProfileFilter(0, filter);
    if (SUCCEEDED(hr)) hr = collection->AddProfile(profile.Get());
    if (SUCCEEDED(hr)) hr = attrs->SetUnknown(SW_MF_DEVICEMFT_SENSORPROFILE_COLLECTION, collection.Get());
    if (FAILED(hr)) SWLOG(L"AddSensorProfiles failed 0x%08lX (ignored)", (unsigned long)hr);
}

HRESULT MediaSource::Initialize(IMFAttributes* activateAttributes)
{
    SW_RETURN_IF_FAILED(InitAttributes(8));
    if (activateAttributes) activateAttributes->CopyAllItems(static_cast<IMFAttributes*>(this));
    SwOutputConfig cfg = SwReadOutputConfig();
    AddSensorProfiles(static_cast<IMFAttributes*>(this), cfg);

    MediaStream* stream = new (std::nothrow) MediaStream();
    if (!stream) return E_OUTOFMEMORY;
    m_streams.push_back(stream);
    SW_RETURN_IF_FAILED(stream->Initialize(this, 0, cfg));

    IMFStreamDescriptor* descs[1] = {};
    SW_RETURN_IF_FAILED(stream->GetStreamDescriptor(&descs[0]));
    HRESULT hr = MFCreatePresentationDescriptor(1, descs, &m_descriptor);
    descs[0]->Release();
    SW_RETURN_IF_FAILED(hr);
    // Mark the stream selected by default; plain MF clients (source reader)
    // rely on this. Frame Server selects it explicitly anyway.
    SW_RETURN_IF_FAILED(m_descriptor->SelectStream(0));
    SW_RETURN_IF_FAILED(MFCreateEventQueue(&m_queue));
    SWLOG(L"MediaSource initialized (%ux%u @ %u/%u fps)", cfg.width, cfg.height, cfg.fpsNum, cfg.fpsDen);
    return S_OK;
}

int MediaSource::StreamIndex(DWORD id)
{
    for (size_t i = 0; i < m_streams.size(); ++i)
    {
        ComPtr<IMFStreamDescriptor> d;
        DWORD sid = 0;
        if (SUCCEEDED(m_streams[i]->GetStreamDescriptor(&d)) && SUCCEEDED(d->GetStreamIdentifier(&sid)) && sid == id)
            return (int)i;
    }
    return -1;
}

STDMETHODIMP MediaSource::QueryInterface(REFIID riid, void** ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == __uuidof(IMFMediaEventGenerator) || riid == __uuidof(IMFMediaSource) ||
        riid == __uuidof(IMFMediaSourceEx))
        *ppv = static_cast<IMFMediaSourceEx*>(this);
    else if (riid == __uuidof(IMFAttributes))
        *ppv = static_cast<IMFAttributes*>(this);
    else if (riid == __uuidof(IMFGetService))
        *ppv = static_cast<IMFGetService*>(this);
    else if (riid == SW_IID_IKsControl)
        *ppv = static_cast<SwIKsControl*>(this);
    else if (riid == __uuidof(IMFSampleAllocatorControl))
        *ppv = static_cast<IMFSampleAllocatorControl*>(this);
    else
        return E_NOINTERFACE;
    AddRef();
    return S_OK;
}

// ---- IMFMediaEventGenerator
STDMETHODIMP MediaSource::BeginGetEvent(IMFAsyncCallback* cb, IUnknown* state)
{
    SrwGuard g(&m_lock);
    if (!m_queue) return MF_E_SHUTDOWN;
    return m_queue->BeginGetEvent(cb, state);
}

STDMETHODIMP MediaSource::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** ev)
{
    if (!ev) return E_POINTER;
    *ev = nullptr;
    SrwGuard g(&m_lock);
    if (!m_queue) return MF_E_SHUTDOWN;
    return m_queue->EndGetEvent(result, ev);
}

STDMETHODIMP MediaSource::GetEvent(DWORD flags, IMFMediaEvent** ev)
{
    if (!ev) return E_POINTER;
    *ev = nullptr;
    ComPtr<IMFMediaEventQueue> q;
    {
        SrwGuard g(&m_lock);
        q = m_queue.Get();
    }
    if (!q) return MF_E_SHUTDOWN;
    return q->GetEvent(flags, ev);
}

STDMETHODIMP MediaSource::QueueEvent(MediaEventType met, REFGUID ext, HRESULT status, const PROPVARIANT* value)
{
    SrwGuard g(&m_lock);
    if (!m_queue) return MF_E_SHUTDOWN;
    return m_queue->QueueEventParamVar(met, ext, status, value);
}

// ---- IMFMediaSource
STDMETHODIMP MediaSource::CreatePresentationDescriptor(IMFPresentationDescriptor** pd)
{
    if (!pd) return E_POINTER;
    *pd = nullptr;
    SrwGuard g(&m_lock);
    if (!m_descriptor) return MF_E_SHUTDOWN;
    return m_descriptor->Clone(pd);
}

STDMETHODIMP MediaSource::GetCharacteristics(DWORD* characteristics)
{
    if (!characteristics) return E_POINTER;
    *characteristics = MFMEDIASOURCE_IS_LIVE;
    return S_OK;
}

STDMETHODIMP MediaSource::Pause()
{
    return MF_E_INVALID_STATE_TRANSITION;
}

STDMETHODIMP MediaSource::Shutdown()
{
    SWLOG(L"MediaSource::Shutdown");
    SrwGuard g(&m_lock);
    if (!m_queue) return MF_E_SHUTDOWN;
    m_queue->Shutdown();
    m_queue.Reset();
    for (MediaStream* s : m_streams) s->Shutdown();
    m_descriptor.Reset();
    return S_OK;
}

STDMETHODIMP MediaSource::Start(IMFPresentationDescriptor* pd, const GUID* timeFormat, const PROPVARIANT* startPos)
{
    if (!pd || !startPos) return E_POINTER;
    if (timeFormat && *timeFormat != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;
    SrwGuard g(&m_lock);
    if (!m_queue || !m_descriptor) return MF_E_SHUTDOWN;

    DWORD count = 0;
    SW_RETURN_IF_FAILED(pd->GetStreamDescriptorCount(&count));
    if (count != m_streams.size()) return E_INVALIDARG;

    PROPVARIANT time;
    PropVariantInit(&time);
    time.vt = VT_I8;
    time.hVal.QuadPart = MFGetSystemTime();

    for (DWORD i = 0; i < count; ++i)
    {
        ComPtr<IMFStreamDescriptor> desc;
        BOOL selected = FALSE;
        SW_RETURN_IF_FAILED(pd->GetStreamDescriptorByIndex(i, &selected, &desc));
        DWORD id = 0;
        SW_RETURN_IF_FAILED(desc->GetStreamIdentifier(&id));
        int index = StreamIndex(id);
        if (index < 0) return E_INVALIDARG;

        MF_STREAM_STATE state = MF_STREAM_STATE_STOPPED;
        m_streams[index]->GetStreamState(&state);
        BOOL running = (state != MF_STREAM_STATE_STOPPED);
        SWLOG(L"MediaSource::Start stream %d selected %d running %d", index, selected, running);

        if (selected && !running)
        {
            SW_RETURN_IF_FAILED(m_descriptor->SelectStream(index));
            ComPtr<IMFMediaTypeHandler> handler;
            ComPtr<IMFMediaType> type;
            SW_RETURN_IF_FAILED(desc->GetMediaTypeHandler(&handler));
            SW_RETURN_IF_FAILED(handler->GetCurrentMediaType(&type));
            // Start the stream BEFORE announcing it: once MENewStream is out,
            // the client may call RequestSample immediately (self-test race).
            SW_RETURN_IF_FAILED(m_streams[index]->Start(type.Get()));
            SW_RETURN_IF_FAILED(m_queue->QueueEventParamUnk(MENewStream, GUID_NULL, S_OK,
                                                            static_cast<IMFMediaStream2*>(m_streams[index])));
        }
        else if (selected && running)
        {
            // Restart of an active stream (e.g. client changed the format):
            // MF requires MEUpdatedStream instead of MENewStream, else the
            // client waits forever (self-test hang in 1c).
            ComPtr<IMFMediaTypeHandler> handler;
            ComPtr<IMFMediaType> type;
            SW_RETURN_IF_FAILED(desc->GetMediaTypeHandler(&handler));
            SW_RETURN_IF_FAILED(handler->GetCurrentMediaType(&type));
            SW_RETURN_IF_FAILED(m_streams[index]->Start(type.Get()));
            SW_RETURN_IF_FAILED(m_queue->QueueEventParamUnk(MEUpdatedStream, GUID_NULL, S_OK,
                                                            static_cast<IMFMediaStream2*>(m_streams[index])));
        }
        else if (!selected && running)
        {
            SW_RETURN_IF_FAILED(m_descriptor->DeselectStream(index));
            SW_RETURN_IF_FAILED(m_streams[index]->Stop());
        }
    }
    SW_RETURN_IF_FAILED(m_queue->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &time));
    return S_OK;
}

STDMETHODIMP MediaSource::Stop()
{
    SrwGuard g(&m_lock);
    if (!m_queue || !m_descriptor) return MF_E_SHUTDOWN;
    for (DWORD i = 0; i < m_streams.size(); ++i)
    {
        MF_STREAM_STATE state = MF_STREAM_STATE_STOPPED;
        m_streams[i]->GetStreamState(&state);
        if (state != MF_STREAM_STATE_STOPPED) m_streams[i]->Stop();
        m_descriptor->DeselectStream(i);
    }
    PROPVARIANT time;
    PropVariantInit(&time);
    time.vt = VT_I8;
    time.hVal.QuadPart = MFGetSystemTime();
    SW_RETURN_IF_FAILED(m_queue->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, &time));
    return S_OK;
}

// ---- IMFMediaSourceEx
STDMETHODIMP MediaSource::GetSourceAttributes(IMFAttributes** attributes)
{
    if (!attributes) return E_POINTER;
    *attributes = static_cast<IMFAttributes*>(this);
    AddRef();
    return S_OK;
}

STDMETHODIMP MediaSource::GetStreamAttributes(DWORD streamId, IMFAttributes** attributes)
{
    if (!attributes) return E_POINTER;
    *attributes = nullptr;
    SrwGuard g(&m_lock);
    int index = StreamIndex(streamId);
    if (index < 0) return E_INVALIDARG;
    return m_streams[index]->QueryInterface(__uuidof(IMFAttributes), (void**)attributes);
}

STDMETHODIMP MediaSource::SetD3DManager(IUnknown* manager)
{
    // CPU path only for now: samples come from system memory, which every
    // client (browsers, Teams, OBS, Windows Camera) accepts.
    SWLOG(L"MediaSource::SetD3DManager %p (ignored, CPU frames)", manager);
    return S_OK;
}

// ---- IMFGetService
STDMETHODIMP MediaSource::GetService(REFGUID, REFIID, LPVOID* ppv)
{
    if (ppv) *ppv = nullptr;
    return MF_E_UNSUPPORTED_SERVICE;
}

// ---- IKsControl
LONG STDMETHODCALLTYPE MediaSource::KsProperty(void*, ULONG, LPVOID, ULONG, ULONG* returned)
{
    if (returned) *returned = 0;
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
LONG STDMETHODCALLTYPE MediaSource::KsMethod(void*, ULONG, LPVOID, ULONG, ULONG* returned)
{
    if (returned) *returned = 0;
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}
LONG STDMETHODCALLTYPE MediaSource::KsEvent(void*, ULONG, LPVOID, ULONG, ULONG* returned)
{
    if (returned) *returned = 0;
    return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
}

// ---- IMFSampleAllocatorControl
STDMETHODIMP MediaSource::SetDefaultAllocator(DWORD streamId, IUnknown* allocator)
{
    SWLOG(L"MediaSource::SetDefaultAllocator stream %lu %p", streamId, allocator);
    if (!allocator) return E_POINTER;
    SrwGuard g(&m_lock);
    int index = StreamIndex(streamId);
    if (index < 0) return E_INVALIDARG;
    return m_streams[index]->SetAllocator(allocator);
}

STDMETHODIMP MediaSource::GetAllocatorUsage(DWORD streamId, DWORD* inputStreamId, MFSampleAllocatorUsage* usage)
{
    if (!inputStreamId || !usage) return E_POINTER;
    SrwGuard g(&m_lock);
    if (StreamIndex(streamId) < 0) return E_INVALIDARG;
    *inputStreamId = streamId;
    *usage = MFSampleAllocatorUsage_UsesProvidedAllocator;
    return S_OK;
}
