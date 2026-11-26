#!/bin/sh
# Generate the 32-byte HMAC key that authenticates tolerance set requests
# (XSET / XSAK). The firmware build embeds it; the Mac tools read it.
#
#   scripts/gen_tol_key.sh            create secrets/tol_key.bin (refuses to overwrite)
#   scripts/gen_tol_key.sh --force    replace an existing key
#
# The key is a secret: secrets/ is git-ignored. It is also embedded in k.img,
# so anyone who can read tftpboot/ can recover it (see docs/bringup.md).
set -eu
cd "$(dirname "$0")/.."
KEY=secrets/tol_key.bin

if [ -e "$KEY" ] && [ "${1:-}" != "--force" ]; then
    echo "gen_tol_key: $KEY already exists; keeping it (use --force to replace)" >&2
    exit 1
fi
mkdir -p secrets
chmod 700 secrets
umask 077
head -c 32 /dev/urandom > "$KEY.new"
[ "$(wc -c < "$KEY.new" | tr -d ' ')" = 32 ] || { rm -f "$KEY.new"; echo "gen_tol_key: short read" >&2; exit 1; }
chmod 600 "$KEY.new"
mv -f "$KEY.new" "$KEY"
echo "gen_tol_key: wrote $KEY (32 bytes). Rebuild and redeploy the firmware to use it."
