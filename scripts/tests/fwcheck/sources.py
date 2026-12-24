#!/usr/bin/env python3
# sources.py - mistakes in the platform files and scripts that otherwise show
# up only after a long build, or only as "nobody changed anything, but the
# image is different". Reads text, takes a second.
#
#   sources.py
#
#   - a DSC includes a file that is not there
#   - a setup variable (PcdsDynamicHii) takes its default from another PCD that
#     the platform does not list in PcdsFixedAtBuild: build.py stops there with
#     error 3000, for every board that forgot it
#   - a build script or workflow fetches the newest state of another repository
#     instead of a fixed commit
#   - a Chinese string uses a character the firmware's font does not have, so
#     it would be drawn blank (gen-zh-hans-font.py check; needs the edk2-extras
#     submodule, and is left out without it)
#   - an .inf lists a source file that is not there
#   - two PCDs of one .dec have the same token (two branches took the next free
#     one): build.py stops there with error 3000
#
# SPDX-License-Identifier: BSD-2-Clause-Patent

import glob
import os
import re
import subprocess
import sys
import tomllib

import dsc

HERE = os.path.dirname(os.path.abspath(__file__))


def hii_defaults(name, d):
    """PCDs that other PCDs take their default from must be FixedAtBuild."""
    fixed = {p for section, _, p, _ in d.pcds if section.startswith('pcdsfixedatbuild')}
    for section, _, p, fields in d.pcds:
        if not section.startswith('pcdsdynamic'):
            continue
        for used in re.findall(r'\bg\w+Guid\.(Pcd\w+)', ' '.join(fields)):
            if used not in fixed:
                yield f'{name}: {p} takes its default from {used}, which the platform does not list in PcdsFixedAtBuild'


def inf_sources(root, path, top, elsewhere):
    """[Sources] of an .inf that do not exist. Macros are left alone."""
    section, defs = '', {}
    for raw in open(path, encoding='utf-8', errors='replace'):
        line = dsc.strip(raw)
        if line.startswith('['):
            section = line.lower()
            continue
        m = re.match(r'(?:DEFINE\s+)?(\w+)\s*=\s*(\S+)', line)
        if m and not section.startswith('[sources'):
            defs[m[1]] = m[2]
        if section.startswith('[sources') and line:
            f = re.sub(r'\$\((\w+)\)', lambda m: defs.get(m[1], m[0]), line.split('|')[0].strip())
            if '$(' in f or f.startswith(elsewhere):
                continue
            if not any(os.path.exists(os.path.join(d, f)) for d in (os.path.dirname(path), root, top)):
                yield f'{os.path.relpath(path, root)}: no source file {f}'


def tokens(root, path):
    """PCDs of one .dec with the same token space and token number."""
    seen = {}
    for raw in open(path, encoding='utf-8', errors='replace'):
        m = re.match(r'\s*(g\w+Guid)\.(\w+)\s*\|.*\|\s*(0x[0-9A-Fa-f]+)\s*$', dsc.strip(raw))
        if m and seen.setdefault((m[1], int(m[3], 16)), m[2]) != m[2]:
            yield f'{os.path.relpath(path, root)}: {m[2]} has the token {m[3]} of {seen[m[1], int(m[3], 16)]}'


# "git clone <url>" of the default branch, and a download of a moving branch.
CLONE = re.compile(r'\bgit\b[^\n|;&]*\bclone\b[^\n|;&]*')
MOVING = re.compile(r'https://\S*(?:raw\.githubusercontent\.com|/raw/|/archive/)\S*/(?:master|main|HEAD)[/.]\S*')


def moving(path, rel):
    """Fetches of whatever is newest. A clone is fine when the lines after it
    check a commit out."""
    lines = open(path, encoding='utf-8', errors='replace').read().replace('\\\n', '  ').splitlines()
    for n, line in enumerate(lines):
        if line.lstrip().startswith('#'):
            continue
        for m in MOVING.findall(line):
            yield f'{rel}: fetches the newest {m}'
        m = CLONE.search(line)
        if m and not re.search(r'(-b|--branch)[ =]', m[0]):
            after = '\n'.join(lines[n:n + 16])
            if not re.search(r'\b(checkout|fetch|reset)\b[^\n]*(COMMIT|\$\{?\w*(?:SHA|REF|PIN)|\b[0-9a-f]{12,40}\b)', after):
                yield f'{rel}: clones whatever is newest: {" ".join(m[0].split())[:110]}'


def glyphs(top, script):
    """Characters of our zh-Hans strings without a glyph."""
    path = os.path.join(top, script)
    # Part of the strings and the font may live in the edk2-extras submodule:
    # without it the answer would be wrong.
    empty = [d for d in ('edk2-extras', 'third_party/edk2-extras')
             if os.path.isdir(os.path.join(top, d)) and not os.listdir(os.path.join(top, d))]
    if empty or not os.path.exists(path):
        print(f'known: Chinese strings not checked: git submodule update --init --depth=1 {empty[0] if empty else "edk2-extras"}')
        return
    cmd = [sys.executable, path, 'check'] + (['--root', top] if 'edk2-extras' in script else [])
    r = subprocess.run(cmd, capture_output=True, text=True, cwd=top)
    if r.returncode:
        lines = [l for l in (r.stdout + r.stderr).splitlines() if l.strip()]
        yield from ('font: ' + l for l in lines if not l.startswith('zh-Hans check:'))


def main():
    with open(os.path.join(HERE, 'config.toml'), 'rb') as f:
        cfg = tomllib.load(f)
    top = os.path.normpath(os.path.join(HERE, cfg['top']))
    roots = [os.path.join(top, r) for r in cfg['roots']]
    problems, elsewhere = [], tuple(cfg.get('elsewhere', []))
    boards = cfg['boards'] | cfg.get('more_boards', {})
    for name, path in boards.items():
        d = dsc.Dsc(os.path.join(top, path), roots)
        problems += [f'{name}: no {m} to include' for m in d.missing if not m.startswith(elsewhere)]
        problems += hii_defaults(name, d)
    for r in roots:
        for p in glob.glob(os.path.join(r, 'Platform', '**', '*.inf'), recursive=True) \
                + glob.glob(os.path.join(r, 'Silicon', '**', '*.inf'), recursive=True):
            problems += inf_sources(r, p, top, elsewhere)
        for p in glob.glob(os.path.join(r, '**', '*.dec'), recursive=True):
            problems += tokens(r, p)
    for pattern in cfg.get('scripts', []):
        for p in sorted(glob.glob(os.path.join(top, pattern), recursive=True)):
            problems += moving(p, os.path.relpath(p, top))

    problems += glyphs(top, cfg['font'])

    bad = 0
    ci = bool(os.environ.get('CI'))
    for p in dict.fromkeys(problems):
        why = next((k['why'] for k in cfg.get('known', []) if re.search(k['what'], p)), None)
        if why:
            print(f'known: {p} ({why})')
        else:
            bad += 1
            print(('::error::' if ci else 'ERROR ') + p)
    print(f'{len(boards)} boards read, {bad} problems')
    sys.exit(bool(bad))


if __name__ == '__main__':
    main()
