"""Makes a pack for the game out of a direction.   pack.py desert OUT.pack

The clips become 32 kHz ADPCM in the format of tools/build_procedural_music.py ("FPM2"), one tempo, one song. All of them may
sound together, as they stand on one drone; the engine chooses by hour, height, woods, snow, weather and speed. A direction with `SONGS`
has two of them, each with its tempo, and `fits` says what goes with what (tide.py)."""
from __future__ import annotations

import importlib
import sys
from concurrent.futures import ProcessPoolExecutor
from multiprocessing import get_context
from pathlib import Path

import numpy as np
from scipy import signal

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import build_procedural_music as B  # noqa: E402  Only its format and its encoder
import score  # noqa: E402
from tone import level  # noqa: E402

DAY, NIGHT, DAWN, HIGH, FOREST, STORM, SNOW = 1, 2, 4, 8, 16, 32, 64
MOODS = {"heat": DAY | DAWN, "neon": NIGHT | DAWN, "ridge": HIGH | SNOW | FOREST, "front": STORM}
PLACE = 4
LOUD = {score.PAD: -27.0, score.HARMONY: -23.0, score.BASS: -20.5, score.DRUMS: -22.0}
SONGS = ()


def one(which) -> np.ndarray:
    P, name = SONGS[which[0]], which[1]
    about = P.clips[name]
    x = P.circle(name) if about["layer"] == score.PAD else P.sound(name)
    x = level(x, LOUD[about["layer"]] + about.get("gain", 0.0) - (1.5 if about.get("solo") else 0.0))
    if about["layer"] == score.BASS:
        x = x.mean(1, keepdims=True)
    x = signal.resample_poly(x, 2, 3, axis=0)
    return B.limit(x[: len(x) // 64 * 64].astype(np.float32))


def build(module: str, out: Path) -> list:
    global SONGS
    direction = importlib.import_module(module)
    SONGS = getattr(direction, "SONGS", (direction.P,))
    every = [(i, n) for i, p in enumerate(SONGS) for n in p.clips]
    B.BPM = (SONGS[0].bpm, SONGS[-1].bpm)
    B.BAR = tuple(4 * 60 * B.RATE / b for b in B.BPM)
    with ProcessPoolExecutor(4, mp_context=get_context("fork")) as pool:
        sounds = list(pool.map(one, every))
    clips = []
    for (song, name), pcm in zip(every, sounds):
        a = SONGS[song].clips[name]
        mood = 0
        for m in a.get("moods", "").split():
            mood |= MOODS[m]
        low, high = a["energy"]
        pad = a["layer"] == score.PAD
        energy = 0 if pad or high <= 1 else (2 if low >= 3 else 1)
        clips.append(B.Clip(f"{module}_{name}", a["layer"], song, 0, 0, 0 if pad else a["bars"], "own", energy, mood,
                            bool(a.get("solo")) or pad, pcm=pcm))
    fits = getattr(direction, "fits", lambda a, b: True)
    size = B.write_pack(clips, np.array([[fits(a, b) for b in every] for a in every]), out, place=PLACE)
    print(f"{out}: {len(clips)} clips, {sum(len(c.pcm) for c in clips) / B.RATE / 60:.1f} min, {size / 2**20:.1f} MiB")
    return clips


if __name__ == "__main__":
    target = Path(sys.argv[2]).expanduser().resolve()
    if B.in_git(target):
        raise SystemExit("refused: finished packs stay outside git")
    build(sys.argv[1], target)
