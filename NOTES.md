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

What to look at: "vector instructions: 0 pixels differ from C"; "Keyboard task: raised"; "sound: 0 gaps"; the pictures a second of each scene against SCOUT.md;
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
