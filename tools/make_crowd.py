"""Makes the crowd's sounds out of "Free Crowd Cheering Sounds" by Gregor Quendel (CC BY 4.0, see CREDITS.txt), from the zip in
third_party/crowd (not in the repository; get it at https://gregor-quendel.itch.io/free-crowd-cheering-sounds): scripts/festival/crowd/loop.m4a goes round and round under a song, cheer1..3.m4a are single cheers over it."""
import os, subprocess, zipfile
from pathlib import Path
import numpy as np
ROOT = Path(__file__).parent.parent; OUT = ROOT / 'scripts' / 'festival' / 'crowd'; OUT.mkdir(parents=True, exist_ok=True); R = 48000
FF = os.path.join(os.environ.get('LOCALAPPDATA', ''), 'Microsoft', 'WinGet', 'Links', 'ffmpeg.exe')
PACK = zipfile.ZipFile(ROOT / 'third_party' / 'crowd' / 'Free Crowd Cheering Sounds.zip')


def part(number, start, end):
    """Seconds start..end of one recording, by its number in the pack."""
    name = [n for n in PACK.namelist() if not n.startswith('__') and ' - %02d - ' % number in n][0]
    raw = subprocess.run([FF, '-v', 'error', '-i', 'pipe:0', '-ac', '2', '-ar', str(R), '-f', 'f32le', 'pipe:1'], input=PACK.read(name), capture_output=True, check=True).stdout
    return np.frombuffer(raw, '<f4').reshape(-1, 2)[int(start * R):int(end * R)].astype(float)


def level(y, seconds):
    """Evens out the slow swelling, so that no part of the loop sticks out."""
    n = int(seconds * R); k = np.hanning(n); k /= k.sum(); m = np.pad((y ** 2).mean(1), (n // 2, n - n // 2 - 1), mode='reflect')
    F = len(m) + n; return y / np.sqrt(np.maximum(np.fft.irfft(np.fft.rfft(m, F) * np.fft.rfft(k, F), F)[n - 1:n - 1 + len(y)], 1e-9))[:, None]


def save(name, y, rms):
    y = y * rms / np.sqrt((y ** 2).mean()); y = np.where(np.abs(y) > .6, np.sign(y) * (.6 + .35 * np.tanh((np.abs(y) - .6) / .35)), y)
    subprocess.run([FF, '-v', 'error', '-y', '-f', 'f32le', '-ar', str(R), '-ac', '2', '-i', 'pipe:0', '-c:a', 'aac_mf', '-b:a', '160k', str(OUT / name)], input=y.astype('<f4').tobytes(), check=True)
    print(name, '%.1f s' % (len(y) / R), 'loudness %.3f peak %.2f' % (np.sqrt((y ** 2).mean()), np.abs(y).max()), '%d KB' % ((OUT / name).stat().st_size // 1024))


# The loop: soft cheering from three recordings, each fading into the next and the last into the first
parts = [level(part(*p), 2.5) for p in ((5, 3, 18), (6, 2, 12), (7, 4, 19))]; X = 2 * R; total = sum(len(p) - X for p in parts); total = total // R * R
loop, at, up = np.zeros((total, 2)), 0, np.sin(np.linspace(0, np.pi / 2, X))[:, None]
for p in parts:
    p = p.copy(); p[:X] *= up; p[-X:] *= up[::-1]; i = (at + np.arange(len(p))) % total; np.add.at(loop, i, p); at += len(p) - X
save('loop.m4a', loop, .12)
# Cheers start when something happens: from where the recording is already swelling, not from its slow beginning
for name, p, fade_in, fade_out, rms in (('cheer1.m4a', (5, 7.5, 14.5), .35, 3.0, .11), ('cheer2.m4a', (3, 5.2, 13.5), .3, 3.5, .12), ('cheer3.m4a', (2, 4.0, 17.5), .25, 4.0, .12)):
    y = part(*p); a, b = int(fade_in * R), int(fade_out * R); y[:a] *= np.linspace(0, 1, a)[:, None] ** 1.5; y[-b:] *= np.cos(np.linspace(0, np.pi / 2, b))[:, None]; save(name, y, rms)
