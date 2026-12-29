// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Three frame buffers of the panel's own driver, drawn into directly, and a flip at a chosen refresh.
#pragma once
#include <stdbool.h>
#include <stdint.h>
bool      panel_init(void);
int       panel_free(void);                 // the number of a buffer that nobody shows or will show; waits for one
uint16_t* panel_buffer(int i);
uint32_t  panel_refreshes(void);            // refreshes counted so far
int64_t   panel_time(uint32_t refresh);     // when that refresh begins, in esp_timer's time
void      panel_written(int i);             // after a core wrote to a buffer itself, before panel_show; draw_picture does it itself
uint32_t  panel_show(int i, uint32_t refresh);  // show buffer i from that refresh on, or the first possible one: returns which, and does not wait for it. One picture at a time waits there
int       panel_shown(void);                // the buffer on the glass
uint32_t  panel_flips_late(void);           // pictures that waited there and came later than panel_show said
uint32_t  panel_flips_most(void);           // by how many refreshes at the most
uint32_t  panel_forced(void);               // how often a wait here was given up: 0, or the panel or the timer's task stood still
extern uint32_t panel_period_us;
