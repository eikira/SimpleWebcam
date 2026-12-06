#include "pulsectl.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSet>

#include "log.h"

namespace pulse
{
const char* const kOverlaySink = "simplewebcam_overlay_sink";
const char* const kMicSink = "simplewebcam_mic_sink";
const char* const kVirtualMic = "simplewebcam_microphone";

namespace
{
bool Run(const QStringList& args, QByteArray* out, int timeoutMs = 3000)
{
    QProcess p;
    p.start(QStringLiteral("pactl"), args);
    if (!p.waitForStarted(1000)) return false;
    if (!p.waitForFinished(timeoutMs))
    {
        p.kill();
        p.waitForFinished(500);
        return false;
    }
    if (out) *out = p.readAllStandardOutput();
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

QStringList ShortNames(const QString& kind) // "sinks" or "sources"
{
    QByteArray out;
    QStringList names;
    if (!Run({ QStringLiteral("list"), QStringLiteral("short"), kind }, &out)) return names;
    for (const QByteArray& line : out.split('\n'))
    {
        const QList<QByteArray> cols = line.split('\t');
        if (cols.size() >= 2) names << QString::fromUtf8(cols[1]);
    }
    return names;
}

int PercentFrom(const QJsonObject& volume)
{
    for (auto it = volume.begin(); it != volume.end(); ++it)
    {
        const QString p = it.value().toObject().value(QStringLiteral("value_percent")).toString();
        if (p.endsWith(QLatin1Char('%'))) return p.left(p.size() - 1).toInt();
    }
    return -1;
}
} // namespace

ServerInfo Info()
{
    ServerInfo si;
    QByteArray out;
    if (!Run({ QStringLiteral("info") }, &out)) return si;
    si.ok = true;
    for (const QByteArray& raw : out.split('\n'))
    {
        const QString line = QString::fromUtf8(raw);
        const int c = line.indexOf(QLatin1String(": "));
        if (c < 0) continue;
        const QString key = line.left(c), val = line.mid(c + 2).trimmed();
        if (key == QLatin1String("Server Name")) si.serverName = val;
        else if (key == QLatin1String("Default Sink")) si.defaultSink = val;
        else if (key == QLatin1String("Default Source")) si.defaultSource = val;
    }
    return si;
}

QList<Source> Microphones()
{
    QList<Source> list;
    QByteArray out;
    if (Run({ QStringLiteral("--format=json"), QStringLiteral("list"), QStringLiteral("sources") }, &out))
    {
        const QJsonArray arr = QJsonDocument::fromJson(out).array();
        for (const QJsonValue& v : arr)
        {
            const QJsonObject o = v.toObject();
            Source s;
            s.name = o.value(QStringLiteral("name")).toString();
            s.description = o.value(QStringLiteral("description")).toString();
            s.volumePercent = PercentFrom(o.value(QStringLiteral("volume")).toObject());
            const QString cls = o.value(QStringLiteral("properties")).toObject().value(QStringLiteral("device.class")).toString();
            if (s.name.isEmpty() || cls == QLatin1String("monitor") || s.name.endsWith(QLatin1String(".monitor")) || s.name == QLatin1String(kVirtualMic)) continue;
            list.append(s);
        }
        return list;
    }
    // Older pactl (before 16) has no JSON output: names only.
    for (const QString& n : ShortNames(QStringLiteral("sources")))
        if (!n.endsWith(QLatin1String(".monitor")) && n != QLatin1String(kVirtualMic)) list.append({ n, n, -1 });
    return list;
}

bool VirtualDevicesPresent()
{
    const QStringList sinks = ShortNames(QStringLiteral("sinks")), sources = ShortNames(QStringLiteral("sources"));
    return sinks.contains(QLatin1String(kOverlaySink)) && sinks.contains(QLatin1String(kMicSink)) && sources.contains(QLatin1String(kVirtualMic));
}

bool EnsureVirtualDevices(QString* error)
{
    QStringList sinks = ShortNames(QStringLiteral("sinks")), sources = ShortNames(QStringLiteral("sources"));
    auto load = [&](const QStringList& args) {
        QByteArray out;
        QStringList a = { QStringLiteral("load-module") };
        a += args;
        if (!Run(a, &out))
        {
            swlog::Write(QStringLiteral("audio: pactl load-module failed: ") + args.join(QLatin1Char(' ')));
            return false;
        }
        return true;
    };
    const QString fmt = QStringLiteral("rate=48000 channels=2 format=float32le");
    bool ok = true;
    if (!sinks.contains(QLatin1String(kOverlaySink)))
        ok = load({ QStringLiteral("module-null-sink"), QStringLiteral("sink_name=") + QLatin1String(kOverlaySink),
                    QStringLiteral("sink_properties='device.description=\"SimpleWebcam Overlay Sound (internal)\"'"), fmt }) && ok;
    if (!sinks.contains(QLatin1String(kMicSink)))
        ok = load({ QStringLiteral("module-null-sink"), QStringLiteral("sink_name=") + QLatin1String(kMicSink),
                    QStringLiteral("sink_properties='device.description=\"SimpleWebcam Microphone (internal)\"'"), fmt }) && ok;
    if (ok && !sources.contains(QLatin1String(kVirtualMic)))
        ok = load({ QStringLiteral("module-remap-source"), QStringLiteral("master=") + QLatin1String(kMicSink) + QStringLiteral(".monitor"),
                    QStringLiteral("source_name=") + QLatin1String(kVirtualMic),
                    QStringLiteral("source_properties='device.description=\"SimpleWebcam Microphone\"'") });
    if (!ok && error) *error = QStringLiteral("Could not create the virtual audio devices (is PulseAudio or PipeWire-Pulse running, and is pactl installed?).");
    return ok;
}
} // namespace pulse
