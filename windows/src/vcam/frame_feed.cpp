#include "frame_feed.h"
#include <sddl.h>
#include <string.h>
#include "../common/sw_log.h"
#include "../common/tiny_font.h"

FrameFeed::FrameFeed() : m_mapping(nullptr), m_view(nullptr), m_lastOpenAttempt(0), m_counter(0), m_loggedSource(false)
{
}

FrameFeed::~FrameFeed()
{
    Close();
}

void FrameFeed::Close()
{
    if (m_view) UnmapViewOfFile(m_view);
    if (m_mapping) CloseHandle(m_mapping);
    m_view = nullptr;
    m_mapping = nullptr;
}

void FrameFeed::TryOpen()
{
    ULONGLONG now = GetTickCount64();
    if (m_view || now - m_lastOpenAttempt < 1000) return;
    m_lastOpenAttempt = now;

    bool created = false;
    HANDLE h = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SW_SHARED_NAME);
    if (!h)
    {
        // Only works with SeCreateGlobalPrivilege (Frame Server service has it).
        PSECURITY_DESCRIPTOR sd = nullptr;
        SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, FALSE };
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(SW_SHARED_SDDL, SDDL_REVISION_1, &sd, nullptr))
            sa.lpSecurityDescriptor = sd;
        h = CreateFileMappingW(INVALID_HANDLE_VALUE, sa.lpSecurityDescriptor ? &sa : nullptr, PAGE_READWRITE, 0,
                               SW_MAPPING_BYTES, SW_SHARED_NAME);
        DWORD err = GetLastError();
        if (sd) LocalFree(sd);
        if (!h)
        {
            static bool logged = false;
            if (!logged)
            {
                SWLOG(L"FrameFeed: cannot open or create shared memory (error %lu); showing test pattern", err);
                logged = true;
            }
            return;
        }
        created = (err != ERROR_ALREADY_EXISTS);
    }

    void* v = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, SW_MAPPING_BYTES);
    if (!v)
    {
        SWLOG(L"FrameFeed: MapViewOfFile failed (error %lu)", GetLastError());
        CloseHandle(h);
        return;
    }
    SwHeader* hdr = (SwHeader*)v;
    if (created || hdr->magic == 0) SwInitHeader(hdr);
    m_mapping = h;
    m_view = v;
    SWLOG(L"FrameFeed: shared memory %ls", created ? L"created" : L"opened");
}

bool FrameFeed::Fetch(uint8_t* frame, uint32_t width, uint32_t height)
{
    TryOpen();
    m_counter++;
    const size_t bytes = (size_t)width * height * 3 / 2;

    if (m_view)
    {
        SwHeader* hdr = (SwHeader*)m_view;
        hdr->outWidth = (LONG)width;
        hdr->outHeight = (LONG)height;
        LONG idx = hdr->latest;
        ULONGLONG age = GetTickCount64() - (ULONGLONG)hdr->producerTick;
        if (SwHeaderValid(hdr) && idx >= 0 && idx < (LONG)SW_SLOTS && age < 1500)
        {
            for (int attempt = 0; attempt < 3; ++attempt)
            {
                LONG64 before = hdr->slot[idx].seq;
                if (before & 1) { idx = hdr->latest; continue; }
                MemoryBarrier();
                if ((uint32_t)hdr->slot[idx].width != width || (uint32_t)hdr->slot[idx].height != height) break;
                memcpy(frame, SwSlotData(m_view, (uint32_t)idx), bytes);
                MemoryBarrier();
                if (hdr->slot[idx].seq == before)
                {
                    InterlockedIncrement(&hdr->consumerAlive);
                    if (!m_loggedSource) { SWLOG(L"FrameFeed: receiving frames from app (pid %lld)", hdr->producerPid); m_loggedSource = true; }
                    return true;
                }
                idx = hdr->latest;
            }
        }
        InterlockedIncrement(&hdr->consumerAlive);
    }

    if (m_loggedSource) { SWLOG(L"FrameFeed: app stopped sending (or different size), showing no-signal screen"); m_loggedSource = false; }
    DrawNoSignal(frame, width, height);
    return false;
}

void FrameFeed::DrawNoSignal(uint8_t* frame, uint32_t w, uint32_t h)
{
    const size_t bytes = (size_t)w * h * 3 / 2;
    if (m_noSignalW != w || m_noSignalH != h)
    {
        // Render once in BGRA, convert to NV12 and keep it.
        std::vector<uint8_t> bgra((size_t)w * h * 4);
        for (uint32_t y = 0; y < h; ++y)
        {
            uint32_t* line = (uint32_t*)(bgra.data() + (size_t)y * w * 4);
            uint32_t base = 0xFF101828 + (uint32_t)((y * 24) / h);
            for (uint32_t x = 0; x < w; ++x) line[x] = base;
        }
        const char* l1 = "SIMPLEWEBCAM";
        const char* l2 = "NO SIGNAL";
        const char* l3 = "MAKE SURE THE SIMPLEWEBCAM PROGRAM IS RUNNING";
        int s1 = (int)(w / 128) ? (int)(w / 128) : 1;
        int s2 = (int)(w / 200) ? (int)(w / 200) : 1;
        int s3 = (int)(w / 400) ? (int)(w / 400) : 1;
        int y1 = (int)h / 2 - 13 * s1;
        int y2 = y1 + 7 * s1 + 4 * s2;
        int y3 = y2 + 7 * s2 + 5 * s3;
        tinyfont::Draw(bgra.data(), w, h, w * 4, ((int)w - tinyfont::TextWidth(l1, s1)) / 2, y1, s1, l1, 0xFFFFFFFF);
        tinyfont::Draw(bgra.data(), w, h, w * 4, ((int)w - tinyfont::TextWidth(l2, s2)) / 2, y2, s2, l2, 0xFFFFFFFF);
        tinyfont::Draw(bgra.data(), w, h, w * 4, ((int)w - tinyfont::TextWidth(l3, s3)) / 2, y3, s3, l3, 0xFF9FB3C8);
        m_noSignal.resize(bytes);
        ConvertBgraToNv12(bgra.data(), m_noSignal.data(), (LONG)w, w, h);
        m_noSignalW = w;
        m_noSignalH = h;
    }
    memcpy(frame, m_noSignal.data(), bytes);
    // A moving bar in the luma plane so a frozen image is obvious.
    uint32_t barW = w / 6;
    int bar = (int)((m_counter * (w / 160 + 1)) % (ULONGLONG)(w + barW)) - (int)barW;
    for (uint32_t y = h / 8; y < h / 8 + h / 60 + 2 && y < h; ++y)
    {
        uint8_t* line = frame + (size_t)y * w;
        for (int x = bar < 0 ? 0 : bar; x < bar + (int)barW && x < (int)w; ++x) line[x] = 90;
    }
}

void CopyNv12(const uint8_t* src, uint8_t* dst, LONG dstPitch, uint32_t width, uint32_t height)
{
    if ((uint32_t)dstPitch == width)
    {
        memcpy(dst, src, (size_t)width * height * 3 / 2);
        return;
    }
    for (uint32_t y = 0; y < height * 3 / 2; ++y)
        memcpy(dst + (ptrdiff_t)y * dstPitch, src + (size_t)y * width, width);
}

void ConvertNv12ToRgb32(const uint8_t* src, uint8_t* dst, LONG dstPitch, uint32_t width, uint32_t height)
{
    const uint8_t* uvPlane = src + (size_t)width * height;
    for (uint32_t y = 0; y < height; ++y)
    {
        const uint8_t* ys = src + (size_t)y * width;
        const uint8_t* uvs = uvPlane + (size_t)(y / 2) * width;
        uint8_t* d = dst + (ptrdiff_t)y * dstPitch;
        for (uint32_t x = 0; x < width; ++x, d += 4)
        {
            int c = 298 * (ys[x] - 16);
            int u = uvs[x & ~1u] - 128, v = uvs[(x & ~1u) + 1] - 128;
            int r = (c + 409 * v + 128) >> 8;
            int g = (c - 100 * u - 208 * v + 128) >> 8;
            int b = (c + 516 * u + 128) >> 8;
            d[0] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
            d[1] = (uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g);
            d[2] = (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r);
            d[3] = 255;
        }
    }
}

// BT.601 limited range, integer math. Pitch applies to both planes; the UV
// plane follows the Y plane at dst + pitch * height (standard NV12 layout).
void ConvertBgraToNv12(const uint8_t* src, uint8_t* dst, LONG dstPitch, uint32_t width, uint32_t height)
{
    const size_t srcRow = (size_t)width * 4;
    uint8_t* yPlane = dst;
    uint8_t* uvPlane = dst + (ptrdiff_t)dstPitch * height;

    for (uint32_t y = 0; y < height; ++y)
    {
        const uint8_t* s = src + y * srcRow;
        uint8_t* d = yPlane + (ptrdiff_t)y * dstPitch;
        for (uint32_t x = 0; x < width; ++x, s += 4)
        {
            int b = s[0], g = s[1], r = s[2];
            d[x] = (uint8_t)(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
        }
    }

    for (uint32_t y = 0; y < height; y += 2)
    {
        const uint8_t* s0 = src + y * srcRow;
        const uint8_t* s1 = s0 + srcRow;
        uint8_t* d = uvPlane + (ptrdiff_t)(y / 2) * dstPitch;
        for (uint32_t x = 0; x < width; x += 2)
        {
            const uint8_t* a = s0 + x * 4;
            const uint8_t* c = s1 + x * 4;
            int b = (a[0] + a[4] + c[0] + c[4] + 2) >> 2;
            int g = (a[1] + a[5] + c[1] + c[5] + 2) >> 2;
            int r = (a[2] + a[6] + c[2] + c[6] + 2) >> 2;
            d[x] = (uint8_t)(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
            d[x + 1] = (uint8_t)(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
        }
    }
}
