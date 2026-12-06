#include "pipeline.h"

#include <QPainter>
#include <chrono>

#include "convert.h"
#include "log.h"

using Clock = std::chrono::steady_clock;

Pipeline::Pipeline(FrameSink* sink, std::function<QImage()> overlayPicture) : sink_(sink), overlay_(std::move(overlayPicture)) {}

Pipeline::~Pipeline() { Stop(); }

void Pipeline::Start()
{
    if (thread_.joinable()) return;
    stop_ = false;
    thread_ = std::thread([this] { Run(); });
}

void Pipeline::Stop()
{
    {
        std::lock_guard<std::mutex> l(m_);
        stop_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void Pipeline::SetOutput(int width, int height, int fps)
{
    std::lock_guard<std::mutex> l(m_);
    w_ = width & ~1; // YUYV needs an even width
    h_ = height;
    fps_ = fps > 0 ? fps : 30;
}

void Pipeline::SetOverlayShown(bool on)
{
    std::lock_guard<std::mutex> l(m_);
    overlayShown_ = on;
}

void Pipeline::PushCameraFrame(const QImage& rgb32)
{
    {
        std::lock_guard<std::mutex> l(m_);
        camera_ = rgb32;
        fresh_ = true;
    }
    ++inCount_;
    cv_.notify_one();
}

void Pipeline::SetCameraActive(bool active)
{
    std::lock_guard<std::mutex> l(m_);
    cameraActive_ = active;
    if (!active) camera_ = QImage();
}

Pipeline::Stats Pipeline::GetStats()
{
    std::lock_guard<std::mutex> l(statsLock_);
    return stats_;
}

// Camera frame (or the dark card) fitted into w x h, then the overlay over it.
QImage Pipeline::Compose(int w, int h, bool haveCamera, const QImage& cam)
{
    QImage out;
    const bool overlayOn = [&] {
        std::lock_guard<std::mutex> l(m_);
        return overlayShown_;
    }();
    const QImage ov = overlayOn ? overlay_() : QImage();
    if (haveCamera && cam.size() == QSize(w, h) && ov.isNull()) return cam; // nothing to draw: no copy
    out = QImage(w, h, QImage::Format_RGB32);
    QPainter p(&out);
    if (haveCamera)
    {
        out.fill(Qt::black);
        QSize fit = cam.size().scaled(w, h, Qt::KeepAspectRatio); // black bars when the shapes differ
        p.drawImage(QRect((w - fit.width()) / 2, (h - fit.height()) / 2, fit.width(), fit.height()), cam);
    }
    else
    {
        QLinearGradient g(0, 0, 0, h);
        g.setColorAt(0, QColor(34, 40, 52));
        g.setColorAt(1, QColor(16, 18, 24));
        p.fillRect(out.rect(), g);
        p.setPen(QColor(150, 160, 180));
        QFont f = p.font();
        f.setPixelSize(qMax(12, h / 18));
        p.setFont(f);
        p.drawText(out.rect(), Qt::AlignCenter, QStringLiteral("SimpleWebcam"));
    }
    if (!ov.isNull()) p.drawImage(QRect(0, 0, w, h), ov);
    p.end();
    return out;
}

void Pipeline::Run()
{
    std::vector<uint8_t> yuyv;
    int openW = 0, openH = 0, openFps = 0;
    QString lastLoggedError;
    bool open = false;
    auto lastOut = Clock::now() - std::chrono::seconds(1);
    auto lastRetry = Clock::now();
    auto statStart = Clock::now();
    int lastIn = 0, lastOutCount = 0;

    while (true)
    {
        int w, h, fps;
        bool fresh, active;
        QImage cam;
        {
            std::unique_lock<std::mutex> l(m_);
            const auto interval = std::chrono::microseconds(1000000 / (fps_ > 0 ? fps_ : 30));
            cv_.wait_for(l, cameraActive_ ? interval * 3 / 2 : std::chrono::milliseconds(100), [&] { return stop_ || fresh_; });
            if (stop_) break;
            w = w_;
            h = h_;
            fps = fps_;
            fresh = fresh_;
            active = cameraActive_;
            fresh_ = false;
            cam = camera_;
        }
        const auto now = Clock::now();
        const auto interval = std::chrono::microseconds(1000000 / fps);
        if (now - statStart >= std::chrono::seconds(1))
        {
            const double secs = std::chrono::duration<double>(now - statStart).count();
            std::lock_guard<std::mutex> l(statsLock_);
            stats_.inFps = (inCount_ - lastIn) / secs;
            stats_.outFps = (outCount_ - lastOutCount) / secs;
            stats_.sinkOk = sinkOk_;
            stats_.sinkError = sinkOk_ ? QString() : sink_->Error();
            stats_.outWidth = w;
            stats_.outHeight = h;
            lastIn = inCount_;
            lastOutCount = outCount_;
            statStart = now;
        }

        if (fresh && now - lastOut < interval * 3 / 4) continue; // camera faster than the output: skip frames
        if (!active && now - lastOut < std::chrono::milliseconds(100)) continue; // the dark card needs 10 fps at most

        if (!open || w != openW || h != openH || fps != openFps)
        {
            if (open) sink_->Close();
            open = false;
            if (now - lastRetry > std::chrono::seconds(1) || w != openW || h != openH || fps != openFps)
            {
                lastRetry = now;
                openW = w;
                openH = h;
                openFps = fps;
                open = sink_->Open(w, h, fps);
                sinkOk_ = open;
                if (!open)
                {
                    const QString err = sink_->Error();
                    if (err != lastLoggedError) swlog::Write(QStringLiteral("video: cannot open the virtual camera: ") + err); // once per cause, not every retry
                    lastLoggedError = err;
                }
                else if (lastLoggedError = QString(), true) swlog::Write(QStringLiteral("video: virtual camera open, %1 x %2, %3 fps").arg(w).arg(h).arg(fps));
            }
            if (!open) continue;
        }

        const QImage frame = Compose(w, h, active && !cam.isNull(), cam);
        if (frame.format() != QImage::Format_RGB32) continue;
        yuyv.resize((size_t)w * h * 2);
        Rgb32ToYuyv(frame, yuyv.data());
        if (!sink_->Write(yuyv.data(), yuyv.size()))
        {
            swlog::Write(QStringLiteral("video: write to the virtual camera failed: ") + sink_->Error());
            sink_->Close();
            open = false;
            sinkOk_ = false;
            lastRetry = now;
            continue;
        }
        lastOut = now;
        ++outCount_;

    }
    if (open) sink_->Close();
}
