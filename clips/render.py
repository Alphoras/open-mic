"""Draws a clip file as the game would pose it (own reading of the file, bones only), with the instrument.
    python render.py out.png clip[@second,second...] ... [--view front|side|top|cam] [--props folder with .obj]"""
import json, os, struct, sys
import numpy as np
from PIL import Image, ImageDraw
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE); sys.dont_write_bytecode = True
import make_clips as M
POSES = os.environ.get('FEST_POSES', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'out'))
OBJ = os.environ.get('FEST_OBJ', '.')


def q2m(q):
    x, y, z, w = q / np.linalg.norm(q); return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)], [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)], [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]])


def read(name):
    p = os.path.join(HERE, 'out', name + '.vian'); p = p if os.path.exists(p) else os.path.join(POSES, name + '.vian')
    b = open(p, 'rb').read(); v, fps, n, nb, loop, intro = struct.unpack_from('<IfIIII', b, 4); st = 44 if v == 4 else 32
    rest = [np.array(struct.unpack_from('<6f', b, 68 + k * st + 20)) if v == 4 else np.zeros(6) for k in range(66)]; par = [struct.unpack_from('<i', b, 68 + k * st + 8)[0] for k in range(66)]
    a = np.frombuffer(b[-n * 1068:], '<f4').reshape(n, 267); return n, intro, rest, par, a


def pose(name, i, sk):
    n, intro, rest, par, a = read(name); f = a[i % n]; Q = [q2m(q) for q in f[3:].reshape(66, 4)]; B = lambda k: sk['SKEL_' + M.BONES[k]]; P = [None] * 66; A = {}
    for s in 'LR':
        h = M.SIDE[s] + 3; d = B(h + 8)[:, 3] - B(h)[:, 3]; fan = B(h + 4)[:, 3] - B(h + 16)[:, 3]; pn = np.cross(fan, d); close = B(h + 11)[:, 3] - B(h + 9)[:, 3] - M.unit(d) * ((B(h + 11)[:, 3] - B(h + 9)[:, 3]) @ M.unit(d))
        pn = pn * np.sign(pn @ close); r = rest[h]; out = r[3:] * (-1 if s == 'L' else 1); A[h] = M.frame(r[:3], out) @ M.frame(d, pn).T
    P[0] = B(0)[:, 3] + f[:3]; P[1] = P[0] + Q[0] @ (B(1)[:, 3] - B(0)[:, 3])
    for k in range(2, 66):
        p = par[k] if par[k] >= 0 else 0; o = B(k)[:, 3] - B(p)[:, 3]
        if p in A: P[k] = P[p] + Q[p] @ A[p] @ o
        elif 'Finger' in M.BONES[p]: h = M.SIDE[M.BONES[p][0]] + 3; P[k] = P[p] + Q[p] @ A[h] @ o
        elif np.linalg.norm(rest[p][:3]) > .5 and M.BONES[k][2:] in ('UpperArm', 'Forearm', 'Hand', 'Calf', 'Foot'): P[k] = P[p] + Q[p] @ rest[p][:3] * np.linalg.norm(o)
        else: P[k] = P[p] + Q[p] @ o
    return np.array(P), Q


def capsule(a, b, r, col, n=1500, r2=None, rng=np.random.default_rng(0)):
    r2 = r if r2 is None else r2; t = rng.random(n); d = b - a; u = M.unit(d) if np.linalg.norm(d) > 1e-6 else M.Z; e = M.unit(np.cross(u, [.3, .5, .81])); g = np.cross(u, e); th = rng.random(n) * 2 * np.pi
    nm = np.outer(np.cos(th), e) + np.outer(np.sin(th), g); s = rng.normal(size=(n // 2, 3)); s /= np.linalg.norm(s, axis=1, keepdims=True)
    return np.concatenate([a + np.outer(t, d) + nm * (r + (r2 - r) * t)[:, None], a + s[::2] * r, b + s[1::2] * r2]), np.concatenate([nm, s[::2], s[1::2]]), np.tile(col, (n + len(s[::2]) + len(s[1::2]), 1))


_mesh = {}
def mesh(model, n=45000):
    if model not in _mesh:
        path = [os.path.join(OBJ, f) for f in os.listdir(OBJ) if f.lower() == model + '.obj'][0]; v, f = [], []
        for l in open(path):
            if l.startswith('v '): v.append([float(x) for x in l.split()[1:4]])
            elif l.startswith('f '): f.append([int(p.split('/')[0]) - 1 for p in l.split()[1:4]])
        t = np.array(v)[np.array(f)]; nr = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]); ar = np.linalg.norm(nr, axis=1); g = np.random.default_rng(1); i = g.choice(len(t), n, p=ar / ar.sum()); u = g.random((n, 2)); m = u.sum(1) > 1; u[m] = 1 - u[m]
        _mesh[model] = (t[i, 0] + (t[i, 1] - t[i, 0]) * u[:, :1] + (t[i, 2] - t[i, 0]) * u[:, 1:], nr[i] / ar[i][:, None])
    return _mesh[model]


VIEWS = {'front': (0, 4), 'side': (62, 6), 'left': (-62, 6), 'top': (0, 78), 'back': (165, 12), 'cam': (28, 14)}
def draw(parts, view, size=(300, 400), centre=(0, 0, -.12), span=2.05):
    az, el = (np.radians(v) for v in VIEWS[view]); eye = np.array([np.sin(az) * np.cos(el), -np.cos(az) * np.cos(el), np.sin(el)]); right = M.unit(np.cross(-eye, M.Z)); up = np.cross(right, -eye)
    P, Nn, C = (np.concatenate(x) for x in zip(*parts)); s = size[1] / span; q = P - np.array(centre); x = (q @ right * s + size[0] / 2).astype(int); y = (size[1] / 2 - q @ up * s).astype(int); dp = q @ eye
    sh = np.clip(.45 + .55 * np.abs(Nn @ M.unit(eye + .5 * up + .3 * right)), 0, 1); col = np.clip(C * sh[:, None], 0, 255).astype(np.uint8); im = np.full((size[1], size[0], 3), 34, np.uint8); o = np.argsort(dp)
    for dx in (0, 1):
        for dy in (0, 1):
            pass
    x2 = np.concatenate([x[o], x[o] + 1, x[o], x[o] + 1]); y2 = np.concatenate([y[o], y[o], y[o] + 1, y[o] + 1]); c2 = np.tile(col[o], (4, 1)); d2 = np.tile(dp[o], 4); o2 = np.argsort(d2, kind='stable'); x2, y2, c2 = x2[o2], y2[o2], c2[o2]
    m = (x2 >= 0) & (x2 < size[0]) & (y2 >= 0) & (y2 < size[1]); im[y2[m], x2[m]] = c2[m]; return Image.fromarray(im)


SKIN, SHIRT, JEANS, SHOE = np.array([214, 160, 125.]), np.array([70, 110, 170.]), np.array([60, 66, 92.]), np.array([225, 225, 225.])
def body(P):
    I = M.IX; parts = []; c = lambda a, b, r, col, **k: parts.append(capsule(P[I[a]], P[I[b]], r, col, **k))
    c('Pelvis', 'Spine2', .125, SHIRT, n=5000, r2=.125); c('Spine2', 'Spine5', .125, SHIRT, n=5000, r2=.135)
    for s in 'LR':
        c(s + '_Clavicle', s + '_UpperArm', .06, SHIRT); c(s + '_UpperArm', s + '_Forearm', .05, SHIRT, r2=.042); c(s + '_Forearm', s + '_Hand', .038, SKIN, r2=.027, n=2500)
        c(s + '_Thigh', s + '_Calf', .078, JEANS, r2=.055, n=3000); c(s + '_Calf', s + '_Foot', .052, JEANS, r2=.04, n=3000); c(s + '_Foot', s + '_Toe0', .042, SHOE)
        for f in range(5):
            js = ['%s_Finger%d%d' % (s, f, j) for j in range(3 if f == 0 else 4)]; r = .0105
            if f: c(s + '_Hand', js[0], .014, SKIN, n=500)
            for a, b in zip(js, js[1:]): c(a, b, r, SKIN * (1.08 if s == 'L' else .95), n=400)
            e = P[I[js[-1]]] + M.unit(P[I[js[-1]]] - P[I[js[-2]]]) * .022; parts.append(capsule(P[I[js[-1]]], e, r * .9, SKIN, n=300))
    c('Spine6', 'Head', .05, SKIN); h = P[I['Head']]; return parts, h


def placed(key, what, P):
    '''Reads the place the script will use and puts the thing there, from drawn bones only.'''
    import re; t = open(os.path.join(HERE, '..', 'scripts', 'lib', 'festival_band_places.luau')).read(); t = t[t.index('["%s"]' % key):]
    at = [float(x) for x in re.search(r'"at"\] = \{(.*?)\}', t)[1].split(',')]; ax = np.array([float(x) for x in re.findall(r'-?[\d.]+(?:e-?\d+)?', re.search(r'"axes"\] = (.*)', t)[1])]).reshape(3, 3)
    X = type('o', (), {})(); X.P = {n: P[k] for n, k in M.IX.items()}; o, C, l = M.seen(X, what); return o + C @ np.array(at), C @ ax


def scene(name, i, sk):
    P, Q = pose(name, i, sk); parts, h = body(P); hd = Q[M.IX['Head']]; parts.append(capsule(h + hd @ np.array([0, -.02, .04]), h + hd @ np.array([0, -.03, .12]), .088, SKIN, n=4000)); parts.append(capsule(h + hd @ np.array([0, -.115, .05]), h + hd @ np.array([0, -.135, .045]), .013, SKIN * .8, n=300)); parts.append(capsule(h + hd @ np.array([0, .0, .10]), h + hd @ np.array([0, .01, .13]), .093, np.array([60, 40, 30.]), n=2500))
    w = name.split('-')
    if w[0] == 'fest' and w[2] in M.GUITARS:
        at, G = placed('%s-%s' % (w[1], w[2]), 'chest', P)
        v, n = mesh(M.GUITARS[w[2]]['models'][0]); front = n[:, 1] < -.6; col = np.where(front[:, None], [235, 150, 40.], [150, 40, 20.]); neck = v[:, 2] > -.05; col[neck] = [120, 80, 50]; col[neck & front] = [200, 190, 170]; parts.append((at + v @ G.T, n @ G.T, col))
    if w[0] == 'fest' and w[2] == 'drums':
        fl = sk['SKEL_L_Foot'][2, 3] - .062; v, n = mesh('prop_am_drum_kit_01a'); parts.append((v + np.array([-M.SEAT['at'][0], -M.SEAT['at'][1], fl]), n, np.tile([170, 60, 60.], (len(v), 1))))
        v, n = mesh('prop_am_table_makeup_stool_01a', 9000); parts.append((v + np.array([0, .03, fl]), n, np.tile([200, 200, 90.], (len(v), 1))))
        for s in 'LR': at, G = placed('%s-stick-%s' % (w[1], s), s, P); parts.append(capsule(at + G[:, 1] * .2, at - G[:, 1] * .2, .008, np.array([240, 220, 170.]), n=700))
    if w[0] == 'fest' and w[2] == 'keys':
        fl = sk['SKEL_L_Foot'][2, 3] - .062; v, n = mesh('prop_am_piano_keyboard_02a'); R = np.diag([-1., -1, 1]); parts.append((v @ R + np.array([0, -M.KEYS['ahead'], fl]), n @ R, np.tile([160, 160, 175.], (len(v), 1))))
    return parts


if __name__ == '__main__':
    args = sys.argv[2:]; views = ['front', 'side']; span, cen = 2.05, (0, 0, -.12)
    if '--view' in args: k = args.index('--view'); views = args[k + 1].split(','); del args[k:k + 2]
    if '--zoom' in args: k = args.index('--zoom'); span = float(args[k + 1]); cen = (0, -.15, .2); del args[k:k + 2]
    rows = []
    for a in args:
        nm, _, bt = a.partition('@'); sk = M.SK['female' if ('lucia' in nm or 'female' in nm) else 'male']
        for b in (bt or '0').split(','):
            pts = scene(nm, int(float(b) * 30), sk)
            for v in views: im = draw(pts, v, centre=cen, span=span); ImageDraw.Draw(im).text((4, 4), '%s @%s %s' % (nm.replace('fest-', ''), b, v), fill='yellow'); rows.append(im)
    w = min(6, len(rows)); S = Image.new('RGB', (300 * w, 400 * ((len(rows) + w - 1) // w)))
    for i, im in enumerate(rows): S.paste(im, (i % w * 300, i // w * 400))
    S.save(sys.argv[1])
