"""Writes moves/songs.drums: what the drummer hits in each song, and with which hand. No music is in it.

Reads what was found in the songs' own drums (local/drums/found/<song>.json, on this PC only: the kick, snare and hi-hat hits, and how sure they look).
Kick and snare are the song's own. The hand that keeps time counts steadily, on a hi-hat hit where one was heard. Crashes go where a louder part begins,
toms only into a run on the snare that is really there. Where the kick or the snare is not sure enough, a plain one takes its place, on one and three
or on two and four: better that than a hit nobody hears.
plugin/src/drummer.h makes the movements.

    python make_drums.py [-v]        -v: which songs are not sure, and why
"""
import json, os, struct, sys
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__)); FOUND = os.path.join(HERE, '..', 'local', 'drums', 'found'); OUT = os.path.join(HERE, 'moves', 'songs.drums')
DRUMS = ['snare', 'floor', 'ride', 'hat', 'crash', 'kick', 'side']      # as drummer.h counts them

TRAVEL = .30      # seconds a hand needs to another drum: where there are less, the hit that matters less is left out
weight = lambda h: {'snare': 3, 'floor': 2}.get(h[1], 2.5 if h[2] >= .36 else 1) + h[2]


def part(d, seed):
    """Who hits what when: {'L' and 'R': [(seconds, drum, how high the stick comes from)]}, the kicks, and where the time is kept in each bar."""
    bpm, first = d['bpm'], d['first']; beat = 60 / bpm; bar = 4 * beat; g = np.random.default_rng(seed); loud = np.array(d['loud']); n = len(loud)
    of = lambda k: [(t, v) for t, q, v in d['hits'] if q == k]; snare, hat, kick = of('snare'), of('hat'), of('kick'); ht = np.array([t for t, _ in hat]) if hat else np.array([-9.])
    usual = np.median(loud[loud > -40]) if (loud > -40).any() else -40; level = [np.mean(loud[b // 8 * 8:b // 8 * 8 + 8]) for b in range(n)]; cut = np.percentile(level, 45); out = {'L': [], 'R': []}; where = []
    for b in range(n):
        a = first + b * bar; z = a + bar; way = 'ride' if level[b] > cut else 'hat'; where.append(way); S = [q for q in snare if a - .06 <= q[0] < z - .06]; K = [q for q in kick if a - .06 <= q[0] < z - .06]
        time, hit = ('R', 'L') if way == 'ride' else ('L', 'R'); off = np.mean([any(abs(ht - (a + (i + .5) * beat)) < .05) for i in range(4)]); step = 1. if beat < .40 or off < .5 else .5; plays = loud[b] > usual - 9 and len(S) + len(K) >= 2
        new = b % 8 == 0 and b and (loud[b:b + 4].mean() > loud[max(0, b - 4):b].mean() + .8 or where[b] != where[b - 1]); fill = (b + 1) % 8 == 0 and len([q for q in S if q[0] > z - 2 * beat - .06]) >= 3; busy = []; last = -9
        for j, (t, v) in enumerate(S):        # the hand on the snare; two close together are shared
            high = .10 + .26 * v
            if fill and t > z - 2 * beat - .06:
                s = 'RL'[j % 2] if time == 'L' else 'LR'[j % 2]; out[s].append((t, 'snare' if s == 'L' else 'floor', high * .8)); busy.append(t)      # the left on the snare, the right on the floor tom; the other toms are too far for a seated player
            elif t - last < .15: out[time].append((t, 'snare', high * .7)); busy.append(t); last = -9
            else: out[hit].append((t, 'snare', high)); last = t
        for i in range(int(4 / step) if plays else 0):
            t = a + i * step * beat; j = int(np.argmin(abs(ht - t))); t = float(ht[j]) if abs(ht[j] - t) < .035 else t
            if any(abs(t - q) < .16 for q in busy) or (fill and t > z - 2 * beat - .06): continue
            if i == 0 and new: out[time].append((t, 'ride' if time == 'R' else 'crash', .36)); continue
            out[time].append((t, way, ((.15 if i * step % 2 == 1 else .115) if i * step % 1 == 0 else .045) * (1.15 if way == 'ride' else 1) * (1 + .18 * np.sin(b * 1.7 + i * .4)) * g.uniform(.82, 1.2)))
    for s in out:
        keep = []
        for h in sorted(out[s]):
            if keep and keep[-1][1] == 'crash' and h[0] - keep[-1][0] < .42 and h[1] != 'snare': continue      # the way back from there takes a moment
            if keep and h[0] - keep[-1][0] < .11:
                if weight(h) > weight(keep[-1]): keep[-1] = h
                continue
            while keep and h[1] != keep[-1][1] and h[0] - keep[-1][0] < TRAVEL and weight(h) > weight(keep[-1]): keep.pop()
            if keep and h[1] != keep[-1][1] and h[0] - keep[-1][0] < TRAVEL: continue
            keep.append(h)
        out[s] = keep
    return out, kick, where


def doubts(d):
    """What of the song's drums cannot be shown, and why: {'kick': ..., 'snare': ...}. Measured on made-up songs whose hits are known: the kicks found
    were right in every one, snares were wrong where more than five a bar were found."""
    s = d['sure']; out = {}
    if s['drums'] < .12: return dict(kick='hardly any drums', snare='hardly any drums')
    for k, least, most in (('kick', .5, 8), ('snare', .3, 5)):
        q = s[k]; out[k] = 'too few' if q['bar'] < least else 'too many' if q['bar'] > most else 'not on the beat' if q['on'] < .55 else 'no pattern' if q['again'] < .6 and (s['jump'] < 45 or q['on'] < .8) else ''
    return {k: v for k, v in out.items() if v}


def plain(d, which):
    """The same song with a plain beat in place of the kick or the snare that was found, or of both. It rests where the song's own drums do."""
    beat = 60 / d['bpm']; loud = np.array(d['loud']); top = np.percentile(loud, 90) if len(loud) else 0; none = d['sure']['drums'] < .12; H = [h for h in d['hits'] if h[1] not in which and not none]
    for b, v in enumerate(loud):
        if v < top - 18 and not none: continue
        a = d['first'] + 4 * b * beat; much = .25 if none else .35 + .4 * min(max((v - top + 9) / 9, 0), 1)
        if 'kick' in which: H += [[a + k * beat, 'kick', much] for k in ((0, 2) if b % 2 else (0, 2, 2.5))]
        if 'snare' in which: H += [[a + k * beat, 'snare', much] for k in (1, 3)]
        if len(which) == 2 and beat > .46: H += [[a + (k + .5) * beat, 'hat', .4] for k in range(4)]
    return dict(d, hits=sorted(H))


def entries(d, seed):
    hands, kick, where = part(d, seed); bar = 240 / d['bpm']; E = [(t, k, s == 'R', h / .5) for s in hands for t, k, h in hands[s]] + [(t, 'kick', 0, v) for t, v in kick]
    E += [(max(0, d['first'] + b * bar), 'side', w == 'ride', 1) for b, w in enumerate(where) if b == 0 or w != where[b - 1]]
    return [round(max(t, 0) * 1000) | DRUMS.index(k) << 20 | int(r) << 23 | round(min(max(v, 0), 1) * 255) << 24 for t, k, r, v in sorted(E)]


def main():
    songs = {}; why = {}
    for f in sorted(os.listdir(FOUND)):
        if not f.endswith('.json'): continue
        d = json.load(open(os.path.join(FOUND, f))); k = f[:-5]
        if 'sure' not in d: continue
        w = doubts(d); why.update({k: w} if w else {}); songs[k] = entries(plain(d, w) if w else d, sum(map(ord, k)))
    b = b'OMDR' + struct.pack('<II', 1, len(songs))
    for k, e in songs.items(): b += struct.pack('<I', len(k)) + k.encode() + struct.pack('<I%dI' % len(e), len(e), *e)
    open(OUT, 'wb').write(b); print('%d songs, %d of them all their own, %d with a plain kick or snare, %d with a plain beat; %.0f KB' % (len(songs), len(songs) - len(why), sum(len(w) == 1 for w in why.values()), sum(len(w) == 2 for w in why.values()), len(b) / 1024))
    if '-v' in sys.argv: [print(k, w) for k, w in why.items()]


if __name__ == '__main__': main()
