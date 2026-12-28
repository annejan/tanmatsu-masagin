// See raster.h.
//
// A panel row is a column of the picture: row r = x, and along the row c = VIEW_W + BORDER - y, both counted in the
// 450 pixels between the two black borders. An outline is a closed loop. Each of its edges adds, in each row that it
// crosses, the signed area to its right; the running sum along the row is then how much of each pixel the shape
// covers. Only cells that an edge touched are looked at, everything between two of them is one flat run.
#include "raster.h"
#include <math.h>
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
enum { WORDS = (VIEW_W + 2 + 31) / 32, PIECES = 31, MAX_CMDS = 1024 };

typedef struct { uint16_t c0, c1, r0, r1; } piece_t;     // columns in 1/128, rows in 1/256 from the top of the strip; r0 > r1 is an edge that goes up. r0 == r1 starts a command: c0 is its number
typedef struct chunk { struct chunk *next; uint32_t count; piece_t p[PIECES]; } chunk_t;
typedef struct { float r[3], c[3], base[4], dr[4], dc[4]; } tri_t;      // a shaded triangle: colour = base + dr * row + dc * column
typedef struct tref { struct tref *next; const tri_t *t; } tref_t;

enum { K_FLAT, K_TABLE, K_SHADED };
typedef struct {
    uint8_t kind, alpha;                // alpha 0 to 64
    bool clear, mask_write, mask_read, nothing;
    uint16_t color;
    tref_t **tris;                      // for each strip
    uint16_t *table;                    // red 32, green 64, blue 32: what the pixel below becomes
    int8_t mode;                        // 0 alpha, 1 add, 2 subtract, 3 colour minus what is there, 4 multiply
} cmd_t;

typedef struct { uint8_t *mem; uint32_t size, used; chunk_t *first[STRIPS], *last[STRIPS]; int cmd, from, to; raster_stats_t st; } part_t;

struct raster {
    const show_t *show; const uint32_t *loop; const show_point_t *point; const uint16_t *tri; const show_vertex_t *vertex;
    const show_draw_t *draw; int draws; uint16_t bg; part_t part[RASTER_PARTS]; cmd_t cmd[MAX_CMDS];
};
struct raster_work {
    int32_t acc[STRIP_ROWS][VIEW_W + 2]; uint32_t mark[STRIP_ROWS][WORDS]; uint32_t rows;
    uint8_t mask[STRIP_ROWS][VIEW_W]; bool masked;
    uint32_t shade[VIEW_W];
};

static inline uint16_t rgb565(const float *c) { return (int)(c[0] * 31 + .5f) << 11 | (int)(c[1] * 63 + .5f) << 5 | (int)(c[2] * 31 + .5f); }

// ------------------------------------------------------------------ geometry

static void *take(part_t *p, uint32_t n) { n = (n + 7) & ~7u; if (p->used + n > p->size) { p->st.dropped++; return NULL; } void *m = p->mem + p->used; p->used += n; return m; }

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
static inline float snap(float r) { return r > -1e6f && r < 1e6f ? rintf(r * 256) : r * 256; }

static inline void project(const float *h, float x, float y, float *C, float *R, float *W) { *C = x * h[0] + y * h[3] + h[6]; *R = x * h[1] + y * h[4] + h[7]; *W = x * h[2] + y * h[5] + h[8]; }

static FASTMEM void outline(raster_t *q, part_t *p, sink_t *s, const show_mesh_t *m, const float *h, bool flat) {
    const show_point_t *v = q->point + m->point; const uint32_t *n = q->loop + m->loop; pen_t pen = {.s = s};
    for (uint32_t l = 0; l < m->loops; v += n[l], l++) {
        p->st.vertices += n[l];
        if (flat) {
            const float a = h[0], b = h[3], c = h[6], d = h[1] * 256, e = h[4] * 256, f = h[7] * 256; const show_point_t *w = v, *end = v + n[l];
            for (; w < end; w++) { float R = w->x * d + w->y * e + f; corner(&pen, w->x * a + w->y * b + c, R > -1e7f && R < 1e7f ? rintf(R) : R, false); }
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

static void shaded(raster_t *q, part_t *p, cmd_t *k, const show_mesh_t *m, const float *h, const float *color) {
    const uint16_t *t = q->tri + m->triangle * 3; const show_vertex_t *v = q->vertex + m->vertex; p->st.triangles += m->triangles;
    k->tris = take(p, STRIPS * sizeof *k->tris); if (!k->tris) return; memset(k->tris, 0, STRIPS * sizeof *k->tris);
    for (uint32_t i = m->triangles; i--;) {
        const uint16_t *f = t + i * 3; float c[3], r[3]; bool bad = false;
        for (int j = 0; j < 3; j++) { float W; project(h, v[f[j]].x, v[f[j]].y, &c[j], &r[j], &W); if (W < NEAR) bad = true; c[j] /= W; r[j] /= W; }
        if (bad) continue;
        float lo = fminf(r[0], fminf(r[1], r[2])), hi = fmaxf(r[0], fmaxf(r[1], r[2])), l = fminf(c[0], fminf(c[1], c[2])), g = fmaxf(c[0], fmaxf(c[1], c[2]));
        if (hi <= 0 || lo >= PANEL_H || g <= 0 || l >= VIEW_W) continue;
        float x1 = r[1] - r[0], x2 = r[2] - r[0], y1 = c[1] - c[0], y2 = c[2] - c[0], det = x1 * y2 - x2 * y1; if (fabsf(det) < 1e-4f) continue;
        tri_t *n = take(p, sizeof *n); if (!n) return; det = 1 / det;
        for (int j = 0; j < 4; j++) {
            float z[3]; for (int e = 0; e < 3; e++) z[e] = (v[f[e]].argb >> (j == 3 ? 24 : 16 - 8 * j) & 255) * color[j];
            float a = z[1] - z[0], b = z[2] - z[0]; n->dr[j] = (a * y2 - b * y1) * det; n->dc[j] = (b * x1 - a * x2) * det; n->base[j] = z[0] - n->dr[j] * r[0] - n->dc[j] * c[0];
        }
        memcpy(n->r, r, sizeof r); memcpy(n->c, c, sizeof c);
        for (int s = lo < 0 ? 0 : (int)lo / STRIP_ROWS, e = hi >= PANEL_H ? STRIPS - 1 : (int)hi / STRIP_ROWS; s <= e; s++) { tref_t *z = take(p, sizeof *z); if (!z) return; z->t = n; z->next = k->tris[s]; k->tris[s] = z; }
    }
}

static inline float sat(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

void raster_geometry(raster_t *q, int part) {
    part_t *p = &q->part[part]; p->used = 0; memset(p->first, 0, sizeof p->first); memset(p->last, 0, sizeof p->last); memset(&p->st, 0, sizeof p->st);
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
        else if (gouraud) { k->kind = K_SHADED; shaded(q, p, k, m, h, c); if (!k->tris) { k->nothing = true; continue; } }
        else if (k->mode) {
            uint16_t *x = take(p, 128 * sizeof *x); if (!x) { k->nothing = true; continue; }
            k->kind = K_TABLE; k->table = x; k->alpha = 64;
            for (int j = 0; j < 3; j++) { int n = j == 1 ? 64 : 32; for (int e = 0; e < n; e++) { float z = e / (n - 1.f), y = k->mode == 1 ? z + c[j] * c[3] : k->mode == 2 ? z - c[j] * c[3] : k->mode == 3 ? c[j] - z : z * c[j]; *x++ = (int)(sat(y) * (n - 1) + .5f) << (j == 0 ? 11 : j == 1 ? 5 : 0); } }
        } else { k->kind = K_FLAT; k->color = rgb565(c); k->alpha = c[3] * 64 + .5f; if (!k->alpha) { k->nothing = true; continue; } }
        p->st.meshes++;
        if (grow && !(d->grow[0] >= 1 && d->grow[1] == 0)) { if (d->grow[0] > 0 && m->triangles) growing(q, p, &s, m, h, d->grow); }
        else outline(q, p, &s, m, h, flat);
    }
}

// ------------------------------------------------------------------ strips

static inline FASTMEM void cell(raster_work_t *w, int row, int x, int dy, int mean) {      // mean: 0 to 256, how far to the right inside the cell the edge is
    int32_t *a = &w->acc[row][x]; a[0] += dy * (256 - mean); a[1] += dy * mean; w->mark[row][x >> 5] |= 1u << (x & 31); w->mark[row][(x + 1) >> 5] |= 1u << ((x + 1) & 31);
}
static inline FASTMEM void slice(raster_work_t *w, int row, int a, int b, int dy) {        // columns in 1/128, inside one row
    int x = a >> 7, y = b >> 7; if (x == y) { cell(w, row, x, dy, a + b - (x << 8)); return; }
    if (a > b) { int t = a; a = b; b = t; x = a >> 7; y = b >> 7; }
    int k = (dy * 65536) / (b - a), done = 0;
    for (int from = a; x <= y; x++) { int to = x == y ? b : (x + 1) << 7, sum = x == y ? dy : (k * (to - a)) >> 16; if (to > from) cell(w, row, x, sum - done, from + to - (x << 8)); done = sum; from = to; }
}
static FASTMEM void add_edge(raster_work_t *w, const piece_t *p) {
    int c0 = p->c0, c1 = p->c1, r0 = p->r0, r1 = p->r1, sign = 1; if (r0 > r1) { int t = r0; r0 = r1; r1 = t; t = c0; c0 = c1; c1 = t; sign = -1; }
    int a = r0 >> 8, b = (r1 - 1) >> 8; w->rows |= ((2u << b) - 1) & ~((1u << a) - 1);
    if (a == b) { slice(w, a, c0, c1, (r1 - r0) * sign); return; }
    if (c0 == c1) {
        int x = c0 >> 7, mean = (c0 & 127) * 2; cell(w, a, x, (256 - (r0 & 255)) * sign, mean); for (int r = a + 1; r < b; r++) cell(w, r, x, 256 * sign, mean); cell(w, b, x, (r1 - (b << 8)) * sign, mean); return;
    }
    float k = (float)(c1 - c0) / (r1 - r0), c = c0 + k * (((a + 1) << 8) - r0); int from = c0, to = c; k *= 256; slice(w, a, from, to, (256 - (r0 & 255)) * sign);
    for (int r = a + 1; r < b; r++) { from = to; c += k; to = c; if (to < 0) to = 0; if (to > VIEW_W * 128) to = VIEW_W * 128; slice(w, r, from, to, 256 * sign); }
    slice(w, b, to, c1, (r1 - (b << 8)) * sign);
}

static inline uint16_t mix(uint16_t d, uint16_t s, uint32_t k) {     // k of 64
    uint32_t n = 64 - k, rb = ((d & 0xf81f) * n + (s & 0xf81f) * k + 0x10020) >> 6, g = ((d & 0x7e0) * n + (s & 0x7e0) * k + 0x400) >> 6; return (rb & 0xf81f) | (g & 0x7e0);
}
static inline FASTMEM void fill(uint16_t *p, int n, uint16_t c) {
    if (((uintptr_t)p & 2) && n) { *p++ = c; n--; }
    uint32_t v = c * 0x10001u, *q = (uint32_t *)p; for (; n >= 8; n -= 8, q += 4) q[0] = q[1] = q[2] = q[3] = v;
    for (; n >= 2; n -= 2) *q++ = v;
    if (n) *(uint16_t *)q = c;
}
static inline int first_bit(uint32_t v) { static const uint8_t T[32] = {0, 1, 28, 2, 29, 14, 24, 3, 30, 22, 20, 15, 25, 17, 4, 8, 31, 27, 13, 23, 21, 19, 16, 7, 26, 12, 18, 6, 11, 5, 10, 9}; return T[((v & -v) * 0x077cb531u) >> 27]; }

static const uint8_t DITHER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

// the colours of a shaded shape along one row; the top byte is 255 minus alpha's twin: pixels that no triangle has are 0
static void shades(raster_work_t *w, const tref_t *t, int row, int from, int to) {
    memset(w->shade + from, 0, (to - from) * 4); float s = row + .5f;
    for (; t; t = t->next) {
        const tri_t *q = t->t; float lo = 1e9f, hi = -1e9f;
        for (int j = 0; j < 3; j++) { int k = j == 2 ? 0 : j + 1; float a = q->r[j], b = q->r[k]; if ((a <= s) == (b <= s)) continue; float c = q->c[j] + (q->c[k] - q->c[j]) * (s - a) / (b - a); if (c < lo) lo = c; if (c > hi) hi = c; }
        if (hi < from || lo > to) continue;
        int a = lo <= from ? from : (int)(lo + .5f), b = hi >= to ? to : (int)(hi + .5f); if (a >= b) continue;
        int32_t v[4], d[4]; for (int j = 0; j < 4; j++) { float z = q->base[j] + q->dr[j] * s + q->dc[j] * (a + .5f); v[j] = z * 65536; d[j] = q->dc[j] * 65536; }
        for (int x = a; x < b; x++) {
            uint32_t c = 0; for (int j = 0; j < 4; j++) { int z = v[j] >> 16; z = z < 0 ? 0 : z > 255 ? 255 : z; if (j == 3) z = 1 + (z * 254 + 127) / 255; c |= (uint32_t)z << (j == 3 ? 24 : 16 - 8 * j); v[j] += d[j]; }
            w->shade[x] = c;
        }
    }
    uint32_t last = 0; for (int x = from; x < to; x++) if (w->shade[x]) last = w->shade[x]; else w->shade[x] = last;       // the edge pixels whose middle is outside
    last = 0; for (int x = to; x-- > from;) if (w->shade[x]) last = w->shade[x]; else w->shade[x] = last;
}

static FASTMEM void span(raster_work_t *w, const cmd_t *k, uint16_t *p, int row, int panel_row, int x, int e, uint32_t cov) {        // cov: 1 to 64
    if (k->mask_write) { uint8_t *m = w->mask[row]; if (cov == 64) memset(m + x, 64, e - x); else for (; x < e; x++) if (m[x] < cov) m[x] = cov; return; }
    const uint8_t *m = k->mask_read && w->masked ? w->mask[row] : NULL;
    if (k->kind == K_FLAT) {
        uint32_t a = cov == 64 ? k->alpha : (cov * k->alpha + 32) >> 6; if (!a) return;
        if (m) { for (; x < e; x++) if (m[x]) p[x] = mix(p[x], k->color, m[x] == 64 ? a : (m[x] * a + 32) >> 6); }
        else if (a == 64) fill(p + x, e - x, k->color);
        else { const uint32_t n = 64 - a, rb = (k->color & 0xf81f) * a + 0x10020, g = (k->color & 0x7e0) * a + 0x400; for (; x < e; x++) { uint32_t d = p[x]; p[x] = ((((d & 0xf81f) * n + rb) >> 6) & 0xf81f) | ((((d & 0x7e0) * n + g) >> 6) & 0x7e0); } }
    } else if (k->kind == K_TABLE) {
        const uint16_t *t = k->table;
        for (; x < e; x++) { uint32_t a = m ? (m[x] * cov + 32) >> 6 : cov, d = p[x]; if (!a) continue; uint16_t s = t[d >> 11] | t[32 + (d >> 5 & 63)] | t[96 + (d & 31)]; p[x] = a == 64 ? s : mix(d, s, a); }
    } else {
        const uint8_t *D = DITHER[panel_row & 3];
        for (; x < e; x++) {
            uint32_t c = w->shade[x], a = cov * ((c >> 24) - 1); if (!c) continue; if (m) a = a * m[x] >> 6; a = (a + 127) / 254; if (!a) continue;
            uint32_t d = p[x], o = D[x & 3], r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
            if (k->mode == 0) { r = (r * 31 * 16 + o * 255 + 127) / (255 * 16); g = (g * 63 * 16 + o * 255 + 127) / (255 * 16); b = (b * 31 * 16 + o * 255 + 127) / (255 * 16); p[x] = mix(d, (r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (b > 31 ? 31 : b), a); }
            else if (k->mode >= 3) {          // 4 multiplies, 3 is the shade minus what is there; alpha has no part in both
                uint32_t A = m ? cov * m[x] >> 6 : cov, dr = d >> 11, dg = d >> 5 & 63, db = d & 31; if (!A) continue;
                if (k->mode == 4) { r = (r * dr + 127) / 255; g = (g * dg + 127) / 255; b = (b * db + 127) / 255; } else { r = (r * 31 + 127) / 255; g = (g * 63 + 127) / 255; b = (b * 31 + 127) / 255; r = r > dr ? r - dr : 0; g = g > dg ? g - dg : 0; b = b > db ? b - db : 0; }
                p[x] = mix(d, r << 11 | g << 5 | b, A);
            } else { int s = k->mode == 2 ? -1 : 1, R = (int)(d >> 11) + s * (int)((r * a * 31) / (255 * 64)), G = (int)(d >> 5 & 63) + s * (int)((g * a * 63) / (255 * 64)), B = (int)(d & 31) + s * (int)((b * a * 31) / (255 * 64)); R = R < 0 ? 0 : R > 31 ? 31 : R; G = G < 0 ? 0 : G > 63 ? 63 : G; B = B < 0 ? 0 : B > 31 ? 31 : B; p[x] = R << 11 | G << 5 | B; }
        }
    }
}

static FASTMEM void resolve(const raster_t *q, raster_work_t *w, int cmd, int strip, uint16_t *out) {
    const cmd_t *k = &q->cmd[cmd]; if (k->clear) { memset(w->mask, 0, sizeof w->mask); w->masked = true; }
    for (uint32_t rows = w->rows; rows; rows &= rows - 1) {
        int r = first_bit(rows), from = 0, sum = 0; uint16_t *p = out + r * PANEL_W + BORDER; int32_t *acc = w->acc[r];
        if (k->kind == K_SHADED && !k->nothing) {
            int lo = VIEW_W, hi = 0; for (int i = 0; i < WORDS; i++) if (w->mark[r][i]) { if (lo == VIEW_W) lo = i * 32; hi = i * 32 + 32; }
            (void)hi; if (lo < VIEW_W) shades(w, k->tris[strip], strip * STRIP_ROWS + r, lo, VIEW_W);
        }
        for (int i = 0; i < WORDS; i++) {
            uint32_t m = w->mark[r][i]; w->mark[r][i] = 0;
            for (; m; m &= m - 1) {
                int x = i * 32 + first_bit(m), s = acc[x]; acc[x] = 0; if (!s) continue;
                if (x > VIEW_W) x = VIEW_W;
                if (x > from) { int c = ((sum < 0 ? -sum : sum) + 512) >> 10; if (c) span(w, k, p, r, strip * STRIP_ROWS + r, from, x, c > 64 ? 64 : c); from = x; }
                sum += s;
            }
        }
        if (from < VIEW_W) { int c = ((sum < 0 ? -sum : sum) + 512) >> 10; if (c) span(w, k, p, r, strip * STRIP_ROWS + r, from, VIEW_W, c > 64 ? 64 : c); }
    }
    w->rows = 0;
}

FASTMEM void raster_strip(raster_t *q, raster_work_t *w, int strip, uint16_t *out) {
    for (int r = 0; r < STRIP_ROWS; r++) { uint16_t *p = out + r * PANEL_W; fill(p, BORDER, 0); fill(p + BORDER, VIEW_W, q->bg); fill(p + BORDER + VIEW_W, BORDER, 0); }
    w->masked = false;
    for (int i = 0; i < RASTER_PARTS; i++) {
        int cmd = -1;
        for (const chunk_t *k = q->part[i].first[strip]; k; k = k->next)
            for (const piece_t *p = k->p, *e = p + k->count; p < e; p++) {
                if (p->r0 != p->r1) { add_edge(w, p); continue; }
                if (cmd >= 0) resolve(q, w, cmd, strip, out);
                cmd = p->c0;
            }
        if (cmd >= 0) resolve(q, w, cmd, strip, out);
    }
}

// ------------------------------------------------------------------ frame

void raster_begin(raster_t *q, const show_draw_t *d, int n, uint32_t bg) {
    if (n > MAX_CMDS) n = MAX_CMDS;
    q->draw = d; q->draws = n; float c[3] = {(bg >> 16 & 255) / 255.f, (bg >> 8 & 255) / 255.f, (bg & 255) / 255.f}; q->bg = rgb565(c);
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
    for (int i = 0; i < RASTER_PARTS; i++) { q->part[i].size = pool; if (!(q->part[i].mem = ALLOC(pool))) { raster_close(q); return NULL; } }
    return q;
}
void raster_close(raster_t *q) { if (!q) return; for (int i = 0; i < RASTER_PARTS; i++) free(q->part[i].mem); free(q); }
