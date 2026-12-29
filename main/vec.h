// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Eight pixels at a time with the ESP32-P4's vector instructions. Each function has a twin in C beside it that gives the same
// pixels (vec_test); the PC uses only those. p is on a multiple of 16 bytes, n counts blocks of eight pixels.
// A loop with vector instructions counts down first and then looks, so with no block at all it would run on through the memory: n is 1 or more, but
// for vec_fill and vec_copy. The twins stop the PC's player where that is broken.
// The chip's multiplications stop at the end of the number where the manual lets them wrap (tanmatsu-descent3): nothing here gets there.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __riscv
#define SOME_BLOCKS(n)
#else
#define SOME_BLOCKS(n) do { if ((n) < 1) __builtin_trap(); } while (0);
#endif

// ---- one colour over what is there: a of 64 ----
typedef struct { uint16_t t[12]; } vec_blend_t;
static inline vec_blend_t vec_blend_make(uint32_t c, uint32_t a) {
    const uint32_t n = 64 - a; return (vec_blend_t){{(uint16_t)n, (uint16_t)((c >> 11) * a * 32 + 1024), (uint16_t)(n * 16), (uint16_t)((c >> 5 & 63) * a * 8 + 256), 4, 0x1f, (uint16_t)(n * 64), (uint16_t)((c & 31) * a + 32), 1}};
}
static inline void vec_blend_c(uint16_t *p, int n, const vec_blend_t *k) {
    SOME_BLOCKS(n) const uint16_t *t = k->t; for (n *= 8; n--; p++) { const uint32_t d = *p; *p = ((((d & 0xf800) * t[0] >> 6) + t[1]) & 0xf800) | ((((d & 0x7e0) * t[2] >> 6) + t[3]) >> 4 & 0x7e0) | (((d & 31) * t[6] >> 6) + t[7]) >> 6; }
}
// ---- colours that change evenly: every channel in 1/512 of a level (green 1/256), the dither inside already ----
// The numbers stay inside 16 bits for seven pixels before the first and after the last one, if a channel changes by less than
// VEC_STEEP of them for a pixel. Pixels outside [lead, lead + n) stay as they are.
enum { VEC_STEEP = 2000 };
typedef struct { int16_t v[3], step[3]; } vec_shade_t;       // v: at the first pixel of the first block; step: eight pixels on
static const int16_t vec_lanes[8] __attribute__((aligned(16))) = {0, 128, 256, 384, 512, 640, 768, 896};
#define O 0xffff
static const uint16_t vec_from[8][8] __attribute__((aligned(16))) = {{O, O, O, O, O, O, O, O}, {0, O, O, O, O, O, O, O}, {0, 0, O, O, O, O, O, O}, {0, 0, 0, O, O, O, O, O}, {0, 0, 0, 0, O, O, O, O}, {0, 0, 0, 0, 0, O, O, O}, {0, 0, 0, 0, 0, 0, O, O}, {0, 0, 0, 0, 0, 0, 0, O}};
static const uint16_t vec_until[8][8] __attribute__((aligned(16))) = {{O, O, O, O, O, O, O, O}, {O, 0, 0, 0, 0, 0, 0, 0}, {O, O, 0, 0, 0, 0, 0, 0}, {O, O, O, 0, 0, 0, 0, 0}, {O, O, O, O, 0, 0, 0, 0}, {O, O, O, O, O, 0, 0, 0}, {O, O, O, O, O, O, 0, 0}, {O, O, O, O, O, O, O, 0}};
#undef O
static inline void vec_shade_c(uint16_t *p, int lead, int n, const vec_shade_t *k, const int16_t *dither) {       // dither: eight for red and blue, eight for green
    SOME_BLOCKS(n) for (int j = lead; j < lead + n; j++) {
        const int i = j & 7, z = j >> 3, r = k->v[0] + (k->step[0] * vec_lanes[i] >> 10) + dither[i] + k->step[0] * z, g = k->v[1] + (k->step[1] * vec_lanes[i] >> 10) + dither[8 + i] + k->step[1] * z, b = k->v[2] + (k->step[2] * vec_lanes[i] >> 10) + dither[i] + k->step[2] * z;
        p[j] = (uint16_t)((r << 2 & 0xf800) | (g >> 3 & 0x7e0) | b >> 9);
    }
}
// The same where one channel changes at the most: j; the steps of the others are zero.
#define vec_shade_one_c(p, lead, n, k, dither, j) vec_shade_c(p, lead, n, k, dither)
// ---- a copy ----
static inline void vec_copy_c(uint16_t *p, const uint16_t *c, int n) { for (n *= 8; n--;) *p++ = *c++; }
// ---- colours added to what is there, a of 64; each channel stops at the top ----
typedef struct { uint16_t t[13]; } vec_add_t;
static inline vec_add_t vec_add_make(uint32_t a) { return (vec_add_t){{0xffff, 0xf800, (uint16_t)a, 1024, 0x7e0, (uint16_t)a, 16, 0x1f, (uint16_t)(a * 16), 8, 4}}; }
static inline uint16_t vec_add1(uint32_t d, uint32_t s, uint32_t a) {
    const uint32_t r = (d >> 11) + (((s >> 11) * a + 32) >> 6), g = (d >> 5 & 63) + (((s >> 5 & 63) * a + 32) >> 6), b = (d & 31) + (((s & 31) * a + 32) >> 6);
    return (uint16_t)((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (b > 31 ? 31 : b));
}
static inline void vec_add_c(uint16_t *p, const uint16_t *c, int n, const vec_add_t *k) { SOME_BLOCKS(n) for (n *= 8; n--; p++, c++) *p = vec_add1(*p, *c, k->t[2]); }
// ---- colours times what is there ----
static inline uint16_t vec_mul1(uint32_t d, uint32_t s) {
    const uint32_t r = ((d & 0xf800) * ((s & 0xf800) * 66 >> 11) >> 11) + 1024, g = ((d & 0x7e0) * ((s & 0x7e0) * 2080 >> 11) >> 11) + 16, b = ((((d & 31) * 65535 >> 11) * ((s & 31) * 65535 >> 11) >> 11) + 8) * 132 >> 11;
    return (uint16_t)((r & 0xf800) | (g & 0x7e0) | b);
}
static inline void vec_mul_part_c(uint16_t *p, const uint16_t *c, int x, int n) { for (int i = x; i < x + n; i++) p[i] = vec_mul1(p[i], c[i]); }     // x pixels after p, n of them; c as p
static inline void vec_mul_c(uint16_t *p, const uint16_t *c, int n) { SOME_BLOCKS(n) for (n *= 8; n--; p++, c++) *p = vec_mul1(*p, *c); }
// ---- each pixel towards its opposite: c of 256 ----
static inline uint16_t vec_flip1(uint32_t d, uint32_t c) {
    const uint32_t n = ~d, e = 256 - c, r = ((d & 0xf800) * e >> 8) + ((n & 0xf800) * c >> 8) + 1024, g = ((d & 0x7e0) * e >> 8) + ((n & 0x7e0) * c >> 8) + 16, b = (((d & 31) * 32 * e >> 8) + ((n & 31) * 32 * c >> 8) + 16) >> 5;
    return (uint16_t)((r & 0xf800) | (g & 0x7e0) | b);
}
static inline void vec_flip_c(uint16_t *p, uint16_t *c, int n) { SOME_BLOCKS(n) for (n *= 8; n--; p++, c++) { *p = vec_flip1(*p, *c); *c = 0; } }     // leaves zeros in c

// ---- a row of colours over what is there: a of 64 ----
typedef struct { uint16_t t[11]; } vec_mix_t;
static inline vec_mix_t vec_mix_make(uint32_t a) { const uint32_t n = 64 - a; return (vec_mix_t){{(uint16_t)n, (uint16_t)a, 1024, (uint16_t)(n * 16), (uint16_t)(a * 16), 256, 4, (uint16_t)(n * 64), (uint16_t)(a * 64), 32, 1}}; }
static inline void vec_mix_c(uint16_t *p, const uint16_t *c, int n, const vec_mix_t *k) {
    SOME_BLOCKS(n) const uint16_t *t = k->t; for (n *= 8; n--; p++, c++) { const uint32_t d = *p, s = *c;
        *p = ((((d & 0xf800) * t[0] >> 6) + ((s & 0xf800) * t[1] >> 6) + t[2]) & 0xf800) | ((((d & 0x7e0) * t[3] >> 6) + ((s & 0x7e0) * t[4] >> 6) + t[5]) >> 4 & 0x7e0) | (((d & 31) * t[7] >> 6) + ((s & 31) * t[8] >> 6) + t[9]) >> 6; }
}

// ---- the same two with a for each pixel, in v (0 to 64); c as p ----
static inline void vec_mix_by_c(uint16_t *p, const uint16_t *c, const uint16_t *v, int n) {
    SOME_BLOCKS(n) for (; n--; c += 8) for (int i = 0; i < 8; i++, p++, v++) { const uint32_t d = *p, s = c[i], a = *v, m = 64 - a;
        *p = (uint16_t)((((d & 0xf800) * m >> 6) + ((s & 0xf800) * a >> 6) + 1024) & 0xf800) | ((((d & 0x7e0) * m >> 6) + ((s & 0x7e0) * a >> 6) + 16) & 0x7e0) | ((d & 31) * m + (s & 31) * a + 32) >> 6; }
}
static inline void vec_add_by_c(uint16_t *p, const uint16_t *c, const uint16_t *v, int n) { SOME_BLOCKS(n) for (; n--; c += 8) for (int i = 0; i < 8; i++, p++, v++) *p = vec_add1(*p, c[i], *v); }

// ---- one colour ----
static inline void vec_fill_c(uint16_t *p, int n, uint16_t c) { for (n *= 8; n--;) *p++ = c; }
// ---- one row of colours to four: to p, and each time step pixels on. All on multiples of 16 bytes ----
static inline void vec_spread_c(uint16_t *p, int step, const uint16_t *c, int n) { SOME_BLOCKS(n) for (n *= 8; n--; p++, c++) p[0] = p[step] = p[step * 2] = p[step * 3] = *c; }
// ---- those of 32 pixels that have their bit set in *bits: a copy, or one colour. Without a bit for the last 16 nothing touches these ----
static inline void vec_copy_some_c(uint16_t *p, const uint16_t *c, const uint32_t *bits) { for (int i = 0; i < 32; i++) if (*bits >> i & 1) p[i] = c[i]; }
static inline void vec_fill_some_c(uint16_t *p, uint16_t c, const uint32_t *bits) { for (int i = 0; i < 32; i++) if (*bits >> i & 1) p[i] = c; }
static inline void vec_mix_some_c(uint16_t *p, const uint16_t *c, uint32_t bits, const vec_mix_t *k) { uint16_t t[32]; const int n = bits >> 16 ? 32 : 16; for (int i = 0; i < n; i++) t[i] = p[i]; vec_mix_c(t, c, n / 8, k); for (int i = 0; i < n; i++) if (bits >> i & 1) p[i] = t[i]; }
static const uint16_t vec_bit[32] __attribute__((aligned(16))) = {1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768};
// ---- colours added in part of a row: x pixels after p, n of them; c as p ----
static inline void vec_add_part_c(uint16_t *p, const uint16_t *c, int x, int n, const vec_add_t *k) { for (int i = x; i < x + n; i++) p[i] = vec_add1(p[i], c[i], k->t[2]); }

// ---- sums of areas to one full channel over black ----
// c: what each pixel's area differs from the one before it (2048 is a whole pixel); left at zero. sum: the area before the first. Returns the last one.
typedef struct { uint16_t t[4]; int shift; } vec_cover_t;       // half a level, a whole pixel, the channel's levels, its bits
static inline vec_cover_t vec_cover_make(int channel) { return channel == 0 ? (vec_cover_t){{33, 2048, 31, 0xf800}, 0} : channel == 1 ? (vec_cover_t){{16, 2048, 63, 0x7e0}, 6} : (vec_cover_t){{33, 2048, 31, 0x1f}, 11}; }
static inline int vec_cover_c(uint16_t *p, int16_t *c, int n, int sum, const vec_cover_t *k) {
    SOME_BLOCKS(n) for (n *= 8; n--; p++, c++) { sum = (int16_t)(sum + *c); *c = 0; int a = (sum < 0 ? -sum : sum) + k->t[0]; if (a > k->t[1]) a = k->t[1]; *p |= (uint16_t)(a * k->t[2] >> k->shift & k->t[3]); }
    return sum;
}
// ---- the same sums to how much of each pixel, of 64 or fewer: t is half a level, a whole pixel and the most, by 2048 ----
static inline int vec_area_c(uint16_t *v, int16_t *c, int n, int sum, const uint16_t *t) { SOME_BLOCKS(n) for (n *= 8; n--; v++, c++) { sum = (int16_t)(sum + *c); *c = 0; int a = (sum < 0 ? -sum : sum) + t[0]; if (a > t[1]) a = t[1]; *v = (uint16_t)(a * t[2] >> 11); } return sum; }
// ---- the same sums to how far each pixel is turned to its opposite, of 256, on top of what is there ----
static inline uint16_t vec_turn1(uint32_t o, int sum) { uint32_t a = ((uint32_t)(sum < 0 ? -sum : sum) + 4) >> 3; if (a > 256) a = 256; return (uint16_t)(o + a - (o * a >> 7)); }
static inline int vec_turn_c(uint16_t *p, int16_t *c, int n, int sum) { SOME_BLOCKS(n) for (n *= 8; n--; p++, c++) { sum = (int16_t)(sum + *c); *c = 0; *p = vec_turn1(*p, sum); } return sum; }

#if defined(__riscv) && !defined(VEC_C)
// The running sum of eight takes three steps: to each number the one before it, then two before, then four. The sum so far goes in at the first one.
// It stays in q0 all the way. Stored and loaded again three instructions later, it came back old now and then, but only while the DMA copied beside it: lines in the picture.
#define SUM_IN "slli %[sum], %[sum], 16\n esp.zero.q q0\n esp.movi.32.q q0, %[sum], 3\n esp.zero.q q7\n"
#define SUM_OUT "esp.movi.32.a q0, %[sum], 3\n srai %[sum], %[sum], 16\n"
#define SUM_OF_8 "esp.vld.128.ip q1, %[c], 0\n esp.movx.w.sar.bytes %[s14]\n esp.vst.128.ip q7, %[c], 16\n esp.src.q q2, q0, q7\n esp.vadd.s16 q1, q1, q2\n esp.src.q q2, q7, q1\n esp.vadd.s16 q1, q1, q2\n" \
    "esp.movx.w.sar.bytes %[s12]\n esp.src.q q2, q7, q1\n esp.vadd.s16 q1, q1, q2\n esp.movx.w.sar.bytes %[s8]\n esp.src.q q2, q7, q1\n esp.vadd.s16 q0, q1, q2\n esp.vsub.s16 q2, q7, q0\n esp.vmax.s16 q1, q0, q2\n"
static inline int vec_turn(uint16_t *p, int16_t *c, int n, int sum) {
    static const uint16_t table[3] = {4, 2048, 16}; const uint16_t *v = table;
    __asm__ volatile("esp.movx.w.sar %0" : : "cr"(7));          // the area * 16 >> 7 is of 256
    __asm__ volatile(SUM_IN "esp.vldbc.16.ip q3, %[v], 2\n esp.vldbc.16.ip q4, %[v], 2\n esp.vldbc.16.ip q5, %[v], 0\n"
        "1: " SUM_OF_8 "esp.vadd.s16 q1, q1, q3\n esp.vld.128.ip q2, %[p], 0\n esp.vmin.s16 q1, q1, q4\n addi %[n], %[n], -1\n"
        "esp.vmul.u16 q1, q1, q5\n esp.vmul.u16 q6, q1, q2\n esp.vadd.s16 q1, q1, q2\n esp.vsub.s16 q1, q1, q6\n esp.vst.128.ip q1, %[p], 16\n bnez %[n], 1b\n" SUM_OUT
        : [p] "+cr"(p), [c] "+cr"(c), [v] "+cr"(v), [n] "+r"(n), [sum] "+cr"(sum) : [s14] "cr"(14), [s12] "cr"(12), [s8] "cr"(8) : "memory");
    return sum;
}
static inline int vec_cover(uint16_t *p, int16_t *c, int n, int sum, const vec_cover_t *k) {
    const uint16_t *v = k->t;
    __asm__ volatile("esp.movx.w.sar %0" : : "cr"(k->shift));
    __asm__ volatile(SUM_IN "esp.vldbc.16.ip q3, %[v], 2\n esp.vldbc.16.ip q4, %[v], 2\n esp.vldbc.16.ip q5, %[v], 2\n esp.vldbc.16.ip q6, %[v], 0\n"
        "1: " SUM_OF_8 "esp.vadd.s16 q1, q1, q3\n esp.vld.128.ip q2, %[p], 0\n esp.vmin.s16 q1, q1, q4\n addi %[n], %[n], -1\n"
        "esp.vmul.u16 q1, q1, q5\n esp.andq q1, q1, q6\n esp.orq q1, q1, q2\n esp.vst.128.ip q1, %[p], 16\n bnez %[n], 1b\n" SUM_OUT
        : [p] "+cr"(p), [c] "+cr"(c), [v] "+cr"(v), [n] "+r"(n), [sum] "+cr"(sum) : [s14] "cr"(14), [s12] "cr"(12), [s8] "cr"(8) : "memory");
    return sum;
}
static inline void vec_fill(uint16_t *p, int n, uint16_t c) {
    const uint16_t v = c, *t = &v; int four = n >> 2, one = n & 3;
    __asm__ volatile("esp.vldbc.16.ip q0, %[t], 0\n beqz %[four], 2f\n"
        "1: addi %[four], %[four], -1\n esp.vst.128.ip q0, %[p], 16\n esp.vst.128.ip q0, %[p], 16\n esp.vst.128.ip q0, %[p], 16\n esp.vst.128.ip q0, %[p], 16\n bnez %[four], 1b\n"
        "2: beqz %[one], 4f\n 3: addi %[one], %[one], -1\n esp.vst.128.ip q0, %[p], 16\n bnez %[one], 3b\n 4:\n"
        : [p] "+cr"(p), [t] "+cr"(t), [four] "+r"(four), [one] "+r"(one) : "m"(v) : "memory");
}
static inline void vec_spread(uint16_t *p, int step, const uint16_t *c, int n) {
    uint16_t *a = p, *b = p + step, *d = b + step, *e = d + step;
    __asm__ volatile("1: esp.vld.128.ip q0, %[c], 16\n addi %[n], %[n], -1\n esp.vst.128.ip q0, %[a], 16\n esp.vst.128.ip q0, %[b], 16\n esp.vst.128.ip q0, %[d], 16\n esp.vst.128.ip q0, %[e], 16\n bnez %[n], 1b\n"
        : [a] "+cr"(a), [b] "+cr"(b), [d] "+cr"(d), [e] "+cr"(e), [c] "+cr"(c), [n] "+r"(n) : : "memory");
}
#define SOME(BIT, COLOR) "esp.andq q3, q2, " BIT "\n esp.vld.128.ip q0, %[p], 0\n " COLOR "esp.vcmp.gt.u16 q3, q3, q7\n esp.xorq q1, q1, q0\n esp.andq q1, q1, q3\n esp.xorq q1, q1, q0\n esp.vst.128.ip q1, %[p], 16\n"
#define SOME_32(COLOR) "esp.vld.128.ip q5, %[t], 16\n esp.vld.128.ip q6, %[t], 0\n esp.zero.q q7\n esp.vldbc.16.ip q2, %[b], 2\n" SOME("q5", COLOR) SOME("q6", COLOR) "beqz %[more], 1f\n esp.vldbc.16.ip q2, %[b], 0\n" SOME("q5", COLOR) SOME("q6", COLOR) "1:\n"
static inline void vec_copy_some(uint16_t *p, const uint16_t *c, const uint32_t *bits) {
    const uint32_t more = *bits >> 16; const uint16_t *t = vec_bit; __asm__ volatile(SOME_32("esp.vld.128.ip q1, %[c], 16\n ") : [p] "+cr"(p), [c] "+cr"(c), [b] "+cr"(bits), [t] "+cr"(t) : [more] "r"(more) : "memory");
}
static inline void vec_fill_some(uint16_t *p, uint16_t c, const uint32_t *bits) {
    const uint16_t v = c, *k = &v, *t = vec_bit; const uint32_t more = *bits >> 16; __asm__ volatile(SOME_32("esp.vldbc.16.ip q1, %[k], 0\n ") : [p] "+cr"(p), [k] "+cr"(k), [b] "+cr"(bits), [t] "+cr"(t) : "m"(v), [more] "r"(more) : "memory");
}
#undef SOME
#undef SOME_32
static inline void vec_mix(uint16_t *p, const uint16_t *c, int n, const vec_mix_t *k) {      // c on a multiple of 16 bytes too
    const uint16_t *t = k->t; uint16_t *o = p; static const uint16_t masks[3] = {0xf800, 0x7e0, 0x1f}; const uint16_t *m = masks;
    __asm__ volatile("esp.movx.w.sar %[sar]\n"
        "1: esp.vld.128.ip q0, %[p], 16\n esp.vld.128.ip q1, %[c], 16\n"
        "esp.vldbc.16.ip q7, %[m], 2\n esp.vldbc.16.ip q5, %[t], 2\n esp.andq q3, q0, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.vmul.u16 q3, q3, q5\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q3, q3, q4\n esp.vadd.u16 q3, q3, q5\n esp.andq q2, q3, q7\n"
        "esp.vldbc.16.ip q7, %[m], 2\n esp.vldbc.16.ip q5, %[t], 2\n esp.andq q3, q0, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.vmul.u16 q3, q3, q5\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q3, q3, q4\n esp.vldbc.16.ip q6, %[t], 2\n esp.vadd.u16 q3, q3, q5\n esp.vmul.u16 q3, q3, q6\n esp.andq q3, q3, q7\n esp.orq q2, q2, q3\n"
        "esp.vldbc.16.ip q7, %[m], -4\n esp.vldbc.16.ip q5, %[t], 2\n esp.andq q3, q0, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.vmul.u16 q3, q3, q5\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q3, q3, q4\n esp.vldbc.16.ip q6, %[t], -20\n esp.vadd.u16 q3, q3, q5\n addi %[n], %[n], -1\n esp.vmul.u16 q3, q3, q6\n esp.orq q2, q2, q3\n esp.vst.128.ip q2, %[o], 16\n bnez %[n], 1b\n"
        : [p] "+cr"(p), [o] "+cr"(o), [c] "+cr"(c), [t] "+cr"(t), [n] "+r"(n), [m] "+cr"(m) : [sar] "cr"(6) : "memory");
}
static inline void vec_mix_some(uint16_t *p, const uint16_t *c, uint32_t bits, const vec_mix_t *k) {      // the same for 32 pixels, of which only those with their bit set change
    const uint16_t each[4] = {(uint16_t)bits, (uint16_t)bits, (uint16_t)(bits >> 16), (uint16_t)(bits >> 16)}, *b = each, *g = vec_bit; int n = bits >> 16 ? 4 : 2; const uint16_t *t = k->t; uint16_t *o = p; static const uint16_t masks[3] = {0xf800, 0x7e0, 0x1f}; const uint16_t *m = masks;
    __asm__ volatile("esp.movx.w.sar %0" : : "cr"(6)); __asm__ volatile(
        "1: esp.vld.128.ip q0, %[p], 16\n esp.vld.128.ip q1, %[c], 16\n"
        "esp.vldbc.16.ip q7, %[m], 2\n esp.vldbc.16.ip q5, %[t], 2\n esp.andq q3, q0, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.vmul.u16 q3, q3, q5\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q3, q3, q4\n esp.vadd.u16 q3, q3, q5\n esp.andq q2, q3, q7\n"
        "esp.vldbc.16.ip q7, %[m], 2\n esp.vldbc.16.ip q5, %[t], 2\n esp.andq q3, q0, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.vmul.u16 q3, q3, q5\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q3, q3, q4\n esp.vldbc.16.ip q6, %[t], 2\n esp.vadd.u16 q3, q3, q5\n esp.vmul.u16 q3, q3, q6\n esp.andq q3, q3, q7\n esp.orq q2, q2, q3\n"
        "esp.vldbc.16.ip q7, %[m], -4\n esp.vldbc.16.ip q5, %[t], 2\n esp.andq q3, q0, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.vmul.u16 q3, q3, q5\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q3, q3, q4\n esp.vldbc.16.ip q6, %[t], -20\n esp.vadd.u16 q3, q3, q5\n addi %[n], %[n], -1\n esp.vmul.u16 q3, q3, q6\n esp.orq q2, q2, q3\n esp.vldbc.16.ip q6, %[b], 2\n esp.vld.128.ip q5, %[g], 16\n esp.zero.q q7\n esp.andq q6, q6, q5\n esp.xorq q2, q2, q0\n esp.vcmp.gt.u16 q6, q6, q7\n esp.andq q2, q2, q6\n esp.xorq q2, q2, q0\n esp.vst.128.ip q2, %[o], 16\n bnez %[n], 1b\n"
        : [p] "+cr"(p), [o] "+cr"(o), [c] "+cr"(c), [t] "+cr"(t), [n] "+r"(n), [m] "+cr"(m), [b] "+cr"(b), [g] "+cr"(g) : : "memory");
}
static const uint16_t vec_by_table[8] = {0xf800, 1024, 0x7e0, 16, 0x1f, 4096, 32, 1};
static inline void vec_mix_by(uint16_t *p, const uint16_t *c, const uint16_t *v, int n) {
    static const uint16_t full = 64; const uint16_t *t = vec_by_table, *f = &full; uint32_t x = 6, y = 8;
    __asm__ volatile("esp.movx.w.sar %[x]\n esp.movx.w.sar.bytes %[y]\n"
        "1: esp.vld.128.ip q2, %[v], 16\n esp.src.q q3, q2, q2\n esp.orq q3, q3, q2\n esp.movi.32.a q3, %[x], 0\n esp.movi.32.a q3, %[y], 1\n or %[x], %[x], %[y]\n addi %[n], %[n], -1\n beqz %[x], 3f\n"        // nothing in this block?
        "esp.vld.128.ip q0, %[p], 0\n esp.vld.128.ip q1, %[c], 16\n esp.vldbc.16.ip q3, %[f], 0\n esp.vldbc.16.ip q7, %[t], 2\n esp.vsub.s16 q3, q3, q2\n"
        "esp.andq q5, q0, q7\n esp.andq q6, q1, q7\n esp.vmul.u16 q5, q5, q3\n esp.vmul.u16 q6, q6, q2\n esp.vldbc.16.ip q4, %[t], 2\n esp.vadd.u16 q5, q5, q6\n esp.vadd.u16 q4, q4, q5\n esp.andq q4, q4, q7\n esp.vldbc.16.ip q7, %[t], 2\n"
        "esp.andq q5, q0, q7\n esp.andq q6, q1, q7\n esp.vmul.u16 q5, q5, q3\n esp.vmul.u16 q6, q6, q2\n esp.vadd.u16 q5, q5, q6\n esp.vldbc.16.ip q6, %[t], 2\n esp.vadd.u16 q5, q5, q6\n esp.andq q5, q5, q7\n esp.vldbc.16.ip q7, %[t], 2\n esp.orq q4, q4, q5\n"
        "esp.andq q0, q0, q7\n esp.andq q1, q1, q7\n esp.vldbc.16.ip q7, %[t], 2\n esp.vmul.u16 q0, q0, q7\n esp.vmul.u16 q1, q1, q7\n esp.vldbc.16.ip q7, %[t], 2\n esp.vmul.u16 q0, q0, q3\n esp.vmul.u16 q1, q1, q2\n esp.vadd.u16 q0, q0, q7\n esp.vldbc.16.ip q7, %[t], -14\n esp.vadd.u16 q0, q0, q1\n esp.vmul.u16 q0, q0, q7\n"
        "esp.orq q4, q4, q0\n esp.vst.128.ip q4, %[p], 16\n bnez %[n], 1b\n j 4f\n 3: addi %[p], %[p], 16\n addi %[c], %[c], 16\n bnez %[n], 1b\n 4:\n"
        : [p] "+cr"(p), [c] "+cr"(c), [v] "+cr"(v), [t] "+cr"(t), [f] "+cr"(f), [n] "+r"(n), [x] "+cr"(x), [y] "+cr"(y) : : "memory");
}
static inline void vec_add_by(uint16_t *p, const uint16_t *c, const uint16_t *v, int n) {
    static const uint16_t ones = 0xffff; const uint16_t *t = vec_by_table, *f = &ones; uint32_t x = 6, y = 8;
    __asm__ volatile("esp.movx.w.sar %[x]\n esp.movx.w.sar.bytes %[y]\n"
        "1: esp.vld.128.ip q2, %[v], 16\n esp.src.q q3, q2, q2\n esp.orq q3, q3, q2\n esp.movi.32.a q3, %[x], 0\n esp.movi.32.a q3, %[y], 1\n or %[x], %[x], %[y]\n addi %[n], %[n], -1\n beqz %[x], 3f\n"        // nothing in this block?
        "esp.vld.128.ip q0, %[p], 0\n esp.vld.128.ip q1, %[c], 16\n esp.vldbc.16.ip q3, %[f], 0\n esp.vldbc.16.ip q7, %[t], 2\n esp.xorq q3, q3, q0\n"
        "esp.andq q5, q1, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q5, q5, q2\n esp.andq q4, q3, q7\n esp.vadd.u16 q5, q5, q6\n esp.andq q5, q5, q7\n esp.vldbc.16.ip q7, %[t], 2\n esp.vmin.u16 q4, q4, q5\n"
        "esp.andq q5, q1, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q5, q5, q2\n esp.vadd.u16 q0, q0, q4\n esp.andq q4, q3, q7\n esp.vadd.u16 q5, q5, q6\n esp.andq q5, q5, q7\n esp.vldbc.16.ip q7, %[t], 2\n esp.vmin.u16 q4, q4, q5\n"
        "esp.andq q5, q1, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q3, q3, q7\n esp.vmul.u16 q5, q5, q6\n esp.vadd.u16 q0, q0, q4\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q5, q5, q2\n esp.vldbc.16.ip q7, %[t], -14\n esp.vadd.u16 q5, q5, q6\n esp.vmul.u16 q5, q5, q7\n esp.vmin.u16 q3, q3, q5\n esp.vadd.u16 q0, q0, q3\n"
        "esp.vst.128.ip q0, %[p], 16\n bnez %[n], 1b\n j 4f\n 3: addi %[p], %[p], 16\n addi %[c], %[c], 16\n bnez %[n], 1b\n 4:\n"
        : [p] "+cr"(p), [c] "+cr"(c), [v] "+cr"(v), [t] "+cr"(t), [f] "+cr"(f), [n] "+r"(n), [x] "+cr"(x), [y] "+cr"(y) : : "memory");
}
static inline int vec_area(uint16_t *v, int16_t *c, int n, int sum, const uint16_t *t) {
    __asm__ volatile("esp.movx.w.sar %0" : : "cr"(11));
    __asm__ volatile(SUM_IN "esp.vldbc.16.ip q3, %[t], 2\n esp.vldbc.16.ip q4, %[t], 2\n esp.vldbc.16.ip q5, %[t], 0\n"
        "1: " SUM_OF_8 "esp.vadd.s16 q1, q1, q3\n addi %[n], %[n], -1\n esp.vmin.s16 q1, q1, q4\n esp.vmul.u16 q1, q1, q5\n esp.vst.128.ip q1, %[v], 16\n bnez %[n], 1b\n" SUM_OUT
        : [v] "+cr"(v), [c] "+cr"(c), [t] "+cr"(t), [n] "+r"(n), [sum] "+cr"(sum) : [s14] "cr"(14), [s12] "cr"(12), [s8] "cr"(8) : "memory");
    return sum;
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
static inline void vec_shade(uint16_t *p, int lead, int n, const vec_shade_t *k, const int16_t *dither) {
    static const uint16_t table[13] __attribute__((aligned(16))) = {0, 128, 256, 384, 512, 640, 768, 896, 0xf800, 0x7e0, 4096, 128, 2}; const int16_t *v = k->v; const uint16_t *t = table;
    int more = ((lead + n + 7) >> 3) - 2; const uint16_t *from = vec_from[lead], *until = vec_until[(lead + n) & 7], *also = more < 0 ? until : vec_from[0];
#define EIGHT "esp.vldbc.16.ip q3, %[t], 2\n esp.vldbc.16.ip q4, %[t], 2\n esp.vmul.u16 q3, q0, q3\n esp.vldbc.16.ip q5, %[t], -4\n esp.vmul.u16 q4, q1, q4\n esp.andq q3, q3, q6\n esp.vmul.u16 q5, q2, q5\n esp.andq q4, q4, q7\n esp.orq q3, q3, q5\n" \
        "esp.vldbc.16.ip q5, %[v], 2\n esp.orq q3, q3, q4\n esp.vadd.s16 q0, q0, q5\n esp.vldbc.16.ip q4, %[v], 2\n esp.vadd.s16 q1, q1, q4\n esp.vldbc.16.ip q5, %[v], -4\n esp.vadd.s16 q2, q2, q5\n"
#define KEEP "esp.vld.128.ip q5, %[p], 0\n esp.xorq q3, q3, q5\n esp.andq q3, q3, q4\n esp.xorq q3, q3, q5\n"
    __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vld.128.ip q7, %[t], 16\n esp.vldbc.16.ip q0, %[v], 2\n esp.vldbc.16.ip q1, %[v], 2\n esp.vldbc.16.ip q2, %[v], 2\n"
        "esp.vldbc.16.ip q3, %[v], 2\n esp.vldbc.16.ip q4, %[v], 2\n esp.vldbc.16.ip q5, %[v], -4\n esp.vmul.s16 q3, q3, q7\n esp.vmul.s16 q4, q4, q7\n esp.vmul.s16 q5, q5, q7\n"
        "esp.vadd.s16 q0, q0, q3\n esp.vadd.s16 q1, q1, q4\n esp.vadd.s16 q2, q2, q5\n esp.vld.128.ip q6, %[d], 16\n esp.vld.128.ip q7, %[d], 0\n esp.vadd.s16 q0, q0, q6\n esp.vadd.s16 q2, q2, q6\n esp.vadd.s16 q1, q1, q7\n"
        "esp.vldbc.16.ip q6, %[t], 2\n esp.vldbc.16.ip q7, %[t], 2\n"
        EIGHT "mv %[d], %[from]\n esp.vld.128.ip q4, %[d], 0\n mv %[d], %[also]\n esp.vld.128.ip q5, %[d], 0\n esp.andq q4, q4, q5\n" KEEP "esp.vst.128.ip q3, %[p], 16\n bltz %[n], 3f\n beqz %[n], 2f\n"
        "1: " EIGHT "addi %[n], %[n], -1\n esp.vst.128.ip q3, %[p], 16\n bnez %[n], 1b\n"
        "2: " EIGHT "mv %[d], %[until]\n esp.vld.128.ip q4, %[d], 0\n" KEEP "esp.vst.128.ip q3, %[p], 16\n 3:\n"
        : [p] "+cr"(p), [t] "+cr"(t), [v] "+cr"(v), [d] "+cr"(dither), [n] "+r"(more) : [sar] "cr"(10), [from] "r"(from), [also] "r"(also), [until] "r"(until) : "memory");
#undef EIGHT
#undef KEEP
}
static inline void vec_shade_one(uint16_t *p, int lead, int n, const vec_shade_t *k, const int16_t *dither, int j) {
    static const uint16_t tables[3][6] = {{128, 0x7e0, 2, 0x1f, 4096, 0xf800}, {4096, 0xf800, 2, 0x1f, 128, 0x7e0}, {4096, 0xf800, 128, 0x7e0, 2, 0x1f}}; const uint16_t *t = tables[j]; const int a = j == 0, b = j == 2 ? 1 : 2; const int16_t *d = &k->v[a];
    int more = ((lead + n + 7) >> 3) - 2; const uint16_t *from = vec_from[lead], *until = vec_until[(lead + n) & 7], *also = more < 0 ? until : vec_from[0];
#define EIGHT "esp.vmul.u16 q3, q0, q5\n esp.vadd.s16 q0, q0, q7\n esp.andq q3, q3, q6\n esp.orq q3, q3, q4\n"
#define KEEP "esp.vld.128.ip q2, %[p], 0\n esp.xorq q3, q3, q2\n esp.andq q3, q3, q1\n esp.xorq q3, q3, q2\n esp.vst.128.ip q3, %[p], 16\n"
    __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vldbc.16.ip q1, %[d], 0\n mv %[d], %[da]\n esp.vld.128.ip q3, %[d], 0\n esp.vadd.s16 q1, q1, q3\n esp.vldbc.16.ip q5, %[t], 2\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q1, q1, q5\n esp.andq q1, q1, q6\n"
        "mv %[d], %[vb]\n esp.vldbc.16.ip q2, %[d], 0\n mv %[d], %[db]\n esp.vld.128.ip q3, %[d], 0\n esp.vadd.s16 q2, q2, q3\n esp.vldbc.16.ip q5, %[t], 2\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q2, q2, q5\n esp.andq q2, q2, q6\n esp.orq q4, q1, q2\n"
        "mv %[d], %[vj]\n esp.vldbc.16.ip q0, %[d], 6\n esp.vldbc.16.ip q7, %[d], 0\n mv %[d], %[lanes]\n esp.vld.128.ip q1, %[d], 0\n esp.vmul.s16 q1, q1, q7\n mv %[d], %[dj]\n esp.vld.128.ip q3, %[d], 0\n esp.vadd.s16 q0, q0, q1\n esp.vadd.s16 q0, q0, q3\n esp.vldbc.16.ip q5, %[t], 2\n esp.vldbc.16.ip q6, %[t], 2\n"
        EIGHT "mv %[d], %[from]\n esp.vld.128.ip q1, %[d], 0\n mv %[d], %[also]\n esp.vld.128.ip q2, %[d], 0\n esp.andq q1, q1, q2\n" KEEP "bltz %[n], 3f\n beqz %[n], 2f\n"
        "1: " EIGHT "addi %[n], %[n], -1\n esp.vst.128.ip q3, %[p], 16\n bnez %[n], 1b\n"
        "2: " EIGHT "mv %[d], %[until]\n esp.vld.128.ip q1, %[d], 0\n" KEEP "3:\n"
        : [p] "+cr"(p), [t] "+cr"(t), [d] "+cr"(d), [n] "+r"(more) : [sar] "cr"(10), [da] "r"(dither + (a ? 8 : 0)), [vb] "r"(&k->v[b]), [db] "r"(dither + (b == 1 ? 8 : 0)), [vj] "r"(&k->v[j]), [lanes] "r"(vec_lanes), [dj] "r"(dither + (j == 1 ? 8 : 0)), [from] "r"(from), [also] "r"(also), [until] "r"(until) : "memory");
#undef EIGHT
#undef KEEP
}
static inline void vec_copy(uint16_t *p, const uint16_t *c, int n) {
    int four = n >> 2, one = n & 3;
    __asm__ volatile("beqz %[four], 2f\n"
        "1: addi %[four], %[four], -1\n esp.vld.128.ip q0, %[c], 16\n esp.vld.128.ip q1, %[c], 16\n esp.vld.128.ip q2, %[c], 16\n esp.vld.128.ip q3, %[c], 16\n esp.vst.128.ip q0, %[p], 16\n esp.vst.128.ip q1, %[p], 16\n esp.vst.128.ip q2, %[p], 16\n esp.vst.128.ip q3, %[p], 16\n bnez %[four], 1b\n"
        "2: beqz %[one], 4f\n 3: addi %[one], %[one], -1\n esp.vld.128.ip q0, %[c], 16\n esp.vst.128.ip q0, %[p], 16\n bnez %[one], 3b\n 4:\n"
        : [p] "+cr"(p), [c] "+cr"(c), [four] "+r"(four), [one] "+r"(one) : : "memory");
}
// Eight pixels: q0 what is there, q1 the colours to add; q0 is the sum. TURN: something to do in between
#define ADD_8(TURN) "esp.vldbc.16.ip q6, %[t], 2\n esp.vldbc.16.ip q7, %[t], 2\n esp.xorq q2, q0, q6\n" \
    "esp.andq q4, q1, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q5, q2, q7\n esp.vadd.u16 q4, q4, q6\n esp.andq q4, q4, q7\n esp.vldbc.16.ip q7, %[t], 2\n esp.vmin.u16 q3, q4, q5\n" \
    "esp.andq q4, q1, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q5, q2, q7\n esp.vadd.u16 q4, q4, q6\n esp.andq q4, q4, q7\n esp.vldbc.16.ip q7, %[t], 2\n esp.vmin.u16 q4, q4, q5\n esp.orq q3, q3, q4\n" \
    "esp.andq q4, q1, q7\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q5, q2, q7\n esp.vadd.u16 q4, q4, q6\n esp.vldbc.16.ip q6, %[t], -20\n esp.vmul.u16 q4, q4, q6\n " TURN "esp.vmin.u16 q4, q4, q5\n esp.orq q3, q3, q4\n" \
    "esp.vadd.u16 q0, q0, q3\n"
static inline void vec_add(uint16_t *p, const uint16_t *c, int n, const vec_add_t *k) {
    const uint16_t *t = k->t; uint16_t *o = p;
    __asm__ volatile("esp.movx.w.sar %[sar]\n"
        "1: esp.vld.128.ip q0, %[p], 16\n esp.vld.128.ip q1, %[c], 16\n " ADD_8("addi %[n], %[n], -1\n ") "esp.vst.128.ip q0, %[o], 16\n bnez %[n], 1b\n"
        : [p] "+cr"(p), [o] "+cr"(o), [c] "+cr"(c), [t] "+cr"(t), [n] "+r"(n) : [sar] "cr"(6) : "memory");
}
static inline void vec_add_part(uint16_t *p, const uint16_t *c, int x, int n, const vec_add_t *k) {
    // the blocks at both ends: their colours are black outside of the part, and stay in a register (stored and loaded again they came back old now and then, see SUM_IN)
    p += x & ~7; c += x & ~7; x &= 7; int blocks = (x + n + 7) >> 3; const uint16_t *from = vec_from[x], *until = vec_until[(x + n) & 7];
#define ENDS(M1, M2) { const uint16_t *a = c, *m = M1, *l = M2, *t = k->t; __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vld.128.ip q0, %[p], 0\n esp.vld.128.ip q1, %[a], 0\n esp.vld.128.ip q2, %[m], 0\n esp.vld.128.ip q3, %[l], 0\n esp.andq q1, q1, q2\n esp.andq q1, q1, q3\n " ADD_8("") "esp.vst.128.ip q0, %[p], 0\n" : [t] "+cr"(t) : [p] "cr"(p), [a] "cr"(a), [m] "cr"(m), [l] "cr"(l), [sar] "cr"(6) : "memory"); }
    if (blocks == 1) { ENDS(from, until) return; }
    if (x) { ENDS(from, from) p += 8; c += 8; blocks--; }
    const bool tail = (x + n) & 7; blocks -= tail; if (blocks) { vec_add(p, c, blocks, k); p += blocks * 8; c += blocks * 8; }
    if (tail) ENDS(until, until)
#undef ENDS
}
#undef ADD_8
// Eight pixels: q0 what is there, q1 the colours; q3 is the product
#define MUL_8(TURN) "esp.vldbc.16.ip q7, %[t], 2\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.andq q3, q0, q7\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q3, q3, q4\n esp.vadd.u16 q3, q3, q6\n esp.andq q3, q3, q7\n" \
    "esp.vldbc.16.ip q7, %[t], 2\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.andq q5, q0, q7\n esp.vmul.u16 q4, q4, q6\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q5, q5, q4\n esp.vadd.u16 q5, q5, q6\n esp.andq q5, q5, q7\n esp.orq q3, q3, q5\n" \
    "esp.vldbc.16.ip q7, %[t], 2\n esp.vldbc.16.ip q6, %[t], 2\n esp.andq q4, q1, q7\n esp.andq q5, q0, q7\n esp.vmul.u16 q4, q4, q6\n esp.vmul.u16 q5, q5, q6\n esp.vldbc.16.ip q6, %[t], 2\n esp.vmul.u16 q5, q5, q4\n esp.vadd.u16 q5, q5, q6\n esp.vldbc.16.ip q6, %[t], -18\n " TURN "esp.vmul.u16 q5, q5, q6\n" \
    "esp.orq q3, q3, q5\n"
static const uint16_t vec_mul_table[10] = {0xf800, 66, 1024, 0x7e0, 2080, 16, 0x1f, 65535, 8, 132};
static inline void vec_mul(uint16_t *p, const uint16_t *c, int n) {
    const uint16_t *t = vec_mul_table; uint16_t *o = p;
    __asm__ volatile("esp.movx.w.sar %[sar]\n"
        "1: esp.vld.128.ip q0, %[p], 16\n esp.vld.128.ip q1, %[c], 16\n " MUL_8("addi %[n], %[n], -1\n ") "esp.vst.128.ip q3, %[o], 16\n bnez %[n], 1b\n"
        : [p] "+cr"(p), [o] "+cr"(o), [c] "+cr"(c), [t] "+cr"(t), [n] "+r"(n) : [sar] "cr"(11) : "memory");
}
static inline void vec_mul_part(uint16_t *p, const uint16_t *c, int x, int n) {      // the blocks at both ends stay as they were outside of the part; nothing of them is stored in between
    p += x & ~7; c += x & ~7; x &= 7; int blocks = (x + n + 7) >> 3; const uint16_t *from = vec_from[x], *until = vec_until[(x + n) & 7];
#define ENDS(M1, M2) { const uint16_t *m = M1, *l = M2, *t = vec_mul_table; __asm__ volatile("esp.movx.w.sar %[sar]\n esp.vld.128.ip q0, %[p], 0\n esp.vld.128.ip q1, %[c], 0\n " MUL_8("") "esp.vld.128.ip q1, %[m], 0\n esp.vld.128.ip q2, %[l], 0\n esp.xorq q3, q3, q0\n esp.andq q3, q3, q1\n esp.andq q3, q3, q2\n esp.xorq q3, q3, q0\n esp.vst.128.ip q3, %[p], 0\n" : [t] "+cr"(t) : [p] "cr"(p), [c] "cr"(c), [m] "cr"(m), [l] "cr"(l), [sar] "cr"(11) : "memory"); }
    if (blocks == 1) { ENDS(from, until) return; }
    if (x) { ENDS(from, from) p += 8; c += 8; blocks--; }
    const bool tail = (x + n) & 7; blocks -= tail; if (blocks) { vec_mul(p, c, blocks); p += blocks * 8; c += blocks * 8; }
    if (tail) ENDS(until, until)
#undef ENDS
}
#undef MUL_8
static inline void vec_flip(uint16_t *p, uint16_t *c, int n) {
    static const uint16_t table[10] = {256, 0xffff, 0xf800, 1024, 0x7e0, 16, 0x1f, 8192, 16, 8}; const uint16_t *t = table; uint16_t *o = p;
    __asm__ volatile("esp.movx.w.sar %[sar]\n"
        "1: esp.vld.128.ip q1, %[c], 0\n esp.vldbc.16.ip q2, %[t], 2\n esp.vsub.s16 q2, q2, q1\n esp.vld.128.ip q0, %[p], 16\n"         // c, 256 - c
        "esp.vldbc.16.ip q6, %[t], 2\n esp.xorq q6, q6, q0\n esp.vldbc.16.ip q7, %[t], 2\n"
        "esp.andq q4, q0, q7\n esp.andq q5, q6, q7\n esp.vmul.u16 q4, q4, q2\n esp.vmul.u16 q5, q5, q1\n esp.vadd.u16 q4, q4, q5\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q4, q4, q5\n esp.andq q3, q4, q7\n esp.vldbc.16.ip q7, %[t], 2\n"
        "esp.andq q4, q0, q7\n esp.andq q5, q6, q7\n esp.vmul.u16 q4, q4, q2\n esp.vmul.u16 q5, q5, q1\n esp.vadd.u16 q4, q4, q5\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q4, q4, q5\n esp.andq q4, q4, q7\n esp.vldbc.16.ip q7, %[t], 2\n esp.orq q3, q3, q4\n"
        "esp.andq q4, q0, q7\n esp.andq q5, q6, q7\n esp.vldbc.16.ip q7, %[t], 2\n esp.vmul.u16 q4, q4, q7\n esp.vmul.u16 q5, q5, q7\n esp.vmul.u16 q4, q4, q2\n esp.vmul.u16 q5, q5, q1\n esp.vadd.u16 q4, q4, q5\n esp.vldbc.16.ip q5, %[t], 2\n esp.vadd.u16 q4, q4, q5\n esp.vldbc.16.ip q7, %[t], -18\n esp.vmul.u16 q4, q4, q7\n"
        "esp.zero.q q5\n esp.orq q3, q3, q4\n esp.vst.128.ip q5, %[c], 16\n addi %[n], %[n], -1\n esp.vst.128.ip q3, %[o], 16\n bnez %[n], 1b\n"
        : [p] "+cr"(p), [o] "+cr"(o), [c] "+cr"(c), [t] "+cr"(t), [n] "+r"(n) : [sar] "cr"(8) : "memory");
}
#else
#define vec_cover vec_cover_c
#define vec_turn vec_turn_c
#define vec_fill vec_fill_c
#define vec_spread vec_spread_c
#define vec_copy_some vec_copy_some_c
#define vec_fill_some vec_fill_some_c
#define vec_mix_some vec_mix_some_c
#define vec_add_part vec_add_part_c
#define vec_blend vec_blend_c
#define vec_shade vec_shade_c
#define vec_shade_one vec_shade_one_c
#define vec_copy vec_copy_c
#define vec_mix vec_mix_c
#define vec_add vec_add_c
#define vec_mul vec_mul_c
#define vec_mul_part vec_mul_part_c
#define vec_flip vec_flip_c
#define vec_mix_by vec_mix_by_c
#define vec_add_by vec_add_by_c
#define vec_area vec_area_c
#endif

// How many of the random pixels differ between the vector instructions and C: 0 is right.
static inline uint32_t vec_rnd(uint32_t *s) { *s = *s * 1664525 + 1013904223; return *s >> 8; }
// Amounts for the functions that pass over empty blocks: of each eight none, a single one as at an edge, or all.
static inline uint32_t vec_amounts(uint16_t *c, uint32_t s) { for (int j = 0; j < 64; j += 8) { const uint32_t how = vec_rnd(&s); for (uint32_t i = 0; i < 8; i++) c[j + (int)i] = (uint16_t)((how & 3) > 1 ? vec_rnd(&s) % 65 : (how & 3) == 1 && i == (how >> 2 & 7) ? 1 + (how >> 5) % 64 : 0); } return s; }
// The badge's test (draw.c) calls this with 8 rounds and another s each time: what a round tries comes from the random numbers, and from i only what goes round within 8.
enum { VEC_BLEND, VEC_MIX, VEC_ADD, VEC_ADD_PART, VEC_FILL, VEC_MUL, VEC_MUL_PART, VEC_FLIP, VEC_COVER, VEC_TURN, VEC_SHADE, VEC_MIX_BY, VEC_ADD_BY, VEC_AREA, VEC_ADD_TWO, VEC_SHADE_ONE, VEC_COPY, VEC_COPY_SOME, VEC_FILL_SOME, VEC_MIX_SOME, VEC_SPREAD, VEC_WAYS };
static inline void vec_test_each(uint16_t *a, uint16_t *b, uint32_t s, int rounds, uint32_t *by) {      // a, b: places for 64 pixels, on multiples of 16 bytes. by: for each function how often it was wrong
#define RND vec_rnd(&s)
#define SAME(a, b, k) { bool bad = false; for (int j = 0; j < 64; j++) if (a[j] != b[j]) { bad = true; a[j] = b[j]; } by[k] += bad; }
    for (int i = 0; i < rounds; i++) {
        for (int j = 0; j < 64; j++) a[j] = b[j] = (uint16_t)RND;
        const vec_blend_t k = vec_blend_make(RND & 0xffff, RND % 65); vec_blend(a, 1 + (i & 7), &k); vec_blend_c(b, 1 + (i & 7), &k);  SAME(a, b, VEC_BLEND)
        uint16_t c[64] __attribute__((aligned(16))), e[64] __attribute__((aligned(16))); const int n = 1 + (i & 7);
        for (int j = 0; j < 64; j++) c[j] = (uint16_t)RND;
        const vec_mix_t x = vec_mix_make(RND % 65); vec_mix(a, c, n, &x); vec_mix_c(b, c, n, &x); SAME(a, b, VEC_MIX)
        const vec_add_t y = vec_add_make(RND % 65); vec_add(a, c, n, &y); vec_add_c(b, c, n, &y); SAME(a, b, VEC_ADD)
        { const int x0 = (int)(RND % 63), n0 = 1 + (int)(RND % (uint32_t)(64 - x0)); vec_add_part(a, c, x0, n0, &y); vec_add_part_c(b, c, x0, n0, &y); SAME(a, b, VEC_ADD_PART)
          // two runs in one row, where the second begins in the block that the first one ends in
          const vec_add_t y2 = vec_add_make(RND % 65); const int x1 = 1 + (int)(RND % 61), n1 = 1 + (int)(RND % (uint32_t)(63 - x1)); vec_add_part(a, c, 0, x1, &y); vec_add_part(a, c, x1, n1, &y2); vec_add_part_c(b, c, 0, x1, &y); vec_add_part_c(b, c, x1, n1, &y2); SAME(a, b, VEC_ADD_TWO) }
        { const uint16_t o = (uint16_t)RND; vec_fill(a, n, o); vec_fill_c(b, n, o); } SAME(a, b, VEC_FILL)
        for (int j = 0; j < 64; j++) a[j] = b[j] = (uint16_t)RND;
        vec_mul(a, c, n); vec_mul_c(b, c, n); SAME(a, b, VEC_MUL)
        for (int j = 0; j < 64; j++) a[j] = b[j] = (uint16_t)RND;
        { const int x0 = (int)(RND % 63), n0 = 1 + (int)(RND % (uint32_t)(64 - x0)); vec_mul_part(a, c, x0, n0); vec_mul_part_c(b, c, x0, n0); SAME(a, b, VEC_MUL_PART) }
        for (int j = 0; j < 64; j++) c[j] = e[j] = (uint16_t)(RND % 257);
        vec_flip(a, c, n); vec_flip_c(b, e, n); SAME(a, b, VEC_FLIP) SAME(c, e, VEC_FLIP)
        for (int j = 0; j < 64; j++) c[j] = e[j] = (uint16_t)((int)(RND % 4097) - 2048);
        for (int j = 0, z = 0; j < 64; j++) { z = (int16_t)(z + (int16_t)c[j]); if (z > 14000 || z < -14000) { z = (int16_t)(z - (int16_t)c[j]); c[j] = e[j] = 0; } }      // the sum of any part stays inside 16 bits: on the chip it would stop at the ends
        static const vec_cover_t of_64[2] = {{{16, 2048, 1, 127}, 5}, {{16, 2048, 64, 127}, 11}}; const vec_cover_t q = i % 5 < 3 ? vec_cover_make(i % 5) : of_64[i % 5 - 3]; int from = (int)(RND % 7001) - 3500;
        by[VEC_COVER] += vec_cover(a, (int16_t *)c, n, from, &q) != vec_cover_c(b, (int16_t *)e, n, from, &q); SAME(a, b, VEC_COVER) SAME(c, e, VEC_COVER)
        for (int j = 0; j < 64; j++) { a[j] = b[j] = (uint16_t)(RND % 257); c[j] = e[j] = (uint16_t)((j & 1 ? -1 : 1) * (int)(RND % 2100)); }
        from = (int)(RND % 7001) - 3500; by[VEC_TURN] += vec_turn(a, (int16_t *)c, n, from) != vec_turn_c(b, (int16_t *)e, n, from); SAME(a, b, VEC_TURN) SAME(c, e, VEC_TURN) for (int j = 0; j < 64; j++) a[j] = b[j] = (uint16_t)RND;
        vec_shade_t h; int16_t d[16] __attribute__((aligned(16))); for (int j = 0; j < 8; j++) { const int o = RND & 15; d[j] = (int16_t)(o * 30); d[j + 8] = (int16_t)(o * 15); }
        const int lead = (int)(RND & 7), all = 1 + (int)(RND % (uint32_t)(64 - lead));
        for (int j = 0; j < 3; j++) { const int top = j == 1 ? 16128 : 15872, z = all < 9 ? 9 : all, u = (int)(RND % (uint32_t)top), w = (int)(RND % (uint32_t)top), f = (w - u) * 8 / z; h.v[j] = (int16_t)(u - f * lead / 8); h.step[j] = (int16_t)f; }
        vec_shade(a, lead, all, &h, d); vec_shade_c(b, lead, all, &h, d); SAME(a, b, VEC_SHADE)
        { const int one = i % 3; for (int j = 0; j < 3; j++) if (j != one) { h.step[j] = 0; h.v[j] = (int16_t)(RND % 15872); } vec_shade_one(a, lead, all, &h, d, one); vec_shade_one_c(b, lead, all, &h, d, one); SAME(a, b, VEC_SHADE_ONE) }
        uint16_t u[64] __attribute__((aligned(16))), g[64] __attribute__((aligned(16))), h1[64] __attribute__((aligned(16)));
        for (int j = 0; j < 64; j++) u[j] = (uint16_t)RND;
        vec_copy(a, u, n); vec_copy_c(b, u, n); SAME(a, b, VEC_COPY) for (int j = 0; j < 64; j++) a[j] = b[j] = (uint16_t)RND;
        s = vec_amounts(c, s); for (int j = 0; j < 64; j++) e[j] = c[j];
        vec_mix_by(a, u, c, n); vec_mix_by_c(b, u, e, n); SAME(a, b, VEC_MIX_BY)
        s = vec_amounts(c, s); for (int j = 0; j < 64; j++) e[j] = c[j];
        vec_add_by(a, u, c, n); vec_add_by_c(b, u, e, n); SAME(a, b, VEC_ADD_BY)
        { const uint16_t area[3] = {16, 2048, (uint16_t)(RND & 1 ? 64 : RND % 65)}; for (int j = 0; j < 64; j++) { c[j] = e[j] = (uint16_t)((j & 1 ? -1 : 1) * (int)(RND % 2100)); g[j] = h1[j] = (uint16_t)RND; }       // one right after the other, as in the picture
          const int o = i & 1 ? 0 : (int)(RND % 7001) - 3500; by[VEC_AREA] += vec_area(g, (int16_t *)c, n, o, area) != vec_area_c(h1, (int16_t *)e, n, o, area); vec_mix_by(a, u, g, n); vec_mix_by_c(b, u, h1, n); SAME(a, b, VEC_AREA) for (int j = n * 8; j < 64; j++) h1[j] = g[j]; SAME(g, h1, VEC_AREA) SAME(c, e, VEC_AREA) }
        { uint32_t bits = RND; if (i & 4) bits ^= RND << 16; else bits &= 0xffff; const int at = i & 3; for (int j = 0; j < 64; j++) a[j] = b[j] = (uint16_t)RND;
          vec_copy_some(a + 32 - at * 8, u + 8, &bits); vec_copy_some_c(b + 32 - at * 8, u + 8, &bits); SAME(a, b, VEC_COPY_SOME)
          const uint16_t o = (uint16_t)RND; vec_fill_some(a + at * 8, o, &bits); vec_fill_some_c(b + at * 8, o, &bits); SAME(a, b, VEC_FILL_SOME)
          vec_mix_some(a + at * 8, u, bits, &x); vec_mix_some_c(b + at * 8, u, bits, &x); SAME(a, b, VEC_MIX_SOME) }
        vec_spread(a, 16, u, 1 + (i & 1)); vec_spread_c(b, 16, u, 1 + (i & 1)); SAME(a, b, VEC_SPREAD)
#undef SAME
    }
}
static inline int vec_test(uint16_t *a, uint16_t *b) { uint32_t by[VEC_WAYS] = {0}; int bad = 0; vec_test_each(a, b, 1, 1000, by); for (int i = 0; i < VEC_WAYS; i++) bad += (int)by[i]; return bad; }
