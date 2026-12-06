#include "convert.h"

#include <algorithm>

namespace
{
inline uint8_t Clamp8(int v) { return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v)); }

inline uint32_t Pack(int y, int u, int v)
{
    const int c = 298 * (y - 16) + 128, d = u - 128, e = v - 128;
    const int r = (c + 409 * e) >> 8, g = (c - 100 * d - 208 * e) >> 8, b = (c + 516 * d) >> 8;
    return 0xff000000u | (uint32_t)Clamp8(r) << 16 | (uint32_t)Clamp8(g) << 8 | Clamp8(b);
}

// Packed 4:2:2, two pixels per four bytes; yFirst: Y0 U Y1 V (YUYV) or U Y0 V Y1 (UYVY).
void Packed422(const uint8_t* src, int stride, int w, int h, bool yFirst, QImage& out)
{
    for (int y = 0; y < h; ++y)
    {
        const uint8_t* s = src + (size_t)y * stride;
        uint32_t* d = reinterpret_cast<uint32_t*>(out.scanLine(y));
        for (int x = 0; x + 1 < w; x += 2, s += 4)
        {
            const int y0 = yFirst ? s[0] : s[1], y1 = yFirst ? s[2] : s[3], u = yFirst ? s[1] : s[0], v = yFirst ? s[3] : s[2];
            d[x] = Pack(y0, u, v);
            d[x + 1] = Pack(y1, u, v);
        }
    }
}

// Planar 4:2:0 with separate U and V planes (I420) or one interleaved UV plane (NV12).
void Planar420(const uint8_t* src, int stride, int w, int h, bool nv12, QImage& out)
{
    const uint8_t* yp = src;
    const uint8_t* c0 = src + (size_t)stride * h;
    const int cstride = nv12 ? stride : stride / 2;
    const uint8_t* up = c0;
    const uint8_t* vp = c0 + (size_t)cstride * (h / 2);
    for (int y = 0; y < h; ++y)
    {
        uint32_t* d = reinterpret_cast<uint32_t*>(out.scanLine(y));
        const uint8_t* yr = yp + (size_t)y * stride;
        const int cy = y / 2;
        for (int x = 0; x < w; ++x)
        {
            int u, v;
            if (nv12)
            {
                const uint8_t* uv = c0 + (size_t)cy * cstride + (x & ~1);
                u = uv[0];
                v = uv[1];
            }
            else
            {
                u = up[(size_t)cy * cstride + x / 2];
                v = vp[(size_t)cy * cstride + x / 2];
            }
            d[x] = Pack(yr[x], u, v);
        }
    }
}

void Rgb24(const uint8_t* src, int stride, int w, int h, bool bgr, QImage& out)
{
    for (int y = 0; y < h; ++y)
    {
        const uint8_t* s = src + (size_t)y * stride;
        uint32_t* d = reinterpret_cast<uint32_t*>(out.scanLine(y));
        for (int x = 0; x < w; ++x, s += 3)
            d[x] = 0xff000000u | (bgr ? (uint32_t)s[2] << 16 | (uint32_t)s[1] << 8 | s[0] : (uint32_t)s[0] << 16 | (uint32_t)s[1] << 8 | s[2]);
    }
}
} // namespace

bool CanConvert(uint32_t f)
{
    return f == fcc::YUYV || f == fcc::UYVY || f == fcc::NV12 || f == fcc::I420 || f == fcc::MJPG || f == fcc::RGB24 || f == fcc::BGR24;
}

QString FourccName(uint32_t f)
{
    if (f == fcc::I420) return QStringLiteral("I420");
    char s[5] = { char(f & 255), char((f >> 8) & 255), char((f >> 16) & 255), char((f >> 24) & 255), 0 };
    return QString::fromLatin1(s);
}

bool ToRgb32(uint32_t f, const uint8_t* data, size_t size, int w, int h, int stride, QImage& out)
{
    if (!data || w < 2 || h < 2) return false;
    if (f == fcc::MJPG)
    {
        QImage img;
        if (!img.loadFromData(data, (uint)size, "JPEG")) return false;
        out = img.format() == QImage::Format_RGB32 ? img : img.convertToFormat(QImage::Format_RGB32);
        return !out.isNull();
    }
    size_t bpp = 0; // bytes per line of the first plane when tightly packed, and the total size expected
    size_t need = 0;
    switch (f)
    {
    case fcc::YUYV:
    case fcc::UYVY: bpp = (size_t)w * 2; need = (stride ? (size_t)stride : bpp) * h; break;
    case fcc::NV12:
    case fcc::I420: bpp = (size_t)w; need = (stride ? (size_t)stride : bpp) * h * 3 / 2; break;
    case fcc::RGB24:
    case fcc::BGR24: bpp = (size_t)w * 3; need = (stride ? (size_t)stride : bpp) * h; break;
    default: return false;
    }
    if (!stride) stride = (int)bpp;
    if (size < need) return false;
    if (out.size() != QSize(w, h) || out.format() != QImage::Format_RGB32) out = QImage(w, h, QImage::Format_RGB32);
    switch (f)
    {
    case fcc::YUYV: Packed422(data, stride, w, h, true, out); break;
    case fcc::UYVY: Packed422(data, stride, w, h, false, out); break;
    case fcc::NV12: Planar420(data, stride, w, h, true, out); break;
    case fcc::I420: Planar420(data, stride, w, h, false, out); break;
    case fcc::RGB24: Rgb24(data, stride, w, h, false, out); break;
    default: Rgb24(data, stride, w, h, true, out); break;
    }
    return true;
}

void Rgb32ToYuyv(const QImage& src, uint8_t* dst)
{
    const int w = src.width(), h = src.height();
    for (int y = 0; y < h; ++y)
    {
        const uint32_t* s = reinterpret_cast<const uint32_t*>(src.constScanLine(y));
        uint8_t* d = dst + (size_t)y * w * 2;
        for (int x = 0; x + 1 < w; x += 2, d += 4)
        {
            const int r0 = (s[x] >> 16) & 255, g0 = (s[x] >> 8) & 255, b0 = s[x] & 255;
            const int r1 = (s[x + 1] >> 16) & 255, g1 = (s[x + 1] >> 8) & 255, b1 = s[x + 1] & 255;
            const int ra = (r0 + r1) >> 1, ga = (g0 + g1) >> 1, ba = (b0 + b1) >> 1;
            d[0] = (uint8_t)(((66 * r0 + 129 * g0 + 25 * b0 + 128) >> 8) + 16);
            d[1] = Clamp8(((-38 * ra - 74 * ga + 112 * ba + 128) >> 8) + 128);
            d[2] = (uint8_t)(((66 * r1 + 129 * g1 + 25 * b1 + 128) >> 8) + 16);
            d[3] = Clamp8(((112 * ra - 94 * ga - 18 * ba + 128) >> 8) + 128);
        }
    }
}
