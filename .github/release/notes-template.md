**SimpleWebcam {{VERSION}}** is a free, open source (MIT) virtual webcam with an optional HTML overlay on top of your camera, plus a virtual microphone that mixes your microphone with the sound of the overlay.

## Changes in {{VERSION}}

{{CHANGES}}

## Downloads

Every file has a `.sha256` file next to it. Only the systems that have been built for this version are listed under the assets below.

| System | File | Install |
|---|---|---|
| Windows 11 (64-bit, build 22000 or newer) | `SimpleWebcam-Setup-{{VERSION}}.zip` | Unzip, run the setup, allow the administrator prompt, restart Windows when asked. The installer is not code-signed, so SmartScreen may warn: *More info*, then *Run anyway*. |
| Ubuntu 24.04 / 26.04, Debian 12 / 13 | `SimpleWebcam-{{VERSION}}-<distribution>-x86_64.deb` | `sudo apt install ./<file>.deb`, then start SimpleWebcam and keep it running while you use the camera. |
| Fedora | `SimpleWebcam-{{VERSION}}-fedora-x86_64.rpm` | `sudo dnf install ./<file>.rpm`. The camera module `kmod-v4l2loopback` comes from RPM Fusion. |
| Arch Linux | `SimpleWebcam-{{VERSION}}-arch-x86_64.pkg.tar.zst` | `sudo pacman -U ./<file>`, plus `v4l2loopback-dkms`. |
| macOS 13 or newer (Apple silicon and Intel) | `SimpleWebcam-{{VERSION}}-macOS-<processor>[-<signing>].dmg` | Open the disk image, drag SimpleWebcam to Applications. A file marked `unsigned-test` cannot install the camera; it is for trying the app only. |

The Windows installer and the macOS app contain the free **VB-CABLE** audio driver by VB-Audio, unmodified, for the virtual microphone. VB-CABLE is donationware and not open source; please [support its author](https://vb-audio.com/Cable/).

License: MIT for SimpleWebcam. Details and requirements: the README of this repository.
