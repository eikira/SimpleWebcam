// SimpleWebcam.exe - tray app: physical webcam -> "SimpleWebcam" virtual camera.
//
// Runs in the notification area. Clicking the tray icon opens a small control
// window (input device, device resolution, SimpleWebcam output, HTML overlay,
// start with Windows). Closing or minimizing the window hides it to the tray.
// The virtual camera itself belongs to SimpleWebcamService.exe and stays
// available when this app is closed; the app only feeds it frames.
//   --tray   start hidden (used by "Start with Windows")
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <commdlg.h>
#include <mfapi.h>
#include <string>
#include <vector>
#include "webcam.h"
#include "capture_engine.h"
#include "overlay.h"
#include "audio_engine.h"
#include "resource.h"
#include "../common/sw_console.h"
#include "../common/sw_vcam_host.h"
#include "../common/sw_log.h"
#include "settings_ui.h"
#include "../../include/sw_shared.h"

#define APPLOG(fmt, ...) swlog::Write(L"app", fmt, ##__VA_ARGS__)

static const wchar_t kClass[] = L"SimpleWebcamControlWindow";
static const wchar_t kRegKey[] = L"Software\\SimpleWebcam";
static const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

enum
{
    WM_APP_TRAY = WM_APP + 1,
    WM_APP_MODES,
    WM_APP_SHOW,
    ID_CAMERA = 100,
    ID_RESOLUTION,
    ID_AUTOSTART,
    ID_HIDE,
    ID_QUIT,     // = 104, the installer sends this to close the app
    ID_STATUS,
    ID_OUTPUT,
    ID_LINK,
    ID_OVERLAY_EDIT,
    ID_BROWSE,
    ID_OVERLAY_ON,
    ID_RELOAD,
    ID_INTERACT,
    ID_VERSION,
    ID_OUTPUT_LABEL,
    ID_MIC,
    ID_SL_MIC_OUT,
    ID_SL_MIC_MON,
    ID_SL_OV_OUT,
    ID_SL_OV_MON,
    ID_BT_MIC_OUT,
    ID_BT_MIC_MON,
    ID_BT_OV_OUT,
    ID_BT_OV_MON,
    ID_AUDIO_NOTE,
    ID_VB_LINK,
    ID_SETTINGS,
    ID_TRAY_OPEN = 200,
    ID_TRAY_QUIT,
    ID_TRAY_ABOUT,
    TIMER_STATUS = 1,
};

struct App
{
    HINSTANCE inst = nullptr;
    HWND wnd = nullptr, camera = nullptr, resolution = nullptr, output = nullptr, link = nullptr, status = nullptr,
         autostart = nullptr, tooltip = nullptr, ovEdit = nullptr, ovBrowse = nullptr, ovOn = nullptr, ovReload = nullptr, ovInteract = nullptr,
         version = nullptr, outLabel = nullptr, micCombo = nullptr, micLevel = nullptr, audioNote = nullptr,
         vbLink = nullptr;
    HWND sl[4] = {}, bt[4] = {}; // mic out, mic monitor, overlay out, overlay monitor
    HFONT font = nullptr, boldFont = nullptr, iconFont = nullptr;
    HICON iconBig = nullptr, iconSmall = nullptr;
    UINT dpi = 96;
    UINT taskbarCreated = 0;
    bool trayAdded = false, hintShown = false;

    std::vector<CameraInfo> cameras;
    std::wstring currentCamera;  // symbolic link
    std::vector<CameraMode> modes;    // as shown in the device resolution box
    std::vector<CameraMode> outModes; // as shown in the output box
    UINT shownModesGeneration = (UINT)-1;
    SwOutputConfig out;               // what the virtual camera was created with
    bool linked = true;               // output follows the device resolution
    ULONGLONG noteUntil = 0;
    std::wstring note;

    int serviceState = 2;             // see SwServiceState()
    Overlay overlay;
    AudioEngine audio;
    std::vector<AudioDevice> mics;
    bool lastCable = true;
    bool cableKnown = false;
    CaptureEngine engine;
    std::wstring lastTip;
} g;

static int S(int v) { return MulDiv(v, (int)g.dpi, 96); }

// ---------------------------------------------------------------- settings

static std::wstring RegGetStr(const wchar_t* key, const wchar_t* name)
{
    wchar_t buf[2048] = L"";
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS) return buf;
    return L"";
}

static void RegSetStr(const wchar_t* key, const wchar_t* name, const std::wstring& v)
{
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS)
    {
        RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(k);
    }
}

static void RegDel(const wchar_t* key, const wchar_t* name)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key, 0, KEY_WRITE, &k) == ERROR_SUCCESS)
    {
        RegDeleteValueW(k, name);
        RegCloseKey(k);
    }
}

static std::wstring ModeKey(const CameraMode& m)
{
    if (!m.width) return L"auto";
    wchar_t b[64];
    swprintf(b, 64, L"%ux%u@%.2f", m.width, m.height, m.Fps());
    return b;
}

static CameraMode ParseModeKey(const std::wstring& s)
{
    CameraMode m;
    double fps = 0;
    if (swscanf(s.c_str(), L"%ux%u@%lf", &m.width, &m.height, &fps) == 3 && fps > 0)
    {
        m.fpsNum = (UINT32)(fps * 1000 + 0.5);
        m.fpsDen = 1000;
    }
    else
        m = CameraMode();
    return m;
}

static CameraMode SavedModeFor(const std::wstring& symlink)
{
    return ParseModeKey(RegGetStr(L"Software\\SimpleWebcam\\Resolutions", symlink.c_str()));
}

static bool AutostartEnabled() { return !RegGetStr(kRunKey, L"SimpleWebcam").empty(); }

static void SetAutostart(bool on)
{
    if (on)
    {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        RegSetStr(kRunKey, L"SimpleWebcam", L"\"" + std::wstring(exe) + L"\" --tray");
    }
    else
        RegDel(kRunKey, L"SimpleWebcam");
}

// ---------------------------------------------------------------- formatting

static std::wstring FormatFps(double fps)
{
    wchar_t b[32];
    if (fps - (int)fps < 0.01) swprintf(b, 32, L"%d", (int)fps);
    else swprintf(b, 32, L"%.2f", fps);
    return b;
}

static std::wstring FormatMode(const CameraMode& m)
{
    wchar_t b[96];
    swprintf(b, 96, L"%u × %u, %ls fps", m.width, m.height, FormatFps(m.Fps()).c_str());
    return b;
}

static std::wstring FormatDeviceMode(const CameraMode& m)
{
    return FormatMode(m) + L"  \u00B7  " + SubtypeName(m.subtype);
}

static SwOutputConfig CfgFromMode(const CameraMode& m)
{
    SwOutputConfig c;
    c.width = m.width & ~1u;
    c.height = m.height & ~1u;
    c.fpsNum = m.fpsNum;
    c.fpsDen = m.fpsDen ? m.fpsDen : 1;
    // keep the virtual camera within the shared memory limits
    while ((uint64_t)c.width * c.height > SW_MAX_PIXELS || c.width > SW_MAX_WIDTH)
    {
        c.width = (c.width / 2) & ~1u;
        c.height = (c.height / 2) & ~1u;
    }
    if (!SwOutputConfigValid(c)) c = SwOutputConfig();
    return c;
}

static CameraMode ModeFromCfg(const SwOutputConfig& c)
{
    CameraMode m;
    m.width = c.width;
    m.height = c.height;
    m.fpsNum = c.fpsNum;
    m.fpsDen = c.fpsDen;
    return m;
}

static bool SameCfg(const SwOutputConfig& a, const SwOutputConfig& b)
{
    return a.width == b.width && a.height == b.height && (uint64_t)a.fpsNum * b.fpsDen == (uint64_t)b.fpsNum * a.fpsDen;
}

// ---------------------------------------------------------------- tray

static void UpdateTray(const std::wstring& tip, bool add = false)
{
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = g.wnd;
    nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = g.iconSmall;
    lstrcpynW(nid.szTip, tip.c_str(), ARRAYSIZE(nid.szTip));
    if (add || !g.trayAdded)
    {
        g.trayAdded = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
    }
    else
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    g.lastTip = tip;
}

static void TrayBalloon(const wchar_t* title, const wchar_t* text)
{
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = g.wnd;
    nid.uID = 1;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_NONE | NIIF_RESPECT_QUIET_TIME;
    lstrcpynW(nid.szInfoTitle, title, ARRAYSIZE(nid.szInfoTitle));
    lstrcpynW(nid.szInfo, text, ARRAYSIZE(nid.szInfo));
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void RemoveTray()
{
    if (!g.trayAdded) return;
    NOTIFYICONDATAW nid = { sizeof(nid) };
    nid.hWnd = g.wnd;
    nid.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g.trayAdded = false;
}

static void ShowControls()
{
    ShowWindow(g.wnd, IsIconic(g.wnd) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(g.wnd);
}

static void HideToTray()
{
    ShowWindow(g.wnd, SW_HIDE);
    if (!g.hintShown && RegGetStr(kRegKey, L"TrayHintShown").empty())
    {
        TrayBalloon(L"SimpleWebcam is still running",
                    L"The virtual camera stays available. Click the tray icon to open the controls.");
        RegSetStr(kRegKey, L"TrayHintShown", L"1");
    }
    g.hintShown = true;
}

// ---------------------------------------------------------------- input / output

static void StartCapture()
{
    if (g.currentCamera.empty()) { g.engine.Stop(); return; }
    CameraMode want = SavedModeFor(g.currentCamera);
    APPLOG(L"Starting capture (%ls) -> output %ux%u", ModeKey(want).c_str(), g.out.width, g.out.height);
    g.engine.Start(g.currentCamera, want, g.out.width, g.out.height, g.wnd, WM_APP_MODES, &g.overlay);
}

// --- overlay settings ---

static std::wstring OverlayText()
{
    wchar_t buf[2048] = L"";
    GetWindowTextW(g.ovEdit, buf, 2048);
    return buf;
}

static void ApplyOverlay()
{
    bool on = Button_GetCheck(g.ovOn) == BST_CHECKED;
    std::wstring text = OverlayText();
    RegSetStr(kRegKey, L"OverlaySource", text);
    RegSetStr(kRegKey, L"OverlayEnabled", on ? L"1" : L"0");
    g.overlay.Configure(text, on, g.out.width, g.out.height);
}

// Tells the camera service about a new output size/frame rate (it recreates the
// virtual camera; the size is fixed when Windows activates it) and restarts the
// capture for that size. Returns false when nothing had to change.
static bool ApplyOutput(const SwOutputConfig& cfg, bool force = false)
{
    if (!force && SameCfg(cfg, g.out)) return false;
    APPLOG(L"Output -> %ux%u @ %u/%u", cfg.width, cfg.height, cfg.fpsNum, cfg.fpsDen);
    g.engine.Stop();
    g.out = cfg;
    RegSetStr(kRegKey, L"LastOutput", ModeKey(ModeFromCfg(cfg)));
    // Only touch the file when the camera would really change: the service recreates the camera on every write.
    bool changed = !SameCfg(SwReadOutputConfig(), cfg);
    if (changed && !SwWriteOutputConfig(cfg))
    {
        APPLOG(L"Could not write output.cfg (error %lu)", GetLastError());
        g.note = L"Could not save the output setting (reinstall SimpleWebcam).";
        g.noteUntil = GetTickCount64() + 15000;
    }
    else if (changed && !force)
    {
        g.note = L"Output changed. Apps that were showing SimpleWebcam may need to select it again.";
        g.noteUntil = GetTickCount64() + 10000;
    }
    ApplyOverlay(); // the overlay renders at the output's aspect ratio
    StartCapture();
    return true;
}

static SwOutputConfig DesiredOutput()
{
    CaptureEngine::Status st = g.engine.GetStatus();
    if (g.linked)
    {
        if (st.mode.width) return CfgFromMode(st.mode);
        return g.out;
    }
    CameraMode m = ParseModeKey(RegGetStr(kRegKey, L"Output"));
    return m.width ? CfgFromMode(m) : g.out;
}

static void FillOutputList()
{
    g.outModes = g.modes;
    CameraMode cur = ModeFromCfg(g.out);
    int sel = -1;
    for (size_t i = 0; i < g.outModes.size(); ++i)
        if (g.outModes[i].SameSizeAndRate(cur)) sel = (int)i;
    if (sel < 0) { g.outModes.push_back(cur); sel = (int)g.outModes.size() - 1; }
    SendMessageW(g.output, CB_RESETCONTENT, 0, 0);
    for (auto& m : g.outModes) SendMessageW(g.output, CB_ADDSTRING, 0, (LPARAM)FormatMode(m).c_str());
    SendMessageW(g.output, CB_SETCURSEL, sel, 0);
    EnableWindow(g.output, !g.linked);
}

static void FillCameraList()
{
    std::vector<CameraInfo> cams;
    EnumerateCameras(cams);
    // Keep the current camera in the list even if it is unplugged right now.
    bool found = false;
    for (auto& c : cams) if (c.symlink == g.currentCamera) found = true;
    if (!found && !g.currentCamera.empty())
    {
        std::wstring name = L"(not connected)";
        for (auto& c : g.cameras) if (c.symlink == g.currentCamera) name = c.name + L" (not connected)";
        cams.push_back({ name, g.currentCamera });
    }
    g.cameras = cams;
    SendMessageW(g.camera, CB_RESETCONTENT, 0, 0);
    int sel = -1;
    for (size_t i = 0; i < cams.size(); ++i)
    {
        SendMessageW(g.camera, CB_ADDSTRING, 0, (LPARAM)cams[i].name.c_str());
        if (cams[i].symlink == g.currentCamera) sel = (int)i;
    }
    if (cams.empty()) SendMessageW(g.camera, CB_ADDSTRING, 0, (LPARAM)L"No input device found");
    SendMessageW(g.camera, CB_SETCURSEL, sel >= 0 ? sel : 0, 0);
    EnableWindow(g.camera, !cams.empty());
}

static void FillResolutionList()
{
    CaptureEngine::Status st = g.engine.GetStatus();
    g.shownModesGeneration = st.modesGeneration;
    g.modes = st.modes;
    SendMessageW(g.resolution, CB_RESETCONTENT, 0, 0);
    int sel = -1;
    for (size_t i = 0; i < g.modes.size(); ++i)
    {
        SendMessageW(g.resolution, CB_ADDSTRING, 0, (LPARAM)FormatDeviceMode(g.modes[i]).c_str());
        if (g.modes[i].SameSizeAndRate(st.mode)) sel = (int)i;
    }
    SendMessageW(g.resolution, CB_SETCURSEL, sel, 0);
    EnableWindow(g.resolution, !g.modes.empty());
    FillOutputList();
}

// Called when the device's actual mode is known: make the output follow it.
static void SyncOutput()
{
    if (!g.linked) return;
    SwOutputConfig want = DesiredOutput();
    if (!SameCfg(want, g.out))
    {
        ApplyOutput(want);
        FillOutputList();
    }
}

static void OnCameraChosen()
{
    int i = (int)SendMessageW(g.camera, CB_GETCURSEL, 0, 0);
    if (i < 0 || i >= (int)g.cameras.size()) return;
    if (g.cameras[i].symlink == g.currentCamera) return;
    g.currentCamera = g.cameras[i].symlink;
    RegSetStr(kRegKey, L"LastCamera", g.currentCamera);
    SendMessageW(g.resolution, CB_RESETCONTENT, 0, 0);
    EnableWindow(g.resolution, FALSE);
    StartCapture(); // the mode list arrives with WM_APP_MODES, then SyncOutput()
}

static void OnResolutionChosen()
{
    int i = (int)SendMessageW(g.resolution, CB_GETCURSEL, 0, 0);
    if (i < 0 || i >= (int)g.modes.size()) return;
    CameraMode want = g.modes[i];
    RegSetStr(L"Software\\SimpleWebcam\\Resolutions", g.currentCamera.c_str(), ModeKey(want));
    if (!(g.linked && ApplyOutput(CfgFromMode(want)))) StartCapture();
    FillOutputList();
}

static void OnOutputChosen()
{
    int i = (int)SendMessageW(g.output, CB_GETCURSEL, 0, 0);
    if (i < 0 || i >= (int)g.outModes.size()) return;
    RegSetStr(kRegKey, L"Output", ModeKey(g.outModes[i]));
    ApplyOutput(CfgFromMode(g.outModes[i]));
}

static void OnLinkToggled()
{
    g.linked = Button_GetCheck(g.link) == BST_CHECKED;
    RegSetStr(kRegKey, L"OutputLinked", g.linked ? L"1" : L"0");
    if (!g.linked) RegSetStr(kRegKey, L"Output", ModeKey(ModeFromCfg(g.out)));
    EnableWindow(g.output, !g.linked);
    SetWindowTextW(g.outLabel, g.linked ? L"SimpleWebcam Output  (follows device)" : L"SimpleWebcam Output");
    SyncOutput();
}

// ---------------------------------------------------------------- status

static std::wstring PathName(PipelinePath p)
{
    switch (p)
    {
    case PipelinePath::Gpu: return L"GPU";
    case PipelinePath::Cpu: return L"CPU";
    case PipelinePath::Manual: return L"CPU scaler";
    default: return L"";
    }
}

static void UpdateAudioUi();

static void UpdateStatus()
{
    std::wstring text, tip;
    g.serviceState = SwServiceState();
    if (g.serviceState != 2)
    {
        text = g.serviceState == 0
                   ? L"The SimpleWebcam camera service is not installed.\nPlease reinstall SimpleWebcam."
                   : L"The SimpleWebcam camera service is not running.\nStart \"SimpleWebcam Camera Service\" in Windows Services\nor reinstall SimpleWebcam.";
        tip = L"SimpleWebcam - camera service not running";
    }
    else
    {
        CaptureEngine::Status st = g.engine.GetStatus();
        if (st.modesGeneration != g.shownModesGeneration && st.state == CaptureEngine::State::Running)
        {
            FillResolutionList();
            SyncOutput();
        }
        wchar_t b[320];
        switch (st.state)
        {
        case CaptureEngine::State::Stopped:
            text = g.cameras.empty() ? L"No input device found. Connect one and open the list again." : L"Choose an input device.";
            tip = L"SimpleWebcam - no input device";
            break;
        case CaptureEngine::State::Opening:
            text = L"Opening input device\u2026";
            tip = L"SimpleWebcam";
            break;
        case CaptureEngine::State::CameraError:
            swprintf(b, 320, L"Input device not available (0x%08lX).\nIt may be unplugged or used by another app. Retrying\u2026",
                     (unsigned long)st.error);
            text = b;
            tip = L"SimpleWebcam - input device not available";
            break;
        case CaptureEngine::State::Running:
        {
            std::wstring line2 = L"Device " + FormatFps(st.cameraFps + 0.5 > 0 ? (double)(int)(st.cameraFps + 0.5) : 0) +
                                 L" fps  \u2192  output " + std::to_wstring(g.out.width) + L" \u00D7 " +
                                 std::to_wstring(g.out.height) + L"  (" + PathName(st.path) + L")";
            if (st.appConnected)
            {
                swprintf(b, 320, L"\u25CF  Live:\nAn app is using \"SimpleWebcam\" (%.0f fps)", st.outputFps);
                tip = L"SimpleWebcam - live";
            }
            else
            {
                swprintf(b, 320, L"Ready: pick \"SimpleWebcam\" in your video app");
                tip = L"SimpleWebcam - ready";
            }
            text = std::wstring(b) + L"\n" + line2;
            break;
        }
        }
        Overlay::Status os = g.overlay.GetStatus();
        {
            static bool shown = false;
            if (os.interactive != shown)
            {
                shown = os.interactive;
                SetWindowTextW(g.ovInteract, shown ? L"Done" : L"Interact");
            }
        }
        if (os.state == Overlay::State::Error) text += L"\nOverlay: " + os.message;
        else if (os.state == Overlay::State::Starting) text += L"\nOverlay: starting\u2026";
        else if (os.state == Overlay::State::Running)
        {
            wchar_t o[96];
            swprintf(o, 96, os.interactive ? L"\nOverlay: on (%.0f fps%ls) - interaction window open" : L"\nOverlay: on (%.0f fps%ls)", os.fps,
                     os.gpu ? L", GPU" : L"");
            text += o;
        }
    }
    if (g.noteUntil && GetTickCount64() < g.noteUntil) text = g.note;
    {
        static ULONGLONG lastClean = 0; // delete old log files at start and every few hours
        ULONGLONG t = GetTickCount64();
        if (lastClean == 0 || t - lastClean > 6ull * 3600 * 1000)
        {
            lastClean = t ? t : 1;
            swlog::Cleanup(swlog::LoadSettings().keepDays);
        }
    }
    wchar_t old[512] = L"";
    GetWindowTextW(g.status, old, 512);
    if (text != old) SetWindowTextW(g.status, text.c_str());
    if (tip != g.lastTip) UpdateTray(tip);
    UpdateAudioUi();
}

// ---------------------------------------------------------------- window

static HWND AddControl(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, HFONT font)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), g.wnd, (HMENU)(INT_PTR)id,
                             g.inst, nullptr);
    SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    return c;
}

// ---------------------------------------------------------------- audio controls

static const wchar_t* kAudioNames[4] = { L"MicOut", L"MicMon", L"OvOut", L"OvMon" };

static std::atomic<bool>& MuteFlag(int i)
{
    AudioMix& m = g.audio.mix;
    return i == 0 ? m.micOutMute : i == 1 ? m.micMonMute : i == 2 ? m.ovOutMute : m.ovMonMute;
}
static std::atomic<float>& GainRef(int i)
{
    AudioMix& m = g.audio.mix;
    return i == 0 ? m.micOut : i == 1 ? m.micMon : i == 2 ? m.ovOut : m.ovMon;
}

static void SaveAudioSetting(int i)
{
    wchar_t name[32], val[16];
    swprintf(name, 32, L"Audio%lsLevel", kAudioNames[i]);
    swprintf(val, 16, L"%d", (int)(GainRef(i).load() * 100.f + 0.5f));
    RegSetStr(kRegKey, name, val);
    swprintf(name, 32, L"Audio%lsMute", kAudioNames[i]);
    RegSetStr(kRegKey, name, MuteFlag(i).load() ? L"1" : L"0");
}

static void SaveDuckSettings()
{
    AudioMix& m = g.audio.mix;
    wchar_t v[16];
    RegSetStr(kRegKey, L"DuckOn", m.duckOn.load() ? L"1" : L"0");
    swprintf(v, 16, L"%d", (int)(m.duckThr.load() * 100.f + 0.5f));
    RegSetStr(kRegKey, L"DuckThreshold", v);
    swprintf(v, 16, L"%d", (int)(m.duckTo.load() * 100.f + 0.5f));
    RegSetStr(kRegKey, L"DuckTo", v);
}

static void LoadDuckSettings()
{
    AudioMix& m = g.audio.mix;
    m.duckOn = RegGetStr(kRegKey, L"DuckOn") == L"1";
    std::wstring t = RegGetStr(kRegKey, L"DuckThreshold"), l = RegGetStr(kRegKey, L"DuckTo");
    int thr = t.empty() ? 8 : _wtoi(t.c_str()), low = l.empty() ? 25 : _wtoi(l.c_str());
    m.duckThr = (thr < 1 ? 1 : thr > 80 ? 80 : thr) / 100.f;
    m.duckTo = (low < 0 ? 0 : low > 90 ? 90 : low) / 100.f;
}

static void LoadAudioSettings()
{
    LoadDuckSettings();
    for (int i = 0; i < 4; ++i)
    {
        wchar_t name[32];
        swprintf(name, 32, L"Audio%lsLevel", kAudioNames[i]);
        std::wstring v = RegGetStr(kRegKey, name);
        int pct = v.empty() ? 100 : _wtoi(v.c_str());
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        GainRef(i) = pct / 100.f;
        swprintf(name, 32, L"Audio%lsMute", kAudioNames[i]);
        std::wstring m = RegGetStr(kRegKey, name);
        if (!m.empty()) MuteFlag(i) = (m == L"1");
        if (g.sl[i]) SendMessageW(g.sl[i], TBM_SETPOS, TRUE, pct);
        if (g.bt[i]) InvalidateRect(g.bt[i], nullptr, TRUE);
    }
}

static void FillMicList()
{
    std::wstring keep = RegGetStr(kRegKey, L"MicDevice");
    g.mics = AudioEngine::ListMics();
    SendMessageW(g.micCombo, CB_RESETCONTENT, 0, 0);
    SendMessageW(g.micCombo, CB_ADDSTRING, 0, (LPARAM)L"Windows default microphone");
    int sel = 0;
    for (size_t i = 0; i < g.mics.size(); ++i)
    {
        SendMessageW(g.micCombo, CB_ADDSTRING, 0, (LPARAM)g.mics[i].name.c_str());
        if (g.mics[i].id == keep) sel = (int)i + 1;
    }
    SendMessageW(g.micCombo, CB_SETCURSEL, sel, 0);
}

static void OnMicChosen()
{
    int i = (int)SendMessageW(g.micCombo, CB_GETCURSEL, 0, 0);
    std::wstring id = (i > 0 && (size_t)i <= g.mics.size()) ? g.mics[i - 1].id : L"";
    RegSetStr(kRegKey, L"MicDevice", id);
    g.audio.SetMicDevice(id);
}

static void DrawAudioButton(const DRAWITEMSTRUCT* d)
{
    int i = -1;
    for (int k = 0; k < 4; ++k) if (g.bt[k] == d->hwndItem) i = k;
    if (i < 0) return;
    const bool muted = MuteFlag(i).load();
    const bool phones = (i == 1 || i == 3); // monitor buttons: headphones, output buttons: speaker
    FillRect(d->hDC, &d->rcItem, GetSysColorBrush(COLOR_WINDOW));
    SetBkMode(d->hDC, TRANSPARENT);
    SetTextColor(d->hDC, muted ? RGB(176, 176, 176) : RGB(0, 103, 192)); // lit / dimmed
    HGDIOBJ old = SelectObject(d->hDC, g.iconFont);
    RECT r = d->rcItem;
    DrawTextW(d->hDC, phones ? L"\uE7F6" : L"\uE767", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(d->hDC, old);
    if (muted) // small cross
    {
        HPEN pen = CreatePen(PS_SOLID, S(2) > 2 ? S(2) : 2, RGB(120, 120, 120));
        HGDIOBJ op = SelectObject(d->hDC, pen);
        int sz = S(6), x = d->rcItem.right - S(5) - sz, y = d->rcItem.bottom - S(5) - sz;
        MoveToEx(d->hDC, x, y, nullptr);
        LineTo(d->hDC, x + sz, y + sz);
        MoveToEx(d->hDC, x + sz, y, nullptr);
        LineTo(d->hDC, x, y + sz);
        SelectObject(d->hDC, op);
        DeleteObject(pen);
    }
    if (d->itemState & ODS_FOCUS) { RECT f = d->rcItem; InflateRect(&f, -2, -2); DrawFocusRect(d->hDC, &f); }
}

static void UpdateAudioUi()
{
    g.audio.SetOverlayPid(g.overlay.BrowserPid());
    AudioEngine::Status as = g.audio.GetStatus();
    wchar_t lv[64];
    if (as.windowsMicPercent >= 0) swprintf(lv, 64, L"Windows level: %d%%", as.windowsMicPercent);
    else lv[0] = 0;
    wchar_t old[64] = L"";
    GetWindowTextW(g.micLevel, old, 64);
    if (wcscmp(old, lv) != 0) SetWindowTextW(g.micLevel, lv);

    static bool lastDirect = false;
    if (!g.cableKnown || g.lastCable != as.cableFound || lastDirect != as.overlayDirect)
    {
        g.cableKnown = true;
        g.lastCable = as.cableFound;
        lastDirect = as.overlayDirect;
        SetWindowTextW(g.audioNote, as.cableFound
                                        ? (as.overlayDirect
                                               ? L"The overlay sound plays directly, so its monitor controls are inactive.\r\nIn your video app, choose \u201CSimpleWebcam Microphone\u201D."
                                               : L"In your video app, choose \u201CSimpleWebcam Microphone\u201D.\r\nSome apps list it as \u201CCABLE Output\u201D (the same device).")
                                        : L"The virtual microphone driver (VB-CABLE) is not active yet.\r\nRestart Windows after setup, or run the SimpleWebcam setup again.");
    }
}

static int CreateControls()
{
    const int L = 16, W = 388;
    int y = 14;
    const int gap = 12, colW = (W - gap) / 2, col2 = L + colW + gap;
    AddControl(L"STATIC", L"Input Device", 0, L, y, colW, 18, -1, g.boldFont);
    AddControl(L"STATIC", L"Device Resolution", 0, col2, y, colW, 18, -1, g.boldFont);
    y += 20;
    g.camera = AddControl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, L, y, colW, 300, ID_CAMERA, g.font);
    g.resolution = AddControl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, col2, y, colW, 300, ID_RESOLUTION, g.font);
    SendMessageW(g.camera, CB_SETDROPPEDWIDTH, S(380), 0);     // the list is wider than the box so long names fit
    SendMessageW(g.resolution, CB_SETDROPPEDWIDTH, S(300), 0);
    y += 34;
    g.outLabel = AddControl(L"STATIC", L"SimpleWebcam Output", 0, L, y + 4, W - 40, 18, ID_OUTPUT_LABEL, g.boldFont);
    g.link = AddControl(L"BUTTON", L"\uE71B", BS_AUTOCHECKBOX | BS_PUSHLIKE | WS_TABSTOP, L + W - 30, y - 4, 30, 26, ID_LINK,
                        g.iconFont);
    y += 24;
    g.output = AddControl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, L, y, W, 300, ID_OUTPUT, g.font);
    y += 40;
    AddControl(L"STATIC", L"HTML Overlay (web address or file)", 0, L, y, W, 18, -1, g.boldFont);
    y += 20;
    g.ovEdit = AddControl(L"EDIT", L"", ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, L, y, W, 24, ID_OVERLAY_EDIT, g.font);
    y += 32;
    g.ovOn = AddControl(L"BUTTON", L"Show overlay", BS_AUTOCHECKBOX | WS_TABSTOP, L, y, 120, 22, ID_OVERLAY_ON, g.font);
    g.ovInteract = AddControl(L"BUTTON", L"Interact", BS_PUSHBUTTON | WS_TABSTOP, L + W - 246, y - 3, 78, 26, ID_INTERACT, g.font);
    g.ovReload = AddControl(L"BUTTON", L"Reload", BS_PUSHBUTTON | WS_TABSTOP, L + W - 162, y - 3, 78, 26, ID_RELOAD, g.font);
    g.ovBrowse = AddControl(L"BUTTON", L"Browse\u2026", BS_PUSHBUTTON | WS_TABSTOP, L + W - 78, y - 3, 78, 26, ID_BROWSE, g.font);
    y += 40;
    AddControl(L"STATIC", L"Virtual Microphone", 0, L, y, W - 120, 18, -1, g.boldFont);
    g.micLevel = AddControl(L"STATIC", L"", SS_RIGHT, L + W - 150, y, 150, 18, -1, g.font);
    y += 20;
    g.micCombo = AddControl(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, L, y, W, 300, ID_MIC, g.font);
    y += 34;
    AddControl(L"STATIC", L"To virtual mic", SS_LEFT, L + 84, y, 140, 16, -1, g.font);
    AddControl(L"STATIC", L"You hear (monitor)", SS_LEFT, L + 230, y, 150, 16, -1, g.font);
    y += 18;
    const wchar_t* rowNames[2] = { L"Microphone", L"HTML overlay" };
    for (int row = 0; row < 2; ++row)
    {
        AddControl(L"STATIC", rowNames[row], SS_LEFT, L, y + 5, 82, 18, -1, g.font);
        for (int col = 0; col < 2; ++col)
        {
            int i = row * 2 + col, x = L + 84 + col * 146;
            g.bt[i] = AddControl(L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, x, y, 26, 26, ID_BT_MIC_OUT + i, g.iconFont);
            g.sl[i] = AddControl(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, x + 28, y, 112, 26, ID_SL_MIC_OUT + i, g.font);
            SendMessageW(g.sl[i], TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
            SendMessageW(g.sl[i], TBM_SETPOS, TRUE, 100);
            SendMessageW(g.sl[i], TBM_SETPAGESIZE, 0, 10);
        }
        y += 32;
    }
    y += 4;
    g.audioNote = AddControl(L"STATIC", L"", SS_LEFT, L, y, W, 34, ID_AUDIO_NOTE, g.font);
    y += 52;
    g.status = AddControl(L"STATIC", L"", SS_LEFT, L, y, W - 100, 96, ID_STATUS, g.font);
    AddControl(L"BUTTON", L"Hide", BS_PUSHBUTTON | WS_TABSTOP, L + W - 90, y, 90, 28, ID_HIDE, g.font);
    AddControl(L"BUTTON", L"Quit", BS_PUSHBUTTON | WS_TABSTOP, L + W - 90, y + 34, 90, 28, ID_QUIT, g.font);
    AddControl(L"BUTTON", L"Settings", BS_PUSHBUTTON | WS_TABSTOP, L + W - 90, y + 68, 90, 28, ID_SETTINGS, g.font);
    y += 104;
    wchar_t ver[64];
    swprintf(ver, 64, L"SimpleWebcam %hs", SW_VERSION_STR);
    g.version = AddControl(L"STATIC", ver, SS_RIGHT, L + W - 160, y, 160, 16, ID_VERSION, g.font);
    y += 18;
    g.autostart = AddControl(L"BUTTON", L"Start with Windows", BS_AUTOCHECKBOX | WS_TABSTOP, L, y - 3, 150, 22, ID_AUTOSTART, g.font);
    g.vbLink = AddControl(L"SysLink", L"Virtual mic: <a href=\"https://vb-audio.com/Cable/\">VB-Audio Virtual Cable</a>", 0x20 /* LWS_RIGHT */,
                          L + 154, y, W - 154, 18, ID_VB_LINK, g.font);
    y += 22;
    FillMicList();
    LoadAudioSettings();

    Button_SetCheck(g.autostart, AutostartEnabled() ? BST_CHECKED : BST_UNCHECKED);
    Button_SetCheck(g.link, g.linked ? BST_CHECKED : BST_UNCHECKED);
    EnableWindow(g.output, !g.linked);
    SetWindowTextW(g.outLabel, g.linked ? L"SimpleWebcam Output  (follows device)" : L"SimpleWebcam Output");
    SetWindowTextW(g.ovEdit, RegGetStr(kRegKey, L"OverlaySource").c_str());
    Button_SetCheck(g.ovOn, RegGetStr(kRegKey, L"OverlayEnabled") == L"1" ? BST_CHECKED : BST_UNCHECKED);
    SendMessageW(g.ovEdit, EM_SETCUEBANNER, TRUE, (LPARAM)L"https://example.com/overlay.html  or  C:\\path\\overlay.html");

    g.tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0,
                                g.wnd, nullptr, g.inst, nullptr);
    TOOLINFOW ti = { sizeof(ti) };
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = g.wnd;
    ti.uId = (UINT_PTR)g.link;
    ti.lpszText = (LPWSTR)L"Sync: SimpleWebcam Output follows the Device Resolution. Turn off to choose it yourself.";
    SendMessageW(g.tooltip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
    SendMessageW(g.tooltip, TTM_SETMAXTIPWIDTH, 0, S(300));
    return y;
}

static void BrowseOverlayFile()
{
    wchar_t file[MAX_PATH * 2] = L"";
    OPENFILENAMEW ofn = { sizeof(ofn) };
    ofn.hwndOwner = g.wnd;
    ofn.lpstrFilter = L"Web pages (*.html;*.htm)\0*.html;*.htm\0All files\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = ARRAYSIZE(file);
    ofn.lpstrTitle = L"Choose the overlay page";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (GetOpenFileNameW(&ofn))
    {
        SetWindowTextW(g.ovEdit, file);
        Button_SetCheck(g.ovOn, BST_CHECKED);
        ApplyOverlay();
    }
}

static void ShowAbout() { ShowAboutDialog(g.wnd, g.inst, g.dpi); }

static void Quit()
{
    APPLOG(L"Quit");
    KillTimer(g.wnd, TIMER_STATUS);
    ShowWindow(g.wnd, SW_HIDE);
    g.engine.Stop();
    g.audio.Stop();
    g.overlay.Stop();
    RemoveTray();
    DestroyWindow(g.wnd);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g.taskbarCreated && g.taskbarCreated)
    {
        UpdateTray(g.lastTip.empty() ? L"SimpleWebcam" : g.lastTip, true); // Explorer restarted
        return 0;
    }
    switch (msg)
    {
    case WM_COMMAND:
        switch (LOWORD(wp))
        {
        case ID_CAMERA:
            if (HIWORD(wp) == CBN_DROPDOWN) FillCameraList();
            else if (HIWORD(wp) == CBN_SELCHANGE) OnCameraChosen();
            return 0;
        case ID_RESOLUTION:
            if (HIWORD(wp) == CBN_SELCHANGE) OnResolutionChosen();
            return 0;
        case ID_OUTPUT:
            if (HIWORD(wp) == CBN_SELCHANGE) OnOutputChosen();
            return 0;
        case ID_LINK:
            OnLinkToggled();
            return 0;
        case ID_OVERLAY_EDIT:
            if (HIWORD(wp) == EN_KILLFOCUS) ApplyOverlay();
            return 0;
        case ID_BROWSE:
            BrowseOverlayFile();
            return 0;
        case ID_OVERLAY_ON:
            ApplyOverlay();
            return 0;
        case ID_INTERACT:
        {
            Overlay::Status os = g.overlay.GetStatus();
            if (os.interactive) g.overlay.SetInteractive(false);
            else if (os.state != Overlay::State::Running)
            {
                g.note = L"Turn the overlay on first, then use Interact.";
                g.noteUntil = GetTickCount64() + 6000;
            }
            else g.overlay.SetInteractive(true);
            return 0;
        }
        case ID_RELOAD:
            ApplyOverlay();
            g.overlay.Reload();
            return 0;
        case IDOK:
            if (GetFocus() == g.ovEdit)
            {
                if (!OverlayText().empty()) Button_SetCheck(g.ovOn, BST_CHECKED);
                ApplyOverlay();
            }
            return 0;
        case ID_TRAY_ABOUT:
            ShowAbout();
            return 0;
        case ID_MIC:
            if (HIWORD(wp) == CBN_DROPDOWN) FillMicList();
            else if (HIWORD(wp) == CBN_SELCHANGE) OnMicChosen();
            return 0;
        case ID_BT_MIC_OUT:
        case ID_BT_MIC_MON:
        case ID_BT_OV_OUT:
        case ID_BT_OV_MON:
        {
            int i = LOWORD(wp) - ID_BT_MIC_OUT;
            MuteFlag(i) = !MuteFlag(i).load();
            InvalidateRect(g.bt[i], nullptr, TRUE);
            SaveAudioSetting(i);
            return 0;
        }
        case ID_SETTINGS:
            ShowSettingsDialog(hwnd, g.inst, g.audio.GetStatus().cableFound, g.dpi, &g.audio, SaveDuckSettings);
            swlog::Cleanup(swlog::LoadSettings().keepDays);
            return 0;
        case ID_AUTOSTART:
            SetAutostart(Button_GetCheck(g.autostart) == BST_CHECKED);
            return 0;
        case ID_HIDE:
        case IDCANCEL:
            HideToTray();
            return 0;
        case ID_QUIT:
        case ID_TRAY_QUIT:
            Quit();
            return 0;
        case ID_TRAY_OPEN:
            ShowControls();
            return 0;
        }
        break;
    case WM_DRAWITEM:
        if (wp >= ID_BT_MIC_OUT && wp <= ID_BT_OV_MON)
        {
            DrawAudioButton((const DRAWITEMSTRUCT*)lp);
            return TRUE;
        }
        break;
    case WM_HSCROLL:
        for (int i = 0; i < 4; ++i)
            if ((HWND)lp == g.sl[i])
            {
                int pos = (int)SendMessageW(g.sl[i], TBM_GETPOS, 0, 0);
                GainRef(i) = pos / 100.f;
                SaveAudioSetting(i);
                return 0;
            }
        break;
    case WM_NOTIFY:
    {
        const NMHDR* nh = (const NMHDR*)lp;
        if (nh && nh->idFrom == ID_VB_LINK && (nh->code == NM_CLICK || nh->code == NM_RETURN))
        {
            const NMLINK* nl = (const NMLINK*)lp;
            ShellExecuteW(hwnd, L"open", nl->item.szUrl[0] ? nl->item.szUrl : L"https://vb-audio.com/Cable/", nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        break;
    }
    case WM_APP_TRAY:
        // NOTIFYICON_VERSION_4: a click arrives as NIN_SELECT (plus raw mouse
        // messages, which we ignore so one click is not handled twice).
        switch (LOWORD(lp))
        {
        case NIN_SELECT:
        case NIN_KEYSELECT:
            ShowControls();
            return 0;
        case WM_CONTEXTMENU:
        {
            HMENU m = CreatePopupMenu();
            AppendMenuW(m, MF_STRING, ID_TRAY_OPEN, L"Open controls");
            AppendMenuW(m, MF_STRING, ID_TRAY_ABOUT, L"About SimpleWebcam\u2026");
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(m, MF_STRING, ID_TRAY_QUIT, L"Quit SimpleWebcam");
            SetMenuDefaultItem(m, ID_TRAY_OPEN, FALSE);
            int x = GET_X_LPARAM(wp), y = GET_Y_LPARAM(wp);
            SetForegroundWindow(hwnd);
            TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, x, y, 0, hwnd, nullptr);
            PostMessageW(hwnd, WM_NULL, 0, 0);
            DestroyMenu(m);
            return 0;
        }
        }
        return 0;
    case WM_APP_MODES:
        UpdateStatus(); // refreshes the lists and syncs the output
        return 0;
    case WM_APP_SHOW:
        ShowControls();
        return 0;
    case WM_TIMER:
        if (wp == TIMER_STATUS) UpdateStatus();
        return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MINIMIZE) { HideToTray(); return 0; }
        break;
    case WM_CLOSE:
        HideToTray();
        return 0;
    case WM_CTLCOLORSTATIC:
    {
        HDC dc = (HDC)wp;
        SetBkMode(dc, TRANSPARENT);
        if ((HWND)lp == g.status) SetTextColor(dc, RGB(0, 0, 0));
        else if ((HWND)lp == g.version) SetTextColor(dc, RGB(120, 120, 120));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (wp) { g.engine.Stop(); g.audio.Stop(); g.overlay.Stop(); RemoveTray(); }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void LogSink(const wchar_t* text) { swlog::Write(L"app", L"%ls", text); }

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR cmdLine, int)
{
    bool startHidden = cmdLine && wcsstr(cmdLine, L"--tray") != nullptr;

    // One instance only: a second start just opens the controls.
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\SimpleWebcamApp");
    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        HWND other = FindWindowW(kClass, nullptr);
        if (other)
        {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(other, WM_APP_SHOW, 0, 0);
        }
        return 0;
    }

    g_swOutSink = LogSink;
    g.inst = inst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_FULL);
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_LINK_CLASS | ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);

    g.dpi = GetDpiForSystem();
    NONCLIENTMETRICSW ncm = { sizeof(ncm) };
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, g.dpi);
    g.font = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW bold = ncm.lfMessageFont;
    bold.lfWeight = FW_SEMIBOLD;
    g.boldFont = CreateFontIndirectW(&bold);
    LOGFONTW icon = ncm.lfMessageFont;
    icon.lfHeight = -MulDiv(11, (int)g.dpi, 72);
    icon.lfWeight = FW_NORMAL;
    lstrcpyW(icon.lfFaceName, L"Segoe MDL2 Assets");
    g.iconFont = CreateFontIndirectW(&icon);
    g.iconBig = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                  GetSystemMetrics(SM_CYICON), 0);
    g.iconSmall = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                    GetSystemMetrics(SM_CYSMICON), 0);
    g.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hIcon = g.iconBig;
    wc.hIconSm = g.iconSmall;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc = { 0, 0, S(420), S(490) };
    AdjustWindowRectExForDpi(&rc, style, FALSE, 0, g.dpi);
    g.wnd = CreateWindowExW(0, kClass, L"SimpleWebcam", style, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
                            rc.bottom - rc.top, nullptr, nullptr, inst, nullptr);
    g.linked = RegGetStr(kRegKey, L"OutputLinked") != L"0";
    {
        int bottom = CreateControls();
        RECT need = { 0, 0, S(420), S(bottom + 8) };
        AdjustWindowRectExForDpi(&need, style, FALSE, 0, g.dpi);
        SetWindowPos(g.wnd, nullptr, 0, 0, need.right - need.left, need.bottom - need.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    UpdateTray(L"SimpleWebcam", true);
    APPLOG(L"SimpleWebcam started");

    g.currentCamera = RegGetStr(kRegKey, L"LastCamera");
    std::vector<CameraInfo> cams;
    EnumerateCameras(cams);
    bool lastPresent = false;
    for (auto& c : cams) if (c.symlink == g.currentCamera) lastPresent = true;
    if (!lastPresent && !cams.empty() && g.currentCamera.empty()) g.currentCamera = cams[0].symlink;
    if (!lastPresent && !cams.empty() && !g.currentCamera.empty())
    {
        // The last camera is gone: fall back to the first one, but remember the choice only when the user picks.
        g.currentCamera = cams[0].symlink;
    }
    g.cameras = cams;
    FillCameraList();
    EnableWindow(g.resolution, FALSE);

    g.overlay.Start();
    g.audio.Start();
    {
        std::wstring micId = RegGetStr(kRegKey, L"MicDevice");
        g.audio.SetMicDevice(micId);
    }

    // Output size is saved for the camera service before frames are sent.
    SwOutputConfig startOut;
    CameraMode saved = g.linked ? SavedModeFor(g.currentCamera) : ParseModeKey(RegGetStr(kRegKey, L"Output"));
    if (!saved.width) saved = ParseModeKey(RegGetStr(kRegKey, L"LastOutput"));
    if (saved.width) startOut = CfgFromMode(saved);
    else { startOut.width = 1920; startOut.height = 1080; startOut.fpsNum = 30; startOut.fpsDen = 1; }
    ApplyOutput(startOut, true);

    UpdateStatus();
    SetTimer(g.wnd, TIMER_STATUS, 1000, nullptr);
    if (!startHidden || g.serviceState != 2)
    {
        ShowWindow(g.wnd, SW_SHOW);
        SetForegroundWindow(g.wnd);
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0))
    {
        if (IsDialogMessageW(g.wnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    g.engine.Stop();
    g.audio.Stop();
    g.overlay.Stop();
    RemoveTray();
    MFShutdown();
    CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}
