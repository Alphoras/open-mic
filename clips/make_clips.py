"""Makes the band's own movements: guitar, bass, drums, keys (see README.md, "The band").

The bodies move as captured people do: loops of 5 to 12 seconds out of the game's own files (mocap.py keeps them in
body_loops.npz). The guitar, the kit and the keyboard are placed first, at their real sizes, and the arms are then
solved so the hands reach and play them. No clip follows a song's tempo.
Frame used here (the one the clip files use): metres, +x the performer's left, -y ahead, +z up,
origin at the performer's root (about hip height).

    python make_clips.py            writes the .vian files here, and band_places.json
"""
import json, os, struct, sys
import numpy as np
import mocap

HERE = os.path.dirname(os.path.abspath(__file__))
FPS = 30.0
SK = {g: {k: np.array(m) for k, m in d.items()} for g, d in json.load(open(os.path.join(HERE, 'skeleton.json'))).items()}
X, Y, Z = np.eye(3)
unit = lambda v: np.asarray(v, float) / np.linalg.norm(v)
sm = lambda x: x * x * (3 - 2 * x)


def joaat(s):
    x = 0
    for c in s.lower().encode():
        x = (x + c) & 0xffffffff; x = (x + (x << 10)) & 0xffffffff; x ^= x >> 6
    x = (x + (x << 3)) & 0xffffffff; x ^= x >> 11
    return (x + (x << 15)) & 0xffffffff


def rot(axis, deg):
    a = unit(axis); t = np.radians(deg); K = np.array([[0, -a[2], a[1]], [a[2], 0, -a[0]], [-a[1], a[0], 0]])
    return np.eye(3) + np.sin(t) * K + (1 - np.cos(t)) * K @ K


def m2q(m):
    t = np.trace(m)
    if t > 0:
        s = np.sqrt(t + 1) * 2; q = [(m[2, 1] - m[1, 2]) / s, (m[0, 2] - m[2, 0]) / s, (m[1, 0] - m[0, 1]) / s, s / 4]
    else:
        i = int(np.argmax(np.diag(m))); j, k = (i + 1) % 3, (i + 2) % 3
        s = np.sqrt(max(1 + m[i, i] - m[j, j] - m[k, k], 1e-12)) * 2; q = [0, 0, 0, 0]
        q[i] = s / 4; q[j] = (m[j, i] + m[i, j]) / s; q[k] = (m[k, i] + m[i, k]) / s; q[3] = (m[k, j] - m[j, k]) / s
    return np.array(q)


def frame(d, n):
    """Axes from a direction and a second one near a right angle to it."""
    a = unit(d); c = unit(np.cross(a, n)); return np.stack([a, np.cross(c, a), c], 1)


def slerp(A, B, t):
    m = A.T @ B; w = np.array([m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1]]); s = np.linalg.norm(w)
    if s < 1e-7: return A
    return A @ rot(w, np.degrees(np.arctan2(s, np.trace(m) - 1)) * t)


# ---- the clip file's own rest pose: bones, parents, which way each limb points ----
BONES = ['Pelvis', 'Spine_Root'] + ['Spine%d' % i for i in range(7)] + ['Neck0', 'Neck2', 'Head']
PAR = [-1, -1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
CHILD = [-1] * 12
FLAG = [4, 4] + [0] * 10
REST = [None] * 12
SIDE = {}
for s, k in (('L', 1), ('R', -1)):
    b = len(BONES); SIDE[s] = b
    limb = [('Clavicle', 8, 1, (.996 * k, .05, -.067)), ('UpperArm', b, 2, (.362 * k, .041, -.931)), ('Forearm', b + 1, 3, (.285 * k, -.437, -.853)),
            ('Hand', b + 2, 12, (.099 * k, -.384, -.918))]
    for n, p, c, d in limb:
        BONES.append('%s_%s' % (s, n)); PAR.append(p); CHILD.append(b + c); FLAG.append(3); REST.append(unit(d))
    for i, n in enumerate((3, 4, 4, 4, 4)):
        for j in range(n):
            BONES.append('%s_Finger%d%d' % (s, i, j)); PAR.append(b + 3 if j == 0 else len(BONES) - 2); CHILD.append(-1); FLAG.append(2); REST.append(None)
    t = len(BONES)
    for n, p, c, d in (('Thigh', 0, 1, (.114 * k, .005, -.993)), ('Calf', t, 2, (.072 * k, .08, -.994)), ('Foot', t + 1, 3, (.036 * k, -.909, -.416))):
        BONES.append('%s_%s' % (s, n)); PAR.append(p); CHILD.append(t + c); FLAG.append(3); REST.append(unit(d))
    BONES.append('%s_Toe0' % s); PAR.append(t + 2); CHILD.append(-1); FLAG.append(2); REST.append(None)
IX = {b: i for i, b in enumerate(BONES)}
assert len(BONES) == 66
PALM = {'L': np.array([.99, -.058, .13]), 'R': np.array([.99, .058, -.13])}   # as the file keeps it: out of the back of the left hand, out of the right palm
PALM_OUT = {'L': -PALM['L'], 'R': PALM['R']}                                  # out of the palm
CURL = {'L': unit((.19, .94, -.285)), 'R': unit((.19, -.94, .285))}           # what the fingers close round, hand at rest


_rest = {}
def hand_rest(sk, s):
    """The turn from the skeleton's own rest hand to the clip file's."""
    key = (id(sk), s)
    if key not in _rest:
        b = lambda n: sk['SKEL_%s_%s' % (s, n)][:, 3]; h = SIDE[s] + 3; o = b('Hand'); d = b('Finger21') - o; n = np.cross(b('Finger11') - b('Finger41'), d)
        hook = b('Finger23') - b('Finger21'); hook = hook - unit(d) * (hook @ unit(d)); _rest[key] = frame(REST[h], PALM_OUT[s]) @ frame(d, n * np.sign(n @ hook)).T
    return _rest[key]


class Pose:
    swing = {}
    """One frame of one body: set the trunk, then reach with the hands and feet."""

    def __init__(self, sk):
        self.sk = sk; self.R = [np.eye(3) for _ in BONES]; self.root = np.zeros(3); self.P = {}

    def b(self, n): return self.sk['SKEL_' + n][:, 3]

    def trunk(self, root, pelvis, chest, head):
        self.root = np.asarray(root, float); R = self.R
        R[0] = R[1] = pelvis
        for i in range(7): R[IX['Spine%d' % i]] = slerp(pelvis, chest, min(1, (i + 1) / 3))   # the bend is low, so the chest moves as one piece
        for n, t in (('Neck0', .25), ('Neck2', .6), ('Head', 1)): R[IX[n]] = slerp(chest, head, t)
        self.settle()

    def settle(self):
        """Where the trunk's bones are, once they are turned."""
        R = self.R; pelvis, chest = R[0], R[IX['Spine6']]; p = self.b('Pelvis') + self.root; self.P['Pelvis'] = p; self.P['Spine_Root'] = p + pelvis @ (self.b('Spine_Root') - self.b('Pelvis'))
        chain = ['Spine_Root'] + ['Spine%d' % i for i in range(7)] + ['Neck0', 'Neck2', 'Head']
        for a, c in zip(chain, chain[1:]): self.P[c] = self.P[a] + R[IX[a]] @ (self.b(c) - self.b(a))
        for s in 'LR':
            self.P[s + '_Clavicle'] = self.P['Spine6'] + chest @ (self.b(s + '_Clavicle') - self.b('Spine6'))
            self.P[s + '_Thigh'] = p + pelvis @ (self.b(s + '_Thigh') - self.b('Pelvis'))

    def two(self, a, target, l1, l2, hint):
        d = target - a; r = np.linalg.norm(d); self.over = max(getattr(self, 'over', 0), r - (l1 + l2) * .995); r = min(r, (l1 + l2) * .995); d = unit(d)
        c = (l1 * l1 + r * r - l2 * l2) / (2 * r); h = np.sqrt(max(l1 * l1 - c * c, 0)); o = unit(hint - d * (hint @ d))
        mid = a + d * c + o * h; return mid, a + d * r

    def arm(self, s, wrist, fingers, palm, hint, shrug=0.0):
        """wrist: where; fingers/palm: which way they point; hint: which way the elbow goes."""
        i = SIDE[s]; chest = self.R[IX['Spine6']]; k = 1 if s == 'L' else -1
        self.R[i] = chest @ rot(Y, -k * shrug)
        ln = lambda a, b: np.linalg.norm(self.b(a) - self.b(b))
        d0 = self.b(s + '_UpperArm') - self.b(s + '_Clavicle')
        sh = self.P[s + '_Clavicle'] + self.R[i] @ REST[i] * np.linalg.norm(d0)
        l1, l2 = ln(s + '_UpperArm', s + '_Forearm'), ln(s + '_Forearm', s + '_Hand')
        el, wr = self.two(sh, np.asarray(wrist, float), l1, l2, np.asarray(hint, float))
        self.P.update({s + '_UpperArm': sh, s + '_Forearm': el, s + '_Hand': wr})
        u0, f0 = REST[i + 1], REST[i + 2]; u, f = unit(el - sh), unit(wr - el); n0 = np.cross(u0, f0); n = np.cross(u, f)
        if np.linalg.norm(n) < 1e-3: n = np.cross(u, hint)
        self.R[i + 1] = frame(u, n) @ frame(u0, n0).T
        R2 = frame(f, n) @ frame(f0, n0).T
        fd = unit(fingers); pn = unit(np.asarray(palm, float) - fd * (np.asarray(palm, float) @ fd))
        H = frame(fd, pn) @ frame(REST[i + 3], PALM_OUT[s]).T
        # half of the hand's turn about the forearm goes to the forearm, as in a real arm
        v = R2 @ PALM_OUT[s]; v = unit(v - f * (v @ f)); w = pn - f * (pn @ f)
        if np.linalg.norm(w) > .15:
            w = unit(w); ang = np.degrees(np.arctan2(np.cross(v, w) @ f, v @ w)); self.twist = max(getattr(self, 'twist', 0), abs(ang)); R2 = rot(f, np.clip(ang, -150, 150) * .5) @ R2
        self.R[i + 2] = R2; self.R[i + 3] = H
        self.bend = max(getattr(self, 'bend', 0), np.degrees(np.arccos(np.clip(f @ fd, -1, 1))))

    def fingers(self, s, curl, thumb=(25, 15), spread=0.0):
        """curl: how far each of the four fingers is closed, 0 to 1 (or one number)."""
        i = SIDE[s] + 3; H = self.R[i]; c4 = np.broadcast_to(curl, (4,)); k = 1 if s == 'L' else -1
        side = PALM_OUT[s]
        a, b = thumb
        T = rot(CURL[s], a) @ rot(REST[i], -k * b * 1.0)
        for j, t in enumerate((1, 1.25, 1.6)): self.R[i + 1 + j] = H @ slerp(np.eye(3), T, t)
        for f in range(4):
            g = c4[f]; fan = rot(side, spread * (1.5 - f) * k)
            for j, deg in enumerate((0, 62, 125, 165)): self.R[i + 4 + f * 4 + j] = H @ fan @ rot(CURL[s], deg * g)

    def flex(self, s, f, a, b):
        """One finger: the knuckle bent by a, the two joints after it by b each (0.7 b at the last)."""
        i = SIDE[s] + 3; H = self.R[i]
        for j, deg in enumerate((0, a, a + b, a + 1.7 * b)): self.R[i + f * 4 + j] = H @ rot(CURL[s], deg)

    def joints(self, s):
        """Where the finger joints are, and the tips. In the rest pose the fingers follow the hand."""
        i = SIDE[s] + 3; A = hand_rest(self.sk, s); n = '%s_Finger%d%d'
        for f, m in enumerate((3, 4, 4, 4, 4)):
            last = s + '_Hand'
            for j in range(m):
                k = n % (s, f, j); self.P[k] = self.P[last] + self.R[IX[last]] @ A @ (self.b(k) - self.b(last)); last = k
            before = n % (s, f, m - 2); self.P['%s_Tip%d' % (s, f)] = self.P[last] + self.R[IX[last]] @ A @ unit(self.b(last) - self.b(before)) * (.026 if f == 0 else .021)

    def thumb_to(self, s, target, most=60, bend=10):
        """The thumb points from its root towards a place, as far as a thumb can turn."""
        i = SIDE[s] + 4; H = self.R[i - 1]; A = hand_rest(self.sk, s)
        root = self.P[s + '_Hand'] + H @ A @ (self.b(s + '_Finger00') - self.b(s + '_Hand')); now = H @ A @ unit(self.b(s + '_Finger02') - self.b(s + '_Finger00')); d = unit(target - root)
        ax = np.cross(now, d); ang = min(np.degrees(np.arctan2(np.linalg.norm(ax), now @ d)), most)
        T = rot(ax, ang - bend) if np.linalg.norm(ax) > 1e-6 else np.eye(3); more = rot(ax, bend) if np.linalg.norm(ax) > 1e-6 else np.eye(3)
        self.R[i] = T @ H; self.R[i + 1] = more @ T @ H; self.R[i + 2] = more @ more @ T @ H

    def clear_arm(self, s, wrist, fingers, palm, hint, shrug=0.0, solid=None, want=38):
        """Like arm, with the elbow swung to where nothing goes through anything and the wrist is least bent."""
        best = None; hint = unit(hint); once = Pose.swing.get(s)       # settled for the whole clip, so the elbow does not jump about
        self.arm(s, wrist, fingers, palm, hint, shrug); ax = unit(self.P[s + '_Hand'] - self.P[s + '_UpperArm'])
        self.costs = getattr(self, 'costs', {}); self.costs[s] = {}
        give = isinstance(once, tuple)          # (middle,): the elbow may give way a little, picture by picture
        for a in (range(-96, 97, 8) if once is None else [once[0] + d for d in range(-48, 49, 8)] if give else (once,)):
            self.bend = self.twist = self.over = 0; self.arm(s, wrist, fingers, palm, rot(ax, a) @ hint, shrug); e, h = self.P[s + '_Forearm'], self.P[s + '_Hand']
            deep = max(max(self.in_body(e + (h - e) * t, .042) for t in (0, .25, .5, .75, 1)), 0)
            if solid: deep = max(deep, max(solid(e + (h - e) * t, .047 - .017 * t) for t in np.linspace(0, 1, 9)))
            easy = 0
            if s == 'R' and getattr(self, 'hanging', None):
                u = self.R[IX['Spine6']].T @ unit(e - self.P[s + '_UpperArm']); easy = 1.6 * max(0, np.degrees(np.arccos(np.clip(-u[2], -1, 1))) - self.hanging) + 70 * max(0, -u[1] - .45) + 90 * max(0, u[0] + .05)
            cost = easy + deep * 1500 + max(self.bend - want, 0) + max(self.twist - 80, 0) * .5 + abs(a - once[0] if give else a) * (.35 if give else getattr(self, 'elbow', .08))
            self.costs[s][a] = cost
            if best is None or cost < best[0]: best = (cost, a, deep, self.bend, self.twist, self.over)
        self.bend = self.twist = self.over = 0
        self.arm(s, wrist, fingers, palm, rot(ax, best[1]) @ hint, shrug); self.chosen = getattr(self, 'chosen', {}); self.chosen[s] = best[1]; self.deep = max(getattr(self, 'deep', 0), best[2]); self.bent = max(getattr(self, 'bent', 0), best[3])

    def in_body(self, q, r):
        """How deep a point with some flesh round it is inside the trunk (an oval, .17 by .125)."""
        a, b = self.P['Pelvis'], self.P['Spine6']; t = np.clip((q - a) @ (b - a) / ((b - a) @ (b - a)), 0, 1); C = self.R[IX['Spine3']]; d = C.T @ (q - a - (b - a) * t)
        if (q - b) @ (b - a) > .04: return 0
        wide, thick = getattr(self, 'bulk', (.165, .120)); l = np.hypot(d[0] / (wide + r), d[1] / (thick + r)); return max(0, (1 - l) * .14)

    def leg(self, s, ankle, yaw=0.0, hint=(0, -1, 0), pitch=0.0):
        i = IX[s + '_Thigh']; ln = lambda a, b: np.linalg.norm(self.b(a) - self.b(b)); k = 1 if s == 'L' else -1
        F = rot(Z, yaw); h = F @ np.asarray(hint, float)
        kn, an = self.two(self.P[s + '_Thigh'], np.asarray(ankle, float), ln(s + '_Thigh', s + '_Calf'), ln(s + '_Calf', s + '_Foot'), h)
        self.P.update({s + '_Calf': kn, s + '_Foot': an}); u, f = unit(kn - self.P[s + '_Thigh']), unit(an - kn); side = np.cross(h, Z)
        side0 = np.cross(-Y, Z)
        self.R[i] = frame(u, side) @ frame(REST[i], side0).T; self.R[i + 1] = frame(f, side) @ frame(REST[i + 1], side0).T
        self.R[i + 2] = F @ rot(X, pitch); self.R[i + 3] = F
        self.P[s + '_Toe0'] = an + self.R[i + 2] @ (self.b(s + '_Toe0') - self.b(s + '_Foot'))


# ---- where the guitar hangs, in the chest's frame (chest upright) ----
def guitar_axes(up_deg=24, ahead_deg=12, tilt_deg=8):
    neck = np.array([np.cos(np.radians(up_deg)) * np.cos(np.radians(ahead_deg)), -np.cos(np.radians(up_deg)) * np.sin(np.radians(ahead_deg)), np.sin(np.radians(up_deg))])
    back = Y - neck * (Y @ neck); G = np.stack([np.cross(unit(back), neck), unit(back), neck], 1)
    return G @ rot(Z, tilt_deg)      # the face looks a little up, so the player sees the strings


GUITARS = {
    # strings: how far in front of the middle they are at the picking hand; front, back: of the neck; body: how thick
    'guitar': dict(models=['prop_am_guitar_electric_02a', 'prop_am_guitar_electric_01a'], body=(-.045, -.195, .085), fret=(.235, .205, .165, .205), strum=-.15, strings=-.061, front=-.020, back=.004, face=-.051),
    'bass': dict(models=['prop_am_guitar_bass_01a', 'prop_am_guitar_electric_01a'], body=(-.045, -.190, .075), fret=(.235, .205, .165, .205), strum=-.13, strings=-.044, front=-.020, back=.002, face=-.021),
}
FRONT = {'guitar': ([0, .1, .2, .3], [-.0342, -.0284, -.0214, -.0147]), 'bass': ([0, .3], [-.0198, -.0195])}        # of the strings, along the neck (measured on the models)
SEX = {'jason': 'male', 'lucia': 'female'}
# Jason is broader than the body all this was worked out on, and wears his shirt loose: his hangs further out and lower.
# Where it hangs was searched for with real clothes of the game over every movement: nothing of the guitar inside them, and
# about a centimetre of air. The body bends between hips and chest, so a guitar fixed to the chest went through the belly.
HOLD = 'Pelvis'
SPINE = .25           # how much of the bending between hips and chest is left to somebody who holds a guitar
BULK = {'jason': (.190, .150)}; HANGS = {'jason': (-.049, -.008, -.120), 'lucia': (-.025, -.012, -.142)}; AHEAD = {'jason': -5, 'lucia': -8}; UP = {'jason': 29, 'lucia': 26}; TILT = {'jason': 8, 'lucia': 13}; NEARER = {'jason': .04}; ELBOW = {'jason': .14}


OUTLINE = [(-.49, .02), (-.45, .122), (-.35, .155), (-.25, .125), (-.17, .115), (-.10, .125), (-.03, .03), (.6, .024)]
def in_guitar(g, at, G, q, r):
    """How deep a point with some flesh round it is inside the guitar's body."""
    x, y, z = G.T @ (q - at)
    if z < -.49 - r or z > -.05: return 0
    w = np.interp(z, *zip(*OUTLINE)); return max(0, min(w + r - abs(x), y - (g['face'] - r), .029 + r - y))


_chord, _cost = {}, {}
PALM_OFF = .058
STRUM = {'jason': -.138, 'lucia': -.19}        # where along the strings
PICK = {'jason': (.678, -.008, .453), 'lucia': (.797, .055, .536)}     # which way the picking hand points: down, into the strings, along the neck
GRIP = (.060, -.030, 70)      # where the knuckles are against the neck (below it, in front of it), and how far the hand leans forward
def fret_fingers(p, key, g, gp, G, strings):
    """Bends each finger so its tip lies on a string and nothing goes through the neck. Worked out once a chord."""
    H = p.R[SIDE['L'] + 3]
    if key not in _chord:
        out = []; total = 0
        for f, sx in enumerate(strings, 1):
            best = None
            for a in range(-15, 91, 3):
                for c in range(0, 91, 3):
                    p.flex('L', f, a, c); p.joints('L'); pts = [p.P['L_Finger%d%d' % (f, j)] for j in (1, 2, 3)] + [p.P['L_Tip%d' % f]]; o = gp(0, 0, 0); q = [G.T @ (v - o) for v in pts]
                    cost = abs(q[3][0] - sx) + 4 * abs(q[3][1] - (g['front'] - .0035))
                    for n, (u, v) in enumerate(zip(q, q[1:])):
                        for t in (.0, .33, .66, 1.0):
                            m = u + (v - u) * t; cost += 4 * max(0, min(.024 + .008 - abs(m[0]), m[1] - (g['front'] - (.0075 - (.004 * t if n == 2 else 0))), g['back'] + .008 - m[1]))
                    cost += .0002 * abs(a - 35) + .0002 * abs(c - 45)
                    if best is None or cost < best[0]: best = (cost, a, c)
            out.append(best[1:]); total += best[0]
        _chord[key] = out; _cost[key] = total
    return _chord[key]


# ---- how the band moves ----
# The bodies are real: captured dances and swaying to music out of the game's own files (mocap.py). The arms are ours,
# solved onto the instrument. Nothing follows a song's tempo; every clip simply runs at its own natural speed.

def ramp(t, marks, length, move=.28):
    """marks: (second, value) all round the loop. Holds each value and glides to the next just before its time.
    Gives the value, and how far into a glide we are (0 at both ends, 1 in the middle)."""
    t %= length; k = max([i for i, m in enumerate(marks) if m[0] <= t] or [len(marks) - 1]); v = np.asarray(marks[k][1], float); nx = marks[(k + 1) % len(marks)]
    left = (nx[0] - t) % length; w = sm(np.clip(1 - left / move, 0, 1)); return v * (1 - w) + np.asarray(nx[1], float) * w, 4 * w * (1 - w)


def turn_part(R, k): return slerp(np.eye(3), R, k)


class Loop:
    """A captured movement, wrapped round."""
    def __init__(self, name):
        self.q = mocap.load(name); self.n = len(self.q['hips']); self.length = self.n / FPS; T = self.q['turn'].astype(float)
        for b in range(T.shape[1]):          # the head's own layer does not always end where it began: spread that over the last second
            E = T[0, b] @ T[-1, b].T
            for k in range(1, 31): T[-k, b] = slerp(np.eye(3), E, sm(1 - k / 31)) @ T[-k, b]
        w = np.exp(-.5 * (np.arange(-5, 6) / 1.6) ** 2); w /= w.sum()
        for b in (9, 10, 11):                # neck and head: no snapping
            u, _, v = np.linalg.svd(sum(x * np.roll(T[:, b], d, 0) for x, d in zip(w, range(-5, 6)))); T[:, b] = u @ v
        self.T = T
        u, _, v = np.linalg.svd(T[:, 6].mean(0)); self.chest = u @ v; u, _, v = np.linalg.svd(T[:, 11].mean(0)); self.head = u @ v
        f = self.chest @ Z; self.lean = np.degrees(np.arctan2(-f[1], f[2])); f = self.chest @ -Y; self.yaw = np.degrees(np.arctan2(f[0], -f[1]))

    def calmed(self, i, k):
        """The trunk in picture i with only part (k) of its bending and twisting against the hips."""
        if not hasattr(self, 'bent'):
            self.bent = []
            for b in range(12): u, _, v = np.linalg.svd(np.einsum('nji,njk->ik', self.T[:, 0], self.T[:, b])); self.bent.append(u @ v)
        T = self.T[i].copy(); H = T[0].copy()
        for b in range(1, 12): T[b] = H @ slerp(self.bent[b], H.T @ T[b], k if b < 9 else (1 + k) / 2)
        return T

    def stand(self, p, i, lean=5.0, much=1.0, spine=1.0):
        """Puts the body in place for picture i, bent forward by `lean` degrees on average."""
        i %= self.n; T = self.T[i] if spine == 1 else self.calmed(i, spine); leg = sum(np.linalg.norm(p.b(a) - p.b(b)) for a, b in (('L_Thigh', 'L_Calf'), ('L_Calf', 'L_Foot'))); face = rot(Z, -self.yaw)
        mean = self.q['hips'].mean(0); p.root = face @ (mean + (self.q['hips'][i] - mean) * [much, much, 1]) * leg
        for k in range(12):
            R = face @ T[k]
            if k >= 2: R = R @ rot(X, (lean - self.lean) * min(1, (k - 1) / 4))          # the correction grows up the spine
            p.R[k] = R
        p.settle(); p.foot0 = [face @ T[12], face @ T[13]]
        for s, j in (('L', 0), ('R', 1)):
            r = p.b(s + '_Foot'); p.leg(s, r * [1, 1, 1] + face @ self.q['ankle'][i][j] * leg, hint=unit(face @ self.q['knee'][i][j] + np.array([0, -.03, 0]))); f = IX[s + '_Foot']; p.R[f] = p.R[f + 1] = p.foot0[j]
            p.P[s + '_Toe0'] = p.P[s + '_Foot'] + p.R[f] @ (p.b(s + '_Toe0') - p.b(s + '_Foot'))

    def sway(self, i, much):
        """Only how the chest and the head move about their middle, for someone who sits or has to stay at a keyboard."""
        i %= self.n; return turn_part(self.T[i][6] @ self.chest.T, much), turn_part(self.T[i][11] @ self.head.T, much)


_loops = {}
def loop(name):
    if name not in _loops: _loops[name] = Loop(name)
    return _loops[name]


_hang = {}
def hang(p, sk, who, inst):
    """Where the guitar is. It is placed once, on somebody standing straight, and from then on it goes with one bone."""
    key = (who, inst)
    if key not in _hang:
        q = Pose(sk); loop('miss').stand(q, 0, lean=HANG, much=.8); C = q.R[IX['Spine5']] @ rot(X, -HANG); G0 = guitar_axes(UP.get(who, 24), AHEAD.get(who, 12), TILT.get(who, 8))
        at = q.P['Spine5'] + C @ (np.array(GUITARS[inst]['body']) + np.array(HANGS.get(who, (0, 0, 0))) + G0[:, 2] * .30 - q.b('Spine5')); H = q.R[IX[HOLD]]; _hang[key] = (H.T @ (at - q.P[HOLD]), H.T @ C @ G0)
    o, A = _hang[key]; H = p.R[IX[HOLD]]; return p.P[HOLD] + H @ o, H @ A


def face_to(p, yaw, pitch, w):
    """Turns the head some of the way (w) to where the hands are; the neck shares it."""
    if w <= 0: return
    C = p.R[IX['Spine6']]; f = C @ -Y; want = rot(Z, np.degrees(np.arctan2(f[0], -f[1])) + yaw) @ rot(X, pitch); H = slerp(p.R[IX['Head']], want, w)
    for n, k in (('Neck0', .3), ('Neck2', .65), ('Head', 1)): p.R[IX[n]] = slerp(C, H, k)
    p.settle()


HANG = 5.0      # how far forward the players lean on average; the guitar hangs straight at that
CH = [((-.004, .006, -.010, .012), .30), ((.010, -.002, .004, -.008), .16), ((-.010, -.010, .004, .010), .40), ((.004, .012, -.004, .006), .24)]     # which string each finger is on, and how slanted the hand is
FRETS = {'groove': [.20, .27, .17, .24, .30], 'hype': [.30, .22, .34, .26, .18, .32], 'miss': [.21, .21], 'win': [.24, .24], 'lose': [.20, .20], 'ready': [.205, .205]}


def player(sk, who, inst, mood, i):
    """One picture of a standing guitar or bass player."""
    g = dict(GUITARS[inst], strum=STRUM[who]); p = Pose(sk); p.bulk = BULK.get(who, (.165, .120)); p.elbow = ELBOW.get(who, .08); bass = inst == 'bass'; still = mood in ('miss', 'lose', 'ready'); L = loop({'miss': 'miss', 'ready': 'miss', 'lose': 'lose'}.get(mood, who + '-' + mood)); T = L.length
    t = 0.0 if mood == 'ready' else i / FPS
    L.stand(p, 0 if mood == 'ready' else i, lean=HANG + {'lose': 5, 'miss': 3}.get(mood, 0), much=.8, spine=SPINE)
    # the eyes: on the hands now and then, else wherever the captured head goes
    half = T / 2; w = {'groove': ramp(t, [(0, 0.0), (T * .30, .85), (T * .62, 0.0), (T * .84, .6)], T, .55)[0], 'hype': ramp(t, [(0, 0.0), (T * .45, .7), (T * .63, 0.0)], T, .5)[0], 'miss': .95, 'ready': .95, 'lose': .8, 'win': 0}[mood]
    face_to(p, 24 if mood != 'lose' else 4, {'miss': 27, 'ready': 27, 'lose': 30}.get(mood, 22), float(w))
    at, G = hang(p, sk, who, inst)
    gp = lambda x, y, z: at + G @ np.array([x, y, z]); p.guitar = (at, G); solid = lambda q, r: in_guitar(g, at, G, q, r)

    # left hand: a chord every two seconds or so; on the way it comes off the strings and slides along the neck
    fr = [f - NEARER.get(who, 0) for f in FRETS[mood]]; m = len(fr) if still or mood == 'win' else max(2, int(round(T / (1.7 if mood == 'hype' else 2.1)))); step = T / m
    tf = (t + (0.4 if bass else 0)) % T; where, moving = ramp(tf, [(k * step, fr[k % len(fr)] if k < m - 1 or m <= len(fr) else fr[(k + 2) % len(fr)]) for k in range(m)], T, .26)
    if still or mood == 'win': moving = 0
    g['front'] = float(np.interp(where, *FRONT[inst]))
    chord, _ = ramp(tf, [(k * step, np.eye(4)[k % 4]) for k in range(m)], T, .26)
    if still or mood == 'win': chord = np.eye(4)[1]
    tilt = sum(c * CH[k][1] for k, c in enumerate(chord)); lx, ly, la = GRIP
    since = tf % step; shake = np.sin(2 * np.pi * 5.2 * tf) * sm(np.clip((since - .7) / .3, 0, 1)) * (moving < .01) * (0 if still else .0035)           # vibrato once a chord has rung for a while
    def hand(tilt, off):
        a = np.radians(la); fd = unit(-G[:, 0] * np.cos(a) - G[:, 1] * np.sin(a) + G[:, 2] * tilt); pn = unit(-G[:, 0] * np.sin(a) + G[:, 1] * np.cos(a)); return gp(lx + .4 * off, g['front'] + ly - off, where + shake) - fd * .092, fd, pn
    p.shapes = []
    for k in range(4):
        if chord[k] > 0 or not still:
            wr, fd, pn = hand(CH[k][1], 0); key = (id(sk), inst, k)
            if key not in _chord: p.arm('L', wr, fd, pn, (.55, .25, -1)); at_z = where; fret_fingers(p, key, g, gp, G, CH[k][0])
    wr, fd, pn = hand(tilt, .016 * moving); p.clear_arm('L', wr, fd, pn, (.55, .25, -1), solid=solid)
    now = sum(c * np.array(_chord[(id(sk), inst, k)], float) for k, c in enumerate(chord) if c > 0)
    for f in range(4):
        lift = 16 * moving
        if not still and mood != 'win':       # a finger comes up and hammers down again, another one each time
            beat = step / 4; j = int(since / beat); u = (since % beat) / beat
            if f == [3, 2, 3, 1][(j + int(tf / step)) % 4] and j in (1, 2, 3): lift += 13 * (sm(u / .5) if u < .5 else 1 - sm(min((u - .5) / .28, 1)))
        p.flex('L', f + 1, now[f][0] - lift, now[f][1] - lift * .8)
    p.thumb_to('L', gp(.004, g['back'] + .022, where + shake + .005), most=75, bend=4)

    # right hand
    if mood == 'win':       # a fist in the air, pumping; the left hand keeps the neck
        n = max(2, round(T / .62)); up = np.cos(2 * np.pi * t * n / T); C6 = p.R[IX['Spine6']]
        p.arm('R', p.P['Spine6'] + C6 @ np.array([-.25 - .02 * up, -.10 - .05 * (1 - up), .46 + .06 * up]), C6 @ unit((.05, -.12 - .10 * (1 - up), 1)), (.35, -1, 0), (-1, -.2, -.1), shrug=14 + 4 * up); p.fingers('R', 1.0); p.thumb_to('R', p.P['R_Hand'] + np.array([.03, -.09, .07]), most=70)
    else:
        if bass:             # two fingers walk on the strings, and the hand goes from string to string
            n = 2 * round(T / (.50 if mood == 'hype' else .62)); u = t * n / T; a = [0, 0]
            if not still:
                for f in (0, 1): v = (u + f) % 2 / 2; a[f] = sm(v / .55) if v < .55 else 1 - sm(min((v - .55) / .16, 1))       # opens slowly, plucks fast
            s, _ = ramp(t, [(k * T / 6, [-.012, -.004, .010, .002, .014, -.006][k]) for k in range(6)], T, .16) if not still else (.0, 0)
            pt = gp(float(s), g['strings'] - .003 * (a[0] + a[1] - 1), g['strum'] + .004 * np.sin(2 * np.pi * u / 2) * (not still)); turn = rot(G[:, 1], 3 * np.sin(np.pi * u) * (not still)); curl = (.56 - .28 * a[0], .56 - .28 * a[1], .50, .55)
        else:                # the forearm swings all the time and the wrist whips after it; down strokes are big, some up strokes pass over the strings
            n = 4 * round(T / (4 * (.46 if mood == 'hype' else .54))); u = t * n / T; big = {'groove': .040, 'hype': .049}.get(mood, 0); k = int(u) % 4; v = u % 1
            down, back = [(1, .75), (.80, .95), (.95, .60), (.75, 1)][k]; nx = [(1, .75), (.80, .95), (.95, .60), (.75, 1)][(k + 1) % 4][0]
            s = -np.cos(2 * np.pi * v); amp = down if v < .5 else back; x = big * s * (amp if (v < .25 or v > .75) else down)
            x = big * (-np.cos(2 * np.pi * v)) * (down * (1 - v) + nx * v) ; miss = 0 if v < .5 else (1 - back) * np.sin(np.pi * (v - .5) * 2)
            pt = gp(x + .004, g['strings'] - .002 - .010 * (x / .055) ** 2 - .035 * miss, g['strum'] + .10 * x); turn = rot(G[:, 1], np.degrees(.55 * x / .066)) @ rot(G[:, 2], 90 * x * 1.2); curl = (.50 + .04 * s * (big > 0), .55, .62, .66)
        # the wrist stands off the body and the hand comes down to the strings from there
        fd = turn @ unit(G @ np.array(PICK[who])); pn = turn @ unit(G[:, 1] * .95 - G[:, 0] * .32)
        p.fist = pt; p.hanging = 42; p.clear_arm('R', pt - fd * .118 - pn * PALM_OFF, fd, pn, (-1, .3, -.6), solid=solid); p.fingers('R', curl); p.joints('R')
        p.thumb_to('R', p.P['R_Tip1'] * .7 + p.P['R_Finger12'] * .3, most=45)
    return p


# ---- sitting at the kit. The kit's own frame is the player's: its front faces -y. ----
# The right hand keeps time on the big tom at the right, the left plays the snare: neither arm crosses the body.
KIT = dict(snare=(.375, .085, .715), ride=(-.575, .065, 1.000), tom=(-.43, .13, .665))
SEAT = dict(at=(.03, .82), stool=.456)
STICK = .29     # from the fist to the tip
BACK = {'R': (.12, 1), 'L': (.15, 1)}     # which way each stick comes from


def beats(mood, n):
    """The drum part: for each hand (beat, drum, how high the stick comes from)."""
    R, L, kick = [], [], []
    for b in range(n):
        q = b % 4; fill = b >= n - (2 if mood == 'hype' else 1); crash = b == 0 or (mood == 'hype' and b == n // 2 // 4 * 4)
        if fill: R += [(b, 'tom', .13)] + ([(b + .5, 'tom', .11)] if b < n - 1 else []); L += [(b + .25, 'snare', .12), (b + .75, 'snare', .14)]
        else:
            R += [(b, 'ride' if crash else 'tom', .13 if crash else .15), (b + .5, 'tom', .08)]
            if q in (1, 3): L.append((b, 'snare', .30 if mood == 'hype' else .24))
            if q == 2: L.append((b + .25, 'snare', .06))
        if q in (0, 2): kick.append(b)
        if q == 2: kick.append(b + .5)
    return R, L, kick


def drummer(sk, sex, mood, i):
    p = Pose(sk); still = mood == 'ready'; L = loop('%s-drums-%s' % (sex, 'groove' if still else mood)); n = 4 * round(L.length / (4 * (.46 if mood == 'hype' else .54))); b = 0 if still else i / L.n * n
    foot = sk['SKEL_L_Foot'][2, 3] - .062                                          # the floor, under the ankle bone
    hip = foot + SEAT['stool'] + .115 - sk['SKEL_Pelvis'][2, 3]
    R, Lh, kicks = beats('groove' if still else mood, n); C, H = (np.eye(3), np.eye(3)) if still else L.sway(i, .85); up = L.q['hips'][i % L.n] - L.q['hips'].mean(0)
    K = lambda k: np.array([KIT[k][0] - SEAT['at'][0], KIT[k][1] - SEAT['at'][1], KIT[k][2] + foot]); hands = {}
    for s, hits in (('R', R), ('L', Lh)):
        near = max([h for h in hits if h[0] <= b] or [(hits[-1][0] - n,) + hits[-1][1:]]); nx = min([h for h in hits if h[0] > b] or [(hits[0][0] + n,) + hits[0][1:]])
        gap = nx[0] - near[0]; u = (b - near[0]) / gap; fall = min(.45, .32 / gap); high = nx[2]; rise = sm(min(u / max(1 - fall, .01), 1)) if u < 1 - fall else 1 - ((u - 1 + fall) / fall) ** 2
        w = sm(np.clip(u / (1 - fall * .6), 0, 1)); hands[s] = (K(near[1]) * (1 - w) + K(nx[1]) * w, .02 if still else high * rise)
    p.beat = b; crash = max(0, 1 - min(abs(b - h[0]) for h in R + [(R[0][0] + n, 'ride')] if h[1] == 'ride') / 1.2) if not still else 0
    chest = rot(Z, -9 * sm(crash)) @ C @ rot(X, 11 + 7 * sm(crash)); head = rot(Z, -20 * sm(crash)) @ H @ rot(X, 12)
    p.trunk(np.array([up[0] * .25, .02, hip + up[2] * .15]) if not still else np.array([0, .02, hip]), rot(X, -3) @ turn_part(C, .15), chest, head); p.floor = foot; p.tips = {}
    for s in 'RL':
        k = 1 if s == 'L' else -1; on, up = hands[s]; tip = on + Z * (.007 + up); back = BACK[s]
        flat = unit(np.array([back[0], back[1], 0])); fist = on + flat * STICK * .97 + Z * (.045 + .52 * up); d = unit(tip - fist); tip = fist + d * STICK
        fd = rot(Z, k * 26) @ unit(np.array([d[0], d[1], d[2] * .6 - .05])); pn = unit(np.array([-k * .30, 0, -1.0]))       # the stick crosses the palm at an angle, out between thumb and first finger
        p.clear_arm(s, fist - fd * .078 - pn * .026, fd, pn, (k * .8, .45, -.7)); p.fingers(s, (.60, .66, .70, .72)); p.joints(s); p.thumb_to(s, fist + d * .045 + Z * .004, most=50); p.tips[s] = (fist, tip)
    # feet: the right on the kick pedal, the left heel keeping time on the hat's
    near = min(min((b - k) % n, (k - b) % n) for k in kicks); kick = 0 if still else 1 - sm(min(near / .28, 1)); heel = 0 if still else (1 + np.cos(2 * np.pi * b)) / 2
    for s, x, y, pit in (('L', .31, -.41, 4 + 7 * (1 - heel)), ('R', -.07, -.48, 13 - 12 * kick)):
        p.leg(s, (x, y, foot + .062 + .02 + .0012 * pit), yaw=14 if s == 'L' else -8, hint=(0, -1, 1.2), pitch=pit)
    return p


KEYS = dict(z=.934, ahead=.47)      # the top of the keys over the floor, and how far ahead of the player the board's middle is


def keys(sk, sex, mood, i):
    p = Pose(sk); still = mood == 'ready'; L = loop('%s-keys-%s' % (sex, 'groove' if still else mood)); i = 0 if still else i; T = L.length; t = i / FPS; L.stand(p, i, lean=10, much=.45)
    w, _ = ramp(t, [(0, .9), (T * .28, .1), (T * .45, .9), (T * .80, .15)], T, .5); face_to(p, 0, 30, .9 if still else float(w))
    foot = sk['SKEL_L_Foot'][2, 3] - .062; top = foot + KEYS['z']; p.floor = foot; n = 4 * round(T / (4 * (.50 if mood == 'hype' else .58))); beat = T / n
    where = {'L': [.24, .18, .27, .21], 'R': [.16, .22, .13, .26, .19, .24, .15, .21]}; every = {'L': 2, 'R': 1}
    for s, k in (('L', 1), ('R', -1)):
        step = every[s] * beat; m = int(round(T / step)); x, go = ramp(t, [(j * step, where[s][j % len(where[s])]) for j in range(m)], T, .24); x = float(x); u = (t % step) / step; j = int(t / step)
        if still: x, go, u = .20, 0, .3
        # a chord lands on the beat, rests on the keys, and comes off just before the next; the right hand runs a few notes in between
        off = 0 if still else sm(np.clip((u - .70) / .16, 0, 1)) * (1 - sm(np.clip((u - .90) / .10, 0, 1))); up = .034 * off + .012 * go
        run = 0 if still or s == 'L' else 1; press = []
        for f in range(4):
            c = [.30, .34, .34, .29][f]; ph = (t / (beat / 4) - f) % 4 if j % 4 in (1, 2) else (t / (beat / 4) + f) % 4; press.append(c + (.10 * (1 - sm(min(abs(ph - .5) * 2, 1))) - .03 if run else .03 * np.sin(2 * np.pi * t / beat + f) * (not still)) - .06 * off)
        fd = unit((-k * (.10 + .5 * (x - .2)), -1, -.16 - .20 * off)); tip = np.array([k * x, -(KEYS['ahead'] - .115), top]); wrist = tip - fd * .155 + Z * .06
        for _ in range(3):      # the wrist goes where the lowest fingertip just touches
            p.clear_arm(s, wrist, fd, (0, .05, -1), (k * .8, .5, -.6)); p.fingers(s, press, spread=5); p.joints(s)
            low = min(p.P['%s_Tip%d' % (s, f)][2] for f in (1, 2, 3, 4)) - .007; mid = np.mean([p.P['%s_Tip%d' % (s, f)] for f in (1, 2, 3, 4)], 0); wrist = wrist + np.array([0, tip[1] - mid[1], top + up - low])
        p.thumb_to(s, np.array([k * (x - .055), tip[1] + .035, top + up + .012]), most=45); p.joints(s)
    return p


def clapper(sk, sex, i):
    """Someone in the crowd, clapping over their head about once a second."""
    L = loop(sex + '-clap'); p = Pose(sk); L.stand(p, i, lean=3); n = round(L.length / 1.06); u = i / L.n * n; gap = .035 + .15 * sm((1 - np.cos(2 * np.pi * u)) / 2); face_to(p, 0, -6, .45); C = p.R[IX['Spine6']]
    top = p.P['Spine6'] + C @ np.array([0, -.24, .40 + .035 * np.cos(2 * np.pi * u)])
    for s, k in (('L', 1), ('R', -1)): p.arm(s, top + C @ np.array([k * gap, 0, 0]), C @ unit((-k * .12, -.35, 1)), C @ np.array([-k, 0, 0]), C @ np.array([k * .9, 0, -1.])); p.fingers(s, .10, thumb=(8, -10), spread=3)
    return p


CLIPS, LONG = {}, {}
def add(name, body, fn): CLIPS[name] = fn; LONG[name] = body
for who in ('jason', 'lucia'):
    for inst in ('guitar', 'bass'):
        for mood in ('groove', 'hype', 'miss', 'win', 'lose', 'ready'):
            add('fest-%s-%s-%s' % (who, inst, mood), {'miss': 'miss', 'ready': None, 'lose': 'lose'}.get(mood, who + '-' + mood), lambda i, w=who, n=inst, m=mood: player(SK[SEX[w]], w, n, m, i))
for sex in ('male', 'female'):
    for mood in ('groove', 'hype', 'ready'):
        for what, fn in (('drums', drummer), ('keys', keys)): add('fest-%s-%s-%s' % (sex, what, mood), None if mood == 'ready' else '%s-%s-%s' % (sex, what, mood), lambda i, s=sex, m=mood, f=fn: f(SK[s], s, m, i))
    add('fest-%s-clap' % sex, sex + '-clap', lambda i, s=sex: clapper(SK[s], s, i))
STILL = 30      # pictures in a clip that only holds a pose, for putting the instruments into the hands


def header(n):
    B = np.diag([-1.0, -1.0, 1.0])
    h = b'VIAN' + struct.pack('<IfIIII', 4, FPS, n, 66, 1, 0) + struct.pack('<I', 1) + struct.pack('<9f', *B.flatten())
    other = {'Neck0': 0x912c4db2, 'Neck2': 0x9aba60ce}        # the older names of two neck bones, as the stock clips give them
    for i, name in enumerate(BONES):
        r = REST[i] if REST[i] is not None else np.zeros(3); q = PALM[name[0]] if name in ('L_Hand', 'R_Hand') else np.zeros(3)
        h += struct.pack('<IIiii6f', joaat('SKEL_' + name), other.get(name, 0), PAR[i], CHILD[i], FLAG[i], *r, *q)
    return h


def frames(name):
    fn, body = CLIPS[name], LONG[name]; n = loop(body).n if body else STILL; Pose.swing = {}; tries = [fn(int(n * k / 10)) for k in range(10 if body else 1)]; best = {}
    for s in 'LR':
        c = [p.costs[s] for p in tries if hasattr(p, 'costs') and s in p.costs]
        if c: best[s] = min(c[0], key=lambda a: sum(x[a] for x in c) + 3 * max(x[a] for x in c))
    Pose.swing = best; F = [fn(i) for i in range(n)] if body else [fn(0)] * n
    if body and 'R' in best and max(p.deep for p in F) > .008:       # an arm that touches something now and then: let its elbow give way, smoothly
        for s in 'LR':
            a = []
            for i in range(n): Pose.swing = {k: float(np.broadcast_to(v, n)[i]) for k, v in best.items()}; Pose.swing[s] = (Pose.swing[s],); a.append(fn(i).chosen[s])
            w = np.exp(-.5 * (np.arange(-9, 10) / 3.5) ** 2); a = np.array(a, float); best[s] = np.convolve(np.r_[a[-9:], a, a[:9]], w / w.sum(), 'valid')
        F = []
        for i in range(n): Pose.swing = {s: float(best[s][i]) for s in 'LR'}; F.append(fn(i))
    Pose.swing = {}; return F


def write(name, F):
    Q = np.array([[m2q(R) for R in p.R] for p in F])
    for i in range(1, len(Q)): Q[i] *= np.where((Q[i] * Q[i - 1]).sum(1, keepdims=True) < 0, -1, 1)
    a = np.concatenate([np.array([p.root for p in F]), Q.reshape(len(F), -1)], 1).astype('<f4')
    open(os.path.join(HERE, 'out', name + '.vian'), 'wb').write(header(len(F)) + a.tobytes())


# What the script can see in the game: three bones make a frame. From the first towards the second is x;
# the third gives the plane; `size` is how far the first two are apart, for bodies of another size.
SEEN = {'chest': ('Spine3', 'L_UpperArm', 'R_UpperArm'), 'L': ('L_Hand', 'L_Finger20', 'L_Finger10'), 'R': ('R_Hand', 'R_Finger20', 'R_Finger10')}


def hand_points(p): p.joints('L'); p.joints('R')


def seen(p, what):
    o, a, b = (p.P[n] for n in SEEN[what]); return o, frame(a - o, b - o), np.linalg.norm(a - o)


def place(F, what, origin, axes):
    """Where a thing is in that frame, over all pictures of a clip."""
    O, A, L = [], [], []
    for p in F:
        hand_points(p); o, C, l = seen(p, what); O.append(C.T @ (origin(p) - o)); A.append(C.T @ axes(p)); L.append(l)
    u, _, v = np.linalg.svd(np.mean(A, 0)); A = [u @ v]         # the mean turn, still a turn
    return dict(bones=['SKEL_' + n for n in SEEN[what]], at=np.mean(O, 0).round(4).tolist(), axes=np.mean(A, 0).round(4).tolist(), size=round(float(np.mean(L)), 4)), np.linalg.norm(np.ptp(O, axis=0)) * 1000


def lua(v, pad=''):
    if isinstance(v, dict): return '{\n' + ''.join('%s    ["%s"] = %s,\n' % (pad, k, lua(x, pad + '    ')) for k, x in v.items()) + pad + '}'
    if isinstance(v, list): return '{ ' + ', '.join(lua(x) for x in v) + ' }'
    return '"%s"' % v if isinstance(v, str) else repr(v)


def make(name):
    F = frames(name); write(name, F); places = {}
    note = 'arm short by %.1f cm, wrist bent %d, turned %d, %.1f cm into something' % (max(max(getattr(p, 'over', 0) for p in F), 0) * 100, max(getattr(p, 'bent', p.bend) for p in F), max(p.twist for p in F), max(getattr(p, 'deep', 0) for p in F) * 100)
    if hasattr(F[0], 'chosen'): note += ', elbow %s' % {k: round(v) for k, v in F[0].chosen.items()}
    w = name[5:].split('-')
    if w[1] in GUITARS and w[2] == 'ready':          # in this one both hands rest on the instrument
        q, moves = place(F, 'chest', lambda p: p.guitar[0], lambda p: p.guitar[1]); note += '; guitar moves %.1f mm against the chest' % moves
        for s, k in (('L', 'left'), ('R', 'right')): q[k] = np.mean([p.guitar[1].T @ (p.P[s + '_Hand'] - p.guitar[0]) for p in F], 0).round(4).tolist()
        q['tips'] = np.mean([p.guitar[1].T @ (np.mean([p.P['L_Finger%d3' % f] for f in (1, 2, 3, 4)], 0) - p.guitar[0]) for p in F], 0).round(4).tolist()      # where the last finger joints are
        places['-'.join(w[:2])] = q
    if w[1] == 'drums' and w[2] == 'ready':
        for s in 'LR':
            def ax(p, s=s):
                y = -unit(p.tips[s][1] - p.tips[s][0]); x = unit(np.cross(y, Z)); return np.stack([x, y, np.cross(x, y)], 1)
            q, moves = place(F, s, lambda p, s=s: p.tips[s][1] - unit(p.tips[s][1] - p.tips[s][0]) * .203, ax); places['%s-stick-%s' % (w[0], s)] = q; note += '; %s stick moves %.0f mm in the hand' % (s, moves)
    if w[1] in ('drums', 'keys') and w[2] == 'ready':          # right, ahead and up from the player's mark
        m = np.mean([(p.P['L_Hand'] + p.P['R_Hand']) / 2 - Z * p.floor for p in F], 0); places['%s-%s' % (w[0], w[1])] = [round(float(v), 4) for v in (-m[0], -m[1], m[2])]
    return places, '%-28s %s' % (name, note)


if __name__ == '__main__':
    from concurrent.futures import ProcessPoolExecutor
    os.makedirs(os.path.join(HERE, 'out'), exist_ok=True); places = {}
    with ProcessPoolExecutor(8) as pool:
        for q, line in pool.map(make, sys.argv[1:] or CLIPS): places.update(q); print(line)
    if sys.argv[1:]: sys.exit()
    kit = dict(drum_seat=[-SEAT['at'][0], SEAT['at'][1]], keys_ahead=KEYS['ahead'], hangs_from='SKEL_' + HOLD)
    out = '-- Written by clips/make_clips.py: where the band\'s things sit against their bones. Metres.\nreturn ' + lua(dict(places, **kit)) + '\n'
    open(os.path.join(HERE, '..', 'scripts', 'lib', 'festival_band_places.luau'), 'w', newline='\n').write(out)
