# Building SimpleWebcam

SimpleWebcam is cross-compiled for Windows x64 with MinGW-w64 on Linux (tested on Ubuntu 24.04). Nothing else is needed: no Visual Studio, no NuGet, no CMake. Everything is linked statically, so no runtime DLLs ship with the app (important, because Windows' camera service loads `SimpleWebcamSource.dll`).

## 1. Toolchain

```sh
sudo apt install g++-mingw-w64-x86-64-posix binutils-mingw-w64-x86-64 nsis
```

Tested with GCC 13 (`x86_64-w64-mingw32-g++-posix`), binutils 2.41, NSIS 3.09. `windres` comes with binutils. Other compilers can be chosen with `CXX=... WINDRES=...`.

## 2. VB-CABLE driver (optional but recommended)

The installer carries the VB-CABLE driver, which is not part of this repository. Download `VBCABLE_Driver_Pack46.zip` from <https://vb-audio.com/Cable/> and unzip it **unmodified** into `third_party/vbcable46/` (details in that folder). Without it the build still works and produces an installer without the driver step; the script says so.

## 3. Build

```sh
OUT=out ./build_mingw.sh
```

`OUT` must be a **relative** directory name (NSIS needs it). Result in `$OUT/`:

| File | What |
|---|---|
| `SimpleWebcam.exe` | tray app and control window |
| `SimpleWebcamService.exe` | background service that keeps the virtual camera registered |
| `SimpleWebcamSource.dll` | the virtual camera (media source loaded by Windows' Frame Server) |
| `SimpleWebcam-Setup-<version>.exe` | installer with uninstaller, built when `makensis` is found |

The version comes from `src/app/resource.h` (`SW_VERSION_STR`, `SW_VERSION_NUM`); keep `src/app/res/app.manifest` in step.

## 4. Test

There is no emulator for the virtual camera. Test on a real Windows 11 machine:

1. Run the setup (administrator), restart Windows.
2. Open the app, pick a camera, then open a video app or <https://webcammictest.com> and choose "SimpleWebcam".
3. Logs: `C:\ProgramData\SimpleWebcam\logs`. The service log (`service-*.log`) shows camera creation, the app log (`app-*.log`) shows capture, overlay and audio levels.

Wine does not work for this project (the camera components need Windows' Frame Server).

## Notes

- `src/app/webview2_min.h` and `src/app/wgc_min.h` are hand-written COM declarations (WebView2, Windows.UI.Composition, Graphics Capture) so that no SDK or WinRT headers are needed. `third_party/WebView2Loader.dll` is the loader from Microsoft's WebView2 SDK and is loaded dynamically.
- The NSIS script defines `NO_VBCABLE` automatically when the driver pack is missing.
