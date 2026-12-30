"""Riffs and tunes of whole races (grind.py, races.py) against the music of the game, as alike.py does it: 0 = chance, 1 = a copy. alike_races.py motor diesel 1 ... ; from tools/own_music. Only measures, writes nothing of the game."""
import sys, os, re, glob; sys.path.insert(0, os.getcwd())
import numpy as np, alike, band, races, grind
from concurrent.futures import ProcessPoolExecutor
from play import pitch
M = os.path.expanduser("~/Projects/fuel-game/MUSIC/")
FILES = sorted(glob.glob(M + "*.wav"))
def init(S): alike.SONGS.extend(S)
def job(a):
    label, L = a; n, t, m, cp, *_ = alike.one((label, L, None)); gap = np.mean(cp) - np.mean(m)
    return (t - np.mean(m)) / max(.3, gap), t > max(m), gap, label
if __name__ == "__main__":
    jobs, seen = [], set()
    for w in sys.argv[1:]:
        P = grind.character(w) if w in grind.SHEETS else races.character(int(w))
        s = band.compose(P, f"{w} evening 1" if w in grind.SHEETS else f"race {w} evening 1", set()); q = 60 / P.bpm
        for _, x, *_ in s["phrases"]:
            if not (x.kind.startswith("riff") or x.kind in P.tune_voices): continue
            L = [(float(m[1]) * q, pitch(m[2]), float(m[3]) * q) for t in x.text.split() for m in [re.match(r"([\d.]+):([a-g]b?\d)(?:\+[a-g]b?\d)?\*([\d.]+?)(\.?)[^\d.].*", t)] if m and not (m[4] or float(m[3]) <= .2)]
            if len(L) < 6 or len({k for _, k, _ in L}) < 3: continue
            key = tuple((round(a / q * 4), k - L[0][1]) for a, k, _ in L)
            if key not in seen: seen.add(key); jobs.append((f"{w} {x.kind} {' '.join(str(k - L[0][1]) for _, k, _ in L)[:60]}", L))
    print(len(jobs), "lines,", len(FILES), "songs", flush=True)
    with ProcessPoolExecutor(4) as ex: S = list(ex.map(alike.read, FILES))
    with ProcessPoolExecutor(4, initializer=init, initargs=(S,)) as ex: r = sorted(ex.map(job, jobs), reverse=True)
    for w in sys.argv[1:]:
        v = [x for x in r if x[3].split()[0] == w]; print(f"{w}: {len(v)} lines, mean {np.mean([x[0] for x in v]):.2f}, above every shuffle {sum(x[1] for x in v)}")
        for x in v[:5]: print(f"   {x[0]:5.2f} {'above' if x[1] else '     '} room {x[2]:.2f}  {x[3]}")
