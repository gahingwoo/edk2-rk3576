#!/usr/bin/env python3
# dsc.py - read an EDK2 platform description (.dsc, .dec, .inf) without EDK2.
#
# Only what the checks here need: !include, DEFINE, !if/!ifdef/!ifndef with
# ==, !=, &&, || and "not", and the PCD sections. A condition it cannot read
# counts as false.
#
# SPDX-License-Identifier: BSD-2-Clause-Patent

import glob
import os
import re

PCD = re.compile(r'^(g\w+)\.(Pcd\w+|\w+)\s*(?:\|\s*(.*))?$')


def strip(line):
    """The line without its comment; a # inside a string stays."""
    out, quoted = '', False
    for c in line:
        if c == '"':
            quoted = not quoted
        if c == '#' and not quoted:
            break
        out += c
    return out.strip()


class Dsc:
    """defines, and pcds: [(section, token space, name, value fields)]."""

    def __init__(self, path, roots, defines=None):
        self.roots = roots
        self.defines = {'TARGET': 'RELEASE', 'ARCH': 'AARCH64', **(defines or {})}
        self.pcds, self.modules, self.missing = [], [], []
        self.section = ''
        self._skip = []         # one [skipping now, a branch was taken] per !if
        self._read(path)

    def expand(self, text):
        return re.sub(r'\$\((\w+)\)', lambda m: self.defines.get(m[1], m[0]), text)

    def _find(self, name, here):
        for d in [here] + self.roots:
            p = os.path.normpath(os.path.join(d, name))
            if os.path.isfile(p):
                return p
        return None

    def _true(self, word, rest):
        if word in ('ifdef', 'ifndef'):
            m = re.match(r'\$\((\w+)\)|(\w+)', rest)
            known = bool(m) and (m[1] or m[2]) in self.defines
            return known == (word == 'ifdef')

        def term(t):
            t = t.strip().strip('()').strip()
            neg = re.match(r'(not\b|!)\s*', t, re.I)
            if neg:
                return not term(t[neg.end():])
            m = re.match(r'(.*?)\s*(==|!=)\s*(.*)$', t)
            if m:
                a, b = (x.strip().strip('"').upper() for x in (m[1], m[3]))
                return (a == b) == (m[2] == '==')
            return t.upper() in ('TRUE', '1')

        text = self.expand(rest)
        text = re.sub(r'\bor\b', '||', re.sub(r'\band\b', '&&', text, flags=re.I), flags=re.I)
        return any(all(term(t) for t in part.split('&&')) for part in text.split('||'))

    def _read(self, path):
        with open(path, encoding='utf-8', errors='replace') as f:
            lines = f.read().splitlines()
        for raw in lines:
            line = strip(raw)
            if not line:
                continue
            m = re.match(r'!(\w+)\s*(.*)', line)
            if m:
                word, rest = m[1].lower(), m[2]
                if word in ('if', 'ifdef', 'ifndef'):
                    off = any(s[0] for s in self._skip)
                    hit = not off and self._true(word, rest)
                    self._skip.append([not hit, hit or off])
                elif word == 'elseif' and self._skip:
                    s = self._skip[-1]
                    hit = not s[1] and self._true('if', rest)
                    s[0], s[1] = not hit, s[1] or hit
                elif word == 'else' and self._skip:
                    s = self._skip[-1]
                    s[0], s[1] = s[1], True
                elif word == 'endif' and self._skip:
                    self._skip.pop()
                elif word == 'include' and not any(s[0] for s in self._skip):
                    p = self._find(self.expand(rest), os.path.dirname(path))
                    if p:
                        self._read(p)
                    else:
                        self.missing.append(self.expand(rest))
                continue
            if any(s[0] for s in self._skip):
                continue
            if line.startswith('['):
                self.section = line.strip('[]').lower()
                continue
            m = re.match(r'DEFINE\s+(\w+)\s*=\s*(.*)', line)
            if m or (self.section == 'defines' and re.match(r'\w+\s*=', line)):
                k, _, v = (m[1], '', m[2]) if m else line.partition('=')
                self.defines[k.strip()] = self.expand(v.strip())
                continue
            line = self.expand(line)
            if self.section.startswith('pcds'):
                m = PCD.match(line)
                if m:
                    self.pcds.append((self.section, m[1], m[2], [x.strip() for x in (m[3] or '').split('|')]))
            elif re.match(r'\S+\.inf\b', line):
                self.modules.append(line.split()[0].rstrip('{'))


def dec_defaults(roots):
    """{name: default} of every PCD the packages below roots declare."""
    out = {}
    for r in roots:
        for p in glob.glob(os.path.join(r, '**', '*.dec'), recursive=True):
            with open(p, encoding='utf-8', errors='replace') as f:
                for line in f:
                    m = PCD.match(strip(line))
                    if m and m[3]:
                        out.setdefault(m[2], m[3].split('|')[0].strip())
    return out


def number(value, pcds, depth=0):
    """A PCD's value as an int, or None when it is a string or unknown."""
    v = re.sub(r'\bg\w+\.(\w+)', lambda m: str(number(pcds.get(m[1], ''), pcds, depth + 1)), value) if depth < 8 else ''
    v = {'TRUE': '1', 'FALSE': '0'}.get(v.upper(), v)
    v = re.sub(r'\b(0x[0-9a-fA-F]+|\d+)U?L*\b', r'\1', v)
    if not re.fullmatch(r'[0-9a-fA-Fx+*|&()<>~ -]+', v or 'none'):
        return None
    try:
        return int(eval(v, {'__builtins__': {}}))   # digits and operators only
    except (SyntaxError, TypeError, ValueError, NameError):
        return None


def build_values(dsc, dec):
    """{name: int} of what a module sees; a HII PCD counts with its default."""
    raw = dict(dec)
    for section, _, name, fields in dsc.pcds:
        if section.startswith('pcdsdynamichii') or section.startswith('pcdsdynamicexhii'):
            if len(fields) >= 4:
                raw[name] = fields[3]
        elif fields[0]:
            raw[name] = fields[0]
    return {k: n for k, v in raw.items() if (n := number(v, raw)) is not None}
