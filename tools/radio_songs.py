"""Makes songs for Festival out of the radio music in your own copy of the game.

  python radio_songs.py find            listens to a few songs of every station and rates how steady their beat is
  python radio_songs.py add 73/9 ...    adds songs: station number / song number, as `find` prints them
  python radio_songs.py fill            goes through every named song and adds those whose beat is steady
  python radio_songs.py list            writes the list again, after a folder in songs/radio was taken away
  python radio_songs.py names           reads station, title and artist of every song out of the game's text tables
  python radio_songs.py check           tries the beat finder on the test track, whose beat is known

Only for making charts: the mod plays the songs out of the player's own audio.rpf (plugin/src/radio_songs.h).
The sound and the note charts go to songs/radio on this PC. They are the game's music: for your own use here, not to
be passed on. The game's files are only read. songs/radio/names.txt lists every song there is with its number for `add`."""
import glob, html, json, os, re, shutil, struct, subprocess, sys, tempfile, time, unicodedata, wave
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
import numpy as np
from scipy import signal

HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE); OUT = os.path.join(ROOT, 'songs', 'radio')
OPENRAGE = os.environ.get('OPENRAGE') or next(iter(glob.glob(os.path.join(ROOT, '..', '*', 'third_party', 'openrage', 'app', '*', 'openrage.exe'))), 'openrage') # the tool that reads the game's archives
ENV = dict(os.environ, OPENRAGE_GAME_DIR=os.environ.get('OPENRAGE_GAME_DIR', os.path.abspath(os.path.join(ROOT, '..', '..', 'Game'))))
RATE, HOP = 24000, 240          # one step of the ear is 10 ms
FFMPEG = os.path.join(os.environ.get('LOCALAPPDATA', ''), 'Microsoft', 'WinGet', 'Links', 'ffmpeg.exe')
LATE = -.0075                    # filled in below: how much later the ear hears an onset than it is


def rage(*a): return subprocess.run([OPENRAGE, *a], capture_output=True, text=True, env=ENV, timeout=60, encoding='utf-8', errors='replace').stdout
def rows(path): return [l.split() for l in rage('ls', path).splitlines() if l.strip()]
def megabytes(s): return float(s[:-1]) if s.endswith('M') else 0


def stations():
    """{station number: (archive, [(song number, file, megabytes)])}: archives with files as long as songs."""
    out = {}
    for r in rows('audio.rpf/entries'):
        name = r[-1].rstrip('/'); n = int(name[:6]); size = r[1]
        if size.endswith('G') or megabytes(size) < 25: continue
        f = [(int(a[-1][:6]), a[-1], megabytes(a[1])) for a in rows('audio.rpf/entries/%s/entries' % name) if a[-1].endswith('.awc')]
        if len(f) < 200 and sum(2.3 < s < 5.2 for _, _, s in f) >= 6: out[n] = (name, f)
    return out


def export(archive, file, folder):
    os.makedirs(folder, exist_ok=True); rage('audio', 'audio.rpf/entries/%s/entries/%s' % (archive, file), '-o', folder)
    w = glob.glob(os.path.join(folder, '*.wav')); return w[0] if len(w) == 1 else None


def hear(path):
    """Loudness steps in six bands, 100 a second, and how the pitch and the sustained part go."""
    with wave.open(path) as w: a = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, w.getnchannels()).mean(1).astype(np.float32) / 32768; rate = w.getframerate()
    if rate != RATE: a = signal.resample_poly(a, RATE, rate) if rate != 48000 else signal.decimate(a, 2, ftype='fir')
    f, t, S = signal.stft(a, RATE, nperseg=1024, noverlap=1024 - HOP, window='hann'); S = np.abs(S).astype(np.float32); L = np.log1p(1000 * S)
    up = np.maximum(L[:, 1:] - L[:, :-1], 0); up = np.concatenate([np.zeros((len(f), 1), np.float32), up], 1)
    edges = [30, 150, 400, 1000, 2500, 6000, 11500]; B = np.stack([up[(f >= a0) & (f < a1)].mean(0) for a0, a1 in zip(edges, edges[1:])])
    mel = (f >= 200) & (f < 3000); P = S[mel] ** 2; centre = (np.log2(f[mel])[:, None] * P).sum(0) / (P.sum(0) + 1e-9)
    return dict(B=B, centre=centre, loud=np.sqrt((S ** 2).sum(0)), mel=L[mel].mean(0), length=len(a) / RATE)


def beat_of(h):
    """(beats a minute, time of a beat, steadiness 0..1, strength). The whole song has to agree on one tempo."""
    x = (h['B'] / (h['B'].std(1, keepdims=True) + 1e-6)).sum(0); x = x - signal.fftconvolve(x, np.ones(200) / 200, 'same'); x[x < 0] = 0; x -= x.mean(); n = len(x); t = np.arange(n) / 100
    size = 2 ** 19; F = np.fft.rfft(x, size); fr = np.fft.rfftfreq(size, .01); A = np.abs(F) / np.sqrt((x ** 2).sum() * n)
    look = (fr > 70 / 60) & (fr < 170 / 60); at = lambda m: np.interp(fr * m, fr, A)
    pref = np.exp(-.5 * (np.log2(fr[look] * 60 / 112) / .55) ** 2); score = (A + .6 * at(2) + .3 * at(4) + .25 * at(.5))[look] * pref
    f0 = fr[look][score.argmax()]
    def parts(f, m): z = x * np.exp(-2j * np.pi * f * m * t); k = n // 1000; return z[:k * 1000].reshape(k, 1000).sum(1)
    best = None
    for m in (1, 2):        # finer: the tempo at which the song's parts agree best
        for f in np.linspace(f0 * .9985, f0 * 1.0015, 61):
            p = parts(f, m); r = abs(p.sum()) / np.abs(p).sum()
            if best is None or r > best[0] + (.0 if m == best[1] else .03): best = (r, m, f)
    r, m, f = best; pulse = x[None, :]
    # where the beat is: slide a comb over the onsets
    off = np.arange(0, 1 / f, .0025); comb = [np.interp(np.arange(o, t[-1], 1 / f), t, x).mean() + .35 * np.interp(np.arange(o + .5 / f, t[-1], 1 / f), t, x).mean() for o in off]; o = off[int(np.argmax(comb))]
    return f * 60, o - LATE, r, max(comb) / (x.std() + 1e-6)


def drift(h, bpm, first):
    """How far each ten seconds' beat is from the grid: the worst and the usual, in ms."""
    x = h['B'].sum(0); x = np.maximum(x - np.median(x), 0); t = np.arange(len(x)) / 100; d = 60 / bpm; out = []
    for s in np.arange(5, h['length'] - 12, 10):
        k = np.arange(np.ceil((s - first) / d), (s + 10 - first) / d) * d + first + LATE; v = [np.interp(k + o, t, x).sum() for o in np.arange(-.09, .0901, .005)]; out.append(np.arange(-90, 91, 5)[int(np.argmax(v))])
    out = np.abs(np.array(out) - np.median(out)); return float(np.percentile(out, 90)), float(np.median(out))


# level: (places a beat is cut into, share left out on beats / half beats / quarter beats, notes a second to aim for, long notes from this many beats)
LEVELS = dict(easy=(1, .30, None, None, 1.0, 2), medium=(2, .42, .80, None, 1.6, 2), hard=(2, .10, .42, None, 2.6, 2), expert=(4, .05, .22, .62, 3.9, 1.5))


def bar_line(h, bpm, first):
    """The first beat of a bar: where the bass comes in hardest."""
    d = 60 / bpm; t = np.arange(h['B'].shape[1]) / 100; low = h['B'][0] + .5 * h['B'][1]
    score = [np.interp(np.arange(first + j * d + LATE, h['length'] - 1, 4 * d), t, low).mean() for j in range(4)]; first += int(np.argmax(score)) * d
    while first - 4 * d > .2: first -= 4 * d
    return first


def chart(h, bpm, first, level='medium'):
    """Notes where the song has something to hit: beats first, the parts between where it is busy, long notes where it
    holds on. `first` is a bar line. The harder levels take more of the same song, down to quarter beats and two at once."""
    cut, on, half, quarter, aim, long_from = LEVELS[level]
    d = 60 / bpm; t = np.arange(h['B'].shape[1]) / 100; w = np.array([1.3, .7, 1.0, 1.0, .9, .5]); x = (h['B'] / (h['B'].std(1, keepdims=True) + 1e-6) * w[:, None]).sum(0)
    x = np.maximum(x - signal.fftconvolve(x, np.ones(150) / 150, 'same'), 0); loud = h['loud'] / np.percentile(h['loud'], 90)
    n = int((h['length'] - 2.0 - first) / d); reach = 4 if cut < 4 else 3; peak = lambda s: x[max(0, int((s + LATE) * 100) - reach):int((s + LATE) * 100) + reach + 1].max(initial=0)
    slots = np.arange(n * cut) * d / cut + first; val = np.array([peak(s) for s in slots]); level_at = np.array([np.interp(np.linspace(s, s + d / cut, 5), t, loud).mean() for s in slots])
    pitch = np.array([np.median(h['centre'][int(s * 100):int(s * 100) + 12]) if int(s * 100) + 12 < len(t) else 0 for s in slots])
    bar, wide = 4 * cut, 8 * cut; floor = .25 * np.median(val[val > 0])
    def pick(shift):
        take = []
        for k in range(len(slots)):
            if level_at[k] < .06: continue
            a = max(0, k - wide); near = val[a:k + wide + 1]; busy = np.mean(level_at[a:k + wide + 1])
            base = on if k % cut == 0 else half if 2 * (k % cut) == cut else quarter
            # the busier and louder the part, the more of it is played
            need = np.quantile(near, np.clip(base + shift - .22 * (busy - .7) - (.25 if k % bar == 0 else 0), .02, .985))
            if val[k] > max(need, floor): take.append(k)
        return take
    # fast and slow songs, sparse and dense ones: every level comes out about equally hard
    lo, hi = -.5, .6
    for _ in range(7):
        mid = (lo + hi) / 2; take = pick(mid)
        if len(take) / h['length'] > aim: lo = mid
        else: hi = mid
    notes, lane, last_p, last_k, run = [], 2, None, -99, 0; strong = np.quantile(val[take], .80) if take else 0
    for i, k in enumerate(take):
        p = pitch[k]; quick = (k - last_k) * d / cut < .20
        if last_p is None: new = 1
        else:
            up = p - last_p; step = 0 if abs(up) < .06 else (1 if abs(up) < .35 else 2) * (1 if up > 0 else -1); new = lane + step
            if new < 1 or new > 4: new = lane - (1 if step > 0 else -1)
            run = run + 1 if new == lane else 0
            if run >= 2 or (quick and new == lane): new = lane + 1 if lane < 3 else lane - 1; run = 0
            if k % (4 * bar) == 0 and not quick: new = 1
        lane, last_p, last_k = new, p, k; gap = (take[i + 1] - k) if i + 1 < len(take) else 4 * cut; hold = 0.0
        if gap >= long_from * cut and level_at[k + 1:k + gap].min(initial=9) > .35 * level_at[k]: hold = min(gap - cut / 2, 3 * cut) * d / cut
        notes.append((float(slots[k]), int(lane), float(hold)))
        # two at once on the hard hits, one for each hand
        if level in ('hard', 'expert') and k % (cut if level == 'expert' else 2 * cut) == 0 and val[k] >= strong and not quick and gap * d / cut > .20:
            notes.append((float(slots[k]), lane + 2 if lane <= 2 else lane - 2, float(hold)))
    return notes


def best_part(h, bpm, first):
    """A bar line to hear the song from: the loudest sixteen bars."""
    d = 240 / bpm; t = np.arange(len(h['loud'])) / 100; bars = np.arange(first, h['length'] - 16 * d - 5, d)
    if not len(bars): return first
    return float(bars[int(np.argmax([h['loud'][int(b * 100):int((b + 16 * d) * 100)].mean() for b in bars]))])


def rate_one(job):
    n, archive, k, file, folder = job; tmp = os.path.join(folder, '%d_%d' % (n, k))
    try:
        w = export(archive, file, tmp)
        if not w: return None
        h = hear(w); bpm, first, r, s = beat_of(h); far, usual = drift(h, bpm, first); return dict(id='%d/%d' % (n, k), bpm=round(float(bpm), 2), steady=round(float(r), 3), pulse=round(float(s), 2), far=far, usual=usual, length=round(h['length']))
    except Exception as e: return dict(id='%d/%d' % (n, k), error=str(e))
    finally: shutil.rmtree(tmp, ignore_errors=True)


def find(count=3):
    T = time.time(); folder = tempfile.mkdtemp(prefix='festival_'); jobs = []
    for n, (archive, f) in stations().items():
        f = sorted((a for a in f if 2.4 < a[2] < 4.8), key=lambda a: a[1]); pick = [f[int((i + .5) * len(f) / count)] for i in range(count)] if len(f) >= count else f
        jobs += [(n, archive, k, file, folder) for k, file, _ in pick]
    with ProcessPoolExecutor(8) as x: R = [r for r in x.map(rate_one, jobs) if r]
    shutil.rmtree(folder, ignore_errors=True)
    for r in sorted(R, key=lambda r: (-r.get('steady', 0))): print(r)
    print('%d songs in %.0f s' % (len(R), time.time() - T)); return R


def write(folder, title, bpm, first, length, preview, levels):
    with open(os.path.join(folder, 'chart.luau'), 'w', newline='\n', encoding='utf-8') as f:
        f.write('-- Made by tools/radio_songs.py. Times are seconds into song.wav: { time, lane, held for }.\nreturn {\n    title = "%s",\n    bpm = %.4f,\n    first_beat = %.4f,\n    length = %.3f,\n    preview = %.3f,\n    lanes = 4,\n    levels = {\n' % (re.sub(r'["\\\n]', '', title), bpm, first, length, preview))
        for name, notes in levels.items(): f.write('        %s = [[\n' % name); f.writelines('{ %.4f, %d, %.3f }\n' % v for v in notes); f.write(']],\n')
        f.write('    },\n}\n')


# Which archive is which station: the credits name every song station by station, in the order of the stations' names.
# 60 is partly the score, 99 holds two stations whose songs the credits do not tell apart, and 50 is in no station's part.
STATION = {3: 'Radio La Ola', 11: 'V-Rock', 12: 'Emotion 98.3', 16: 'Flash FM', 24: 'Kaleidoscope FM', 27: 'Stockyard FM', 31: 'Leonida Jazz Radio', 32: 'The Chamber 106.6',
           33: 'Dirty South Classics', 41: 'Honey FM', 44: 'Radio On-U', 47: 'AfroBank FM', 50: 'Haitian music', 58: 'Cocoteo FM', 60: 'Flash FM', 73: 'V-Rock', 74: 'Score',
           78: 'Back Country Radio', 83: 'Circoloco Records Radio', 90: 'Vice City FM', 95: 'Worldwide FM', 99: 'Rap (The Wipe or VCRR)', 101: 'Gloriana Blues Radio'}


def joaat(s):
    h = 0
    for c in s.lower().encode(): h = (h + c) & 0xffffffff; h = (h + (h << 10)) & 0xffffffff; h ^= h >> 6
    h = (h + (h << 3)) & 0xffffffff; h ^= h >> 11; return (h + (h << 15)) & 0xffffffff


def plain(t): # letters the game's overlay font surely has
    t = unicodedata.normalize('NFKD', t.replace('Ø', 'O').replace('ø', 'o').replace('’', "'")); return re.sub(r'["\\\n|]', '', t.encode('ascii', 'ignore').decode()).strip()


def track_of(job):
    """The number of the song in the game's own tables: a mark near the start of its file."""
    n, archive, song, file = job
    m = re.search(r'chunk bd.*?46 32 d9 a6 (\w\w) (\w\w) (\w\w) (\w\w)', rage('audio', 'audio.rpf/entries/%s/entries/%s' % (archive, file)))
    return n, song, int(struct.unpack('<f', bytes(int(v, 16) for v in m.groups()))[0]) if m else None


def game_text(tmp):
    """({key: text} of the radio's own table, {small letters: how the credits spell it}) out of the extracted text tables."""
    read = lambda d: [open(p, encoding='utf-8', errors='replace').read() for p in glob.glob(os.path.join(tmp, d, '**', '*.xml'), recursive=True)]
    text, spelt = {}, {}
    for t in sorted(read('text'), key=lambda t: 'hash_5AD774D1' in t): # the radio's table last: it counts most
        for k, v in re.findall(r'<Item key="hash_(\w+)">\s*<Value[^>]*>\s*<Text>(.*?)</Text>', t): text[int(k, 16)] = html.unescape(v)
    for t in read('credits'):
        for v in map(html.unescape, re.findall(r'>([^<>\n]+)<', t)):
            for w in [v] + re.split(r', | & | ft\. ', v):
                if not w.isupper() or w.lower() not in spelt: spelt[w.lower()] = w
    return text, spelt


def write_names(text, spelt, tracks):
    def say(t): # the radio writes artists in capitals, the credits as people do
        w = spelt.get(t.lower(), t); return w.title().replace("'S", "'s") if w.isupper() and ' ' in w else w
    who = lambda t: spelt.get(t.lower()) or ''.join(v.lower() if v in (' FT. ', ' AND ') else v if i % 2 else say(v) for i, v in enumerate(re.split(r'( FT\. | AND |, | & )', t)))
    out = []
    for n, song, i in tracks:
        by, title = (text.get(joaat('%s%s' % (i, c)), '') for c in 'AS')
        if title: out.append((STATION[n] if not (n == 60 and by.startswith('JUSTICE')) else 'Score', plain(say(title)), plain(who(by)), n, song))
    with open(os.path.join(OUT, 'names.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('# number = station | title | artist. Written by `radio_songs.py names`; what you change here counts after `radio_songs.py list`.\n')
        for st, title, by, n, song in sorted(out, key=lambda r: (r[0].lower(), r[1].lower())): f.write('%d/%d = %s | %s | %s\n' % (n, song, st, title, by))
    print(len(out), 'songs named')


def read_names():
    """songs/radio/names.txt: station, title and artist of every radio song, out of the game's own text tables."""
    tmp = tempfile.mkdtemp(prefix='festival_')
    try:
        for d, a in (('text', 'lang/american_final.rpf'), ('credits', 'credits/credits.rpf')):
            subprocess.run([OPENRAGE, 'extract', 'data.rpf/data/' + a, '--as', 'xml', '-o', os.path.join(tmp, d)], env=ENV, capture_output=True)
        text, spelt = game_text(tmp)
    finally: shutil.rmtree(tmp, ignore_errors=True)
    jobs = [(n, a, s, f) for n, (a, fs) in stations().items() if n in STATION for s, f, mb in fs if mb > 1.5]
    with ThreadPoolExecutor(6) as x: write_names(text, spelt, list(x.map(track_of, jobs)))


def names():
    p = os.path.join(OUT, 'names.txt'); rows = (l.split(' = ', 1) for l in open(p, encoding='utf-8') if ' = ' in l and l[0] != '#') if os.path.exists(p) else []
    return {k: [v.strip() for v in r.split('|')] for k, r in rows}


def squeeze(wav, to):
    """An eighth of the size. Windows' own AAC encoder: with it the plugin's decoder gives the song back to the sample,
    while ffmpeg's `aac` comes out 21 ms late and mp3 36 ms."""
    part = to[:-4] + '.part.m4a'; subprocess.run([FFMPEG, '-v', 'error', '-y', '-i', wav, '-c:a', 'aac_mf', '-b:a', '192k', part], check=True, capture_output=True, timeout=120)
    got = float(subprocess.run([FFMPEG.replace('ffmpeg.exe', 'ffprobe.exe'), '-v', 'error', '-show_entries', 'format=duration', '-of', 'csv=p=0', part], capture_output=True, text=True, timeout=60).stdout)
    with wave.open(wav) as w: want = w.getnframes() / w.getframerate()
    if abs(got - want) > .1: raise ValueError('%.2f s became %.2f s' % (want, got))
    os.replace(part, to)


def fill_one(job):
    """Adds a song if one tempo fits all of it. A song that is there already only gets its sound made smaller."""
    ident, archive, file = job; folder = os.path.join(OUT, 'radio_' + ident.replace('/', '_')); wav, small = os.path.join(folder, 'song.wav'), os.path.join(folder, 'song.m4a')
    if os.path.exists(os.path.join(folder, 'chart.luau')):
        if os.path.exists(wav): squeeze(wav, small); os.remove(wav)
        return dict(id=ident, there=True)
    tmp = tempfile.mkdtemp(prefix='festival_')
    try:
        w = export(archive, file, tmp)
        if not w: return dict(id=ident, error='no sound')
        h = hear(w); bpm, first, r, s = beat_of(h); far, usual = drift(h, bpm, first)
        out = dict(id=ident, bpm=round(float(bpm), 2), steady=round(float(r), 3), pulse=round(float(s), 2), far=far, usual=usual, length=round(h['length']))
        out['fits'] = bool(r >= .9 and far <= 30 and s >= 1 and 90 <= h['length'] <= 480)
        if out['fits']:
            start = bar_line(h, bpm, first); levels = {k: chart(h, bpm, start, k) for k in LEVELS}; out['notes'] = {k: round(len(v) / h['length'], 2) for k, v in levels.items()}
            os.makedirs(folder, exist_ok=True); squeeze(w, small); write(folder, 'Song ' + ident.split('/')[1], bpm, start, h['length'], best_part(h, bpm, start), levels)
        return out
    except Exception as e: return dict(id=ident, error=repr(e)[:200])
    finally: shutil.rmtree(tmp, ignore_errors=True)


def fill():
    p = os.path.join(OUT, 'measured.json'); known = json.load(open(p)) if os.path.exists(p) else {}
    S = stations(); jobs = []
    for i in list(names()) + ['%s/%s' % tuple(re.findall(r'\d+', k)) for k in os.listdir(OUT) if k.startswith('radio_')]:
        n, k = map(int, i.split('/')); f = next((f for a, f, _ in S.get(n, ('', []))[1] if a == k), None)
        if f and (i, S[n][0], f) not in jobs and not (i in known and not known[i].get('fits') and 'error' not in known[i]): jobs.append((i, S[n][0], f))
    print(len(jobs), 'songs to go through', flush=True); T = time.time()
    with ProcessPoolExecutor(8) as x:
        for k, r in enumerate(x.map(fill_one, jobs)):
            if not r.get('there'): known[r['id']] = r
            if k % 25 == 24: print(k + 1, 'done,', sum(bool(v.get('fits')) for v in known.values()), 'fit, %.0f s' % (time.time() - T), flush=True); json.dump(known, open(p, 'w'))
    json.dump(known, open(p, 'w'))
    for r in known.values():
        if 'error' in r: print(r)
    listing()


def add_one(job):
    ident, archive, file = job; key = 'radio_' + ident.replace('/', '_'); folder = os.path.join(OUT, key); tmp = tempfile.mkdtemp(prefix='festival_')
    try:
        w = export(archive, file, tmp); h = hear(w); bpm, first, r, s = beat_of(h); far, usual = drift(h, bpm, first); start = bar_line(h, bpm, first); levels = {k: chart(h, bpm, start, k) for k in LEVELS}
        os.makedirs(folder, exist_ok=True); squeeze(w, os.path.join(folder, 'song.m4a'))
        write(folder, 'Song ' + ident.split('/')[1], bpm, start, h['length'], best_part(h, bpm, start), levels)
        return '%s: %.1f beats a minute, %d:%02d long, beat off by %d ms at worst; notes a second (long, two at once): %s' % (key, bpm, h['length'] // 60, h['length'] % 60, far,
            ', '.join('%s %.1f (%d, %d)' % (k, len(v) / h['length'], sum(a[2] > 0 for a in v), len(v) - len({a[0] for a in v})) for k, v in levels.items()))
    finally: shutil.rmtree(tmp, ignore_errors=True)


LEFT_OUT = ('radio_74_21',) # a piece of the score without a name


def listing():
    """scripts/lib/festival_songs.luau: every song there is, station by station, with the names from names.txt."""
    fact = lambda p, w: re.search(r'\b%s = "?([^",\n]+)' % w, open(p, encoding='utf-8').read())[1] # what the menu shows without reading the chart
    places = os.path.join(OUT, 'places.txt'); there = {l.split()[0] for l in open(places)} if os.path.exists(places) else set() # where a song lies in audio.rpf
    called = names(); all_ = []
    for k in os.listdir(OUT) if os.path.isdir(OUT) else []:
        p = os.path.join(OUT, k, 'chart.luau')
        if os.path.exists(p) and k not in LEFT_OUT:
            n, song = re.findall(r'\d+', k); st, title, by = called.get('%s/%s' % (n, song)) or (STATION.get(int(n), 'Station ' + n), 'Song ' + song, '')
            all_.append((st, title, by, k, p))
    all_.sort(key=lambda r: (r[0].lower(), r[1].lower()))
    with open(os.path.join(ROOT, 'scripts', 'lib', 'festival_songs.luau'), 'w', newline='\n', encoding='utf-8') as f:
        f.write('-- Written by tools/radio_songs.py: the songs, station by station, in the order the menu shows them.\nreturn {\n')
        for st, title, by, k, p in all_:
            f.write('    { id = "%s", station = "%s", title = "%s", %sbpm = %s, length = %s, wav = "%s", chart = function() return require("festival_%s") end },\n'
                    % (k, plain(st), plain(title), 'by = "%s", ' % plain(by) if by else '', fact(p, 'bpm'), fact(p, 'length'), 'radio:' + k if k in there else 'festival/songs/%s/song.m4a' % k, k))
        f.write('}\n')


def add(ids):
    S = stations(); jobs = []
    for i in ids: n, k = map(int, i.split('/')); jobs.append((i, S[n][0], next(f for a, f, _ in S[n][1] if a == k)))
    os.makedirs(OUT, exist_ok=True)
    with ProcessPoolExecutor(6) as x:
        for line in x.map(add_one, jobs): print(line)
    listing()


def check():
    p = os.path.join(ROOT, 'songs', 'test_track', 'song.wav'); h = hear(p); bpm, first, r, s = beat_of(h); d = 60 / bpm; print('found %.3f a minute, beat at %.4f s (meant 120, a whole half second), steady %.3f, pulse %.2f, drift %s' % (bpm, first % d, r, s, drift(h, bpm, first))); b = bar_line(h, bpm, first); print('first bar', b, {k: len(chart(h, bpm, b, k)) for k in LEVELS})


if __name__ == '__main__':
    if sys.argv[1:2] == ['find']: find()
    elif sys.argv[1:2] == ['add'] and sys.argv[2:]: add(sys.argv[2:])
    elif sys.argv[1:2] == ['fill']: fill()
    elif sys.argv[1:2] == ['list']: listing()
    elif sys.argv[1:2] == ['names']: read_names(); listing()
    elif sys.argv[1:2] == ['check']: check()
    else: print(__doc__)
