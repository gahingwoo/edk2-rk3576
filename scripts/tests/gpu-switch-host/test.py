#!/usr/bin/env python3
"""
"Windows graphics driver" off, on every board's real DSDT: the display and
the GPU get _STA 0, one byte each, and nothing else in the table changes.
With the option on, the firmware does not touch the table.

SPDX-License-Identifier: BSD-2-Clause-Patent
"""
import os
import re
import subprocess
import sys
import tempfile
import tomllib

HERE = os.path.dirname(os.path.abspath(__file__))
FWCHECK = os.path.join(HERE, '..', 'fwcheck')
sys.dont_write_bytecode = True
sys.path.insert(0, FWCHECK)
import acpi                                                     # noqa: E402

DEVICES = sys.argv[1:]


def hide(aml, out, names):
    return subprocess.run([os.path.join(HERE, 'gpu-switch-host'), aml, out, *names],
                          stdout=subprocess.DEVNULL).returncode


def stas(aml, tmp):
    """{device: its _STA}, as iasl reads the table."""
    dsl = os.path.join(tmp, 'out.dsl')
    subprocess.run(['iasl', '-p', dsl[:-4], '-d', aml], check=True, capture_output=True)
    text = open(dsl, encoding='utf-8', errors='replace').read()
    found = {}
    for m in re.finditer(r'Device \((\w+)\)(.*?)(?=Device \(|\Z)', text, re.S):
        s = re.search(r'Name \(_STA, (\w+)\)|Method \(_STA,[^{]*\{\s*Return \((\w+)\)', m[2])
        found.setdefault(m[1], []).append((s[1] or s[2]) if s else None)
    return found


def check(name, cfg, top, edk2, tmp):
    board = acpi.Board(name, cfg, top, edk2)
    board.pcd_header(os.path.join(tmp, 'pcd.h'))
    source = next(s for s in board.sources if os.path.basename(s) == 'Dsdt.asl')
    aml = board.compile_asl(source, tmp)
    assert aml, board.problems
    old, before = open(aml, 'rb').read(), stas(aml, tmp)
    if DEVICES[-1] not in before:
        assert hide(aml, aml + '.off', DEVICES[-1:]) == 1
        assert open(aml + '.off', 'rb').read() == old
        return 'has no GPU device'
    assert hide(aml, aml + '.off', DEVICES) == 0
    new = open(aml + '.off', 'rb').read()
    changed = [i for i in range(len(old)) if old[i] != new[i]]
    assert len(old) == len(new) and len(changed) == len(DEVICES), changed
    assert all(old[i] == 0x0F and new[i] == 0 for i in changed), changed
    after = stas(aml + '.off', tmp)
    for d in DEVICES:
        assert before.pop(d) == ['0x0F'] and after.pop(d) in (['0x00'], ['Zero']), d
    assert before == after
    # No device, and a table that ends in the middle: nothing happens.
    assert hide(aml, aml + '.x', ['NONE']) == 1 and open(aml + '.x', 'rb').read() == old
    for cut in range(changed[-1] - 40, changed[-1] + 1):
        with open(aml + '.cut', 'wb') as f:
            f.write(old[:cut])
        assert hide(aml + '.cut', aml + '.x', DEVICES[-1:]) == 1, cut
        assert open(aml + '.x', 'rb').read() == old[:cut], cut
    return ' and '.join(DEVICES) + ' hidden'


def main():
    with open(os.path.join(FWCHECK, 'config.toml'), 'rb') as f:
        cfg = tomllib.load(f)
    top = os.path.normpath(os.path.join(FWCHECK, cfg['top']))
    edk2 = acpi.edk2_headers(cfg['edk2'])
    seen = 0
    for name in cfg['boards']:
        with tempfile.TemporaryDirectory() as tmp:
            said = check(name, cfg, top, edk2, tmp)
        seen += 'hidden' in said
        print(f'{name}: {said}')
    assert seen, 'no board has the device'


main()
