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

#define FULL 65536                      // the area sum of a pixel that is covered whole
#define NEAR .125f                      // what is nearer than this is not drawn, as in the original
enum { BLOCK = 32768, WORDS = (VIEW_W + 2 + 31) / 32, PIECES = 31, MAX_CMDS = 1024 };

typedef struct { uint16_t c0, c1, r0, r1; } piece_t;     // columns in 1/128, rows in 1/256 from the top of the strip; r0 > r1 is an edge that goes up. r0 == r1 starts a command: c0 is its number
typedef struct chunk { struct chunk *next; uint32_t count; piece_t p[PIECES]; } chunk_t;
typedef struct { float r[3], c[3], k01, k02, k12, base[4], dr[4], dc[4]; int32_t step[3]; } tri_t;      // a shaded triangle, corners by row: red, blue in 1/2048 of 31, green in 1/65536 of 63, alpha in 1/256 of 64: base + dr * row + dc * column
typedef struct tref { struct tref *next; const tri_t *t; } tref_t;

enum { K_FLAT, K_TABLE, K_SHADED };
typedef struct {
    uint8_t kind, alpha;                // alpha 0 to 64
    bool clear, mask_write, mask_read, nothing, veiled, logic;       // logic: the blend is (what is there & keep) ^ color, where each channel of the colour is none or full
    uint16_t color, keep;
    tref_t **tris;                      // for each strip
    uint16_t *table;                    // red 32, green 64, blue 32: what the pixel below becomes
    int8_t mode;                        // 0 alpha, 1 add, 2 subtract, 3 colour minus what is there, 4 multiply
} cmd_t;

typedef struct { raster_t *q; uint8_t *mem, *end; chunk_t *first[STRIPS], *last[STRIPS]; int from, to; raster_stats_t st; } part_t;

struct raster {
    uint8_t *pool; uint32_t size; atomic_uint used;     // the parts take blocks of it
    const show_t *show; const uint32_t *loop; const show_point_t *point; const uint16_t *tri; const show_vertex_t *vertex;
    const show_draw_t *draw; int draws; uint16_t bg; part_t part[RASTER_PARTS]; cmd_t cmd[MAX_CMDS];
};
struct raster_work {
    int32_t acc[STRIP_ROWS][VIEW_W + 2]; uint32_t mark[STRIP_ROWS][WORDS]; uint32_t rows;
    uint8_t mask[STRIP_ROWS][VIEW_W]; bool masked, touched; int strip;
    _Alignas(16) uint16_t shade[STRIP_ROWS][PANEL_W]; uint8_t veil[STRIP_ROWS][VIEW_W];      // colours of a shaded shape, and its alpha where that changes
    uint32_t have[STRIP_ROWS][WORDS];                                        // which of them are there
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
typedef struct { part_t *p; int cmd; uint64_t seen; int16_t last[STRIPS]; } sink_t;

static inline FASTMEM void put(sink_t *s, int strip, float c0, int r0, float c1, int r1, bool up) {
    if (s->last[strip] != s->cmd) { piece_t *h = room(s->p, strip); if (!h) return; *h = (piece_t){s->cmd, 0, 0, 0}; s->last[strip] = s->cmd; }
    piece_t *q = room(s->p, strip); if (!q) return;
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
static inline FASTMEM void edge(sink_t *s, float c0, float r0, float c1, float r1) {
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

static inline void project(const float *h, float x, float y, float *C, float *R, float *W) { *C = x * h[0] + y * h[3] + h[6]; *R = x * h[1] + y * h[4] + h[7]; *W = x * h[2] + y * h[5] + h[8]; }

static FASTMEM void outline(raster_t *q, part_t *p, sink_t *s, const show_mesh_t *m, const float *h, bool flat) {
    const show_point_t *v = q->point + m->point; const uint32_t *n = q->loop + m->loop; pen_t pen = {.s = s};
    for (uint32_t l = 0; l < m->loops; v += n[l], l++) {
        p->st.vertices += n[l];
        if (flat) {
            const float a = h[0], b = h[3], c = h[6], d = h[1] * 256, e = h[4] * 256, f = h[7] * 256; const show_point_t *w = v, *end = v + n[l];
            for (; w < end; w++) { float R = w->x * d + w->y * e + f; corner(&pen, w->x * a + w->y * b + c, R > -1e7f && R < 1e7f ? (float)(int)(R < 0 ? R - .5f : R + .5f) : R, false); }
        } else {                                       // with depth: what is nearer than NEAR is cut off
            float C0, R0, W0; project(h, v[n[l] - 1].x, v[n[l] - 1].y, &C0, &R0, &W0);
            for (uint32_t i = 0; i < n[l]; i++) {
                float C, R, W; project(h, v[i].x, v[i].y, &C, &R, &W);
                if ((W < NEAR) != (W0 < NEAR)) { float k = (NEAR - W0) / (W - W0), w = 1 / NEAR; corner(&pen, (C0 + (C - C0) * k) * w, snap((R0 + (R - R0) * k) * w), true); }
                if (W >= NEAR) { float w = 1 / W; corner(&pen, C * w, snap(R * w), false); }
                C0 = C; R0 = R; W0 = W;
            }
        }
        close_loop(&pen);
    }
}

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
// A stroke that grows: of each triangle only the part that the stroke has reached (the original does this with a texture).
static void growing(raster_t *q, part_t *p, sink_t *s, const show_mesh_t *m, const float *h, const float *g) {
    const uint16_t *t = q->tri + m->triangle * 3; const show_vertex_t *v = q->vertex + m->vertex; pen_t pen = {.s = s}; p->st.triangles += m->triangles;
    for (uint32_t i = 0; i < m->triangles; i++, t += 3) {
        gv_t a[8], b[8]; float ar = 0; bool in = true, out1 = true, out2 = true;
        for (int j = 0; j < 3; j++) {
            const show_vertex_t *w = &v[t[j]]; float x = g[0] <= 0 ? w->u + .6f : g[0] >= 1 ? w->u - .6f : (w->u - g[0]) * g[2] * 64 + .5f;
            float pos = (g[0] - w->u) * g[3]; pos = pos < -.1f ? -.1f : pos > 1.1f ? 1.1f : pos; float y = w->v - .5f + pos * g[1] + (1 - g[1]);
            a[j] = (gv_t){w->x, w->y, .5f - x, y - .5f + 1e-6f}; bool k = a[j].u > 0, l = a[j].v > 0; in &= k && l; out1 &= !k; out2 &= !l;
        }
        if (out1 || out2) continue;
        ar = (a[1].x - a[0].x) * (a[2].y - a[0].y) - (a[2].x - a[0].x) * (a[1].y - a[0].y); if (ar == 0) continue;
        if (ar < 0) { gv_t x = a[1]; a[1] = a[2]; a[2] = x; }
        int n = 3; const gv_t *f = a; gv_t c[8]; if (!in) { n = half(a, 3, b, false); n = half(b, n, c, true); f = c; }
        if (n < 3) continue;
        float C0, R0, W0; project(h, f[n - 1].x, f[n - 1].y, &C0, &R0, &W0);
        for (int j = 0; j < n; j++) {
            float C, R, W; project(h, f[j].x, f[j].y, &C, &R, &W);
            if ((W < NEAR) != (W0 < NEAR)) { float k = (NEAR - W0) / (W - W0), w = 1 / NEAR; corner(&pen, (C0 + (C - C0) * k) * w, snap((R0 + (R - R0) * k) * w), true); }
            if (W >= NEAR) { float w = 1 / W; corner(&pen, C * w, snap(R * w), true); }
            C0 = C; R0 = R; W0 = W;
        }
        close_loop(&pen);
    }
}

static const float START[4] = {64, 2048, 64, 128};         // with the dither (0 to 1800, and 57600) the numbers stay inside 16 and 22 bits
static const float SCALE[4] = {31 * 2048 / 255.f, 63 * 65536 / 255.f, 31 * 2048 / 255.f, 64 * 256 / 255.f};
typedef struct { float C, R, W, z[4]; } sv_t;        // a corner before the division by depth, with its colour
static sv_t between(const sv_t *a, const sv_t *b, float t) { sv_t o = {a->C + (b->C - a->C) * t, a->R + (b->R - a->R) * t, a->W + (b->W - a->W) * t, {0}}; for (int j = 0; j < 4; j++) o.z[j] = a->z[j] + (b->z[j] - a->z[j]) * t; return o; }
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
    float x1 = r[1] - r[0], x2 = r[2] - r[0], y1 = c[1] - c[0], y2 = c[2] - c[0], det = x1 * y2 - x2 * y1; if (fabsf(det) < 1e-4f) return true;
    tri_t *n = take(p, sizeof *n); if (!n) return false; det = 1 / det;
    for (int j = 0; j < 4; j++) {
        const float z0 = v[0].z[j], a = v[1].z[j] - z0, b = v[2].z[j] - z0; n->dr[j] = (a * y2 - b * y1) * det; n->dc[j] = (b * x1 - a * x2) * det; n->base[j] = z0 - n->dr[j] * r[0] - n->dc[j] * c[0] + START[j]; if (j < 3) n->step[j] = n->dc[j] > 5e6f ? 5000000 : n->dc[j] < -5e6f ? -5000000 : (int)(n->dc[j] + (n->dc[j] < 0 ? -.5f : .5f));
    }
    int o0 = 0, o1 = 1, o2 = 2, x; if (r[o1] < r[o0]) { x = o0; o0 = o1; o1 = x; } if (r[o2] < r[o1]) { x = o1; o1 = o2; o2 = x; } if (r[o1] < r[o0]) { x = o0; o0 = o1; o1 = x; }
    n->r[0] = r[o0]; n->r[1] = r[o1]; n->r[2] = r[o2]; n->c[0] = c[o0]; n->c[1] = c[o1]; n->c[2] = c[o2];
    n->k02 = (n->c[2] - n->c[0]) / (n->r[2] - n->r[0]); n->k01 = n->r[1] > n->r[0] ? (n->c[1] - n->c[0]) / (n->r[1] - n->r[0]) : 0; n->k12 = n->r[2] > n->r[1] ? (n->c[2] - n->c[1]) / (n->r[2] - n->r[1]) : 0;
    for (int s = lo < 0 ? 0 : (int)lo / STRIP_ROWS, e = hi >= PANEL_H ? STRIPS - 1 : (int)hi / STRIP_ROWS; s <= e; s++) { tref_t *z = take(p, sizeof *z); if (!z) return false; z->t = n; z->next = k->tris[s]; k->tris[s] = z; }
    return true;
}
static void shaded(raster_t *q, part_t *p, cmd_t *k, const show_mesh_t *m, const float *h, const float *color) {
    const uint16_t *t = q->tri + m->triangle * 3; const show_vertex_t *v = q->vertex + m->vertex; float scale[4]; for (int j = 0; j < 4; j++) scale[j] = color[j] * SCALE[j];
    k->tris = take(p, STRIPS * sizeof *k->tris); if (!k->tris) return; memset(k->tris, 0, STRIPS * sizeof *k->tris); p->st.triangles += m->triangles;
    for (uint32_t i = m->triangles; i--;) {
        const uint16_t *f = t + i * 3; sv_t c[4]; int near = 0;
        for (int j = 0; j < 3; j++) { const show_vertex_t *w = &v[f[j]]; project(h, w->x, w->y, &c[j].C, &c[j].R, &c[j].W); near += c[j].W < NEAR; for (int e = 0; e < 4; e++) c[j].z[e] = (w->argb >> (e == 3 ? 24 : 16 - 8 * e) & 255) * scale[e]; k->veiled |= w->argb < 0xfc000000u; }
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

void raster_geometry(raster_t *q, int part) {
    part_t *p = &q->part[part]; p->q = q; p->mem = p->end = NULL; memset(p->first, 0, sizeof p->first); memset(p->last, 0, sizeof p->last); memset(&p->st, 0, sizeof p->st);
    sink_t s = {.p = p}; memset(s.last, -1, sizeof s.last);
    for (int i = p->from; i < p->to; i++) {
        const show_draw_t *d = &q->draw[i]; cmd_t *k = &q->cmd[i]; memset(k, 0, sizeof *k); s.cmd = i; const show_mesh_t *m = d->mesh;
        k->clear = d->clear; if (k->clear) for (int z = 0; z < STRIPS; z++) { piece_t *h = room(p, z); if (h) *h = (piece_t){i, 0, 0, 0}; s.last[z] = i; }
        k->mask_write = d->flags & VERB_ZWRITE; k->mask_read = d->flags & VERB_ZREAD; bool paint = d->flags & VERB_COLOR; if (!m || (!paint && !k->mask_write)) { k->nothing = true; continue; }
        const float *o = d->hom; float h[9];      // picture to panel: row = x, column = VIEW_W + BORDER - y
        for (int j = 0; j < 9; j += 3) { h[j] = (VIEW_W + BORDER) * o[j + 2] - o[j + 1]; h[j + 1] = o[j]; h[j + 2] = o[j + 2]; }
        bool flat = o[2] == 0 && o[5] == 0; if (flat) { float w = 1 / o[8]; for (int j = 0; j < 9; j++) h[j] *= w; h[8] = 1; }
        float l = 1e30f, r = -1e30f, t = 1e30f, b = -1e30f; bool behind = false;
        for (int j = 0; j < 4; j++) { float C, R, W; project(h, m->box[j & 1 ? 2 : 0], m->box[j & 2 ? 3 : 1], &C, &R, &W); if (W < NEAR) { behind = true; break; } C /= W; R /= W; l = fminf(l, C); r = fmaxf(r, C); t = fminf(t, R); b = fmaxf(b, R); }
        if (!behind && !(l < VIEW_W && r > 0 && t < PANEL_H && b > 0 && (r - l) * (b - t) > .001f)) { k->nothing = true; continue; }
        if (isnan(l + r + t + b)) { k->nothing = true; continue; }
        bool both = (d->flags & VERB_ADD) && (d->flags & VERB_SUB), grow = d->flags & VERB_TEXTURE, gouraud = m->vertices >> 31; float c[4]; memcpy(c, d->color, sizeof c);
        if (!gouraud && m->flat != 0xffffffffu) for (int j = 0; j < 4; j++) c[j] *= (m->flat >> (j == 3 ? 24 : 16 - 8 * j) & 255) / 255.f;
        k->mode = both ? 3 : d->flags & VERB_ADD ? 1 : d->flags & VERB_SUB ? 2 : d->flags & VERB_MUL ? 4 : 0; if (!(d->flags & VERB_ALPHA)) c[3] = 1;
        if (!paint) k->kind = K_FLAT;
        else if (gouraud) { k->kind = K_SHADED; k->alpha = c[3] * 64 + .5f; k->veiled = false; shaded(q, p, k, m, h, c); if (!k->tris) { k->nothing = true; continue; } }
        else if (k->mode) {
            uint16_t *x = take(p, 128 * sizeof *x); if (!x) { k->nothing = true; continue; }
            k->kind = K_TABLE; k->table = x; k->alpha = 64; k->color = rgb565(c); k->logic = pure(c[0]) && pure(c[1]) && pure(c[2]) && (k->mode >= 3 || c[3] > .996f);
            if (k->mode == 3) k->keep = k->color; else if (k->mode == 1) k->keep = ~k->color; else if (k->mode == 2) { k->keep = ~k->color; k->color = 0; } else { k->keep = k->color; k->color = 0; };
            for (int j = 0; j < 3; j++) { int n = j == 1 ? 64 : 32; for (int e = 0; e < n; e++) { float z = e / (n - 1.f), y = k->mode == 1 ? z + c[j] * c[3] : k->mode == 2 ? z - c[j] * c[3] : k->mode == 3 ? c[j] - z : z * c[j]; *x++ = (int)(sat(y) * (n - 1) + .5f) << (j == 0 ? 11 : j == 1 ? 5 : 0); } }
        } else { k->kind = K_FLAT; k->color = rgb565(c); k->alpha = c[3] * 64 + .5f; if (!k->alpha) { k->nothing = true; continue; } }
        p->st.meshes++;
        if (grow && !(d->grow[0] >= 1 && d->grow[1] == 0)) { if (d->grow[0] > 0 && m->triangles) growing(q, p, &s, m, h, d->grow); }
        else outline(q, p, &s, m, h, flat);
    }
}

// ------------------------------------------------------------------ strips

// The area that an edge leaves in one cell: dy rows (256 is a whole one), mean (0 to 256): how far to the right inside the cell the edge is.
#define CELL(A, M, x, dy, mean) { int X = (x), D = (dy), E = D * (mean); (A)[X] += D * 256 - E; (A)[X + 1] += E; (M)[X >> 5] |= 1u << (X & 31); X++; (M)[X >> 5] |= 1u << (X & 31); }
static FASTMEM __attribute__((noinline)) void slice(raster_work_t *w, int row, int a, int b, int dy) {        // columns in 1/128, inside one row
    int32_t *A = w->acc[row]; uint32_t *M = w->mark[row]; int x = a >> 7, y = b >> 7; if (x == y) { CELL(A, M, x, dy, a + b - (x << 8)) return; }
    if (a > b) { int t = a; a = b; b = t; x = a >> 7; y = b >> 7; }
    int k = (dy * 65536) / (b - a), done = 0;
    for (int from = a; x <= y; x++) { int to = x == y ? b : (x + 1) << 7, sum = x == y ? dy : (k * (to - a)) >> 16; if (sum != done) CELL(A, M, x, sum - done, from + to - (x << 8)) done = sum; from = to; }
}
static inline FASTMEM void add_edge(raster_work_t *w, const piece_t *p) {
    int c0 = p->c0, c1 = p->c1, r0 = p->r0, r1 = p->r1, sign = 1; if (r0 > r1) { int t = r0; r0 = r1; r1 = t; t = c0; c0 = c1; c1 = t; sign = -1; }
    int a = r0 >> 8, b = (r1 - 1) >> 8; w->rows |= ((2u << b) - 1) & ~((1u << a) - 1);
    if (a == b) { slice(w, a, c0, c1, (r1 - r0) * sign); return; }
    int32_t *A = w->acc[a]; uint32_t *M = w->mark[a];
    if (c0 == c1) {
        int x = c0 >> 7, mean = (c0 & 127) * 2; CELL(A, M, x, (256 - (r0 & 255)) * sign, mean) for (int r = a + 1; r < b; r++) { A += VIEW_W + 2; M += WORDS; CELL(A, M, x, 256 * sign, mean) } A += VIEW_W + 2; M += WORDS; CELL(A, M, x, (r1 - (b << 8)) * sign, mean) return;
    }
    float k = (float)(c1 - c0) / (r1 - r0); int32_t K = b > a + 1 ? (int32_t)(k * 65536 * 16) : 0, at = (c0 << 12) + (int)(k * (((a + 1) << 8) - r0) * 4096); int from = c0, to = at >> 12;     // columns in 1/4096 of 1/128
    to = to < 0 ? 0 : to > VIEW_W * 128 ? VIEW_W * 128 : to;
    slice(w, a, from, to, (256 - (r0 & 255)) * sign); const int full = 256 * sign, wide = K >> 12, inv = wide > 1 || wide < -1 ? (65536 * 256) / (wide < 0 ? -wide : wide) : 0;
    for (int r = a + 1; r < b; r++) {
        from = to; at += K; to = at >> 12; if (to < 0) to = 0; if (to > VIEW_W * 128) to = VIEW_W * 128; A += VIEW_W + 2; M += WORDS;
        int x = from >> 7, y = to >> 7; if (x == y) { CELL(A, M, x, full, from + to - (x << 8)) continue; }
        int lo = from, hi = to; if (lo > hi) { lo = to; hi = from; int t = x; x = y; y = t; }
        if (hi - lo < 2) { slice(w, r, from, to, full); continue; }
        if (y != x + 1) {
            int32_t *C = A + x; int col = lo, done = 0, carry = 0; const int base = x; for (; x < y; x++) { int end = (x + 1) << 7, sum = ((end - lo) * inv) >> 16; if (sum > 256) sum = 256; int D = (sum - done) * sign, E = D * (col + end - (x << 8)); *C++ += D * 256 - E + carry; carry = E; done = sum; col = end; }
            int D = (256 - done) * sign, E = D * (hi - col); C[0] += D * 256 - E + carry; C[1] += E; for (int j = base; j <= y + 1; ) { int l = j & 31, z = 32 - l; if (z > y + 2 - j) z = y + 2 - j; M[j >> 5] |= (0xffffffffu >> (32 - z)) << l; j += z; }
            continue;
        }
        int edge = y << 7, first = ((edge - lo) * inv) >> 16; if (first > 256) first = 256;    // the usual case: two cells
        int second = 256 - first, e = first * (lo + edge - (x << 8)), f = second * (hi - edge); int32_t *C = A + x; int c = first * 256 - e, d = e + second * 256 - f; if (sign < 0) { c = -c; d = -d; f = -f; }
        C[0] += c; C[1] += d; C[2] += f; for (int j = x; j < x + 3; j++) M[j >> 5] |= 1u << (j & 31);
    }
    slice(w, b, to, c1, (r1 - (b << 8)) * sign);
}

// d and s mixed and rounded, k of 64 is s
static inline uint16_t blend(uint32_t d, uint32_t n, uint32_t rb, uint32_t g) { return (((d & 0xf81f) * n + rb) >> 6 & 0xf81f) | (((d & 0x7e0) * n + g) >> 6 & 0x7e0); }
static inline uint16_t mix(uint32_t d, uint32_t s, uint32_t k) { return blend(d, 64 - k, (s & 0xf81f) * k + 0x10010, (s & 0x7e0) * k + 0x400); }
static inline FASTMEM void fill(uint16_t *p, int n, uint16_t c) {
    if (((uintptr_t)p & 2) && n) { *p++ = c; n--; }
    uint32_t v = c * 0x10001u, *q = (uint32_t *)p; for (; n >= 8; n -= 8, q += 4) q[0] = q[1] = q[2] = q[3] = v;
    for (; n >= 2; n -= 2) *q++ = v;
    if (n) *(uint16_t *)q = c;
}
static inline int first_bit(uint32_t v) { static const uint8_t T[32] = {0, 1, 28, 2, 29, 14, 24, 3, 30, 22, 20, 15, 25, 17, 4, 8, 31, 27, 13, 23, 21, 19, 16, 7, 26, 12, 18, 6, 11, 5, 10, 9}; return T[((v & -v) * 0x077cb531u) >> 27]; }

static const uint8_t DITHER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

#define FOUR(a, b, c, d) {a * 60, b * 60, c * 60, d * 60, a * 60, b * 60, c * 60, d * 60, a * 30, b * 30, c * 30, d * 30, a * 30, b * 30, c * 30, d * 30}
// for eight pixels from a multiple of 16 bytes on, which is a column of 1 more than a multiple of 8
static const int16_t DITHER8[4][16] __attribute__((aligned(16))) = {FOUR(8, 2, 10, 0), FOUR(4, 14, 6, 12), FOUR(11, 1, 9, 3), FOUR(7, 13, 5, 15)};

#define PIXEL(o) { const uint32_t e = rb + (o) * 0x780078u, f = g + (o) * 3840; *p++ = (e >> 16 & 0xf800) | (f >> 11 & 0x7e0) | (e & 0xffff) >> 11; }
static inline void have(raster_work_t *w, int row, int x, int n) { uint32_t *h = &w->have[row][x >> 5]; const int l = x & 31, e = l + n; if (e <= 32) { *h |= (0xffffffffu >> (32 - n)) << l; return; } *h++ |= 0xffffffffu << l; for (n = e - 32; n >= 32; n -= 32) *h++ = 0xffffffffu; if (n) *h |= 0xffffffffu >> (32 - n); }
// One row of a shaded triangle: n pixels from column x. at: the colour at column 0 of this row.
static inline FASTMEM void shade_run(raster_work_t *w, const tri_t *t, const float *at, int row, int panel_row, int x, int n) {
    static const int32_t TOP[3] = {31 * 2048 + 64, 63 * 65536 + 2048, 31 * 2048 + 64}; const float c = x + .5f; int32_t v[3], d[3];
    for (int j = 0; j < 3; j++) { const int32_t a = at[j] + t->dc[j] * c; v[j] = a < 0 ? 0 : a > TOP[j] ? TOP[j] : a; d[j] = t->step[j]; }
    uint16_t *p = w->shade[row] + BORDER + x; const uint8_t *D = DITHER[panel_row & 3]; have(w, row, x, n);
    if (n >= 100) {        // a step that is rounded is right enough for fewer
        // both ends are kept inside the range, what is between them is then inside too
        const float inv = 1.f / (n - 1); for (int j = 0; j < 3; j++) { const int32_t e = at[j] + t->dc[j] * (c + (n - 1)); d[j] = (int)(((e < 0 ? 0 : e > TOP[j] ? TOP[j] : e) - v[j]) * inv); }
    }
    uint32_t rb = (uint32_t)v[0] << 16 | v[2], g = v[1]; const uint32_t drb = ((uint32_t)d[0] << 16) + d[2], dg = d[1];
    if (n >= 16) {
        for (; (x + BORDER) & 7; x++, n--) { PIXEL(D[x & 3]) rb += drb; g += dg; }
        const int m = n >> 3; const vec_shade_t k = {{(int16_t)(rb >> 17), (int16_t)(g >> 7), (int16_t)((rb & 0xffff) >> 1)}, {(int16_t)(d[0] * 4), (int16_t)(d[1] >> 4), (int16_t)(d[2] * 4)}, {2048, 64, 1}};
        vec_shade(p, m, &k, DITHER8[panel_row & 3]); p += m * 8; x += m * 8; n &= 7; rb += drb * (m * 8); g += dg * (m * 8);
    }
    for (; n; n--, x++) { PIXEL(D[x & 3]) rb += drb; g += dg; }
}
static void veil_run(raster_work_t *w, const tri_t *t, const float *at, int row, int x, int n) {
    const float a = at[3] + t->dc[3] * (x + .5f), b = a + t->dc[3] * (n - 1); const int v = a < 0 ? 0 : a > 16639 ? 16639 : (int)a, e = b < 0 ? 0 : b > 16639 ? 16639 : (int)b, d = n > 1 ? (e - v) / (n - 1) : 0; uint8_t *q = w->veil[row] + x; for (int i = 0; i < n; i++) q[i] = (v + d * i) >> 8;
}
// The colours of a shaded shape for one strip. touch: only pixels that a triangle touches without their middle being inside, and that have no colour yet.
static FASTMEM void shade(raster_work_t *w, const cmd_t *k, int strip, uint32_t rows, bool touch) {
    const int top = strip * STRIP_ROWS;
    for (const tref_t *l = k->tris[strip]; l; l = l->next) {
        const tri_t *t = l->t; int a = touch ? (int)floorf(t->r[0]) : (int)ceilf(t->r[0] - .5f), b = touch ? (int)ceilf(t->r[2]) : (int)ceilf(t->r[2] - .5f); if (a < top) a = top; if (b > top + STRIP_ROWS) b = top + STRIP_ROWS;
        if (a >= b) continue;
        const float k02 = t->k02, k01 = t->k01, k12 = t->k12;
        for (int r = a; r < b; r++) {
            if (!(rows >> (r - top) & 1)) continue;
            float s = r + .5f; if (touch) { if (s < t->r[0]) s = t->r[0]; if (s > t->r[2]) s = t->r[2]; }
            float lo = t->c[0] + k02 * (s - t->r[0]), hi = s < t->r[1] ? t->c[0] + k01 * (s - t->r[0]) : t->c[1] + k12 * (s - t->r[1]); if (lo > hi) { float x = lo; lo = hi; hi = x; }
            if (lo >= VIEW_W || hi <= 0) continue;
            const float at[4] = {t->base[0] + t->dr[0] * s, t->base[1] + t->dr[1] * s, t->base[2] + t->dr[2] * s, t->base[3] + t->dr[3] * s};
            int x = lo <= 0 ? 0 : (int)(lo + .5f), e = hi >= VIEW_W ? VIEW_W : (int)(hi + .5f);
            if (!touch) { if (x < e) { shade_run(w, t, at, r - top, r, x, e - x); if (k->veiled) veil_run(w, t, at, r - top, x, e - x); } }
            else { const uint32_t *h = w->have[r - top]; for (int j = x > 0 ? x - 1 : 0; j <= e && j < VIEW_W; j++) if (!(h[j >> 5] >> (j & 31) & 1)) { shade_run(w, t, at, r - top, r, j, 1); if (k->veiled) veil_run(w, t, at, r - top, j, 1); } }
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
static FASTMEM __attribute__((noinline)) void gaps(raster_work_t *w, const cmd_t *k, const uint16_t *p, int row, int x, int e) {
    for (int j = x; j < e; j++) {                // mostly whole words of pixels that are there
        uint32_t h = w->have[row][j >> 5] >> (j & 31); if (h == 0xffffffffu >> (j & 31)) { j |= 31; continue; } if (h & 1) continue;
        int a, b; if (!borrow(w, row, j, &a, &b)) { if (!w->touched) { w->touched = true; shade(w, k, w->strip, 0xffffffffu, true); } if (HAS(row, j)) continue; if (!borrow(w, row, j, &a, &b)) { w->shade[row][BORDER + j] = p[j]; w->veil[row][j] = 0; w->have[row][j >> 5] |= 1u << (j & 31); continue; } }
        w->shade[row][BORDER + j] = w->shade[a][BORDER + b]; w->veil[row][j] = w->veil[a][b];
    }
}
// Everything that is not plain colour on the picture: masks, blends other than alpha, shaded shapes. cov: 1 to 64.
static FASTMEM void span(raster_work_t *w, const cmd_t *k, uint16_t *p, int row, int x, int e, uint32_t cov) {
    if (k->mask_write) { uint8_t *m = w->mask[row]; if (cov == 64) memset(m + x, 64, e - x); else for (; x < e; x++) if (m[x] < cov) m[x] = cov; return; }
    const uint8_t *m = k->mask_read && w->masked ? w->mask[row] : NULL;
    if (k->kind == K_FLAT) {
        uint32_t a = (cov * k->alpha + 32) >> 6; if (!a) return;
        for (; x < e; x++) { uint32_t b = m ? (m[x] * a + 32) >> 6 : a; if (b) p[x] = b == 64 ? k->color : mix(p[x], k->color, b); }
    } else if (k->kind == K_TABLE) {
        const uint16_t *t = k->table;
        for (; x < e; x++) { uint32_t a = m ? (m[x] * cov + 32) >> 6 : cov, d = p[x]; if (!a) continue; uint32_t s = k->logic ? (d & k->keep) ^ k->color : (uint32_t)(t[d >> 11] | t[32 + (d >> 5 & 63)] | t[96 + (d & 31)]); p[x] = a == 64 ? s : mix(d, s, a); }
    } else {
        const uint16_t *c = w->shade[row] + BORDER; const uint8_t *veil = k->veiled ? w->veil[row] : NULL;
        gaps(w, k, p, row, x, e);
        uint32_t all = k->mode >= 3 ? cov : (cov * k->alpha + 32) >> 6;
        for (; x < e; x++) {
            uint32_t a = veil ? k->mode >= 3 ? cov : (veil[x] * cov + 32) >> 6 : all, d = p[x], s = c[x]; if (m) a = (a * m[x] + 32) >> 6; if (!a) continue;
            if (k->mode) {
                int r = s >> 11, g = s >> 5 & 63, b = s & 31, R = d >> 11, G = d >> 5 & 63, B = d & 31;
                if (k->mode <= 2) { int n = k->mode == 1 ? (int)a : -(int)a; p[x] = clip(R + ((r * n + 32) >> 6), 31) << 11 | clip(G + ((g * n + 32) >> 6), 63) << 5 | clip(B + ((b * n + 32) >> 6), 31); continue; }
                s = k->mode == 3 ? clip(r - R, 31) << 11 | clip(g - G, 63) << 5 | clip(b - B, 31) : (uint32_t)((r * R + 15) / 31 << 11 | (g * G + 31) / 63 << 5 | (b * B + 15) / 31);
            }
            p[x] = a == 64 ? s : mix(d, s, a);
        }
    }
}

enum { FLAT, LOGIC, SHADED, OTHER };
static inline __attribute__((always_inline)) void paint(raster_work_t *w, const cmd_t *k, uint16_t *p, int r, int x, int e, uint32_t cov, int how, uint32_t color, uint32_t alpha) {
    if (how == OTHER) { span(w, k, p, r, x, e, cov); return; }
    if (how == SHADED) {
        const uint16_t *c = w->shade[r] + BORDER; const uint32_t a = alpha == 64 ? cov : (cov * alpha + 32) >> 6;
        if (e - x == 1) { if (!HAS(r, x)) gaps(w, k, p, r, x, e); p[x] = mix(p[x], c[x], a); return; }
        gaps(w, k, p, r, x, e); if (a == 64) { memcpy(p + x, c + x, (size_t)(e - x) * 2); return; }
        if (e - x >= 16) { const vec_mix_t v = vec_mix_make(a); for (; (x + BORDER) & 7; x++) p[x] = mix(p[x], c[x], a); const int m = (e - x) >> 3; vec_mix(p + x, c + x, m, &v); x += m * 8; }
        for (; x < e; x++) p[x] = mix(p[x], c[x], a);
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
static inline __attribute__((always_inline)) void rows_of(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out, int how) {
    const uint32_t color = k->color, alpha = how == LOGIC ? k->keep : k->alpha;
    for (int r = 0; rows; rows >>= 1, r++) {
        if (!(rows & 1)) continue;
        int from = 0, sum = 0; uint32_t cov = 0; uint16_t *p = out + r * PANEL_W + BORDER; int32_t *acc = w->acc[r]; uint32_t *mark = w->mark[r];
        for (int i = 0; i < WORDS; i++) {
            uint32_t m = mark[i]; if (!m) continue;
            mark[i] = 0;
            for (int x = i * 32;; m >>= 1, x++) {
                if (!(m & 1)) { if (!m) break; int z = first_bit(m); m >>= z; x += z; }
                const int s = acc[x]; if (!s) continue;
                acc[x] = 0; const int e = x > VIEW_W ? VIEW_W : x;
                if (cov && e > from) paint(w, k, p, r, from, e, cov, how, color, alpha);
                from = e; sum += s; cov = ((sum < 0 ? -sum : sum) + 512) >> 10; if (cov > 64) cov = 64;
            }
        }
        if (cov && from < VIEW_W) paint(w, k, p, r, from, VIEW_W, cov, how, color, alpha);
    }
}
static FASTMEM void rows_flat(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_of(w, k, rows, out, FLAT); }
static FASTMEM void rows_logic(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_of(w, k, rows, out, LOGIC); }
static FASTMEM void rows_shaded(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_of(w, k, rows, out, SHADED); }
static FASTMEM void rows_other(raster_work_t *w, const cmd_t *k, uint32_t rows, uint16_t *out) { rows_of(w, k, rows, out, OTHER); }

static FASTMEM void resolve(const raster_t *q, raster_work_t *w, int cmd, int strip, uint16_t *out) {
    const cmd_t *k = &q->cmd[cmd];
    uint32_t rows = w->rows; w->rows = 0; if (!rows) return;
    if (k->kind == K_SHADED) { memset(w->have, 0, sizeof w->have); w->touched = false; w->strip = strip; shade(w, k, strip, rows, false); }
    const bool masks = k->mask_write || (k->mask_read && w->masked);
    if (k->kind == K_FLAT && !masks) rows_flat(w, k, rows, out); else if (k->kind == K_TABLE && k->logic && !masks) rows_logic(w, k, rows, out); else if (k->kind == K_SHADED && !k->mode && !k->veiled && !masks) rows_shaded(w, k, rows, out); else rows_other(w, k, rows, out);
}

// The last shape that covers the whole strip and lets nothing through: only pieces down the whole left side.
static FASTMEM int hidden(const raster_t *q, int strip) {
    int found = -1;
    for (int i = 0; i < RASTER_PARTS; i++) {
        int cmd = -1, sum = 0; bool whole = false;
        for (const chunk_t *k = q->part[i].first[strip]; k; k = k->next)
            for (const piece_t *p = k->p, *e = p + k->count; p < e; p++) {
                if (p->r0 == p->r1) { if (whole && sum) found = cmd; cmd = p->c0; const cmd_t *c = &q->cmd[cmd]; sum = 0; whole = !c->nothing && !c->mode && !c->mask_write && !c->mask_read && !c->veiled && c->alpha == 64; continue; }
                if (p->c0 | p->c1) whole = false; else if (p->r0 == 0 && p->r1 == STRIP_ROWS * 256) sum++; else if (p->r1 == 0 && p->r0 == STRIP_ROWS * 256) sum--; else whole = false;
            }
        if (whole && sum) found = cmd;
    }
    return found;
}
FASTMEM void raster_strip(raster_t *q, raster_work_t *w, int strip, uint16_t *out) {
    for (int r = 0; r < STRIP_ROWS; r++) { uint16_t *p = out + r * PANEL_W; fill(p, BORDER, 0); fill(p + BORDER, VIEW_W, q->bg); fill(p + BORDER + VIEW_W, BORDER, 0); }
    w->masked = false; bool black = !q->bg;
    const int first = hidden(q, strip);
    for (int i = 0; i < RASTER_PARTS; i++) {
        int cmd = -1; bool skip = false;
        for (const chunk_t *k = q->part[i].first[strip]; k; k = k->next)
            for (const piece_t *p = k->p, *e = p + k->count; p < e; p++) {
                if (p->r0 != p->r1) { if (!skip) add_edge(w, p); continue; }
                if (cmd >= 0 && !skip) resolve(q, w, cmd, strip, out);
                cmd = p->c0; const cmd_t *c = &q->cmd[cmd];
                if (c->clear) { memset(w->mask, 0, sizeof w->mask); w->masked = true; }
                // what comes under a shape that covers the strip, and darkening what is black already
                skip = c->nothing || (cmd < first && !c->mask_write) || (black && (c->mode == 2 || c->mode == 4)); if (!skip && !c->mask_write && (c->kind != K_FLAT || c->color)) black = false;
            }
        if (cmd >= 0 && !skip) resolve(q, w, cmd, strip, out);
    }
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

uint32_t raster_work_size(void) { return sizeof(raster_work_t); }
void raster_work_init(raster_work_t *w) { memset(w, 0, sizeof *w); }
raster_stats_t raster_stats(const raster_t *q) {
    raster_stats_t s = {0}; for (int i = 0; i < RASTER_PARTS; i++) { const raster_stats_t *p = &q->part[i].st; s.edges += p->edges; s.pieces += p->pieces; s.dropped += p->dropped; s.triangles += p->triangles; s.vertices += p->vertices; s.meshes += p->meshes; } return s;
}
raster_t *raster_open(const show_t *show, uint32_t pool) {
    raster_t *q = ALLOC(sizeof *q); if (!q) return NULL;
    q->show = show; q->loop = show_section(show, SEC_LOOPS); q->point = show_section(show, SEC_POINTS); q->tri = show_section(show, SEC_TRIANGLES); q->vertex = show_section(show, SEC_VERTICES);
    q->size = pool; if (!(q->pool = ALLOC(pool))) { raster_close(q); return NULL; }
    return q;
}
void raster_close(raster_t *q) { if (!q) return; free(q->pool); free(q); }
