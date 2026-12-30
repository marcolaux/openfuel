#!/usr/bin/env python3
"""survey_shaders.py - run hlsl2cg.py over the pruned FUEL shader request set and summarise.

Request set: fuel-tools/shaderlib/effective.json (the pruned set of effective.py: programs.tsv with defines
the source never tests dropped), or, with --recompute, effective.py is run again against the game sources.
Output files go to a scratch directory outside every repository (default $TMPDIR/fuel-shader-survey); the
game's sources are only read. The survey checks ONE thing: that every construct met in the reachable code has a
translation rule or is passed through as an intrinsic/type that Cg also has. It does not compile anything.

  python3 tools/survey_shaders.py [--out DIR] [--limit N] [-j N] [--tools-dir DIR] [--src-dir DIR]
"""
import os, sys, re, json, time, zlib, hashlib, argparse, tempfile, collections
from multiprocessing import Pool

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import hlsl2cg  # noqa: E402

_ARGS = {}


def init(src_dir, out_dir):
    _ARGS['src'] = src_dir
    _ARGS['out'] = out_dir


def canon(defs):
    return '#'.join(sorted(defs, key=str.lower))


def work(req):
    stage, f, e, defs = req
    try:
        tr = hlsl2cg.translate(f, e, stage.lower(), defs, _ARGS['src'])
    except hlsl2cg.TranslateError as ex:
        return (req, False, str(ex), {}, {}, None, 0)
    except Exception as ex:      # a bug in the translator is a failed request, reported as such
        return (req, False, 'INTERNAL %s: %s' % (type(ex).__name__, ex), {}, {}, None, 0)
    crc = zlib.crc32(canon(defs).encode())
    name = '%s#%08x.%s.cg' % (os.path.splitext(f)[0] + '#' + e, crc, 'vp' if stage == 'VS' else 'fp')
    with open(os.path.join(_ARGS['out'], name), 'w') as fh:
        fh.write(tr.text)
    h = hashlib.sha1(tr.text.split('\n', 2)[2].encode()).hexdigest()
    return (req, True, '', dict(tr.stats), dict(tr.unhandled), h, len(tr.text), len(tr.manifest['samplers']),
            tr.manifest.get('colorTargets', 1) if stage == 'PS' else 0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out')
    ap.add_argument('--limit', type=int)
    ap.add_argument('-j', type=int, default=os.cpu_count() or 4)
    ap.add_argument('--tools-dir', default=os.path.expanduser('~/projects/fuel-tools'))
    ap.add_argument('--src-dir', default=hlsl2cg.DEFAULT_SRC)
    ap.add_argument('--recompute', action='store_true')
    a = ap.parse_args()
    out = a.out or os.path.join(os.environ.get('TMPDIR') or tempfile.gettempdir(), 'fuel-shader-survey')
    out = os.path.abspath(out)
    for repo in ('fuel-vita', 'fuel-tools', 'fuel-game', 'FUELDecompilation'):
        if os.path.join(os.path.expanduser('~/projects'), repo) in out + os.sep:
            sys.exit('refusing to write translated output inside a repository: ' + out)
    os.makedirs(out, exist_ok=True)
    sl = os.path.join(a.tools_dir, 'shaderlib')
    if a.recompute:
        sys.path.insert(0, sl)
        import effective
        eff = effective.effective(effective.tested_defines(a.src_dir))
    else:
        eff = json.load(open(os.path.join(sl, 'effective.json')))
    reqs = [(st, f, e, tuple(d)) for st in ('VS', 'PS') for f, e, d in eff[st]]
    raw = sum(1 for l in open(os.path.join(sl, 'programs.tsv')).read().split('\n')[1:] if l)
    if a.limit:
        reqs = reqs[:a.limit]
    t0 = time.time()
    with Pool(a.j, initializer=init, initargs=(a.src_dir, out)) as pool:
        results = pool.map(work, reqs, chunksize=8)
    dt = time.time() - t0

    ok = [r for r in results if r[1]]
    bad = [r for r in results if not r[1]]
    census = collections.defaultdict(collections.Counter)    # category -> name -> total occurrences
    users = collections.defaultdict(collections.Counter)     # category -> name -> requests
    unh = collections.Counter()
    unh_req = collections.Counter()
    per_stage = {'VS': set(), 'PS': set()}
    sizes = collections.defaultdict(list)
    nsamp = collections.Counter()
    mrt = 0
    for r in ok:
        req, _, _, stats, unhandled, h, size, ns, nct = r
        st = req[0]
        per_stage[st].add(h)
        sizes[st].append(size)
        nsamp[ns] += 1
        if nct > 1:
            mrt += 1
        for k, v in stats.items():
            cat, _, name = k.partition(':')
            census[cat][name] += v
            users[cat][name] += 1
        for k, v in unhandled.items():
            unh[k] += v
            unh_req[k] += 1
    reasons = collections.Counter(re.sub(r'\d+', 'N', r[2]) for r in bad)

    P = print
    P('scratch output: %s' % out)
    P('request set: %s (raw programs.tsv rows: %d)' % ('recomputed' if a.recompute else 'effective.json', raw))
    P('requests: %d  (VS %d, PS %d)' % (len(results), sum(1 for r in results if r[0][0] == 'VS'),
                                         sum(1 for r in results if r[0][0] == 'PS')))
    P('translated: %d   failed: %d   (%.0f s, %d workers)' % (len(ok), len(bad), dt, a.j))
    for rs, n in reasons.most_common():
        P('  fail x%d: %s' % (n, rs))
    for r in bad[:10]:
        P('    e.g. %s:%s [%s] defs=%s -> %s' % (r[0][1], r[0][2], r[0][0], '#'.join(r[0][3]), r[2][:100]))
    P('distinct translated programs (hash of Cg text): VS %d, PS %d' % (len(per_stage['VS']), len(per_stage['PS'])))
    for st in ('VS', 'PS'):
        s = sorted(sizes[st])
        if s:
            P('Cg text size %s: min %d, median %d, max %d bytes' % (st, s[0], s[len(s) // 2], s[-1]))
    P('samplers per request (count of requests): %s' % dict(sorted(nsamp.items())))
    P('requests with more than one colour output (MRT): %d' % mrt)
    P('')
    P('=== constructs met (total occurrences / requests using it) ===')
    for cat in sorted(census):
        P('-- %s' % cat)
        for name, n in census[cat].most_common():
            P('   %-58s %9d  %6d' % (name, n, users[cat][name]))
    P('')
    P('=== NOT handled / no clean equivalent (total occurrences / requests) ===')
    if not unh:
        P('   (none recorded)')
    for k, n in unh.most_common():
        P('   %-70s %6d  %6d' % (k, n, unh_req[k]))
    # intrinsics/types that Cg has under the same name but that are only ASSUMED to exist on the Vita profile
    P('')
    P('=== names passed through unchanged (exist in the Cg standard library; UNVERIFIED on SceShaccCg) ===')
    P('   ' + ', '.join(sorted(census['intrinsic'])))
    json.dump({'failed': [(r[0], r[2]) for r in bad]}, open(os.path.join(out, 'failures.json'), 'w'))


if __name__ == '__main__':
    main()
