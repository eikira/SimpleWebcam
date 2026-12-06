#include "vcam.h"
#include "../common/sw_log.h"
#include <new>

volatile LONG g_objectCount = 0;
static volatile LONG g_lockCount = 0;
static HMODULE g_module = nullptr;

// ---------------------------------------------------------------- Activator
Activator::Activator() : m_ref(1), m_source(nullptr)
{
    InterlockedIncrement(&g_objectCount);
}

Activator::~Activator()
{
    if (m_source) m_source->Release();
    InterlockedDecrement(&g_objectCount);
}

HRESULT Activator::Initialize()
{
    SW_RETURN_IF_FAILED(InitAttributes(4));
    SW_RETURN_IF_FAILED(SetUINT32(SW_MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES, 1));
    SW_RETURN_IF_FAILED(SetGUID(SW_MFT_TRANSFORM_CLSID_Attribute, CLSID_SimpleWebcamSource));
    return S_OK;
}

STDMETHODIMP Activator::QueryInterface(REFIID riid, void** ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (riid == IID_IUnknown || riid == __uuidof(IMFAttributes) || riid == __uuidof(IMFActivate))
    {
        *ppv = static_cast<IMFActivate*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

STDMETHODIMP Activator::ActivateObject(REFIID riid, void** ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (!m_source)
    {
        MediaSource* src = new (std::nothrow) MediaSource();
        if (!src) return E_OUTOFMEMORY;
        // The frame server sets attributes on the activator before activating;
        // pass them on to the source like VCamSample does.
        HRESULT hr = src->Initialize(static_cast<IMFAttributes*>(this));
        if (FAILED(hr))
        {
            SWLOG(L"Activator::ActivateObject source init failed 0x%08lX", (unsigned long)hr);
            src->Release();
            return hr;
        }
        m_source = src;
    }
    HRESULT hr = m_source->QueryInterface(riid, ppv);
    SWLOG(L"Activator::ActivateObject -> 0x%08lX", (unsigned long)hr);
    return hr;
}

STDMETHODIMP Activator::ShutdownObject()
{
    SWLOG(L"Activator::ShutdownObject");
    return S_OK;
}

STDMETHODIMP Activator::DetachObject()
{
    SWLOG(L"Activator::DetachObject");
    if (m_source)
    {
        m_source->Release();
        m_source = nullptr;
    }
    return S_OK;
}

// ---------------------------------------------------------------- class factory
class ClassFactory final : public IClassFactory
{
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory)
        {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }   // static instance
    STDMETHODIMP_(ULONG) Release() override { return 1; }

    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override
    {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        Activator* a = new (std::nothrow) Activator();
        if (!a) return E_OUTOFMEMORY;
        HRESULT hr = a->Initialize();
        if (SUCCEEDED(hr)) hr = a->QueryInterface(riid, ppv);
        a->Release();
        SWLOG(L"ClassFactory::CreateInstance -> 0x%08lX", (unsigned long)hr);
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override
    {
        if (lock) InterlockedIncrement(&g_lockCount);
        else InterlockedDecrement(&g_lockCount);
        return S_OK;
    }
};

static ClassFactory g_factory;

// ---------------------------------------------------------------- exports
extern "C" BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_module = module;
        DisableThreadLibraryCalls(module);
        SWLOG(L"DLL loaded: %ls", GetCommandLineW());
    }
    return TRUE;
}

extern "C" HRESULT __stdcall DllCanUnloadNow()
{
    return (g_objectCount == 0 && g_lockCount == 0) ? S_OK : S_FALSE;
}

extern "C" HRESULT __stdcall DllGetClassObject(REFCLSID clsid, REFIID riid, void** ppv)
{
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (clsid != CLSID_SimpleWebcamSource) return CLASS_E_CLASSNOTAVAILABLE;
    return g_factory.QueryInterface(riid, ppv);
}

// Registration must go to HKLM: the Frame Server service loads the DLL.
extern "C" HRESULT __stdcall DllRegisterServer()
{
    wchar_t path[MAX_PATH];
    if (!GetModuleFileNameW(g_module, path, MAX_PATH)) return HRESULT_FROM_WIN32(GetLastError());

    HKEY key = nullptr;
    LONG r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"Software\\Classes\\CLSID\\" SW_CLSID_STRING L"\\InprocServer32", 0,
                             nullptr, 0, KEY_WRITE, nullptr, &key, nullptr);
    if (r != ERROR_SUCCESS) return HRESULT_FROM_WIN32(r);
    r = RegSetValueExW(key, nullptr, 0, REG_SZ, (const BYTE*)path, (DWORD)((wcslen(path) + 1) * sizeof(wchar_t)));
    if (r == ERROR_SUCCESS)
    {
        const wchar_t model[] = L"Both";
        r = RegSetValueExW(key, L"ThreadingModel", 0, REG_SZ, (const BYTE*)model, sizeof(model));
    }
    RegCloseKey(key);

    HKEY cls = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\Classes\\CLSID\\" SW_CLSID_STRING, 0, KEY_WRITE, &cls) == ERROR_SUCCESS)
    {
        const wchar_t name[] = L"SimpleWebcam Virtual Camera Source";
        RegSetValueExW(cls, nullptr, 0, REG_SZ, (const BYTE*)name, sizeof(name));
        RegCloseKey(cls);
    }
    SWLOG(L"DllRegisterServer %ls -> %ld", path, r);
    return HRESULT_FROM_WIN32(r);
}

extern "C" HRESULT __stdcall DllUnregisterServer()
{
    LONG r = RegDeleteTreeW(HKEY_LOCAL_MACHINE, L"Software\\Classes\\CLSID\\" SW_CLSID_STRING);
    if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    SWLOG(L"DllUnregisterServer -> %ld", r);
    return HRESULT_FROM_WIN32(r);
}
