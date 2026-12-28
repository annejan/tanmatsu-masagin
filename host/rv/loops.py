#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""loops.py [least]: the instructions of the last host/rv/run.sh that ran at least so many times (default: 1/200 of all), with their counts"""
import glob, os, subprocess, sys
d = os.path.dirname(os.path.abspath(__file__)) + '/../../work/rv/'; bin_ = sorted(glob.glob(os.path.expanduser('~/.espressif/tools/riscv32-esp-elf/esp-15*/riscv32-esp-elf/bin/riscv32-esp-elf-')+'objdump'))[-1]
hist = {int(l.split()[0], 16): int(l.split()[1]) for l in open(d + 'rvsim.hist')}; least = int(sys.argv[1]) if len(sys.argv) > 1 else sum(hist.values()) // 200; last = 0; f = ''
for l in subprocess.run([bin_, '-d', '--no-show-raw-insn', d + 'bench.elf'], capture_output=True, text=True).stdout.splitlines():
    if l.endswith('>:'): f = l; continue
    try: a = int(l.split(':')[0].strip(), 16)
    except ValueError: continue
    n = hist.get(a, 0)
    if n >= least:
        if f: print(f); f = ''
        if a - last > 4: print('   ...')
        print('%9d %s' % (n, l.strip())); last = a
