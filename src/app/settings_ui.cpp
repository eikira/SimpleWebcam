// Settings window: logging options and a check of everything SimpleWebcam needs from Windows.
#include "settings_ui.h"

#include <windows.h>
#include <commctrl.h>
#include <windowsx.h>
#include <shellapi.h>
#include <d3d11.h>
#include <string>
#include <vector>

#include "audio_engine.h"
#include "../common/sw_log.h"
#include "../common/sw_vcam_host.h"
#include "resource.h"

namespace
{
const wchar_t kSettingsClass[] = L"SimpleWebcamSettingsWindow";

enum
{
    ID_LOG_ON = 700,
    ID_KEEP_EDIT,
    ID_KEEP_SPIN,
    ID_OPEN_LOGS,
    ID_DELETE_LOGS,
    ID_RECHECK,
    ID_CLOSE,
    ID_LOG_MSG,
    ID_MIT_NOTE,
    ID_ABOUT_LINK,
    ID_DUCK_ON,
    ID_DUCK_THR,
    ID_DUCK_TO,
    ID_DUCK_THR_VAL,
    ID_DUCK_TO_VAL,
    ID_DUCK_LIVE,
    ID_REQ_NAME = 800,   // + row
    ID_REQ_RESULT = 820, // + row
    ID_REQ_FIX = 840,    // + row
};

enum Level { kOk, kProblem };

struct Req
{
    const wchar_t* name;
    Level level = kOk;
    std::wstring result;
    const wchar_t* fixLabel = nullptr; // button text, null = no button
    const wchar_t* fixTarget = nullptr;
};

struct Ctx
{
    HWND wnd = nullptr;
    UINT dpi = 96;
    HFONT font = nullptr, bold = nullptr;
    bool cable = false;
    bool settings = true; // false: About window
    bool done = false;
    swlog::Settings st;
    std::vector<Req> reqs;
    HWND resultCtl[16] = {}, fixCtl[16] = {}, keepEdit = nullptr, logOn = nullptr, logMsg = nullptr;
    AudioEngine* audio = nullptr;
    void (*saveAudio)() = nullptr;
    HWND duckOn = nullptr, duckThr = nullptr, duckTo = nullptr, duckThrVal = nullptr, duckToVal = nullptr, duckLive = nullptr;
    int count = 0;
};

Ctx* g_c = nullptr;

int S(int v) { return MulDiv(v, (int)g_c->dpi, 96); }

// ------------------------------------------------------------ requirement checks

bool RegString(HKEY root, const wchar_t* key, const wchar_t* name, std::wstring& out)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, key, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    wchar_t buf[256];
    DWORD sz = sizeof(buf) - 2, type = 0;
    LONG rc = RegQueryValueExW(k, name, nullptr, &type, (BYTE*)buf, &sz);
    RegCloseKey(k);
    if (rc != ERROR_SUCCESS || type != REG_SZ) return false;
    buf[sz / 2] = 0;
    out = buf;
    return true;
}

// Windows' privacy switch for desktop apps ("camera" -> webcam, "microphone"): "Deny" anywhere means blocked.
bool PrivacyBlocked(const wchar_t* capability)
{
    const HKEY roots[2] = { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER };
    const wchar_t* subs[2] = { L"", L"\\NonPackaged" };
    for (HKEY r : roots)
        for (const wchar_t* sub : subs)
        {
            std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\";
            key += capability;
            key += sub;
            std::wstring v;
            if (RegString(r, key.c_str(), L"Value", v) && _wcsicmp(v.c_str(), L"Deny") == 0) return true;
        }
    return false;
}

DWORD WindowsBuild()
{
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW*);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    RtlGetVersionFn fn = nt ? (RtlGetVersionFn)GetProcAddress(nt, "RtlGetVersion") : nullptr;
    OSVERSIONINFOW vi = { sizeof(vi) };
    if (fn && fn(&vi) == 0) return vi.dwBuildNumber;
    return 0;
}

// 0 = not found, otherwise the SERVICE_* state; startType filled when asked
DWORD ServiceInfo(const wchar_t* name, DWORD* startType)
{
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return 0;
    DWORD state = 0;
    SC_HANDLE sv = OpenServiceW(scm, name, SERVICE_QUERY_STATUS | SERVICE_QUERY_CONFIG);
    if (sv)
    {
        SERVICE_STATUS_PROCESS ssp = {};
        DWORD need = 0;
        if (QueryServiceStatusEx(sv, SC_STATUS_PROCESS_INFO, (BYTE*)&ssp, sizeof(ssp), &need)) state = ssp.dwCurrentState;
        if (!state) state = SERVICE_STOPPED;
        if (startType)
        {
            alignas(8) BYTE buf[1024];
            if (QueryServiceConfigW(sv, (QUERY_SERVICE_CONFIGW*)buf, sizeof(buf), &need)) *startType = ((QUERY_SERVICE_CONFIGW*)buf)->dwStartType;
        }
        CloseServiceHandle(sv);
    }
    CloseServiceHandle(scm);
    return state;
}

bool WebView2Installed()
{
    const wchar_t* guid = L"{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
    struct Loc { HKEY root; const wchar_t* base; } locs[3] = {
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\EdgeUpdate\\Clients\\" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\EdgeUpdate\\Clients\\" },
        { HKEY_CURRENT_USER, L"Software\\Microsoft\\EdgeUpdate\\Clients\\" },
    };
    for (const Loc& l : locs)
    {
        std::wstring v;
        if (RegString(l.root, (std::wstring(l.base) + guid).c_str(), L"pv", v) && !v.empty() && v != L"0.0.0.0") return true;
    }
    return false;
}

bool D3d11Available()
{
    ID3D11Device* d = nullptr;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                   &d, nullptr, nullptr);
    if (d) d->Release();
    return SUCCEEDED(hr);
}

void RunChecks(Ctx& c)
{
    c.reqs.clear();
    {
        Req r;
        r.name = L"Windows 11 (64-bit)";
        DWORD b = WindowsBuild();
        r.level = b >= 22000 ? kOk : kProblem;
        r.result = b >= 22000 ? L"OK" : L"Needs Windows 11";
        c.reqs.push_back(r);
    }
    {
        Req r;
        r.name = L"Windows camera service";
        DWORD start = 0;
        DWORD st = ServiceInfo(L"FrameServer", &start);
        if (st == 0) { r.level = kProblem; r.result = L"Not found"; }
        else if (start == SERVICE_DISABLED) { r.level = kProblem; r.result = L"Disabled"; r.fixLabel = L"Services…"; r.fixTarget = L"services.msc"; }
        else r.result = L"OK";
        c.reqs.push_back(r);
    }
    {
        Req r;
        r.name = L"SimpleWebcam camera service";
        const int st = SwServiceState(); // 0 not installed, 1 stopped, 2 running, 3 changing
        if (st == 0) { r.level = kProblem; r.result = L"Not installed - run setup again"; }
        else if (st != 2) { r.level = kProblem; r.result = L"Not running"; r.fixLabel = L"Services…"; r.fixTarget = L"services.msc"; }
        else r.result = L"OK";
        c.reqs.push_back(r);
    }
    {
        Req r;
        r.name = L"Camera access for desktop apps";
        if (PrivacyBlocked(L"webcam"))
        {
            r.level = kProblem;
            r.result = L"Turned off";
            r.fixLabel = L"Settings…";
            r.fixTarget = L"ms-settings:privacy-webcam";
        }
        else r.result = L"OK";
        c.reqs.push_back(r);
    }
    {
        Req r;
        r.name = L"Microphone access for desktop apps";
        if (PrivacyBlocked(L"microphone"))
        {
            r.level = kProblem;
            r.result = L"Turned off";
            r.fixLabel = L"Settings…";
            r.fixTarget = L"ms-settings:privacy-microphone";
        }
        else r.result = L"OK";
        c.reqs.push_back(r);
    }
    {
        Req r;
        r.name = L"WebView2 Runtime (overlay)";
        if (!WebView2Installed())
        {
            r.level = kProblem;
            r.result = L"Not installed";
            r.fixLabel = L"Download…";
            r.fixTarget = L"https://developer.microsoft.com/microsoft-edge/webview2/";
        }
        else r.result = L"OK";
        c.reqs.push_back(r);
    }
    {
        Req r;
        r.name = L"VB-CABLE (virtual microphone)";
        if (!c.cable)
        {
            r.level = kProblem;
            r.result = L"Not active - restart Windows";
            r.fixLabel = L"vb-audio.com…";
            r.fixTarget = L"https://vb-audio.com/Cable/";
        }
        else r.result = L"OK";
        c.reqs.push_back(r);
    }
    {
        Req r;
        r.name = L"Graphics (Direct3D 11)";
        if (!D3d11Available()) { r.level = kProblem; r.result = L"Not available - update the graphics driver"; }
        else r.result = L"OK";
        c.reqs.push_back(r);
    }
}

// ------------------------------------------------------------ window

HWND Add(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id, HFONT font, DWORD ex = 0)
{
    HWND h2 = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), g_c->wnd, (HMENU)(INT_PTR)id,
                              GetModuleHandleW(nullptr), nullptr);
    SendMessageW(h2, WM_SETFONT, (WPARAM)font, TRUE);
    return h2;
}

void ApplyChecksToUi()
{
    Ctx& c = *g_c;
    for (int i = 0; i < c.count; ++i)
    {
        SetWindowTextW(c.resultCtl[i], c.reqs[(size_t)i].result.c_str());
        InvalidateRect(c.resultCtl[i], nullptr, TRUE);
        const Req& r = c.reqs[(size_t)i];
        if (r.fixLabel) SetWindowTextW(c.fixCtl[i], r.fixLabel);
        ShowWindow(c.fixCtl[i], r.fixLabel ? SW_SHOW : SW_HIDE);
    }
}

int KeepDaysFromEdit()
{
    wchar_t b[16] = L"";
    GetWindowTextW(g_c->keepEdit, b, 16);
    int d = _wtoi(b);
    if (d < 1) d = 1;
    if (d > 365) d = 365;
    return d;
}

void SaveSettingsFromUi()
{
    g_c->st.enabled = Button_GetCheck(g_c->logOn) == BST_CHECKED;
    g_c->st.keepDays = KeepDaysFromEdit();
    swlog::SaveSettings(g_c->st);
}

void OpenFolderLogs()
{
    wchar_t pd[MAX_PATH], dir[MAX_PATH * 2];
    swlog::ProgramData(pd, MAX_PATH);
    _snwprintf(dir, MAX_PATH * 2, L"%ls\\SimpleWebcam\\logs", pd);
    dir[MAX_PATH * 2 - 1] = 0;
    CreateDirectoryW(dir, nullptr);
    ShellExecuteW(g_c->wnd, L"open", dir, nullptr, nullptr, SW_SHOWNORMAL);
}

void UpdateDuckUi()
{
    Ctx& c = *g_c;
    const int thr = (int)SendMessageW(c.duckThr, TBM_GETPOS, 0, 0), low = (int)SendMessageW(c.duckTo, TBM_GETPOS, 0, 0);
    wchar_t b[24];
    swprintf(b, 24, L"%d%%", thr);
    SetWindowTextW(c.duckThrVal, b);
    swprintf(b, 24, L"%d%%", low);
    SetWindowTextW(c.duckToVal, b);
    const BOOL on = Button_GetCheck(c.duckOn) == BST_CHECKED;
    EnableWindow(c.duckThr, on);
    EnableWindow(c.duckTo, on);
}

void ApplyDuckFromUi()
{
    Ctx& c = *g_c;
    UpdateDuckUi();
    if (!c.audio) return;
    c.audio->mix.duckOn = Button_GetCheck(c.duckOn) == BST_CHECKED;
    c.audio->mix.duckThr = (int)SendMessageW(c.duckThr, TBM_GETPOS, 0, 0) / 100.f;
    c.audio->mix.duckTo = (int)SendMessageW(c.duckTo, TBM_GETPOS, 0, 0) / 100.f;
    if (c.saveAudio) c.saveAudio();
}

// Live line under the ducking controls: helps to find a threshold.
void UpdateDuckLive()
{
    Ctx& c = *g_c;
    if (!c.audio) return;
    const AudioEngine::Status st = c.audio->GetStatus();
    wchar_t b[96];
    swprintf(b, 96, L"Microphone now: %d%%  \u00B7  overlay %ls", (int)(st.micPeak * 100.f + 0.5f), st.overlayLowered ? L"lowered" : L"normal");
    SetWindowTextW(c.duckLive, b);
}

LRESULT CALLBACK SettingsProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_COMMAND:
    {
        const int id = LOWORD(wp), code = HIWORD(wp);
        if (id == ID_LOG_ON && code == BN_CLICKED)
        {
            SaveSettingsFromUi();
            return 0;
        }
        if (id == ID_KEEP_EDIT && code == EN_CHANGE)
        {
            if (g_c && g_c->keepEdit) SaveSettingsFromUi();
            return 0;
        }
        if (id == ID_KEEP_EDIT && code == EN_KILLFOCUS)
        {
            wchar_t b[16];
            swprintf(b, 16, L"%d", KeepDaysFromEdit());
            SetWindowTextW(g_c->keepEdit, b);
            return 0;
        }
        if (id == ID_DUCK_ON && code == BN_CLICKED)
        {
            ApplyDuckFromUi();
            return 0;
        }
        if (id == ID_OPEN_LOGS) { OpenFolderLogs(); return 0; }
        if (id == ID_DELETE_LOGS)
        {
            int n = swlog::Cleanup(0);
            wchar_t b[96];
            swprintf(b, 96, n == 1 ? L"Deleted 1 log file." : L"Deleted %d log files.", n);
            SetWindowTextW(g_c->logMsg, b);
            return 0;
        }
        if (id == ID_RECHECK)
        {
            RunChecks(*g_c);
            ApplyChecksToUi();
            return 0;
        }
        if (id >= ID_REQ_FIX && id < ID_REQ_FIX + 16)
        {
            const Req& r = g_c->reqs[(size_t)(id - ID_REQ_FIX)];
            if (r.fixTarget) ShellExecuteW(hwnd, L"open", r.fixTarget, nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (id == ID_CLOSE || id == IDCANCEL)
        {
            g_c->done = true;
            return 0;
        }
        break;
    }
    case WM_HSCROLL:
        if (g_c && g_c->duckThr && ((HWND)lp == g_c->duckThr || (HWND)lp == g_c->duckTo)) ApplyDuckFromUi();
        return 0;
    case WM_TIMER:
        if (g_c && g_c->duckLive) UpdateDuckLive();
        return 0;
    case WM_NOTIFY:
    {
        const NMHDR* nh = (const NMHDR*)lp;
        if (nh->idFrom == ID_ABOUT_LINK && (nh->code == NM_CLICK || nh->code == NM_RETURN))
            ShellExecuteW(hwnd, L"open", ((const NMLINK*)lp)->item.szUrl, nullptr, nullptr, SW_SHOWNORMAL);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    {
        HDC dc = (HDC)wp;
        HWND ctl = (HWND)lp;
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        if (GetDlgCtrlID(ctl) == ID_MIT_NOTE) SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT)); // faded
        if (g_c)
            for (int i = 0; i < g_c->count; ++i)
                if (g_c->resultCtl[i] == ctl)
                    SetTextColor(dc, g_c->reqs[(size_t)i].level == kOk ? RGB(16, 124, 16) : RGB(196, 43, 28));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    case WM_CLOSE:
        if (g_c) g_c->done = true;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
} // namespace

namespace
{
// Creates the fonts and the window class, then the window (centered over the owner's top-left area).
bool OpenWindow(Ctx& c, HWND owner, HINSTANCE inst, UINT dpi, const wchar_t* title, int clientW, int clientH)
{
    g_c = &c;
    c.dpi = dpi;
    NONCLIENTMETRICSW ncm = { sizeof(ncm) };
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0, dpi);
    c.font = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW bold = ncm.lfMessageFont;
    bold.lfWeight = FW_SEMIBOLD;
    c.bold = CreateFontIndirectW(&bold);

    static bool registered = false;
    if (!registered)
    {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = SettingsProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = kSettingsClass;
        wc.hIcon = (HICON)SendMessageW(owner, WM_GETICON, ICON_BIG, 0);
        RegisterClassW(&wc);
        registered = true;
    }
    const DWORD style = WS_CAPTION | WS_SYSMENU | WS_POPUP;
    RECT rc = { 0, 0, S(clientW), S(clientH) };
    AdjustWindowRectExForDpi(&rc, style, FALSE, 0, dpi);
    RECT orc;
    GetWindowRect(owner, &orc);
    c.wnd = CreateWindowExW(WS_EX_DLGMODALFRAME, kSettingsClass, title, style, orc.left + 30, orc.top + 30, rc.right - rc.left,
                            rc.bottom - rc.top, owner, nullptr, inst, nullptr);
    if (!c.wnd)
    {
        DeleteObject(c.font);
        DeleteObject(c.bold);
        g_c = nullptr;
    }
    return c.wnd != nullptr;
}

void RunModal(Ctx& c, HWND owner)
{
    EnableWindow(owner, FALSE);
    ShowWindow(c.wnd, SW_SHOW);
    SetForegroundWindow(c.wnd);
    MSG m;
    while (!c.done && GetMessageW(&m, nullptr, 0, 0) > 0)
    {
        if (!IsDialogMessageW(c.wnd, &m))
        {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
}

void CloseWindow(Ctx& c, HWND owner)
{
    EnableWindow(owner, TRUE);
    DestroyWindow(c.wnd);
    SetForegroundWindow(owner);
    DeleteObject(c.font);
    DeleteObject(c.bold);
    g_c = nullptr;
}
} // namespace

void ShowSettingsDialog(HWND owner, HINSTANCE inst, bool cableFound, UINT dpi, AudioEngine* audio, void (*saveAudio)())
{
    Ctx c;
    c.cable = cableFound;
    c.audio = audio;
    c.saveAudio = saveAudio;
    c.st = swlog::LoadSettings();
    RunChecks(c);
    c.count = (int)c.reqs.size();
    const int L = 16, W = 468;
    g_c = &c;
    c.dpi = dpi;
    const int clientH = 14 + 22 + 28 + 32 + 22 + 44 + (audio ? 22 + 28 + 32 + 32 + 26 + 14 : 0) + c.count * 26 + 14 + 40;
    if (!OpenWindow(c, owner, inst, dpi, L"SimpleWebcam Settings", L * 2 + W, clientH)) return;

    int y = 14;
    Add(L"STATIC", L"Logging", 0, L, y, W, 18, -1, c.bold);
    y += 22;
    c.logOn = Add(L"BUTTON", L"Write log files (they help to find problems and stay on this PC)", BS_AUTOCHECKBOX | WS_TABSTOP, L, y, W, 22,
                  ID_LOG_ON, c.font);
    Button_SetCheck(c.logOn, c.st.enabled ? BST_CHECKED : BST_UNCHECKED);
    y += 28;
    Add(L"STATIC", L"Delete log files older than", 0, L, y + 3, 170, 18, -1, c.font);
    c.keepEdit = Add(L"EDIT", L"", ES_NUMBER | ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, L + 174, y, 48, 24, ID_KEEP_EDIT, c.font);
    HWND spin = CreateWindowExW(0, UPDOWN_CLASSW, L"", WS_CHILD | WS_VISIBLE | UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
                                0, 0, 0, 0, c.wnd, (HMENU)(INT_PTR)ID_KEEP_SPIN, inst, nullptr);
    SendMessageW(spin, UDM_SETBUDDY, (WPARAM)c.keepEdit, 0);
    SendMessageW(spin, UDM_SETRANGE32, 1, 365);
    SendMessageW(spin, UDM_SETPOS32, 0, c.st.keepDays);
    Add(L"STATIC", L"days", 0, L + 232, y + 3, 60, 18, -1, c.font);
    y += 32;
    Add(L"BUTTON", L"Open log folder", BS_PUSHBUTTON | WS_TABSTOP, L, y, 130, 26, ID_OPEN_LOGS, c.font);
    Add(L"BUTTON", L"Delete logs now", BS_PUSHBUTTON | WS_TABSTOP, L + 138, y, 130, 26, ID_DELETE_LOGS, c.font);
    c.logMsg = Add(L"STATIC", L"", 0, L + 276, y + 5, W - 276, 18, ID_LOG_MSG, c.font);
    y += 40;
    if (audio)
    {
        Add(L"STATIC", L"Overlay sound", 0, L, y, W, 18, -1, c.bold);
        y += 22;
        c.duckOn = Add(L"BUTTON", L"Lower the overlay sound while I speak (in the virtual microphone)", BS_AUTOCHECKBOX | WS_TABSTOP, L, y, W, 22,
                       ID_DUCK_ON, c.font);
        Button_SetCheck(c.duckOn, audio->mix.duckOn ? BST_CHECKED : BST_UNCHECKED);
        y += 28;
        Add(L"STATIC", L"When my microphone is louder than", 0, L, y + 4, 226, 18, -1, c.font);
        c.duckThr = Add(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, L + 230, y, 170, 26, ID_DUCK_THR, c.font);
        SendMessageW(c.duckThr, TBM_SETRANGE, TRUE, MAKELPARAM(1, 80));
        SendMessageW(c.duckThr, TBM_SETPOS, TRUE, (int)(audio->mix.duckThr * 100.f + 0.5f));
        c.duckThrVal = Add(L"STATIC", L"", 0, L + 408, y + 4, 60, 18, ID_DUCK_THR_VAL, c.font);
        y += 32;
        Add(L"STATIC", L"Lower the overlay to", 0, L, y + 4, 226, 18, -1, c.font);
        c.duckTo = Add(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, L + 230, y, 170, 26, ID_DUCK_TO, c.font);
        SendMessageW(c.duckTo, TBM_SETRANGE, TRUE, MAKELPARAM(0, 90));
        SendMessageW(c.duckTo, TBM_SETPOS, TRUE, (int)(audio->mix.duckTo * 100.f + 0.5f));
        c.duckToVal = Add(L"STATIC", L"", 0, L + 408, y + 4, 60, 18, ID_DUCK_TO_VAL, c.font);
        y += 32;
        c.duckLive = Add(L"STATIC", L"", 0, L, y, W, 18, ID_DUCK_LIVE, c.font);
        UpdateDuckUi();
        UpdateDuckLive();
        SetTimer(c.wnd, 1, 100, nullptr);
        y += 40;
    }
    Add(L"STATIC", L"Requirements", 0, L, y + 4, 200, 18, -1, c.bold);
    Add(L"BUTTON", L"Check again", BS_PUSHBUTTON | WS_TABSTOP, L + W - 110, y, 110, 26, ID_RECHECK, c.font);
    y += 34;
    for (int i = 0; i < c.count; ++i)
    {
        Add(L"STATIC", c.reqs[(size_t)i].name, 0, L, y + 4, 215, 18, ID_REQ_NAME + i, c.font);
        c.resultCtl[i] = Add(L"STATIC", L"", 0, L + 219, y + 4, W - 219, 18, ID_REQ_RESULT + i, c.font);
        c.fixCtl[i] = Add(L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP, L + W - 84, y, 84, 24, ID_REQ_FIX + i, c.font);
        y += 26;
    }
    ApplyChecksToUi();
    y += 8;
    Add(L"STATIC", L"Open source, MIT License", 0, L, y + 6, 240, 18, ID_MIT_NOTE, c.font);
    Add(L"BUTTON", L"Close", BS_DEFPUSHBUTTON | WS_TABSTOP, L + W - 90, y, 90, 28, ID_CLOSE, c.font);

    RunModal(c, owner);
    SaveSettingsFromUi();
    if (c.duckLive) KillTimer(c.wnd, 1);
    CloseWindow(c, owner);
}

void ShowAboutDialog(HWND owner, HINSTANCE inst, UINT dpi)
{
    Ctx c;
    c.settings = false;
    const int L = 16, W = 388;
    g_c = &c;
    c.dpi = dpi;
    if (!OpenWindow(c, owner, inst, dpi, L"About SimpleWebcam", L * 2 + W, 190)) return;

    HICON icon = (HICON)SendMessageW(owner, WM_GETICON, ICON_BIG, 0);
    HWND ic = Add(L"STATIC", L"", SS_ICON, L, 16, 32, 32, -1, c.font);
    SendMessageW(ic, STM_SETICON, (WPARAM)icon, 0);
    wchar_t head[64];
    swprintf(head, 64, L"SimpleWebcam %hs", SW_VERSION_STR);
    Add(L"STATIC", head, 0, L + 48, 16, W - 48, 20, -1, c.bold);
    Add(L"STATIC", L"Virtual webcam with an HTML overlay, and a virtual microphone.", 0, L + 48, 40, W - 48, 34, -1, c.font);
    HWND link = CreateWindowExW(0, L"SysLink", L"Virtual microphone driver: <a href=\"https://vb-audio.com/Cable/\">VB-Audio Virtual Cable</a>",
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP, S(L + 48), S(78), S(W - 48), S(20), c.wnd, (HMENU)(INT_PTR)ID_ABOUT_LINK,
                                inst, nullptr);
    SendMessageW(link, WM_SETFONT, (WPARAM)c.font, TRUE);
    Add(L"STATIC", L"Logs: C:\\ProgramData\\SimpleWebcam\\logs", 0, L + 48, 102, W - 48, 18, -1, c.font);
    Add(L"STATIC", L"Open source, MIT License", 0, L, 146, 240, 18, ID_MIT_NOTE, c.font);
    Add(L"BUTTON", L"OK", BS_DEFPUSHBUTTON | WS_TABSTOP, L + W - 90, 140, 90, 28, ID_CLOSE, c.font);

    RunModal(c, owner);
    CloseWindow(c, owner);
}
