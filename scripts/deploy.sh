#!/bin/sh
# Build and deploy the safety monitor: host tests -> firmware build -> k.img.
# Refuses to deploy (leaves the existing k.img untouched) on any failure.
#
#   scripts/deploy.sh                 deploy to ../tftpboot/k.img
#   DEPLOY_DIR=/some/dir scripts/deploy.sh
#
# After deploying: power-cycle the CM5 (or `run circle_boot_tftp` at the
# U-Boot prompt). Never use U-Boot `reset` on this board.
set -eu
cd "$(dirname "$0")/.."
ROOT=$(pwd)
DEPLOY_DIR=${DEPLOY_DIR:-$ROOT/../tftpboot}
TOOLCHAIN=${TOOLCHAIN:-$HOME/opt/arm-gnu-toolchain-15.2.rel1-darwin-arm64-aarch64-none-elf/bin}
export PATH="$TOOLCHAIN:$PATH"

fail() { echo "deploy: REFUSED - $*" >&2; exit 1; }

echo "deploy: 1/3 host unit tests and build-time configuration checks"
make -C tests clean >/dev/null
make -C tests all || fail "host tests failed"

echo "deploy: 2/3 firmware build"
command -v aarch64-none-elf-g++ >/dev/null || fail "toolchain not found in $TOOLCHAIN"
[ -f secrets/tol_key.bin ] || fail "tolerance key secrets/tol_key.bin missing (run scripts/gen_tol_key.sh)"
grep -q "ARM_ALLOW_MULTI_CORE" ../circle/Config.mk || fail "Circle not built with ARM_ALLOW_MULTI_CORE"
make -C firmware clean >/dev/null
make -C firmware || fail "firmware build failed"
IMG=firmware/kernel_2712.img
[ -s "$IMG" ] || fail "$IMG missing"

echo "deploy: 3/3 install"
[ -d "$DEPLOY_DIR" ] || fail "deploy directory $DEPLOY_DIR does not exist"
[ -e "$DEPLOY_DIR/test.img" ] && echo "deploy: WARNING $DEPLOY_DIR/test.img exists: U-Boot will start the web loader instead of k.img"
cp "$IMG" "$DEPLOY_DIR/k.img.new"
mv -f "$DEPLOY_DIR/k.img.new" "$DEPLOY_DIR/k.img"   # atomic replace
echo "deploy: OK $DEPLOY_DIR/k.img ($(wc -c < "$DEPLOY_DIR/k.img" | tr -d ' ') bytes, sha256 $(shasum -a 256 "$DEPLOY_DIR/k.img" | cut -c1-16))"
echo "deploy: now power-cycle the CM5; it boots tripped: power-up, type 'ack' on the console to run"
