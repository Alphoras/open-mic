"""Cuts the rig's copy of the test track, so a run reaches the end of the song quickly."""
import re, sys, wave
from pathlib import Path

scripts, seconds = Path(sys.argv[1]), float(sys.argv[2])
wav = scripts / "festival/songs/test_track/song.wav"
with wave.open(str(wav), "rb") as w:
    params, data = w.getparams(), w.readframes(int(w.getframerate() * seconds))
with wave.open(str(wav), "wb") as w:
    w.setparams(params)
    w.writeframes(data)
chart = scripts / "lib/festival_test_track.luau"
note = re.compile(r"\{ ([\d.]+), \d, [\d.]+ \}")
lines = chart.read_text(encoding="utf-8").splitlines(keepends=True)
kept = [l for l in lines if not (m := note.search(l)) or float(m[1]) < seconds - 3]
chart.write_text("".join(kept), encoding="utf-8")
