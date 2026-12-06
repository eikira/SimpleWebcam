// Webcams through Video4Linux2: list them, list their modes, capture frames.
#pragma once
#include <QImage>
#include <QList>
#include <QString>
#include <atomic>
#include <functional>
#include <thread>

struct CamInfo
{
    QString path;   // /dev/video0
    QString name;   // card name
    QString busInfo; // stable while the camera stays in the same USB port
    QString Key() const { return name + QLatin1Char('|') + busInfo; }
};

struct CamMode
{
    uint32_t fourcc = 0;
    int width = 0, height = 0;
    int fpsNum = 1, fpsDen = 30; // frame interval = fpsNum / fpsDen seconds -> fps = fpsDen / fpsNum
    double Fps() const { return fpsNum > 0 ? double(fpsDen) / fpsNum : 0; }
    QString Label() const;       // "1920 x 1080, 30 fps . MJPG"
    QString Key() const;         // stable text for saving
    bool operator==(const CamMode& o) const { return fourcc == o.fourcc && width == o.width && height == o.height && fpsNum == o.fpsNum && fpsDen == o.fpsDen; }
};

// Capture devices (not metadata nodes, not our own virtual camera).
QList<CamInfo> ListCameras();
// Modes SimpleWebcam can convert, best first.
QList<CamMode> ListModes(const QString& path);

class CameraCapture
{
public:
    using FrameFn = std::function<void(const QImage&)>;

    ~CameraCapture() { Stop(); }
    // Starts the capture thread. Returns false (with Error()) when the device cannot be opened or set up.
    bool Start(const QString& path, const CamMode& mode, FrameFn onFrame);
    void Stop();
    bool Running() const { return running_; }
    QString Error() const { return error_; }
    CamMode Actual() const { return actual_; } // what the driver really delivers

private:
    void Run();

    int fd_ = -1;
    FrameFn onFrame_;
    std::thread thread_;
    std::atomic<bool> stop_{ false }, running_{ false };
    QString error_;
    CamMode actual_;
    int stride_ = 0;
    struct Buf
    {
        void* start = nullptr;
        size_t length = 0;
    };
    Buf bufs_[4];
    int nbufs_ = 0;
};
