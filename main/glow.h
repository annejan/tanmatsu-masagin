// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The original's glow: three quarters of the picture and one quarter of a soft copy of the same picture. The original spreads
// the copy by eight samples with binomial weights, three pixels apart, along each axis, which is a bell of 4 pixels. Here the
// copy has a cell for 4x4 pixels, a filter of five cells and straight lines between cells, which adds up to the same width.
// A surface of one colour keeps exactly that colour.
//   glow_shrink(strip, cells)                    after a strip is drawn
//   glow_mix(strip, above, here, below, room, strength)    when the strips on both sides have their cells too; at the ends of the picture the strip's own
#pragma once
#include "raster.h"
enum { GLOW_FULL = 16 };       // the strength of the original's; from 1 up, for a glow that comes or goes slowly
enum { GLOW_ROWS = STRIP_ROWS / 4, GLOW_W = PANEL_W / 4 };
typedef struct { uint16_t c[GLOW_ROWS][3][GLOW_W]; } __attribute__((aligned(16))) glow_t;
typedef struct { uint16_t v[3][PANEL_W], a[3][GLOW_W], b[3][GLOW_W], t[GLOW_W + 16]; } __attribute__((aligned(16))) glow_room_t;     // what each core needs, in fast memory
void glow_shrink(uint16_t *strip, glow_t *cells, glow_room_t *);     // fills the black borders with the colours beside them
void glow_mix(uint16_t *strip, const glow_t *above, const glow_t *here, const glow_t *below, glow_room_t *, int strength);     // makes the borders black again
int  glow_test(uint16_t *strip, uint16_t *other, glow_room_t *);     // random colours by the vector instructions and by C: how many values differ
