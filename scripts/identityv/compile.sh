#!/bin/bash
# Only the offline sandbox starts this stage. No guest, probes or game launch here.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
REPO="$(cd "$HERE/../.." && pwd -P)"
. "$REPO/scripts/lib/sources-lock.sh"
lock_load
[ "$PWD" = "$BUILD_DIR" ] && [ "$IDV_PROFILE" = minimal ] &&
  [ "$GIT_ALLOW_PROTOCOL" = none ] && [ "$PIP_NO_INDEX" = 1 ] || lock_fail "invalid stage"
export RUNTIME_DIR="$BUILD_DIR/finewine-runtime" RUNTIME_VERSION="idv-${LOCK_SHA256:0:12}"
export STEAM_BRIDGE=0 KOSMICKRISP=0
export CMAKE_BUILD_PARALLEL_LEVEL=4 JOBS=8
scripts="$REPO/scripts"
"$scripts/build-finewine-deps.sh"
"$scripts/build-fex.sh" toolchain
for step in apply configure build package; do "$scripts/build-finewine-runtime.sh" "$step"; done
for step in apply build install; do "$scripts/build-fex.sh" "$step"; done
for step in llvm apply build install; do "$scripts/build-dxmt.sh" "$step"; done
for step in deps apply configure build install; do "$scripts/build-kosmickrisp.sh" "$step"; done
"$scripts/lib/runtime-components.sh" "$RUNTIME_DIR"
"$scripts/lib/check-runtime-compat.sh" "$RUNTIME_DIR" 26.0
python3 -I "$HERE/verify.py" "$RUNTIME_DIR"
cp "$REPO/finewine-sources.lock" "$HERE/host.lock" "$HERE/mesa-requirements.txt" "$RUNTIME_DIR/share/finewine/"
echo "Candidate only: $RUNTIME_DIR"
