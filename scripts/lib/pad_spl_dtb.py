#!/usr/bin/env python3
"""Pad the SPL's DTB so that the FIT's last image, "nvdata", does not move.

    pad_spl_dtb.py <dir> <dtb>

<dir> holds the other parts of the FIT: bl31_0x*.bin and BL33_AP_UEFI.Fv.

The UEFI settings are the FIT image "nvdata", at sector 43648 of every SD and
eMMC image so far.  docs/flash.md, Maskrom Studio and the web flasher update
the firmware by writing the sectors before that one and leaving it alone, so
it has to stay there when BL31 grows.  The firmware volume is 64 KB smaller
than it was (RK3576.fdf) and the zeros go behind the DTB, which the SPL copies
and ignores.
"""
import glob
import os
import sys

ALIGN = 0x1000                       # mkimage -B 0x1000, header included
NVDATA_SECTOR = 43648
FIT_SECTOR = 16384
NVDATA_OFFSET = (NVDATA_SECTOR - FIT_SECTOR) * 512 - ALIGN


def pages(n):
    return (n + ALIGN - 1) // ALIGN * ALIGN


def padded_size(dtb_size, other_sizes):
    """Size to pad the DTB to; ValueError when the parts do not fit."""
    room = NVDATA_OFFSET - sum(pages(s) for s in other_sizes)
    if room < dtb_size:
        raise ValueError(f'the FIT is {dtb_size - room} bytes too long to keep '
                         f'the UEFI settings at sector {NVDATA_SECTOR}')
    return room


def pad(directory, dtb):
    others = glob.glob(os.path.join(directory, 'bl31_0x*.bin'))
    others.append(os.path.join(directory, 'BL33_AP_UEFI.Fv'))
    size = os.path.getsize(dtb)
    want = padded_size(size, [os.path.getsize(p) for p in others])
    with open(dtb, 'ab') as f:
        f.write(b'\0' * (want - size))
    return want


if __name__ == '__main__':
    try:
        print(f'SPL DTB padded to {pad(sys.argv[1], sys.argv[2]):#x}')
    except ValueError as e:
        sys.exit(str(e))
