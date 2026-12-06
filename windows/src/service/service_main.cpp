// SimpleWebcamService.exe - keeps the "SimpleWebcam" virtual camera registered
// for all users, whether or not the tray app is running.
//
// Runs as a Windows service (LocalSystem, automatic start). It creates the
// camera with MFVirtualCameraLifetime_System / AllUsers access, and recreates
// it when the output size in %ProgramData%\SimpleWebcam\config\output.cfg
// changes (the size of a virtual camera is fixed when it is created).
//
//   SimpleWebcamService.exe                 run as a service (started by Windows)
//   SimpleWebcamService.exe --console       run in the foreground (needs admin; for testing)
//   SimpleWebcamService.exe --remove-camera remove a leftover camera and exit (used by the uninstaller)
#include <windows.h>
#include <string>
#include <map>
#include <initguid.h>
#include <mfapi.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <string.h>
#include "../common/sw_console.h"
#include "../common/sw_log.h"
#include "../common/sw_vcam_host.h"
#include "../../include/sw_shared.h"

#define SVLOG(fmt, ...) swlog::Write(L"service", fmt, ##__VA_ARGS__)

static SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
static SERVICE_STATUS g_status = {};
static HANDLE g_stopEvent = nullptr;

static void SinkToLog(const wchar_t* text)
{
    std::wstring t(text);
    while (!t.empty() && (t.back() == L'\n' || t.back() == L'\r')) t.pop_back();
    if (!t.empty()) SVLOG(L"%ls", t.c_str());
}

static void ReportStatus(DWORD state, DWORD waitHint = 0)
{
    g_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_status.dwCurrentState = state;
    g_status.dwControlsAccepted = (state == SERVICE_START_PENDING) ? 0 : (SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN);
    g_status.dwWaitHint = waitHint;
    static DWORD check = 1;
    g_status.dwCheckPoint = (state == SERVICE_RUNNING || state == SERVICE_STOPPED) ? 0 : check++;
    if (g_statusHandle) SetServiceStatus(g_statusHandle, &g_status);
}

// Last write time + size of output.cfg; changes whenever the app saves a new output size.
static bool ConfigStamp(ULONGLONG* stamp)
{
    wchar_t path[MAX_PATH * 2];
    SwOutputConfigPath(path, MAX_PATH * 2);
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &d)) { *stamp = 0; return false; }
    *stamp = ((ULONGLONG)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime) ^ ((ULONGLONG)d.nFileSizeLow << 48);
    return true;
}

static HRESULT CreateCamera(SwVirtualCamera& cam)
{
    SwOutputConfig cfg = SwReadOutputConfig();
    SVLOG(L"Creating camera (output %ux%u @ %u/%u fps)", cfg.width, cfg.height, cfg.fpsNum, cfg.fpsDen);
    HRESULT hr = cam.Create(false, MFVirtualCameraLifetime_System, MFVirtualCameraAccess_AllUsers);
    SVLOG(L"Create camera -> 0x%08lX", (unsigned long)hr);
    return hr;
}

// A camera with System lifetime survives a crashed service; creating the same
// camera again and removing it clears such a leftover registration.
static void RemoveLeftover()
{
    SwVirtualCamera cam;
    HRESULT hr = cam.Create(false, MFVirtualCameraLifetime_System, MFVirtualCameraAccess_AllUsers);
    SVLOG(L"Leftover check: create -> 0x%08lX", (unsigned long)hr);
    cam.Remove();
}

// ---- the virtual microphone's name -------------------------------------------------
// VB-CABLE's microphone is called "CABLE Output". Windows itself lets the name of any
// audio device be changed (the Sound settings do it); that is all this does, the driver
// is untouched. It needs administrator rights, which this service has. Best effort: if
// it does not work the microphone simply keeps its original name.
struct IPolicyConfigSw : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, WAVEFORMATEX**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, WAVEFORMATEX*, WAVEFORMATEX*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, INT, const PROPERTYKEY*, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, INT, const PROPERTYKEY*, PROPVARIANT*) = 0;
};
static const IID kIidPolicyConfig = { 0xf8679f50, 0x850a, 0x41cf, { 0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8 } };
static const CLSID kClsidPolicyConfig = { 0x870af99c, 0x171d, 0x4f9e, { 0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9 } };

static void RenameCableEndpoints()
{
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) || !en) return;
    IPolicyConfigSw* pc = nullptr;
    static bool failedLogged = false;
    for (int flow = 0; flow < 2; ++flow) // 0 = playback (cable input), 1 = recording (cable output = the microphone)
    {
        IMMDeviceCollection* col = nullptr;
        if (FAILED(en->EnumAudioEndpoints(flow == 0 ? eRender : eCapture, DEVICE_STATE_ACTIVE, &col)) || !col) continue;
        UINT n = 0;
        col->GetCount(&n);
        for (UINT i = 0; i < n; ++i)
        {
            IMMDevice* d = nullptr;
            if (FAILED(col->Item(i, &d)) || !d) continue;
            IPropertyStore* ps = nullptr;
            std::wstring adapter, desc;
            if (SUCCEEDED(d->OpenPropertyStore(STGM_READ, &ps)) && ps)
            {
                PROPVARIANT v;
                PropVariantInit(&v);
                if (SUCCEEDED(ps->GetValue(PKEY_DeviceInterface_FriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal) adapter = v.pwszVal;
                PropVariantClear(&v);
                PropVariantInit(&v);
                if (SUCCEEDED(ps->GetValue(PKEY_Device_DeviceDesc, &v)) && v.vt == VT_LPWSTR && v.pwszVal) desc = v.pwszVal;
                PropVariantClear(&v);
                ps->Release();
            }
            std::wstring low = adapter;
            for (auto& c : low) c = (wchar_t)towlower(c);
            if (low.find(L"virtual cable") != std::wstring::npos)
            {
                const wchar_t* want = flow == 1 ? L"SimpleWebcam Microphone" : L"SimpleWebcam Microphone Feed";
                LPWSTR idChk = nullptr;
                std::wstring key;
                if (SUCCEEDED(d->GetId(&idChk)) && idChk) key = idChk;
                CoTaskMemFree(idChk);
                static std::map<std::wstring, int> tries; // never fight Windows: at most 3 attempts per device and run
                if (desc != want && tries[key] < 3)
                {
                    ++tries[key];
                    if (!pc) CoCreateInstance(kClsidPolicyConfig, nullptr, CLSCTX_ALL, kIidPolicyConfig, (void**)&pc);
                    LPWSTR id = nullptr;
                    HRESULT hr = E_FAIL;
                    if (pc && SUCCEEDED(d->GetId(&id)) && id)
                    {
                        PROPVARIANT pv;
                        PropVariantInit(&pv);
                        pv.vt = VT_LPWSTR;
                        pv.pwszVal = (LPWSTR)want;
                        hr = pc->SetPropertyValue(id, FALSE, &PKEY_Device_DeviceDesc, &pv);
                    }
                    CoTaskMemFree(id);
                    SVLOG(L"Rename %ls \"%ls\" -> \"%ls\": 0x%08lX", flow == 1 ? L"microphone" : L"playback device", desc.c_str(), want,
                          (unsigned long)hr);
                    if (FAILED(hr) && !failedLogged) failedLogged = true;
                }
            }
            d->Release();
        }
        col->Release();
    }
    if (pc) pc->Release();
    en->Release();
}

static void RunWorker()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_FULL);
    g_swOutSink = SinkToLog;
    SVLOG(L"Service started");

    RemoveLeftover();

    SwVirtualCamera cam;
    bool haveCamera = false;
    ULONGLONG stamp = 0;
    ConfigStamp(&stamp);
    ULONGLONG lastTry = 0, lastRename = 0, lastClean = 0;
    for (;;)
    {
        DWORD wait = WaitForSingleObject(g_stopEvent, 500);
        if (wait == WAIT_OBJECT_0) break;

        ULONGLONG now = GetTickCount64();
        if (lastClean == 0 || now - lastClean >= 6ull * 3600 * 1000)
        {
            lastClean = now ? now : 1;
            int n = swlog::Cleanup(swlog::LoadSettings().keepDays);
            if (n) SVLOG(L"Deleted %d old log files", n);
        }
        if (now - lastRename >= 10000)
        {
            lastRename = now;
            RenameCableEndpoints();
        }
        if (!haveCamera)
        {
            if (now - lastTry >= 5000 || lastTry == 0)
            {
                lastTry = now;
                ConfigStamp(&stamp);
                haveCamera = SUCCEEDED(CreateCamera(cam));
                if (!haveCamera)
                {
                    SVLOG(L"The camera could not be created; will retry in 5 s. Is SimpleWebcamSource.dll registered?");
                    cam.Remove();
                }
            }
            continue;
        }

        ULONGLONG s = 0;
        ConfigStamp(&s);
        if (s != stamp)
        {
            Sleep(300); // let the writer finish
            ConfigStamp(&stamp);
            SVLOG(L"output.cfg changed, recreating the camera");
            cam.Remove();
            Sleep(300);
            haveCamera = SUCCEEDED(CreateCamera(cam));
            lastTry = GetTickCount64();
            if (!haveCamera) cam.Remove();
        }
    }

    SVLOG(L"Service stopping, removing the camera");
    cam.Remove();
    MFShutdown();
    CoUninitialize();
}

static DWORD WINAPI ServiceCtrl(DWORD ctrl, DWORD, LPVOID, LPVOID)
{
    switch (ctrl)
    {
    case SERVICE_CONTROL_STOP:
    case SERVICE_CONTROL_SHUTDOWN:
        ReportStatus(SERVICE_STOP_PENDING, 10000);
        SetEvent(g_stopEvent);
        return NO_ERROR;
    case SERVICE_CONTROL_INTERROGATE:
        return NO_ERROR;
    }
    return ERROR_CALL_NOT_IMPLEMENTED;
}

static void WINAPI ServiceMain(DWORD, LPWSTR*)
{
    g_statusHandle = RegisterServiceCtrlHandlerExW(SW_SERVICE_NAME, ServiceCtrl, nullptr);
    if (!g_statusHandle) return;
    ReportStatus(SERVICE_START_PENDING, 5000);
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ReportStatus(SERVICE_RUNNING);
    RunWorker();
    ReportStatus(SERVICE_STOPPED);
}

int wmain(int argc, wchar_t** argv)
{
    if (argc > 1 && _wcsicmp(argv[1], L"--remove-camera") == 0)
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MFStartup(MF_VERSION, MFSTARTUP_FULL);
        g_swOutSink = SinkToLog;
        RemoveLeftover();
        MFShutdown();
        return 0;
    }
    if (argc > 1 && _wcsicmp(argv[1], L"--console") == 0)
    {
        g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        Out(L"SimpleWebcamService (console mode). Press Enter to stop.\n");
        HANDLE t = CreateThread(nullptr, 0, [](void*) -> DWORD { RunWorker(); return 0; }, nullptr, 0, nullptr);
        getchar();
        SetEvent(g_stopEvent);
        WaitForSingleObject(t, 15000);
        return 0;
    }
    static wchar_t name[] = SW_SERVICE_NAME;
    SERVICE_TABLE_ENTRYW table[] = { { name, ServiceMain }, { nullptr, nullptr } };
    if (!StartServiceCtrlDispatcherW(table))
    {
        Out(L"This program is a Windows service. Use --console to run it in the foreground (as administrator).\n");
        return 1;
    }
    return 0;
}
