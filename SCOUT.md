# Masagin on the Tanmatsu: scout

Masagin is a demo by Neuro and Farbrausch. Leonard Ritter ported it to Linux and Vulkan in 2026:
https://github.com/paniq/masagin, read here at f034514. This page says whether and how it fits the badge. Every figure
carries its origin: **[PC]** measured on the PC, **[port]** measured on a badge by another port, **[sim]** the badge's own machine
code run in a simulator, **[est]** estimated.

## Verdict: go

The whole show, at the full 800x480, with smooth edges and its own colours, from our own player and our own software renderer.

- **Speed on the badge** (first run, 2026-12-28, whole show, music heard): 31.5 pictures a second over 474 s, no gap in the sound.
- **Speed on the badge** (second run, 2026-12-28, 477b24f, whole show with glow, music heard): 30.3 pictures a second, no gap in the sound, 11 late, no second under
  12.4 (4.3 before). 15 or fewer a second for 7 s in scene 7, 12 s in scene 9, 14 s in scene 10, 14 s in scene 15 and in moments of 3, 12 and 13. Table below.
- **Speed since then [sim]**: mean 19.5 ms for a picture on two cores (26 before), half of the show under 14 ms, nine of ten under 44 ms, worst 75 ms.
  20 pictures a second or more is expected everywhere but in the first half of scene 15 (15 a second), the second half of scene 10 (on the edge) and moments of scenes 3 and 13.
- **Memory**: 7.0 MB for the packed show, 6.1 MB for the music, 6 MB for the edges of a picture, 2.3 MB for three pictures of the
  panel: 22 of 32 MB. The music that is decoded ahead takes 4 MB more. Internal memory: about 130 KB for each core [PC, sizes of the structures].
- **Largest risk**: permission, not technique. The shapes, the script and the music are the authors' work and carry no
  licence; the app cannot do without them (settled for 0.1.1, see "Whose work is in it"). After that: the simulator is right to about 10 % for another renderer, and says
  nothing about both cores sharing the memory.
- **First three steps**: (1) this renderer on the badge with the clock of the sound and a log of the time for each scene;
  (2) scenes 10, 15 and 13 faster, by the numbers of that run; (3) glow where time is left.

## What the show is

16 scenes of 64 beats at 130 bpm, 474 s; the end of the last shape is at 472.6 s. A script (`.msg`, compiled by `tools/msgc.py`)
starts entities; each has operations on a matrix, a colour and a growth, moved by faders and springs. The shapes are SVG, made into
triangles by `tools/svg2bsm.py`. There are no pictures: "plain" shapes have one colour or a colour for each corner; "growable" ones
use a texture only to let a stroke grow. The music is one Ogg Vorbis file, 44.1 kHz stereo.

The picture is 16:9: 800x450 between two black borders of 15 rows. That stays.

**Edges.** Upstream smooths nothing by geometry and asks the GPU for no multisampling. Its smooth edges come from the motion blur
alone: 16 pictures at 16 times and 16 jittered places, averaged. With `-mb 0` the edges are hard. Sixteen pictures are out of the question
here, so our renderer computes how much of each pixel a shape covers. That gives better edges than the original's and no motion blur.

## Counts [PC]

14,230 pictures, 30 a second, the whole show, from upstream's own draw calls (`host/count.cpp`; every scene in `work/count.txt`).

| for a picture | mean | 9 of 10 | worst | at (s) |
|---|---|---|---|---|
| draw calls | 97 | 272 | 628 | 295.5 |
| of these on the screen | 58 | 188 | 623 | 324.9 |
| triangles | 16,227 | 37,106 | 64,608 | 61.8 |
| of these on the screen | 7,613 | 19,628 | 44,467 | 384.2 |
| without area on the screen | 1,490 | 3,912 | 44,455 | 384.0 |
| corners | 16,124 | 36,858 | 62,163 | 61.8 |
| pixels filled | 880,844 | 1,527,081 | 21,533,100 | 49.6 |
| - opaque | 730,689 | 1,479,414 | 14,743,314 | 86.2 |
| - blended, one colour | 22,710 | 10,467 | 9,306,212 | 75.3 |
| - with a colour for each corner | 59,212 | 121,787 | 4,935,063 | 49.6 |
| - textured (growing strokes) | 62,313 | 142,128 | 16,154,774 | 49.6 |
| - only the mask | 5,921 | 0 | 360,000 | 354.5 |
| outline edges on the screen | 8,240 | 21,633 | 44,097 | 384.2 |
| panel rows that these edges cross | 58,615 | 165,705 | 357,606 | 294.9 |

880,844 pixels are 2.3 times the 384,000 of the panel. The GPU state says "alpha blend" for most draws, with an alpha of 1; the table
counts those as opaque. The rows that edges cross are what the time follows, not the triangles: that is why outlines are drawn, not triangles.

Memory of the content: the `.bsm` models and the script are 26 MB as upstream builds them, one scene 0.4 to 3.3 MB (scene 15), the script
0.98 MB. `tools/pack.py` makes one file of 7.0 MB of it: 1,541 shapes, 514,661 outline points, 61,075 triangles where they are still needed.

## Our player and renderer

- `tools/pack.py` reads upstream's built files, works out all random values, springs and matrices, and turns triangles into closed outlines.
- `main/show.c` plays that file: time in, a list of shapes with a matrix and a colour out.
  Against upstream over all 14,230 pictures and 1,383,307 draws [PC]: no picture with another number of draws, no other shape, no
  other colour or growth. Positions are within 0.03 pixels for most; more only for far zooms and points near the horizon.
- `main/raster.c` draws them, in strips of 16 panel rows, straight in the turned orientation of the panel. A panel row is a column of
  the picture. The strips do not depend on each other, so any core takes the next one. Blends: alpha, add, subtract, "colour minus what is there", multiply;
  the mask; colours for each corner with a 4x4 dither; growing strokes by cutting triangles.
- Against upstream's pictures made at four times the size and reduced (96 pictures, one each 4.9 s) [PC]: mean difference 5.1 of 255. Without three pictures of
  scene 10 it is 2.3. Those three show a pattern of thin rays; ours is turned by 0.2 degrees against upstream's, which moves every
  ray but does not change what one sees. The turn is a step of upstream's 1/60 s clock [reasoned, not proven].

## Speed on the badge [sim]

`host/rv/scenes.sh`: our two files compiled by the badge's compiler for its processor and run in the simulator of
tanmatsu-descent3 (`tools/rv`). The costs, 1.3 cycles for an instruction, 10 for a miss of the first cache and 187 for a line
from PSRAM, are that port's, fitted to its badge runs, where the parts of a picture came out 5 to 11 % from the badge's [port: descent3 NOTES.md].
"Two cores" is the player, plus half of the rest: the work is in 12 and in 50 parts that either core takes. It does not
have in it: both cores waiting for the same PSRAM, the sound (7.4 % of a core for Vorbis [measured, first run]), and copying
the strips to the panel's picture (768,000 bytes by DMA: 5.1 ms beside the drawing, 0.2 ms of a core [port: third-core NOTES.md, 2589f35]).

The first run on the badge (2026-12-28, 75890a3, whole show) beside the simulator's figures for that build, and the simulator's for the renderer of 1afe85c,
with a picture each 1.01 s. ms for a picture, without the glow. The pictures a second of the first run are with a fault in the pacing (NOTES.md, Builds):

| scene | first build: simulated mean | mean on the badge | a second on the badge | now: simulated mean | 9 of 10 | worst | glow |
|---|---|---|---|---|---|---|---|
| 1 flute part | 21 | 21 | 30.4 | 14 | 31 | 32 |  |
| 2 belly dub | 18 | 17 | 38.4 | 13 | 23 | 25 | yes |
| 3 mystic dub | 28 | 30 | 17.0 | 24 | 38 | 67 |  |
| 4 stalling angle | 16 | 15 | 33.6 | 9 | 13 | 28 | yes |
| 5 SID revival | 25 | 29 | 24.3 | 17 | 23 | 31 |  |
| 6 better land | 9 | 12 | 52.4 | 7 | 13 | 13 | yes |
| 7 sugar fairy | 20 | 26 | 26.7 | 17 | 34 | 36 |  |
| 8 it's all right | 4 | 6 | 57.9 | 2 | 4 | 13 | yes |
| 9 eternal happiness | 42 | 35 | 21.4 | 32 | 52 | 53 |  |
| 10 turbulences | 68 | 62 | 13.9 | 48 | 55 | 56 |  |
| 11 au revoir | 14 | 17 | 31.4 | 11 | 15 | 19 | yes |
| 12 ready steady go | 25 | 19 | 32.9 | 21 | 40 | 53 |  |
| 13 evolution | 51 | 59 | 12.7 | 36 | 43 | 51 |  |
| 14 alien visit | 12 | 15 | 38.3 | 10 | 16 | 21 | yes |
| 15 showdown | 63 | 59 | 12.1 | 45 | 72 | 75 |  |
| 16 credits | 7 | 7 | 58.7 | 5 | 5 | 24 | yes |

The panel shows 60 pictures a second at the most [port: supertux]; pictures are dropped, never time. A picture stays for whole refreshes of 16.7 ms: 20 a second needs
49 ms or less, 15 a second 66.

**What to expect on the badge** [est: simulated now, times what the first run measured of the simulated mean of that scene, less 4 % because the music is decoded ahead]:
- 20 a second or more in scenes 1 to 9, 11, 12, 14 and 16. One moment is slower: about 70 ms at 60.4 s in scene 3 (220 ms on the badge in the first run).
- Scene 10: 20 or more for its first half; the second half (from 281 s) comes out at 48 to 49 ms, on the edge of 20. If it is a millisecond more it shows 15.
- Scene 13: 20 for most of it. The pictures at 355 and 379 s need 55 ms, and one moment at 354.6 s about 85.
- Scene 15: 15 a second from 414 to 428 s (55 to 68 ms), 20 and more in the rest. **20 cannot be reached there without giving something up**: 3,700 triangles with
  a colour for each corner make 100,000 rows of triangles in a picture, of which 36,000 pieces are visible. Colours for every second row only would save about a seventh of the time [est], still not enough for 20.

**What the second run gave** [measured on the badge, 477b24f, 2026-12-28]. "Slowest" is the slowest second of the scene:

| scene | first run: ms | a second | slowest | second run: ms | a second | slowest | glow |
|---|---|---|---|---|---|---|---|
| 1 | 21 | 30.4 | 15 | 15.6 | 38.3 | 20.0 |  |
| 2 | 17 | 38.4 | 20 | 24.4 | 27.4 | 20.0 | yes |
| 3 | 30 | 17.0 | 4.3 | 26.6 | 28.1 | 13.8 |  |
| 4 | 15 | 33.6 | 15.2 | 21.0 | 29.3 | 20.0 | yes |
| 5 | 29 | 24.3 | 15 | 21.5 | 30.9 | 20.6 |  |
| 6 | 12 | 52.4 | 24.6 | 19.9 | 30.0 | 30.0 | yes |
| 7 | 26 | 26.7 | 12 | 23.8 | 28.5 | 15.0 |  |
| 8 | 6 | 57.9 | 30 | 13.7 | 51.2 | 30.0 | yes |
| 9 | 35 | 21.4 | 12 | 28.0 | 26.7 | 15.0 |  |
| 10 | 62 | 13.9 | 12 | 45.4 | 17.9 | 15.0 |  |
| 11 | 17 | 31.4 | 16.7 | 23.3 | 29.9 | 23.6 | yes |
| 12 | 19 | 32.9 | 12 | 16.1 | 40.0 | 15.3 |  |
| 13 | 59 | 12.7 | 7.5 | 40.3 | 19.4 | 15.0 |  |
| 14 | 15 | 38.3 | 15 | 22.7 | 29.7 | 20.0 | yes |
| 15 | 59 | 12.1 | 7.5 | 45.1 | 17.1 | 12.4 |  |
| 16 | 7 | 58.7 | 21 | 14.5 | 39.1 | 26.0 | yes |

- The nine scenes without glow all show more pictures. The seven with glow show fewer on average (6 went from 52 to 30, 16 from 59 to 39, 2 from 38 to 27), because
  the glow takes 6 to 8 ms and 17 ms is a step of the panel. Their slowest second is the same or better in all seven.
- The estimate above was too good for scenes 7 (193 to 200 s) and 9 (252 to 264 s): 50 to 58 ms, so 15 a second and not 20. Scene 10's second half needs 52 ms, not 48 to 49.
  Scene 15 needs 55 to 66 ms and shows 13, not 15.
- Each core had two strips, not three: 55,263 bytes were free in the chip and the third pair asks for more than 55,296.

**Third run, the faster renderer** [badge, 2026-12-28; 34.9 pictures a second over the whole show, 30.3 before; glow in the same scenes]

| scene | ms | a second | slowest |
|---|---|---|---|
| 1 | 14.5 | 42.0 | 30.0 |
| 2 | 17.2 | 40.9 | 21.6 |
| 3 | 26.2 | 28.2 | 13.8 |
| 4 | 18.4 | 30.4 | 20.0 |
| 5 | 19.0 | 32.6 | 21.6 |
| 6 | 17.3 | 33.0 | 30.0 |
| 7 | 21.0 | 32.5 | 15.0 |
| 8 | 11.6 | 58.0 | 33.0 |
| 9 | 24.6 | 29.5 | 16.0 |
| 10 | 28.5 | 30.3 | 30.0 |
| 11 | 20.7 | 30.0 | 30.0 |
| 12 | 15.4 | 40.2 | 15.0 |
| 13 | 36.3 | 21.2 | 16.7 |
| 14 | 19.9 | 32.3 | 30.0 |
| 15 | 43.9 | 17.1 | 12.6 |
| 16 | 12.9 | 59.2 | 60.0 |

- 28 seconds of the show are under 20 pictures a second, 67 before: 14 in scene 15, 4 in 3, 3 in 7 and 12, 2 in 9 and 13. 103 seconds are at 55 or more, 53 before. The first and the last second of a scene are left out of the column "slowest".
- The time of a picture includes the script of the next one, which is worked out beside the strips.
- What did it: sums of areas in 16 bits, so that each core has its third strip and dense shapes go eight pixels at a time (scene 10); nothing worked out for parts of strokes and
  gradients beside the picture (7, 9); gradients that add light by a way of their own (13). At 5 to 7 s masks go by eight pixels
  too: scene 1 needed 33 ms there and showed 20 a second, and shows 30 now, at 28 ms.

**What made it faster** [sim, both cores]: hidden parts of gradients are not computed (60.4 s: 251 to 67 ms), an edge that two parts of a growing stroke share is left out
(scene 9: 62 to 52), single channels added by a table (scene 10: 84 to 56), only the columns that a shape touched are looked through, eight pixels at a time for more blends.

**Glow.** The original is 3/4 of the picture plus 1/4 of a copy spread by eight samples three pixels apart along both axes, a bell of 4 pixels.
`main/glow.c` makes the same from the same picture, not the one before: cells of 4x4 pixels, a filter of five cells, straight lines between them, dither. Against upstream's
pictures with bloom, 96 of them at 800x480 [PC]: mean difference 7.5 of 255 with it, 9.9 without (upstream's edges are not smoothed at that size, which is most of the rest).
It costs 9.3 ms for two cores in the simulator, of which about 1.6 for reading the picture back, which the app does not do [est: 6 to 8 on the badge].
- It is in the scenes that keep 25 pictures a second with it: 2, 4, 6, 8, 11, 14 and 16. The others go without: one of the two is lost, and moving smoothly comes first.
- It never switches where one can see it: it begins and ends on a plain colour or a cut, and comes or goes in 17 steps over 1.5 s where a scene grows out of the one before (`main/glow_when.h`).

**Motion blur.** Two or more pictures for one. It fits only scenes 8 and 16, and a blur that comes and goes is worse than none: no.

## Whose work is in it

The repository has no licence file. What its files say:

| files | say |
|---|---|
| `src/altona/main` base (graphics, math, serialize, sound, system.hpp, types, types2, windows) and util (camera, effect, image, musicplayer, painter, scanner, shaders.asc), `src/masagin/main.*`, msglib `ippmtrl.asc`, `shaders.asc`, `ogg_example` | "(C) 2005 Dierk Ohlerich, all rights reserved" |
| nearly all other files of `src/libs/msglib`, util `animation`, `scanconfig` | "Copyright (C) 2005-2006 by Dierk Ohlerich, all rights reserved", "to license this software, please contact the copyright holder" |
| msglib `packfile`, `vorbisplayer` | "Copyright (C) 2008 by Bob Fungus (.th), all rights reserved" |
| `tools/tinymarshal.py` | Copyright 2005, 2006 Leonard Ritter, GPL version 2 or later |
| `graphics_vk`, `vkcore`, `platform_linux`, `system_linux`, `sdl_shim`, `shaders/*.slang`, `msgc.py`, `svg2bsm.py` and the other new tools | nothing |
| `gl.h` | SGI GLX Public License |
| `stb_vorbis.inl` | public domain (Sean Barrett) |
| the SVG shapes, the `.msg` scripts, `masagin.ogg` | nothing |

farbrausch/fr_public has altona_wz4 under a BSD licence. That is a later Altona, and msglib is not in it; it changes nothing here.

**What the badge needs of theirs, and what is ours:**
- none of the files above that say "all rights reserved": no Altona, no msglib, no line of Dierk Ohlerich's or .th's code;
- the show itself: all shapes, the script and the music, in packed form. Made by the authors at Neuro and Farbrausch. They are not in this repository; the releases have them from 0.1.1 on;
- `stb_vorbis` v1.25 (MIT or public domain), from its own source, not upstream's `stb_vorbis.inl`;
- three icons, cut out of a picture of the show;
- `loader.dat`, the show's own loading bar, packed like the rest.

The player was not written blind: msglib and Leonard Ritter's tools were read to learn what each operation does, and the format
of the files. No code was copied. The packer runs upstream's own tools on the PC; they are fetched, not included.

For 0.1.0 no licence was given for the show, and the release held the player only. Creators of the show
are fine with its release, with credit and links. From 0.1.1 on its three files are in the releases and in the app repository.
