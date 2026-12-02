#!/usr/bin/env python3
"""
Check that a board's eMMC image fits the smallest eMMC that board comes with.

package.sh lays the eMMC image's GPT on a disk of EMMC_BYTES (boards/*.conf).
The GPT records that size: the backup header's LBA and the last usable LBA.
On a smaller eMMC both lie past the end of the device and p2 runs off it, so
EMMC_BYTES has to be the smallest part a board ships with, not the one on the
desk.

    scripts/check-emmc-fit.py conf              every board's EMMC_BYTES
    scripts/check-emmc-fit.py built <board>     out/<PLATFORM>/<PLATFORM>-emmc.img
    scripts/check-emmc-fit.py image <board> <file>

Boards without EMMC_BYTES (the ROCK 4D, SPI NOR only) build no eMMC image and
are skipped.  A board with EMMC_BYTES must be in SMALLEST below.
"""
import os
import struct
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SECTOR = 512

# The smallest eMMC each board is sold with, in bytes, and where that comes from.
SMALLEST = {
    # CM5 module, 32 GB (also 64 and 128 GB).  The one read here is a QK11X,
    # 61079552 sectors; the floor is the smallest common 32 GB part,
    # 61071360 sectors, so another module's eMMC fits too.
    "cm5io": 31268536320,
    # TaishanPi 3M, 32 GB (also 64 and 128 GB).  No 32 GB board has been read;
    # 61071360 sectors is the smallest 32 GB user area among common parts.
    "tspi3m": 31268536320,
}

# The firmware region every eMMC image starts with: sector 64 to 131071
# (64 MiB less the first 32 KiB).  woa-rk3576's deploy-windows.cmd checks for
# exactly this (offset 32768, length 67076096) and keeps it.
FW_FIRST, FW_LAST = 64, 131071
FW_TYPE = "8DA63339-0007-60C0-C436-083AC8230908"


def read_conf(board):
    path = os.path.join(ROOT, "boards", board + ".conf")
    conf = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#") and "=" in line:
                k, v = line.split("=", 1)
                conf[k.strip()] = v.strip().strip('"')
    return conf


def boards():
    return sorted(n[:-5] for n in os.listdir(os.path.join(ROOT, "boards")) if n.endswith(".conf"))


def guid_str(b):
    a, b2, c = struct.unpack("<IHH", b[:8])
    return "%08X-%04X-%04X-%s-%s" % (a, b2, c, b[8:10].hex().upper(), b[10:16].hex().upper())


def read_gpt(path):
    """The primary GPT of an image file: (header fields, [partitions])."""
    with open(path, "rb") as f:
        f.seek(SECTOR)
        hdr = f.read(SECTOR)
        if hdr[:8] != b"EFI PART":
            raise ValueError(f"{path}: no GPT header at LBA 1")
        (rev, hsize, hcrc, _, cur, alt, first, last, _guid, ents, nent, esize, ecrc) = \
            struct.unpack("<IIII QQQQ 16s QIII", hdr[8:92])
        h = bytearray(hdr[:hsize])
        h[16:20] = b"\0\0\0\0"
        if zlib.crc32(bytes(h)) != hcrc:
            raise ValueError(f"{path}: GPT header CRC is wrong")
        f.seek(ents * SECTOR)
        table = f.read(nent * esize)
        if zlib.crc32(table) != ecrc:
            raise ValueError(f"{path}: GPT partition array CRC is wrong")
    parts = []
    for i in range(nent):
        e = table[i * esize:(i + 1) * esize]
        if e[:16] == b"\0" * 16:
            continue
        lo, hi = struct.unpack("<QQ", e[32:48])
        name = e[56:128].decode("utf-16-le").rstrip("\0")
        parts.append({"n": i + 1, "type": guid_str(e[:16]), "first": lo, "last": hi, "name": name})
    return {"current": cur, "alternate": alt, "first_usable": first, "last_usable": last}, parts


def check_image(board, path):
    """Errors (a list of strings) for the eMMC image of <board> at <path>."""
    if board not in SMALLEST:
        return [f"{board}: no smallest eMMC size in SMALLEST ({__file__})"]
    sectors = SMALLEST[board] // SECTOR
    h, parts = read_gpt(path)
    print(f"{board}: {os.path.basename(path)}: backup GPT at LBA {h['alternate']}, "
          f"usable LBA {h['first_usable']}..{h['last_usable']}; smallest eMMC {sectors} sectors")
    for p in parts:
        print(f"  p{p['n']} {p['name']:<10} {p['first']}..{p['last']}  {p['type']}")
    err = []
    # The backup header is the device's last sector; its array is the 32 sectors before.
    if h["alternate"] > sectors - 1:
        err.append(f"backup GPT at LBA {h['alternate']}, past the last sector ({sectors - 1}) of the smallest eMMC")
    if h["last_usable"] > sectors - 34:
        err.append(f"last usable LBA {h['last_usable']} runs into or past the end of the smallest eMMC ({sectors} sectors)")
    for p in parts:
        if p["first"] < h["first_usable"] or p["last"] > h["last_usable"] or p["first"] > p["last"]:
            err.append(f"p{p['n']} {p['first']}..{p['last']} is outside the usable LBAs")
    if not parts or (parts[0]["first"], parts[0]["last"], parts[0]["type"]) != (FW_FIRST, FW_LAST, FW_TYPE):
        err.append(f"p1 is not the firmware region {FW_FIRST}..{FW_LAST} of type {FW_TYPE}")
    return err


def check_conf():
    err = []
    for b in boards():
        c = read_conf(b)
        if not c.get("EMMC_BYTES"):
            print(f"{b}: no eMMC image, skipped")
            continue
        size = int(c["EMMC_BYTES"])
        if b not in SMALLEST:
            err.append(f"{b}: EMMC_BYTES set but no smallest eMMC size in SMALLEST ({__file__})")
        elif size > SMALLEST[b]:
            err.append(f"{b}: EMMC_BYTES={size} is larger than its smallest eMMC, {SMALLEST[b]} bytes")
        else:
            print(f"{b}: EMMC_BYTES={size} fits {SMALLEST[b]}")
        if size % SECTOR:
            err.append(f"{b}: EMMC_BYTES={size} is not a whole number of sectors")
    return err


def main(argv):
    if argv[:1] == ["conf"] and len(argv) == 1:
        err = check_conf()
    elif argv[:1] == ["built"] and len(argv) == 2:
        c = read_conf(argv[1])
        if not c.get("EMMC_BYTES"):
            print(f"{argv[1]}: no EMMC_BYTES, no eMMC image, nothing to check")
            return 0
        p = c["PLATFORM_NAME"]
        err = check_conf() + check_image(argv[1], os.path.join(ROOT, "out", p, f"{p}-emmc.img"))
    elif argv[:1] == ["image"] and len(argv) == 3:
        err = check_image(argv[1], argv[2])
    else:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    for e in err:
        print("ERROR: " + e, file=sys.stderr)
    return 1 if err else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
