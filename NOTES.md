# Notes

## What was asked

- 2026-12-28: scout the show, then port it for real, to show its makers their work on this badge. Not a competition entry.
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

No esptool and no `idf.py flash` on its ports.

What to put on the badge for a run:

1. `build/tanmatsu-test/application.bin` as com.annejan.masagin, title Masagin (0.56 MB).
2. On the card, in `/sd/masagin/`: `loader.dat`, `masagin.dat`, `masagin.ogg` from `work/` (13.2 MB). An install from the app repository has them in
   `/sd/apps/com.annejan.masagin/`; the app looks there first.
3. For a TEST=1 build, `/sd/masagin/run.txt`, one line:
   - `bench 6.8 59.6 138.7 260.5 293 366.1 421 425`: the time of a picture at those seconds, with the DMA and with the cores copying. About 20 s. First run.
   - `0 0 20,65,140,252,293,366,421,455`: the whole show (474 s), and the panel's own picture kept at those seconds (0.75 MB of PSRAM each, room for about 8), written as
     `/sd/masagin/shot-<hundredths>.rle`; `tools/rle2png.py` makes a PNG of it.
   - `loud 0 0`: the whole show with its music, at volume 60. `shots 20 65 ...`: only the panel's pictures at those seconds.
   - `keys 0 0`, `power 0 0`: nine seconds of the show in which volume keys, headphones in and out, and then Esc or the power button come through the BSP's own queue.
     The console says PRESS for each and "Volume <n>, headphones/loudspeaker" for what it did.
   - `crash`, `hang`: tests of the crash report.
   Without the file the whole show plays.
4. Results: `/sd/masagin/test.txt` (lines with BENCH and RESULT; the last line of a good run is `AUTORUN done`) and `/sd/masagin/log.txt`.
   A TEST build is silent and goes back to the launcher by itself.

What to look at: "vector instructions: wrong 0 times"; "Keyboard task: raised"; "sound: 0 gaps"; the pictures a second of each scene against SCOUT.md;
"late" (pictures shown later than drawn for); "0 dropped"; internal memory. A line "internal memory ... PSRAM" from draw.c means the work space did not fit inside the chip.

With somebody at the badge: the normal build. Sound and picture together, Esc, the volume keys, headphones, the credits at the end.

## Builds

**2026-12-28, first runs on the badge**, 75890a3 plus what became the next commit. Nothing crashed; the vector code gives the pixels of C on the chip.
- Bench, eight places, the mean of ten pictures from each: 34 to 109 ms, 0.64 to 1.24 times the simulator's time for the first of them (the pictures change within those ten);
  mean of the eight 65 ms against 72. The DMA copy is 1.8 to 3.6 ms a picture faster than the cores' copy.
- Whole show, volume 60: 14,942 pictures in 474.4 s, 31.5 a second, 6 late, 0 shapes dropped, 0 gaps, Vorbis 7.4 % of a core (longest block 3.4 ms of 11.6).
  Loading 2.3 s. Internal memory 133 KB free (120 at the least), PSRAM 10.8 MB free. Per scene: SCOUT.md.
- Sound against picture, by the laptop's microphone and the console's SYNC lines on one clock: music minus picture +2 ms at 36 s, +9 ms at 446 s, evenly growing, which is
  16 millionths: the size of a difference between two crystals, so it does not show whether the badge or the microphone drifts. (The recording began at 31 s.)
- 17 pictures of the panel's own buffer look as they should.
- Fault: one picture of 220 ms at about 61 s (scene 3) made the pacing hold every picture for 14 refreshes and give back one refresh at a time: seven seconds at 4 to 7 pictures a second
  where drawing took 30 to 70 ms. `pace_next` now takes the second longest of the last four and lets go at once. By a model on the PC with the badge's mean times: 34 to 36 a second,
  scene 3 from 24 to 29. Not on a badge yet.
- The normal build: 15 s heard and logged, then sent to the launcher over JTAG. Esc, the volume keys and headphones were not tried.

**2026-12-28, the build after it** (1afe85c and the documents after it), PC and simulator only, not on a badge yet:
- Renderer: mean over the show 24 to 19.5 ms, worst of 467 pictures 75 ms (SCOUT.md). The pictures are the same but for one step of colour in a few hundred pixels.
  Whole show with the address and undefined-behaviour checks: clean, no shape dropped.
- Glow in seven scenes. Its vector code is tested against C at the start (`Glow: 0 values differ from C`); if the chip gives anything else, the glow stays off.
- The music is decoded ahead, up to 24 s in 4 MB of PSRAM, by a task that runs only when a core is idle. `RESULT sound` says how much still came out of the pictures' time.
- Messages name the file and what is wrong with it. `host/say.c` draws them all on the PC. Damaged and cut files were tried on the PC for the show, not for the music.
- Memory in the chip is tight now: 350 KB free at the start, about 60 KB for each core's work, 30 for its lists, 30 or 45 for its strips and 5 for the glow. Look for
  "went to PSRAM", "No memory for the glow" and "Strips for each core" in the log. With two strips in place of three the glow waits for the copy, a little slower.

**2026-12-28, 15:41 to 15:57, second run on the badge**, 477b24f, the TEST build. Nothing crashed. Per scene: SCOUT.md.
- `keys`: volume up, up, down, headphones in, down, headphones out, Esc: each did what it should (67 to 77, 72, headphones 60, 55, loudspeaker 67), and Esc left. `power`: the
  power button left. The events were injected in the BSP's queue; no hand was on a key for those.
- Whole show, volume 60: 14,349 pictures in 474.3 s, 30.3 a second, 11 late, 0 dropped, slowest second 12.4. Sound: 0 gaps, 0.2 % of a core out of the pictures' time, longest
  block 1.4 ms, one block not decoded ahead. Loading 2.3 s. At 106 to 109 s the volume went from 60 to 95 in seven steps that the test did not send: probably somebody at the badge.
- Memory in the chip: 34 KB free, 30.7 at the least, largest piece 21.5 KB. PSRAM 6.4 MB free. No "went to PSRAM", no "No memory for the glow". Two strips for each core, not three.
- Sound against picture: +2 ms at 2 s of the show, +4 at 112 s, +7 at 292 s, +10 at 442 s: the same slow growth as in the first run.
- Panel pictures at 45, 150 and 407 s, the glow in them.
- **The last step went wrong.** 1735764's normal build (no glow, the old renderer) was put on the badge, because the glow scenes show fewer pictures a second. It started and ran for at
  least 10 s of the show. It was not seen leaving: the restart over JTAG was refused, as the ELF was another build's, and the claim ran out while the right one was being built.
  The badge was released with the app still running. Keep the ELF beside every binary that is kept for the badge.
- 477b24f's normal build (`build/tanmatsu`) has not run on a badge; its TEST build has.

**2026-12-28, watched by a person**: the whole show with glow (the TEST build of 477b24f, with its music) and the whole show of 1735764's normal build, which went back to the
launcher by itself at the end. No fault was noticed. The normal build of 477b24f is installed since; the RELEASE build has not run on a badge.

**2026-12-28, for 0.1.0**: `tools/fetch.sh` also needs PyOpenGL and GLU, which the README did not say; it stopped with 97 failures on a clean Ubuntu 24.04. It asks for them first now,
and compares its three files with the ones that ran on the badge. In the container, with only the README's packages: 216 s on one core that it shared, and the same three files.

**2026-12-28, for 0.1.1**: the show's three files are in the release and in the app repository, with credit and links (LICENSE, part 1). They are added by hand from
`work/`, after a check against the sums in `tools/fetch.sh`. In the app only the message about a missing file changed. The message was drawn on the PC.
The release build was installed from the app repository, with `/sd/masagin` removed first, and played the whole show on the badge the same day, watched by a person. No fault was noticed.

**2026-12-28, 22:36 to 22:53, the faster renderer on the badge** (branch `faster`, a300cf5 with a longer DMA queue; TEST builds under their own name beside the installed app).
- Whole show, silent: 16,364 pictures in 474.4 s, 34.5 a second (30.3 before), 6 late, 0 dropped, 0 gaps in the sound. Seconds under 20 pictures a second: 28 (67 before), 14 of them
  in scene 15. Per scene: SCOUT.md.
- Three strips for each core now. Memory in the chip: 42 KB free after the strips, 19 KB during the show, 15.6 KB at the least.
- Fault 1, seen in the log: with three strips up to three copies wait, and the DMA's queue held two; the third was copied by the core, with an error line each time. The queue holds four now.
- Fault 2, **seen by a person**: lines across scene 10, along the panel's rows. The panel's own picture at 283 s has them; the simulator and the PC do not. The running sum of
  `vec_cover` and `vec_turn` went through memory from one block of eight to the next, and came back wrong now and then. Measured with 480 pixels a row, both cores, 1.5 s each:

  | carry of the sum | without DMA: bad rows | beside the DMA: bad rows |
  |---|---|---|
  | `esp.vst.128.ip`, loaded by `esp.vldbc.16.ip` three instructions later | 0 of 112,528 and 0 of 112,608 | 163 of 94,288 and 134 of 94,128 |
  | the same, with other shifts (`esp.slci.2q`, no `sar.bytes`) | 0 of 112,080 | 112 of 93,904 |
  | the same, with 8 `nop` in the loop, none of them between that store and that load | 0 of 107,392 and 0 of 107,376 | 0 of 90,592 and 4 of 90,400 |
  | in a register, never stored | 0 of 113,536 | 0 of 94,752 |

  On one core without the DMA there were 3 bad rows in 62,970 with interrupts off and 0 in 63,714 with them on, so it is not an interrupt.
  The stored vector was on the task's stack, in the chip's memory. The DMA read the strips, elsewhere in the chip's memory and not in the same cache lines, and wrote to PSRAM.
  The cause inside the chip is not known. A fence, or more instructions between the store and the load, were not tried.
- With the sum in a register the panel's own pictures at 283 and 290 s are clean. All other vector functions were right beside the DMA too (33,312 rounds of 8 blocks or fewer).
- A TEST build now runs that test at each start (`draw_test`): three seconds, both cores, without and with the DMA.

**2026-12-28, 23:07 to 23:32, the last state** (ba432e5 as a whole show, then 3d52a53 from 270 to 330 s).
- Whole show, silent: 16,565 pictures in 474.3 s, 34.92 a second, 8 late, 0 dropped, 0 gaps in the sound, 18.5 KB free in the chip (16.2 at the least). Per scene: SCOUT.md.
- Fault 3, **seen by a person**: coloured flashes over the whole picture at 296 to 303 s, the start of scene 11. Release 0.1.1 has them too. In that zoom shapes are up to 10^14 pixels
  wide with the camera in a hole of them. Their product with the camera lost the digits that say where the hole is: the distance in the middle of the picture, 0.5 for every shape,
  came out as 98 or -16. About 62,000 draws of scene 11 were wrong that way, and some of them covered the picture. The original has the same loss but shows no flash.
- Repair (`nearer` in `main/show.c`): a huge shape of one colour with no edge near the view is made small round the middle of the view, which gives the same picture. Compared with 280
  pictures of the original from 295 to 304 s: the only pictures of one flat colour left are at the white moment where the original has them too. It costs 1 to 2 ms a picture, beside the drawing.
- `host/compare.c` counts those shapes in scene 11 as far from the original's corners. That is meant: only their edges outside the picture moved.
- 270 to 330 s on the badge after the repair: scene 11 at 30.0 a second, 21.6 ms, 0 late, 0 dropped; vector test 0 wrong. The panel's own pictures at 296.6, 298.1, 300.3 and 302 s are
  clean, and the person who saw the flashes saw none.
- All 14,230 pictures of the show at 30 a second on the PC, looked through for single pictures that are unlike both neighbours: none is a flash (six found, all of them moving patterns).

**2026-12-28, 23:50 to 23:59, 0.1.2** (tag v0.1.2, TEST build): the whole show, silent. 16,521 pictures in 474.3 s, 34.83 a second, 9 late, 0 dropped, 0 gaps in the sound, no error in the log;
29 seconds under 20 pictures a second. The panel's own pictures at 62.9, 283, 297.4, 298.1, 299.6 and 352.8 s are clean. Volume keys pressed by a person during the run came through (67 to 100).
The release build of the same commit is on the badge, in AppFS and on the card, read back and compared; it was not started there yet.

**2026-12-29, after 0.1.2** (branch scenes-13-3), PC and simulator only, not on a badge yet:
- Why scene 13 is slow: its shaded shapes leave 27,000 single edge pixels in a picture at 366 s, 20 in a row, each drawn by itself. Now a row gets the covered part of all its pixels first
  (`part_of`), then all pixels by eight (`vec_mix_by`, `vec_add_by`). Shapes with long runs keep the old way (`narrow`), because a run is a plain copy.
- Outlines (`trace`): corners beside the picture, and corners less than a fifth of a pixel from the last one, are found before the division by depth. Against pictures with every corner kept,
  the sum of the errors is 7 % smaller than before (291 pictures).
- Shapes drawn by a list (scene 15): the single pixels of a row together, by eight.
- Milliseconds a picture in the simulator, before and after: 357 s 29.3, 27.5; 361.5 s 28.0, 25.2; 366.1 s 37.3, 32.2; 371 s 25.1, 22.0; 376 s 35.7, 31.3; 381 s 28.4, 25.7;
  62 s 26.9, 25.5; 77.5 s 28.9, 27.4; 418 s 44.1, 43.2; 425.9 s 72.6, 71.0. 60.4 and 64.5 s stay at 62 and 39. Nothing else is slower by more than 0.3.
- Tried without a gain, and not kept: shaded rows in whole numbers from row to row; leaving out triangles hidden under later shapes (2 % at 425.9 s, others slower by as much as 3 %);
  multiplied single pixels by eight (60.4 s slower).
- Checks: 291 pictures compared after each step; vectors as C at 12 places; address and undefined-behaviour sanitizers clean; both builds; REUSE.

**2026-12-29, four speed-ups put together** (after 152444e), PC and simulator only, not on a badge yet:
- Edges and masks: shapes that lie under an empty part of their mask are left out; pieces of a row go in one call; empty blocks of 32 pixels are passed over.
- Shaded shapes: neighbouring triangles whose colours lie in one plane are joined to convex areas when the show is opened (`patches_make`). That takes about 1.2 s on the badge [est],
  so it runs on the helper's core while the music still loads. The log says how much of the loading came after the last file.
- Strips with layers: a set of bits for each shape and row; opaque shapes are painted only where they show. The still ground of scene 15 is worked out for four rows of a strip (`ground`).
- `edge` is no longer inline in the three outlines: 14 KB less code in the chip's memory, no slower. What takes under 3 % of the instructions stays in flash (`SELDOM`),
  and so does the player (show.c). Code of raster.c in the chip: 45,514 bytes (0.1.2: 45,990; the commits after it: 67,386). The heap begins 5.9 KB earlier than in 0.1.2, so about 21 KB
  should be left at the least [est; 16.2 KB with 0.1.2]. Compare with the last version that ran on the badge, not with the last commit. What reading flash costs is a model, 1,300 cycles for
  128 bytes [est]: 0.13 ms a picture. Not measured on the badge.
- The third strips are taken only when 35 KB stay free behind them (24 before): what comes after that took 25 KB with 0.1.2.
- Pace: a finished picture waits for its refresh by itself, so that the next one starts at once; `pace_next` goes by the mean and by the reserve. It goes shorter only when
  the longest of the last twelve is no more than half a refresh over: in a model of the panel that takes the changes of pace in scene 15 from 40 to 6, for 26.0 to 25.4 pictures a second.
  The log has the late flips each second, and in RESULT by how much, the waits that were given up (must be 0), and the changes of pace of each scene.
- Milliseconds a picture in the simulator, before and after: scene 13 (8 times) 32.0, 25.8; scene 15 (7 times) 47.7, 29.1; 60.4 s 62.0, 58.9; 199 s 26.1, 16.8; 425.9 s 71.1, 42.4.
- A crash that no PC run could show: a shape that touches nothing but the last column gave the vector loops no block at all, and they count down before they look (14 of 106,561 pictures
  of scene 13, drawn 3,600 times a second). `first_block` keeps one, and the C twins now stop the PC's player at a count under one: none in 220,000 pictures. Such a scan belongs to each change there.
- The test of a vector function must fail when the function is broken on purpose. The one of `vec_copy` copied only zeros, and the ones with empty blocks had no block with a single pixel.
- A vector that is stored and loaded again within 16 instructions, where the old value would matter: 34,423 loads in 33 pictures before (`vec_add_part`, `vec_mul_part`), none now.
- Tried without a gain, and not kept: the compiler options -fno-tree-loop-distribute-patterns, -fsched-pressure and -fira-loop-pressure (1 % in scene 15 at first, 0.2 % once the amounts
  of a layered strip are written without memset).
- Checks: every other picture of the show at 60 a second against the old renderer: 0.35 % of the pixels differ, 55,000 of them (of 5,460 million) by more than one step, single pixels at edges.
  Against the original scene 13 is nearer than before; scene 15 is nearer at the edges and 0.2 to 0.5 % farther in square error, by single steps in its gradients. Vectors as C at 19 times;
  address and undefined-behaviour sanitizers clean; both builds.
- Not repaired: in scenes 6 and 13 a few pixels (117 in 28,800 pictures) that a shape covers in part away from its edges take a colour that an earlier strip left. Older than these commits.
  A repair was tried and took them all away, but it costs 0.8 ms a picture in scene 13.

**2026-12-29, 03:18 to 03:27, the four speed-ups on the badge** (4dfc4d4, TEST build): the whole show, silent. 18,949 pictures in 474.3 s, 39.95 a second (0.1.2: 34.83), 4 late (9),
0 dropped, 0 gaps in the sound, 0 late flips, 0 waits given up, no error in the log. Vector test 0 wrong, alone and beside the DMA.
- Scene 13: 29.3 a second (21.2), mean 26.7 ms. Scene 15: 25.5 (17.1), mean 28.1 ms: about 20 a second until 428 s and 30 after it. Scene 7: 50.3. No scene is slower than with 0.1.2.
- Internal memory 13,839 bytes at the least (16,231): less than reckoned above. Three strips for each core. Stacks left: helper 1,956 bytes, film 6,204.
- The panel's own pictures at 191.5, 283, 356.5, 366.1, 418 and 425.9 s are clean.
- Loading took 3.2 s (2.3 with 0.1.2), with a full bar for the last 0.9 s. Now the bar counts the opening too and is drawn ten times a second while the show opens: 3.0 s in a short run.
  Drawn as often as it could, it took so much time from the opening that loading took 3.7 s. That the bar moves to the end was not seen by anybody yet.
- A start in the middle of the show (352 s) has a first picture of 1.7 s, and the new pace then held each picture for 103 refreshes. No picture counts for more than five refreshes now: 30 a second
  within three seconds. The longest picture of the show is 77 ms, under that limit. The whole show was not played again with these two repairs, only 352 to 362 s.

**2026-12-29, 07:23 to 07:32, the source of 0.1.3** (TEST build): the whole show again, silent, now with the bar and the limit of five refreshes. 18,978 pictures in 474.3 s, 40.01 a second,
6 late, 0 dropped, 0 gaps in the sound, 0 late flips, 0 waits given up, no error in the log. Vector test 0 wrong. Loaded in 3,015 ms.
- Four seconds under 20 a second (27 with 0.1.2): at 62 and 66 s (scene 3), 349 s (12) and 355 s (13). Scene 13: 28.7 a second, scene 15: 25.5.
- Internal memory 13,195 bytes at the least. Stacks left: helper 1,316 bytes (1,956 in the run before), film 6,204.
- AppFS was full, and the test build needs 11 pages: Descent 3 left it for the run (the card has the same build) and came back after it.
- The release build of the same source (f6509fa) was then watched on the badge by the owner, with sound: it looks and sounds right.

## Lessons for the skill

- A cost model that was fitted to another port gave each scene's mean to 0.8 to 1.3 times. Divide measured by simulated once for each scene after the first badge run, and use that factor for what comes later. Source: SCOUT.md, table. Badge: the first run yes, the use of the factor not yet. Belongs: diagnostics.md.
- An effect that needs the neighbours of a strip (blur, glow) without a second pass over PSRAM: the two cores start at the two ends of the picture and meet, so each core has both neighbours itself but once. Source: main/draw.c, glowing_strips. Badge: no. Belongs: display.md.
- An effect that only some scenes can pay for: look at the pictures on both sides of each scene change first. Six of thirteen were no cut, and a switch would have been seen; those fade. Source: main/glow_when.h. Badge: no. Belongs: display.md.
- Newlib's memcpy goes byte by byte when both ends start at the middle of a word, also when they are equally far from it. Rows of 565 pixels start there half of the time. Source: main/raster.c, copy(). Badge: no (seen in the simulator's profile). Belongs: diagnostics.md.

- Sound and picture together, proven without a person: the app logs "SYNC <show second> on the panel in <us>", a script on the PC reads the microphone and the console with one clock, and find-sound.py's search gives the music's place for each window of 20 s. It gave the place to a few ms. Source: NOTES.md, Builds. Badge: yes. Belongs: audio.md.
- Pacing by whole refreshes: never let the longest picture decide how long the next ones are held; one of 220 ms cost seven seconds. Source: main/main.c, pace_next. Badge: the fault yes, the repair no. Belongs: display.md.
- The descent3 simulator, with half of the work for each core, foretold which scenes are slow and their mean times before any badge run: 0.76 to 1.29 times for the scenes over 20 ms, up to 3.2 ms too low for the fast ones (the badge's mean is over the pictures that it showed, more of the quick ones). Source: SCOUT.md, table. Badge: yes. Belongs: diagnostics.md.
- Vector instructions with a test beside them: each function has a twin in C, `vec_test()` compares both on random pixels in the simulator (also with multiplications that stop at 65535, as the chip's do) and at the start of a test build. Source: main/vec.h. Badge: no. Belongs: display.md.
- A profile by source line named single pixels and row starts, not the fill, as the cost of gradients: a histogram of run lengths by kind of fill tells how much vector code can win before it is written. Source: main/raster.c. Badge: no. Belongs: diagnostics.md.
- Vector shows and games made of triangles: join the triangles of one colour to outlines on the PC first (an edge that two triangles share, in opposite directions, goes away). Summing signed areas along a row then gives exact smooth edges without a sort, and the cost follows the rows crossed by true edges. Source: tools/pack.py, main/raster.c. Badge: no. Belongs: choosing.md.
- The simulator of tanmatsu-descent3 (tools/rv) runs any two C files of a port with a bare main of 40 lines, and gives milliseconds, cache misses and instructions by source line before there is an app: 49 ms became 27 in an afternoon without a badge. It lacks `fclass.s` (GCC makes it of isnan); host/rv/run.sh adds it. Source: host/rv. Badge: no. Belongs: diagnostics.md.
- A reference renderer that is started in the middle of a show can differ in what it accumulates (camera, springs): render from the start, and write only every n-th picture. Source: host/refrun.sh. Badge: no. Belongs: diagnostics.md.
- 565 blending: add half before the shift (`(d * (64 - k) + s * k + 32) >> 6` on both masks at once). Floor and ceiling apart keep equal colours equal too, but shift every see-through colour by one step. Source: main/raster.c, mix(). Badge: no. Belongs: display.md.
- Keep the ELF with each fallback binary. `badge_recover` needs the ELF of the build that runs, and a rebuild took three minutes of a 15-minute slot. Source: Builds, second run. Badge: yes. Belongs: unattended.md.
- An effect of 7 ms can cost half the pictures: with whole refreshes of 16.7 ms a scene went from 52 to 30 a second. Judge it by the slowest second and by eye, and not by the mean only. Source: SCOUT.md, second run. Badge: yes. Belongs: display.md.
- Try the README in a clean container before a release (`docker run ubuntu:24.04`, only the packages that it names). The fresh clone on the port's own PC passed where the container failed: two Python packages were missing in the README. Source: Builds, for 0.1.0. Badge: not needed. Belongs: releasing.md.
- Sums of signed areas in 16 bits: with 2048 for a full pixel there is room for 15 shapes on top of each other in one command (count the depth over the whole show first: 9 here). That halves the hottest table in the chip, and eight pixels go through a vector register at once. Source: main/raster.c, FULL; main/vec.h, vec_cover. Badge: yes. Belongs: display.md.
- One path does not suit all shapes: a few long edges in a strip are fastest with a mark for each touched pixel, and hundreds of short ones with a plain sum over whole rows. Count a shape's edges while they are cut into strips, and choose for each shape and strip. Scene 10 went from 45 to 29 ms on the badge, mean. Source: main/raster.c, DENSE. Badge: yes. Belongs: display.md.
- Before you make geometry faster, count what of it is never seen. In the slowest scene 4,210 of 4,894 triangles lay beside the picture and were found out only after clipping; in another, 6,535 of 10,202 covered no pixel's middle and still got a full set of gradients. Source: main/raster.c, all_out and speck_t. Badge: yes. Belongs: display.md.
- What the next picture needs can be worked out while this one is drawn, if the time of the next one is settled a picture ahead. Compare by the refresh that was planned and not by the clock: the clock differs by microseconds from call to call. Source: main/main.c, planned; main/draw.c, draw_next. Badge: yes. Belongs: display.md.
- Do not store a vector (`esp.vst.128.ip`) and load it again a few instructions later (`esp.vldbc.16.ip`, three later here) while a DMA copies: the load gave the old value in about 1 of 700 rows of 60 blocks (measured: 134 of 94,128 rows; without the DMA 0 of 112,608). Both were on the stack in the chip's memory; the DMA read other cache lines there and wrote to PSRAM. The cause is not known; a fence was not tried. Keep the value in a register: `esp.movi.32.q` to put it in, `esp.src.q` with 14 in `sar.bytes` to carry the last of eight numbers over, `esp.movi.32.a` to take it out. 0 of 94,752, at the same speed. Source: main/vec.h, SUM_OF_8; Builds, 22:36. Badge: yes. Belongs: display.md.
- Test vector code on the badge under load: both cores, and the DMA beside them as in a picture. A start-up test of a millisecond on one core said "0 differ" while a person saw lines. Source: main/draw.c, draw_test. Badge: yes. Belongs: diagnostics.md.
- A picture that only the badge draws wrong: keep the panel's own buffer at that second (`run.txt`, second list) before you guess. It told row from column, that the error ran to the end of the row, and so that it was the running sum. Source: main/main.c, kept; tools/rle2png.py. Badge: yes. Belongs: diagnostics.md.
- When more buffers fit, look at everything that counted on the old number: the DMA queue was two long, and a third strip fell back to a copy by the core. Source: main/draw.c, backlog. Badge: yes. Belongs: display.md.
- Many single edge pixels in a row: write how much of each pixel is covered to a row of amounts, then mix the whole row by eight with an own amount for each pixel. That beats drawing them one by one from about one edge in two blocks of eight on, and loses for long full runs. Count the edges by their height and not by their number: round shapes have many tiny edges in one row. Source: main/raster.c, rows_by_part and narrow. Badge: yes. Belongs: display.md.
- Count what a drawing program really exported before you make triangles faster. Gradients came as slivers: 17,109 triangles were 3,763 areas with one plane of colour within 1/255, and in the worst shape 1,520 were about 115. Joined into convex areas when the show is opened (1.2 s of one core), and drawn wider than the shape where its own outline masks them. The biggest part of scene 15 going from 17 to 25 pictures a second. Source: main/raster.c, patches_make. Badge: yes. Belongs: display.md.
- Shapes under a part of a mask that is certainly empty were still drawn: keep the box around all that wrote the mask, and a flag for each strip. Source: main/raster.c. Badge: yes. Belongs: display.md.
- With three buffers, let a finished picture wait for its refresh by a timer, and begin the next at once. Waiting in the drawing task gives away the third buffer. Then set the pace by the mean, and limit what one picture may count for: one of 1.7 s held each next one for 103 refreshes. Source: main/panel.c, main/main.c. Badge: yes. Belongs: display.md.
- A vector loop that counts down before it looks runs 2^32 times for a count of zero, and the C twin does nothing. The crash showed in 14 of 106,561 pictures. Let the C twin stop at a count under one, and scan the scene densely on the PC after each change. Source: main/raster.c, first_block. Badge: the repair yes, the crash was found in the simulator. Belongs: diagnostics.md.
- Break each vector function on purpose once and see its test fail. One test copied only zeros and passed with a function that never read its source. Source: main/vec.h, vec_test_each. Badge: not needed. Belongs: diagnostics.md.
- Compare internal memory with the last version that ran on the badge and not with the last commit: always-inline code had added 21 KB in between without being noticed. Source: Builds. Badge: yes. Belongs: storage-memory.md.
- A start-up job on a low priority beside a loading bar: the bar must not be drawn at the full rate, or it takes the job's time (3.7 s against 3.0). Source: main/main.c. Badge: yes. Belongs: display.md.
