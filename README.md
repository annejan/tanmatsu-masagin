# Masagin, on the Tanmatsu

[Masagin](https://github.com/paniq/masagin) is a demo by **Neuro** and **Farbrausch** from 2008, the invitation to NVScene.
**Leonard Ritter** ported it to Linux and Vulkan in 2026. This is the same show on the Tanmatsu badge: an ESP32-P4 with two cores
at 360 MHz and no GPU. All sixteen scenes, the whole music, and the makers' own credits; nothing of ours is added to it.

The badge has its own small player and a software renderer in C. Every edge is smoothed by the area that it covers, in the
full 800x480 with the original's black borders. The music is the clock: when a picture takes too long there are fewer of them, and
the show stays in time. The original's glow is in the seven scenes that have time for it; its motion blur is not there.

Esc or the power button leaves, the volume keys work, and headphones do too.

## Build and run

Needs ESP-IDF v6.0.2, and for the show's files git, make, g++ and python3 with numpy.

```
git submodule update --init
tools/fetch.sh                      # gets the show, builds its content, packs it into work/
make build DEVICE=tanmatsu RELEASE=1
make install DEVICE=tanmatsu RELEASE=1
```

Copy `work/loader.dat`, `work/masagin.dat` and `work/masagin.ogg` to `/sd/masagin/` on the card.
`make build TEST=1` is a silent build for a badge with nobody at it: see the top of `main/main.c`.

On a PC: `host/play.c` draws the show with the same code, `host/check.sh` compares it with the original's pictures, and
`host/rv/` runs the badge's own machine code in a simulator. SCOUT.md has what was counted and measured, NOTES.md how it was made.

## Whose work this is

The show is by its authors, and so are the shapes, the script and the music. They are not in this repository, and no licence comes with them.
The player and the renderer here are new and under the MIT licence; no source file of the original is in them. They do follow what the original does, step
by step, and that was learned by reading it. LICENSE has the rest: stb_vorbis (public domain), unscii-16 (CC0-1.0), tanmatsu-port-kit (MIT).
