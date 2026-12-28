// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// play DATA OUTDIR EVERY [FIRST [EVENTS]]: our player and renderer over the whole show at 30 pictures a second on the PC.
// GLOW=16: with the original's glow (1 to 15: less), GLOW=badge: in the scenes that have it on the badge. Picture i is written as OUTDIR/<i + FIRST>.ppm when i + FIRST is a multiple of EVERY; prints the work and the time for each scene.
#include "../main/glow.h"
#include "../main/glow_when.h"
#include "../main/raster.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
int main(int c, char **a) {
    if (c < 4) return 1;
    FILE *f = fopen(a[1], "rb"); if (!f) return 1; fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); void *data = aligned_alloc(16, (n + 15) & ~15); if (fread(data, 1, n, f) != (size_t)n) return 1; fclose(f);
    show_t *s = show_open(data, n, PANEL_H, PANEL_W); raster_t *r = s ? raster_open(s, 6 << 20) : NULL; if (!r) { puts("cannot open"); return 1; }
    show_grid(s, c < 6); raster_work_t *w = aligned_alloc(16, (raster_work_size() + 15) & ~15u); raster_work_init(w, malloc(raster_more_size())); static uint16_t fb[PANEL_H * PANEL_W] __attribute__((aligned(16))); const char *how = getenv("GLOW"); int glow = how ? atoi(how) : 0; int every = atoi(a[3]), first = c > 4 ? atoi(a[4]) : 0; float from = getenv("FROM") ? atof(getenv("FROM")) : 0, to = getenv("TO") ? atof(getenv("TO")) : 1e9;
    struct { double play, geo, strip, worst, edges, pieces, verts, tris, meshes; float at; int n, drop; } sc[17] = {0};
    for (int i = 0; i < 14230; i++) {
        float t = i * (1 / 30.); double t0 = now(); const show_draw_t *d; uint32_t bg; int m = show_picture(s, t, &d, &bg); if (t < from || t > to) continue;
        double t1 = now(); if (how && !strcmp(how, "badge")) glow = glow_when(t); raster_begin(r, d, m, bg); for (int k = 0; k < RASTER_PARTS; k++) raster_geometry(r, k); double t2 = now(); for (int k = 0; k < STRIPS; k++) raster_strip(r, w, k, fb + k * STRIP_ROWS * PANEL_W); if (glow) { static glow_t g[STRIPS]; static glow_room_t room; for (int k = 0; k < STRIPS; k++) glow_shrink(fb + k * STRIP_ROWS * PANEL_W, &g[k], &room); for (int k = 0; k < STRIPS; k++) glow_mix(fb + k * STRIP_ROWS * PANEL_W, &g[k ? k - 1 : k], &g[k], &g[k < STRIPS - 1 ? k + 1 : k], &room, glow); } double t3 = now();
        int k = t / (64 * 60 / 130.); raster_stats_t z = raster_stats(r); sc[k].n++; sc[k].play += t1 - t0; sc[k].geo += t2 - t1; sc[k].strip += t3 - t2; if (t3 - t0 > sc[k].worst) { sc[k].worst = t3 - t0; sc[k].at = t; } sc[k].edges += z.edges; sc[k].pieces += z.pieces; sc[k].verts += z.vertices; sc[k].tris += z.triangles; sc[k].meshes += z.meshes; sc[k].drop += z.dropped;
        if (every && (i + first) % every == 0) {
            char p[512]; snprintf(p, sizeof p, "%s/frame_%05d.ppm", a[2], i + first); if (!(f = fopen(p, "wb"))) return 1;
            fprintf(f, "P6 %d %d 255\n", PANEL_H, PANEL_W); static uint8_t o[PANEL_W][PANEL_H][3];
            for (int y = 0; y < PANEL_W; y++) for (int x = 0; x < PANEL_H; x++) { uint16_t v = fb[x * PANEL_W + PANEL_W - 1 - y]; o[y][x][0] = (v >> 11) * 255 / 31; o[y][x][1] = (v >> 5 & 63) * 255 / 63; o[y][x][2] = (v & 31) * 255 / 31; }
            fwrite(o, 1, sizeof o, f); fclose(f);
        }
    }
    puts("scene  play ms  geometry  strips   worst at          meshes  corners  triangles   edges   pieces  dropped");
    for (int k = 0; k < 17; k++) if (sc[k].n) { double q = sc[k].n; printf("%5d %8.2f %9.2f %7.2f %7.2f %7.2f %8.0f %8.0f %10.0f %7.0f %8.0f %8d\n", k + 1, sc[k].play / q, sc[k].geo / q, sc[k].strip / q, sc[k].worst, sc[k].at, sc[k].meshes / q, sc[k].verts / q, sc[k].tris / q, sc[k].edges / q, sc[k].pieces / q, sc[k].drop); }
    raster_close(r); show_close(s); return 0;
}
