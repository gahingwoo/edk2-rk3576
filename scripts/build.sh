#!/usr/bin/env bash
#
# Compile the EDK2 firmware for one RK3576 board.
#
# This only compiles.  Host setup (packages, BaseTools, the /Scripts symlink)
# is scripts/setup-host.sh; turning the build output into a flashable image is
# scripts/package.sh.  The old single 628-line script did all three, which is
# why `sudo apt-get` could run in the middle of a rebuild.
#
# Usage:
#   scripts/build.sh <board>          # boards/<board>.conf
#   scripts/build.sh <board> clean    # wipe Build/ and Conf/ first
#   scripts/build.sh <board> --usb-disk
#                                     # with USB disk mode, not for a release
#                                     # (USB_DISK_ENABLE in Rockchip.dsc.inc)
#   scripts/build.sh tspi3m --emmc-hs200
#                                     # the eMMC at 200 MHz, not for a release
#                                     # (EMMC_HS200_ENABLE in TaishanPi3M.dsc)
#   BUILD_TARGET=DEBUG scripts/build.sh <board>
#                                     # EDK2's DEBUG target; the default,
#                                     # RELEASE, logs and asserts here too
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/scripts/lib/common.sh"

BUILD_TARGET="${BUILD_TARGET:-RELEASE}"
BOARD="${1:-}"
[ -n "$BOARD" ] || die "usage: $0 <board> [clean] [--usb-disk] [--emmc-hs200]   (boards/: $(cd "$ROOT/boards" && ls *.conf | sed 's/\.conf//' | tr '\n' ' '))"
CONF="$ROOT/boards/$BOARD.conf"
[ -f "$CONF" ] || die "no such board config: $CONF"

# shellcheck disable=SC1090
. "$CONF"
: "${PLATFORM_NAME:?$CONF must set PLATFORM_NAME}"
: "${DSC_FILE:?$CONF must set DSC_FILE}"

CLEAN=""
OPTION_FLAGS=()
for ARG in "${@:2}"; do
    case "$ARG" in
        clean) CLEAN=yes ;;
        --usb-disk) OPTION_FLAGS+=(-D USB_DISK_ENABLE=TRUE) ;;
        --emmc-hs200) OPTION_FLAGS+=(-D EMMC_HS200_ENABLE=TRUE) ;;
        *) die "unknown argument: $ARG" ;;
    esac
done

if [ -n "$CLEAN" ]; then
    info "Cleaning Build/ and Conf/"
    rm -rf "$ROOT/Build" "$ROOT/Conf"
fi

EDK2="$(edk2_dir)"
[ -d "$EDK2/BaseTools" ] || die "EDK2 not found at $EDK2; run scripts/setup-host.sh first"

step "Preparing build environment"

# tools_def is regenerated from the template every time so the patch stays
# idempotent: patching an already-patched file used to double the flags.
mkdir -p "$ROOT/Conf"
cp "$EDK2/BaseTools/Conf/tools_def.template" "$ROOT/Conf/tools_def.txt"
cp "$EDK2/BaseTools/Conf/build_rule.template" "$ROOT/Conf/build_rule.txt"
cp "$EDK2/BaseTools/Conf/target.template"     "$ROOT/Conf/target.txt"

GCC_MAJOR="$(gcc -dumpversion | cut -d. -f1)"
python3 "$ROOT/scripts/lib/tools_def_patch.py" "$ROOT/Conf/tools_def.txt" "$GCC_MAJOR"

case "$(uname -m)" in
    aarch64) export GCC5_AARCH64_PREFIX="" GCC_AARCH64_PREFIX="" ;;
    x86_64)
        command -v aarch64-linux-gnu-gcc >/dev/null \
            || die "aarch64-linux-gnu-gcc missing; run scripts/setup-host.sh"
        export GCC5_AARCH64_PREFIX="aarch64-linux-gnu-" GCC_AARCH64_PREFIX="aarch64-linux-gnu-"
        ;;
    *) die "unsupported host architecture: $(uname -m)" ;;
esac

export WORKSPACE="$ROOT"
export EDK_TOOLS_PATH="$EDK2/BaseTools"
export CONF_PATH="$ROOT/Conf"
EXTRAS="$(extras_dir)"
[ -f "$EXTRAS/ExtrasPkg/ExtrasPkg.dec" ] \
    || die "edk2-extras not found at $EXTRAS; run: git submodule update --init third_party/edk2-extras"
export PACKAGES_PATH="$ROOT:$EDK2:$EXTRAS:$(deps_packages_path)"
export PYTHONPATH="$EDK2/BaseTools/Source/Python"
# BinWrappers/PosixLike must come first: the wrappers resolve their siblings
# through BASH_SOURCE-relative paths, so reaching them via a symlink elsewhere
# breaks Trim.
export PATH="$EDK2/BaseTools/BinWrappers/PosixLike:$EDK2/BaseTools/Source/C/bin:$PATH"

set +u
# shellcheck disable=SC1091
. "$EDK2/edksetup.sh" BaseTools >/dev/null 2>&1 || true
set -u

step "Building $PLATFORM_NAME"
LOG="$ROOT/Build/build-$BOARD.log"
mkdir -p "$ROOT/Build"

# RK3576Dxe.c prints __DATE__ __TIME__ as "RK3576Dxe: build ...", which is the
# only stamp in the image that says which build is running.  The
# "UEFI firmware (version ...)" banner comes from a module that is almost never
# recompiled and reads the same in every image.  __DATE__ only moves when this
# file is compiled, so touch it every build.  The predecessor script did this
# and the restructure dropped it: on 2026-09-18 both stamps read identically
# before and after a flash, and there was no way to tell whether the image on
# the board was the one just built.
touch "$ROOT/Silicon/Rockchip/RK3576/Drivers/RK3576Dxe/RK3576Dxe.c"
# The About page shows its own __DATE__ __TIME__ as the build time.
touch "$ROOT/Silicon/Rockchip/RK3576/Library/AboutUiLib/AboutUiLib.c"

# The revision in the version string.  "-dirty" is for edits to this
# repository's own files only: setup-host.sh patches the vendored EDK2 tree,
# which made every build, CI's included, call itself dirty.
#
# FW_VERSION names a release before it has a tag, so that the files that ran
# on the boards are the ones that are published (docs/dev/releasing.md).
FW_REV="${FW_VERSION:-$(git -C "$ROOT" describe --tags --always 2>/dev/null || echo dev)}"
[[ "$FW_REV" =~ ^[0-9A-Za-z._-]+$ ]] || die "not a version: $FW_REV"
if ! git -C "$ROOT" diff --quiet --ignore-submodules=all HEAD -- 2>/dev/null; then
  FW_REV="${FW_REV}-dirty"
fi
if [ "$BUILD_TARGET" != RELEASE ]; then
  FW_REV="${FW_REV}-${BUILD_TARGET,,}"
fi

set +e
build -s -n "$(nproc)" -a AARCH64 -t GCC \
      -p "$DSC_FILE" \
      -b "$BUILD_TARGET" \
      -D FIRMWARE_VER="rk3576-${PLATFORM_NAME}-${FW_REV}" \
      "${OPTION_FLAGS[@]}" \
      2>&1 | tee "$LOG"
rc="${PIPESTATUS[0]}"
set -e

# Do not trust the exit code alone.  The predecessor of this script could
# report success while the log carried compiler errors, which is how a stale
# image got flashed more than once.
if [ "$rc" -ne 0 ] || grep -qE '^build\.py\.\.\..*error|error [0-9A-F]{4}:' "$LOG"; then
    echo
    grep -E 'error [0-9A-F]+:|\.[ch]:[0-9]+:.*error:' "$LOG" | head -20 || true
    die "build failed (exit $rc), full log: $LOG"
fi

FV="$ROOT/Build/$PLATFORM_NAME/${BUILD_TARGET}_GCC/FV/BL33_AP_UEFI.Fv"
[ -f "$FV" ] || die "build reported success but $FV is missing"

ok "$PLATFORM_NAME built: $(basename "$FV") ($(( $(stat -c%s "$FV") / 1024 )) KB)"
echo "  next: scripts/package.sh $BOARD"
