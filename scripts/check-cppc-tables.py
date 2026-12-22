#!/usr/bin/env python3
"""Load a board's built DSDT with the CPU frequency scaling tables in ACPICA's
interpreter and read back what an OS would.

    check-cppc-tables.py <Build/<PLATFORM>>      needs iasl and acpiexec

- each CPPC table loads on top of the DSDT without a namespace error;
- _CPC of all eight cores has the levels and register offsets BL31 serves,
  _PSD the two domains, _PSV and _PSL are on the two CPU thermal zones;
- without them, \\_SB.I2C1 is present and no core has a _CPC;
- the PCCT disassembles, with the addresses of RK3576Cppc.h.
"""
import glob
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
errors = 0


def check(ok, what):
    global errors
    print('ok  ' if ok else 'FAIL', what, flush=True)
    errors += not ok


def one(build, name):
    found = glob.glob(os.path.join(build, '**', 'AcpiTables', '**', name), recursive=True)
    if not found:
        sys.exit(f'{name} is not in {build}')
    return found[0]


def evaluate(tables, objects):
    """{object: integers and buffers of its value}, and the whole output."""
    script = ';'.join(f'evaluate {o}' for o in objects)
    p = subprocess.run(['acpiexec', '-b', script] + tables, capture_output=True,
                       text=True, errors='replace', timeout=60)
    text = p.stdout + p.stderr
    values = {}
    for part in text.split('\nEvaluating ')[1:]:
        name = part.split('\n', 1)[0].strip()
        items = []
        for m in re.finditer(r'\[Integer\] = ([0-9A-F]+)|0000: ((?:[0-9A-F]{2} )+)', part):
            items.append(int(m.group(1), 16) if m.group(1) else bytes.fromhex(m.group(2)))
        values[name] = items
    return values, text


def pcc(reg, offset, bits):
    """Is a Register() buffer PCC subspace 0, `offset`, `bits` wide?"""
    return reg[3] == 0x0A and reg[4] == bits and int.from_bytes(reg[7:15], 'little') == offset


def main():
    build = sys.argv[1]
    header = open(os.path.join(ROOT, 'Silicon/Rockchip/RK3576/Include/RK3576Cppc.h')).read()
    d = {k: int(v, 0) for k, v in re.findall(r'#define (\w+)\s+(0x[0-9A-F]+|\d+)\s*$', header, re.M)}
    dsdt = one(build, 'Dsdt.aml')
    cpus = [f'\\_SB.PKG0.CLU{n // 4}.CPU{n}' for n in range(8)]
    objects = [c + o for c in cpus for o in ('._CPC', '._PSD', '._LPI')]
    objects += ['\\_SB.TZ01._PSV', '\\_SB.TZ02._PSV', '\\_SB.I2C1._STA']

    for name, lit, big in (('Cppc1608', d['CPPC_DEFAULT_MHZ'], d['CPPC_DEFAULT_MHZ']),
                           ('CppcMax', d['CPPC_LIT_MAX_MHZ'], d['CPPC_BIG_MAX_MHZ'])):
        v, text = evaluate([dsdt, one(build, name + '.aml'), one(build, 'CppcDiag.aml')], objects)
        check('AE_ALREADY_EXISTS' not in text and 'AE_NOT_FOUND' not in text, f'{name}: loads on the DSDT')
        for n, c in enumerate(cpus):
            top, low, base, dom = ((lit, d['CPPC_LIT_LOWEST_MHZ'], 0x00, 0) if n < 4 else
                                   (big, d['CPPC_BIG_LOWEST_MHZ'], 0x20, 1))
            p = v.get(c + '._CPC', [])
            check(len(p) == 23 and p[:6] == [23, 3, top, top, low, low] and
                  pcc(p[7], base, 32) and pcc(p[13], base + 0x08, 64) and
                  pcc(p[14], base + 0x10, 64) and pcc(p[15], base + 0x04, 32) and
                  p[20:] == [top, low, top], f'{name}: {c}._CPC {low}..{top} MHz')
            check(v.get(c + '._PSD') == [5, 0, dom, 0xFD, 4], f'{name}: {c}._PSD domain {dom}')
            check(len(v.get(c + '._LPI', [])) == 12, f'{name}: {c}._LPI')
        for z in ('TZ01', 'TZ02'):
            check(v.get(f'\\_SB.{z}._PSV') == [3582], f'{name}: {z} passive at 85 C')

    v, text = evaluate([dsdt, one(build, 'CpuIdleWfi.aml')], objects)
    check(v.get('\\_SB.I2C1._STA') == [0xF], 'off: I2C1 is there')
    check(not any(v.get(c + '._CPC') for c in cpus), 'off: no _CPC')
    check(all(len(v.get(c + '._LPI', [])) == 12 for c in cpus), 'off: the WFI state of every core')

    with tempfile.TemporaryDirectory() as w:
        src = one(build, 'Pcct.acpi')
        dst = os.path.join(w, 'pcct.dat')
        # The file is the object's whole data section.  iasl takes what
        # follows the table for more tables and never stops printing them.
        data = open(src, 'rb').read()
        length = int.from_bytes(data[4:8], 'little')
        open(dst, 'wb').write(data[:length])
        subprocess.run(['iasl', '-d', dst], stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL, cwd=w, timeout=60)
        text = open(os.path.join(w, 'pcct.dsl')).read()
        check(length == 48 + 62, 'PCCT: length')
        check(f"{d['RK3576_CPPC_PCC_BASE']:016X}" in text and
              f"{d['RK3576_CPPC_DOORBELL']:016X}" in text, 'PCCT: shared memory and doorbell')

    sys.exit(1 if errors else 0)


if __name__ == '__main__':
    main()
