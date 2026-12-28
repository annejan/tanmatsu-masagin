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
- `host/sum.sh TIME...`: the same pictures with the vector instructions as with C, both in the simulator (13 pictures, all the same, 2026-12-28).
- The number of the first picture of a reference run differs (32 to 34): find it by the smallest difference before judging one.

## Badge protocol

The badge is shared. No esptool and no `idf.py flash` on its ports.

What to put on the badge for a run:

1. `masagin.bin` as com.annejan.masagin (`make install DEVICE=tanmatsu TEST=1` does it; 0.6 MB).
2. On the card, in `/sd/masagin/`: `loader.dat`, `masagin.dat`, `masagin.ogg` from `work/` (13.2 MB). An install from the app repository has them in
   `/sd/apps/com.annejan.masagin/`; the app looks there first.
3. For a TEST=1 build, `/sd/masagin/run.txt`, one line:
   - `bench 6.8 59.6 138.7 260.5 293 366.1 421 425`: the time of a picture at those seconds, with the DMA and with the cores copying. About 20 s. First run.
   - `0 0 20,65,140,252,293,366,421,455`: the whole show (474 s), and the panel's own picture kept at those seconds (0.75 MB of PSRAM each, room for about 8), written as
     `/sd/masagin/shot-<hundredths>.rle`; `tools/rle2png.py` makes a PNG of it.
   - `crash`, `hang`: tests of the crash report.
   Without the file the whole show plays.
4. Results: `/sd/masagin/test.txt` (lines with BENCH and RESULT; the last line of a good run is `AUTORUN done`) and `/sd/masagin/log.txt`.
   A TEST build is silent and goes back to the launcher by itself.

What to look at: "vector instructions: 0 pixels differ from C"; "Keyboard task: raised"; "sound: 0 gaps"; the pictures a second of each scene against SCOUT.md;
"late" (pictures shown later than drawn for); "0 dropped"; internal memory. A line "internal memory ... PSRAM" from draw.c means the work space did not fit inside the chip.

With somebody at the badge: the normal build. Sound and picture together, Esc, the volume keys, headphones, the credits at the end.

## Builds

None on a badge yet. TEST=1, the normal build and RELEASE=1 compile (2026-12-28).

## Lessons for the skill

- Vector instructions with a test beside them: each function has a twin in C, `vec_test()` compares both on random pixels in the simulator (also with multiplications that stop at 65535, as the chip's do) and at the start of a test build. Source: main/vec.h. Badge: no. Belongs: display.md.
- A profile by source line named single pixels and row starts, not the fill, as the cost of gradients: a histogram of run lengths by kind of fill tells how much vector code can win before it is written. Source: main/raster.c. Badge: no. Belongs: diagnostics.md.
- Vector shows and games made of triangles: join the triangles of one colour to outlines on the PC first (an edge that two triangles share, in opposite directions, goes away). Summing signed areas along a row then gives exact smooth edges without a sort, and the cost follows the rows crossed by true edges. Source: tools/pack.py, main/raster.c. Badge: no. Belongs: choosing.md.
- The simulator of tanmatsu-descent3 (tools/rv) runs any two C files of a port with a bare main of 40 lines, and gives milliseconds, cache misses and instructions by source line before there is an app: 49 ms became 27 in an afternoon without a badge. It lacks `fclass.s` (GCC makes it of isnan); host/rv/run.sh adds it. Source: host/rv. Badge: no. Belongs: diagnostics.md.
- A reference renderer that is started in the middle of a show can differ in what it accumulates (camera, springs): render from the start, and write only every n-th picture. Source: host/refrun.sh. Badge: no. Belongs: diagnostics.md.
- 565 blending: add half before the shift (`(d * (64 - k) + s * k + 32) >> 6` on both masks at once). Floor and ceiling apart keep equal colours equal too, but shift every see-through colour by one step. Source: main/raster.c, mix(). Badge: no. Belongs: display.md.
