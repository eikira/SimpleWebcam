# Building SimpleWebcam for Linux

The Linux version lives in `linux/` (Qt 6). It shares only `common/duck.h` with the other versions. The version number comes from the file `VERSION` in the repository root.

## On GitHub (all distributions at once)

**Actions** -> **Linux build** -> **Run workflow**. Pick `all` or one distribution. Each distribution is built in its own container, the unit tests run, and the package is uploaded:

| Choice | Container | Package |
|---|---|---|
| `ubuntu-24.04` | `ubuntu:24.04` | `.deb` |
| `ubuntu-26.04` | `ubuntu:26.04` | `.deb` |
| `debian-12` | `debian:12` | `.deb` |
| `debian-13` | `debian:13` | `.deb` |
| `fedora` | `fedora:latest` | `.rpm` |
| `arch` | `archlinux:latest` | `.pkg.tar.zst` (via `makepkg`, `linux/packaging/arch/PKGBUILD`) |

- Every distribution is its own job: one failing does not stop the others. Download the artifacts `SimpleWebcam-linux-<distribution>` from the run's summary page.
- With *release* ticked, all packages that were built land on the release of the current version (see [RELEASING.md](RELEASING.md)). A distribution that failed is simply missing there.
- Nothing starts by itself: uploading files to the repository does not run a build, only **Run workflow** does.
- If a container image name stops existing (a new distribution release replaces an old one), change its `image` in the `plan` job of `.github/workflows/linux.yml`.
- A package is meant for the distribution it was built on: its dependency list is generated from the libraries in that container.

## Build by hand (Ubuntu 24.04 and newer)

```sh
sudo apt install build-essential cmake ninja-build pkg-config file \
  qt6-base-dev qt6-webengine-dev libpulse-dev \
  v4l2loopback-dkms pulseaudio-utils

cmake -S linux -B build-linux -G Ninja -DCMAKE_INSTALL_PREFIX=/usr -DSW_BUILD_TESTS=ON
cmake --build build-linux
build-linux/tests/sw_tests                    # no camera or sound server needed
cmake --build build-linux --target package    # simplewebcam_<version>_amd64.deb
sudo apt install ./build-linux/simplewebcam_<version>_amd64.deb
```

### Other package formats

```sh
cmake -S linux -B build-linux -G Ninja -DCMAKE_INSTALL_PREFIX=/usr -DSW_PACKAGE_FORMAT=RPM   # DEB (default), RPM or NONE
cmake --build build-linux --target package
```

- **Fedora** build packages: `gcc-c++ cmake ninja-build rpm-build file qt6-qtbase-devel qt6-qtwebengine-devel qt6-qtwebchannel-devel qt6-qtdeclarative-devel qt6-qtpositioning-devel pulseaudio-libs-devel libglvnd-devel`. The camera module `kmod-v4l2loopback` comes from RPM Fusion and is only suggested.
- **Arch**: `SW_SRC=<repository root> makepkg -f` inside `linux/packaging/arch/`, as a normal user.
- The AppArmor profile is part of the `.deb` only.

## What the package installs

- `/usr/bin/simplewebcam`, desktop entry and icons
- `/etc/modprobe.d/simplewebcam.conf`: `v4l2loopback devices=1 video_nr=42 card_label=SimpleWebcam exclusive_caps=1`
- `/etc/modules-load.d/simplewebcam.conf`: loads the module at boot
- `/etc/apparmor.d/simplewebcam` (`.deb` only): allows the browser sandbox (user namespaces) on Ubuntu 23.10 and newer. Without it the app starts the browser engine with `--no-sandbox` and logs that.

Flatpak and Snap cannot load kernel modules, and an AppImage cannot install the module settings, so there is no such package.

## Running without the package

Load the camera module yourself, then start the program:

```sh
sudo modprobe v4l2loopback devices=1 video_nr=42 card_label=SimpleWebcam exclusive_caps=1
build-linux/simplewebcam
```

Useful: `SIMPLEWEBCAM_NO_SANDBOX=1` (browser sandbox off), `SIMPLEWEBCAM_CHROMIUM_FLAGS="..."` (extra browser flags), `simplewebcam --tray` (start hidden). Logs: `~/.local/state/SimpleWebcam/logs/` (switch on in Settings).

## What can be tested without hardware

The unit tests cover pixel conversion, the audio ring, ducking and the video pipeline (against a file sink). Camera capture, the loopback output, the kernel module, AppArmor behaviour, the tray and Wayland/GPU rendering need a real desktop.
