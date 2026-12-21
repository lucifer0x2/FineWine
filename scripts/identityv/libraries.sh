# Sourced from build-finewine-deps.sh after the isolated build starts.
unpack_library(){
  local archive="$BUILD_DIR/archives/$1" expected="$2" destination="$3"
  lock_file "$archive" "$expected"
  mkdir -p "$destination"
  tar -xf "$archive" --strip-components=1 -C "$destination"
}

prepare_libraries(){
  IDV_NETTLE_DIR_VERSION="$IDV_NETTLE_VERSION"
  unpack_library "libtasn1-$IDV_TASN1_VERSION.tar.gz" "$IDV_TASN1_SHA256" "$SRC/libtasn1"
  unpack_library "gmp-$IDV_GMP_VERSION.tar.xz" "$IDV_GMP_SHA256" "$SRC/sources/gnutls/gmp"
  unpack_library "gnutls-$IDV_GNUTLS_VERSION.tar.xz" "$IDV_GNUTLS_SHA256" "$SRC/sources/gnutls/gnutls"
  unpack_library "nettle-$IDV_NETTLE_VERSION.tar.gz" "$IDV_NETTLE_SHA256" "$SRC/nettle-$IDV_NETTLE_VERSION"
  unpack_library "freetype-$IDV_FREETYPE_VERSION.tar.xz" "$IDV_FREETYPE_SHA256" "$SRC/sources/freetype"
  mkdir -p "$BUILD_DIR/sdl2-download"
  local sdl="SDL2-$SDL2_VERSION.tar.gz"
  lock_file "$BUILD_DIR/archives/$sdl" "$SDL2_SHA256"
  cp "$BUILD_DIR/archives/$sdl" "$BUILD_DIR/sdl2-download/"
}
