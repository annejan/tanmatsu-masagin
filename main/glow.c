// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// See glow.h. A cell holds the sum of its 16 pixels in 1/512 of a level (green 1/256): a quarter of the range that the sums for a
// pixel use, so the soft copy is added as it is. Every vector function has a twin in C beside it that gives the same numbers.
#include "glow.h"
#include "vec.h"
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define FASTMEM IRAM_ATTR
#else
#define FASTMEM
#endif

// ---- four rows of pixels to the sums of each column: s has three rows of PANEL_W ----
static inline void sums_c(const uint16_t *p, uint16_t *s) {
    for (int x = 0; x < PANEL_W; x++) { int r = 0, g = 0, b = 0; for (int i = 0; i < 4; i++) { const uint32_t d = p[i * PANEL_W + x]; r += d >> 11; g += d & 0x7e0; b += d & 31; } s[x] = (uint16_t)r; s[PANEL_W + x] = (uint16_t)g; s[2 * PANEL_W + x] = (uint16_t)b; }
}
// ---- four sums to a cell ----
static inline void cells_c(const uint16_t *s, uint16_t *c, const uint16_t *scale) { for (int i = 0; i < GLOW_W; i++) c[i] = (uint16_t)((uint32_t)(s[i * 4] + s[i * 4 + 1] + s[i * 4 + 2] + s[i * 4 + 3]) * *scale >> 1); }
// ---- 1 8 14 8 1 of 32: along a row (t has eight more cells at both ends) and across five rows ----
#define BELL(far, near, mid) (uint16_t)(((near) * 8 >> 5) + ((mid) * 14 >> 5) + ((far) >> 5))
static inline void along_c(const uint16_t *t, uint16_t *c) { for (int i = 0; i < GLOW_W; i++) c[i] = BELL(t[i + 6] + t[i + 10], t[i + 7] + t[i + 9], t[i + 8]); }
static inline void across_c(const uint16_t *const *q, int at, uint16_t *c) { for (int i = at; i < at + GLOW_W; i++) *c++ = BELL(q[0][i] + q[4][i], q[1][i] + q[3][i], q[2][i]); }
// ---- three quarters of one row of cells and one of another, by the strength of the glow (GLOW_FULL: as it is) ----
static inline void between_c(const uint16_t *a, const uint16_t *b, uint16_t *t, const uint16_t *much) { for (int i = 0; i < GLOW_W; i++) t[i] = (uint16_t)((uint32_t)(3 * a[i] + b[i]) * *much >> 6); }
// ---- a row of cells to a value for each pixel, on straight lines between the middles of the cells (t as for along) ----
static inline void stretch_c(const uint16_t *t, uint16_t *v) {
    for (int i = 0; i < GLOW_W; i++, v += 4) { const int l = t[i + 7], c = t[i + 8], n = t[i + 9]; v[0] = (uint16_t)((c * 5 >> 3) + (l * 3 >> 3)); v[1] = (uint16_t)((l >> 3) + (c * 7 >> 3)); v[2] = (uint16_t)((n >> 3) + (c * 7 >> 3)); v[3] = (uint16_t)((c * 5 >> 3) + (n * 3 >> 3)); }
}
// ---- two rows of pixels with the same soft copy ----
#define D(a, b, c, d) {a * 128 + 64, b * 128 + 64, c * 128 + 64, d * 128 + 64, a * 128 + 64, b * 128 + 64, c * 128 + 64, d * 128 + 64}, {a * 64 + 32, b * 64 + 32, c * 64 + 32, d * 64 + 32, a * 64 + 32, b * 64 + 32, c * 64 + 32, d * 64 + 32}
static const uint16_t dither[2][4][8] __attribute__((aligned(16))) = {{D(0, 8, 2, 10), D(12, 4, 14, 6)}, {D(3, 11, 1, 9), D(15, 7, 13, 5)}};     // red, then green and blue, for each row
#undef D
static inline void weights(uint16_t *k, int much) { const uint16_t v[8] = {0xf800, (uint16_t)(64 - much), 0x7e0, (uint16_t)((64 - much) * 32), 32, 0x1f, (uint16_t)((64 - much) * 1024), 1}; memcpy(k, v, sizeof v); }
static inline void rows_c(uint16_t *p, const uint16_t *v, const uint16_t (*o)[8], const uint16_t *k) {
    for (int j = 0; j < 2; j++, p += PANEL_W, o += 2) for (int x = 0; x < PANEL_W; x++) {
        const uint32_t s = p[x], r = ((s & 0xf800) * k[1] >> 6) + v[x] + o[0][x & 7], g = ((s & 0x7e0) * k[3] >> 6) + v[PANEL_W + x] + o[1][x & 7], b = ((s & 31) * k[6] >> 6) + v[2 * PANEL_W + x] + o[1][x & 7];
        p[x] = (uint16_t)((r & 0xf800) | (g >> 5 & 0x7e0) | b >> 10);
    }
}
#if defined(__riscv) && !defined(VEC_C)
static const uint16_t bell[3] = {8, 14, 1};
static inline void sums(const uint16_t *p, uint16_t *s) {
    static const uint16_t table[3] = {1, 0x7e0, 0x1f}; const uint16_t *k = table; int n = PANEL_W / 8;
#define ROW(step) "esp.vld.128.ip q0, %[p], " step "\n esp.vmul.u16 q1, q0, q5\n esp.vadd.u16 q2, q2, q1\n esp.andq q1, q0, q6\n esp.vadd.u16 q3, q3, q1\n esp.andq q1, q0, q7\n esp.vadd.u16 q4, q4, q1\n"
    __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vldbc.16.ip q5, %[k], 2\n esp.vldbc.16.ip q6, %[k], 2\n esp.vldbc.16.ip q7, %[k], 0\n"
        "1: esp.vld.128.ip q0, %[p], 960\n esp.vmul.u16 q2, q0, q5\n esp.andq q3, q0, q6\n esp.andq q4, q0, q7\n" ROW("960") ROW("960") ROW("0")
        "addi %[p], %[p], -1440\n addi %[p], %[p], -1424\n addi %[n], %[n], -1\n esp.vst.128.ip q2, %[s], 960\n esp.vst.128.ip q3, %[s], 960\n esp.vst.128.ip q4, %[s], -1904\n bnez %[n], 1b\n"
        : [p] "+cr"(p), [s] "+cr"(s), [k] "+cr"(k), [n] "+r"(n) : [sar] "cr"(11) : "memory");
#undef ROW
}
static inline void cells(const uint16_t *s, uint16_t *c, const uint16_t *scale) {
    int n = GLOW_W / 8;
    __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vldbc.16.ip q7, %[k], 0\n"
        "1: esp.vld.128.ip q0, %[s], 16\n esp.vld.128.ip q1, %[s], 16\n esp.vld.128.ip q2, %[s], 16\n esp.vld.128.ip q3, %[s], 16\n esp.vunzip.16 q0, q1\n esp.vunzip.16 q2, q3\n esp.vadd.u16 q0, q0, q1\n esp.vadd.u16 q2, q2, q3\n"
        "esp.vunzip.16 q0, q2\n addi %[n], %[n], -1\n esp.vadd.u16 q0, q0, q2\n esp.vmul.u16 q0, q0, q7\n esp.vst.128.ip q0, %[c], 16\n bnez %[n], 1b\n"
        : [s] "+cr"(s), [c] "+cr"(c), [k] "+cr"(scale), [n] "+r"(n) : [sar] "cr"(1) : "memory");
}
static inline void along(const uint16_t *t, uint16_t *c) {
    const uint16_t *k = bell; int n = GLOW_W / 8;
    __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vldbc.16.ip q5, %[k], 2\n esp.vldbc.16.ip q6, %[k], 2\n esp.vldbc.16.ip q7, %[k], 0\n esp.vld.128.ip q0, %[t], 16\n esp.vld.128.ip q1, %[t], 16\n"
        "1: esp.vld.128.ip q2, %[t], 16\n esp.movx.w.sar.bytes %[b14]\n esp.src.q q3, q0, q1\n esp.movx.w.sar.bytes %[b2]\n esp.src.q q4, q1, q2\n esp.vadd.u16 q3, q3, q4\n esp.vmul.u16 q3, q3, q5\n"
        "esp.movx.w.sar.bytes %[b12]\n esp.src.q q0, q0, q1\n esp.movx.w.sar.bytes %[b4]\n esp.src.q q4, q1, q2\n esp.vadd.u16 q0, q0, q4\n esp.vmul.u16 q0, q0, q7\n esp.vmul.u16 q4, q1, q6\n esp.vadd.u16 q3, q3, q0\n esp.orq q0, q1, q1\n esp.vadd.u16 q3, q3, q4\n esp.orq q1, q2, q2\n"
        "addi %[n], %[n], -1\n esp.vst.128.ip q3, %[c], 16\n bnez %[n], 1b\n"
        : [t] "+cr"(t), [c] "+cr"(c), [k] "+cr"(k), [n] "+r"(n) : [sar] "cr"(5), [b14] "cr"(14), [b2] "cr"(2), [b12] "cr"(12), [b4] "cr"(4) : "memory");
}
static inline void across(const uint16_t *const *q, int at, uint16_t *c) {
    const uint16_t *k = bell, *a = q[0] + at, *b = q[1] + at, *m = q[2] + at, *d = q[3] + at, *e = q[4] + at; int n = GLOW_W / 8;
    __asm__ volatile("esp.movx.w.sar %[k]\n" : : [k] "cr"(5));
    __asm__ volatile("esp.vldbc.16.ip q5, %[k], 2\n esp.vldbc.16.ip q6, %[k], 2\n esp.vldbc.16.ip q7, %[k], 0\n"
        "1: esp.vld.128.ip q0, %[a], 16\n esp.vld.128.ip q1, %[e], 16\n esp.vld.128.ip q2, %[b], 16\n esp.vld.128.ip q3, %[d], 16\n esp.vld.128.ip q4, %[m], 16\n esp.vadd.u16 q0, q0, q1\n esp.vadd.u16 q2, q2, q3\n"
        "esp.vmul.u16 q0, q0, q7\n esp.vmul.u16 q2, q2, q5\n esp.vmul.u16 q4, q4, q6\n esp.vadd.u16 q0, q0, q2\n addi %[n], %[n], -1\n esp.vadd.u16 q0, q0, q4\n esp.vst.128.ip q0, %[c], 16\n bnez %[n], 1b\n"
        : [a] "+cr"(a), [b] "+cr"(b), [m] "+cr"(m), [d] "+cr"(d), [e] "+cr"(e), [c] "+cr"(c), [k] "+cr"(k), [n] "+r"(n) : : "memory");
}
static inline void between(const uint16_t *a, const uint16_t *b, uint16_t *t, const uint16_t *k) {
    int n = GLOW_W / 8;
    __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vldbc.16.ip q7, %[k], 0\n"
        "1: esp.vld.128.ip q0, %[a], 16\n esp.vld.128.ip q1, %[b], 16\n esp.vadd.u16 q2, q0, q0\n esp.vadd.u16 q0, q0, q1\n esp.vadd.u16 q0, q0, q2\n addi %[n], %[n], -1\n esp.vmul.u16 q0, q0, q7\n esp.vst.128.ip q0, %[t], 16\n bnez %[n], 1b\n"
        : [a] "+cr"(a), [b] "+cr"(b), [t] "+cr"(t), [k] "+cr"(k), [n] "+r"(n) : [sar] "cr"(6) : "memory");
}
static inline void stretch(const uint16_t *t, uint16_t *v) {
    static const uint16_t table[4] = {5, 7, 3, 1}; const uint16_t *k = table; int n = GLOW_W / 8;
    __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vld.128.ip q0, %[t], 16\n esp.vld.128.ip q1, %[t], 16\n"
        "1: esp.vld.128.ip q2, %[t], 16\n esp.movx.w.sar.bytes %[b14]\n esp.src.q q3, q0, q1\n esp.vldbc.16.ip q7, %[k], 2\n esp.movx.w.sar.bytes %[b2]\n esp.src.q q4, q1, q2\n"        // left, right
        "esp.vmul.u16 q5, q1, q7\n esp.vldbc.16.ip q7, %[k], 2\n esp.vmul.u16 q6, q1, q7\n esp.vldbc.16.ip q7, %[k], 2\n esp.vmul.u16 q0, q3, q7\n esp.vmul.u16 q7, q4, q7\n esp.vadd.u16 q0, q0, q5\n esp.vadd.u16 q7, q7, q5\n"
        "esp.vldbc.16.ip q5, %[k], -6\n esp.vmul.u16 q3, q3, q5\n esp.vmul.u16 q4, q4, q5\n esp.vadd.u16 q3, q3, q6\n esp.vadd.u16 q4, q4, q6\n"
        "esp.vzip.16 q0, q4\n esp.vzip.16 q3, q7\n esp.vzip.16 q0, q3\n esp.vzip.16 q4, q7\n esp.vst.128.ip q0, %[v], 16\n esp.vst.128.ip q3, %[v], 16\n esp.vst.128.ip q4, %[v], 16\n esp.vst.128.ip q7, %[v], 16\n"
        "addi %[n], %[n], -1\n esp.orq q0, q1, q1\n esp.orq q1, q2, q2\n bnez %[n], 1b\n"
        : [t] "+cr"(t), [v] "+cr"(v), [k] "+cr"(k), [n] "+r"(n) : [sar] "cr"(3), [b14] "cr"(14), [b2] "cr"(2) : "memory");
}
static inline void rows(uint16_t *p, const uint16_t *v, const uint16_t (*o)[8], const uint16_t *k) {
    const uint16_t *d = o[0]; int n = PANEL_W / 8;
    __asm__ volatile("1: esp.vld.128.ip q0, %[p], 960\n esp.vld.128.ip q1, %[p], -960\n esp.movx.w.sar %[six]\n"
        "esp.vldbc.16.ip q7, %[k], 2\n esp.vldbc.16.ip q6, %[k], 2\n esp.andq q2, q0, q7\n esp.andq q3, q1, q7\n esp.vmul.u16 q2, q2, q6\n esp.vmul.u16 q3, q3, q6\n esp.vld.128.ip q6, %[v], 960\n esp.vadd.u16 q2, q2, q6\n esp.vadd.u16 q3, q3, q6\n"
        "esp.vld.128.ip q6, %[d], 32\n esp.vadd.u16 q2, q2, q6\n esp.vld.128.ip q6, %[d], -16\n esp.vadd.u16 q3, q3, q6\n esp.andq q2, q2, q7\n esp.andq q3, q3, q7\n"
        "esp.vldbc.16.ip q7, %[k], 2\n esp.vldbc.16.ip q6, %[k], 2\n esp.andq q4, q0, q7\n esp.andq q5, q1, q7\n esp.vmul.u16 q4, q4, q6\n esp.vmul.u16 q5, q5, q6\n esp.vld.128.ip q6, %[v], 960\n esp.vadd.u16 q4, q4, q6\n esp.vadd.u16 q5, q5, q6\n"
        "esp.vld.128.ip q6, %[d], 32\n esp.vadd.u16 q4, q4, q6\n esp.vld.128.ip q6, %[d], -32\n esp.vadd.u16 q5, q5, q6\n esp.movx.w.sar %[ten]\n esp.vldbc.16.ip q6, %[k], 2\n esp.vmul.u16 q4, q4, q6\n esp.vmul.u16 q5, q5, q6\n esp.andq q4, q4, q7\n esp.andq q5, q5, q7\n esp.orq q2, q2, q4\n esp.orq q3, q3, q5\n"
        "esp.vldbc.16.ip q7, %[k], 2\n esp.movx.w.sar %[six]\n esp.vldbc.16.ip q6, %[k], 2\n esp.andq q4, q0, q7\n esp.andq q5, q1, q7\n esp.vmul.u16 q4, q4, q6\n esp.vmul.u16 q5, q5, q6\n esp.vld.128.ip q6, %[v], -1904\n esp.vadd.u16 q4, q4, q6\n esp.vadd.u16 q5, q5, q6\n"
        "esp.vld.128.ip q6, %[d], 32\n esp.vadd.u16 q4, q4, q6\n esp.vld.128.ip q6, %[d], -48\n esp.vadd.u16 q5, q5, q6\n esp.movx.w.sar %[ten]\n esp.vldbc.16.ip q6, %[k], -14\n esp.vmul.u16 q4, q4, q6\n esp.vmul.u16 q5, q5, q6\n esp.orq q2, q2, q4\n esp.orq q3, q3, q5\n"
        "addi %[n], %[n], -1\n esp.vst.128.ip q2, %[p], 960\n esp.vst.128.ip q3, %[p], -944\n bnez %[n], 1b\n"
        : [p] "+cr"(p), [v] "+cr"(v), [k] "+cr"(k), [d] "+cr"(d), [n] "+r"(n) : [six] "cr"(6), [ten] "cr"(10) : "memory");
}
#else
#define sums sums_c
#define cells cells_c
#define along along_c
#define across across_c
#define between between_c
#define stretch stretch_c
#define rows rows_c
#endif

static inline void ends(uint16_t *t) { for (int i = 0; i < 8; i++) { t[i] = t[8]; t[8 + GLOW_W + i] = t[7 + GLOW_W]; } }
FASTMEM void glow_shrink(uint16_t *strip, glow_t *g, glow_room_t *w) {
    static const uint16_t scale[3] = {64, 1, 32};
    for (int r = 0; r < STRIP_ROWS; r++) { uint16_t *p = strip + r * PANEL_W; const uint16_t a = p[BORDER], b = p[BORDER + VIEW_W - 1]; for (int i = 0; i < BORDER; i++) { p[i] = a; p[BORDER + VIEW_W + i] = b; } }
    for (int q = 0; q < GLOW_ROWS; q++) { sums(strip + q * 4 * PANEL_W, w->v[0]); for (int k = 0; k < 3; k++) { cells(w->v[k], w->t + 8, &scale[k]); ends(w->t); along(w->t, g->c[q][k]); } }
}
FASTMEM void glow_mix(uint16_t *strip, const glow_t *above, const glow_t *here, const glow_t *below, glow_room_t *w, int strength) {
    const uint16_t much = (uint16_t)strength; uint16_t weight[8]; weights(weight, strength);
    const uint16_t *q[GLOW_ROWS + 6]; uint16_t (*a)[GLOW_W] = w->a, (*b)[GLOW_W] = w->b;
    for (int i = 0; i < GLOW_ROWS + 6; i++) { const int r = i - 3; q[i] = r < 0 ? above->c[above == here ? 0 : GLOW_ROWS + r][0] : r < GLOW_ROWS ? here->c[r][0] : below->c[below == here ? GLOW_ROWS - 1 : r - GLOW_ROWS][0]; }
    // pairs of rows: the first lies between the strip above's last row of cells and this one's first
    for (int k = 0; k < 3; k++) across(q, k * GLOW_W, a[k]);
    for (int i = 0; i <= GLOW_ROWS; i++) {
        for (int k = 0; k < 3; k++) across(q + i + 1, k * GLOW_W, b[k]);
        if (i) { for (int k = 0; k < 3; k++) { between(a[k], b[k], w->t + 8, &much); ends(w->t); stretch(w->t, w->v[k]); } rows(strip + (i * 4 - 2) * PANEL_W, w->v[0], dither[1], weight); }
        if (i < GLOW_ROWS) { for (int k = 0; k < 3; k++) { between(b[k], a[k], w->t + 8, &much); ends(w->t); stretch(w->t, w->v[k]); } rows(strip + i * 4 * PANEL_W, w->v[0], dither[0], weight); }
        uint16_t (*z)[GLOW_W] = a; a = b; b = z;
    }
    for (int r = 0; r < STRIP_ROWS; r++) { memset(strip + r * PANEL_W, 0, BORDER * 2); memset(strip + r * PANEL_W + BORDER + VIEW_W, 0, BORDER * 2); }
}

int glow_test(uint16_t *a, uint16_t *b, glow_room_t *w) {
    uint32_t s = 7; int bad = 0; uint16_t *const x = w->v[0], *const y = b + 4 * PANEL_W;
#define SAME(p, q, n) for (int j = 0; j < (n); j++) bad += (p)[j] != (q)[j];
    for (int i = 0; i < 40; i++) {
        const uint16_t much = (uint16_t)(i ? 1 + (i & 15) : GLOW_FULL); uint16_t weight[8]; weights(weight, much);
        for (int j = 0; j < 4 * PANEL_W; j++) a[j] = b[j] = i ? (uint16_t)vec_rnd(&s) : 0xffff;
        sums(a, x); sums_c(b, y); SAME(x, y, 3 * PANEL_W)
        for (int k = 0; k < 3; k++) { static const uint16_t scale[3] = {64, 1, 32}; cells(y + k * PANEL_W, w->a[k], &scale[k]); cells_c(y + k * PANEL_W, w->b[k], &scale[k]); } for (int k = 0; k < 3; k++) SAME(w->a[k], w->b[k], GLOW_W)
        memcpy(w->t + 8, w->b[0], GLOW_W * 2); ends(w->t);
        along(w->t, x); along_c(w->t, y); SAME(x, y, GLOW_W)
        stretch(w->t, x); stretch_c(w->t, y); SAME(x, y, PANEL_W)
        between(w->b[0], w->b[1], x, &much); between_c(w->b[0], w->b[1], y, &much); SAME(x, y, GLOW_W)
        const uint16_t *q[5] = {w->b[0], w->b[1], w->b[2], w->b[1], w->b[0]}; across(q, 0, x); across_c(q, 0, y); SAME(x, y, GLOW_W)
        for (int j = 0; j < 3 * PANEL_W; j++) x[j] = i ? (uint16_t)(vec_rnd(&s) % (much * 992u)) : 15872;
        rows(a, x, dither[i & 1], weight); rows_c(b, x, dither[i & 1], weight); SAME(a, b, 2 * PANEL_W)
    }
#undef SAME
    return bad;
}
