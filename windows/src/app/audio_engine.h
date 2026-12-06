// Audio side of SimpleWebcam.
//
//   real microphone  --\                       /--> "virtual microphone" (VB-CABLE input; apps record its output)
//                       +--> per-channel gain --+
//   overlay (browser) --/  (+ mute)             \--> monitor (default playback device, what you hear)
//
// The browser's own sound is captured with WASAPI process loopback. Its direct
// output is muted when that does not silence the capture, so it is then heard
// only through the monitor path; otherwise it plays directly.
// All gains are software only; the Windows mixer is never touched.
//
// Ducking (optional): while the microphone is louder than a threshold, the overlay is lowered in the
// virtual microphone only (20 ms down, 250 ms back up), so the people you talk to hear you over it.
#pragma once
#include <windows.h>
#include <atomic>
#include <string>
#include <vector>

struct AudioDevice
{
    std::wstring id;
    std::wstring name;
};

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
        bool cableFound = false;   // VB-CABLE present (both ends)
        bool micOk = false;        // microphone capture running
        bool overlayOk = false;    // overlay sound capture running
        bool vmicOk = false;       // writing into the virtual microphone
        bool monitorOk = false;    // writing to the playback device
        float micPeak = 0;         // 0..1, recent
        float overlayPeak = 0;
        int windowsMicPercent = -1; // the microphone's own Windows level (read only), -1 unknown
        bool overlayDirect = false; // overlay sound is heard directly (the monitor controls cannot apply)
        bool overlayLowered = false; // ducking is lowering the overlay right now
    };

    ~AudioEngine() { Stop(); }
    void Start();
    void Stop();

    // empty = the Windows default microphone
    void SetMicDevice(const std::wstring& id);
    // process id of the overlay browser (0 = none); its sound is captured and its direct output muted
    void SetOverlayPid(DWORD pid);
    Status GetStatus();

    AudioMix mix;

    // Active microphones (the virtual cable itself is left out).
    static std::vector<AudioDevice> ListMics();
    // VB-CABLE installed and visible to Windows?
    static bool CableInstalled();

    struct Impl;

private:
    Impl* m = nullptr;
};
