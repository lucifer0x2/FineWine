# Sourced by the Identity V builds. Selects the pinned Xcode for this process
# only, by its build number. The system developer directory stays unchanged.
select_xcode() {
  local candidate
  for candidate in "/Applications/Xcode_$IDV_XCODE_VERSION.app" "/Applications/Xcode-$IDV_XCODE_VERSION.app" \
    "/Applications/Xcode_${IDV_XCODE_VERSION%%.*}.app" /Applications/Xcode.app; do
    [ -d "$candidate/Contents/Developer" ] || continue
    if [ "$(plutil -extract ProductBuildVersion raw "$candidate/Contents/version.plist" 2>/dev/null || true)" = "$IDV_XCODE_BUILD" ]; then
      export DEVELOPER_DIR="$candidate/Contents/Developer"
      return 0
    fi
  done
  echo "Xcode $IDV_XCODE_VERSION ($IDV_XCODE_BUILD) not found in /Applications" >&2
  return 1
}
