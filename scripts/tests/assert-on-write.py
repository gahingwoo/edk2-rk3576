#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""No ASSERT_EFI_ERROR on a PcdSet or SetVariable: a full variable store is
a state of a user's board, not a broken invariant.  Log and go on
(RK3576Dxe/SettingStored.h).  Usage: assert-on-write.py [directory ...]"""
import pathlib
import re
import sys

bad = 0
for root in sys.argv[1:] or ["Silicon/Rockchip", "Platform"]:
    for path in sorted(pathlib.Path(root).rglob("*.c")):
        lines = path.read_text(errors="replace").split("\n")
        for at, line in enumerate(lines):
            if "ASSERT_EFI_ERROR (Status)" not in line:
                continue
            for back in range(at - 1, max(at - 12, -1), -1):
                if re.search(r"\bStatus\s*=\s", lines[back]):
                    if re.search(r"PcdSet\w+S \(|SetVariable \(", lines[back]):
                        print(f"{path}:{at + 1}: assert on a write: {lines[back].strip()}")
                        bad += 1
                    break
sys.exit(1 if bad else 0)
