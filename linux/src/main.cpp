// SimpleWebcam for Linux: a virtual webcam (v4l2loopback) with an HTML overlay and a virtual microphone.
#include <QApplication>
#include <cstdio>
#include <QFile>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <unistd.h>

#include "audio.h"
#include "log.h"
#include "mainwindow.h"
#include "overlay.h"
#include "pipeline.h"
#include "pulsectl.h"
#include "util.h"
#include "v4l2out.h"

namespace app
{
bool overlayRouted = false;
bool sandboxOff = false;
} // namespace app

namespace
{
// Ubuntu 23.10 and newer block the user namespaces Chromium's sandbox needs for programs without an AppArmor profile.
// The package installs one; without it the browser sandbox is switched off (the log says so).
bool NeedSandboxOff()
{
    if (qEnvironmentVariableIsSet("SIMPLEWEBCAM_NO_SANDBOX") || getuid() == 0) return true; // Chromium refuses to sandbox root
    QFile restrict(QStringLiteral("/proc/sys/kernel/apparmor_restrict_unprivileged_userns"));
    const bool restricted = restrict.open(QIODevice::ReadOnly) && restrict.readAll().trimmed() == "1";
    return restricted && !QFile::exists(QStringLiteral("/etc/apparmor.d/simplewebcam"));
}
} // namespace

int main(int argc, char** argv)
{
    bool startInTray = false;
    for (int i = 1; i < argc; ++i)
    {
        const QByteArray a = argv[i];
        if (a == "--tray") startInTray = true;
        else if (a == "--version")
        {
            printf("SimpleWebcam %s\n", SW_VERSION_STR);
            return 0;
        }
        else if (a == "--help")
        {
            printf("SimpleWebcam %s\nUsage: simplewebcam [--tray]\n  --tray   start hidden in the system tray\n", SW_VERSION_STR);
            return 0;
        }
    }

    // Browser flags must be set before Qt creates anything.
    app::sandboxOff = NeedSandboxOff();
    QByteArray flags = "--autoplay-policy=no-user-gesture-required";
    if (app::sandboxOff) flags += " --no-sandbox";
    flags += " " + qgetenv("SIMPLEWEBCAM_CHROMIUM_FLAGS");
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS", flags);

    QApplication qapp(argc, argv);
    QApplication::setApplicationName(QStringLiteral("SimpleWebcam"));
    QApplication::setApplicationVersion(QStringLiteral(SW_VERSION_STR));
    QApplication::setDesktopFileName(QStringLiteral("simplewebcam"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/simplewebcam.png")));
    QApplication::setQuitOnLastWindowClosed(false);

    // One instance only: a second start just brings the first one forward.
    const QString serverName = QStringLiteral("simplewebcam-%1").arg(getuid());
    {
        QLocalSocket probe;
        probe.connectToServer(serverName);
        if (probe.waitForConnected(300))
        {
            probe.write("show");
            probe.waitForBytesWritten(300);
            return 0;
        }
    }
    QLocalServer::removeServer(serverName);
    QLocalServer server;
    server.listen(serverName);

    swlog::Init();
    swlog::Write(QStringLiteral("SimpleWebcam %1 starting (Qt %2%3)").arg(QStringLiteral(SW_VERSION_STR), QString::fromLatin1(qVersion()),
                                                                          app::sandboxOff ? QStringLiteral(", browser sandbox off") : QString()));
    swlog::Cleanup(swlog::Load().keepDays);

    // The private sound devices must exist before the overlay engine starts: it plays into the overlay sink.
    QString audioError;
    app::overlayRouted = pulse::EnsureVirtualDevices(&audioError);
    if (app::overlayRouted) qputenv("PULSE_SINK", pulse::kOverlaySink);
    else swlog::Write(QStringLiteral("audio: ") + audioError);

    Overlay overlay;
    AudioEngine audio;
    LoopbackOutput output;
    Pipeline pipeline(&output, [&overlay] { return overlay.Latest(); });
    pipeline.Start();

    MainWindow window(&overlay, &audio, &pipeline, &output);
    audio.Start(app::overlayRouted); // after the window has loaded the saved levels
    window.ShowTray();
    if (!startInTray || !QSystemTrayIcon::isSystemTrayAvailable()) window.show();

    QObject::connect(&server, &QLocalServer::newConnection, &window, [&] {
        while (QLocalSocket* s = server.nextPendingConnection())
        {
            s->deleteLater();
            window.Raise();
        }
    });

    const int rc = qapp.exec();
    swlog::Write(QStringLiteral("SimpleWebcam quitting"));
    pipeline.Stop();
    audio.Stop();
    return rc;
}
