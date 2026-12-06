# third_party (macOS)

Put the unmodified VB-CABLE macOS driver pack here to have it bundled into the app by the build:

    macos/third_party/VBCable_MACDriver_Pack108.dmg

Any `*.dmg` in this folder is used (private repository only: the file is VB-Audio's, not part of the public source). Alternatives: pass a download address to the workflow (input `vbcable_url`),
or set the repository variable `VBCABLE_DMG_URL`. The file is not modified in any way; the build only copies
`vb-cable-installer.pkg` out of it into the app, and the app opens it when the user clicks "Install VB-CABLE...".
