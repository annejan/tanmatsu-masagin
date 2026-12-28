// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Eight pixels at a time with the ESP32-P4's vector instructions. Each function has a twin in C beside it that gives the same
// pixels (vec_test); the PC uses only those. p is on a multiple of 16 bytes, n counts blocks of eight pixels.
// The chip's multiplications stop at the end of the number where the manual lets them wrap (tanmatsu-descent3): nothing here gets there.
#pragma once
#include <stdint.h>

// ---- one colour over what is there: a of 64 ----
typedef struct { uint16_t t[12]; } vec_blend_t;
static inline vec_blend_t vec_blend_make(uint32_t c, uint32_t a) {
    const uint32_t n = 64 - a; return (vec_blend_t){{(uint16_t)n, (uint16_t)((c >> 11) * a * 32 + 1024), (uint16_t)(n * 16), (uint16_t)((c >> 5 & 63) * a * 8 + 256), 4, 0x1f, (uint16_t)(n * 64), (uint16_t)((c & 31) * a + 32), 1}};
}
static inline void vec_blend_c(uint16_t *p, int n, const vec_blend_t *k) {
    const uint16_t *t = k->t; for (n *= 8; n--; p++) { const uint32_t d = *p; *p = ((((d & 0xf800) * t[0] >> 6) + t[1]) & 0xf800) | ((((d & 0x7e0) * t[2] >> 6) + t[3]) >> 4 & 0x7e0) | (((d & 31) * t[6] >> 6) + t[7]) >> 6; }
}
// ---- colours that change evenly: red and blue in 1/1024, green in 1/512, the dither inside already ----
typedef struct { int16_t v[3], step[3]; uint16_t t[3]; } vec_shade_t;       // v: at the first pixel; step: eight pixels on; t: 2048, 64, 1
static const int16_t vec_lanes[8] __attribute__((aligned(16))) = {0, 128, 256, 384, 512, 640, 768, 896};
static inline void vec_shade_c(uint16_t *p, int n, const vec_shade_t *k, const int16_t *dither) {       // dither: eight for red and blue, eight for green
    int r[8], g[8], b[8]; for (int i = 0; i < 8; i++) { r[i] = k->v[0] + (k->step[0] * vec_lanes[i] >> 10) + dither[i]; g[i] = k->v[1] + (k->step[1] * vec_lanes[i] >> 10) + dither[8 + i]; b[i] = k->v[2] + (k->step[2] * vec_lanes[i] >> 10) + dither[i]; }
    for (; n--; p += 8) for (int i = 0; i < 8; i++) { p[i] = (r[i] << 1 & 0xf800) | (g[i] >> 4 & 0x7e0) | b[i] >> 10; r[i] += k->step[0]; g[i] += k->step[1]; b[i] += k->step[2]; }
}

// ---- a row of colours over what is there: a of 64 ----
typedef struct { uint16_t t[11]; } vec_mix_t;
static inline vec_mix_t vec_mix_make(uint32_t a) { const uint32_t n = 64 - a; return (vec_mix_t){{(uint16_t)n, (uint16_t)a, 1024, (uint16_t)(n * 16), (uint16_t)(a * 16), 256, 4, (uint16_t)(n * 64), (uint16_t)(a * 64), 32, 1}}; }
static inline void vec_mix_c(uint16_t *p, const uint16_t *c, int n, const vec_mix_t *k) {
    const uint16_t *t = k->t; for (n *= 8; n--; p++, c++) { const uint32_t d = *p, s = *c;
        *p = ((((d & 0xf800) * t[0] >> 6) + ((s & 0xf800) * t[1] >> 6) + t[2]) & 0xf800) | ((((d & 0x7e0) * t[3] >> 6) + ((s & 0x7e0) * t[4] >> 6) + t[5]) >> 4 & 0x7e0) | (((d & 31) * t[7] >> 6) + ((s & 31) * t[8] >> 6) + t[9]) >> 6; }
}

#if defined(__riscv) && !defined(VEC_C)
static inline void vec_mix(uint16_t *p, const uint16_t *c, int n, const vec_mix_t *k) {      // c on a multiple of 16 bytes too
    const uint16_t *t = k->t; uint16_t *o = p; static const uint16_t masks[3] = {0xf800, 0x7e0, 0x1f}; const uint16_t *m = masks;
    __asm__ volatile("esp.movx.w.sar %[sar]\n"
        "1: esp.vld.128.ip q0, %[p], 16\n esp.vld.128.ip q1, %[c], 16\n"
        "esp.vldbc.16.ip q7, %[m], 2\n esp.vldbc.16.ip q5, %[t], 2\n esp.andq q3, q0, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.vmul.u16 q3, q3, q5\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q3, q3, q4\n esp.vadd.u16 q3, q3, q5\n esp.andq q2, q3, q7\n"
        "esp.vldbc.16.ip q7, %[m], 2\n esp.vldbc.16.ip q5, %[t], 2\n esp.andq q3, q0, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.vmul.u16 q3, q3, q5\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q3, q3, q4\n esp.vldbc.16.ip q6, %[t], 2\n esp.vadd.u16 q3, q3, q5\n esp.vmul.u16 q3, q3, q6\n esp.andq q3, q3, q7\n esp.orq q2, q2, q3\n"
        "esp.vldbc.16.ip q7, %[m], -4\n esp.vldbc.16.ip q5, %[t], 2\n esp.andq q3, q0, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.vmul.u16 q3, q3, q5\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q3, q3, q4\n esp.vldbc.16.ip q6, %[t], -20\n esp.vadd.u16 q3, q3, q5\n addi %[n], %[n], -1\n esp.vmul.u16 q3, q3, q6\n esp.orq q2, q2, q3\n esp.vst.128.ip q2, %[o], 16\n bnez %[n], 1b\n"
        : [p] "+cr"(p), [o] "+cr"(o), [c] "+cr"(c), [t] "+cr"(t), [n] "+r"(n), [m] "+cr"(m) : [sar] "cr"(6) : "memory");
}
static inline void vec_blend(uint16_t *p, int n, const vec_blend_t *k) {
    const uint16_t *t = k->t; uint16_t *o = p; static const uint16_t masks[2] = {0xf800, 0x7e0}; const uint16_t *m = masks;
    __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vldbc.16.ip q6, %[m], 2\n esp.vldbc.16.ip q7, %[m], 0\n"
        "1: esp.vld.128.ip q0, %[p], 16\n esp.vldbc.16.ip q4, %[t], 2\n esp.andq q1, q0, q6\n esp.vldbc.16.ip q5, %[t], 2\n esp.vmul.u16 q1, q1, q4\n esp.andq q2, q0, q7\n"
        "esp.vldbc.16.ip q4, %[t], 2\n esp.vadd.u16 q1, q1, q5\n esp.vmul.u16 q2, q2, q4\n esp.vldbc.16.ip q5, %[t], 2\n esp.andq q1, q1, q6\n esp.vldbc.16.ip q4, %[t], 2\n esp.vadd.u16 q2, q2, q5\n"
        "esp.vldbc.16.ip q3, %[t], 2\n esp.vmul.u16 q2, q2, q4\n esp.andq q3, q0, q3\n esp.vldbc.16.ip q4, %[t], 2\n esp.andq q2, q2, q7\n esp.vmul.u16 q3, q3, q4\n esp.vldbc.16.ip q5, %[t], 2\n esp.orq q1, q1, q2\n"
        "esp.vadd.u16 q3, q3, q5\n esp.vldbc.16.ip q4, %[t], -16\n addi %[n], %[n], -1\n esp.vmul.u16 q3, q3, q4\n esp.orq q1, q1, q3\n esp.vst.128.ip q1, %[o], 16\n bnez %[n], 1b\n"
        : [p] "+cr"(p), [o] "+cr"(o), [t] "+cr"(t), [n] "+r"(n), [m] "+cr"(m) : [sar] "cr"(6) : "memory");
}
static inline void vec_shade(uint16_t *p, int n, const vec_shade_t *k, const int16_t *dither) {
    const int16_t *v = k->v; const uint16_t *t = k->t; const int16_t *l = vec_lanes; static const uint16_t masks[2] = {0xf800, 0x7e0}; const uint16_t *m = masks;
    __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vld.128.ip q7, %[l], 0\n esp.vldbc.16.ip q0, %[v], 2\n esp.vldbc.16.ip q1, %[v], 2\n esp.vldbc.16.ip q2, %[v], 2\n"
        "esp.vldbc.16.ip q3, %[v], 2\n esp.vldbc.16.ip q4, %[v], 2\n esp.vldbc.16.ip q5, %[v], -4\n esp.vmul.s16 q3, q3, q7\n esp.vmul.s16 q4, q4, q7\n esp.vmul.s16 q5, q5, q7\n"
        "esp.vadd.s16 q0, q0, q3\n esp.vadd.s16 q1, q1, q4\n esp.vadd.s16 q2, q2, q5\n esp.vld.128.ip q6, %[d], 16\n esp.vld.128.ip q7, %[d], 0\n esp.vadd.s16 q0, q0, q6\n esp.vadd.s16 q2, q2, q6\n esp.vadd.s16 q1, q1, q7\n"
        "esp.vldbc.16.ip q6, %[m], 2\n esp.vldbc.16.ip q7, %[m], 0\n"
        "1: esp.vldbc.16.ip q3, %[t], 2\n esp.vldbc.16.ip q4, %[t], 2\n esp.vmul.u16 q3, q0, q3\n esp.vldbc.16.ip q5, %[t], -4\n esp.vmul.u16 q4, q1, q4\n esp.andq q3, q3, q6\n esp.vmul.u16 q5, q2, q5\n esp.andq q4, q4, q7\n esp.orq q3, q3, q5\n"
        "esp.vldbc.16.ip q5, %[v], 2\n esp.orq q3, q3, q4\n esp.vadd.s16 q0, q0, q5\n esp.vldbc.16.ip q4, %[v], 2\n esp.vst.128.ip q3, %[p], 16\n esp.vadd.s16 q1, q1, q4\n esp.vldbc.16.ip q5, %[v], -4\n addi %[n], %[n], -1\n esp.vadd.s16 q2, q2, q5\n bnez %[n], 1b\n"
        : [p] "+cr"(p), [t] "+cr"(t), [v] "+cr"(v), [l] "+cr"(l), [d] "+cr"(dither), [m] "+cr"(m), [n] "+r"(n) : [sar] "cr"(10) : "memory");
}
#else
#define vec_blend vec_blend_c
#define vec_shade vec_shade_c
#define vec_mix vec_mix_c
#endif

// How many of the random pixels differ between the vector instructions and C: 0 is right.
static inline uint32_t vec_rnd(uint32_t *s) { *s = *s * 1664525 + 1013904223; return *s >> 8; }
static inline int vec_test(uint16_t *a, uint16_t *b) {      // two places for 64 pixels, on multiples of 16 bytes
    uint32_t s = 1; int bad = 0;
#define RND vec_rnd(&s)
    for (int i = 0; i < 1000; i++) {
        for (int j = 0; j < 64; j++) a[j] = b[j] = (uint16_t)RND;
        const vec_blend_t k = vec_blend_make(RND & 0xffff, (uint32_t)(i % 65)); vec_blend(a, 1 + (i & 7), &k); vec_blend_c(b, 1 + (i & 7), &k); for (int j = 0; j < 64; j++) bad += a[j] != b[j];
        vec_shade_t h = {{0}, {0}, {2048, 64, 1}}; const int n = 1 + (i & 7); int16_t d[16] __attribute__((aligned(16))); for (int j = 0; j < 8; j++) { const int o = RND & 15; d[j] = (int16_t)(o * 60); d[j + 8] = (int16_t)(o * 30); }
        for (int j = 0; j < 3; j++) { const int top = j == 1 ? 32256 : 31744, x = (int)(RND % (uint32_t)top), y = (int)(RND % (uint32_t)top); h.v[j] = (int16_t)x; h.step[j] = (int16_t)((y - x) / (n * 8 + 8) * 8); }
        { static uint16_t c[64] __attribute__((aligned(16))); for (int j = 0; j < 64; j++) c[j] = (uint16_t)RND; const vec_mix_t x = vec_mix_make((uint32_t)(i % 65)); vec_mix(a, c, n, &x); vec_mix_c(b, c, n, &x); for (int j = 0; j < 64; j++) bad += a[j] != b[j]; }
        vec_shade(a, n, &h, d); vec_shade_c(b, n, &h, d); for (int j = 0; j < 64; j++) bad += a[j] != b[j];
    }
    return bad;
}
