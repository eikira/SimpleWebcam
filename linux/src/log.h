// Log files of the Linux app: ~/.local/state/SimpleWebcam/logs/app-<pid>.log, 4 MB each, old ones deleted.
#pragma once
#include <QString>

namespace swlog
{
struct Settings
{
    bool enabled = true;
    int keepDays = 14;
};

Settings Load();
void Save(const Settings& s);
QString Dir();
void Init();                    // opens the log file of this process (when logging is on)
void Write(const QString& msg); // one line; thread safe
int Cleanup(int keepDays);      // deletes log files older than keepDays (0 = all but the current one); returns how many
}
