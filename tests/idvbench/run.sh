#!/bin/bash
# Run the packaged benchmark through one explicit FineWine runtime in a fresh prefix.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../.."
usage() {
    cat >&2 <<'TEXT'
tests/idvbench/run.sh RUNTIME [--scale 2x|off] [--effects LIST] [--strength N] [--split] -- [idvbench options]
RUNTIME is an absolute path to an ARM64 FineWine Runtime with FEX and DXMT.
LIST needs the Identity V graphics runtime (v4): off, super, or a comma list of
nnao, ssao, anime3d, animeaa, detail.
TEXT
    exit 2
}
[[ $# -ge 1 && "$1" == /* ]] || usage
rt=$1; shift
scale=2x effects= strength=100 split=0
while [[ $# -gt 0 ]]; do
    case "$1" in
        --scale) scale=${2:-}; shift 2 ;;
        --effects) effects=${2:-}; shift 2 ;;
        --strength) strength=${2:-}; shift 2 ;;
        --split) split=1; shift ;;
        --) shift; break ;;
        *) usage ;;
    esac
done
[[ "$scale" == 2x || "$scale" == off ]] || usage
[[ "$(uname -m)" == arm64 && -x "$rt/bin/wine" && -x "$rt/bin/wineserver" &&
   -f "$rt/lib/wine/aarch64-windows/xtajit64.dll.winestub" &&
   -f "$rt/lib/dxmt/aarch64-windows/d3d11.dll" ]] || { echo "Missing ARM64 Wine, FEX or DXMT" >&2; exit 1; }
out="$PWD/build/idvbench"
[[ -f "$out/package/idvbench.exe" ]] || { echo "Run tests/idvbench/build.sh first" >&2; exit 1; }
(cd "$out/package" && shasum -a 256 -c SHA256SUMS >/dev/null)
tests="$PWD/tests/idvbench"
work=$(mktemp -d "$out/run.XXXXXXXX")
cp -cR "$out/package/." "$work/"
cd "$work"
mkdir -p logs home
export WINEPREFIX="$work/pfx" WINEDLLPATH="$rt/lib/dxmt" HOME="$work/home"
export FINEWINE_VULKAN_DRIVER=kosmickrisp DXMT_LOG_PATH="$work/logs" DXMT_LOG_LEVEL=info FINEWINE_METALFX_AUTO=0
unset FINEWINE_DLSS DXMT_ENABLE_NVEXT DXMT_CONFIG DXMT_CONFIG_FILE DXMT_METALFX_SPATIAL_SWAPCHAIN \
    IDV_NATIVE_RENDER DXMT_IDV_DEPTH WINEARCH WINELOADER WINESERVER
[[ "$scale" == off ]] || export DXMT_METALFX_SPATIAL_SWAPCHAIN=1
export FINEWINE_SHADER_OVERLAY=off # its glass capsule would overlap the measured window
export WINEDLLOVERRIDES="winedbg.exe=d;winemenubuilder.exe=d;mscoree=d;mshtml=d"
echo "Work directory: build/idvbench/${work##*/}"
trap '"$rt/bin/wineserver" -k >/dev/null 2>&1 || true' EXIT
if [[ -n "$effects" ]]; then
    grep -aq "IDV Comparison" "$rt/lib/dxmt/aarch64-windows/d3d11.dll" ||
        { echo "This runtime lacks the Identity V graphics renderer (scripts/identityv/render/build.sh BASE --graphics)" >&2; exit 1; }
    export IDV_NATIVE_RENDER=v4 DXMT_IDV_DEPTH=flow
fi
# Prefix setup takes most of a run. Do it once per runtime, then clone the clean
# result, so every run still starts from an unused prefix.
key=$(printf '%s\n' "$rt" | cat - "$rt/runtime.json" "$rt/share/wine/wine.inf" | shasum -a 256 | cut -c1-16)
template="$out/prefix.$key"
if [[ ! -d "$template" ]]; then
    # Without the Mac driver no panel opens on the desktop. The session must end
    # before the prefix is complete.
    WINEDLLOVERRIDES="$WINEDLLOVERRIDES;winemac.drv=d" "$rt/bin/wine" wineboot --init </dev/null >boot.log 2>&1
    "$rt/bin/wineserver" -w
    mv "$WINEPREFIX" "$template"
fi
cp -cR "$template" "$WINEPREFIX"
if [[ -n "$effects" ]]; then
    python3 -I "$tests/control.py" "$WINEPREFIX/drive_c/idv-render-v4.bin" "$effects" "$strength" "$split"
fi
"$rt/bin/wine" "$work/idvbench.exe" --trace frame.trace "$@" </dev/null 2>guest.log | tee results.log
grep -q "idvbench OK" results.log || { tail -20 guest.log >&2; exit 1; }
"$tests/match.sh" "$work/frame.trace"
if grep -hi 'MetalFX spatial upscaling' logs/*.log guest.log | tail -1; then
    [[ "$scale" == 2x ]] || { echo "Unexpected scaling" >&2; exit 1; }
elif [[ "$scale" == 2x ]]; then
    echo "MetalFX 2x was requested. The DXMT log does not confirm it." >&2
fi
if [[ -n "$effects" ]]; then
    grep -h 'IDV Comparison' logs/*.log guest.log | tail -1 || true
    case ",$effects," in
        *,nnao,*) grep -hq 'NNAO=active' logs/*.log guest.log || { echo "NNAO never matched" >&2; exit 1; } ;;
        *,ssao,*) grep -hq 'SSAO=active' logs/*.log guest.log || { echo "SSAO never matched" >&2; exit 1; } ;;
    esac
fi
if [[ -f frame.bmp ]]; then sips -s format png frame.bmp --out frame.png >/dev/null && echo "Picture: build/idvbench/${work##*/}/frame.png"; fi
