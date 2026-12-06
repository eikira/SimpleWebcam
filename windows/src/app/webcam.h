// Physical webcam enumeration and capture (Media Foundation source reader).
//
// The camera's native format (NV12 / YUY2 / MJPG) is decoded, scaled and
// converted to NV12 at the output size by the source reader's video
// processor, on the GPU (Direct3D 11) when possible. Frames come out ready to
// be copied into the shared memory slot.
#pragma once
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <d3d11.h>
#include <stdint.h>
#include <string>
#include <vector>

struct CameraInfo
{
    std::wstring name;
    std::wstring symlink;
};

// Lists video capture devices, leaving out our own virtual camera.
HRESULT EnumerateCameras(std::vector<CameraInfo>& out);

struct CameraMode
{
    UINT32 width = 0, height = 0, fpsNum = 0, fpsDen = 1;
    GUID subtype = GUID_NULL;
    double Fps() const { return fpsDen ? (double)fpsNum / fpsDen : 0; }
    bool SameSizeAndRate(const CameraMode& o) const
    {
        double d = Fps() - o.Fps();
        return width == o.width && height == o.height && d > -0.01 && d < 0.01;
    }
};

std::wstring SubtypeName(const GUID& g);

enum class PipelinePath { None, Gpu, Cpu, Manual };

class WebcamCapture
{
public:
    ~WebcamCapture() { Close(); }

    // want: a mode from Modes() (size + frame rate), or nullptr / width 0 for automatic.
    // outW x outH: size of the frames handed to ReadFrame (the virtual camera's size).
    HRESULT Open(const std::wstring& symlink, const CameraMode* want, UINT32 outW, UINT32 outH);
    void Close();
    bool IsOpen() const { return m_reader != nullptr; }
    const CameraMode& Mode() const { return m_mode; }
    const CameraMode& AutoMode() const { return m_autoMode; }
    PipelinePath Path() const { return m_path; }
    // Distinct size/frame-rate combinations (best pixel format each), largest first.
    const std::vector<CameraMode>& Modes() const { return m_modes; }

    // Blocks until the next camera frame. Writes an NV12 frame of outW x outH
    // (pitch = outW, black bars if the aspect ratio differs) into dst.
    // Returns S_OK with a frame, S_FALSE without one, or an error.
    HRESULT ReadFrame(uint8_t* dst);

private:
    HRESULT CreateReader(bool useGpu);
    void ReleaseReader();

    IMFMediaSource* m_source = nullptr;
    IMFSourceReader* m_reader = nullptr;
    ID3D11Device* m_device = nullptr;
    IMFDXGIDeviceManager* m_devManager = nullptr;
    UINT m_resetToken = 0;

    CameraMode m_mode, m_autoMode;
    std::vector<CameraMode> m_modes;
    IMFMediaType* m_nativeType = nullptr;
    PipelinePath m_path = PipelinePath::None;

    UINT32 m_outW = 0, m_outH = 0;      // full output frame
    UINT32 m_fitW = 0, m_fitH = 0;      // picture inside it (aspect kept)
    UINT32 m_offX = 0, m_offY = 0;
    UINT32 m_readerW = 0, m_readerH = 0; // what the reader delivers
    std::vector<uint8_t> m_scratch;      // manual path: native NV12 copy
};
