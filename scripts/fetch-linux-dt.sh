#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
#
# The part of the Linux kernel source the device trees are compiled from:
# arch/arm64/boot/dts/rockchip and the dt-bindings headers, at one fixed
# commit.  Without a fixed commit every build took that day's mainline, and
# two builds of the same source gave Linux different device trees.
#
#   scripts/fetch-linux-dt.sh [DIR]     default DIR: third_party/linux-dt
#
# Also links DIR into devicetree/mainline/upstream, where the build looks.
#
# To move to newer sources: change LINUX_COMMIT, build, compare the three
# device trees with the ones before, and say in the commit what changed.
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/scripts/lib/common.sh"

LINUX_URL=https://github.com/torvalds/linux
LINUX_COMMIT=204d9a62039b78714199e4e77b03d07618af1f3e   # mainline, 2026-12-22

DIR="${1:-$ROOT/third_party/linux-dt}"

if [ "$(git -C "$DIR" rev-parse --verify -q HEAD 2>/dev/null)" != "$LINUX_COMMIT" ] \
    || [ "$(git -C "$DIR" rev-parse --show-toplevel)" != "$(cd "$DIR" && pwd -P)" ]; then
    info "fetching the kernel's device trees at $LINUX_COMMIT"
    mkdir -p "$DIR"
    git -C "$DIR" init -q
    git -C "$DIR" sparse-checkout set \
        include/dt-bindings arch/arm64/boot/dts/rockchip include/uapi/linux
    git -C "$DIR" fetch -q --depth=1 --filter=blob:none "$LINUX_URL" "$LINUX_COMMIT"
    # The blobs are fetched on checkout, from the remote named here.
    git -C "$DIR" config remote.origin.url "$LINUX_URL"
    git -C "$DIR" config remote.origin.promisor true
    git -C "$DIR" config remote.origin.partialclonefilter blob:none
    git -C "$DIR" checkout -q --detach "$LINUX_COMMIT"
fi

DIR="$(cd "$DIR" && pwd -P)"
# dt-bindings/input/linux-event-codes.h is a symlink to this file.
[ -f "$DIR/include/uapi/linux/input-event-codes.h" ] || die "$DIR is incomplete"

UP="$ROOT/devicetree/mainline/upstream"
mkdir -p "$UP/src/arm64"
ln -sfn "$DIR/include" "$UP/include"
ln -sfn "$DIR/arch/arm64/boot/dts/rockchip" "$UP/src/arm64/rockchip"
ok "Linux device tree sources at $LINUX_COMMIT"
