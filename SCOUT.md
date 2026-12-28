# Masagin on the Tanmatsu: scout

Masagin is a demo by Neuro and Farbrausch. Leonard Ritter ported it to Linux and Vulkan in 2026:
https://github.com/paniq/masagin, read here at f034514. This page says whether and how it fits the badge. Every figure
carries its origin: **[PC]** measured on the PC, **[port]** measured on a badge by another port, **[sim]** the badge's own machine
code run in a simulator, **[est]** estimated.

## Verdict: go

The whole show, at the full 800x480, with smooth edges and its own colours, from our own player and our own software renderer.

- **Speed on the badge** (first run, 2026-12-28, whole show, music heard): 31.5 pictures a second over 474 s, no gap in the sound.
- **Speed [sim]**: mean 26 ms for a picture on two cores, half of the show under 17 ms (60 pictures a second),
  nine of ten under 59 ms, worst 119 ms. Scenes 1 to 8, 11, 12, 14 and 16 run at 31 to 60 pictures a second, 9 at 22; scenes 10 and 15 are the problem (13 and 14), then 13 (18).
- **Memory**: 7.0 MB for the packed show, 6.1 MB for the music, 6 MB for the edges of a picture, 2.3 MB for three pictures of the
  panel: 22 of 32 MB. Internal memory: 74 KB of work space for each core [PC, sizes of the structures].
- **Largest risk**: permission, not technique. The shapes, the script and the music are the authors' work and carry no
  licence; the badge app contains them. After that: the simulator is right to about 10 % for another renderer, and says
  nothing about both cores sharing the memory.
- **First three steps**: (1) this renderer on the badge with the clock of the sound and a log of the time for each scene;
  (2) scenes 10, 15 and 13 faster, by the numbers of that run; (3) glow where time is left, and the authors' yes before
  anything is public.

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
tanmatsu-descent3 (`tools/rv`), a picture each 2.03 s of the show. The costs, 1.3 cycles for an instruction, 10 for a miss of the first cache and 187 for a line
from PSRAM, are that port's, fitted to its badge runs, where the parts of a picture came out 5 to 11 % from the badge's [port: descent3 NOTES.md].
"Two cores" is the player, plus half of the rest: the work is in 12 and in 50 parts that either core takes. It does not
have in it: both cores waiting for the same PSRAM, the sound (14 % of a core for Vorbis [port: supertux NOTES.md, 72fb182]), and copying
the strips to the panel's picture (768,000 bytes by DMA: 5.1 ms beside the drawing, 0.2 ms of a core [port: third-core NOTES.md, 2589f35]).

The last two columns are the badge's, 2026-12-28, whole show, with the pacing of that build (see NOTES.md: it held pictures too long after one slow one); the others are:
ms for a picture; "a second" is what the mean gives, with a tenth off for sound and memory [est]:

| scene | mean | 9 of 10 | worst | a second | mean on the badge | a second on the badge |
|---|---|---|---|---|---|---|
| 1 flute part | 21 | 44 | 46 | 44 | 21 | 30.4 |
| 2 belly dub | 18 | 32 | 36 | 49 | 17 | 38.4 |
| 3 mystic dub | 28 | 45 | 55 | 32 | 30 | 17.0 |
| 4 stalling angle | 16 | 20 | 44 | 57 | 15 | 33.6 |
| 5 SID revival | 25 | 39 | 41 | 36 | 29 | 24.3 |
| 6 better land | 9 | 15 | 16 | 60 | 12 | 52.4 |
| 7 sugar fairy | 20 | 42 | 44 | 45 | 26 | 26.7 |
| 8 it's all right | 4 | 4 | 15 | 60 | 6 | 57.9 |
| 9 eternal happiness | 42 | 68 | 69 | 21 | 35 | 21.4 |
| 10 turbulences | 68 | 84 | 84 | 13 | 62 | 13.9 |
| 11 au revoir | 14 | 18 | 18 | 60 | 17 | 31.4 |
| 12 ready steady go | 25 | 55 | 64 | 36 | 19 | 32.9 |
| 13 evolution | 51 | 64 | 72 | 18 | 59 | 12.7 |
| 14 alien visit | 12 | 19 | 21 | 60 | 15 | 38.3 |
| 15 showdown | 63 | 115 | 119 | 14 | 59 | 12.1 |
| 16 credits | 7 | 5 | 42 | 60 | 7 | 58.7 |

The panel shows 60 pictures a second at the most [port: supertux]; pictures are dropped, never time.

**Problems.** Scene 10 (thin rays, 290,000 rows crossed by edges, all blended by inversion), scene 15 (texts with 3,200 colour triangles over
colour gradients that fill the picture), scene 13 (270 blended shapes with gradients through a mask). All three are bound by
instructions, not memory. Gradients and blends of 16 pixels and more already use the vector unit (`main/vec.h`), which took scene 15 from 76 to 63 ms and the
worst picture from 142 to 119. What is left there is the many short pieces: starting a row of a triangle, single pixels at edges, and in scene 10 the edges themselves.

**Glow.** The original is 3/4 of the picture plus 1/4 of a blurred copy at half size.
- By the PPA: shrink, blur, enlarge, blend. A full-size blend alone takes 7.2 ms [port: third-core], an enlargement to the whole panel over 20 ms
  [port: redalert, 640x400 in 23 ms]: 35 to 45 ms for a picture [est], beside the cores. That would halve the smooth scenes.
- By the cores, inside the strips, from the small copy of the picture before: about 6 ms on two cores in C, 2 to 3 with the vector unit [est].
  That fits every scene that runs at 40 or more.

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

**What the badge app still contains of theirs:**
- none of the files above that say "all rights reserved": no Altona, no msglib, no line of Dierk Ohlerich's or .th's code;
- the show itself: all shapes, the script and the music, in packed form. They belong to the authors of Neuro and Farbrausch, and the app needs their yes;
- `stb_vorbis` v1.25 (MIT or public domain), from its own source, not upstream's `stb_vorbis.inl`;
- three icons, cut out of a picture of the show;
- `loader.dat`, the show's own loading bar, packed like the rest.

The player was not written blind: msglib and Leonard Ritter's tools were read to learn what each operation does, and the format
of the files. No code was copied. The packer runs upstream's own tools on a PC; they are fetched, not included.

It has not been asked: whether Dierk Ohlerich agrees with the publication of the Linux port, and whether the authors of the shapes and the music agree
with this one. Until then the packed show stays out of every public place, and the repository without it can only hold our own files.
