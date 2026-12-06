# AGENTS.md

Guidance for AI coding agents and new contributors working on SimpleWebcam.

## What this is
A Windows 11 virtual webcam with an HTML overlay and a virtual microphone, written in C++17, cross-compiled with MinGW on Linux. Read `README.md` (requirements, behaviour) and `docs/ARCHITECTURE.md` (design) first.

## Build and verify
```sh
sudo apt install g++-mingw-w64-x86-64-posix binutils-mingw-w64-x86-64 nsis
OUT=out ./build_mingw.sh        # OUT must be a relative directory name
```
- Optional VB-CABLE pack: unzip `VBCABLE_Driver_Pack46.zip` (unmodified, from vb-audio.com) into `third_party/vbcable46/`. Without it the installer is built without the driver step.
- A successful build prints `done -> out` and, with NSIS, creates `out/SimpleWebcam-Setup-<version>.exe`. Compiler warnings must stay at zero (`-Wall`).
- **Testing is only possible on a real Windows 11 PC.** Wine does not work, there is no emulator for the virtual camera. Say clearly in reports what was and was not tested.

## Linux version
`linux/` is a separate Qt 6 program (see `docs/BUILDING-LINUX.md`); build with `cmake -S linux -B build-linux -G Ninja -DSW_BUILD_TESTS=ON`, run `build-linux/tests/sw_tests`. Camera capture and the loopback output need a real machine with v4l2loopback and cannot be tested in a sandbox; say so in reports. `src/common/duck.h` is shared: after touching it, build both versions.

## macOS version
`macos/` is Swift without an Xcode project: `macos/build.sh` (see `docs/BUILDING-MACOS.md`), logic tests `macos/run-tests.sh`, CI in `.github/workflows/macos.yml`. It can only be compiled and tested on a Mac; say so in reports. `macos/App/Duck.swift` is a port of `src/common/duck.h`: change both together.

## Rules for changes
- Keep the app working: it is stable on Windows 11. Change as little as needed, never "tidy" working COM/threading code without a reason.
- No dead code, no leftover files, no duplicated helpers. Reuse what exists (`sw_log.h`, `sw_vcam_host.h`, `settings_ui.cpp` helpers).
- Everything is linked statically; do not add runtime DLL dependencies. `SimpleWebcamSource.dll` is loaded by Windows' Frame Server (service, LOCAL SERVICE), so it must not depend on anything in the user profile.
- Hand-written COM declarations live in `src/app/webview2_min.h` and `src/app/wgc_min.h`. Vtable slot order matters: a wrong slot crashes at runtime, not at compile time. Check against the official headers when adding methods.
- The installer must stay one file with an uninstaller. The VB-CABLE driver is bundled **unmodified**; never change it.
- UI is plain Win32, scaled with the DPI helper `S()`. New windows follow `settings_ui.cpp`.
- Version: `src/app/resource.h` (`SW_VERSION_STR`, `SW_VERSION_NUM`) and `src/app/res/app.manifest`. Add a line to `CHANGELOG.md`.
- Logging goes through `swlog::Write` (tags `app`, `service`, `vcam`). Do not log per frame; periodic lines every 5 s are fine.

## Things that were learned the hard way
- A virtual camera's size is fixed at creation. Output size changes go through `output.cfg`; the service re-creates the camera.
- Windows Graphics Capture of the overlay needs a real composition visual tree; the screenshot path (CDP) is the fallback and tops out near 20 fps.
- Process-loopback audio capture is taken **after** the session volume: muting the browser's session silences it. The engine turns it down to 0.3 % and boosts the capture instead (see `audio_engine.cpp`).
- VB-CABLE endpoints are found by friendly name (contains "virtual cable"); the monitor output must never be the cable itself.
- Installer: detect VB-CABLE by the registry service key `VBAudioVACMME` (the driver files are in the driver store, not in `System32\drivers`).
- Media Foundation is missing on Windows N/KN editions; the app cannot start there, so the installer checks `mfplat.dll`.
- `MFCreateVirtualCamera` needs Windows 11 build 22000. Windows 10 would need a different (DirectShow) design.

## Release checklist
1. Bump version (see above), update `CHANGELOG.md`.
2. Clean build with the VB-CABLE pack present, installer starts and shows the driver step.
3. On Windows 11: fresh install, restart, camera and microphone visible in a browser test, overlay, Settings, About, uninstall.
4. Zip the installer for the GitHub release; the source repository does not contain binaries except `third_party/WebView2Loader.dll`.
