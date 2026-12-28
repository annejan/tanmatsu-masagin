#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
"""Packs the show that upstream's own tools have built into the one file that the badge's player reads.

    pack.py BUILD_DIR OUT.dat [SCRIPT]        BUILD_DIR holds masagin/SCRIPT.msg.o (demo, or loader for the bar while it loads) and the .bsm models

Everything that upstream works out while it loads is worked out here: random values, the springs of the faders,
the matrices of roots and anchors, the automatic flags of a verb. Meshes become closed outlines: an edge that two
triangles share is gone, so that the renderer can smooth the true edges and does not see the inner ones.
Meshes that a growing stroke uses, or that have a colour for each corner, keep their triangles as well.
The format is described in main/show.h, struct by struct.
"""
import math, os, struct, sys
from collections import defaultdict
import numpy as np

f32 = np.float32
OP = dict(scale=0, translate=1, rotate=2, troute=3, rroute=4, logscale=5, skew=6, project=7, mul=10, identity=11, store=12, invert=13, load=14, setglobal=15)
COLOR, ZWRITE, ZREAD, ZCLEAR0, ZCLEAR1, ALPHA, TEXTURE = 1, 2, 4, 8, 16, 32, 64
MTX_COLOR, MTX_TEXTURE = 3, 4
SPF = 1.0 / 1920


class Reader:
    def __init__(self, path):
        self.d, self.p = open(path, 'rb').read(), 0
    def get(self, fmt):
        v = struct.unpack_from('<' + fmt, self.d, self.p); self.p += struct.calcsize('<' + fmt)
        return v if len(v) > 1 else v[0]
    def arr(self, dtype, n):
        a = np.frombuffer(self.d, dtype, n, self.p); self.p += a.nbytes; return a
    def str(self):
        n = self.get('h'); s = self.d[self.p:self.p + n]; self.p += n; return s.decode('latin-1')


class Random:
    """The generator of Altona's sRandom, needed to get the same 'random' pictures."""
    M = 0xffffffff
    def __init__(self, seed=0):
        s = seed + seed * 17 + seed * 121 + int(seed * 121 / 17); self.k = s & self.M; self.int32()
        for _ in range(3): self.k ^= s & self.M; self.int32()
    def int32(self):
        r0 = (self.k * 0x343fd + 0x269ec3) & self.M; r1 = (r0 * 0x343fd + 0x269ec3) & self.M; self.k = r1
        return ((r1 >> 10) & 0xffff) | ((r0 << 6) & 0xffff0000)
    def float(self, m):
        return float(f32(f32(self.int32()) * f32(m)) / f32(4294967296.0))


glob = Random(0); glob.k = 0      # upstream's shared one is a static without a seed
def value(v):
    t, a, b, c = v
    if t == 0: return a
    r = Random(int(a)) if a > 0 else glob
    return float(f32(b) + f32(r.float(f32(c) - f32(b))))


def read_script(path):
    s = Reader(path); fv = lambda: s.get('ifff'); o = {}
    o['song'] = s.str(); o['bpm'] = s.get('f'); o['bg'] = s.get('fff')
    o['faders'] = [dict(type=s.get('i'), fader=s.get('i'), v=[fv() for _ in range(7)]) for _ in range(s.get('I'))]
    def op():
        r = dict(op=s.get('i'), index=s.get('i'), index2=s.get('i'), t0=fv(), t1=fv())
        for k in ('r0', 'r1'):
            assert s.get('I') == 4; r[k] = [fv() for _ in range(4)]
        r['flags'] = s.get('i'); r['fader'] = s.get('i'); return r
    o['verbs'] = [dict(flags=s.get('i'), ops=[op() for _ in range(s.get('I'))]) for _ in range(s.get('I'))]
    o['models'] = [s.str() for _ in range(s.get('I'))]
    def obj():
        r = dict(source=s.str(), model=s.get('i'), group=s.str(), verb=s.get('i'), anchor=s.get('i'), back=s.get('i'))
        r['delay'], r['focus'], r['life'] = fv(), fv(), fv()
        r['children'] = [obj() for _ in range(s.get('I'))]; return r
    sys.setrecursionlimit(10000); o['root'] = obj(); assert s.p == len(s.d), (s.p, len(s.d)); return o


def mat(rows=None):
    return np.eye(4, dtype=np.float64) if rows is None else np.array(rows, dtype=np.float64)
def rotz(a):
    m = mat(); c, s = math.cos(a), math.sin(a); m[0, 0], m[0, 1], m[1, 0], m[1, 1] = c, s, -s, c; return m


class Shape:
    def __init__(self, s):
        self.id, self.cls = s.str(), s.get('i'); n = s.get('I')
        p = (1 + s.arr('<f4', 2 * n).reshape(-1, 2).astype(np.float64)) * .5
        d = p[-1] - p[0]; ln = math.hypot(*d); ang = math.atan2(d[0], d[1]); t = mat(); self.m = None
        if self.cls == 1:
            t[3, 0], t[3, 1] = -p[0]; self.m = t @ rotz(ang) @ np.diag([1 / ln] * 3 + [1])
        elif self.cls == 0:
            t[3, 0], t[3, 1] = p[0]; self.m = np.diag([ln] * 3 + [1]) @ rotz(-ang) @ t
        elif self.cls == 2:
            self.pts = p - p[0]; self.len = np.concatenate([[0], np.cumsum(np.hypot(*np.diff(self.pts, axis=0).T))])


def hsl(r, g, b):
    mx, mn = max(r, g, b), min(r, g, b); l = (mn + mx) / 2
    if mx == mn: return 0., 0., l
    s = (mx - mn) / (mx + mn) if l <= .5 else (mx - mn) / (2 - mx - mn)
    rc, gc, bc = ((mx - x) / (mx - mn) for x in (r, g, b))
    h = bc - gc if r == mx else 2 + rc - bc if g == mx else 4 + gc - rc
    return math.fmod(h / 6, 1) if h >= 0 else 1 - math.fmod(-h / 6, 1), s, l


class Mesh:
    def __init__(self, s):
        c = s.get('ffff'); n = s.get('I'); self.v = s.arr('<f4', 3 * n).reshape(-1, 3)[:, :2]
        self.nv = n; m = s.get('I'); self.uv = s.arr('<u2', 2 * m).reshape(-1, 2).astype(np.float32) / 65535
        k = s.get('I'); self.col = s.arr('<u4', k) if k else None; f = s.get('I'); self.f = s.arr('<u2', 3 * f).reshape(-1, 3).astype(np.int64)
        self.alpha = c[3] < 1 or (k and bool(((self.col >> 24) != 255).any())); self.hsla = (1, 1, 1, 1) if k else (*hsl(*c[:3]), c[3])
        if k and (self.col == self.col[0]).all():      # one colour for all corners is a flat mesh, but the constant colour stays white
            self.flat = int(self.col[0]); self.gouraud = False
        else: self.flat = 0xffffffff; self.gouraud = bool(k)
        self.box = (*self.v.min(0), *self.v.max(0)) if n else (0, 0, 0, 0); self.off = None; self.tris = False

    def outline(self):
        """Closed loops round the filled area. Every triangle is turned the same way first."""
        v, f = self.v, self.f
        if not len(f): return []
        keys, inv = np.unique(v + 0.0, axis=0, return_inverse=True); inv = inv.reshape(-1); f = inv[f]; p = keys.astype(np.float64)
        a, b, c = p[f[:, 0]], p[f[:, 1]], p[f[:, 2]]; ar = (b[:, 0]-a[:, 0])*(c[:, 1]-a[:, 1]) - (c[:, 0]-a[:, 0])*(b[:, 1]-a[:, 1])
        f = f[ar != 0]; ar = ar[ar != 0]; f = np.where((ar < 0)[:, None], f[:, [0, 2, 1]], f)
        net = defaultdict(int)
        for i, j, k in f.tolist():
            for x, y in ((i, j), (j, k), (k, i)):
                if x < y: net[x, y] += 1
                else: net[y, x] -= 1
        out = defaultdict(list)
        for (x, y), n in net.items():
            for _ in range(abs(n)): out[x if n > 0 else y].append(y if n > 0 else x)
        loops = []
        for s in list(out):
            while out[s]:
                l = [s]; q = out[s].pop()
                while q != s: l.append(q); q = out[q].pop()
                loops.append(l)
        res = []
        for l in loops:                       # corners on a straight line say nothing
            q = keys[l]; r = []
            for i in range(len(l)):
                A, B, C = q[i - 1].astype(np.float64), q[i].astype(np.float64), q[(i + 1) % len(l)].astype(np.float64)
                if (B[0]-A[0])*(C[1]-B[1]) != (B[1]-A[1])*(C[0]-B[0]) or ((B - A) * (C - B)).sum() < 0: r.append(q[i])
            if len(r) >= 3: res.append(np.array(r, dtype='<f4'))
        return res


class Model:
    def __init__(self, path):
        s = Reader(path); s.get('ffffff'); self.meshes = [Mesh(s) for _ in range(s.get('I'))]; self.shapes = [Shape(s) for _ in range(s.get('I'))]
        self.groups = {None: (list(range(len(self.meshes))), list(range(len(self.shapes))))}
        for _ in range(s.get('I')):
            i = s.str(); g = ([s.get('i') for _ in range(s.get('I'))], [s.get('i') for _ in range(s.get('I'))]); self.groups.setdefault(i, g)
        assert s.p == len(s.d), path


class Group:
    def __init__(self, model, name):
        m, sh = model.groups[name]; self.meshes = [model.meshes[i] for i in m]; sh = [model.shapes[i] for i in sh]
        self.anchors = [x for x in sh if x.cls == 0]; r = [x for x in sh if x.cls == 1]; self.root = r[-1] if r else None; self.routes = [x for x in sh if x.cls == 2]
        self.alpha = any(x.alpha for x in self.meshes); b = None
        for x in self.meshes:                 # the way upstream adds rectangles: an empty one does not count
            q = x.box
            if b is None or b[0] == b[2] or b[1] == b[3]: b = q
            elif not (q[0] == q[2] or q[1] == q[3]): b = (min(b[0], q[0]), min(b[1], q[1]), max(b[2], q[2]), max(b[3], q[3]))
        self.box = b or (0, 0, 0, 0)


def main():
    build, out = sys.argv[1:3]; S = read_script(os.path.join(build, 'masagin', (sys.argv[3:] or ['demo'])[0] + '.msg.o'))
    models = [Model(os.path.join(build, 'masagin', n + '.bsm')) for n in S['models']]; groups = {}; glist = []
    ents, ops, faders, fkey, routes, rkey = [], [], [], {}, [], {}; order = []; samples = []
    def group(mi, name):
        k = (mi, name if name in models[mi].groups else None)
        if k not in groups: groups[k] = Group(models[mi], k[1]); groups[k].i = len(glist); glist.append(groups[k])
        return groups[k]
    def spring(c, m, fr):
        """1/1920 s steps like upstream, then only as many points as a straight line between them needs."""
        def run():
            pos = sp = 0.; p = []; fric = fr ** (60 * SPF)
            while True:
                moving = abs(sp) > .001 or abs(1 - pos) > .001; p.append(pos)
                if not moving or len(p) * SPF > 60.001: return p
                sp = sp * fric + (c * (1 - pos)) / m * SPF; pos += sp * SPF
        p = np.array(run()[:-1]); n = len(p); step = 1
        while step < 256:
            k = np.append(np.arange(0, n - 1, step * 2), n - 1)
            if len(k) < 3 or abs(np.interp(np.arange(n), np.linspace(0, n - 1, len(k)), np.interp(np.linspace(0, n - 1, len(k)), np.arange(n), p)) - p).max() > .0001: break
            step *= 2
        cnt = max(2, len(np.append(np.arange(0, n - 1, step), n - 1))); q = np.interp(np.linspace(0, n - 1, cnt), np.arange(n), p)
        o = len(samples); samples.extend(q.tolist()); return o, cnt, n * SPF
    def fader(i):
        F = S['faders'][i]; sub = fader(F['fader']) if F['fader'] != -1 else -1; v = F['v']; t = F['type']; a = [0.] * 4; o = n = 0
        if t == 0: a[0], a[1], a[2] = value(v[0]), value(v[1]), value(v[2])
        elif t in (1, 2, 3): a[0], a[1] = value(v[3]), value(v[4])
        elif t == 4:
            e = lambda x: x if x >= 0 else 1 / -x
            a[0], a[1] = (e(min(1., max(-1., value(v[k])))) for k in (5, 6))
        else:
            e1, e2 = value(v[5]), value(v[6]); lg = lambda x: math.log(x + .0001); a = [lg(e1), lg(e2), e1, 1 / (e2 - e1)]
        k = (t, sub, *a)
        if k not in fkey:
            dur = 0.
            if t == 0: o, n, dur = spring(*a[:3])
            fkey[k] = len(faders); faders.append((t, sub, o, n, *a, dur))
        return fkey[k]
    def verb(vi, parent, model):
        V = S['verbs'][vi]; first = len(ops); tex = col = False
        for q in V['ops']:
            t0, t1 = value(q['t0']), value(q['t1']); r0 = [value(x) for x in q['r0']]; r1 = [value(x) for x in q['r1']]; f = fader(q['fader']) if q['fader'] != -1 else -1
            if f >= 0 and faders[f][-1] and t0 == t1: t1 = float(f32(f32(t0) + f32(faders[f][-1])))
            i2 = q['index2']
            if q['op'] in (3, 4):
                g = parent['g'] if parent else None
                if g and g.routes:
                    r = g.routes[i2 % len(g.routes)]
                    if id(r) not in rkey: rkey[id(r)] = len(routes); routes.append(r)
                    i2 = rkey[id(r)]
                else: i2 = -1
            if q['op'] in (0, 1, 2, 3, 4, 10, 11, 12, 13, 14):
                tex |= MTX_TEXTURE in (q['index'], q['index2']); col |= MTX_COLOR in (q['index'], q['index2'])
            ops.append((q['op'], q['index'], i2, q['flags'], f, t0, t1, *r0, *r1))
        fl = V['flags']
        if not fl and model: fl = COLOR | (ALPHA if col or model.alpha else 0) | (TEXTURE | ALPHA if tex else 0)
        return first, len(ops) - first, fl
    at = lambda e: next(i for i, x in enumerate(order) if x is e)
    def entity(o, parent):
        e = dict(i=len(ents), parent=parent, root=mat(), anchor=mat(), src=o['source']); ents.append(e); order.append(e)
        g = e['g'] = group(o['model'], o['group'] or None) if o['model'] >= 0 else None
        e['ops'] = verb(o['verb'], parent, g) if o['verb'] >= 0 else (0, 0, -1)
        if o['back'] and parent: del order[at(e)]; order.insert(at(parent), e)
        if g and g.root: e['root'] = g.root.m
        e['t'] = value(o['delay']), value(o['focus']), value(o['life'])
        for i, c in enumerate(o['children']):
            q = entity(c, e)
            if g and g.anchors: q['anchor'] = g.anchors[(i if c['anchor'] == -1 else c['anchor']) % len(g.anchors)].m
        return e
    entity(S['root'], None)

    # which meshes are drawn, and which of them grow or have shades
    used = []
    for e in ents:
        g, fl = e['g'], e['ops'][2]
        if g and fl >= 0:
            for m in g.meshes:
                if m.off is None: m.off = len(used); used.append(m)
                m.tris |= m.gouraud or bool(fl & TEXTURE)
    pts, loops, tri, mrec = [], [], [], []; np_ = nl = nt = 0
    for m in used:
        L = m.outline(); p0, l0, t0 = np_, nl, nt
        for l in L: pts.append(l); loops.append(len(l)); np_ += len(l); nl += 1
        vo = 0
        if m.tris:
            vo = np_; nt += len(m.f); tri.append(m.f.astype('<u2'))
        mrec.append((m, p0, l0, len(L), t0, len(m.f) if m.tris else 0))
    vtx = [m for m in used if m.tris]; vofs, n = {}, 0
    for m in vtx: vofs[id(m)] = n; n += m.nv
    rp = sum(len(r.pts) for r in routes); idx = {id(m): i for i, m in enumerate(used)}; gm = [idx[id(m)] for g in glist for m in g.meshes if id(m) in idx]
    sec = []                                   # sections, each starts on 16 bytes
    sec.append(b''.join(struct.pack('<3fiiiii 6f 6f', *e['t'], e['parent']['i'] if e['parent'] else -1, e['g'].i if e['g'] else -1, *e['ops'],
               *e['root'][[0, 0, 1, 1, 3, 3], [0, 1, 0, 1, 0, 1]], *e['anchor'][[0, 0, 1, 1, 3, 3], [0, 1, 0, 1, 0, 1]]) for e in ents))
    sec.append(struct.pack('<%dH' % len(order), *[e['i'] for e in order]))
    sec.append(b''.join(struct.pack('<bbhbbh10f', o[0], o[1], o[2], o[3], 0, o[4], *o[5:]) for o in ops))
    sec.append(b''.join(struct.pack('<bbhII5f', f[0], 0, f[1], f[2], f[3], *f[4:]) for f in faders)); sec.append(np.array(samples, '<f4').tobytes())
    k = 0; b = b''
    for g in glist:
        n = sum(id(m) in idx for m in g.meshes); b += struct.pack('<ii4f', k, n, *g.box); k += n
    sec.append(b); sec.append(np.array(gm, '<u2').tobytes())
    sec.append(b''.join(struct.pack('<4f4fIIIIIIII', *m.hsla, *m.box, m.flat, p0, l0, nlo, t0, ntr, vofs.get(id(m), 0), m.nv | int(m.gouraud) << 31) for m, p0, l0, nlo, t0, ntr in mrec))
    sec.append(np.array(loops, '<u4').tobytes()); sec.append(np.concatenate(pts).astype('<f4').tobytes()); sec.append(np.concatenate(tri).tobytes() if tri else b'')
    sec.append(b''.join(np.rec.fromarrays([m.v[:, 0], m.v[:, 1], m.uv[:, 0], m.uv[:, 1], m.col if m.col is not None else np.full(m.nv, 0xffffffff, '<u4')], dtype='<f4,<f4,<f4,<f4,<u4').tobytes() for m in vtx))
    k = 0; b = b''; rb = b''
    for r in routes: b += struct.pack('<II', k, len(r.pts)); k += len(r.pts); rb += np.column_stack([r.pts, r.len]).astype('<f4').tobytes()
    sec.append(b); sec.append(rb)
    names = 'entities order ops faders samples groups groupmeshes meshes loops points triangles vertices routes routepoints'.split(); assert len(names) == len(sec)
    size = [80, 2, 48, 32, 4, 24, 2, 64, 4, 8, 6, 20, 8, 12]; head = 16 + 16 + 8 * len(sec); off = (head + 15) & ~15; table = b''; body = b''
    for s, z in zip(sec, size):
        assert len(s) % z == 0, (len(s), z); s += b'\0' * (-len(s) & 15); table += struct.pack('<II', off + len(body), 0); body += s
    table = b''.join(struct.pack('<II', o, len(s) // z) for (o,), s, z in zip(struct.iter_unpack('<I4x', table), sec, size))
    end = max(e['t'][0] + e['t'][2] for e in ents)
    d = b'MASA' + struct.pack('<IIf', 1, off + len(body), S['bpm']) + struct.pack('<4f', *S['bg'], end) + table; d += b'\0' * (off - len(d)) + body
    open(out, 'wb').write(d)
    for n, s, z in zip(names, sec, size): print('%-12s %8d x %2d = %9d bytes' % (n, len(s) // z, z, len(s)))
    print('all          %d bytes, song %s, %.1f bpm, last entity ends at %.2f s' % (len(d), S['song'], S['bpm'], end))
main()
