// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// See show.h. Matrices are rows times matrix, as in the original: a point is a row vector.
#include "show.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#include "esp_heap_caps.h"
#define ALLOC(n) heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM)
#define FASTMEM IRAM_ATTR
#else
#define ALLOC(n) calloc(1, n)
#define FASTMEM
#endif

#define PI2 6.28318530717958647692f
enum { M_MODEL, M_ROOT, M_ANCHOR, M_COLOR, M_TEXTURE, M_CAMERA, M_MODELCAM, M_AUX0, M_AUX1, M_PARENT, M_COUNT = 18 };
enum { OP_SCALE, OP_TRANSLATE, OP_ROTATE, OP_TRANSLATE_ROUTE, OP_ROTATE_ROUTE, OP_LOGSCALE, OP_SKEW, OP_PROJECT, OP_MUL = 10, OP_IDENTITY, OP_STORE, OP_INVERT, OP_LOAD, OP_GLOBAL };
enum { LOOP = 1, CLAMP = 2, UNIFORM = 4 };
enum { MAX_DRAWS = 1024 };

typedef struct { float m[4][4]; } mat_t;
typedef struct { mat_t m[M_COUNT]; float camera[4]; uint32_t stamp; } state_t;
typedef struct { float time; int entity; } event_t;

struct show {
    const show_file_t *f;
    const show_entity_t *ent; const uint16_t *order; const show_op_t *op; const show_fader_t *fader; const float *sample;
    const show_group_t *group; const uint16_t *groupmesh; const show_mesh_t *mesh; const show_route_t *route; const show_routepoint_t *rpt;
    int ents, width, height, ndraws, alive, opsrun, events, event;
    state_t **st, *pool; event_t *ev; uint16_t *live; int nlive; uint32_t stamp;
    struct { float from, life; } *span; float *until;
    show_draw_t *draw; uint32_t background;
    bool grid; float time, zoom, angle, px, py, tilt, aspect;
};

static const mat_t IDENT = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static inline float absmod(float v) { return v >= 0 ? v - floorf(v) : 1.f - (-v - floorf(-v)); }

static FASTMEM void mul(mat_t *r, const mat_t *a, const mat_t *b) {
    mat_t t;
    for (int i = 0; i < 4; i++) {
        const float x = a->m[i][0], y = a->m[i][1], z = a->m[i][2], w = a->m[i][3];
        for (int j = 0; j < 4; j++) t.m[i][j] = x * b->m[0][j] + y * b->m[1][j] + z * b->m[2][j] + w * b->m[3][j];
    }
    *r = t;
}
static void affine(mat_t *r, const float *a) { *r = IDENT; r->m[0][0] = a[0]; r->m[0][1] = a[1]; r->m[1][0] = a[2]; r->m[1][1] = a[3]; r->m[3][0] = a[4]; r->m[3][1] = a[5]; }
static void euler(mat_t *r, float x, float y, float z) {
    float sx = sinf(x), cx = cosf(x), sy = sinf(y), cy = cosf(y), sz = sinf(z), cz = cosf(z); *r = IDENT;
    r->m[0][0] = cy * cz; r->m[0][1] = cy * sz; r->m[0][2] = -sy; r->m[1][0] = sx * cz * sy - cx * sz; r->m[1][1] = sx * sz * sy + cx * cz; r->m[1][2] = sx * cy;
    r->m[2][0] = cx * cz * sy + sx * sz; r->m[2][1] = cx * sz * sy - sx * cz; r->m[2][2] = cx * cy;
}
static void invert(mat_t *m) {          // Gauss and Jordan with the largest pivot; a matrix without an inverse gives infinities, like the original
    double a[4][8]; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { a[i][j] = m->m[i][j]; a[i][j + 4] = i == j; }
    for (int c = 0; c < 4; c++) {
        int p = c; for (int r = c + 1; r < 4; r++) if (fabs(a[r][c]) > fabs(a[p][c])) p = r;
        for (int j = 0; j < 8; j++) { double t = a[p][j]; a[p][j] = a[c][j]; a[c][j] = t; }
        double d = 1 / a[c][c]; for (int j = 0; j < 8; j++) a[c][j] *= d;
        for (int r = 0; r < 4; r++) if (r != c) { double k = a[r][c]; if (k != 0) for (int j = 0; j < 8; j++) a[r][j] -= k * a[c][j]; }
    }
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) m->m[i][j] = a[i][j + 4];
}
// a rotation round the axis (x, y, z) of length 1; the original's sign
static void axis(mat_t *m, float x, float y, float z, float a) {
    float c = cosf(a), s = sinf(a); *m = IDENT;
    m->m[0][0] = (1 - x * x) * c + x * x; m->m[0][1] = (1 - c) * x * y - z * s; m->m[0][2] = (1 - c) * x * z + y * s;
    m->m[1][0] = (1 - c) * x * y + z * s; m->m[1][1] = (1 - y * y) * c + y * y; m->m[1][2] = (1 - c) * y * z - x * s;
    m->m[2][0] = (1 - c) * x * z - y * s; m->m[2][1] = (1 - c) * y * z + x * s; m->m[2][2] = (1 - z * z) * c + z * z;
}

static float hue(float a, float b, float h) { h = absmod(h); if (h < 1 / 6.f) return a + (b - a) * h * 6; if (h < .5f) return b; if (h < 2 / 3.f) return a + (b - a) * (2 / 3.f - h) * 6; return a; }
static void shade(const float *hsla, const mat_t *m, float *rgba) {      // hue, saturation, light, alpha through the colour matrix to red, green, blue, alpha
    float c[4]; for (int j = 0; j < 4; j++) c[j] = hsla[0] * m->m[0][j] + hsla[1] * m->m[1][j] + hsla[2] * m->m[2][j] + hsla[3] * m->m[3][j];
    float s = clamp01(c[1]), l = clamp01(c[2]); rgba[3] = clamp01(c[3]);
    if (s == 0) { rgba[0] = rgba[1] = rgba[2] = l; return; }
    float b = l <= .5f ? l * (1 + s) : l + s - l * s, a = 2 * l - b; rgba[0] = hue(a, b, c[0] + 1 / 3.f); rgba[1] = hue(a, b, c[0]); rgba[2] = hue(a, b, c[0] - 1 / 3.f);
}

static float fade(const show_t *s, int i, float x) {
    const show_fader_t *f = &s->fader[i]; if (f->fader >= 0) x = fade(s, f->fader, x);
    const float *a = f->a;
    switch (f->type) {
        case 0: { float p = clamp01(x) * (f->samples - 1); int k = p; if (k >= (int)f->samples - 1) return s->sample[f->sample + f->samples - 1]; const float *q = &s->sample[f->sample + k]; return q[0] + (q[1] - q[0]) * (p - k); }
        case 1: return (sinf(x * a[1] * PI2 + a[0]) + 1) * .5f;
        case 2: x = absmod(x * a[1] + a[0]); return x < .5f ? x * 2 : 1 - (x - .5f) * 2;
        case 3: return absmod(x * a[1] + a[0]) < .5f ? 0 : 1;
        case 4: return powf(x, a[0]) * (1 - x) + (1 - powf(1 - x, a[1])) * x;
        default: return (expf(a[0] * (1 - x) + a[1] * x) - a[2]) * a[3];
    }
}
static void route(const show_t *s, int i, float pos, float *o) {
    const show_route_t *r = &s->route[i]; const show_routepoint_t *p = &s->rpt[r->point]; int lo = 0, hi = r->points - 1;
    if (!(pos > 0)) hi = 0; else if (pos >= 1) lo = hi;
    if (lo == hi || !hi) { o[0] = p[lo].x; o[1] = p[lo].y; return; }
    pos *= p[hi].length; while (hi - lo > 1) { int m = (lo + hi) / 2; if (pos > p[m].length) lo = m; else hi = m; }
    float d = p[hi].length - p[lo].length, k = d > 0 ? (pos - p[lo].length) / d : 0; o[0] = p[lo].x + (p[hi].x - p[lo].x) * k; o[1] = p[lo].y + (p[hi].y - p[lo].y) * k;
}

static FASTMEM void run(show_t *s, const show_op_t *o, mat_t *m, float time) {
    if (o->op == OP_MUL) { mul(&m[o->index2], &m[o->index2], &m[o->index]); return; }
    if (o->op == OP_IDENTITY) { m[o->index] = IDENT; return; }
    if (o->op == OP_STORE) { m[o->index] = m[o->index2]; return; }
    if (o->op == OP_LOAD) { m[o->index2] = m[o->index]; return; }
    if (o->op == OP_INVERT) { invert(&m[o->index]); return; }
    float x, range = o->t1 - o->t0, v[4];
    if (range == 0) x = o->t0;
    else {
        x = (time - o->t0) / range;
        if (o->flags & CLAMP) { if (x < 0) x = 0; } else if (x < 0) return;
        if (o->flags & LOOP) x = fmodf(x, 1); else if (o->flags & CLAMP) { if (x > 1) x = 1; } else if (x >= 1) return;
    }
    if (o->fader >= 0) x = fade(s, o->fader, x);
    if (o->op == OP_GLOBAL) {
        static const float black[4] = {0, 0, 0, 1}; float c[4]; if (o->index) return;
        shade(black, &m[o->index2], c); s->background = 0xff000000u | (int)(c[0] * 255) << 16 | (int)(c[1] * 255) << 8 | (int)(c[2] * 255); return;
    }
    if (o->op == OP_LOGSCALE) for (int i = 0; i < 4; i++) v[i] = expf(logf(o->r0[i] + .000001f) * (1 - x) + logf(o->r1[i] + .000001f) * x);
    else for (int i = 0; i < 4; i++) v[i] = o->r0[i] + (o->r1[i] - o->r0[i]) * x;
    if (o->flags & UNIFORM) { v[0] *= v[2]; v[1] *= v[2]; v[2] = 1; }
    mat_t *d = &m[o->index], l;
    switch (o->op) {
        case OP_SCALE:
        case OP_LOGSCALE: for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) d->m[i][j] *= v[j]; return;
        case OP_TRANSLATE: for (int i = 0; i < 4; i++) { float w = d->m[i][3]; d->m[i][0] += w * v[0]; d->m[i][1] += w * v[1]; d->m[i][2] += w * v[2]; d->m[i][3] += w * v[3]; } return;
        case OP_ROTATE: euler(&l, v[0], v[1], v[2]); break;
        case OP_SKEW: l = IDENT; l.m[0][1] = tanf(v[1]); l.m[1][0] = tanf(v[0]); break;
        case OP_PROJECT: l = IDENT; l.m[2][0] = .2f; l.m[2][1] = .1f; l.m[2][2] = 0; break;
        case OP_TRANSLATE_ROUTE: if (o->index2 < 0) return; else { float p[2]; route(s, o->index2, v[2], p); l = IDENT; l.m[3][0] = p[0]; l.m[3][1] = p[1]; } break;
        case OP_ROTATE_ROUTE: if (o->index2 < 0) return; else { float p[2], q[2], b = v[1]; if (fabsf(b - v[0]) < .0001f) b = v[0] + .0001f; route(s, o->index2, v[2] - v[0], p); route(s, o->index2, v[2] + b, q); euler(&l, 0, 0, atan2f(q[1] - p[1], q[0] - p[0])); } break;
        default: return;
    }
    mul(d, d, &l);
}

static bool alive(const show_entity_t *e, float t) { return t >= 0 && !(e->life != 0 && t >= e->life); }

static state_t *state(show_t *s, int i) {
    if (!s->st[i]) {
        state_t *q = s->pool; if (q) s->pool = *(state_t **)q; else if (!(q = ALLOC(sizeof *q))) return NULL;
        for (int k = 0; k < M_COUNT; k++) q->m[k] = IDENT;
        affine(&q->m[M_ROOT], s->ent[i].root); affine(&q->m[M_ANCHOR], s->ent[i].anchor); memset(q->camera, 0, sizeof q->camera); q->stamp = 0; s->st[i] = q;
    }
    return s->st[i];
}

static FASTMEM void step_entity(show_t *s, int i) {
    const show_entity_t *e = &s->ent[i]; float t = s->time - e->delay; if (!alive(e, t)) return;
    state_t *q = state(s, i); if (!q || q->stamp == s->stamp) return;
    if (e->parent >= 0) {
        step_entity(s, e->parent); state_t *p = s->st[e->parent];
        if (p && alive(&s->ent[e->parent], t)) memcpy(&q->m[M_PARENT], &p->m[0], M_PARENT * sizeof(mat_t));      // the parent's clock is not asked: the original does it so
    }
    q->stamp = s->stamp; mat_t *m = q->m; m[M_MODEL] = m[M_MODELCAM] = m[M_COLOR] = m[M_TEXTURE] = m[M_CAMERA] = IDENT;
    if (e->flags >= 0) { const show_op_t *o = &s->op[e->op]; for (int k = 0; k < e->ops; k++) run(s, o + k, m, t); s->opsrun += e->ops; }
    else { mul(&m[M_MODEL], &m[M_ROOT], &m[M_ANCHOR]); mul(&m[M_MODEL], &m[M_MODEL], &m[M_PARENT]); m[M_MODELCAM] = m[M_MODEL]; }
    float x = 0;
    if (t < e->focus) { x = t / e->focus; x = x < .25f ? x / .25f : x < .75f ? 1 : (1 - x) / .25f; x *= x; }
    for (int j = 0; j < 4; j++) q->camera[j] = clamp01(x * m[M_CAMERA].m[0][j] + m[M_CAMERA].m[3][j]);
}

static void step(show_t *s) {
    s->stamp++; s->nlive = 0; s->opsrun = 0;
    for (int k = 0; k < s->ents; k++) { float t = s->time - s->span[k].from; if (t >= 0 && t < s->span[k].life) s->live[s->nlive++] = s->order[k]; }
    for (int k = 0; k < s->nlive; k++) step_entity(s, s->live[k]);
}

static void rect(const show_t *s, int i, const mat_t *m, float *r) {
    r[0] = r[1] = INFINITY; r[2] = r[3] = -INFINITY;                     // the box round a shape's box, or round the unit square
    static const float unit[4] = {0, 0, 1, 1}; const float *b = s->ent[i].group >= 0 ? s->group[s->ent[i].group].box : unit;
    for (int k = 0; k < 4; k++) {
        float x = b[k & 1 ? 2 : 0], y = b[k & 2 ? 3 : 1], X = x * m->m[0][0] + y * m->m[1][0] + m->m[3][0], Y = x * m->m[0][1] + y * m->m[1][1] + m->m[3][1];
        r[0] = fminf(r[0], X); r[1] = fminf(r[1], Y); r[2] = fmaxf(r[2], X); r[3] = fmaxf(r[3], Y);
    }
}

static void camera(show_t *s) {
    float weight = 0, angle = 0;
    for (int k = 0; k < s->nlive; k++) {
        const state_t *q = s->st[s->live[k]]; if (!q || !(q->camera[1] > 0)) continue;
        float a = atan2f(-q->m[M_MODELCAM].m[1][0], q->m[M_MODELCAM].m[1][1]);
        if (weight == 0) angle = a; else { float d = (a - angle) / PI2; angle += (d - rintf(d)) * PI2 * q->camera[1]; }
        weight += q->camera[1];
    }
    float c = cosf(angle), n = sinf(angle), px = 0, py = 0, zoom = 0, tilt = 0; int count = 0; weight = 0;
    mat_t turn = IDENT, m; turn.m[0][0] = turn.m[1][1] = c; turn.m[0][1] = -n; turn.m[1][0] = n;
    for (int k = 0; k < s->nlive; k++) {
        const state_t *q = s->st[s->live[k]]; if (!q || !(q->camera[0] > 0)) continue;
        float r[4], w = q->camera[0]; mul(&m, &q->m[M_MODELCAM], &turn); rect(s, s->live[k], &m, r); weight += w; count++; tilt += q->camera[2];
        zoom += logf(fmaxf((r[2] - r[0]) / s->aspect, r[3] - r[1])) * w; float X = (r[0] + r[2]) * .5f, Y = (r[1] + r[3]) * .5f; px += (X * c - Y * n) * w; py += (X * n + Y * c) * w;
    }
    s->zoom = expf(zoom / weight); s->px = px / weight; s->py = py / weight; s->angle = angle; s->tilt = count ? tilt / count : 0; if (s->zoom == 0) s->zoom = 1;
}

// Far zooms would eat the bits of a float: the whole world is then scaled and moved back to the camera.
static void normalize(show_t *s) {
    if (!(fabsf(log2f(s->zoom)) >= 6)) return;
    float k = 1 / s->zoom; s->zoom = 1; s->px *= k; s->py *= k; static const uint8_t which[4] = {M_MODEL, M_AUX0, M_PARENT + M_MODEL, M_PARENT + M_AUX0};
    for (int i = 0; i < s->ents; i++) if (s->st[i]) for (int j = 0; j < 4; j++) for (int r = 0; r < 4; r++) { float *v = s->st[i]->m[which[j]].m[r]; v[0] = v[0] * k - v[3] * s->px; v[1] = v[1] * k - v[3] * s->py; }
    s->px = s->py = 0;
}

static void view(const show_t *s, mat_t *v) {        // world to picture; z is the distance and becomes the divisor
    mat_t skew, st = IDENT, sc = IDENT, rot, cam; float cx = cosf(s->angle), sx = sinf(s->angle), k = .05f, d = k * 7.07f * s->zoom * s->zoom * .5f * s->tilt;
    axis(&skew, cx, sx, 0, k * PI2 * s->tilt); st.m[3][0] = sx * d; st.m[3][1] = -cx * d; sc.m[0][0] = sc.m[1][1] = 1 / s->zoom; axis(&rot, 0, 0, 1, -s->angle);
    mul(&cam, &skew, &st); mul(&cam, &cam, &sc); mul(&cam, &cam, &rot); cam.m[3][0] += s->px; cam.m[3][1] += s->py; cam.m[3][2] = -.5f;
    *v = IDENT; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) v->m[i][j] = cam.m[j][i];
    for (int j = 0; j < 3; j++) v->m[3][j] = -(cam.m[3][0] * v->m[0][j] + cam.m[3][1] * v->m[1][j] + cam.m[3][2] * v->m[2][j]);
    float zx = .5f * s->width / s->aspect, zy = -.5f * s->width / s->aspect;      // square pixels
    for (int i = 0; i < 4; i++) { float X = v->m[i][0], Y = v->m[i][1], Z = v->m[i][2]; v->m[i][0] = X * zx + Z * .5f * s->width; v->m[i][1] = Y * zy + Z * .5f * s->height; v->m[i][3] = Z; }
}

static show_draw_t *add(show_t *s) { return s->ndraws < MAX_DRAWS ? &s->draw[s->ndraws++] : NULL; }

// Deep in a zoom a shape can be 10^12 pixels wide with the camera in a hole of it. The product with the camera then loses
// all the digits that say where the hole is, and the shape covers the whole picture now and then: coloured flashes.
// If none of its edges comes near the view, the shape can as well be a small one round the same place: the picture is the same.
// Only for shapes of one colour: in a stroke or a colour that runs from corner to corner the size can be seen.
typedef struct { float x, y, reach; } sight_t;           // the place in the middle of the picture, and how far the corners are from it
static sight_t sight(const show_t *s, const mat_t *v) {
    const float a = v->m[0][0], b = v->m[0][1], c = v->m[0][3], d = v->m[1][0], e = v->m[1][1], f = v->m[1][3], g = v->m[3][0], h = v->m[3][1], i = v->m[3][3]; sight_t o = {0};
    for (int k = 0; k < 5; k++) {
        const float X = k == 0 ? s->width * .5f : k & 1 ? 0 : s->width, Y = k == 0 ? s->height * .5f : k < 3 ? 0 : s->height;
        const float p = a - X * c, q = d - X * f, r = X * i - g, t = b - Y * c, u = e - Y * f, w = Y * i - h, n = 1 / (p * u - q * t), x = (r * u - q * w) * n, y = (p * w - r * t) * n;
        if (k == 0) { o.x = x; o.y = y; } else o.reach = fmaxf(o.reach, hypotf(x - o.x, y - o.y));
    }
    return o;
}
#define HUGE_SHAPE 1e4f     // in heights of the view
static void nearer(const show_t *s, const show_mesh_t *mesh, const sight_t *e, mat_t *m) {
    const float size = fmaxf(fmaxf(fabsf(m->m[0][0]), fabsf(m->m[0][1])), fmaxf(fabsf(m->m[1][0]), fabsf(m->m[1][1]))); if (!(size > HUGE_SHAPE * e->reach) ) return;
    const float k = 1 / size, a = m->m[0][0] * k, b = m->m[0][1] * k, c = m->m[1][0] * k, d = m->m[1][1] * k, x0 = (m->m[3][0] - e->x) * k, y0 = (m->m[3][1] - e->y) * k; float least = INFINITY;
    const uint32_t *n = (const uint32_t *)show_section(s, SEC_LOOPS) + mesh->loop; const show_point_t *p = (const show_point_t *)show_section(s, SEC_POINTS) + mesh->point;
    for (uint32_t l = 0; l < mesh->loops; p += n[l], l++) {
        float x = p[n[l] - 1].x * a + p[n[l] - 1].y * c + x0, y = p[n[l] - 1].x * b + p[n[l] - 1].y * d + y0;
        for (uint32_t i = 0; i < n[l]; i++) {            // the distance from the middle of the view to this edge
            const float u = p[i].x * a + p[i].y * c + x0, w = p[i].x * b + p[i].y * d + y0, dx = u - x, dy = w - y, len = dx * dx + dy * dy; float t = len > 0 ? -(x * dx + y * dy) / len : 0; t = t < 0 ? 0 : t > 1 ? 1 : t;
            const float px = x + dx * t, py = y + dy * t, dist = px * px + py * py; if (dist < least) least = dist;
            x = u; y = w;
        }
    }
    least = sqrtf(least) * size; if (!(least > 8 * e->reach)) return;
    const float small = 4 * e->reach / least;
    for (int r = 0; r < 2; r++) for (int j = 0; j < 2; j++) m->m[r][j] *= small;
    m->m[3][0] = e->x + (m->m[3][0] - e->x) * small; m->m[3][1] = e->y + (m->m[3][1] - e->y) * small;
}

static void draws(show_t *s) {
    mat_t v, m; view(s, &v); s->ndraws = 0; const sight_t eye = sight(s, &v);
    for (int k = 0; k < s->nlive; k++) {
        int i = s->live[k]; const show_entity_t *e = &s->ent[i]; const state_t *q = s->st[i]; if (!q || e->flags < 0) continue;
        bool clear = e->flags & (VERB_ZCLEAR0 | VERB_ZCLEAR1); show_draw_t *d; if (e->group < 0) { if (clear && (d = add(s))) { d->mesh = NULL; d->clear = true; d->flags = e->flags; } continue; }
        m = q->m[M_MODEL]; for (int r = 0; r < 4; r++) m.m[r][3] = r == 3; const mat_t place = m; const show_group_t *g = &s->group[e->group]; bool any = false;
        for (int n = 0; n < g->meshes; n++) {
            const show_mesh_t *mesh = &s->mesh[s->groupmesh[g->mesh + n]]; float rgba[4] = {1, 1, 1, 1};
            if (e->flags & (VERB_COLOR | VERB_ALPHA)) { shade(mesh->hsla, &q->m[M_COLOR], rgba); if (rgba[3] == 0 && (e->flags & VERB_ALPHA)) continue; }
            if (!(d = add(s))) break;
            m = place; if (!(e->flags & VERB_TEXTURE) && !(mesh->vertices >> 31)) nearer(s, mesh, &eye, &m); mul(&m, &m, &v);
            d->mesh = mesh; d->flags = e->flags; d->clear = clear && !any; any = true; memcpy(d->color, rgba, sizeof rgba);
            for (int r = 0; r < 3; r++) { const float *w = m.m[r == 2 ? 3 : r]; d->hom[r * 3] = w[0]; d->hom[r * 3 + 1] = w[1]; d->hom[r * 3 + 2] = w[3]; }
            for (int j = 0; j < 4; j++) d->grow[j] = q->m[M_TEXTURE].m[0][j] + q->m[M_TEXTURE].m[1][j] + q->m[M_TEXTURE].m[2][j] + q->m[M_TEXTURE].m[3][j];
        }
        if (clear && !any && (d = add(s))) { d->mesh = NULL; d->clear = true; d->flags = e->flags; }
    }
}

static int by_time(const void *a, const void *b) { float x = ((const event_t *)a)->time, y = ((const event_t *)b)->time; return (x > y) - (x < y); }

int show_picture(show_t *s, float time, const show_draw_t **d, uint32_t *background) {
    float from = s->time; const float STEP = 1 / 60.f;
    // What a shape leaves to its children stays as it was when it ended, so each end between two pictures is a step of its own.
    // A long jump also needs the camera on the way, because of normalize().
    if (s->grid) { if (time - from >= STEP) for (float t = from; t < time; t += STEP) { s->time = t; step(s); } }
    else while (time - s->time > STEP * .5f) {
        float next = s->time + .25f; bool cam = true; while (s->event < s->events && s->ev[s->event].time <= s->time) s->event++;
        if (s->event < s->events && s->ev[s->event].time - STEP * .25f < next) { next = s->ev[s->event++].time - STEP * .25f; cam = false; }
        if (next >= time) break;
        if (next <= s->time) continue;
        s->time = next; step(s); if (cam || time - from > 1) { camera(s); normalize(s); }
    }
    // states that nobody will ask for again go back to the pool
    for (int i = 0; i < s->ents; i++) if (s->st[i] && s->until[i] + .1f < s->time) { *(state_t **)s->st[i] = s->pool; s->pool = s->st[i]; s->st[i] = NULL; }
    s->time = time; step(s); camera(s); draws(s); normalize(s); s->alive = s->nlive; *d = s->draw; *background = s->background; return s->ndraws;
}

void show_rewind(show_t *s) {
    for (int i = 0; i < s->ents; i++) if (s->st[i]) { *(state_t **)s->st[i] = s->pool; s->pool = s->st[i]; s->st[i] = NULL; }
    float c[4]; mat_t m = IDENT; const float bg[4] = {s->f->background[0], s->f->background[1], s->f->background[2], 1}; shade(bg, &m, c);
    s->background = 0xff000000u | (int)(c[0] * 255) << 16 | (int)(c[1] * 255) << 8 | (int)(c[2] * 255); s->time = 0; s->event = 0; s->zoom = 1; s->angle = s->px = s->tilt = 0; s->py = .5f;
}

void show_grid(show_t *s, bool on) { s->grid = on; }
const show_file_t *show_file(const show_t *s) { return s->f; }
const void *show_section(const show_t *s, int i) { return (const char *)s->f + s->f->sec[i].offset; }
void show_stats(const show_t *s, int *a, int *o) { *a = s->alive; *o = s->opsrun; }

show_t *show_open(const void *data, uint32_t size, int width, int height) {
    const show_file_t *f = data; if (size < sizeof *f || memcmp(f->magic, "MASA", 4) || f->version != 1 || f->size != size) return NULL;
    show_t *s = ALLOC(sizeof *s); if (!s) return NULL;
    s->f = f; s->width = width; s->height = height; s->aspect = 16 / 9.f; int n = s->ents = f->sec[SEC_ENTITIES].count;
    s->ent = show_section(s, SEC_ENTITIES); s->order = show_section(s, SEC_ORDER); s->op = show_section(s, SEC_OPS); s->fader = show_section(s, SEC_FADERS); s->sample = show_section(s, SEC_SAMPLES);
    s->group = show_section(s, SEC_GROUPS); s->groupmesh = show_section(s, SEC_GROUPMESHES); s->mesh = show_section(s, SEC_MESHES); s->route = show_section(s, SEC_ROUTES); s->rpt = show_section(s, SEC_ROUTEPOINTS);
    s->st = ALLOC(n * sizeof *s->st); s->ev = ALLOC(2 * n * sizeof *s->ev); s->live = ALLOC(n * sizeof *s->live); s->span = ALLOC(n * sizeof *s->span); s->until = ALLOC(n * sizeof *s->until); s->draw = ALLOC(MAX_DRAWS * sizeof *s->draw);
    if (!s->st || !s->ev || !s->live || !s->span || !s->until || !s->draw) { show_close(s); return NULL; }
    for (int i = 0; i < n; i++) { const show_entity_t *e = &s->ent[s->order[i]]; s->span[i].from = e->delay; s->span[i].life = e->life != 0 ? e->life : INFINITY; }
    for (int i = n - 1; i >= 0; i--) {                       // children come after their parents in the file
        const show_entity_t *e = &s->ent[i]; float end = e->life != 0 ? e->delay + e->life : INFINITY; if (end > s->until[i]) s->until[i] = end;
        if (e->parent >= 0) {
            const show_entity_t *p = &s->ent[e->parent]; if (s->until[i] > s->until[e->parent]) s->until[e->parent] = s->until[i];
            if (p->life != 0 && end > p->delay + p->life) { s->ev[s->events++] = (event_t){p->delay + p->life, i}; if (e->delay > p->delay && end > e->delay + p->life) s->ev[s->events++] = (event_t){e->delay + p->life, i}; }
        }
    }
    qsort(s->ev, s->events, sizeof *s->ev, by_time); show_rewind(s); return s;
}
void show_close(show_t *s) {
    if (!s) return;
    if (s->st) for (int i = 0; i < s->ents; i++) free(s->st[i]);
    while (s->pool) { state_t *q = s->pool; s->pool = *(state_t **)q; free(q); }
    free(s->st); free(s->ev); free(s->live); free(s->span); free(s->until); free(s->draw); free(s);
}
