"""Where the rig's people have their bones: out of the clips that hold an instrument still. Run after clips/make_clips.py."""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.join(HERE, '..', 'clips')); sys.dont_write_bytecode = True
import make_clips as M
path = os.path.join(HERE, 'data', 'rig_bones.txt'); old = [l.split() for l in open(path)]; ids = [int(l[1]) for l in old if l[0] == 'jason']; ids += [i for i in (M.joaat('SKEL_L_Foot'), M.joaat('SKEL_R_Foot')) if i not in ids]; ids = ids[:-2] + [i for i in (M.joaat('SKEL_%s_Finger%d3' % (s, f)) for s in 'LR' for f in (1, 2, 3, 4)) if i not in ids] + ids[-2:]; name = {M.joaat('SKEL_' + b): b for b in M.BONES}
out = []
for who, clip in (('jason', 'jason-guitar'), ('lucia', 'lucia-bass'), ('jason-bass', 'jason-bass'), ('male', 'male-drums'), ('female', 'female-drums'), ('male-keys', 'male-keys'), ('female-keys', 'female-keys')):
    p = M.frames('fest-%s-ready' % clip)[0]; M.hand_points(p)
    for i in ids:
        v = p.P[name[i]]; out.append('%s %d %.5f %.5f %.5f' % (who, i, -v[0], -v[1], v[2]))
open(path, 'w', newline='\n').write('\n'.join(out) + '\n'); print([name[i] for i in ids]); print(out[0], '| was', ' '.join(old[0]))
