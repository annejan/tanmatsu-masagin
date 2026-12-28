// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// compare TRACE DATA: runs our player over the times of an upstream trace and compares every draw: which mesh, where its corners land, its colour.
#include "../main/show.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void *load(const char *p, uint32_t *n) { FILE *f = fopen(p, "rb"); if (!f) exit(1); fseek(f, 0, SEEK_END); *n = ftell(f); rewind(f); void *d = aligned_alloc(16, (*n + 15) & ~15u); if (fread(d, 1, *n, f) != *n) exit(1); fclose(f); return d; }
typedef struct { int id; uint32_t st; float p[24]; } drawrec;
int main(int c, char **a) {
    if (c < 3) return 1;
    uint32_t n, z; const uint8_t *t = load(a[1], &n), *e = t + n; void *d = load(a[2], &z); show_t *s = show_open(d, z, 800, 480); if (!s) { puts("not a show"); return 1; }
    show_grid(s, !getenv("EVENTS"));
    static int vc[4096]; static float box[4096][4]; static drawrec q[4096]; int nq = 0; float time = 0; long pics = 0, badpics = 0, total = 0, badcount = 0, badpos = 0, badcol = 0, badbg = 0, badmesh = 0; int said = 0; double worst = 0; float from = getenv("FROM") ? atof(getenv("FROM")) : 0; float show = c > 3 ? atof(a[3]) : -1; static long hist[8]; static struct { long n, off; double sum, worst; } sc[20];
    while (t < e) {
        char k = *t++;
        if (k == 'F') { memcpy(&time, t, 4); t += 4; nq = 0; }
        else if (k == 'M') { int h[3]; memcpy(h, t, 12); t += 12; vc[h[0]] = h[1]; float *b = box[h[0]]; b[0] = b[1] = 9; b[2] = b[3] = -9; for (int i = 0; i < h[1]; i++) { float v[2]; memcpy(v, t + i * 24, 8); for (int j = 0; j < 2; j++) { b[j] = fminf(b[j], v[j]); b[j + 2] = fmaxf(b[j + 2], v[j]); } } t += h[1] * 24 + h[2] * 2; }
        else if (k == 'D') { memcpy(&q[nq], t, 104); t += 104; if (q[nq].id == -2) t += 64; else if (q[nq].id >= 0) nq++; }
        else if (k == 'E') {
            int x[4]; memcpy(x, t, 16); t += 16; const show_draw_t *w; uint32_t bg; int m = show_picture(s, time, &w, &bg), o = 0, bad = 0; pics++;
            if (((uint32_t)x[3] & 0xffffff) != (bg & 0xffffff)) { int f = 0; for (int j = 0; j < 24; j += 8) f |= abs((int)((uint32_t)x[3] >> j & 255) - (int)(bg >> j & 255)) > 1; badbg += f; bad |= f; }
            for (int i = 0; i < m; i++) {
                if (!w[i].mesh) continue;
                if (o >= nq) { o = nq + 1; break; }
                drawrec *r = &q[o++]; total++; float *b = box[r->id], *M = r->p;
                if ((int)(w[i].mesh->vertices & 0x7fffffff) != vc[r->id]) { badmesh++; bad = 1; continue; }
                double far = 0; bool seen = false; const float *H = w[i].hom;
                if (fabsf(time - show) < .01f) printf("%d mesh %d\n  up %9.3f %9.3f %9.3f | %9.3f %9.3f %9.3f | %8.4f %8.4f %8.4f\n  we %9.3f %9.3f %9.3f | %9.3f %9.3f %9.3f | %8.4f %8.4f %8.4f\n", i, r->id, M[0]*400+M[3]*400, M[4]*400+M[7]*400, M[12]*400+M[15]*400, M[3]*240-M[1]*240, M[7]*240-M[5]*240, M[15]*240-M[13]*240, M[3], M[7], M[15], H[0], H[3], H[6], H[1], H[4], H[7], H[2], H[5], H[8]);
                for (int j = 0; j < 4; j++) {
                    float X = b[j & 1 ? 2 : 0], Y = b[j & 2 ? 3 : 1]; const float *h = w[i].hom; double W = X * M[3] + Y * M[7] + M[15], px = ((X * M[0] + Y * M[4] + M[12]) / W * .5 + .5) * 800, py = (.5 - (X * M[1] + Y * M[5] + M[13]) / W * .5) * 480;
                    double V = X * h[2] + Y * h[5] + h[8], qx = (X * h[0] + Y * h[3] + h[6]) / V - .5, qy = (X * h[1] + Y * h[4] + h[7]) / V - .5; double f = hypot(px - qx, py - qy) / fmax(1, hypot(px - 400, py - 240) / 400); if (f > far || isnan(f)) far = f; seen |= px > -4000 && px < 4800 && py > -4000 && py < 4500;
                }
                if (seen) { hist[far < .01 ? 0 : far < .03 ? 1 : far < .1 ? 2 : far < .3 ? 3 : far < 1 ? 4 : far < 5 ? 5 : 6]++; if (far > worst) worst = far; int k = time / (64 * 60 / 130.); sc[k].n++; sc[k].off += !(far < .5); if (far < 1e6) sc[k].sum += far; if (far > sc[k].worst) sc[k].worst = far; }
                if (seen && !(far < .5)) { badpos++; bad = 1; if (said < 12 && time > from && !(pics % 37)) { said++; printf("%.3f draw %d mesh %d: %.2f px off\n", time, i, r->id, far); } }
                float dc = 0; for (int j = 0; j < 4; j++) dc = fmaxf(dc, fabsf(M[16 + j] - w[i].color[j])); if (dc > .01f && (r->st >> 24 & 7)) { badcol++; bad = 1; if (said < 12 && time > from && !(pics % 37)) { said++; printf("%.3f draw %d colour %.3f %.3f %.3f %.3f not %.3f %.3f %.3f %.3f\n", time, i, w[i].color[0], w[i].color[1], w[i].color[2], w[i].color[3], M[16], M[17], M[18], M[19]); } }
                if ((r->st & 15) == 2) for (int j = 0; j < 4; j++) if (fabsf(M[20 + j] - w[i].grow[j]) > .005f * fmaxf(1, fabsf(M[20 + j]))) { badcol++; bad = 1; break; }
            }
            if (o != nq) { badcount++; bad = 1; if (said < 12) { said++; printf("%.3f %d draws, upstream %d\n", time, o, nq); } }
            badpics += bad;
        }
    }
    printf("%ld pictures, %ld different; %ld draws; pictures with another count %ld, background %ld; draws: other mesh %ld, > 0.5 px off %ld, colour or growth %ld\n", pics, badpics, total, badcount, badbg, badmesh, badpos, badcol);
    printf("distance to upstream's corners: worst %.2f px, <.01: %ld, <.03: %ld, <.1: %ld, <.3: %ld, <1: %ld, <5: %ld, more: %ld\n", worst, hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6]);
    for (int k = 0; k < 16; k++) printf("scene %2d: %7ld draws on screen, %6ld off by > 0.5 px, mean %.3f worst %.2f\n", k + 1, sc[k].n, sc[k].off, sc[k].sum / fmax(1, sc[k].n), sc[k].worst); return 0;
}
