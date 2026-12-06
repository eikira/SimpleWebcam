#!/bin/sh
# Writes <file>.sha256 next to every file given ("hash  name", the format sha256sum -c understands).
set -eu
for f in "$@"; do
    d=$(dirname "$f"); b=$(basename "$f")
    if command -v sha256sum >/dev/null 2>&1; then (cd "$d" && sha256sum "$b" > "$b.sha256")
    else (cd "$d" && shasum -a 256 "$b" > "$b.sha256"); fi
done
