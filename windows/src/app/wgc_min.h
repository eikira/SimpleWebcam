// Minimal hand-written declarations for the few WinRT interfaces used to
// capture the overlay browser on the GPU (Windows.UI.Composition +
// Windows.Graphics.Capture). MinGW ships only part of these headers, so the
// vtable layouts (slot ORDER matters) were taken from the Windows metadata.
// Slots that are never called are parameterless placeholders.
#pragma once
#include <windows.h>
#include <inspectable.h>

struct WrtVec2 { float X, Y; };
struct WrtVec3 { float X, Y, Z; };
struct WrtSizeInt32 { INT32 Width, Height; };

#define WRT_SLOT(n) virtual HRESULT STDMETHODCALLTYPE slot_##n() = 0

// ---- Windows.UI.Composition ----
static const IID IID_WrtCompositor = { 0xb403ca50, 0x7f8c, 0x4e83, { 0x98, 0x5f, 0xcc, 0x45, 0x06, 0x00, 0x36, 0xd8 } };
static const IID IID_WrtVisual = { 0x117e202d, 0xa859, 0x4c89, { 0x87, 0x3b, 0xc2, 0xaa, 0x56, 0x67, 0x88, 0xe3 } };
static const IID IID_WrtCompositionTarget = { 0xa1bea8ba, 0xd726, 0x4663, { 0x81, 0x29, 0x6b, 0x5e, 0x79, 0x27, 0xff, 0xa6 } };
static const IID IID_WrtCompositorDesktopInterop = { 0x29e691fa, 0x4567, 0x4dca, { 0xb3, 0x19, 0xd0, 0xf2, 0x07, 0xeb, 0x68, 0x07 } };

struct IWrtVisual;
struct IWrtContainerVisual;

struct IWrtCompositor : public IInspectable
{
    WRT_SLOT(CreateColorKeyFrameAnimation);
    WRT_SLOT(CreateColorBrush);
    WRT_SLOT(CreateColorBrushWithColor);
    virtual HRESULT STDMETHODCALLTYPE CreateContainerVisual(IWrtContainerVisual** result) = 0;
};

struct IWrtVisual : public IInspectable
{
    WRT_SLOT(AnchorPoint);
    WRT_SLOT(SetAnchorPoint);
    WRT_SLOT(BackfaceVisibility);
    WRT_SLOT(SetBackfaceVisibility);
    WRT_SLOT(BorderMode);
    WRT_SLOT(SetBorderMode);
    WRT_SLOT(CenterPoint);
    WRT_SLOT(SetCenterPoint);
    WRT_SLOT(Clip);
    WRT_SLOT(SetClip);
    WRT_SLOT(CompositeMode);
    WRT_SLOT(SetCompositeMode);
    WRT_SLOT(IsVisible);
    WRT_SLOT(SetIsVisible);
    WRT_SLOT(Offset);
    WRT_SLOT(SetOffset);
    WRT_SLOT(Opacity);
    WRT_SLOT(SetOpacity);
    WRT_SLOT(Orientation);
    WRT_SLOT(SetOrientation);
    WRT_SLOT(Parent);
    WRT_SLOT(RotationAngle);
    WRT_SLOT(SetRotationAngle);
    WRT_SLOT(RotationAngleInDegrees);
    WRT_SLOT(SetRotationAngleInDegrees);
    WRT_SLOT(RotationAxis);
    WRT_SLOT(SetRotationAxis);
    WRT_SLOT(Scale);
    WRT_SLOT(SetScale);
    WRT_SLOT(Size);
    virtual HRESULT STDMETHODCALLTYPE SetSize(WrtVec2 value) = 0;
};

struct IWrtVisualCollection : public IInspectable
{
    WRT_SLOT(Count);
    WRT_SLOT(InsertAbove);
    WRT_SLOT(InsertAtBottom);
    virtual HRESULT STDMETHODCALLTYPE InsertAtTop(IWrtVisual* child) = 0;
    WRT_SLOT(InsertBelow);
    WRT_SLOT(Remove);
    virtual HRESULT STDMETHODCALLTYPE RemoveAll() = 0;
};

struct IWrtContainerVisual : public IInspectable
{
    virtual HRESULT STDMETHODCALLTYPE get_Children(IWrtVisualCollection** value) = 0;
};

struct IWrtCompositionTarget : public IInspectable
{
    WRT_SLOT(Root);
    virtual HRESULT STDMETHODCALLTYPE put_Root(IWrtVisual* value) = 0;
};

struct IWrtCompositorDesktopInterop : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE CreateDesktopWindowTarget(HWND hwnd, BOOL isTopmost, IUnknown** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE EnsureOnThread(DWORD threadId) = 0;
};

// ---- Windows.Graphics.Capture ----
static const IID IID_WrtCaptureItemStatics = { 0xa87ebea5, 0x457c, 0x5788, { 0xab, 0x47, 0x0c, 0xf1, 0xd3, 0x63, 0x7e, 0x74 } };
static const IID IID_WrtFramePoolStatics2 = { 0x589b103f, 0x6bbc, 0x5df5, { 0xa9, 0x91, 0x02, 0xe2, 0x8b, 0x3b, 0x66, 0xd5 } };
static const IID IID_WrtSession2 = { 0x2c39ae40, 0x7d2e, 0x5044, { 0x80, 0x4e, 0x8b, 0x67, 0x99, 0xd4, 0xcf, 0x9e } };
static const IID IID_WrtClosable = { 0x30d5a829, 0x7fa4, 0x4026, { 0x83, 0xbb, 0xd7, 0x5b, 0xae, 0x4e, 0xa9, 0x9e } };
static const IID IID_WrtDxgiInterfaceAccess = { 0xa9b3d012, 0x3df2, 0x4ee3, { 0xb8, 0xd1, 0x86, 0x95, 0xf4, 0x57, 0xd3, 0xc1 } };

struct IWrtCaptureItemStatics : public IInspectable
{
    virtual HRESULT STDMETHODCALLTYPE CreateFromVisual(IWrtVisual* visual, IInspectable** result) = 0;
};

struct IWrtFrame : public IInspectable
{
    virtual HRESULT STDMETHODCALLTYPE get_Surface(IInspectable** value) = 0;
    WRT_SLOT(SystemRelativeTime);
    virtual HRESULT STDMETHODCALLTYPE get_ContentSize(WrtSizeInt32* value) = 0;
};

struct IWrtSession : public IInspectable
{
    virtual HRESULT STDMETHODCALLTYPE StartCapture() = 0;
};

struct IWrtSession2 : public IInspectable
{
    WRT_SLOT(get_IsCursorCaptureEnabled);
    virtual HRESULT STDMETHODCALLTYPE put_IsCursorCaptureEnabled(BOOLEAN value) = 0;
};

struct IWrtFramePool : public IInspectable
{
    WRT_SLOT(Recreate);
    virtual HRESULT STDMETHODCALLTYPE TryGetNextFrame(IWrtFrame** result) = 0;
    WRT_SLOT(add_FrameArrived);
    WRT_SLOT(remove_FrameArrived);
    virtual HRESULT STDMETHODCALLTYPE CreateCaptureSession(IInspectable* item, IWrtSession** result) = 0;
};

struct IWrtFramePoolStatics2 : public IInspectable
{
    virtual HRESULT STDMETHODCALLTYPE CreateFreeThreaded(IInspectable* device, INT32 pixelFormat, INT32 bufferCount,
                                                         WrtSizeInt32 size, IWrtFramePool** result) = 0;
};

struct IWrtClosable : public IInspectable
{
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};

struct IWrtDxgiInterfaceAccess : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid, void** object) = 0;
};
