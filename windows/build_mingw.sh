#!/bin/sh
# Cross-compiles SimpleWebcam for Windows x64 with MinGW-w64 (Linux host).
# Everything is linked statically so no MinGW runtime DLLs are needed, which
# matters because Windows' Frame Server service loads SimpleWebcamSource.dll.
set -e
cd "$(dirname "$0")"
# the version number lives in ../VERSION; resource.h and app.manifest must say the same (sh ../scripts/apply-version.sh fixes that)
sh ../scripts/apply-version.sh --check
OUT=${OUT:-out}
mkdir -p "$OUT"
CXX=${CXX:-x86_64-w64-mingw32-g++-posix}
FLAGS="-std=c++17 -O2 -municode -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 -DNTDDI_VERSION=0x0A00000C -Wall -Wno-unknown-pragmas -Wno-missing-braces"
LINK="-static -static-libgcc -static-libstdc++ -s"

echo "== SimpleWebcamSource.dll"
$CXX $FLAGS -shared -o "$OUT/SimpleWebcamSource.dll" \
    src/vcam/dllmain.cpp src/vcam/media_source.cpp src/vcam/media_stream.cpp src/vcam/frame_feed.cpp \
    src/vcam/SimpleWebcamSource.def \
    $LINK -lmfplat -lmfuuid -lole32 -loleaut32 -luuid -ladvapi32 -lpropsys

echo "== SimpleWebcam.exe"
WINDRES=${WINDRES:-x86_64-w64-mingw32-windres}
$WINDRES -I src/app -O coff -o "$OUT/app_res.o" src/app/res/app.rc
$CXX $FLAGS -mwindows -o "$OUT/SimpleWebcam.exe" src/app/main.cpp src/app/webcam.cpp src/app/capture_engine.cpp src/app/overlay.cpp src/app/audio_engine.cpp src/app/settings_ui.cpp "$OUT/app_res.o" \
    $LINK -lmfreadwrite -lmfplat -lmf -lmfuuid -lole32 -luuid -ladvapi32 -lshell32 -lcomctl32 -luser32 -lgdi32 -ld3d11 \
    -lshlwapi -lcomdlg32 -lwindowscodecs -ldxguid -lwinmm -lmmdevapi -loleaut32 -lpropsys

echo "== SimpleWebcamService.exe"
$CXX $FLAGS -o "$OUT/SimpleWebcamService.exe" src/service/service_main.cpp \
    $LINK -lmfplat -lmf -lmfuuid -lole32 -luuid -ladvapi32
echo "done -> $OUT"

if command -v makensis >/dev/null 2>&1; then
    echo "== installer"
    VERSION=$(tr -d ' \r\n' < ../VERSION)
    EXTRA=""
    if [ ! -f third_party/vbcable46/VBCABLE_Setup_x64.exe ]; then
        echo "NOTE: third_party/vbcable46 (VB-CABLE driver pack) not found - building the installer WITHOUT the driver (see docs/BUILDING-WINDOWS.md)"
        EXTRA="-DNO_VBCABLE"
    fi
    (cd installer && makensis -V2 -DVERSION="$VERSION" -DBIN="../$OUT" $EXTRA SimpleWebcam.nsi)
    mv -f "installer/SimpleWebcam-Setup-$VERSION.exe" "$OUT/"
fi
