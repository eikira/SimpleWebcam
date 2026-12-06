# Building SimpleWebcam for Windows

The Windows version lives in `windows/`. It is cross-compiled for Windows x64 with MinGW-w64 on Linux (tested on Ubuntu 24.04 and 26.04). Nothing else is needed: no Visual Studio, no NuGet, no CMake. Everything is linked statically, so no runtime DLLs ship with the app (important, because Windows' camera service loads `SimpleWebcamSource.dll`).

## On GitHub

**Actions** -> **Windows build** -> **Run workflow** does everything below on a GitHub machine and, with *release* ticked, puts `SimpleWebcam-Setup-<version>.zip` on the release of the current version (see [RELEASING.md](RELEASING.md)). To bundle the VB-CABLE driver, upload `VBCABLE_Driver_Pack46.zip` (unmodified) into `windows/third_party/vbcable46/` first, or give its address in the input `vbcable_url`, or set the repository variable `VBCABLE_WIN_ZIP_URL`; untick *Bundle the VB-CABLE driver pack* to build without it. The artifact `SimpleWebcam-<version>-Windows-installer` is the same zip. The workflow runs on Ubuntu 24.04, fixed on purpose, so that a newer GitHub image cannot change the compiler unnoticed.

## 1. Toolchain

```sh
sudo apt install g++-mingw-w64-x86-64-posix binutils-mingw-w64-x86-64 nsis
```

Tested with GCC 13.2 (`x86_64-w64-mingw32-g++-posix`) on Ubuntu 24.04 (mingw-w64 11.0.1, binutils 2.41, NSIS 3.09) and on Ubuntu 26.04 (mingw-w64 13.0.0, binutils 2.45, NSIS 3.10). `windres` comes with binutils. Other compilers can be chosen with `CXX=... WINDRES=...`.

## 2. VB-CABLE driver (optional but recommended)

The installer carries the VB-CABLE driver, which is not part of this repository. Download `VBCABLE_Driver_Pack46.zip` from <https://vb-audio.com/Cable/> and unzip it **unmodified** into `windows/third_party/vbcable46/` (details in that folder). Without it the build still works and produces an installer without the driver step; the script says so.

## 3. Build

```sh
OUT=out sh windows/build_mingw.sh
```

`OUT` must be a **relative** directory name (NSIS needs it) and is created inside `windows/`. Result in `windows/$OUT/`:

| File | What |
|---|---|
| `SimpleWebcam.exe` | tray app and control window |
| `SimpleWebcamService.exe` | background service that keeps the virtual camera registered |
| `SimpleWebcamSource.dll` | the virtual camera (media source loaded by Windows' Frame Server) |
| `SimpleWebcam-Setup-<version>.exe` | installer with uninstaller, built when `makensis` is found |

The version is written once, in the file `VERSION` in the repository root. Windows also keeps it in `windows/src/app/resource.h` and `windows/src/app/res/app.manifest`; run `sh scripts/apply-version.sh` after changing `VERSION` to copy it there (the build refuses to run when they differ, and the GitHub workflow does the copy itself).

## 4. Test

There is no emulator for the virtual camera. Test on a real Windows 11 machine:

1. Run the setup (administrator), restart Windows.
2. Open the app, pick a camera, then open a video app or <https://webcammictest.com> and choose "SimpleWebcam".
3. Logs: `C:\ProgramData\SimpleWebcam\logs`. The service log (`service-*.log`) shows camera creation, the app log (`app-*.log`) shows capture, overlay and audio levels.

Wine does not work for this project (the camera components need Windows' Frame Server).

## Notes

- `windows/src/app/webview2_min.h` and `windows/src/app/wgc_min.h` are hand-written COM declarations (WebView2, Windows.UI.Composition, Graphics Capture) so that no SDK or WinRT headers are needed. `windows/third_party/WebView2Loader.dll` is the loader from Microsoft's WebView2 SDK and is loaded dynamically.
- The NSIS script (`windows/installer/SimpleWebcam.nsi`) defines `NO_VBCABLE` automatically when the driver pack is missing.
