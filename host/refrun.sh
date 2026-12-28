#!/bin/bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
# refrun.sh OUTDIR [player switches]: runs upstream with the fixed clock (MSR_* in ref_glue.cpp)
here=$(cd "$(dirname "$0")/.." && pwd); out=$1; shift
mkdir -p "$out"; out=$(cd "$out" && pwd)
export SDL_AUDIODRIVER=dummy MSG_SHADER_DIR="$here/upstream/shaders"
cd "$here/upstream" && exec taskset -c 2 nice "$here/work/refplay" -headless -nosound -dump "$out" "$@" > "$out/log" 2>&1
