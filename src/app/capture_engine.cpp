#include "capture_engine.h"
#include "../common/sw_producer.h"
#include "../common/sw_log.h"

#define APPLOG(fmt, ...) swlog::Write(L"app", fmt, ##__VA_ARGS__)

void CaptureEngine::Start(const std::wstring& symlink, const CameraMode& want, UINT32 outW, UINT32 outH, HWND notifyWnd,
                          UINT notifyMsg, Overlay* overlay)
{
    Stop();
    m_symlink = symlink;
    m_want = want;
    m_outW = outW;
    m_outH = outH;
    m_overlay = overlay;
    m_notifyWnd = notifyWnd;
    m_notifyMsg = notifyMsg;
    m_stop = 0;
    AcquireSRWLockExclusive(&m_lock);
    UINT gen = m_status.modesGeneration;
    m_status = Status();
    m_status.modesGeneration = gen;
    m_status.state = State::Opening;
    ReleaseSRWLockExclusive(&m_lock);
    m_thread = CreateThread(nullptr, 0, ThreadProc, this, 0, nullptr);
}

void CaptureEngine::Stop()
{
    if (!m_thread) return;
    InterlockedExchange(&m_stop, 1);
    // ReadSample returns at the next camera frame (~33 ms); a hung driver
    // must not freeze the UI forever.
    if (WaitForSingleObject(m_thread, 5000) != WAIT_OBJECT_0)
        APPLOG(L"Capture thread did not stop within 5 s");
    CloseHandle(m_thread);
    m_thread = nullptr;
    SetState(State::Stopped);
}

CaptureEngine::Status CaptureEngine::GetStatus()
{
    AcquireSRWLockShared(&m_lock);
    Status s = m_status;
    ReleaseSRWLockShared(&m_lock);
    return s;
}

void CaptureEngine::SetState(State st, HRESULT err)
{
    AcquireSRWLockExclusive(&m_lock);
    m_status.state = st;
    m_status.error = err;
    if (st != State::Running) { m_status.cameraFps = 0; }
    ReleaseSRWLockExclusive(&m_lock);
}

DWORD WINAPI CaptureEngine::ThreadProc(void* p)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ((CaptureEngine*)p)->Run();
    CoUninitialize();
    return 0;
}

void CaptureEngine::Run()
{
    WebcamCapture cap;
    SwProducer producer;
    ULONGLONG frameId = 0, camFrames = 0, lastCamFrames = 0;
    ULONGLONG lastStatus = GetTickCount64(), lastOpenTry = 0;
    LONG lastConsumed = 0;
    bool firstOpen = true;
    std::vector<uint8_t> scratch;

    while (!m_stop)
    {
        if (!cap.IsOpen())
        {
            ULONGLONG now = GetTickCount64();
            if (!firstOpen && now - lastOpenTry < 2000) { Sleep(50); continue; }
            firstOpen = false;
            lastOpenTry = now;
            HRESULT hr = cap.Open(m_symlink, m_want.width ? &m_want : nullptr, m_outW, m_outH);
            if (FAILED(hr))
            {
                SetState(State::CameraError, hr);
                continue;
            }
            AcquireSRWLockExclusive(&m_lock);
            m_status.mode = cap.Mode();
            m_status.autoMode = cap.AutoMode();
            m_status.modes = cap.Modes();
            m_status.path = cap.Path();
            m_status.outWidth = m_outW;
            m_status.outHeight = m_outH;
            m_status.modesGeneration++;
            m_status.state = State::Running;
            m_status.error = S_OK;
            ReleaseSRWLockExclusive(&m_lock);
            if (m_notifyWnd) PostMessageW(m_notifyWnd, m_notifyMsg, 0, 0);
            lastStatus = GetTickCount64();
            lastCamFrames = camFrames;
        }

        producer.TryConnect();
        // Without shared memory yet, frames still have to be pulled from the camera.
        uint8_t* slot = producer.BeginFrame();
        if (!slot)
        {
            scratch.resize((size_t)m_outW * m_outH * 3 / 2);
            slot = scratch.data();
        }
        HRESULT hr = cap.ReadFrame(slot);
        if (hr == S_OK)
        {
            ++camFrames;
            if (m_overlay) m_overlay->Composite(slot, m_outW, m_outH);
        }
        if (slot != scratch.data())
        {
            if (hr == S_OK) producer.EndFrame(++frameId, m_outW, m_outH);
            else producer.AbortFrame();
        }
        if (FAILED(hr))
        {
            APPLOG(L"ReadFrame failed 0x%08lX, reopening", (unsigned long)hr);
            cap.Close();
            SetState(State::CameraError, hr);
            lastOpenTry = GetTickCount64();
            continue;
        }

        ULONGLONG now = GetTickCount64();
        if (now - lastStatus >= 1000)
        {
            double secs = (now - lastStatus) / 1000.0;
            LONG consumed = producer.Connected() ? producer.ConsumerCount() : 0;
            double outFps = (consumed - lastConsumed) / secs;
            if (outFps < 0) outFps = 0;
            AcquireSRWLockExclusive(&m_lock);
            m_status.cameraFps = (camFrames - lastCamFrames) / secs;
            m_status.outputFps = outFps;
            m_status.appConnected = outFps > 0.5;
            ReleaseSRWLockExclusive(&m_lock);
            lastConsumed = consumed;
            lastCamFrames = camFrames;
            lastStatus = now;
        }
    }
    cap.Close();
}
