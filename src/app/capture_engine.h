// Background thread: physical webcam -> shared memory -> "SimpleWebcam".
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "webcam.h"
#include "overlay.h"

class CaptureEngine
{
public:
    enum class State { Stopped, Opening, Running, CameraError };

    struct Status
    {
        State state = State::Stopped;
        double cameraFps = 0;   // frames per second from the physical camera
        double outputFps = 0;   // frames per second the virtual camera handed to apps
        bool appConnected = false;
        HRESULT error = S_OK;
        CameraMode mode, autoMode;
        PipelinePath path = PipelinePath::None;
        UINT32 outWidth = 0, outHeight = 0;
        std::vector<CameraMode> modes;
        UINT modesGeneration = 0; // changes whenever modes was refilled
    };

    ~CaptureEngine() { Stop(); }

    // notifyWnd gets notifyMsg (posted) when the mode list changes.
    void Start(const std::wstring& symlink, const CameraMode& want, UINT32 outW, UINT32 outH, HWND notifyWnd, UINT notifyMsg,
               Overlay* overlay);
    void Stop();
    Status GetStatus();

private:
    static DWORD WINAPI ThreadProc(void* p);
    void Run();
    void SetState(State s, HRESULT err = S_OK);

    HANDLE m_thread = nullptr;
    volatile LONG m_stop = 0;
    std::wstring m_symlink;
    CameraMode m_want;
    UINT32 m_outW = 1280, m_outH = 720;
    Overlay* m_overlay = nullptr;
    HWND m_notifyWnd = nullptr;
    UINT m_notifyMsg = 0;

    SRWLOCK m_lock = SRWLOCK_INIT;
    Status m_status;
};
