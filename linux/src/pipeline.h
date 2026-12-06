// Video pipeline: newest camera frame + overlay picture -> output size -> YUYV -> virtual camera.
//
// It writes at the output frame rate, driven by the camera frames. When the camera is slower or stops, the last picture is
// repeated (so the overlay keeps moving and the virtual camera never goes quiet); without any camera a dark card is sent.
#pragma once
#include <QImage>
#include <QString>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// Where the finished frames go (the v4l2loopback device; a file in tests).
class FrameSink
{
public:
    virtual ~FrameSink() = default;
    virtual bool Open(int width, int height, int fps) = 0;
    virtual bool Write(const uint8_t* yuyv, size_t size) = 0;
    virtual void Close() = 0;
    virtual QString Error() const = 0;
};

class Pipeline
{
public:
    struct Stats
    {
        double inFps = 0, outFps = 0;
        bool sinkOk = false;
        QString sinkError;
        int outWidth = 0, outHeight = 0;
    };

    // overlayPicture returns the newest overlay picture (null when none); it is called from the pipeline thread.
    Pipeline(FrameSink* sink, std::function<QImage()> overlayPicture);
    ~Pipeline();

    void Start();
    void Stop();
    void SetOutput(int width, int height, int fps);
    void SetOverlayShown(bool on);
    void PushCameraFrame(const QImage& rgb32); // any thread
    void SetCameraActive(bool active);         // false: the dark card is sent
    Stats GetStats();

private:
    void Run();
    QImage Compose(int w, int h, bool haveCamera, const QImage& cam);

    FrameSink* sink_;
    std::function<QImage()> overlay_;
    std::thread thread_;
    std::mutex m_;
    std::condition_variable cv_;
    bool stop_ = false, fresh_ = false, cameraActive_ = false, overlayShown_ = false;
    int w_ = 1280, h_ = 720, fps_ = 30;
    QImage camera_;

    std::atomic<int> inCount_{ 0 }, outCount_{ 0 };
    std::atomic<bool> sinkOk_{ false };
    std::mutex statsLock_;
    Stats stats_;
};
