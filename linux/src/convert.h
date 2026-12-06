// Pixel format conversion between what webcams deliver and what the pipeline needs.
//   camera format  -> RGB32 (QImage::Format_RGB32)  for blending the overlay
//   RGB32          -> YUYV                          for the virtual camera (v4l2loopback)
// YUV is BT.601, limited range, which is what UVC cameras and every video app assume.
#pragma once
#include <QImage>
#include <QString>
#include <cstddef>
#include <cstdint>

constexpr uint32_t Fourcc(char a, char b, char c, char d)
{
    return uint32_t(uint8_t(a)) | uint32_t(uint8_t(b)) << 8 | uint32_t(uint8_t(c)) << 16 | uint32_t(uint8_t(d)) << 24;
}

namespace fcc
{
constexpr uint32_t YUYV = Fourcc('Y', 'U', 'Y', 'V');
constexpr uint32_t UYVY = Fourcc('U', 'Y', 'V', 'Y');
constexpr uint32_t NV12 = Fourcc('N', 'V', '1', '2');
constexpr uint32_t I420 = Fourcc('Y', 'U', '1', '2');
constexpr uint32_t MJPG = Fourcc('M', 'J', 'P', 'G');
constexpr uint32_t RGB24 = Fourcc('R', 'G', 'B', '3');
constexpr uint32_t BGR24 = Fourcc('B', 'G', 'R', '3');
} // namespace fcc

bool CanConvert(uint32_t fourcc);
QString FourccName(uint32_t fourcc);

// stride = bytes per line of the first plane (0 = tightly packed). Returns false when the data is unusable.
bool ToRgb32(uint32_t fourcc, const uint8_t* data, size_t size, int w, int h, int stride, QImage& out);

// src must be Format_RGB32 with an even width; dst holds w * h * 2 bytes.
void Rgb32ToYuyv(const QImage& src, uint8_t* dst);
