#!/bin/bash
# Build a separate ARM64X D3D11 variant from a completed Task 003 tree.
set -euo pipefail
umask 077
trap 'echo "render/build.sh stopped at line $LINENO" >&2' ERR
render="$(cd -P "$(dirname "$0")" && pwd)"
REPO="$(cd -P "$render/../../.." && pwd)"
test "$(uname -m)" = arm64
timing=false scene=false
if [[ $# = 2 && "$2" = --timing ]]; then
  timing=true
  set -- "$1" --graphics
elif [[ $# = 2 && "$2" = --scene ]]; then
  scene=true
  set -- "$1" --graphics
fi
[[ $# = 1 || ( $# = 2 && ( "$2" = --depth || "$2" = --super || "$2" = --flow || "$2" = --ssao || "$2" = --graphics ) ) ]] || {
  echo "Pass one completed Task 003 build directory and optionally --depth, --super, --flow, --ssao, --graphics, --timing or --scene." >&2; exit 2
}
variant="${2:-}"
if [[ "$variant" = --ssao || "${2:-}" = --graphics ]]; then variant=--flow; fi
base="$(cd -P "${1:?Pass the completed FineWine build directory}" && pwd)"
[[ ! -L "$REPO/build" && "${base%/*}" = "$REPO/build" && "${base##*/}" = idv.???????? &&
   ( -f "$base/compile.log" || -f "$base/compile-resume.log" ) ]] || {
  echo "Expected a completed build/idv.XXXXXXXX tree inside this fork." >&2; exit 1
}
. "$REPO/scripts/lib/sources-lock.sh"
lock_load
. "$REPO/scripts/identityv/xcode.sh"
select_xcode
test "$LOCK_SHA256" = 9548c1c9b04bf1df363496ee1145bc27d6f57be870905da3eae80a24ce8f0713
test "$(git -C "$base/dxmt-src" rev-parse HEAD)" = "$DXMT_COMMIT"
cmp "$REPO/finewine-sources.lock" "$base/finewine-runtime/share/finewine/finewine-sources.lock"
(cd "$REPO" && /bin/bash scripts/build-finewine.sh identityv check)
python3 -I -B "$REPO/scripts/identityv/verify.py" "$base/finewine-runtime"
for metal in /private/var/run/com.apple.security.cryptexd/mnt/com.apple.MobileAsset.MetalToolchain-v"$IDV_METAL_ASSET".*/Metal.xctoolchain/usr/bin; do
  test -x "$metal/metal"
done
work="$(mktemp -d "$REPO/build/idv-render.XXXXXXXX")"
echo "Build directory: $work"
mkdir "$work"/{home,tmp,cache,bin}
install -m 700 "$render/../xcrun.sh" "$work/bin/xcrun"
cp -cR "$base/dxmt-src" "$work/src"
git -C "$work/src" apply "$render/presenter.patch"
cp "$render"/Native.{metal,hpp} "$work/src/src/dxmt/"
if [[ "$variant" = --depth || "$variant" = --flow ]]; then
  git -C "$work/src" apply "$render/depth.patch"
  cp "$render"/DepthTrace.hpp "$work/src/src/d3d11/"
fi
if [[ "$variant" = --flow ]]; then
  git -C "$work/src" apply "$render/flow.patch"
fi
if [[ "$variant" = --super || "$variant" = --flow ]]; then
  git -C "$work/src" apply "$render/comparison.patch"
  cp "$render"/Comparison.{metal,hpp} "$work/src/src/dxmt/"
fi
if [[ "${2:-}" = --ssao || "${2:-}" = --graphics ]]; then
  git -C "$work/src" apply "$render/ssao.patch"
  cp "$render"/SsaoMatch.hpp "$work/src/src/d3d11/"
  cp "$render"/{SSAO.metal,SsaoPass.hpp,SceneView.hpp} "$work/src/src/dxmt/"
fi
if [[ "${2:-}" = --graphics ]]; then
  target="$work/src/src/dxmt"
  cp "$render"/Live.{metal,hpp} "$render"/{Effects,EffectControl,EffectTime,MatchLog,Package,PackageIndex}.hpp "$render"/Camera.metal "$render"/Camera{Math,Finder,Tally,Trust,Check,Pass,Trace}.hpp "$render"/{Anime,Occlusion}.metal "$target/"
  python3 -I -B "$render"/prepare.py "$REPO/build/identityv-graphics" "$target"
  python3 -I -B "$render"/embed.py "$target"
  git -C "$work/src" apply "$render/live.patch"
  git -C "$work/src" apply "$render/camera.patch"
  cp "$render"/Pipeline{Tally,Trace}.hpp "$work/src/src/d3d11/"
  git -C "$work/src" apply "$render/pipelines.patch"
  # In this order. ../README.md, "Patches of the renderer", says what each one does and which test it has.
  patches=(
    cached-dynamic index-key worker-growth worker-exit
    index-draws output-key release-order failed-pipelines
    depth-readers pass-merge typeless-compression
    resolve-order uav-order initializer-retry
    pipeline-inputs pass-size
  )
  for patch in "${patches[@]}"; do
    git -C "$work/src" apply "$render/$patch.patch"
  done
  # The effects for the scene of the game, in this order. LOCKED, they can freeze the whole Mac: ../README.md, "Locked".
  if "$scene"; then
    cp "$render"/Scene{Ability,Busy,Choice,Cost,Entries,Epoch,Facts,Layer,Load,Settings,Switch}.hpp "$render"/Character{Cast,Draw,Group,Pass,Range,Reader,Refusal,Room,Shader,Stage,Steady,Turns,Verdict,Watch}.hpp "$render"/Character.metal "$target/"
    git -C "$work/src" apply "$render/scene-base.patch"
    cp "$render"/{SceneTracer.hpp,CasterPick.hpp,Shadows.hpp,SunFinder.hpp,OwnShadows.hpp,Tracer.metal,Shadows.metal} "$target/"
    cp "$render"/SunTrace.hpp "$work/src/src/d3d11/"
    cp "$render"/scene_tracer.h "$work/src/src/winemetal/"
    cp "$render"/{scene_tracer.c,scene_bodies.c,scene_tracer_private.h,shadow_tracer.c} "$work/src/src/winemetal/unix/"
    git -C "$work/src" apply "$render/character-shadows.patch"
    cp "$render"/{Lighting.hpp,SceneryPlan.hpp,SceneryWatch.hpp,SceneryLayer.hpp,Lighting.metal,LampLight.metal,LightShafts.metal,Scenery.metal} "$target/"
    cp "$render"/{light_tracer,light_part,lamp_finder,scenery,scenery_chunks,scenery_store}.h "$work/src/src/winemetal/"
    cp "$render"/{light_tracer,light_part,lamp_finder,scenery,scenery_chunks,scenery_store}.c "$work/src/src/winemetal/unix/"
    git -C "$work/src" apply "$render/realistic-lighting.patch"
    cp "$render"/Late{Interface,Blend,Proof}.hpp "$work/src/src/d3d11/"
    cp "$render"/LateLink.hpp "$render"/Late{,Show}.metal "$target/"
    cp "$render"/LateCall.h "$work/src/src/winemetal/"
    cp "$render"/Late{Math,Clock,Ring,Arm,Mouse,Hand,Aim,Warper,Timer,Handover,Presenter,Probe}.hpp "$work/src/src/winemetal/unix/"
    cp "$render"/LateNative.cpp "$work/src/src/winemetal/unix/late.cpp"
    git -C "$work/src" apply "$render/late-camera.patch"
  fi
  if "$timing"; then
    cp "$render"/Timing.hpp "$work/src/src/d3d11/"
    git -C "$work/src" apply "$render/timing.patch"
  fi
fi
tools="$base/tools"
cd "$work"
/usr/bin/env -i PATH="$work/bin:$base/llvm-mingw/bin:$tools/bin:/usr/bin:/bin:/usr/sbin:/sbin" \
  HOME="$work/home" TMPDIR="$work/tmp/" LC_ALL=C PYTHONNOUSERSITE=1 PYTHONDONTWRITEBYTECODE=1 \
  MACOSX_DEPLOYMENT_TARGET=26.0 DEVELOPER_DIR="$DEVELOPER_DIR" \
  IDV_METAL_BIN="$metal" CLANG_MODULE_CACHE_PATH="$work/cache" PKG_CONFIG_LIBDIR="$tools/lib/pkgconfig" \
  GIT_ALLOW_PROTOCOL=none REPO="$REPO" BASE="$base" \
  /usr/bin/sandbox-exec -D "WORK=$work" -D "REPO=$REPO" -f "$REPO/scripts/identityv/build.sb" \
  /bin/bash -eu -o pipefail <<'BUILD'
meson setup --wrap-mode=nodownload --cross-file "$REPO/patches/dxmt/build-arm64ec-finewine.txt" \
  -Dnative_llvm_path="$BASE/dxmt-llvm" -Dwine_build_path="$BASE/finewine-runtime-build" \
  -Denable_nvapi=false -Denable_nvngx=false obj src --buildtype release --prefix "$PWD/stage" --strip
meson compile -C obj -j 8
meson install -C obj
BUILD
cp -cR "$base/finewine-runtime" Runtime
python3 -I -B "$REPO/scripts/identityv/verify.py" Runtime # Before the first change: no link in it leads back into the base.
dll=Runtime/lib/dxmt/aarch64-windows/d3d11.dll
cp stage/aarch64-windows/d3d11.dll "$dll"
cmp "$dll" stage/aarch64-windows/d3d11.dll
if "$scene"; then
  # The scene layer needs its own Metal bridge: both halves have to be from this build. As in scripts/build-dxmt.sh, install.
  unix=Runtime/lib/wine/aarch64-unix/winemetal.so
  cp stage/aarch64-windows/winemetal.dll Runtime/lib/wine/aarch64-windows/winemetal.dll
  cp stage/aarch64-unix/winemetal.so "$unix"
  install_name_tool -add_rpath @loader_path/../.. "$unix"
  codesign --force --sign - "$unix"
  codesign --verify --strict "$unix"
  cmp stage/aarch64-windows/winemetal.dll Runtime/lib/wine/aarch64-windows/winemetal.dll
  test "$(otool -l "$unix" | grep -c 'path @loader_path/../.. ')" = 1
  LC_ALL=C grep -aq 'Picture Effects' Runtime/lib/wine/aarch64-unix/winemac.so ||
    echo "The Mac driver of this base has no View > Picture Effects (runtime patch 0176): only the settings file will switch the effects for the scene, once they are unlocked." >&2
  LC_ALL=C grep -aq finewine_mouse_look Runtime/lib/wine/aarch64-unix/win32u.so ||
    echo "The win32u of this base does not know the mouse early (runtime patch 0177): late_mouse will do nothing, once it is unlocked." >&2
fi
LC_ALL=C grep -aq 'IDV_NATIVE_RENDER' "$dll"
plutil -insert graphics.dxmt.nativeControl -string v1 Runtime/runtime.json
plutil -replace id -string finewine-12.0-rc1-idv-9548c1c9b04b-native-v1 Runtime/runtime.json
if [[ "${2:-}" = --depth ]]; then
  LC_ALL=C grep -aq 'DXMT_IDV_DEPTH' "$dll"
  plutil -insert environment -json '{"DXMT_IDV_DEPTH":"v1"}' Runtime/runtime.json
  plutil -replace id -string finewine-12.0-rc1-idv-9548c1c9b04b-depth-v1 Runtime/runtime.json
elif [[ "$variant" = --super || "$variant" = --flow ]]; then
  LC_ALL=C grep -aq 'IDV Comparison' "$dll"
  plutil -insert graphics.dxmt.nativeComparison -string v2 Runtime/runtime.json
  plutil -replace id -string finewine-12.0-rc1-idv-9548c1c9b04b-super-v2 Runtime/runtime.json
  if [[ "$variant" = --flow ]]; then
    LC_ALL=C grep -aq 'DXMT_IDV_DEPTH' "$dll"
    plutil -insert environment -json '{"DXMT_IDV_DEPTH":"flow"}' Runtime/runtime.json
    plutil -replace id -string finewine-12.0-rc1-idv-9548c1c9b04b-flow-v1 Runtime/runtime.json
  fi
  if [[ "$2" = --ssao || "${2:-}" = --graphics ]]; then
    LC_ALL=C grep -aq 'idv_ssao' "$dll"
    plutil -insert graphics.dxmt.nativeSSAO -string v1 Runtime/runtime.json
    plutil -replace id -string finewine-12.0-rc1-idv-9548c1c9b04b-ssao-v1 Runtime/runtime.json
  fi
  if [[ "$2" = --graphics ]]; then
    cp "$target/Anime4K.txt" Runtime/share/finewine/Anime4K.txt
    LC_ALL=C grep -aq 'idv_nnao' "$dll"
    LC_ALL=C grep -aq 'idv_anime' "$dll"
    LC_ALL=C grep -aq 'IDV effects: ' "$dll"
    LC_ALL=C grep -aq 'DXMT_IDV_MATERIAL' "$dll"
    LC_ALL=C grep -aq 'DXMT_IDV_PIPELINES' "$dll"
    if "$scene"; then
      LC_ALL=C grep -aq 'IDV Scene' "$dll"
      LC_ALL=C grep -aq 'IDV Shadows' "$dll"
      LC_ALL=C grep -aq 'IDV Lighting' "$dll"
      LC_ALL=C grep -aq idv_character_motion "$dll"
      LC_ALL=C grep -aq idv_late_show "$dll"
      LC_ALL=C grep -aq finewine_mouse_look "$unix"
      LC_ALL=C grep -aq finewine.scene.is "$unix"
      LC_ALL=C grep -aq freezes-the-mac "$dll"
      LC_ALL=C grep -aq freezes-the-mac "$unix"
    elif LC_ALL=C grep -aq 'IDV Scene' "$dll"; then
      echo "The effects for the scene are in a build that did not ask for them" >&2; exit 1
    fi
    plutil -insert graphics.dxmt.nativeGraphics -string v1 Runtime/runtime.json
    plutil -insert graphics.dxmt.nativeDetail -string v1 Runtime/runtime.json
    plutil -insert graphics.dxmt.shadowSelection -string v1 Runtime/runtime.json
    plutil -insert graphics.dxmt.externalPackages -string v2 Runtime/runtime.json
    plutil -insert graphics.dxmt.materialPackages -string v1 Runtime/runtime.json
    plutil -replace id -string finewine-12.0-rc1-idv-9548c1c9b04b-graphics-detail-v2 Runtime/runtime.json
  fi
fi
if "$timing"; then
  LC_ALL=C grep -aq 'IDV Timing' "$dll"
  plutil -insert graphics.dxmt.timing -string v1 Runtime/runtime.json
  plutil -replace id -string finewine-12.0-rc1-idv-9548c1c9b04b-timing-v1 Runtime/runtime.json
fi
plutil -convert json Runtime/runtime.json
python3 -I -B "$REPO/scripts/identityv/verify.py" Runtime
echo "Native runtime: $work/Runtime"
