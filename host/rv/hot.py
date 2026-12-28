#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""hot.py [lines]: source lines of main/ with the instructions of the last host/rv/run.sh"""
import collections, glob, os, subprocess, sys
top = os.path.dirname(os.path.abspath(__file__)) + '/../../'; d = os.environ.get('O', top + 'work/rv') + '/'; bin_ = sorted(glob.glob(os.path.expanduser('~/.espressif/tools/riscv32-esp-elf/esp-15*/riscv32-esp-elf/bin/riscv32-esp-elf-')+'objdump'))[-1]
hist = {int(l.split()[0], 16): int(l.split()[1]) for l in open(d + 'rvsim.hist')}; n = collections.Counter(); cur = ''; ins = collections.Counter()
for l in subprocess.run([bin_, '-dl', '--no-show-raw-insn', d + 'bench.elf'], capture_output=True, text=True).stdout.splitlines():
    if '/main/' in l and '.c:' in l: cur = l.split('/')[-1].split(' ')[0]; continue
    try: k = hist.get(int(l.split(':')[0].strip(), 16), 0)
    except ValueError: continue
    n[cur] += k; ins[cur] += k > 0
all_ = sum(n.values()); print(all_, 'instructions')
for k, v in n.most_common(int(sys.argv[1]) if len(sys.argv) > 1 else 25):
    f, i = k.split(':') if ':' in k else ('', '0'); t = open(top + 'main/' + f).read().split('\n')[int(i) - 1].strip()[:150] if f else ''
    print('%5.1f%% %4d %s %s' % (100 * v / all_, ins[k], k, t))
