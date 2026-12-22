#!/usr/bin/env python3
"""The CPU operating points, in every place that states them.

    check_tables.py [rk3576.dtsi]

BL31's tables (rk3576_cppc_core.h) against the performance levels of the
_CPC tables (RK3576Cppc.h) and, given mainline's rk3576.dtsi, against its
cluster0_opp_table and cluster1_opp_table.
"""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
CORE = 'tfa/files/plat/rockchip/rk3576/drivers/cppc/rk3576_cppc_core.h'
CPPC = 'Silicon/Rockchip/RK3576/Include/RK3576Cppc.h'
errors = []


def expect(what, got, want):
    if got != want:
        errors.append(f'{what}: {got}, expected {want}')


def read(path):
    with open(path, encoding='utf-8') as f:
        return f.read()


core = read(os.path.join(ROOT, CORE))
tables = {}
for name in ('lit', 'big'):
    body = re.search(r'cppc_opps_%s\[\] = \{(.*?)\n\};' % name, core, re.S).group(1)
    tables[name] = [(int(a), int(b)) for a, b in
                    re.findall(r'\{\s*(\d+),\s*(\d+)\s*\}', body)]
    assert tables[name]

cppc = read(os.path.join(ROOT, CPPC))
defs = {k: int(v) for k, v in re.findall(r'#define (CPPC_\w+_MHZ)\s+(\d+)', cppc)}
for name in ('lit', 'big'):
    n = name.upper()
    rates = [m for m, _ in tables[name]]
    expect(f'CPPC_{n}_LOWEST_MHZ', defs[f'CPPC_{n}_LOWEST_MHZ'], rates[0])
    expect(f'CPPC_{n}_MAX_MHZ', defs[f'CPPC_{n}_MAX_MHZ'], rates[-1])
    if defs['CPPC_DEFAULT_MHZ'] not in rates:
        errors.append(f'CPPC_DEFAULT_MHZ is not a point of the {name} table')

if len(sys.argv) > 1:
    dtsi = read(sys.argv[1])
    for name, label in (('lit', 'cluster0_opp_table'), ('big', 'cluster1_opp_table')):
        body = re.search(label + r': [\w-]+ \{(.*?)\n\t\};', dtsi, re.S).group(1)
        points = []
        for hz, target, low, high in re.findall(
                r'opp-hz = /bits/ 64 <(\d+)>;\s*opp-microvolt = <(\d+) (\d+) (\d+)>', body):
            points.append((int(hz) // 1000000, int(target)))
            expect(f'{label} {hz} min', int(low), int(target))
            expect(f'{label} {hz} max', int(high), 950000)
        expect(f'{name} against {label}', tables[name],
               [p for p in points if p[0] >= tables[name][0][0]])
    print('tables match', sys.argv[1])

for e in errors:
    print('FAIL', e)
if errors:
    sys.exit(1)
print('check_tables: ok')
