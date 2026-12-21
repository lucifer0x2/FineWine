#!/bin/bash
# Public entry point. No arguments prints the offline checks, never starts a build.
set -euo pipefail
umask 077
REPO="$(cd "$(dirname "$0")/../.." && pwd -P)"
HERE="$REPO/scripts/identityv"
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
unset DEVELOPER_DIR SDKROOT TOOLCHAINS
. "$REPO/scripts/lib/sources-lock.sh"
lock_load

check_host(){
  local name version digest active bottle found failed=0
  local cache="$HOME/Library/Caches/Homebrew/downloads"
  local python=/opt/homebrew/Cellar/python@3.15/3.15.3/Frameworks/Python.framework/Versions/3.15
  [ "$(uname -m)" = arm64 ] || lock_fail "Native Apple Silicon required"
  while read -r name version digest; do
    case "$name" in ''|'#'*) continue ;; esac
    active="$(cd "/opt/homebrew/opt/$name" 2>/dev/null && pwd -P || true)"
    if [ "$active" != "/opt/homebrew/Cellar/$name/$version" ]; then
      echo "Required active keg: $name $version" >&2
      failed=1
    fi
    found=0
    for bottle in "$cache/"*--"$name"--"$version".*.bottle*.tar.gz; do
      [ -f "$bottle" ] || continue
      lock_file "$bottle" "$digest"
      found=1
    done
    if [ "$found" = 0 ]; then
      echo "No matching Homebrew bottle to verify: $name $version" >&2
      failed=1
    else
      echo "Verified cached bottle: $name $version"
    fi
  done < "$HERE/host.lock"
  lock_file "$python/lib/python3.15/ensurepip/_bundled/pip-$IDV_PIP_VERSION-py3-none-any.whl" "$IDV_PIP_SHA256"
  local xcode sdk sdkbuild candidate
  for candidate in "/Applications/Xcode_$IDV_XCODE_VERSION.app" "/Applications/Xcode-$IDV_XCODE_VERSION.app" /Applications/Xcode.app; do
    [ -d "$candidate/Contents/Developer" ] || continue
    if [ "$(plutil -extract ProductBuildVersion raw "$candidate/Contents/version.plist" 2>/dev/null || true)" = "$IDV_XCODE_BUILD" ]; then
      export DEVELOPER_DIR="$candidate/Contents/Developer"
      break
    fi
  done
  xcode="$(xcodebuild -version 2>/dev/null || true)"
  sdk="$(xcrun --sdk macosx --show-sdk-version 2>/dev/null || true)"
  sdkbuild="$(xcrun --sdk macosx --show-sdk-build-version 2>/dev/null || true)"
  if [ "$xcode" != "$(printf 'Xcode %s\nBuild version %s' "$IDV_XCODE_VERSION" "$IDV_XCODE_BUILD")" ] ||
     [ "$sdk" != "$IDV_SDK_VERSION" ] || [ "$sdkbuild" != "$IDV_SDK_BUILD" ]; then
    echo "Required Xcode $IDV_XCODE_VERSION ($IDV_XCODE_BUILD), SDK $IDV_SDK_VERSION ($IDV_SDK_BUILD)" >&2
    failed=1
  fi
  # The Xcode shim can exist even without a mounted compiler. Select the
  # matching system Metal asset explicitly in non-interactive shells.
  local root=/private/var/run/com.apple.security.cryptexd/mnt tools compiler linker
  unset IDV_METAL_BIN
  for tools in "$root/com.apple.MobileAsset.MetalToolchain-v$IDV_METAL_ASSET".*/Metal.xctoolchain/usr/bin; do
    [ -x "$tools/metal" ] && [ -x "$tools/metallib" ] || continue
    compiler="$("$tools/metal" --version)" || continue
    linker="$("$tools/metallib" --version)" || continue
    [[ "$compiler" = "Apple metal version $IDV_METAL_VERSION "* ]] || continue
    [[ "$linker" = "AIR-LLD $IDV_METAL_VERSION "* ]] || continue
    export IDV_METAL_BIN="$tools"
    echo "Verified Apple Metal $IDV_METAL_VERSION and AIR-LLD"
    break
  done
  if [ -z "${IDV_METAL_BIN:-}" ]; then
    echo "Missing mounted Metal $IDV_METAL_VERSION. Check Xcode Settings > Components." >&2
    failed=1
  fi
  [ "$failed" = 0 ] || lock_fail "preflight failed before acquisition"
  [ -x /usr/bin/sandbox-exec ] || lock_fail "sandbox unavailable"
  echo "Identity V host version checks passed"
}

case "${1:-check}" in
  check) check_host; exit 0 ;;
  cache-git)
    check_host
    [ "${2:-}" = --approved ] || lock_fail "review and approve Git inputs before caching"
    exec /usr/bin/env -i PATH="$PATH" GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 \
      DEVELOPER_DIR="$DEVELOPER_DIR" GIT_ALLOW_PROTOCOL=https GIT_TERMINAL_PROMPT=0 \
      /bin/bash -euc 'REPO="$1"; . "$REPO/scripts/lib/sources-lock.sh"; lock_load
        exec /opt/homebrew/opt/python@3.15/bin/python3.15 -I -B "$REPO/scripts/identityv/cache-git.py" --approved' _ "$REPO" ;;
  build) check_host ;;
  *) lock_fail "usage: scripts/build-finewine.sh identityv [check|cache-git --approved|build]" ;;
esac
case "$REPO" in *[[:space:]]*) lock_fail "use a checkout path without spaces" ;; esac
[ ! -L "$REPO/build" ] || lock_fail "symlinked build root"
mkdir -p "$REPO/build"
work="$(mktemp -d "$REPO/build/idv.XXXXXXXX")"
echo "Private build: $work"
mkdir "$work/home" "$work/tmp" "$work/tools" "$work/tools/bin"
cd "$work"
# Ignore user Git settings, caches, Homebrew updates, compiler and loader overrides.
exec /usr/bin/env -i PATH="$PATH" HOME="$work/home" TMPDIR="$work/tmp/" \
  LC_ALL=C BUILD_DIR="$work" IDV_PROFILE=minimal GIT_CONFIG_NOSYSTEM=1 \
  GIT_CONFIG_GLOBAL=/dev/null GIT_TERMINAL_PROMPT=0 GIT_ALLOW_PROTOCOL=none \
  IDV_METAL_BIN="$IDV_METAL_BIN" DEVELOPER_DIR="$DEVELOPER_DIR" /bin/bash "$HERE/stage.sh"
