# Building SimpleWebcam for macOS

The macOS version lives in `macos/` (Swift, no Xcode project file: one script compiles it).
It needs macOS 13 or newer and the Swift compiler that comes with Xcode.

## Quick start on a Mac

```sh
bash macos/run-tests.sh      # logic tests (ducking, audio buffer)
bash macos/build.sh          # unsigned test build -> macos/build-<date>/SimpleWebcam-<version>-macOS.dmg
```

An unsigned build runs, shows the overlay and mixes the audio, but **macOS will not install the camera**: a camera extension
must be signed with a paid Apple Developer ID and a provisioning profile. For that, see "Signing" below.

## GitHub Actions

`Actions` -> **macOS build** -> **Run workflow** offers:

| Option | Choices |
|---|---|
| Signing | `adhoc-test` (no certificate), `developer-id`, `developer-id-notarized` |
| Processor | `universal` (Apple silicon + Intel), `arm64`, `x86_64` |
| Release | on/off: put the `.dmg` on the release of the current version (see [RELEASING.md](RELEASING.md)) |
| Bundle VB-CABLE | on/off (the package is copied unmodified into the app) |
| VB-CABLE download address | optional (see below) |

The version is the one in the file `VERSION`. The result is an artifact with the `.dmg` and its `.sha256`, and the build log is always attached; with *Release* ticked the same files land on the release page. The file name says what it is: `SimpleWebcam-<version>-macOS-<processor>.dmg` is notarized, `...-signed-not-notarized.dmg` is signed only, `...-unsigned-test.dmg` cannot install the camera. A push that touches `macos/` runs an `adhoc-test` compile check without release and without VB-CABLE.

### VB-CABLE package

The virtual microphone is VB-CABLE (VB-Audio), bundled unmodified like in the Windows installer. The build needs the macOS
driver pack (`VBCable_MACDriver_Pack108.dmg`) from one of:

1. a file `macos/third_party/*.dmg` in the repository,
2. the workflow input `vbcable_url`,
3. the repository variable `VBCABLE_DMG_URL` (Settings -> Secrets and variables -> Actions -> Variables).

The build copies only `vb-cable-installer.pkg` out of it; the app opens that package when the user clicks "Install VB-CABLE...".

## Signing (needed for the camera)

You need an Apple Developer Program membership. One time:

1. **Certificate:** create a *Developer ID Application* certificate, export it from Keychain Access as `.p12` with a password.
2. **Identifiers:** register `io.github.eikira.simplewebcam` (capability *System Extension*) and `io.github.eikira.simplewebcam.camera`.
   The app group used by both is `<TEAMID>.io.github.eikira.simplewebcam`.
3. **Profiles:** create a *Developer ID* provisioning profile for each identifier and download both.
4. **App password** for notarization: appleid.apple.com -> Sign-In and Security -> App-Specific Passwords.

Repository secrets (Settings -> Secrets and variables -> Actions):

| Secret | Content |
|---|---|
| `MACOS_CERT_P12_B64` | `base64 -i certificate.p12` |
| `MACOS_CERT_PASSWORD` | the `.p12` password |
| `MACOS_SIGN_IDENTITY` | e.g. `Developer ID Application: Your Name (ABCDE12345)` |
| `MACOS_TEAM_ID` | the 10 character team id |
| `MACOS_APP_PROFILE_B64` | `base64 -i app.provisionprofile` |
| `MACOS_EXT_PROFILE_B64` | `base64 -i extension.provisionprofile` |
| `NOTARY_APPLE_ID` | your Apple ID (only for `developer-id-notarized`) |
| `NOTARY_PASSWORD` | the app-specific password (only for `developer-id-notarized`) |

Locally the same works with environment variables, see the top of `macos/build.sh`.

## Using the result

Open the `.dmg`, drag SimpleWebcam to **Applications** (the camera can only be installed from there), start it, click
**Install camera...** and approve it in System Settings -> Privacy & Security. Click **Install VB-CABLE...** if needed.
In video apps choose the camera "SimpleWebcam" and the microphone "VB-Cable".

## What was and was not tested

The workflow compiles the app and the camera extension for Apple silicon and Intel, runs the logic tests and builds the
`.dmg` (the author has no Mac to compile on, so GitHub is the compiler). Nobody has **run** the result yet. Still open:
the camera extension's sink stream (needs a Developer ID build), whether the overlay snapshot keeps its transparency,
capturing the overlay's sound through ScreenCaptureKit (needs the *Screen & System Audio Recording* permission), the
Interact clicks, and the Intel build.

Tips from the first runs: use the `macos-15` runner (older ones are retired), call the scripts with `bash` (an
executable bit can get lost when files are uploaded through the web page), and the `.dmg` of VB-CABLE must sit in
`macos/third_party/` for the bundling step.
