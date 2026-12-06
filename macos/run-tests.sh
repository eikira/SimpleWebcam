#!/bin/bash
# Logic tests (ducking, audio buffer). Needs only the Swift compiler: ./run-tests.sh
set -euo pipefail
cd "$(dirname "$0")"
T="$(mktemp -d)"
swiftc -O -swift-version 5 Tests/main.swift App/Duck.swift App/AudioRing.swift -o "$T/sw_logic_tests"
"$T/sw_logic_tests"
