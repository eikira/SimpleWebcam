// SimpleWebcam virtual camera media source.
// Structure follows smourier/VCamSample (known to work with MFCreateVirtualCamera):
//   Activator (IMFActivate, the registered COM class)
//     -> MediaSource (IMFMediaSourceEx, IMFGetService, IKsControl, IMFSampleAllocatorControl)
//          -> MediaStream (IMFMediaStream2, IKsControl)
#pragma once
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <vector>
#include <deque>
#include "../common/mf_compat.h"
#include "com_base.h"
#include "frame_feed.h"

// {8E3B5A1C-4F2D-4C6B-9A7E-53D1F0B2C9A4}
static const GUID CLSID_SimpleWebcamSource = { 0x8e3b5a1c, 0x4f2d, 0x4c6b, { 0x9a, 0x7e, 0x53, 0xd1, 0xf0, 0xb2, 0xc9, 0xa4 } };
#define SW_CLSID_STRING L"{8E3B5A1C-4F2D-4C6B-9A7E-53D1F0B2C9A4}"

class MediaSource;

class MediaStream final : public IMFMediaStream2, public AttributesImpl<IMFAttributes>, public SwIKsControl
{
public:
    MediaStream();
    HRESULT Initialize(MediaSource* source, DWORD id, const SwOutputConfig& cfg);

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    SW_IMPLEMENT_REFCOUNT()

    // IMFMediaEventGenerator
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* cb, IUnknown* state) override;
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** ev) override;
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** ev) override;
    STDMETHODIMP QueueEvent(MediaEventType met, REFGUID ext, HRESULT status, const PROPVARIANT* value) override;

    // IMFMediaStream
    STDMETHODIMP GetMediaSource(IMFMediaSource** source) override;
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** desc) override;
    STDMETHODIMP RequestSample(IUnknown* token) override;

    // IMFMediaStream2
    STDMETHODIMP SetStreamState(MF_STREAM_STATE value) override;
    STDMETHODIMP GetStreamState(MF_STREAM_STATE* value) override;

    // IKsControl
    LONG STDMETHODCALLTYPE KsProperty(void*, ULONG, LPVOID, ULONG, ULONG*) override;
    LONG STDMETHODCALLTYPE KsMethod(void*, ULONG, LPVOID, ULONG, ULONG*) override;
    LONG STDMETHODCALLTYPE KsEvent(void*, ULONG, LPVOID, ULONG, ULONG*) override;

    HRESULT Start(IMFMediaType* type);
    HRESULT Stop();
    void Shutdown();
    HRESULT SetAllocator(IUnknown* allocator);

private:
    ~MediaStream();
    HRESULT BuildSample(IMFSample** out);
    static DWORD WINAPI DeliveryThreadProc(LPVOID self);
    void DeliveryLoop();
    void StopDeliveryThread();
    void ClearPending();

    volatile LONG m_ref;
    SRWLOCK m_lock;
    DWORD m_id;
    MF_STREAM_STATE m_state;
    GUID m_format;
    IMFMediaSource* m_source; // weak: the source owns the stream
    ComPtr<IMFStreamDescriptor> m_descriptor;
    ComPtr<IMFMediaEventQueue> m_queue;
    ComPtr<IMFVideoSampleAllocatorEx> m_allocator;
    bool m_allocatorReady;
    FrameFeed m_feed;
    SwOutputConfig m_cfg;
    std::vector<uint8_t> m_frame;
    LONGLONG m_frameCount;

    // Pacing: RequestSample only queues the request; a delivery thread
    // answers it on a 30 fps clock (otherwise Frame Server pulls ~750 fps).
    std::deque<IUnknown*> m_pending; // tokens (AddRef'd, may be null)
    HANDLE m_thread;
    HANDLE m_wakeEvent;
    HANDLE m_exitEvent;
    HANDLE m_timer;
    LONGLONG m_nextDue; // MFGetSystemTime units (100 ns)
};

class MediaSource final : public IMFMediaSourceEx, public AttributesImpl<IMFAttributes>, public IMFGetService,
                          public SwIKsControl, public IMFSampleAllocatorControl
{
public:
    MediaSource();
    HRESULT Initialize(IMFAttributes* activateAttributes);

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    SW_IMPLEMENT_REFCOUNT()

    // IMFMediaEventGenerator
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* cb, IUnknown* state) override;
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** ev) override;
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** ev) override;
    STDMETHODIMP QueueEvent(MediaEventType met, REFGUID ext, HRESULT status, const PROPVARIANT* value) override;

    // IMFMediaSource
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** pd) override;
    STDMETHODIMP GetCharacteristics(DWORD* characteristics) override;
    STDMETHODIMP Pause() override;
    STDMETHODIMP Shutdown() override;
    STDMETHODIMP Start(IMFPresentationDescriptor* pd, const GUID* timeFormat, const PROPVARIANT* startPos) override;
    STDMETHODIMP Stop() override;

    // IMFMediaSourceEx
    STDMETHODIMP GetSourceAttributes(IMFAttributes** attributes) override;
    STDMETHODIMP GetStreamAttributes(DWORD streamId, IMFAttributes** attributes) override;
    STDMETHODIMP SetD3DManager(IUnknown* manager) override;

    // IMFGetService
    STDMETHODIMP GetService(REFGUID service, REFIID riid, LPVOID* ppv) override;

    // IKsControl
    LONG STDMETHODCALLTYPE KsProperty(void*, ULONG, LPVOID, ULONG, ULONG*) override;
    LONG STDMETHODCALLTYPE KsMethod(void*, ULONG, LPVOID, ULONG, ULONG*) override;
    LONG STDMETHODCALLTYPE KsEvent(void*, ULONG, LPVOID, ULONG, ULONG*) override;

    // IMFSampleAllocatorControl
    STDMETHODIMP SetDefaultAllocator(DWORD streamId, IUnknown* allocator) override;
    STDMETHODIMP GetAllocatorUsage(DWORD streamId, DWORD* inputStreamId, MFSampleAllocatorUsage* usage) override;

private:
    ~MediaSource();
    int StreamIndex(DWORD id);

    volatile LONG m_ref;
    SRWLOCK m_lock;
    ComPtr<IMFMediaEventQueue> m_queue;
    ComPtr<IMFPresentationDescriptor> m_descriptor;
    std::vector<MediaStream*> m_streams; // owned references
};

class Activator final : public AttributesImpl<IMFActivate>
{
public:
    Activator();
    HRESULT Initialize();

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    SW_IMPLEMENT_REFCOUNT()

    STDMETHODIMP ActivateObject(REFIID riid, void** ppv) override;
    STDMETHODIMP ShutdownObject() override;
    STDMETHODIMP DetachObject() override;

private:
    ~Activator();
    volatile LONG m_ref;
    MediaSource* m_source;
};
