#!/usr/bin/env python3
#
# Check this tree's Simplified Chinese (zh-Hans) strings against the glyphs
# of ZhHansFontDxe, or regenerate those glyphs.
#
# ZhHansFontDxe and the real script are in the edk2-extras submodule
# (third_party/edk2-extras/scripts/gen-zh-hans-font.py), shared with other
# platforms.  This wrapper runs it with this tree as --root, so
#
#   scripts/gen-zh-hans-font.py check
#   scripts/gen-zh-hans-font.py generate [--hex FILE]
#   scripts/gen-zh-hans-font.py wrap TEXT
#
# work as before.  generate writes ZhHansGlyphs.c inside the submodule:
# commit it in edk2-extras, then move the submodule pointer here.
#
# SPDX-License-Identifier: BSD-2-Clause-Patent
#

import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXTRAS = os.environ.get("EXTRAS_DIR",
                        os.path.join(ROOT, "third_party", "edk2-extras"))
SCRIPT = os.path.join(EXTRAS, "scripts", "gen-zh-hans-font.py")

if not os.path.isfile(SCRIPT):
    sys.exit("error: %s missing; run: git submodule update --init "
             "third_party/edk2-extras" % SCRIPT)

args = sys.argv[1:]
if args and args[0] in ("check", "generate"):
    args = [args[0], "--root", ROOT] + args[1:]
os.execv(sys.executable, [sys.executable, SCRIPT] + args)
