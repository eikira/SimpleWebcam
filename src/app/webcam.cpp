#include "webcam.h"
#include <d3d10.h>
#include <algorithm>
#include <string.h>
#include <wchar.h>
#include "../common/sw_log.h"

#define APPLOG(fmt, ...) swlog::Write(L"app", fmt, ##__VA_ARGS__)

template <class T> static void SafeRelease(T*& p)
{
    if (p) { p->Release(); p = nullptr; }
}

HRESULT EnumerateCameras(std::vector<CameraInfo>& out)
{
    out.clear();
    IMFAttributes* attr = nullptr;
    HRESULT hr = MFCreateAttributes(&attr, 1);
    if (FAILED(hr)) return hr;
    attr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    hr = MFEnumDeviceSources(attr, &devices, &count);
    attr->Release();
    if (FAILED(hr)) return hr;
    for (UINT32 i = 0; i < count; ++i)
    {
        WCHAR* name = nullptr;
        WCHAR* link = nullptr;
        UINT32 len = 0;
        devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME, &name, &len);
        devices[i]->GetAllocatedString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, &len);
        if (name && link && _wcsicmp(name, L"SimpleWebcam") != 0)
            out.push_back({ name, link });
        CoTaskMemFree(name);
        CoTaskMemFree(link);
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    return S_OK;
}

std::wstring SubtypeName(const GUID& g)
{
    if (g == MFVideoFormat_NV12) return L"NV12";
    if (g == MFVideoFormat_YUY2) return L"YUY2";
    if (g == MFVideoFormat_MJPG) return L"MJPG";
    if (g == MFVideoFormat_RGB32) return L"RGB32";
    if (g == MFVideoFormat_RGB24) return L"RGB24";
    if (g == MFVideoFormat_H264) return L"H264";
    if (g == MFVideoFormat_I420) return L"I420";
    wchar_t buf[16];
    DWORD f = g.Data1;
    if (f > 0x20202020)
    {
        swprintf(buf, 16, L"%lc%lc%lc%lc", (wchar_t)(f & 0xFF), (wchar_t)((f >> 8) & 0xFF), (wchar_t)((f >> 16) & 0xFF),
                 (wchar_t)((f >> 24) & 0xFF));
        return buf;
    }
    return L"?";
}

// Pixel format preference: uncompressed NV12 is best (no conversion), then
// YUY2, then MJPG (needs decoding, lossy). H.264 needs another pipeline.
static int FormatRank(const GUID& g)
{
    if (g == MFVideoFormat_NV12) return 3;
    if (g == MFVideoFormat_YUY2) return 2;
    if (g == MFVideoFormat_MJPG) return 1;
    if (g == MFVideoFormat_H264 || g == MFVideoFormat_H265 || g == MFVideoFormat_HEVC) return -1;
    return 0;
}

// Automatic choice: 1920x1080 at >= 30 fps if possible.
static double ScoreMode(const CameraMode& m)
{
    if (FormatRank(m.subtype) < 0) return -1;
    double fps = m.Fps();
    double score = (fps >= 29.0) ? 1000 : fps * 20;
    if (fps > 31) score -= 5; // 60 fps costs more and most apps take 30
    double pixels = (double)m.width * m.height;
    double target = 1920.0 * 1080.0;
    if (pixels >= target) score += 500 - (pixels - target) / target * 50;
    else score += 500 * pixels / target - 100;
    return score + FormatRank(m.subtype) * 10;
}

static void FitInside(UINT32 sw, UINT32 sh, UINT32 dw, UINT32 dh, UINT32& fw, UINT32& fh, UINT32& ox, UINT32& oy)
{
    fw = dw;
    fh = sw ? (UINT32)(((uint64_t)sh * dw / sw) & ~1ull) : dh;
    if (fh > dh || fh == 0)
    {
        fh = dh;
        fw = sh ? (UINT32)(((uint64_t)sw * dh / sh) & ~1ull) : dw;
        if (fw > dw || fw == 0) fw = dw;
    }
    ox = ((dw - fw) / 2) & ~1u;
    oy = ((dh - fh) / 2) & ~1u;
}

void WebcamCapture::ReleaseReader()
{
    SafeRelease(m_reader);
}

void WebcamCapture::Close()
{
    ReleaseReader();
    SafeRelease(m_nativeType);
    if (m_source) { m_source->Shutdown(); SafeRelease(m_source); }
    SafeRelease(m_devManager);
    SafeRelease(m_device);
    m_path = PipelinePath::None;
}

static HRESULT CreateD3DManager(ID3D11Device** devOut, IMFDXGIDeviceManager** mgrOut, UINT* token)
{
    static const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                                D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3 };
    ID3D11Device* dev = nullptr;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                   D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels,
                                   ARRAYSIZE(levels), D3D11_SDK_VERSION, &dev, nullptr, nullptr);
    if (FAILED(hr)) return hr;
    ID3D10Multithread* mt = nullptr;
    if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D10Multithread), (void**)&mt)))
    {
        mt->SetMultithreadProtected(TRUE);
        mt->Release();
    }
    IMFDXGIDeviceManager* mgr = nullptr;
    hr = MFCreateDXGIDeviceManager(token, &mgr);
    if (SUCCEEDED(hr)) hr = mgr->ResetDevice(dev, *token);
    if (FAILED(hr)) { SafeRelease(mgr); dev->Release(); return hr; }
    *devOut = dev;
    *mgrOut = mgr;
    return S_OK;
}

HRESULT WebcamCapture::CreateReader(bool useGpu)
{
    ReleaseReader();
    IMFAttributes* ra = nullptr;
    HRESULT hr = MFCreateAttributes(&ra, 4);
    if (FAILED(hr)) return hr;
    ra->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN, TRUE); // keep the source for the next try
    ra->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);           // hardware MJPEG decoders
    if (m_path != PipelinePath::Manual) ra->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    if (useGpu && m_devManager) ra->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, m_devManager);
    hr = MFCreateSourceReaderFromMediaSource(m_source, ra, &m_reader);
    ra->Release();
    return hr;
}

HRESULT WebcamCapture::Open(const std::wstring& symlink, const CameraMode* want, UINT32 outW, UINT32 outH)
{
    Close();
    m_outW = outW;
    m_outH = outH;

    IMFAttributes* attr = nullptr;
    HRESULT hr = MFCreateAttributes(&attr, 2);
    if (SUCCEEDED(hr)) hr = attr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (SUCCEEDED(hr)) hr = attr->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, symlink.c_str());
    if (SUCCEEDED(hr)) hr = MFCreateDeviceSource(attr, &m_source);
    if (attr) attr->Release();
    if (FAILED(hr)) { APPLOG(L"MFCreateDeviceSource failed 0x%08lX", (unsigned long)hr); Close(); return hr; }

    // List the native modes and pick one (plain reader, only to query).
    m_path = PipelinePath::Manual;
    hr = CreateReader(false);
    if (FAILED(hr)) { APPLOG(L"MFCreateSourceReaderFromMediaSource failed 0x%08lX", (unsigned long)hr); Close(); return hr; }
    const DWORD stream = (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM;
    IMFMediaType* best = nullptr;
    IMFMediaType* bestWanted = nullptr;
    double bestScore = -1e9, bestWantedScore = -1e9;
    CameraMode bestMode, bestWantedMode;
    m_modes.clear();
    for (DWORD i = 0;; ++i)
    {
        IMFMediaType* t = nullptr;
        if (FAILED(m_reader->GetNativeMediaType(stream, i, &t))) break;
        CameraMode m;
        t->GetGUID(MF_MT_SUBTYPE, &m.subtype);
        MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &m.width, &m.height);
        MFGetAttributeRatio(t, MF_MT_FRAME_RATE, &m.fpsNum, &m.fpsDen);
        double s = ScoreMode(m);
        APPLOG(L"  mode %lu: %ls %ux%u @ %.2f fps", i, SubtypeName(m.subtype).c_str(), m.width, m.height, m.Fps());
        if (s >= 0 && m.width && m.height && m.width % 2 == 0 && m.height % 2 == 0)
        {
            bool dup = false;
            for (auto& e : m_modes)
                if (e.SameSizeAndRate(m))
                {
                    dup = true;
                    if (FormatRank(m.subtype) > FormatRank(e.subtype)) e.subtype = m.subtype;
                    break;
                }
            if (!dup) m_modes.push_back(m);
            if (want && want->width && m.SameSizeAndRate(*want) && s > bestWantedScore)
            {
                SafeRelease(bestWanted);
                bestWanted = t;
                t->AddRef();
                bestWantedScore = s;
                bestWantedMode = m;
            }
            if (s > bestScore)
            {
                SafeRelease(best);
                best = t;
                t->AddRef();
                bestScore = s;
                bestMode = m;
            }
        }
        t->Release();
    }
    std::sort(m_modes.begin(), m_modes.end(), [](const CameraMode& a, const CameraMode& b) {
        uint64_t pa = (uint64_t)a.width * a.height, pb = (uint64_t)b.width * b.height;
        if (pa != pb) return pa > pb;
        return a.Fps() > b.Fps();
    });
    if (!best) { SafeRelease(bestWanted); Close(); return MF_E_INVALIDMEDIATYPE; }
    m_autoMode = bestMode;
    if (bestWanted)
    {
        best->Release();
        best = bestWanted;
        bestMode = bestWantedMode;
    }
    m_nativeType = best;
    m_mode = bestMode;
    FitInside(m_mode.width, m_mode.height, m_outW, m_outH, m_fitW, m_fitH, m_offX, m_offY);

    // Try: GPU video processor, CPU video processor, then our own scaler on native NV12.
    if (FAILED(CreateD3DManager(&m_device, &m_devManager, &m_resetToken)))
        APPLOG(L"No Direct3D 11 device, using the CPU");
    const PipelinePath order[3] = { PipelinePath::Gpu, PipelinePath::Cpu, PipelinePath::Manual };
    hr = E_FAIL;
    for (PipelinePath p : order)
    {
        if (p == PipelinePath::Gpu && !m_devManager) continue;
        if (p == PipelinePath::Manual && m_mode.subtype != MFVideoFormat_NV12) continue;
        m_path = p;
        hr = CreateReader(p == PipelinePath::Gpu);
        if (SUCCEEDED(hr)) hr = m_reader->SetCurrentMediaType(stream, nullptr, m_nativeType);
        UINT32 rw = p == PipelinePath::Manual ? m_mode.width : m_fitW;
        UINT32 rh = p == PipelinePath::Manual ? m_mode.height : m_fitH;
        IMFMediaType* outType = nullptr;
        if (SUCCEEDED(hr)) hr = MFCreateMediaType(&outType);
        if (SUCCEEDED(hr))
        {
            outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
            MFSetAttributeSize(outType, MF_MT_FRAME_SIZE, rw, rh);
            MFSetAttributeRatio(outType, MF_MT_FRAME_RATE, m_mode.fpsNum, m_mode.fpsDen);
            MFSetAttributeRatio(outType, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            hr = m_reader->SetCurrentMediaType(stream, nullptr, outType);
            outType->Release();
        }
        if (SUCCEEDED(hr))
        {
            m_reader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
            m_reader->SetStreamSelection(stream, TRUE);
            m_readerW = rw;
            m_readerH = rh;
            break;
        }
        APPLOG(L"Pipeline %ls not available (0x%08lX)",
               p == PipelinePath::Gpu ? L"GPU" : p == PipelinePath::Cpu ? L"CPU" : L"manual", (unsigned long)hr);
        ReleaseReader();
    }
    if (FAILED(hr)) { Close(); return hr; }
    APPLOG(L"Camera opened: %ls %ux%u @ %.2f fps -> NV12 %ux%u in %ux%u via %ls", SubtypeName(m_mode.subtype).c_str(),
           m_mode.width, m_mode.height, m_mode.Fps(), m_fitW, m_fitH, m_outW, m_outH,
           m_path == PipelinePath::Gpu ? L"GPU" : m_path == PipelinePath::Cpu ? L"CPU" : L"manual scaler");
    return S_OK;
}

// Bilinear NV12 -> NV12 (fitted area of dst), used only by the manual path.
static void ScaleNv12(const uint8_t* sy, const uint8_t* suv, LONG spitch, UINT32 sw, UINT32 sh, uint8_t* dy, uint8_t* duv,
                      UINT32 dpitch, UINT32 dw, UINT32 dh)
{
    auto plane = [](const uint8_t* s, LONG sp, UINT32 sw, UINT32 sh, uint8_t* d, UINT32 dp, UINT32 dw, UINT32 dh, int comps) {
        const uint32_t xStep = (uint32_t)(((uint64_t)(sw - 1) << 16) / (dw > 1 ? dw - 1 : 1));
        const uint32_t yStep = (uint32_t)(((uint64_t)(sh - 1) << 16) / (dh > 1 ? dh - 1 : 1));
        for (UINT32 y = 0; y < dh; ++y)
        {
            uint32_t fy = y * yStep;
            UINT32 y0 = fy >> 16, y1 = y0 + 1 < sh ? y0 + 1 : y0;
            uint32_t wy = (fy >> 8) & 0xFF;
            const uint8_t* r0 = s + (ptrdiff_t)y0 * sp;
            const uint8_t* r1 = s + (ptrdiff_t)y1 * sp;
            uint8_t* o = d + (size_t)y * dp;
            for (UINT32 x = 0; x < dw; ++x)
            {
                uint32_t fx = x * xStep;
                UINT32 x0 = fx >> 16, x1 = x0 + 1 < sw ? x0 + 1 : x0;
                uint32_t wx = (fx >> 8) & 0xFF;
                for (int c = 0; c < comps; ++c)
                {
                    uint32_t a = r0[x0 * comps + c], b = r0[x1 * comps + c], e = r1[x0 * comps + c], f = r1[x1 * comps + c];
                    uint32_t top = a * (256 - wx) + b * wx, bot = e * (256 - wx) + f * wx;
                    o[x * comps + c] = (uint8_t)((top * (256 - wy) + bot * wy) >> 16);
                }
            }
        }
    };
    plane(sy, spitch, sw, sh, dy, dpitch, dw, dh, 1);
    plane(suv, spitch, sw / 2, sh / 2, duv, dpitch, dw / 2, dh / 2, 2);
}

HRESULT WebcamCapture::ReadFrame(uint8_t* dst)
{
    if (!m_reader) return E_UNEXPECTED;
    DWORD flags = 0;
    LONGLONG ts = 0;
    IMFSample* sample = nullptr;
    HRESULT hr = m_reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &sample);
    if (FAILED(hr)) return hr;
    if (flags & MF_SOURCE_READERF_ERROR) { SafeRelease(sample); return E_FAIL; }
    if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { SafeRelease(sample); return MF_E_END_OF_STREAM; }
    if (!sample) return S_FALSE;

    IMFMediaBuffer* buf = nullptr;
    hr = sample->ConvertToContiguousBuffer(&buf);
    if (FAILED(hr)) hr = sample->GetBufferByIndex(0, &buf);
    sample->Release();
    if (FAILED(hr)) return S_FALSE;

    BYTE* scan0 = nullptr;
    LONG pitch = 0;
    DWORD len = 0;
    IMF2DBuffer2* b2 = nullptr;
    IMF2DBuffer* b1 = nullptr;
    bool locked2 = false, locked1 = false, locked0 = false;
    if (SUCCEEDED(buf->QueryInterface(__uuidof(IMF2DBuffer2), (void**)&b2)))
    {
        BYTE* start = nullptr;
        locked2 = SUCCEEDED(b2->Lock2DSize(MF2DBuffer_LockFlags_Read, &scan0, &pitch, &start, &len));
        if (locked2) len -= (DWORD)(scan0 - start);
    }
    if (!locked2 && SUCCEEDED(buf->QueryInterface(__uuidof(IMF2DBuffer), (void**)&b1)))
    {
        locked1 = SUCCEEDED(b1->Lock2D(&scan0, &pitch));
        DWORD cur = 0;
        buf->GetCurrentLength(&cur);
        len = cur;
    }
    if (!locked2 && !locked1)
    {
        DWORD maxLen = 0;
        locked0 = SUCCEEDED(buf->Lock(&scan0, &maxLen, &len));
        pitch = (LONG)m_readerW;
    }
    hr = S_FALSE;
    if ((locked0 || locked1 || locked2) && pitch > 0)
    {
        // The UV plane follows the Y plane; GPU surfaces may have extra rows.
        UINT32 planeRows = m_readerH;
        if (len >= (DWORD)pitch * m_readerH * 3 / 2)
        {
            UINT32 rows = (UINT32)(len / (DWORD)pitch) * 2 / 3;
            if (rows >= m_readerH && rows - m_readerH < 64) planeRows = rows & ~1u;
        }
        if (len >= (DWORD)pitch * planeRows + (DWORD)pitch * (m_readerH / 2) - (DWORD)pitch + m_readerW)
        {
            const uint8_t* sy = scan0;
            const uint8_t* suv = scan0 + (size_t)pitch * planeRows;
            uint8_t* dy = dst;
            uint8_t* duv = dst + (size_t)m_outW * m_outH;

            // Black bars (only when the aspect ratio differs).
            if (m_fitW != m_outW || m_fitH != m_outH)
            {
                for (UINT32 y = 0; y < m_outH; ++y)
                {
                    uint8_t* row = dy + (size_t)y * m_outW;
                    if (y < m_offY || y >= m_offY + m_fitH) memset(row, 16, m_outW);
                    else { memset(row, 16, m_offX); memset(row + m_offX + m_fitW, 16, m_outW - m_offX - m_fitW); }
                }
                for (UINT32 y = 0; y < m_outH / 2; ++y)
                {
                    uint8_t* row = duv + (size_t)y * m_outW;
                    if (y < m_offY / 2 || y >= (m_offY + m_fitH) / 2) memset(row, 128, m_outW);
                    else { memset(row, 128, m_offX); memset(row + m_offX + m_fitW, 128, m_outW - m_offX - m_fitW); }
                }
            }
            uint8_t* fy = dy + (size_t)m_offY * m_outW + m_offX;
            uint8_t* fuv = duv + (size_t)(m_offY / 2) * m_outW + m_offX;
            if (m_path == PipelinePath::Manual && (m_readerW != m_fitW || m_readerH != m_fitH))
                ScaleNv12(sy, suv, pitch, m_readerW, m_readerH, fy, fuv, m_outW, m_fitW, m_fitH);
            else
            {
                for (UINT32 y = 0; y < m_fitH; ++y) memcpy(fy + (size_t)y * m_outW, sy + (size_t)y * pitch, m_fitW);
                for (UINT32 y = 0; y < m_fitH / 2; ++y) memcpy(fuv + (size_t)y * m_outW, suv + (size_t)y * pitch, m_fitW);
            }
            hr = S_OK;
        }
    }
    if (locked2) b2->Unlock2D();
    if (locked1) b1->Unlock2D();
    if (locked0) buf->Unlock();
    SafeRelease(b2);
    SafeRelease(b1);
    buf->Release();
    return hr;
}
