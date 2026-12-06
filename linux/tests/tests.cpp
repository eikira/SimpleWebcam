// Tests for the parts of SimpleWebcam for Linux that need no camera, no kernel module and no sound server.
#include <QBuffer>
#include <QColor>
#include <QGuiApplication>
#include <mutex>
#include <QImage>
#include <QPainter>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>

#include "../../common/duck.h"
#include "audio_ring.h"
#include "convert.h"
#include "pipeline.h"

static int failures = 0;
#define CHECK(cond, ...)                                  \
    do {                                                  \
        if (!(cond)) { ++failures; printf("FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond); printf(__VA_ARGS__); printf("\n"); } \
    } while (0)

static void TestConvert()
{
    // Known YUV values (BT.601 limited range): white 235,128,128 ; black 16,128,128 ; red ~ 81,90,240
    const int w = 4, h = 2;
    std::vector<uint8_t> yuyv;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; x += 2)
        {
            const uint8_t px[3][4] = { { 235, 128, 235, 128 }, { 16, 128, 16, 128 }, { 81, 90, 81, 240 } };
            const uint8_t* p = px[(x / 2 + y) % 3];
            for (int k = 0; k < 4; ++k) yuyv.push_back(p[k]);
        }
    QImage out;
    CHECK(CanConvert(fcc::YUYV), "yuyv supported");
    CHECK(ToRgb32(fcc::YUYV, yuyv.data(), yuyv.size(), w, h, w * 2, out), "yuyv converts");
    CHECK(out.width() == w && out.height() == h, "size");
    const QRgb white = out.pixel(0, 0), black = out.pixel(2, 0);
    CHECK(qRed(white) >= 253 && qGreen(white) >= 253 && qBlue(white) >= 253, "white %08x", white);
    CHECK(qRed(black) <= 2 && qGreen(black) <= 2 && qBlue(black) <= 2, "black %08x", black);

    // round trip RGB -> YUYV -> RGB keeps colours within a small error
    QImage src(64, 32, QImage::Format_RGB32);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x) src.setPixel(x, y, qRgb(x * 4, y * 8, 128));
    std::vector<uint8_t> buf(64 * 32 * 2);
    Rgb32ToYuyv(src, buf.data());
    QImage back;
    CHECK(ToRgb32(fcc::YUYV, buf.data(), buf.size(), 64, 32, 128, back), "roundtrip converts");
    int worst = 0;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 64; ++x)
        {
            const QRgb a = src.pixel(x, y), b = back.pixel(x, y);
            worst = std::max({ worst, std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b)) });
        }
    CHECK(worst <= 12, "roundtrip worst channel error %d", worst);

    // planar formats: grey picture (Y=126, U=V=128) -> grey RGB
    std::vector<uint8_t> nv12(4 * 4 + 4 * 2, 128), i420(4 * 4 + 2 * 4, 128);
    std::fill(nv12.begin(), nv12.begin() + 16, 126);
    std::fill(i420.begin(), i420.begin() + 16, 126);
    QImage g1, g2;
    CHECK(ToRgb32(fcc::NV12, nv12.data(), nv12.size(), 4, 4, 4, g1), "nv12");
    CHECK(ToRgb32(fcc::I420, i420.data(), i420.size(), 4, 4, 4, g2), "i420");
    CHECK(std::abs(qRed(g1.pixel(1, 1)) - 128) <= 2 && qRed(g1.pixel(1, 1)) == qGreen(g1.pixel(1, 1)), "nv12 grey %08x", g1.pixel(1, 1));
    CHECK(g1.pixel(2, 2) == g2.pixel(2, 2), "nv12 and i420 agree");

    // a truncated buffer must fail, not crash
    QImage bad;
    CHECK(!ToRgb32(fcc::YUYV, yuyv.data(), 5, w, h, w * 2, bad), "short buffer rejected");

    // MJPG
    QImage jpgSrc(32, 16, QImage::Format_RGB32);
    jpgSrc.fill(QColor(200, 30, 30));
    QByteArray jpg;
    QBuffer bb(&jpg);
    bb.open(QIODevice::WriteOnly);
    jpgSrc.save(&bb, "JPEG", 95);
    QImage m;
    CHECK(ToRgb32(fcc::MJPG, reinterpret_cast<const uint8_t*>(jpg.constData()), size_t(jpg.size()), 32, 16, 0, m), "mjpg decodes");
    CHECK(std::abs(qRed(m.pixel(5, 5)) - 200) < 12, "mjpg colour");
}

static void TestRing()
{
    // stereo interleaved: `frames` frames = 2 * frames floats
    AudioRing r;
    std::vector<float> in(480 * 2, 0.5f), out(480 * 2, 1.f);
    r.Read(out.data(), 480);
    bool silent = true;
    for (float v : out) silent = silent && v == 0.f;
    CHECK(silent, "empty ring gives silence");
    for (int i = 0; i < 5; ++i) r.Write(in.data(), 480); // 50 ms > prime (30 ms)
    r.Read(out.data(), 480);
    CHECK(out[10] == 0.5f, "after priming data comes out (%f)", out[10]);
    // far too much backlog is cut back, not played late
    std::vector<float> big(48000 / 2 * 2, 0.25f);
    r.Write(big.data(), big.size() / 2);
    r.Read(out.data(), 480);
    // starvation: not enough data buffered returns silence, not stale data
    AudioRing s;
    s.Write(in.data(), 100);
    std::fill(out.begin(), out.end(), 1.f);
    s.Read(out.data(), 480);
    bool allZero = true;
    for (float v : out) allZero = allZero && v == 0.f;
    CHECK(allZero, "starved ring is silent");
}

static void TestDuck()
{
    const DuckParams p = DuckParams(0.08f, 0.25f);
    Duck d;
    // loud for 100 ms: gain reaches the low level within about 20 ms
    int reached = -1;
    for (int i = 0; i < 48 * 100; ++i)
    {
        const float g = DuckStep(d, p, 0.5f, true);
        if (reached < 0 && g <= 0.26f) reached = i;
    }
    CHECK(reached >= 0 && reached <= 48 * 22, "reached the low level after %d samples", reached);
    // quiet speech does not duck
    Duck q;
    float mn = 1;
    for (int i = 0; i < 48 * 200; ++i) mn = std::min(mn, DuckStep(q, p, 0.03f, true));
    CHECK(mn > 0.99f, "quiet signal left alone (%f)", mn);
    // silence afterwards: back to 1 within ~0.5 s
    float g = 0;
    for (int i = 0; i < 48 * 500; ++i) g = DuckStep(d, p, 0.f, true);
    CHECK(g > 0.97f, "released to %f", g);
}

struct FileSink : FrameSink
{
    bool Open(int w, int h, int) override { this->w = w; this->h = h; return true; }
    bool Write(const uint8_t* d, size_t n) override
    {
        std::lock_guard<std::mutex> l(m);
        last.assign(d, d + n);
        ++frames;
        return true;
    }
    void Close() override {}
    QString Error() const override { return {}; }
    std::mutex m;
    std::vector<uint8_t> last;
    int frames = 0, w = 0, h = 0;
};

static void TestPipeline()
{
    FileSink sink;
    QImage ov(1920, 1080, QImage::Format_ARGB32_Premultiplied);
    ov.fill(Qt::transparent);
    {
        QPainter p(&ov);
        p.fillRect(0, 0, 960, 1080, QColor(255, 0, 0)); // opaque red left half
    }
    Pipeline pl(&sink, [&] { return ov; });
    pl.SetOutput(640, 360, 30);
    pl.SetOverlayShown(true);
    pl.SetCameraActive(true);
    pl.Start();
    QImage cam(1280, 720, QImage::Format_RGB32);
    cam.fill(QColor(0, 0, 255)); // blue camera
    for (int i = 0; i < 20; ++i)
    {
        pl.PushCameraFrame(cam);
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    pl.Stop();
    std::lock_guard<std::mutex> l(sink.m);
    CHECK(sink.frames >= 10, "frames written: %d", sink.frames);
    CHECK(sink.w == 640 && sink.h == 360, "size %d x %d", sink.w, sink.h);
    if (sink.last.size() == 640 * 360 * 2)
    {
        QImage o;
        ToRgb32(fcc::YUYV, sink.last.data(), sink.last.size(), 640, 360, 1280, o);
        const QRgb left = o.pixel(100, 180), right = o.pixel(540, 180);
        CHECK(qRed(left) > 200 && qBlue(left) < 60, "left half shows the overlay %08x", left);
        CHECK(qBlue(right) > 200 && qRed(right) < 60, "right half shows the camera %08x", right);
    }
    else CHECK(false, "last frame size %zu", sink.last.size());
}

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    TestConvert();
    TestRing();
    TestDuck();
    TestPipeline();
    printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
    return failures ? 1 : 0;
}
