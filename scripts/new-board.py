#!/usr/bin/env python3
"""
Start the firmware for an RK3576 board that is not supported yet.

    scripts/new-board.py "NanoPi M5" --vendor FriendlyElec --medium spi --dts rk3576-nanopi-m5
    scripts/new-board.py --check nanopim5

The first makes the board's files.  Everything of the board's circuit is off or
marked "NEW-BOARD[step]: what to look up"; the second lists the marks that are
left, with file and line, and the pins its device tree names.  Delete a mark
when the value under it is right.  docs/porting.md goes through the steps.

Existing boards are never changed.  To start again, delete the files it listed.
"""
# SPDX-License-Identifier: BSD-2-Clause-Patent

import argparse
import glob
import os
import re
import sys
import uuid

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TEMPLATES = "scripts/new-board"
DTS = "devicetree/mainline"
LINUX_DTS = f"{DTS}/upstream/src/arm64/rockchip"     # scripts/fetch-linux-dt.sh

# The board whose start-up code (SPL and memory) fits the boot medium
CLOSEST = {"emmc": "tspi3m", "sd": "tspi3m", "spi": "rock4d"}

# Functions of RockchipPlatformLib.c that are the chip's, taken from the board
# whose copy has the fewest lines of its own; and the board's pin each needs.
SOC_FROM = "Platform/LCKFB/TaishanPi3M"
SOC_CODE = {"SdmmcIoMux": "mSdPower", "SdhciEmmcIoMux": None, "NorFspiIomux": None,
            "NorFspiEnableClock": None, "Usb2PhyResume": None, "HdmiTxIomux": "mHdmiPower"}

STEPS = ["serial", "storage", "display", "usb", "ethernet", "linux", "windows", "extras", "power"]
MARK = re.compile(r"NEW-BOARD\[(\w+)\]:\s*(.*?)\s*(?:\*/)?$")


def path(name):
    return os.path.join(ROOT, name)


def read(name):
    with open(path(name), encoding="utf-8", newline="") as f:
        return f.read().replace("\r\n", "\n")


def read_conf(board):
    return dict(re.findall(r'^(\w+)="?([^"\n]*)"?$', read(f"boards/{board}.conf"), re.M))


def boards():
    return sorted(os.path.basename(p)[:-5] for p in glob.glob(path("boards/*.conf")))


# ---------------------------------------------------------------- making one

def soc_code():
    """The chip's functions, without the pins of the board they come from."""
    source = read(f"{SOC_FROM}/Library/RockchipPlatformLib/RockchipPlatformLib.c")
    out = []
    for name, pin in SOC_CODE.items():
        m = re.search(rf"^VOID\nEFIAPI\n{name} \(\n.*?^}}\n", source, re.M | re.S)
        if not m:
            sys.exit(f"{SOC_FROM} has no {name}() any more: update SOC_CODE in scripts/new-board.py")
        head, body = m[0].split("\n{\n", 1)
        body = re.sub(r"^ *GpioPin(?:Write|SetDirection) \(.*?\);\n", "", body, flags=re.M | re.S)
        body = re.sub(r'^ *DEBUG \(\((?:(?!\n\n).)*?GPIO\d(?:.)*?\)\);\n', "", body, flags=re.M)
        body = re.sub(r"\n */\*\n(?: *\*(?!/).*\n)* *\*/(?=\n)", "", body)
        body = body.replace("TSPI-3M ", "")
        if pin:
            body = f"  BoardPinSet (&{pin}, TRUE);\n" + body
        out.append(head + "\n{\n" + body)
    return "\n" + "\n".join(out)


def acpi_inf(source_dir, name):
    """The list of ACPI tables of a board, without the tables of its circuit."""
    lines, copyright = [], ""
    for line in read(f"{source_dir}/AcpiTables/AcpiTables.inf").split("\n"):
        own = re.match(r"\s+(\w+\.(?:asl|aslc|h))\s*$", line)
        if line.startswith("#  Copyright"):
            copyright += line + "\n"
        if line.startswith("#") or line.lstrip().startswith("#") or (own and own[1] != "Dsdt.asl"):
            continue
        lines.append(line)
    head = (f"## @file\n#  ACPI tables for the {name} (RK3576)\n#  Made by scripts/new-board.py."
            "  FILE_GUID is the same for every board:\n#  RK3576AcpiPlatformDxe looks for it.\n#\n"
            + copyright + "#\n#  SPDX-License-Identifier: BSD-2-Clause-Patent\n##\n")
    return head + re.sub(r"\n{3,}", "\n\n", "\n".join(lines))


def guid_c(guid):
    f = guid.split("-")
    rest = ", ".join(f"0x{(f[3] + f[4])[i:i + 2]}" for i in range(0, 16, 2))
    return f"{{ 0x{f[0]}, 0x{f[1]}, 0x{f[2]}, {{ {rest} }} }}"


def create(a):
    words = re.findall(r"[A-Za-z0-9]+", a.name)
    plat = "".join(w[0].upper() + w[1:] for w in words)
    board = a.id or plat.lower()
    vendor = "".join(re.findall(r"[A-Za-z0-9]+", a.vendor))
    if not plat or not vendor or not re.fullmatch(r"[a-z0-9]+", board):
        sys.exit("the names need letters or digits a to z; --id only small letters and digits")
    if re.search(r'["\\|$*]', a.name + a.vendor):
        sys.exit('leave out " \\ | $ and * in the names')
    source = a.source or CLOSEST[a.medium]
    if source not in boards():
        sys.exit(f"--from: one of {', '.join(boards())}")
    conf = read_conf(source)
    if (conf.get("BOOT_MEDIUM") == "spi") != (a.medium == "spi"):
        sys.exit(f"{source} does not start from {a.medium}: leave --from out, or use {CLOSEST[a.medium]}")

    # The device tree: a file, a name in the kernel, or the one without board data
    dt, dts_text = f"rk3576-{board}", None
    if a.dts:
        dt = os.path.basename(a.dts).removesuffix(".dts")
        if os.path.isfile(a.dts):
            with open(a.dts, encoding="utf-8") as f:
                dts_text = f.read()
        elif os.path.isdir(path(LINUX_DTS)) and not os.path.isfile(path(f"{LINUX_DTS}/{dt}.dts")):
            near = [os.path.basename(p)[:-4] for p in sorted(glob.glob(path(f"{LINUX_DTS}/rk3576-*.dts")))]
            sys.exit(f"no file {a.dts}, and the kernel has no {dt}.dts. It has:\n  " + "\n  ".join(near))

    here = f"Platform/{vendor}/{plat}"
    logo = f"Platform/{vendor}/Drivers/LogoDxe/LogoDxe.inf"
    guids = {k: str(uuid.uuid4()) for k in ("PLATFORM", "LIB", "DTB")}
    spi, emmc = a.medium == "spi", a.medium == "emmc"
    words = {
        "NAME": a.name, "VENDORNAME": a.vendor, "PLAT": plat, "VENDOR": vendor, "ID": board, "DT": dt,
        "SOURCE": source, "SOC_FROM": SOC_FROM,
        "LOGO": logo if os.path.exists(path(logo)) else "MdeModulePkg/Logo/LogoDxe.inf",
        "GUID_PLATFORM": guids["PLATFORM"], "GUID_LIB": guids["LIB"],
        "GUID_DTB": guids["DTB"], "GUID_DTB_C": guid_c(guids["DTB"]),
        "EMMC": "TRUE" if emmc else "FALSE", "EMMC_DTS": "okay" if emmc else "disabled",
        "EMMC_ASL": '    include ("Emmc.asl")' if emmc else "    // Emmc.asl: with RK_EMMC_ENABLE",
        "NV_SPI": "TRUE" if spi else "FALSE", "NV_OFFSET": "0xFC0000" if spi else "0x1600000",
        "FIT_ADDRESS": "" if spi else "  gRockchipTokenSpaceGuid.PcdFitImageFlashAddress|0x800000\n",
        "BOOT_MEDIUM": "spi" if spi else "sdcard",
        "IDBLOCK": conf.get("IDBLOCK_OVERRIDE", "binaries/idblock_mainline.bin"),
        "EMMC_BYTES": "" if not emmc else
            "\n# NEW-BOARD[storage]: smallest eMMC the board is sold with, in bytes, a little less than the label says\n"
            "# 7 GiB fits every eMMC from 8 GB; a bigger one keeps free space at the end.\n"
            "EMMC_BYTES=7516192768",
    }

    def fill(template):
        text = re.sub(r"@([A-Z_]+)@", lambda m: words[m[1]], read(f"{TEMPLATES}/{template}"))
        return text.rstrip("\n") + "\n"

    files = {
        f"boards/{board}.conf": fill("board.conf"),
        f"{here}/{plat}.dsc": fill("Board.dsc"),
        f"{here}/{plat}.Modules.fdf.inc": fill("Board.Modules.fdf.inc"),
        f"{here}/AcpiTables/AcpiTables.inf": acpi_inf(os.path.dirname(conf["DSC_FILE"]), f"{a.vendor} {a.name}"),
        f"{here}/AcpiTables/Dsdt.asl": fill("Dsdt.asl"),
        f"{here}/DeviceTree/Mainline.inf": fill("Mainline.inf"),
        f"{here}/Library/RockchipPlatformLib/RockchipPlatformLib.inf": fill("RockchipPlatformLib.inf"),
        f"{here}/Library/RockchipPlatformLib/RockchipPlatformLib.c": fill("RockchipPlatformLib.c") + soc_code(),
        f"{DTS}/{dt}-uefi.dts": fill("uefi.dts"),
    }
    if not a.dts:
        files[f"{DTS}/{dt}.dts"] = fill("minimal.dts")
    elif dts_text is not None:
        files[f"{DTS}/{dt}.dts"] = dts_text

    taken = [f for f in list(files) + [here] if os.path.exists(path(f))]
    if taken:
        sys.exit("already there, nothing changed: " + ", ".join(taken))
    for name, text in files.items():
        os.makedirs(os.path.dirname(path(name)), exist_ok=True)
        with open(path(name), "x", encoding="utf-8") as f:
            f.write(text)
    print(f"{a.vendor} {a.name}: {len(files)} files, start-up code of {source}")
    print("\n".join("  " + f for f in files))
    print(f"\nIt builds as it is and starts to the serial console:\n"
          f"  scripts/build.sh {board} && scripts/package.sh {board}\n"
          f"What is left to look up:\n  scripts/new-board.py --check {board}")


# -------------------------------------------------------------- checking one

def dts_files(name):
    """A board's device tree and what it includes, except the chip's own files."""
    todo, seen = [name], []
    while todo:
        name = todo.pop(0)
        found = next((d for d in (DTS, LINUX_DTS) if os.path.isfile(path(f"{d}/{name}"))), None)
        if found and f"{found}/{name}" not in seen:
            seen.append(f"{found}/{name}")
            todo += [i for i in re.findall(r'^#include "([^"]+)"', read(seen[-1]), re.M)
                     if i not in ("rk3576.dtsi", "rk3576-pinctrl.dtsi")]
    return seen


def dts_pins(name):
    """(place, node, property, pin as in RockchipPlatformLib.c) for each GPIO."""
    out = []
    for file in dts_files(name):
        nodes = []
        for number, line in enumerate(read(file).split("\n"), 1):
            if m := re.match(r"\s*([^=;]*?)\s*\{\s*$", line):
                nodes.append([m[1], []])
            pin = re.search(r"([\w,-]*gpios?) = <&gpio(\d) RK_(P\w\d) (\w+)", line)
            if pin and nodes:
                nodes[-1][1].append([number, pin[1], pin[2], pin[3], pin[4]])
            if nodes and "enable-active-high" in line:
                nodes[-1].append("high")
            if nodes and "regulator-fixed" in line:
                nodes[-1].append("fixed")
            if re.match(r"\s*\};", line) and nodes:
                node, pins, *flags = nodes.pop()
                for number_, prop, bank, gpio, level in pins:
                    # a fixed regulator goes by enable-active-high, not by the flag
                    low = "high" not in flags if "fixed" in flags else level.endswith("LOW")
                    out.append((f"{file}:{number_}", node.split(":")[0], prop,
                                f"{{ {bank}, GPIO_PIN_{gpio}, ACTIVE_{'LOW' if low else 'HIGH'} }}"))
    return out


def marks(board):
    conf = read_conf(board)
    here = os.path.dirname(conf["DSC_FILE"])
    files = [f"boards/{board}.conf"] + sorted(
        os.path.relpath(p, ROOT) for p in glob.glob(path(here) + "/**/*.*", recursive=True) if os.path.isfile(p)
    ) + [f for f in dts_files(conf["DEVICE_TREE_NAME"] + "-uefi.dts") if f.startswith(DTS + "/rk")]
    found = []
    for file in files:
        for number, line in enumerate(read(file).split("\n"), 1):
            if m := MARK.search(line):
                found.append((STEPS.index(m[1]), f"{file}:{number}", m[2]))
    return sorted(found, key=lambda x: x[0]), conf


def check(board):
    if board not in boards():
        sys.exit(f"no boards/{board}.conf")
    found, conf = marks(board)
    for i, step in enumerate(STEPS):
        for _, place, text in (f for f in found if f[0] == i):
            print(f"[{step}] {place}\n    {text}")
    print(f"\n{len(found)} open. Look each one up, set it, then delete its NEW-BOARD line." if found
          else "nothing open")
    pins = dts_pins(conf["DEVICE_TREE_NAME"] + ".dts")
    if pins:
        print(f"\nPins in {conf['DEVICE_TREE_NAME']}.dts, to compare with the schematic:")
        for place, node, prop, pin in pins:
            print(f"  {pin:<34} {node} {prop}  ({place.rsplit('/', 1)[1]})")
    elif found:
        print("\nNo pins to show: no board device tree (--dts), or scripts/fetch-linux-dt.sh has not run yet.")
    return 1 if found else 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("name", nargs="?", help='the board\'s name, "NanoPi M5"')
    p.add_argument("--vendor", help="who makes it")
    p.add_argument("--medium", choices=sorted(CLOSEST), help="where the firmware goes: eMMC, SD card or SPI NOR")
    p.add_argument("--dts", help="its device tree: a name in the Linux kernel (rk3576-nanopi-m5) or a file")
    p.add_argument("--from", dest="source", metavar="BOARD", help=f"take the start-up code of this board (default: {CLOSEST})")
    p.add_argument("--id", help="short name for the scripts (default: the name in small letters)")
    p.add_argument("--check", metavar="ID", help="list what is still open; exit code 1 if anything is")
    a = p.parse_args()
    if a.check:
        return check(a.check)
    if not (a.name and a.vendor and a.medium):
        p.error("a new board needs a name, --vendor and --medium")
    create(a)
    return 0


if __name__ == "__main__":
    sys.exit(main())
