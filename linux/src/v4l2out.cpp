#include "v4l2out.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <QDir>

namespace
{
const char kCard[] = "SimpleWebcam";
}

QString LoopbackOutput::FindDevice()
{
    const QStringList nodes = QDir(QStringLiteral("/dev")).entryList(QStringList() << QStringLiteral("video*"), QDir::System | QDir::Files | QDir::NoDotAndDotDot);
    for (const QString& n : nodes)
    {
        const QString path = QStringLiteral("/dev/") + n;
        const int fd = open(path.toLocal8Bit().constData(), O_RDWR | O_NONBLOCK);
        if (fd < 0) continue;
        v4l2_capability cap;
        memset(&cap, 0, sizeof(cap));
        const bool ours = ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0 && strcmp((const char*)cap.card, kCard) == 0;
        close(fd);
        if (ours) return path;
    }
    return QString();
}

QString LoopbackOutput::Problem()
{
    const QString path = FindDevice();
    if (!path.isEmpty()) return QString();
    // FindDevice opens every node read-write; a device that exists but is not accessible is a permission problem
    const QStringList nodes = QDir(QStringLiteral("/dev")).entryList(QStringList() << QStringLiteral("video*"), QDir::System | QDir::Files | QDir::NoDotAndDotDot);
    for (const QString& n : nodes)
    {
        const QString p = QStringLiteral("/dev/") + n;
        if (access(p.toLocal8Bit().constData(), R_OK | W_OK) != 0 && errno == EACCES)
            return QStringLiteral("No access to the video devices. Add yourself to the \"video\" group (sudo usermod -aG video $USER) and log in again.");
    }
    return QStringLiteral("The virtual camera is not installed (kernel module v4l2loopback with the label \"SimpleWebcam\").");
}

bool LoopbackOutput::Open(int width, int height, int fps)
{
    Close();
    const QString path = FindDevice();
    {
        std::lock_guard<std::mutex> l(m_);
        path_ = path;
    }
    if (path.isEmpty())
    {
        SetError(Problem());
        return false;
    }
    fd_ = open(path.toLocal8Bit().constData(), O_RDWR);
    if (fd_ < 0)
    {
        SetError(QStringLiteral("Cannot open %1: %2").arg(path, QString::fromLocal8Bit(strerror(errno))));
        return false;
    }
    v4l2_format fmt;
    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    fmt.fmt.pix.width = (uint32_t)width;
    fmt.fmt.pix.height = (uint32_t)height;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
    fmt.fmt.pix.field = V4L2_FIELD_NONE;
    fmt.fmt.pix.bytesperline = (uint32_t)width * 2;
    fmt.fmt.pix.sizeimage = (uint32_t)width * (uint32_t)height * 2;
    fmt.fmt.pix.colorspace = V4L2_COLORSPACE_SMPTE170M;
    if (ioctl(fd_, VIDIOC_S_FMT, &fmt) < 0)
    {
        SetError(errno == EBUSY ? QStringLiteral("Programs are using the camera: close them to change the output size.")
                                : QStringLiteral("The virtual camera refused %1 x %2: %3").arg(width).arg(height).arg(QString::fromLocal8Bit(strerror(errno))));
        Close();
        return false;
    }
    if ((int)fmt.fmt.pix.width != width || (int)fmt.fmt.pix.height != height || fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_YUYV)
    {
        SetError(QStringLiteral("The virtual camera changed the format to %1 x %2.").arg(fmt.fmt.pix.width).arg(fmt.fmt.pix.height));
        Close();
        return false;
    }
    v4l2_streamparm parm; // the frame rate readers will see; not every driver version takes it
    memset(&parm, 0, sizeof(parm));
    parm.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    parm.parm.output.timeperframe.numerator = 1;
    parm.parm.output.timeperframe.denominator = (uint32_t)(fps > 0 ? fps : 30);
    ioctl(fd_, VIDIOC_S_PARM, &parm);
    SetError(QString());
    return true;
}

bool LoopbackOutput::Write(const uint8_t* yuyv, size_t size)
{
    if (fd_ < 0) return false;
    size_t done = 0;
    while (done < size)
    {
        const ssize_t n = write(fd_, yuyv + done, size - done);
        if (n < 0)
        {
            if (errno == EINTR) continue;
            SetError(QString::fromLocal8Bit(strerror(errno)));
            return false;
        }
        done += (size_t)n;
    }
    return true;
}

void LoopbackOutput::Close()
{
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
}
