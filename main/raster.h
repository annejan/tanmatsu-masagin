// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Draws the shapes of a picture without a GPU, straight in the panel's turned orientation, in strips of a few panel rows.
// Every edge is smoothed by the area that it covers. Work is split in two steps, and each step over any number of cores:
//   raster_geometry(r, part)            one call for each part, on any core: corners to the picture, edges sorted into strips
//   raster_strip(r, work, strip, out)   one call for each strip, when all parts are done: fills PANEL_W * STRIP_ROWS words
#pragma once
#include <stdatomic.h>
#include "show.h"

enum { PANEL_W = 480, PANEL_H = 800, STRIP_ROWS = 16, STRIPS = PANEL_H / STRIP_ROWS, BORDER = 15, VIEW_W = PANEL_W - 2 * BORDER, RASTER_PARTS = 12 };

typedef struct raster raster_t;
typedef struct raster_work raster_work_t;   // what one core needs while it draws strips; should be in fast memory

typedef struct { uint32_t edges, pieces, dropped, triangles, vertices, meshes; } raster_stats_t;

extern atomic_uint raster_opened;          // how far raster_open is with a show's triangles, in 1/1000: for a bar on the other core
raster_t *raster_open(const show_t *, uint32_t pool_bytes);     // the pool holds the edges of one picture. Joins the show's shaded triangles into larger areas: 1.2 s on the badge for the whole show
void raster_close(raster_t *);
uint32_t raster_work_size(void);
uint32_t raster_more_size(void);                       // a second piece for each core, so that neither is too large for the memory in the chip
void raster_work_init(raster_work_t *, void *more);
void raster_begin(raster_t *, const show_draw_t *, int count, uint32_t background);
void raster_geometry(raster_t *, int part);
void raster_strip(raster_t *, raster_work_t *, int strip, uint16_t *out);
raster_stats_t raster_stats(const raster_t *);
