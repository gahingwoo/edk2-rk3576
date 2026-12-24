#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
#
# Build Platform/QemuTest and boot it in QEMU, once per test of test.py.
#
#   scripts/tests/qemu-boot/run.sh [build|test] [test ...]
#
# With no argument: both.  Results: out/qemu-boot/<test>/.
# EDK2_DIR       an EDK2 checkout, default third_party/edk2
# QEMU_TEST_DIR  edk2-extras with QemuTestPkg, default: fetched at
#                HARNESS_COMMIT.  Not third_party/edk2-extras: what a release
#                builds from does not move with the tests.
#
set -euo pipefail

HARNESS_URL=https://github.com/gahingwoo/edk2-extras
HARNESS_COMMIT=de349ed7bed6d62210b73ef4d914d3eedbc60ec5

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
. "$ROOT/scripts/lib/common.sh"
HARNESS="${QEMU_TEST_DIR:-$ROOT/third_party/qemu-test}"
WHAT="${1:-all}"
[ $# -eq 0 ] || shift

if [ -z "${QEMU_TEST_DIR:-}" ] && [ "$(git -C "$HARNESS" rev-parse HEAD 2>/dev/null)" != "$HARNESS_COMMIT" ]; then
    rm -rf "$HARNESS"
    git init -q "$HARNESS"
    git -C "$HARNESS" fetch -q --depth=1 "$HARNESS_URL" "$HARNESS_COMMIT"
    git -C "$HARNESS" checkout -q --detach FETCH_HEAD
fi

if [ "$WHAT" != test ]; then
    # Without --init when the checkout is the caller's own.
    [ -f "$(extras_dir)/ExtrasPkg/ExtrasPkg.dec" ] ||
        git -C "$ROOT" submodule -q update --init third_party/edk2-extras
    if [ ! -f "$(edk2_dir)/edksetup.sh" ]; then
        git -C "$ROOT" submodule -q update --init --depth=1 third_party/edk2
    fi
    # RockchipPkg.dec's include folders for the device trees; none is built.
    mkdir -p "$ROOT/devicetree/mainline/upstream/include" "$ROOT/devicetree/mainline/upstream/src/arm64/rockchip"

    export WORKSPACE_DIR="$ROOT" TEST_PACKAGES EDK2_DIR PREPARE_EDK2 PREPARE_TOOLS FIRMWARE_VER
    # Packages has the logo of a board in the place of TianoCore's.
    TEST_PACKAGES="$ROOT/Platform/QemuTest/Packages:$(extras_dir)"
    EDK2_DIR="$(edk2_dir)"
    PREPARE_EDK2="$ROOT/patches/apply.sh"
    PREPARE_TOOLS="python3 $ROOT/scripts/lib/tools_def_patch.py"
    # As long as a real one: it is drawn across the screen.
    FIRMWARE_VER="rk3576-TaishanPi3M-0.6.4-12-g0123456-debug"
    "$HARNESS/QemuTestPkg/Scripts/build.sh" Platform/QemuTest/QemuTest.dsc
fi

if [ "$WHAT" != build ]; then
    FV="$ROOT/Build/QemuTest/DEBUG_GCC/FV"
    PYTHONPATH="$HARNESS/QemuTestPkg/Scripts" python3 "$ROOT/scripts/tests/qemu-boot/test.py" \
        --code "$FV/QEMU_EFI.fd" --vars "$FV/QEMU_VARS.fd" --out "$ROOT/out/qemu-boot" --budget 900 "$@"
fi
