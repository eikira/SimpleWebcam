#!/bin/sh
# The version of SimpleWebcam is written in ONE place: the file VERSION (for example 0.8.0).
#   Linux, macOS and the release scripts read VERSION directly.
#   Windows keeps the number in two source files (resource.h, app.manifest); this script copies it there.
#
#   sh scripts/apply-version.sh           write VERSION into the Windows files
#   sh scripts/apply-version.sh --check   only compare; exit 1 if something is out of step
set -eu
cd "$(dirname "$0")/.."
VER="$(tr -d ' \r\n' < VERSION)"
if ! printf '%s' "$VER" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+$'; then
    echo "VERSION must look like 1.2.3, found: '$VER'" >&2
    exit 1
fi
MAJ=${VER%%.*}; REST=${VER#*.}; MIN=${REST%%.*}; PAT=${REST#*.}
H=windows/src/app/resource.h
M=windows/src/app/res/app.manifest
STR="#define SW_VERSION_STR \"$VER\""
NUM="#define SW_VERSION_NUM $MAJ, $MIN, $PAT, 0"
MAN="version=\"$VER.0\" processorArchitecture=\"amd64\""

if [ "${1:-}" = "--check" ]; then
    bad=0
    grep -qxF "$STR" "$H" || { echo "$H does not say $VER (run: sh scripts/apply-version.sh)" >&2; bad=1; }
    grep -qxF "$NUM" "$H" || { echo "$H: SW_VERSION_NUM does not match $VER (run: sh scripts/apply-version.sh)" >&2; bad=1; }
    grep -qF "$MAN" "$M" || { echo "$M does not say $VER.0 (run: sh scripts/apply-version.sh)" >&2; bad=1; }
    [ "$bad" = 0 ] && echo "version $VER: consistent"
    exit "$bad"
fi

sed -i.bak -e "s|^#define SW_VERSION_STR \".*\"|$STR|" -e "s|^#define SW_VERSION_NUM .*|$NUM|" "$H"
sed -i.bak -e "s|\(name=\"SimpleWebcam.App\" \)version=\"[^\"]*\"|\1version=\"$VER.0\"|" "$M"
rm -f -- "$H.bak" "$M.bak"
echo "Windows files now say $VER"
sh "$0" --check
