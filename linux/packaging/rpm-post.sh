#!/bin/sh
# Runs after the rpm is installed (also on upgrade). Never fails the installation.
if ! grep -qs '^v4l2loopback ' /proc/modules; then
    modprobe v4l2loopback 2>/dev/null || echo "simplewebcam: could not load v4l2loopback now. Install kmod-v4l2loopback (RPM Fusion) and restart the computer; with Secure Boot the module key must be enrolled." >&2
elif ! grep -qs 'SimpleWebcam' /sys/module/v4l2loopback/parameters/card_label 2>/dev/null; then
    echo "simplewebcam: v4l2loopback is already loaded with other options; restart the computer to get the \"SimpleWebcam\" camera." >&2
fi
if command -v update-desktop-database >/dev/null 2>&1; then update-desktop-database -q /usr/share/applications || true; fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then gtk-update-icon-cache -q -t /usr/share/icons/hicolor 2>/dev/null || true; fi
exit 0
