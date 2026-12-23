#!/usr/bin/env python3
# acpi.py - build every board's ACPI tables with the host's gcc and iasl, and
# compare what they say with the lists kept in ref/. No EDK2 build, no board.
#
#   acpi.py check  [board ...]    compile, look for mistakes, compare (CI)
#   acpi.py update [board ...]    write ref/<board>.txt again, then read the diff
#   acpi.py drivers <board-ids.tsv>
#                                 compare ref/ with the list of devices the
#                                 Windows driver package goes by (woa-rockchip,
#                                 tools/rk3576-drivers/board-ids.tsv)
#
#   acpi.py headers               print where the EDK2 headers are (host tests)
#   acpi.py pcds <board>          print the board's PCDs as C (host tests)
#
# What it finds:
#   - a table that iasl or gcc does not take
#   - a device, ID, address, interrupt or _STA that changed: the diff against
#     ref/<board>.txt shows it, and the commit has to change that file too
#   - two devices of a board with the same _HID and _UID, or register windows
#     that overlap without being the same
#   - DBG2 naming a device the DSDT does not have
#   - an _HID that ids.txt does not know: say there who drives it
#
# The addresses that the firmware patches at boot are the ones in the source.
# Needs gcc, iasl (package acpica-tools) and the MdePkg headers of EDK2, which
# it fetches (about 5 MB) into ~/.cache unless EDK2_DIR names a tree.
#
# SPDX-License-Identifier: BSD-2-Clause-Patent

import concurrent.futures
import difflib
import glob
import os
import re
import subprocess
import sys
import tempfile
import tomllib

import dsc

HERE = os.path.dirname(os.path.abspath(__file__))


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, errors='replace', **kw)


def edk2_headers(commit):
    if os.environ.get('EDK2_DIR'):
        return os.environ['EDK2_DIR']
    d = os.path.join(os.path.expanduser('~/.cache/fwcheck'), 'edk2-' + commit[:12])
    if not os.path.isdir(os.path.join(d, 'MdePkg', 'Include')):
        os.makedirs(d, exist_ok=True)
        for c in (['init', '-q'],
                  ['sparse-checkout', 'set', '--no-cone', '/*/*.dec', '/MdePkg/Include/', '/ArmPkg/Include/',
                   '/MdeModulePkg/Include/', '/EmbeddedPkg/Include/', '/ArmPlatformPkg/Include/', '/NetworkPkg/Include/', '/EmbeddedPkg/Library/TimeBaseLib/'],
                  ['fetch', '-q', '--depth=1', '--filter=blob:none', 'https://github.com/tianocore/edk2', commit],
                  ['-c', 'remote.origin.url=https://github.com/tianocore/edk2',
                   '-c', 'remote.origin.promisor=true', 'checkout', '-q', 'FETCH_HEAD']):
            r = run(['git', '-C', d] + c)
            if r.returncode:
                sys.exit(f'fetching the EDK2 headers: {r.stderr}')
    return d


class Board:
    def __init__(self, name, cfg, top, edk2):
        self.name, self.problems = name, []
        self.roots = [os.path.join(top, r) for r in cfg['roots']]
        self.dsc = dsc.Dsc(os.path.join(top, (cfg['boards'] | cfg.get('more_boards', {}))[name]), self.roots + [edk2])
        self.pcds = dsc.build_values(self.dsc, dsc.dec_defaults(self.roots + [edk2]))
        inf = [m for m in self.dsc.modules if 'AcpiTables' in m]
        inf = [m for m in inf if not m.endswith('AcpiPlatformDxe.inf')]
        if len(inf) != 1:
            sys.exit(f'{name}: want one AcpiTables INF in the DSC, found {inf}')
        self.inf = self.find(inf[0])
        self.dir = os.path.dirname(self.inf)
        text, defs = open(self.inf, encoding='utf-8').read(), {}
        for m in re.finditer(r'^\s*(?:DEFINE\s+)?(\w+)\s*=\s*(\S+)', text, re.M):
            defs.setdefault(m[1], m[2])
        self.sources, section = [], ''
        for line in map(dsc.strip, text.splitlines()):
            if line.startswith('['):
                section = line.lower()
            elif section.startswith('[sources') and line:
                self.sources.append(self.find(re.sub(r'\$\((\w+)\)', lambda m: defs.get(m[1], m[0]), line.split('|')[0].strip())))
        self.common = sorted({os.path.dirname(s) for s in self.sources})
        self.inc = [self.dir] + self.common
        for r in self.roots:
            self.inc += sorted(p for p in glob.glob(os.path.join(r, '**', 'Include'), recursive=True))
        self.inc += [os.path.join(edk2, p, 'Include') for p in
                     ('MdePkg', 'MdeModulePkg', 'ArmPkg', 'ArmPlatformPkg', 'EmbeddedPkg')]
        self.inc.append(os.path.join(edk2, 'MdePkg', 'Include', 'AArch64'))

    def find(self, name):
        for d in ([os.path.dirname(self.inf)] if hasattr(self, 'inf') else []) + self.roots:
            p = os.path.normpath(os.path.join(d, name))
            if os.path.isfile(p):
                return p
        sys.exit(f'{self.name}: no file {name}')

    def pcd_header(self, path):
        with open(path, 'w') as f:
            for k, v in sorted(self.pcds.items()):
                f.write(f'#define _PCD_VALUE_{k} {v:#x}\n')
                for w in ('8', '16', '32', '64', 'BOOL'):
                    f.write(f'#define _PCD_GET_MODE_{w}_{k} {v:#x}\n')

    def asl(self, path):
        """The file with its ASL include ("x.asl") lines replaced."""
        out = [f'#line 1 "{path}"']
        for n, line in enumerate(open(path, encoding='utf-8', errors='replace').read().splitlines(), 1):
            m = re.match(r'\s*include\s*\(?\s*"([^"]+)"', line, re.I)
            if m and not line.lstrip().startswith('#'):
                hit = [p for d in [os.path.dirname(path)] + self.inc if os.path.isfile(p := os.path.join(d, m[1]))]
                if not hit:
                    self.problems.append(f'{path}:{n}: no {m[1]}')
                    continue
                out += [self.asl(hit[0]), f'#line {n + 1} "{path}"']
            else:
                out.append(line)
        return '\n'.join(out)

    def compile_asl(self, src, tmp):
        """-> the path of the .aml, or None."""
        base = os.path.join(tmp, os.path.basename(src)[:-4])
        text, headers = self.asl(src), []

        def header(m):
            headers.append(m[1])
            return ''
        # A header of C declarations is only wanted for its #defines.
        text = re.sub(r'^\s*#\s*include\s*[<"]([^>"]+\.h)[>"].*$', header, text, flags=re.M)
        cmd = ['gcc', '-E', '-x', 'assembler-with-cpp', '-ffreestanding', '-w', '-include', os.path.join(tmp, 'pcd.h')]
        for h in dict.fromkeys(['Uefi.h', 'Library/PcdLib.h'] + headers):   # the first two: AutoGen.h
            cmd += ['-imacros', h]
        r = run(cmd + ['-I' + d for d in self.inc] + ['-'], input=text)
        if r.returncode:
            self.problems.append(f'{src}: {r.stderr.strip()}')
            return None
        # What gcc says about its own headers is not ASL.
        lines = [re.sub(r'^# (\d+) ("[^"]+").*', r'#line \1 \2', l) for l in r.stdout.splitlines()
                 if not re.match(r'# \d+ "<', l) and not l.startswith('#pragma')]
        # ASL has no 0x1000ULL; EDK2's Trim takes the letters off too.
        lines = [re.sub(r'\b(0[xX][0-9a-fA-F]+|\d+)(?:U?LL?|U)\b', r'\1', l) for l in lines]
        with open(base + '.i', 'w') as f:
            f.write('\n'.join(lines) + '\n')
        r = run(['iasl', '-ve', '-p', base, base + '.i'])
        if r.returncode:
            self.problems.append(f'{src}: iasl\n{(r.stdout + r.stderr).strip()}')
            return None
        return base + '.aml'

    def compile_c(self, src, tmp):
        """A table in C (.aslc): build it for the host and have it write itself."""
        base = os.path.join(tmp, os.path.basename(src)[:-5])
        with open(base + '_main.c', 'w') as f:
            f.write(f'''#include <Uefi.h>
#include <Library/PcdLib.h>
#include "{src}"
#include <IndustryStandard/Acpi.h>
extern int write (int, const void *, unsigned long);
int main (void) {{
  EFI_ACPI_DESCRIPTION_HEADER *t = ReferenceAcpiTable;
  UINT8 sum = 0; UINT32 i;
  t->Checksum = 0;
  for (i = 0; i < t->Length; i++) sum += ((UINT8 *)t)[i];
  t->Checksum = (UINT8)(0 - sum);
  return write (1, t, t->Length) != (int)t->Length;
}}
''')
        r = run(['gcc', '-w', '-O0', '-fshort-wchar', '-fno-builtin', '-std=gnu11', '-include', os.path.join(tmp, 'pcd.h')]
                + ['-I' + d for d in self.inc] + ['-o', base + '.exe', base + '_main.c'])
        if r.returncode:
            self.problems.append(f'{src}: {r.stderr.strip()}')
            return None
        r = subprocess.run([base + '.exe'], capture_output=True)
        if r.returncode:
            self.problems.append(f'{src}: the table did not write itself')
            return None
        with open(base + '.aml', 'wb') as f:
            f.write(r.stdout)
        return base + '.aml'

    def build(self):
        """-> [(source name, disassembly)]"""
        out = []
        with tempfile.TemporaryDirectory() as tmp:
            self.pcd_header(os.path.join(tmp, 'pcd.h'))
            for s in self.sources:
                if s.endswith('.asl'):
                    aml = self.compile_asl(s, tmp)
                elif s.endswith('.aslc'):
                    aml = self.compile_c(s, tmp)
                else:
                    continue
                if not aml:
                    continue
                r = run(['iasl', '-d', aml], cwd=tmp)
                dsl = aml[:-4] + '.dsl'
                if r.returncode or not os.path.exists(dsl):
                    self.problems.append(f'{s}: iasl cannot read it back\n{r.stderr.strip()}')
                    continue
                out.append((os.path.basename(s), open(dsl, encoding='utf-8', errors='replace').read()))
        return out


def devices(dsl):
    """[{path, hid, cid, uid, sta, mem: [(base, size)], irq: [(n, how)]}]"""
    found, stack, pending = [], [], None
    lines = [re.sub(r'//.*', '', l).strip() for l in re.sub(r'/\*.*?\*/', '', dsl, flags=re.S).splitlines()]
    i = 0
    while i < len(lines):
        l = lines[i]
        m = re.match(r'(Device|Scope|Processor|PowerResource|ThermalZone)\s*\(([\\^\w.]+)', l)
        if m:
            pending = (m[1], m[2])
        if l.startswith('{') or l.endswith('{'):
            if pending:
                kind, name = pending
                up = next((s['path'] for s in reversed(stack) if s), '')
                path = name.lstrip('\\') if name.startswith('\\') else (up + '.' + name if up else name)
                node = {'path': path, 'hid': '', 'cid': '', 'uid': '', 'sta': '', 'mem': [], 'irq': [], 'on': []}
                if kind == 'Device':
                    found.append(node)
                stack.append(node)
                pending = None
            else:
                stack.append(None)
        cur = next((s for s in reversed(stack) if s), None)
        if cur:
            m = re.match(r'Name \(_(HID|CID|UID|STA), (.*?)\)?\s*$', l)
            if m:
                v = re.sub(r'^EisaId \("(\w+)"\)?$', r'\1', m[2].strip()).strip('"')
                if v.startswith('Package'):
                    j = next(k for k in range(i, len(lines)) if lines[k].startswith('}'))
                    v = ','.join(re.findall(r'"(\w+)"', ' '.join(lines[i + 1:j])))
                cur[m[1].lower()] = {'Zero': '0', 'One': '1'}.get(v, str(int(v, 16)) if re.fullmatch(r'0x[0-9A-F]+', v) else v)
            m = re.match(r'(I2cSerialBusV2|SpiSerialBusV2|GpioInt|GpioIo|UartSerialBusV2) \(', l)
            if m:
                body = ' '.join(lines[i:i + 8])
                on = re.search(r'"([^"]+)"', body)
                pin = re.search(r'\{\s*(?:// .*)?(0x[0-9A-F]+)', body)
                what = m[1].replace('SerialBusV2', '').lower()
                if pin and what.startswith('gpio'):
                    how = ' '.join(x for x in ('Edge', 'Level', 'ActiveLow', 'ActiveHigh', 'PullUp', 'PullDown', 'PullNone')
                                   if re.search(r'\b' + x + r'\b', body.split('{')[0]))
                    cur['on'].append(f'{what} {on[1].lstrip(chr(92)) if on else ""} pin {int(pin[1], 16)} {how}'.rstrip())
                else:
                    n = [int(x, 16) for x in re.findall(r'0x[0-9A-F]+', body)][:2]
                    cur['on'].append(f'{what} {on[1].lstrip(chr(92)) if on else ""} ' + (f'at {n[0]:#x} {n[1]} Hz' if what == 'i2c' else f'{n[0]}'))
            if l.startswith('Memory32Fixed'):
                nums = [int(x, 16) for x in re.findall(r'0x[0-9A-F]+', ' '.join(lines[i:i + 4]))][:2]
                if len(nums) == 2:
                    cur['mem'].append(tuple(nums))
            if l.startswith('Interrupt ('):
                j = next(k for k in range(i, len(lines)) if lines[k].startswith('}'))
                body = ' '.join(lines[i + 1:j])
                how = 'shared' if 'Shared' in l else 'exclusive'
                how = ('edge ' if 'Edge' in l else 'level ') + how
                cur['irq'] += [(int(x, 16), how) for x in re.findall(r'0x[0-9A-F]+', body.split('{')[-1])]
                i = j
                l = '}?'
        if re.match(r'\}', l) and l != '}?' and stack:
            stack.pop()
        i += 1
    return found


def fields(dsl):
    """A data table's fields that are not zero, one line per structure."""
    skip = re.compile(r'Checksum|Asl Compiler|Oem|OEM|Table Length|Creator|Signature|Reserved|SPE |TRBE ')
    head = re.compile(r'Subtable Type|Register Region|Watchdog Action|.*\[Generic Address Structure\]')
    out = ['']
    for l in dsl.splitlines():
        m = re.match(r'\[[^\]]*\]\s+(.+?) : (.+)$', l)
        if not m or skip.search(m[1]):
            continue
        name, value = m[1].strip(), re.sub(r'\s*\[(?!Generic Interrupt|Generic Timer).*?\]', '', m[2]).strip()
        if head.match(name) or 'Generic Address Structure' in m[2] or name in ('Base Address', 'Private Resource') and name in out[-1]:
            out.append('')
        if value and not re.fullmatch(r'0+', value):
            out[-1] += f'  {name}={value}'
    return [l for l in out if l]


def listing(board, tables, ids):
    out = [f'# {board.name}: what its ACPI tables say, as built from the source.',
           '# Made by "acpi.py update", compared by "acpi.py check". Do not edit by hand.']
    seen, windows, names, dbg2 = {}, [], set(), ''
    for src, dsl in tables:
        out += ['', f'[{src}]']
        if src.endswith('.aslc'):
            out += fields(dsl)
            m = re.search(r'Namepath : "([^"]+)"|Namespace String : "([^"]+)"|Namepath : (\S+)', dsl)
            dbg2 = next((g for g in m.groups() if g), '') if m and src.startswith('Dbg2') else dbg2
            continue
        for d in devices(dsl):
            line = d['path']
            names.add(d['path'].replace('_SB_', '_SB'))   # \_SB_ is \_SB
            for k in ('hid', 'cid', 'uid', 'sta'):
                if d[k]:
                    line += f' {k}={d[k]}'
            out.append(line)
            out += [f'  mem {b:#010x} +{s:#x}' for b, s in d['mem']]
            out += [f'  irq {n} {how}' for n, how in d['irq']] + ['  ' + x for x in d['on']]
            # Two tables of which only one is installed (a board's own and the
            # common one) may describe the same device, so only one table at
            # a time is searched for doubles.
            if d['hid']:
                key = (src, d['hid'], d['uid'])
                if key in seen:
                    board.problems.append(f'{board.name}: {d["path"]} and {seen[key]} are both {d["hid"]} with _UID {d["uid"] or "missing"}')
                seen[key] = d['path']
                if ids is not None and d['hid'] not in ids:
                    board.problems.append(f'{board.name}: {d["path"]} has _HID {d["hid"]}, which ids.txt does not list')
            for b, s in d['mem']:
                for path, src2, b2, s2 in windows:
                    if src2 == src and path != d['path'] and (b, s) != (b2, s2) and b < b2 + s2 and b2 < b + s:
                        board.problems.append(f'{board.name}: registers of {d["path"]} ({b:#x} +{s:#x}) and {path} ({b2:#x} +{s2:#x}) overlap')
                windows.append((d['path'], src, b, s))
    if dbg2 and dbg2 != '.' and dbg2.lstrip('\\').replace('_SB_', '_SB') not in names:
        board.problems.append(f'{board.name}: DBG2 names {dbg2}, which no table declares')
    return out


def read_ids(path):
    """{_HID: who drives it} of ids.txt."""
    out = {}
    for n, l in enumerate(open(path, encoding='utf-8'), 1):
        l = l.split('#')[0].strip()
        if l:
            p = l.split(None, 1)
            if len(p) != 2:
                sys.exit(f'ids.txt line {n}: want an _HID and who drives it')
            out[p[0]] = p[1]
    return out


def drivers(cfg, table):
    """Devices without a driver on a board, and drivers without a device."""
    ids, problems = read_ids(os.path.join(HERE, 'ids.txt')), []
    for name, board in cfg['driver_boards'].items():
        with open(os.path.join(HERE, 'ref', name + '.txt'), encoding='utf-8') as f:
            have = set(re.findall(r' hid=(\w+)', f.read()))
        rows = [l.split() for l in open(table, encoding='utf-8') if l.strip() and not l.startswith('#')]
        want = {r[1][5:] for r in rows if board in r[0].split(',') and r[1].startswith('ACPI\\')}
        problems += [f'{name}: the firmware has {i} ({ids[i]}), board-ids.tsv has no line for {board}'
                     for i in sorted(have - want) if ids.get(i, '').startswith('woa')]
        problems += [f'{name}: board-ids.tsv has a driver for {i}, the firmware has no such device'
                     for i in sorted(want - have)]
    bad = [p for p in problems if not any(re.search(k['what'], p) for k in cfg.get('known', []))]
    for p in problems:
        print((('::error::' if os.environ.get('CI') else 'ERROR ') if p in bad else 'known: ') + p)
    print(f'{len(cfg["driver_boards"])} boards against {os.path.basename(table)}, {len(bad)} problems')
    return bool(bad)


def one(args):
    mode, name, cfg, top, edk2 = args
    b = Board(name, cfg, top, edk2)
    text = '\n'.join(listing(b, b.build(), read_ids(os.path.join(HERE, 'ids.txt')) if mode == 'check' else None)) + '\n'
    ref = os.path.join(HERE, 'ref', name + '.txt')
    kept = name in cfg['boards']    # more_boards are only compiled and searched
    problems = [p for p in b.problems if not any(re.search(k['what'], p) for k in cfg.get('known', []))]
    known = len(b.problems) - len(problems)
    if not kept:
        return name, problems, '', known
    if mode == 'update':
        os.makedirs(os.path.dirname(ref), exist_ok=True)
        with open(ref, 'w', encoding='utf-8') as f:
            f.write(text)
        return name, problems, '', known
    old = open(ref, encoding='utf-8').read() if os.path.exists(ref) else ''
    diff = ''.join(difflib.unified_diff(old.splitlines(True), text.splitlines(True), f'ref/{name}.txt', 'the source', n=2))
    return name, problems, diff, known


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ('check', 'update', 'drivers', 'headers', 'pcds') or (sys.argv[1] == 'drivers' and len(sys.argv) != 3):
        sys.exit('usage: acpi.py check|update [board ...]\n       acpi.py drivers <board-ids.tsv>')
    with open(os.path.join(HERE, 'config.toml'), 'rb') as f:
        cfg = tomllib.load(f)
    top = os.path.normpath(os.path.join(HERE, cfg['top']))
    if sys.argv[1] == 'drivers':
        sys.exit(drivers(cfg, sys.argv[2]))
    edk2 = edk2_headers(cfg['edk2'])
    if sys.argv[1] == 'headers':
        print(edk2)
        return
    if sys.argv[1] == 'pcds':
        Board(sys.argv[2], cfg, top, edk2).pcd_header('/dev/stdout')
        return
    names = sys.argv[2:] or list(cfg['boards']) + (list(cfg.get('more_boards', {})) if sys.argv[1] == 'check' else [])
    bad = 0
    with concurrent.futures.ProcessPoolExecutor(int(os.environ.get('JOBS', '2'))) as pool:
        for name, problems, diff, known in pool.map(one, [(sys.argv[1], n, cfg, top, edk2) for n in names]):
            for p in problems:
                print(('::error::' if os.environ.get('CI') else 'ERROR ') + p.replace('\n', '\n  '))
            if diff:
                print(f'{name}: the tables are not what ref/{name}.txt says:\n{diff}')
            bad += bool(problems or diff)
            print(f'{name}: {"FAIL" if problems or diff else "ok"}' + (f' ({known} known, config.toml)' if known else ''))
    if bad:
        sys.exit('If the change is meant, run "acpi.py update" and commit ref/ with it.' if sys.argv[1] == 'check' else 1)


if __name__ == '__main__':
    main()
