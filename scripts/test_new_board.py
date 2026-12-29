#!/usr/bin/env python3
# Tests of new-board.py: made-up boards in a copy of the tree.  With iasl
# there, their ACPI tables are compiled too (scripts/tests/fwcheck).
#
# SPDX-License-Identifier: BSD-2-Clause-Patent
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GUID = re.compile(r"\b[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\b", re.I)
SOURCE_NAMES = re.compile(r"tspi|taishan|lckfb|cm5|armsom|rock.?4d|radxa", re.I)
# The only lines that may name another board: where the start-up code comes
# from, where to look for examples, and who wrote it.
MAY_NAME = re.compile(r"IDBLOCK_OVERRIDE=|NEW-BOARD|Copyright|Platform/LCKFB/TaishanPi3M")
DTS = """/dts-v1/;
#include "rk3576.dtsi"
/ {
	vcc_usb: regulator-vcc-usb {
		compatible = "regulator-fixed";
		gpios = <&gpio0 RK_PD3 GPIO_ACTIVE_HIGH>;
		enable-active-high;
	};
	vcc_old: regulator-vcc-old {
		compatible = "regulator-fixed";
		gpio = <&gpio1 RK_PA0 GPIO_ACTIVE_HIGH>;
	};
};
&pcie0 { status = "okay"; };
&mdio0 {
	phy: phy@1 {
		reset-gpios = <&gpio2 RK_PB5 GPIO_ACTIVE_LOW>;
	};
};
"""


def snapshot(top):
    out = {}
    for d, _, files in os.walk(top):
        for f in files:
            p = os.path.join(d, f)
            if "__pycache__" not in p:
                with open(p, "rb") as h:
                    out[os.path.relpath(p, top)] = h.read()
    return out


class NewBoard(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.top = os.path.join(cls.tmp.name, "tree")
        skip = shutil.ignore_patterns("upstream", "__pycache__")
        for d in ("boards", "devicetree", "Platform", "Silicon", "scripts"):
            shutil.copytree(os.path.join(ROOT, d), os.path.join(cls.top, d), ignore=skip, symlinks=True)
        cls.before = snapshot(cls.top)
        with open(os.path.join(cls.tmp.name, "rk3576-made-up-spi.dts"), "w") as f:
            f.write(DTS)
        cls.made = {}
        for board, args in {
            "madeupemmc": ["Made Up eMMC", "--vendor", "Example", "--medium", "emmc"],
            "madeupsd": ["Made-Up SD", "--vendor", "Example Two", "--medium", "sd", "--from", "cm5io"],
            "madeupspi": ["Made Up SPI", "--vendor", "Example", "--medium", "spi", "--dts", f.name],
        }.items():
            known = snapshot(cls.top)
            r = cls.run_script(*args)
            assert r.returncode == 0, r.stderr
            cls.made[board] = {k: v.decode() for k, v in snapshot(cls.top).items() if k not in known}
        cls.after = snapshot(cls.top)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    @classmethod
    def run_script(cls, *args):
        return subprocess.run([sys.executable, os.path.join(cls.top, "scripts/new-board.py"), *args],
                              capture_output=True, text=True)

    def test_existing_files_are_the_same(self):
        self.assertEqual([k for k, v in self.before.items() if self.after.get(k) != v], [])

    def test_no_name_of_another_board(self):
        for files in self.made.values():
            for name, text in files.items():
                self.assertNotRegex(name, SOURCE_NAMES)
                for line in text.split("\n"):
                    if not MAY_NAME.search(line):
                        self.assertNotRegex(line, SOURCE_NAMES, name)

    def test_nothing_unfilled(self):
        for files in self.made.values():
            for name, text in files.items():
                self.assertNotRegex(text, r"%[A-Z_]+%", name)

    def test_guids_are_new(self):
        old = {g.lower() for v in self.before.values() for g in GUID.findall(v.decode("utf-8", "ignore"))}
        old.discard("7e374e25-8e01-4fee-87f2-390c23c606cd")   # AcpiTables.inf: the same everywhere
        new = [g.lower() for files in self.made.values() for t in files.values() for g in set(GUID.findall(t))
               if g.lower() != "7e374e25-8e01-4fee-87f2-390c23c606cd"]
        self.assertEqual(len(new), len(set(new)))
        self.assertFalse(old & set(new))

    def test_device_tree_guid_is_the_same_in_c(self):
        for files in self.made.values():
            inf = next(t for n, t in files.items() if n.endswith("Mainline.inf"))
            code = next(t for n, t in files.items() if n.endswith("RockchipPlatformLib.c"))
            guid = re.search(r"FILE_GUID\s*=\s*(\S+)", inf)[1].replace("-", "")
            c = re.search(r"MainlineDtb = (\{.*\});", code)[1]
            self.assertEqual("".join(re.findall(r"0x([0-9a-f]+)", c)), guid)

    def test_starts_safe(self):
        for board, files in self.made.items():
            code = next(t for n, t in files.items() if n.endswith("RockchipPlatformLib.c"))
            # one place drives pins, and every pin it is given is not set
            self.assertEqual(len(re.findall(r"GpioPinWrite \(|GpioPinSetDirection \(", code)), 2, board)
            pins = re.findall(r"BOARD_PIN  \w+ = (.*);", code)
            self.assertEqual(set(pins), {"NOT_SET"}, board)
            self.assertEqual(len(pins), 9)
            dsc = next(t for n, t in files.items() if n.endswith(".dsc"))
            for line in ("RK3576_GMAC_ENABLE      = FALSE", "RK3576_PCIE_ENABLE      = FALSE",
                         "RK_I2C_ENABLE           = FALSE", "PcdRk806I2cBase|0\n", "PcdPwmFanSpeedDefault|0\n",
                         "PcdCPULClusterClockHz|0\n", "PcdCPUBClusterClockHz|0\n"):
                self.assertIn(line, dsc)
            self.assertNotRegex(dsc, r"GpuRail|CpuMaxFreq|ClkoutEnable|UsbcDp|SdioWifi")
        minimal = self.made["madeupemmc"]["devicetree/mainline/rk3576-madeupemmc.dts"]
        self.assertNotRegex(minimal, r"regulator|-supply|gpios? =|_pwren")

    def test_media(self):
        conf = {b: next(t for n, t in f.items() if n.endswith(".conf")) for b, f in self.made.items()}
        dsc = {b: next(t for n, t in f.items() if n.endswith(".dsc")) for b, f in self.made.items()}
        self.assertIn("BOOT_MEDIUM=sdcard", conf["madeupemmc"])
        self.assertIn("EMMC_BYTES=", conf["madeupemmc"])
        self.assertNotIn("EMMC_BYTES=", conf["madeupsd"])
        self.assertIn("idblock_cm5io.bin", conf["madeupsd"])
        self.assertIn("BOOT_MEDIUM=spi", conf["madeupspi"])
        self.assertRegex(dsc["madeupemmc"], r"RK_EMMC_ENABLE +\= TRUE")
        self.assertRegex(dsc["madeupspi"], r"RK_EMMC_ENABLE +\= FALSE")   # shares pins with the SPI NOR
        self.assertIn("StorageSpiOffset|0xFC0000", dsc["madeupspi"])
        self.assertIn("StorageSpiOffset|0x1600000", dsc["madeupsd"])

    def test_check(self):
        r = self.run_script("--check", "madeupspi")
        self.assertEqual(r.returncode, 1, r.stderr)
        written = sum(t.count("NEW-BOARD[") for t in self.made["madeupspi"].values())
        self.assertIn(f"{written} open.", r.stdout)
        self.assertRegex(r.stdout, r"\{ 0, GPIO_PIN_PD3, ACTIVE_HIGH \} +vcc_usb")
        self.assertRegex(r.stdout, r"\{ 1, GPIO_PIN_PA0, ACTIVE_LOW \} +vcc_old")
        self.assertRegex(r.stdout, r"\{ 2, GPIO_PIN_PB5, ACTIVE_LOW \} +phy ")
        # a mark that is deleted is done
        conf = os.path.join(self.top, "boards/madeupspi.conf")
        text = self.made["madeupspi"]["boards/madeupspi.conf"]
        with open(conf, "w") as f:
            f.write(re.sub(r"# NEW-BOARD.*\n", "", text))
        self.assertIn(f"{written - 1} open.", self.run_script("--check", "madeupspi").stdout)

    def test_refuses(self):
        before = snapshot(self.top)
        for args in (["Made Up eMMC", "--vendor", "Example", "--medium", "emmc"],      # is there already
                     ["ROCK4D", "--vendor", "Radxa", "--medium", "spi"],
                     ["Other", "--vendor", "Example", "--medium", "emmc", "--from", "rock4d"],
                     ["Other", "--vendor", "Example"],
                     ["Qu\"ote", "--vendor", "Example", "--medium", "sd"]):
            self.assertNotEqual(self.run_script(*args).returncode, 0, args)
        self.assertTrue(snapshot(self.top) == before)

    @unittest.skipUnless(shutil.which("iasl"), "no iasl")
    def test_acpi_tables_compile(self):
        check = os.path.join(self.top, "scripts/tests/fwcheck")
        with open(os.path.join(check, "config.toml"), "a") as f:
            f.write("\n[more_boards]\n")
            for board, files in self.made.items():
                f.write(f'{board} = "{next(n for n in files if n.endswith(".dsc"))}"\n')
        for board in self.made:
            r = subprocess.run([sys.executable, os.path.join(check, "acpi.py"), "check", board],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main()
