#!/bin/bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
# sum.sh TIME...: does the badge's machine code draw the same pictures with its vector instructions as with C? Two sums over the pixels
# of each picture, from the simulator. (The PC's own sums are others for most
# pictures. The likely cause is that the badge multiplies and adds without rounding in between; how many pixels that is was not counted.)
cd "$(dirname "$0")/.."; sums() { DEFS="$1" host/rv/run.sh "${@:2}" > /dev/null; grep -A1 '^pixels' work/rv/out.txt | grep '^[0-9]'; }
paste <(printf '%s\n' "$@") <(sums "-DCHECK -DVEC_C" "$@") > work/sum_c.txt; sums -DCHECK "$@" | paste work/sum_c.txt - | awk '{ print $0, $2 == $3 ? "same" : "NOT THE SAME" }'
