// Declarations missing from MinGW-w64 headers (present in the Windows SDK).
// Layouts and GUIDs taken from Microsoft's Win32 metadata (windows-rs).
#pragma once

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>

#if defined(_MSC_VER)
#include <mfvirtualcamera.h>
#define SW_HAVE_SDK_MF 1
#endif

#ifndef SW_HAVE_SDK_MF

// ---------------------------------------------------------------- enums
typedef enum MFSampleAllocatorUsage
{
    MFSampleAllocatorUsage_UsesProvidedAllocator = 0,
    MFSampleAllocatorUsage_UsesCustomAllocator = 1,
    MFSampleAllocatorUsage_DoesNotAllocate = 2
} MFSampleAllocatorUsage;

typedef enum MFFrameSourceTypes
{
    MFFrameSourceTypes_Color = 0x0001,
    MFFrameSourceTypes_Infrared = 0x0002,
    MFFrameSourceTypes_Depth = 0x0004,
    MFFrameSourceTypes_Image = 0x0008,
    MFFrameSourceTypes_Custom = 0x0080
} MFFrameSourceTypes;

typedef enum __MFVirtualCameraType
{
    MFVirtualCameraType_SoftwareCameraSource = 0
} MFVirtualCameraType;

typedef enum __MFVirtualCameraLifetime
{
    MFVirtualCameraLifetime_Session = 0,
    MFVirtualCameraLifetime_System = 1
} MFVirtualCameraLifetime;

typedef enum __MFVirtualCameraAccess
{
    MFVirtualCameraAccess_CurrentUser = 0,
    MFVirtualCameraAccess_AllUsers = 1
} MFVirtualCameraAccess;

// ---------------------------------------------------------------- interfaces
// IMFSampleAllocatorControl {DA62B958-3A38-4A97-BD27-149C640C0771}
MIDL_INTERFACE("DA62B958-3A38-4A97-BD27-149C640C0771")
IMFSampleAllocatorControl : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE SetDefaultAllocator(DWORD dwOutputStreamID, IUnknown* pAllocator) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetAllocatorUsage(DWORD dwOutputStreamID, DWORD* pdwInputStreamID, MFSampleAllocatorUsage* peUsage) = 0;
};
__CRT_UUID_DECL(IMFSampleAllocatorControl, 0xda62b958, 0x3a38, 0x4a97, 0xbd, 0x27, 0x14, 0x9c, 0x64, 0x0c, 0x07, 0x71)

// IMFMediaStream2 {C5BC37D6-75C7-46A1-A132-81B5F723C20F}
MIDL_INTERFACE("C5BC37D6-75C7-46A1-A132-81B5F723C20F")
IMFMediaStream2 : public IMFMediaStream
{
public:
    virtual HRESULT STDMETHODCALLTYPE SetStreamState(MF_STREAM_STATE value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetStreamState(MF_STREAM_STATE* value) = 0;
};
__CRT_UUID_DECL(IMFMediaStream2, 0xc5bc37d6, 0x75c7, 0x46a1, 0xa1, 0x32, 0x81, 0xb5, 0xf7, 0x23, 0xc2, 0x0f)

// IMFSensorProfile {22F765D1-8DAB-4107-846D-56BAF72215E7}
struct SENSORPROFILEID { GUID Type; UINT32 Index; UINT32 Unused; };
MIDL_INTERFACE("22F765D1-8DAB-4107-846D-56BAF72215E7")
IMFSensorProfile : public IUnknown
{
public:
    virtual HRESULT STDMETHODCALLTYPE GetProfileId(SENSORPROFILEID* pId) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddProfileFilter(UINT32 StreamId, LPCWSTR wzFilterSetString) = 0;
    virtual HRESULT STDMETHODCALLTYPE IsMediaTypeSupported(UINT32 StreamId, IMFMediaType* pMediaType, BOOL* pfSupported) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddBlockedControl(LPCWSTR wzBlockedControl) = 0;
};
__CRT_UUID_DECL(IMFSensorProfile, 0x22f765d1, 0x8dab, 0x4107, 0x84, 0x6d, 0x56, 0xba, 0xf7, 0x22, 0x15, 0xe7)

// IMFSensorProfileCollection {C95EA55B-0187-48BE-9353-8D2507662351}
MIDL_INTERFACE("C95EA55B-0187-48BE-9353-8D2507662351")
IMFSensorProfileCollection : public IUnknown
{
public:
    virtual DWORD STDMETHODCALLTYPE GetProfileCount() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProfile(DWORD Index, IMFSensorProfile** ppProfile) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddProfile(IMFSensorProfile* pProfile) = 0;
    virtual HRESULT STDMETHODCALLTYPE FindProfile(SENSORPROFILEID* ProfileId, IMFSensorProfile** ppProfile) = 0;
    virtual void STDMETHODCALLTYPE RemoveProfileByIndex(DWORD Index) = 0;
    virtual void STDMETHODCALLTYPE RemoveProfile(SENSORPROFILEID* ProfileId) = 0;
};
__CRT_UUID_DECL(IMFSensorProfileCollection, 0xc95ea55b, 0x0187, 0x48be, 0x93, 0x53, 0x8d, 0x25, 0x07, 0x66, 0x23, 0x51)

// IMFVirtualCamera {1C08A864-EF6C-4C75-AF59-5F2D68DA9563}
MIDL_INTERFACE("1C08A864-EF6C-4C75-AF59-5F2D68DA9563")
IMFVirtualCamera : public IMFAttributes
{
public:
    virtual HRESULT STDMETHODCALLTYPE AddDeviceSourceInfo(LPCWSTR DeviceSourceInfo) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddProperty(const void* pKey, ULONG Type, const BYTE* pbData, ULONG cbData) = 0;
    virtual HRESULT STDMETHODCALLTYPE AddRegistryEntry(LPCWSTR EntryName, LPCWSTR SubkeyPath, DWORD dwRegType, const BYTE* pbData, ULONG cbData) = 0;
    virtual HRESULT STDMETHODCALLTYPE Start(IMFAsyncCallback* pCallback) = 0;
    virtual HRESULT STDMETHODCALLTYPE Stop() = 0;
    virtual HRESULT STDMETHODCALLTYPE Remove() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMediaSource(IMFMediaSource** ppMediaSource) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCameraProperty(REFGUID propertySet, ULONG propertyId, ULONG propertyFlags, void* propertyPayload, ULONG propertyPayloadLength, void* data, ULONG dataLength, ULONG* dataWritten) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateSyncEvent(REFGUID kseventSet, ULONG kseventId, ULONG kseventFlags, HANDLE eventHandle, void** cameraSyncObject) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateSyncSemaphore(REFGUID kseventSet, ULONG kseventId, ULONG kseventFlags, HANDLE semaphoreHandle, LONG semaphoreAdjustment, void** cameraSyncObject) = 0;
    virtual HRESULT STDMETHODCALLTYPE Shutdown() = 0;
};
__CRT_UUID_DECL(IMFVirtualCamera, 0x1c08a864, 0xef6c, 0x4c75, 0xaf, 0x59, 0x5f, 0x2d, 0x68, 0xda, 0x95, 0x63)

#endif // !SW_HAVE_SDK_MF

// ---------------------------------------------------------------- GUIDs
// Defined with our own names so they never clash with SDK/MinGW symbols.
// {2939E7B8-A62E-4579-B674-D4073DFABBBA}
static const GUID SW_MF_DEVICESTREAM_STREAM_CATEGORY = { 0x2939e7b8, 0xa62e, 0x4579, { 0xb6, 0x74, 0xd4, 0x07, 0x3d, 0xfa, 0xbb, 0xba } };
// {11BD5120-D124-446B-88E6-17060257FFF9}
static const GUID SW_MF_DEVICESTREAM_STREAM_ID = { 0x11bd5120, 0xd124, 0x446b, { 0x88, 0xe6, 0x17, 0x06, 0x02, 0x57, 0xff, 0xf9 } };
// {1CB378E9-B279-41D4-AF97-34A243E68320}
static const GUID SW_MF_DEVICESTREAM_FRAMESERVER_SHARED = { 0x1cb378e9, 0xb279, 0x41d4, { 0xaf, 0x97, 0x34, 0xa2, 0x43, 0xe6, 0x83, 0x20 } };
// {17145FD1-1B2B-423C-8001-2B6833ED3588}
static const GUID SW_MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES = { 0x17145fd1, 0x1b2b, 0x423c, { 0x80, 0x01, 0x2b, 0x68, 0x33, 0xed, 0x35, 0x88 } };
// {F0273718-4A4D-4AC5-A15D-305EB5E90667}
static const GUID SW_MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES = { 0xf0273718, 0x4a4d, 0x4ac5, { 0xa1, 0x5d, 0x30, 0x5e, 0xb5, 0xe9, 0x06, 0x67 } };
// {6821C42B-65A4-4E82-99BC-9A88205ECD0C}
static const GUID SW_MFT_TRANSFORM_CLSID_Attribute = { 0x6821c42b, 0x65a4, 0x4e82, { 0x99, 0xbc, 0x9a, 0x88, 0x20, 0x5e, 0xcd, 0x0c } };
// {36EBDC44-B12C-441B-89F4-08B2F41A9CFC}
static const GUID SW_MF_DEVICEMFT_SENSORPROFILE_COLLECTION = { 0x36ebdc44, 0xb12c, 0x441b, { 0x89, 0xf4, 0x08, 0xb2, 0xf4, 0x1a, 0x9c, 0xfc } };
// {B4894D81-62B7-4EEC-8740-80658C4A9D3E}
static const GUID SW_KSCAMERAPROFILE_Legacy = { 0xb4894d81, 0x62b7, 0x4eec, { 0x87, 0x40, 0x80, 0x65, 0x8c, 0x4a, 0x9d, 0x3e } };
// {566E6113-8C35-48E7-B89F-D23FDC1219DC}
static const GUID SW_KSCAMERAPROFILE_HighFrameRate = { 0x566e6113, 0x8c35, 0x48e7, { 0xb8, 0x9f, 0xd2, 0x3f, 0xdc, 0x12, 0x19, 0xdc } };
// PINNAME_VIDEO_CAPTURE {FB6C4281-0353-11D1-905F-0000C0CC16BA}
static const GUID SW_PINNAME_VIDEO_CAPTURE = { 0xfb6c4281, 0x0353, 0x11d1, { 0x90, 0x5f, 0x00, 0x00, 0xc0, 0xcc, 0x16, 0xba } };
// IID_IKsControl {28F54685-06FD-11D2-B27A-00A0C9223196}
static const GUID SW_IID_IKsControl = { 0x28f54685, 0x06fd, 0x11d2, { 0xb2, 0x7a, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96 } };

// IKsControl, declared locally (MinGW only exposes it in some configurations).
// Methods return NTSTATUS (LONG) in the SDK; HRESULT has the same ABI.
struct SwIKsControl : public IUnknown
{
    virtual LONG STDMETHODCALLTYPE KsProperty(void* Property, ULONG PropertyLength, LPVOID PropertyData, ULONG DataLength, ULONG* BytesReturned) = 0;
    virtual LONG STDMETHODCALLTYPE KsMethod(void* Method, ULONG MethodLength, LPVOID MethodData, ULONG DataLength, ULONG* BytesReturned) = 0;
    virtual LONG STDMETHODCALLTYPE KsEvent(void* Event, ULONG EventLength, LPVOID EventData, ULONG DataLength, ULONG* BytesReturned) = 0;
};

// Function pointer types, resolved at runtime from mfsensorgroup.dll so the
// binaries load even where that DLL is missing (and we can report it).
typedef HRESULT (WINAPI* PFN_MFCreateVirtualCamera)(MFVirtualCameraType, MFVirtualCameraLifetime, MFVirtualCameraAccess,
                                                    LPCWSTR friendlyName, LPCWSTR sourceId, const GUID* categories,
                                                    ULONG categoryCount, IMFVirtualCamera** virtualCamera);
typedef HRESULT (WINAPI* PFN_MFIsVirtualCameraTypeSupported)(MFVirtualCameraType, BOOL*);
typedef HRESULT (WINAPI* PFN_MFCreateSensorProfile)(REFGUID ProfileType, UINT32 ProfileIndex, LPCWSTR Constraints, IMFSensorProfile** ppProfile);
typedef HRESULT (WINAPI* PFN_MFCreateSensorProfileCollection)(IMFSensorProfileCollection** ppSensorProfile);
