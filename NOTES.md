# Notes

## What was asked

- 2026-12-28: scout the show; then port it for real and make it fit for release.
- True to the original comes before quick. Smooth edges and the show's own colours come before extra effects. The credits scene is shown
  complete. No logo and no effects of ours in the show.
- Pictures are dropped rather than time lost.

## Decisions

- Own player and own renderer from the file format, no file of Altona or msglib (see SCOUT.md, "Whose work is in it").
- The heavy part of loading is done on the PC by `tools/pack.py`. The badge reads one file into PSRAM and uses it in place.
- Outlines, not triangles: inner edges vanish, coverage of a pixel is exact, and the work follows the number of rows that edges cross.
- 800x450 between black borders, as the original at 16:9.
- Upstream steps its springs and frozen matrices at 1/60 s; ours steps exactly at the ends of entities, so that the result does not depend on the
  speed of the badge. `show_grid(s, true)` is upstream's way, for the comparison.

## Tools

- `tools/fetch.sh`: upstream at the pinned commit, its content, the packed file. `host/refrun.sh`: upstream's player on a fixed clock (software Vulkan).
- `host/count.cpp`: counts from upstream's draw calls. `host/compare.c`: our player against a trace of upstream's.
- `host/check.sh`: our pictures against upstream's at four times the size. `host/pair.py`: side by side.
- `host/rv/run.sh TIME...`, `host/rv/scenes.sh`: milliseconds on the badge by simulation. `host/rv/hot.py`: by source line, after a run.
- The number of the first picture of a reference run differs (32 to 34): find it by the smallest difference before judging one.

## Badge protocol

The badge is shared. No esptool and no `idf.py flash` on its ports.

## Builds

None on a badge yet.

## Lessons for the skill

- Vector shows and games made of triangles: join the triangles of one colour to outlines on the PC first (an edge that two triangles share, in opposite directions, goes away). Summing signed areas along a row then gives exact smooth edges without a sort, and the cost follows the rows crossed by true edges. Source: tools/pack.py, main/raster.c. Badge: no. Belongs: choosing.md.
- The simulator of tanmatsu-descent3 (tools/rv) runs any two C files of a port with a bare main of 40 lines, and gives milliseconds, cache misses and instructions by source line before there is an app: 49 ms became 27 in an afternoon without a badge. It lacks `fclass.s` (GCC makes it of isnan); host/rv/run.sh adds it. Source: host/rv. Badge: no. Belongs: diagnostics.md.
- A reference renderer that is started in the middle of a show can differ in what it accumulates (camera, springs): render from the start, and write only every n-th picture. Source: host/refrun.sh. Badge: no. Belongs: diagnostics.md.
- 565 blending: add half before the shift (`(d * (64 - k) + s * k + 32) >> 6` on both masks at once). Floor and ceiling apart keep equal colours equal too, but shift every see-through colour by one step. Source: main/raster.c, mix(). Badge: no. Belongs: display.md.
