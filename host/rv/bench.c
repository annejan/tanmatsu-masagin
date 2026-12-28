// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Our player and renderer as the badge's compiler makes them, in the RISC-V simulator of tanmatsu-descent3 (host/rv/run.sh).
// The input file is masagin.dat followed by a count and the times to draw. One line of counts for each step of each picture.
#include "../../main/glow.h"
#include "../../main/raster.h"
#include "../../main/vec.h"
#include <stdlib.h>
#include <string.h>
extern char _end[];
static uint32_t call(uint32_t number, uint32_t a, uint32_t b) {
    register uint32_t a0 __asm__("a0") = a; register uint32_t a1 __asm__("a1") = b; register uint32_t a7 __asm__("a7") = number;
    __asm__ volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a7) : "memory"); return a0;
}
void *malloc(size_t n) { static char *top; if (!top) top = _end; top = (char *)(((uintptr_t)top + 127) & ~(uintptr_t)127); char *p = top; top += n; return p; }
void *calloc(size_t a, size_t b) { void *p = malloc(a * b); memset(p, 0, a * b); return p; }
void free(void *p) { (void)p; }
void abort(void) { call(2, (uint32_t)"abort", 0); call(0, 0, 0); for (;;) {} }
static __attribute__((aligned(128))) uint8_t inner[128 * 1024];
void begin(void) {
    const uint8_t *in = (const uint8_t *)0x20000000; const show_file_t *f = (const void *)in; const uint32_t *n = (const void *)(in + ((f->size + 15) & ~15)); const float *t = (const float *)(n + 1);
    show_t *s = show_open(in, f->size, PANEL_H, PANEL_W); raster_t *r = raster_open(s, 5 << 20); uint16_t *fb = calloc(PANEL_W * PANEL_H, 2); (void)fb;
    if (!r || ((raster_work_size() + 127) & ~127u) + raster_more_size() > sizeof inner - PANEL_W * STRIP_ROWS * 2 - sizeof(glow_room_t)) abort();
    call(7, (uint32_t)inner, (uint32_t)inner + sizeof inner); uint16_t *out = (uint16_t *)inner; raster_work_t *w = (void *)(inner + PANEL_W * STRIP_ROWS * 2); raster_work_init(w, (char *)w + ((raster_work_size() + 127) & ~127u));
    { static uint16_t a[64] __attribute__((aligned(16))), b[64] __attribute__((aligned(16))); call(2, (uint32_t)"vectors that differ from C:", 0); call(1, vec_test(a, b), 0); }
    glow_room_t *room = (void *)(inner + sizeof inner - sizeof *room); static glow_t g[STRIPS]; call(2, (uint32_t)"glow:", 0); call(1, glow_test(out, fb, room), 0);
    for (uint32_t i = 0; i < *n; i++) {
        const show_draw_t *d; uint32_t bg; show_picture(s, t[i] - 1 / 30.f, &d, &bg);
        call(1, (uint32_t)(t[i] * 1000), 0); call(3, 0, 0); call(6, (uint32_t)"skip", 0); int m = show_picture(s, t[i], &d, &bg); call(6, (uint32_t)"play", 0);
        raster_begin(r, d, m, bg); for (int k = 0; k < RASTER_PARTS; k++) { raster_geometry(r, k); call(6, (uint32_t)"geo", 0); }
        for (int k = 0; k < STRIPS; k++) raster_strip(r, w, k, out);
        call(6, (uint32_t)"strips", 0);
#ifdef GLOW         // the second pass reads each strip from the panel's buffer; what the DMA writes is not in the counts
        for (int k = 0; k < STRIPS; k++) glow_shrink(out, &g[k], room);
        for (int k = 0; k < STRIPS; k++) { memcpy(out, fb + k * PANEL_W * STRIP_ROWS, PANEL_W * STRIP_ROWS * 2); glow_mix(out, &g[k ? k - 1 : k], &g[k], &g[k < STRIPS - 1 ? k + 1 : k], room, GLOW_FULL); }
        call(6, (uint32_t)"glow", 0);
#endif
        call(4, 0, 0);
#ifdef CHECK        // for host/sum.sh
        uint32_t h = 0; for (int k = 0; k < STRIPS; k++) { raster_strip(r, w, k, out); for (int j = 0; j < PANEL_W * STRIP_ROWS; j++) h = h * 31 + out[j]; } call(2, (uint32_t)"pixels", 0); call(1, h & 0x7fffffff, 0);
#endif
    }
    call(0, 0, 0);
}
__attribute__((naked, section(".text.start"))) void _start(void) { __asm__(".option push\n.option norelax\nla gp, __global_pointer$\n.option pop\nj begin"); }
