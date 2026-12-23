#!/usr/bin/env bash
#
# One-time host setup: packages, the EDK2 checkout, BaseTools, and the one
# symlink EDK2 needs at an absolute path.
#
# Every `sudo` in this repository lives in this file, and nothing here runs
# as a side effect of building.  The predecessor script ran `apt-get install`
# and `ln -s /Scripts` in the middle of a rebuild, which is a surprising thing
# for a compile step to do.
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/scripts/lib/common.sh"

EDK2_COMMIT=b7a715f7c03c45c6b4575bf88596bfd79658b8ce   # edk2-stable202602

step "1/5  Host packages"

# The last line is for build-spl.sh and package.sh.
PACKAGES=(build-essential uuid-dev nasm acpica-tools device-tree-compiler
          python3 python3-pyelftools python3-dev swig
          libssl-dev libgnutls28-dev u-boot-tools
          gdisk bison flex bc python3-setuptools)
[ "$(uname -m)" = "x86_64" ] && PACKAGES+=(gcc-aarch64-linux-gnu g++-aarch64-linux-gnu)

MISSING=()
for p in "${PACKAGES[@]}"; do
    dpkg -s "$p" >/dev/null 2>&1 || MISSING+=("$p")
done

if [ "${#MISSING[@]}" -gt 0 ]; then
    warn "These packages are missing and will be installed with sudo:"
    printf '        %s\n' "${MISSING[@]}"
    read -r -p "  proceed? [y/N] " reply
    [[ "$reply" =~ ^[Yy] ]] || die "aborted; install them yourself and re-run"
    sudo apt-get update -qq
    sudo apt-get install -y "${MISSING[@]}"
fi
ok "packages present"

step "2/5  EDK2 checkout (pinned)"

EDK2="$(edk2_dir)"
if [ ! -e "$EDK2/.git" ] && [ ! -f "$EDK2/edksetup.sh" ]; then
    info "cloning TianoCore edk2 into $EDK2"
    git -C "$ROOT" submodule update --init --depth=1 third_party/edk2 2>/dev/null \
        || git clone https://github.com/tianocore/edk2 "$EDK2"
fi
[ -f "$EDK2/edksetup.sh" ] || die "no EDK2 at $EDK2"

# -e: in a submodule .git is a file, not a directory.
if [ -e "$EDK2/.git" ]; then
    HAVE="$(git -C "$EDK2" rev-parse HEAD)"
    if [ "$HAVE" != "$EDK2_COMMIT" ]; then
        warn "EDK2 is at $HAVE, pinning to $EDK2_COMMIT"
        git -C "$EDK2" fetch --depth=1 origin "$EDK2_COMMIT" 2>/dev/null || git -C "$EDK2" fetch origin
        git -C "$EDK2" checkout -q "$EDK2_COMMIT"
    fi
    ok "EDK2 pinned at $EDK2_COMMIT"
else
    warn "EDK2 at $EDK2 is not a git checkout; cannot verify it is $EDK2_COMMIT"
fi

# The commit is pinned rather than tracked, because a newer EDK2 core changes
# BaseTools and library interfaces under every module at once.
#
# It was 46548b1a (2025-11-14) until 2026-09-17, and that commit could not build
# this tree at all: FdtPlatformDxe uses FdtSetPropEmpty, FdtOverlayApply,
# FdtOffsetDtStrings and FdtSizeDtStrings, all added upstream in 74c508abe8
# (2025-12-05), so the link failed on four undefined references.  Local builds
# hid this by pointing EDK2_DIR at a different checkout; CI had no such escape
# and had never once compiled a line.  edk2-stable202602 is the first stable tag
# that carries the four, and is closest to the out-of-tree checkout that every
# hardware-tested image was actually built from.

info "initialising the submodules EDK2 itself needs"
for sub in BaseTools/Source/C/BrotliCompress/brotli \
           MdeModulePkg/Library/BrotliCustomDecompressLib/brotli \
           MdePkg/Library/MipiSysTLib/mipisyst \
           MdePkg/Library/BaseFdtLib/libfdt \
           CryptoPkg/Library/OpensslLib/openssl \
           CryptoPkg/Library/MbedTlsLib/mbedtls \
           SecurityPkg/DeviceSecurity/SpdmLib/libspdm \
           RedfishPkg/Library/JsonLib/jansson; do
    if [ -d "$EDK2/$sub" ] && [ -z "$(ls -A "$EDK2/$sub" 2>/dev/null)" ]; then
        git -C "$EDK2" submodule update --init --depth=1 "$sub" >/dev/null 2>&1 \
            || warn "could not init $sub"
    fi
done

step "3/6  Upstream dependency trees"

# edk2-extras (ExtrasPkg) is a submodule of this repository, pinned like
# third_party/edk2.
EXTRAS="$(extras_dir)"
if [ ! -f "$EXTRAS/ExtrasPkg/ExtrasPkg.dec" ]; then
    info "initialising third_party/edk2-extras"
    git -C "$ROOT" submodule update --init third_party/edk2-extras \
        || die "could not fetch edk2-extras into $EXTRAS"
fi
ok "edk2-extras at $EXTRAS"

# These three are on PACKAGES_PATH (see deps_packages_path in lib/common.sh)
# and the build cannot start without them.  EDK2 reports the whole thing as
# "error 000E: One Path in PACKAGES_PATH doesn't exist", naming none of them.
#
# This script used to only warn, on the grounds that "our edk2-non-osi carries
# Drivers/Realtek and Emulator/X86EmulatorDxe, which tianocore's does not, so
# it is a fork".  That was never checked and is wrong: tianocore/edk2-non-osi
# has both.  The upstreams are the ones edk2-porting/edk2-rk3588 uses in its
# .gitmodules, except edk2-rockchip-non-osi, which that project keeps as a
# plain in-tree directory rather than a submodule, hence the sparse checkout.
DEPS_ROOT="${DEPS_DIR:-$ROOT/third_party}"
mkdir -p "$DEPS_ROOT"

# At fixed commits, like EDK2 itself: with the newest of each day, two builds
# of the same source differed.
NON_OSI_COMMIT=f12bc46aea4d3e3535ed995893c2e413bd2c1e6a            # 2026-12-15
PLATFORMS_COMMIT=ebbff00c9f57fd4763deca956976f4c460ec8c13          # 2026-12-23
RK3588_COMMIT=2f3f8265590f77901ac6a1af5c963f957a844158             # 2026-10-25

fetch_commit() {
    local dir="$1" url="$2" commit="$3"
    git init -q "$dir"
    git -C "$dir" fetch -q --depth=1 "$url" "$commit"
    git -C "$dir" checkout -q --detach "$commit"
}

fetch_dep() {
    local name="$1" url="$2" commit="$3" have
    if [ -e "$DEPS_ROOT/$name" ]; then
        have="$(git -C "$DEPS_ROOT/$name" rev-parse HEAD 2>/dev/null || true)"
        if [ "$have" = "$commit" ]; then
            ok "$name present"
        else
            warn "$name is there, but not at $commit: left as it is"
        fi
        return
    fi
    info "fetching $name"
    # Under another name until it is complete, so that a broken download is
    # not taken for the tree next time.
    rm -rf "${DEPS_ROOT:?}/.$name.part"
    fetch_commit "$DEPS_ROOT/.$name.part" "$url" "$commit"
    mv "$DEPS_ROOT/.$name.part" "$DEPS_ROOT/$name"
}

fetch_dep edk2-non-osi   https://github.com/tianocore/edk2-non-osi.git   "$NON_OSI_COMMIT"
fetch_dep edk2-platforms https://github.com/tianocore/edk2-platforms.git "$PLATFORMS_COMMIT"

# edk2-rockchip-non-osi is a directory inside edk2-porting/edk2-rk3588, not a
# repository of its own (github.com/edk2-porting/edk2-rockchip-non-osi is a
# 404).  Take just that directory.  Its AMD GOP drivers are referenced by
# Silicon/Rockchip/Rockchip.dsc.inc and FvMainModules.fdf.inc, so they really
# do end up in the image; this is not an optional tree.
if [ -e "$DEPS_ROOT/edk2-rockchip-non-osi" ]; then
    ok "edk2-rockchip-non-osi present"
else
    info "sparse-checking out edk2-rockchip-non-osi from edk2-porting/edk2-rk3588"
    rm -rf "$DEPS_ROOT/.rk3588-sparse"
    git clone --depth=1 --filter=blob:none --no-checkout \
        https://github.com/edk2-porting/edk2-rk3588.git "$DEPS_ROOT/.rk3588-sparse"
    git -C "$DEPS_ROOT/.rk3588-sparse" sparse-checkout set edk2-rockchip-non-osi
    git -C "$DEPS_ROOT/.rk3588-sparse" fetch -q --depth=1 --filter=blob:none origin "$RK3588_COMMIT"
    git -C "$DEPS_ROOT/.rk3588-sparse" checkout -q --detach "$RK3588_COMMIT"
    mv "$DEPS_ROOT/.rk3588-sparse/edk2-rockchip-non-osi" "$DEPS_ROOT/edk2-rockchip-non-osi"
    rm -rf "$DEPS_ROOT/.rk3588-sparse"
fi

for d in edk2-non-osi edk2-platforms edk2-rockchip-non-osi; do
    [ -d "$DEPS_ROOT/$d" ] || die "dependency tree still missing: $DEPS_ROOT/$d"
done
ok "dependency trees present"

# The kernel's device tree sources and headers, which the board DTS includes.
if [ -d "$ROOT/devicetree/mainline/upstream/include/dt-bindings" ]; then
    ok "Linux device tree sources present"
else
    "$ROOT/scripts/fetch-linux-dt.sh" "$DEPS_ROOT/linux-dt"
fi

step "4/6  EDK2 core patches"

# edk2/ is an upstream checkout, so edits made inside it are invisible to this
# repository and vanish on a re-clone.  Two of these are functional fixes (FD
# cache flush before decompression; ESR/FAR reported on RELEASE faults);
# without them the build still produces an image, just a differently-behaving
# one.  Applying them here is what keeps a fresh checkout equivalent.
if [ -x "$ROOT/patches/apply.sh" ]; then
    EXTRA=""
    [ "${EDK2_CORE_DEBUG_PATCHES:-0}" = "1" ] && EXTRA="--with-debug"
    "$ROOT/patches/apply.sh" $EXTRA "$EDK2" \
        || die "EDK2 core patches did not apply; refusing to leave an untraceable checkout"
    ok "core patches applied"
else
    warn "patches/apply.sh missing; EDK2 core is unpatched"
fi

step "5/6  BaseTools"

# The BaseTools binaries checked into upstream EDK2 are x86_64.  On an AArch64
# host they have to be rebuilt, with the HOST compiler, not the cross one.
BT_GENSEC="$EDK2/BaseTools/Source/C/bin/GenSec"
BT_LIBCOMMON="$EDK2/BaseTools/Source/C/libs/libCommon.a"
NEED_BUILD=1
# Check the static library too, not just one binary: after the pin moves, a
# stale bin/GenSec of the right architecture is left behind while libs/ is gone,
# and the build then dies much later with "cannot find -lCommon" out of
# PcdValueInit, which does not look like a BaseTools problem at all.
if [ -f "$BT_GENSEC" ] && [ -f "$BT_LIBCOMMON" ]; then
    HAVE_ARCH="$(file -b "$BT_GENSEC" | grep -oE 'x86-64|ARM aarch64' | sed 's/ARM aarch64/aarch64/')"
    WANT_ARCH="$(uname -m | sed 's/x86_64/x86-64/')"
    [ "$HAVE_ARCH" = "$WANT_ARCH" ] && NEED_BUILD=0
    [ "$NEED_BUILD" = 1 ] && warn "BaseTools is $HAVE_ARCH but the host is $WANT_ARCH; rebuilding"
fi
if [ "$NEED_BUILD" = 1 ]; then
    make -C "$EDK2/BaseTools" CC=gcc CXX=g++ BUILD_CC=gcc BUILD_CXX=g++ -j"$(nproc)" >/dev/null
    [ -f "$BT_GENSEC" ] || die "BaseTools build produced no GenSec"
fi
ok "BaseTools ready ($(uname -m))"

step "6/6  /Scripts/GccBase.lds"

# The GNUmakefile EDK2 generates references this script by absolute path.
if [ ! -e /Scripts/GccBase.lds ]; then
    warn "creating /Scripts/GccBase.lds (needs sudo; EDK2 hardcodes this absolute path)"
    sudo mkdir -p /Scripts
    sudo ln -sfn "$EDK2/BaseTools/Scripts/GccBase.lds" /Scripts/GccBase.lds
fi
ok "/Scripts/GccBase.lds present"

echo
ok "host ready; next: scripts/build.sh <board>"
