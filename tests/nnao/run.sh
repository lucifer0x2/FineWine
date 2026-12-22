#!/bin/bash
# Compare the faster NNAO with the shipped one. run.sh [--time]. Host only: no Wine, no DXMT build, no network.
# The weights are made from build/identityv-graphics/nnao_extras.zip, which the graphics build already uses.
set -euo pipefail
umask 077
cd "$(dirname "$0")/../.."
out="$PWD/build/nnao" render=scripts/identityv/render
[[ -f build/identityv-graphics/nnao_extras.zip ]] || {
    echo "Missing build/identityv-graphics/nnao_extras.zip. See tests/nnao/README.md." >&2; exit 1; }
mkdir -p "$out"
work=$(mktemp -d "$out/weights.XXXXXX")
trap 'rm -r "$work"' EXIT
python3 -I -B "$render/prepare.py" build/identityv-graphics "$work"
python3 -I -B "$render/embed.py" "$work"
python3 -I -B tests/nnao/weights.py "$work"
swiftc -O -module-cache-path "$out/modules" -o "$out/nnao" tests/nnao/*.swift
"$out/nnao" "$render" "$work/LiveWeights.metal" "$work/HalfWeights.metal" tests/nnao "$@"
