// Creates and starts the "SimpleWebcam" virtual camera (MFCreateVirtualCamera, Windows 11)
// and queries the state of the camera service.
#pragma once
#include <windows.h>
#include "mf_compat.h"
#include "sw_console.h"

#define SW_CLSID_STRING L"{8E3B5A1C-4F2D-4C6B-9A7E-53D1F0B2C9A4}"
#define SW_CAMERA_NAME  L"SimpleWebcam"
#define SW_SERVICE_NAME L"SimpleWebcamService"

// State of the camera service: 0 = not installed, 1 = stopped, 2 = running, 3 = starting/stopping.
inline int SwServiceState()
{
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return 0;
    int result = 0;
    SC_HANDLE svc = OpenServiceW(scm, SW_SERVICE_NAME, SERVICE_QUERY_STATUS);
    if (svc)
    {
        SERVICE_STATUS st = {};
        if (QueryServiceStatus(svc, &st))
            result = st.dwCurrentState == SERVICE_RUNNING ? 2 : st.dwCurrentState == SERVICE_STOPPED ? 1 : 3;
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
    return result;
}

class SwVirtualCamera
{
public:
    ~SwVirtualCamera() { Remove(); }

    // The camera service uses System lifetime + AllUsers (persistent, needs admin / LocalSystem).
    HRESULT Create(bool verbose, MFVirtualCameraLifetime lifetime = MFVirtualCameraLifetime_Session,
                   MFVirtualCameraAccess access = MFVirtualCameraAccess_CurrentUser)
    {
        HMODULE sg = LoadLibraryW(L"mfsensorgroup.dll");
        auto isSupported = sg ? (PFN_MFIsVirtualCameraTypeSupported)GetProcAddress(sg, "MFIsVirtualCameraTypeSupported") : nullptr;
        auto createVcam = sg ? (PFN_MFCreateVirtualCamera)GetProcAddress(sg, "MFCreateVirtualCamera") : nullptr;
        if (!createVcam)
        {
            Out(L"[!] MFCreateVirtualCamera not available. Windows 11 (build 22000+) is required.\n");
            return HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
        }
        BOOL supported = FALSE;
        if (verbose && isSupported && SUCCEEDED(isSupported(MFVirtualCameraType_SoftwareCameraSource, &supported)))
            Out(L"[%ls] Virtual cameras supported by this Windows: %ls\n", supported ? L"ok" : L"!", supported ? L"yes" : L"no");

        HRESULT hr = createVcam(MFVirtualCameraType_SoftwareCameraSource, lifetime,
                                access, SW_CAMERA_NAME, SW_CLSID_STRING, nullptr, 0, &m_vcam);
        if (FAILED(hr))
        {
            Out(L"[!] MFCreateVirtualCamera failed\n");
            PrintHr(L"error", hr);
            HintForHr(hr);
            return hr;
        }
        hr = m_vcam->Start(nullptr);
        if (FAILED(hr))
        {
            Out(L"[!] Starting the virtual camera failed\n");
            PrintHr(L"error", hr);
            HintForHr(hr);
            Remove();
            return hr;
        }
        return S_OK;
    }

    void Remove()
    {
        if (!m_vcam) return;
        HRESULT hr = m_vcam->Remove(); // not Shutdown(): VCamSample notes it breaks removal
        if (FAILED(hr)) PrintHr(L"Removing the virtual camera", hr);
        m_vcam->Release();
        m_vcam = nullptr;
    }

private:
    IMFVirtualCamera* m_vcam = nullptr;
};
