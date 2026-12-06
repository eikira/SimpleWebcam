// Unicode-safe console output and HRESULT formatting.
#pragma once
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>

// GUI builds set this to receive the text (there is no console there).
inline void (*g_swOutSink)(const wchar_t*) = nullptr;

inline void Out(const wchar_t* fmt, ...)
{
    wchar_t buf[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(buf, 2047, fmt, ap);
    va_end(ap);
    buf[2047] = 0;
    if (g_swOutSink) { g_swOutSink(buf); return; }
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0, written = 0;
    if (GetConsoleMode(h, &mode))
        WriteConsoleW(h, buf, (DWORD)wcslen(buf), &written, nullptr);
    else
    {
        char utf8[6144];
        int n = WideCharToMultiByte(CP_UTF8, 0, buf, -1, utf8, sizeof(utf8), nullptr, nullptr);
        if (n > 1) WriteFile(h, utf8, (DWORD)(n - 1), &written, nullptr);
    }
}

inline void PrintHr(const wchar_t* what, HRESULT hr)
{
    wchar_t msg[512] = L"";
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, hr, 0, msg, 511, nullptr);
    for (wchar_t* p = msg; *p; ++p)
        if (*p == L'\r' || *p == L'\n') *p = L' ';
    Out(L"  %ls: 0x%08lX %ls\n", what, (unsigned long)hr, msg);
}

inline void HintForHr(HRESULT hr)
{
    switch ((unsigned long)hr)
    {
    case 0x800401F3: // CO_E_CLASSSTRING
    case 0x80040154: // REGDB_E_CLASSNOTREG
        Out(L"  -> The camera DLL is not registered. Run the SimpleWebcam setup again.\n");
        break;
    case 0x80070005: // E_ACCESSDENIED
        Out(L"  -> Windows' camera service could not load the DLL. It must sit in a folder\n"
            L"     LOCAL SERVICE can read (the setup installs it to Program Files).\n");
        break;
    default:
        Out(L"  -> Check the logs in %%ProgramData%%\\SimpleWebcam\\logs\n");
    }
}
