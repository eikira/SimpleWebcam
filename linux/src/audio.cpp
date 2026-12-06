#include "audio.h"

#include <pulse/error.h>
#include <pulse/simple.h>

#include <math.h>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <vector>

#include "../../src/common/duck.h"
#include "audio_ring.h"
#include "log.h"
#include "pulsectl.h"

namespace
{
const int kRate = 48000;
const int kBlock = 480; // 10 ms

pa_simple* OpenStream(pa_stream_direction_t dir, const QString& device, const char* what, int& err)
{
    const pa_sample_spec ss = { PA_SAMPLE_FLOAT32LE, (uint32_t)kRate, 2 };
    pa_buffer_attr ba;
    ba.maxlength = (uint32_t)-1;
    ba.tlength = (uint32_t)-1;
    ba.prebuf = (uint32_t)-1;
    ba.minreq = (uint32_t)-1;
    ba.fragsize = (uint32_t)-1;
    if (dir == PA_STREAM_RECORD) ba.fragsize = (uint32_t)(kBlock * 2 * sizeof(float));
    else
    {
        ba.tlength = (uint32_t)(kBlock * 4 * 2 * sizeof(float)); // 40 ms
        ba.minreq = (uint32_t)(kBlock * 2 * sizeof(float));
    }
    const QByteArray dev = device.toUtf8();
    return pa_simple_new(nullptr, "SimpleWebcam", dir, dev.isEmpty() ? nullptr : dev.constData(), what, &ss, nullptr, &ba, &err);
}

float Peak(const float* v, int n)
{
    float p = 0;
    for (int i = 0; i < n; ++i) p = fmaxf(p, fabsf(v[i]));
    return p;
}
} // namespace

struct AudioEngine::Impl
{
    AudioMix* mix = nullptr;
    AudioRing micV, micM, ovV, ovM; // microphone / overlay, for the virtual mic and for the monitor

    std::mutex lk;
    QString micSel, monSink;
    std::atomic<int> micGen{ 0 }, monGen{ 0 }; // bump to make the thread reconnect

    std::atomic<bool> stop{ false };
    std::thread tMic, tOv, tVmic, tMon;
    std::atomic<bool> micOk{ false }, ovOk{ false }, vmicOk{ false }, monOk{ false };
    std::atomic<float> micPeak{ 0 }, ovPeak{ 0 };
    std::atomic<float> duckGain{ 1.f };

    QString Mic()
    {
        std::lock_guard<std::mutex> l(lk);
        return micSel;
    }
    QString Mon()
    {
        std::lock_guard<std::mutex> l(lk);
        return monSink;
    }

    // Reads blocks from a source into the rings. `overlay` selects which pair of rings and which peak meter.
    void Capture(bool overlay)
    {
        std::atomic<bool>& ok = overlay ? ovOk : micOk;
        std::atomic<float>& peak = overlay ? ovPeak : micPeak;
        AudioRing& a = overlay ? ovV : micV;
        AudioRing& b = overlay ? ovM : micM;
        std::vector<float> buf((size_t)kBlock * 2);
        QString lastErr;
        while (!stop)
        {
            const int gen = micGen;
            const QString dev = overlay ? QString::fromLatin1(pulse::kOverlaySink) + QStringLiteral(".monitor") : Mic();
            int err = 0;
            pa_simple* s = OpenStream(PA_STREAM_RECORD, dev, overlay ? "overlay sound" : "microphone", err);
            if (!s)
            {
                ok = false;
                const QString e = QString::fromUtf8(pa_strerror(err));
                if (e != lastErr) swlog::Write(QStringLiteral("audio: cannot record from '%1': %2").arg(dev.isEmpty() ? QStringLiteral("(default)") : dev, e));
                lastErr = e;
                std::this_thread::sleep_for(std::chrono::seconds(1));
                continue;
            }
            lastErr.clear();
            ok = true;
            swlog::Write(QStringLiteral("audio: %1 capture on '%2'").arg(overlay ? QStringLiteral("overlay") : QStringLiteral("microphone"), dev.isEmpty() ? QStringLiteral("(default)") : dev));
            while (!stop && (overlay || gen == micGen))
            {
                if (pa_simple_read(s, buf.data(), buf.size() * sizeof(float), &err) < 0)
                {
                    swlog::Write(QStringLiteral("audio: read failed: ") + QString::fromUtf8(pa_strerror(err)));
                    break;
                }
                const float pk = Peak(buf.data(), kBlock * 2);
                peak = fmaxf(pk, peak.load() * 0.9f);
                a.Write(buf.data(), kBlock);
                b.Write(buf.data(), kBlock);
            }
            ok = false;
            pa_simple_free(s);
        }
    }

    // Mixes both sources and plays the result. monitor: false = into the virtual microphone, true = to the speakers.
    void Render(bool monitor)
    {
        std::atomic<bool>& ok = monitor ? monOk : vmicOk;
        AudioRing& rm = monitor ? micM : micV;
        AudioRing& ro = monitor ? ovM : ovV;
        std::vector<float> a((size_t)kBlock * 2), b((size_t)kBlock * 2), out((size_t)kBlock * 2);
        float gm = 0, go = 0;
        Duck duck;
        QString lastErr;
        while (!stop)
        {
            const int gen = monGen;
            const QString dev = monitor ? Mon() : QString::fromLatin1(pulse::kMicSink);
            if (monitor && dev.isEmpty())
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
            int err = 0;
            pa_simple* s = OpenStream(PA_STREAM_PLAYBACK, dev, monitor ? "monitor" : "virtual microphone", err);
            if (!s)
            {
                ok = false;
                const QString e = QString::fromUtf8(pa_strerror(err));
                if (e != lastErr) swlog::Write(QStringLiteral("audio: cannot play to '%1': %2").arg(dev, e));
                lastErr = e;
                std::this_thread::sleep_for(std::chrono::seconds(1));
                continue;
            }
            lastErr.clear();
            ok = true;
            swlog::Write(QStringLiteral("audio: %1 output to '%2'").arg(monitor ? QStringLiteral("monitor") : QStringLiteral("virtual microphone"), dev));
            rm.Reset();
            ro.Reset();
            while (!stop && (!monitor || gen == monGen))
            {
                rm.Read(a.data(), kBlock);
                ro.Read(b.data(), kBlock);
                const float tm = monitor ? (mix->micMonMute ? 0.f : mix->micMon.load()) : (mix->micOutMute ? 0.f : mix->micOut.load());
                const float to = monitor ? (mix->ovMonMute ? 0.f : mix->ovMon.load()) : (mix->ovOutMute ? 0.f : mix->ovOut.load());
                // Ducking (duck.h): virtual microphone only, and not while the microphone is muted towards it.
                const bool doDuck = !monitor && mix->duckOn && !mix->micOutMute;
                const DuckParams dp(mix->duckThr, mix->duckTo);
                for (int i = 0; i < kBlock; ++i)
                {
                    const float k = (float)(i + 1) / (float)kBlock; // short ramp to the new value, no clicks
                    const float g1 = gm + (tm - gm) * k;
                    float g2 = go + (to - go) * k;
                    if (!monitor) g2 *= DuckStep(duck, dp, fmaxf(fabsf(a[(size_t)i * 2]), fabsf(a[(size_t)i * 2 + 1])), doDuck);
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        const float v = a[(size_t)i * 2 + ch] * g1 + b[(size_t)i * 2 + ch] * g2;
                        out[(size_t)i * 2 + ch] = v > 1.f ? 1.f : (v < -1.f ? -1.f : v);
                    }
                }
                gm = tm;
                go = to;
                if (!monitor) duckGain = duck.g;
                if (pa_simple_write(s, out.data(), out.size() * sizeof(float), &err) < 0)
                {
                    swlog::Write(QStringLiteral("audio: write failed: ") + QString::fromUtf8(pa_strerror(err)));
                    break;
                }
            }
            ok = false;
            pa_simple_free(s);
        }
    }
};

AudioEngine::AudioEngine() : m(new Impl) { m->mix = &mix; }

AudioEngine::~AudioEngine() { Stop(); }

void AudioEngine::Start(bool overlayRouted)
{
    if (m->tMic.joinable()) return;
    m->stop = false;
    m->tMic = std::thread([this] { m->Capture(false); });
    if (overlayRouted) m->tOv = std::thread([this] { m->Capture(true); });
    m->tVmic = std::thread([this] { m->Render(false); });
    m->tMon = std::thread([this] { m->Render(true); });
}

void AudioEngine::Stop()
{
    if (!m->tMic.joinable()) return;
    m->stop = true;
    for (std::thread* t : { &m->tMic, &m->tOv, &m->tVmic, &m->tMon })
        if (t->joinable()) t->join();
    m->micOk = m->ovOk = m->vmicOk = m->monOk = false;
}

void AudioEngine::SetMicDevice(const QString& sourceName)
{
    {
        std::lock_guard<std::mutex> l(m->lk);
        if (m->micSel == sourceName) return;
        m->micSel = sourceName;
    }
    ++m->micGen;
}

void AudioEngine::SetMonitorSink(const QString& sinkName)
{
    {
        std::lock_guard<std::mutex> l(m->lk);
        if (m->monSink == sinkName) return;
        m->monSink = sinkName;
    }
    ++m->monGen;
}

AudioEngine::Status AudioEngine::GetStatus() const
{
    Status s;
    s.micOk = m->micOk;
    s.overlayOk = m->ovOk;
    s.vmicOk = m->vmicOk;
    s.monitorOk = m->monOk;
    s.micPeak = m->micPeak;
    s.overlayPeak = m->ovPeak;
    s.overlayLowered = m->duckGain < 0.98f;
    return s;
}
