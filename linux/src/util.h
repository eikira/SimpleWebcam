// Small helpers shared by the windows.
#pragma once
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>

namespace app
{
// Set by main(): the overlay's sound goes to the private sink / the browser sandbox is switched off.
extern bool overlayRouted;
extern bool sandboxOff;
} // namespace app

// Opens a web address or folder with the desktop's default program. The program must not inherit PULSE_SINK
// (it makes every sound of this process go to the overlay's private sink), so it gets a cleaned environment.
inline void OpenExternal(const QString& target)
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove(QStringLiteral("PULSE_SINK"));
    QProcess p;
    p.setProgram(QStringLiteral("xdg-open"));
    p.setArguments({ target });
    p.setProcessEnvironment(env);
    p.startDetached();
}
