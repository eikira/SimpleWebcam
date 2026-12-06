// SimpleWebcam - shared frame protocol between the app (producer) and the
// virtual camera media source DLL (consumer).
//
// The media source runs inside Windows' Frame Server service (session 0,
// LOCAL SERVICE). Normal user processes cannot create "Global\" objects, but
// services can, so the DLL creates the mapping and the app opens it.
// If the app happens to run elevated it may create it itself.
//
// Version 2: frames are NV12 (Y plane, then interleaved UV plane, both with
// pitch = width), any size up to SW_MAX_PIXELS. The output size and frame
// rate of the virtual camera come from output.cfg (see SwReadOutputConfig).
#pragma once
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>

#define SW_SHARED_NAME     L"Global\\SimpleWebcam_Frames_v2"
#define SW_MAGIC           0x4D435753u  // 'SWCM'
#define SW_VERSION         2u

#define SW_MAX_WIDTH       4096u
#define SW_MAX_HEIGHT      2304u
#define SW_MAX_PIXELS      (SW_MAX_WIDTH * SW_MAX_HEIGHT)
#define SW_SLOT_BYTES      (SW_MAX_PIXELS * 3u / 2u)   // NV12
#define SW_SLOTS           3u

// SDDL for the mapping: SYSTEM, LOCAL SERVICE, Administrators, Interactive
// users and Authenticated users get full access; low-integrity label so
// any integrity level may write.
#define SW_SHARED_SDDL     L"D:(A;;GA;;;SY)(A;;GA;;;LS)(A;;GA;;;BA)(A;;GA;;;IU)(A;;GA;;;AU)S:(ML;;NW;;;LW)"

#pragma pack(push, 8)
struct SwSlot
{
    volatile LONG64 seq;        // odd while being written, even when stable
    volatile LONG64 frameId;    // producer frame counter
    volatile LONG width;        // size of the NV12 frame in this slot
    volatile LONG height;
};

struct SwHeader
{
    uint32_t magic;
    uint32_t version;
    uint32_t slotBytes;
    uint32_t slots;
    volatile LONG latest;          // index of newest complete slot, -1 = none
    volatile LONG consumerAlive;   // bumped by the DLL on every delivered frame
    volatile LONG64 producerTick;  // GetTickCount64() of last producer write
    volatile LONG64 producerPid;
    volatile LONG outWidth;        // what the virtual camera currently delivers
    volatile LONG outHeight;
    SwSlot slot[SW_SLOTS];
    uint8_t reserved[256];
};
#pragma pack(pop)

#define SW_DATA_OFFSET     4096u
#define SW_MAPPING_BYTES   ((SIZE_T)SW_DATA_OFFSET + (SIZE_T)SW_SLOTS * SW_SLOT_BYTES)

static_assert(sizeof(SwHeader) <= SW_DATA_OFFSET, "header too large");

inline uint8_t* SwSlotData(void* base, uint32_t index)
{
    return (uint8_t*)base + SW_DATA_OFFSET + (size_t)index * SW_SLOT_BYTES;
}

inline void SwInitHeader(SwHeader* h)
{
    h->magic = SW_MAGIC;
    h->version = SW_VERSION;
    h->slotBytes = SW_SLOT_BYTES;
    h->slots = SW_SLOTS;
    h->latest = -1;
}

inline bool SwHeaderValid(const SwHeader* h)
{
    return h->magic == SW_MAGIC && h->version == SW_VERSION && h->slotBytes == SW_SLOT_BYTES && h->slots == SW_SLOTS;
}

// ------------------------------------------------------------------ output config
// %ProgramData%\SimpleWebcam\config\output.cfg, one line: "width height fpsNum fpsDen".
// Written by the app (Users may modify the folder), read by the DLL when the
// virtual camera is created.

struct SwOutputConfig
{
    uint32_t width = 1280, height = 720, fpsNum = 30, fpsDen = 1;
};

inline bool SwOutputConfigValid(const SwOutputConfig& c)
{
    return c.width >= 160 && c.height >= 120 && c.width % 2 == 0 && c.height % 2 == 0 &&
           (uint64_t)c.width * c.height <= SW_MAX_PIXELS && c.width <= SW_MAX_WIDTH && c.fpsNum > 0 && c.fpsDen > 0 &&
           c.fpsNum / c.fpsDen <= 120;
}

inline void SwOutputConfigPath(wchar_t* out, size_t cch)
{
    wchar_t pd[MAX_PATH] = L"C:\\ProgramData";
    GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH);
    _snwprintf(out, cch, L"%ls\\SimpleWebcam\\config\\output.cfg", pd);
    out[cch - 1] = 0;
}

inline SwOutputConfig SwReadOutputConfig()
{
    SwOutputConfig c, def;
    wchar_t path[MAX_PATH * 2];
    SwOutputConfigPath(path, MAX_PATH * 2);
    FILE* f = _wfopen(path, L"rb");
    if (!f) return def;
    unsigned w = 0, h = 0, n = 0, d = 0;
    int got = fscanf(f, "%u %u %u %u", &w, &h, &n, &d);
    fclose(f);
    if (got != 4) return def;
    c.width = w; c.height = h; c.fpsNum = n; c.fpsDen = d;
    return SwOutputConfigValid(c) ? c : def;
}

// Written to a temp file and renamed, so the camera service never sees a half-written file.
inline bool SwWriteOutputConfig(const SwOutputConfig& c)
{
    wchar_t path[MAX_PATH * 2], tmp[MAX_PATH * 2 + 8];
    SwOutputConfigPath(path, MAX_PATH * 2);
    _snwprintf(tmp, MAX_PATH * 2 + 8, L"%ls.tmp", path);
    tmp[MAX_PATH * 2 + 7] = 0;
    FILE* f = _wfopen(tmp, L"wb");
    if (!f)
    {
        wchar_t dir[MAX_PATH * 2];
        wcscpy(dir, path);
        wchar_t* slash = wcsrchr(dir, L'\\');
        if (slash) { *slash = 0; CreateDirectoryW(dir, nullptr); }
        f = _wfopen(tmp, L"wb");
        if (!f) return false;
    }
    fprintf(f, "%u %u %u %u\r\n", c.width, c.height, c.fpsNum, c.fpsDen);
    if (fclose(f) != 0) return false;
    return MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING) != 0;
}
