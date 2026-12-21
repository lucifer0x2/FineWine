# Checked in separately so truncated, edited or missing lock data fails closed.
LOCK_FILE="$REPO/finewine-sources.lock"
LOCK_SHA256="9548c1c9b04bf1df363496ee1145bc27d6f57be870905da3eae80a24ce8f0713"

lock_fail(){
  printf 'ERROR: %s\n' "$*" >&2
  exit 1
}

lock_check(){
  [ -n "${3:-}" ] && [ "$2" = "$3" ] || lock_fail "$1: expected ${3:-missing pin}, got $2"
}

lock_file(){
  [ -f "$1" ] && [ ! -L "$1" ] || lock_fail "missing regular file: $1"
  local digest
  digest=$(/usr/bin/shasum -a 256 "$1") || lock_fail "cannot hash $1"
  lock_check "$1" "${digest%% *}" "$2"
}

lock_load(){
  [ -z "${FINEWINE_UNLOCKED:-}${FINEWINE_LOCK_FILE:-}${WINE_SRC_DIR:-}" ] ||
    lock_fail "source and lock overrides are disabled"
  lock_file "$LOCK_FILE" "$LOCK_SHA256"
  local line key value
  while IFS= read -r line || [ -n "$line" ]; do
    case "$line" in ""|"#"*) continue ;; esac
    key="${line%%=*}"
    value="${line#*=}"
    case "$key" in ''|[0-9]*|*[!A-Z0-9_]*) lock_fail "invalid key: $key" ;; esac
    [ "$line" != "$key" ] && [ -n "$value" ] || lock_fail "empty pin: $key"
    if [ -n "${!key+x}" ] && [ "${!key}" != "$value" ]; then
      lock_fail "conflicting value for $key"
    fi
    export "$key=$value"
  done < "$LOCK_FILE"
  lock_file "$REPO/scripts/identityv/mesa-requirements.txt" "$MESA_WHEELS_SHA256"
  lock_file "$REPO/scripts/identityv/host.lock" "$IDV_HOST_SHA256"
}

lock_check_brew(){
  local formula="$1" expected="$2" prefix
  prefix="$("${BREW:-brew}" --prefix "$formula")" || lock_fail "missing $formula"
  [ -d "$prefix" ] || lock_fail "missing $formula"
  lock_check "$formula" "$(cd "$prefix" && basename "$(pwd -P)")" "$expected"
}
