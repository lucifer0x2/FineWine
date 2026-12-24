#!/bin/bash
# Stands in for xcrun in the builds: DXMT asks it for Metal's compiler and linker. Everything else goes to the real one.
# The compiler keeps its modules in the user's cache folder, whatever CLANG_MODULE_CACHE_PATH says. The sandbox denies writing
# there, so a build failed as soon as macOS had cleaned that cache. Give it a folder inside the build.
if [ "$1" = -sdk ] && [ "$2" = macosx ]; then
  tool="$3"
  case "$tool" in metal|metallib)
    shift 3
    export SDKROOT="$DEVELOPER_DIR/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk"
    [ "$tool" = metallib ] || set -- "-fmodules-cache-path=$CLANG_MODULE_CACHE_PATH/metal" "$@"
    exec "$IDV_METAL_BIN/$tool" "$@" ;;
  esac
fi
exec /usr/bin/xcrun "$@"
