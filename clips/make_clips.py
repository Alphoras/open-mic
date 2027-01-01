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

    def flex(self, s, f, a, b, aside=0, under=0):
        """One finger: the knuckle bent by a, the two joints after it by b each (0.7 b at the last). `aside`: towards the thumb or away from it.
        `under`: how far it closes in under the palm, towards the root of the thumb, instead of straight back."""
        i = SIDE[s] + 3; H = self.R[i]; T = rot(PALM_OUT[s], aside) if aside else np.eye(3); axis = rot(np.cross(CURL[s], PALM_OUT[s]), under) @ CURL[s] if under else CURL[s]
        for j, deg in enumerate((0, a, a + b, a + 1.7 * b)): self.R[i + f * 4 + j] = H @ rot(axis, deg) @ (T if j else np.eye(3))       # first together, then bent: a spread finger that bends goes on leaning out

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
                u = self.R[IX['Spine6']].T @ unit(e - self.P[s + '_UpperArm']); easy = 1.6 * max(0, np.degrees(np.arccos(np.clip(-u[2], -1, 1))) - self.hanging) + 70 * max(0, -u[1] - FORWARD) + 90 * max(0, u[0] + .05)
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
LOOSE = .60           # the same while they play on: those movements bend far less to begin with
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
# The picking hand, in the guitar's own frame (x down across the strings, y into the body, z along the neck).
STRUM = {'guitar': {'jason': -.180, 'lucia': -.205}, 'bass': {'jason': -.205, 'lucia': -.220}}      # where the pick or the fingers meet the strings: over the pickups
PICK = {'jason': (.93, -.30, .15), 'lucia': (.93, -.12, .35)}       # which way the hand points
HANGING, FORWARD = 50, .60      # how far the right upper arm may leave the side, and how far ahead it may reach, before it counts against a pose
ROLL = 12             # the thumb's side is a little nearer to the strings
HOLDS = {'guitar': ((48, 52), (58, 50), (62, 48), (62, 44)), 'bass': ((30, 34), (34, 38), (52, 50), (58, 48))}     # how each finger is bent: round a pick, or two of them free to pluck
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


def picking(p, where, turn, G, who, shape, pinch):
    """Wrist, fingers' way and palm, so that the pick (or the two plucking fingertips) is exactly at a place."""
    fd = turn @ unit(G @ np.array(PICK[who])); pn = G[:, 1] - fd * (G[:, 1] @ fd); pn = rot(fd, ROLL) @ (turn @ unit(pn)); pn = unit(pn - fd * (pn @ fd)); i = SIDE['R'] + 3
    H = frame(fd, pn) @ frame(REST[i], PALM_OUT['R']).T; q = Pose(p.sk); q.R = list(p.R); q.R[i] = H; q.P = {'R_Hand': np.zeros(3)}
    for f in range(4): q.flex('R', f + 1, *shape[f])
    q.joints('R')
    if pinch: q.thumb_to('R', q.P['R_Tip1'] * .75 + q.P['R_Finger13'] * .25 + pn * .004, most=60); q.joints('R')
    tip = q.P['R_Tip1'] * .6 + q.P['R_Tip0'] * .4 + unit(q.P['R_Tip1'] - q.P['R_Finger13']) * .006 if pinch else (q.P['R_Tip1'] + q.P['R_Tip2']) / 2
    return where - tip, fd, pn


# One bar of strumming: for the down and the up stroke of each beat, how loud (0: the hand passes over the strings; -1: the chord rings and the hand hardly moves)
BARS = {'groove': [((1, .0), (.62, .70), (.0, .78), (.66, .55)), ((1, .55), (.0, .72), (.80, .0), (.60, .62)), ((1, .0), (.0, .66), (.72, .0), (.0, .58)), ((.9, .0), (-1, -1), (-1, .0), (.55, .60))],
        'hype': [((1, .70), (.85, .75), (.0, .90), (.85, .75)), ((1, .0), (.95, .80), (.80, .85), (1, .85)), ((1, .0), (1, .0), (.0, .85), (.9, .80)), ((1, -1), (-1, .0), (.80, .75), (1, .70))]}


_order = {}
def strum(u, n, mood, who):
    """Where the hand is across the strings (-1 above, 1 below), how far it is lifted off them, and how hard it goes.
    The arm never stops swinging; what changes is how wide it swings and whether it touches."""
    if (who, mood, n) not in _order:       # which bar comes when: never the same one three times, the quiet one seldom
        g = chance(who, mood, 'bars'); o = []
        while len(o) < n // 4: c = int(g.choice(4, p=[.34, .28, .24, .14])); o += [c] if o[-2:] != [c, c] and not (c == 3 and 3 in o[-3:]) else []
        _order[who, mood, n] = o
    u %= n; k = int(u); bars = [BARS[mood][c] for c in _order[who, mood, n]]; at = lambda j, h: bars[(j % n) // 4 % len(bars)][(j % n) % 4][h]; v = u - k
    down, up, nx = at(k, 0), at(k, 1), at(k + 1, 0); wide = lambda a: .62 + .38 * a if a >= 0 else .22
    d = .44             # a down stroke falls a little faster than the up stroke comes back
    if v < d: w = v / d; x = -np.cos(np.pi * w); hard = down; top, low = wide(down), wide(down) * .9
    else: w = (v - d) / (1 - d); x = np.cos(np.pi * w); hard = up; top, low = wide(nx), wide(down) * .9
    return x * (low if x > 0 else top), (1 - min(max(hard, 0) * 2, 1)) * (.5 if hard < 0 else 1) * np.sin(np.pi * w), hard


# ---- how the band moves ----
# The bodies are real: captured dances and swaying to music out of the game's own files (mocap.py). The arms are ours,
# solved onto the instrument. Nothing follows a song's tempo; every clip simply runs at its own natural speed.

def strokes(T, inst, mood):
    """How many strokes fit into a clip, in whole bars."""
    k, sec = (4, .36 if mood == 'hype' else .44) if inst == 'bass' else (8, .44 if mood == 'hype' else .52); return k * round(T / (k * sec))


def accent(k, n, mood, who): strum(0, n, mood, who); return BARS[mood][_order[who, mood, n][k // 4]][k % 4][0]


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

    def stand(self, p, i, lean=5.0, much=1.0, spine=1.0, pose=None):
        """Puts the body in place for picture i, bent forward by `lean` degrees on average."""
        i %= self.n; T = self.T[i] if spine == 1 else self.calmed(i, spine); leg = sum(np.linalg.norm(p.b(a) - p.b(b)) for a, b in (('L_Thigh', 'L_Calf'), ('L_Calf', 'L_Foot'))); face = rot(Z, -self.yaw)
        mean = self.q['hips'].mean(0); p.root = face @ (mean + (self.q['hips'][i] - mean) * [much, much, 1]) * leg
        if pose is not None:      # a posture on top: (bent forward, neck of the guitar up, turned to the left, knees bent in metres)
            fwd, up, left, knees = pose; lean = lean + fwd * .75; p.root = p.root + np.array([-.0016 * up, .0022 * fwd, -knees])
        for k in range(12):
            R = face @ T[k]
            if k >= 2: R = R @ rot(X, (lean - (self.leans[i] if hasattr(self, 'leans') else self.lean)) * min(1, (k - 1) / 4))          # the correction grows up the spine
            if pose is not None: a = min(1, k / 7); R = rot(Z, left * (.7 + .3 * a)) @ rot(Y, -up * (1 - .75 * a)) @ rot(X, fwd * .25) @ R       # the hips tilt, the shoulders come back over the feet
            p.R[k] = R
        p.settle(); p.foot0 = [face @ T[12], face @ T[13]]
        for s, j in (('L', 0), ('R', 1)):
            r = p.b(s + '_Foot'); p.leg(s, r * [1, 1, 1] + face @ self.q['ankle'][i][j] * leg, hint=unit(face @ self.q['knee'][i][j] + np.array([0, -.03, 0]))); f = IX[s + '_Foot']; p.R[f] = p.R[f + 1] = p.foot0[j]
            p.P[s + '_Toe0'] = p.P[s + '_Foot'] + p.R[f] @ (p.b(s + '_Toe0') - p.b(s + '_Foot'))

    def sway(self, i, much):
        """Only how the chest and the head move about their middle, for someone who sits or has to stay at a keyboard."""
        i %= self.n; return turn_part(self.T[i][6] @ self.chest.T, much), turn_part(self.T[i][11] @ self.head.T, much)


FLIP = np.diag([-1., 1., 1.])
SWAP = 1.5      # seconds in which one movement goes over into the next; the feet follow with a small step each
class Mix(Loop):
    """Several captured movements one after the other as one long loop, so that nobody rocks to and fro in the same way for a whole song.
    parts: (loop, seconds of it, speed, left and right swapped, which way the body faces in degrees, how wide it moves)."""
    def __init__(self, parts, key=''):
        P = []; g = chance('feet', key); ahead = g.choice((-1, 1))
        for name, sec, speed, flip, turn, wide in parts:
            L = Loop(name); T, h, a, k = L.T, L.q['hips'].astype(float), L.q['ankle'].astype(float), L.q['knee'].astype(float); yaw = L.yaw
            if flip: T = FLIP @ T @ FLIP; T = np.concatenate([T[:, :12], T[:, [13, 12]]], 1); h, a, k = h * [-1, 1, 1], a[:, ::-1] * [-1, 1, 1], k[:, ::-1] * [-1, 1, 1]; yaw = -yaw
            face = rot(Z, turn - yaw); ahead = -ahead; own = np.array([[g.uniform(0, .06), ahead * g.uniform(.01, .06), 0], [-g.uniform(0, .06), -ahead * g.uniform(.01, .06), 0]]); m = h.mean(0); h = m + (h - m) * [wide, wide, 1]; P.append(dict(T=face @ T, h=h @ face.T + own.mean(0), a=a @ face.T + own, k=k @ face.T, lean=L.lean, n=len(h), sec=sec, speed=speed, stand=np.median(a @ face.T, 0) + own))
        def at(q, x):          # a picture between two pictures
            x %= q['n']; i = int(x); f = x - i; j = (i + 1) % q['n']; return [q[c][i] * (1 - f) + q[c][j] * f for c in 'hak'] + [np.stack([slerp(A, B, f) for A, B in zip(q['T'][i], q['T'][j])])]
        def apart(q, x, r, y):       # how different two movements look while one goes over into the other
            i = (x + np.arange(0, SWAP * FPS, 6) * q['speed']).astype(int) % q['n']; j = (y + np.arange(0, SWAP * FPS, 6) * r['speed']).astype(int) % r['n']
            return sum(w * np.linalg.norm(q['T'][i, b] - r['T'][j, b]) for b, w in ((0, 1), (6, 1), (11, .5))) + 12 * np.linalg.norm(q['h'][i] - r['h'][j])
        P[0]['from'] = 0.0
        for q, r in zip(P, P[1:]): end = q['from'] + q['sec'] * FPS * q['speed']; r['from'] = float(min(range(0, r['n'], 3), key=lambda y: apart(q, end, r, y)))
        q = P[-1]; q['sec'] = min(np.arange(q['sec'] - 1.5, q['sec'] + 1.5, .1), key=lambda t: apart(q, q['from'] + t * FPS * q['speed'], P[0], 0))
        cut = np.round(np.cumsum([0] + [q['sec'] for q in P]) * FPS).astype(int); n = self.n = int(cut[-1]); self.length = n / FPS; T, h, a, k, lean = [], [], [], [], []; self.steps = []
        for i in range(n):
            j = int(np.searchsorted(cut, i, 'right')) - 1; q = P[j]; o = P[j - 1]; u = (i - cut[j]) / FPS / SWAP; now = at(q, q['from'] + (i - cut[j]) * q['speed']); now[1] = now[1] - q['stand']; st = q['stand'].copy(); le = q['lean']
            if u < 1:
                was = at(o, o['from'] + (i - cut[j] + (cut[j] - cut[j - 1] if j else cut[-1] - cut[-2])) * o['speed']); w = sm(u); first = j % 2; was[1] = was[1] - o['stand']
                go = [sm(np.clip((u - (.05 if s == first else .50)) / .42, 0, 1)) for s in (0, 1)]; gap = np.linalg.norm((q['stand'] - o['stand'])[:, :2], axis=1)
                for s in (0, 1): st[s] = o['stand'][s] * (1 - go[s]) + q['stand'][s] * go[s]; st[s, 2] += min(.055, .5 * gap[s]) * 4 * go[s] * (1 - go[s])
                R = [slerp(A, B, go[b - 12] if b >= 12 else w) for b, (A, B) in enumerate(zip(was[3], now[3]))]; now = [was[c] * (1 - w) + now[c] * w for c in range(3)] + [np.stack(R)]; le = o['lean'] * (1 - w) + le * w
                if i == cut[j]: self.steps.append((i / FPS, gap * 87))
            T.append(now[3]); h.append(now[0]); a.append(now[1] + st); k.append(now[2]); lean.append(le)
        self.T = np.array(T); self.q = dict(hips=np.array(h), ankle=np.array(a), knee=np.array(k)); self.leans = np.array(lean); self.yaw = 0.0
        u, _, v = np.linalg.svd(self.T[:, 6].mean(0)); self.chest = u @ v; u, _, v = np.linalg.svd(self.T[:, 11].mean(0)); self.head = u @ v; f = self.chest @ Z; self.lean = np.degrees(np.arctan2(-f[1], f[2]))


# Who moves how: calm and heavy, or busy, never two of the same. The guitar and the bass player share nothing.
MIX = {
    'jason-guitar-groove': [('mediumbeat-high-4', 8.0, .92, 0, 4, 1), ('downbeat-medium-1', 9.5, 1, 0, -6, .9), ('mediumbeat-high-3', 7.5, .95, 1, 8, 1), ('downbeat-high-4', 7.0, 1, 0, -2, 1.3)],
    'jason-bass-groove': [('downbeat-high-5', 7.5, .9, 1, -5, 1), ('mediumbeat-low-6', 9.0, 1, 0, 6, 1), ('mediumbeat-high-5', 8.0, 1, 1, -3, 1), ('downbeat-medium-2', 6.5, .9, 0, 7, 1.1)],
    'lucia-guitar-groove': [('mediumbeat-high-6', 8.5, .95, 0, -5, 1), ('downbeat-high-1', 6.5, .92, 1, 5, 1), ('mediumbeat-medium-11', 8.5, 1, 0, -2, 1), ('upbeat-low-3', 7.0, .95, 1, 8, 1)],
    'lucia-bass-groove': [('mediumbeat-medium-5', 9.0, 1, 1, 5, .9), ('downbeat-high-6', 7.0, .9, 0, -6, 1.1), ('upbeat-medium-4', 7.0, .95, 1, 2, 1), ('mediumbeat-low-5', 8.0, 1, 0, -4, 1.4)],
    'jason-guitar-hype': [('very_upbeat-medium-2', 8.0, 1, 0, -6, 1), ('very_upbeat-low-3', 7.0, 1, 1, 6, 1), ('upbeat-high-4', 9.0, 1, 0, 0, 1), ('very_upbeat-medium-6', 6.5, .95, 1, 9, 1)],
    'jason-bass-hype': [('upbeat-high-5', 8.5, 1, 1, 5, 1), ('mediumbeat-high-9', 7.0, 1, 0, -6, 1), ('upbeat-medium-2', 9.5, 1, 1, 2, 1), ('very_upbeat-high-5', 6.5, .9, 0, 7, 1)],
    'lucia-guitar-hype': [('upbeat-medium-3', 7.5, 1, 0, 6, 1), ('very_upbeat-high-2', 7.0, .88, 1, -5, 1.1), ('very_upbeat-low-6', 8.5, 1, 0, 2, 1), ('upbeat-high-3', 7.5, 1, 1, 8, 1.1)],
    'lucia-bass-hype': [('very_upbeat-high-4', 7.5, .88, 1, -4, .9), ('mediumbeat-high-1', 6.5, .95, 0, 6, 1), ('upbeat-low-4', 9.0, 1, 1, 0, .8), ('very_upbeat-low-4', 7.0, 1, 0, -7, 1.3)],
    'male-drums-groove': [('very_upbeat-high-2', 8, .85, 0, 0, 1), ('mediumbeat-medium-3', 9, 1, 0, 0, 1), ('upbeat-high-3', 8, .9, 1, 0, 1)],
    'male-drums-hype': [('very_upbeat-high-5', 8, .9, 0, 0, 1), ('mediumbeat-high-9', 8, 1, 1, 0, 1), ('very_upbeat-high-3', 8, .85, 0, 0, 1)],
    'female-drums-groove': [('mediumbeat-high-4', 8, 1, 1, 0, 1), ('downbeat-medium-7', 9, 1, 0, 0, 1), ('mediumbeat-high-1', 8, .9, 0, 0, 1)],
    'female-drums-hype': [('very_upbeat-high-4', 8, .85, 0, 0, 1), ('very_upbeat-medium-2', 9, 1, 1, 0, 1), ('very_upbeat-high-2', 8, .9, 0, 0, 1)],
    'male-keys-groove': [('mediumbeat-medium-2', 9, 1, 0, 0, 1), ('mediumbeat-high-3', 8, .95, 1, 0, 1), ('mediumbeat-low-3', 8, 1, 0, 0, 1.2)],
    'male-keys-hype': [('very_upbeat-high-3', 7, .88, 0, 0, .9), ('upbeat-high-4', 9, 1, 1, 0, 1), ('very_upbeat-medium-2', 8, 1, 0, 0, 1)],
    'female-keys-groove': [('mediumbeat-high-6', 8, .95, 1, 0, 1), ('downbeat-medium-5', 8, 1, 0, 0, 1.5), ('mediumbeat-high-4', 8, .92, 0, 0, 1)],
    'female-keys-hype': [('very_upbeat-high-5', 8, .9, 1, 0, 1), ('upbeat-medium-3', 8, 1, 0, 0, 1), ('very_upbeat-low-3', 8, 1, 1, 0, 1)],
}
_loops = {}
def loop(name):
    if name not in _loops: _loops[name] = Mix(MIX[name], name) if name in MIX else Loop(name)
    return _loops[name]


def chance(*key): return np.random.default_rng(joaat('-'.join(map(str, key))))       # the same every time


# How someone holds themselves while playing: (bent forward, guitar's neck up, turned to the left: degrees; knees bent: metres)
POSTURES = {'groove': [(0, 0, 0, 0), (-5, 6, 6, 0), (7, -1, 3, .012), (1, 3, 13, .004), (2, 1, -10, 0), (-3, -3, -4, .006)],
            'hype': [(0, 1, 0, .01), (-10, 9, 5, .012), (12, -2, 2, .045), (3, 5, 16, .020), (4, 2, -13, .015), (-5, -4, 8, .030)]}


_plan = {}
def plan(who, inst, mood, T):
    """What a player does in a long clip, without a pattern: the chords (when, where on the neck, which shape) and the looks at the hands."""
    key = (who, inst, mood)
    if key not in _plan:
        g = chance(*key); fr = FRETS[mood]; t, last, shape, C = 0.0, -1, -1, []
        while t < T - 1.2:
            k = g.choice([j for j in range(len(fr)) if j != last]); c = g.choice([j for j in range(4) if j != shape]); C.append((t, fr[k], int(c))); last, shape = k, c; t += g.choice([1.1, 1.4, 1.7, 2.2, 2.9, 3.6], p=[.14, .2, .24, .2, .14, .08]) * (.85 if mood == 'hype' else 1.1)
        if T - C[-1][0] < 1.0: C.pop()
        if C[-1][2] == C[0][2]: C[-1] = C[-1][:2] + (next(j for j in range(4) if j not in (C[0][2], C[-2][2])),)
        t, looks = g.uniform(1, 2.5), [(0, 0.0)]
        while t < T - 4: on = g.uniform(1.3, 3.4); looks += [(t, g.uniform(.55, .9)), (t + on, 0.0)]; t += on + g.uniform(2.2, 6.5) * (1.3 if mood == 'hype' else 1)
        big = [(f * (1 if who == 'jason' else .55 if f < 0 else .7), *rest) for f, *rest in POSTURES[mood]]; t, last, bag, P = 0.0, 0, [], [(0.0, np.array(big[0], float))]        # her arms are shorter: she leans less
        while True:
            t += g.uniform(2.2, 5.2) * (.8 if mood == 'hype' else 1)
            if t > T - 2.5: break
            if not bag: bag = [int(j) for j in g.permutation(len(big))]; bag = bag[::-1] if bag[0] == last else bag       # every posture comes before one comes again
            last = bag.pop(0); P.append((t, np.array(big[last]) * g.uniform(.75, 1.15)))
        _plan[key] = C, looks, P
    return _plan[key]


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
    in_ = sm(min(w / .3, 1))          # the neck goes over to it little by little, or it snaps when the look ends
    for n, k in (('Neck0', .3), ('Neck2', .65), ('Head', 1)): p.R[IX[n]] = slerp(p.R[IX[n]], slerp(C, H, k), in_ if n != 'Head' else 1)
    p.settle()


HANG = 5.0      # how far forward the players lean on average; the guitar hangs straight at that
WIN_ELBOW = (.9, .35, -.5)      # with the other fist in the air the body leans so far that the usual way for the left elbow would flip over
CH = [((-.004, .006, -.010, .012), .30), ((.010, -.002, .004, -.008), .16), ((-.010, -.010, .004, .010), .40), ((.004, .012, -.004, .006), .24)]     # which string each finger is on, and how slanted the hand is
FRETS = {'groove': [.20, .27, .17, .24, .30], 'hype': [.30, .22, .34, .26, .18, .24], 'miss': [.21, .21], 'win': [.24, .24], 'lose': [.20, .20], 'ready': [.205, .205]}


def player(sk, who, inst, mood, i):
    """One picture of a standing guitar or bass player."""
    g = dict(GUITARS[inst], strum=STRUM[inst][who]); p = Pose(sk); p.bulk = BULK.get(who, (.165, .120)); p.elbow = ELBOW.get(who, .08); bass = inst == 'bass'; still = mood in ('miss', 'lose', 'ready'); L = loop({'miss': 'miss', 'ready': 'miss', 'lose': 'lose', 'win': who + '-win'}.get(mood, '%s-%s-%s' % (who, inst, mood))); T = L.length; free = mood in ('groove', 'hype')
    t = 0.0 if mood == 'ready' else i / FPS
    chords, looks, holds = plan(who, inst, mood, T) if free else (None, None, None); pose = None
    if free:
        pose = np.array(ramp(t, holds, T, 1.25)[0]); n = strokes(T, inst, mood); u = t * n / T
        k = int(u) % n; hit = {'guitar': max(0, accent(k, n, mood, who) - .7) / .3, 'bass': (1, 0, 0, .5, 0, .6, 0, 0)[k % 8]}[inst] * np.sin(np.pi * (u % 1)) ** 2; pose = pose + np.array([2.4, 0, 0, .009]) * hit * (1.5 if mood == 'hype' else 1)       # the body goes with the hard strokes
    L.stand(p, 0 if mood == 'ready' else i, lean=HANG + {'lose': 5, 'miss': 3}.get(mood, 2.5 if free and who == 'lucia' else 0), much=1 if free else .8, spine=LOOSE if free else SPINE, pose=pose)
    # the eyes: on the hands now and then, else wherever the captured head goes
    w = ramp(t, looks, T, .55)[0] if free else {'miss': .95, 'ready': .95, 'lose': .8, 'win': 0}[mood]
    face_to(p, 24 if mood != 'lose' else 4, {'miss': 27, 'ready': 27, 'lose': 30}.get(mood, 22), float(w))
    at, G = hang(p, sk, who, inst)
    gp = lambda x, y, z: at + G @ np.array([x, y, z]); p.guitar = (at, G); solid = lambda q, r: in_guitar(g, at, G, q, r)

    # left hand: a chord every two seconds or so; on the way it comes off the strings and slides along the neck
    if not free: fr = [(0.0, FRETS[mood][0], 1)]
    else: fr = chords
    m = len(fr); start = np.array([c[0] for c in fr] + [T]); tf = (t + (0.4 if bass else 0)) % T; where, moving = ramp(tf, [(c[0], c[1] - NEARER.get(who, 0)) for c in fr], T, .30)
    if still or mood == 'win': moving = 0
    g['front'] = float(np.interp(where, *FRONT[inst]))
    chord, _ = ramp(tf, [(c[0], np.eye(4)[c[2]]) for c in fr], T, .30)
    if still or mood == 'win': chord = np.eye(4)[1]
    tilt = sum(c * CH[k][1] for k, c in enumerate(chord)); lx, ly, la = GRIP
    now_k = max(int(np.searchsorted(start, tf, 'right')) - 1, 0); now_k = min(now_k, m - 1); since = tf - start[now_k]; step = start[now_k + 1] - start[now_k]; shake = np.sin(2 * np.pi * 5.2 * tf) * sm(np.clip((since - .7) / .3, 0, 1)) * (moving < .01) * (0 if still else .0035)           # vibrato once a chord has rung for a while
    def hand(tilt, off):
        a = np.radians(la); fd = unit(-G[:, 0] * np.cos(a) - G[:, 1] * np.sin(a) + G[:, 2] * tilt); pn = unit(-G[:, 0] * np.sin(a) + G[:, 1] * np.cos(a)); return gp(lx + .4 * off, g['front'] + ly - off, where + shake) - fd * .092, fd, pn
    p.shapes = []
    for k in range(4):
        if chord[k] > 0 or not still:
            wr, fd, pn = hand(CH[k][1], 0); key = (id(sk), inst, k)
            if key not in _chord: p.arm('L', wr, fd, pn, (.55, .25, -1)); at_z = where; fret_fingers(p, key, g, gp, G, CH[k][0])
    wr, fd, pn = hand(tilt, .016 * moving); p.clear_arm('L', wr, fd, pn, WIN_ELBOW if mood == 'win' else (.2, .6, -1) if free and who == 'lucia' else (.55, .25, -1), solid=solid)
    now = sum(c * np.array(_chord[(id(sk), inst, k)], float) for k, c in enumerate(chord) if c > 0)
    for f in range(4):
        lift = 16 * moving
        if not still and mood != 'win':       # a finger comes up and hammers down again, another one each time
            beat = max(step / 4, .42); j = int(since / beat); u = (since % beat) / beat
            if f == [3, 2, 3, 1][(j + now_k) % 4] and j in (1, 2, 3) and (j + 1) * beat <= step + .01: lift += 13 * (sm(u / .5) if u < .5 else 1 - sm(min((u - .5) / .28, 1)))
        p.flex('L', f + 1, now[f][0] - lift, now[f][1] - lift * .8)
    p.thumb_to('L', gp(.004, g['back'] + .022, where + shake + .005), most=75, bend=4)

    # right hand
    if mood == 'win':       # a fist in the air, pumping; the left hand keeps the neck
        n = max(2, round(T / .62)); up = np.cos(2 * np.pi * t * n / T); C6 = p.R[IX['Spine6']]
        p.arm('R', p.P['Spine6'] + C6 @ np.array([-.25 - .02 * up, -.10 - .05 * (1 - up), .46 + .06 * up]), C6 @ unit((.05, -.12 - .10 * (1 - up), 1)), (.35, -1, 0), (-1, -.2, -.1), shrug=14 + 4 * up); p.fingers('R', 1.0); p.thumb_to('R', p.P['R_Hand'] + np.array([.03, -.09, .07]), most=70)
    else:
        shape = [list(h) for h in HOLDS[inst]]
        if bass:             # two fingers walk on the strings, and the hand goes from string to string; now and then a note is left to ring
            n = strokes(T, inst, mood); u = t * n / T; rest = (3, 6) if mood == 'groove' else (6,); a = [0, 0]
            if not still:
                for f in (0, 1):       # each finger opens slowly, then pulls through the string and into the palm
                    v = (u + f) / 2 % 1; k = (int(np.floor((u + f) / 2)) * 2 - f) % n; quiet = .25 if k % 8 in rest or k % 24 in (13, 21, 22) else 1
                    a[f] = quiet * (-sm(v / .62) if v < .62 else -1 + 1.9 * sm((v - .62) / .20) if v < .82 else .9 * (1 - sm((v - .82) / .18)))
                    shape[f] = [shape[f][0] + 15 * a[f], shape[f][1] + 21 * a[f]]
            s, _ = ramp(t, [(start[k] % T, [-.012, .006, -.004, .013, .001][k % 5]) for k in range(m)], T, .18) if not still else (.0, 0)
            pt = gp(float(s), g['strings'] + .001, g['strum'] + .006 * np.sin(2 * np.pi * t / T) * (not still)); turn = rot(G[:, 1], 2.5 * a[0] - 2.5 * a[1])
            wr, fd, pn = picking(p, pt, turn, G, who, HOLDS[inst], False)
        else:                # the forearm swings and turns all the time, the wrist follows it a little later
            n = strokes(T, inst, mood); u = t * n / T; big = {'groove': .034, 'hype': .042}.get(mood, 0); x = late = up = 0.0
            if big: x, up, hard = strum(u, n, mood, who); late = strum(u - .07, n, mood, who)[0]
            pt = gp(.002 + big * x, g['strings'] - .001 - .006 * x * x - .020 * up, g['strum'] + .012 * x * big / .034 + .010 * np.sin(2 * np.pi * t / T) * (not still))
            turn = rot(G[:, 1], (13 * late + 5 * x) * big / .034) @ rot(G @ np.array(PICK[who]), -9 * x); wr, fd, pn = picking(p, pt, turn, G, who, shape, True)
        p.fist = pt; p.hanging = HANGING; p.clear_arm('R', wr, fd, pn, (-1, .1, -.6), solid=solid, want=18)
        for f in range(4): p.flex('R', f + 1, *shape[f])
        p.joints('R')
        if bass: p.thumb_to('R', gp(-.032, g['face'] - .004, g['strum'] + .035), most=45)       # the thumb rests on the pickup
        else: p.thumb_to('R', p.P['R_Tip1'] * .75 + p.P['R_Finger13'] * .25 + pn * .004, most=60)
    return p


# ---- sitting at the kit. The kit's own frame is the player's: its front faces -y. ----
# The right hand keeps time on the big tom at the right, the left plays the snare: neither arm crosses the body.
KIT = dict(snare=(.345, .130, .715), ride=(-.520, .110, 1.000), tom=(-.395, .175, .665))
SEAT = dict(at=(.03, .82), stool=.456)
STICK = .29     # from the fist to the tip
BACK = {'snare': .38, 'tom': -.1, 'ride': -.1}     # which way the stick comes from, for each drum: a little from outside, so the two make a V


def beats(mood, n):
    """The drum part: for each hand (beat, drum, how high the stick comes from)."""
    R, L, kick = [], [], []; bars = n // 4
    for b in range(n):
        q = b % 4; bar = b // 4; last = bar == bars - 1; fill = (bar % 4 == 3 or last) and b % 4 >= (2 if mood == 'hype' or bar % 8 == 3 else 3); crash = q == 0 and bar % 4 == 0; kind = bar // 4 % 3
        if fill and kind == 0: R += [(b, 'tom', .13)] + ([(b + .5, 'tom', .11)] if q < 3 else []); L += [(b + .25, 'snare', .12), (b + .75, 'snare', .14)]        # hand to hand
        elif fill and kind == 1: R += [(b, 'tom', .16)] + ([(b + .5, 'tom', .12)] if q < 3 else []); L += [(b, 'snare', .20), (b + .5, 'snare', .16)]                   # both together
        elif fill: R.append((b, 'tom', .20)); L += [(b + .5, 'snare', .22)]                                                                                         # room to breathe
        else:
            R += [(b, 'ride' if crash else 'tom', .17 if crash else (.15, .12, .17, .13)[(b * 7 + bar) % 4]), (b + .5, 'tom', (.08, .06, .09)[(b + bar) % 3])]
            if q in (1, 3): L.append((b, 'snare', (.30 if mood == 'hype' else .24) + (.03, -.03, 0, .04)[bar % 4]))
            if q == 2 and bar % 3 != 1: L.append((b + .25, 'snare', .06))
            if q == 0 and bar % 3 == 2: L.append((b + .5, 'snare', .05))
        if q in (0, 2): kick.append(b)
        if (q == 2 and bar % 2 == 0) or (q == 3 and bar % 4 == 1): kick.append(b + .5)
    return R, L, kick


ELBOWS = 20
HINT = (.6, .4, -1)     # the elbows hang a little away from the body, and the hand goes on straight from the forearm
INWARD, BUTT = 5, .116      # how far the palms look towards each other, how much stick is behind the pinch
STICK_HOLDS = [(c, t, l, z, a) for c in (26, 29) for t in (4, 8, 12, 16) for l in (.016, .021, .026) for z in (.022, .029, .036) for a in (.035, .045, .055)]      # the stick against the fingers' way, lower in front, towards the thumb, below the knuckle
CLOSED, UNDER = (2, 0, -2, -5), (0, 3, 9, 16)      # how the four fingers fan out, and how far each closes in under the palm
CROSSED = .0012      # what a degree between the hand and the stick costs: the hand should point along it
THICK = np.repeat((.0172, .0162, .0154), 5)      # half the stick and half a finger, joint by joint: nearer than this it goes through the skin
LOOSE_GRIP = ((28, 66), (48, 76), (56, 78), (60, 76))      # a hand closed round something thin without squeezing it
HINGE = lambda sk, s: -unit(hand_rest(sk, s) @ sk['SKEL_%s_Finger01' % s][:, 2])      # the only way a thumb's two outer joints bend
def thumb_turns(h, x, t): out, over, roll, one, two = t; w = np.cross(h, x); T = rot(h, over) @ rot(w, out) @ rot(x, roll); return T, T @ rot(h, one), T @ rot(h, one + two)
def round_stick(sk, s):
    """A hand round a stick as drummers hold it, worked out once. The stick comes out between the thumb and the first finger: that finger hooks over it from outside, the
    pad of the thumb presses from inside, the other three lie round it from below, and its back end runs along the palm to the heel of the hand.
    Touching is not enough: each finger has to be on its own side of the stick, with its inner side to it.
    Gives the wrist and the hand's axes in the stick's frame (-y along it, z up), how far each finger bends, and the thumb."""
    key = (id(sk), s, 'stick')
    if key in _chord: return _chord[key]
    k = 1 if s == 'L' else -1; q = Pose(sk); i = SIDE[s] + 3; q.R[i] = np.eye(3); q.P = {s + '_Hand': np.zeros(3)}; F = []
    for f in range(4): q.flex(s, f + 1, 0, 0)
    q.joints(s); pn = unit(PALM_OUT[s]); fd = q.P[s + '_Finger21'] - q.P[s + '_Finger20']; fd = unit(fd - pn * (fd @ pn)); lat = np.cross(pn, fd); lat *= np.sign(lat @ (q.P[s + '_Finger11'] - q.P[s + '_Finger41'])); knuckle = q.P[s + '_Finger11']
    T = np.array([.1, .3, .5, .7, .9]); way = lambda f: q.P['%s_Finger%d2' % (s, f)] - q.P['%s_Finger%d1' % (s, f)]; fan = [np.degrees(np.arctan2(way(f) @ lat, way(f) @ fd)) for f in (1, 2, 3, 4)]
    turn = np.sign((rot(pn, 10) @ fd) @ lat); close = [round(float(-turn * (v - fan[1] - w)), 1) for v, w in zip(fan, CLOSED)]        # at rest the fingers are spread: a closed hand holds them together
    def tip(v): q.flex(s, 4, 60, 70, 0, v); q.joints(s); return q.P[s + '_Tip4'] @ lat
    way_in = 1 if tip(10) > tip(-10) else -1; under = [way_in * v for v in UNDER]
    for f in range(1, 5):       # every way each finger can bend: points along it, and which way its inner side looks there
        rows = []
        for a in range(12, 82, 5):
            for c in range(36, 101, 5):
                q.flex(s, f, a, c, close[f - 1], under[f - 1]); q.joints(s); J = [q.P['%s_Finger%d%d' % (s, f, j)] for j in (1, 2, 3)] + [q.P['%s_Tip%d' % (s, f)]]
                rows.append((a, c, np.concatenate([v + (w - v) * T[:, None] for v, w in zip(J, J[1:])]), np.repeat([q.R[i + f * 4 + j] @ pn for j in (1, 2, 3)], 5, 0)))
        F.append((np.array([r[:2] for r in rows]), np.array([r[2] for r in rows]), np.array([r[3] for r in rows])))
    h = HINGE(sk, s); b = lambda j: hand_rest(sk, s) @ (q.b('%s_Finger0%d' % (s, j)) - q.b(s + '_Hand')); x = unit(b(1) - b(0)); rows = []
    for t in [(o * k, v, r * k, m, n) for o in (-36, -24, -12, 0, 12, 24) for v in (-10, 5, 20, 32) for r in (-15, 0, 15, 30) for m in (0, 12, 24) for n in (0, 15, 30, 45)]:
        R = thumb_turns(h, x, t); J = [b(0)]; J += [J[0] + R[0] @ (b(1) - b(0))]; J += [J[1] + R[1] @ (b(2) - b(1))]; J += [J[2] + R[2] @ unit(b(2) - b(1)) * .026]
        rows.append((t, np.concatenate([v + (w - v) * T[:, None] for v, w in zip(J, J[1:])]), R[2] @ np.cross(h, x)))
    TH = np.array([r[0] for r in rows], float), np.array([r[1] for r in rows]), np.array([r[2] for r in rows]); best = None
    for cross, tilt, side, low, ahead in STICK_HOLDS:
        d = unit((fd * np.cos(np.radians(cross)) + lat * np.sin(np.radians(cross))) * np.cos(np.radians(tilt)) + pn * np.sin(np.radians(tilt))); hold = knuckle + fd * ahead + lat * side + pn * low
        def off(P): w = P - hold; u = w @ d; n = hold + u[..., None] * d - P; r = np.linalg.norm(n, axis=-1); return u, r, n / r[..., None]
        total = CROSSED * cross; bends = []; note = []; hook = None
        for f, (A, P, N) in enumerate(F):
            u, r, n = off(P); inner = (n * N).sum(-1); near = r[:, 5:].min(1)
            cost = 9 * np.maximum(0, THICK - r).sum(1) + (3, 2, 1.5, 1)[f] * np.maximum(0, near - .0168) + (.0016, .00045, .00045, .0007)[f] * np.abs(A - LOOSE_GRIP[f]).sum(1)
            cost += .012 * np.maximum(0, .1 - inner[:, :5]).mean(1) + (.25 * np.maximum(0, .5 - (n[:, 5:10] @ lat)).max(1) if f == 0 else .02 * np.maximum(0, .2 - inner[:, 5:]).mean(1))
            m = int(cost.argmin()); bends.append(tuple(int(v) for v in A[m]) + (close[f], under[f])); total += cost[m]; note.append((round(near[m] * 1000, 1), round(r[m].min() * 1000, 1)))
            if f == 0: note[0] += ('stick on the thumb side of it %.2f' % (n[m, 5:10] @ lat).min(),); j = 5 + int(r[m, 5:].argmin()); hook = u[m, j], -n[m, j], P[m]
        A, P, N = TH; u, r, n = off(P); near = r[:, 11:].min(1); inner = (n[:, 11:] * N[:, None]).sum(-1).mean(1); clash = np.linalg.norm(P[:, 5:, None] - hook[2][None, None], axis=-1).min((1, 2))
        cost = 9 * np.maximum(0, .0174 - r).sum(1) + 4 * np.maximum(0, near - .018) + .02 * np.maximum(0, .8 - inner) + .012 * np.maximum(0, .6 + (n[:, 11:] @ lat).mean(1)) + .35 * np.abs(u[:, 13] - hook[0] - .008) + 6 * np.maximum(0, .017 - clash) + .00006 * np.abs(A).sum(1)
        m = int(cost.argmin()); total += 1.5 * cost[m]; note.append((round(near[m] * 1000, 1), round(r[m].min() * 1000, 1), 'pad %.2f inside %.2f' % (inner[m], -(n[m, 11:] @ lat).mean()), 'from the first finger %.1f mm, %.1f cm ahead' % (clash[m] * 1000, (u[m, 13] - hook[0]) * 100)))
        if best is None or total < best[0]: best = (total, d, hold, bends, tuple(A[m]), note, (cross, tilt, side, low, ahead))
    _, d, hold, bends, thumb, note, which = best; flat = unit(pn - d * (pn @ d)); E = np.stack([d, flat, np.cross(d, flat)], 1); down = min((rot(Y, a) @ -Z for a in (INWARD, -INWARD)), key=lambda v: v[0] * k); S = np.stack([-Y, down, np.cross(-Y, down)], 1) @ E.T
    _cost[key] = (round(float(best[0]) * 1000, 1), 'spread at rest', [round(float(v)) for v in fan], which, thumb, note); _chord[key] = (-S @ hold, S @ unit(REST[i]), S @ pn, bends, thumb); return _chord[key]        # REST, as `arm` turns the hand by it: with this body's own `fd` the hand came out turned, and the thumb in the stick


def drummer(sk, sex, mood, i):
    p = Pose(sk); still = mood == 'ready'; L = loop('%s-drums-%s' % (sex, 'groove' if still else mood)); n = 4 * round(L.length / (4 * (.46 if mood == 'hype' else .54))); b = 0 if still else i / L.n * n
    foot = sk['SKEL_L_Foot'][2, 3] - .062                                          # the floor, under the ankle bone
    hip = foot + SEAT['stool'] + .115 - sk['SKEL_Pelvis'][2, 3]
    R, Lh, kicks = beats('groove' if still else mood, n); C, H = (np.eye(3), np.eye(3)) if still else L.sway(i, .85); up = L.q['hips'][i % L.n] - L.q['hips'].mean(0)
    K = lambda k: np.array([KIT[k][0] - SEAT['at'][0], KIT[k][1] - SEAT['at'][1], KIT[k][2] + foot]); hands = {}
    for s, hits in (('R', R), ('L', Lh)):
        near = max([h for h in hits if h[0] <= b] or [(hits[-1][0] - n,) + hits[-1][1:]]); nx = min([h for h in hits if h[0] > b] or [(hits[0][0] + n,) + hits[0][1:]])
        gap = nx[0] - near[0]; u = (b - near[0]) / gap; fall = min(.45, .32 / gap); high = nx[2]; rise = sm(min(u / max(1 - fall, .01), 1)) if u < 1 - fall else 1 - ((u - 1 + fall) / fall) ** 2
        w = sm(np.clip(u / (1 - fall * .6), 0, 1)); hands[s] = (K(near[1]) * (1 - w) + K(nx[1]) * w, .02 if still else high * rise, BACK[near[1]] * (1 - w) + BACK[nx[1]] * w)
    p.beat = b; crash = max(0, 1 - min(abs(b - h[0]) for h in R + [(R[0][0] + n, 'ride')] if h[1] == 'ride') / 1.2) if not still else 0
    chest = rot(Z, -9 * sm(crash)) @ C @ rot(X, 11 + 7 * sm(crash)); head = rot(Z, -20 * sm(crash)) @ H @ rot(X, 12)
    p.trunk(np.array([up[0] * .25, .02, hip + up[2] * .15]) if not still else np.array([0, .02, hip]), rot(X, -3) @ turn_part(C, .15), chest, head); p.floor = foot; p.tips = {}
    for s in 'RL':
        k = 1 if s == 'L' else -1; on, up, back = hands[s]; tip = on + Z * (.007 + up)
        flat = unit(np.array([back, 1, 0])); fist = on + flat * STICK * .97 + Z * (.045 + .52 * up); d = unit(tip - fist); tip = fist + d * STICK
        side = unit(np.cross(d, Z)); S = np.stack([-side, -d, np.cross(side, d)], 1); wr, fd, pn, bends, thumb = round_stick(sk, s)      # the stick's own frame: it never moves in the hand
        p.clear_arm(s, fist + S @ wr, S @ fd, S @ pn, np.array(HINT) * [k, 1, 1], want=ELBOWS)
        p.short = max(getattr(p, 'short', 0), np.linalg.norm(p.P[s + '_Hand'] - fist - S @ wr))
        for f in range(4): p.flex(s, f + 1, *bends[f])
        j = SIDE[s] + 4; A = hand_rest(sk, s); p.R[j:j + 3] = [p.R[j - 1] @ t for t in thumb_turns(HINGE(sk, s), unit(A @ (p.b(s + '_Finger01') - p.b(s + '_Finger00'))), thumb)]; p.joints(s); p.tips[s] = (fist, tip)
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
            add('fest-%s-%s-%s' % (who, inst, mood), {'miss': 'miss', 'ready': None, 'lose': 'lose', 'win': who + '-win'}.get(mood, '%s-%s-%s' % (who, inst, mood)), lambda i, w=who, n=inst, m=mood: player(SK[SEX[w]], w, n, m, i))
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
            a = []; some = range(0, n, 3 if n > 400 else 1)      # every third picture will do: it is smoothed anyway
            for i in some: Pose.swing = {k: float(np.broadcast_to(v, n)[i]) for k, v in best.items()}; Pose.swing[s] = (Pose.swing[s],); a.append(fn(i).chosen[s])
            k = 9 if n <= 400 else 24; w = np.exp(-.5 * (np.arange(-k, k + 1) / (k / 2.6)) ** 2); a = np.interp(np.arange(n), list(some) + [n], np.array(a + a[:1], float)); best[s] = np.convolve(np.r_[a[-k:], a, a[:k]], w / w.sum(), 'valid')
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
