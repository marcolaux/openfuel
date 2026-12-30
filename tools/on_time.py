#!/usr/bin/env python3
"""How many pictures of a console race are on time (at most two blanks of 1/60 s on the screen), and how many would be if something were cheaper.

  tools/on_time.py RUN...                                   RUN: the folder of a run (perf_*.csv, log.txt) or a csv
  tools/on_time.py --cpu 1 --gpu 2 RUN...                   what if: so many ms less (negative: more)
  tools/on_time.py --submit 5 RUN...                        what if: so many us less a draw on the submit thread
  tools/on_time.py --test

The csv is replayed: the processor makes a picture in `cpu`, then the chip draws it in `gpu` (it may begin LEAD ms before the
processor is through), then it waits for its blank, two after the picture before. The processor may be PENDING pictures ahead of
the screen. `console` is what the game counted itself (PERFSHOWN in log.txt); compare it with `model` before you believe a what-if.
Limits: a real saving can be spent by the automatic resolution; `gpu` of a run with vsync can hold a wait for the screen;
`--submit` counts only against the wait `join`, and nothing where the submit thread was not waited for.
"""
import argparse, csv, glob, math, os, re

BLANK = 1000.0 / 59.94
PENDING = 2   # both chosen on eight races driven on the console
LEAD = 10.0


def replay(cpu, gpu):
    """Blanks each picture but the last stays on the screen."""
    flips, chip, ready = [], 0.0, 0.0
    for i, (c, g) in enumerate(zip(cpu, gpu)):
        ready = max(ready, flips[i - PENDING] if i >= PENDING else 0.0) + c
        chip = max(chip, ready - LEAD) + g
        earliest = max(chip, flips[-1] + 2.0 * BLANK) if flips else chip
        flips.append(math.ceil(earliest / BLANK - 1e-4) * BLANK)
    return [round((b - a) / BLANK) for a, b in zip(flips, flips[1:])]


def on_time(cpu, gpu):
    shown = replay(cpu, gpu)
    return 100.0 * sum(s <= 2 for s in shown) / max(1, len(shown))


def read(path):
    rows = []
    with open(path) as f:
        for r in csv.DictReader(f):
            try:
                v = {k: float(r[k]) for k in ('cpu', 'gpu', 'join', 'draws')}
            except (KeyError, TypeError, ValueError):
                continue
            if v['draws'] > 100 and v['cpu'] < 100000 and v['gpu'] > 0:
                rows.append(v)
    return rows


def counted(folder, name):
    """On time by the game's own count, None without the line."""
    try:
        log = open(os.path.join(folder, 'log.txt'), errors='replace').read()
    except OSError:
        return None
    m = re.findall(r'PERFSHOWN %s pictures by 1/60 s on the screen: (.*?) longest' % re.escape(name), log)
    if not m:
        return None
    n = {int(a): int(b) for a, b in re.findall(r'(\d)\+?:(\d+)', m[-1])}
    return 100.0 * (n.get(1, 0) + n.get(2, 0)) / max(1, sum(n.values()))


def test():
    even = [33.0] * 600
    assert on_time([20.0] * 600, even) == 100.0
    # 1.6 ms over the two blanks: the delay adds up to a blank about every tenth picture
    slow = on_time([20.0] * 600, [2 * BLANK + BLANK / 10] * 600)
    assert 89.0 < slow < 91.0, slow
    assert on_time([20.0] * 600, [36.0 if i % 40 == 0 else 30.0 for i in range(600)]) > 99.0  # one slow picture hides
    assert on_time([2 * BLANK + BLANK / 10] * 600, [25.0] * 600) < 92.0  # the processor alone can do it, too
    print('on_time: ok')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('runs', nargs='*')
    ap.add_argument('--cpu', type=float, default=0.0)
    ap.add_argument('--gpu', type=float, default=0.0)
    ap.add_argument('--submit', type=float, default=0.0)
    ap.add_argument('--test', action='store_true')
    a = ap.parse_args()
    if a.test:
        return test()
    if not a.runs:
        ap.error('no run given')
    asked = a.cpu or a.gpu or a.submit
    print(f"{'run':34s} {'pictures':>8s} {'cpu':>6s} {'gpu':>6s} {'console':>8s} {'model':>6s}" + ('  what if' if asked else ''))
    for run in a.runs:
        for path in sorted(glob.glob(os.path.join(run, 'perf_*.csv'))) if os.path.isdir(run) else [run]:
            rows = read(path)
            if len(rows) < 100:
                continue
            name = os.path.basename(path)[5:-4]
            cpu, gpu = [r['cpu'] / 1000 for r in rows], [r['gpu'] / 1000 for r in rows]
            real = counted(os.path.dirname(path), name)
            line = (f"{os.path.basename(os.path.dirname(os.path.abspath(path))) + '/' + name:34s} {len(rows):8d} {sum(cpu) / len(cpu):6.1f} "
                    f"{sum(gpu) / len(gpu):6.1f} {'-' if real is None else format(real, '.1f'):>8s} {on_time(cpu, gpu):6.1f}")
            if asked:
                less = [c - a.cpu - min(r['join'], a.submit * r['draws']) / 1000 for c, r in zip(cpu, rows)]
                line += f"  {on_time(less, [g - a.gpu for g in gpu]):6.1f}"
            print(line)


if __name__ == '__main__':
    main()
