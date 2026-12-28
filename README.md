# Masagin, on the Tanmatsu

[Masagin](https://github.com/paniq/masagin) is a demo by **Neuro** and **Farbrausch** from 2008, the invitation to NVScene.
It is [on Pouët](https://www.pouet.net/prod.php?which=50131).
**Leonard Ritter** ported it to Linux and Vulkan in 2026. This is the same show on the Tanmatsu badge: an ESP32-P4 with two cores
at 360 MHz and no GPU. All sixteen scenes, the whole music, and the makers' own credits; nothing of ours is added to it.

The badge has its own small player and a software renderer in C. Every edge is smoothed by the area that it covers, in the
full 800x480 with the original's black borders. The music is the clock: when a picture takes too long there are fewer of them, and
the show stays in time. On the badge that is 30 a second on average, and about 15 in parts of scenes 7, 9, 10 and 15. The original's glow is in the seven scenes that have time for it; its motion blur is not there.

Esc or the power button leaves, the volume keys work, and headphones do too.

## Get it on the badge

The easy way: install Masagin from the app repository in the badge's launcher, on the SD card. The show comes with it.

By hand: the [releases](https://github.com/annejan/tanmatsu-masagin/releases) have the app, `masagin-tanmatsu.bin`, and the three files of
the show, `loader.dat`, `masagin.dat` and `masagin.ogg`, 13 MB together.

**1. The show's files.** Download the three into a folder `work`. Or make them yourself, from Leonard Ritter's repository. The script for that
was tried on Ubuntu 24.04 and on openSUSE; not on a Mac or on Windows. It needs git, make and python3 with numpy, PyOpenGL and the GLU library. On Debian and Ubuntu:

```
sudo apt install git make python3-numpy python3-opengl libglu1-mesa
```

```
git clone --recurse-submodules https://github.com/annejan/tanmatsu-masagin
cd tanmatsu-masagin
tools/fetch.sh
```

It gets commit `f034514` of https://github.com/paniq/masagin, builds the shapes with that repository's own tools, and packs them: `work/loader.dat`,
`work/masagin.dat` and `work/masagin.ogg`, 13 MB together. That takes about 4 minutes on one core of a laptop,
and it uses all cores that it finds. Most of that time it says nothing. At the end it says whether they are
the same files as those that ran on the badge.

**2. Copy the three files to the folder `masagin` on the SD card.** With a card reader, or over USB as below.

**3. The app, over USB.** Badgelink is the badge's own tool for this. Needs python3 with venv (`python3-venv` on Debian and Ubuntu):

```
git clone https://github.com/badgeteam/esp32-component-badgelink badgelink
python3 -m venv badgelink/tools/.venv
badgelink/tools/.venv/bin/pip install -r badgelink/tools/requirements.txt
```

Connect the badge and press the purple diamond in its launcher. Then, with the downloaded `masagin-tanmatsu.bin` in this folder:

```
bl=badgelink/tools/badgelink.sh
$bl fs mkdir /sd/masagin
for f in loader.dat masagin.dat masagin.ogg; do $bl fs upload /sd/masagin/$f work/$f; done
$bl appfs upload com.annejan.masagin Masagin 1 masagin-tanmatsu.bin
$bl start com.annejan.masagin
```

If the badge is not found on Linux, `badgelink/tools/60-badgelink.rules` is the udev rule that gives you access to it.

## Build the app

Needs [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v6.0.2/esp32p4/get-started/) v6.0.2, installed for the esp32p4. Put the path of its folder in a file `.IDF_PATH` here.

```
echo /path/to/esp-idf > .IDF_PATH
make build RELEASE=1       # build/tanmatsu-release/application.bin, no log or console
make install RELEASE=1     # builds, and installs over badgelink (step 3 above); never over a serial port
```

Without `RELEASE=1` it logs to the console and to `/sd/masagin/log.txt`.
`make build TEST=1` is a silent build for a badge with nobody at it: see the top of `main/main.c`.

On a PC: `host/play.c` draws the show with the same code, `host/check.sh` compares it with the original's pictures, and
`host/rv/` runs the badge's own machine code in a simulator, which belongs to another port and is not published. SCOUT.md has what was counted and measured, NOTES.md how it was made.

## Who made it

The show's own credits, as it spells them: "in order of appearance" **paniq, chaos, kb, faith, pittip, cp, tournesol**; "thanks to" steeler, temis,
scamp, leia, exoticorn, docd. Its opening says "a farbrausch neuro production", presented by Nvision 08, Breakpoint and scene.org.
Leonard Ritter is paniq.

## Whose work this is

The show is by its authors, and so are the shapes, the script and the music. paniq and faith, who made
music, code and graphics of it, told Anne Jan Brouwer in 2026 that it is public domain and may be released with this port, with credit and links.
If you pass it on, keep those with it: the names above, [Masagin on Pouët](https://www.pouet.net/prod.php?which=50131) and [Leonard Ritter's repository](https://github.com/paniq/masagin).
The player and the renderer here are new and under the MIT licence; no source file of the original is in them. They do follow what the original does, step
by step, and that was learned by reading it. The icons are cut out of a picture of the show.
LICENSE has the rest: stb_vorbis (public domain), unscii-16 (CC0-1.0), tanmatsu-port-kit (MIT), and what comes with ESP-IDF.

This port is not made or endorsed by Neuro or Farbrausch.
