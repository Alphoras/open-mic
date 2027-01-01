"""Draws the stage as each camera sees it, from what the rig wrote down (build/rig/<mode>/stage.txt) and the real models.
    FEST_OBJ=<folder with the .obj files> python render_stage.py <stage.txt> <out.png>"""
import sys, os
import numpy as np
from PIL import Image, ImageDraw
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(HERE, '..', 'clips')); sys.dont_write_bytecode = True
import render as R, make_clips as M
NAMES = {'e1aecc0d44e2ed40': ('prop_am_container_flatrack_lowered', (150, 120, 90)), '1bd4ccdd0f5d445e': ('prop_am_guitar_electric_02a', (230, 140, 40)), '32b0891540feb230': ('prop_am_guitar_bass_01a', (190, 60, 60)),
         'c58d96809d1c8745': ('prop_am_drum_stick_01a', (240, 220, 170)), '21d04418acc5300d': ('prop_am_drum_kit_01a', (170, 60, 60)), 'ad45304fdb687cf6': ('prop_am_table_makeup_stool_01a', (200, 200, 90)),
         '37dcfca918e86e77': ('prop_am_piano_keyboard_02a', (120, 120, 135)), '4ed255f920ed5fd2': ('prop_am_scaffold_screen_01a', (70, 90, 160)), 'f93df6c3a0816ee5': ('prop_am_guitar_amp_02a', (90, 90, 90)),
         '96f863459555c665': ('prop_am_speaker_stage_02a', (70, 70, 75)), '1f9585727e69b211': ('prop_am_microphone_stand_01a', (190, 190, 190)), '8d6e0a807ebdf468': ('prop_am_stage_light_01a', (100, 200, 220)), '8bce207d58920ab0': ('prop_am_barrier_metal_01a', (150, 155, 160))}
P, C, cams = [], [], []
def put(pts, nrm, col): P.append(pts); sh = .55 + .45 * np.abs(nrm @ np.array([.4, .75, .53])); C.append(np.clip(np.broadcast_to(np.asarray(col, float), pts.shape) * sh[:, None], 0, 255))
for l in open(sys.argv[1]):
    w = l.split()
    if w[0] == 'cam': cams.append([float(x) for x in w[1:]]); continue
    i, v = int(w[1]), np.array([float(x) for x in w[3:]]); o, A = v[:3], v[3:].reshape(3, 3).T
    if w[2] in NAMES and not any(f.lower() == NAMES[w[2]][0] + '.obj' for f in os.listdir(R.OBJ)): continue      # no model of it here
    if w[2] in NAMES:
        n, col = NAMES[w[2]]; pts, nm = R.mesh(n, 60000 if 'screen' in n or 'flatrack' in n else 25000); put(o + pts @ A.T, nm @ A.T, col)
    elif w[2] == '0' and not 20 <= i < 23:
        k = i - 100
        clip = {1: 'fest-jason-guitar-groove', 2: 'fest-lucia-bass-groove'}.get(i) or 'fest-%s-%s' % ('male' if i % 2 else 'female', 'drums-groove' if k == 1 else 'keys-groove' if k == 2 else 'clap')
        sk = M.SK['female' if 'lucia' in clip or 'female' in clip else 'male']; parts = [q for q in R.scene(clip, 30, sk)]
        nbody = len(parts) - {'groove': 1}.get(clip.split('-')[-1], 0) * (1 if i < 3 or k == 2 else 4 if k == 1 else 0)   # without the instrument the clip viewer adds
        for pt, nm, col in parts[:nbody]:
            flip = np.diag([-1., -1, 1]); put(o + pt @ flip @ A.T, nm @ flip @ A.T, col * (np.array([.75, 1.2, .9]) if i > 100 else 1))
g = np.random.default_rng(0).uniform(-14, 14, (260000, 2)); put(np.c_[g + [101.3, 199], np.full(len(g), 29.0)], np.tile([0, 0, 1.], (len(g), 1)), (62, 66, 62))
P, C = np.concatenate(P), np.concatenate(C); W, H = 640, 360; sheet = []
for x, y, z, pitch, yaw, _ in cams:
    f = np.array([-np.sin(yaw) * np.cos(pitch), np.cos(yaw) * np.cos(pitch), np.sin(pitch)]); r = M.unit(np.cross(f, [0, 0, 1])); u = np.cross(r, f); q = P - [x, y, z]; d = q @ f; m = d > .3
    s = H / 2 / np.tan(np.radians(22.5)); px, py = W / 2 + q[m] @ r / d[m] * s, H / 2 - q[m] @ u / d[m] * s; o = np.argsort(-d[m]); im = np.full((H, W, 3), (120, 150, 185), np.uint8); px, py, c, dd = px[o], py[o], C[m][o], d[m][o]
    for near in (99, 6, 3):
        k = max(1, {99: 1, 6: 2, 3: 4}[near]); sel = dd < near if near < 99 else dd < 99
        order = np.where(sel)[0]
        if near == 99: XX, YY, CC, DD = [], [], [], []
        for a in range(k):
            for b in range(k): XX.append(px[order] + a); YY.append(py[order] + b); CC.append(c[order]); DD.append(dd[order])
    XX, YY, CC, DD = np.concatenate(XX).astype(int), np.concatenate(YY).astype(int), np.concatenate(CC), np.concatenate(DD); o = np.argsort(-DD, kind='stable'); k = (XX[o] >= 0) & (XX[o] < W) & (YY[o] >= 0) & (YY[o] < H); o = o[k]; im[YY[o], XX[o]] = CC[o]
    im = Image.fromarray(im); dr = ImageDraw.Draw(im, 'RGBA'); dr.polygon([(W / 2 - 25, H * .5), (W / 2 + 25, H * .5), (W / 2 + H * .3, H * .93), (W / 2 - H * .3, H * .93)], fill=(10, 5, 25, 150), outline=(255, 120, 220, 255)); sheet.append(im)
S = Image.new('RGB', (W * 3, H * ((len(sheet) + 2) // 3)))
for i, im in enumerate(sheet): S.paste(im, (i % 3 * W, i // 3 * H))
S.save(sys.argv[2])
