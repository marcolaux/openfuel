# hlsl2cg in C++ (`src/hlsl2cg`)

Status (2026-12-20): written and compared on the host only. Built into the `fuelgx_gxm` library for the Vita (compiles and
links, no warnings) but **never run on the Vita or in Vita3K**, and **not called from `gxm_shader.cpp`**: nothing in the back end
uses it yet. `tools/hlsl2cg.py` is unchanged and stays the reference.

## Files

| File | Python counterpart | Content |
|---|---|---|
| `src/hlsl2cg/hlsl2cg.h` | `translate()`, `Translation.manifest` | public API |
| `src/hlsl2cg/internal.h` | | internal declarations |
| `src/hlsl2cg/tables.cpp` | "tables" section, `tokenize`, `untok`, `is_id` | type/semantic/intrinsic tables, hand-written replacements of every regex, tokenizer |
| `src/hlsl2cg/preproc.cpp` | `strip_comments`, `load_source`, `Preproc` | comment stripping, `#include/#define/#if...`, macro expansion, `#if` expression evaluator |
| `src/hlsl2cg/items.cpp` | `toplevel`, `split_items`, `match_close`, `split_top`, `classify`, `parse_param` | item splitter |
| `src/hlsl2cg/translate.cpp` | `class Translation` | one method per Python method, same names (`census`, `r_idents`, `r_attrs`, `r_clip`, `r_ctor`, `r_intlit`, `r_alias`, `emit`, `prelude`, `emit_var`, `emit_struct`, `emit_typedef`, `emit_func`, `make_wrapper`, `split_shared_struct`, `vs_in_type`, `vs_in_semantic`, `rewrite_in_struct`, `finish_out_struct`, `rewrite_out_struct`, `finish_manifest`) |
| `tests/hlsl2cg_host.cpp` | | host CLI (clang++) |
| `tools/compare_hlsl2cg.py` | `survey_shaders.py`, `cg_batch.py` | comparison driver |

Plain C++17, standard library only, no exceptions / RTTI / iostream / regex in the library, no global mutable state (all
tables are `static const`; every translation owns its state). Errors are returned (`Result::ok`, `Result::error`), never thrown.
The library files build with `-fno-exceptions -fno-rtti -Wall -Wextra` on both clang++ (host) and the Vita toolchain.
They are listed in the `fuelgx_gxm` target (4 `.cpp` lines in `CMakeLists.txt`). `tools/run_host_tests.sh` compiles them (and
`tests/hlsl2cg_host.cpp`) with the same flags as a build check; the comparison below is the actual test.

## API

```cpp
#include "hlsl2cg/hlsl2cg.h"
hlsl2cg::Options opt;  opt.entry = "vh_2d"; opt.stage = hlsl2cg::Stage::Vertex; opt.defines = {"bEnvmap"};
hlsl2cg::Result r;
hlsl2cg::translate("base.vhl", opt, my_resolver, my_user, &r);   // r.ok, r.cg, r.error, r.manifest, r.unhandled
```

* `ResolveFn(user, name, from, &id, &text)`: returns the bytes of a source file. `name` is the request's file or the text of an
  `#include`; `from` is the id of the including file (`""` for the main file). The case-insensitive lookup (Python `find_file`:
  basename, lower-cased, including file's directory first, then the source directory) is the resolver's job, so the library
  never touches a file system. `id` is shown (basename only) in the output header, so the resolver must return the
  real-case file name there (the Python header shows the directory's spelling).
* `Options::defines` is the variant description (`_PC` is always added, as in Python); order and duplicates do not matter.
* `Options::wpos_bias` is spelled into the text as given (Python prints the float; default `"0.5"`).
* `Options::lod_bias_samplers` (C++ only, empty = output as in Python): `docs/SHADERS.md` 11.4, mip LOD bias in the pixel shader.
* `Options::cube_strip_samplers` (C++ only, empty = output as in Python): cube samplers read as a 2D strip, same place.
* `Result::manifest` mirrors the Python manifest (samplers with unit, uniforms with D3D register / array / struct members,
  vertex inputs with the `ATTRn` assignment, outputs, `usesWpos`, `colorTargets`). `Result::unhandled` is Python's `unhandled`
  counter (constructs with no clean equivalent, e.g. the MRT message for two-colour pixel programs).
* Not ported on purpose: the survey statistics counters (`note()` / `stats`), the `--stats` / manifest-file CLI, and the
  Python-specific `-D/--defines` parsing. They produce no output text.

Two-colour-output path: ported as the Python has it (the pixel wrapper is generated, `colorTargets` and the MRT diagnostic are
filled in); no extra work.

## Structure notes (where C++ differs from Python by necessity)

* Regexes are replaced by scanners written to the exact regex semantics, including the odd ones: `IDENT_RE.sub` inside macro bodies matches
  identifiers glued to digits (`2x` with a parameter `x`), `HALF_RE` word-boundary backtracking, the three-blank-line collapse
  regex, `strip_comments` running the `/* */` regex before the `//` regex (so `// foo /* bar` opens a block comment).
* `#if` expressions: Python calls `eval()` on the transformed text. The C++ has a small evaluator for the Python grammar
  that can occur there (`or and not`, comparisons incl. chaining, `| ^ &`, shifts, `+ - * // %`, `**`, unary `+ - ~`, int literals incl. the
  leading-zero SyntaxError, short-circuit evaluation so `0 and 1//0` does not fail). Floats and big integers are not supported
  (int64). The `(\d)[uUlL]+\b` substitution of the Python is dead code (every letter was already replaced by `0`) and is omitted.
* Python exceptions (`IndexError`, `ValueError`) on malformed input become `Result::error` with an `internal:` prefix; the
  messages differ from Python's `INTERNAL ...` text, but failing requests fail in both.
* Bounded memory: 16 MB cap on preprocessed text, include depth 24 (as Python), macro nesting 200, struct / constructor nesting 64.
* `Item` objects live in `std::deque` so pointers stay valid when the wrapper inserts the `NAME_fuel_in` struct copy.

## Test procedure

```
python3 tools/compare_hlsl2cg.py            # builds tests/hlsl2cg_host.cpp with clang++, runs both translators, compares
python3 tools/compare_hlsl2cg.py --show 10  # more first differences
```
Requests come from `fuel-tools/shaderlib/effective.json` as in `survey_shaders.py` (2,960 requests: 776 VS + 2,184 PS); the
distinct set is formed as `cg_batch.generate()` does (one per (stage, sha1 of the text after the 2-line header), first by
file name). Output directory: `~/projects/vita3k/runs/hlsl2cg_compare/` (py/, cpp/, requests.tsv); refused inside any repo.
The tool compares the Cg text byte for byte, the error text of failed requests, and additionally the manifest (sorted-key JSON)
and `unhandled` diagnostics.

Result when merged (2026-12-20, re-run on `main`):

```
requests: 2960 (python translated 2960, failed 0)
all requests: identical 2960, different 0
distinct texts (cg_batch rule): 1603: identical 1603, different 0
manifest + unhandled: identical 2960, different 0
IDENTICAL 1603 / DIFFERENT 0 over 1603 distinct texts
```

Robustness check (not part of the tool): copies of the shader directory with 1-3 random edits (deleted line / deleted or inserted
character) in one file, 40+ variants, compared with the same tool: no crash, no text difference, and the same set of failing
requests in both translators. The error texts differ only where the Python raised an `IndexError` / `ValueError`.

## Numbers (host, Apple clang -O2, M-series Mac, sources preloaded in memory)

* Time per request (translation only): min 1.0 ms, median 3.2 ms, p99 5.0 ms, max 6-13 ms (the slowest request varies between runs).
  Python needs about 20 ms per request (4.9 s wall for 2,960 on 12 processes). A Vita core (Cortex-A9, 444 MHz) is
  very roughly 20-40 times slower than this host core, so expect on the order of 0.1 s median per program; unmeasured.
* Peak live heap during one translation (counting global `operator new`): 3.7 MB for the worst request (r00484), unmeasured per
  stage otherwise; process peak RSS 20-23 MB for the whole host run (includes the preloaded 314 KB of sources and all results).
  The heap is dominated by `Tok` objects (two `std::string`s per token); a pool or a compact token type would reduce it if the Vita
  budget needs it.
* Lines of C++: library 2,309 (`src/hlsl2cg`), host test 222.

## Suspected Python problems (not fixed, as instructed)

1. `#if` with a hexadecimal constant evaluates wrongly: identifiers are replaced by `0` before the `u/l` suffix substitution, so `0x10`
   becomes `00` (false). No `#if` in the game's sources uses hex; latent. Same for `1u` (becomes `10`).
2. `eval_if` calls `eval()` on text derived from the source (restricted by a character regex, so not exploitable, but fragile).
3. `self.defines = sorted(set(...), key=str.lower)`: two defines that differ only in case would be ordered by set iteration order, which
   changes between runs (hash randomisation). The C++ orders ties bytewise.
4. `emit_var`: `toks[:k-1]` is `toks[:-1]` when `register` is the first token (negative-index quirk). Mirrored in C++; never hit.
5. `rewrite_in_struct` / `rewrite_out_struct` recurse into a nested struct every time it is declared as a member, so a struct
   used twice as a member allocates `ATTRn` numbers twice (and duplicates manifest entries). Not hit by the game's sources.
6. The extra `c` array item added for register aliases is not dependency-closed (its own dependencies are not pulled in).
7. Everything is read as latin-1 and written in the locale's encoding; `\s` / `\w` / `isalpha()` are Unicode-aware in Python. All
   game sources are pure ASCII, so there is no difference today; the C++ treats bytes as ASCII.
8. `Preproc` caches (`_FILE_CACHE`, `_DIR_CACHE`) are module globals; a directory listing is never refreshed in a long-running process.

## Change after wave B3: scalar-first intrinsic overloads

`prelude` (both translators, `SCALAR_FIRST` in `tools/hlsl2cg.py`, the `scalar_first` table in `src/hlsl2cg/translate.cpp`) now also emits
exact-match overloads for `min`, `max`, `pow`, `step`, `fmod`, `atan2` (scalar, floatN), `smoothstep`, `lerp` (scalar, scalar, floatN) and
`clamp` (scalar, floatN, floatN), N = 2, 3, 4, for every word the program uses. Reason: SceShaccCg computes such a call from the x
component only (`docs/SHADERS.md` section 2 and 12.7). Output of both translators stays byte-identical
(`python3 tools/compare_hlsl2cg.py`: 2,960 requests, 1,603 distinct texts); the text of 2,127 requests changed, so the device cache key
changed (`kTranslatorTag` `hlsl2cg-cpp-2`) and a full first boot was run once.

## Change after wave B4: pixel-shader alpha test (`gAlphaTest` + `discard`)

`make_wrapper` in both `tools/hlsl2cg.py` and `src/hlsl2cg/translate.cpp` now appends `uniform float4 gAlphaTest` to the generated `main`
wrapper of every single-colour pixel program (`stage == 'ps'` and `colorTargets == 1`, 1,532 of 2,184 PS requests / all 1,085 compiled PS
programs) and inserts the quantized D3D9 GREATER test (`float _fuel_a = floor(saturate(<ret>.w) * 255.0f + 0.5f); if (gAlphaTest.z != 0.0f && !(_fuel_a > gAlphaTest.x)) discard;`)
before returning. Both translators remain byte-identical across all 2,960 requests and manifests (`tools/compare_hlsl2cg.py`, and device
vs host SHA-1 in `backend_shaders`); `kTranslatorTag` was bumped to `hlsl2cg-cpp-3` and the cache rebuilt once in Vita3K (716.2 s, 1,584
programs compiled, 0 failures).
