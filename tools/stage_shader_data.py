#!/usr/bin/env python3
"""stage_shader_data.py - put the shader inputs of the on-device build into Vita3K's own file system (ux0:/data/fuel/).

  python3 tools/stage_shader_data.py [--game-shaders DIR] [--tools-dir DIR] [--dest DIR] [--requests-copy FILE]

Writes, under DEST (default <Vita3K data>/fs/ux0/data/fuel):
  shaders/*                 the game's HLSL sources, copied byte for byte (read from ~/projects/fuel-game/shaders)
  shaderlib/requests.tsv    one request per line: VS|PS TAB file TAB entry TAB defines ('#'-joined, sorted case-insensitively).
                            Same request set and order as survey_shaders.py (effective.json: all VS, then all PS).
  shaderlib/techniques.tsv  one technique record per line: variant, shader id, kind, flags, mask, declaration index, passes as
                            "vs:ps;vs:ps" with request ids (line numbers of requests.tsv, 0-based, comment lines not counted).
Everything here is derived from the game or from the decompilation; it is written ONLY into the emulator's file system (or
--dest), never into a repository (refused). On a real console the user puts the same folder on the memory card.
"""
import os, sys, json, shutil, argparse

HOME = os.path.expanduser('~')
DATA = os.environ.get('VITA3K_DATA', HOME + '/Library/Application Support/Vita3K/Vita3K')


def canon(defs):
    return '#'.join(sorted(defs, key=str.lower))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--game-shaders', default=HOME + '/projects/fuel-game/shaders')
    ap.add_argument('--tools-dir', default=HOME + '/projects/fuel-tools')
    ap.add_argument('--dest', default=DATA + '/fs/ux0/data/fuel')
    ap.add_argument('--requests-copy', help='also write requests.tsv here (the check script reads it); refused inside a repository')
    a = ap.parse_args()
    dest = os.path.abspath(a.dest)
    for repo in ('fuel-vita', 'fuel-tools', 'fuel-game', 'FUELDecompilation', 'fuel-wt'):
        if (HOME + '/projects/' + repo) in dest + os.sep:
            sys.exit('refusing to write game-derived data inside a repository: ' + dest)
    sl = a.tools_dir + '/shaderlib'
    sys.path.insert(0, sl)
    import effective

    # 1. sources
    sd = dest + '/shaders'
    if os.path.isdir(sd):
        shutil.rmtree(sd)
    os.makedirs(sd)
    names = sorted(os.listdir(a.game_shaders))
    for n in names:
        p = os.path.join(a.game_shaders, n)
        if os.path.isfile(p):
            shutil.copyfile(p, os.path.join(sd, n))
    print('sources: %d files' % len(os.listdir(sd)))

    # 2. requests (effective set)
    eff = json.load(open(sl + '/effective.json'))
    reqs = [(st, f, e, canon(d)) for st in ('VS', 'PS') for f, e, d in eff[st]]
    index = {(st, f, e, tuple(sorted(d.split('#'), key=str.lower)) if d else ()): i for i, (st, f, e, d) in enumerate(reqs)}
    os.makedirs(dest + '/shaderlib', exist_ok=True)
    txt = ''.join('%s\t%s\t%s\t%s\n' % r for r in reqs)
    open(dest + '/shaderlib/requests.tsv', 'w', newline='\n').write(txt)
    print('requests: %d (VS %d, PS %d)' % (len(reqs), len(eff['VS']), len(eff['PS'])))
    if a.requests_copy:
        c = os.path.abspath(a.requests_copy)
        for repo in ('fuel-vita', 'fuel-tools', 'fuel-game', 'FUELDecompilation', 'fuel-wt'):
            if (HOME + '/projects/' + repo) in c + os.sep:
                sys.exit('refusing to write inside a repository: ' + c)
        os.makedirs(os.path.dirname(c), exist_ok=True)
        open(c, 'w', newline='\n').write(txt)

    # 3. techniques: map each raw request of leaves.tsv to its effective request
    tot = effective.tested_defines(a.game_shaders)
    decls = {}
    for l in open(sl + '/decls.tsv').read().split('\n')[1:]:
        if l:
            decls.setdefault(l.split('\t')[0], len(decls))

    def eff_id(stage, spec):
        f, e, d = spec.strip().split(':', 2)
        keep = tuple(sorted((x for x in d.split('#') if x and x in tot[f]), key=str.lower))
        return index[(stage, f, e, keep)]

    out, missing = [], 0
    for l in open(sl + '/leaves.tsv').read().split('\n')[1:]:
        if not l:
            continue
        variant, sid, kind, flags, mask, decl, passes = l.split('\t')
        ps = []
        for p in passes.split(';'):
            vs, px = p.split('|')
            try:
                ps.append('%d:%d' % (eff_id('VS', vs), eff_id('PS', px)))
            except KeyError:
                missing += 1
        d = decls.get(decl)
        if d is None:
            d = decls.setdefault(decl, len(decls))
        out.append('%s\t%d\t%s\t%s\t%d\t%d\t%s\n' % (variant, int(sid, 0), kind, flags, int(mask, 0), d, ';'.join(ps)))
    open(dest + '/shaderlib/techniques.tsv', 'w', newline='\n').write(''.join(out))
    print('techniques: %d records (%d passes without an effective request)' % (len(out), missing))
    print('staged into', dest)


if __name__ == '__main__':
    main()
