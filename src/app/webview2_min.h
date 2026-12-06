// Minimal WebView2 COM declarations (only what SimpleWebcam uses).
//
// The WebView2 SDK header (WebView2.h) is only distributed through NuGet, so
// these are hand-written. The vtable slot ORDER is what matters, it was taken
// from the SDK's interface definitions (Microsoft.Web.WebView2 1.0.29xx).
// Slots we never call are declared as parameterless placeholders.
#pragma once
#include <windows.h>
#include <objbase.h>

struct Wv2Color { BYTE A, R, G, B; };

struct IWv2WebView;
struct IWv2Controller;
struct IWv2Environment;

#define WV2_SLOT(n) virtual HRESULT STDMETHODCALLTYPE slot_##n() = 0

MIDL_INTERFACE("76eceacb-0462-4d94-ac83-423a6793775e")
IWv2WebView : public IUnknown
{
    WV2_SLOT(get_Settings);
    WV2_SLOT(get_Source);
    virtual HRESULT STDMETHODCALLTYPE Navigate(LPCWSTR uri) = 0;
    virtual HRESULT STDMETHODCALLTYPE NavigateToString(LPCWSTR html) = 0;
    WV2_SLOT(add_NavigationStarting);
    WV2_SLOT(remove_NavigationStarting);
    WV2_SLOT(add_ContentLoading);
    WV2_SLOT(remove_ContentLoading);
    WV2_SLOT(add_SourceChanged);
    WV2_SLOT(remove_SourceChanged);
    WV2_SLOT(add_HistoryChanged);
    WV2_SLOT(remove_HistoryChanged);
    WV2_SLOT(add_NavigationCompleted);
    WV2_SLOT(remove_NavigationCompleted);
    WV2_SLOT(add_FrameNavigationStarting);
    WV2_SLOT(remove_FrameNavigationStarting);
    WV2_SLOT(add_FrameNavigationCompleted);
    WV2_SLOT(remove_FrameNavigationCompleted);
    WV2_SLOT(add_ScriptDialogOpening);
    WV2_SLOT(remove_ScriptDialogOpening);
    WV2_SLOT(add_PermissionRequested);
    WV2_SLOT(remove_PermissionRequested);
    WV2_SLOT(add_ProcessFailed);
    WV2_SLOT(remove_ProcessFailed);
    WV2_SLOT(AddScriptToExecuteOnDocumentCreated);
    WV2_SLOT(RemoveScriptToExecuteOnDocumentCreated);
    WV2_SLOT(ExecuteScript);
    // format: 0 = PNG, 1 = JPEG
    virtual HRESULT STDMETHODCALLTYPE CapturePreview(int format, IStream* stream, IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE Reload() = 0;
    WV2_SLOT(PostWebMessageAsJson);
    WV2_SLOT(PostWebMessageAsString);
    WV2_SLOT(add_WebMessageReceived);
    WV2_SLOT(remove_WebMessageReceived);
    virtual HRESULT STDMETHODCALLTYPE CallDevToolsProtocolMethod(LPCWSTR method, LPCWSTR paramsJson, IUnknown* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_BrowserProcessId(UINT32* value) = 0;
    // ... more slots follow in the real interface; we never call them.
};

MIDL_INTERFACE("4d00c0d1-9434-4eb6-8078-8697a560334f")
IWv2Controller : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE get_IsVisible(BOOL*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsVisible(BOOL) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Bounds(RECT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_Bounds(RECT) = 0;
    WV2_SLOT(get_ZoomFactor);
    WV2_SLOT(put_ZoomFactor);
    WV2_SLOT(add_ZoomFactorChanged);
    WV2_SLOT(remove_ZoomFactorChanged);
    WV2_SLOT(SetBoundsAndZoomFactor);
    WV2_SLOT(MoveFocus);
    WV2_SLOT(add_MoveFocusRequested);
    WV2_SLOT(remove_MoveFocusRequested);
    WV2_SLOT(add_GotFocus);
    WV2_SLOT(remove_GotFocus);
    WV2_SLOT(add_LostFocus);
    WV2_SLOT(remove_LostFocus);
    WV2_SLOT(add_AcceleratorKeyPressed);
    WV2_SLOT(remove_AcceleratorKeyPressed);
    WV2_SLOT(get_ParentWindow);
    WV2_SLOT(put_ParentWindow);
    virtual HRESULT STDMETHODCALLTYPE NotifyParentWindowPositionChanged() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    virtual HRESULT STDMETHODCALLTYPE get_CoreWebView2(IWv2WebView** webview) = 0;
};

MIDL_INTERFACE("c979903e-d4ca-4228-92eb-47ee3fa96eab")
IWv2Controller2 : public IWv2Controller
{
    virtual HRESULT STDMETHODCALLTYPE get_DefaultBackgroundColor(Wv2Color*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_DefaultBackgroundColor(Wv2Color) = 0;
};

MIDL_INTERFACE("f9614724-5d2b-41dc-aef7-73d62b51543b")
IWv2Controller3 : public IWv2Controller2
{
    virtual HRESULT STDMETHODCALLTYPE get_RasterizationScale(double*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_RasterizationScale(double) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ShouldDetectMonitorScaleChanges(BOOL*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_ShouldDetectMonitorScaleChanges(BOOL) = 0;
    WV2_SLOT(add_RasterizationScaleChanged);
    WV2_SLOT(remove_RasterizationScaleChanged);
    virtual HRESULT STDMETHODCALLTYPE get_BoundsMode(int*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_BoundsMode(int) = 0;
};

MIDL_INTERFACE("b96d755e-0319-4e92-a296-23436f46a1fc")
IWv2Environment : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE CreateCoreWebView2Controller(HWND parent, IUnknown* handler) = 0;
    WV2_SLOT(CreateWebResourceResponse);
    WV2_SLOT(get_BrowserVersionString);
    WV2_SLOT(add_NewBrowserVersionAvailable);
    WV2_SLOT(remove_NewBrowserVersionAvailable);
};

MIDL_INTERFACE("41f3632b-5ef4-404f-ad82-2d606c5a9a21")
IWv2Environment2 : public IWv2Environment
{
    WV2_SLOT(CreateWebResourceRequest);
};

MIDL_INTERFACE("80a22ae3-be7c-4ce2-afe1-5a50056cdeeb")
IWv2Environment3 : public IWv2Environment2
{
    virtual HRESULT STDMETHODCALLTYPE CreateCoreWebView2CompositionController(HWND parent, IUnknown* handler) = 0;
    WV2_SLOT(CreateCoreWebView2PointerInfo);
};

// Visual hosting: the browser draws into a composition visual instead of a child window.
MIDL_INTERFACE("3df9b733-b9ae-4a15-86b4-eb9ee9826469")
IWv2CompositionController : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE get_RootVisualTarget(IUnknown** target) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_RootVisualTarget(IUnknown* target) = 0;
    // kind / virtualKeys use the WM_MOUSE* message values and MK_* flags
    virtual HRESULT STDMETHODCALLTYPE SendMouseInput(int kind, int virtualKeys, UINT mouseData, POINT point) = 0;
};

MIDL_INTERFACE("02fab84b-1428-4fb7-ad45-1b2e64736184")
IWv2CompControllerCompletedHandler : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, IWv2CompositionController* controller) = 0;
};

// ---- callback interfaces (we implement these) ----

MIDL_INTERFACE("4e8a3389-c9d8-4bd2-b6b5-124fee6cc14d")
IWv2EnvironmentCompletedHandler : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, IWv2Environment* env) = 0;
};

MIDL_INTERFACE("6c4819f3-c9b7-4260-8127-c9f5bde7f68c")
IWv2ControllerCompletedHandler : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, IWv2Controller* controller) = 0;
};

MIDL_INTERFACE("697e05e9-3d8f-45fa-96f4-8ffe1ededaf5")
IWv2CaptureCompletedHandler : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT result) = 0;
};

MIDL_INTERFACE("5c4889f0-5ef6-4c5a-952c-d8f1b92d0574")
IWv2DevToolsCompletedHandler : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, LPCWSTR resultJson) = 0;
};

typedef HRESULT(STDAPICALLTYPE* PFN_CreateCoreWebView2EnvironmentWithOptions)(PCWSTR browserDir, PCWSTR userDataDir,
                                                                              IUnknown* options,
                                                                              IWv2EnvironmentCompletedHandler* handler);

#ifdef __CRT_UUID_DECL  // MinGW needs the IIDs declared again for __uuidof()
__CRT_UUID_DECL(IWv2WebView, 0x76eceacb, 0x0462, 0x4d94, 0xac, 0x83, 0x42, 0x3a, 0x67, 0x93, 0x77, 0x5e)
__CRT_UUID_DECL(IWv2Controller, 0x4d00c0d1, 0x9434, 0x4eb6, 0x80, 0x78, 0x86, 0x97, 0xa5, 0x60, 0x33, 0x4f)
__CRT_UUID_DECL(IWv2Controller2, 0xc979903e, 0xd4ca, 0x4228, 0x92, 0xeb, 0x47, 0xee, 0x3f, 0xa9, 0x6e, 0xab)
__CRT_UUID_DECL(IWv2Controller3, 0xf9614724, 0x5d2b, 0x41dc, 0xae, 0xf7, 0x73, 0xd6, 0x2b, 0x51, 0x54, 0x3b)
__CRT_UUID_DECL(IWv2Environment, 0xb96d755e, 0x0319, 0x4e92, 0xa2, 0x96, 0x23, 0x43, 0x6f, 0x46, 0xa1, 0xfc)
__CRT_UUID_DECL(IWv2EnvironmentCompletedHandler, 0x4e8a3389, 0xc9d8, 0x4bd2, 0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d)
__CRT_UUID_DECL(IWv2ControllerCompletedHandler, 0x6c4819f3, 0xc9b7, 0x4260, 0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c)
__CRT_UUID_DECL(IWv2CaptureCompletedHandler, 0x697e05e9, 0x3d8f, 0x45fa, 0x96, 0xf4, 0x8f, 0xfe, 0x1e, 0xde, 0xda, 0xf5)
__CRT_UUID_DECL(IWv2DevToolsCompletedHandler, 0x5c4889f0, 0x5ef6, 0x4c5a, 0x95, 0x2c, 0xd8, 0xf1, 0xb9, 0x2d, 0x05, 0x74)
__CRT_UUID_DECL(IWv2Environment2, 0x41f3632b, 0x5ef4, 0x404f, 0xad, 0x82, 0x2d, 0x60, 0x6c, 0x5a, 0x9a, 0x21)
__CRT_UUID_DECL(IWv2Environment3, 0x80a22ae3, 0xbe7c, 0x4ce2, 0xaf, 0xe1, 0x5a, 0x50, 0x05, 0x6c, 0xde, 0xeb)
__CRT_UUID_DECL(IWv2CompositionController, 0x3df9b733, 0xb9ae, 0x4a15, 0x86, 0xb4, 0xeb, 0x9e, 0xe9, 0x82, 0x64, 0x69)
__CRT_UUID_DECL(IWv2CompControllerCompletedHandler, 0x02fab84b, 0x1428, 0x4fb7, 0xad, 0x45, 0x1b, 0x2e, 0x64, 0x73, 0x61, 0x84)
#endif
