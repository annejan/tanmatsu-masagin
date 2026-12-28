// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// One picture of a show on both cores, into one of the panel's own buffers.
#pragma once
#include "raster.h"
typedef struct { uint32_t play, geometry, strips; raster_stats_t work; } draw_us_t;     // microseconds
bool draw_init(void);                                       // from the task that will draw; it and the helper may use both cores
void draw_picture(show_t *, raster_t *, float time, uint16_t *panel, draw_us_t *);
void draw_next(show_t *, float time);                       // before draw_picture: the time of the picture after that one. Its script is worked out meanwhile; a picture for another time (later, never earlier) works out its own
void draw_glow(int strength);                               // the original's glow from the next picture on: 0 for none, 16 as it is (glow.h)
void draw_by_cpu(bool);                                     // for tests: strips are copied by the cores in place of the DMA
int draw_test(uint16_t *panel);                             // TEST builds: how often a vector function was wrong, on both cores with the DMA beside them; three seconds
uint32_t draw_helper_stack(void);
