// Producer side of the shared frame protocol (used by the app).
#pragma once
#include <windows.h>
#include <sddl.h>
#include "../../include/sw_shared.h"

class SwProducer
{
public:
    ~SwProducer()
    {
        if (m_view) UnmapViewOfFile(m_view);
        if (m_map) CloseHandle(m_map);
    }

    bool Connected() const { return m_view != nullptr; }
    bool CreatedHere() const { return m_createdHere; }
    bool FormatMismatch() const { return m_mismatch; }

    // Opens the mapping created by the camera service (or creates it when
    // running elevated). Cheap to call every frame.
    bool TryConnect()
    {
        if (m_view) return true;
        HANDLE h = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, SW_SHARED_NAME);
        bool created = false;
        if (!h)
        {
            PSECURITY_DESCRIPTOR sd = nullptr;
            SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, FALSE };
            if (ConvertStringSecurityDescriptorToSecurityDescriptorW(SW_SHARED_SDDL, SDDL_REVISION_1, &sd, nullptr))
                sa.lpSecurityDescriptor = sd;
            h = CreateFileMappingW(INVALID_HANDLE_VALUE, sd ? &sa : nullptr, PAGE_READWRITE, 0, SW_MAPPING_BYTES, SW_SHARED_NAME);
            created = h && GetLastError() != ERROR_ALREADY_EXISTS;
            if (sd) LocalFree(sd);
            if (!h) return false;
        }
        void* v = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, SW_MAPPING_BYTES);
        if (!v) { CloseHandle(h); return false; }
        SwHeader* hdr = (SwHeader*)v;
        if (created || hdr->magic == 0) SwInitHeader(hdr);
        if (!SwHeaderValid(hdr))
        {
            m_mismatch = true;
            UnmapViewOfFile(v);
            CloseHandle(h);
            return false;
        }
        m_map = h;
        m_view = v;
        m_createdHere = created;
        return true;
    }

    // Returns the slot to write the next NV12 frame into (up to SW_SLOT_BYTES,
    // pitch = width), or nullptr when not connected. Must be followed by EndFrame.
    uint8_t* BeginFrame()
    {
        if (!m_view) return nullptr;
        SwHeader* hdr = (SwHeader*)m_view;
        LONG next = (hdr->latest + 1) % (LONG)SW_SLOTS;
        if (next < 0) next = 0;
        m_writing = next;
        InterlockedIncrement64(&hdr->slot[next].seq); // odd: writing
        return SwSlotData(m_view, (uint32_t)next);
    }

    void EndFrame(ULONGLONG frameId, uint32_t width, uint32_t height)
    {
        if (!m_view || m_writing < 0) return;
        SwHeader* hdr = (SwHeader*)m_view;
        hdr->slot[m_writing].frameId = (LONG64)frameId;
        hdr->slot[m_writing].width = (LONG)width;
        hdr->slot[m_writing].height = (LONG)height;
        InterlockedIncrement64(&hdr->slot[m_writing].seq); // even: done
        InterlockedExchange(&hdr->latest, m_writing);
        InterlockedExchange64(&hdr->producerTick, (LONG64)GetTickCount64());
        InterlockedExchange64(&hdr->producerPid, (LONG64)GetCurrentProcessId());
        m_writing = -1;
    }

    // Ends a BeginFrame without publishing (no frame was written).
    void AbortFrame()
    {
        if (!m_view || m_writing < 0) return;
        InterlockedIncrement64(&((SwHeader*)m_view)->slot[m_writing].seq);
        m_writing = -1;
    }

    LONG ConsumerCount() const { return m_view ? ((SwHeader*)m_view)->consumerAlive : 0; }
    // Size the virtual camera currently delivers (0 until it delivered a frame).
    void OutputSize(uint32_t& w, uint32_t& h) const
    {
        w = m_view ? (uint32_t)((SwHeader*)m_view)->outWidth : 0;
        h = m_view ? (uint32_t)((SwHeader*)m_view)->outHeight : 0;
    }

private:
    HANDLE m_map = nullptr;
    void* m_view = nullptr;
    LONG m_writing = -1;
    bool m_createdHere = false;
    bool m_mismatch = false;
};
