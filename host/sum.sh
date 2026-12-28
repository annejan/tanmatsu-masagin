#!/bin/bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
# sum.sh TIME...: does the badge's machine code draw the same pictures with its vector instructions as with C? Two sums over the pixels
# of each picture, from the simulator. (The PC's own sums are others for most
# pictures. The likely cause is that the badge multiplies and adds without rounding in between; how many pixels that is was not counted.)
cd "$(dirname "$0")/.."; sums() { local o=${O:-work/rv}/$1; DEFS="$2" O=$o CORE=$3 host/rv/run.sh "${@:4}" > /dev/null; grep -A1 '^pixels' "$o/out.txt" | grep '^[0-9]'; }
paste <(printf '%s\n' "$@") <(sums sum_c "-DCHECK -DVEC_C" ${CORE:-2} "$@") <(sums sum_v -DCHECK $((${CORE:-2} + 1)) "$@") | awk '{ print $0, $2 == $3 ? "same" : "NOT THE SAME" }'
