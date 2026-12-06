// The virtual camera: a v4l2loopback device with the card name "SimpleWebcam". We are its "producer": we set a
// YUYV format and write frames; video apps open the same device as an ordinary webcam.
#pragma once
#include <QString>
#include <mutex>

#include "pipeline.h"

class LoopbackOutput : public FrameSink
{
public:
    ~LoopbackOutput() override { Close(); }

    // "/dev/videoN" of our v4l2loopback device, empty when the module is not loaded with our card label.
    static QString FindDevice();
    // Why the device cannot be used right now: "" = fine, otherwise a short sentence (missing, no permission).
    static QString Problem();

    bool Open(int width, int height, int fps) override;
    bool Write(const uint8_t* yuyv, size_t size) override;
    void Close() override;
    QString Error() const override
    {
        std::lock_guard<std::mutex> l(m_);
        return error_;
    }
    QString Path() const
    {
        std::lock_guard<std::mutex> l(m_);
        return path_;
    }

private:
    void SetError(const QString& e)
    {
        std::lock_guard<std::mutex> l(m_);
        error_ = e;
    }

    int fd_ = -1;
    mutable std::mutex m_;
    QString path_, error_;
};
