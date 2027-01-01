"""Reads how a person moves out of an exported GTA VI clip dictionary (`openrage xml FILE.#cd -o FILE.xml`).

Everything comes out in the frame make_clips.py uses: +x the performer's left, -y ahead, +z up. A turn is how far a
bone has turned from the rest pose, so the identity is standing straight."""
import json, os, re
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
SK = {g: {k: np.array(m) for k, m in d.items()} for g, d in json.load(open(os.path.join(HERE, 'skeleton.json'))).items()}
TURN, MOVE = 0x98E1750C, 0xF791A95F


def joaat(s):
    x = 0
    for c in s.lower().encode(): x = (x + c) & 0xffffffff; x = (x + (x << 10)) & 0xffffffff; x ^= x >> 6
    x = (x + (x << 3)) & 0xffffffff; x ^= x >> 11; return (x + (x << 15)) & 0xffffffff


def q2m(q):
    q = q / np.linalg.norm(q, axis=-1, keepdims=True); x, y, z, w = np.moveaxis(q, -1, 0)
    return np.stack([1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w), 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                     2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)], -1).reshape(q.shape[:-1] + (3, 3))


def channel(kind, body, n):
    """One channel as n rows."""
    if kind.startswith('Static'):
        v = [float(a) for a in re.findall(r'(?:[xyzw]|value)="([^"]+)"', body)]; return np.tile(v, (n, 1))
    v = np.array(re.search(r'<Values>([^<]*)', body)[1].split(), float); return v.reshape(n, -1) if len(v) != n else v[:, None]


def read(path):
    """({clip: (animation, from, to, [other animations])}, {animation: {(bone, track): rows}})"""
    s = open(path, encoding='utf-8').read(); cut = s.index('</Clips>\n<Anim') if '</Clips>\n<Anim' in s else s.rindex('</Clips>'); clips = {}
    for part in s[:cut].split('.clip</Name>')[0:]: pass
    for m in re.finditer(r'<Name>pack:/([^<]*)\.clip</Name>(.*?)(?=<Name>pack:/[^<]*\.clip</Name>|\Z)', s[:cut], re.S):
        clips[m[1]] = [(a, float(b), float(c)) for a, b, c in re.findall(r'<Animation>pack:/([^<]*)</Animation>\s*<StartTime value="([^"]+)" />\s*<EndTime value="([^"]+)"', m[2])]
    anims = {}
    for block in re.split(r'(?=<Name>pack:/[^<]*\.anim</Name>)', s[cut:])[1:]:
        name = re.match(r'<Name>pack:/([^<]*)</Name>', block)[1]; ids = [(int(b, 16), int(t, 16)) for b, t in re.findall(r'<BoneId value="(0x\w+)" /><TrackId value="(0x\w+)"', block)]; rows = {i: [] for i in ids}
        for seq in re.split(r'<Tracks>', block)[1:]:
            tracks = seq.split('<Channels>')[1:]; head = block[:block.index(seq)]; n = int(re.findall(r'<FrameCount value="(\d+)"', head)[-1])
            for i, t in zip(ids, tracks):
                c = [channel(k, b, n) for k, b in re.findall(r'<Item type="(\w+)">(.*?)</Item>', t, re.S)]; rows[i].append(np.concatenate(c, 1))
        out = {}
        for i, parts in rows.items():
            if parts and all(p.shape[1] == parts[0].shape[1] for p in parts): out[i] = np.concatenate([p if k == len(parts) - 1 else p[:-1] for k, p in enumerate(parts)])   # a part repeats the last row of the one before
            elif parts: out[i] = np.concatenate([wide(p) for p in parts])
        anims[name] = out
    return clips, anims


def wide(p): return p if p.shape[1] == 4 else np.concatenate([p, np.sqrt(np.maximum(1 - (p[:, :3] ** 2).sum(1, keepdims=True), 0))], 1)


CHAIN = [('Pelvis', None), ('Spine_Root', None)] + [('Spine%d' % i, 'Spine%d' % (i - 1) if i else 'Spine_Root') for i in range(7)] + [('Neck0', 'Spine6'), ('Neck1', 'Neck0'), ('Neck2', 'Neck1'), ('Head', 'Neck2')]
for _s in 'LR':
    CHAIN += [(_s + '_Thigh', 'Pelvis'), (_s + '_Calf', _s + '_Thigh'), (_s + '_Foot', _s + '_Calf'), (_s + '_Clavicle', 'Spine6'), (_s + '_UpperArm', _s + '_Clavicle'), (_s + '_Forearm', _s + '_UpperArm'), (_s + '_Hand', _s + '_Forearm')]


def merge(clip, anims):
    """A clip's layers (body, head, fingers) as one set of rows at 30 a second."""
    n = int(round((clip[0][2] - clip[0][1]) * 30)) + 1; out = {}
    for a, t0, t1 in clip:
        for i, v in anims.get(a, {}).items():
            if i in out: continue
            x = np.clip(np.linspace(t0, t1, n) * 30, 0, len(v) - 1); k = np.minimum(x.astype(int), max(len(v) - 2, 0)); f = (x - k)[:, None]; p, q = v[k], v[np.minimum(k + 1, len(v) - 1)]
            if i[1] == TURN: p, q = wide(p), wide(q); q = np.where((p * q).sum(1, keepdims=True) < 0, -q, q)
            out[i] = p * (1 - f) + q * f
    return out


def body(an, sex='male'):
    """Turns from the rest pose and places of the main bones."""
    sk = SK[sex]; n = max(len(v) for v in an.values()); D, P, W = {}, {}, {}
    rest = lambda k: sk['SKEL_' + k][:, :3]; at = lambda k: sk['SKEL_' + k][:, 3]
    TURNED = np.diag([-1., -1., 1.])        # the clips face the other way
    for k, par in [('ROOT', None)] + [(k, p or 'ROOT') for k, p in CHAIN]:
        q = an.get((joaat('SKEL_' + k), TURN)); base = rest(par) if par else np.eye(3)
        L = q2m(q) if q is not None else np.tile(base.T @ rest(k), (n, 1, 1)); up = W[par] if par else np.tile(TURNED, (n, 1, 1))
        W[k] = up @ L; D[k] = W[k] @ rest(k).T
        m = an.get((joaat('SKEL_' + k), MOVE)) if k in ('ROOT', 'Pelvis') else None
        off = m if m is not None else np.tile(base.T @ (at(k) - (at(par) if par else 0)), (n, 1)); P[k] = (P[par] if par else 0) + np.einsum('nij,nj->ni', up, off)
    return D, P


# Whose movement each of our clips borrows: file, loop, the skeleton it was made on
LOOPS = {
    'jason-groove': ('rock_low_male_idles@idle_lo', 'idle_b', 'male'), 'jason-hype': ('rock_low_male_idles@idle_med', 'idle_e', 'male'), 'jason-win': ('rock_med_male_base', 'base', 'male'),
    'lucia-groove': ('rock_low_female_idles@idle_lo', 'idle_b', 'female'), 'lucia-hype': ('rock_low_female_idles@idle_lo', 'idle_a', 'female'), 'lucia-win': ('rock_low_female_base', 'base', 'female'),
    'miss': ('music_upbeat@loop@medium', 'loop_04', 'male'), 'lose': ('music_downbeat@loop@high', 'loop_07', 'male'),
    'male-drums-groove': ('music_very_upbeat@loop@high', 'loop_03', 'male'), 'male-drums-hype': ('music_very_upbeat@loop@high', 'loop_05', 'male'),
    'female-drums-groove': ('music_very_upbeat@loop@high', 'loop_02', 'male'), 'female-drums-hype': ('music_very_upbeat@loop@high', 'loop_04', 'male'),
    'male-keys-groove': ('music_upbeat@loop@medium', 'loop_03', 'male'), 'male-keys-hype': ('music_very_upbeat@loop@high', 'loop_03', 'male'),
    'female-keys-groove': ('music_mediumbeat@loop@high', 'loop_04', 'male'), 'female-keys-hype': ('music_very_upbeat@loop@high', 'loop_05', 'male'),
    'male-clap': ('music_upbeat@loop@high', 'loop_05', 'male'), 'female-clap': ('music_very_upbeat@loop@medium', 'loop_05', 'male'),
}
# The calmer ones, for people listening to music with their feet where they are: make_clips.py chains several of them into one long movement
MUSIC = {'downbeat@loop@high': (1, 4, 5, 6), 'downbeat@loop@medium': (1, 2, 5, 7), 'mediumbeat@loop@high': (1, 3, 4, 5, 6, 9), 'mediumbeat@loop@low': (1, 3, 5, 6), 'mediumbeat@loop@medium': (1, 2, 3, 5, 10, 11),
         'upbeat@loop@high': (3, 4, 5), 'upbeat@loop@low': (2, 3, 4), 'upbeat@loop@medium': (2, 3, 4), 'very_upbeat@loop@high': (2, 3, 4, 5), 'very_upbeat@loop@low': (3, 4, 6), 'very_upbeat@loop@medium': (2, 5, 6)}
for _f, _which in MUSIC.items():
    for _n in _which: LOOPS['%s-%d' % (_f.replace('@loop@', '-'), _n)] = ('music_' + _f, 'loop_%02d' % _n, 'male')
TRUNK = ['Pelvis', 'Spine_Root'] + ['Spine%d' % i for i in range(7)] + ['Neck0', 'Neck2', 'Head']


def load(name, _kept={}):
    """One stored loop: turns (rows, 12 trunk bones + both feet), hips and ankles against the rest pose, knees."""
    if not _kept: _kept.update(np.load(os.path.join(HERE, 'body_loops.npz')))
    return {k: _kept['%s/%s' % (name, k)] for k in ('turn', 'hips', 'ankle', 'knee')}


def take(job):
    """The loops above that lie in one exported dictionary."""
    path, f = job; clips, anims = read(path); out = {}
    for name, (g, clip, sex) in LOOPS.items():
        if g != f: continue
        D, P = body(merge(clips[clip], anims), sex); r = lambda k: SK[sex]['SKEL_' + k][:, 3]; n = len(P['Head']) - 1      # the last row is the first again
        mid = (P['L_Foot'] + P['R_Foot'])[:n].mean(0) / 2 * [1, 1, 0]; leg = np.linalg.norm(r('L_Thigh') - r('L_Calf')) + np.linalg.norm(r('L_Calf') - r('L_Foot'))
        out[name + '/turn'] = np.stack([D[k][:n] for k in TRUNK + ['L_Foot', 'R_Foot']], 1).astype('f4')
        out[name + '/hips'] = ((P['Pelvis'][:n] - mid - r('Pelvis')) / leg).astype('f4')         # in leg lengths, so another body can use it
        out[name + '/ankle'] = np.stack([(P[s + '_Foot'][:n] - mid - r(s + '_Foot')) / leg for s in 'LR'], 1).astype('f4')
        k = np.stack([P[s + '_Calf'][:n] - (P[s + '_Thigh'][:n] + P[s + '_Foot'][:n]) / 2 for s in 'LR'], 1); out[name + '/knee'] = k.astype('f4')
    return out


if __name__ == '__main__':      # python mocap.py FOLDER: takes the loops above out of exported dictionaries
    import sys
    from concurrent.futures import ProcessPoolExecutor
    out = {}
    with ProcessPoolExecutor(8) as pool:
        for got in pool.map(take, [(os.path.join(sys.argv[1], f + '.xml'), f) for f in dict.fromkeys(v[0] for v in LOOPS.values())]): out.update(got)
    print(len(out) // 4, 'loops of', len(LOOPS)); np.savez_compressed(os.path.join(HERE, 'body_loops.npz'), **out)
