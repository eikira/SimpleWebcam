# Changelog

## 0.8.0
First public release.

**Windows 11**
- Virtual camera "SimpleWebcam" with a permanent background service.
- HTML overlay (web address or file) with transparent background, GPU capture with fallbacks, mouse "Interact" mode.
- Virtual microphone "SimpleWebcam Microphone" (VB-CABLE, bundled unmodified in the installer) mixing the real microphone and the overlay sound, with level and mute controls for the virtual microphone and for monitoring.
- Overlay ducking: optionally lowers the overlay sound in the virtual microphone while you speak (threshold and depth in Settings).
- Settings window: logging on/off, automatic deletion of old logs, requirements check with links to fixes.
- Installer with uninstaller; MIT license.

**Linux (Qt 6)**
- Virtual camera through v4l2loopback, virtual microphone through PulseAudio/PipeWire, same overlay, mixer and ducking.
- Packages for Ubuntu 24.04 and 26.04, Debian 12 and 13 (`.deb`), Fedora (`.rpm`) and Arch (`.pkg.tar.zst`).

**macOS (Swift)**
- Camera extension, overlay, VB-CABLE microphone (bundled unmodified), ducking. Needs a Developer ID build to install the camera.

**Building and releasing**
- Three GitHub workflows (Windows, Linux, macOS) build the packages and put them on the release page of the version in the file `VERSION`; the release description comes from this changelog.

**Status:** Windows is tested by the author. The Linux and macOS versions are new and have only been tested partly (unit tests, builds on GitHub); please report problems together with the log.
