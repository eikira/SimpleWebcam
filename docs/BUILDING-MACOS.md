# Building SimpleWebcam for macOS

The macOS version lives in `macos/` (Swift, no Xcode project file: one script compiles it).
It needs macOS 13 or newer and the Swift compiler that comes with Xcode.

## Quick start on a Mac

```sh
macos/run-tests.sh      # logic tests (ducking, audio buffer)
macos/build.sh          # unsigned test build -> macos/build-<date>/SimpleWebcam-0.8.0-macOS.dmg
```

An unsigned build runs, shows the overlay and mixes the audio, but **macOS will not install the camera**: a camera extension
must be signed with a paid Apple Developer ID and a provisioning profile. For that, see "Signing" below.

## GitHub Actions (private repository)

`Actions` -> **macOS build** -> **Run workflow** offers:

| Option | Choices |
|---|---|
| Signing | `adhoc-test` (no certificate), `developer-id`, `developer-id-notarized` |
| Processor | `universal` (Apple silicon + Intel), `arm64`, `x86_64` |
| Version | text, default 0.8.0 |
| Bundle VB-CABLE | on/off (the package is copied unmodified into the app) |
| VB-CABLE download address | optional (see below) |
| Draft release | on/off |

The result is an artifact with the `.dmg` and `SHA256SUMS.txt`; the build log is always attached. A push that touches `macos/`
runs an `adhoc-test` build as a compile check.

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

The macOS version was written without access to a Mac: it has **not been compiled or run** by its author when this
file was written. Expect to fix compile errors on the first Actions run (the log artifact has them) and to tune the
parts that depend on macOS behaviour: the camera extension's sink stream, the overlay snapshot with transparency,
and capturing the overlay's sound through ScreenCaptureKit.
