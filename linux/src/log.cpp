#include "log.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QSettings>
#include <QStandardPaths>
#include <QCoreApplication>
#include <atomic>

namespace
{
const qint64 kMaxBytes = 4 * 1024 * 1024;

QMutex g_mutex;
QFile g_file;
qint64 g_size = 0;
QString g_current;
std::atomic<bool> g_enabled{ true };

QSettings& Store()
{
    static QSettings s(QStringLiteral("SimpleWebcam"), QStringLiteral("SimpleWebcam"));
    return s;
}

bool OpenFile()
{
    QDir().mkpath(swlog::Dir());
    g_current = swlog::Dir() + QStringLiteral("/app-%1.log").arg(QCoreApplication::applicationPid());
    g_file.setFileName(g_current);
    if (!g_file.open(QIODevice::Append | QIODevice::Text)) return false;
    g_size = g_file.size();
    return true;
}
} // namespace

namespace swlog
{
Settings Load()
{
    Settings s;
    s.enabled = Store().value(QStringLiteral("Logging/Enabled"), true).toBool();
    s.keepDays = qBound(1, Store().value(QStringLiteral("Logging/KeepDays"), 14).toInt(), 365);
    return s;
}

void Save(const Settings& s)
{
    Store().setValue(QStringLiteral("Logging/Enabled"), s.enabled);
    Store().setValue(QStringLiteral("Logging/KeepDays"), s.keepDays);
    Store().sync();
    g_enabled = s.enabled;
}

QString Dir()
{
    QString base = qEnvironmentVariable("XDG_STATE_HOME");
    if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/.local/state");
    return base + QStringLiteral("/SimpleWebcam/logs");
}

void Init()
{
    QMutexLocker lock(&g_mutex);
    g_enabled = Load().enabled;
    if (g_enabled && !g_file.isOpen()) OpenFile();
}

void Write(const QString& msg)
{
    if (!g_enabled) return;
    QMutexLocker lock(&g_mutex);
    if (!g_file.isOpen() && !OpenFile()) return;
    const QByteArray line = (QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")) + QStringLiteral(" ") + msg +
                             QStringLiteral("\n")).toUtf8();
    if (g_size + line.size() > kMaxBytes)
    {
        g_file.close();
        QFile::remove(g_current + QStringLiteral(".1"));
        QFile::rename(g_current, g_current + QStringLiteral(".1"));
        if (!OpenFile()) return;
    }
    g_file.write(line);
    g_file.flush();
    g_size += line.size();
}

int Cleanup(int keepDays)
{
    QMutexLocker lock(&g_mutex);
    int removed = 0;
    const QDateTime limit = QDateTime::currentDateTime().addDays(-keepDays);
    const QFileInfoList files = QDir(Dir()).entryInfoList(QStringList() << QStringLiteral("*.log") << QStringLiteral("*.log.1"), QDir::Files);
    for (const QFileInfo& fi : files)
    {
        if (fi.absoluteFilePath() == g_current || fi.absoluteFilePath() == g_current + QStringLiteral(".1")) continue;
        if (keepDays <= 0 || fi.lastModified() < limit)
            if (QFile::remove(fi.absoluteFilePath())) ++removed;
    }
    return removed;
}
} // namespace swlog
