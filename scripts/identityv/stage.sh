#!/bin/bash
# Internal second stage. Only enter from build.sh with an empty private workspace.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
REPO="$(cd "$HERE/../.." && pwd -P)"
. "$REPO/scripts/lib/sources-lock.sh"
lock_load
[ "$PWD" = "$BUILD_DIR" ] && [ "$IDV_PROFILE" = minimal ] &&
  [ "$HOME" = "$PWD/home" ] && [ "$TMPDIR" = "$PWD/tmp/" ] || lock_fail "invalid stage"
case "$PWD" in "$REPO"/build/idv.????????) ;; *) lock_fail "invalid work directory" ;; esac
export IDV_TOOLS="$BUILD_DIR/tools"
mkdir -p "$IDV_TOOLS/opt" "$IDV_TOOLS/lib/pkgconfig"
export PKG_CONFIG_LIBDIR="$IDV_TOOLS/lib/pkgconfig"
while read -r name version digest; do
  case "$name" in ''|'#'*) continue ;; esac
  ln -s "/opt/homebrew/Cellar/$name/$version" "$IDV_TOOLS/opt/$name"
done < "$HERE/host.lock"
ln -s "$IDV_TOOLS/opt/vulkan-headers/include" "$IDV_TOOLS/include"
for name in python@3.15 ninja cmake meson pkgconf bison; do
  for tool in "$IDV_TOOLS/opt/$name/bin/"*; do
    ln -s "$tool" "$IDV_TOOLS/bin/"
  done
done
# Existing scripts ask brew for prefixes. This adapter cannot install or update.
cat > "$IDV_TOOLS/bin/brew" <<'SH'
#!/bin/bash
[ "$1" = --prefix ] || exit 1
case "${2:-}" in
  '') echo "$IDV_TOOLS" ;;
  llvm|lld|bison) echo "$IDV_TOOLS/opt/$2" ;;
  *) exit 1 ;;
esac
SH
chmod 700 "$IDV_TOOLS/bin/brew"
# DXMT invokes these two commands through xcrun. Keep other SDK queries intact.
cat > "$IDV_TOOLS/bin/xcrun" <<'SH'
#!/bin/bash
if [ "$1" = -sdk ] && [ "$2" = macosx ]; then
  case "$3" in
    metal|metallib)
      export SDKROOT="$DEVELOPER_DIR/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
      tool="$3"
      shift 3
      exec "$IDV_METAL_BIN/$tool" "$@" ;;
  esac
fi
exec /usr/bin/xcrun "$@"
SH
chmod 700 "$IDV_TOOLS/bin/xcrun"
export PATH="$IDV_TOOLS/bin:$PATH" PYTHONNOUSERSITE=1
export PIP_CONFIG_FILE=/dev/null
profile=(/usr/bin/sandbox-exec -D "WORK=$BUILD_DIR" -D "REPO=$REPO" -f "$HERE/build.sb")
"${profile[@]}" /usr/bin/true || lock_fail "sandbox unavailable before acquisition"
export GIT_ALLOW_PROTOCOL=none PIP_NO_INDEX=1
"${profile[@]}" python3 -I "$HERE/inputs.py" 2>&1 | tee "$BUILD_DIR/inputs.log"
export CLANG_MODULE_CACHE_PATH="$BUILD_DIR/cache" SWIFTPM_MODULECACHE_OVERRIDE="$BUILD_DIR/cache"
export METAL_DEVELOPER_DIR="$DEVELOPER_DIR"
"${profile[@]}" /bin/bash "$HERE/compile.sh" 2>&1 | tee "$BUILD_DIR/compile.log"
