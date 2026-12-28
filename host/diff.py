#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""diff.py OURS REFERENCE [SCALE]: compares pictures of the same number; SCALE > 1: the reference is that much larger and is averaged down."""
import glob, os, sys
import numpy as np
from PIL import Image
ours, ref = sys.argv[1:3]; k = int(sys.argv[3]) if len(sys.argv) > 3 else 1; Image.MAX_IMAGE_PIXELS = None; rows = []
for p in sorted(glob.glob(ours + '/*.ppm')):
    n = os.path.basename(p)[:-4]; q = f'{ref}/{n}.png'
    if not os.path.exists(q): continue
    a = np.asarray(Image.open(p).convert('RGB')).astype(np.float32); im = Image.open(q).convert('RGB'); b = np.asarray(im.reduce(k) if k > 1 else im).astype(np.float32)
    d = np.abs(a - b).max(2); rows.append((d.mean(), (d > 24).mean() * 100, (d > 64).mean() * 100, n))
print('%d pictures; mean difference %.2f of 255; pixels off by more than 24: mean %.2f %%, by more than 64: mean %.2f %%' % (len(rows), *np.mean([r[:3] for r in rows], 0)))
for r in sorted(rows, reverse=True, key=lambda r: r[2])[:int(os.environ.get('N', 14))]: print('  %s mean %.2f  >24 %.2f %%  >64 %.2f %%' % (r[3], *r[:3]))
