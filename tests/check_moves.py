"""Makes the band's movements for a few songs with build/moves_test.exe and measures them: strokes on the notes, no jumps, feet that stay, hands on the instruments.

    python tests/check_moves.py [song ...]        songs: folder names in songs/radio"""
import os, re, subprocess, sys, tempfile
from concurrent.futures import ProcessPoolExecutor
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.join(HERE, '..'); sys.path.insert(0, os.path.join(ROOT, 'clips')); sys.dont_write_bytecode = True
import numpy as np, make_clips as M, make_moves as V
WHO = ['jason-guitar', 'lucia-bass', 'lucia-guitar', 'jason-bass', 'male-drums', 'female-drums', 'male-keys', 'female-keys', 'male-clap', 'female-clap']

SPOT = {(0, 0): (.355, -.800, .696), (0, 3): (.626, -.685, .746), (0, 4): (.505, -.755, 1.038), (1, 0): (.255, -.688, .661), (1, 1): (-.359, -.778, .626), (1, 2): (-.484, -.775, .903)}      # by hand and drum, as plugin/src/drummer.h


def book():
    b = open(os.path.join(ROOT, 'clips', 'moves', 'songs.drums'), 'rb').read(); at = 8; out = {}; num = lambda: int.from_bytes(b[at:at + 4], 'little')
    count = num(); at += 4
    for _ in range(count): n = num(); k = b[at + 4:at + 4 + n].decode(); at += 4 + n; n = num(); v = np.frombuffer(b, '<u4', n, at + 4); at += 4 + 4 * n; out[k] = [(int(x & 0xFFFFF), int(x >> 20 & 7), int(x >> 23 & 1), int(x >> 24)) for x in v]
    return out
BOOK = book()


def read(path):
    b = open(path, 'rb').read(); n = int.from_bytes(b[12:16], 'little'); head = len(M.header(0)); a = np.frombuffer(b[head:], '<f4'); assert len(a) == n * 267, (path, len(a), n); a = a.reshape(n, 267); return a[:, :3].astype(float), M.mocap.q2m(a[:, 3:].reshape(-1, 4).astype(float)).reshape(n, 66, 3, 3), np.linalg.norm(a[:, 3:].reshape(n, 66, 4), axis=2)


def body(sk, root, R):
    """The body a clip's picture makes."""
    p = M.Pose(sk); p.R = list(R); p.root = root; p.settle(); ln = lambda a, b: np.linalg.norm(p.b(a) - p.b(b))
    for s in 'LR':
        for chain in (('Clavicle', 'UpperArm', 'Forearm', 'Hand'), ('Thigh', 'Calf', 'Foot')):
            for a, b in zip(chain, chain[1:]): i = M.IX[s + '_' + a]; p.P[s + '_' + b] = p.P[s + '_' + a] + p.R[i] @ M.REST[i] * ln(s + '_' + a, s + '_' + b)
        p.P[s + '_Toe0'] = p.P[s + '_Foot'] + p.R[M.IX[s + '_Foot']] @ (p.b(s + '_Toe0') - p.b(s + '_Foot')); p.joints(s)
    return p


def measure(a):
    path, name, song, start, bpm, first, notes = a; who, inst = name.split('-'); sk = M.SK[M.SEX.get(who, who)]; root, R, size = read(path); n = len(root); bad = []; say = []
    d = np.degrees(np.arccos(np.clip((np.einsum('tbij,tbij->tb', R[1:], R[:-1]) - 1) / 2, -1, 1))); big = [i for i in range(66) if 'Finger' not in M.BONES[i]]; k = np.unravel_index(d[:, big].argmax(), d[:, big].shape); say.append('most turned in a picture %.0f deg (%s at %.1f s)' % (d[:, big].max(), M.BONES[big[k[1]]], k[0] / 30 + start)); limit = 32
    if not np.isfinite(root).all() or abs(size - 1).max() > 1e-3: bad.append('broken numbers')
    if d[:, big].max() > limit: bad.append('a jump')
    F = [body(sk, root[i], R[i]) for i in range(n)]; P = lambda b: np.array([p.P[b] for p in F])
    feet = [P(s + '_Foot') for s in 'LR']; low = min(f[:, 2].min() for f in feet); slide = max(np.linalg.norm(np.diff(f[:, :2], axis=0), axis=1)[f[1:, 2] < low + .02].max() for f in feet) * 30 if inst != 'drums' else 0; say.append('a foot on the floor moves at most %.2f m/s' % slide)
    hips = P('Pelvis')[:, 2]; t = start + np.arange(n) / 30 - first; beat = t * bpm / 60
    if inst not in ('drums',): f = np.exp(-2j * np.pi * beat) @ (hips - hips.mean()); say.append('hips lowest %.0f ms after the beat' % (((np.pi - np.angle(f) * 1) / (2 * np.pi) % 1 + .5) % 1 * 60000 / bpm - 30000 / bpm))
    if inst in M.GUITARS:
        g = M.GUITARS[inst]; G = [M.hang(p, sk, who, inst) for p in F]; loc = lambda q: np.array([A.T @ (v - o) for (o, A), v in zip(G, q)]); tips = np.array([loc([p.P['L_Tip%d' % f] for p in F]) for f in (1, 2, 3, 4)]); over = np.linalg.norm(np.stack([np.maximum(0, abs(tips[..., 0]) - .024), np.minimum(0, tips[..., 1] + .030) ], -1), axis=-1).min(0)
        say.append('left fingers off the neck: usually %.1f, most %.1f cm' % (np.median(over) * 100, over.max() * 100)); deep = np.array([max(M.in_guitar(g, *G[i], p.P[s + '_Forearm'] * (1 - q) + p.P[s + '_Hand'] * q, .047 - .017 * q) for s in 'LR' for q in (0, .25, .5, .75, 1)) for i, p in enumerate(F)]); say.append('arm into the guitar %.1f cm' % (deep.max() * 100))
        if over.max() > .05: bad.append('the left hand leaves the neck')
    if inst == 'guitar':
        tip = loc([(p.P['R_Tip1'] * .6 + p.P['R_Tip0'] * .4) for p in F]); x = tip[:, 0] - np.median(tip[:, 0]); x = tip[:, 0] - .002; y = tip[:, 1]; late = []; missed = 0; cross = []
        for i in range(n - 1):
            if x[i] * x[i + 1] < 0: cross.append(t[i] + x[i] / (x[i] - x[i + 1]) / 30)
        cross = np.array(cross); N = sorted({k for k, _ in notes}); T = np.array(N) * 15 / bpm; T = T[(T > t[0] + .3) & (T < t[-1] - .3)]
        for v in T: j = abs(cross - v).argmin(); (late.append(cross[j] - v) if abs(cross[j] - v) < .05 else None); missed += abs(cross[j] - v) >= .05
        at = np.interp(T, t, y); say.append('%d of %d notes struck, %.0f ms off on average, most %.0f; the pick goes %.0f mm; on a note it is %.0f mm before the strings, between long notes up to %.0f' % (len(late), len(T), 1000 * np.mean(np.abs(late)), 1000 * np.max(np.abs(late)), 1000 * np.ptp(np.percentile(x, (2, 98))), 1000 * np.median(g['strings'] - at), 1000 * (g['strings'] - y.min())))
        if missed > .03 * len(T) or np.mean(np.abs(late)) > .012: bad.append('strokes off the notes')
    if inst == 'drums' and song in BOOK:
        fl = sk['SKEL_L_Foot'][2, 3] - .062; off = []; kinds = set()
        for ms, k, right, high in BOOK[song]:
            i = round((ms / 1000 - start) * 30)
            if k > 4 or not 9 < i < n - 9: continue
            s = 'LR'[right]; p = F[i]; wr, fd, pn, _, _ = M.round_stick(sk, s); j = M.SIDE[s] + 3; S = p.R[j] @ M.frame(M.REST[j], M.PALM_OUT[s]) @ M.frame(fd, pn).T; tip = p.P[s + '_Hand'] - S @ wr - S[:, 1] * M.STICK; off.append(np.linalg.norm(tip - [*SPOT[right, k][:2], SPOT[right, k][2] + fl + .007])); kinds.add(k)
        off = np.array(off); say.append('%d hits on %d drums, the tip %.1f cm from the middle of the spot, most %.1f' % (len(off), len(kinds), 100 * off.mean(), 100 * off.max()))
        if off.max() > .045: bad.append('a stick that does not land')
    elif inst == 'drums':
        hands = [P(s + '_Hand')[:, 2] for s in 'LR']; v = np.diff(hands[0]); say.append('left hand goes %.0f cm up and down' % (100 * np.ptp(hands[0]))); fine = np.arange(0, n - 1, .1); z = np.interp(fine, np.arange(n), hands[0]); down = [t[0] + fine[i] / 30 for i in range(80, len(z) - 20) if z[i] < z[i:i + 20].min() + .004 <= z[i - 1] and np.ptp(z[i - 80:i + 1]) > .05]; off = np.array([((d * bpm / 60 * 4 + .5) % 1 - .5) * 15 / bpm for d in down]); say.append('%d strokes, %.0f ms off the grid' % (len(off), 1000 * np.median(abs(off))))
        if len(off) and np.median(abs(off)) > .025: bad.append('drums off the beat')
    return '%-9s %-13s %s%s' % (song, name, '; '.join(say), ''.join('\n   FAIL  ' + b for b in bad)), bool(bad)


if __name__ == '__main__':
    songs = sys.argv[1:] or ['radio_11_0', 'radio_73_41', 'radio_12_11']; work = os.environ.get('OUT') or tempfile.mkdtemp(); jobs = []
    for song in songs:
        chart = os.path.join(ROOT, 'songs', 'radio', song, 'chart.luau'); c = open(chart, encoding='utf-8').read(); val = lambda k: float(re.search(k + r' = ([\d.]+)', c)[1]); bpm, first = val('bpm'), val('first_beat'); start, end = val('length') * .45, val('length') * .45 + 48 * 60 / bpm; out = os.path.join(work, song); os.makedirs(out, exist_ok=True)
        sound = os.path.join(ROOT, 'songs', 'radio', song, 'song.m4a'); r = subprocess.run([os.path.join(ROOT, 'build', 'moves_test.exe'), os.path.join(ROOT, 'clips', 'moves'), out, chart, ','.join(WHO), str(start), str(end)] + ([sound] if os.path.exists(sound) else []), capture_output=True, text=True); print(song, '%.0f bpm' % bpm, r.stdout.strip()[-90:])
        if r.returncode: sys.exit('FAIL')
        notes = [(round((float(a) - first) * bpm / 15), float(h)) for a, _, h in re.findall(r'\{ ([\d.]+), (\d), ([\d.]+) \}', re.search(r'hard = \[\[(.*?)\]\]', c, re.S)[1])]; jobs += [(os.path.join(out, 'fest-now-test-%s.vian' % w), w, song, start, bpm, first, notes) for w in WHO]
    with ProcessPoolExecutor(6) as pool: done = list(pool.map(measure, jobs))
    for line, _ in done: print(line)
    sys.exit(any(b for _, b in done))
