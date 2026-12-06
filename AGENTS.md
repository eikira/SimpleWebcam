# AGENTS.md

Guidance for AI coding agents and new contributors working on SimpleWebcam.

## What this is
A virtual webcam with an HTML overlay and a virtual microphone for three systems, one folder each:

| Folder | System | Language | Built by |
|---|---|---|---|
| `windows/` | Windows 11 | C++17, MinGW cross-compile on Linux, NSIS installer | `windows/build_mingw.sh`, workflow `windows.yml` |
| `linux/` | Linux | C++17, Qt 6 + QtWebEngine, PulseAudio, v4l2loopback | CMake, workflow `linux.yml` |
| `macos/` | macOS 13+ | Swift without an Xcode project, CoreMediaIO camera extension | `macos/build.sh`, workflow `macos.yml` |

`common/duck.h` (overlay ducking) is shared; `macos/App/Duck.swift` is a port of it, so change both together and build all versions after touching it. Read `README.md` (requirements, behaviour) and `docs/ARCHITECTURE.md` (design) first.

## Version and releases
- The version is the file `VERSION`. Windows also keeps it in `windows/src/app/resource.h` and `windows/src/app/res/app.manifest`: run `sh scripts/apply-version.sh` after changing it.
- Every version needs a `## <version>` section in `CHANGELOG.md`; it becomes the release description.
- The three workflows put their files on the release `v<version>` (see `docs/RELEASING.md`). Nobody writes release texts or tags by hand.

## Build and verify
- **Windows:** `sudo apt install g++-mingw-w64-x86-64-posix binutils-mingw-w64-x86-64 nsis`, then `OUT=out sh windows/build_mingw.sh` (OUT is a relative name, created inside `windows/`). Optional VB-CABLE pack: unzip `VBCABLE_Driver_Pack46.zip` unmodified into `windows/third_party/vbcable46/`; without it the installer has no driver step. Compiler warnings must stay at zero. **Testing is only possible on a real Windows 11 PC** (Wine does not work).
- **Linux:** `cmake -S linux -B build-linux -G Ninja -DSW_BUILD_TESTS=ON`, build, run `build-linux/tests/sw_tests` (`QT_QPA_PLATFORM=offscreen`). Camera capture, the loopback output, tray, AppArmor and Wayland need a real machine.
- **macOS:** only a Mac (or the workflow) can compile it: `bash macos/run-tests.sh`, `bash macos/build.sh`. Say in reports that it was not run.
- Always say clearly in reports what was and was not tested.

## Rules for changes
- Keep what works: Windows 11 is stable and tested by the owner. Change as little as needed, never "tidy" working COM/threading code without a reason.
- No dead code, no leftover files, no duplicated helpers. Reuse what exists (`windows/src/common/sw_log.h`, `windows/src/common/sw_vcam_host.h`, the helpers in `windows/src/app/settings_ui.cpp`).
- Windows is linked statically; do not add runtime DLL dependencies. `SimpleWebcamSource.dll` is loaded by Windows' Frame Server (service, LOCAL SERVICE), so it must not depend on anything in the user profile.
- Hand-written COM declarations live in `windows/src/app/webview2_min.h` and `windows/src/app/wgc_min.h`. Vtable slot order matters: a wrong slot crashes at runtime, not at compile time. Check against the official headers when adding methods.
- The Windows installer stays one file with an uninstaller. The VB-CABLE driver is bundled **unmodified** (Windows and macOS); never change it. The owner has allowed bundling it; do not ask again.
- Windows UI is plain Win32, scaled with the DPI helper `S()`; new windows follow `windows/src/app/settings_ui.cpp`.
- Logging on Windows goes through `swlog::Write` (tags `app`, `service`, `vcam`); do not log per frame, periodic lines every 5 s are fine.
- Paths in documents must exist. After moving files, search all `.md` and `.yml` files for the old path.
- In workflows call scripts with `bash script` or `sh script`: the executable bit can get lost when files are uploaded through the GitHub web page. The VB-CABLE packs go into `windows/third_party/vbcable46/` (zip) and `macos/third_party/` (`.dmg`) of the **private** repository only.

## Things that were learned the hard way
- A virtual camera's size is fixed at creation. Output size changes go through `output.cfg`; the service re-creates the camera.
- Windows Graphics Capture of the overlay needs a real composition visual tree; the screenshot path (CDP) is the fallback and tops out near 20 fps.
- Process-loopback audio capture is taken **after** the session volume: muting the browser's session silences it. The engine turns it down to 0.3 % and boosts the capture instead (see `windows/src/app/audio_engine.cpp`).
- VB-CABLE endpoints are found by friendly name (contains "virtual cable"); the monitor output must never be the cable itself.
- Installer: detect VB-CABLE by the registry service key `VBAudioVACMME` (the driver files are in the driver store, not in `System32\drivers`).
- Media Foundation is missing on Windows N/KN editions; the app cannot start there, so the installer checks `mfplat.dll`.
- `MFCreateVirtualCamera` needs Windows 11 build 22000. Windows 10 would need a different (DirectShow) design.
- macOS: the `macos-14` runner is retired (use `macos-15`); `AVCaptureSession.Preset.inputPriority` does not exist on macOS; `.continuityCamera` needs `#available(macOS 14.0, *)`; a camera extension only installs from a Developer ID signed build.
- Linux: Flatpak and Snap cannot load kernel modules; Ubuntu 23.10+ restricts the browser sandbox through AppArmor, hence the profile in the `.deb`.
- Windows: MinGW-w64 13.x no longer pulls `MAKEFOURCC` in through other headers (11.x did), so the code uses numeric constants. The `ubuntu-latest` image moved from MinGW 11 to 13 without notice, hence `windows.yml` is fixed to `ubuntu-24.04`. After touching Windows sources, also compile them against the newer headers.
- Linux: the slim container images (`ubuntu:*`, `debian:*`) lack the `file` command that CPack needs for the dependency list of `.deb` and `.rpm`; the workflow installs it.
- The workflows start only with **Run workflow**, on purpose: the GitHub upload page takes at most 100 files at a time and may skip dot-folders such as `.github`, so a push trigger would build half-uploaded states. After an upload, check on the repository page that `.github` and all folders are there.

## Release checklist
1. Change `VERSION`, run `sh scripts/apply-version.sh`, add the `CHANGELOG.md` section.
2. Windows: clean build with the VB-CABLE pack, installer starts and shows the driver step; on Windows 11: fresh install, restart, camera and microphone visible in a browser test, overlay, Settings, About, uninstall.
3. Run the three workflows (see `docs/RELEASING.md`) and check the release page.
