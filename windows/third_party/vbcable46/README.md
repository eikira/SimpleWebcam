# VB-CABLE driver pack (not included in this repository)

The installer carries the free VB-CABLE driver of VB-Audio. It is **not** stored in this
repository (the public source files). To build the installer with the driver:

1. Download `VBCABLE_Driver_Pack46.zip` (or newer) from <https://vb-audio.com/Cable/>.
2. Unzip it **unmodified** into this folder, so that
   `windows/third_party/vbcable46/VBCABLE_Setup_x64.exe` exists next to the `.inf`, `.sys` and `.cat` files.
3. Run `OUT=out sh windows/build_mingw.sh` from the repository root.

On GitHub you can instead leave the zip itself in this folder (private repository): the Windows workflow unzips it, builds, and removes the zip again before packing the installer.

Without the pack the build still works: the script prints a note and builds the installer
**without** the driver step (the virtual microphone then needs VB-CABLE installed separately).

License: VB-Audio allows distributing the VB-CABLE package AS IS together with your application,
embedded in an installer and installed silently, as long as their donationware model stays
applicable (<https://vb-audio.com/Services/licensing.htm>). The driver must not be modified.
