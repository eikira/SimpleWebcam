# Architecture

```
 real webcam ──► SimpleWebcam.exe ──(shared memory, NV12)──► SimpleWebcamSource.dll ──► video apps
                  │  ▲                                          (inside Windows' Frame Server)
   HTML page ─────┘  │ overlay blended in                                ▲
   (WebView2)        │                                                   │ creates and owns the camera
                     └── settings, output size (output.cfg) ──► SimpleWebcamService.exe (LocalSystem)

 real mic ─┐                                    ┌─► VB-CABLE ─► "SimpleWebcam Microphone" (apps record this)
           ├─► audio engine (WASAPI, mixer) ────┤
 overlay  ─┘                                    └─► default playback device (monitor, what you hear)
 sound
```

## Components

| Part | Where | Job |
|---|---|---|
| **SimpleWebcam.exe** | `windows/src/app/` | Tray app and control window. Captures the webcam, blends the overlay, writes frames, runs the audio engine. Runs as the normal user. |
| **SimpleWebcamSource.dll** | `windows/src/vcam/` | The virtual camera: a COM media source that Windows' Frame Server loads. Reads the newest frame from shared memory, or shows a "no signal" pattern. |
| **SimpleWebcamService.exe** | `windows/src/service/` | Windows service (LocalSystem, automatic start). Creates the camera with `MFCreateVirtualCamera` (System lifetime, all users), re-creates it when `output.cfg` changes, renames the VB-CABLE devices, deletes old logs. |
| **Installer** | `windows/installer/SimpleWebcam.nsi` | Registers the DLL, installs the service, installs the VB-CABLE driver silently if missing, adds an uninstaller. |

## Video path

1. `webcam.cpp` reads the camera through a Media Foundation source reader. Its video processor decodes, scales and converts to **NV12** at the output size, on the GPU when possible.
2. `capture_engine.cpp` runs this on a background thread and, if the overlay is on, calls `Overlay::Composite()` to blend the overlay onto the NV12 planes.
3. `sw_producer.h` writes the frame into one of **3 slots** of the shared mapping `Global\SimpleWebcam_Frames_v2` (layout in `windows/include/sw_shared.h`: sequence counter per slot, "latest" index, up to 4096 x 2304). The DLL creates the mapping because it runs as a service, the app opens it.
4. `frame_feed.cpp` in the DLL picks the latest complete slot for every requested frame.

The camera size is fixed when a virtual camera is created. The app therefore writes the wanted size and frame rate to `%ProgramData%\SimpleWebcam\config\output.cfg` (`width height fpsNum fpsDen`); the service notices the change and re-creates the camera.

## Overlay (`windows/src/app/overlay.cpp`)

A hidden WebView2 window (transparent background, fixed 1920 x 1080) loads the URL or file. Frames are taken in this order, with automatic fallback:

1. **GPU capture**: the WebView is hosted in a Windows.UI.Composition visual tree and captured with Windows Graphics Capture (`CreateFromVisual`, free-threaded frame pool). Stable 30+ fps.
2. **CDP screenshots**: `Page.captureScreenshot` over the DevTools protocol, PNG decoded on a worker thread (about 15 to 25 fps).
3. **CapturePreview** (slowest).

Each frame is converted to premultiplied NV12 planes plus alpha with a bounding box, so blending only touches the changed region. *Interact* turns the host window into a visible, topmost window and forwards mouse input to the composition controller.

## Audio (`windows/src/app/audio_engine.cpp`)

- **Microphone**: WASAPI shared, event driven, converted to 48 kHz float stereo.
- **Overlay sound**: WASAPI **process loopback** of the WebView2 browser process tree, so only the page is captured, not other apps.
- **Rings and renderers**: both sources go through small ring buffers (about 40 ms target) into two render clients: the **virtual mic** (VB-CABLE playback endpoint, found by its friendly name) and the **monitor** (Windows default playback device, never the cable itself). Gains and mutes are software, ramped per block, hard clipped.
- **Browser direct sound**: the page also plays on the speakers. A real mute would silence the loopback capture too (it is taken after the session volume), so the engine turns the browser's sessions down to 0.3 % and boosts the capture by the inverse. It tests this on the first sound; if the capture dies it falls back to "direct" mode (monitor controls inactive). See `Control()` and the `[audio] overlay sound:` log lines.
- **Ducking** (`common/duck.h`, shared with Linux and, as a port, macOS; optional): in the virtual-mic render only, the overlay gain is lowered while the microphone (before its gain, not when muted towards the virtual mic) is above a threshold: 20 ms down, 100 ms hold, 250 ms back up. Threshold and depth are set in Settings (registry `DuckOn`, `DuckThreshold`, `DuckTo`). The monitor path is not ducked.
- **Device name**: the service renames the VB-CABLE endpoints to "SimpleWebcam Microphone" (`IPolicyConfig`, best effort, a few attempts per device).

## Settings and logs

- UI settings: `HKCU\Software\SimpleWebcam`. Autostart: `HKCU\...\Run`.
- Logging settings: `%ProgramData%\SimpleWebcam\config\settings.cfg` (`logging=1`, `keepdays=14`), read by the app, the service and the DLL.
- Logs: `%ProgramData%\SimpleWebcam\logs\<tag>-<exe>-<pid>.log`, one per process run, rotated at about 4 MB, old ones deleted by the app and the service (`windows/src/common/sw_log.h`).

## Source map (Windows, `windows/`)

```
windows/include/sw_shared.h   shared-memory protocol (app <-> DLL), output.cfg helpers
windows/src/common/           logging, console output, producer side, MF compat declarations, vcam host helper
windows/src/app/              main.cpp (window, tray), webcam.cpp, capture_engine.cpp, overlay.cpp,
                              audio_engine.cpp, settings_ui.cpp (Settings + About), *_min.h (COM declarations)
windows/src/vcam/            media source DLL
windows/src/service/         camera service
windows/installer/           NSIS script
windows/third_party/         WebView2 loader, notices, place for the VB-CABLE pack
windows/build_mingw.sh       the build
common/duck.h                code shared by all three versions (overlay ducking)
```

## Linux version (`linux/`)

A separate Qt 6 program; only `common/duck.h` is shared with the other versions.

```
linux/src/v4l2cam.*      webcams: V4L2 mmap capture (YUYV, UYVY, NV12, I420, MJPG, RGB24, BGR24)
linux/src/convert.*      pixel formats <-> RGB32 / YUYV
linux/src/overlay.*      hidden QtWebEngine page rendered to an ARGB image every 33 ms; mouse/keys forwarded for "Interact"
linux/src/pipeline.*     newest camera frame + overlay -> output size -> YUYV, own thread
linux/src/v4l2out.*      writes YUYV into the v4l2loopback device labelled "SimpleWebcam"
linux/src/pulsectl.*     pactl: private sinks, the virtual microphone, device lists
linux/src/audio.*        pa_simple threads: microphone + overlay -> mix -> virtual microphone, monitor, ducking
linux/src/mainwindow.*   window, tray, autostart;  settingsdialog.*  Settings and About
```

Audio: two null sinks are created, `simplewebcam_overlay_sink` and `simplewebcam_mic_sink`, plus a remap source `simplewebcam_microphone` ("SimpleWebcam Microphone") on the monitor of the second. The process sets `PULSE_SINK` so that the browser engine plays into the overlay sink only; the overlay is then captured from that sink's monitor, mixed with the real microphone, and written to the mic sink. Because the overlay has no direct path to the speakers, muting its monitor is a real mute. Own streams always name their devices explicitly; programs started from the app (xdg-open) get an environment without `PULSE_SINK`.

Camera: v4l2loopback runs with `exclusive_caps=1`, so the device is only visible as a camera while a producer (this app) has it open.

## macOS version (`macos/`)

Swift, compiled by `macos/build.sh` (no Xcode project). Two executables in one bundle:

```
macos/Extension/   camera extension (CoreMediaIO): a source stream (what other apps see) and a sink stream (where the app delivers pictures)
macos/App/         the app: AVFoundation capture, WKWebView overlay (photographed ~30x/s), Core Image compositor,
                   sink client (CMIO queue), extension activation, audio mix, window
macos/Shared/      names shared by both
```

Pictures: camera + overlay -> Core Image -> BGRA pixel buffer -> the sink stream's queue -> the extension keeps the newest one and offers it on the source stream at 30 fps (a dark card when the app sends nothing), scaled to the format the other app chose.

Audio: the real microphone (AVAudioEngine) and the overlay sound (ScreenCaptureKit, audio of this app only) are resampled to 48 kHz into two ring buffers; the output engine's render callback mixes them with levels, mutes and ducking (`macos/App/Duck.swift`, a port of `common/duck.h`) and plays into the VB-CABLE device. The overlay keeps playing on the speakers as well.
