# Changelog

## 0.8.0
First public release.

- Virtual camera "SimpleWebcam" for Windows 11 with a permanent background service.
- HTML overlay (URL or file) with transparent background, GPU capture with fallbacks, mouse "Interact" mode.
- Virtual microphone "SimpleWebcam Microphone" (VB-CABLE, bundled in the installer) mixing the real microphone and the overlay sound, with level and mute controls for the virtual mic and for monitoring.
- Overlay ducking: optionally lowers the overlay sound in the virtual microphone while you speak (threshold and depth in Settings).
- Settings window: logging on/off, automatic deletion of old logs, requirements check with links to fixes.
- Installer with uninstaller; MIT license.
- Linux version (Qt 6, `linux/`): virtual camera through v4l2loopback, virtual microphone through PulseAudio/PipeWire, same overlay, mixer and ducking; `.deb` package.
- macOS version (Swift, `macos/`): camera extension, overlay, VB-CABLE microphone, ducking; built by a GitHub Actions workflow.
