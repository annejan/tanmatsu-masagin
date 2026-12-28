"""pair.py OUT REFDIR OURDIR NUMBER...: reference left, ours right, half size"""
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
from PIL import Image
import sys
o, r, u, *n = sys.argv[1:]; w = Image.new('RGB', (1610, 485 * len(n)), (90, 90, 90))
for i, k in enumerate(n):
    for d, x in ((r, 0), (u, 810)):
        for e in ('png', 'ppm'):
            try: w.paste(Image.open(f'{d}/frame_{int(k):05d}.{e}').convert('RGB'), (x, i * 485)); break
            except FileNotFoundError: pass
w.resize((w.width * 5 // 8, w.height * 5 // 8), Image.LANCZOS).save(o)
