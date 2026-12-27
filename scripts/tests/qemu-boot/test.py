#!/usr/bin/env python3
"""
The firmware's board independent parts, booted in QEMU (Platform/QemuTest).

Run through run.sh, which finds qemuboot.py.  The settings a test does not
name are the TaishanPi 3M's: a 800x1280 DSI panel turned by 270, which is
plugged in or not, and an HDMI port.

SPDX-License-Identifier: BSD-2-Clause-Patent
"""
import os
import random
import re
import struct
import sys
import uuid
import zlib

import qemuboot
from qemuboot import (BASIC, DOWN, ENTER, ESC, F1, F2, F10, LINUX, NV_BS, UP, Disk, Partition, add_case, bcd, case, choose,
                      edid, file_node, hd_node, load_option, to_setup, END)

FORMSET = uuid.UUID("8b4f2e3d-ac5e-4f9b-c2d6-3e7e9f1b4d8c")          # gRK3576DxeFormSetGuid
BOOT_VARS = uuid.UUID("6b57d6bf-5d25-4798-863a-86b9d464a5ba")        # gPlatformWindowsBootVarGuid
BOOTMGFW = "\\EFI\\Microsoft\\Boot\\bootmgfw.efi"
FALLBACK = "\\EFI\\BOOT\\BOOTAA64.EFI"
USB_PORT = 1
PICKER = "Choose the system to start"
PICKER_ZH = "\u9009\u62e9\u8981\u542f\u52a8\u7684\u7cfb\u7edf"
SHOWN = r"PlatformPickOs: %d systems, default (-?\d+)"
DRAWN = "(Esc|for) Setup|(Esc |\u8fdb\u5165)\u8bbe\u7f6e"                                   # the last line of the list
PLACE = (r"PickerDrawLogo: (\d+)x(\d+) at (\d+),(\d+) on (\d+)x(\d+), text x(\d), (\d+) of (\d+) entries shown, "
         r"the first at (\d+),(\d+), (\d+) high\s")
LOGO = 512                                                          # Platform/LCKFB/Drivers/LogoDxe/Logo.bmp

# QemuBoardDxe.c: QEMU_BOARD_DISPLAY
HDMI_GONE, HDMI_EDID, HDMI_NO_EDID = 0, 1, 2


def prepare(m, hdmi=(1920, 1080), panel=(800, 1280, 270), attached=False, rotation=None, language=None,
            systems=(), disks=(), devices=(), variables=(), picker_timeout=8, asked=True,
            store=None, usb_disk=True):
    """
    hdmi      the monitor's size, or HDMI_GONE / HDMI_NO_EDID
    systems   that many Windows, or their names
    variables (name, data) or (name, data, vendor GUID[, attributes])
    store     changes the bytes of the whole variable store
    usb_disk  a port for USB disk mode; without one the firmware has none
    """
    if isinstance(hdmi, tuple):
        m.fw_cfg["opt/qemutest/edid"] = edid(*hdmi)
        hdmi = HDMI_EDID
    m.panel = panel
    m.fw_cfg["opt/qemutest/display"] = struct.pack("<IIIII", hdmi, int(attached), *panel)
    m.fw_cfg["opt/qemutest/flags"] = struct.pack("<I", USB_PORT if usb_disk else 0)
    m.devices += ["ramfb", *devices]
    if isinstance(systems, int):
        systems = ["Windows %d" % (i + 1) for i in range(systems)]
    m.windows = [windows(m, name) for name in systems]
    # Two disks, so that the names differ in the disk too.
    half = (len(m.windows) + 1) // 2
    if m.windows:
        m.disks.append(Disk("nvme", m.windows[:half]))
    if len(m.windows) > half:
        m.disks.append(Disk("usb", m.windows[half:]))
    m.disks += disks(m) if callable(disks) else disks
    m.vars.set("Timeout", struct.pack("<H", 2))
    m.vars.set("OsPickerTimeout", bytes([picker_timeout]), FORMSET)
    if asked:
        m.vars.set("CpuMaxFreqAsked", b"\1", FORMSET, NV_BS)
    if rotation is not None:
        m.vars.set("DisplayRotation", struct.pack("<H", rotation), FORMSET)
    if language is not None:
        m.vars.set("PlatformLang", language)
    for name, data, *guid in variables(m) if callable(variables) else variables:
        m.vars.set(name, data, *guid)
    m.vars.damage = store


def windows(m, name, more=()):
    files = {
        "EFI/Microsoft/Boot/bootmgfw.efi": m.options.loader,
        "EFI/Microsoft/Boot/BCD": bcd(name),
        "EFI/BOOT/BOOTAA64.EFI": m.options.loader,
        "qemutest.txt": name.encode(),
    }
    files.update(more)
    return Partition(files)


def installer(m):
    return Partition({"sources/boot.wim": b"MSWIM\0\0\0", "EFI/BOOT/BOOTAA64.EFI": m.options.loader,
                      "qemutest.txt": b"installer"}, kind=BASIC)


def option(partition, path, name="test"):
    return load_option(name, hd_node(partition) + file_node(path) + END)


def started(m, volume):
    m.expect("TESTLOADER: volume " + volume + r"\b")
    m.expect("TESTLOADER: done")
    m.expect(r"came back: ", timeout=20)


def boot_settings(m):
    """From the front page."""
    choose(m, "Boot Settings", "The default system,")
    m.expect("Boot Style")


# ---- screens: the picker, the setup pages and an OS loader on each ----

def need(right, fault):
    if not right:
        raise qemuboot.Failed(fault)


def lit(m, x, y, w, h):
    """How much of a part of the screen, as the panel scans it, is not black."""
    width, height, data = m.pixels()
    need(x >= 0 and y >= 0 and x + w <= width and y + h <= height, "outside of %dx%d" % (width, height))
    points = [(i, j) for j in range(y, y + h, 2) for i in range(x, x + w, 2)]
    return sum(max(data[3 * (j * width + i):3 * (j * width + i) + 3]) > 32 for i, j in points) / len(points)


def logo_above_list(m, turned):
    """The logo of the TaishanPi boards, above the list."""
    # The \s of PLACE: a number is read only once the console has all of it.
    w, h, x, y = map(int, m.expect(PLACE).groups()[:4])
    m.quiet(0.3)
    if not turned:
        need(lit(m, x, y, w, h) > 0.2, "no logo above the list")


def logo(m, turned, small=False):
    """Above the list, and in its own place when the system starts."""
    m.start()
    logo_above_list(m, turned)
    m.screenshot("picker")
    m.send(ENTER)
    if small:
        return started(m, r"Windows \d")                              # the whole logo is higher than that
    if turned:
        x, y = map(int, m.expect(r"BgrtDrawNative: BGRT status 1, logo at (\d+),(\d+)\s").groups())
    width, height = map(int, m.expect(r"TESTLOADER: screen (\d+)x(\d+)\s").groups())
    share = lit(m, width // 2 - 200, height // 2 - 140, 400, 280)
    m._shot("loader")
    need(share > 0.2, "no logo for the OS loader")
    if turned:
        need(abs(2 * x + LOGO - width) <= 2 and abs(2 * y + LOGO - height) <= 2, "BGRT at %d,%d" % (x, y))
    m.expect("came back")


add_case(lambda m: logo(m, False, small=True), "logo-hdmi-640x480", systems=2, hdmi=(640, 480))
for shown, turned, setup in (
        ("hdmi", False, dict()),
        ("hdmi-800x600", False, dict(hdmi=(800, 600))),
        ("hdmi-r90", True, dict(rotation=90)),
        ("panel", True, dict(attached=True))):
    add_case(lambda m, turned=turned: logo(m, turned), "logo-" + shown, systems=2, **setup)


def tour(m, systems=2):
    m.start()
    m.expect(SHOWN % systems)
    m.screenshot("picker")
    m.send(DOWN)
    m.screenshot("picker-moved")
    m.send(ENTER)
    m.expect(r"TESTLOADER: screen (\d+)x(\d+)|TESTLOADER: no screen")
    m.screenshot("loader")
    m.expect("came back")
    to_setup(m)
    m.screenshot("setup")
    boot_settings(m)
    m.screenshot("boot-settings")
    m.send(ESC)
    m.quiet(1)


SCREENS = {
    # a monitor, as it is and turned in setup
    "hdmi-640x480": dict(hdmi=(640, 480)),
    "hdmi-640x480-r90": dict(hdmi=(640, 480), rotation=90),
    "hdmi-640x480-r270": dict(hdmi=(640, 480), rotation=270),
    "hdmi-800x480": dict(hdmi=(800, 480)),
    "hdmi-800x480-r90": dict(hdmi=(800, 480), rotation=90),
    "hdmi-800x600-r270": dict(hdmi=(800, 600), rotation=270),
    "hdmi-1024x600": dict(hdmi=(1024, 600)),
    "hdmi-1080p": dict(),
    "hdmi-1080p-r90": dict(rotation=90),
    "hdmi-2160p-r270": dict(hdmi=(3840, 2160), rotation=270),
    # 2026-12-23: seen, then gone, with the 3M's panel not plugged in
    "hdmi-gone": dict(hdmi=HDMI_GONE),
    "hdmi-gone-r90": dict(hdmi=HDMI_GONE, rotation=90),
    "hdmi-no-edid": dict(hdmi=HDMI_NO_EDID),
    # panels
    "panel-800x1280-r270": dict(attached=True),
    "panel-800x1280-r0": dict(attached=True, panel=(800, 1280, 0)),
    "panel-1280x800": dict(attached=True, panel=(1280, 800, 0)),
    "panel-480x800-r270": dict(attached=True, panel=(480, 800, 270)),
    "panel-480x800-r0": dict(attached=True, panel=(480, 800, 0)),
    "panel-hdmi-gone": dict(attached=True, hdmi=HDMI_GONE),
    # no screen at all: "Force Output" off
    "none": dict(hdmi=HDMI_GONE, variables=[("DisplayForceOutput", b"\0", FORMSET)]),
}
for screen, setup in SCREENS.items():
    add_case(tour, "screen-" + screen, systems=2, **setup)


@case("screen-off-for-loader", attached=True, systems=2, picker_timeout=4)
def off_for_loader(m):
    """An OS loader gets the panel's own scan, setup the turned picture."""
    m.start()
    m.expect("TESTLOADER: screen 800x1280 format 1")
    m.expect("rotation back on")
    m.wait_seen(r"FB installed: 1280x800")


# ---- the list of systems ----

@case("systems-0")
def systems_0(m):
    m.start()
    m.expect(r"PlatformPickOs: not shown \(0 systems\)")
    m.expect(qemuboot.FRONT_PAGE, timeout=80)       # nothing to start: setup, after a restart
    m.screenshot("setup")


@case("systems-1", systems=1)
def systems_1(m):
    m.start()
    m.expect(r"PlatformPickOs: not shown \(1 systems\)")
    m.expect("TESTLOADER: volume Windows 1")
    m.expect("TESTLOADER: done")


@case("systems-2-default", systems=2, picker_timeout=3)
def systems_2_default(m):
    """No key: the default starts by itself."""
    m.start()
    m.expect(PICKER)
    m.expect(r"Windows \d \(\w+\) starts in 1 s")
    m.expect(r'starting Boot[0-9A-F]+ "(Windows \d) \(\w+\)" \(the default\)')
    m.expect("TESTLOADER: done")


@case("systems-2-pick", systems=2)
def systems_2_pick(m):
    m.start()
    m.expect(PICKER)
    name = m.expect(r"2\. (Windows \d) \((NVMe|USB)\)").group(1)
    m.send("2")
    started(m, name)


@case("systems-2-wrap", systems=2, usb_disk=False)
def systems_2_wrap(m):
    """Up from the first entry is the last one: Setup, without USB disk mode."""
    m.start()
    m.expect(SHOWN % 2)
    m.expect(DRAWN, refuse="this board's disks")
    m.send(UP, UP, DOWN, DOWN, UP, ENTER)
    m.expect(qemuboot.FRONT_PAGE)


def debian(m):
    m.debian = Partition({"EFI/debian/shimaa64.efi": m.options.loader, "qemutest.txt": b"debian"})
    return [Disk("virtio", [m.debian])]


OTHER_FIRST = dict(systems=2, disks=debian, variables=lambda m: [
    ("Boot0007", option(m.debian, "\\EFI\\debian\\shimaa64.efi", "debian")), ("BootOrder", b"\7\0"),
    ("DefaultBootOs", b"\xff", FORMSET),
    ("WindowsBootPartitions", b"".join(p.guid.bytes_le + struct.pack("<IB3x", p.number, 2) for p in m.windows),
     BOOT_VARS, NV_BS)])


@case("other-default", picker_timeout=3, **OTHER_FIRST)
def other_default(m):
    """The boot order starts something that is no listed system: it is an entry, and the default."""
    m.start()
    m.expect(SHOWN % 2)
    m.expect("debian starts in 3 s")
    m.expect(r"> 3\. debian  default")
    m.screenshot("picker")
    m.expect("PlatformPickOs: left to the boot manager")
    m.expect("TESTLOADER: volume debian")


# ---- "Windows graphics driver" ----

GPU_HIDDEN = "the GPU is hidden from Windows this start: 1"


NO_GPU = "Start Windows once without the graphics driver"


@case("gpu-off-once-one", systems=1, disks=lambda m: [emmc(armbian(bootable=True))])
def gpu_off_once_one(m):
    """One Windows: its entry starts it, as before."""
    m.start()
    m.expect(r"3\. Windows 1  no graphics driver, once")
    m.expect(r"4\. Setup  >>")
    m.expect(DRAWN)
    need("once  >>" not in m.text, "an arrow on an entry that starts at once")
    m.send("3")
    m.expect(GPU_HIDDEN, refuse=NO_GPU)
    started(m, "Windows 1")


@case("gpu-off-back", systems=3)
def gpu_off_back(m):
    """Back to the list, which has no countdown any more, and Esc in the second one is Setup."""
    m.start()
    m.expect(DRAWN)
    m.send("4")
    m.expect(NO_GPU)
    m.expect(r"4\. << Back to the list")
    m.send(UP, ENTER)
    m.expect(PICKER)
    m.expect(r"> 4\. Windows  no graphics driver, once  >>")
    m.quiet(9)
    m.refuse("PlatformPickOs: starting")
    m.send(ENTER)
    m.expect(NO_GPU)
    m.send(ESC)
    m.expect(qemuboot.FRONT_PAGE)


def arrow(m, place, index, gap, there=True):
    """
    Is there something in the last cell of a row, on a screen that is not
    turned?  The box is in the middle, its text 12 pixels of the font inside.
    """
    width = int(place.group(5))
    scale, x, y, high = (int(place.group(i)) for i in (7, 10, 11, 12))
    right = width - x - 12 * scale
    top = y + index * high + gap * 19 * scale // 2
    need((lit(m, right - 8 * scale, top + 2, 8 * scale, high - 4) > 0.02) == there,
         "row %d has %s arrow" % (index + 1, "no" if there else "an"))


@case("gpu-off-touch", attached=True, systems=2, panel=(800, 1280, 0), language=b"zh-Hans\0", picker_timeout=30)
def gpu_off_touch(m):
    """Both lists on the panel, with a finger, in Chinese."""
    m.start()
    place = m.expect(PLACE)
    m.expect(DRAWN)
    m.screenshot("picker")
    arrow(m, place, 1, 0, there=False)
    for index in (2, 3, 4):
        arrow(m, place, index, 1)
    m.send("3")
    place = m.expect(PLACE)
    m.expect("<< \u8fd4\u56de\u5217\u8868")
    m.expect(DRAWN)
    m.screenshot("which")
    m.touch(*row(m, place, 1))
    m.expect(GPU_HIDDEN)
    m.expect("TESTLOADER: done")


@case("gpu-off-once", systems=2)
def gpu_off_once(m):
    """With two Windows the entry asks which; it is for this once."""
    m.start()
    m.expect(r"1\. (Windows \d) \((?:NVMe|USB)\)")
    name = m.expect(r"2\. (Windows \d) \((?:NVMe|USB)\)").group(1)
    m.expect(r"3\. Windows  no graphics driver, once  >>")
    m.expect(DRAWN)
    m.screenshot("picker")
    m.send("3")
    m.expect(NO_GPU)
    m.expect(r"2\. " + name)
    m.expect(r"3\. << Back to the list")
    m.expect(DRAWN)
    m.screenshot("which")
    m.send(DOWN, ENTER)
    m.expect(GPU_HIDDEN)
    started(m, name)
    m.qmp("system_reset")
    m.expect(PICKER, timeout=60)
    m.send("1")
    m.expect("TESTLOADER: done", refuse=GPU_HIDDEN)


@case("gpu-off-once-chinese", systems=2, language=b"zh-Hans\0")
def gpu_off_once_chinese(m):
    m.start()
    m.expect("\u4e0d\u4f7f\u7528\u663e\u5361\u9a71\u52a8")
    m.screenshot("picker")


@case("gpu-off-in-setup", systems=2, variables=[("AcpiGpu", b"\0", FORMSET)])
def gpu_off_in_setup(m):
    """Off already: no entry for it, and the actions follow the systems."""
    m.start()
    m.expect(SHOWN % 2)
    m.expect(r"3\. Setup  >>", refuse="no graphics driver")


def nine(m):
    return [Disk("sd", [installer(m)])]


@case("systems-9", systems=8, disks=nine)
def systems_9(m):
    m.start()
    m.expect(SHOWN % 9)
    m.expect(r"9\. Windows installer \(SD\)")
    m.screenshot("picker")
    m.send(DOWN, DOWN, DOWN, UP, "9")
    started(m, "installer")


@case("systems-9-640x480", systems=8, disks=nine, hdmi=(640, 480), language=b"zh-Hans\0")
def systems_9_small(m):
    m.start()
    m.expect(SHOWN % 9)
    m.screenshot("picker")
    m.send(UP, UP, UP, UP, ENTER)
    started(m, "installer")


@case("systems-11", systems=10, disks=nine)
def systems_11(m):
    """More than the firmware lists."""
    m.start()
    m.expect(r"PlatformPickOs: \d+ systems")
    m.screenshot("picker")
    m.send("1")
    m.expect("TESTLOADER: done")


# ---- how the list looks: the screenshots are for a person to look at ----

def look(m, language):
    """On the screen, over nothing else, and only the countdown is drawn again."""
    m.start()
    m.expect("texts in")
    place = [int(v) for v in m.expect(PLACE).groups()]
    m.expect(DRAWN)
    m.quiet(0.4)
    turned = place[4] == m.panel[1]                                  # the panel scans a line of text as a column
    m.screenshot("counting")
    width, _, before = m.pixels()
    m.expect("starts in 1[0-9] s|\u79d2\u540e\u542f\u52a8")
    m.quiet(1.2)
    after = m.pixels()[2]
    changed = {i // 3 % width if turned else i // 3 // width for i in range(0, len(before), 3) if before[i] != after[i]}
    need(changed and max(changed) - min(changed) < 19 * place[6], "drew more than the countdown: rows %s" % sorted(changed))
    m.send(DOWN)
    m.screenshot("stopped")
    m.send(UP, UP)
    m.screenshot("last")


for shown, setup in (
        ("640x480", dict(hdmi=(640, 480))),
        ("800x600", dict(hdmi=(800, 600))),
        ("1920x1080", dict()),
        ("2560x1440", dict(hdmi=(2560, 1440))),
        ("3840x2160", dict(hdmi=(3840, 2160))),
        ("800x480", dict(hdmi=(800, 480))),
        ("1280x800", dict(attached=True)),                          # the panel, turned
        ("800x1280", dict(attached=True, panel=(800, 1280, 0)))):
    for language, code in (("en", None), ("zh", b"zh-Hans\0")):
        for count in (2, 9):
            add_case(lambda m, language=language: look(m, language), "look-%s-%s-%d" % (shown, language, count),
                     systems=min(count, 8), disks=nine if count == 9 else (), language=code, picker_timeout=20, **setup)


# ---- what keeps the list away ----

@case("installer-card", systems=1, disks=nine)
def installer_card(m):
    """A card left in is one more entry, and not the default."""
    m.start()
    m.expect(SHOWN % 2)
    m.expect(r"2\. Windows installer \(SD\)")
    m.expect(r"starting Boot.*\(the default\)", timeout=30)
    m.expect("TESTLOADER: volume Windows 1")


def installer_first_disks(m):
    m.card = installer(m)
    return [Disk("sd", [m.card])]


@case("installer-first", systems=2, disks=installer_first_disks, variables=lambda m: [
    ("Boot0007", option(m.card, FALLBACK, "Installer")), ("BootOrder", b"\7\0"), ("DefaultBootOs", b"\xff", FORMSET),
    ("WindowsBootPartitions", b"".join(p.guid.bytes_le + struct.pack("<IB3x", p.number, 2) for p in m.windows),
     BOOT_VARS, NV_BS)])
def installer_first(m):
    m.start()
    m.expect(r"PlatformPickOs: not shown \(3 systems, the boot order starts an installer\)")
    m.quiet(1)
    m.screenshot("notice")
    m.expect("TESTLOADER: volume installer")


@case("setup-marker", disks=lambda m: [
    Disk("nvme", [windows(m, "Windows 1", {"EFI/Rockchip/os-setup-pending": b""}), windows(m, "Windows 2")])])
def setup_marker(m):
    m.start()
    m.expect(r"PlatformPickOs: not shown \(2 systems, Windows setup is not done\)")
    m.quiet(1)
    m.screenshot("notice")
    m.expect("TESTLOADER: done")


@case("boot-next", systems=3, variables=lambda m: [
    ("Boot0009", option(m.windows[2], BOOTMGFW, "Next")), ("BootOrder", b"\x09\0"), ("BootNext", b"\x09\0")])
def boot_next(m):
    m.start()
    m.expect(r"PlatformPickOs: not shown \(3 systems, BootNext set\)")
    m.expect("TESTLOADER: volume Windows 3")


@case("boot-next-gone", systems=2, variables=[("BootNext", b"\x44\0")])
def boot_next_gone(m):
    """BootNext names an option that is not there."""
    m.start()
    m.expect(r"not shown \(2 systems, BootNext set\)")
    m.expect("TESTLOADER: done")


@case("os-indications", systems=2, variables=[("OsIndications", struct.pack("<Q", 1))])
def os_indications(m):
    """Restart to firmware setup, from an OS."""
    m.start()
    m.expect(r"PlatformPickOs: not shown")
    m.expect(qemuboot.FRONT_PAGE)


# ---- systems that are not there (any more) ----

def gone(number=7):
    """A partition of no disk in this machine."""
    part = Partition({})
    part.number, part.start = number, 2048
    return part


def remembered(m, part):
    """The default is the Windows on part, and first in the boot order."""
    return [("Boot0009", option(part, BOOTMGFW, "Windows away")), ("BootOrder", b"\x09\0"),
            ("DefaultBootTarget", hd_node(part) + file_node(BOOTMGFW) + END, BOOT_VARS, NV_BS)]


@case("replaced", systems=1)
def replaced(m):
    """An installer wrote a new partition table over the disk: the old entry and the default go."""
    m.start()
    m.expect(r"BootEntryDeleteGone: the disk of 1 partition\(s\) remembered: Success")
    m.expect("TESTLOADER: volume Windows 1")
    m.expect("TESTLOADER: done")
    m.rewrite(0, Disk("nvme", [windows(m, "Windows 2")]))
    m.qmp("system_reset")
    m.expect(r'BootEntryDeleteGone: Boot[0-9A-F]+ "Windows 1" is deleted: its partition 1', timeout=40)
    m.expect(r"has no boot option and its partition is gone, forgotten: Success")
    m.expect(r"PlatformPickOs: not shown \(1 systems\)")
    m.expect("TESTLOADER: volume Windows 2")


@case("default-unplugged", systems=2, picker_timeout=3, variables=lambda m: remembered(m, gone()))
def default_unplugged(m):
    """Its entry stays, and the system that is there starts."""
    m.start()
    for _ in range(2):
        m.expect(r'BootEntryDeleteGone: Boot0009 "Windows away" stays', timeout=40)
        m.expect(r"the default is not here, Boot[0-9A-F]+ .* comes after it")
        m.expect(SHOWN % 2)
        m.expect("still not here")
        m.expect(r'starting Boot[0-9A-F]+ "Windows \d \(\w+\)" \(the default\)')
        m.expect("TESTLOADER: done")
        m.qmp("system_reset")


def slow_disk(m):
    m.slow = windows(m, "Windows slow")
    return [Disk("usb-later", [m.slow])]


@case("default-slow", systems=2, disks=slow_disk, variables=lambda m: remembered(m, m.slow))
def default_slow(m):
    """The default's drive appears while the list is shown."""
    m.start()
    m.expect(SHOWN % 2)
    m.expect(PICKER)
    m.plug(2)
    m.expect("the default's partition is here now", timeout=30)
    m.expect("TESTLOADER: volume Windows slow")


def broken_disk(m):
    return [Disk("virtio", [Partition({"EFI/Microsoft/Boot/bootmgfw.efi": b"not a loader" * 100,
                                       "EFI/Microsoft/Boot/BCD": bcd("Windows broken")})])]


@case("choice-dead", systems=2, disks=broken_disk)
def choice_dead(m):
    """One sentence, and the list again; what is chosen then starts."""
    m.start()
    m.expect(SHOWN % 3)
    number = m.expect(r"(\d)\. Windows broken").group(1)
    m.send(number)
    m.expect(r"Windows broken \(\w+\) did not start\.")
    m.expect("Press any key to go back to the list")
    m.screenshot("sentence")
    m.send(" ")
    m.expect(r"PlatformPickOs: 3 systems, default -?\d+, \d+ s, again")
    m.expect(PICKER)
    m.quiet(2)
    m.send(number)
    m.expect(r"did not start\.")
    m.send(" ")
    m.expect(PICKER)
    m.send("2" if number == "1" else "1")
    started(m, r"Windows \d")


@case("choice-dead-setup", systems=2, disks=broken_disk, language=b"zh-Hans\0")
def choice_dead_setup(m):
    """Esc in the list that came back opens setup."""
    m.start()
    m.expect(SHOWN % 3)
    m.send(m.expect(r"(\d)\. Windows broken").group(1))
    m.expect("\u6ca1\u6709\u542f\u52a8")
    m.screenshot("sentence")
    m.send(" ")
    m.expect(PICKER_ZH)
    m.send(ESC)
    m.expect(qemuboot.FRONT_PAGE)


@case("boot-manager-dead", systems=1, variables=lambda m: [
    ("Boot0009", option(gone(), BOOTMGFW, "Windows away")), ("BootOrder", b"\x09\0")])
def boot_manager_dead(m):
    """The same from the Boot Manager."""
    m.start()
    to_setup(m)
    choose(m, "Boot Manager", "This selection will take you to the Boot Manager")
    choose(m, "Windows away", r"HD\(7,")
    m.expect(r"Windows away cannot start: it is not on any connected drive\.")
    m.expect("Press any key to continue")
    m.screenshot("sentence")
    m.send(" ")
    m.expect("Boot Manager Menu")


# ---- Armbian (U-Boot): the U-Boot in the eMMC slot, and a system for it ----

SLOT = 0x10000
ARMBIAN = {"boot/boot.scr": b"boot script"}


def device_tree(nodes):
    """{name: a value, or the dict of a node}, as a flattened device tree."""
    names, tree = b"", b""

    def add(node):
        nonlocal names, tree
        for name, value in node.items():
            if isinstance(value, dict):
                tree += struct.pack(">I", 1) + (name + b"\0").ljust((len(name) + 4) & ~3, b"\0")
                add(value)
                tree += struct.pack(">I", 2)
            else:
                value = struct.pack(">I", value) if isinstance(value, int) else value + b"\0"
                tree += struct.pack(">III", 3, len(value), len(names)) + value.ljust((len(value) + 3) & ~3, b"\0")
                names += name + b"\0"

    add({b"": nodes})
    tree += struct.pack(">I", 9)
    head = 40 + 16
    return struct.pack(">10I", 0xD00DFEED, head + len(tree) + len(names), head, head + len(tree), 40, 17, 16, 0,
                       len(names), len(tree)) + b"\0" * 16 + tree + names


def uboot_fit(mmc=()):
    """
    A FIT with an arm64 U-Boot for the RK3576 in it.  mmc: what that U-Boot
    calls mmc0, mmc1 ("sd", "emmc"), in its device tree.
    """
    where = {"sd": b"/soc/mmc@2a310000", "emmc": b"/soc/mmc@2a330000"}
    own = device_tree({b"aliases": {b"mmc%d" % i: where[name] for i, name in enumerate(mmc)}})
    fit = device_tree({
        b"images": {
            b"uboot": {b"os": b"u-boot", b"arch": b"arm64", b"load": 0x40800000, b"data-size": 4096, b"data-offset": 0},
            b"fdt-1": {b"type": b"flat_dt", b"compression": b"none", b"data-size": len(own), b"data-offset": 4096}},
        b"configurations": {b"default": b"config-1", b"config-1": {b"fdt": b"fdt-1"}}})
    return fit.ljust((len(fit) + 3) & ~3, b"\0") + b"\0" * 4096 + own


def emmc(*partitions, mmc=None):
    """
    The eMMC, with an SPL that takes requests and a U-Boot in the slot.  mmc,
    as for uboot_fit: the SPL also takes a command for U-Boot.
    """
    tags = b"ArmbianOnce/1" + (b"\0ArmbianCommand/1" if mmc else b"")
    return Disk("mmio", partitions, areas={100: tags, SLOT: uboot_fit(mmc or ("emmc", "sd"))})


def request(m, index=0):
    """The command for U-Boot in the request on disks[index]."""
    with open(os.path.join(m._scratch, "disk%d" % index), "rb") as f:
        f.seek(0x3FFF * 512)
        sector = f.read(512)
    need(sector[:8] == b"ARMBONCE" and zlib.crc32(sector[:508]) == struct.unpack("<I", sector[508:])[0], "no request")
    return sector[24:508].split(b"\0")[0].decode()


ARMBIAN_DEFAULT = [("DefaultBootOs", b"\5", FORMSET)]


@case("armbian-gone", disks=lambda m: [emmc(windows(m, "Windows 11"))], variables=ARMBIAN_DEFAULT)
def armbian_gone(m):
    """2026-12-24: Windows was written over Armbian, the U-Boot and the default stayed."""
    m.start()
    m.expect(r"PlatformSyncArmbianOnceOption: not listed \(No Media\), U-Boot on the eMMC slot, and no system for it")
    m.expect(r"PlatformPickOs: not shown \(1 systems\)")
    m.expect("TESTLOADER: volume Windows 11")


@case("armbian-there", variables=ARMBIAN_DEFAULT, picker_timeout=3,
      disks=lambda m: [emmc(windows(m, "Windows 11"), Partition(ARMBIAN, kind=LINUX))])
def armbian_there(m):
    m.start()
    m.expect(r"PlatformSyncArmbianOnceOption: listed \(Success\), U-Boot on the eMMC slot, the default")
    m.expect(r"PlatformPickOs: 2 systems, default 0")
    m.expect(r"1\. Linux \(eMMC\)")                      # nothing says Armbian
    m.expect("Request written")
    m.expect(SHOWN % 2, timeout=40)                     # no SPL here takes the request


@case("armbian-other-disk", variables=ARMBIAN_DEFAULT,
      disks=lambda m: [emmc(windows(m, "Windows 11")), Disk("nvme", [Partition({"boot.scr": b"x"}, kind=LINUX)])])
def armbian_other_disk(m):
    m.start()
    m.expect(r"listed \(Success\), U-Boot on the eMMC slot, the default")


@case("armbian-unreadable", variables=ARMBIAN_DEFAULT, disks=lambda m: [
    emmc(windows(m, "Windows 11"), Partition(b"\0" * 1080 + b"\x53\xef", kind=LINUX))])
def armbian_unreadable(m):
    """A Linux file system the firmware cannot open may be an Armbian."""
    m.start()
    m.expect("a Linux file system that cannot be read here")
    m.expect(r"listed \(Success\), U-Boot on the eMMC slot, the default")


@case("armbian-slow", variables=ARMBIAN_DEFAULT, disks=lambda m: [
    emmc(windows(m, "Windows 11")), Disk("usb-later", [Partition(ARMBIAN, kind=LINUX)])])
def armbian_slow(m):
    m.start()
    m.expect("no system for U-Boot, waiting for a slow disk")
    m.plug(1)
    m.expect(r"listed \(Success\), U-Boot on the eMMC slot, the default")


@case("armbian-only", disks=lambda m: [emmc(Partition(ARMBIAN, kind=LINUX))])
def armbian_only(m):
    """The only system there is starts, after everything else was tried."""
    m.start()
    m.expect(r"made active \(the only system\)")
    m.expect(r"PlatformPickOs: not shown \(1 systems\)")
    m.expect("Request written", timeout=80)


@case("armbian-windows-away", disks=lambda m: [emmc(Partition(ARMBIAN, kind=LINUX))],
      variables=lambda m: remembered(m, gone()))
def armbian_windows_away(m):
    """The default is a Windows whose drive did not come up: Armbian does not start by itself."""
    m.start()
    m.expect("the default is not here, and no other Windows is")
    m.expect(r"PlatformSyncArmbianOnceOption: listed \(Success\)", refuse="the only system")


def armbian(kind=LINUX, **more):
    return Partition({**ARMBIAN, "boot/armbianEnv.txt": b"verbosity=1"}, kind=kind, **more)


def on(bus, *partitions):
    return Disk(bus, partitions or [armbian()])


# name: what the list says, the disks beside an eMMC with Windows, or that eMMC
WHERE = {
    "nvme": (r"Armbian \(NVMe\)", lambda m: [on("nvme")]),
    "usb": (r"Armbian \(USB\)", lambda m: [on("usb")]),
    "sd-nvme": (r"Armbian \(SD card\)", lambda m: [on("nvme"), on("sd")]),
    "other-linux": (r"Linux \(NVMe\)", lambda m: [on("nvme", Partition({
        "extlinux/extlinux.conf": b"label debian"}, kind=LINUX))]),
    "label": (r"Armbian \(NVMe\)", lambda m: [on("nvme", Partition(
        b"\0" * 1080 + b"\x53\xef" + b"\0" * 62 + b"armbi_root", kind=LINUX))]),
    # a Linux that cannot be read comes before the Armbian: not told, no guess
    "unsure": (r"Armbian \(U-Boot\)", lambda m: [on("usb"), on("nvme", Partition(
        b"\0" * 1080 + b"\x53\xef", kind=LINUX))]),
    "emmc": (r"Armbian \(eMMC\)", None),
    "emmc-nvme": (r"Armbian \(eMMC\)", lambda m: [on("nvme")]),
}


def where(m, name):
    m.start()
    m.expect(SHOWN % 2)
    m.expect(r"\d\. " + name)
    m.screenshot("list")


for place, (name, more) in WHERE.items():
    def disks_of(m, place=place, more=more):
        here = [armbian(bootable=True)] if place.startswith("emmc") else []
        return [emmc(windows(m, "Windows 11"), *here)] + (more(m) if more else [])

    add_case(lambda m, name=name: where(m, name), "armbian-where-" + place, disks=disks_of)


@case("armbian-where-chinese", language=b"zh-Hans\0",
      disks=lambda m: [emmc(windows(m, "Windows 11")), on("sd")])
def armbian_where_chinese(m):
    where(m, "Armbian \\(SD \u5361\\)")


@case("armbian-where-changes", variables=ARMBIAN_DEFAULT, picker_timeout=3,
      disks=lambda m: [emmc(windows(m, "Windows 11")), on("nvme")])
def armbian_where_changes(m):
    """Another system on the drive: another name, the same entry, still the default."""
    m.start()
    first = m.expect(r'starting Boot([0-9A-F]+) "Armbian \(NVMe\)" \(the default\)').group(1)
    m.rewrite(1, on("nvme", Partition({"extlinux/extlinux.conf": b"label debian"}, kind=LINUX)))
    m.expect(SHOWN % 2, timeout=40)
    second = m.expect(r'starting Boot([0-9A-F]+) "Linux \(NVMe\)" \(the default\)').group(1)
    if first != second:
        raise qemuboot.Failed("Boot%s became Boot%s" % (first, second))


# ---- an Armbian on more than one drive ----

SD_IS_1, SD_IS_0 = ("emmc", "sd"), ("sd", "emmc")          # TaishanPi 3M and CM5-IO; TaishanPi 4M
DRIVES = {"eMMC": "eMMC", "SD card": "SD card", "NVMe": "NVMe drive", "USB": "USB drive"}


def several(mmc, *more):
    """Windows and an Armbian on the eMMC, and one on each of more."""
    return lambda m: [emmc(windows(m, "Windows 11"), armbian(bootable=True), mmc=mmc)] + [on(bus) for bus in more]


def armbian_each(m, drive, target, count):
    """Each has its entry, and U-Boot is told to look at that drive only."""
    m.start()
    m.expect(SHOWN % (count + 1))
    m.expect(DRAWN)
    m.screenshot("list")
    names = re.findall(r"\d\. Armbian \(([^)]+)\)  via U-Boot", m.text)
    need(len(set(names)) == count, "the entries are %s" % names)
    m.send(re.search(r"(\d)\. Armbian \(%s\)" % drive, m.text).group(1))
    m.expect("It starts the system on the " + DRIVES[drive])
    m.expect("Request written")
    need(request(m) == "setenv bootmeths script extlinux; setenv boot_targets %s; bootflow scan -lb; echo No system to "
         "start on the %s. Going back to the UEFI firmware.; sleep 5; reset" % (target, DRIVES[drive]), request(m))
    m.expect(SHOWN % (count + 1), timeout=40)


for name, mmc, more, each in (
        ("sd-is-1", SD_IS_1, ["sd"], {"eMMC": "mmc0", "SD card": "mmc1"}),
        ("sd-is-0", SD_IS_0, ["sd"], {"eMMC": "mmc1", "SD card": "mmc0"}),
        ("three", SD_IS_0, ["sd", "nvme"], {"eMMC": "mmc1", "SD card": "mmc0", "NVMe": "nvme"}),
        ("usb", SD_IS_1, ["usb"], {"eMMC": "mmc0", "USB": "usb"})):
    for drive, target in each.items():
        add_case(lambda m, drive=drive, target=target, count=len(each): armbian_each(m, drive, target, count),
                 "armbian-each-%s-%s" % (name, drive.split()[0].lower()), disks=several(mmc, *more), picker_timeout=20)


@case("armbian-each-old-spl", disks=lambda m: [
    Disk("mmio", [windows(m, "Windows 11"), armbian(bootable=True)],
         areas={100: b"ArmbianOnce/1", SLOT: uboot_fit(SD_IS_0)}), on("sd")])
def armbian_each_old_spl(m):
    """One entry, for the one U-Boot starts by itself, and no command."""
    m.start()
    m.expect("the SPL is an older one")
    m.expect(SHOWN % 2)
    m.expect(r"2\. Armbian \(eMMC\)  via U-Boot", refuse=r"Armbian \(SD card\)")
    m.expect(DRAWN)
    m.send("2")
    m.expect("Request written")
    need(request(m) == "", request(m))


@case("armbian-each-chinese", disks=several(SD_IS_0, "sd", "nvme"), language=b"zh-Hans\0", attached=True,
      panel=(800, 1280, 0), picker_timeout=20)
def armbian_each_chinese(m):
    """The longest list there is on a board, on the narrow screen."""
    m.start()
    m.expect(SHOWN % 4)
    m.expect("Armbian \\(SD \u5361\\)")
    m.expect(DRAWN)
    m.screenshot("list")


@case("armbian-default-old-setting", disks=several(SD_IS_0, "sd"), variables=ARMBIAN_DEFAULT, picker_timeout=3)
def armbian_default_old_setting(m):
    """The setting of a firmware with one entry: the one U-Boot started stays the default."""
    m.start()
    m.expect(r"PlatformSetDefaultArmbianDrive: 2: Success")
    m.expect(r"listed \(Success\), U-Boot on the eMMC slot, the default on the eMMC, 2 entries")
    m.expect(r'starting Boot[0-9A-F]+ "Armbian \(eMMC\)" \(the default\)')
    m.expect("Request written")
    need("boot_targets mmc1;" in request(m), request(m))


@case("armbian-default-sd", disks=several(SD_IS_0, "sd"), picker_timeout=3,
      variables=ARMBIAN_DEFAULT + [("DefaultArmbianDrive", b"\1", BOOT_VARS, NV_BS)])
def armbian_default_sd(m):
    m.start()
    m.expect("the default on the SD card, 2 entries")
    m.expect(r'starting Boot[0-9A-F]+ "Armbian \(SD card\)" \(the default\)')
    m.expect("Request written")
    need("boot_targets mmc0;" in request(m), request(m))


@case("armbian-default-away", disks=several(SD_IS_0), picker_timeout=3,
      variables=ARMBIAN_DEFAULT + [("DefaultArmbianDrive", b"\1", BOOT_VARS, NV_BS)])
def armbian_default_away(m):
    """The card of the default is out: Windows, not the other Armbian."""
    m.start()
    m.expect("the default is the Armbian on the SD card, which is not here")
    m.expect(SHOWN % 2)
    m.expect(r"The default is not here: Armbian \(SD card\)")
    m.expect(r"\d\. Armbian \(eMMC\)")
    m.screenshot("list")
    m.expect(r'starting Boot[0-9A-F]+ "Windows 11" \(the default\)')
    m.expect("TESTLOADER: done")


@case("armbian-default-away-alone", variables=ARMBIAN_DEFAULT + [("DefaultArmbianDrive", b"\1", BOOT_VARS, NV_BS)],
      disks=lambda m: [emmc(armbian(bootable=True), mmc=SD_IS_0)])
def armbian_default_away_alone(m):
    """No Windows either: nothing starts in its place, and a line says why."""
    m.start()
    m.expect(r"PlatformPickOs: not shown \(1 systems\)")
    m.expect("BdsWait")
    m.quiet(1)
    m.screenshot("line")
    m.expect(qemuboot.FRONT_PAGE, timeout=80, refuse="Request written")


@case("armbian-card-out", disks=several(SD_IS_0, "sd"), picker_timeout=30)
def armbian_card_out(m):
    """The card is taken out while the list is shown."""
    m.start()
    m.expect(SHOWN % 3)
    m.expect(DRAWN)
    number = re.search(r"(\d)\. Armbian \(SD card\)", m.text).group(1)
    m.qmp("eject", device="disk1", force=True)
    m.quiet(3)
    m.send(number)
    m.expect(r"Armbian \(SD card\) cannot start: it is not on any connected drive\.", refuse="Request written")
    m.screenshot("sentence")
    m.send(" ")
    m.expect(PICKER)
    m.send(re.search(r"(\d)\. Armbian \(eMMC\)", m.text).group(1))
    m.expect("Request written")
    need("boot_targets mmc1;" in request(m), request(m))


@case("armbian-each-settings", disks=several(SD_IS_0, "sd"))
def armbian_each_settings(m):
    """Boot Settings has both, and the choice is remembered with its drive."""
    m.start()
    to_setup(m)
    boot_settings(m)
    m.send(DOWN, ENTER, gap=1)
    m.expect(r"Armbian \(SD card\)")
    m.screenshot("choice")
    m.send(DOWN, DOWN, ENTER, F10, "y", gap=1)
    drive = m.expect(r"PlatformSetDefaultArmbianDrive: (\d): Success", timeout=20).group(1)
    m.qmp("system_reset")
    m.expect("the default on the " + {"1": "SD card", "2": "eMMC"}[drive], timeout=60)


def look_armbian(m, language, default):
    """The drive in the name, and "via U-Boot" dim behind it."""
    look(m, language)
    via = "via U-Boot" if language == "en" else "\u901a\u8fc7 ?U-Boot"
    need(re.search(r"\d\. Armbian \(NVMe\)  " + via + ("  (default|\u9ed8\u8ba4)" if default else r"(?!  (default|\u9ed8\u8ba4))"),
                   m.text), "the Armbian's line is another one")


for shown, setup in (
        ("640x480", dict(hdmi=(640, 480))),
        ("1920x1080", dict()),
        ("2560x1440", dict(hdmi=(2560, 1440))),
        ("1280x800", dict(attached=True)),                          # the panel, turned
        ("800x1280", dict(attached=True, panel=(800, 1280, 0)))):
    for language, code in (("en", None), ("zh", b"zh-Hans\0")):
        for default in (False, True):
            add_case(lambda m, language=language, default=default: look_armbian(m, language, default),
                     "look-armbian-%s-%s-%s" % (shown, language, "default" if default else "second"),
                     disks=lambda m: [emmc(windows(m, "Windows 11")), on("nvme")], picker_timeout=20,
                     variables=ARMBIAN_DEFAULT if default else [], language=code, **setup)


# ---- Display Mode: 15 is 1920x1080, 19 is 2560x1440 (VarStoreData.h) ----

def mode(number, version=None):
    return [("DisplayModePreset", struct.pack("<I", number), FORMSET)] + \
        ([] if version is None else [("DisplayModeVersion", bytes([version]), FORMSET, NV_BS)])


@case("display-mode-kept", hdmi=(2560, 1440), systems=2, variables=mode(15, 1))
def display_mode_kept(m):
    """The user's choice, start after start."""
    m.start()
    for _ in range(3):
        m.expect("FB installed: 1920x1080", timeout=40)
        m.expect(PICKER)
        m.qmp("system_reset")
    m.expect("FB installed: 1920x1080", timeout=40)


@case("display-mode-old", hdmi=(1920, 1080), systems=2, variables=mode(19))
def display_mode_old(m):
    """What a firmware before 2026-09-18 stored goes once."""
    m.start()
    m.expect(r"Display Mode 0x13 \(stored: 1\) -> default 0x80000000")
    m.expect("FB installed: 1920x1080")
    m.expect(PICKER)
    m.qmp("system_reset")
    m.expect("FB installed: 1920x1080", timeout=40, refuse="-> default 0x80000000")


@case("display-mode-too-large", hdmi=(1920, 1080), systems=2, variables=mode(19, 1))
def display_mode_too_large(m):
    """The monitor cannot show it: its own mode, and the choice stays."""
    m.start()
    m.expect("the monitor cannot show the chosen mode")
    m.expect("FB installed: 1920x1080")


# ---- keys ----

@case("keys-early-setup", systems=2)
def keys_early_setup(m):
    m.start()
    to_setup(m, key=F2)


@case("keys-early-enter", systems=2)
def keys_early_enter(m):
    m.start()
    for _ in range(25):
        m.send(ENTER, gap=0.4)
    m.expect("TESTLOADER: done|" + qemuboot.FRONT_PAGE)


@case("keys-flood", systems=2)
def keys_flood(m):
    m.start()
    for _ in range(10):
        m.send("qwertyuiopasdfghjklzxcvbnm;" + DOWN + UP, gap=0.3)
    m.wait_seen(SHOWN % 2)
    m.send(F2)
    to_setup(m)


@case("keys-ignored", systems=2)
def keys_ignored(m):
    """A key that does nothing does not draw the list again."""
    m.start()
    m.expect(DRAWN)
    m.send("q")
    m.quiet(1)
    before = len(m.text)
    m.send("qwrtyupsdfghjklzxcvbnm" * 4)
    m.quiet(1)
    drawn = m.text[before:].count(PICKER)       # once a second it is drawn anyway
    if drawn > 20:
        raise qemuboot.Failed("88 ignored keys drew the list %d times" % drawn)


@case("keys-usb", systems=2, devices=["usb-kbd,bus=xhci.0"])
def keys_usb(m):
    m.start()
    m.expect(PICKER)
    m.quiet(1)
    m.usb_key("down")
    m.expect(r"> 2\. ")
    m.usb_key("esc")
    m.expect(qemuboot.FRONT_PAGE)


@case("shell", systems=2)
def shell(m):
    """F1 in the picker, and a command."""
    m.start()
    m.expect(PICKER)
    m.send(F1)
    m.expect("UEFI Interactive Shell")
    m.send(ESC, "ver" + ENTER)
    m.expect(r"Shell v|UEFI Shell", timeout=20)
    m.send("exit" + ENTER)
    m.expect(qemuboot.FRONT_PAGE + "|" + "TESTLOADER: done")


# ---- the touch screen and the on-screen keyboard ----

def at(m, x, y):
    """A point of the turned picture, 1280x800, on the panel, 800x1280."""
    width, height, rotation = m.panel
    return (y, height - 1 - x) if rotation == 270 else (width - 1 - y, x) if rotation == 90 else (x, y)


def keyboard_opens(m):
    turned = m.panel[2] in (90, 270)
    m.expect_keyboard(lambda: m.touch(*at(m, (m.panel[1] if turned else m.panel[0]) - 14, 12)))


def row(m, place, index):
    """The middle of an entry in the first group, on the panel."""
    x, y, high = map(int, place.groups()[9:])
    return at(m, x + 100, y + index * high + high // 2)


@case("touch-picker", attached=True, systems=3, picker_timeout=30)
def touch_picker(m):
    """A drag moves, a tap on an entry starts it."""
    m.start()
    m.expect(r"TouchKeys: Goodix .*on-screen keyboard yes")
    place = m.expect(PLACE)
    m.expect(DRAWN)
    m.touch(*at(m, 640, 200), to=at(m, 640, 290))
    m.expect(r"> 2\. ", timeout=10)
    name = re.search(r"3\. (Windows \d) ", m.text).group(1)
    m.touch(*row(m, place, 2))
    started(m, name)


@case("touch-picker-beside", attached=True, systems=3, picker_timeout=30)
def touch_picker_beside(m):
    """A tap beside the entries starts the highlighted one."""
    m.start()
    m.expect(PLACE)
    m.expect(DRAWN)
    m.touch(*at(m, 640, 200), to=at(m, 640, 290))
    m.expect(r"> 2\. ", timeout=10)
    name = re.search(r"2\. (Windows \d) ", m.text).group(1)
    m.touch(*at(m, 20, 500))
    started(m, name)


@case("touch-picker-portrait", attached=True, systems=2, panel=(800, 1280, 0))
def touch_picker_portrait(m):
    m.start()
    place = m.expect(PLACE)
    m.expect(DRAWN)
    name = re.search(r"2\. (Windows \d) ", m.text).group(1)
    m.touch(*row(m, place, 1))
    started(m, name)


@case("touch-two-fingers", attached=True, systems=2, panel=(800, 1280, 90))
def touch_two_fingers(m):
    m.start()
    m.expect(DRAWN)
    m.touch(*at(m, 640, 400), fingers=2)
    m.expect(qemuboot.FRONT_PAGE)


@case("touch-keyboard", attached=True, systems=2)
def touch_keyboard(m):
    """The keyboard over the picker, setup and the Shell, and typing on it."""
    m.start()
    m.expect(DRAWN)
    keyboard_opens(m)
    m.screenshot("picker")
    m.send(F1)
    m.expect("UEFI Interactive Shell")
    m.send(ESC)
    m.expect("Shell> ")
    m.quiet(1)
    m.screenshot("shell")
    m.touch(*m.letter_key(lambda x, y: at(m, x, y)))
    m.send(ENTER)
    m.expect(r"'[a-z]' is not recognized", timeout=10)
    m.screenshot("typed")


@case("touch-keyboard-portrait", attached=True, panel=(800, 1280, 0), language=b"zh-Hans\0", systems=2)
def touch_keyboard_portrait(m):
    m.start()
    m.expect(PICKER_ZH)
    keyboard_opens(m)
    m.screenshot("keyboard")
    to_setup(m)
    m.screenshot("setup")


@case("mouse", systems=2, picker_timeout=30, devices=["usb-mouse,bus=xhci.0"])
def mouse(m):
    m.start()
    m.expect(PICKER)
    m.wait_seen("relative pointer added", timeout=20)
    m.mouse(3000, -3000)
    m.screenshot("cursor")
    m.expect_keyboard(lambda: m.mouse(-10, 10, click=True))


# ---- settings and languages ----

@case("boot-settings", systems=2)
def settings(m):
    """Normal boot is saved, and there is no list after a restart."""
    m.start()
    to_setup(m)
    boot_settings(m)
    m.send(ENTER, DOWN, ENTER, F10, "y", gap=1)
    m.expect(r"BootSettings: BootStyle 1: Success", timeout=20)
    m.screenshot("normal")
    m.send(ESC)
    m.qmp("system_reset")
    m.expect(r"PlatformPickOs: off \(Boot Style: normal boot\)")
    m.expect("TESTLOADER: done")


@case("boot-settings-none")
def settings_none(m):
    m.start()
    to_setup(m)
    boot_settings(m)
    m.expect("No system found")
    m.screenshot("none")


@case("chinese", systems=2, language=b"zh-Hans\0")
def chinese(m):
    m.start()
    m.expect("texts in the platform language")
    m.expect(PICKER_ZH)
    m.screenshot("picker")
    m.send(DOWN)
    to_setup(m)
    m.screenshot("setup")
    choose(m, "Boot Settings", "\u9ed8\u8ba4\u7cfb\u7edf")
    m.expect("\u5f00\u673a\u65b9\u5f0f")
    m.screenshot("boot-settings")


@case("chinese-no-screen", systems=2, language=b"zh-Hans\0", hdmi=HDMI_GONE,
      variables=[("DisplayForceOutput", b"\0", FORMSET)])
def chinese_no_screen(m):
    m.start()
    m.expect("texts in en-US")
    m.expect(PICKER)


@case("cpu-question", asked=False, systems=2)
def cpu_question(m):
    """Asked once; the answer restarts the board, and it is not asked again."""
    m.start()
    m.expect("CPU maximum frequency")
    m.screenshot("question")
    m.send(DOWN, ENTER)
    m.expect("Restarting to apply it")
    m.expect(PICKER, refuse="CpuMaxFreqAsk: asking")


@case("cpu-question-timeout", asked=False, hdmi=(640, 480), systems=2)
def cpu_question_timeout(m):
    m.start()
    m.expect("CPU maximum frequency")
    m.expect("CpuMaxFreqAsk: 1608 MHz", timeout=30)
    m.expect(PICKER)


@case("usb-disk", systems=2)
def usb_disk(m):
    m.start()
    to_setup(m)
    choose(m, "Device Manager", "take you to the Device")
    choose(m, "USB Disk Mode", "Show this board")
    m.expect("OTG")
    m.screenshot("intro")
    m.send(ENTER, gap=1)
    m.screenshot("storage")
    m.send(ENTER, gap=1)
    m.expect("Show to the PC")
    m.screenshot("confirm")


F3 = "\x1bOR"
USB_ENTRY = r"5\. Connect this board's disks to a computer"
USB_PAGES = "UsbDiskMode: pages opened"


def usb_pages(m):
    """What the menu asks: which storage, read only or not."""
    m.expect(USB_PAGES)
    m.expect("A PC sees the storage of this board")
    m.screenshot("pages")
    m.send(ENTER, gap=1)
    m.send(ENTER, gap=1)
    m.expect("Start, Read Only")
    m.expect("Start, the PC Can Write")
    m.screenshot("read-or-write")


@case("usb-disk-picker", systems=2, limit=150)
def usb_disk_picker(m):
    """The last entry: its pages, back to the list, and then a read-only session."""
    m.start()
    m.expect(PICKER)
    m.expect(USB_ENTRY)
    m.screenshot("picker")
    m.send(UP, ENTER, gap=1)
    m.expect("PlatformPickOs: USB disk mode")
    usb_pages(m)
    m.send(ESC, ESC, ESC, gap=1.5)
    m.expect("UsbDiskMode: pages left: Success")
    m.expect(PICKER)
    m.expect("> " + USB_ENTRY)
    m.screenshot("back")
    m.quiet(10)                                         # no countdown any more
    m.refuse("PlatformPickOs: starting")
    m.send("5")
    usb_pages(m)
    m.send(DOWN, UP, ENTER, gap=1)
    m.expect(r"UsbDiskMode: NVMe, \d+ blocks of 512 bytes, read only", timeout=20)
    m.screenshot("session")


@case("usb-disk-picker-timeout", systems=2, picker_timeout=3)
def usb_disk_picker_timeout(m):
    m.start()
    m.expect(USB_ENTRY)
    m.expect(r'starting Boot[0-9A-F]+ ".*" \(the default\)', refuse=USB_PAGES)
    m.expect("TESTLOADER: done", refuse=USB_PAGES)


@case("usb-disk-picker-chinese", systems=2, language=b"zh-Hans\0")
def usb_disk_picker_chinese(m):
    m.start()
    m.expect(PICKER_ZH)
    m.expect("\u628a\u677f\u5b50\u7684\u5b58\u50a8\u8fde\u63a5\u5230\u7535\u8111")
    m.screenshot("picker")


@case("usb-disk-key", systems=1, variables=[("Timeout", struct.pack("<H", 10))])
def usb_disk_key(m):
    """One system, no list: F3 under the logo; Esc goes on to that system, not to Setup."""
    m.start()
    m.expect(r"PlatformPickOs: not shown \(1 systems\)")
    m.quiet(1)
    m.screenshot("hint")
    m.send(F3)
    usb_pages(m)
    m.send(ESC, ESC, ESC, gap=1.5)
    m.expect("UsbDiskMode: pages left: Success")
    m.quiet(1)
    m.screenshot("countdown")
    m.expect("TESTLOADER: volume Windows 1", timeout=30, refuse=qemuboot.FRONT_PAGE)


@case("usb-disk-key-without", systems=1, usb_disk=False)
def usb_disk_key_without(m):
    m.start()
    m.expect(r"PlatformPickOs: not shown \(1 systems\)")
    m.send(F3)
    m.expect("TESTLOADER: volume Windows 1", refuse="UsbDiskMode|F3 opens")


# ---- an installer on a PC asks for the disk (edk2-extras docs/USB-DISK-AUTO.md) ----

TAKEN = "UsbDiskMode: request, storage"


def sealed(data):
    data = data.ljust(508, b"\0")
    return data + struct.pack("<I", zlib.crc32(data))


def usb_request(timeout=30, version=1, flags=1):
    """NVMe, the PC can write unless `flags` say otherwise, a plain restart at the timeout."""
    return sealed(struct.pack("<8sIIII16s", b"USBDAUTO", version, 3, flags, timeout, bytes(range(16, 32))))


USB_CARD = sealed(b"USBDINFO" + struct.pack("<III", 1, 0x35760001, 1))


class FirmwareDisk(Disk):
    """The disk the firmware came from, with these sectors on it."""

    def __init__(self, partitions, sectors):
        super().__init__("nvme", partitions)
        self.sectors = sectors

    def write(self, path, scratch):
        super().write(path, scratch)
        with open(path, "r+b") as f:
            for lba, data in self.sectors.items():
                f.seek(lba * 512)
                f.write(data)


def firmware_disk(sectors):
    """Two Windows: the list of systems would come, and must not be in the way."""
    return lambda m: [FirmwareDisk([windows(m, "Windows 1"), windows(m, "Windows 2")], sectors)]


@case("usb-disk-request", disks=firmware_disk({56: usb_request(), 60: USB_CARD}), limit=150)
def usb_disk_request(m):
    """Before the list, once; nobody comes, so the next start is a normal one."""
    m.start()
    m.expect(TAKEN + " 3, flags 0x1, 30 s", refuse=PICKER)
    m.expect("QEMUTEST: disk handed over")
    m.expect("UsbDiskMode: NVMe, 131072 blocks of 512 bytes, the PC can write")
    m.expect("QEMUTEST: USB port taken from the host stack")
    m.screenshot("session")
    m.expect(r"UsbDiskMode: over, reason \d+, flush Success", timeout=60)
    m.expect(r"UsbDiskMode: not asked for: no request at sector 56 \(the card", refuse=TAKEN)
    m.expect(PICKER, refuse=TAKEN)


@case("usb-disk-card-alone", disks=firmware_disk({60: USB_CARD}))
def usb_disk_card(m):
    """2026-12-24, TaishanPi 3M: the card was written and no request."""
    m.start()
    m.expect(r"UsbDiskMode: not asked for: no request at sector 56 \(the card", refuse=TAKEN)
    m.expect(PICKER, refuse=TAKEN)


@case("usb-disk-person", disks=firmware_disk({56: usb_request(version=2, flags=8), 60: USB_CARD}), limit=150)
def usb_disk_person(m):
    """Somebody wants to copy files: read only, and again only once."""
    m.start()
    m.expect(TAKEN + " 3, flags 0x8, 30 s", refuse=PICKER)
    m.expect("UsbDiskMode: NVMe, 131072 blocks of 512 bytes, read only")
    m.expect(r"UsbDiskMode: over, reason \d+, flush Success", timeout=60)
    m.expect(PICKER, refuse=TAKEN)


@case("usb-disk-bad-request", disks=firmware_disk({56: usb_request(version=9), 60: USB_CARD}))
def usb_disk_bad_request(m):
    m.start()
    m.expect("UsbDiskMode: not asked for: the request at sector 56 is damaged", refuse=TAKEN)
    m.expect(PICKER, refuse=TAKEN)


# ---- saved variables that are damaged ----

def reaches_picker(m):
    m.start()
    m.expect(r"PlatformPickOs: 2 systems")
    m.screenshot("picker")
    to_setup(m)
    boot_settings(m)
    m.quiet(1)


def reaches_picker_defaults(m):
    """Every setting is gone: the first boot of a new board."""
    m.start()
    m.expect("CPU maximum frequency")
    m.send(ENTER)
    m.expect(r"PlatformPickOs: 2 systems")
    to_setup(m)


def noise(seed, size):
    return random.Random(seed).randbytes(size)


DAMAGED = {
    # each: other sizes and values than the firmware writes
    "display": [("DisplayRotation", b"\x2d\0", FORMSET), ("DisplayModePreset", b"\x77\0\0\0", FORMSET),
                ("DisplayModeCustom", b"\0" * 56, FORMSET), ("DisplayConnectorsPriority", noise(1, 52), FORMSET),
                ("DisplayBrightness", b"\xff", FORMSET), ("HdmiSignalingMode", b"\x99", FORMSET),
                ("DisplayDuplicateOutput", b"\x07", FORMSET)],
    "display-custom": [("DisplayModePreset", b"\1\0\0\x80", FORMSET), ("DisplayModeCustom", noise(2, 56), FORMSET)],
    "display-short": [("DisplayRotation", b"\x5a", FORMSET), ("DisplayModePreset", b"\1", FORMSET),
                      ("DisplayModeCustom", b"\1\2\3", FORMSET), ("DisplayConnectorsPriority", b"\0", FORMSET),
                      ("DisplayForceOutput", b"\1\1\1\1", FORMSET)],
    "boot": [("BootOrder", noise(3, 41)), ("Boot0000", noise(4, 80)), ("Boot0001", b"\1"),
             ("Boot0002", load_option("no path", b"")),
             ("Boot0003", load_option("node of no length", b"\4\1\0\0" + END)),
             ("Boot0004", load_option("node past the end", b"\4\1\xff\x7f")),
             ("Boot0005", struct.pack("<IH", 1, 0xFFFF) + b"A\0B\0"), ("BootNext", b"\5"),
             ("Key0000", noise(9, 30)), ("OsIndications", b"\1")],
    "boot-order": [("BootOrder", b"\5\0" * 40 + b"\x77\x77"), ("Boot0005", load_option("a" * 900, END))],
    "settings": [("OsPickerTimeout", b"\xff", FORMSET), ("BootStyle", b"\x63", FORMSET),
                 ("DefaultBootOs", b"\x42", FORMSET), ("DefaultBootTarget", noise(5, 90), BOOT_VARS, NV_BS),
                 ("WindowsBootPartitions", noise(6, 23), BOOT_VARS, NV_BS), ("CpuMaxFreq", b"\xc8", FORMSET),
                 ("Timeout", b"\1")],
    "language": [("PlatformLang", b"xx-YY-nothing-at-all"), ("Lang", b"\xff\xff\xff\xff")],
    "language-empty": [("PlatformLang", b"\0")],
    "console": [("ConOut", noise(7, 60)), ("ConIn", b"\x7f"), ("ErrOut", noise(8, 4))],
}
for damage, bad in DAMAGED.items():
    add_case(reaches_picker, "damaged-" + damage, systems=2, picker_timeout=20, variables=bad)
    if damage == "settings":                             # the timeout of `bad` counts, not the one above
        qemuboot.CASES[-1].setup.pop("picker_timeout")


def store_noise(image):
    image[:] = noise(10, len(image))


def store_erased(image):
    image[:] = b"\xff" * len(image)


def store_cut(image):
    """Power lost while the store was written: good, then nothing useful."""
    image[0x100:0x40000] = noise(11, 0x40000 - 0x100)


def store_header(image):
    """A size in the store's header that is larger than the flash."""
    struct.pack_into("<I", image, qemuboot.FVB_HEADER + 16, 0x7FFFFFFF)


for name, damage in (("noise", store_noise), ("erased", store_erased), ("cut", store_cut), ("header", store_header)):
    add_case(reaches_picker_defaults, "damaged-store-" + name, systems=2, store=damage)


if __name__ == "__main__":
    sys.exit(qemuboot.main(prepare))
