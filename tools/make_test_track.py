"""Makes the test song and its chart: original music from plain synthesis, nothing sampled.

    python make_test_track.py            writes ../songs/test_track/song.wav and chart.luau

The song and the chart come from the same numbers, so every note is exactly on its sound.
"""
import wave
from pathlib import Path

import numpy as np

RATE = 48000
BPM = 120.0
BEAT = 60.0 / BPM
LEAD_IN = 1.0  # seconds of silence before beat 0
BARS = 32
OUT = Path(__file__).resolve().parent.parent / "songs" / "test_track"

rng = np.random.default_rng(6)
total = int((LEAD_IN + BARS * 4 * BEAT + 2.0) * RATE)
mix = np.zeros((total, 2))


def put(sound, beat, gain=1.0, pan=0.0):
    a = int(round((LEAD_IN + beat * BEAT) * RATE))
    n = min(len(sound), total - a)
    mix[a : a + n, 0] += sound[:n] * gain * min(1.0, 1.0 - pan)
    mix[a : a + n, 1] += sound[:n] * gain * min(1.0, 1.0 + pan)


def t_of(seconds):
    return np.arange(int(seconds * RATE)) / RATE


def hz(midi):
    return 440.0 * 2 ** ((midi - 69) / 12)


def kick():
    t = t_of(0.28)
    return np.sin(2 * np.pi * (48 * t + 9.0 * (1 - np.exp(-t * 32)))) * np.exp(-t * 13)


def clap():
    t = t_of(0.2)
    return np.diff(rng.standard_normal(len(t)), prepend=0) * np.exp(-t * 26) * 0.6


def hat():
    t = t_of(0.05)
    return np.diff(rng.standard_normal(len(t)), n=2, prepend=[0, 0]) * np.exp(-t * 90) * 0.25


def saw(freq, seconds, bright=9, decay=5.0):
    t = t_of(seconds)
    s = sum(np.sin(2 * np.pi * freq * k * t) / k for k in range(1, bright))
    return s * np.minimum(1, t / 0.004) * np.exp(-t * decay) * np.minimum(1, (seconds - t) / 0.01)


def pad(freqs, seconds):
    t = t_of(seconds)
    s = sum(np.sin(2 * np.pi * f * d * t) for f in freqs for d in (0.997, 1.0, 1.003))
    return s * np.minimum(1, t / 0.05) * np.minimum(1, (seconds - t) / 0.08) / 9


CHORDS = [(57, 60, 64), (53, 57, 60), (48, 55, 64), (55, 59, 62)]  # Am F C G
# lead riffs: (beat in the bar, note over the chord, beats long)
RIFFS = [
    [(0, 0, 1), (1, 1, 1), (2, 2, 1), (3, 1, 1)],
    [(0, 0, 0.5), (0.5, 1, 0.5), (1, 2, 1), (2, 1, 0.5), (2.5, 2, 0.5), (3, 0, 1)],
    [(0, 2, 2), (2, 1, 0.5), (2.5, 0, 0.5), (3, 2, 1)],
    [(0, 0, 0.5), (0.5, 2, 0.5), (1, 1, 0.5), (1.5, 2, 0.5), (2, 0, 0.5), (2.5, 1, 0.5), (3, 2, 1)],
]
notes = []  # beat, lane, beats held

for bar in range(BARS):
    chord = CHORDS[bar % 4]
    b0 = bar * 4
    section = bar // 8  # 0 intro, 1 verse, 2 build, 3 finale
    for b in range(4):
        put(kick(), b0 + b, 0.85)
        if section >= 1 and b % 2 == 1:
            put(clap(), b0 + b, 0.5)
        for h in (0.0, 0.5) if section < 3 else (0.0, 0.25, 0.5, 0.75):
            put(hat(), b0 + b + h, 0.5, 0.3)
        for e in (0.0, 0.5):
            if section >= 1:
                put(saw(hz(chord[0] - 24), 0.22, 7, 6), b0 + b + e, 0.24)
    put(pad([hz(n) for n in chord], 4 * BEAT), b0, 0.16 + 0.03 * section)
    riff = RIFFS[0] if section == 0 else RIFFS[(bar + section) % 4]
    for beat, step, length in riff:
        n = chord[step] + 12 + (12 if section == 3 and step == 2 else 0)
        put(saw(hz(n), max(0.2, length * BEAT), 10, 2.2 if length >= 2 else 5.0), b0 + beat, 0.2, -0.2)
        lane = (step + bar % 2) % 4 + 1
        notes.append((b0 + beat, lane, length * 0.9 if length >= 2 else 0))
        if section == 3 and beat == 0:
            notes.append((b0 + beat, lane % 4 + 1 if lane % 4 + 1 != lane else 1, 0))

mix = np.tanh(mix * 0.9)
mix *= 0.9 / np.abs(mix).max()
OUT.mkdir(parents=True, exist_ok=True)
with wave.open(str(OUT / "song.wav"), "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(RATE)
    w.writeframes((mix * 32767).astype("<i2").tobytes())

lines = [
    "-- Made by tools/make_test_track.py. Times are seconds into song.wav.",
    "return {",
    '    title = "Test Track",',
    f"    bpm = {BPM:g},",
    f"    first_beat = {LEAD_IN:g},",
    f"    length = {total / RATE:.3f},",
    "    lanes = 4,",
    "    -- time, lane, seconds held (0 = tap)",
    "    notes = {",
]
for beat, lane, held in sorted(notes):
    lines.append(f"        {{ {LEAD_IN + beat * BEAT:.4f}, {lane}, {held * BEAT:.3f} }},")
lines += ["    },", "}", ""]
(OUT / "chart.luau").write_text("\n".join(lines), encoding="utf-8", newline="\n")
print(f"{len(notes)} notes, {total / RATE:.1f} s, {BPM:g} bpm -> {OUT}")
