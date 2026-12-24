#!/bin/bash
# code-buffer-full.sh WINE PROGRAM: runs code-buffer-full.exe (code-buffer-full.c) and reads the log of FEX.
#
# FEX_LOGCODEBUFFERS=1 writes one line for each full code buffer that is replaced (patches/fex/0026). If two threads replace the
# same buffer, both lines have the same numbers and come at the same moment (patches/fex/0036). Two lines like that, no line at all
# or a failure of the program itself make the test fail. WINEPREFIX has to be set.
set -uo pipefail
[ $# = 2 ] || { sed -n 2p "$0"; exit 2; }
[ -n "${WINEPREFIX:-}" ] || { echo "code-buffer-full.sh: set WINEPREFIX to a disposable prefix"; exit 2; }
log=$(mktemp "${TMPDIR:-/tmp}/code-buffer-full.XXXXXX"); trap 'rm -f "$log"' EXIT
out=$(FEX_LOGCODEBUFFERS=1 "$1" "$2" </dev/null 2>"$log" | tr -d '\r' | tail -n 1); code=$?    # of the program, by pipefail
[ $code = 0 ] || { echo "code-buffer-full.sh: FAILED, the program ended with $code and said '$out'"; exit 1; }
case "$out" in "code-buffer-full: ok "*) ;; *) echo "code-buffer-full.sh: FAILED, the program said '$out'"; exit 1 ;; esac
grep -a "Code buffer replaced: time " "$log" | tr -d '\r' | sed 's/.*replaced: time //' | sort -n | awk -F', ' '
    { time = $1 + 0; $1 = ""; if ($0 == last && time - before < 0.1) twice++; last = $0; before = time }
    END {
        if (!NR) { print "code-buffer-full.sh: FAILED, no buffer was replaced, or the log is missing"; exit 1 }
        if (twice) { printf "code-buffer-full.sh: FAILED, %d of %d replacements were of a buffer that was already replaced\n", twice, NR; exit 1 }
        printf "code-buffer-full.sh: ok, %d replacements\n", NR
    }'
