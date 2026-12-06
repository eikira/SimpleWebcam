// Audio side of the Linux app (PulseAudio API, works on PulseAudio and PipeWire).
//
//   real microphone  --\                        /--> virtual microphone (null sink "simplewebcam_mic_sink" -> source "SimpleWebcam Microphone")
//                       +--> per-channel gain ---+
//   overlay (browser) --/  (+ mute, ducking)     \--> monitor (default playback device, what you hear)
//
// The overlay's WebEngine plays into its own private sink, so unlike on Windows its sound is never heard
// directly: it reaches you only through the monitor path, and a mute really mutes.
#pragma once
#include <QString>
#include <atomic>
#include <memory>
#include <thread>

struct AudioMix
{
    std::atomic<float> micOut{ 1.0f }, micMon{ 1.0f }, ovOut{ 1.0f }, ovMon{ 1.0f };
    std::atomic<bool> micOutMute{ false }, micMonMute{ true }, ovOutMute{ false }, ovMonMute{ false };
    std::atomic<bool> duckOn{ false };
    std::atomic<float> duckThr{ 0.08f }; // microphone level (0..1) above which the overlay is lowered
    std::atomic<float> duckTo{ 0.25f };  // overlay gain while lowered (0..1)
};

class AudioEngine
{
public:
    struct Status
    {
        bool micOk = false;      // microphone capture running
        bool overlayOk = false;  // overlay sound capture running
        bool vmicOk = false;     // writing into the virtual microphone
        bool monitorOk = false;  // writing to the playback device
        float micPeak = 0;       // 0..1, recent
        float overlayPeak = 0;
        bool overlayLowered = false; // ducking is lowering the overlay right now
    };

    AudioEngine();
    ~AudioEngine();

    // overlayRouted: the overlay's sound goes to the private sink (otherwise it cannot be captured)
    void Start(bool overlayRouted);
    void Stop();
    // empty = the system's default microphone
    void SetMicDevice(const QString& sourceName);
    // name of the playback device the monitor path uses (the system default sink)
    void SetMonitorSink(const QString& sinkName);
    Status GetStatus() const;

    AudioMix mix;

    struct Impl;

private:
    std::unique_ptr<Impl> m;
};
