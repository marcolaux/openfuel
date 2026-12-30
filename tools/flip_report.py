#!/usr/bin/env python3
"""What each switch costs or saves, from two drives of a race in which the switches changed all the time (line `flip` of a pose list).

  tools/flip_report.py PHASE0 PHASE1 [--drop N]             a perf_*.csv each, or the folder of a run with one such file
  tools/flip_report.py --test

Pictures of the two drives at the same place (the same gate count, the same CELL metres) are compared. There the switches stood
opposite, so whatever the place costs is gone, and so is what two switches do only together. The first DROP pictures after a change or a stop are left out: `gpu`, `submit` and
`join` belong to a picture before, the shadow map is kept for some pictures, and the change itself waits for the submit thread.
Printed is the second value less the first, in ms, and the range +- that holds 19 times in 20, from leaving out one part of
the race after the other. In brackets: smaller than its range, so not shown. `nothing` changes nothing: what stands there is the
error of the method. Each number is the switch's effect with the others on half of the time; one that needs another belongs with it: a+b.
"""
import argparse, csv, glob, math, os, random, sys

CELL = 20.0
DROP = 12
BLOCK = 4     # stretches that are left out together
WHAT = ['gpu', 'cpu', 'submit', 'join', 'p:jobwait', 'plantjob']


def t95(free):
    return 1.96 + 2.4 / free + 6.0 / free ** 2 if free > 1 else 12.7


def find(path):
    if not os.path.isdir(path):
        return path
    files = glob.glob(os.path.join(path, 'perf_*.csv'))
    if len(files) != 1:
        sys.exit(f'{path}: {len(files)} files perf_*.csv, name one')
    return files[0]


def read(path):
    with open(path) as f:
        rows = list(csv.DictReader(f))
    column = next((k for k in (rows[0] if rows else {}) if k and k.startswith('flip:')), None)
    if not column:
        sys.exit(f'{path}: no column flip:, the drive had no line `flip`')
    out = []
    for r in rows:
        try:
            v = {k: float(r[k]) / 1000.0 for k in WHAT}
            v.update(bits=int(r[column]), x=float(r['x']), z=float(r['z']), gates=int(r['gates']), res=int(r['res']),
                     made=float(r['shaderload']) + float(r['shadermake']))
        except (KeyError, TypeError, ValueError):
            continue
        out.append(v)
    return column[5:].split(';'), out


def cells(rows, drop):
    """Place -> its pictures; every picture also knows its stretch."""
    out, stretch, since, left = {}, 0, drop, 0
    for i, r in enumerate(rows):
        if i and r['bits'] != rows[i - 1]['bits']:
            stretch, since = stretch + 1, 0
        if r['made'] > 0 or r['cpu'] > 100:   # a program was made or something loaded: the pictures behind it catch up
            since = 0
        since += 1
        if since <= drop or r['gpu'] <= 0:
            left += 1
            continue
        out.setdefault((r['gates'], math.floor(r['x'] / CELL), math.floor(r['z'] / CELL)), []).append((stretch, r))
    return out, left, stretch + 1


def solve(a, b):
    """a x = b, None if a has no inverse."""
    n = len(b)
    m = [list(a[i]) + [b[i]] for i in range(n)]
    for i in range(n):
        p = max(range(i, n), key=lambda k: abs(m[k][i]))
        if abs(m[p][i]) < 1e-6:
            return None
        m[i], m[p] = m[p], m[i]
        for k in range(n):
            if k != i:
                f = m[k][i] / m[i][i]
                m[k] = [u - f * v for u, v in zip(m[k], m[i])]
    return [m[i][n] / m[i][i] for i in range(n)]


def report(names, one, two, drop=DROP):
    """{what: [(effect, range) for each switch]}, or None, and a line about the data."""
    a, left_a, count_a = cells(one, drop)
    b, left_b, count_b = cells(two, drop)
    both = sorted(set(a) & set(b), key=lambda k: a[k][0][0])
    n = len(names) + 1
    blocks = {}   # block -> (sums of x x', for each `what` the sums of x y)
    pictures = 0
    for k in both:
        p, q = a[k], b[k]
        w = 1.0 / (1.0 / len(p) + 1.0 / len(q))
        mean = lambda rows, f: sum(f(r) for _, r in rows) / len(rows)
        x = [mean(p, lambda r: r['bits'] >> i & 1) - mean(q, lambda r: r['bits'] >> i & 1) for i in range(len(names))] + [1.0]
        xx, xy = blocks.setdefault(p[0][0] // BLOCK, ([[0.0] * n for _ in range(n)], {what: [0.0] * n for what in WHAT}))
        for i in range(n):
            for j in range(n):
                xx[i][j] += w * x[i] * x[j]
        for what in WHAT:
            d = mean(p, lambda r: r[what]) - mean(q, lambda r: r[what])
            for i in range(n):
                xy[what][i] += w * x[i] * d
        pictures += len(p) + len(q)
    line = (f'{len(one)} and {len(two)} pictures, {left_a + left_b} left out after a change or as spoilt; {pictures} at {len(both)} places of both drives; '
            f'{count_a} and {count_b} stretches')
    keys = sorted(blocks)
    if len(keys) < 4:
        return None, line
    whole = [[sum(blocks[k][0][i][j] for k in keys) for j in range(n)] for i in range(n)]
    out = {}
    for what in WHAT:
        right = [sum(blocks[k][1][what][i] for k in keys) for i in range(n)]
        best = solve(whole, right)
        less = [solve([[whole[i][j] - blocks[k][0][i][j] for j in range(n)] for i in range(n)],
                      [right[i] - blocks[k][1][what][i] for i in range(n)]) for k in keys]
        if best is None or None in less:
            return None, line
        g = len(keys)
        out[what] = []
        for i in range(n - 1):
            m = sum(v[i] for v in less) / g
            out[what].append((best[i], t95(g - 1) * math.sqrt((g - 1) / g * sum((v[i] - m) ** 2 for v in less))))
    return out, line


def show(names, one, two, drop):
    out, line = report(names, one, two, drop)
    print(line)
    for rows in (one, two):
        if len({r['res'] for r in rows}) > 1:
            print('WARNING: the resolution changed during a drive, it hides what the chip saves: set autores 0 and a fixed resstep')
            break
    if out is None:
        print('Too short: not every switch can be told from the others')
        return 1
    print(f"{'ms, second value less first':34s}" + ''.join(f'{w:>17s}' for w in WHAT))
    for i, name in enumerate(names):
        text = ''
        for what in WHAT:
            v, r = out[what][i]
            text += f"{(f'{v:+.2f} +-{r:.2f}' if abs(v) > r else f'({v:+.2f} +-{r:.2f})'):>17s}"
        print(f'{name:34s}{text}')
    print('( ) smaller than its range: not shown by these drives. One value in 20 gets out of its range by chance.')
    return 0


def test():
    rnd = random.Random(5)
    names = ['a=0/1', 'b=0/1', 'c=0/1', 'nothing=0/1']
    effect = [(-2.0, 0.0), (0.0, 1.0), (0.4, 0.0), (0.0, 0.0)]   # on cpu, on gpu

    def drive(phase, pace):
        rows, at, odd = [], 0.0, 0.0
        while at < 12000.0:
            stretch = int(at / 60.0)
            bits = sum(((bin(stretch % 8 & i + 1).count('1') + phase) & 1) << i for i in range(4))
            odd = 0.95 * odd + rnd.gauss(0.0, 0.2)       # neighbours are alike
            on = [bits >> i & 1 for i in range(4)]
            cpu = 25.0 + 6.0 * math.sin(at / 700.0) + odd + 0.5 * phase + sum(e[0] * o for e, o in zip(effect, on)) + 1.0 * on[0] * on[1]
            gpu = 30.0 + 4.0 * math.cos(at / 900.0) + odd + sum(e[1] * o for e, o in zip(effect, on))
            rows.append(dict(bits=bits, x=at, z=0.0, gates=0, res=75, made=0.0, gpu=gpu, cpu=cpu, submit=15.0, join=2.0,
                             **{'p:jobwait': 0.5, 'plantjob': 9.0 - 2.2 * on[0]}))
            at += pace
        return rows

    one, two = drive(0, 0.67), drive(1, 0.70)
    out, _ = report(names, one, two)
    want = {'cpu': [-1.5, 0.5, 0.4, 0.0], 'gpu': [0.0, 1.0, 0.0, 0.0]}   # half of what a and b do only together goes to each
    for what, values in want.items():
        for (v, r), w in zip(out[what], values):
            assert abs(v - w) < 0.35 and 0.02 < r < 0.6, (what, v, r, w)
    assert abs(out['plantjob'][0][0] + 2.2) < 1e-6 and abs(out['plantjob'][3][0]) < 1e-6
    assert abs(out['cpu'][0][0]) > out['cpu'][0][1] and abs(out['gpu'][3][0]) < out['gpu'][3][1]
    assert report(names, one[:300], two[:300])[0] is None
    print('flip_report: ok')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('drives', nargs='*')
    ap.add_argument('--drop', type=int, default=DROP)
    ap.add_argument('--test', action='store_true')
    a = ap.parse_args()
    if a.test:
        return test()
    if len(a.drives) != 2:
        ap.error('two drives, phase 0 and phase 1')
    (names, one), (other, two) = (read(find(p)) for p in a.drives)
    if names != other:
        sys.exit('the two drives had different switches')
    if one and two and (one[0]['bits'] ^ two[0]['bits']) != (1 << len(names)) - 1:
        sys.exit('the two drives had the same phase, or do not begin alike')
    return show(names, one, two, a.drop)


if __name__ == '__main__':
    sys.exit(main())
