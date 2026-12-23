#!/bin/bash
# metal.sh METAL_BIN BUILD: put Apple's Metal compiler and linker into BUILD/tools/metal, and print that folder.
# The compiler keeps its modules in the user's cache folder, whatever CLANG_MODULE_CACHE_PATH says. The sandbox of the
# build denies writing there, so the build fails as soon as macOS has cleaned that cache. This one has it inside BUILD.
set -euo pipefail
from="$1" build="$2" to="$2/tools/metal"
[ -x "$from/metal" ] && [ -x "$from/metallib" ] || { echo "No Metal compiler in $from" >&2; exit 1; }
mkdir "$to"
printf '#!/bin/bash\nexec %q %q "$@"\n' "$from/metal" "-fmodules-cache-path=$build/cache/metal" > "$to/metal"
printf '#!/bin/bash\nexec %q "$@"\n' "$from/metallib" > "$to/metallib"
chmod 700 "$to/metal" "$to/metallib"
echo "$to"
