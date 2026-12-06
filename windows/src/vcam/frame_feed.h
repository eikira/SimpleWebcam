#pragma once
#include <windows.h>
#include <stdint.h>
#include <vector>
#include "../../include/sw_shared.h"

// Reads the newest NV12 frame published by the SimpleWebcam app through
// shared memory, or renders a "no signal" pattern when there is none.
class FrameFeed
{
public:
    FrameFeed();
    ~FrameFeed();

    // Fills `frame` (width * height * 3 / 2 bytes, NV12, pitch = width).
    // Returns true when the data came from the app, false when the fallback
    // pattern was drawn (no app, or the app sends a different size).
    bool Fetch(uint8_t* frame, uint32_t width, uint32_t height);

private:
    void TryOpen();
    void Close();
    void DrawNoSignal(uint8_t* frame, uint32_t width, uint32_t height);

    std::vector<uint8_t> m_noSignal; // cached NV12 pattern
    uint32_t m_noSignalW = 0, m_noSignalH = 0;

    HANDLE m_mapping;
    void* m_view;
    ULONGLONG m_lastOpenAttempt;
    ULONGLONG m_counter;
    bool m_loggedSource;
};

// Pixel format conversion into MF buffers (pitch may differ from width).
void ConvertBgraToNv12(const uint8_t* src, uint8_t* dst, LONG dstPitch, uint32_t width, uint32_t height);
// src: NV12 with pitch = width. dst: NV12 with dstPitch (UV plane at dst + dstPitch * height).
void CopyNv12(const uint8_t* src, uint8_t* dst, LONG dstPitch, uint32_t width, uint32_t height);
// src: NV12 with pitch = width. dst: RGB32 (BGRX) rows with dstPitch.
void ConvertNv12ToRgb32(const uint8_t* src, uint8_t* dst, LONG dstPitch, uint32_t width, uint32_t height);
