#!/usr/bin/env bash
#
# Turn a built firmware volume into a flashable image.
#
#   BL33_AP_UEFI.Fv + BL31 (PT_LOAD segments) + DTB
#     -> FIT image (.itb)
#     -> written into an SPI NOR or SD/eMMC raw image
#
# Boot chain:  BootROM -> SPL (idbloader) -> TF-A BL31 -> EDK2 (BL33) -> OS
#
# Usage:  [BUILD_TARGET=DEBUG] scripts/package.sh <board>
#
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/scripts/lib/common.sh"

BUILD_TARGET="${BUILD_TARGET:-RELEASE}"
BOARD="${1:-}"
[ -n "$BOARD" ] || die "usage: $0 <board>"
CONF="$ROOT/boards/$BOARD.conf"
[ -f "$CONF" ] || die "no such board config: $CONF"
# shellcheck disable=SC1090
. "$CONF"
: "${PLATFORM_NAME:?}" "${DEVICE_TREE_NAME:?}"
BOOT_MEDIUM="${BOOT_MEDIUM:-spi}"

FV="$ROOT/Build/$PLATFORM_NAME/${BUILD_TARGET}_GCC/FV/BL33_AP_UEFI.Fv"
[ -f "$FV" ] || die "no firmware volume at $FV; run scripts/build.sh $BOARD first"

OUTDIR="$ROOT/out/$PLATFORM_NAME"
mkdir -p "$OUTDIR"
if [ "$BOOT_MEDIUM" = "sdcard" ]; then
    OUT_IMG="$OUTDIR/$PLATFORM_NAME-sdcard.img"
else
    OUT_IMG="$OUTDIR/$PLATFORM_NAME-spi.img"
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

step "Assembling the FIT payload"

BL31=""
for cand in "$ROOT/binaries/bl31.elf" "$ROOT/binaries/rk3576_bl31_vendor.elf"; do
    [ -f "$cand" ] && BL31="$cand" && break
done
[ -n "$BL31" ] || die "no BL31 in binaries/"
info "BL31: $(basename "$BL31")"

( cd "$WORK" && python3 "$ROOT/scripts/lib/extractbl31.py" "$BL31" >/dev/null )
cp "$FV" "$WORK/BL33_AP_UEFI.Fv"
touch "$WORK/bl32.bin"   # OP-TEE stub: unused, but the ITS template names it

DTB="$ROOT/scripts/lib/rk3576_spl.dtb"
[ -f "$DTB" ] || DTB="$ROOT/devicetree/vendor/$DEVICE_TREE_NAME.dtb"
[ -f "$DTB" ] || die "no DTB for $DEVICE_TREE_NAME"
cp "$DTB" "$WORK/$DEVICE_TREE_NAME.dtb"

# Pad the DTB to a 512-byte boundary.  An external-data FIT on MMC requires
# every data-offset to be a multiple of the block size.
python3 - "$WORK/$DEVICE_TREE_NAME.dtb" <<'PY'
import os, sys
p = sys.argv[1]
pad = (512 - os.path.getsize(p) % 512) % 512
if pad:
    open(p, 'ab').write(b'\0' * pad)
PY

BL31_ENTRY="$(python3 -c "
from elftools.elf.elffile import ELFFile
print(hex(ELFFile(open('$BL31','rb')).header.e_entry))")"
info "BL31 entry: $BL31_ENTRY"

# The EDK2 payload goes into the FIT uncompressed on every boot medium.
#
# The SD/eMMC path used to pass --gzip-edk2 here, on the theory that the SPL's
# MMC DMA could not move a 13 MB payload.  That option only wrote
# compression = "gzip" into the ITS; the data was never compressed.  The image
# booted because the SPLs in binaries/ are built without CONFIG_SPL_GZIP and
# copy a payload as it is whatever the label says: the SPL has been loading
# 13 MB over MMC all along.  An SPL built with gzip support would have tried
# to inflate raw data and failed.  Found 2026-11-12 on the TaishanPi 3M.
#
# On SD and eMMC the UEFI variable store travels inside the FIT as the image
# "nvdata".  The SPL loads it to PcdFlashNvStorageVariableBase64 on every boot
# and RkFvbDxe writes it back to the same bytes of the FIT, which is the only
# way a saved variable gets back into memory on these media.  The address and
# size come from the FDF so they cannot drift from the firmware's idea of
# them.  SPI NOR images do not need this: the driver reads the flash itself.
NVDATA_ARGS=()
if [ "$BOOT_MEDIUM" = "sdcard" ]; then
    read -r NV_LOAD NV_SIZE < <(python3 - "$ROOT/Silicon/Rockchip/RK3576/RK3576.fdf" <<'PY'
import re, sys
t = open(sys.argv[1]).read()
base = int(re.search(r'^BaseAddress\s*=\s*(0x[0-9A-Fa-f]+)', t, re.M).group(1), 16)
def region(pcd):
    m = re.search(r'^(0x[0-9A-Fa-f]+)\|(0x[0-9A-Fa-f]+)\s*\n[^\n]*' + pcd, t, re.M)
    return int(m.group(1), 16), int(m.group(2), 16)
var = region('PcdFlashNvStorageVariableBase64')
ftw = region('PcdFlashNvStorageFtwWorkingBase64')
spare = region('PcdFlashNvStorageFtwSpareBase64')
assert var[0] + var[1] == ftw[0] and ftw[0] + ftw[1] == spare[0], "NV regions are not contiguous"
print(hex(base + var[0]), var[1] + ftw[1] + spare[1])
PY
    )
    [ -n "${NV_LOAD:-}" ] && [ "${NV_SIZE:-0}" -gt 0 ] || die "could not read the NV store layout from RK3576.fdf"
    # 0xFF is the erased state.  All-zero reads as "corrupted", not "empty".
    head -c "$NV_SIZE" /dev/zero | tr '\0' '\377' > "$WORK/nvdata.bin"
    NVDATA_ARGS=(--nvdata "$NV_LOAD")
    info "NV store: $NV_SIZE bytes in the FIT, loaded to $NV_LOAD"

    # The runtime variable store (RK3576.fdf, PcdRkFvbRuntimeStoreBase) is
    # DRAM that has to come through a reset untouched.  The SPL puts its DTB
    # right after the EDK2 payload and grows it while fixing it up (8 KB
    # here, 64 KB of margin), so a larger FV or DTB would land on the store
    # without any error: the next boot would only drop the record as damaged.
    read -r RT_BASE FV_BASE < <(python3 - "$ROOT/Silicon/Rockchip/RK3576/RK3576.fdf" <<'PY'
import re, sys
t = open(sys.argv[1]).read()
base = int(re.search(r'^BaseAddress\s*=\s*(0x[0-9A-Fa-f]+)', t, re.M).group(1), 16)
def region(pcd):
    m = re.search(r'^(0x[0-9A-Fa-f]+)\|(0x[0-9A-Fa-f]+)\s*\n[^\n]*' + pcd, t, re.M)
    return int(m.group(1), 16)
print(base + region('PcdRkFvbRuntimeStoreBase'), base + region('PcdFvBaseAddress'))
PY
    )
    DTB_END=$(( FV_BASE + $(stat -c %s "$FV") + $(stat -c %s "$WORK/$DEVICE_TREE_NAME.dtb") + 0x10000 ))
    [ "$DTB_END" -le "$RT_BASE" ] || \
        die "the SPL's DTB would reach the runtime variable store ($(printf '0x%x > 0x%x' "$DTB_END" "$RT_BASE"))"
fi
python3 "$ROOT/scripts/lib/gen_fit_its.py" "$WORK" "$DEVICE_TREE_NAME" "$BL31_ENTRY" "${NVDATA_ARGS[@]}"
[ -f "$WORK/${DEVICE_TREE_NAME}_EFI.its" ] || die "gen_fit_its.py produced no ITS"

# mkimage must be >= 2020.07.  Older releases silently ignore -B, which makes
# every SPL hash wrong, a failure that only shows up as a dead board.
MKIMAGE="$(command -v mkimage || true)"
[ -n "$MKIMAGE" ] || die "mkimage not found; run scripts/setup-host.sh"
MK_YEAR="$("$MKIMAGE" -V 2>&1 | grep -oE '[0-9]{4}\.[0-9]+' | head -1 | cut -d. -f1)"
[ -n "$MK_YEAR" ] && [ "$MK_YEAR" -ge 2020 ] \
    || die "mkimage $MK_YEAR is too old; -B is ignored before 2020.07"

# -E:        external data: the SPL mallocs only the FIT header and reads
#            each payload straight to its load address.
# -B 0x1000: pad the header to 4 KB so the SPL's computed ext_base matches
#            where mkimage actually wrote the data.
# Note: -p in mkimage 2025.10 means "static position", not "padding
# alignment"; using it piles every payload at one offset and they overlap.
# Inter-segment alignment is handled by extractbl31.py padding to 16 bytes.
( cd "$WORK" && "$MKIMAGE" -E -B 0x1000 -f "${DEVICE_TREE_NAME}_EFI.its" "${DEVICE_TREE_NAME}_EFI.itb" >/dev/null )
FIT="$WORK/${DEVICE_TREE_NAME}_EFI.itb"
[ -f "$FIT" ] || die "mkimage produced no FIT"
FIT_SIZE="$(stat -c%s "$FIT")"
ok "FIT image: $((FIT_SIZE / 1024)) KB"

# SPL selection, in order: one just built for this board, then whatever the
# board config pins, then the generic mainline one.
#
# The order matters and has bitten twice.  Looking at binaries/ first is how a
# CM5-IO image once shipped with an SPL that had none of the CM5-IO fixes.  And
# falling through to the generic SPL silently is how a post-restructure image
# ended up with 2026.04 while every image it was being compared against used
# 2026.07-rc3.  That made the comparison invalid, and on the display path specifically,
# because the SPL is what leaves DCLK_VOP0 set up.
IDBLOCK=""
for cand in "$OUTDIR/idbloader.img" \
            ${IDBLOCK_OVERRIDE:+"$ROOT/$IDBLOCK_OVERRIDE"} \
            "$ROOT/binaries/idblock_mainline.bin"; do
    [ -f "$cand" ] && IDBLOCK="$cand" && break
done
[ -n "$IDBLOCK" ] || die "no idblock (SPL) found"

SPL_VER="$(strings -n 20 "$IDBLOCK" | grep -o 'U-Boot SPL [0-9][^ ]*' | head -1 || true)"
info "idblock: ${IDBLOCK##*/}  (${SPL_VER:-no version string})"
if [ -n "${IDBLOCK_OVERRIDE:-}" ] && [ "$IDBLOCK" != "$ROOT/$IDBLOCK_OVERRIDE" ] \
   && [ "$IDBLOCK" = "$ROOT/binaries/idblock_mainline.bin" ]; then
    warn "$BOARD pins $IDBLOCK_OVERRIDE but it is missing; falling back to the"
    warn "generic SPL.  Anything you compare this image against is not a control."
fi

step "Writing $OUT_IMG"

if [ "$BOOT_MEDIUM" = "sdcard" ]; then
    SD_MB=32
    FIT_MAX=$(( SD_MB * 1024 * 1024 - 0x800000 ))
    [ "$FIT_SIZE" -le "$FIT_MAX" ] || die "FIT is $FIT_SIZE bytes, limit is $FIT_MAX; raise SD_MB"

    dd if=/dev/zero bs=1M count=$SD_MB of="$OUT_IMG" status=none
    dd if="$IDBLOCK" of="$OUT_IMG" bs=512 seek=64 conv=notrunc status=none
    dd if="$FIT" of="$OUT_IMG" bs=512 seek=16384 conv=notrunc status=none

    # The variable store is the FIT image "nvdata" (see above).  Find where
    # mkimage put it and check that those bytes on the image are the erased
    # store, because that offset is what the firmware will write back to.
    NVS_OFF="$(python3 - "$FIT" <<'PY'
import struct, subprocess, sys, re
fit = open(sys.argv[1], 'rb').read()
total = struct.unpack('>I', fit[4:8])[0]
dts = subprocess.run(['dtc', '-I', 'dtb', '-O', 'dts', '-q', sys.argv[1]], capture_output=True, text=True).stdout
m = re.search(r'nvdata \{(.*?)\n\t\t\};', dts, re.S)
body = m.group(1)
pos = re.search(r'data-position = <(0x[0-9a-f]+)>', body)
off = re.search(r'data-offset = <(0x[0-9a-f]+)>', body)
size = int(re.search(r'data-size = <(0x[0-9a-f]+)>', body).group(1), 16)
start = int(pos.group(1), 16) if pos else ((total + 3) & ~3) + int(off.group(1), 16)
assert fit[start:start + size] == b'\xff' * size, "nvdata in the FIT is not all 0xFF"
print(0x800000 + start, size)
PY
    )"
    read -r NVS_OFF NVS_SIZE <<<"$NVS_OFF"
    LEFT="$(dd if="$OUT_IMG" bs=64K iflag=skip_bytes,count_bytes \
               skip="$NVS_OFF" count="$NVS_SIZE" status=none | tr -d '\377' | wc -c)"
    [ "$LEFT" -eq 0 ] || die "NV store on the image is not erased ($LEFT bytes are not 0xFF)"
    ok "NV store: $NVS_SIZE bytes of 0xFF at $(printf '0x%X' "$NVS_OFF"), inside the FIT, verified"

    LAYOUT="  sector 64    (0x008000)  idblock (DDR init + SPL)
  sector 16384 (0x800000)  FIT (BL31 + EDK2 + DTB + NV variable store)
  $(printf '0x%X' "$NVS_OFF")                NV variable store, the last image in the FIT"
    FLASH="  dd if=out/$PLATFORM_NAME/$PLATFORM_NAME-sdcard.img of=/dev/sdX bs=1M status=progress && sync"

    # Partitioned eMMC image.  The plain sdcard image is the firmware and
    # nothing else, so a board flashed with it has 29 GiB of eMMC that no
    # filesystem can reach.  This one is the same bytes with a partition table
    # in front: the firmware region declared so nothing is allocated over it,
    # and the remainder of the eMMC as one data partition.
    if [ -n "${EMMC_BYTES:-}" ]; then
        command -v sfdisk >/dev/null || die "sfdisk missing"

        EMMC_IMG="$OUTDIR/$PLATFORM_NAME-emmc.img"
        LAYOUT_F="$OUTDIR/$PLATFORM_NAME-emmc.sfdisk"
        FW_MB=64
        DATA_START=$(( FW_MB * 1024 * 1024 / 512 ))

        cat > "$LAYOUT_F" <<EOF
# $PLATFORM_NAME eMMC layout, for an eMMC of $EMMC_BYTES bytes or more (the smallest
# this board comes with; boards/*.conf).  Generated by scripts/package.sh.
# $PLATFORM_NAME-emmc.img already contains this table.  You only need this file
# if you flashed the plain sdcard image, which starts with 32 KB of zeros and so
# wipes the protective MBR and the primary GPT:
#   sudo sfdisk --wipe always /dev/mmcblk0 < $(basename "$LAYOUT_F")
label: gpt
unit: sectors
first-lba: 34

start=64,          size=$(( DATA_START - 64 )), type=8DA63339-0007-60C0-C436-083AC8230908, name="firmware"
start=$DATA_START, type=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name="data"
EOF

        # sfdisk has to see the whole device to place the last partition and
        # size the backup GPT, so lay the table on a sparse file of the real
        # eMMC size and keep only the front of it.
        rm -f "$WORK/full.img"
        truncate -s "$EMMC_BYTES" "$WORK/full.img"
        sfdisk --wipe always "$WORK/full.img" < "$LAYOUT_F" >/dev/null
        # Firmware from sector 64 on, so the table written above survives.
        dd if="$OUT_IMG" of="$WORK/full.img" bs=512 skip=64 seek=64 conv=notrunc status=none
        dd if="$WORK/full.img" of="$EMMC_IMG" bs=1M count=$SD_MB status=none
        ok "$EMMC_IMG  ($(du -h "$EMMC_IMG" | cut -f1))"

        LAYOUT="$LAYOUT
  --- $PLATFORM_NAME-emmc.img only, on top of the above ---
  LBA 0..33                protective MBR + GPT
  sector 64                p1 firmware ($FW_MB MiB, no filesystem)
  sector $DATA_START           p2 data (rest of the eMMC, unformatted)"
        FLASH="  rkdeveloptool db   rk3576_spl_loader.bin   # an RKLD loader, not binaries/rk3576_ddr.bin
  rkdeveloptool wl 0 out/$PLATFORM_NAME/$PLATFORM_NAME-emmc.img
  rkdeveloptool rd
  # then once, on the board:  sudo mkfs.ext4 -L data /dev/mmcblk0p2 && sudo sgdisk -e /dev/mmcblk0"
    fi
else
    FIT_MAX=$((0xFC0000 - 0x60000))
    [ "$FIT_SIZE" -le "$FIT_MAX" ] || die "FIT is $FIT_SIZE bytes, limit is $FIT_MAX"

    dd if=/dev/zero bs=1M count=16 of="$OUT_IMG" status=none

    GPT="$ROOT/binaries/rk3576_spi_nor_gpt.img"
    if [ -f "$GPT" ]; then
        dd if="$GPT" of="$OUT_IMG" conv=notrunc status=none
        ok "GPT at 0x000000"
    else
        warn "no GPT image in binaries/; the SPI image will have no partition table"
    fi

    dd if="$IDBLOCK" of="$OUT_IMG" bs=1K seek=32 conv=notrunc status=none
    dd if="$FIT" of="$OUT_IMG" bs=1K seek=384 conv=notrunc status=none

    # Copy the erased-state NV region out of the FD (ErasePolarity=1, so it is
    # already 0xFF).  48 x 4 KB = 192 KB covers all three 64 KB regions:
    # store at 0xFC0000, FTW Working at 0xFD0000, FTW Spare at 0xFE0000.
    # This was count=3 once, which left Working and Spare as zeros from the
    # dd above.  The FTW driver reads that as corrupt, not erased, and the
    # store never initialises ("Both working and spare block are invalid").
    FD="$ROOT/Build/$PLATFORM_NAME/${BUILD_TARGET}_GCC/FV/NOR_FLASH_IMAGE.fd"
    if [ -f "$FD" ]; then
        dd if="$FD" of="$OUT_IMG" bs=4K skip=4032 count=48 seek=4032 conv=notrunc status=none
        ok "NV store: 0xFC0000..0xFEFFFF (3 x 64 KB, erased state)"
    fi

    LAYOUT="  0x000000  GPT
  0x008000  idblock (DDR init + SPL)
  0x060000  FIT (BL31 + EDK2 + DTB)
  0xFC0000  NV store / 0xFD0000 FTW Working / 0xFE0000 FTW Spare"
    FLASH="  rkdeveloptool db rk3576_spl_loader.bin   # an RKLD loader, not binaries/rk3576_ddr.bin
  rkdeveloptool wl 0 out/$PLATFORM_NAME/$PLATFORM_NAME-spi.img
  rkdeveloptool rd"
fi

# USB disk mode (scripts/build.sh --usb-disk): what the image holds, not what
# the options say.  With it goes the card that tells an installer on a PC that
# this firmware can show the storage as a USB disk on request (edk2-extras
# docs/USB-DISK-AUTO.md); without it the card would make the installer wait for
# an answer that never comes.  The test USB ID must not reach others: CI sets
# REFUSE_TEST_USB_ID.
FV_MAP="$(dirname "$FV")/FVMAIN.Fv.txt"
[ -s "$FV_MAP" ] || die "no $FV_MAP: cannot tell what is in the image"
if grep -qi "7996aeaa-3617-45cc-9767-1bd82fc91f74" "$FV_MAP"; then
    # The ID the module was compiled with
    AUTOGEN="$(dirname "$FV")/../AARCH64/ExtrasPkg/Drivers/UsbDiskModeDxe/UsbDiskModeDxe/DEBUG/AutoGen.h"
    USB_ID="$(python3 - "$AUTOGEN" <<'EOF'
import re, sys
text = open(sys.argv[1]).read()
print(':'.join('%04x' % int(re.search(r'#define _PCD_VALUE_PcdUsbDisk%sId\s+(\w+?)U?\s' % which, text).group(1), 0)
               for which in ('Vendor', 'Product')))
EOF
    )" || die "could not read the USB ID of USB disk mode from $AUTOGEN"
    if [ "$USB_ID" != 1209:0001 ]; then
        ok "USB disk mode is in the image, USB ID $USB_ID"
    else
        [ -z "${REFUSE_TEST_USB_ID:-}" ] || die "USB disk mode with the test USB ID 1209:0001 must not be given to others"
        info "NOT FOR A RELEASE: USB disk mode with the test USB ID 1209:0001"
    fi
    for IMG in "$OUT_IMG" ${EMMC_IMG:+"$EMMC_IMG"}; do
        python3 "$(extras_dir)/scripts/usb-disk-auto.py" stamp --board "$BOARD" "$IMG" >/dev/null \
            || die "could not put the USB disk card into $IMG"
    done
    ok "USB disk card at sector 60"
else
    ok "USB disk mode is not in the image"
fi

echo
ok "$OUT_IMG  ($(du -h "$OUT_IMG" | cut -f1))"
echo
echo "layout:"; echo "$LAYOUT"
echo
echo "flash:"; echo "$FLASH"
echo
echo "serial is 1500000 8N1; expect:  U-Boot SPL ... -> BL31 ... -> TianoCore"
