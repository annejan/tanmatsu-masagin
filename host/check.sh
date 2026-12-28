#!/bin/bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
# check.sh: builds host/play, draws the show's sample pictures and compares them with the original's (work/refs/big, host/refrun.sh)
cd "$(dirname "$0")/.." || exit 1
gcc -std=gnu11 -O2 -Wall -Wextra host/play.c main/show.c main/raster.c main/glow.c -lm -o work/play && taskset -c 2 nice work/play work/masagin.dat work/sw/big 148 34 "$@" > work/play.txt && awk '$NF>0' work/play.txt && N=${N:-8} taskset -c 2 nice python3 host/diff.py work/sw/big work/refs/big 4
