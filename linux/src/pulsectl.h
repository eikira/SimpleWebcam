// Talks to PulseAudio / PipeWire (through its PulseAudio compatibility) with the `pactl` tool.
// Everything here blocks for a few milliseconds, so call it from the GUI thread only at a low rate.
#pragma once
#include <QList>
#include <QString>

namespace pulse
{
// names of the devices SimpleWebcam creates (a PulseAudio "null sink" pair and a source made from it)
extern const char* const kOverlaySink;     // the overlay's sound is played here; we capture its monitor
extern const char* const kMicSink;         // we play the mix here
extern const char* const kVirtualMic;      // the source apps use as microphone ("SimpleWebcam Microphone")

struct Source
{
    QString name;
    QString description;
    int volumePercent = -1; // the source's own level, -1 unknown
};

struct ServerInfo
{
    bool ok = false;
    QString serverName;     // e.g. "PulseAudio (on PipeWire 1.0.5)"
    QString defaultSink;
    QString defaultSource;
};

ServerInfo Info();
// Real microphones (no monitors, not our own virtual microphone).
QList<Source> Microphones();
// Creates the two sinks and the virtual microphone when they do not exist yet. Returns true when all three exist.
bool EnsureVirtualDevices(QString* error);
bool VirtualDevicesPresent();
}
