#!/usr/bin/env python3
"""hlsl2cg.py - prototype translator, FUEL HLSL (D3D9 shader model 3) -> Cg source for SceShaccCg.

PROTOTYPE. Nothing produced here has been fed to a Cg compiler (none on the development machine);
the Vita-profile spellings below are from memory of the Cg language and the vitaShaRK samples and are
marked "unverified" in docs/SHADERS.md. The translator reads the game's shader sources at run time from a
directory you name; it never stores them.

Usage:
  hlsl2cg.py FILE ENTRY --stage vs|ps [--defines 'bEnvmap#bSpecular' | -D bEnvmap ...]
             [--src-dir DIR] [-o out.cg] [--manifest out.json] [--wpos-bias 0.5] [--stats]

FILE is a path or a name inside --src-dir (default ~/projects/fuel-game/shaders, or $FUEL_SHADER_DIR).
Defines are given as a request in shaderlib/programs.tsv gives them ('a#b#c' or repeated -D).
`_PC` is always defined, as the original compiler wrapper does (0x00852EB0).

What it does (details and rule table: docs/SHADERS.md):
  1. preprocess (own preprocessor: #include, #define incl. function-like, #if/#ifdef/#elif, #undef)
  2. split into top-level items, keep only those reachable from the entry point
  3. rewrite the remaining tokens (see RULES) and emit one self-contained Cg file with a generated
     wrapper entry `main`, plus a manifest (samplers, uniforms with D3D register numbers, vertex inputs)
"""
import os, re, sys, json, argparse, collections

VERSION = 1
DEFAULT_SRC = os.environ.get('FUEL_SHADER_DIR') or os.path.expanduser('~/projects/fuel-game/shaders')


class TranslateError(Exception):
    pass


# ----------------------------------------------------------------------------------------------
# tables
# ----------------------------------------------------------------------------------------------
TYPE_RE = re.compile(r'^(float|half|int|uint|bool|double|fixed)([1-4](x[1-4])?)?$')
SAMPLER_TYPES = {'sampler': None, 'sampler1D': 'sampler1D', 'sampler2D': 'sampler2D', 'sampler3D': 'sampler3D',
                 'samplerCUBE': 'samplerCUBE', 'samplerCube': 'samplerCUBE'}
# D3D9 HLSL intrinsics -> status on the Vita Cg profile. 'ok' = same name exists in the Cg standard library
# (expected, UNVERIFIED on SceShaccCg); 'rewrite' = translator rule; 'none' = no equivalent known.
INTRINSICS = {}
for _n in ('abs acos all any asin atan atan2 ceil clamp cos cosh cross degrees determinant distance dot exp exp2 '
           'floor fmod frac frexp isfinite isinf isnan ldexp length lerp log log10 log2 max min modf mul noise '
           'normalize pow radians reflect refract round rsqrt saturate sign sin sincos sinh smoothstep sqrt step '
           'tan tanh transpose trunc ddx ddy fwidth faceforward lit '
           'tex1D tex2D tex3D texCUBE tex1Dproj tex2Dproj tex3Dproj texCUBEproj '
           'tex1Dbias tex2Dbias tex3Dbias texCUBEbias tex1Dlod tex2Dlod tex3Dlod texCUBElod '
           'tex1Dgrad tex2Dgrad tex3Dgrad texCUBEgrad').split():
    INTRINSICS[_n] = 'ok'
INTRINSICS['clip'] = 'rewrite'
INTRINSICS['texCube'] = 'rewrite'        # the sources spell it texCube (macros h*texCube); HLSL here accepts it, Cg wants texCUBE
INTRINSICS['D3DCOLORtoUBYTE4'] = 'none'
INTRINSICS['abort'] = 'none'
INTRINSICS['asm'] = 'none'
# Cg stdlib names that a user function of the same name would clash with are not checked; reserved words are.
RESERVED = set(('asm asm_fragment auto break case catch char class column_major compile const_cast continue '
                'decl default delete discard do dword dynamic_cast emit enum explicit extern external false '
                'fixed friend get goto half inline interface long matrix mutable namespace new operator '
                'packed pass pixelfragment pixelshader private protected public reinterpret_cast row_major '
                'shared short signed sizeof static_cast string switch technique template texture this throw '
                'true try typedef typeid typename union unsigned using vector vertexfragment vertexshader '
                'virtual volatile').split())
UNSUPPORTED_WORDS = {'technique', 'pass', 'cbuffer', 'tbuffer', 'texture', 'Texture2D', 'SamplerState', 'asm',
                     'interface', 'class', 'namespace', 'switch', 'sampler_state', 'compile'}
QUALIFIERS = {'in', 'out', 'inout', 'const', 'uniform', 'static', 'extern', 'shared', 'volatile', 'row_major',
              'column_major', 'linear', 'nointerpolation', 'centroid', 'precise', 'inline'}
ATTR_NAMES = {'unroll', 'loop', 'branch', 'flatten', 'fastopt', 'forcecase', 'call'}
# semantic handling: (stage context) -> Cg semantic.  Vertex inputs become ATTRn (see assign_attrs).
KNOWN_SEMANTICS = re.compile(r'^(POSITION|NORMAL|TANGENT|BINORMAL|COLOR|TEXCOORD|BLENDINDICES|BLENDWEIGHT|VPOS|'
                             r'VFACE|FOG|PSIZE|DEPTH|CLP|ATTR)(\d*)$')
CG_PS_OUT_OK = re.compile(r'^COLOR\d?$')
# texture fetches return half4 in Cg (SceShaccCg too): each use is routed through a float4-returning wrapper from the prelude
TEX_WRAP = {
    'tex1D': [('sampler1D', 'float', '')],
    'tex2D': [('sampler2D', 'float2', ''), ('sampler2D', 'float3', '.xy'), ('sampler2D', 'float4', '.xy')],
    'tex3D': [('sampler3D', 'float3', ''), ('sampler3D', 'float4', '.xyz')],
    'texCUBE': [('samplerCUBE', 'float3', ''), ('samplerCUBE', 'float4', '.xyz')],
}
for _k, _smp in (('1D', 'sampler1D'), ('2D', 'sampler2D'), ('3D', 'sampler3D'), ('CUBE', 'samplerCUBE')):
    for _v in ('proj', 'bias', 'lod'):
        TEX_WRAP['tex%s%s' % (_k, _v)] = [(_smp, 'float4', '')]
TEX_WRAP['tex1Dgrad'] = [('sampler1D', 'float', '', 'float', 'float')]
TEX_WRAP['tex2Dgrad'] = [('sampler2D', 'float2', '', 'float2', 'float2')]
TEX_WRAP['tex3Dgrad'] = [('sampler3D', 'float3', '', 'float3', 'float3')]
TEX_WRAP['texCUBEgrad'] = [('samplerCUBE', 'float3', '', 'float3', 'float3')]
# dot() of vectors of different size: HLSL truncates the longer one to its leading components, Cg has no such overload
DOT_PAIRS = [('float4', 'float3'), ('float3', 'float4'), ('float4', 'float2'), ('float2', 'float4'),
             ('float3', 'float2'), ('float2', 'float3')]
# Intrinsics whose first (or, for lerp / smoothstep, leading) arguments are scalars while a later argument is a vector.
# HLSL promotes the scalars; SceShaccCg (observed in Vita3K, samples/backend_uniprobe) resolves the call to the scalar overload,
# truncates the vector to its x component and splats the scalar result: min(1.0, float3(a, b, c)) comes out as (min(1, a)) x3.
# Exact-match overloads make the splat explicit. Entry: word -> (scalar parameters before the vector, vector parameters after it)
SCALAR_FIRST = {'min': (1, 1), 'max': (1, 1), 'pow': (1, 1), 'step': (1, 1), 'fmod': (1, 1), 'atan2': (1, 1),
                'smoothstep': (2, 1), 'lerp': (2, 1), 'clamp': (1, 2)}
HALF_RE = re.compile(r'\b(half|fixed)([1-4](?:x[1-4])?)?\b')
INT_TYPE = re.compile(r'^(int|uint)([1-4])?$')

TOK = re.compile(r'(?P<ws>\s+)|(?P<id>[A-Za-z_]\w*)|'
                 r'(?P<num>0[xX][0-9a-fA-F]+[uUlL]*|(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?[A-Za-z]*)|'
                 r'(?P<op>==|!=|<=|>=|&&|\|\||\+\+|--|\+=|-=|\*=|/=|%=|<<|>>|[^\s])')


def tokenize(text):
    """-> list of [ws, text]; ws is the whitespace before the token."""
    toks = []
    ws = ''
    for m in TOK.finditer(text):
        k = m.lastgroup
        if k == 'ws':
            ws = m.group()
        else:
            toks.append([ws, m.group()])
            ws = ''
    return toks


def untok(toks):
    return ''.join(w + t for w, t in toks)


def is_id(s):
    return s[:1].isalpha() or s[:1] == '_'


# ----------------------------------------------------------------------------------------------
# preprocessor
# ----------------------------------------------------------------------------------------------
_FILE_CACHE = {}
_DIR_CACHE = {}


def strip_comments(t):
    t = t.replace('\r\n', '\n').replace('\r', '\n')
    t = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group().count('\n'), t, flags=re.S)
    t = re.sub(r'//[^\n]*', '', t)
    t = re.sub(r'\\\n', ' ', t)         # line continuation (after comment strip; one logical line)
    return t


def load_source(path):
    if path not in _FILE_CACHE:
        with open(path, encoding='latin-1') as f:
            _FILE_CACHE[path] = strip_comments(f.read()).split('\n')
    return _FILE_CACHE[path]


def find_file(d, name, cur_dir):
    for base in (cur_dir, d):
        if base not in _DIR_CACHE:
            _DIR_CACHE[base] = {n.lower(): n for n in os.listdir(base)}
        n = _DIR_CACHE[base].get(os.path.basename(name).lower())
        if n:
            return os.path.join(base, n)
    return None


IDENT_RE = re.compile(r'[A-Za-z_]\w*')


class NeedMore(Exception):
    pass


class Preproc:
    def __init__(self, src_dir, defines, stats):
        self.src_dir = src_dir
        self.macros = {}
        self.stats = stats
        self.out = []
        for d in defines:
            self.macros[d] = (None, '1')
        self.macros['_PC'] = (None, '1')
        self.depth = 0

    # -- macro expansion
    def parse_args(self, text, j):
        """text[j] == '(' ; returns (args, index after ')')."""
        depth = 0
        args = []
        cur = []
        i = j
        n = len(text)
        while i < n:
            c = text[i]
            if c == '(':
                depth += 1
                if depth > 1:
                    cur.append(c)
            elif c == ')':
                depth -= 1
                if depth == 0:
                    args.append(''.join(cur).strip())
                    return args, i + 1
                cur.append(c)
            elif c == ',' and depth == 1:
                args.append(''.join(cur).strip())
                cur = []
            else:
                cur.append(c)
            i += 1
        raise NeedMore()

    def expand(self, text, hide=frozenset()):
        out = []
        i = 0
        n = len(text)
        macros = self.macros
        while i < n:
            m = IDENT_RE.search(text, i)
            if not m:
                out.append(text[i:])
                break
            s, e = m.span()
            name = m.group()
            if (s > 0 and (text[s - 1].isalnum() or text[s - 1] == '_')) or name not in macros or name in hide:
                out.append(text[i:e])
                i = e
                continue
            params, body = macros[name]
            out.append(text[i:s])
            if params is None:
                out.append(self.expand(body, hide | {name}))
                i = e
                continue
            j = e
            while j < n and text[j] in ' \t\n':
                j += 1
            if j >= n:
                raise NeedMore()
            if text[j] != '(':
                out.append(name)
                i = e
                continue
            args, k = self.parse_args(text, j)
            if len(params) == 0 and args == ['']:
                args = []
            if len(args) != len(params):
                raise TranslateError('macro %s: %d args, expected %d' % (name, len(args), len(params)))
            args = [self.expand(a, hide) for a in args]
            amap = dict(zip(params, args))
            sub = IDENT_RE.sub(lambda mm: amap.get(mm.group(), mm.group()), body)
            out.append(self.expand(sub, hide | {name}))
            i = k
        return ''.join(out)

    def expand_lines(self, lines, idx):
        """Expand lines[idx], joining following lines if a macro call is unbalanced. -> (text, next idx)."""
        text = lines[idx]
        idx += 1
        while True:
            try:
                return self.expand(text), idx
            except NeedMore:
                if idx >= len(lines):
                    return text, idx
                text += '\n' + lines[idx]
                idx += 1

    # -- #if
    def eval_if(self, expr):
        def defd(m):
            return '1' if (m.group(1) or m.group(2)) in self.macros else '0'
        expr = re.sub(r'defined\s*\(\s*(\w+)\s*\)|defined\s+(\w+)', defd, expr)
        try:
            expr = self.expand(expr)
        except NeedMore:
            pass
        expr = IDENT_RE.sub(lambda m: '1' if m.group() == 'true' else '0', expr)
        expr = re.sub(r'(\d)[uUlL]+\b', r'\1', expr)
        expr = expr.replace('&&', ' and ').replace('||', ' or ')
        expr = re.sub(r'!(?!=)', ' not ', expr)
        expr = expr.replace('/', '//')
        if not re.match(r'^[\d\s()<>=!+\-*/%andornt&|^~]*$', expr):
            raise TranslateError('cannot evaluate #if: ' + expr)
        try:
            return bool(eval(expr, {'__builtins__': {}}, {}))
        except Exception as ex:
            raise TranslateError('cannot evaluate #if %r: %s' % (expr, ex))

    def run(self, path):
        self.depth += 1
        if self.depth > 24:
            raise TranslateError('include depth')
        lines = load_source(path)
        cur_dir = os.path.dirname(path)
        stack = []        # (active_before, taken, in_else)
        active = True
        i = 0
        st = self.stats
        while i < len(lines):
            line = lines[i]
            ls = line.lstrip()
            if ls.startswith('#'):
                i += 1
                d = ls[1:].strip()
                m = re.match(r'(\w+)\s*(.*)', d, re.S)
                if not m:
                    continue
                cmd, rest = m.group(1), m.group(2).strip()
                if cmd in ('if', 'ifdef', 'ifndef'):
                    if active:
                        if cmd == 'if':
                            v = self.eval_if(rest)
                        elif cmd == 'ifdef':
                            v = rest.split()[0] in self.macros
                        else:
                            v = rest.split()[0] not in self.macros
                    else:
                        v = False
                    stack.append((active, v, False))
                    active = active and v
                    st['pp:#' + cmd] += 1 if stack[-1][0] else 0
                elif cmd == 'elif':
                    a0, taken, _ = stack[-1]
                    if a0 and not taken:
                        v = self.eval_if(rest)
                    else:
                        v = False
                    stack[-1] = (a0, taken or v, False)
                    active = a0 and v
                    st['pp:#elif'] += 1
                elif cmd == 'else':
                    a0, taken, _ = stack[-1]
                    active = a0 and not taken
                    stack[-1] = (a0, True, True)
                    st['pp:#else'] += 1 if a0 else 0
                elif cmd == 'endif':
                    a0, _, _ = stack.pop()
                    active = a0
                elif not active:
                    pass
                elif cmd == 'define':
                    mm = re.match(r'(\w+)(\()?', rest)
                    if not mm:
                        raise TranslateError('bad #define: ' + rest)
                    name = mm.group(1)
                    if mm.group(2):
                        close = rest.index(')')
                        params = [p.strip() for p in rest[mm.end():close].split(',') if p.strip()]
                        self.macros[name] = (params, rest[close + 1:].strip())
                        st['pp:#define function-like'] += 1
                    else:
                        self.macros[name] = (None, rest[mm.end(1):].strip())
                        st['pp:#define object-like'] += 1
                elif cmd == 'undef':
                    self.macros.pop(rest.split()[0], None)
                    st['pp:#undef'] += 1
                elif cmd == 'include':
                    mm = re.match(r'["<]([^">]+)[">]', rest)
                    if not mm:
                        raise TranslateError('bad #include: ' + rest)
                    f = find_file(self.src_dir, mm.group(1), cur_dir)
                    if not f:
                        raise TranslateError('include not found: ' + mm.group(1))
                    st['pp:#include'] += 1
                    self.run(f)
                elif cmd in ('pragma', 'line', 'error', 'warning'):
                    st['pp:#' + cmd] += 1
                    if cmd == 'error':
                        raise TranslateError('#error ' + rest)
                else:
                    raise TranslateError('unknown directive #' + cmd)
                continue
            if active:
                if line.strip():
                    text, i = self.expand_lines(lines, i)
                    self.out.append(text)
                else:
                    i += 1
            else:
                i += 1
        if stack:
            raise TranslateError('unterminated #if in ' + os.path.basename(path))
        self.depth -= 1


# ----------------------------------------------------------------------------------------------
# item splitter and helpers
# ----------------------------------------------------------------------------------------------
class Item:
    def __init__(self, toks):
        self.toks = toks
        self.kind = None
        self.name = None
        self.names = set()
        self.deps = set()


def toplevel(texts):
    """the texts that are not inside () or [] (so a default argument's '=' does not count)."""
    d = 0
    res = []
    for s in texts:
        if s in '([':
            d += 1
        elif s in ')]':
            d -= 1
        elif d == 0:
            res.append(s)
    return res


def split_items(toks):
    items = []
    cur = []
    depth = 0
    for t in toks:
        cur.append(t)
        s = t[1]
        if s == '{':
            depth += 1
        elif s == '}':
            depth -= 1
            if depth == 0 and cur[0][1] not in ('struct', 'typedef'):
                texts = [x[1] for x in cur]
                k = texts.index('{')
                if '=' not in toplevel(texts[:k]):
                    items.append(Item(cur))
                    cur = []
        elif s == ';' and depth == 0:
            items.append(Item(cur))
            cur = []
    if any(t[1].strip() for t in cur):
        raise TranslateError('trailing tokens after last item: ' + untok(cur)[:60])
    return items


def match_close(toks, i, o, c):
    d = 0
    for j in range(i, len(toks)):
        s = toks[j][1]
        if s == o:
            d += 1
        elif s == c:
            d -= 1
            if d == 0:
                return j
    raise TranslateError('unbalanced ' + o)


def split_top(toks, sep=','):
    parts = []
    cur = []
    d = 0
    for t in toks:
        s = t[1]
        if s in '([{':
            d += 1
        elif s in ')]}':
            d -= 1
        if s == sep and d == 0:
            parts.append(cur)
            cur = []
        else:
            cur.append(t)
    if cur or parts:
        parts.append(cur)
    return parts


def classify(item):
    t = [x[1] for x in item.toks]
    if t[0] == 'typedef':
        item.kind = 'typedef'
        item.name = t[-2]
        item.names = {t[-2]}
    elif t[0] == 'struct' and len(t) > 2 and t[2] == '{':
        item.kind = 'struct'
        item.name = t[1]
        item.names = {t[1]}
    elif t[-1] == '}' and '{' in t and '(' in t and t.index('(') < t.index('{') and '=' not in toplevel(t[:t.index('{')]):
        item.kind = 'func'
        p = t.index('(')
        item.name = t[p - 1]
        item.names = {item.name}
    else:
        item.kind = 'var'
        names = set()
        d = 0
        for k, s in enumerate(t):
            if s in '([{':
                d += 1
            elif s in ')]}':
                d -= 1
            elif d == 0 and is_id(s) and k + 1 < len(t) and t[k + 1] in ('[', '=', ';', ',', ':'):
                names.add(s)
        item.names = names
        item.name = sorted(names)[0] if names else None
    item.deps = {s for s in t if is_id(s)}


def parse_param(ptoks):
    """-> dict(quals, type, name, sem, default, array)"""
    texts = [x[1] for x in ptoks]
    sem = None
    default = None
    # default value
    if '=' in texts:
        k = texts.index('=')
        default = ptoks[k + 1:]
        ptoks = ptoks[:k]
        texts = texts[:k]
    if ':' in texts:
        k = texts.index(':')
        sem = texts[k + 1]
        ptoks = ptoks[:k]
        texts = texts[:k]
    array = ''
    if '[' in texts:
        k = texts.index('[')
        array = untok(ptoks[k:])
        ptoks = ptoks[:k]
        texts = texts[:k]
    name = texts[-1]
    rest = texts[:-1]
    quals = [x for x in rest if x in QUALIFIERS]
    typ = [x for x in rest if x not in QUALIFIERS]
    return dict(quals=quals, type=' '.join(typ), name=name, sem=sem, default=default, array=array)


# ----------------------------------------------------------------------------------------------
# translation
# ----------------------------------------------------------------------------------------------
class Translation:
    def __init__(self, path, entry, stage, defines, src_dir, wpos_bias=0.5, cg_entry='main'):
        self.path = path
        self.entry = entry
        self.stage = stage
        self.defines = sorted(set(d for d in defines if d), key=str.lower)
        self.src_dir = src_dir
        self.wpos_bias = wpos_bias
        self.stats = collections.Counter()
        self.unhandled = collections.Counter()
        self.manifest = dict(stage=stage, entry=entry, cgEntry=cg_entry, defines=self.defines,
                             samplers=[], uniforms=[], vsInputs=[], outputs=[], notes=[])
        self.cg_entry = cg_entry
        self.text = None
        self.tex_used = set()
        self.used_words = set()

    def note(self, key):
        self.stats[key] += 1

    # ---- main
    def run(self):
        pp = Preproc(self.src_dir, self.defines, self.stats)
        pp.run(self.path)
        toks = tokenize('\n'.join(pp.out))
        items = split_items(toks)
        for it in items:
            classify(it)
        byname = collections.defaultdict(list)
        for it in items:
            for n in it.names:
                byname[n].append(it)
        funcs = byname.get(self.entry, [])
        funcs = [f for f in funcs if f.kind == 'func']
        if not funcs:
            raise TranslateError('entry point not found: ' + self.entry)
        if len(funcs) > 1:
            self.note('construct:overloaded entry point (first taken)')
        entry_item = funcs[0]
        # reachability
        keep = set()
        work = [entry_item]
        while work:
            it = work.pop()
            if id(it) in keep:
                continue
            keep.add(id(it))
            for d in it.deps:
                for o in byname.get(d, ()):
                    if id(o) not in keep and o is not it:
                        if o.kind == 'func' and o.name == self.entry and o is not entry_item:
                            continue
                        work.append(o)
        kept = [it for it in items if id(it) in keep]
        # aliases of the c[] array (register(vs, cN)) need the array itself
        self.alias = {}
        kept_ids = {id(i) for i in kept}
        for it in kept:
            if it.kind == 'var':
                r = self.vs_register(it)
                if r is not None and it.name != 'c':
                    self.alias[it.name] = r
        if self.alias and not any(it.kind == 'var' and it.name == 'c' for it in kept):
            for it in byname.get('c', []):
                if it.kind == 'var' and id(it) not in kept_ids:
                    kept.append(it)
            kept = [it for it in items if any(it is k for k in kept)]
        self.kept = kept
        self.entry_item = entry_item
        self.struct_by_name = {it.name: it for it in items if it.kind in ('struct', 'typedef')}
        return self.emit()

    def vs_register(self, it):
        t = [x[1] for x in it.toks]
        if 'register' in t:
            k = t.index('register')
            args = [x for x in t[k + 2:t.index(')', k)] if x != ',']
            if args[0] == 'vs' and len(args) == 2 and re.match(r'c\d+$', args[1]):
                return int(args[1][1:])
        return None

    # ---- semantic census over the kept tokens
    def census(self, it):
        t = [x[1] for x in it.toks]
        n = len(t)
        qpend = 0
        for k, s in enumerate(t):
            if s == '?':
                qpend += 1
            elif s == ':' and qpend:
                qpend -= 1
                continue
            if s in UNSUPPORTED_WORDS:
                self.unhandled['unsupported word: ' + s] += 1
            if is_id(s):
                if TYPE_RE.match(s):
                    self.note('type:' + s)
                elif s in SAMPLER_TYPES:
                    self.note('type:' + s)
                elif s == 'void':
                    self.note('type:void')
                if s in ('if', 'else', 'for', 'while', 'do', 'return', 'break', 'continue', 'discard'):
                    self.note('stmt:' + s)
                if s in QUALIFIERS:
                    self.note('qualifier:' + s)
                if s in ('struct', 'typedef'):
                    self.note('construct:' + s)
                if k + 1 < n and t[k + 1] == '(' and not (k > 0 and t[k - 1] in ('.',)):
                    if s in INTRINSICS:
                        self.note('intrinsic:' + s)
                    elif TYPE_RE.match(s):
                        self.note('construct:constructor ' + s)
                    elif s in ('if', 'for', 'while', 'return', 'register', 'switch', 'asm'):
                        pass
                    else:
                        self.note('call:user')
                        it_calls = getattr(self, 'calls', None)
                        if it_calls is None:
                            self.calls = it_calls = set()
                        it_calls.add(s)
            elif s == '?':
                self.note('construct:?: operator')
            elif s == '[' and k + 2 < n and t[k + 1] in ATTR_NAMES and t[k + 2] == ']':
                self.note('attribute:[%s]' % t[k + 1])
            elif s == ':' and k + 1 < n and is_id(t[k + 1]):
                m = KNOWN_SEMANTICS.match(t[k + 1])
                if m and k > 0 and t[k - 1] not in ('?',):
                    self.note('semantic:' + t[k + 1])
                elif t[k + 1] != 'register' and k > 1 and (t[k + 2:k + 3] in ([';'], [','], [')'], ['{'], ['='])) and not m:
                    self.unhandled['semantic: ' + t[k + 1]] += 1
            elif s == '%':
                self.note('construct:% operator')
        for x in t:
            if re.match(r'^(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?[A-Za-z]+$', x):
                self.note('literal suffix:' + re.sub(r'^[\d.eE+-]+', '', x))

    # ---- rewriting passes, all return new token lists
    def r_idents(self, toks):
        for t in toks:
            s = t[1]
            if s == self.cg_entry:
                t[1] = 'fuel_entry_' + s
                self.note('rule:entry named like the wrapper renamed')
            elif s == 'texCube':
                t[1] = 'texCUBE'
                self.note('rule:texCube -> texCUBE')
            elif s in TEX_WRAP:
                t[1] = 'fuel_' + s
                self.tex_used.add(s)
                self.note('rule:texture fetch -> float4 wrapper')
            elif s in ('sqrt', 'rsqrt'):
                t[1] = 'fuel_' + s
                self.note('rule:sqrt of the absolute value')
            elif re.match(r'^(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?[hH]$', s):
                t[1] = s[:-1]
                self.note('rule:half literal suffix removed')
            elif s in RESERVED and s not in ('asm', 'discard', 'half', 'fixed', 'const_cast', 'compile', 'true', 'false',
                                             'row_major', 'column_major', 'inline', 'volatile', 'extern', 'shared',
                                             'static_cast', 'typedef', 'union', 'switch', 'default', 'case', 'enum',
                                             'class', 'goto', 'break', 'continue', 'do', 'catch', 'auto', 'char', 'long',
                                             'short', 'signed', 'unsigned', 'try', 'throw', 'this', 'typename', 'template',
                                             'sizeof', 'using', 'virtual', 'new', 'delete', 'operator', 'namespace',
                                             'private', 'protected', 'public', 'friend', 'explicit', 'mutable',
                                             'interface', 'dynamic_cast', 'reinterpret_cast', 'typeid', 'packed'):
                t[1] = 'r_' + s
                self.note('rule:reserved identifier renamed')
        return toks

    def r_attrs(self, toks):
        out = []
        i = 0
        while i < len(toks):
            if toks[i][1] == '[' and i + 2 < len(toks) and toks[i + 1][1] in ATTR_NAMES and toks[i + 2][1] == ']':
                self.note('rule:loop attribute removed')
                i += 3
                continue
            out.append(toks[i])
            i += 1
        return out

    def r_unroll(self, toks):
        out = []
        i = 0
        while i < len(toks):
            if toks[i][1] == 'for' and i + 1 < len(toks) and toks[i + 1][1] == '(':
                j = match_close(toks, i + 1, '(', ')')
                h = toks[i + 2:j]
                match = False
                var = ''
                bound = 0
                if len(h) == 11:
                    inc_ok = (h[9][1] == h[1][1] and h[10][1] == '++') or (h[9][1] == '++' and h[10][1] == h[1][1])
                    if (h[0][1] == 'int' and is_id(h[1][1]) and h[2][1] == '=' and h[3][1] == '0'
                            and h[4][1] == ';' and h[5][1] == h[1][1] and h[6][1] == '<'
                            and re.match(r'^\d+$', h[7][1]) and h[8][1] == ';' and inc_ok):
                        bound = int(h[7][1])
                        if 0 < bound <= 32:
                            var = h[1][1]
                            match = True
                b0 = j + 1
                b1 = b0
                if match and b0 < len(toks):
                    if toks[b0][1] == '{':
                        b1 = match_close(toks, b0, '{', '}') + 1
                    else:
                        depth = 0
                        k = b0
                        while k < len(toks):
                            st = toks[k][1]
                            if st in ('(', '[', '{'):
                                depth += 1
                            elif st in (')', ']', '}'):
                                depth -= 1
                            elif st == ';' and depth == 0:
                                b1 = k + 1
                                break
                            k += 1
                    if b1 > b0:
                        for k in range(b0, b1):
                            if toks[k][1] in ('break', 'continue', 'for'):
                                match = False
                    else:
                        match = False
                else:
                    match = False
                if match:
                    out.append([toks[i][0], '{'])
                    for k in range(bound):
                        out.extend([[' ', '{'], [' ', 'int'], [' ', var], [' ', '='], [' ', str(k)], ['', ';']])
                        out.extend([list(x) for x in toks[b0:b1]])
                        out.append([' ', '}'])
                    out.append([' ', '}'])
                    self.note('rule:constant for loop unrolled')
                    i = b1
                    continue
            out.append(toks[i])
            i += 1
        return out

    def r_clip(self, toks):
        out = []
        i = 0
        while i < len(toks):
            if toks[i][1] == 'clip' and i + 1 < len(toks) and toks[i + 1][1] == '(':
                j = match_close(toks, i + 1, '(', ')')
                arg = toks[i + 2:j]
                prev = out[-1][1] if out else ';'
                if prev not in (';', '{', '}', ')', 'else'):
                    self.unhandled['clip() not in statement position'] += 1
                ws = toks[i][0]
                out.append([ws, '{'])
                out.append([' ', 'if'])
                out.append([' ', '(any(('])
                out.extend(arg)
                out.append(['', ')'])
                out.append([' ', '<'])
                out.append([' ', '0)'])
                out.append(['', ')'])
                out.append([' ', 'discard'])
                out.append([' ', ';'])
                out.append([' ', '}'])
                self.note('rule:clip() -> discard')
                i = j + 1
                continue
            out.append(toks[i])
            i += 1
        return out

    def r_ctor(self, toks):
        out = []
        i = 0
        while i < len(toks):
            s = toks[i][1]
            if (TYPE_RE.match(s) and re.search(r'[2-4]$', s) and i + 1 < len(toks) and toks[i + 1][1] == '('
                    and not (out and TYPE_RE.match(out[-1][1]))):
                j = match_close(toks, i + 1, '(', ')')
                args = split_top(toks[i + 2:j])
                if len(args) == 1 and 'x' not in s:
                    out.append([toks[i][0], '(('])
                    out.append(['', s])
                    out.append(['', ')'])
                    out.append(['', '('])
                    out.extend(self.r_ctor(args[0]))
                    out.append(['', '))'])
                    self.note('rule:single-argument vector constructor -> cast')
                    i = j + 1
                    continue
            out.append(toks[i])
            i += 1
        return out

    def r_intlit(self, toks):
        """a bare integer literal as an argument of a standard-library function becomes a float literal: HLSL
        converts it, Cg's overload resolution finds min(int, float3) and similar ambiguous."""
        for i in range(len(toks) - 1):
            s = toks[i][1]
            if s in INTRINSICS and toks[i + 1][1] == '(' and not (i and toks[i - 1][1] == '.'):
                j = match_close(toks, i + 1, '(', ')')
                for a in split_top(toks[i + 2:j]):
                    if len(a) == 1 and re.match(r'^\d+$', a[0][1]):
                        a[0][1] += '.0'
                        self.note('rule:integer literal argument of intrinsic -> float literal')
        return toks

    def r_alias(self, toks):
        """cache_mat0[expr] -> c[base + (expr)] (+ .xyz for float3 arrays): Cg has no register aliasing."""
        out = []
        i = 0
        while i < len(toks):
            s = toks[i][1]
            if s in self.alias and i + 1 < len(toks) and toks[i + 1][1] == '[':
                j = match_close(toks, i + 1, '[', ']')
                base = self.alias[s]
                is3 = self.alias_type.get(s, 'float4') == 'float3'
                out.append([toks[i][0], '(' if is3 else ''])
                out.append(['', 'c'])
                out.append(['', '['])
                out.append(['', str(base)])
                out.append([' ', '+'])
                out.append([' ', '('])
                out.extend(self.r_alias(toks[i + 2:j]))
                out.append(['', ')'])
                out.append(['', ']'])
                if is3:
                    out.append(['', '.xyz)'])
                self.note('rule:register alias -> c[N + index]')
                i = j + 1
                continue
            out.append(toks[i])
            i += 1
        return out

    # ---- items
    def emit(self):
        for it in self.kept:
            self.census(it)
        wrapper = self.make_wrapper()      # also rewrites the semantics of the entry's structs in place
        self.alias_type = {}
        for it in self.kept:
            if it.kind == 'var' and it.name in self.alias:
                self.alias_type[it.name] = [x[1] for x in it.toks if x[1] in ('float3', 'float4')][0]
        # sampler usage types for untyped `sampler`
        alltext = [x[1] for it in self.kept for x in it.toks]
        sampler_use = {}
        for k, s in enumerate(alltext):
            if re.match(r'^tex(1D|2D|3D|CUBE|Cube)(proj|bias|lod|grad)?$', s) and k + 2 < len(alltext) and alltext[k + 1] == '(':
                sampler_use.setdefault(alltext[k + 2], re.match(r'^tex(1D|2D|3D|CUBE|Cube)', s).group(1).replace('Cube', 'CUBE'))
            if s == 'texDepth2D' and k + 2 < len(alltext) and alltext[k + 1] == '(':
                sampler_use.setdefault(alltext[k + 2], '2D')
        pieces = []
        used_units = set()
        sampler_items = []
        for it in self.kept:
            if it.kind == 'var':
                t = [x[1] for x in it.toks]
                if any(x in SAMPLER_TYPES for x in t):
                    sampler_items.append(it)
                    for x in t:
                        pass
                    k = t.index('register') if 'register' in t else -1
                    if k >= 0:
                        reg = t[k + 2]
                        if re.match(r's\d+$', reg):
                            used_units.add(int(reg[1:]))
        for it in self.kept:
            toks = it.toks
            if it.kind == 'var':
                toks = self.emit_var(it, sampler_use, used_units)
                if toks is None:
                    continue
            elif it.kind == 'struct':
                toks = self.emit_struct(it)
            elif it.kind == 'typedef':
                toks = self.emit_typedef(it)
            elif it.kind == 'func':
                toks = self.emit_func(it)
            toks = [list(x) for x in toks]
            toks = self.r_idents(toks)
            if it.kind in ('func', 'var'):
                toks = self.r_attrs(toks)
                toks = self.r_unroll(toks)
                toks = self.r_clip(toks)
                toks = self.r_ctor(toks)
                toks = self.r_intlit(toks)
                if self.alias:
                    toks = self.r_alias(toks)
            pieces.append(untok(toks).strip('\n'))
            self.used_words.update(x[1] for x in toks if is_id(x[1]))
        header = ('// generated by hlsl2cg.py v%d from %s:%s (%s) defines=[%s]\n'
                  '// PROTOTYPE OUTPUT: never compiled by SceShaccCg.\n'
                  % (VERSION, os.path.basename(self.path), self.entry, self.stage, '#'.join(self.defines)))
        body = self.prelude() + '\n\n'.join(pieces) + '\n\n' + wrapper
        body = re.sub(r'\n[ \t]*\n(?:[ \t]*\n)+', '\n\n', body)
        body = HALF_RE.sub(lambda m: 'float' + (m.group(2) or ''), body)       # half/fixed -> float, see docs/SHADERS.md 10
        self.text = header + body
        self.finish_manifest()
        return self.text

    def prelude(self):
        """overloads and wrappers that make HLSL's implicit conversions explicit; only those the program uses."""
        out = []
        for name in sorted(self.tex_used):
            for ent in TEX_WRAP[name]:
                smp, ct, sw = ent[:3]
                extra = ent[3:]
                params = ''.join(', %s g%d' % (t, k) for k, t in enumerate(extra))
                args = ''.join(', g%d' % k for k in range(len(extra)))
                if name == 'tex2Dproj':
                    out.append('float4 fuel_tex2Dproj(%s s, %s t) { return (float4)tex2D(s, t.xy / t.w); }' % (smp, ct))
                else:
                    out.append('float4 fuel_%s(%s s, %s t%s) { return (float4)%s(s, t%s%s); }'
                               % (name, smp, ct, params, name, sw, args))
        if 'dot' in self.used_words:
            for a, b in DOT_PAIRS:
                n = min(int(a[-1]), int(b[-1]))
                sw = '.' + 'xyzw'[:n]
                out.append('float dot(%s a, %s b) { return dot(a%s, b%s); }' % (a, b, sw, sw))
        for name in ('rsqrt', 'sqrt'):  # D3D9 rsq takes the absolute value; compressed normals rely on it
            if 'fuel_' + name in self.used_words:
                out.append('float fuel_%s(float x) { return %s(abs(x)); }' % (name, name))
        if 'mul' in self.used_words:
            out.append('float3 mul(float3 v, float4x3 m) { return mul(v, (float3x3)m); }')
        for name in sorted(SCALAR_FIRST):
            if name not in self.used_words:
                continue
            ns, nv = SCALAR_FIRST[name]
            for n in (2, 3, 4):
                vt = 'float%d' % n
                params = ['float %s' % 'abc'[k] for k in range(ns)] + ['%s %s' % (vt, 'xyz'[k]) for k in range(nv)]
                args = ['%s(%s)' % (vt, ', '.join('abc'[k] * n)) for k in range(ns)] + ['xyz'[k] for k in range(nv)]
                out.append('%s %s(%s) { return %s(%s); }' % (vt, name, ', '.join(params), name, ', '.join(args)))
        if not out:
            return ''
        self.note('rule:prelude')
        return '// prelude: explicit forms of HLSL implicit conversions (see docs/SHADERS.md 10)\n' + '\n'.join(out) + '\n\n'

    def emit_var(self, it, sampler_use, used_units):
        toks = it.toks
        t = [x[1] for x in toks]
        # register(...) annotation
        reg = None
        if 'register' in t:
            k = t.index('register')
            close = t.index(')', k)
            args = [x for x in t[k + 2:close] if x != ',']
            reg = args
            # remove ': register(...)'
            toks = toks[:k - 1] + toks[close + 1:]
            t = [x[1] for x in toks]
            self.note('rule:register() removed (kept in manifest)')
            self.note('register:' + ('vs ' if args[0] == 'vs' else '') + re.sub(r'\d+', 'N', args[-1]))
        # samplers
        for k, s in enumerate(t):
            if s in SAMPLER_TYPES:
                name = t[k + 1]
                typ = SAMPLER_TYPES[s]
                if typ is None:
                    typ = 'sampler' + sampler_use.get(name, '2D')
                    if name not in sampler_use:
                        self.note('rule:untyped sampler defaulted to sampler2D')
                    else:
                        self.note('rule:untyped sampler typed from use')
                if reg and re.match(r's\d+$', reg[-1]):
                    unit = int(reg[-1][1:])
                else:
                    unit = 0
                    while unit in used_units:
                        unit += 1
                    used_units.add(unit)
                self.manifest['samplers'].append(dict(name=name, type=typ, unit=unit,
                                                      d3dRegister=reg[-1] if reg else None))
                self.note('rule:sampler -> uniform %s : TEXUNIT' % typ)
                return [['', 'uniform'], [' ', typ], [' ', name], [' ', ':'], [' ', 'TEXUNIT%d' % unit], ['', ';']]
        is_static = 'static' in t
        has_init = '=' in t
        if not is_static and not has_init:
            # uniform float4 name[N] / struct instance
            name = it.name
            typ = [x for x in t if TYPE_RE.match(x) or x in self.struct_by_name]
            typ = typ[0] if typ else '?'
            ent = dict(name=name, type=typ, stage='vs' if (reg and reg[0] == 'vs') else None,
                       d3dRegister=int(reg[-1][1:]) if reg and re.match(r'c\d+$', reg[-1]) else None)
            if '[' in t:
                k = t.index('[')
                ent['array'] = ''.join(t[k:t.index(']', k) + 1])
            if typ in self.struct_by_name:
                ent['members'] = self.struct_members_regs(typ)
            if name not in self.alias:
                self.manifest['uniforms'].append(ent)
            else:
                ent['aliasOf'] = 'c'
                self.manifest['uniforms'].append(ent)
                return None
            toks = [x for x in toks if x[1] != 'const']
            if not any(x[1] == 'uniform' for x in toks):
                toks = [[toks[0][0], 'uniform']] + [[' ' if k == 0 else w, s] for k, (w, s) in enumerate(toks)]
                self.note('rule:global without initialiser -> uniform')
            else:
                self.note('rule:const removed from uniform')
            toks = [x for x in toks]
        return toks

    def struct_members_regs(self, sname):
        it = self.struct_by_name.get(sname)
        res = []
        if it is None:
            return res
        t = [x[1] for x in it.toks]
        i = 0
        while i < len(t):
            if t[i] == 'register' and i > 1:
                res.append(dict(name=t[i - 2], d3dRegister=t[i + 2]))
            i += 1
        return res

    def emit_struct(self, it):
        toks = it.toks
        out = []
        i = 0
        while i < len(toks):
            if toks[i][1] == ':' and i + 1 < len(toks) and toks[i + 1][1] == 'register':
                close = match_close(toks, i + 2, '(', ')')
                args = [x[1] for x in toks[i + 3:close] if x[1] != ',']
                self.note('rule:register() removed (kept in manifest)')
                self.note('register:' + re.sub(r'\d+', 'N', args[-1]))
                i = close + 1
                continue
            out.append(toks[i])
            # D3D9 shader model 3 does not clamp a COLOR interpolator, the Vita clamps it to 0..1. The world particles
            # pass their emissive light in one, far above 1, wheel dust the sky light of its shadowed side, plants twice
            # their colour.
            if toks[i][1] == 'COLOR0' and i >= 2 and (it.name, toks[i - 2][1]) in (
                    ('VS_ScatOutput', 'emissive'), ('VS_SfxSoftOut', 'skylight'),
                    ('VS_GroundRotShapeOutput', 'vcolor')):
                out[-1] = [toks[i][0], 'TEXCOORD9']
                self.note('rule:HDR COLOR0 interpolator -> TEXCOORD9')
            i += 1
        return out

    def emit_typedef(self, it):
        t = it.toks
        # typedef struct { ... } NAME ;   ->   struct NAME { ... } ;
        texts = [x[1] for x in t]
        if texts[1] != 'struct' or texts[2] != '{':
            self.unhandled['typedef of non-struct'] += 1
            return t
        name = texts[-2]
        self.note('rule:typedef struct {..} N; -> struct N {..};')
        out = [[t[0][0], 'struct'], [' ', name]] + t[2:-2] + [t[-1]]
        return out

    def emit_func(self, it):
        toks = it.toks
        p = [x[1] for x in toks].index('(')
        # The port's clip space has z = 2 d - 1 (ClipZFixup), so texDepth2D returns a sampled depth d in that space,
        # like the shader's own position.z / w. gInvProjMatrix is composed with the same mapping. The sample is taken at
        # full precision: a half cannot resolve the depths near 1.
        if p > 0 and toks[p - 1][1] == 'texDepth2D':
            i = p
            while i < len(toks):
                if toks[i][1] == 'tex2D':
                    toks[i][1] = 'f4tex2D'
                if toks[i][1] == 'return':
                    j = [x[1] for x in toks].index(';', i + 1)
                    toks[j:j] = [['', ')'], [' ', '-'], [' ', '1.0']]
                    toks[i + 1:i + 1] = [[' ', '2.0'], [' ', '*'], [' ', '(']]
                    i += 3
                i += 1
        q = match_close(toks, p, '(', ')')
        params = split_top(toks[p + 1:q])
        if any('=' in [x[1] for x in prm] for prm in params):
            # default arguments -> overload
            clean = []
            defaults = []
            for prm in params:
                texts = [x[1] for x in prm]
                if '=' in texts:
                    k = texts.index('=')
                    defaults.append((parse_param(prm)['name'], prm[k + 1:]))
                    clean.append(prm[:k])
                else:
                    clean.append(prm)
            head = toks[:p + 1]
            newparams = []
            for n, prm in enumerate(clean):
                if n:
                    newparams.append([' ', ','])
                newparams.extend(prm)
            full = head + newparams + toks[q:]
            nd = len(defaults)
            short_params = clean[:len(clean) - nd]
            ret = toks[:p - 1]
            fname = toks[p - 1][1]
            if self.entry == fname:
                self.unhandled['default parameter on entry point'] += 1
            sp = []
            for n, prm in enumerate(short_params):
                if n:
                    sp.append([' ', ','])
                sp.extend(prm)
            argn = [parse_param(prm)['name'] for prm in short_params]
            dtxt = ', '.join(untok(d).strip() for _, d in defaults)
            call = '%s(%s)' % (fname, ', '.join(argn + [dtxt]))
            is_void = any(x[1] == 'void' for x in ret)
            over = ('\n' + untok(ret).strip() + ' ' + fname + '(' + untok(sp).strip() + ')\n{\n\t' +
                    ('' if is_void else 'return ') + call + ';\n}')
            self.note('rule:default argument -> overload')
            return full + tokenize(over)
        return toks

    # ---- entry wrapper
    def make_wrapper(self):
        it = self.entry_item
        toks = it.toks
        texts = [x[1] for x in toks]
        p = texts.index('(')
        q = match_close(toks, p, '(', ')')
        ret = [x[1] for x in toks[:p - 1] if x[1] not in QUALIFIERS]
        retsem = None
        if texts[q + 1] == ':':
            retsem = texts[q + 2]
        params = [parse_param(x) for x in split_top(toks[p + 1:q]) if x]
        is_void = ret == ['void']
        out_params = [x for x in params if 'out' in x['quals'] or 'inout' in x['quals']]
        if len(out_params) > 1:
            raise TranslateError('entry point with several out parameters')
        if out_params and not is_void:
            raise TranslateError('entry point with return value and out parameter')
        wparams = []
        pre = []
        args = []
        attr_n = [0]
        in_structs = []
        for prm in params:
            n, ty = prm['name'], prm['type']
            if prm in out_params:
                pre.append('%s %s;' % (ty, n))
                args.append(n)
                self.out_struct = ty
                continue
            if prm['sem'] == 'VPOS':
                wparams.append('float4 %s_wpos : WPOS' % n)
                pre.append('%s %s = %s_wpos.xy - float2(%s, %s);' % (ty, n, n, self.wpos_bias, self.wpos_bias))
                args.append(n)
                self.note('rule:VPOS -> WPOS (bias %s)' % self.wpos_bias)
                self.manifest['usesWpos'] = True
                continue
            if prm['sem'] and self.stage == 'vs':
                sem = self.vs_in_semantic(prm['sem'], n, ty, attr_n)
                wparams.append('%s %s : %s' % (self.vs_in_type(ty), n, sem))
                args.append(n if self.vs_in_type(ty) == ty else '(%s)%s' % (ty, n))
                continue
            if prm['sem']:
                wparams.append('%s %s : %s' % (ty, n, prm['sem']))
            else:
                wparams.append('%s %s' % (ty, n))
                if self.stage == 'vs':
                    in_structs.append((ty, len(wparams) - 1, n))
            args.append(n)
        if self.stage == 'vs':
            outname = out_params[0]['type'] if out_params else ' '.join(ret)
            for ty, idx, n in in_structs:
                if ty == outname:
                    self.split_shared_struct(ty, idx, n, wparams, pre, attr_n)
                else:
                    self.rewrite_in_struct(ty, attr_n)
        # out struct / return
        if out_params:
            rtype = self.out_struct
            retsem2 = ''
            osem = out_params[0]['sem']
            if osem:       # out float4 oPosition : POSITION  (a plain type: the semantic moves to the return value)
                retsem2 = ' : ' + ('POSITION' if osem == 'POSITION0' else 'COLOR' if osem == 'COLOR0' else osem)
                self.note('rule:out parameter semantic -> return semantic')
            call = '%s(%s);' % (self.ren(self.entry), ', '.join(args))
            tail = '\treturn %s;' % out_params[0]['name']
            sname = rtype
        else:
            rtype = ' '.join(ret)
            retsem2 = ' : ' + ('COLOR' if retsem in ('COLOR', 'COLOR0') else retsem) if retsem else ''
            call = '%s r = %s(%s);' % (rtype, self.ren(self.entry), ', '.join(args)) if not is_void else '%s(%s);' % (self.ren(self.entry), ', '.join(args))
            tail = '\treturn r;' if not is_void else ''
            sname = rtype
        self.finish_out_struct(sname)
        if self.stage == 'ps' and self.manifest.get('colorTargets') == 1 and (out_params or not is_void):
            ret_var = out_params[0]['name'] if out_params else 'r'
            wparams.append('uniform float4 gAlphaTest')
            tail = (
                '\tfloat _fuel_a = floor(saturate(%s.w) * 255.0f + 0.5f);\n'
                '\tif (gAlphaTest.z != 0.0f && !(_fuel_a > gAlphaTest.x)) discard;\n'
                '\treturn %s;'
            ) % (ret_var, ret_var)
            self.note('rule:pixel alpha test uniform gAlphaTest')
        # struct inputs of a fragment shader that carry clip distances do not exist in the PC branch
        w = '%s %s(%s)%s\n{\n' % (rtype, self.cg_entry, ', '.join(wparams), retsem2)
        for l in pre:
            w += '\t' + l + '\n'
        w += '\t' + call + '\n' + tail + '\n}\n'
        return w

    def split_shared_struct(self, sname, idx, pname, wparams, pre, attr_n):
        """a struct that is the vertex input and the output: the input gets a copy NAME_fuel_in whose semantics are
        ATTRn; the wrapper copies its members into the original struct, which keeps the output semantics."""
        it = self.struct_by_name[sname]
        cp = Item([[w, t] for w, t in it.toks])
        cp.kind = 'struct'
        cp.name = sname + '_fuel_in'
        cp.names = {cp.name}
        for x in cp.toks:
            if x[1] == sname:
                x[1] = cp.name
        self.struct_by_name[cp.name] = cp
        self.rewrite_in_struct(cp.name, attr_n)
        members = []
        t = [x[1] for x in cp.toks]
        for k in range(2, len(t) - 2):
            if t[k] == ':' and t[k + 2] == ';' and t[k + 1] != 'register':
                members.append(t[k - 1])
        pos = [k for k, x in enumerate(self.kept) if x is it][0]
        self.kept.insert(pos + 1, cp)
        wparams[idx] = '%s %s_in' % (cp.name, pname)
        pre.append('%s %s;' % (sname, pname))
        for m in members:
            pre.append('%s.%s = %s_in.%s;' % (pname, m, pname, m))
        self.note('rule:struct used as input and output split in two')

    def ren(self, n):
        return 'fuel_entry_' + n if n == self.cg_entry else n

    def vs_in_type(self, ty):
        m = INT_TYPE.match(ty)
        if m:
            self.note('rule:int vertex input -> float')
            return 'float' + (m.group(2) or '')
        return ty

    def vs_in_semantic(self, sem, name, ty, attr_n):
        m = KNOWN_SEMANTICS.match(sem)
        if not m:
            self.unhandled['vertex input semantic: ' + sem] += 1
            return sem
        usage, idx = m.group(1), int(m.group(2) or 0)
        n = attr_n[0]
        attr_n[0] += 1
        self.manifest['vsInputs'].append(dict(name=name, usage=usage, index=idx, type=ty, cg='ATTR%d' % n))
        self.note('rule:vertex input %s -> ATTRn' % ('POSITION%d' % idx if usage == 'POSITION' and idx else usage))
        if n >= 16:
            self.unhandled['more than 16 vertex attributes'] += 1
        return 'ATTR%d' % n

    def rewrite_in_struct(self, sname, attr_n, prefix='i'):
        it = self.struct_by_name.get(sname)
        if it is None:
            raise TranslateError('unknown input struct ' + sname)
        toks = it.toks
        i = 0
        while i < len(toks):
            if toks[i][1] == ':' and i + 2 < len(toks) and toks[i + 2][1] == ';' and is_id(toks[i + 1][1]) \
                    and toks[i + 1][1] != 'register':
                name = toks[i - 1][1]
                ty = toks[i - 2][1]
                toks[i + 1][1] = self.vs_in_semantic(toks[i + 1][1], name, ty, attr_n)
                nt = self.vs_in_type(ty)
                toks[i - 2][1] = nt
            elif toks[i][1] == ';' and i >= 2 and toks[i - 2][1] in self.struct_by_name and toks[i - 2][1] != sname:
                self.rewrite_in_struct(toks[i - 2][1], attr_n)
            i += 1

    def finish_out_struct(self, sname):
        it = self.struct_by_name.get(sname)
        sems = []
        if it is not None:
            self.rewrite_out_struct(it, sems)
        elif TYPE_RE.match(sname):
            sems.append('COLOR')
        self.manifest['outputs'] = sems
        if self.stage == 'ps':
            colors = [s for s in sems if s.startswith('COLOR')]
            self.manifest['colorTargets'] = len(colors)
            if len(colors) > 1:
                self.note('construct:multiple render targets (COLOR1+) in pixel shader output')
                self.unhandled['MRT: pixel shader writes %d colour outputs' % len(colors)] += 1

    def rewrite_out_struct(self, it, sems):
        toks = it.toks
        for i in range(len(toks)):
            if toks[i][1] == ':' and i + 2 < len(toks) and toks[i + 2][1] == ';' and is_id(toks[i + 1][1]):
                s = toks[i + 1][1]
                if self.stage == 'vs' and s in ('POSITION0',):
                    toks[i + 1][1] = 'POSITION'
                    s = 'POSITION'
                if self.stage == 'vs' and s.startswith('CLP'):
                    self.unhandled['clip-distance output semantic ' + s] += 1
                sems.append(s)
            elif toks[i][1] == ';' and i >= 2 and toks[i - 2][1] in self.struct_by_name and toks[i - 2][1] != it.name:
                self.rewrite_out_struct(self.struct_by_name[toks[i - 2][1]], sems)

    def finish_manifest(self):
        n = len(self.manifest['samplers'])
        if n > 16:
            self.unhandled['more than 16 samplers (%d)' % n] += 1
        for s in self.manifest['samplers']:
            if s['unit'] >= 16:
                self.unhandled['texture unit >= 16'] += 1
        for name in getattr(self, 'calls', ()):
            if not any(name in it.names for it in self.kept) and name not in INTRINSICS and not TYPE_RE.match(name):
                self.unhandled['call to unknown function ' + name] += 1
            elif name in INTRINSICS and INTRINSICS[name] == 'none':
                self.unhandled['intrinsic without Cg equivalent: ' + name] += 1


def translate(path, entry, stage, defines, src_dir=None, wpos_bias=0.5, cg_entry='main'):
    """-> Translation (text, manifest, stats, unhandled). Raises TranslateError."""
    src_dir = src_dir or DEFAULT_SRC
    if not os.path.exists(path):
        found = find_file(src_dir, path, src_dir)
        if not found:
            raise TranslateError('source file not found: ' + path)
        path = found
    tr = Translation(path, entry, stage, defines, src_dir, wpos_bias, cg_entry)
    tr.run()
    return tr


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('file')
    ap.add_argument('entry')
    ap.add_argument('--stage', required=True, choices=('vs', 'ps'))
    ap.add_argument('--defines', default='', help="define set as in programs.tsv: 'bA#bB' or '+bA+bB'")
    ap.add_argument('-D', action='append', default=[])
    ap.add_argument('--src-dir', default=DEFAULT_SRC)
    ap.add_argument('-o', '--output')
    ap.add_argument('--manifest')
    ap.add_argument('--wpos-bias', type=float, default=0.5)
    ap.add_argument('--cg-entry', default='main', help='name of the generated wrapper (vitaShaRK compiles `main`; from memory)')
    ap.add_argument('--stats', action='store_true')
    a = ap.parse_args()
    defs = [d for d in re.split(r'[#+]', a.defines) if d] + a.D
    try:
        tr = translate(a.file, a.entry, a.stage, defs, a.src_dir, a.wpos_bias, a.cg_entry)
    except TranslateError as e:
        sys.exit('hlsl2cg: ' + str(e))
    if a.output:
        open(a.output, 'w').write(tr.text)
    else:
        sys.stdout.write(tr.text)
    if a.manifest:
        json.dump(tr.manifest, open(a.manifest, 'w'), indent=1)
    if a.stats:
        for k, v in sorted(tr.stats.items()):
            sys.stderr.write('%6d %s\n' % (v, k))
        for k, v in sorted(tr.unhandled.items()):
            sys.stderr.write('UNHANDLED %6d %s\n' % (v, k))


if __name__ == '__main__':
    main()
