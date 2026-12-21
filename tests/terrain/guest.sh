#!/bin/bash
set -euo pipefail
umask 077
cd "$(dirname "$0")/../.."
[[ $# == 1 && "$1" == /* ]] || { echo "Pass an absolute FineWine Runtime path" >&2; exit 2; }
rt=$1
[[ "$(uname -m)" == arm64 && -x "$rt/bin/wine" && -x "$rt/bin/wineserver" &&
   -f "$rt/lib/wine/aarch64-windows/xtajit64.dll.winestub" &&
   -f "$rt/lib/dxmt/aarch64-windows/d3d11.dll" ]] || { echo "Missing ARM64 Wine, FEX or DXMT" >&2; exit 1; }
file -L "$rt/bin/wine" | grep -q arm64
tests/terrain/run.sh guest-data
out="$PWD/build/terrain"
export ZIG_GLOBAL_CACHE_DIR="$out/zig-global" ZIG_LOCAL_CACHE_DIR="$out/zig-local"
export TMPDIR="$out"
zig cc -target x86_64-windows-gnu -O2 tests/terrain/Guest.c -o "$out/terrain.exe" \
    -ld3d11 -ldxgi -ldxguid -luuid -ld3dcompiler_47 -luser32
work=$(mktemp -d "$out/guest.XXXXXXXX")
cp "$out/terrain.exe" "$out/scene.bin" "$work/"
cd "$work"
mkdir logs home
export WINEPREFIX="$work/pfx" WINEDLLPATH="$rt/lib/dxmt" HOME="$work/home"
export FINEWINE_VULKAN_DRIVER=kosmickrisp
export DXMT_LOG_PATH="$work/logs" DXMT_LOG_LEVEL=info FINEWINE_METALFX_AUTO=0
unset FINEWINE_DLSS DXMT_ENABLE_NVEXT DXMT_CONFIG WINEARCH WINELOADER WINESERVER
export WINEDLLOVERRIDES="winedbg.exe=d;winemenubuilder.exe=d;mscoree=d;mshtml=d"
echo "Guest work directory: ${work##*/}"
trap '"$rt/bin/wineserver" -k >/dev/null 2>&1 || true' EXIT
"$rt/bin/wine" wineboot --init </dev/null >boot.log 2>&1
"$rt/bin/wine" "$work/terrain.exe" </dev/null 2>guest.log | tee results.log
grep -q "Terrain guest OK" results.log
grep -q 'Using feature level D3D_FEATURE_LEVEL_11' logs/terrain_d3d11.log || {
    echo "No DXMT D3D11 device evidence" >&2; exit 1
}
if grep -i 'MetalFX spatial upscaling' logs/*.log guest.log; then echo "Unexpected scaling" >&2; exit 1; fi
"$out/terrain" guest-png
echo "DXMT logged, no automatic MetalFX spatial upscale detected"
if [[ ! -f "$rt/lib/wine/aarch64-windows/nvngx.dll" || ! -f "$rt/lib/wine/aarch64-windows/nvapi64.dll" ]]; then
    echo "Guest SR unavailable (missing shims). NR unavailable."
else
    echo "Guest SR untested (baseline only). NR unavailable."
fi
