"""Low riffs on their own, to pick from: machines and fuzz guitars play one line. riffs.py OUT_FOLDER [NAME ...]

The hooks of 21d70b9b were too sweet: a kick on every beat, hats between, a tidy tune of the plain minor scale in question and answer, bright and on top.
So here: nothing to sing. The line is low, short (two bars) and dirty, leans on the flat second and the flat fifth, has holes and damped strokes; the kick goes with
the riff and never on all four; one root for the whole clip, no chord sequence; full from the first stroke."""
from __future__ import annotations

import sys
from multiprocessing import get_context
from pathlib import Path

import numpy as np

import bands
import races
from band import Room, name
from dataclasses import replace
from idioms import row
from play import RATE, pitch
from race import have
from tone import db, eq, tame

# note, ^ with a fifth, x damped, _ held, - silent; two bars. Drums: two bars, the second time round the other figure for the last bar
RIFFS = {
    "diesel": (98, "machine", "c2^ _ _ x c2 _ eb2 _ - - c2 _ gb2 f2 eb2 _", "c2^ _ _ x c2 _ eb2 _ - - - x bb2 _ g2 _",
               {"kick": "9..5.... ..9.6... 9..5.... ..9...7.", "rim": "........ 9....... ........ 9.......", "hat": "6.4.6.4. 6.4.6.4. 6.4.6.4. 6.4.6.44", "snare": "........ .....3.. ......3. .....4.4"}),
    "undertow": (108, "machine", "d2 _ x d2 _ x f2 _ d2 _ x x ab2 _ g2 f2", "d2 _ x d2 _ x f2 _ d2 _ c2 _ _ _ x x",
                 {"kick": "9..8..7. 9....... 9..8..7. 9.7.....", "rim": "....9... ....9... ....9... ....9...", "hat": "5355535. 53555355 5355535. 53555355", "tom4": "........ ..6....5 ........ ....6.67"}),
    "tar": (84, "kit", "c2^ _ _ _ _ _ db2^ _ c2^ _ _ _ - - - x", "c2^ _ _ _ _ _ eb2^ _ db2^ _ _ _ - - g2 gb2",
            {"kick": "9.....7. 9......5 9.....7. 9.....67", "rim": "........ ....9... ........ ....9...", "ride": "8...6... 8...6... 8...6... 8...6...", "snare": "........ ........ ........ .......5"}),
    "motor": (118, "machine", "e2 e2 _ e2 e2 _ g2 _ e2 e2 _ e2 bb2 _ a2 _", "e2 e2 _ e2 e2 _ g2 _ e2 e2 _ d2 _ _ _ _",
              {"kick": "9..79... ..79.... 9..79... ..7.9...", "rim": "........ 9....... ........ 9.......", "hat": "64646464 64646464 64646464 64646464", "bell": "........ ........ ........ ...6..6."}),
    "shimmer": (104, "kit", "d2^ _ x f2 _ x d2 _ x c3 _ x ab2 _ g2 _", "d2^ _ x f2 _ x d2 _ x c2 _ _ _ _ x x",
                {"kick": "9..8..8. .7..8... 9..8..8. .9......", "rim": "....9... ....9... ....9... ....9...", "ride": "7.5.7.5. 7.5.7.5. 7.5.7.5. 7.5.7.5.", "snare": ".......3 ..3....3 .......3 ..3..456"}),
    "ghost": (110, "kit", "c2 _ x c2 x x eb2 _ x x f2 _ gb2 _ f2 eb2", "c2 _ x c2 x x bb2 _ _ _ g2 _ _ _ - -",
              {"kick": "9..8.... ..9..7.. 9..8.... ..9.....", "rim": "....9... ....9... ....9... ....9...", "open": "7...7... 7...7... 7...7... 7...7...", "snare": "......34 .3.....3 ......34 .3.4.567"})}


TURNS = {                                                   # The second bar every fourth time: the way back to the beginning
    "diesel": "c2^ _ _ x bb2 _ g2 _ - - gb2 _ f2 _ eb2 db2", "undertow": "d2 _ x c3 _ x ab2 _ g2 _ f2 _ ab2 g2 f2 eb2", "tar": "c2^ _ _ _ _ _ gb2^ _ f2^ _ _ _ eb2^ _ db2^ _",
    "motor": "e2 e2 _ g2 _ _ a2 _ bb2 _ a2 g2 _ _ f2 _", "shimmer": "d2^ _ x f2 _ x ab2 _ x c3 _ ab2 g2 _ f2 eb2", "ghost": "c2 _ x eb2 x x f2 _ gb2 _ f2 _ eb2 _ db2 _"}
MACHINES = ("neon ",)                                       # "neon motor": the same riff without a guitar, as Neon Dust is played


def line(bars, start, strong=92, only=None):
    out, words = [], " ".join(bars).split()
    assert len(words) == 32, words
    for k, w in enumerate(words):
        if w in "_-":
            continue
        m = next((j for j in range(k + 1, 32) if words[j] != "_"), 32) - k
        t = start + k / 4 + (0.012 * np.sin(12.9 * k) if k % 16 else 0)
        if w == "x":
            out.append(f"{t:.3f}:{words[0].rstrip('^')}*0.18.!60")
            continue
        key = w.rstrip("^")
        out.append(f"{t:.3f}:{key}{'+' + name(pitch(key) + 7) if w[-1] == '^' else ''}*{m / 4 - 0.03:.2f}!{strong if k % 4 == 0 else strong - 10}")
    return " ".join(out)


def clip(n):
    alone = n.startswith(MACHINES)
    word = n.split()[-1]
    bpm, who, one, two, figure = RIFFS[word]
    who = "machine" if alone else who
    pair = lambda p: (one, TURNS[word] if p in (1, 3, 7) else two)
    fuzz, mach = races.BASES["races"], races.BASES["synth"]
    P = replace(mach, bpm=bpm)
    P.apart, P.tune_voices = True, mach.tune_voices
    bars = 17
    r = Room(P, f"riff {n}", P.bar * (bars + 2.5))
    size = int(P.bar * (bars + 2.5) * RATE)
    root = one.split()[0].rstrip("^")
    fifth = name(pitch(root) + 7)

    def at(x, to, mask=None):
        y = np.zeros((size, 2), np.float32)
        k = min(len(x), size)
        loud = np.abs(x[:k]).max(1)
        y[:k] = x[:k] * (db(to) / (np.sqrt((x[:k][loud > loud.max() * 0.03] ** 2).mean()) + 1e-9))
        if mask:                                            # Bars in which the part is quieter, and by how much
            g = np.interp(np.arange(size) / RATE / P.bar - 1, *zip(*mask))
            y *= db(g)[:, None].astype(np.float32)
        return y

    # Eight bars full, two in which toms and bass alone hammer the riff and grow, six with everything, one stroke
    whole = " ".join(line(pair(p), 8 * p) for p in range(8)) + f" 64:{root}+{fifth}*3.5!96"
    hits = [(t + 96 * p, k, v) for p in range(8) if p != 4 for k, x in figure.items() for t, v in row(x)]
    struck = [3 * k for k, w in enumerate(" ".join(pair(4)).split()) if w not in "_-x"]
    hits += [(384 + t, k, (0.6 if k == "tom4" else 0.75) + 0.3 * t / 96) for t in struck if t < 72 for k in ("tom4", "kick")]
    hits += [(384 + t, "snare", 0.25 + 0.3 * t / 96) for t in range(6, 72, 12)]
    hits += [(456 + 3 * k, d, 0.6 + 0.05 * k) for k, d in enumerate(("snare", "tom2", "tom2", "tom3", "snare", "tom3", "tom4", "tom4"))] + [(456, "kick", 0.9), (468, "kick", 0.9)]
    hits += [(t, "crash", 0.85) for t in (0, 480, 768)] + [(768, "kick", 1.0), (768, "tom4", 1.0)]
    if who == "kit":                                        # The cymbals of the large kit lie over everything
        hits = [(t, k, v * 0.8 if k in ("open", "ride", "crash") else v) for t, k, v in hits]
    drums = " ".join(f"{t}:{k}:{max(1, round(9 * v))}" for t, k, v in sorted(hits))
    kit = at((mach if who == "machine" else fuzz).phrases["drums3"][1](r, drums), -16)
    low = " ".join(line(pair(p), 8 * p) for p in range(8)) + f" 64:{root}*3.5!96"
    low = " ".join(f"{t.split(':')[0]}:{name(pitch(t.split(':')[1].split('*')[0].split('+')[0]) - 12)}*{t.split('*')[1]}" for t in low.split())
    bass = at((mach if alone else fuzz).phrases["bass3"][1](r, low), -19)
    kick = np.abs(eq(kit, ("low", 90))).mean(1)
    k = np.convolve(kick[::16], np.ones(180) / 180)[: len(kick[::16])]
    bass *= (1 - 0.45 * np.clip(np.interp(np.arange(size), np.arange(len(k)) * 16, k) / (np.percentile(k, 97) + 1e-9), 0, 1))[:, None].astype(np.float32)
    mix = kit + bass
    away = [(-1, 0), (7.95, 0), (8, -60), (9.9, -60), (10, 1), (30, 1)]
    if not alone:
        mix += at(fuzz.phrases["riff3"][1](r, whole), -17.5, away)
    # The machine plays the same line: dirty and at the written pitch, not an octave above
    x = r.strings(bands.sharp(), whole, "machine", feel=bands.STILL)
    x = bands.stereo(bands._even(bands.speaker(bands.fuzz(x, 24, 0.4, 0.15, low=60), "machine", 0.0, 1.4)))
    mix += at(eq(x, ("high", 60), ("bell", 700, 0.8, -4.0), ("low", 4200)), -17.5 if alone else -20, [(-1, 0), (7.95, 0), (8, -3), (10, 1), (10.1, 0), (30, 0)])
    pads = f"0:{root}*{4 * bars}!55 0:{fifth}*{4 * bars}!45"
    mix += at(bands.warm(r.strings(have("mach pads", lambda: bands.Pads(13, 0.9, 1.6, pulse=0.35, many=5)), pads, "pads"), "riff", 200, 1100, 4 * P.bar), -29, [(-1, 0), (7, 0), (9, 3), (10, 0), (30, 0)])
    if alone:                                               # What rings all the time in Neon Dust, on root, fifth and flat seventh
        ring = " ".join(f"{k / 4:.2f}:{name(pitch(root) + (12, 19, 24, 19, 22, 19, 24, 12)[k % 8])}*0.2!60" for k in range(256))
        mix += at(mach.phrases["ring"][1](r, ring), -29)
    a = int((P.bar - 0.05) * RATE)
    y = tame(mix[a:], 12)
    y = y[: int((P.bar * bars) * RATE)]
    fade = int(1.0 * RATE)
    y[-fade:] *= np.cos(np.linspace(0, np.pi / 2, fade))[:, None] ** 2
    return n, (y * (0.94 / np.abs(y).max())).astype(np.float32)


def main():
    import soundfile as sf
    folder = Path(sys.argv[1])
    folder.mkdir(parents=True, exist_ok=True)
    with get_context("fork").Pool(4) as pool:
        for n, y in pool.imap_unordered(clip, sys.argv[2:] or list(RIFFS)):
            sf.write(folder / f"{n}.wav", y, RATE)
            print(n, f"{len(y) / RATE:.0f} s, {20 * np.log10(np.sqrt((y ** 2).mean())):.1f} dB")


if __name__ == "__main__":
    import riffs
    riffs.main()
