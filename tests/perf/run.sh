#!/bin/bash
# Measure what costs an x64 game frames at 120 FPS, through one FineWine Runtime in a disposable prefix.
# See tests/perf/README.md for what each test shows. Nothing is downloaded and nothing appears on the screen.
set -euo pipefail
umask 077
usage() { echo "tests/perf/run.sh RUNTIME [reads|fill|draws|waits]...   RUNTIME is an absolute path; default: all" >&2; exit 2; }
[[ $# -ge 1 && "$1" == /* ]] || usage
rt=$1; shift
[[ $# -gt 0 ]] || set -- reads fill draws waits
for test in "$@"; do case "$test" in reads|fill|draws|waits) ;; *) usage ;; esac; done
cd "$(dirname "$0")/../.."
dll="$rt/lib/wine/aarch64-windows"
[[ "$(uname -m)" == arm64 && -x "$rt/bin/wine" && -f "$dll/xtajit64.dll" && -f "$rt/lib/dxmt/aarch64-windows/d3d11.dll" ]] ||
    { echo "Missing ARM64 Wine, FEX or DXMT in $rt" >&2; exit 1; }
command -v zig >/dev/null || { echo "An approved local Zig with MinGW is required" >&2; exit 1; }

out="$PWD/build/perf"
mkdir -p "$out/bin" "$out/home"
export ZIG_GLOBAL_CACHE_DIR="$out/zig-global" ZIG_LOCAL_CACHE_DIR="$out/zig-local"
build() { zig cc -target x86_64-windows-gnu -O2 -s -o "$out/bin/$1" "${@:2}"; }
build code-cache.exe tests/perf/code-cache.c
build waits.exe tests/perf/waits.c
build draws.exe tests/perf/draws.c -ld3d11 -ld3dcompiler_47 -ldxguid -luuid
echo 'int __stdcall DllMain(void *a, unsigned b, void *c) { return 1; }' > "$out/empty.c"
build dxgitrace.dll -shared "$out/empty.c"

export HOME="$out/home" WINEDLLPATH="$rt/lib/dxmt" WINEMSYNC=1 WINEDEBUG=-all DXMT_LOG_LEVEL=error DXMT_LOG_PATH="$out" \
    FINEWINE_VULKAN_DRIVER=kosmickrisp FINEWINE_SHADER_OVERLAY=off \
    WINEDLLOVERRIDES="winedbg.exe=d;winemenubuilder.exe=d;mscoree=d;mshtml=d"
unset WINEARCH WINELOADER WINESERVER DXMT_CONFIG DXMT_CONFIG_FILE IDV_NATIVE_RENDER
# A prefix keeps its own copy of the emulator. Its name therefore depends on the emulator's content, or a new FEX in the
# same Runtime would be measured with the old one.
key=$(printf '%s\n' "$rt" | cat - "$rt/share/wine/wine.inf" "$dll/xtajit64.dll" "$rt/bin/wineserver" | shasum -a 256 | cut -c1-16)
export WINEPREFIX="$out/prefix.$key"
trap '"$rt/bin/wineserver" -k >/dev/null 2>&1 || true' EXIT
if [[ ! -f "$WINEPREFIX/ready" ]]; then
    echo "Preparing a prefix, about 20 s"
    WINEDLLOVERRIDES="$WINEDLLOVERRIDES;winemac.drv=d" "$rt/bin/wine" wineboot --init </dev/null >"$out/boot.log" 2>&1
    "$rt/bin/wineserver" -w
    touch "$WINEPREFIX/ready"
fi
cmp -s "$dll/xtajit64.dll" "$WINEPREFIX/drive_c/windows/system32/xtajit64.dll" ||
    { echo "The prefix has another emulator than the Runtime" >&2; exit 1; }

run() { "$rt/bin/wine" "$out/bin/$1" "${@:2}" </dev/null 2>/dev/null | tr -d '\r'; }
echo "$(sysctl -n machdep.cpu.brand_string), macOS $(sw_vers -productVersion), $(pmset -g batt | head -1 | cut -d"'" -f2), FEX $(shasum -a 256 "$dll/xtajit64.dll" | cut -c1-8), d3d11 $(shasum -a 256 "$rt/lib/dxmt/aarch64-windows/d3d11.dll" | cut -c1-8)"
for test in "$@"; do
    echo "== $test"
    case "$test" in
        reads) run code-cache.exe reads ;;
        fill) run code-cache.exe fill 1500 700; run code-cache.exe fill 6000 700 ;;
        waits) run waits.exe ;;
        draws) for round in 1 2 3; do
                run draws.exe | sed 's/^/as it is:             /' # write-combined only with a DXMT from before cached-dynamic.patch
                PERF_CACHED=1 run draws.exe | sed 's/^/never write-combined: /'
            done ;;
    esac
done
