#!/bin/bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
# scenes.sh [STEP]: a picture every STEP seconds of the whole show (2.03), and what each scene costs on the badge by the simulator
cd "$(dirname "$0")/../.." || exit 1
# Eight simulators side by side, each with every eighth picture.
for i in 0 1 2 3 4 5 6 7; do O=work/rv/part$i CORE=$((i + ${FIRST:-2})) host/rv/run.sh $(python3 -c "
n=0
while .7+n*${1:-2.03}<472:
    if n%8==$i: print('%.2f'%(.7+n*${1:-2.03}))
    n+=1") > work/rv/part$i.txt 2>/dev/null & done; wait
cat work/rv/part[0-7].txt > work/rv/scenes.txt
python3 - <<'P'
s = {}
for l in open('work/rv/scenes.txt'):
    w = l.split()
    if w and w[-1] == 'ms' and w[0] != 'mean': s.setdefault(min(16, int(float(w[0]) * 130 / 60 / 64) + 1), []).append([float(x) for x in w[:5]])
print('scene pictures  play  geometry  strips | two cores: mean   9 of 10   worst (at)'); every = []
for k in sorted(s):
    r = s[k]; v = sorted(x[4] for x in r); every += v; m = [sum(x[i] for x in r) / len(r) for i in range(5)]; w = max(r, key=lambda x: x[4])
    print('%5d %8d %5.1f %9.1f %7.1f | %15.1f %9.1f %7.1f (%.1f s)' % (k, len(r), m[1], m[2], m[3], m[4], v[int(len(v) * .9)], w[4], w[0]))
every.sort(); n = len(every); print('all   %8d mean %.1f, half %.1f, 9 of 10 %.1f, worst %.1f; over 16.7 ms %d %%, over 33.3 ms %d %%, over 50 ms %d %%' % (n, sum(every) / n, every[n // 2], every[n * 9 // 10], every[-1], *(100 * sum(v > t for v in every) / n for t in (16.7, 33.3, 50))))
P
