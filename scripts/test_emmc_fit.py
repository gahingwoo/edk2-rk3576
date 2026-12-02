#!/usr/bin/env python3
"""
Host-side tests for check-emmc-fit.py: every board's eMMC partition table,
made the way scripts/package.sh makes it (its sfdisk layout, laid by sfdisk
on a sparse file of EMMC_BYTES and cut to the image's 32 MiB), fits that
board's smallest eMMC.  Needs sfdisk (util-linux); no firmware build.

    python3 scripts/test_emmc_fit.py
"""
import importlib.util
import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("fit", os.path.join(HERE, "check-emmc-fit.py"))
fit = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(fit)


def package_layout():
    """The sfdisk layout package.sh writes, with its shell arithmetic done."""
    with open(os.path.join(HERE, "package.sh"), encoding="utf-8") as f:
        t = f.read()
    fw_mb = int(re.search(r"^\s*FW_MB=(\d+)", t, re.M).group(1))
    sd_mb = int(re.search(r"^\s*SD_MB=(\d+)", t, re.M).group(1))
    body = re.search(r'cat > "\$LAYOUT_F" <<EOF\n(.*?)\nEOF\n', t, re.S).group(1)
    data_start = fw_mb * 1024 * 1024 // 512
    body = body.replace("$(( DATA_START - 64 ))", str(data_start - 64)).replace("$DATA_START", str(data_start))
    lines = [l for l in body.splitlines() if not l.startswith("#")]
    assert not any("$" in l for l in lines), f"unexpanded shell in the layout: {lines}"
    return "\n".join(lines) + "\n", sd_mb


def make_image(dirname, disk_bytes):
    """The front of an eMMC image whose table was laid on a disk of disk_bytes."""
    layout, sd_mb = package_layout()
    full = os.path.join(dirname, "full.img")
    img = os.path.join(dirname, "emmc.img")
    for p in (full, img):
        if os.path.exists(p):
            os.remove(p)
    with open(full, "wb") as f:
        f.truncate(disk_bytes)
    subprocess.run(["sfdisk", "--wipe", "always", full], input=layout, text=True,
                   check=True, stdout=subprocess.DEVNULL)
    with open(full, "rb") as src, open(img, "wb") as dst:
        dst.write(src.read(sd_mb * 1024 * 1024))
    os.remove(full)
    return img


@unittest.skipUnless(shutil.which("sfdisk"), "sfdisk not installed")
class EmmcFit(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def test_conf(self):
        self.assertEqual(fit.check_conf(), [])

    def test_every_board_image_fits_its_smallest_emmc(self):
        n = 0
        for b in fit.boards():
            c = fit.read_conf(b)
            if not c.get("EMMC_BYTES"):
                continue
            n += 1
            with self.subTest(board=b):
                img = make_image(self.tmp.name, int(c["EMMC_BYTES"]))
                self.assertEqual(fit.check_image(b, img), [])
        self.assertGreater(n, 0)

    def test_table_for_a_bigger_emmc_is_caught(self):
        # The TaishanPi 3M table as it was: laid for the 64 GB part, 121110528 sectors.
        img = make_image(self.tmp.name, 62008590336)
        err = fit.check_image("tspi3m", img)
        self.assertTrue(any("backup GPT" in e for e in err), err)
        self.assertTrue(any("last usable" in e for e in err), err)

    def test_cm5io_qk11x_table_is_caught(self):
        # The CM5-IO table as it was: laid for the QK11X itself, 61079552
        # sectors, 4 MiB more than the 32 GB floor.
        err = fit.check_image("cm5io", make_image(self.tmp.name, 31272730624))
        self.assertTrue(any("backup GPT" in e for e in err), err)

    def test_every_board_has_headroom(self):
        for b in fit.boards():
            c = fit.read_conf(b)
            if c.get("EMMC_BYTES"):
                with self.subTest(board=b):
                    self.assertLess(int(c["EMMC_BYTES"]), fit.SMALLEST[b])

    def test_table_exactly_the_smallest_emmc_fits(self):
        for b, size in fit.SMALLEST.items():
            with self.subTest(board=b):
                self.assertEqual(fit.check_image(b, make_image(self.tmp.name, size)), [])


if __name__ == "__main__":
    unittest.main()
