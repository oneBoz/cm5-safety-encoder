#!/bin/sh
# Turn secrets/tol_key.bin into a C byte list (used by the firmware build).
#   scripts/embed_tol_key.sh KEYFILE OUTFILE
# Fails, naming the key file, if it is missing, not exactly 32 bytes, or all
# zero. OUTFILE is only rewritten when its content changes.
set -eu
KEY=$1
OUT=$2
die() { echo "ERROR: tolerance key $KEY: $* (run scripts/gen_tol_key.sh, see docs/bringup.md)" >&2; exit 1; }
[ -f "$KEY" ] || die "missing"
SIZE=$(wc -c < "$KEY" | tr -d ' ')
[ "$SIZE" = 32 ] || die "is $SIZE bytes, must be exactly 32"
HEX=$(od -An -v -tx1 "$KEY" | tr -s ' \n' ' ')
NONZERO=$(echo "$HEX" | tr ' ' '\n' | grep -v -e '^$' -e '^00$' | wc -l | tr -d ' ')
[ "$NONZERO" -gt 0 ] || die "is all zero"
TMP="$OUT.tmp"
{
    echo "// Generated from secrets/tol_key.bin by scripts/embed_tol_key.sh. SECRET, git-ignored."
    echo "$HEX" | tr ' ' '\n' | grep -v '^$' | sed 's/^/0x/; s/$/,/' | paste -sd ' ' -
} > "$TMP"
if [ -f "$OUT" ] && cmp -s "$TMP" "$OUT"; then rm -f "$TMP"; else mv -f "$TMP" "$OUT"; fi
