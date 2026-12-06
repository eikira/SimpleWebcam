# Building SimpleWebcam for Linux

Everything needed is in this repository (`linux/` plus `src/common/duck.h`).

## Dependencies (Ubuntu 24.04 and newer)

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
  qt6-base-dev qt6-webengine-dev libpulse-dev \
  v4l2loopback-dkms pulseaudio-utils
```

## Build, test, package

```sh
cmake -S linux -B build-linux -G Ninja -DSW_BUILD_TESTS=ON
cmake --build build-linux
build-linux/tests/sw_tests            # no camera or sound server needed
cmake -S linux -B build-linux -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build-linux --target package   # simplewebcam_0.8.0_amd64.deb
sudo apt install ./build-linux/simplewebcam_0.8.0_amd64.deb
```

The package's dependency list is generated from the build machine's libraries (Ubuntu 24.04 names such as `libqt6core6t64`). Build on the oldest release you want to support.

## What the package installs

- `/usr/bin/simplewebcam`, desktop entry and icons
- `/etc/modprobe.d/simplewebcam.conf`: `v4l2loopback devices=1 video_nr=42 card_label=SimpleWebcam exclusive_caps=1`
- `/etc/modules-load.d/simplewebcam.conf`: loads the module at boot
- `/etc/apparmor.d/simplewebcam`: allows the browser sandbox (user namespaces) on Ubuntu 23.10 and newer. Without this profile the app starts the browser engine with `--no-sandbox` and logs it.

## Running without the package

Load the camera module yourself, then start the program:

```sh
sudo modprobe v4l2loopback devices=1 video_nr=42 card_label=SimpleWebcam exclusive_caps=1
build-linux/simplewebcam
```

Useful: `SIMPLEWEBCAM_NO_SANDBOX=1` (browser sandbox off), `SIMPLEWEBCAM_CHROMIUM_FLAGS="..."` (extra browser flags), `simplewebcam --tray` (start hidden). Logs: `~/.local/state/SimpleWebcam/logs/` (enable in Settings).

## What can be tested without hardware

The unit tests cover pixel conversion, the audio ring, ducking and the video pipeline (against a file sink). Camera capture, the loopback output, the kernel module, AppArmor behaviour, the tray and Wayland/GPU rendering need a real desktop.
