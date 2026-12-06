#include "v4l2cam.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <QDir>
#include <QPair>
#include <algorithm>

#include "convert.h"
#include "log.h"

namespace
{
int Ioctl(int fd, unsigned long req, void* arg)
{
    int r;
    do r = ioctl(fd, req, arg);
    while (r == -1 && errno == EINTR);
    return r;
}

const char kOwnCard[] = "SimpleWebcam"; // card label of our virtual camera (v4l2loopback)

bool IsCaptureNode(const v4l2_capability& cap)
{
    const uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
    return (caps & V4L2_CAP_VIDEO_CAPTURE) && (caps & V4L2_CAP_STREAMING);
}

void AddInterval(QList<CamMode>& out, CamMode m, const v4l2_frmivalenum& iv)
{
    if (iv.type == V4L2_FRMIVAL_TYPE_DISCRETE)
    {
        m.fpsNum = (int)iv.discrete.numerator;
        m.fpsDen = (int)iv.discrete.denominator;
    }
    else
    {
        // continuous or stepwise: 30 fps when the range allows it, otherwise the fastest
        const double lo = double(iv.stepwise.min.numerator) / iv.stepwise.min.denominator, hi = double(iv.stepwise.max.numerator) / iv.stepwise.max.denominator;
        if (lo <= 1.0 / 30 && hi >= 1.0 / 30)
        {
            m.fpsNum = 1;
            m.fpsDen = 30;
        }
        else
        {
            m.fpsNum = (int)iv.stepwise.min.numerator;
            m.fpsDen = (int)iv.stepwise.min.denominator;
        }
    }
    if (m.fpsNum > 0 && m.fpsDen > 0 && !out.contains(m)) out.append(m);
}
} // namespace

QString CamMode::Label() const
{
    return QStringLiteral("%1 × %2, %3 fps · %4").arg(width).arg(height).arg(Fps(), 0, 'g', 4).arg(FourccName(fourcc));
}

QString CamMode::Key() const { return QStringLiteral("%1:%2x%3@%4/%5").arg(FourccName(fourcc)).arg(width).arg(height).arg(fpsNum).arg(fpsDen); }

QList<CamInfo> ListCameras()
{
    QList<CamInfo> list;
    const QStringList nodes = QDir(QStringLiteral("/dev")).entryList(QStringList() << QStringLiteral("video*"), QDir::System | QDir::Files | QDir::NoDotAndDotDot);
    for (const QString& n : nodes)
    {
        const QString path = QStringLiteral("/dev/") + n;
        const int fd = open(path.toLocal8Bit().constData(), O_RDWR | O_NONBLOCK);
        if (fd < 0) continue;
        v4l2_capability cap;
        memset(&cap, 0, sizeof(cap));
        if (Ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0 && IsCaptureNode(cap) && strcmp((const char*)cap.card, kOwnCard) != 0)
            list.append({ path, QString::fromLocal8Bit((const char*)cap.card), QString::fromLocal8Bit((const char*)cap.bus_info) });
        close(fd);
    }
    std::sort(list.begin(), list.end(), [](const CamInfo& a, const CamInfo& b) { return a.path.size() == b.path.size() ? a.path < b.path : a.path.size() < b.path.size(); });
    return list;
}

QList<CamMode> ListModes(const QString& path)
{
    QList<CamMode> modes;
    const int fd = open(path.toLocal8Bit().constData(), O_RDWR | O_NONBLOCK);
    if (fd < 0) return modes;
    static const int kStd[][2] = { { 640, 480 }, { 800, 600 }, { 1280, 720 }, { 1600, 1200 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 } };
    for (uint32_t f = 0;; ++f)
    {
        v4l2_fmtdesc fd_desc;
        memset(&fd_desc, 0, sizeof(fd_desc));
        fd_desc.index = f;
        fd_desc.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if (Ioctl(fd, VIDIOC_ENUM_FMT, &fd_desc) < 0) break;
        if (!CanConvert(fd_desc.pixelformat)) continue;
        for (uint32_t s = 0;; ++s)
        {
            v4l2_frmsizeenum fs;
            memset(&fs, 0, sizeof(fs));
            fs.index = s;
            fs.pixel_format = fd_desc.pixelformat;
            if (Ioctl(fd, VIDIOC_ENUM_FRAMESIZES, &fs) < 0) break;
            QList<QPair<int, int>> sizes;
            if (fs.type == V4L2_FRMSIZE_TYPE_DISCRETE) sizes.append({ (int)fs.discrete.width, (int)fs.discrete.height });
            else
                for (const auto& st : kStd)
                    if ((uint32_t)st[0] >= fs.stepwise.min_width && (uint32_t)st[0] <= fs.stepwise.max_width && (uint32_t)st[1] >= fs.stepwise.min_height &&
                        (uint32_t)st[1] <= fs.stepwise.max_height)
                        sizes.append({ st[0], st[1] });
            for (const auto& sz : sizes)
            {
                CamMode m;
                m.fourcc = fd_desc.pixelformat;
                m.width = sz.first;
                m.height = sz.second;
                bool any = false;
                for (uint32_t i = 0;; ++i)
                {
                    v4l2_frmivalenum iv;
                    memset(&iv, 0, sizeof(iv));
                    iv.index = i;
                    iv.pixel_format = fd_desc.pixelformat;
                    iv.width = (uint32_t)sz.first;
                    iv.height = (uint32_t)sz.second;
                    if (Ioctl(fd, VIDIOC_ENUM_FRAMEINTERVALS, &iv) < 0) break;
                    AddInterval(modes, m, iv);
                    any = true;
                    if (iv.type != V4L2_FRMIVAL_TYPE_DISCRETE) break;
                }
                if (!any && !modes.contains(m)) modes.append(m); // driver lists no intervals: 30 fps assumed
            }
            if (fs.type != V4L2_FRMSIZE_TYPE_DISCRETE) break;
        }
    }
    close(fd);
    // largest first, then fastest, then the uncompressed format (no JPEG artefacts) when everything else is equal
    std::stable_sort(modes.begin(), modes.end(), [](const CamMode& a, const CamMode& b) {
        if (a.width * a.height != b.width * b.height) return a.width * a.height > b.width * b.height;
        if (a.Fps() != b.Fps()) return a.Fps() > b.Fps();
        return (a.fourcc == fcc::MJPG) < (b.fourcc == fcc::MJPG);
    });
    return modes;
}

bool CameraCapture::Start(const QString& path, const CamMode& mode, FrameFn onFrame)
{
    Stop();
    error_.clear();
    fd_ = open(path.toLocal8Bit().constData(), O_RDWR | O_NONBLOCK);
    if (fd_ < 0)
    {
        error_ = errno == EBUSY ? QStringLiteral("The camera is in use by another program.") : QStringLiteral("Cannot open %1: %2").arg(path, QString::fromLocal8Bit(strerror(errno)));
        return false;
    }
    auto fail = [&](const QString& why) {
        error_ = why;
        for (int i = 0; i < nbufs_; ++i)
            if (bufs_[i].start) munmap(bufs_[i].start, bufs_[i].length);
        nbufs_ = 0;
        close(fd_);
        fd_ = -1;
        return false;
    };

    v4l2_format fmt;
    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = (uint32_t)mode.width;
    fmt.fmt.pix.height = (uint32_t)mode.height;
    fmt.fmt.pix.pixelformat = mode.fourcc;
    fmt.fmt.pix.field = V4L2_FIELD_ANY;
    if (Ioctl(fd_, VIDIOC_S_FMT, &fmt) < 0) return fail(QStringLiteral("The camera refused the mode: ") + QString::fromLocal8Bit(strerror(errno)));
    actual_ = mode;
    actual_.fourcc = fmt.fmt.pix.pixelformat;
    actual_.width = (int)fmt.fmt.pix.width;
    actual_.height = (int)fmt.fmt.pix.height;
    stride_ = (int)fmt.fmt.pix.bytesperline;

    v4l2_streamparm parm;
    memset(&parm, 0, sizeof(parm));
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    parm.parm.capture.timeperframe.numerator = (uint32_t)mode.fpsNum;
    parm.parm.capture.timeperframe.denominator = (uint32_t)mode.fpsDen;
    if (Ioctl(fd_, VIDIOC_S_PARM, &parm) == 0 && parm.parm.capture.timeperframe.numerator > 0)
    {
        actual_.fpsNum = (int)parm.parm.capture.timeperframe.numerator;
        actual_.fpsDen = (int)parm.parm.capture.timeperframe.denominator;
    }

    v4l2_requestbuffers req;
    memset(&req, 0, sizeof(req));
    req.count = 4;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (Ioctl(fd_, VIDIOC_REQBUFS, &req) < 0 || req.count < 2) return fail(QStringLiteral("The camera driver gave no buffers."));
    nbufs_ = (int)std::min<uint32_t>(req.count, 4);
    for (int i = 0; i < nbufs_; ++i)
    {
        v4l2_buffer b;
        memset(&b, 0, sizeof(b));
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = (uint32_t)i;
        if (Ioctl(fd_, VIDIOC_QUERYBUF, &b) < 0) return fail(QStringLiteral("QUERYBUF failed."));
        bufs_[i].length = b.length;
        bufs_[i].start = mmap(nullptr, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, b.m.offset);
        if (bufs_[i].start == MAP_FAILED)
        {
            bufs_[i].start = nullptr;
            return fail(QStringLiteral("mmap failed."));
        }
        if (Ioctl(fd_, VIDIOC_QBUF, &b) < 0) return fail(QStringLiteral("QBUF failed."));
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (Ioctl(fd_, VIDIOC_STREAMON, &type) < 0) return fail(QStringLiteral("The camera would not start: ") + QString::fromLocal8Bit(strerror(errno)));

    onFrame_ = std::move(onFrame);
    stop_ = false;
    running_ = true;
    swlog::Write(QStringLiteral("camera: %1 started, %2").arg(path, actual_.Label()));
    thread_ = std::thread([this] { Run(); });
    return true;
}

void CameraCapture::Run()
{
    QImage img;
    int silent = 0;
    while (!stop_)
    {
        pollfd p = { fd_, POLLIN, 0 };
        const int r = poll(&p, 1, 200);
        if (r < 0 && errno != EINTR) break;
        if (r <= 0)
        {
            if (++silent > 25) // five seconds without a frame
            {
                error_ = QStringLiteral("The camera stopped delivering pictures.");
                break;
            }
            continue;
        }
        silent = 0;
        v4l2_buffer b;
        memset(&b, 0, sizeof(b));
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        if (Ioctl(fd_, VIDIOC_DQBUF, &b) < 0)
        {
            if (errno == EAGAIN) continue;
            error_ = QStringLiteral("The camera was disconnected.");
            break;
        }
        if (b.index < (uint32_t)nbufs_ && !(b.flags & V4L2_BUF_FLAG_ERROR))
        {
            const uint8_t* data = static_cast<const uint8_t*>(bufs_[b.index].start);
            QImage frame;
            if (ToRgb32(actual_.fourcc, data, b.bytesused ? b.bytesused : bufs_[b.index].length, actual_.width, actual_.height, stride_, frame))
            {
                // conversion reuses nothing between frames: the consumer keeps the picture as long as it likes
                if (onFrame_) onFrame_(frame);
            }
        }
        if (Ioctl(fd_, VIDIOC_QBUF, &b) < 0) break;
    }
    running_ = false;
    if (!error_.isEmpty()) swlog::Write(QStringLiteral("camera: ") + error_);
}

void CameraCapture::Stop()
{
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    if (fd_ >= 0)
    {
        int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        Ioctl(fd_, VIDIOC_STREAMOFF, &type);
        for (int i = 0; i < nbufs_; ++i)
            if (bufs_[i].start) munmap(bufs_[i].start, bufs_[i].length);
        nbufs_ = 0;
        close(fd_);
        fd_ = -1;
    }
    running_ = false;
}
