#!/bin/bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
# run.sh TIME...: what those pictures cost on the badge, by the counts of the simulator of tanmatsu-descent3 (tools/rv/rvsim.c, beside this folder or in RVSIM)
# (its costs are fitted to that port's badge runs: 1.3 cycles for an instruction, 10 for a miss of the first cache, 187 for a line from PSRAM).
# FN=1: also instructions by function, for all pictures together. O=FOLDER CORE=N: runs side by side need a folder and a core each.
cd "$(dirname "$0")/../.." || exit 1; o=${O:-$PWD/work/rv}; mkdir -p "$o"; o=$(cd "$o" && pwd); sim=${RVSIM:-$PWD/../tanmatsu-descent3/tools/rv/rvsim.c}
bin=$(ls -d ~/.espressif/tools/riscv32-esp-elf/esp-15*/riscv32-esp-elf/bin | tail -1)/riscv32-esp-elf-
# the instructions fclass.s and esp.movi.32.q and .a are missing there
[ "$o/rvsim" -nt $sim ] && [ "$o/rvsim" -nt host/rv/run.sh ] || { sed 's|^        case 0x70:|        case 0x70: if (rm == 1) { uint32_t v = f[r1].u, e = v >> 23 \& 255, m = v \& 0x7fffff, n = v >> 31; x[rd ? rd : 32] = e == 255 ? (m ? (m >> 22 ? 512 : 256) : n ? 1 : 128) : e ? (n ? 2 : 64) : m ? (n ? 4 : 32) : n ? 8 : 16; return; }|; s|^    if (IS("src.q"))|    if (IS("movi.32.q")) { q[v[0]].w[v[2]] = x[v[1]]; return; }\n    if (IS("movi.32.a")) { x[v[1]] = q[v[0]].w[v[2]]; return; }\n&|' $sim > "$o/rvsim.c"; gcc -w -O2 -fno-strict-aliasing -o "$o/rvsim" "$o/rvsim.c" -lm; } || exit 1
rm -f "$o/bench.elf"; "${bin}gcc" -march=rv32imafc_zicsr_zifencei_zaamo_zalrsc_xesploop_xespv2p1 -mabi=ilp32f -std=gnu2x -g ${OPT:--O3} -Wall -Wdouble-promotion -fno-math-errno -ffunction-sections -nostartfiles $DEFS \
    -Wl,-Ttext-segment=0x10000000 -Wl,--gc-sections -Wl,-e,_start --specs=nosys.specs host/rv/bench.c main/show.c main/raster.c main/glow.c -lm -o "$o/bench.elf" 2>&1 | grep -v "warning: _\|note: \|_r$\|nosys\|LOAD segment" 
"${bin}objdump" -d "$o/bench.elf" | grep "esp\." > "$o/pie.txt"
python3 -I - "${DATA:-work/masagin.dat}" "$o/in.bin" "$@" <<'P'
import struct, sys
d = open(sys.argv[1], 'rb').read(); t = [float(x) for x in sys.argv[3:]]; open(sys.argv[2], 'wb').write(d + b'\0' * (-len(d) & 15) + struct.pack('<I%df' % len(t), len(t), *t))
P
cd "$o" && RVSIM_PIE=pie.txt taskset -c ${CORE:-2} nice ./rvsim bench.elf in.bin > out.txt; python3 -I - out.txt <<'P'
import sys
t = None; rows = []; cur = {}
for l in open(sys.argv[1], errors='replace'):
    w = l.split()
    if len(w) == 1 and w[0].isdigit(): t = int(w[0]) / 1000; cur = {}; rows.append((t, cur))
    elif w and w[0] == 'C' and w[1] != 'skip': i, l1, inner, l2, div, br = map(float, w[2:8]); cur.setdefault(w[1], []).append((i * 1.3 + l1 * 10 + l2 * 187 + div * 10) / 360e3)
print('   time   play geometry strips   on two cores'); s = []
for t, c in rows:
    if 'glow' in c: print('        glow %.1f ms on two cores' % (c['glow'][0] / 2))
    if len(c) >= 3: g = c['geo']; v = c['play'][0] + max(sum(g) / 2, max(g)) + c['strips'][0] / 2; s.append(v); print('%7.2f %6.1f %7.1f %7.1f %8.1f ms' % (t, c['play'][0], sum(g), c['strips'][0], v))
if s: print('mean %.1f ms' % (sum(s) / len(s)))
P
[ -z "$FN" ] || grep '^F' out.txt | sort -k2 -rn | head -${FN}
