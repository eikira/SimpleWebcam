# SimpleWebcam

A free virtual webcam for Windows 11, Linux and macOS. It takes your real webcam, lays an **HTML page on top of it** (a stream overlay, alerts, a chat box, anything a browser can show) and offers the result to every video app as the camera **"SimpleWebcam"**. A matching virtual microphone, **"SimpleWebcam Microphone"**, mixes your real microphone with the sound of the overlay.

![SimpleWebcam overview](docs/images/overview.png)

<sub>The pictures in this README are illustrations drawn from the real window layouts.</sub>

## Download

Get the file for your system from the **Releases** page of this repository (right side of the repository page). Each file has a `.sha256` checksum next to it.

| System | File |
|---|---|
| Windows 11 | `SimpleWebcam-Setup-<version>.zip` |
| Ubuntu, Debian | `SimpleWebcam-<version>-<distribution>-x86_64.deb` |
| Fedora | `SimpleWebcam-<version>-fedora-x86_64.rpm` |
| Arch Linux | `SimpleWebcam-<version>-arch-x86_64.pkg.tar.zst` |
| macOS | `SimpleWebcam-<version>-macOS-<processor>.dmg` |

The sections below are written per system: [Windows 11](#windows-11), [Linux](#linux), [macOS](#macos).

## Windows 11

### Requirements

| You need | Details |
|---|---|
| **Windows 11, 64-bit** | Build 22000 or newer. Windows 10 and Windows on ARM are **not** supported (the virtual camera is a Windows 11 feature). |
| **Administrator approval** | The setup installs a camera component, a background service and the audio driver. One UAC prompt. |
| **A webcam** | Anything Windows lists as a camera. |
| **WebView2 Runtime** | Part of Windows 11. Only the overlay needs it. |
| **Camera and microphone access for desktop apps** | Windows, Settings, Privacy & security. Both switches must be on. |
| **Windows N / KN editions** | Install the optional feature "Media Feature Pack" first. |

The setup also installs the free **VB-CABLE** audio driver (VB-Audio) for the virtual microphone. Restart Windows once afterwards.
The app checks all of this for you: **Settings > Requirements** shows what is missing and links to the fix.

### Install

1. Download `SimpleWebcam-Setup-<version>.zip` from the **Releases** page and unzip it.
2. Run `SimpleWebcam-Setup-<version>.exe` and accept the administrator prompt. The installer is not code-signed, so Windows SmartScreen may ask: click *More info*, then *Run anyway*.
3. Restart Windows when asked (needed for the audio driver).
4. Start **SimpleWebcam** from the Start menu. It lives in the notification area (tray).

### Use

![Main window](docs/images/main-window.png)

1. Pick your **Input Device** and its **Device Resolution**. SimpleWebcam Output follows the device (or untick the link button to choose another size).
2. Type a web address or press *Browse...* for a local HTML file, tick **Show overlay**. A transparent page is blended over the camera picture. *Reload* reloads it. *Interact* opens the page in a small window so you can click away a pop-up (mouse only).
3. In your video app (Zoom, Teams, Discord, OBS, a browser...) choose the camera **SimpleWebcam** and the microphone **SimpleWebcam Microphone**. Some apps show the microphone as "CABLE Output": that is the same device.
4. **Virtual Microphone**: choose your real microphone. Each channel (Microphone, HTML overlay) has two sliders with mute buttons: the speaker button and slider set what goes **into the virtual mic**, the headphone button and slider set what **you hear**. Your own microphone is not played back to you by default. The sliders are software only and do not touch the Windows mixer.
5. *Hide* sends the window to the tray, *Quit* ends the app. The camera itself is kept alive by a small background service, so apps keep seeing "SimpleWebcam" even while the window is closed.

#### Settings and logs

![Settings](docs/images/settings.png)

*Settings* has **Overlay sound** (optionally lowers the overlay for the people you talk to while you speak: choose the microphone level that triggers it and how far the overlay is lowered; it drops within 20 ms and returns over 250 ms; what you hear yourself is not changed), and lets you switch logging off, choose after how many days old log files are deleted (default 14), open the log folder, and run the requirements check.
Logs and settings live in `C:\ProgramData\SimpleWebcam\` (`logs\`, `config\`). Each log file is capped at about 4 MB.

### Good to know

- The overlay is rendered at a fixed 1920 x 1080 and stretched over the whole camera picture, whatever the output size.
- Keyboard input to the overlay is not supported, only the mouse (*Interact*).
- Overlay sound is captured from the page, so you hear it only through the monitor slider; it is turned down at the source and boosted back in the capture.
- Output size is limited to 4096 x 2304.

### How it works

The app reads the webcam, blends the overlay and writes NV12 frames into shared memory. A media source DLL, loaded by Windows' own camera service (Frame Server), hands them to every app as the camera "SimpleWebcam". A small service keeps the camera registered. Audio goes through WASAPI into VB-CABLE. Details: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Linux

A separate Qt 6 version lives in [`linux/`](linux/). It offers the same camera "SimpleWebcam" (through the kernel module **v4l2loopback**) and the same microphone "SimpleWebcam Microphone" (through PulseAudio or PipeWire), with the same HTML overlay, levels, mute buttons and overlay ducking.

| You need | Details |
|---|---|
| Distribution | Packages are built for Ubuntu 24.04 and 26.04, Debian 12 and 13 (`.deb`), Fedora (`.rpm`) and Arch Linux (`.pkg.tar.zst`), each against that distribution's own libraries. Anything else: build from source. |
| Camera module | `v4l2loopback` (the `.deb` pulls in `v4l2loopback-dkms` and loads it with the label "SimpleWebcam"). With Secure Boot the kernel asks once to enroll a key. |
| Sound | PulseAudio or PipeWire with its pulse server (the default on current desktops) and `pactl`. |
| Tray icon | GNOME needs the "AppIndicator" extension to show it; without it the window just minimizes. |

Install: `sudo apt install ./SimpleWebcam-<version>-<distribution>-x86_64.deb` (Fedora: `sudo dnf install ./<file>.rpm` after enabling RPM Fusion for `kmod-v4l2loopback`; Arch: `sudo pacman -U ./<file>.pkg.tar.zst` plus `v4l2loopback-dkms`), then start **SimpleWebcam** from the menu. Keep it running: the camera only appears in other programs while the app runs. In video apps choose the camera "SimpleWebcam" and the microphone "SimpleWebcam Microphone"; ignore the entry "Monitor of SimpleWebcam Microphone (internal)".

Flatpak and Snap cannot load kernel modules, so there is no such package. Build and package details, and the GitHub workflow that builds all distributions: [docs/BUILDING-LINUX.md](docs/BUILDING-LINUX.md).

## macOS

A native Swift version lives in [`macos/`](macos/) (macOS 13 or newer). The camera "SimpleWebcam" is a CoreMediaIO camera extension; the virtual microphone is VB-CABLE (bundled unmodified), which shows up as "VB-Cable". The camera extension must be signed with a paid Apple Developer ID, so releases are built by a GitHub Actions workflow with options for signing, processor and version: see [docs/BUILDING-MACOS.md](docs/BUILDING-MACOS.md). Differences to the other versions: the output sizes are 1920x1080, 1280x720 and 640x480 at 30 fps; the overlay also plays on your speakers (it cannot be muted separately there); there is no separate monitor mix.

## Build from source

Every system has its own folder and its own guide:

| System | Folder | Guide |
|---|---|---|
| Windows | `windows/` | [docs/BUILDING-WINDOWS.md](docs/BUILDING-WINDOWS.md): MinGW on Linux, one script, about a minute |
| Linux | `linux/` | [docs/BUILDING-LINUX.md](docs/BUILDING-LINUX.md): CMake |
| macOS | `macos/` | [docs/BUILDING-MACOS.md](docs/BUILDING-MACOS.md): one script on a Mac |

The three systems can also be built by GitHub itself (Actions tab: **Windows build**, **Linux build**, **macOS build**); each run puts its files on the release of the current version. How: [docs/RELEASING.md](docs/RELEASING.md).

## Repository layout

```
VERSION             the version number (written once; all builds read it)
CHANGELOG.md        what changed in each version (becomes the release description)
windows/            Windows: src/ (app, service, camera DLL), include/, installer/ (NSIS script), third_party/, build_mingw.sh
linux/              Linux: Qt 6 program, packaging/ (deb, rpm, Arch), tests/
macos/              macOS: Swift app, camera extension, packaging/, build.sh
common/             code shared by all three (duck.h: overlay ducking)
docs/               build guides, RELEASING.md, ARCHITECTURE.md, notices, images
scripts/            version and release helpers used by the workflows
.github/workflows/  windows.yml, linux.yml, macos.yml
```

## License

The SimpleWebcam source code is released under the [MIT License](LICENSE).
The installer additionally carries the unmodified free **VB-CABLE** driver by VB-Audio (donationware, not open source, used as their [licensing page](https://vb-audio.com/Services/licensing.htm) allows) and uses Microsoft's WebView2 loader. See [windows/third_party/THIRD-PARTY-NOTICES.txt](windows/third_party/THIRD-PARTY-NOTICES.txt) and [docs/THIRD-PARTY-NOTICES.md](docs/THIRD-PARTY-NOTICES.md). If you like VB-CABLE, please [support its author](https://vb-audio.com/Cable/).
