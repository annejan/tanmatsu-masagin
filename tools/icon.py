#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
# icon.py PICTURE.ppm: the app's icons, cut out of a picture of the show at 251.6 s (the orange star of "eternal happiness").
import os, sys
from PIL import Image
at = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'metadata')
star = Image.open(sys.argv[1]).convert('RGB').crop((471, 208, 559, 296))
for n in (16, 32, 64): star.resize((n, n), Image.LANCZOS).save(f'{at}/icon{n}.png', optimize=True)
