#!/usr/bin/env python3
"""Which of the 253 vertex registers each translated vertex program reads: writes src/vertex_registers.inc (tunable `regmask`).

  tools/vertex_registers.py --data FUEL_DATA_DIR [--check]

FUEL_DATA_DIR  the folder with shaders/ and shaderlib/requests.tsv (as staged on ux0:/data/fuel); only read
--check        writes nothing, exit 1 when the table in the repository is not the one that would be written

Run it after every change of src/hlsl2cg: a program whose text is not in the table gets all its registers copied, which is
right but slow. The table holds numbers only: the first 8 bytes of the SHA-1 of a translated text and one bit per four registers.
"""
import argparse, hashlib, os, re, subprocess, sys, tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TABLE = os.path.join(REPO, 'src/vertex_registers.inc')
REGISTERS = 253
ALL = set(range(REGISTERS))
CONSTANT = re.compile(r'[\d+\-*() ]+')


def inside(text, at, opening, closing):
    """The text between the bracket at `at` and its partner."""
    depth = 0
    for i in range(at, len(text)):
        depth += (text[i] == opening) - (text[i] == closing)
        if depth == 0:
            return text[at + 1:i]
    raise ValueError('unbalanced ' + opening)


def number(s):
    return eval(s, {'__builtins__': {}}) if CONSTANT.fullmatch(s) else None


def registers(text):
    """Every register the text can read; all of them where an index is not understood."""
    text = re.sub(r'//.*', '', text)
    if re.search(r'^\s*#', text, re.M):
        return ALL
    out = set()
    for m in re.finditer(r'(?<![\w.])c\s*\[', text):
        if re.search(r'uniform\s+float4\s+$', text[:m.start()]):
            continue
        index = inside(text, m.end() - 1, '[', ']').strip()
        n = number(index)
        if n is not None:
            out.add(n)
        elif re.fullmatch(r'CST(\+[123])?', index):
            pass  # in GetMatrix(int CST), see its calls below
        elif re.fullmatch(r'12[58] \+ \(matid(\+[12])?\)', index):
            out |= set(range(125, REGISTERS))  # the bones
        else:
            return ALL
    for m in re.finditer(r'\bGetMatrix\s*\(', text):
        arg = inside(text, m.end() - 1, '(', ')').strip()
        if arg == 'int CST':
            continue
        n = number(arg)
        if n is None:
            return ALL
        out |= {n, n + 1, n + 2, n + 3}
    # the array handed on whole, or CST anywhere but in GetMatrix
    if len(re.findall(r'\bint\s+CST\b', text)) > 1 or re.search(r'[(,]\s*c\s*[,)]', text):
        return ALL
    return out if max(out, default=0) < REGISTERS else ALL


def table(data):
    rows = [l.rstrip('\n').split('\t') for l in open(os.path.join(data, 'shaderlib/requests.tsv')) if l.startswith('VS\t')]
    found = {}
    with tempfile.TemporaryDirectory(prefix='vertex_registers_') as work:
        host = os.path.join(work, 'host')
        lib = os.path.join(REPO, 'src/hlsl2cg')
        subprocess.run([os.environ.get('CXX', 'clang++'), '-std=c++17', '-O1', '-I' + os.path.join(REPO, 'src'),
                        os.path.join(REPO, 'tests/hlsl2cg_host.cpp')] +
                       sorted(os.path.join(lib, n) for n in os.listdir(lib) if n.endswith('.cpp')) + ['-o', host], check=True)
        with open(os.path.join(work, 'requests.tsv'), 'w') as f:
            for i, r in enumerate(rows):
                f.write(f"{i}\tVS\t{r[1]}\t{r[2]}\t{(r[3] if len(r) > 3 else '').replace('#', ',')}\n")
        out = os.path.join(work, 'out')
        os.mkdir(out)
        subprocess.run([host, '--src-dir', os.path.join(data, 'shaders'), '--list', os.path.join(work, 'requests.tsv'), '--out', out],
                       check=True, stdout=subprocess.DEVNULL)
        for i in range(len(rows)):
            path = os.path.join(out, f'{i}.cg')
            if not os.path.exists(path):
                continue
            body = open(path, 'rb').read().split(b'\n', 2)[2]  # without the two header lines, as the program names it
            key = hashlib.sha1(body).hexdigest()[:16]
            blocks = 0
            for r in registers(body.decode('latin-1')):
                blocks |= 1 << (r // 4)
            if found.setdefault(key, blocks) != blocks:
                raise SystemExit('two texts with the key ' + key)
    return ('// Written by tools/vertex_registers.py: {start of the SHA-1 of a translated vertex program, a bit per four registers it reads}\n' +
            ''.join(f'{{0x{k}ull, 0x{v:016x}ull}},\n' for k, v in sorted(found.items())))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--data', required=True)
    ap.add_argument('--check', action='store_true')
    a = ap.parse_args()
    new = table(a.data)
    if a.check:
        same = os.path.exists(TABLE) and open(TABLE).read() == new
        print('src/vertex_registers.inc: ' + ('up to date' if same else 'NOT up to date'))
        sys.exit(0 if same else 1)
    with open(TABLE, 'w') as f:
        f.write(new)
    print(f'{TABLE}: {new.count("{0x")} programs')


if __name__ == '__main__':
    main()
