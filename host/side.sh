#!/bin/bash
# side.sh OUT REFDIR OURDIR NUMBER...: reference left, ours right, one row for each picture
out=$1; ref=$2; ours=$3; shift 3; l=(); for n in "$@"; do l+=("$ref/frame_$n.png" "$ours/frame_$n.ppm"); done
exec taskset -c 2 nice montage "${l[@]}" -tile 2x -geometry 800x480+3+3 -depth 8 "$out"
