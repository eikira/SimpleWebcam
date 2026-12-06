# Releasing: versions, tags and release pages

One version number, one release page, three workflows. You never write a release description or create a tag by hand.

## How it fits together

- **`VERSION`** (repository root) is the only place the version is written, for example `0.8.0`. Linux, macOS and the release scripts read it directly; Windows copies it into two source files (`windows/src/app/resource.h`, `windows/src/app/res/app.manifest`) with `scripts/apply-version.sh`, which the Windows workflow runs itself.
- **`CHANGELOG.md`** has a section `## <version>` per version. Its text becomes the "Changes" part of the release description.
- **`.github/release/notes-template.md`** is the rest of the description: the download table and install hints.
- **`scripts/release.sh`** creates the release `v<version>` (and the tag, on the commit being built) if it does not exist, refreshes its title and description, and attaches the files. All three workflows call it, so Windows, Linux and macOS end up on the same release page, in any order.

## Making a release

1. Change `VERSION` (for example to `0.9.0`).
2. Add a section `## 0.9.0` at the top of `CHANGELOG.md` and describe what changed.
3. Upload both files to the repository (**Add file** -> **Upload files**).
4. **Actions** -> pick **Windows build**, **Linux build** and **macOS build** one after another -> **Run workflow**. Leave *Release* ticked. Windows and macOS need their driver packs in place (see the build guides).
5. **Releases** (right side of the repository page): the release `v0.9.0` holds everything built so far. Run a platform later and its files join the same release.

Before any long build, every workflow stops when `VERSION` is missing or is not of the form `1.2.3`, and, with *Release* ticked, when `CHANGELOG.md` has no section for that version (Windows and macOS in their first step, Linux in its planning step).

## File names on the release

| Workflow | Files |
|---|---|
| Windows | `SimpleWebcam-Setup-<version>.zip` |
| Linux | `SimpleWebcam-<version>-<distribution>-x86_64.deb` (`ubuntu-24.04`, `ubuntu-26.04`, `debian-12`, `debian-13`), `...-fedora-x86_64.rpm`, `...-arch-x86_64.pkg.tar.zst` |
| macOS | `SimpleWebcam-<version>-macOS-<processor>.dmg` (notarized), `...-signed-not-notarized.dmg`, `...-unsigned-test.dmg` |

Every file has a `<file>.sha256` next to it (`sha256sum -c` or `shasum -a 256 -c` verifies it).

## Good to know

- **Re-running** a workflow replaces its files on the release (same name) and refreshes the description.
- **The tag stays** on the commit of the first run. If you changed code after the first platform was built and want one consistent tag, delete the release and the tag on GitHub (release page -> delete; **Code** -> **Tags** -> delete) and run the workflows again. Normally a new version number is the cleaner way.
- **Without a release:** untick *Release* to only get the artifact on the run's summary page. Nothing starts by itself: uploading files to the repository never runs a workflow and never creates a release, only **Run workflow** does.
- **Private repository:** only you see the releases. The same workflows work unchanged in a public repository; there, leave the VB-CABLE packs out of the files you upload and give them through the workflow inputs or repository variables instead (`vbcable_url`, `VBCABLE_WIN_ZIP_URL`, `VBCABLE_DMG_URL`).
- **macOS signing** is chosen in the macOS workflow (`adhoc-test`, `developer-id`, `developer-id-notarized`); only the notarized file is meant for other people. See [BUILDING-MACOS.md](BUILDING-MACOS.md).
- **Description text** can be previewed on any computer with Python: `python3 scripts/release_notes.py`.

## The scripts

| Script | Job |
|---|---|
| `scripts/apply-version.sh` | copies `VERSION` into the Windows files; `--check` only compares |
| `scripts/release_notes.py` | builds the description from the template and `CHANGELOG.md` |
| `scripts/release.sh` | creates or updates the release and uploads files (needs the `gh` command and `GH_TOKEN`, which the workflows provide) |
| `scripts/make-sha256.sh` | writes the `.sha256` files |
