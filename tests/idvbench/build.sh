#!/bin/bash
# Build the x64 benchmark and stage a self-contained folder. No downloads.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../.."
[[ "$(uname -m)" == arm64 ]] || { echo "Native Apple Silicon required" >&2; exit 1; }
command -v zig >/dev/null || { echo "An approved local Zig with MinGW is required" >&2; exit 1; }
out="$PWD/build/idvbench"
package="$out/package"
mkdir -p "$out/obj" "$package/shaders"
if [[ ! -f build/terrain/clod.pack || -n "$(find tests/terrain -name '*.swift' -newer build/terrain/clod.pack)" ]]; then
    tests/terrain/run.sh game-pack
fi
export ZIG_GLOBAL_CACHE_DIR="$out/zig-global" ZIG_LOCAL_CACHE_DIR="$out/zig-local" TMPDIR="$out"
zig c++ -target x86_64-windows-gnu -std=c++20 -O2 -s -Wall -Wextra -Werror tests/idvbench/src/*.cpp \
    -o "$out/obj/idvbench.exe" -ld3d11 -ldxgi -ldxguid -luuid -ld3dcompiler_47 -luser32 -lgdi32 -lwinmm
files=(idvbench.exe clod.pack LICENSE README.md shaders/{common,scene,post,hud}.hlsl)
cp "$out/obj/idvbench.exe" build/terrain/clod.pack LICENSE tests/idvbench/README.md "$package/"
cp tests/idvbench/shaders/*.hlsl "$package/shaders/"
(cd "$package" && shasum -a 256 "${files[@]}" > SHA256SUMS)
echo "Package: ${package#"$PWD"/} ($(du -sh "$package" | cut -f1))"
