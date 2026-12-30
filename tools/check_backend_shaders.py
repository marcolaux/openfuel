#!/usr/bin/env python3
"""check_backend_shaders.py - run samples/backend_shaders in Vita3K and check the device-side shader build.

  python3 tools/check_backend_shaders.py [--stride N] [--chunk N] [--no-thread] [--fragtest N] [--cold-boot]
         [--keep-cache] [--no-build] [--no-stage] [--lock] [--work DIR] [--stall SECS] [--max-launches N]
         [--regroup]            (only re-evaluate WORK/results)

What it does
  1. (unless --no-build / --no-stage) builds the VPK, runs tools/stage_shader_data.py (shaders + request / technique tables
     into the emulator's ux0:/data/fuel/), writes the sample's config.txt, empties the sample's output and (unless
     --keep-cache) the shader cache ux0:/data/fuelgx/shadercache/;
  2. launches the sample in Vita3K (as tools/cg_batch.py does: -w, SDL frontend) and re-launches it while it reports CHUNK,
     exits without a marker, or stops writing for --stall seconds; the cache makes every relaunch resume where the last one
     stopped. Ends with out/DONE (pass 1 = first boot incl. worker thread, pass 2 = build from the cache in a fresh renderer);
  3. --cold-boot: one more launch of the finished cache in a new process (the "later boot");
  4. evaluates (the report is also written to WORK/results/report.txt):
     (a) the device-translated Cg text of every request hashes like the host translation: Python tools/hlsl2cg.py (the
         reference) and the host build of the C++ translator (tests/hlsl2cg_host.cpp), full text and text after the header;
     (b) compile results: requests ok / two-colour skipped / failed, distinct programs, and against the earlier cg_batch run
         (runs/cgbatch) status and GXP size per distinct text;
     (c) pass 2 (and the cold boot): zero compiles, compiler module never loaded, same verdict per request;
     (d) timings (translate, compile per program; median and max), first-boot and cached-boot totals, heap numbers.
  Everything is emulator-only: the timings are indications, not Vita figures.
Game-derived files stay under Vita3K's file system and WORK (default ~/projects/vita3k/runs/backend_shaders); refused in a repo.
--lock wraps the emulator launches in the shared lock directory ~/projects/vita3k/runs/.agent_lock (released on every exit).
"""
import os, sys, re, json, time, shutil, signal, hashlib, argparse, subprocess, statistics, collections, atexit
from multiprocessing import Pool

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOME = os.path.expanduser('~')
sys.path.insert(0, REPO + '/tools')
VITA3K_DIR = os.environ.get('VITA3K_DIR', HOME + '/projects/vita3k')
DATA = os.environ.get('VITA3K_DATA', HOME + '/Library/Application Support/Vita3K/Vita3K')
APP = VITA3K_DIR + '/Vita3K.app/Contents/MacOS/Vita3K'
VPK = REPO + '/build/samples/backend_shaders/backend_shaders.vpk'
TITLE = 'FBSH00001'
UX = DATA + '/fs/ux0/data/fuelgx_shaders'
CACHE = DATA + '/fs/ux0/data/fuelgx/shadercache'
LOCK = VITA3K_DIR + '/runs/.agent_lock'
EXPECT_OK_DISTINCT = 1554       # single-output programs of the earlier cg_batch check
EXPECT_SKIP_DISTINCT = 49       # two-colour-output programs, dropped by decision
_lock_held = False


def lock_acquire():
    global _lock_held
    while True:
        try:
            os.mkdir(LOCK)
            _lock_held = True
            return
        except FileExistsError:
            time.sleep(10)


def lock_release():
    global _lock_held
    if _lock_held:
        try:
            os.rmdir(LOCK)
        except OSError:
            pass
        _lock_held = False


atexit.register(lock_release)


def refuse_repo(p):
    for repo in ('fuel-vita', 'fuel-tools', 'fuel-game', 'FUELDecompilation', 'fuel-wt'):
        if (HOME + '/projects/' + repo) in p + os.sep:
            sys.exit('refusing to work inside a repository: ' + p)


# ---------------------------------------------------------------------------------------------------------
# emulator driving
# ---------------------------------------------------------------------------------------------------------
def start(first, log):
    args = [APP, '-w', '-B', 'Vulkan', '-l', '2', '--frontend', 'sdl'] + ([VPK] if first else ['-r', TITLE])
    return subprocess.Popen(args, stdout=open(log, 'ab'), stderr=subprocess.STDOUT, start_new_session=True)


def stop(p):
    if p.poll() is None:
        os.killpg(p.pid, signal.SIGTERM)
        for _ in range(20):
            if p.poll() is not None:
                return
            time.sleep(0.5)
        os.killpg(p.pid, signal.SIGKILL)
    p.wait()


def out_size():
    t = 0
    for n in ('pass1.tsv', 'pass2.tsv', 'summaries.txt'):
        try:
            t += os.path.getsize(UX + '/out/' + n)
        except OSError:
            pass
    return t


def drive(work, stall, max_launches, limit, first=True):
    """Launch until out/DONE or out/ERROR. Returns (launches, seconds, reason)."""
    out = UX + '/out'
    log = work + '/vita3k_stdout.log'
    t_start = time.time()
    launches = 0
    reason = 'ok'
    while True:
        if os.path.exists(out + '/DONE') or os.path.exists(out + '/ERROR'):
            break
        if launches >= max_launches:
            reason = 'max launches reached'
            break
        if time.time() - t_start > limit:
            reason = 'time limit'
            break
        for f in ('CHUNK',):
            if os.path.exists(out + '/' + f):
                os.remove(out + '/' + f)
        p = start(first, log)
        first = False
        launches += 1
        last_sz, last_t = -1, time.time()
        while True:
            time.sleep(1)
            if os.path.exists(out + '/DONE') or os.path.exists(out + '/ERROR') or os.path.exists(out + '/CHUNK'):
                time.sleep(3)  # let the program finish its last lines and exit
                break
            if p.poll() is not None:
                print('launch %d: emulator exited without a marker (crash?)' % launches)
                break
            sz = out_size()
            if sz != last_sz:
                last_sz, last_t = sz, time.time()
            if time.time() - last_t > stall:
                print('launch %d: no progress for %d s, restarting' % (launches, stall))
                break
            if time.time() - t_start > limit:
                break
        stop(p)
        print('launch %d ended after %.0f s' % (launches, time.time() - t_start))
    for f in ('vita3k.log',):
        if os.path.exists(DATA + '/' + f):
            shutil.copy(DATA + '/' + f, work + '/' + f)
    return launches, time.time() - t_start, reason


# ---------------------------------------------------------------------------------------------------------
# host translation
# ---------------------------------------------------------------------------------------------------------
_H = {}


def _init(src):
    _H['src'] = src
    import hlsl2cg
    _H['m'] = hlsl2cg


def _py_one(job):
    i, (st, f, e, d) = job
    hl = _H['m']
    defs = [x for x in d.split('#') if x]
    try:
        tr = hl.translate(f, e, st.lower(), defs, _H['src'])
    except hl.TranslateError as ex:
        return i, None, None, str(ex), False
    except Exception as ex:
        return i, None, None, 'INTERNAL %s: %s' % (type(ex).__name__, ex), False
    b = tr.text.encode('utf-8')
    colour1 = st == 'PS' and re.search(r':\s*COLOR1\b', tr.text) is not None   # the test cg_batch.py used for "two-colour"
    return i, hashlib.sha1(b).hexdigest(), hashlib.sha1(tr.text.split('\n', 2)[2].encode('utf-8')).hexdigest(), '', colour1


def host_python(reqs, ids, src, jobs):
    with Pool(jobs, initializer=_init, initargs=(src,)) as pool:
        rows = pool.map(_py_one, [(i, reqs[i]) for i in ids], chunksize=8)
    return {i: (full, body, err) for i, full, body, err, _ in rows}, {i: c1 for i, _, _, _, c1 in rows}


def host_cpp(work, reqs, ids, src):
    host = work + '/hlsl2cg_host'
    srcs = [REPO + '/tests/hlsl2cg_host.cpp'] + sorted(os.path.join(REPO, 'src/hlsl2cg', n) for n in os.listdir(REPO + '/src/hlsl2cg') if n.endswith('.cpp'))
    if not os.path.exists(host) or os.path.getmtime(host) < max(os.path.getmtime(s) for s in srcs):
        r = subprocess.run(['clang++', '-std=c++17', '-O2', '-I' + REPO + '/src', '-o', host] + srcs, capture_output=True, text=True)
        if r.returncode:
            print('host C++ build failed:\n' + r.stderr[-1500:])
            return None
    d = work + '/cpp'
    if os.path.isdir(d):
        shutil.rmtree(d)
    os.makedirs(d)
    with open(work + '/cpp_list.tsv', 'w') as fh:
        for i in ids:
            st, f, e, df = reqs[i]
            fh.write('r%05d\t%s\t%s\t%s\t%s\n' % (i, st, f, e, df.replace('#', ',')))
    r = subprocess.run([host, '--src-dir', src, '--list', work + '/cpp_list.tsv', '--out', d], capture_output=True, text=True)
    if r.returncode:
        print('host C++ run failed:\n' + r.stderr[-800:])
        return None
    res = {}
    for i in ids:
        p = d + '/r%05d.cg' % i
        if os.path.exists(p):
            b = open(p, 'rb').read()
            res[i] = (hashlib.sha1(b).hexdigest(), hashlib.sha1(b.decode('utf-8').split('\n', 2)[2].encode('utf-8')).hexdigest(), '')
        else:
            res[i] = (None, None, 'error')
    return res


# ---------------------------------------------------------------------------------------------------------
# result parsing
# ---------------------------------------------------------------------------------------------------------
Row = collections.namedtuple('Row', 'id stage status origin body full textlen tr comp load gxp warn arena prog key err')


def read_journal(path):
    rows = []
    if not os.path.exists(path):
        return rows
    for l in open(path, encoding='utf-8', errors='replace'):
        f = l.rstrip('\n').split('\t')
        if len(f) < 15:
            continue
        f += [''] * (16 - len(f))
        rows.append(Row(int(f[0]), f[1], f[2], f[3], f[4], f[5], int(f[6]), int(f[7]), int(f[8]), int(f[9]), int(f[10]),
                        int(f[11]), int(f[12]), int(f[13]), f[14], f[15]))
    return rows


def read_summaries(path):
    blocks = []
    cur = None
    if not os.path.exists(path):
        return blocks
    for l in open(path):
        l = l.rstrip('\n')
        if l.startswith('@@ ') and l != '@@end':
            cur = {'_tag': l[3:]}
        elif l == '@@end':
            if cur:
                blocks.append(cur)
            cur = None
        elif cur is not None and '=' in l:
            k, v = l.split('=', 1)
            try:
                cur[k] = int(v)
            except ValueError:
                cur[k] = v
    return blocks


def med(v):
    return int(statistics.median(v)) if v else 0


def ms(us):
    return '%.1f ms' % (us / 1000.0)


def evaluate(work, res_dir, reqs, a):
    L = []
    P = L.append
    fails = []

    def check(name, ok, detail=''):
        P('%s %s%s' % ('PASS' if ok else 'FAIL', name, (': ' + detail) if detail else ''))
        if not ok:
            fails.append(name)

    p1 = read_journal(res_dir + '/pass1.tsv')
    p2 = read_journal(res_dir + '/pass2.tsv')
    blocks = read_summaries(res_dir + '/summaries.txt')
    b1 = [b for b in blocks if b['_tag'] == 'pass1']
    b2 = [b for b in blocks if b['_tag'] == 'pass2']
    sel = sorted({r.id for r in p1})
    P('requests in the table: %d; selected by the run (stride %d): %d; journal rows pass 1: %d, pass 2: %d; launches (pass-1 blocks): %d'
      % (len(reqs), a.stride, len(sel), len(p1), len(p2), len(b1)))
    first = {}
    for r in p1:  # first row per request that carries a hash
        if r.id not in first or (first[r.id].full.strip('0') == '' and r.full.strip('0') != ''):
            first[r.id] = r

    # (a) translation identity
    P('')
    P('(a) device translation against the host translation (SHA-1 of the Cg text)')
    zero = '0' * 40
    ids = sorted(i for i, r in first.items() if r.full != zero or r.status in ('terr', 'noinput'))
    t0 = time.time()
    py, colour1 = host_python(reqs, ids, a.src, a.jobs)
    cpp = host_cpp(work, reqs, ids, a.src)
    P('    host translations: Python %d, C++ %s (%.0f s)' % (len(py), len(cpp) if cpp is not None else 'unavailable', time.time() - t0))
    for label, host in (('Python reference', py), ('host C++ build', cpp)):
        if host is None:
            continue
        same = diff = both_err = e_diff = 0
        full_same = body_same = 0
        examples = []
        for i in ids:
            r = first[i]
            hf, hb, he = host[i]
            dev_err = r.status in ('terr', 'noinput')
            if hf is None and dev_err:
                both_err += 1
                continue
            if hf is None or dev_err:
                e_diff += 1
                examples.append((i, 'one side failed: device %s, host %s' % (r.status, he[:80])))
                continue
            full_same += r.full == hf
            body_same += r.body == hb
            if r.full == hf and r.body == hb:
                same += 1
            else:
                diff += 1
                examples.append((i, 'device %s host %s' % (r.full[:12], hf[:12])))
        P('    vs %-16s identical %d, different %d, failure mismatch %d, failed on both %d   (full text %d, body %d of %d)'
          % (label, same, diff, e_diff, both_err, full_same, body_same, len(ids)))
        for i, m in examples[:5]:
            P('        e.g. request %d %s: %s' % (i, reqs[i][1:3], m))
        check('translation identical to %s' % label, diff == 0 and e_diff == 0 and same > 0, '%d identical, %d different' % (same, diff + e_diff))

    # (b) compile results
    P('')
    P('(b) compile results')
    st = collections.Counter(r.status for r in first.values())
    P('    requests by verdict: ' + ', '.join('%s %d' % kv for kv in sorted(st.items())))
    best = {}
    for r in p1:  # best row per request: the one that really compiled, else first
        if r.id not in best or (r.origin == 'compiled' and best[r.id].origin != 'compiled'):
            best[r.id] = r
    distinct_ok = {(r.stage, r.body) for r in best.values() if r.status == 'ok'}
    distinct_skip = {(r.stage, r.body) for r in best.values() if r.status == 'mrt'}
    distinct_fail = {(r.stage, r.body) for r in best.values() if r.status == 'cerr'}
    P('    distinct programs: compiled/loaded ok %d, two-colour skipped %d, compile failed %d'
      % (len(distinct_ok), len(distinct_skip), len(distinct_fail)))
    full_run = a.stride == 1
    check('no translate or compile failures', st.get('terr', 0) + st.get('cerr', 0) + st.get('noinput', 0) == 0,
          'terr %d cerr %d noinput %d' % (st.get('terr', 0), st.get('cerr', 0), st.get('noinput', 0)))
    # Two kinds of "COLOR1" in the texts: two colour OUTPUTS (manifest colorTargets 2; the skipped ones) and COLOR1 as a
    # varying INPUT (compiles). cg_batch.py counted both under "two-colour (COLOR1)": 49 = 19 + 30.
    flagged = {(r.stage, r.body) for i, r in best.items() if colour1.get(i)}
    single = {k for k in distinct_ok if k not in flagged}
    P('    texts with ": COLOR1" (the cg_batch test): %d distinct; of them skipped as two-output %d, compiled (COLOR1 is an input varying) %d'
      % (len(flagged), len(flagged & distinct_skip), len(flagged & distinct_ok)))
    if full_run:
        check('all %d single-output programs compiled (cg_batch rule: no COLOR1 in the text)' % EXPECT_OK_DISTINCT, len(single) == EXPECT_OK_DISTINCT,
              '%d distinct' % len(single))
        check('all %d texts carrying COLOR1 accounted for (skipped two-output + compiled)' % EXPECT_SKIP_DISTINCT,
              len(flagged) == EXPECT_SKIP_DISTINCT and distinct_skip <= flagged and len(flagged & distinct_fail) == 0,
              '%d distinct, %d skipped, %d compiled' % (len(flagged), len(distinct_skip), len(flagged & distinct_ok)))
    else:
        P('    (stride %d: the 1,554 / 49 expectations apply to a full run only)' % a.stride)
    # against the earlier cg_batch run
    cb = HOME + '/projects/vita3k/runs/cgbatch'
    if os.path.exists(cb + '/results/results.tsv'):
        old = {}
        man = {}
        for l in open(cb + '/manifest.tsv'):
            f = l.rstrip('\n').split('\t')
            if len(f) == 4:
                man[f[0]] = (f[1], f[3])
        for l in open(cb + '/results/results.tsv'):
            f = l.rstrip('\n').split('\t')
            if len(f) == 5 and f[0] in man:
                stg, fn = man[f[0]]
                t = open(os.path.join(cb, 'cg', fn), encoding='utf-8', errors='replace').read()
                old[('VS' if stg == 'vp' else 'PS', hashlib.sha1(t.split('\n', 2)[2].encode()).hexdigest())] = (f[1], int(f[2]))
        agree = size_diff = status_diff = unknown = 0
        ex = []
        for r in best.values():
            if r.status not in ('ok', 'cerr') or r.origin == 'none':
                continue
            o = old.get((r.stage, r.body))
            if o is None:
                unknown += 1
                continue
            if (o[0] == 'OK') != (r.status == 'ok'):
                status_diff += 1
                ex.append((r.id, o[0], r.status))
            elif r.status == 'ok' and o[1] != r.gxp:
                size_diff += 1
                ex.append((r.id, 'gxp %d' % o[1], 'gxp %d' % r.gxp))
            else:
                agree += 1
        P('    against runs/cgbatch (same texts, standalone compile): same status and size %d, status differs %d, size differs %d, not in old run %d'
          % (agree, status_diff, size_diff, unknown))
        for e in ex[:5]:
            P('        e.g. request %s: old %s, now %s' % e)
        check('compile results agree with the earlier cg_batch run', status_diff == 0 and size_diff == 0, '%d agree' % agree)

    # (c) second boot
    P('')
    P('(c) boot from the cache')
    runs = []
    if b2:
        runs.append(('pass 2 (new renderer, same process)', b2[-1], p2))
    if a.cold_boot and len(b1) >= 2:
        runs.append(('cold boot (new process)', b1[-1], None))
    for label, b, rows in runs:
        P('    %s: compiled %d, translated %d, loaded from cache %d (via index %d), compiler loaded %d, ok %d, skipped %d, failed %d; wall %s'
          % (label, b['compiled'], b['translated'], b['loaded_from_cache'], b['via_index'], b['compiler_loaded'], b['ok'],
             b['skipped_two_colour'], b['translate_failed'] + b['compile_failed'], ms(b['wall_usec'])))
        check('%s: zero compiles, compiler never loaded' % label, b['compiled'] == 0 and b['compiler_loaded'] == 0)
        check('%s: no translation needed' % label, b['translated'] == 0, 'translated %d' % b['translated'])
        if rows:
            verdict1 = {i: (r.status, r.body) for i, r in best.items()}
            d2 = {}
            for r in rows:
                d2[r.id] = (r.status, r.body)
            bad = [i for i in verdict1 if d2.get(i) != verdict1[i]]
            check('%s: same verdict and body hash for all %d requests' % (label, len(verdict1)), not bad, '%d differ' % len(bad))
    if b1:
        last = b1[-1]
        check('first boot reached the registered state', last['complete'] == 1 and last['registered'] == 1 and last['result_x1000'] == 1000)
    if b1 and 'frag_pairs' in b1[-1]:
        l = b1[-1]
        P('    fragment-variant probe: %d (vertex, pixel) pairs from the technique table x 20 variants: created %d, failed %d'
          % (l['frag_pairs'], l['frag_created'], l['frag_failed']))
        check('fragment variants created', l['frag_failed'] == 0 and l['frag_created'] == l['frag_pairs'] * 20)
    if b1 and 'recompile_after_release' in b1[-1]:
        check('compile after fuelgx_cg_release works', b1[-1]['recompile_after_release'] == 1, '%d us' % b1[-1]['recompile_usec'])

    # (d) timings
    P('')
    P('(d) timings and memory (Vita3K on this Mac: indications only, not Vita figures)')
    tr_rows = [r for r in p1 if r.tr > 0]
    seen = set()
    tr_us = []
    for r in tr_rows:
        if r.id not in seen:
            seen.add(r.id)
            tr_us.append(r.tr)
    if tr_us:
        P('    translate per request: n=%d min %s median %s max %s (sum %.1f s)' % (len(tr_us), ms(min(tr_us)), ms(med(tr_us)), ms(max(tr_us)), sum(tr_us) / 1e6))
    for stg in ('VS', 'PS'):
        c = [r.comp for r in best.values() if r.stage == stg and r.comp > 0]
        if c:
            P('    compile %s: n=%d median %s max %s (sum %.1f s)' % (stg, len(c), ms(med(c)), ms(max(c)), sum(c) / 1e6))
    c = [r.comp for r in best.values() if r.comp > 0]
    if c:
        P('    compile all: n=%d median %s max %s' % (len(c), ms(med(c)), ms(max(c))))
    if b1:
        P('    first boot: %d launch(es), total build wall time %.1f s (translate %.1f s, compile %.1f s); %d programs, %d registered'
          % (len(b1), sum(b['wall_usec'] for b in b1) / 1e6, sum(b['translate_usec'] for b in b1) / 1e6,
             sum(b['compile_usec'] for b in b1) / 1e6, b1[-1]['distinct_programs'], b1[-1]['registered_programs']))
        P('    heap (newlib arena) peak %d KiB, in use peak %d KiB; compiler module %d KiB; compiler version: %s'
          % (max(b['heap_arena_peak_kib'] for b in b1), max(b['heap_inuse_peak_kib'] for b in b1), max(b['compiler_module_kib'] for b in b1),
             next((b['compiler_version'] for b in b1 if b.get('compiler_version')), '(never loaded)')))
    if b2:
        P('    cached build (pass 2): %.2f s wall (load %.2f s of it, registration %s), heap arena peak %d KiB'
          % (b2[-1]['wall_usec'] / 1e6, b2[-1]['load_usec'] / 1e6, ms(b2[-1]['register_usec']), b2[-1]['heap_arena_peak_kib']))
    if a.cold_boot and len(b1) >= 2:
        P('    cold boot (pass 1 of a new process on a complete cache): %.2f s wall, heap arena peak %d KiB' % (b1[-1]['wall_usec'] / 1e6, b1[-1]['heap_arena_peak_kib']))
    # compiler heap growth along the compiles
    cs = sorted((r for r in p1 if r.comp > 0), key=lambda r: 0)
    if len(cs) >= 20:
        n = len(cs)
        P('    newlib arena (KiB) after the Nth compile in journal order: %s' % ', '.join('%d: %d' % (k + 1, cs[k].arena) for k in sorted({0, n // 10, n // 4, n // 2, 3 * n // 4, n - 1})))

    # uniform mapping
    pr = res_dir + '/programs.tsv'
    if os.path.exists(pr):
        P('')
        P('programs.tsv: parameter map of the compiled programs')
        names = collections.Counter()
        cat = collections.Counter()
        layout_hits = 0
        c_progs = ps_progs = 0
        for l in open(pr, encoding='utf-8', errors='replace'):
            f = l.rstrip('\n').split('\t')
            if len(f) < 10:
                continue
            if f[1] == 'VS':
                c_progs += f[4] == '1'
            else:
                ps_progs += 1
                layout_hits += int(f[6], 16) != 0
            for q in f[9].split(';'):
                x = q.split(':')
                if len(x) == 8:
                    cat[x[1]] += 1
                    if x[1] == '1':
                        names[(f[1], re.sub(r'\[\d+\]', '', x[0]))] += 1
        P('    vertex programs with the register array "c": %d; pixel programs: %d; pixel programs naming a layout.h field: %d'
          % (c_progs, ps_progs, layout_hits))
        P('    uniform parameter names by use (stage, name: programs), top 25:')
        for (s, nme), n in names.most_common(25):
            P('        %s %-36s %d' % (s, nme, n))
        P('    distinct uniform parameter names: %d' % len(names))
        json.dump({'%s %s' % k: v for k, v in names.items()}, open(res_dir + '/uniform_names.json', 'w'), indent=0, sort_keys=True)

    P('')
    P('RESULT: ' + ('ALL CHECKS PASSED' if not fails else 'FAILED: ' + '; '.join(fails)))
    return '\n'.join(L) + '\n', not fails


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--stride', type=int, default=1)
    ap.add_argument('--chunk', type=int, default=0, help='compiles per launch before the sample stops and is relaunched (0 = no limit)')
    ap.add_argument('--no-thread', action='store_true')
    ap.add_argument('--fragtest', type=int, default=40)
    ap.add_argument('--cold-boot', action='store_true', help='one more launch on the finished cache')
    ap.add_argument('--keep-cache', action='store_true')
    ap.add_argument('--no-build', action='store_true')
    ap.add_argument('--no-stage', action='store_true')
    ap.add_argument('--lock', action='store_true')
    ap.add_argument('--regroup', action='store_true')
    ap.add_argument('--work', default=HOME + '/projects/vita3k/runs/backend_shaders/run')
    ap.add_argument('--stall', type=int, default=300)
    ap.add_argument('--max-launches', type=int, default=12)
    ap.add_argument('--limit', type=int, default=4 * 3600)
    ap.add_argument('-j', '--jobs', type=int, default=os.cpu_count() or 4)
    ap.add_argument('--src', default=HOME + '/projects/fuel-game/shaders', help='game shader directory (read only, host translation)')
    a = ap.parse_args()
    work = os.path.abspath(a.work)
    refuse_repo(work)
    os.makedirs(work, exist_ok=True)
    res_dir = work + '/results'
    reqs_path = work + '/requests.tsv'

    if not a.regroup:
        if not a.no_build:
            b = subprocess.run(['ninja', '-C', REPO + '/build'], capture_output=True, text=True)
            if b.returncode:
                sys.exit('build failed:\n' + b.stdout[-1500:] + b.stderr[-500:])
        if not a.no_stage:
            r = subprocess.run([sys.executable, '-I', REPO + '/tools/stage_shader_data.py', '--requests-copy', reqs_path], capture_output=True, text=True)
            print(r.stdout.strip())
            if r.returncode:
                sys.exit('staging failed:\n' + r.stderr[-1500:])
        if not os.path.exists(VPK):
            sys.exit('no ' + VPK)
        if not os.path.exists(DATA + '/fs/ur0/data/libshacccg.suprx'):
            sys.exit('libshacccg.suprx is not in the emulator ur0:/data (this script never fetches it)')
        if os.path.isdir(UX):
            shutil.rmtree(UX)
        os.makedirs(UX + '/out')
        if not a.keep_cache and os.path.isdir(CACHE):
            shutil.rmtree(CACHE)
        open(UX + '/config.txt', 'w').write('stride %d\nchunk %d\nthread %d\nfragtest %d\npass2 1\nrelease 1\ncold %d\n'
                                              % (a.stride, a.chunk, 0 if a.no_thread else 1, a.fragtest, 1 if a.cold_boot else 0))
        if os.path.exists(work + '/vita3k_stdout.log'):
            os.remove(work + '/vita3k_stdout.log')
        try:
            if a.lock:
                lock_acquire()
            launches, secs, reason = drive(work, a.stall, a.max_launches, a.limit)
            print('first boot: %d launch(es), %.0f s wall, %s' % (launches, secs, reason))
            if a.cold_boot and os.path.exists(UX + '/out/DONE'):
                os.remove(UX + '/out/DONE')
                l2, s2, r2 = drive(work, a.stall, 2, 1800, first=False)
                print('cold boot: %d launch(es), %.0f s wall, %s' % (l2, s2, r2))
        finally:
            lock_release()
        if os.path.isdir(res_dir):
            shutil.rmtree(res_dir)
        shutil.copytree(UX + '/out', res_dir)
        shutil.copy(UX + '/config.txt', res_dir + '/config.txt')
        for marker in ('DONE', 'ERROR', 'CHUNK'):
            print('marker %s: %s' % (marker, os.path.exists(res_dir + '/' + marker)))
        if os.path.exists(CACHE):
            n = len(os.listdir(CACHE))
            sz = sum(os.path.getsize(os.path.join(CACHE, f)) for f in os.listdir(CACHE))
            print('cache: %d files, %.1f KiB' % (n, sz / 1024.0))
            open(res_dir + '/cache_size.txt', 'w').write('%d files %d bytes\n' % (n, sz))

    if not os.path.exists(res_dir + '/pass1.tsv'):
        sys.exit('no pass1.tsv: the program produced no results; see %s/vita3k_stdout.log' % work)
    if not os.path.exists(reqs_path):
        sys.exit('no ' + reqs_path + ' (run without --no-stage once)')
    cfg = {}
    if os.path.exists(res_dir + '/config.txt'):
        for l in open(res_dir + '/config.txt'):
            p = l.split()
            if len(p) == 2:
                cfg[p[0]] = int(p[1])
    a.stride = cfg.get('stride', a.stride)
    a.cold_boot = a.cold_boot or bool(cfg.get('cold', 0))
    reqs = [tuple(l.rstrip('\n').split('\t')) for l in open(reqs_path) if l.strip()]
    sys.path.insert(0, REPO + '/tools')
    txt, ok = evaluate(work, res_dir, reqs, a)
    open(res_dir + '/report.txt', 'w').write(txt)
    print(txt)
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
