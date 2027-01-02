"""Makes the pieces the band's movements are put together from (see README.md, "The band").

Each piece is four bars long and counted in beats, not in seconds. When a song starts, festival.asi (plugin/src/moves.h) lays pieces
one after the other at the song's tempo, puts the guitar's strokes on the song's notes, and writes one clip as long as the song.
make_clips.py makes the clips that do not belong to a song, and has the bodies, arms and instruments used here.

    python make_moves.py [names]        writes moves/<name>.moves
"""
import os, struct, sys
import numpy as np
import make_clips as M

HERE = os.path.dirname(os.path.abspath(__file__)); OUT = os.path.join(HERE, 'moves')
sm, rot, unit, slerp, X, Y, Z, IX, SIDE = M.sm, M.rot, M.unit, M.slerp, M.X, M.Y, M.Z, M.IX, M.SIDE
S = 12                      # samples a beat
BEATS, TAIL = 16, 2         # a piece, and how far it goes on under the beginning of the next one
CALM, GROOVE, HYPE = 0, 1, 2

# Captured movements by the tempo their people moved to. A song takes those near its own tempo, so nobody is sped up by much.
LOOPS = [['mediumbeat-high-4', 'mediumbeat-high-5', 'mediumbeat-high-3', 'mediumbeat-low-3', 'mediumbeat-medium-5'],
         ['downbeat-high-1', 'downbeat-high-5', 'downbeat-high-6', 'downbeat-medium-1', 'downbeat-medium-2', 'downbeat-medium-7'],
         ['mediumbeat-medium-3', 'upbeat-medium-3', 'mediumbeat-medium-1', 'mediumbeat-low-1', 'mediumbeat-low-5'],
         ['mediumbeat-high-1', 'mediumbeat-medium-10', 'mediumbeat-high-9', 'upbeat-high-3', 'mediumbeat-high-6', 'upbeat-medium-4', 'mediumbeat-medium-11', 'upbeat-high-4'],
         ['very_upbeat-high-5', 'very_upbeat-high-4', 'very_upbeat-high-3', 'very_upbeat-medium-2', 'very_upbeat-medium-6', 'very_upbeat-low-3', 'very_upbeat-medium-5', 'very_upbeat-high-2']]
# Two ways to stand, and a step from one to the other now and then: (left foot, right foot) from the rest pose, in legs, and which way the body faces
STAND = {'A': (((.036, -.100), (-.036, -.050)), 5.), 'B': (((.050, -.045), (-.036, -.110)), -6.)}
SMALL = {'jason': 1.0, 'lucia': .8}
# What each tempo has for those who stand: (where the feet begin and end, energy)
ORDER = [('AA', GROOVE), ('AB', GROOVE), ('BB', HYPE), ('BA', HYPE), ('BB', GROOVE), ('AA', CALM), ('AA', HYPE)]

# How they hold themselves, for a bar or two: (bent forward, neck of the guitar up, turned to the left: degrees; knees bent: metres)
POSE = {'in': (1, 0, 0, .006), 'dig': (9, -3, 3, .030), 'back': (-9, 9, 4, .016), 'left': (1, 4, 16, .010), 'right': (3, 1, -13, .010), 'low': (6, 2, 8, .050), 'up': (-4, 14, 8, .006), 'easy': (-2, 2, -4, .004)}
MOODS = {CALM: ['in', 'easy', 'left', 'right'], GROOVE: ['in', 'dig', 'left', 'back', 'right', 'up'], HYPE: ['dig', 'low', 'back', 'up', 'left', 'low']}
FORCE = {CALM: .3, GROOVE: .65, HYPE: 1.}

AIM = {'jason': (.75, -.22, .30), 'lucia': (.75, -.24, .30)}        # which way the picking hand points, in the guitar's frame: down across the strings and towards the neck
AT = {'jason': -.135, 'lucia': -.140}                                # where along the strings it strikes
HOLD = ((56, 76), (50, 58), (43, 52), (37, 46))                     # first finger round the pick, the others looser and looser
REACH, FLICK, TURN = .050, 14., 17.   # the pick's way to each side (m), and how much of it the wrist does: bending across the strings, rolling (degrees)
ELBOW = {'jason': -56., 'lucia': -60.}     # the elbow out to the side, or the forearm comes from straight above
LOOSER = .80
# The picking arm is worked out for these places of the pick: across the strings, off them, and on its way down or up. The plugin goes between them.
PICK_X, PICK_UP, PICK_WAY = (-1.3, -.65, 0., .65, 1.3), (0., 1.), (-1., 1.)
LATE, LEAD = .5, .2         # how far the hand's bending comes behind the pick, and its rolling before it, at full speed


_beat = {}
def own_beat(name):
    """(beats a minute somebody was moving to, the picture in which the hips are lowest, pictures a beat)"""
    if name not in _beat:
        h = np.asarray(M.Loop(name).q['hips'], float)[:, 2]; n = len(h); h = h - h.mean(); part = lambda k: np.exp(-2j * np.pi * k * np.arange(n) / n) @ h
        best = max((k for k in range(6, 30) if 75 < k / n * 1800 < 165), key=lambda k: abs(part(k))); per = n / best; low = (-(np.pi + np.angle(part(best))) / (2 * np.pi) * per) % per
        at = lambda v: h[(v + per * np.arange(best)).round().astype(int) % n].mean()
        if at(low) > at(low + per / 2): low = (low + per / 2) % per
        _beat[name] = 1800 / per, low, per
    return _beat[name]


class Beaten(M.Loop):
    """Captured movements one after the other, counted in beats, the hips lowest just after each beat.
    parts: (loop, beats, mirrored, how wide, 'A' or 'B')."""
    def __init__(self, parts):
        P = []; swap = 2 * S; w = (0, 6, 11)
        for name, beats, flip, wide, way in parts:
            L = M.Loop(name); T, h, a, k = L.T, L.q['hips'].astype(float), L.q['ankle'].astype(float), L.q['knee'].astype(float); yaw = L.yaw; feet, turn = STAND[way] if way else (((0, 0), (0, 0)), 0.)
            if flip: T = M.FLIP @ T @ M.FLIP; T = np.concatenate([T[:, :12], T[:, [13, 12]]], 1); h, a, k = h * [-1, 1, 1], a[:, ::-1] * [-1, 1, 1], k[:, ::-1] * [-1, 1, 1]; yaw = -yaw
            face = rot(Z, turn - yaw); m = h.mean(0); h = m * [0, 0, 1] + (h - m) * [wide, wide, 1]; a = a @ face.T; bpm, low, per = own_beat(name); feet = np.array([[*f, 0.] for f in feet]); z = np.median(a, 0) * [0, 0, 1]
            P.append(dict(T=face @ T, h=h @ face.T + feet.mean(0), a=a - np.median(a, 0) + z, k=k @ face.T, lean=L.lean, n=len(h), low=low, per=per, beats=beats, stand=feet, bpm=bpm))
        def at(q, beat):
            x = (q['low'] + q['per'] * (q['from'] + beat)) % q['n']; i = int(x) % q['n']; f = x - int(x); j = (i + 1) % q['n']; return [q[c][i] * (1 - f) + q[c][j] * f for c in 'hak'] + [np.stack([slerp(A, B, f) for A, B in zip(q['T'][i], q['T'][j])])]
        P[0]['from'] = 0
        for q, r in zip(P, P[1:]):
            def apart(k):
                i = ((q['low'] + q['per'] * (q['from'] + q['beats'] + np.arange(0, 2, .25))) % q['n']).astype(int); j = ((r['low'] + r['per'] * (k + np.arange(0, 2, .25))) % r['n']).astype(int); return sum(np.linalg.norm(q['T'][i, b] - r['T'][j, b]) for b in w) + 12 * np.linalg.norm(q['h'][i] - r['h'][j])
            r['from'] = min(range(int(round(r['n'] / r['per']))), key=apart)
        rows, start = [], 0
        for j, q in enumerate(P):
            o = P[j - 1] if j else None; ahead = (1, 0) if q['stand'][0][1] < (o or q)['stand'][0][1] else (0, 1)
            for i in range(q['beats'] * S):
                now = at(q, i / S); st = q['stand'].copy(); le = q['lean']
                if o and i < swap:
                    was = at(o, o['beats'] + i / S); u = i / swap; go = [sm(np.clip((u - (.0 if s == ahead[0] else .48)) / .46, 0, 1)) for s in (0, 1)]; gap = np.linalg.norm((q['stand'] - o['stand'])[:, :2], axis=1); v = sm(u)
                    for s in (0, 1): st[s] = o['stand'][s] * (1 - go[s]) + q['stand'][s] * go[s]; st[s, 2] += min(.055, .7 * gap[s]) * 4 * go[s] * (1 - go[s])
                    now = [was[c] * (1 - v) + now[c] * v for c in range(3)] + [np.stack([slerp(A, B, go[b - 12] if b >= 12 else v) for b, (A, B) in enumerate(zip(was[3], now[3]))])]; le = o['lean'] * (1 - v) + le * v
                rows.append((now[3], now[0], now[1] + st, now[2], le))
        self.T = np.array([r[0] for r in rows]); self.q = dict(hips=np.array([r[1] for r in rows]), ankle=np.array([r[2] for r in rows]), knee=np.array([r[3] for r in rows])); self.leans = np.array([r[4] for r in rows]); self.n = len(rows); self.yaw = 0.
        u, _, v = np.linalg.svd(self.T[:, 6].mean(0)); self.chest = u @ v; u, _, v = np.linalg.svd(self.T[:, 11].mean(0)); self.head = u @ v; f = self.chest @ Z; self.lean = np.degrees(np.arctan2(-f[1], f[2])); self.bpm = P[-1]['bpm']; self.length = self.n


PRE = 4         # beats worked out before a piece begins, so that it does not begin in the middle of a change


def nod_of(b): u = (b + .10) % 1; return (1 - np.cos(2 * np.pi * u ** .72)) / 2        # down quickly on the beat, up slowly


class Standing:
    """Everything about one piece of a guitar or bass player that is settled before the first picture."""
    def __init__(self, who, inst, group, n):
        g = M.chance(who, inst, group, n, 'moves'); way, self.energy = ORDER[n]; self.who, self.inst, self.way = who, inst, way; pool = LOOPS[group]; k = (n + (3 if inst == 'bass' else 0) + (1 if who == 'lucia' else 0)); a, b = pool[k % len(pool)], pool[(k + 2) % len(pool)]
        wide = {CALM: .85, GROOVE: 1.05, HYPE: 1.2}[self.energy]; f = int(g.integers(2)); step = 4 * int(g.choice((1, 2, 3)))         # the step: on a bar line inside the piece
        parts = [(a, PRE + step, f, wide, way[0]), (b, BEATS + TAIL - step, 1 - f, wide, way[1])] if way[0] != way[1] else [(a, PRE + 8, f, wide, way[0]), (b, BEATS + TAIL - 8, 1 - f, wide, way[0])] if n % 2 else [(a, PRE + BEATS + TAIL, f, wide, way[0])]
        self.L = Beaten(parts); self.bpm = np.exp(np.mean([np.log(own_beat(p[0])[0]) for p in parts])); self.sec = 60 / self.bpm; names = MOODS[self.energy]; bag = [names[i] for i in g.permutation(len(names))]; t, self.poses = -PRE, []
        small = np.array([SMALL[who], 1, 1, 1])
        while t < BEATS: self.poses.append((t + PRE, np.array(POSE[bag[len(self.poses) % len(bag)]], float) * small * g.uniform(.8, 1.1))); t = max(t, 0) + int(g.choice((4, 8, 8) if self.energy != HYPE else (4, 4, 8)))
        fr = [.20, .27, .17, .24, .30]; self.chords = []; t, last, shape = -PRE, -1, -1
        while t < BEATS:
            c = int(g.choice([j for j in range(5) if j != last])); d = int(g.choice([j for j in range(4) if j != shape])); self.chords.append((t + PRE, fr[c], d)); last, shape = c, d; t = max(t, 0) + int(g.choice((2, 4, 4, 4, 2, 8)) if inst == 'guitar' else g.choice((4, 4, 2)))
        side = 'LR'[int(g.integers(2))]; self.tap = [(side, 1., 7.)] if n in (0, 5) else [(side, 9., 15.)] if n in (4, 6) else []
        self.walk = {CALM: (1, 0, 0, 0, 1, 0, 0, 0), GROOVE: (1, 0, 0, 1, 1, 0, 1, 0) if n % 2 else (1, 0, 1, 0, 1, 0, 1, 1), HYPE: (1,) * 8}[self.energy]       # the bass: which eighths of a bar are plucked


def strum_arm(p, show, x, up, way, where):
    """The picking arm for one place of the pick. The wrist throws it across the strings, the forearm only goes along."""
    at, G = p.guitar; g = p.g; who = show.who; late, lead = x - LATE * way, x + LEAD * way; pt = at + G @ np.array([.002 + REACH * x, g['strings'] - .001 - .006 * x * x - .022 * up, AT[who] - .010 * x + where])
    aim = unit(G @ np.array(AIM[who])); turn = rot(G[:, 1], FLICK * late) @ rot(aim, -TURN * lead); fd = turn @ aim; pn = G[:, 1] - fd * (G[:, 1] @ fd); pn = rot(fd, M.ROLL) @ (turn @ unit(pn)); pn = unit(pn - fd * (pn @ fd))
    key = ('tip', id(p.sk)); H = M.frame(fd, pn) @ M.frame(M.REST[SIDE['R'] + 3], M.PALM_OUT['R']).T
    if key not in M._chord:       # where the pick is in the hand: the same in every picture
        keep = M.PICK[who]; M.PICK[who] = AIM[who]; wr, _, _ = M.picking(p, pt, turn, G, who, HOLD, True); M.PICK[who] = keep; M._chord[key] = H.T @ (pt - wr)
    wr = pt - H @ M._chord[key]; hint = unit((-1, .45, -.35)); p.arm('R', wr, fd, pn, hint); p.arm('R', wr, fd, pn, rot(unit(p.P['R_Hand'] - p.P['R_UpperArm']), ELBOW[who]) @ hint); p.fist = pt
    return pn


def standing(show, i):
    """One sample of a guitar or bass player. The picking arm is left at rest; `strum_arm` moves it."""
    who, inst = show.who, show.inst; b = i / S; beat = b - PRE; t = b * show.sec; T = (PRE + BEATS + TAIL); far = T + 99; sk = M.SK[M.SEX[who]]; g = dict(M.GUITARS[inst]); p = M.Pose(sk); p.g = g; p.bulk = M.BULK.get(who, (.165, .120)); p.inst = inst; e = FORCE[show.energy]
    hold = lambda marks, move: M.ramp(b, marks, far, move); pose = hold(show.poses, 2.)[0]; nod = nod_of(beat); one = np.exp(-(((beat + 2) % 4 - 2 - .15) / .30) ** 2)        # the body goes into the first beat of a bar
    L = show.L; lean = M.HANG + (2.5 if who == 'lucia' else 0); L.stand(p, min(i, L.n - 1), lean=lean, much=1, spine=LOOSER, pose=pose + np.array([1.6, 0, 0, .006]) * nod * e + np.array([2.2, -1.2, 0, .009]) * one * e)
    for s, a, z in show.tap:         # a heel that keeps time
        k = sm(np.clip((beat - a) / 1, 0, 1)) * sm(np.clip((z - beat) / 1, 0, 1))
        if k > 0:
            h = k * (1 - np.exp(-((((beat + .5) % 1) - .5) / .22) ** 2)); f = IX[s + '_Foot']; F0 = p.R[f].copy(); an = p.P[s + '_Foot'] + np.array([0, -.010, .036]) * h; kn = p.P[s + '_Calf'] - (p.P[s + '_Thigh'] + p.P[s + '_Foot']) / 2
            p.leg(s, an, hint=unit(kn + np.array([0, -.02, 0]))); p.R[f] = F0 @ rot(X, 15 * h); p.R[f + 1] = F0; p.P[s + '_Toe0'] = an + p.R[f] @ (p.b(s + '_Toe0') - p.b(s + '_Foot'))
    at, G = M.hang(p, sk, who, inst); gp = lambda x, y, z: at + G @ np.array([x, y, z]); p.guitar = (at, G); solid = lambda q, r: M.in_guitar(g, at, G, q, r)

    # left hand: chords; on the way it comes off the strings and slides along the neck
    C = show.chords; start = np.array([c[0] for c in C] + [T]); move = .45 if show.sec > .5 else .6; where, moving = hold([(c[0], c[1] - M.NEARER.get(who, 0)) for c in C], move); g['front'] = float(np.interp(where, *M.FRONT[inst])); chord, _ = hold([(c[0], np.eye(4)[c[2]]) for c in C], move)
    tilt = sum(c * M.CH[k][1] for k, c in enumerate(chord)); lx, ly, la = M.GRIP; n = min(max(int(np.searchsorted(start, b, 'right')) - 1, 0), len(C) - 1); since = (b - start[n]) * show.sec; step = (start[n + 1] - start[n]) * show.sec; shake = np.sin(2 * np.pi * 4.6 * t) * sm(np.clip((since - .7) / .3, 0, 1)) * (moving < .01) * .003
    def hand(tilt, off): a = np.radians(la); fd = unit(-G[:, 0] * np.cos(a) - G[:, 1] * np.sin(a) + G[:, 2] * tilt); pn = unit(-G[:, 0] * np.sin(a) + G[:, 1] * np.cos(a)); return gp(lx + .4 * off, g['front'] + ly - off, where + shake) - fd * .092, fd, pn
    for k in range(4):
        key = (id(sk), inst, k)
        if key not in M._chord: wr, fd, pn = hand(M.CH[k][1], 0); p.arm('L', wr, fd, pn, (.55, .25, -1)); M.fret_fingers(p, key, g, gp, G, M.CH[k][0])
    wr, fd, pn = hand(tilt, .016 * moving); p.clear_arm('L', wr, fd, pn, (.2, .6, -1) if who == 'lucia' else (.5, .9, -.3) if inst == 'bass' else (.55, .25, -1), solid=solid); now = sum(c * np.array(M._chord[(id(sk), inst, k)], float) for k, c in enumerate(chord) if c > 0)
    for f in range(4):
        lift = 16 * moving; d = max(step / 4, .42); j = int(since / d); u = (since % d) / d
        if f == [3, 2, 3, 1][(j + n) % 4] and j in (1, 2, 3) and (j + 1) * d <= step + .01: lift += 13 * (sm(u / .5) if u < .5 else 1 - sm(min((u - .5) / .28, 1)))
        p.flex('L', f + 1, now[f][0] - lift, now[f][1] - lift * .8)
    p.thumb_to('L', gp(.004, g['back'] + .022, where + shake + .005), most=75, bend=4)

    if inst == 'guitar':
        show.along = .012 * np.sin(2 * np.pi * beat / 16); pn = strum_arm(p, show, 0., 0., 0., show.along)
        for f in range(4): p.flex('R', f + 1, *HOLD[f])
        p.joints('R'); p.thumb_to('R', p.P['R_Tip1'] * .75 + p.P['R_Finger13'] * .25 + pn * .004, most=60); p.joints('R'); return p
    # the bass: two fingers take turns, each lands in the palm on its note; the hand goes from string to string with the chords
    shape = [list(h) for h in M.HOLDS[inst]]; e8 = beat * 2; notes = [k for k in range(-2 * PRE - 8, 2 * (BEATS + TAIL) + 9) if show.walk[k % 8]]; a = [0., 0.]
    for m, k in enumerate(notes):
        d = (e8 - k) * show.sec / 2; prev = show.sec / 2 * (k - notes[m - 1]) if m else 1; fall = min(.10, .4 * prev + .03)
        if -2 * fall - .15 < d < .4: f = m % 2; v = -sm(np.clip((d + 2 * fall + .15) / (fall + .15), 0, 1)) if d < -fall else -1 + 1.9 * sm(np.clip((d + fall) / (fall + .03), 0, 1)) if d < .03 else .9 * (1 - sm(np.clip((d - .03) / .25, 0, 1))); a[f] = v if abs(v) > abs(a[f]) else a[f]
    for f in (0, 1): shape[f] = [shape[f][0] + 15 * a[f], shape[f][1] + 21 * a[f]]
    s, _ = hold([(c[0], [-.012, .006, -.004, .013, .001][k % 5]) for k, c in enumerate(C)], .4); stay = M.STRUM[inst][who]; pt = gp(float(s), g['strings'] + .001, stay + .006 * np.sin(2 * np.pi * beat / 16)); turn = rot(G[:, 1], 2.5 * a[0] - 2.5 * a[1])
    wr, fd, pn = M.picking(p, pt, turn, G, who, M.HOLDS[inst], False); p.fist = pt; p.hanging = M.HANGING; p.clear_arm('R', wr, fd, pn, (-1, .1, -.6), solid=solid, want=18)
    for f in range(4): p.flex('R', f + 1, *shape[f])
    p.joints('R'); p.thumb_to('R', gp(-.032, g['face'] - .004, stay + .035), most=45); return p


def elbows(a):
    """What each way for the elbows costs in one piece."""
    who, inst = a[0].split('-'); show = Standing(who, inst, *a[1:3]); M.Pose.swing = {}; tries = [standing(show, i) for i in range(PRE * S, show.L.n, show.L.n // 9)]
    return {s: {k: sum(p.costs[s][k] for p in tries) + 3 * max(p.costs[s][k] for p in tries) for k in tries[0].costs[s]} for s in 'LR' if s in tries[0].costs}
def settle(C):
    """One angle for all pieces of a player: two that differ much cannot be blended."""
    return {s: float(min(C[0][s], key=lambda k: sum(c[s][k] for c in C) + 3 * max(c[s][k] for c in C))) for s in C[0]}


# ---- those at the back ----
SEATED = [(CALM, 0), (GROOVE, 0), (GROOVE, 1), (HYPE, 2)]       # energy, and which fill
class Seated:
    def __init__(self, sex, what, group, n):
        g = M.chance(sex, what, group, n, 'moves'); pool = LOOPS[group]; k = n + (2 if what == 'keys' else 0) + (1 if sex == 'female' else 0); self.sex, self.what, self.way, self.group = sex, what, '--', group; self.energy, self.fill = SEATED[n] if what != 'clap' else (GROOVE, 0)
        f = int(g.integers(2)); self.L = Beaten([(pool[k % len(pool)], PRE + 8, f, 1, ''), (pool[(k + 2) % len(pool)], BEATS + TAIL - 8, 1 - f, 1, '')]); self.bpm = np.exp(np.mean([np.log(own_beat(pool[(k + j) % len(pool)])[0]) for j in (0, 2)])); self.sec = 60 / self.bpm


def drum_part(show):
    """The drum part of one piece: for each hand (beat, drum, how high the stick comes from), and the kick. On a fast song the right hand keeps quarters."""
    R, L, kick = [], [], []; quick = show.sec < .46; e = show.energy; h = {CALM: .7, GROOVE: 1.25, HYPE: 1.55}[e]
    for b in range(BEATS):
        q, bar = b % 4, b // 4; fill = e != CALM and bar == 3 and q >= (2 if e == HYPE or show.fill == 1 else 3); crash = b == 0 and e != CALM
        if fill and show.fill == 0: R += [(b, 'tom', .16), (b + .5, 'tom', .14)]; L += [(b + .25, 'snare', .15), (b + .75, 'snare', .17)]
        elif fill and show.fill == 1: R += [(b, 'tom', .16), (b + .5, 'tom', .12)]; L += [(b, 'snare', .20), (b + .5, 'snare', .16)]
        elif fill: R.append((b, 'tom', .22)); L += [(b + .5, 'snare', .24)]
        else:
            R.append((b, 'ride' if crash else 'tom', .26 if crash else h * (.15, .12, .17, .13)[(b * 7 + bar) % 4]))
            if not quick and e != CALM: R.append((b + .5, 'tom', h * (.08, .06, .09)[(b + bar) % 3]))
            if q in (1, 3): L.append((b, 'snare', h * (.24 + (.03, -.03, 0, .04)[bar])))
            if q == 2 and bar % 3 != 1 and e != CALM and not quick: L.append((b + .25, 'snare', .06))
        if q in (0, 2): kick.append(b)
        if q == 2 and bar % 2 == 0 and e != CALM: kick.append(b + .5)
    return R, L, kick


def seated(show, i):
    b = i / S - PRE; sk = M.SK[show.sex]; mood = {CALM: 'groove', GROOVE: 'groove', HYPE: 'hype'}[show.energy]
    if show.what == 'drums': return M.drummer(sk, show.sex, mood, i, on=(show.L, b % BEATS, BEATS, drum_part(show)))
    if show.what == 'keys': return M.keys(sk, show.sex, mood, i, on=(show.L, (b % BEATS) * show.sec, BEATS * show.sec, BEATS))
    return M.clapper(sk, show.sex, i, on=(show.L, b))


# ---- the files ----
def quats(F):
    Q = np.array([[M.m2q(R) for R in p] for p in F]); return continuous(Q)
def continuous(Q):
    for i in range(1, len(Q)): Q[i] *= np.where((Q[i] * Q[i - 1]).sum(-1, keepdims=True) < 0, -1, 1)
    return Q
pack = lambda q: np.round(np.clip(q, -1, 1) * 32767).astype('<i2')
PARENT = [p if p >= 0 else -1 for p in M.PAR]


NAMES = ['%s-%s' % (w, i) for w in ('jason', 'lucia') for i in ('guitar', 'bass')] + ['%s-%s' % (s, i) for s in ('male', 'female') for i in ('drums', 'keys', 'clap')]
def pieces(name): return [(name, g, n) for g in range(5) for n in range(len(ORDER) if name.split('-')[1] in M.GUITARS else 1 + (g % 2) if name.endswith('clap') else len(SEATED))]


def piece(a):
    """One piece as bytes: what it is, which bones never move against their parent, then sample by sample."""
    name, group, n, swing = a; who, inst = name.split('-'); M.Pose.swing = {}; first = PRE * S; count = (BEATS + TAIL) * S; R, root, arms, note = [], [], [], [0., 0., 0.]; guitar = inst == 'guitar'
    if inst in M.GUITARS:
        show = Standing(who, inst, group, n); M.Pose.swing = dict(swing); make = lambda i: standing(show, i)
    else: show = Seated(who, inst, group, n); make = lambda i: seated(show, i)
    for i in range(first, first + count):
        p = make(i); R.append([r.copy() for r in p.R]); root.append(p.root.copy()); k = SIDE['R']; note[0] = max(note[0], getattr(p, 'over', 0)); note[1] = max(note[1], getattr(p, 'bent', 0)); note[2] = max(note[2], getattr(p, 'deep', 0))
        if guitar:
            p.over = 0; grid = []
            for x in PICK_X:
                for up in PICK_UP:
                    for way in PICK_WAY: strum_arm(p, show, x, up, way, show.along); grid.append([p.R[k + 1].copy(), p.R[k + 2].copy(), p.R[k + 3].copy()])
            arms.append(grid); note[0] = max(note[0], p.over)
    R = np.array(R); rel = np.array([R[:, b] if PARENT[b] < 0 else np.einsum('nji,njk->nik', R[:, PARENT[b]], R[:, b]) for b in range(66)]).transpose(1, 0, 2, 3)
    Q = quats(rel); still = [bool(np.abs(Q[:, b] - Q[:1, b]).max() < 2e-4) or (guitar and SIDE['R'] + 1 <= b <= SIDE['R'] + 3) for b in range(66)]; moving = [b for b in range(66) if not still[b]]
    out = struct.pack('<fBBBBI', show.bpm, show.energy, 'AB-'.index(show.way[0]), 'AB-'.index(show.way[1]), len(moving), count) + bytes(still) + b'\0\0' + pack(Q[0]).tobytes()
    out += np.round(np.array(root) * 10000).astype('<i2').tobytes() + pack(Q[:, moving]).tobytes()
    if guitar:
        A = np.array(arms).reshape(count, -1, 3, 3); A = continuous(np.array([[M.m2q(r) for r in row] for row in A])); near = A.reshape(count, -1, 3, 4)
        for c in range(1, near.shape[1]): near[:, c] *= np.where((near[:, c] * near[:, 0]).sum(-1, keepdims=True) < 0, -1, 1)
        out += pack(near).tobytes()
    return name, out, '%-14s %d/%d %5.1f bpm, energy %d, %s: arm short %.1f cm, wrist bent %d, in something %.1f cm, %d bones move, %d KB' % (name, group, n, show.bpm, show.energy, show.way, note[0] * 100, note[1], note[2] * 100, len(moving), len(out) // 1024)


if __name__ == '__main__':
    from concurrent.futures import ProcessPoolExecutor
    names = sys.argv[1:] or NAMES; os.makedirs(OUT, exist_ok=True); done = {n: [] for n in names}
    with ProcessPoolExecutor(9) as pool:
        swing = {n: settle(list(pool.map(elbows, pieces(n)))) if n.split('-')[1] in M.GUITARS else {} for n in names}; print('elbows', swing, flush=True)
        for name, data, line in pool.map(piece, [p + (swing[n],) for n in names for p in pieces(n)]): done[name].append(data); print(line, flush=True)
    for name, P in done.items():
        head = M.header(0); open(os.path.join(OUT, name + '.moves'), 'wb').write(b'OMMV' + struct.pack('<IIIIII', 1, S, BEATS, TAIL, len(P), len(PICK_X) * 4 if name.endswith('guitar') else 0) + struct.pack('<I', len(head)) + head + np.array(PARENT, '<i4').tobytes() + b''.join(P))
        print(name, os.path.getsize(os.path.join(OUT, name + '.moves')) // 1024, 'KB')
