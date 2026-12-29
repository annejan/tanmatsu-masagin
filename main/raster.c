// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// See raster.h.
//
// A panel row is a column of the picture: row r = x, and along the row c = VIEW_W + BORDER - y, both counted in the
// 450 pixels between the two black borders. An outline is a closed loop. Each of its edges adds, in each row that it
// crosses, the signed area to its right; the running sum along the row is then how much of each pixel the shape
// covers. Only cells that an edge touched are looked at, everything between two of them is one flat run.
#include "raster.h"
#include "vec.h"
#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#include "esp_heap_caps.h"
#define ALLOC(n) heap_caps_aligned_calloc(64, 1, n, MALLOC_CAP_SPIRAM)
#define FASTMEM IRAM_ATTR
#else
#define ALLOC(n) calloc(1, n)
#define FASTMEM
#endif
#define SELDOM __attribute__((noinline))          // stays in flash: less than 3 % of the instructions, and the chip's memory is short

#define FULL 2048                       // the area sum of a pixel that is covered whole. The show lays up to 9 layers of one shape over each other; 16 bits hold 15
#define NEAR .125f                      // what is nearer than this is not drawn, as in the original
enum { BLOCK = 32768, WORDS = (VIEW_W + 2 + 31) / 32, PIECES = 31, MAX_CMDS = 1024, MASK_W = (VIEW_W + 3) & ~3, LIST = 6464,
    LEAD = 7, ACROSS = (LEAD + VIEW_W + 2 + 7) & ~7,     // the sums of a row begin LEAD cells early: then they lie on 16 bytes where the pixels do
    DENSE = 48,                                         // so many pieces of a shape in a strip: no marks, all columns by eight
    HULL = 24 };                                        // so many corners of a patch at the most


typedef struct { uint16_t c0, c1, r0, r1; } piece_t;     // columns in 1/128, rows in 1/256 from the top of the strip; r0 > r1 is an edge that goes up. r0 == r1 starts a command: c0 is its number, c1 how many pieces it has here
typedef struct chunk { struct chunk *next; uint32_t count; piece_t p[PIECES]; } chunk_t;
typedef struct { float until, n, k; } side_t;            // one side of an area: its column is n + k * row, for the rows before until
typedef struct { float base[4], dr[4], dc[4], top, bottom; int32_t step[3]; int16_t from, to; uint8_t left, one, first, last; bool easy, alike; side_t side[]; } area_t;      // a convex area of one plane of colour. Red, blue in 1/2048 of 31, green in 1/65536 of 63, alpha in 1/256 of 64: base + dr * row + dc * column. from, to: the rows whose middle it has; the sides on the left, then the others, each from the top down. first, last: the words of a strip's bits (more_t) that it may touch. one: the only channel that changes along a row, or 3; alike: the rows of a strip are the same but for the dither, to 1/512 of a level
typedef struct tref { struct tref *next; const area_t *t; } tref_t;
typedef struct { float x[3], y[3], one[3]; uint32_t corner, corners; } patch_t;      // triangles of a shape beside each other with one plane of colour, as one convex outline: red, green, blue, 0 to 255, are one at the first corner, and x and y are what they change by
typedef struct speck { struct speck *next; uint16_t col, color; uint8_t cols, row, rows, veil; } speck_t;       // a shaded area under two pixels in size with no pixel's middle in it: where it is in the strip, and its colour

enum { K_FLAT, K_TABLE, K_SHADED };
typedef struct {
    uint8_t kind, alpha;                // alpha 0 to 64
    bool clear, mask_write, mask_read, nothing, veiled, logic, large;       // logic: the blend is (what is there & keep) ^ color, where each channel of the colour is none or full
    uint16_t color, keep;
    uint8_t strip, strips; tref_t **tris; speck_t **specks;    // the triangles for each strip that the shape may touch, from strip on
    uint16_t *table;                    // red 32, green 64, blue 32: what the pixel below becomes
    int8_t mode;                        // 0 alpha, 1 add, 2 subtract, 3 colour minus what is there, 4 multiply
} cmd_t;

typedef struct { raster_t *q; uint8_t *mem, *end; chunk_t *first[STRIPS], *last[STRIPS]; int from, to; raster_stats_t st; } part_t;

struct raster {
    uint8_t *pool; uint32_t size; atomic_uint used;     // the parts take blocks of it
    const show_t *show; const uint32_t *loop; const show_point_t *point; const uint16_t *tri; const show_vertex_t *vertex; const show_mesh_t *mesh; patch_t *patch; show_point_t *hull; uint32_t *patch_of;      // patches of mesh i: from patch_of[i] to patch_of[i + 1]
    const show_draw_t *draw; int draws; uint16_t bg; part_t part[RASTER_PARTS]; cmd_t cmd[MAX_CMDS];
};
// a strip where shaded shapes have others on top: first the bits of all shapes in a list, then what shows of each, then the pixels. shown: the rows where something of the shape in hand shows, for each word
typedef struct { uint32_t cover[STRIP_ROWS][WORDS], list[LIST]; uint16_t shown[WORDS], tint[3], part[3][512]; } more_t;       // part: one full channel by coverage, for the colour in tint
struct raster_work {
    more_t *more;
    _Alignas(16) int16_t acc[STRIP_ROWS][ACROSS]; uint32_t mark[STRIP_ROWS][WORDS]; uint32_t rows; int left, right, cross; bool dense;     // the rows and the columns (in 1/128) that the shape in hand touched; cross: the height of all its edges together, in 1/256
    _Alignas(4) uint8_t mask[STRIP_ROWS][MASK_W]; bool masked; uint32_t flips, touched; int flip_left, flip_right;      // the rows and the blocks of eight pixels where pixels are to be turned at the next flush
    int strip;
    _Alignas(16) uint16_t shade[STRIP_ROWS][PANEL_W]; uint8_t veil[STRIP_ROWS][VIEW_W];      // colours of a shaded shape, and its alpha where that changes
    uint32_t have[STRIP_ROWS][WORDS], had;                                   // which of them are there, and in which rows there are some
    uint16_t filled; const uint16_t *part;                // the channels that something was painted in; the table in hand
    const uint32_t (*under)[WORDS];                     // what hides parts of the shape in hand, or NULL
    int used, amounts; bool full;                       // of the list: words from its begin, bytes from its end
    _Alignas(16) uint16_t part_of[(LEAD + VIEW_W + 7) & ~7];      // how much of each pixel of a row, of 64
};

static inline uint16_t rgb565(const float *c) { return (int)(c[0] * 31 + .5f) << 11 | (int)(c[1] * 63 + .5f) << 5 | (int)(c[2] * 31 + .5f); }

// ------------------------------------------------------------------ geometry

static void *take(part_t *p, uint32_t n) {
    n = (n + 7) & ~7u; if (p->mem + n > p->end || !p->mem) { uint32_t at = atomic_fetch_add(&p->q->used, BLOCK); if (at + BLOCK > p->q->size) { p->mem = p->end = NULL; p->st.dropped++; return NULL; } p->mem = p->q->pool + at; p->end = p->mem + BLOCK; }
    void *m = p->mem; p->mem += n; return m;
}

static inline piece_t *room(part_t *p, int strip) {
    chunk_t *k = p->last[strip];
    if (!k || k->count == PIECES) { chunk_t *n = take(p, sizeof *n); if (!n) return NULL; n->next = NULL; n->count = 0; if (k) k->next = n; else p->first[strip] = n; p->last[strip] = k = n; }
    return &k->p[k->count++];
}
typedef struct { part_t *p; int cmd; int16_t last[STRIPS]; piece_t *head[STRIPS]; } sink_t;

static inline FASTMEM void put(sink_t *s, int strip, float c0, int r0, float c1, int r1, bool up) {
    if (s->last[strip] != s->cmd) { piece_t *h = room(s->p, strip); if (!h) return; *h = (piece_t){s->cmd, 0, 0, 0}; s->last[strip] = s->cmd; s->head[strip] = h; }
    piece_t *q = room(s->p, strip); if (!q) return;
    s->head[strip]->c1++;
    uint16_t a = c0 * 128 + .5f, b = c1 * 128 + .5f; s->p->st.pieces++;
    if (up) { q->c0 = b; q->r0 = r1; q->c1 = a; q->r1 = r0; } else { q->c0 = a; q->r0 = r0; q->c1 = b; q->r1 = r1; }
}
// rows in 1/256; between 0 and the bottom, columns between 0 and VIEW_W, r0 < r1
static FASTMEM void cut(sink_t *s, float c0, int r0, float c1, int r1, bool up) {
    enum { H = STRIP_ROWS * 256 };
    int a = r0 / H, b = (r1 - 1) / H; if (a == b) { put(s, a, c0, r0 - a * H, c1, r1 - a * H, up); return; }
    float k = (c1 - c0) / (r1 - r0), c = c0; int from = r0 - a * H;
    for (; a < b; a++) { float n = c0 + k * ((a + 1) * H - r0); if (n < 0) n = 0; if (n > VIEW_W) n = VIEW_W; put(s, a, c, from, n, H, up); c = n; from = 0; }
    put(s, b, c, 0, c1, r1 - b * H, up);
}
// Not inline: a copy of it at each place of the three outlines took 14 KB more of the memory in the chip and was not faster.
static FASTMEM __attribute__((noinline)) void edge(sink_t *s, float c0, float r0, float c1, float r1) {
    if (r0 == r1) return;
    bool up = r0 > r1; if (up) { float t = r0; r0 = r1; r1 = t; t = c0; c0 = c1; c1 = t; }
    if (r1 <= 0 || r0 >= PANEL_H * 256 || (c0 >= VIEW_W && c1 >= VIEW_W)) return;
    s->p->st.edges++;
    float k = (c1 - c0) / (r1 - r0);
    if (r0 < 0) { c0 -= k * r0; r0 = 0; }
    if (r1 > PANEL_H * 256) { c1 = c0 + k * (PANEL_H * 256 - r0); r1 = PANEL_H * 256; }
    int a = r0, b = r1;
    if (c0 >= 0 && c1 >= 0 && c0 <= VIEW_W && c1 <= VIEW_W) { cut(s, c0, a, c1, b, up); return; }
    if (c0 <= 0 && c1 <= 0) { cut(s, 0, a, 0, b, up); return; }
    if (c0 >= VIEW_W && c1 >= VIEW_W) return;
    // where it crosses the left side the part outside goes down along the side; right of the picture nothing is needed
    float inv = 1 / k, x0 = r0 + (0 - c0) * inv, x1 = r0 + (VIEW_W - c0) * inv; int m0 = x0 < a ? a : x0 > b ? b : (int)x0, m1 = x1 < a ? a : x1 > b ? b : (int)x1;
    float e0 = c0 < 0 ? 0 : c0 > VIEW_W ? VIEW_W : c0, e1 = c1 < 0 ? 0 : c1 > VIEW_W ? VIEW_W : c1;
    if (k > 0) { if (c0 < 0 && m0 > a) cut(s, 0, a, 0, m0, up); if (c0 >= 0) m0 = a; if (c1 <= VIEW_W) m1 = b; if (m1 > m0) cut(s, e0, m0, e1, m1, up); }
    else { if (c0 <= VIEW_W) m1 = a; if (c1 >= 0) m0 = b; if (m0 > m1) cut(s, e0, m1, e1, m0, up); if (c1 < 0 && b > m0) cut(s, 0, m0, 0, b, up); }
}

// A closed loop that comes corner by corner, already in panel columns and rows (rows times 256, rounded).
typedef struct { sink_t *s; float c0, r0, c, r; bool open; } pen_t;
static inline FASTMEM void corner(pen_t *p, float c, float r, bool keep) {
    if (!p->open) { p->c0 = p->c = c; p->r0 = p->r = r; p->open = true; return; }
    if (!keep && fabsf(c - p->c) < .2f && fabsf(r - p->r) < 51) return;       // smaller than a fifth of a pixel
    edge(p->s, p->c, p->r, c, r); p->c = c; p->r = r;
}
static inline void close_loop(pen_t *p) { if (p->open) edge(p->s, p->c, p->r, p->c0, p->r0); p->open = false; }
static inline float snap(float r) { return r > -1e6f && r < 1e6f ? (float)(int)(r < 0 ? r * 256 - .5f : r * 256 + .5f) : r * 256; }

static inline int up(float v) { const int i = (int)v; return i + (v > (float)i); }       // the whole number above
static inline void project(const float *h, float x, float y, float *C, float *R, float *W) { *C = x * h[0] + y * h[3] + h[6]; *R = x * h[1] + y * h[4] + h[7]; *W = x * h[2] + y * h[5] + h[8]; }

// Most corners of a big shape are beside the picture, or less than a fifth of a pixel from the last one that counted: both are found before the
// division by depth. An edge is left out when both its ends are above, below or right of the picture. What is left closes to a rounding: each edge
// begins where the last one ended, and a corner that was passed over is joined before an edge is left out.
typedef struct { float C, R, W, c, r, k; int side; bool open, over; } trace_t;      // the last corner before its division; c, r, k (r * 256, rounded): the end of the last edge, if open; over: C, R, W was passed over after that
static inline __attribute__((always_inline)) int side_of(float C, float R, float W) { return (R <= 0) | (R >= PANEL_H * W) << 1 | (C >= VIEW_W * W) << 2; }
static inline __attribute__((always_inline)) void trace(sink_t *s, trace_t *t, float C, float R, float W, bool flat) {
    const int now = side_of(C, R, W);
    if (now & t->side) {
        if (t->over) { const float w = flat ? 1 : 1 / t->W; edge(s, t->c, t->k, t->C * w, snap(t->R * w)); t->over = false; }
        t->open = false;
    } else {
        if (!t->open) { const float w = flat ? 1 : 1 / t->W; t->c = t->C * w; t->r = t->R * w; t->k = snap(t->r); t->open = true; }
        if (fabsf(C - t->c * W) < .2f * W && fabsf(R - t->r * W) < .2f * W) t->over = true;
        else { const float w = flat ? 1 : 1 / W, c = C * w, r = R * w, k = snap(r); edge(s, t->c, t->k, c, k); t->c = c; t->r = r; t->k = k; t->over = false; }
    }
    t->side = now; t->C = C; t->R = R; t->W = W;
}
static inline void trace_end(sink_t *s, trace_t *t) { if (t->over) { const float w = 1 / t->W; edge(s, t->c, t->k, t->C * w, snap(t->R * w)); } }
// flat: no depth. cut: a part of the shape may be behind the camera, and what is nearer than NEAR is cut off.
static inline __attribute__((always_inline)) void outline_of(raster_t *q, part_t *p, sink_t *s, const show_mesh_t *m, const float *h, bool flat, bool cut) {
    const float a = h[0], b = h[3], c = h[6], d = h[1], e = h[4], f = h[7], g = h[2], i = h[5], j = h[8]; const show_point_t *v = q->point + m->point; const uint32_t *n = q->loop + m->loop;
#define AT(q) C = (q)->x * a + (q)->y * b + c; R = (q)->x * d + (q)->y * e + f; if (!flat) W = (q)->x * g + (q)->y * i + j;
    for (uint32_t loops = m->loops; loops--; v += *n++) {
        if (!*n) continue;
        p->st.vertices += *n; const show_point_t *const end = v + *n; float C, R, W = 1; trace_t t = {.open = false}; AT(end - 1)
        if (!cut) { t.C = C; t.R = R; t.W = W; t.side = side_of(C, R, W); for (const show_point_t *u = v; u < end; u++) { AT(u) trace(s, &t, C, R, W, flat); } }
        else {
            bool any = false; float C1 = 0, R1 = 0, W1 = 1;           // the first corner that is not cut off comes again at the end
#define NEXT(c_, r_, w_) { if (any) trace(s, &t, c_, r_, w_, false); else { any = true; t.C = C1 = c_; t.R = R1 = r_; t.W = W1 = w_; t.side = side_of(C1, R1, W1); } }
            float C0 = C, R0 = R, W0 = W;
            for (const show_point_t *u = v; u < end; u++) {
                AT(u) if ((W < NEAR) != (W0 < NEAR)) { const float k = (NEAR - W0) / (W - W0), x = C0 + (C - C0) * k, y = R0 + (R - R0) * k; NEXT(x, y, NEAR) }
                if (W >= NEAR) NEXT(C, R, W)
                C0 = C; R0 = R; W0 = W;
            }
            if (any) trace(s, &t, C1, R1, W1, false);
#undef NEXT
        }
        trace_end(s, &t);
    }
#undef AT
}
static FASTMEM __attribute__((noinline)) void outline_flat(raster_t *q, part_t *p, sink_t *s, const show_mesh_t *m, const float *h) { outline_of(q, p, s, m, h, true, false); }
static SELDOM void outline_deep(raster_t *q, part_t *p, sink_t *s, const show_mesh_t *m, const float *h) { outline_of(q, p, s, m, h, false, false); }
static SELDOM void outline_cut(raster_t *q, part_t *p, sink_t *s, const show_mesh_t *m, const float *h) { outline_of(q, p, s, m, h, false, true); }

typedef struct { float x, y, u, v; } gv_t;
static int half(const gv_t *in, int n, gv_t *out, bool second) {        // keeps u > 0, or v >= 0
    int k = 0; if (!n) return 0;
    const gv_t *a = &in[n - 1];
    for (int i = 0; i < n; i++) {
        const gv_t *b = &in[i]; float f = second ? a->v : a->u, g = second ? b->v : b->u;
        if ((f > 0) != (g > 0)) {       // the same point from both sides of a shared edge
            const gv_t *l = a, *m = b; float e = f, j = g; if (a->x > b->x || (a->x == b->x && a->y > b->y)) { l = b; m = a; e = g; j = f; }
            float t = e / (e - j); out[k++] = (gv_t){l->x + (m->x - l->x) * t, l->y + (m->y - l->y) * t, l->u + (m->u - l->u) * t, l->v + (m->v - l->v) * t};
        }
        if (g > 0) out[k++] = *b;
        a = b;
    }
    return k;
}
// Two parts of a stroke that lie side by side have an edge in common, once up and once down: both are left out.
typedef struct { int n; uint32_t gone; float c[8], r[8]; } part_of_stroke_t;
static void sides(sink_t *s, const part_of_stroke_t *a) { for (int j = 0; j < a->n; j++) if (!(a->gone >> j & 1)) { const int l = j + 1 == a->n ? 0 : j + 1; edge(s, a->c[j], a->r[j], a->c[l], a->r[l]); } }
static void common(part_of_stroke_t *a, part_of_stroke_t *b) {
    for (int j = 0; j < a->n; j++) for (int i = 0; i < b->n; i++) {
        const int l = i + 1 == b->n ? 0 : i + 1; if (a->c[j] != b->c[l] || a->r[j] != b->r[l]) continue;
        const int k = j + 1 == a->n ? 0 : j + 1; if (a->c[k] == b->c[i] && a->r[k] == b->r[i]) { a->gone |= 1u << j; b->gone |= 1u << i; return; }
    }
}
typedef struct { int32_t number; gv_t g; float c, r; bool near; } stroke_t;      // a corner of a stroke, as it is and on the panel
static inline bool all_out(const stroke_t *a, const stroke_t *b, const stroke_t *c) {        // are all three on the same side of the picture?
    return (a->r <= 0 && b->r <= 0 && c->r <= 0) || (a->r >= PANEL_H * 256 && b->r >= PANEL_H * 256 && c->r >= PANEL_H * 256) || (a->c <= 0 && b->c <= 0 && c->c <= 0) || (a->c >= VIEW_W && b->c >= VIEW_W && c->c >= VIEW_W);
}
// A stroke that grows: of each triangle only the part that the stroke has reached (the original does this with a texture).
// Not inline: its 800 bytes of stack would lie under every shaded triangle too, which is split up to twelve deep.
static __attribute__((noinline)) void growing(raster_t *q, part_t *p, sink_t *s, const show_mesh_t *m, const float *h, const float *g) {
    const uint16_t *t = q->tri + m->triangle * 3; const show_vertex_t *v = q->vertex + m->vertex; pen_t pen = {.s = s}; p->st.triangles += m->triangles;
    part_of_stroke_t two[2], *last = &two[0], *now = &two[1]; last->n = 0;
    stroke_t kept[16], spare[3]; for (int j = 0; j < 16; j++) kept[j].number = -1;      // triangles beside each other share corners: the last ones, by their number
    for (uint32_t i = 0; i < m->triangles; i++, t += 3) {
        const stroke_t *z[3] = {NULL};
        for (int j = 0; j < 3; j++) {
            stroke_t *e = &kept[t[j] & 15]; if (e->number != t[j]) {
                if (e == z[0] || e == z[1]) e = &spare[j];           // that place is taken by another corner of this triangle
                const show_vertex_t *w = &v[t[j]]; float W; e->number = t[j]; project(h, w->x, w->y, &e->c, &e->r, &W); e->near = W < NEAR; if (W != 1 && !e->near) { const float n = 1 / W; e->c *= n; e->r *= n; } e->r = snap(e->r);
                const float x = g[0] <= 0 ? w->u + .6f : g[0] >= 1 ? w->u - .6f : (w->u - g[0]) * g[2] * 64 + .5f; float pos = (g[0] - w->u) * g[3]; pos = pos < -.1f ? -.1f : pos > 1.1f ? 1.1f : pos;
                const float y = w->v - .5f + pos * g[1] + (1 - g[1]); e->g = (gv_t){w->x, w->y, .5f - x, y - .5f + 1e-6f};
            }
            z[j] = e;
        }
        if (!(z[0]->g.u > 0 || z[1]->g.u > 0 || z[2]->g.u > 0) || !(z[0]->g.v > 0 || z[1]->g.v > 0 || z[2]->g.v > 0)) continue;
        bool near = z[0]->near || z[1]->near || z[2]->near; if (!near && all_out(z[0], z[1], z[2])) continue;
        const bool in = z[0]->g.u > 0 && z[1]->g.u > 0 && z[2]->g.u > 0 && z[0]->g.v > 0 && z[1]->g.v > 0 && z[2]->g.v > 0;
        const float ar = (z[1]->g.x - z[0]->g.x) * (z[2]->g.y - z[0]->g.y) - (z[2]->g.x - z[0]->g.x) * (z[1]->g.y - z[0]->g.y); if (ar == 0) continue;
        if (ar < 0) { const stroke_t *x = z[1]; z[1] = z[2]; z[2] = x; }
        if (in && !near) { now->n = 3; now->gone = 0; for (int j = 0; j < 3; j++) { now->c[j] = z[j]->c; now->r[j] = z[j]->r; } common(now, last); sides(s, last); part_of_stroke_t *o = last; last = now; now = o; continue; }
        const gv_t a[3] = {z[0]->g, z[1]->g, z[2]->g}; gv_t b[8];
        int n = 3; const gv_t *f = a; gv_t c[8]; if (!in) { n = half(a, 3, b, false); n = half(b, n, c, true); f = c; }
        if (n < 3) continue;
        float W0 = 1; now->n = n; now->gone = 0; near = false;
        for (int j = 0; j < n; j++) { float W; project(h, f[j].x, f[j].y, &now->c[j], &now->r[j], &W); if (W < NEAR) { near = true; break; } if (W != 1) { const float w = 1 / W; now->c[j] *= w; now->r[j] *= w; } now->r[j] = snap(now->r[j]); }
        if (!near) { common(now, last); sides(s, last); part_of_stroke_t *z = last; last = now; now = z; continue; }
        float C0, R0; project(h, f[n - 1].x, f[n - 1].y, &C0, &R0, &W0);
        for (int j = 0; j < n; j++) {
            float C, R, W; project(h, f[j].x, f[j].y, &C, &R, &W);
            if ((W < NEAR) != (W0 < NEAR)) { float k = (NEAR - W0) / (W - W0), w = 1 / NEAR; corner(&pen, (C0 + (C - C0) * k) * w, snap((R0 + (R - R0) * k) * w), true); }
            if (W >= NEAR) { float w = 1 / W; corner(&pen, C * w, snap(R * w), true); }
            C0 = C; R0 = R; W0 = W;
        }
        close_loop(&pen);
    }
    sides(s, last);
}

static const float START[4] = {128, 4096, 128, 128};         // with the dither (0 to 1800, and 57600) the numbers stay inside 16 and 22 bits
static const float SCALE[4] = {31 * 2048 / 255.f, 63 * 65536 / 255.f, 31 * 2048 / 255.f, 64 * 256 / 255.f};
typedef struct { float C, R, W, z[4]; } sv_t;        // a corner before the division by depth, with its colour
static sv_t between(const sv_t *a, const sv_t *b, float t) { sv_t o = {a->C + (b->C - a->C) * t, a->R + (b->R - a->R) * t, a->W + (b->W - a->W) * t, {0}}; for (int j = 0; j < 4; j++) o.z[j] = a->z[j] + (b->z[j] - a->z[j]) * t; return o; }
// Nothing but the colour is left of what is under two pixels in size with no pixel's middle in it.
static inline bool tiny(float lo, float hi, float l, float g) { return hi - lo < 2 && g - l < 2 && (up(lo - .5f) >= up(hi - .5f) || up(l - .5f) >= up(g - .5f)); }
static bool speck(part_t *p, cmd_t *k, float lo, float hi, float l, float g, const float *color) {         // half a level is .5 of the dither's middle more than START
    int z[4]; for (int j = 0; j < 4; j++) z[j] = (int)color[j]; const uint16_t mean = (uint16_t)(((z[0] + 1024) >> 11) << 11 | ((z[1] + 32768) >> 16) << 5 | (z[2] + 1024) >> 11);
    const int a = lo < 0 ? 0 : (int)lo, b = hi >= PANEL_H ? PANEL_H - 1 : (int)hi, x = l < 0 ? 0 : (int)l, y = g >= VIEW_W ? VIEW_W - 1 : (int)g;
    for (int i = a / STRIP_ROWS; i <= b / STRIP_ROWS; i++) { const unsigned at = (unsigned)(i - k->strip); if (at >= k->strips) continue; speck_t *o = take(p, sizeof *o); if (!o) return false; const int top = i * STRIP_ROWS, first = a > top ? a - top : 0, last = b < top + STRIP_ROWS ? b - top : STRIP_ROWS - 1; *o = (speck_t){k->specks[at], (uint16_t)x, mean, (uint8_t)(y - x + 1), (uint8_t)first, (uint8_t)(last - first + 1), (uint8_t)((z[3] + 128) >> 8)}; k->specks[at] = o; }
    return true;
}
static inline area_t *area_new(part_t *p, int corners) { area_t *n = take(p, sizeof *n + (uint32_t)corners * sizeof(side_t)); return n; }
// The outline of an area, from its corners in turn, and the strips that it is in. right: from the top on, the corners go down the right side.
static bool area_put(part_t *p, cmd_t *k, area_t *n, const float *c, const float *r, int corners, bool right, float lo, float hi, float l, float g) {
    n->easy = true; for (int j = 0; j < 3; j++) { const float most = j == 1 ? 256 * VEC_STEEP : 4 * VEC_STEEP, v = n->dc[j]; if (!(fabsf(n->dr[j]) < most && fabsf(v) < most)) n->easy = false; n->step[j] = v > 5e6f ? 5000000 : v < -5e6f ? -5000000 : (int)(v + (v < 0 ? -.5f : .5f)); }
    const int32_t *d = n->step; const bool green = (d[1] + 16) >> 5; n->one = d[0] ? green || d[2] ? 3 : 0 : green ? d[2] ? 3 : 1 : 2; n->alike = fabsf(n->dr[0]) < .25f && fabsf(n->dr[1]) < 8 && fabsf(n->dr[2]) < .25f;
    int top = 0, low = 0; for (int j = 1; j < corners; j++) { if (r[j] < r[top]) top = j; if (r[j] > r[low]) low = j; }
    n->top = lo; n->bottom = hi; n->from = (int16_t)(lo < 0 ? 0 : up(lo - .5f)); n->to = (int16_t)(hi >= PANEL_H ? PANEL_H : up(hi - .5f));
    n->first = (uint8_t)(l <= 0 ? 0 : ((int)l + LEAD - 1) >> 5); n->last = (uint8_t)(g >= VIEW_W ? WORDS - 1 : ((int)g + LEAD + 1) >> 5);
    side_t *o = n->side;
    for (int hand = 0; hand < 2; hand++) {
        side_t *const first = o; int i = top; const int on = (hand == 1) == right ? 1 : corners - 1;
        for (int j = top; j != low;) {           // a corner that is a rounding higher than the one before it is passed over
            j += on; if (j >= corners) j -= corners;
            if (r[j] > r[i]) { const float t = (c[j] - c[i]) / (r[j] - r[i]); *o++ = (side_t){r[j], c[i] - t * r[i], t}; i = j; } else if (o == first) i = j;
        }
        if (o == first) return true;
        o[-1].until = 1e30f; if (!hand) n->left = (uint8_t)(o - first);
    }
    int s = (lo < 0 ? 0 : (int)lo / STRIP_ROWS) - k->strip, e = (hi >= PANEL_H ? STRIPS - 1 : (int)hi / STRIP_ROWS) - k->strip; if (s < 0) s = 0; if (e >= k->strips) e = k->strips - 1;
    if (e < s) return true;
    tref_t *z = take(p, (uint32_t)(e - s + 1) * sizeof *z); if (!z) return false;
    for (tref_t **at = k->tris + s, **end = k->tris + e; at <= end; at++, z++) { z->t = n; z->next = *at; *at = z; }
    return true;
}
// A triangle that comes nearer at one corner than at another is split until each part is flat enough for colours that change evenly on the screen.
static bool shade_triangle(part_t *p, cmd_t *k, const sv_t *v, int depth) {
    float c[3], r[3], wl = v[0].W, wh = wl; for (int j = 0; j < 3; j++) { float w = 1 / v[j].W; c[j] = v[j].C * w; r[j] = v[j].R * w; wl = fminf(wl, v[j].W); wh = fmaxf(wh, v[j].W); }
    float lo = fminf(r[0], fminf(r[1], r[2])), hi = fmaxf(r[0], fmaxf(r[1], r[2])), l = fminf(c[0], fminf(c[1], c[2])), g = fmaxf(c[0], fmaxf(c[1], c[2]));
    if (hi <= 0 || lo >= PANEL_H || g <= 0 || l >= VIEW_W) return true;
    if (wh > wl * 1.2f && depth < 12 && (hi - lo > 6 || g - l > 6)) {
        int e = 0; float most = 0; for (int j = 0; j < 3; j++) { float a = v[j].W, b = v[(j + 1) % 3].W, q = a > b ? a / b : b / a; if (q > most) { most = q; e = j; } }
        const sv_t *a = &v[e], *b = &v[(e + 1) % 3], *z = &v[(e + 2) % 3]; sv_t m = between(a, b, (sqrtf(a->W * b->W) - a->W) / (b->W - a->W)), one[3] = {*a, m, *z}, two[3] = {m, *b, *z};
        return shade_triangle(p, k, one, depth + 1) && shade_triangle(p, k, two, depth + 1);
    }
    float x1 = r[1] - r[0], x2 = r[2] - r[0], y1 = c[1] - c[0], y2 = c[2] - c[0], det = x1 * y2 - x2 * y1;
    if (tiny(lo, hi, l, g)) { float z[4]; for (int j = 0; j < 4; j++) z[j] = (v[0].z[j] + v[1].z[j] + v[2].z[j]) * (1 / 3.f); return speck(p, k, lo, hi, l, g, z); }
    if (fabsf(det) < 1e-4f) return true;
    area_t *n = area_new(p, 3); if (!n) return false; det = 1 / det;
    for (int j = 0; j < 4; j++) { const float z0 = v[0].z[j], a = v[1].z[j] - z0, b = v[2].z[j] - z0; n->dr[j] = (a * y2 - b * y1) * det; n->dc[j] = (b * x1 - a * x2) * det; n->base[j] = z0 - n->dr[j] * r[0] - n->dc[j] * c[0] + START[j]; }
    return area_put(p, k, n, c, r, 3, det < 0, lo, hi, l, g);
}
// A shape without depth by its patches: of each only the plane of colour and the outline.
static void patches(raster_t *q, part_t *p, cmd_t *k, uint32_t mesh, const float *h, const float *scale) {
    const float a = h[0], b = h[3], c0 = h[6], d = h[1], e = h[4], f = h[7], all = a * e - b * d; if (all == 0) return;
    const float det = 1 / all;
    for (const patch_t *m = q->patch + q->patch_of[mesh], *end = q->patch + q->patch_of[mesh + 1]; m < end; m++) {
        float c[HULL], r[HULL], lo = 1e30f, hi = -1e30f, l = 1e30f, g = -1e30f; const show_point_t *v = q->hull + m->corner; const int n = (int)m->corners;
        for (int j = 0; j < n; j++) { const float C = c[j] = v[j].x * a + v[j].y * b + c0, R = r[j] = v[j].x * d + v[j].y * e + f; if (R < lo) lo = R; if (R > hi) hi = R; if (C < l) l = C; if (C > g) g = C; }
        if (hi <= 0 || lo >= PANEL_H || g <= 0 || l >= VIEW_W) continue;
        if (tiny(lo, hi, l, g)) { float z[4], x = 0, y = 0; for (int j = 1; j < n; j++) { x += v[j].x - v[0].x; y += v[j].y - v[0].y; } x /= (float)n; y /= (float)n; for (int j = 0; j < 3; j++) z[j] = (m->x[j] * x + m->y[j] * y + m->one[j]) * scale[j]; z[3] = 255 * scale[3]; if (!speck(p, k, lo, hi, l, g, z)) return; continue; }
        if ((hi - lo) * (g - l) < 1e-4f) continue;
        area_t *o = area_new(p, n); if (!o) return;
        for (int j = 0; j < 3; j++) { const float x = m->x[j] * scale[j] * det, y = m->y[j] * scale[j] * det; o->dc[j] = x * e - y * d; o->dr[j] = y * a - x * b; o->base[j] = m->one[j] * scale[j] - o->dc[j] * c[0] - o->dr[j] * r[0] + START[j]; }
        o->dr[3] = o->dc[3] = 0; o->base[3] = 255 * scale[3] + START[3];
        if (!area_put(p, k, o, c, r, n, all > 0, lo, hi, l, g)) return;
    }
}
static void shaded(raster_t *q, part_t *p, cmd_t *k, const show_mesh_t *m, const float *h, const float *color, bool flat) {
    const uint16_t *t = q->tri + m->triangle * 3; const show_vertex_t *v = q->vertex + m->vertex; float scale[4]; for (int j = 0; j < 4; j++) scale[j] = color[j] * SCALE[j];
    const uint32_t lists = k->strips * (sizeof *k->tris + sizeof *k->specks); k->tris = take(p, lists); if (!k->tris) return; memset(k->tris, 0, lists); k->specks = (speck_t **)(k->tris + k->strips); p->st.triangles += m->triangles;
    const uint32_t mesh = (uint32_t)(m - q->mesh); if (flat && q->patch && q->patch_of[mesh + 1] > q->patch_of[mesh]) { patches(q, p, k, mesh, h, scale); return; }
    for (uint32_t i = m->triangles; i--;) {
        const uint16_t *f = t + i * 3; sv_t c[4]; int near = 0;
        for (int j = 0; j < 3; j++) { const show_vertex_t *w = &v[f[j]]; project(h, w->x, w->y, &c[j].C, &c[j].R, &c[j].W); near += c[j].W < NEAR; }
        if (!near) {            // on one side of the picture: compared before the division
#define ALL(a, OP, b) (c[0].a OP (b) * c[0].W && c[1].a OP (b) * c[1].W && c[2].a OP (b) * c[2].W)
            if (ALL(R, <=, 0) || ALL(R, >=, PANEL_H) || ALL(C, <=, 0) || ALL(C, >=, VIEW_W)) continue;
#undef ALL
        }
        for (int j = 0; j < 3; j++) { const uint32_t argb = v[f[j]].argb; for (int e = 0; e < 4; e++) c[j].z[e] = (argb >> (e == 3 ? 24 : 16 - 8 * e) & 255) * scale[e]; k->veiled |= argb < 0xfc000000u; }
        if (near == 3) continue;
        if (near) {
            sv_t o[4]; int n = 0; for (int j = 0; j < 3; j++) { const sv_t *a = &c[j], *b = &c[(j + 1) % 3]; if (a->W >= NEAR) o[n++] = *a; if ((a->W < NEAR) != (b->W < NEAR)) { o[n] = between(a, b, (NEAR - a->W) / (b->W - a->W)); o[n++].W = NEAR; } }
            if (n == 4) { sv_t two[3] = {o[0], o[2], o[3]}; if (!shade_triangle(p, k, two, 0)) return; }
            memcpy(c, o, 3 * sizeof *c);
        }
        if (!shade_triangle(p, k, c, 0)) return;
    }
}

static inline bool pure(float v) { return v < .004f || v > .996f; }
static inline float sat(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

// The way from the shape to the panel, and the box around the shape there: left, right, top, bottom. True: a part of it is behind the camera, and there is no box.
static bool around(const show_draw_t *d, float *h, bool *flat, float *box) {      // picture to panel: row = x, column = VIEW_W + BORDER - y
    const float *o = d->hom; const show_mesh_t *m = d->mesh; for (int j = 0; j < 9; j += 3) { h[j] = (VIEW_W + BORDER) * o[j + 2] - o[j + 1]; h[j + 1] = o[j]; h[j + 2] = o[j + 2]; }
    *flat = o[2] == 0 && o[5] == 0; if (*flat) { float w = 1 / o[8]; for (int j = 0; j < 9; j++) h[j] *= w; h[8] = 1; }
    float l = 1e30f, r = -1e30f, t = 1e30f, b = -1e30f; bool behind = false;
    for (int j = 0; j < 4; j++) { float C, R, W; project(h, m->box[j & 1 ? 2 : 0], m->box[j & 2 ? 3 : 1], &C, &R, &W); if (W < NEAR) { behind = true; break; } C /= W; R /= W; l = fminf(l, C); r = fmaxf(r, C); t = fminf(t, R); b = fmaxf(b, R); }
    box[0] = l; box[1] = r; box[2] = t; box[3] = b; return behind;
}
// Where the mask may have something in it when a shape is drawn: the box around all that made it since it was cleared.
typedef struct { int next; bool on; float box[4]; } made_t;
static bool in_mask(const raster_t *q, made_t *a, int cmd, const float *box, bool behind) {
    for (; a->next <= cmd; a->next++) {
        const show_draw_t *d = &q->draw[a->next]; if (d->clear) { a->on = true; a->box[0] = a->box[2] = 1e30f; a->box[1] = a->box[3] = -1e30f; }
        if (a->next == cmd || !d->mesh || !(d->flags & VERB_ZWRITE)) continue;
        float h[9], c[4]; bool flat; if (around(d, h, &flat, c)) { a->box[0] = a->box[2] = -1e30f; a->box[1] = a->box[3] = 1e30f; continue; }
        a->box[0] = fminf(a->box[0], c[0]); a->box[1] = fmaxf(a->box[1], c[1]); a->box[2] = fminf(a->box[2], c[2]); a->box[3] = fmaxf(a->box[3], c[3]);
    }
    if (!a->on) return true;
    const float l = fmaxf(a->box[0], behind ? 0 : fmaxf(box[0], 0)), r = fminf(a->box[1], behind ? VIEW_W : fminf(box[1], VIEW_W)), t = fmaxf(a->box[2], behind ? 0 : fmaxf(box[2], 0)), b = fminf(a->box[3], behind ? PANEL_H : fminf(box[3], PANEL_H));
    return l < r + 2 && t < b + 2;
}

void raster_geometry(raster_t *q, int part) {
    part_t *p = &q->part[part]; p->q = q; p->mem = p->end = NULL; memset(p->first, 0, sizeof p->first); memset(p->last, 0, sizeof p->last); memset(&p->st, 0, sizeof p->st);
    sink_t s = {.p = p}; memset(s.last, -1, sizeof s.last); made_t made = {0};
    for (int i = p->from; i < p->to; i++) {
        const show_draw_t *d = &q->draw[i]; cmd_t *k = &q->cmd[i]; memset(k, 0, sizeof *k); s.cmd = i; const show_mesh_t *m = d->mesh;
        k->clear = d->clear; if (k->clear) for (int z = 0; z < STRIPS; z++) { piece_t *h = room(p, z); if (h) { *h = (piece_t){i, 0, 0, 0}; s.last[z] = i; s.head[z] = h; } }
        k->mask_write = d->flags & VERB_ZWRITE; k->mask_read = d->flags & VERB_ZREAD; bool paint = d->flags & VERB_COLOR; if (!m || (!paint && !k->mask_write)) { k->nothing = true; continue; }
        float h[9], box[4]; bool flat; const bool behind = around(d, h, &flat, box); const float l = box[0], r = box[1], t = box[2], b = box[3];
        if (!behind && !(l < VIEW_W && r > 0 && t < PANEL_H && b > 0 && (r - l) * (b - t) > .001f)) { k->nothing = true; continue; }
        k->large = behind || (fminf(r, VIEW_W) - fmaxf(l, 0)) * (fminf(b, PANEL_H) - fmaxf(t, 0)) > VIEW_W * PANEL_H / 6;       // the box around it
        if (isnan(l + r + t + b)) { k->nothing = true; continue; }
        if (k->mask_read && !k->mask_write && !in_mask(q, &made, i, box, behind)) { k->nothing = true; continue; }
        bool both = (d->flags & VERB_ADD) && (d->flags & VERB_SUB), grow = d->flags & VERB_TEXTURE, gouraud = m->vertices >> 31; float c[4]; memcpy(c, d->color, sizeof c);
        if (!gouraud && m->flat != 0xffffffffu) for (int j = 0; j < 4; j++) c[j] *= (m->flat >> (j == 3 ? 24 : 16 - 8 * j) & 255) / 255.f;
        k->mode = both ? 3 : d->flags & VERB_ADD ? 1 : d->flags & VERB_SUB ? 2 : d->flags & VERB_MUL ? 4 : 0; if (!(d->flags & VERB_ALPHA)) c[3] = 1;
        if (!paint) k->kind = K_FLAT;
        else if (gouraud) { k->kind = K_SHADED; k->alpha = c[3] * 64 + .5f; k->veiled = false; const int above = behind || t < STRIP_ROWS ? 0 : (int)t / STRIP_ROWS - 1, below = behind || b >= PANEL_H - STRIP_ROWS ? STRIPS : (int)b / STRIP_ROWS + 2; k->strip = (uint8_t)above; k->strips = (uint8_t)(below - above); shaded(q, p, k, m, h, c, flat); if (!k->tris) { k->nothing = true; continue; } }
        else if (k->mode) {
            uint16_t *x = take(p, 128 * sizeof *x); if (!x) { k->nothing = true; continue; }
            k->kind = K_TABLE; k->table = x; k->alpha = 64; k->color = rgb565(c); k->logic = pure(c[0]) && pure(c[1]) && pure(c[2]) && (k->mode >= 3 || c[3] > .996f);
            if (k->mode == 3) k->keep = k->color; else if (k->mode == 1) k->keep = ~k->color; else if (k->mode == 2) { k->keep = ~k->color; k->color = 0; } else { k->keep = k->color; k->color = 0; };
            for (int j = 0; j < 3; j++) { int n = j == 1 ? 64 : 32; for (int e = 0; e < n; e++) { float z = e / (n - 1.f), y = k->mode == 1 ? z + c[j] * c[3] : k->mode == 2 ? z - c[j] * c[3] : k->mode == 3 ? c[j] - z : z * c[j]; *x++ = (int)(sat(y) * (n - 1) + .5f) << (j == 0 ? 11 : j == 1 ? 5 : 0); } }
        } else { k->kind = K_FLAT; k->color = rgb565(c); k->alpha = c[3] * 64 + .5f; if (!k->alpha) { k->nothing = true; continue; } }
        p->st.meshes++;
        if (grow && !(d->grow[0] >= 1 && d->grow[1] == 0)) { if (d->grow[0] > 0 && m->triangles) growing(q, p, &s, m, h, d->grow); }
        else (behind ? outline_cut : flat ? outline_flat : outline_deep)(q, p, &s, m, h);
    }
}

// ------------------------------------------------------------------ strips

// A mark stands for its cell and the one after it.
#define MARK(x, two) if (marks) { const int l_ = (x) & 31; M[(x) >> 5] |= (two) << l_; if ((two) == 3 && l_ == 31) M[((x) >> 5) + 1] |= 1; }
// What an edge from column lo to column hi (1/128, lo < hi, in more than one cell) leaves in one row. full: the area of a whole
// pixel for the rows that it crosses here, with its sign; inv: full * 65536 / (hi - lo). A pixel is covered by the square of what the edge has gone in
// it where the edge begins, by a straight line in the middle, and by the square again at its end.
static inline __attribute__((always_inline)) void across(int16_t *A, uint32_t *M, int x, int y, int lo, int hi, int full, int inv, bool marks) {
    int16_t *C = A + x; const int p = ((x + 1) << 7) - lo, q = hi - (y << 7), sq = inv >> 8, first = (p * p * sq) >> 16, rest = (q * q * sq) >> 16;
    if (y == x + 1) { C[0] += first; C[1] += full - first - rest; C[2] += rest; MARK(x, 3u) return; }
    int before = first, line = (p + 64) * inv; *C++ += first; for (int i = x + 1; i < y; i++, line += inv * 128) { const int v = line >> 16; *C++ += v - before; before = v; }
    C[0] += full - rest - before; C[1] += rest;
    if (marks) for (int j = x; j <= y; ) { int l = j & 31, z = 32 - l; if (z > y + 1 - j) z = y + 1 - j; M[j >> 5] |= (0xffffffffu >> (32 - z)) << l; j += z; }
}
#define WITHIN(x, a, b, full) { const int e_ = ((a) + (b) - ((x) << 8)) * (full) >> 8; int16_t *C_ = A + (x); C_[0] += (full) - e_; C_[1] += e_; MARK(x, 1u) }
static FASTMEM __attribute__((noinline)) void slice(raster_work_t *w, int row, int a, int b, int dy) {        // columns in 1/128, dy (256 is a whole row, with its sign) inside one row
    const bool marks = !w->dense; int16_t *A = w->acc[row] + LEAD; uint32_t *M = w->mark[row]; const int x = a >> 7, y = b >> 7, full = dy * (FULL / 256); if (x == y) { WITHIN(x, a, b, full) return; }
    if (a < b) across(A, M, x, y, a, b, full, full * 65536 / (b - a), marks); else across(A, M, y, x, b, a, full, full * 65536 / (a - b), marks);
}
// The same where most edges are: inside one cell without a call.
static inline __attribute__((always_inline)) void part_row(raster_work_t *w, int row, int a, int b, int dy, bool marks) {
    const int x = a >> 7; if (x != b >> 7) { slice(w, row, a, b, dy); return; }
    int16_t *A = w->acc[row] + LEAD; uint32_t *M = w->mark[row]; const int full = dy * (FULL / 256); WITHIN(x, a, b, full)
}
// The rows from r to b that an edge crosses from top to bottom. at: columns in 1/4096 of 1/128; ends: it may leave the picture by a rounding.
static inline __attribute__((always_inline)) void whole_rows(raster_work_t *w, int r, int b, int at, int K, int sign, bool ends, bool marks) {
    const int full = FULL * sign, wide = ((K < 0 ? -K : K) + 2048) >> 12, inv = full * 65536 / (wide ? wide : 1); int16_t *A = w->acc[r] + LEAD; uint32_t *M = w->mark[r];
    int to = at >> 12; if (ends) to = to < 0 ? 0 : to > VIEW_W * 128 ? VIEW_W * 128 : to;
    for (; r < b; r++, A += ACROSS, M += WORDS) {
        const int from = to; at += K; to = at >> 12; if (ends) { if (to < 0) to = 0; if (to > VIEW_W * 128) to = VIEW_W * 128; }
        const int x = from >> 7, y = to >> 7; if (x == y) { WITHIN(x, from, to, full) continue; }
        if (from < to) across(A, M, x, y, from, to, full, inv, marks); else across(A, M, y, x, to, from, full, inv, marks);
    }
}
// The pieces from p to end, or to the head of the next shape; returns where it stopped.
static inline __attribute__((always_inline)) const piece_t *add_edges_of(raster_work_t *w, const piece_t *p, const piece_t *end_, bool marks) {
    int left = w->left, right = w->right, cross = 0; uint32_t rows = w->rows;
    for (; p < end_ && p->r0 != p->r1; p++) {
        int c0 = p->c0, c1 = p->c1, r0 = p->r0, r1 = p->r1, sign = 1;
        if (c0 < c1) { if (c0 < left) left = c0; if (c1 > right) right = c1; } else { if (c1 < left) left = c1; if (c0 > right) right = c0; }
        if (r0 > r1) { int t = r0; r0 = r1; r1 = t; t = c0; c0 = c1; c1 = t; sign = -1; }
        const int top = r0 >> 8, end = (r1 - 1) >> 8, a = (r0 + 255) >> 8, b = r1 >> 8; rows |= (2u << end) - (1u << top); cross += r1 - r0;
        if (a > b) { part_row(w, top, c0, c1, (r1 - r0) * sign, marks); continue; }        // inside one row
        if (c0 == c1) {
            const int x = c0 >> 7, mean = (c0 & 127) * 2, l = x & 31, full = FULL * sign, e = full * mean >> 8; int16_t *C = w->acc[top] + LEAD + x; uint32_t *M = &w->mark[top][x >> 5], bit = 1u << l;
#define DOWN(area, right) { C[0] += (area) - (right); C[1] += right; if (marks) *M |= bit; C += ACROSS; M += WORDS; }
            if (a > top) { const int f = ((a << 8) - r0) * sign * (FULL / 256), g = f * mean >> 8; DOWN(f, g) }
            for (int r = a; r < b; r++) DOWN(full, e)
            if (b <= end) { const int f = (r1 - (b << 8)) * sign * (FULL / 256), g = f * mean >> 8; DOWN(f, g) }
#undef DOWN
            continue;
        }
        const float k = (float)(c1 - c0) / (r1 - r0); const int32_t K = a < b ? (int32_t)(k * 65536 * 16) : 0, at = (c0 << 12) + (int)(k * ((a << 8) - r0) * 4096), last = at + K * (b - a);
#define KEPT(v) ((v) < 0 ? 0 : (v) > VIEW_W * 128 ? VIEW_W * 128 : (v))
        if (a > top) { const int to = at >> 12; part_row(w, top, c0, KEPT(to), ((a << 8) - r0) * sign, marks); }
        if (a < b) { if (at >= 0 && last >= 0 && at <= VIEW_W << 19 && last <= VIEW_W << 19) whole_rows(w, a, b, at, K, sign, false, marks); else whole_rows(w, a, b, at, K, sign, true, marks); }
        if (b <= end) { const int from = last >> 12; part_row(w, b, KEPT(from), c1, (r1 - (b << 8)) * sign, marks); }
#undef KEPT
    }
    w->left = left; w->right = right; w->rows = rows; if (marks) w->cross += cross;
    return p;
}
static FASTMEM __attribute__((noinline)) const piece_t *add_edges(raster_work_t *w, const piece_t *p, const piece_t *end) { return add_edges_of(w, p, end, true); }
static SELDOM const piece_t *add_dense(raster_work_t *w, const piece_t *p, const piece_t *end) { return add_edges_of(w, p, end, false); }

// d and s mixed and rounded, k of 64 is s
static inline uint16_t blend(uint32_t d, uint32_t n, uint32_t rb, uint32_t g) { return (((d & 0xf81f) * n + rb) >> 6 & 0xf81f) | (((d & 0x7e0) * n + g) >> 6 & 0x7e0); }
static inline uint16_t mix(uint32_t d, uint32_t s, uint32_t k) { return blend(d, 64 - k, (s & 0xf81f) * k + 0x10010, (s & 0x7e0) * k + 0x400); }
static inline FASTMEM void fill(uint16_t *p, int n, uint16_t c) {
    if (n >= 48) { const int lead = (int)(-((uintptr_t)p >> 1) & 7), m = (n - lead) >> 3; for (int i = 0; i < lead; i++) p[i] = c; vec_fill(p + lead, m, c); p += lead + m * 8; n -= lead + m * 8; }
    if (((uintptr_t)p & 2) && n) { *p++ = c; n--; }
    uint32_t v = c * 0x10001u, *q = (uint32_t *)p; for (; n >= 8; n -= 8, q += 4) q[0] = q[1] = q[2] = q[3] = v;
    for (; n >= 2; n -= 2) *q++ = v;
    if (n) *(uint16_t *)q = c;
}
// Both on the same place inside a word: the library's copy goes by bytes when that is not the start of one.
static inline FASTMEM void copy(uint16_t *p, const uint16_t *c, int n) {
    if (((uintptr_t)p & 2) && n) { *p++ = *c++; n--; }
    uint32_t *q = (uint32_t *)p; const uint32_t *s = (const uint32_t *)c; for (; n >= 8; n -= 8, q += 4, s += 4) { const uint32_t a = s[0], b = s[1], d = s[2], e = s[3]; q[0] = a; q[1] = b; q[2] = d; q[3] = e; }
    for (; n >= 2; n -= 2) *q++ = *s++;
    if (n) *(uint16_t *)q = *(const uint16_t *)s;
}
// The same for long rows, by eight in the middle.
static inline FASTMEM void copy_row(uint16_t *p, const uint16_t *c, int n) {
    if (n >= 32) { const int lead = (int)(-((uintptr_t)p >> 1) & 7), m = (n - lead) >> 3; copy(p, c, lead); vec_copy(p + lead, c + lead, m); p += lead + m * 8; c += lead + m * 8; n -= lead + m * 8; }
    copy(p, c, n);
}
static inline int first_bit(uint32_t v) { static const uint8_t T[32] = {0, 1, 28, 2, 29, 14, 24, 3, 30, 22, 20, 15, 25, 17, 4, 8, 31, 27, 13, 23, 21, 19, 16, 7, 26, 12, 18, 6, 11, 5, 10, 9}; return T[((v & -v) * 0x077cb531u) >> 27]; }

static const uint8_t DITHER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

#define FOUR(a, b, c, d) {a * 30, b * 30, c * 30, d * 30, a * 30, b * 30, c * 30, d * 30, a * 15, b * 15, c * 15, d * 15, a * 15, b * 15, c * 15, d * 15}
// for eight pixels from a multiple of 16 bytes on, which is a column of 1 more than a multiple of 8
static const int16_t DITHER8[4][16] __attribute__((aligned(16))) = {FOUR(8, 2, 10, 0), FOUR(4, 14, 6, 12), FOUR(11, 1, 9, 3), FOUR(7, 13, 5, 15)};

#define PIXEL(o) { const uint32_t e = rb + (o) * 0x780078u, f = g + (o) * 3840; *p++ = (e >> 16 & 0xf800) | (f >> 11 & 0x7e0) | (e & 0xffff) >> 11; }
static inline void have(raster_work_t *w, int row, int x, int n) { uint32_t *h = &w->have[row][x >> 5]; const int l = x & 31, e = l + n; if (e <= 32) { *h |= (0xffffffffu >> (32 - n)) << l; return; } *h++ |= 0xffffffffu << l; for (n = e - 32; n >= 32; n -= 32) *h++ = 0xffffffffu; if (n) *h |= 0xffffffffu >> (32 - n); }
// One row of an area whose colours are not too steep: n pixels from column x. a, b, c: the colour at column 0 of this row, da, db, dc: a column on; one: see area_t.
// The middles of the pixels are inside the area, so the colours are inside the range; anew each 96 pixels, for the rounding.
static inline __attribute__((always_inline)) void shade_easy(raster_work_t *w, vec_shade_t *k, float a, float b, float c, float da, float db, float dc, int row, int panel_row, int x, int n, int one) {
    uint16_t *p = w->shade[row] + BORDER + x; have(w, row, x, n);
    if (n < 6) {
        const float at = (float)x; int32_t r = (int32_t)(a + da * at), g = (int32_t)(b + db * at), l = (int32_t)(c + dc * at); const int32_t dr = k->step[0] >> 1, dg = k->step[1] * 32, dl = k->step[2] >> 1; const uint8_t *D = DITHER[panel_row & 3];
        for (; n; n--, x++) { const int o = D[x & 3]; *p++ = (uint16_t)(((r + o * 120) & 0xf800) | (uint32_t)(g + o * 3840) >> 16 << 5 | (l + o * 120) >> 11); r += dr; g += dg; l += dl; }
        return;
    }
    const int16_t *D = DITHER8[panel_row & 3];
    do {
        const int lead = (x + BORDER) & 7, m = n > 96 ? 96 - lead : n; const float at = (float)(x - lead);
        k->v[0] = (int16_t)((int32_t)(a + da * at) >> 2); k->v[1] = (int16_t)((int32_t)(b + db * at) >> 8); k->v[2] = (int16_t)((int32_t)(c + dc * at) >> 2);
        if (one < 3) vec_shade_one(p - lead, lead, m, k, D, one); else vec_shade(p - lead, lead, m, k, D);
        p += m; x += m; n -= m;
    } while (n);
}
static SELDOM void shade_run(raster_work_t *w, const area_t *t, const float *at, int row, int panel_row, int x, int n) {
    static const int32_t TOP[3] = {31 * 2048 + 128, 63 * 65536 + 4096, 31 * 2048 + 128}; const float c = x + .5f; int32_t v[3], d[3]; const uint8_t *D = DITHER[panel_row & 3];
    uint16_t *p = w->shade[row] + BORDER + x; have(w, row, x, n);
    for (int j = 0; j < 3; j++) { const int32_t a = at[j] + t->dc[j] * c; v[j] = a < 0 ? 0 : a > TOP[j] ? TOP[j] : a; d[j] = t->step[j]; }
    if (n > 1) {           // both ends are kept inside the range, what is between them is then inside too
        const float inv = 1.f / (n - 1); for (int j = 0; j < 3; j++) { const int32_t e = at[j] + t->dc[j] * (c + (n - 1)); d[j] = (int)(((e < 0 ? 0 : e > TOP[j] ? TOP[j] : e) - v[j]) * inv); }
    }
    uint32_t rb = (uint32_t)v[0] << 16 | v[2], g = v[1]; const uint32_t drb = ((uint32_t)d[0] << 16) + d[2], dg = d[1];
    for (; n; n--, x++) { PIXEL(D[x & 3]) rb += drb; g += dg; }
}
static inline int32_t within(float v, int32_t top) { const int32_t a = (int32_t)v; return a < 0 ? 0 : a > top ? top : a; }
static inline void shade_one(raster_work_t *w, const area_t *t, const float *at, int row, int panel_row, int x, float lo, float hi) {       // one pixel, with the colour of the place nearest to its middle from lo to hi
    float c = (float)x + .5f; c = c < lo ? lo : c > hi ? hi : c; const uint32_t o = DITHER[panel_row & 3][x & 3], r = (uint32_t)within(at[0] + t->dc[0] * c, 31 * 2048 + 128), g = (uint32_t)within(at[1] + t->dc[1] * c, 63 * 65536 + 4096), b = (uint32_t)within(at[2] + t->dc[2] * c, 31 * 2048 + 128);
    w->shade[row][BORDER + x] = (uint16_t)(((r + o * 120) & 0xf800) | ((g + o * 3840) >> 11 & 0x7e0) | (b + o * 120) >> 11);
}
static void veil_run(raster_work_t *w, const area_t *t, const float *at, int row, int x, int n) {
    const float a = at[3] + t->dc[3] * (x + .5f), b = a + t->dc[3] * (n - 1); const int v = a < 0 ? 0 : a > 16639 ? 16639 : (int)a, e = b < 0 ? 0 : b > 16639 ? 16639 : (int)b, d = n > 1 ? (e - v) / (n - 1) : 0; uint8_t *q = w->veil[row] + x; for (int i = 0; i < n; i++) q[i] = (v + d * i) >> 8;
}
// The first pixel from x on that shows, and the end without the hidden words there. v: a bit for each pixel that is hidden, the first at LEAD. One more on
// both sides counts too, where an edge may ask for a neighbour's colour.
static inline int visible(const uint32_t *v, int x, int *e) {
    const int a = x + LEAD - 1, b = *e + LEAD; int i = a >> 5, j = b >> 5; uint32_t m = ~v[i] & 0xffffffffu << (a & 31);
    if (i == j) { m &= 0xffffffffu >> (31 - (b & 31)); if (!m) return *e; }
    else {
        while (!m) { if (++i > j) return *e; m = ~v[i]; }
        if (i < j && !(~v[j] << (31 - (b & 31)))) { for (j--; j > i && v[j] == 0xffffffffu; j--) {} const int end = ((j + 1) << 5) - LEAD + 1; if (end < *e) *e = end; }
    }
    const int first = (i << 5) + first_bit(m) - LEAD - 1; return first > x ? first : x;
}
static inline const tref_t *tris_of(const cmd_t *k, int strip) { const unsigned at = (unsigned)(strip - k->strip); return at < k->strips ? k->tris[at] : NULL; }
// Nothing has a colour yet, and rows will get some.
static inline void have_none(raster_work_t *w, uint32_t rows) { if (w->had) { const int a = first_bit(w->had); int b = a; while (w->had >> b) b++; memset(w->have[a], 0, (size_t)(b - a) * sizeof w->have[0]); } w->had = rows; w->touched = 0; }
// The colours of a shaded shape for one strip.
static FASTMEM void shade(raster_work_t *w, const cmd_t *k, int strip, uint32_t rows) {
    const int top = strip * STRIP_ROWS;
    for (const tref_t *l = tris_of(k, strip); l; l = l->next) {
        const area_t *t = l->t; const int a = t->from < top ? top : t->from, b = t->to > top + STRIP_ROWS ? top + STRIP_ROWS : t->to; if (a >= b) continue;
        uint32_t left = rows >> (a - top) & ((2u << (b - 1 - a)) - 1);
        if (w->under) { uint32_t m = 0; for (int i = t->first; i <= t->last; i++) m |= w->more->shown[i]; left &= m >> (a - top); }         // only rows where something shows between its first and its last column
        if (!left) continue;
        const float d0 = t->dr[0], d1 = t->dr[1], d2 = t->dr[2], e0 = t->dc[0], e1 = t->dc[1], e2 = t->dc[2], b0 = t->base[0] + e0 * .5f, b1 = t->base[1] + e1 * .5f, b2 = t->base[2] + e2 * .5f;
        const bool easy = t->easy && !k->veiled; vec_shade_t v = {.step = {(int16_t)(t->step[0] * 2), (int16_t)((t->step[1] + 16) >> 5), (int16_t)(t->step[2] * 2)}};
        const int one = t->one; const bool alike = easy && t->alike; int was[4][3]; if (alike) memset(was, 0xff, sizeof was);         // was: the last four rows that were made, and their columns
        const side_t *L = t->side, *R = L + t->left;
        for (uint32_t r = (uint32_t)a; left; left >>= 1, r++) {
            if (!(left & 1)) continue;
            const float s = (float)(int)r + .5f; while (s >= L->until) L++;
            while (s >= R->until) R++;
            const float lo = L->n + L->k * s, hi = R->n + R->k * s;
            int x = lo <= 0 ? 0 : (int)(lo + .5f), e = hi >= VIEW_W ? VIEW_W : (int)(hi + .5f);
            if (x >= e) continue;
            if (w->under && (x = visible(w->under[r - top], x, &e)) >= e) continue;
            if (alike) {
                int *o = was[r & 3]; const bool same = o[2] == (int)r - 4 && o[0] <= x && o[1] >= e; o[0] = x; o[1] = e; o[2] = (int)r;
                if (same && e - x >= 16) { uint16_t *p = w->shade[r - top] + BORDER, *c = p - 4 * PANEL_W; have(w, r - top, x, e - x); copy_row(p + x, c + x, e - x); continue; }
            }
            if (easy) { shade_easy(w, &v, b0 + d0 * s, b1 + d1 * s, b2 + d2 * s, e0, e1, e2, r - top, r, x, e - x, one); continue; }
            const float at[4] = {t->base[0] + d0 * s, t->base[1] + d1 * s, t->base[2] + d2 * s, t->base[3] + t->dr[3] * s};
            shade_run(w, t, at, r - top, r, x, e - x); if (k->veiled) veil_run(w, t, at, r - top, x, e - x);
        }
    }
}
// In one row: only pixels that an area touches without their middle being inside, and that have no colour yet. The area is looked at where it comes into the row and where it
// leaves it: at the middle it may be no more than a corner, and at the edge of a strip the rest has no row beside it to take a colour from.
static SELDOM void touch(raster_work_t *w, const cmd_t *k, int strip, int row) {
    const int r = strip * STRIP_ROWS + row; uint32_t *h = w->have[row];
    for (const speck_t *o = (unsigned)(strip - k->strip) < k->strips ? k->specks[strip - k->strip] : NULL; o; o = o->next) if ((unsigned)(row - o->row) < o->rows)
        for (int j = o->col ? o->col - 1 : 0; j <= o->col + o->cols && j < VIEW_W; j++) if (!(h[j >> 5] >> (j & 31) & 1)) { h[j >> 5] |= 1u << (j & 31); w->shade[row][BORDER + j] = o->color; w->veil[row][j] = o->veil; }
    for (const tref_t *l = tris_of(k, strip); l; l = l->next) {
        const area_t *t = l->t; if (t->top >= r + 1 || t->bottom <= r) continue;
        const side_t *L = t->side, *R = L + t->left; float at_row[2], lo[2], hi[2];
        for (int end = 0; end < 2; end++) { const float s = at_row[end] = end ? t->bottom < r + 1 ? t->bottom : r + 1 : t->top > r ? t->top : r; while (s > L->until) L++;
            while (s > R->until) R++;
            lo[end] = L->n + L->k * s; hi[end] = R->n + R->k * s; }
        const int from = lo[1] < lo[0] + .5f && hi[1] > hi[0] - .5f, until = !from && lo[0] < lo[1] + .5f && hi[0] > hi[1] - .5f ? 1 : 2;       // one of them has the other in it
        for (int end = from; end < until; end++) {
            const float s = at_row[end]; if (lo[end] >= VIEW_W || hi[end] <= 0) continue;
            const int x = lo[end] < 1.5f ? 0 : (int)(lo[end] + .5f) - 1, e = hi[end] >= VIEW_W - 1 ? VIEW_W - 1 : (int)(hi[end] + .5f);       // both are pixels to colour
            for (int i = x >> 5, last = e >> 5; i <= last; i++) {
                uint32_t m = ~h[i]; if (i == x >> 5) m &= 0xffffffffu << (x & 31); if (i == last) m &= 0xffffffffu >> (31 - (e & 31));
                if (!m) continue;
                h[i] |= m; const float at[4] = {t->base[0] + t->dr[0] * s, t->base[1] + t->dr[1] * s, t->base[2] + t->dr[2] * s, t->base[3] + t->dr[3] * s};
                for (; m; m &= m - 1) { const int j = i * 32 + first_bit(m); shade_one(w, t, at, row, r, j, lo[end], hi[end]); if (k->veiled) veil_run(w, t, at, row, j, 1); }
            }
        }
    }
}
// The colour of a pixel at the edge whose middle is outside: a neighbour's.
static inline bool borrow(raster_work_t *w, int r, int x, int *row, int *col) {
#define HAS(R, X) (w->have[R][(X) >> 5] >> ((X) & 31) & 1)
    if (x + 1 < VIEW_W && HAS(r, x + 1)) { *row = r; *col = x + 1; return true; }
    if (x > 0 && HAS(r, x - 1)) { *row = r; *col = x - 1; return true; }
    if (r > 0 && HAS(r - 1, x)) { *row = r - 1; *col = x; return true; }
    if (r + 1 < STRIP_ROWS && HAS(r + 1, x)) { *row = r + 1; *col = x; return true; }
    return false;
}

static inline uint32_t clip(int v, int top) { return v < 0 ? 0 : v > top ? top : v; }

// Pixels of a shaded shape without a colour yet, in a run.
static FASTMEM __attribute__((noinline)) void gap(raster_work_t *w, const cmd_t *k, const uint16_t *p, int row, int j) {
    int a, b; if (!borrow(w, row, j, &a, &b)) { if (!(w->touched >> row & 1)) { w->touched |= 1u << row; touch(w, k, w->strip, row); } if (HAS(row, j)) return; if (!borrow(w, row, j, &a, &b)) { w->shade[row][BORDER + j] = p[j]; w->veil[row][j] = 0; w->have[row][j >> 5] |= 1u << (j & 31); return; } }
    w->shade[row][BORDER + j] = w->shade[a][BORDER + b]; w->veil[row][j] = w->veil[a][b];
}
static inline FASTMEM void gaps(raster_work_t *w, const cmd_t *k, const uint16_t *p, int row, int x, int e) {
    for (int i = x >> 5, last = (e - 1) >> 5; i <= last; i++) {
        uint32_t m = ~w->have[row][i]; if (i == x >> 5) m &= 0xffffffffu << (x & 31); if (i == last) m &= 0xffffffffu >> (31 - ((e - 1) & 31));
        while (m) { const int z = first_bit(m); m &= m - 1; gap(w, k, p, row, i * 32 + z); }
    }
}
// Everything that is not plain colour on the picture: masks, blends other than alpha, shaded shapes. cov: 1 to 64.
static FASTMEM void bare(raster_work_t *w, const cmd_t *k, uint16_t *p, int row, int x, int e, uint32_t cov) {
    if (k->kind == K_FLAT) {
        const uint32_t a = (cov * k->alpha + 32) >> 6; if (!a) return;
        if (a == 64) { fill(p + x, e - x, k->color); return; }
        if (e - x >= 16) { const vec_blend_t v = vec_blend_make(k->color, a); for (; (x + BORDER) & 7; x++) p[x] = mix(p[x], k->color, a); const int n = (e - x) >> 3; vec_blend(p + x, n, &v); x += n * 8; }
        for (; x < e; x++) p[x] = mix(p[x], k->color, a);
    } else if (k->kind == K_TABLE) {
        const uint16_t *t = k->table;
        for (; x < e; x++) { const uint32_t d = p[x], s = k->logic ? (d & k->keep) ^ k->color : (uint32_t)(t[d >> 11] | t[32 + (d >> 5 & 63)] | t[96 + (d & 31)]); p[x] = cov == 64 ? s : mix(d, s, cov); }
    } else {
        const uint16_t *c = w->shade[row] + BORDER; const uint8_t *veil = k->veiled ? w->veil[row] : NULL;
        gaps(w, k, p, row, x, e);
        const uint32_t all = k->mode >= 3 ? cov : (cov * k->alpha + 32) >> 6;
        if (!veil && !k->mode && all == 64) { copy_row(p + x, c + x, e - x); return; }
        if (!veil && k->mode == 1 && e - x >= 3) { const vec_add_t v = vec_add_make(all); vec_add_part(p - BORDER, c - BORDER, x + BORDER, e - x, &v); return; }
        if (!veil && e - x >= 8 && (!k->mode || (k->mode == 4 && all == 64))) {
#define EACH(ONE, MANY) for (; x < e && (x + BORDER) & 7; x++) ONE; const int n = (e - x) >> 3; if (n > 0) { MANY; x += n * 8; } for (; x < e; x++) ONE; return;
            if (k->mode == 4) { vec_mul_part(p - BORDER, c - BORDER, x + BORDER, e - x); return; }
            EACH(p[x] = mix(p[x], c[x], all), const vec_mix_t v = vec_mix_make(all); vec_mix(p + x, c + x, n, &v))
        }
        for (; x < e; x++) {
            uint32_t a = veil ? k->mode >= 3 ? cov : (veil[x] * cov + 32) >> 6 : all, d = p[x], s = c[x]; if (!a) continue;
            if (k->mode == 1) { p[x] = vec_add1(d, s, a); continue; }
            if (k->mode == 2) { p[x] = clip((int)(d >> 11) - (int)(((s >> 11) * a + 32) >> 6), 31) << 11 | clip((int)(d >> 5 & 63) - (int)(((s >> 5 & 63) * a + 32) >> 6), 63) << 5 | clip((int)(d & 31) - (int)(((s & 31) * a + 32) >> 6), 31); continue; }
            if (k->mode == 3) s = clip((int)(s >> 11) - (int)(d >> 11), 31) << 11 | clip((int)(s >> 5 & 63) - (int)(d >> 5 & 63), 63) << 5 | clip((int)(s & 31) - (int)(d & 31), 31);
            if (k->mode == 4) s = vec_mul1(d, s);
            p[x] = a == 64 ? s : mix(d, s, a);
        }
    }
}
static FASTMEM void span(raster_work_t *w, const cmd_t *k, uint16_t *p, int row, int x, int e, uint32_t cov) {
    if (k->mask_write) { uint8_t *m = w->mask[row]; if (cov == 64) memset(m + x, 64, e - x); else for (; x < e; x++) if (m[x] < cov) m[x] = cov; return; }
    if (!(k->mask_read && w->masked)) { bare(w, k, p, row, x, e, cov); return; }
    for (const uint8_t *m = w->mask[row]; x < e;) {         // pieces with the same mask: mostly none or all
        const uint32_t v = m[x]; int y = x + 1; while (y < e && y & 3 && m[y] == v) y++;
        if (!(y & 3)) { const uint32_t four = v * 0x01010101u; while (y + 4 <= e && *(const uint32_t *)(m + y) == four) y += 4; while (y < e && m[y] == v) y++; }
        const uint32_t a = (v * cov + 32) >> 6; if (a) bare(w, k, p, row, x, y, a);
        x = y;
    }
}

enum { FLAT, LOGIC, SHADED, OTHER, CLEAN, FLIP, MIXED };          // with alpha 64 known when it is compiled, FLAT is the way of a plain opaque colour
static inline __attribute__((always_inline)) void paint(raster_work_t *w, const cmd_t *k, uint16_t *p, int r, int x, int e, uint32_t cov, int how, uint32_t color, uint32_t alpha) {
    if (how == OTHER) { span(w, k, p, r, x, e, cov); return; }
    if (how == SHADED) {
        const uint16_t *c = w->shade[r] + BORDER; const uint32_t a = alpha == 64 ? cov : (cov * alpha + 32) >> 6;
        if (e - x == 1) { if (!HAS(r, x)) gaps(w, k, p, r, x, e); p[x] = mix(p[x], c[x], a); return; }
        gaps(w, k, p, r, x, e); if (a == 64) { copy_row(p + x, c + x, e - x); return; }
        if (e - x >= 16) { const vec_mix_t v = vec_mix_make(a); for (; (x + BORDER) & 7; x++) p[x] = mix(p[x], c[x], a); const int m = (e - x) >> 3; vec_mix(p + x, c + x, m, &v); x += m * 8; }
        for (; x < e; x++) p[x] = mix(p[x], c[x], a);
        return;
    }
    if (how == FLIP) {
        if (cov == 256) { uint16_t *d = p + x; int n = e - x; if (((uintptr_t)d & 2)) { *d = ~*d; d++; n--; } uint32_t *q = (uint32_t *)d; for (; n >= 2; n -= 2, q++) *q = ~*q; if (n) *(uint16_t *)q = ~*(uint16_t *)q; }
        else { uint16_t *f = w->shade[r] + BORDER; for (; x < e; x++) { const uint32_t o = f[x]; f[x] = o + cov - (o * cov >> 7); } }
        return;
    }
    if (how == CLEAN) {          // a full channel added where that channel is still empty
        if (e - x == 1) p[x] |= w->part[cov]; else for (const uint32_t c = cov == 64 ? color : w->part[cov]; x < e; x++) p[x] |= c;
        return;
    }
    if (how == LOGIC) {          // here alpha is what is kept
        if (cov == 64) {
            if ((uintptr_t)(p + x) & 2) { p[x] = (p[x] & alpha) ^ color; x++; }
            const uint32_t c = color * 0x10001u, m = alpha * 0x10001u; uint32_t *d = (uint32_t *)(p + x); int n = e - x; for (; n >= 8; n -= 8, d += 4) { d[0] = (d[0] & m) ^ c; d[1] = (d[1] & m) ^ c; d[2] = (d[2] & m) ^ c; d[3] = (d[3] & m) ^ c; }
            for (; n >= 2; n -= 2, d++) *d = (*d & m) ^ c;
            if (n) *(uint16_t *)d = (*(uint16_t *)d & alpha) ^ color;
        } else for (; x < e; x++) { uint32_t d = p[x]; p[x] = mix(d, (d & alpha) ^ color, cov); }
        return;
    }
    uint32_t a = alpha == 64 ? cov : (cov * alpha + 32) >> 6;
    if (a == 64) { if (e - x == 1) p[x] = color; else fill(p + x, e - x, color); return; }
    if (e - x >= 32) { const vec_blend_t v = vec_blend_make(color, a); for (; (x + BORDER) & 7; x++) p[x] = mix(p[x], color, a); const int m = (e - x) >> 3; vec_blend(p + x, m, &v); x += m * 8; }
    const uint32_t n = 64 - a, rb = (color & 0xf81f) * a + 0x10010, g = (color & 0x7e0) * a + 0x400; for (uint16_t *d = p + x, *end = p + e; d < end; d++) *d = blend(*d, n, rb, g);
}
// One pixel; cov may be 0.
static inline __attribute__((always_inline)) void dot(raster_work_t *w, const cmd_t *k, uint16_t *p, int r, int x, uint32_t cov, int how, uint32_t color, uint32_t alpha) {
    if (how == FLIP) { uint16_t *f = w->shade[r] + BORDER; const uint32_t o = f[x]; f[x] = o + cov - (o * cov >> 7); return; }
    if (!cov) return;
    if (how == FLAT) { const uint32_t a = alpha == 64 ? cov : (cov * alpha + 32) >> 6; p[x] = mix(p[x], color, a); return; }
    if (how == LOGIC) { const uint32_t d = p[x]; p[x] = mix(d, (d & alpha) ^ color, cov); return; }
    paint(w, k, p, r, x, x + 1, cov, how, color, alpha);
}
// The runs of the shape in hand.
static inline __attribute__((always_inline)) void rows_of(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out, int how, bool solid) {
    const uint32_t color = k->color, alpha = solid ? 64 : how == LOGIC ? k->keep : k->alpha; enum { TAIL = VIEW_W & 31 };
#define PUT(x, e) paint(w, k, p, r, x, e, cov, how, color, alpha);
#define COVER (how == FLIP ? (((uint32_t)(sum < 0 ? -sum : sum) + FULL / 512) / (FULL / 256)) : (((uint32_t)(sum < 0 ? -sum : sum) + FULL / 128) / (FULL / 64)))
    const uint16_t *const part = how == CLEAN ? w->part : NULL;
    const int first = w->left < 128 ? 0 : (w->left - 128) >> 12; int until = ((w->right + 384) >> 12) + 1; if (until > WORDS) until = WORDS;      // a cell of room for the rounding
    w->left = VIEW_W * 128; w->right = 0; w->cross = 0;
    for (int r = 0; rows; rows >>= 1, r++) {
        if (!(rows & 1)) continue;
        int from = 0, sum = 0; uint32_t cov = 0; uint16_t *p = out + r * PANEL_W + BORDER; int16_t *acc = w->acc[r] + LEAD; uint32_t *mark = w->mark[r], carry = 0;
        for (int i = first; i < until; i++) {
            const uint32_t one = mark[i]; uint32_t m = one | one << 1 | carry; carry = one >> 31; if (!m) continue;
            mark[i] = 0; int x = i * 32; if (i == WORDS - 1) { acc[VIEW_W] = acc[VIEW_W + 1] = 0; m &= (1u << TAIL) - 1; }     // two cells more than there are pixels
            while (m) {
                if (!(m & 1)) { const int z = first_bit(m); m >>= z; x += z; }
                if (cov && x > from) PUT(from, x)
                int16_t *c = acc + x;           // cells side by side: a pixel each, and the last one begins what comes after it
                if (how == CLEAN) {
                    const uint32_t rest = ~m; const int n = rest ? first_bit(rest) : 32; m = rest ? m >> n : 0; int16_t *const last = c + n - 1;
                    sum += FULL / 128; for (uint16_t *d = p + x; c < last; c++, d++) { sum += *c; *c = 0; *d |= *(const uint16_t *)((const char *)part + ((uint32_t)sum / (FULL / 128) & 1022)); } sum -= FULL / 128;
                    sum += *c; *c = 0; cov = COVER; if (cov > 64) cov = 64;
                    from = c - acc; x = from + 1; continue;
                }
                for (;; c++) {
                    const int s = *c; *c = 0; sum += s; cov = COVER; if (cov > (how == FLIP ? 256 : 64)) cov = how == FLIP ? 256 : 64;
                    m >>= 1; x++; if (!(m & 1)) break;
                    dot(w, k, p, r, x - 1, cov, how, color, alpha);
                }
                from = x - 1;
            }
        }
        if (cov && from < VIEW_W) PUT(from, VIEW_W)
    }
#undef PUT
#undef COVER
}
static SELDOM void rows_flat(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_of(w, k, rows, out, FLAT, false); }
static FASTMEM __attribute__((noinline)) void rows_solid(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_of(w, k, rows, out, FLAT, true); }
// Rows of a dense shape, from the first block of eight that it touched to the last one, or to the end where it is open on that side; the last pixel is alone in its block.
enum { LAST = (LEAD + VIEW_W) / 8 };
_Static_assert(BORDER % 8 == LEAD && (LEAD + VIEW_W) % 8 == 1, "one pixel is left for the last block");
// The first block, at most the one before the last: a shape may touch nothing but the last column, and the loops of the vector functions need one block at the least.
static inline int first_block(const raster_work_t *w) { const int b = w->left < 128 ? 0 : ((w->left >> 7) - 1 + LEAD) >> 3; return b < LAST ? b : LAST - 1; }
#define DENSE_ROWS(place, some, others, one) { \
    const int from = first_block(w); int until = ((w->right >> 7) + 2 + LEAD) / 8 + 1; if (until > LAST) until = LAST; w->left = VIEW_W * 128; w->right = 0; w->cross = 0; w->dense = false; \
    for (int r = 0; rows; rows >>= 1, r++) { \
        if (!(rows & 1)) continue; \
        int16_t *c = w->acc[r]; uint16_t *p = place; int sum = some; if (sum && until < LAST) sum = others; \
        c += LAST * 8; p += LAST * 8; sum = (int16_t)(sum + c[0]); one; c[0] = c[1] = c[2] = 0; \
    } }
// A table for each channel: the colour by the area under the edges, up to four times a whole pixel in both directions.
static FASTMEM void rows_clean(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) {
    const int n = k->color & 0xf800 ? 0 : k->color & 0x7e0 ? 1 : 2; uint16_t *const t = w->more->part[n]; w->part = t;
    if (w->more->tint[n] != k->color) { w->more->tint[n] = k->color; for (int i = 0; i <= 256; i++) t[i & 511] = t[-i & 511] = mix(0, k->color, i < 64 ? i : 64); }
    if (!w->dense) { rows_of(w, k, rows, out, CLEAN, false); return; }
    const vec_cover_t v = vec_cover_make(n);
    DENSE_ROWS(out + r * PANEL_W + BORDER - LEAD, vec_cover(p + from * 8, c + from * 8, until - from, 0, &v), vec_cover(p + until * 8, c + until * 8, LAST - until, sum, &v), *p |= t[(sum + FULL / 128) / (FULL / 64) & 511])
}
// Dense shapes that make the mask or are drawn through it: first the area of each pixel, of 64, then runs of the same area.
static inline bool through_mask(const raster_work_t *w, const cmd_t *k) { return k->kind == K_FLAT && (k->mask_write || (k->mask_read && w->masked && k->alpha == 64)); }
static FASTMEM void by_mask(raster_work_t *w, const cmd_t *k, uint16_t *p, int row, const uint16_t *c, int x) {
    uint8_t *m = w->mask[row]; const uint32_t color = k->color;
    while (x < VIEW_W) {
        const uint32_t v = c[x]; int e = x + 1;
        if (e < VIEW_W && c[e] == v) { const uint32_t two = v * 0x10001u; e++; if (!((uintptr_t)(c + e) & 2)) {} else if (e < VIEW_W && c[e] == v) e++; else goto run; while (e + 2 <= VIEW_W && *(const uint32_t *)(c + e) == two) e += 2; if (e < VIEW_W && c[e] == v) e++; }
    run:
        if (v) { if (e - x > 2) span(w, k, p, row, x, e, v); else for (int i = x; i < e; i++) { if (k->mask_write) { if (m[i] < v) m[i] = (uint8_t)v; } else { const uint32_t a = (m[i] * v + 32) >> 6; if (a) p[i] = mix(p[i], color, a); } } }
        x = e;
    }
}
static FASTMEM void rows_masked(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) {
    static const vec_cover_t v = {{FULL / 128, FULL, 1, 127}, 5}; const uint32_t all = rows; const int left = w->left < 128 ? 0 : (w->left >> 7) - 1;
    for (uint32_t r = rows; r; r &= r - 1) memset(w->shade[first_bit(r)], 0, sizeof w->shade[0]);
    DENSE_ROWS(w->shade[r] + BORDER - LEAD, vec_cover(p + from * 8, c + from * 8, until - from, 0, &v), vec_cover(p + until * 8, c + until * 8, LAST - until, sum, &v), { const int a = ((sum < 0 ? -sum : sum) + FULL / 128) / (FULL / 64); *p = (uint16_t)(a > 64 ? 64 : a); })
    for (uint32_t r = all; r; r &= r - 1) { const int row = first_bit(r); by_mask(w, k, out + row * PANEL_W + BORDER, row, w->shade[row] + BORDER, left); }
}
static FASTMEM void rows_logic(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_of(w, k, rows, out, LOGIC, false); }
static SELDOM void rows_shaded(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_of(w, k, rows, out, SHADED, false); }
static FASTMEM void rows_other(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_of(w, k, rows, out, OTHER, false); }

// White shapes that turn each pixel into its opposite: any number of them after each other, in any order, make one.
// Whole pixels are turned at once, parts of pixels are gathered in the buffer of the shaded shapes.
static inline bool flips(const raster_work_t *w, const cmd_t *k) { return k->kind == K_TABLE && k->logic && k->keep == 0xffff && k->color == 0xffff && !k->mask_write && !(k->mask_read && w->masked); }
static FASTMEM void rows_flip(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) {
    if (!w->dense) { rows_of(w, k, rows, out, FLIP, false); return; }
    DENSE_ROWS(w->shade[r] + BORDER - LEAD, vec_turn(p + from * 8, c + from * 8, until - from, 0), vec_turn(p + until * 8, c + until * 8, LAST - until, sum), *p = vec_turn1(*p, sum))
}
static SELDOM void flush(raster_work_t *w, uint16_t *out) { for (int r = 0; w->flips; w->flips >>= 1, r++) if (w->flips & 1) vec_flip(out + r * PANEL_W + w->flip_left * 8, w->shade[r] + w->flip_left * 8, w->flip_right - w->flip_left); }

// Is it one full channel, added where that channel is empty yet?
static inline bool clean(const raster_work_t *w, const cmd_t *k) { return k->kind == K_TABLE && k->logic && k->mode == 1 && !k->mask_write && !(k->mask_read && w->masked) && !(w->filled & k->color); }
// Colours for the pixels at the edges of a shaded shape, from beside them. What has nobody beside it and is a part of the shape takes the longer way.
static inline FASTMEM void beside(raster_work_t *w, const cmd_t *k, const uint16_t *p, int row, int first, int until) {
    static const uint32_t nobody[WORDS]; uint16_t *c = w->shade[row] + BORDER; const uint32_t *h = w->have[row], *over = row ? h - WORDS : nobody, *under = row < STRIP_ROWS - 1 ? h + WORDS : nobody; uint32_t *mark = w->mark[row]; const uint16_t *v = w->part_of + LEAD; uint32_t before = first ? h[first - 1] >> 31 : 0, carry = 0;
    for (int i = first; i < until; i++) {
        const uint32_t here = h[i], none = ~here, right = here >> 1 | (i < WORDS - 1 ? h[i + 1] << 31 : 0), left = here << 1 | before, one = mark[i], edge = one | one << 1 | carry; before = here >> 31; carry = one >> 31; mark[i] = 0;
        uint16_t *const d = c + i * 32;
        for (uint32_t m = none & right; m; m &= m - 1) { uint16_t *const z = d + first_bit(m); z[0] = z[1]; }
        for (uint32_t m = none & left & ~right; m; m &= m - 1) { uint16_t *const z = d + first_bit(m); z[0] = z[-1]; }
        uint32_t m = none & edge & ~left & ~right; if (!m) continue;
        bool alone = w->touched >> row & 1; for (uint32_t u = m & ~(over[i] | under[i]); u && !alone; u &= u - 1) { const int x = i * 32 + first_bit(u); alone = x < VIEW_W && v[x]; }
        if (alone) { for (; m; m &= m - 1) { const int x = i * 32 + first_bit(m); if (x < VIEW_W && v[x] && !HAS(row, x)) gap(w, k, p, row, x); } continue; }
        for (uint32_t u = m & over[i]; u; u &= u - 1) { uint16_t *const z = d + first_bit(u); z[0] = z[-PANEL_W]; }
        for (uint32_t u = m & ~over[i] & under[i]; u; u &= u - 1) { uint16_t *const z = d + first_bit(u); z[0] = z[PANEL_W]; }
    }
}
// Is a shape quicker by eight? Not one with less than an edge and a half in a row (a sliver, or open at the right side), and not one with more than so many blocks
// of eight pixels for each edge: the runs between its edges are long, and those are quick, a plain copy most of all.
static inline bool narrow(const raster_work_t *w, uint32_t rows, int blocks) { int n = 0; for (; rows; rows &= rows - 1) n += 256; return w->cross * 2 >= n * 3 && (((w->right - w->left) >> 10) + 1) * n < w->cross * blocks; }
// Shaded shapes, mixed or added: how much of each pixel of a row first, then all its pixels by eight. Many of these shapes have twenty edges in a row, and one by one their pixels took far longer.
static inline __attribute__((always_inline)) void rows_by_part(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out, bool add) {
    const uint16_t area[3] = {FULL / 128, FULL, k->alpha}; const int from = first_block(w); int until = ((w->right >> 7) + 2 + LEAD) / 8 + 1; if (until > LAST) until = LAST;
    const int first = w->left < 128 ? 0 : (w->left - 128) >> 12; int last = ((w->right + 384) >> 12) + 1; if (last > WORDS) last = WORDS;
    w->left = VIEW_W * 128; w->right = 0; w->cross = 0; uint16_t *const v = w->part_of;
    for (int r = 0; rows; rows >>= 1, r++) {
        if (!(rows & 1)) continue;
        int16_t *c = w->acc[r]; uint16_t *p = out + r * PANEL_W + BORDER - LEAD; int end = until, sum = vec_area(v + from * 8, c + from * 8, until - from, 0, area);
        if (sum && until < LAST) { sum = vec_area(v + until * 8, c + until * 8, LAST - until, sum, area); end = LAST; }
        int a = 0; if (end == LAST) { c += LAST * 8; sum = (int16_t)(sum + c[0]); c[0] = c[1] = c[2] = 0; a = (sum < 0 ? -sum : sum) + FULL / 128; if (a > FULL) a = FULL; a = a * k->alpha >> 11; v[LAST * 8] = (uint16_t)a; }
        beside(w, k, p + LEAD, r, first, last); const uint16_t *s = w->shade[r] + BORDER - LEAD;
        if (add) vec_add_by(p + from * 8, s + from * 8, v + from * 8, end - from); else vec_mix_by(p + from * 8, s + from * 8, v + from * 8, end - from);
        if (a) { uint16_t *const d = p + LAST * 8; const uint32_t o = s[LAST * 8]; *d = add ? vec_add1(*d, o, (uint32_t)a) : mix(*d, o, (uint32_t)a); }
    }
}
_Static_assert(FULL == 2048, "the shift by 11 above");
static FASTMEM __attribute__((noinline)) void parts_shaded(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_by_part(w, k, rows, out, false); }
static FASTMEM __attribute__((noinline)) void parts_added(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_by_part(w, k, rows, out, true); }
static inline bool one_channel(uint32_t c) { return c == 0xf800 || c == 0x7e0 || c == 0x1f; }
static FASTMEM void resolve(const raster_t *q, raster_work_t *w, int cmd, int strip, uint16_t *out) {
    const cmd_t *k = &q->cmd[cmd];
    uint32_t rows = w->rows; w->rows = 0; if (!rows) return;
    if (flips(w, k)) { const int a = (w->left < 128 ? 0 : (w->left >> 7) - 1) + BORDER, b = (w->right >> 7) + 2 + BORDER; if (!w->flips) { w->flip_left = PANEL_W / 8; w->flip_right = 0; }
        if (a >> 3 < w->flip_left) w->flip_left = a >> 3;
        if ((b >> 3) + 1 > w->flip_right) w->flip_right = (b >> 3) + 1 > PANEL_W / 8 ? PANEL_W / 8 : (b >> 3) + 1;
        for (uint32_t r = rows & ~w->flips; r; r &= r - 1) memset(w->shade[first_bit(r)], 0, sizeof w->shade[0]);
        w->flips |= rows; w->filled = 0xffff; rows_flip(w, k, rows, out); return;
    }
    flush(w, out);
    if (k->kind == K_SHADED) { have_none(w, rows); w->strip = strip; shade(w, k, strip, rows); }
    const bool masks = k->mask_write || (k->mask_read && w->masked), pure_add = clean(w, k);
    if (!k->mask_write) w->filled |= k->kind == K_TABLE && k->mode == 1 ? k->color : 0xffff;
    if (pure_add) rows_clean(w, k, rows, out); else if (w->dense) rows_masked(w, k, rows, out); else if (k->kind == K_FLAT && !masks) { if (k->alpha == 64) rows_solid(w, k, rows, out); else rows_flat(w, k, rows, out); } else if (k->kind == K_TABLE && k->logic && !masks) rows_logic(w, k, rows, out); else if (k->kind == K_SHADED && !k->mode && !k->veiled && !masks) (narrow(w, rows, k->alpha == 64 ? 2 : 6) ? parts_shaded : rows_shaded)(w, k, rows, out); else if (k->kind == K_SHADED && k->mode == 1 && !k->veiled && !masks) parts_added(w, k, rows, out); else rows_other(w, k, rows, out);
}

// ---- the way by a list ----
// The list has two bits for each pixel of a shape: is it covered whole, is it covered in part? Bit 0 is LEAD pixels before the first one, so that each byte is a
// block of eight pixels for the vector instructions. Each row begins with a word that says where it is; then come the two words for each 32 pixels. How much
// of each pixel is covered in part, of 64, is at the end of the list, backwards.
#define ROW_AT(row, first, count, amounts) ((uint32_t)(row) | (uint32_t)(first) << 4 | (uint32_t)(count) << 8 | (uint32_t)(amounts) << 16)
enum { LAST_BITS = (1 << ((LEAD + VIEW_W) & 31)) - 1 };
_Static_assert((LEAD + VIEW_W) / 32 == WORDS - 1, "the last pixel is in the last word");
static inline uint8_t *put_amounts(uint8_t *a, int n, uint32_t cov) { for (; n; n--) { *--a = (uint8_t)cov; __asm__ volatile(""); } return a; }       // mostly one or two: a call of memset would take longer
static FASTMEM __attribute__((noinline)) void note(raster_work_t *w) {             // the shape in hand to the end of the list
    uint32_t rows = w->rows; w->rows = 0; if (!rows) return;
    uint32_t *l = w->more->list + w->used; uint8_t *const bottom = (uint8_t *)(w->more->list + LIST), *a = bottom - w->amounts;
    const int first = w->left < 128 ? 0 : ((w->left >> 7) - 1 + LEAD) >> 5; int until = (((w->right >> 7) + 3 + LEAD) >> 5) + 1; if (until > WORDS) until = WORDS;
    w->left = VIEW_W * 128; w->right = 0; w->cross = 0;
    for (int r = 0; rows; rows >>= 1, r++) {
        if (!(rows & 1)) continue;
        if (w->full || (uint8_t *)(l + 1 + 2 * WORDS) + VIEW_W + 32 > a) { w->full = true; memset(w->acc[r], 0, sizeof w->acc[r]); memset(w->mark[r], 0, sizeof w->mark[r]); continue; }
        uint32_t *const head = l++, *mark = w->mark[r], full = 0, before = 0; const int from = bottom - a; int sum = 0, part = 0, i = first; bool after = false; if (i) { before = mark[i - 1]; mark[i - 1] = 0; }
        int16_t *c = w->acc[r] + i * 32;
#define CELL(x) sum += c[x]; c[x] = 0; const uint32_t cov = ((uint32_t)(sum < 0 ? -sum : sum) + FULL / 128) / (FULL / 64);
        // The cell after a marked one, which is not marked itself: what it says goes for all pixels up to the next mark. Seldom are they covered in part.
#define SETTLE(x) { CELL(x) if (cov - 1 < 63) { const int n = one ? first_bit(one) - (x) : 32 - (x); q |= (0xffffffffu >> (32 - n)) << (x); a = put_amounts(a, n, cov); if (!one) part = (int)cov; } else if (cov) { f |= 0xffffffffu << (x); full = 0xffffffffu; } }
        for (; i < until; i++, l += 2, c += 32) {
            const uint32_t here = mark[i]; uint32_t one = here << LEAD | before >> (32 - LEAD), q = one, f = full; before = here;
            if (!one && !after && !part) { mark[i] = 0; l[0] = f; l[1] = 0; continue; }
            mark[i] = 0; if (part && !(one & 1)) { const int n = one ? first_bit(one) : 32; q |= 0xffffffffu >> (32 - n); a = put_amounts(a, n, (uint32_t)part); }
            if (one) part = 0;
            if (after && !(one & 1)) SETTLE(0)
            after = false;
            while (one) {
                const int x = first_bit(one); one &= one - 1;
                { CELL(x) f &= ~(full << x); full = 0; if (cov - 1 < 63) *--a = (uint8_t)cov; else { q ^= 1u << x; if (cov) { f |= 1u << x; } } }
                if (x == 31) { after = true; break; }
                if (!(one >> x & 2)) SETTLE(x + 1)
            }
            l[0] = f; l[1] = q;
        }
#undef SETTLE
#undef CELL
        if (full || part) for (; i < WORDS; i++, l += 2) { l[0] = full; l[1] = part ? 0xffffffffu : 0; for (int j = part ? 32 : 0; j; j--) *--a = (uint8_t)part; }
        if (i == WORDS) { l[-2] &= LAST_BITS; l[-1] &= LAST_BITS; }
        *head = ROW_AT(r, first, i - first, from);
    }
    w->used = l - w->more->list; w->amounts = bottom - a;
}
#define ROW_OF(l) const uint32_t head_ = *l++; const int row = head_ & 15, first = head_ >> 4 & 15, count = head_ >> 8 & 31; const uint8_t *a = (const uint8_t *)(w->more->list + LIST) - (head_ >> 16); (void)row; (void)first; (void)count; (void)a;
static inline int bits_in(uint32_t v) { v -= v >> 1 & 0x55555555; v = (v & 0x33333333) + (v >> 2 & 0x33333333); return ((v + (v >> 4)) & 0x0f0f0f0f) * 0x01010101u >> 24; }
// What shows of a shape, from its bits, 32 pixels at a time: opaque ones of one colour (how: FLAT), opaque shaded ones (SHADED) and those of both kinds that one sees
// through (MIXED). All others go by runs. A pixel at an edge is loaded after the vector store beside it, but that one left it as it was: an old value is right too.
// MIXED: a shape of one colour has a row of that colour in the first row of the buffer of the shaded shapes.
static inline __attribute__((always_inline)) void play_solid(raster_work_t *w, const cmd_t *k, const uint32_t *l, const uint32_t *end, uint16_t *out, int how) {
    const uint32_t color = k->color, rb = color & 0xf81f, g = color & 0x7e0; const uint16_t flat = k->color; const vec_mix_t two = vec_mix_make(k->alpha); const bool plain = how == MIXED && k->kind == K_FLAT;
    while (l < end) {
        ROW_OF(l) uint16_t *const p = out + row * PANEL_W + BORDER - LEAD, *const c = w->shade[plain ? 0 : row] + BORDER - LEAD; const uint32_t *const cover = w->more->cover[row], *const have = w->have[row];
        for (int i = first; i < first + count; i++, l += 2) {
            const uint32_t hid = cover[i], f = how == MIXED ? l[0] & ~hid : l[0], q = l[1]; uint32_t m = q & ~hid; if (!(f | m)) { if (q) a -= bits_in(q); continue; }
            uint16_t *const d = p + i * 32; const uint16_t *const s = c + i * 32; const uint32_t there = how == FLAT ? 0 : have[i] << LEAD | (i ? have[i - 1] >> (32 - LEAD) : 0);
            if (f) {
                if (how != FLAT) for (uint32_t n = f & ~there; n; n &= n - 1) gap(w, k, p + LEAD, row, i * 32 + first_bit(n) - LEAD);
                if (how == MIXED) { if (f == 0xffffffffu) vec_mix(d, s, 4, &two); else vec_mix_some(d, s, f, &two); }
                else if ((f | hid) == 0xffffffffu) { if (how == FLAT) vec_fill(d, 4, flat); else vec_copy(d, s, 4); } else { if (how == FLAT) vec_fill_some(d, flat, l); else vec_copy_some(d, s, l); }
            }
            if (!m) { if (q) a -= bits_in(q); continue; }
            for (uint32_t n = q; n; n &= n - 1) {
                const uint32_t v = *--a; const int x = first_bit(n); if (!(m >> x & 1)) continue;
                if (how == FLAT) { d[x] = blend(d[x], 64 - v, rb * v + 0x10010, g * v + 0x400); continue; }
                const uint32_t near = there >> x; uint32_t t;
                if (near & 1) t = s[x]; else if (near & 2) t = s[x + 1]; else if (x && x < 31 && there >> (x - 1) & 1) t = s[x - 1]; else { gap(w, k, p + LEAD, row, i * 32 + x - LEAD); t = s[x]; }
                d[x] = mix(d[x], t, how == MIXED ? (v * k->alpha + 32) >> 6 : v);
            }
        }
    }
}
static FASTMEM __attribute__((noinline)) void solid_flat(raster_work_t *w, const cmd_t *k, const uint32_t *l, const uint32_t *end, uint16_t *out) { play_solid(w, k, l, end, out, FLAT); }
static FASTMEM __attribute__((noinline)) void solid_shaded(raster_work_t *w, const cmd_t *k, const uint32_t *l, const uint32_t *end, uint16_t *out) { play_solid(w, k, l, end, out, SHADED); }
static FASTMEM __attribute__((noinline)) void mixed(raster_work_t *w, const cmd_t *k, const uint32_t *l, const uint32_t *end, uint16_t *out) { play_solid(w, k, l, end, out, MIXED); }
static SELDOM void by_runs(raster_work_t *w, const cmd_t *k, const uint32_t *l, const uint32_t *end, uint16_t *out) {
    const bool all = k->mask_write;       // what is hidden counts for the mask
    while (l < end) {
        ROW_OF(l) uint16_t *const p = out + row * PANEL_W + BORDER; const uint32_t *const cover = w->more->cover[row]; int from = 0; uint32_t runs = 0;       // all bits if a run goes on
        for (int i = first; i < first + count; i++, l += 2) {
            const uint32_t show = all ? 0xffffffffu : ~cover[i], f = l[0] & show; if (f == runs && !l[1]) continue;
            const int x = i * 32 - LEAD;
            // where runs of whole pixels begin and end; one may go on in the next word
            for (uint32_t m = f ^ (f << 1 | (runs & 1)); m; m &= m - 1) { const int z = x + first_bit(m); if (!runs) from = z; else span(w, k, p, row, from, z, 64); runs = ~runs; }
            for (uint32_t n = l[1]; n; n &= n - 1) { const uint32_t v = *--a; if (!(show & n & -n)) continue; const int z = x + first_bit(n); span(w, k, p, row, z, z + 1, v); }
        }
        if (runs) span(w, k, p, row, from, (first + count) * 32 - LEAD < VIEW_W ? (first + count) * 32 - LEAD : VIEW_W, 64);
    }
}

static inline bool opaque(const cmd_t *c) { return !c->nothing && !c->mode && !c->mask_write && !c->mask_read && !c->veiled && c->alpha == 64; }
// The last shape that covers the whole strip and lets nothing through: only pieces down the whole left side.
// layers: is there a shaded shape after that one with an opaque one after it?
static FASTMEM int hidden(const raster_t *q, int strip, bool *layers) {
    int found = -1, shaded = -1, last = -1;
    for (int i = 0; i < RASTER_PARTS; i++) {
        int cmd = -1, sum = 0; bool whole = false;
        for (const chunk_t *k = q->part[i].first[strip]; k; k = k->next)
            for (const piece_t *p = k->p, *e = p + k->count; p < e; p++) {
                if (p->r0 == p->r1) { if (whole && sum) { found = cmd; shaded = -1; } cmd = p->c0; const cmd_t *c = &q->cmd[cmd]; sum = 0; whole = opaque(c); if (whole && c->large) last = cmd; if (shaded < 0 && c->kind == K_SHADED && c->large && !c->nothing) shaded = cmd; continue; }
                if (p->c0 | p->c1) whole = false; else if (p->r0 == 0 && p->r1 == STRIP_ROWS * 256) sum++; else if (p->r1 == 0 && p->r0 == STRIP_ROWS * 256) sum--; else whole = false;
            }
        if (whole && sum) { found = cmd; shaded = -1; }
    }
    *layers = shaded >= 0 && last > shaded; return found;
}
typedef struct { const raster_t *q; int strip, first; bool black, empty; } walk_t;       // empty: the mask was cleared, and nothing was drawn in it since
// Is there nothing to do for this shape? Under one that covers the strip, through a mask that is empty, or darkening what is black already.
static inline bool idle(walk_t *w, int cmd) {
    const cmd_t *c = &w->q->cmd[cmd]; if (c->clear) w->empty = true; if (c->mask_write && !c->nothing) w->empty = false;
    const bool skip = c->nothing || (w->empty && c->mask_read) || (cmd < w->first && !c->mask_write) || (w->black && (c->mode == 2 || c->mode == 4));
    if (!skip && !c->mask_write && (c->kind != K_FLAT || c->color)) w->black = false;
    return skip;
}
// The strip by a list; false: it did not fit, and nothing was drawn.
static FASTMEM bool layered(walk_t walk, raster_work_t *w, uint16_t *out) {
    enum { MOST = 96 }; struct { int16_t cmd, from, to; uint16_t rows, near; } at[MOST]; int n = 0; const raster_t *q = walk.q; w->used = w->amounts = 0; w->full = false; w->under = NULL; uint32_t *const list = w->more->list;
    for (int i = 0; i < RASTER_PARTS; i++) {
        int cmd = -1; bool skip = false;
#define NOTE_IT if (cmd >= 0 && !skip) { const int a = w->used; note(w); if (n == MOST) w->full = true; else { at[n].cmd = cmd; at[n].from = a; at[n++].to = w->used; } }
        for (const chunk_t *k = q->part[i].first[walk.strip]; k; k = k->next)
            for (const piece_t *p = k->p, *e = p + k->count; p < e; p++) {
                if (p->r0 != p->r1) { if (skip) continue; p = add_edges(w, p, e); if (p == e) break; }
                NOTE_IT
                if (w->full) return false;
                cmd = p->c0; skip = idle(&walk, cmd) && !q->cmd[cmd].clear;
            }
        NOTE_IT
        if (w->full) return false;
#undef NOTE_IT
    }
    // From front to back: of an opaque shape stays what no later one covers. And in which rows does something show?
    memset(w->more->cover, 0, sizeof w->more->cover);
    for (int i = n; i--;) {
        const bool solid = opaque(&q->cmd[at[i].cmd]); uint32_t rows = 0, all = 0;
        for (uint32_t *l = list + at[i].from, *const end = list + at[i].to; l < end;) {
            ROW_OF(l) uint32_t *c = w->more->cover[row] + first, any = 0;
            if (solid) for (uint32_t *const e = l + 2 * count; l < e; l += 2, c++) { const uint32_t h = *c, f = l[0] & ~h; any |= f | (l[1] & ~h); l[0] = f; *c = h | f; }
            else { for (int j = 0; j < count && !any; j++) any = (l[2 * j] | l[2 * j + 1]) & ~c[j]; l += 2 * count; }
            all |= 1u << row; if (any) rows |= 1u << row;
        }
        at[i].rows = (uint16_t)rows; at[i].near = (uint16_t)((rows | rows << 1 | rows >> 1) & all);        // an edge may ask for the colour above or below too
    }
    // From back to front: each opaque shape takes its own part out of what covers, and only later ones are left in it.
    for (int i = 0; i < n; i++) {
        const cmd_t *k = &q->cmd[at[i].cmd]; if (k->clear) { memset(w->mask, 0, sizeof w->mask); w->masked = true; }
        if (at[i].from == at[i].to || k->nothing) continue;
        const uint32_t *const from = list + at[i].from, *const end = list + at[i].to, rows = at[i].rows, near = at[i].near; const bool solid = opaque(k), shaded = k->kind == K_SHADED; if (!rows && !k->mask_write) continue;
        if (shaded) memset(w->more->shown, 0, sizeof w->more->shown);
        if (solid || shaded) for (const uint32_t *l = from; l < end;) {
            ROW_OF(l) const uint32_t *f = l; l += 2 * count; if (!(near >> row & 1)) continue;
            uint32_t *const c = w->more->cover[row] + first; uint16_t *const s = w->more->shown + first;
            if (!shaded) for (int j = 0; j < count; j++, f += 2) c[j] ^= f[0];
            else if (!solid) { for (int j = 0; j < count; j++) if (c[j] != 0xffffffffu) s[j] |= (uint16_t)(1u << row); }
            else for (int j = 0; j < count; j++, f += 2) { const uint32_t v = c[j] ^ f[0]; c[j] = v; if (v != 0xffffffffu) s[j] |= (uint16_t)(1u << row); }
        }
        if (shaded) { w->under = (const uint32_t (*)[WORDS])w->more->cover; have_none(w, near); w->strip = walk.strip; shade(w, k, walk.strip, near); }
        const bool masks = k->mask_write || (k->mask_read && w->masked);
        if (solid) (shaded ? solid_shaded : solid_flat)(w, k, from, end, out);
        else if (!masks && !k->mode && !k->veiled && k->kind != K_TABLE) {
            if (!shaded) { memset(w->have, 0xff, sizeof w->have); w->had = (1u << STRIP_ROWS) - 1; for (int j = 0; j < PANEL_W; j++) w->shade[0][j] = k->color; }
            mixed(w, k, from, end, out);
        } else by_runs(w, k, from, end, out);
        w->under = NULL;
    }
    return true;
}
// The ground: a shaded shape that covers the whole strip and whose colours hardly change down the strip, as the still one behind scene 15. It is worked out for the four
// rows of the dither, and these are written down the strip. false: it is not such a shape, and nothing was drawn. The conditions: no areas under two pixels; at most four
// areas, all of them with colours not too steep, alike in all rows of the strip (each channel changes by less than the hundredth part of a level) and there in all
// four rows that are worked out. Not looked at: that the areas have the same colour where they meet. A hard step along a slanted seam between two of them would come out
// as steps of four rows; the show has none (all pictures compared).
static __attribute__((noinline)) bool ground(raster_work_t *w, const cmd_t *k, int strip, uint16_t *out) {
    const unsigned at = (unsigned)(strip - k->strip); if (k->kind != K_SHADED || at >= k->strips || k->specks[at]) return false;
    const int top = strip * STRIP_ROWS; int n = 0; for (const tref_t *l = k->tris[at]; l; l = l->next) if (++n > 4 || !l->t->easy || !l->t->alike || l->t->from > top || l->t->to < top + STRIP_ROWS) return false;
    have_none(w, 15); w->strip = strip; shade(w, k, strip, 15);
    for (int r = 0; r < 4; r++) {
        uint16_t *c = w->shade[r], *p = out + r * PANEL_W; gaps(w, k, p + BORDER, r, 0, VIEW_W); for (int i = 0; i < BORDER; i++) c[i] = c[BORDER + VIEW_W + i] = 0;
        vec_spread(p, PANEL_W * 4, c, PANEL_W / 8);
    }
    return true;
}
_Static_assert(STRIP_ROWS == 16, "four times the four rows of the dither");
FASTMEM void raster_strip(raster_t *q, raster_work_t *w, int strip, uint16_t *out) {
    bool layers; walk_t walk = {.q = q, .strip = strip, .black = !q->bg}; walk.first = hidden(q, strip, &layers); w->masked = false; w->filled = q->bg;
    if (walk.first >= 0 && ground(w, &q->cmd[walk.first], strip, out)) { walk.first++; walk.black = false; w->filled = 0xffff; }
    else { vec_fill(out, PANEL_W * STRIP_ROWS / 8, q->bg); if (q->bg) for (int r = 0; r < STRIP_ROWS; r++) { uint16_t *p = out + r * PANEL_W; fill(p, BORDER, 0); fill(p + BORDER + VIEW_W, BORDER, 0); } }
    if (layers && layered(walk, w, out)) return;
    for (int i = 0; i < RASTER_PARTS; i++) {
        int cmd = -1; bool skip = false;
        for (const chunk_t *k = q->part[i].first[strip]; k; k = k->next)
            for (const piece_t *p = k->p, *e = p + k->count; p < e; p++) {
                if (p->r0 != p->r1) { if (skip) continue; p = (w->dense ? add_dense : add_edges)(w, p, e); if (p == e) break; }
                if (cmd >= 0 && !skip) resolve(q, w, cmd, strip, out);
                cmd = p->c0; if (q->cmd[cmd].clear) { flush(w, out); memset(w->mask, 0, sizeof w->mask); w->masked = true; }
                skip = idle(&walk, cmd); w->dense = !skip && p->c1 >= DENSE && (flips(w, &q->cmd[cmd]) || through_mask(w, &q->cmd[cmd]) || (one_channel(q->cmd[cmd].color) && clean(w, &q->cmd[cmd])));
            }
        if (cmd >= 0 && !skip) resolve(q, w, cmd, strip, out);
    }
    flush(w, out);
}

// ------------------------------------------------------------------ frame

void raster_begin(raster_t *q, const show_draw_t *d, int n, uint32_t bg) {
    if (n > MAX_CMDS) n = MAX_CMDS;
    q->draw = d; q->draws = n; float c[3] = {(bg >> 16 & 255) / 255.f, (bg >> 8 & 255) / 255.f, (bg & 255) / 255.f}; q->bg = rgb565(c);
    atomic_store(&q->used, 0);
    // parts with about the same number of corners
    uint32_t all = 0, sum = 0; for (int i = 0; i < n; i++) if (d[i].mesh) all += (d[i].mesh->vertices & 0x7fffffff) + 40;
    int at = 0; for (int i = 0; i < RASTER_PARTS; i++) { q->part[i].from = at; uint32_t until = (uint64_t)all * (i + 1) / RASTER_PARTS; while (at < n && (i == RASTER_PARTS - 1 || sum < until)) { if (d[at].mesh) sum += (d[at].mesh->vertices & 0x7fffffff) + 40; at++; } q->part[i].to = at; }
}

// ------------------------------------------------------------------ patches, made once
//
// The gradients of the original are cut into many slim triangles, and most neighbours have one plane of colour: 1,520 triangles of a ring in scene 15 are
// about a hundred planes. What a shape covers comes from its outline, so an area of colour may go past the shape's edge. That makes a convex outline possible
// around neighbours, and a row of it costs as much as a row of one triangle. The colours at all corners stay within PATCH_OFF of the original's, of 255.
#define PATCH_OFF 1.f
enum { MAX_PATCHES = 4500, MAX_HULL = 22000 };       // the show has 3,763 patches with 18,793 corners
typedef struct { int n; show_point_t p[HULL]; } hull_t;
typedef struct { const show_vertex_t *v; const uint16_t *t; uint32_t n; const float (*box)[4], (*many)[4]; const uint16_t *of; float margin; } net_t;      // many: a box around each 32 triangles; of: the patch in hand for each triangle, or another
static inline float turn_of(show_point_t a, show_point_t b, show_point_t c) { return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y); }
static inline show_point_t corner_at(const net_t *m, uint32_t i) { const show_vertex_t *v = &m->v[m->t[i]]; return (show_point_t){v->x, v->y}; }
static float hull_area(const hull_t *h) { float a = 0; for (int i = 2; i < h->n; i++) a += turn_of(h->p[0], h->p[i - 1], h->p[i]); return a * .5f; }
// With one corner more. The sides that saw it from outside go away: how many, from which one on; 0: it is inside; -1: too many corners.
static int hull_add(const hull_t *h, show_point_t p, hull_t *o, int *from) {
    const int n = h->n; int seen = 0, first = -1; bool last = turn_of(h->p[n - 1], h->p[0], p) < 0;
    for (int i = 0; i < n; i++) { const bool out = turn_of(h->p[i], h->p[i + 1 == n ? 0 : i + 1], p) < 0; if (out) { seen++; if (!last) first = i; } last = out; }
    if (!seen) { *o = *h; return 0; }
    if (first < 0 || n - seen + 2 > HULL) return -1;
    o->n = 0; for (int i = 0, j = (first + seen) % n; i < n - seen + 1; i++, j = j + 1 == n ? 0 : j + 1) o->p[o->n++] = h->p[j];
    o->p[o->n++] = p; *from = first; return seen;
}
static inline float colour_of(const show_vertex_t *v, int j) { return (float)(v->argb >> (16 - 8 * j) & 255); }
static inline float plane_at(const patch_t *o, int j, show_point_t at, show_point_t p) { return o->x[j] * (p.x - at.x) + o->y[j] * (p.y - at.y) + o->one[j]; }      // at: the outline's first corner
// What is left of an area of n corners on one hand of a line, or not more than so far on the other: how many corners.
static int cut_off(const show_point_t *f, int n, show_point_t x, show_point_t y, float sign, float out, show_point_t *g) {
    int k = 0; const show_point_t *z = &f[n - 1]; float before = turn_of(x, y, *z) * sign + out;
    for (int j = 0; j < n; j++, z = f, f++) { const float now = turn_of(x, y, *f) * sign + out; if ((now > 0) != (before > 0)) { const float at = before / (before - now); g[k++] = (show_point_t){z->x + (f->x - z->x) * at, z->y + (f->y - z->y) * at}; } if (now > 0) g[k++] = *f; before = now; }
    return k;
}
// The colour at a point of a triangle, or at its point nearest to that one: how much of each corner's.
static void share(const show_point_t *q, float all, show_point_t p, float *k) {
    k[0] = turn_of(q[1], q[2], p) / all; k[1] = turn_of(q[2], q[0], p) / all; k[2] = turn_of(q[0], q[1], p) / all; if (k[0] >= 0 && k[1] >= 0 && k[2] >= 0) return;
    float least = 1e30f;
    for (int e = 0; e < 3; e++) { const int d = (e + 1) % 3; const float x = q[d].x - q[e].x, y = q[d].y - q[e].y; float z = ((p.x - q[e].x) * x + (p.y - q[e].y) * y) / (x * x + y * y); z = z > 0 ? z < 1 ? z : 1 : 0; const float g = q[e].x + z * x - p.x, h = q[e].y + z * y - p.y, far = g * g + h * h; if (far < least) { least = far; k[e] = 1 - z; k[d] = z; k[3 - e - d] = 0; } }
}
// An outline h takes in the point p, seen from its sides from on. May what lies between have this plane of colour? Where that lies on other triangles it must be
// their colour too, and near them about their colour: the pixels at their edges may take it. The triangle itself is looked at as well: where shapes in one mesh lie on each other, their order counts. at: the first corner of the new outline; with: the triangle that p is of, which has the side a, b.
static bool agrees(const net_t *m, const patch_t *o, show_point_t at, int patch, uint32_t with, const hull_t *h, int from, int seen, show_point_t p, show_point_t a, show_point_t b) {
    bool past = seen > 1; if (seen == 1) { const show_point_t c = h->p[from]; past = !((c.x == a.x && c.y == a.y) || (c.x == b.x && c.y == b.y)); }          // more than the triangle itself?
    if (!past) seen = 0;
    const float w = past ? m->margin : 0; float l = fminf(p.x, fminf(a.x, b.x)), r = fmaxf(p.x, fmaxf(a.x, b.x)), t = fminf(p.y, fminf(a.y, b.y)), u = fmaxf(p.y, fmaxf(a.y, b.y));
    for (int e = 0; e <= seen && seen; e++) { const show_point_t c = h->p[(from + e) % h->n]; if (c.x < l) l = c.x; if (c.x > r) r = c.x; if (c.y < t) t = c.y; if (c.y > u) u = c.y; }
    l -= w; r += w; t -= w; u += w; const float (*box)[4] = m->box, (*many)[4] = m->many; float steep = 0; for (int g = 0; g < 3; g++) steep = fmaxf(steep, (fabsf(o->x[g]) + fabsf(o->y[g])) * w);
    for (uint32_t i = 0; i < m->n; i++, box++) {
        if (!(i & 31)) { while (i < m->n && ((*many)[0] > r || (*many)[1] < l || (*many)[2] > u || (*many)[3] < t)) { i += 32; box += 32; many++; } many++; if (i >= m->n) break; }
        if ((*box)[0] > r || (*box)[1] < l || (*box)[2] > u || (*box)[3] < t || m->of[i] == patch || i == with) continue;
        const show_vertex_t *v[3] = {&m->v[m->t[i * 3]], &m->v[m->t[i * 3 + 1]], &m->v[m->t[i * 3 + 2]]}; const show_point_t q[3] = {{v[0]->x, v[0]->y}, {v[1]->x, v[1]->y}, {v[2]->x, v[2]->y}};
        float off = 0; for (int j = 0; j < 3; j++) for (int g = 0; g < 3; g++) { const float z = fabsf(plane_at(o, g, at, q[j]) - colour_of(v[j], g)); if (z > off) off = z; }
        const int nears = off + steep > 8; if (off <= PATCH_OFF && !nears) continue;           // the whole triangle has about that colour
        const float all = turn_of(q[0], q[1], q[2]), sign = all < 0 ? -1 : 1; if (all == 0) continue;
        float out[3]; for (int e = 0; e < 3; e++) { const int d = e == 2 ? 0 : e + 1; const float x = q[d].x - q[e].x, y = q[d].y - q[e].y; out[e] = w * sqrtf(x * x + y * y); }
        for (int e = -1; e < seen; e++) {
            const show_point_t c = e < 0 ? a : h->p[(from + e) % h->n], d = e < 0 ? b : h->p[(from + e + 1) % h->n]; if (e < 0) {} else if ((c.x == a.x && c.y == a.y && d.x == b.x && d.y == b.y) || (c.x == b.x && c.y == b.y && d.x == a.x && d.y == a.y)) continue;
            for (int near = nears && e >= 0; near >= 0; near--) {
                show_point_t f[2][8] = {{p, c, d}}; int n = 3, z = 0; for (int j = 0; j < 3 && n; j++, z ^= 1) n = cut_off(f[z], n, q[j], q[j == 2 ? 0 : j + 1], sign, near ? out[j] : 0, f[z ^ 1]);
                if (!n) break;
                for (int j = 0; j < n; j++) { float k[3]; share(q, all, f[z][j], k); for (int g = 0; g < 3; g++) if (!(fabsf(k[0] * colour_of(v[0], g) + k[1] * colour_of(v[1], g) + k[2] * colour_of(v[2], g) - plane_at(o, g, at, f[z][j])) <= (near ? 8 : PATCH_OFF))) return false; }
            }
        }
    }
    return true;
}
// The plane nearest to the colours at these corners; false: it is too far from one, or outside of 0 to 255 somewhere on the outline.
static bool plane_of(const show_vertex_t *v, const uint16_t *list, int n, const hull_t *h, patch_t *o) {
    float x = 0, y = 0, xx = 0, xy = 0, yy = 0; for (int i = 0; i < n; i++) { x += v[list[i]].x; y += v[list[i]].y; } x /= (float)n; y /= (float)n;
    for (int i = 0; i < n; i++) { const float a = v[list[i]].x - x, b = v[list[i]].y - y; xx += a * a; xy += a * b; yy += b * b; }
    const float det = xx * yy - xy * xy; if (!(det > 0)) return false;
    for (int j = 0; j < 3; j++) {
        float mean = 0, cx = 0, cy = 0; for (int i = 0; i < n; i++) mean += colour_of(&v[list[i]], j); mean /= (float)n;
        for (int i = 0; i < n; i++) { const float c = colour_of(&v[list[i]], j) - mean; cx += c * (v[list[i]].x - x); cy += c * (v[list[i]].y - y); }
        const float a = (cx * yy - cy * xy) / det, b = (cy * xx - cx * xy) / det; float one = mean, lo = 255, hi = 0;
        for (int i = 0; i < h->n; i++) { const float c = one + a * (h->p[i].x - x) + b * (h->p[i].y - y); lo = fminf(lo, c); hi = fmaxf(hi, c); }
        if (hi - lo > 255) return false;
        one -= lo < 0 ? lo : hi > 255 ? hi - 255 : 0;
        for (int i = 0; i < n; i++) if (!(fabsf(one + a * (v[list[i]].x - x) + b * (v[list[i]].y - y) - colour_of(&v[list[i]], j)) <= PATCH_OFF)) return false;
        o->x[j] = a; o->y[j] = b; o->one[j] = one + a * (h->p[0].x - x) + b * (h->p[0].y - y);
    }
    return true;
}
// From each triangle that has no patch yet: its neighbours are taken in one by one while all of this fits. wait: neighbours to ask; list: the corners in the patch.
atomic_uint raster_opened;
static __attribute__((noinline, cold)) void patches_make(raster_t *q, const show_t *show) {
    const show_file_t *file = show_file(show); const uint32_t meshes = file->sec[SEC_MESHES].count; uint32_t most = 0, corners = 0;
    for (uint32_t i = 0; i < meshes; i++) if (q->mesh[i].vertices >> 31) { if (q->mesh[i].triangles > most) most = q->mesh[i].triangles; if ((q->mesh[i].vertices & 0x7fffffff) > corners) corners = q->mesh[i].vertices & 0x7fffffff; }
    if (!most || most > 21000) return;          // three corners of a triangle have a number in 16 bits
    q->patch = ALLOC(MAX_PATCHES * sizeof *q->patch); q->hull = ALLOC(MAX_HULL * sizeof *q->hull); q->patch_of = ALLOC((meshes + 1) * sizeof *q->patch_of);
    float (*box)[4] = ALLOC(most * sizeof *box), (*many)[4] = ALLOC((most / 32 + 1) * sizeof *many); uint16_t *of = ALLOC(most * 2), *wait = ALLOC(most * 2), *asked = ALLOC(most * 2), *next = ALLOC(most * 6), *head = ALLOC(corners * 2), *list = ALLOC(corners * 2), *in = ALLOC(corners * 2);
    if (!q->patch || !q->hull || !q->patch_of || !box || !many || !of || !wait || !asked || !next || !head || !list || !in) { free(q->patch); q->patch = NULL; goto end; }
    uint32_t used = 0, points = 0, all = 0, past = 0; for (uint32_t i = 0; i < meshes; i++) if (q->mesh[i].vertices >> 31) all += q->mesh[i].triangles;
    for (uint32_t i = 0; i < meshes; i++) {
        q->patch_of[i] = used; const show_mesh_t *m = &q->mesh[i]; if (!(m->vertices >> 31) || !m->triangles) continue;
        net_t net = {q->vertex + m->vertex, q->tri + m->triangle * 3, m->triangles, (const float (*)[4])box, (const float (*)[4])many, of, fmaxf(m->box[2] - m->box[0], m->box[3] - m->box[1]) * (1 / 150.f)}; const show_vertex_t *v = net.v; const uint16_t *t = net.t;
        const uint32_t n = net.n, before = past; past += n; const uint32_t first = used, begin = points, count = m->vertices & 0x7fffffff; bool good = true; for (uint32_t j = 0; j < n * 3; j++) if (v[t[j]].argb < 0xfc000000u) good = false;
        if (!good) continue;
        memset(of, 0, n * 2); memset(asked, 0, n * 2); memset(head, 0xff, count * 2); memset(in, 0, count * 2);
        for (uint32_t j = n * 3; j--;) { next[j] = head[t[j]]; head[t[j]] = (uint16_t)j; }
        for (uint32_t j = 0; j < n; j++) { const show_point_t a = corner_at(&net, j * 3), b = corner_at(&net, j * 3 + 1), c = corner_at(&net, j * 3 + 2); box[j][0] = fminf(a.x, fminf(b.x, c.x)); box[j][1] = fmaxf(a.x, fmaxf(b.x, c.x)); box[j][2] = fminf(a.y, fminf(b.y, c.y)); box[j][3] = fmaxf(a.y, fmaxf(b.y, c.y)); float *g = many[j >> 5]; for (int e = 0; e < 4; e += 2) { g[e] = j & 31 ? fminf(g[e], box[j][e]) : box[j][e]; g[e + 1] = j & 31 ? fmaxf(g[e + 1], box[j][e + 1]) : box[j][e + 1]; } }
        const float spare = (m->box[2] - m->box[0]) * (m->box[3] - m->box[1]) * (1 / 2000.f);
        for (uint32_t seed = 0; seed < n && good; seed++) {
            if (of[seed]) continue;
            atomic_store(&raster_opened, (uint32_t)((uint64_t)(before + seed) * 1000 / all));
            if (used == MAX_PATCHES) { good = false; break; }
            patch_t *o = &q->patch[used]; const int me = (int)(used - first) + 1; hull_t h = {.n = 3, .p = {corner_at(&net, seed * 3), corner_at(&net, seed * 3 + 1), corner_at(&net, seed * 3 + 2)}}; float area = turn_of(h.p[0], h.p[1], h.p[2]) * .5f; if (area == 0) continue;
            for (int j = 0; j < 3; j++) { const float z = o->one[j] = colour_of(&v[t[seed * 3]], j), a = colour_of(&v[t[seed * 3 + 1]], j) - z, b = colour_of(&v[t[seed * 3 + 2]], j) - z, k = .5f / area; const show_point_t *c = h.p; o->x[j] = (a * (c[2].y - c[0].y) - b * (c[1].y - c[0].y)) * k; o->y[j] = (b * (c[1].x - c[0].x) - a * (c[2].x - c[0].x)) * k; }
            if (area < 0) { const show_point_t x = h.p[1]; h.p[1] = h.p[2]; h.p[2] = x; area = -area; }
            of[seed] = (uint16_t)me; int known = 3, waiting = 0; for (int j = 0; j < 3; j++) { list[j] = t[seed * 3 + j]; in[list[j]] = (uint16_t)me; }
            for (uint32_t now = seed;;) {
                for (int e = 0; e < 3; e++) { const int a = t[now * 3 + e], b = t[now * 3 + (e + 1) % 3]; for (uint32_t j = head[a]; j != 0xffff; j = next[j]) { const uint32_t x = j / 3; if (!of[x] && asked[x] != me && (t[x * 3] == b || t[x * 3 + 1] == b || t[x * 3 + 2] == b)) { asked[x] = (uint16_t)me; wait[waiting++] = (uint16_t)x; } } }
                bool found = false;
                while (waiting && !found) {         // the one that goes least past the shape
                    int best = -1; float least = 1e30f; hull_t w, z; int from = 0, seen = 0;
                    for (int j = 0; j < waiting; j++) {
                        const uint32_t x = wait[j]; hull_t g = h; bool fits = true; for (int e = 0; e < 3 && fits; e++) if (in[t[x * 3 + e]] != me) { int f; fits = hull_add(&g, corner_at(&net, x * 3 + e), &w, &f) >= 0; g = w; }
                        const float more = fits ? hull_area(&g) - fabsf(turn_of(corner_at(&net, x * 3), corner_at(&net, x * 3 + 1), corner_at(&net, x * 3 + 2))) * .5f : 1e30f; if (best < 0 || more < least) { least = more; best = j; }
                    }
                    const uint32_t x = wait[best]; wait[best] = wait[--waiting]; const float own = fabsf(turn_of(corner_at(&net, x * 3), corner_at(&net, x * 3 + 1), corner_at(&net, x * 3 + 2))) * .5f; if (least > area + area + own + spare) continue;
                    int fresh = 0, corner = 0; for (int e = 0; e < 3; e++) if (in[t[x * 3 + e]] != me) { list[known + fresh++] = t[x * 3 + e]; corner = e; }
                    if (fresh > 1) continue;
                    patch_t plane = *o; z = h;
                    const show_point_t p = corner_at(&net, x * 3 + (uint32_t)corner), a = corner_at(&net, x * 3 + (uint32_t)(corner + 1) % 3), b = corner_at(&net, x * 3 + (uint32_t)(corner + 2) % 3);
                    if (fresh) {
                        seen = hull_add(&h, p, &z, &from); if (seen < 0 || !plane_of(v, list, known + 1, &z, &plane)) continue;
                    }
                    if (!agrees(&net, &plane, z.p[0], me, x, &h, from, seen, p, a, b)) continue;
                    if (fresh) in[list[known++]] = (uint16_t)me;
                    *o = plane; h = z; area += own; of[x] = (uint16_t)me; now = x; found = true;
                }
                if (!found) break;
            }
            if (points + (uint32_t)h.n > MAX_HULL) { good = false; break; }
            o->corner = points; o->corners = (uint32_t)h.n; memcpy(q->hull + points, h.p, (size_t)h.n * sizeof *h.p); points += (uint32_t)h.n; used++;
        }
        if (!good) { used = first; points = begin; }          // no room: this shape keeps its triangles
    }
    q->patch_of[meshes] = used;
end:
    free(box); free(many); free(of); free(wait); free(asked); free(next); free(head); free(list); free(in);
}

uint32_t raster_work_size(void) { return sizeof(raster_work_t); }
uint32_t raster_more_size(void) { return sizeof(more_t); }
void raster_work_init(raster_work_t *w, void *more) { memset(w, 0, sizeof *w); w->more = more; memset(w->more->tint, 0, sizeof w->more->tint); w->left = VIEW_W * 128; }
raster_stats_t raster_stats(const raster_t *q) {
    raster_stats_t s = {0}; for (int i = 0; i < RASTER_PARTS; i++) { const raster_stats_t *p = &q->part[i].st; s.edges += p->edges; s.pieces += p->pieces; s.dropped += p->dropped; s.triangles += p->triangles; s.vertices += p->vertices; s.meshes += p->meshes; } return s;
}
raster_t *raster_open(const show_t *show, uint32_t pool) {
    raster_t *q = ALLOC(sizeof *q); if (!q) return NULL;
    q->show = show; q->loop = show_section(show, SEC_LOOPS); q->point = show_section(show, SEC_POINTS); q->tri = show_section(show, SEC_TRIANGLES); q->vertex = show_section(show, SEC_VERTICES);
    q->mesh = show_section(show, SEC_MESHES); patches_make(q, show); q->size = pool; if (!(q->pool = ALLOC(pool))) { raster_close(q); return NULL; }
    return q;
}
void raster_close(raster_t *q) { if (!q) return; free(q->patch); free(q->hull); free(q->patch_of); free(q->pool); free(q); }
