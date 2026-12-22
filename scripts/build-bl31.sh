#!/usr/bin/env bash
#
# Build BL31 (TF-A for RK3576) from source: the upstream commit below, the
# files in tfa/files and the patches in tfa/patches.  Needs an AArch64 GCC.
#
# Usage:
#   scripts/build-bl31.sh           -> out/bl31/bl31.elf
#   scripts/build-bl31.sh --base    -> out/bl31/bl31-base.elf, the upstream
#                                      commit with nothing added
#   scripts/build-bl31.sh --check   build, then compare the segments with
#                                   binaries/bl31.elf and fail on a difference
#
# binaries/bl31.elf is what goes into the images.  After a change here, take
# bl31.elf from the CI run's "bl31" artifact, put it in binaries/ and commit
# both together; CI's --check then passes.
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/scripts/lib/common.sh"

TFA_URL="${TFA_URL:-https://github.com/TrustedFirmware-A/trusted-firmware-a.git}"
# Upstream after v2.14.0; binaries/bl31.elf has been this commit since the
# first release ("v2.14.0(release):de38734").
TFA_COMMIT=de387341ee73d99446fbbf6a7053d7b759b8b3a6
# Fixed, so that the same source gives the same file.
STAMP="10:14:09, Apr 19 2026"
MODE="${1:-}"

OUT="$ROOT/out/bl31"
mkdir -p "$OUT"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

step "TF-A ${TFA_COMMIT:0:9}"
git init -q "$WORK/tfa"
git -C "$WORK/tfa" fetch -q --depth 1 "$TFA_URL" "$TFA_COMMIT"
git -C "$WORK/tfa" -c advice.detachedHead=false checkout -q FETCH_HEAD

NAME=bl31.elf
REV=de38734
if [ "$MODE" = "--base" ]; then
    NAME=bl31-base.elf
else
    cp -r "$ROOT/tfa/files/." "$WORK/tfa/"
    for p in "$ROOT"/tfa/patches/*.patch; do
        patch -p1 -d "$WORK/tfa" --forward --batch -s < "$p" || die "patch does not apply: ${p#"$ROOT"/}"
        info "applied ${p#"$ROOT"/}"
    done
    REV="$REV-cppc1"
fi

step "Building BL31"
MAKE_ARGS=(-C "$WORK/tfa" PLAT=rk3576 DEBUG=0 BUILD_STRING="$REV"
           BUILD_MESSAGE_TIMESTAMP="\"$STAMP\"")
[ "$(uname -m)" = aarch64 ] || MAKE_ARGS+=(CROSS_COMPILE="${CROSS_COMPILE:-aarch64-linux-gnu-}")
make "${MAKE_ARGS[@]}" -j"$(nproc)" bl31 > "$OUT/build-$NAME.log" 2>&1 \
    || { tail -40 "$OUT/build-$NAME.log"; die "build failed"; }

cp "$WORK/tfa/build/rk3576/release/bl31/bl31.elf" "$OUT/$NAME"
ok "out/bl31/$NAME ($(sha256sum "$OUT/$NAME" | cut -c1-16))"

if [ "$MODE" = "--check" ]; then
    python3 "$ROOT/scripts/lib/cmp_bl31.py" "$OUT/$NAME" "$ROOT/binaries/bl31.elf" \
        || die "binaries/bl31.elf is not this source; take out/bl31/bl31.elf (CI artifact \"bl31\")"
fi
