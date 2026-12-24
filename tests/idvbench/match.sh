#!/bin/bash
# Replay a frame trace through the real Identity V depth matcher. Host only, no Wine.
set -euo pipefail
umask 077
trace=$(cd "$(dirname "${1:?Pass a frame trace}")" && pwd)/$(basename "$1")
cd "$(dirname "$0")/../.."
work="$PWD/build/idvbench/match"
mkdir -p "$work/log"
# The matcher includes Comparison.hpp by name, so stage it next to the stand-ins.
cp tests/idvbench/match/*.{hpp,cpp} "$work/"
cp tests/idvbench/match/log/log.hpp "$work/log/"
cp scripts/identityv/render/SsaoMatch.hpp "$work/"
# live.patch changes only the accepted profile name from v3 to v4.
sed 's/== "v3";/== "v4";/' scripts/identityv/render/DepthTrace.hpp > "$work/DepthTrace.hpp"
xcrun clang++ -std=c++20 -O1 -Wall -Wno-unused -mmacosx-version-min=14.0 -I"$work" "$work/Replay.cpp" -o "$work/replay"
IDV_NATIVE_RENDER=v4 DXMT_IDV_DEPTH=flow "$work/replay" "$trace"
