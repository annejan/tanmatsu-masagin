#!/bin/sh
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: CC0-1.0
# A build on one core, with only the lines that matter: tools/build.sh [TEST=1] [RELEASE=1]
cd "$(dirname "$0")/.."; NINJAFLAGS=-j1 MAKEFLAGS= taskset -c 2 nice make build DEVICE=tanmatsu "$@" > build.log 2>&1; r=$?
grep -E "error:|masagin/main.*warning:|undefined ref|overflowed|binary size|will not fit|CMake Error" build.log | sort -u | head -40; exit $r
