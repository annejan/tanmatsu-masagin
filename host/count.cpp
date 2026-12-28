// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Counts what a picture of the show costs, from the trace of ref_glue.cpp. PC only.
//   count TRACE        a table for each scene (64 beats at 130 a minute) and one for the show
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>
#include <string>
using namespace std;
enum { W = 800, H = 480, TOP = 15, BOT = 465 };
struct V { float x, y, z; uint32_t c; float u, v; };
struct Mesh { vector<V> v; vector<uint16_t> i; bool gouraud = false, alpha = false; vector<pair<int,int>> edge; float x0, y0, x1, y1; };
static map<int, Mesh> meshes;
struct Frame { double v[32]; };
enum { DRAWS, DRAWSEEN, TRIS, VERTS, TRISEEN, VERTSEEN, DEGEN, PIX, OPAQUE, BLEND, GOUR, TEX, MASK, EDGES, CROSS, CROSSALL, ALIVE, OPS, SPANS, ZERO, GTRI, TTRI, N };
static const char *names[N] = {"draw calls","draws on screen","triangles","vertices","triangles on screen","vertices of draws on screen","degenerate on screen","pixels filled","  opaque flat","  blended flat","  gouraud","  textured (growing)","  mask only","outline edges on screen","outline rows (panel order)","triangle edge rows","entities alive","verb operations","spans","nearly empty draws","gouraud triangles seen","growing triangles seen"};
static bool rd(void *p, size_t n, FILE *f) { return fread(p, 1, n, f) == n; }
int main(int c, char **a) {
    FILE *f = fopen(a[1], "rb"); if (!f) return 1;
    vector<Frame> fr; vector<float> times; map<uint32_t, long> states; Frame cur{}; char t; long persp = 0, alldraws = 0;
    vector<float> sx, sy;
    while (rd(&t, 1, f)) {
        if (t == 'F') { float s; rd(&s, 4, f); times.push_back(s); cur = Frame{}; }
        else if (t == 'E') { int e[4]; rd(e, 16, f); cur.v[ALIVE] = e[1]; cur.v[OPS] = e[2]; fr.push_back(cur); }
        else if (t == 'M') {
            int h[3]; rd(h, 12, f); Mesh &m = meshes[h[0]]; m.v.resize(h[1]); m.i.resize(h[2]); rd(m.v.data(), h[1] * 24, f); rd(m.i.data(), h[2] * 2, f);
            for (auto &v : m.v) { if (v.c != m.v[0].c) m.gouraud = true; if (v.c >> 24 != 255) m.alpha = true; }
            // the outline: each inner edge is there twice, once in each direction
            map<pair<int64_t,int64_t>, int> e; auto key = [&](int i) { int32_t x, y; memcpy(&x, &m.v[i].x, 4); memcpy(&y, &m.v[i].y, 4); return (int64_t)x << 32 | (uint32_t)y; };
            for (size_t k = 0; k + 2 < m.i.size(); k += 3) { int q[3] = {m.i[k], m.i[k+1], m.i[k+2]}; float ar = (m.v[q[1]].x-m.v[q[0]].x)*(m.v[q[2]].y-m.v[q[0]].y)-(m.v[q[2]].x-m.v[q[0]].x)*(m.v[q[1]].y-m.v[q[0]].y); if (ar == 0) continue; if (ar < 0) swap(q[1], q[2]);
                for (int j = 0; j < 3; j++) { auto A = key(q[j]), B = key(q[(j+1)%3]); if (A < B) e[{A,B}]++; else e[{B,A}]--; } }
            for (auto &x : e) for (int k = 0; k < abs(x.second); k++) m.edge.push_back({0, 0});
            m.edge.clear(); map<int64_t,int> idx; for (int i = 0; i < h[1]; i++) idx[key(i)] = i;
            for (auto &x : e) for (int k = 0; k < abs(x.second); k++) m.edge.push_back({idx[x.first.first], idx[x.first.second]});
        } else if (t == 'D') {
            int id; uint32_t st; float p[24]; rd(&id, 4, f); rd(&st, 4, f); rd(p, 96, f); states[st]++; alldraws++;
            if (id < 0) { char skip[64]; rd(skip, 64, f); cur.v[DRAWS]++; continue; }
            Mesh &m = meshes[id]; const float *M = p; int n = m.v.size(); sx.resize(n); sy.resize(n); float x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
            if (fabsf(M[3]) > 1e-7f || fabsf(M[7]) > 1e-7f) persp++;
            for (int i = 0; i < n; i++) { const V &v = m.v[i]; float X = v.x*M[0]+v.y*M[4]+v.z*M[8]+M[12], Y = v.x*M[1]+v.y*M[5]+v.z*M[9]+M[13], Z = v.x*M[3]+v.y*M[7]+v.z*M[11]+M[15]; sx[i] = (X/Z*.5f+.5f)*W; sy[i] = (.5f-Y/Z*.5f)*H; x0 = min(x0, sx[i]); x1 = max(x1, sx[i]); y0 = min(y0, sy[i]); y1 = max(y1, sy[i]); }
            cur.v[DRAWS]++; cur.v[TRIS] += m.i.size() / 3; cur.v[VERTS] += n;
            if (x1 <= 0 || x0 >= W || y1 <= TOP || y0 >= BOT) continue;
            cur.v[DRAWSEEN]++; cur.v[VERTSEEN] += n; if (x1 - x0 < .5f || y1 - y0 < .5f) cur.v[ZERO]++;
            double px = 0;
            for (size_t k = 0; k + 2 < m.i.size(); k += 3) {
                float X[3], Y[3]; for (int j = 0; j < 3; j++) { X[j] = sx[m.i[k+j]]; Y[j] = sy[m.i[k+j]]; }
                float ax = min({X[0],X[1],X[2]}), bx = max({X[0],X[1],X[2]}), ay = min({Y[0],Y[1],Y[2]}), by = max({Y[0],Y[1],Y[2]}); if (bx <= 0 || ax >= W || by <= TOP || ay >= BOT) continue;
                cur.v[TRISEEN]++; if ((st & 15) == 2) cur.v[TTRI]++; else if (m.gouraud) cur.v[GTRI]++;
                float ar = (X[1]-X[0])*(Y[2]-Y[0])-(X[2]-X[0])*(Y[1]-Y[0]); if (fabsf(ar) < 1e-3f) { cur.v[DEGEN]++; continue; }
                // rows of the panel are columns of the picture
                int r0 = max(0, (int)ceilf(ax - .5f)), r1 = min(W - 1, (int)ceilf(bx - .5f) - 1); cur.v[CROSSALL] += 2 * max(0, r1 - r0 + 1);
                for (int r = r0; r <= r1; r++) { float s = r + .5f, lo = 1e9, hi = -1e9; for (int j = 0; j < 3; j++) { int q = (j+1)%3; float A = X[j], B = X[q]; if ((A <= s) == (B <= s)) continue; float y = Y[j] + (Y[q]-Y[j])*(s-A)/(B-A); lo = min(lo, y); hi = max(hi, y); }
                    int l = max((int)TOP, (int)ceilf(lo - .5f)), h = min((int)BOT, (int)ceilf(hi - .5f)); if (h > l) { px += h - l; cur.v[SPANS]++; } }
            }
            for (auto &e : m.edge) { float A = sx[e.first], B = sx[e.second], C = sy[e.first], D = sy[e.second]; if (A > B) swap(A, B); if (B <= 0 || A >= W || min(C,D) >= BOT) continue; cur.v[EDGES]++; cur.v[CROSS] += floorf(min(B, (float)W - 1)) - floorf(max(A, 0.f)) + 1; }
            cur.v[PIX] += px; int kind = st & 15, blend = st >> 4 & 1, mask = st >> 24 & 7;
            cur.v[!mask ? MASK : kind == 2 ? TEX : m.gouraud ? GOUR : blend && p[19] < .999f ? BLEND : OPAQUE] += px;
        }
    }
    printf("%zu pictures, %zu meshes used, %ld draws, %ld with perspective\n", fr.size(), meshes.size(), alldraws, persp);
    for (auto &s : states) printf("state %08x: kind %u blend %u src %u op %u dst %u ztest %u zwrite %u mask %x aref %u: %ld\n", s.first, s.first & 15, s.first >> 4 & 1, s.first >> 8 & 15, s.first >> 12 & 15, s.first >> 16 & 15, s.first >> 20 & 1, s.first >> 21 & 1, s.first >> 24 & 15, s.first >> 28, s.second);
    const double scene = 64 * 60 / 130.;
    for (int k = 0; k < N; k++) {
        printf("\n%s\n  scene   mean    90%%    max   at\n", names[k]);
        for (int s = -1; s < 17; s++) { vector<pair<double,float>> v; for (size_t i = 0; i < fr.size(); i++) if (s < 0 || (int)(times[i] / scene) == s) v.push_back({fr[i].v[k], times[i]}); if (v.empty()) continue; double m = 0; for (auto &x : v) m += x.first; sort(v.begin(), v.end()); printf("  %4s %8.0f %8.0f %8.0f  %.2f\n", s < 0 ? "all" : to_string(s + 1).c_str(), m / v.size(), v[(size_t)(v.size() * .9)].first, v.back().first, v.back().second); }
    }
}
