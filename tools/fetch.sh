#!/bin/bash
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
# fetch.sh: gets the show at the commit that this port was written against, builds its content with its own tools, and
# packs it for the badge into work/. Neither the show nor its source is part of this repository. Needs git, make, g++,
# python3 with numpy.
set -e
cd "$(dirname "$0")/.."; at=f034514d672500d8c7018c4fa3cb98b9a2e1e1bb
[ -d upstream/.git ] || { git init -q upstream; git -C upstream remote add origin https://github.com/paniq/masagin; }
[ "$(git -C upstream rev-parse -q --verify HEAD || true)" = $at ] || { git -C upstream fetch -q --depth 1 origin $at; git -C upstream checkout -q $at; }
[ -f upstream/build/masagin/demo.msg.o ] || make -C upstream -o deps content
mkdir -p work; python3 tools/pack.py upstream/build work/masagin.dat; python3 tools/pack.py upstream/build work/loader.dat loader; cp upstream/build/masagin/masagin.ogg work/masagin.ogg; ls -l work/loader.dat work/masagin.dat work/masagin.ogg
