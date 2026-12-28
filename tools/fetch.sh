#!/bin/bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
# fetch.sh: gets the show at the commit that this port was written against, builds its content with its own tools, and
# packs it for the badge into work/. Neither the show nor its source is part of this repository. Needs git, make and
# python3 with numpy and PyOpenGL (with the GLU library, which cuts the shapes into triangles; no screen or GPU is used).
set -e
cd "$(dirname "$0")/.."; at=f034514d672500d8c7018c4fa3cb98b9a2e1e1bb
for t in git make python3; do command -v $t >/dev/null || { echo "fetch.sh needs $t."; exit 1; }; done
python3 -c 'import numpy; from OpenGL.GLU import gluNewTess; gluNewTess()' 2>/dev/null || { echo "fetch.sh needs python3 with numpy and PyOpenGL, and the GLU library. Debian and Ubuntu: sudo apt install python3-numpy python3-opengl libglu1-mesa"; exit 1; }
[ -d upstream/.git ] || { git init -q upstream; git -C upstream remote add origin https://github.com/paniq/masagin; }
[ "$(git -C upstream rev-parse -q --verify HEAD || true)" = $at ] || { echo "Getting the show from https://github.com/paniq/masagin"; git -C upstream fetch -q --depth 1 origin $at; git -C upstream checkout -q $at; }
echo "Building its shapes and its script: some minutes, most of them without a word."
make -C upstream -o deps content
mkdir -p work; python3 tools/pack.py upstream/build work/masagin.dat; python3 tools/pack.py upstream/build work/loader.dat loader; cp upstream/build/masagin/masagin.ogg work/masagin.ogg; ls -l work/loader.dat work/masagin.dat work/masagin.ogg
if sha256sum -c --quiet <<'S'
849e90abd78c6f7ce74ef150836962d39d4addea977cace967b2210cb1f6e313  work/loader.dat
6e68064e5ae4d0f1bb42f6288a5ba6f92bbbbd0bac6cec130eaac0eb7e992e5f  work/masagin.dat
0daf1567af7e04faa29c668e8c37e127782abe25aefa5c11f08450f7bee30cda  work/masagin.ogg
S
then echo "Done: the same three files that were tried on the badge."
else echo "Done, but these are not the files that were tried on the badge. Another version of numpy or GLU can do that; they may well work."; fi
