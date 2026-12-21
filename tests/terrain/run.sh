#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
[[ "$(uname -m)" == arm64 ]] || { echo "Native Apple Silicon required" >&2; exit 1; }
out=build/terrain
mkdir -p "$out"
export TMPDIR="$PWD/$out"
xcrun swiftc -O -target arm64-apple-macos13.0 -module-cache-path "$out/modules" \
    tests/terrain/*.swift -o "$out/terrain"
exec "$out/terrain" "$@"
