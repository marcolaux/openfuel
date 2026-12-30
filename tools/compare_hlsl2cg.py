#!/usr/bin/env python3
"""compare_hlsl2cg.py - compare the C++ translator (src/hlsl2cg, via tests/hlsl2cg_host.cpp) with tools/hlsl2cg.py.

  python3 tools/compare_hlsl2cg.py [--work DIR] [--limit N] [--show N] [-j N] [--tools-dir DIR] [--src-dir DIR] [--no-build]

Enumerates the programs exactly as survey_shaders.py / cg_batch.py do (effective.json of fuel-tools/shaderlib: every
(stage, file, entry, defines) request; distinct texts = one per (stage, sha1 of the text after the 2-line header), first
by file name as cg_batch's generate()), translates every request with the Python translator and with the host build of
the C++ translator, and compares byte for byte: the Cg text, the error text of failed requests, and (extra) the manifest
and `unhandled` diagnostics. Prints the counts and the first differences. Output goes to WORK (default
~/projects/vita3k/runs/hlsl2cg_compare; refused inside any repository); game files are only read.
"""
import os, sys, json, zlib, time, difflib, hashlib, argparse, subprocess
from multiprocessing import Pool

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
HOME = os.path.expanduser('~')
sys.path.insert(0, HERE)
import hlsl2cg  # noqa: E402

_A = {}


def init(src, out):
    _A['src'], _A['out'] = src, out


def canon(defs):
    return '#'.join(sorted(defs, key=str.lower))


def work(job):
    rid, (stage, f, e, defs) = job
    base = os.path.join(_A['out'], rid)
    try:
        tr = hlsl2cg.translate(f, e, stage.lower(), defs, _A['src'])
    except hlsl2cg.TranslateError as ex:
        open(base + '.err', 'w').write(str(ex))
        return rid, False
    except Exception as ex:
        open(base + '.err', 'w').write('INTERNAL %s: %s' % (type(ex).__name__, ex))
        return rid, False
    open(base + '.cg', 'w').write(tr.text)
    meta = json.dumps(tr.manifest, sort_keys=True, separators=(',', ':')) + '\n'
    for k, v in sorted(tr.unhandled.items()):
        meta += 'U\t%d\t%s\n' % (v, k)
    open(base + '.meta', 'w').write(meta)
    return rid, True


def rd(p):
    try:
        return open(p, 'rb').read()
    except OSError:
        return None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--work', default=HOME + '/projects/vita3k/runs/hlsl2cg_compare')
    ap.add_argument('--limit', type=int)
    ap.add_argument('--show', type=int, default=5, help='number of first differences to print')
    ap.add_argument('-j', type=int, default=os.cpu_count() or 4)
    ap.add_argument('--tools-dir', default=HOME + '/projects/fuel-tools')
    ap.add_argument('--src-dir', default=hlsl2cg.DEFAULT_SRC)
    ap.add_argument('--no-build', action='store_true')
    ap.add_argument('--host', help='host binary to use with --no-build (default: WORK/hlsl2cg_host)')
    a = ap.parse_args()
    work_dir = os.path.abspath(a.work)
    for repo in ('fuel-vita', 'fuel-tools', 'fuel-game', 'FUELDecompilation', 'fuel-wt'):
        if os.path.join(HOME, 'projects', repo) in work_dir + os.sep:
            sys.exit('refusing to write translated output inside a repository: ' + work_dir)
    py_dir, cpp_dir = work_dir + '/py', work_dir + '/cpp'
    for d in (py_dir, cpp_dir):
        os.makedirs(d, exist_ok=True)
        for n in os.listdir(d):
            os.remove(os.path.join(d, n))
    host = a.host or work_dir + '/hlsl2cg_host'
    if not a.no_build:
        host = work_dir + '/hlsl2cg_host'
        src = [REPO + '/tests/hlsl2cg_host.cpp'] + sorted(os.path.join(REPO, 'src/hlsl2cg', n) for n in os.listdir(REPO + '/src/hlsl2cg') if n.endswith('.cpp'))
        r = subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-O2', '-I' + REPO + '/src', '-o', host] + src, capture_output=True, text=True)
        if r.returncode or r.stderr:
            print(r.stderr)
            if r.returncode:
                sys.exit('host build failed')

    eff = json.load(open(os.path.join(a.tools_dir, 'shaderlib/effective.json')))
    reqs = [(st, f, e, tuple(d)) for st in ('VS', 'PS') for f, e, d in eff[st]]
    if a.limit:
        reqs = reqs[:a.limit]
    jobs = [('r%05d' % i, r) for i, r in enumerate(reqs)]
    with open(work_dir + '/requests.tsv', 'w') as fh:
        for rid, (st, f, e, d) in jobs:
            fh.write('%s\t%s\t%s\t%s\t%s\n' % (rid, st, f, e, ','.join(d)))

    t0 = time.time()
    with Pool(a.j, initializer=init, initargs=(a.src_dir, py_dir)) as pool:
        pyres = dict(pool.map(work, jobs, chunksize=8))
    t_py = time.time() - t0
    r = subprocess.run([host, '--src-dir', a.src_dir, '--list', work_dir + '/requests.tsv', '--out', cpp_dir], capture_output=True, text=True)
    if r.returncode:
        sys.exit('host failed (%d):\n%s%s' % (r.returncode, r.stdout, r.stderr))
    host_out = r.stdout

    ident, diff, both_err, status_diff = [], [], [], []
    meta_same = 0
    meta_diff = []
    err_same = err_diff = 0
    for rid, req in jobs:
        pb, cb = py_dir + '/' + rid, cpp_dir + '/' + rid
        pt, ct = rd(pb + '.cg'), rd(cb + '.cg')
        if pt is None and ct is None:
            both_err.append(rid)
            if rd(pb + '.err') == rd(cb + '.err'):
                err_same += 1
            else:
                err_diff += 1
            continue
        if pt is None or ct is None:
            status_diff.append(rid)
            continue
        (ident if pt == ct else diff).append(rid)
        if rd(pb + '.meta') == rd(cb + '.meta'):
            meta_same += 1
        else:
            meta_diff.append(rid)

    # distinct texts exactly as cg_batch.generate(): file name -> text (survey_shaders naming), first name per (stage, hash)
    names = {}
    for rid, (st, f, e, defs) in jobs:
        if pyres[rid]:
            n = '%s#%08x.%s.cg' % (os.path.splitext(f)[0] + '#' + e, zlib.crc32(canon(defs).encode()), 'vp' if st == 'VS' else 'fp')
            names[n] = rid
    seen = {}
    for n in sorted(names):
        t = open(py_dir + '/' + names[n] + '.cg', encoding='utf-8', errors='replace').read()
        seen.setdefault(('vp' if n.endswith('.vp.cg') else 'fp', hashlib.sha1(t.split('\n', 2)[2].encode()).hexdigest()), names[n])
    dist = sorted(seen.values())
    dist_ident = sum(1 for rid in dist if rd(py_dir + '/' + rid + '.cg') == rd(cpp_dir + '/' + rid + '.cg'))

    print('requests: %d (python translated %d, failed %d; python %.1f s with %d workers)' % (len(jobs), sum(pyres.values()), len(jobs) - sum(pyres.values()), t_py, a.j))
    print('all requests: identical %d, different %d, python-only/cpp-only result %d, both failed %d (same error text %d, different %d)'
          % (len(ident), len(diff), len(status_diff), len(both_err), err_same, err_diff))
    print('distinct texts (cg_batch rule): %d: identical %d, different %d' % (len(dist), dist_ident, len(dist) - dist_ident))
    print('manifest + unhandled (extra check, requests translated by both): identical %d, different %d' % (meta_same, len(meta_diff)))
    print('IDENTICAL %d / DIFFERENT %d over %d distinct texts' % (dist_ident, len(dist) - dist_ident, len(dist)))
    print('--- host:')
    print(host_out.rstrip())
    shown = 0
    for rid in diff + status_diff:
        if shown >= a.show:
            break
        shown += 1
        st, f, e, d = dict(jobs)[rid]
        print('\n=== first difference %d: %s %s:%s defs=%s' % (shown, st, f, e, '#'.join(d)))
        pt, ct = rd(py_dir + '/' + rid + '.cg'), rd(cpp_dir + '/' + rid + '.cg')
        if pt is None or ct is None:
            print('python %s, cpp %s' % ('failed' if pt is None else 'ok', 'failed' if ct is None else 'ok'))
            continue
        for l in list(difflib.unified_diff(pt.decode('latin-1').split('\n'), ct.decode('latin-1').split('\n'), 'python', 'cpp', lineterm='', n=1))[:30]:
            print(l)
    for rid in meta_diff[:min(a.show, 3)]:
        print('\n=== meta difference %s' % rid)
        for l in list(difflib.unified_diff(rd(py_dir + '/' + rid + '.meta').decode().split('\n'), rd(cpp_dir + '/' + rid + '.meta').decode().split('\n'), 'python', 'cpp', lineterm='', n=0))[:8]:
            print(l[:300])
    return 0 if not diff and not status_diff else 1


if __name__ == '__main__':
    sys.exit(main())
