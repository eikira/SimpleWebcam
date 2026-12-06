// HTML overlay: renders a web page (URL or local file) with a transparent
// background in a hidden WebView2 and blends it over NV12 camera frames.
#pragma once
#include <windows.h>
#include <stdint.h>
#include <memory>
#include <string>
#include <vector>

// One rendered overlay image, already converted to what the blender needs.
struct OverlayFrame
{
    UINT32 w = 0, h = 0;
    std::vector<uint8_t> y;      // w*h, premultiplied luma
    std::vector<uint8_t> a;      // w*h, alpha
    std::vector<uint8_t> uv;     // (w/2)*(h/2)*2, premultiplied chroma (U,V interleaved)
    std::vector<uint8_t> aHalf;  // (w/2)*(h/2), alpha for chroma
    UINT32 x0 = 0, y0 = 0, x1 = 0, y1 = 0; // bounding box of non-transparent pixels (x1,y1 exclusive); empty if x1<=x0
};

class Overlay
{
public:
    enum class State { Off, Starting, Running, Error };
    struct Status
    {
        State state = State::Off;
        std::wstring message;  // error text
        double fps = 0;        // overlay renders per second
        bool gpu = false;         // frames come from the GPU capture (not screenshots)
        bool interactive = false; // the clickable overlay window is open
    };

    ~Overlay() { Stop(); }

    void Start();   // starts the overlay thread (cheap; the browser is only created when enabled)
    void Stop();

    // source: what the user typed (URL or file path). outW/outH: size of the camera output.
    void Configure(const std::wstring& source, bool enabled, UINT32 outW, UINT32 outH);
    void Reload();
    // Opens (or closes) a normal window showing the overlay page so it can be clicked.
    void SetInteractive(bool on);
    Status GetStatus();
    // process id of the overlay browser (0 while none runs); its sound is what the audio engine captures
    DWORD BrowserPid();

    // Blends the newest overlay image into an NV12 frame (pitch = W). Cheap when there is none.
    void Composite(uint8_t* nv12, UINT32 W, UINT32 H);

    // "https://..." / file path -> URL to navigate to; empty + error text if it makes no sense.
    static std::wstring ResolveSource(const std::wstring& text, std::wstring* error);

    struct Impl; // internal
private:
    Impl* m = nullptr;
};
