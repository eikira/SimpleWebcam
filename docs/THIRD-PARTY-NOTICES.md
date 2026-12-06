# Third-party notices

**Windows version:** VB-CABLE (VB-Audio Software), bundled unmodified in the installer under its own license; Microsoft WebView2 runtime (installed separately).

**Linux version:**
- Qt 6 (Widgets, WebEngine), LGPL v3, linked dynamically from the system packages; QtWebEngine includes Chromium.
- PulseAudio client libraries (libpulse), LGPL 2.1+.
- v4l2loopback, GPL v2 kernel module, installed from the distribution as a separate package (`v4l2loopback-dkms`); SimpleWebcam only talks to it through the standard V4L2 interface and does not contain its code.

**macOS version:** VB-CABLE for macOS (VB-Audio Software), bundled unmodified (its installer package is copied into the app and opened by the user); Apple frameworks (CoreMediaIO, ScreenCaptureKit, AVFoundation, WebKit) from the system.
