#!/usr/bin/env python3
# Checks SafeWrite.c against every case of safe-write-order.json.
# usage: vec_test.py VEC_TEST_BINARY safe-write-order.json
import json, subprocess, sys

exe, path = sys.argv[1], sys.argv[2]
bad = 0
cases = json.load(open(path))['cases']
for case in cases:
    lines = ['unit %d' % case['unit']]
    names = []
    for r in case['regions']:
        keep = r.get('keep', [])
        assert len(keep) <= 1, 'one kept run per region'
        k = keep[0] if keep else [0, 0]
        d = r.get('differ', [])
        lines.append('R %d %d %d %d %d %d %d %s' % (
            r['lba'], r['sectors'], r.get('markOnMedium') == 'zero', bool(r.get('clear')),
            k[0], k[1], len(d), ' '.join('%d %d' % (a, c) for a, c in d)))
        names.append(r['name'])
    out = subprocess.run([exe], input='\n'.join(lines) + '\n', capture_output=True, text=True)
    got = []
    for l in out.stdout.split('\n'):
        f = l.split()
        if not f:
            continue
        if f[0] == 'flush':
            got.append(dict(do='flush', region=names[int(f[1])]))
        elif f[0] in ('zero', 'write'):
            got.append(dict(do=f[0], lba=int(f[1]), sectors=int(f[2]), region=names[int(f[3])]))
        else:
            got.append(dict(do='error'))
    ok = got == case['steps'] and out.returncode == 0
    bad += not ok
    print('%s  %s' % ('ok  ' if ok else 'FAIL', case['name']))
    if not ok:
        for a, b in zip(got + [None] * 99, case['steps'] + [None] * 99):
            if a != b:
                print('   got ', a, '\n   want', b)
                break
print('%d of %d cases match' % (len(cases) - bad, len(cases)))
sys.exit(1 if bad else 0)
