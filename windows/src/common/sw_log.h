// Tiny logger: OutputDebugString + append to
// %ProgramData%\SimpleWebcam\logs\<exe>-<pid>.log
// The media source DLL runs inside several processes (Frame Server service,
// the camera client app, our app), so each process gets its own file.
#pragma once
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

namespace swlog
{
    // Logging settings, shared by the app, the camera service and the media source DLL:
    // %ProgramData%\SimpleWebcam\config\settings.cfg   (lines "logging=1" and "keepdays=14")
    struct Settings
    {
        bool enabled = true;
        int keepDays = 14; // log files older than this are deleted automatically
    };

    inline void ProgramData(wchar_t* out, size_t cch)
    {
        wcscpy(out, L"C:\\ProgramData");
        GetEnvironmentVariableW(L"ProgramData", out, (DWORD)cch);
    }

    inline Settings LoadSettings()
    {
        Settings st;
        wchar_t pd[MAX_PATH], path[MAX_PATH * 2];
        ProgramData(pd, MAX_PATH);
        _snwprintf(path, MAX_PATH * 2, L"%ls\\SimpleWebcam\\config\\settings.cfg", pd);
        path[MAX_PATH * 2 - 1] = 0;
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return st;
        char buf[512] = {};
        DWORD n = 0;
        ReadFile(f, buf, sizeof(buf) - 1, &n, nullptr);
        CloseHandle(f);
        buf[n] = 0;
        const char* p = strstr(buf, "logging=");
        if (p) st.enabled = atoi(p + 8) != 0;
        p = strstr(buf, "keepdays=");
        if (p)
        {
            int d = atoi(p + 9);
            if (d >= 1 && d <= 365) st.keepDays = d;
        }
        return st;
    }

    inline bool SaveSettings(const Settings& st)
    {
        wchar_t pd[MAX_PATH], dir[MAX_PATH * 2], path[MAX_PATH * 2];
        ProgramData(pd, MAX_PATH);
        _snwprintf(dir, MAX_PATH * 2, L"%ls\\SimpleWebcam\\config", pd);
        dir[MAX_PATH * 2 - 1] = 0;
        CreateDirectoryW(dir, nullptr);
        _snwprintf(path, MAX_PATH * 2, L"%ls\\settings.cfg", dir);
        path[MAX_PATH * 2 - 1] = 0;
        HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) return false;
        char buf[64];
        int n = _snprintf(buf, sizeof(buf), "logging=%d\r\nkeepdays=%d\r\n", st.enabled ? 1 : 0, st.keepDays);
        DWORD w = 0;
        WriteFile(f, buf, (DWORD)n, &w, nullptr);
        CloseHandle(f);
        return true;
    }

    // Cached for a few seconds so that every log line does not read the file.
    inline bool Enabled()
    {
        static bool cached = true;
        static ULONGLONG at = 0;
        ULONGLONG now = GetTickCount64();
        if (at == 0 || now - at > 5000)
        {
            cached = LoadSettings().enabled;
            at = now ? now : 1;
        }
        return cached;
    }

    // Deletes log files older than keepDays (all of them when keepDays <= 0). Files that a running process still
    // has open cannot be deleted and are left alone. Returns the number of deleted files.
    inline int Cleanup(int keepDays)
    {
        wchar_t pd[MAX_PATH], dir[MAX_PATH * 2], pattern[MAX_PATH * 2];
        ProgramData(pd, MAX_PATH);
        _snwprintf(dir, MAX_PATH * 2, L"%ls\\SimpleWebcam\\logs", pd);
        dir[MAX_PATH * 2 - 1] = 0;
        _snwprintf(pattern, MAX_PATH * 2, L"%ls\\*.log*", dir);
        pattern[MAX_PATH * 2 - 1] = 0;
        FILETIME nowFt;
        GetSystemTimeAsFileTime(&nowFt);
        ULARGE_INTEGER now;
        now.LowPart = nowFt.dwLowDateTime;
        now.HighPart = nowFt.dwHighDateTime;
        const ULONGLONG maxAge = keepDays > 0 ? (ULONGLONG)keepDays * 24ull * 3600ull * 10000000ull : 0;
        int deleted = 0;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        do
        {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            ULARGE_INTEGER w;
            w.LowPart = fd.ftLastWriteTime.dwLowDateTime;
            w.HighPart = fd.ftLastWriteTime.dwHighDateTime;
            if (keepDays > 0 && !(now.QuadPart > w.QuadPart && now.QuadPart - w.QuadPart > maxAge)) continue;
            wchar_t full[MAX_PATH * 2];
            _snwprintf(full, MAX_PATH * 2, L"%ls\\%ls", dir, fd.cFileName);
            full[MAX_PATH * 2 - 1] = 0;
            if (DeleteFileW(full)) ++deleted;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        return deleted;
    }

    inline SRWLOCK* Lock()
    {
        static SRWLOCK lock = SRWLOCK_INIT;
        return &lock;
    }

    inline void Path(wchar_t* out, size_t cch, const wchar_t* tag)
    {
        wchar_t pd[MAX_PATH] = L"C:\\ProgramData";
        GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH);
        wchar_t exe[MAX_PATH] = L"unknown";
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        const wchar_t* name = wcsrchr(exe, L'\\');
        name = name ? name + 1 : exe;
        _snwprintf(out, cch, L"%ls\\SimpleWebcam\\logs\\%ls-%ls-%lu.log", pd, tag, name, GetCurrentProcessId());
        out[cch - 1] = 0;
    }

    inline void Write(const wchar_t* tag, const wchar_t* fmt, ...)
    {
        wchar_t msg[1024];
        va_list ap;
        va_start(ap, fmt);
        _vsnwprintf(msg, 1023, fmt, ap);
        va_end(ap);
        msg[1023] = 0;

        SYSTEMTIME st;
        GetLocalTime(&st);
        wchar_t line[1200];
        _snwprintf(line, 1199, L"%02u:%02u:%02u.%03u [%lu] %ls\r\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                   GetCurrentThreadId(), msg);
        line[1199] = 0;
        OutputDebugStringW(line);
        if (!Enabled()) return;

        AcquireSRWLockExclusive(Lock());
        wchar_t path[MAX_PATH * 2];
        Path(path, MAX_PATH * 2, tag);
        HANDLE f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE)
        {
            // one file per process run, at most about 4 MB; the previous part is kept as <name>.log.1
            LARGE_INTEGER sz = {};
            if (GetFileSizeEx(f, &sz) && sz.QuadPart > 4ll * 1024 * 1024)
            {
                CloseHandle(f);
                wchar_t old[MAX_PATH * 2 + 4];
                _snwprintf(old, MAX_PATH * 2 + 3, L"%ls.1", path);
                old[MAX_PATH * 2 + 3] = 0;
                MoveFileExW(path, old, MOVEFILE_REPLACE_EXISTING);
                f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            }
        }
        if (f != INVALID_HANDLE_VALUE)
        {
            char utf8[2400];
            int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8), nullptr, nullptr);
            if (n > 1)
            {
                DWORD written = 0;
                WriteFile(f, utf8, (DWORD)(n - 1), &written, nullptr);
            }
            CloseHandle(f);
        }
        ReleaseSRWLockExclusive(Lock());
    }
}

#define SWLOG(fmt, ...) swlog::Write(L"vcam", fmt, ##__VA_ARGS__)
#define SW_RETURN_IF_FAILED(expr)                                                     \
    do {                                                                              \
        HRESULT _hr = (expr);                                                         \
        if (FAILED(_hr)) {                                                            \
            SWLOG(L"FAILED 0x%08lX at %hs:%d: %hs", (unsigned long)_hr, __FILE__, __LINE__, #expr); \
            return _hr;                                                               \
        }                                                                             \
    } while (0)
