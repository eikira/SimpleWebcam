#!/usr/bin/env python3
"""Prints the release description for the version in VERSION.

The text comes from .github/release/notes-template.md; {{VERSION}} is replaced by the version and
{{CHANGES}} by the matching section of CHANGELOG.md ("## <version>"). Stops with an error if that section is missing.
"""
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parent.parent
version = (root / "VERSION").read_text().strip()
if not re.fullmatch(r"\d+\.\d+\.\d+", version):
    sys.exit(f"VERSION must look like 1.2.3, found: {version!r}")

changelog = (root / "CHANGELOG.md").read_text().splitlines()
start = next((i for i, line in enumerate(changelog) if re.fullmatch(rf"##\s+{re.escape(version)}(\s.*)?", line)), None)
if start is None:
    sys.exit(f"CHANGELOG.md has no section '## {version}'")
end = next((i for i in range(start + 1, len(changelog)) if changelog[i].startswith("## ")), len(changelog))
changes = "\n".join(changelog[start + 1:end]).strip()
if not changes:
    sys.exit(f"The CHANGELOG.md section for {version} is empty")

template = (root / ".github" / "release" / "notes-template.md").read_text()
sys.stdout.write(template.replace("{{VERSION}}", version).replace("{{CHANGES}}", changes))
