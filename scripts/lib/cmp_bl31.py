#!/usr/bin/env python3
"""Compare the loadable segments of two BL31 ELF files (what the FIT carries).

    cmp_bl31.py <a.elf> <b.elf>

Prints each segment; exits 1 when an address, a size or a byte differs.
"""
import sys

from elftools.elf.elffile import ELFFile


def segments(path):
    with open(path, 'rb') as f:
        return [(s['p_paddr'], s['p_memsz'], s.data())
                for s in ELFFile(f).iter_segments() if s['p_type'] == 'PT_LOAD']


def main():
    a, b = segments(sys.argv[1]), segments(sys.argv[2])
    same = len(a) == len(b)
    for (pa, ma, da), (pb, mb, db) in zip(a, b):
        diff = sum(x != y for x, y in zip(da, db)) + abs(len(da) - len(db))
        print(f'{pa:#x}: {len(da):#x} in {ma:#x} | {pb:#x}: {len(db):#x} in {mb:#x}'
              f' | {diff} bytes differ')
        same = same and (pa, ma, da) == (pb, mb, db)
    print('identical' if same else 'different')
    return 0 if same else 1


if __name__ == '__main__':
    sys.exit(main())
