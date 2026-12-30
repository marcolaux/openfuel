#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "scipy", "soundfile", "matplotlib"]
# ///
"""Measures renders of tools/procedural_music.sh against the two songs of the game they are made of.

  python3 tools/procedural_music_review.py RENDER.wav ... [--game-dir DIR]

Every number of a render stands next to the same number of freeride.wav and MENU.wav, so "as in the game" has a range:
  loud    loudness (dBFS RMS, 3 s) at the 10th, 50th and 90th percentile
  bright  middle of the spectrum (Hz)
  clash   how much sounds a semitone apart at the same time (median, 95th percentile of 2 s windows)
  clicks  sudden steps in the wave that neither the seconds around them nor the songs have, per minute
  holes   silences of more than 0.5 s, per minute
  jumps   level steps of more than 12 dB between one 0.25 s and the next, per minute
  again   (from the .tsv) part of the time in which the same clips at the same bars sound together a second time
A picture RENDER.png shows spectrum, loudness and which clip plays when.
"""
from __future__ import annotations

import os
import shutil
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

try:
    import numpy as np
    import soundfile as sf
    from scipy import signal
except ImportError:
    uv = shutil.which("uv") or "/opt/homebrew/bin/uv"
    if os.path.exists(uv) and os.environ.get("FUEL_PROC_UV_REEXEC") != "1":
        os.execve(uv, [uv, "run", "--script", *sys.argv], dict(os.environ, FUEL_PROC_UV_REEXEC="1"))
    raise SystemExit("needs `uv`, or numpy, scipy, soundfile and matplotlib")


def load(path):
    x, rate = sf.read(path, dtype="float32", always_2d=True)
    if rate != 32000:
        x = signal.resample_poly(x, 32000 // 100, rate // 100, axis=0)
    return x


def db(p):
    return 10 * np.log10(p + 1e-10)


def find_clicks(mono):
    """Seconds at which the top of the spectrum jumps for half a millisecond."""
    e = signal.sosfilt(signal.butter(4, 9000, "highpass", fs=32000, output="sos"), mono) ** 2
    short = signal.convolve(e, np.ones(16) / 16, "same")
    around = signal.convolve(e, np.ones(3200) / 3200, "same")
    hit = np.flatnonzero(short > 60 * around + 1e-6)
    return hit[np.diff(hit, prepend=-10 ** 6) > 1600] / 32000


def measure(path):
    x = load(path)
    if events(path) is not None:
        x = x[: -64000]  # The renderer fades the last two seconds
    mono = x.mean(1)
    sr, minutes = 32000, len(x) / 32000 / 60
    p3 = np.array([np.mean(x[i: i + 3 * sr] ** 2) for i in range(0, len(x) - 3 * sr, sr)])
    p3 = p3[p3 > 1e-7]
    q = np.array([np.mean(x[i: i + 8000] ** 2) for i in range(0, len(x) - 8000, 8000)])
    f, _, s = signal.stft(mono, sr, nperseg=4096, noverlap=2048)
    power = np.abs(s) ** 2
    bright = float((f[:, None] * power).sum() / power.sum())
    # Clash
    n = 2 * sr
    freq = np.fft.rfftfreq(1 << 17, 1 / sr)
    keep = (freq > 100) & (freq < 1800)
    midi = 69 + 12 * np.log2(freq[keep] / 440)
    near = np.round(midi).astype(int)
    weight = np.exp(-(((midi - near) / 0.3) ** 2)) / freq[keep]
    clash = []
    for i in range(0, len(mono) - n, n):
        spec = np.abs(np.fft.rfft(mono[i: i + n] * np.hanning(n), 1 << 17))[keep] ** 2
        if spec.sum() < 1:
            continue
        note = np.sqrt(np.bincount(near - near.min(), spec * weight))
        note /= np.linalg.norm(note) + 1e-9
        clash.append(float((note[1:] * note[:-1]).sum()))
    clicks = len(find_clicks(mono))
    silent = np.convolve(q < 1e-6, np.ones(2), "valid") >= 2
    holes = int(np.sum(np.diff(silent.astype(int)) == 1))
    jumps = int(np.sum(np.abs(np.diff(db(q))) > 12))
    return dict(loud=[round(float(np.percentile(db(p3), k)), 1) for k in (10, 50, 90)], bright=round(bright),
                clash=[round(float(np.percentile(clash, k)), 3) for k in (50, 95)], clicks=round(clicks / minutes, 2),
                holes=round(holes / minutes, 2), jumps=round(jumps / minutes, 1)), again(path, len(x) / sr)


def events(path):
    log = Path(path).with_suffix(".tsv")
    if not log.is_file():
        return None
    return [line.split("\t") for line in log.read_text().splitlines()[1:]]


def again(path, seconds):
    ev = events(path)
    if ev is None:
        return None
    state, spans, last = {}, [], 0.0
    for t, what, value, bar, _ in ev + [[str(seconds), "end", "", "0", ""]]:
        t = float(t)
        if t > last:
            spans.append((last, t, dict(state)))
            last = t
        state[what] = (value, int(bar), t)
    seen, twice, total = set(), 0.0, 0.0
    for a, b, s in spans:
        for t in np.arange(a, b, 2.0):
            key = tuple((k, s[k][0], int((t - s[k][2]) // 2), s[k][1]) for k in ("harmony", "bass", "drums")
                        if k in s and s[k][0] != "-")
            total += 2
            if len(key) >= 2:
                twice += 2 if key in seen else 0
                seen.add(key)
    return round(twice / max(total, 1), 2)


def picture(path):
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    x = load(path)
    seconds = len(x) / 32000
    fig, ax = plt.subplots(3, 1, figsize=(22, 11), sharex=True, gridspec_kw=dict(height_ratios=[4, 1.2, 2.2]))
    f, t, s = signal.stft(x.mean(1), 32000, nperseg=8192, noverlap=0)
    ax[0].pcolormesh(t, f[4:3000], db(np.abs(s[4:3000]) ** 2), vmin=-95, vmax=-30, cmap="magma", shading="nearest")
    ax[0].set_yscale("log")
    ax[0].set_ylim(40, 11000)
    ax[0].set_ylabel("Hz")
    q = db(np.array([np.mean(x[i: i + 8000] ** 2) for i in range(0, len(x) - 8000, 8000)]))
    ax[1].plot(np.arange(len(q)) / 4, q, lw=0.8)
    ax[1].set_ylim(-60, -5)
    ax[1].set_ylabel("dBFS")
    names = ["drums", "bass", "harmony", "pad"]
    begun = {}
    for at, what, value, bar, _ in (events(path) or []) + [[str(seconds), n, "-", "0", ""] for n in names]:
        if what in names:
            if what in begun and begun[what][1] != "-":
                a, clip, b = begun[what]
                ax[2].barh(names.index(what), float(at) - a, left=a, color=plt.cm.tab20(hash_(clip)), edgecolor="k")
                ax[2].text(a, names.index(what), f" {clip.replace('free_', '').replace('burn_', 'B:')} {b}", fontsize=6, rotation=35, va="center")
            begun[what] = (float(at), value, bar)
        elif what == "section":
            ax[2].axvline(float(at), color="r")
    ax[2].set_yticks(range(4), names)
    ax[2].set_xlim(0, seconds)
    plt.tight_layout()
    plt.savefig(Path(path).with_suffix(".png"), dpi=70)


def hash_(name):
    import zlib
    return (zlib.crc32(name.encode()) % 20) / 20


def main():
    args = sys.argv[1:]
    game = Path.home() / "Projects/fuel-game"
    if "--game-dir" in args:
        i = args.index("--game-dir")
        game = Path(args[i + 1])
        del args[i: i + 2]
    if not args or args[0].startswith("-"):
        print(__doc__)
        return 2
    songs = [game / "MUSIC/freeride.wav", game / "MUSIC/MENU.wav"]
    files = [str(p) for p in songs if p.is_file()] + args
    with ProcessPoolExecutor(4) as pool:
        drawn = [pool.submit(picture, a) for a in args]
        for path, (m, r) in zip(files, pool.map(measure, files)):
            print(f"{Path(path).stem:22s}", " ".join(f"{k} {'/'.join(map(str, v)) if isinstance(v, list) else v}" for k, v in m.items()),
                  "" if r is None else f"again {r}", flush=True)
        for d in drawn:
            d.result()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
