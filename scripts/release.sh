#!/usr/bin/env bash
# Puts files onto the GitHub release of the version in VERSION (tag v<version>).
# The release is created when it does not exist yet (the tag is set on the commit being built), its title and
# description are refreshed from CHANGELOG.md every time, and the given files are attached (same name = replaced).
# Used by the three build workflows, so Windows, Linux and macOS end up on the same release page.
#
#   GH_TOKEN=... GITHUB_SHA=... bash scripts/release.sh FILE...
set -euo pipefail
cd "$(dirname "$0")/.."
: "${GH_TOKEN:?GH_TOKEN is not set}"
: "${GITHUB_SHA:?GITHUB_SHA is not set}"
[ "$#" -gt 0 ] || { echo "no files given" >&2; exit 1; }
for f in "$@"; do [ -f "$f" ] || { echo "missing file: $f" >&2; exit 1; }; done

VER="$(tr -d ' \r\n' < VERSION)"
TAG="v$VER"
TITLE="SimpleWebcam $VER"
NOTES="$(mktemp)"
python3 scripts/release_notes.py > "$NOTES"

if gh release view "$TAG" >/dev/null 2>&1; then
    gh release edit "$TAG" --title "$TITLE" --notes-file "$NOTES"
elif ! gh release create "$TAG" --target "$GITHUB_SHA" --title "$TITLE" --notes-file "$NOTES"; then
    # another platform's workflow created the release a moment ago
    sleep 10
    gh release edit "$TAG" --title "$TITLE" --notes-file "$NOTES"
fi
gh release upload "$TAG" "$@" --clobber
echo "Release $TAG: $(gh release view "$TAG" --json url --jq .url)"
