// Python: class Translation and translate() of hlsl2cg.py. Method names follow the Python ones.
#include <algorithm>
#include <cstdio>
#include <deque>
#include <map>
#include <set>
#include "internal.h"

namespace hlsl2cg {

std::string CubeStripFunction(int faceTexels) {
    const std::string size = std::to_string(faceTexels) + ".0";
    return "float4 fuel_cubeStrip(sampler2D s, float3 d) { float3 a = abs(d); float3 p; float f; "
           "if (a.x >= a.y && a.x >= a.z) { f = d.x > 0.0 ? 0.0 : 1.0; p = float3(d.x > 0.0 ? -d.z : d.z, -d.y, a.x); } "
           "else if (a.y >= a.z) { f = d.y > 0.0 ? 2.0 : 3.0; p = float3(d.x, d.y > 0.0 ? d.z : -d.z, a.y); } "
           "else { f = d.z > 0.0 ? 4.0 : 5.0; p = float3(d.z > 0.0 ? d.x : -d.x, -d.y, a.z); } "
           "float2 uv = clamp(p.xy / p.z * 0.5 + 0.5, 0.5 / " + size + ", 1.0 - 0.5 / " + size + "); "
           "return (float4)tex2D(s, float2(uv.x, (f + uv.y) / 6.0)); }";
}

namespace detail {

namespace {

const size_t kMaxRecursion = 64;   // r_ctor / r_alias / struct rewriting nesting

std::string itos(long long v) {
    char b[32];
    snprintf(b, sizeof b, "%lld", v);
    return b;
}

// re.match(r'<c>\d+$', s)
bool letter_digits(const std::string& s, char c) {
    if (s.size() < 2 || s[0] != c) return false;
    for (size_t i = 1; i < s.size(); ++i)
        if (!py_digit(s[i])) return false;
    return true;
}

int find_text(const Toks& t, const char* s, size_t from = 0) {
    for (size_t i = from; i < t.size(); ++i)
        if (t[i].text == s) return (int)i;
    return -1;
}
bool has_text(const Toks& t, const char* s) { return find_text(t, s) >= 0; }

std::string join(const std::vector<std::string>& v, const char* sep) {
    std::string r;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) r += sep;
        r += v[i];
    }
    return r;
}

// HALF_RE.sub: \b(half|fixed)([1-4](?:x[1-4])?)?\b -> 'float' + group 2
std::string half_to_float(const std::string& s) {
    std::string r;
    size_t n = s.size(), i = 0;
    while (i < n) {
        bool prev_word = i > 0 && py_word(s[i - 1]);
        size_t kl = 0;
        if (!prev_word) {
            if (s.compare(i, 4, "half") == 0) kl = 4;
            else if (s.compare(i, 5, "fixed") == 0) kl = 5;
        }
        if (kl) {
            size_t cand[3], nc = 0, e = i + kl;
            if (e < n && s[e] >= '1' && s[e] <= '4') {
                if (e + 2 < n && s[e + 1] == 'x' && s[e + 2] >= '1' && s[e + 2] <= '4') cand[nc++] = e + 3;
                cand[nc++] = e + 1;
            }
            cand[nc++] = e;
            bool done = false;
            for (size_t c = 0; c < nc; ++c) {
                size_t end = cand[c];
                if (end >= n || !py_word(s[end])) {            // \b after a word character
                    r += "float";
                    r.append(s, e, end - e);
                    i = end;
                    done = true;
                    break;
                }
            }
            if (done) continue;
        }
        r += s[i++];
    }
    return r;
}

// re.sub(r'\n[ \t]*\n(?:[ \t]*\n)+', '\n\n', s)
std::string collapse_blank_lines(const std::string& s) {
    std::string r;
    size_t n = s.size(), i = 0;
    while (i < n) {
        if (s[i] == '\n') {
            size_t j = i + 1;
            while (j < n && (s[j] == ' ' || s[j] == '\t')) ++j;
            if (j < n && s[j] == '\n') {
                ++j;
                int cnt = 0;
                for (;;) {
                    size_t k = j;
                    while (k < n && (s[k] == ' ' || s[k] == '\t')) ++k;
                    if (k < n && s[k] == '\n') { j = k + 1; cnt++; } else break;
                }
                if (cnt >= 1) { r += "\n\n"; i = j; continue; }
            }
        }
        r += s[i++];
    }
    return r;
}

class Translation {
public:
    Translation(const std::string& path, const Options& opt, ResolveFn resolve, void* user, Result* res)
        : path_(path), opt_(opt), resolve_(resolve), user_(user), res_(res) {
        defines_ = opt.defines;
        std::sort(defines_.begin(), defines_.end());
        defines_.erase(std::unique(defines_.begin(), defines_.end()), defines_.end());
        std::vector<std::string> d;
        for (size_t i = 0; i < defines_.size(); ++i)
            if (!defines_[i].empty()) d.push_back(defines_[i]);
        std::stable_sort(d.begin(), d.end(), LowerLess());
        defines_.swap(d);
    }
    bool run();
    const std::string& error() const { return err_; }

private:
    struct LowerLess { bool operator()(const std::string& a, const std::string& b) const { return py_lower(a) < py_lower(b); } };
    bool fail(const std::string& m) { if (err_.empty()) err_ = m; return false; }
    Manifest& man() { return res_->manifest; }
    void unhandled(const std::string& k) { res_->unhandled[k]++; }

    bool vs_register(const Item& it, bool* has, int* reg);
    void census(const Item& it);
    // rewriting passes
    void r_idents(Toks& toks);
    void r_attrs(Toks& toks);
    bool r_unroll(Toks& toks);
    bool r_clip(Toks& toks);
    bool r_ctor(const Toks& toks, Toks* out, size_t depth);
    bool r_intlit(Toks& toks);
    bool r_alias(const Toks& toks, Toks* out, size_t depth);
    // items
    bool emit();
    std::string prelude();
    bool emit_var(Item& it, const std::map<std::string, std::string>& sampler_use, std::set<int>& used_units, Toks* out, bool* skip);
    bool struct_members_regs(const std::string& sname, std::vector<UniformMember>* res);
    bool emit_struct(Item& it, Toks* out);
    bool emit_typedef(Item& it, Toks* out);
    bool emit_func(Item& it, Toks* out);
    // entry wrapper
    bool make_wrapper(std::string* wrapper);
    bool split_shared_struct(const std::string& sname, size_t idx, const std::string& pname, std::vector<std::string>& wparams,
                             std::vector<std::string>& pre, int* attr_n);
    std::string ren(const std::string& n) { return n == opt_.cg_entry ? "fuel_entry_" + n : n; }
    std::string vs_in_type(const std::string& ty);
    std::string vs_in_semantic(const std::string& sem, const std::string& name, const std::string& ty, int* attr_n);
    bool rewrite_in_struct(const std::string& sname, int* attr_n, size_t depth);
    void finish_out_struct(const std::string& sname);
    void rewrite_out_struct(Item* it, std::vector<std::string>* sems, size_t depth);
    void finish_manifest();

    std::string path_;
    Options opt_;
    ResolveFn resolve_; void* user_;
    Result* res_;
    std::string err_;
    std::vector<std::string> defines_;
    std::string main_id_;
    std::deque<Item> items_, extra_;
    std::vector<Item*> kept_;
    Item* entry_item_ = NULL;
    std::map<std::string, Item*> struct_by_name_;
    std::map<std::string, int> alias_;
    std::map<std::string, std::string> alias_type_;
    std::set<std::string> tex_used_, used_words_, calls_;
    std::set<std::string> lod_bias_used_;    // samplers of Options::lod_bias_samplers the program fetches from
    bool has_lod_bias(const std::string& sampler) const {
        const std::vector<std::string>& v = opt_.lod_bias_samplers;
        return opt_.stage == Stage::Pixel && std::find(v.begin(), v.end(), sampler) != v.end();
    }
    bool cube_strip_used_ = false;
    bool is_cube_strip(const std::string& sampler) const {
        const std::vector<std::string>& v = opt_.cube_strip_samplers;
        return opt_.stage == Stage::Pixel && std::find(v.begin(), v.end(), sampler) != v.end();
    }
    std::string out_struct_;
    std::string text_;
};

bool Translation::run() {
    Preproc pp(defines_, resolve_, user_);
    std::string e;
    if (!pp.run(path_, "", &e)) return fail(e);
    main_id_ = pp.main_id;
    std::string joined;
    for (size_t i = 0; i < pp.out.size(); ++i) {
        if (i) joined += '\n';
        joined += pp.out[i];
    }
    pp.out.clear();
    Toks toks = tokenize(joined);
    joined.clear();
    std::vector<Item> tmp;
    if (!split_items(toks, &tmp, &e)) return fail(e);
    toks.clear();
    for (size_t i = 0; i < tmp.size(); ++i) {
        items_.push_back(Item());
        items_.back().toks.swap(tmp[i].toks);
        classify(&items_.back());
    }
    tmp.clear();
    std::map<std::string, std::vector<Item*> > byname;
    for (size_t i = 0; i < items_.size(); ++i) {
        Item* it = &items_[i];
        for (std::set<std::string>::const_iterator n = it->names.begin(); n != it->names.end(); ++n) byname[*n].push_back(it);
    }
    Item* entry_item = NULL;
    {
        std::map<std::string, std::vector<Item*> >::iterator f = byname.find(opt_.entry);
        if (f != byname.end())
            for (size_t i = 0; i < f->second.size(); ++i)
                if (f->second[i]->kind == Kind::Func) { entry_item = f->second[i]; break; }
    }
    if (!entry_item) return fail("entry point not found: " + opt_.entry);
    // reachability
    std::set<Item*> keep;
    std::vector<Item*> work(1, entry_item);
    while (!work.empty()) {
        Item* it = work.back();
        work.pop_back();
        if (keep.count(it)) continue;
        keep.insert(it);
        for (std::set<std::string>::const_iterator d = it->deps.begin(); d != it->deps.end(); ++d) {
            std::map<std::string, std::vector<Item*> >::iterator f = byname.find(*d);
            if (f == byname.end()) continue;
            for (size_t i = 0; i < f->second.size(); ++i) {
                Item* o = f->second[i];
                if (!keep.count(o) && o != it) {
                    if (o->kind == Kind::Func && o->has_name && o->name == opt_.entry && o != entry_item) continue;
                    work.push_back(o);
                }
            }
        }
    }
    for (size_t i = 0; i < items_.size(); ++i)
        if (keep.count(&items_[i])) kept_.push_back(&items_[i]);
    // aliases of the c[] array (register(vs, cN)) need the array itself
    for (size_t i = 0; i < kept_.size(); ++i) {
        Item* it = kept_[i];
        if (it->kind == Kind::Var) {
            bool has;
            int r;
            if (!vs_register(*it, &has, &r)) return false;
            if (has && !(it->has_name && it->name == "c")) alias_[it->name] = r;
        }
    }
    if (!alias_.empty()) {
        bool have_c = false;
        for (size_t i = 0; i < kept_.size(); ++i)
            if (kept_[i]->kind == Kind::Var && kept_[i]->has_name && kept_[i]->name == "c") have_c = true;
        if (!have_c) {
            std::map<std::string, std::vector<Item*> >::iterator f = byname.find("c");
            if (f != byname.end())
                for (size_t i = 0; i < f->second.size(); ++i)
                    if (f->second[i]->kind == Kind::Var && !keep.count(f->second[i])) kept_.push_back(f->second[i]);
            std::set<Item*> ks(kept_.begin(), kept_.end());
            kept_.clear();
            for (size_t i = 0; i < items_.size(); ++i)
                if (ks.count(&items_[i])) kept_.push_back(&items_[i]);
        }
    }
    entry_item_ = entry_item;
    for (size_t i = 0; i < items_.size(); ++i) {
        Item* it = &items_[i];
        if ((it->kind == Kind::Struct || it->kind == Kind::Typedef) && it->has_name) struct_by_name_[it->name] = it;
    }
    return emit();
}

bool Translation::vs_register(const Item& it, bool* has, int* reg) {
    *has = false;
    const Toks& t = it.toks;
    int k = find_text(t, "register");
    if (k < 0) return true;
    int close = find_text(t, ")", (size_t)k);
    if (close < 0) return fail("internal: register without ')'");
    std::vector<std::string> args;
    for (int i = k + 2; i < close; ++i)
        if (t[i].text != ",") args.push_back(t[i].text);
    if (args.empty()) return fail("internal: register() without arguments");
    if (args[0] == "vs" && args.size() == 2 && letter_digits(args[1], 'c')) {
        *has = true;
        *reg = (int)py_int(args[1].substr(1));
    }
    return true;
}

// semantic census: only the parts that feed `unhandled` (the stats counters of the Python are survey output only)
void Translation::census(const Item& it) {
    const Toks& t = it.toks;
    size_t n = t.size();
    int qpend = 0;
    for (size_t k = 0; k < n; ++k) {
        const std::string& s = t[k].text;
        if (s == "?") {
            qpend++;
        } else if (s == ":" && qpend) {
            qpend--;
            continue;
        }
        if (is_unsupported_word(s)) unhandled("unsupported word: " + s);
        if (is_id(s)) {
            if (k + 1 < n && t[k + 1].text == "(" && !(k > 0 && t[k - 1].text == ".")) {
                if (is_intrinsic(s)) {
                } else if (type_re(s)) {
                } else if (s == "if" || s == "for" || s == "while" || s == "return" || s == "register" || s == "switch" || s == "asm") {
                } else {
                    calls_.insert(s);
                }
            }
        } else if (s == ":" && k + 1 < n && is_id(t[k + 1].text)) {
            bool m = known_semantic(t[k + 1].text, NULL, NULL);
            if (m && k > 0 && t[k - 1].text != "?") {
            } else if (t[k + 1].text != "register" && k > 1 && k + 2 < n &&
                       (t[k + 2].text == ";" || t[k + 2].text == "," || t[k + 2].text == ")" || t[k + 2].text == "{" ||
                        t[k + 2].text == "=") && !m) {
                unhandled("semantic: " + t[k + 1].text);
            }
        }
    }
}

// ---- rewriting passes
void Translation::r_idents(Toks& toks) {
    for (size_t i = 0; i < toks.size(); ++i) {
        std::string& s = toks[i].text;
        if (s == opt_.cg_entry) {
            s = "fuel_entry_" + s;
        } else if ((s == "texCube" || s == "texCUBE" || s == "GetCubeMap") && i + 2 < toks.size() && toks[i + 1].text == "(" &&
                   is_cube_strip(toks[i + 2].text)) {
            cube_strip_used_ = true;
            s = s == "GetCubeMap" ? "fuel_cubeStripNegZ" : "fuel_cubeStrip";
        } else if (s == "texCube") {
            s = "texCUBE";
        } else if (s == "tex2D" && i + 2 < toks.size() && toks[i + 1].text == "(" && has_lod_bias(toks[i + 2].text)) {
            lod_bias_used_.insert(toks[i + 2].text);
            s = "fuel_tex2D_" + toks[i + 2].text;
        } else if (tex_wrap(s)) {
            tex_used_.insert(s);
            s = "fuel_" + s;
        } else if (s == "sqrt" || s == "rsqrt") {
            s = "fuel_" + s;
        } else if (is_half_literal(s)) {
            s.resize(s.size() - 1);
        } else if (is_renamed_reserved(s)) {
            s = "r_" + s;
        }
    }
}

void Translation::r_attrs(Toks& toks) {
    Toks out;
    size_t i = 0;
    while (i < toks.size()) {
        if (toks[i].text == "[" && i + 2 < toks.size() && is_attr_name(toks[i + 1].text) && toks[i + 2].text == "]") {
            i += 3;
            continue;
        }
        out.push_back(toks[i]);
        ++i;
    }
    toks.swap(out);
}

// Constant-bound `for (int v = 0; v < N; ++v / v++)` (0 < N <= 32) -> unrolled scoped blocks so SceShaccCg never emits
// USSE dynamic secondary-attribute indexing (`sa[idx1 * 2 + K]`), which Vita3K's USSE->SPIR-V translator drops to zero.
bool Translation::r_unroll(Toks& toks) {
    Toks out;
    size_t i = 0;
    std::string e;
    while (i < toks.size()) {
        if (toks[i].text == "for" && i + 1 < toks.size() && toks[i + 1].text == "(") {
            long j = match_close(toks, i + 1, "(", ")", &e);
            if (j < 0) return fail(e);
            const size_t hlen = (size_t)j - (i + 2);
            bool match = false;
            std::string var;
            int bound = 0;
            if (hlen == 11) {
                const Tok* h = &toks[i + 2];
                const bool incOk = (h[9].text == h[1].text && h[10].text == "++") ||
                                   (h[9].text == "++" && h[10].text == h[1].text);
                if (h[0].text == "int" && is_id(h[1].text) && h[2].text == "=" && h[3].text == "0" &&
                    h[4].text == ";" && h[5].text == h[1].text && h[6].text == "<" && is_all_digits(h[7].text) &&
                    h[8].text == ";" && incOk) {
                    bound = (int)py_int(h[7].text);
                    if (bound > 0 && bound <= 32) {
                        var = h[1].text;
                        match = true;
                    }
                }
            }
            size_t b0 = (size_t)j + 1, b1 = b0;
            if (match && b0 < toks.size()) {
                if (toks[b0].text == "{") {
                    long closeBrace = match_close(toks, b0, "{", "}", &e);
                    if (closeBrace < 0) return fail(e);
                    b1 = (size_t)closeBrace + 1;
                } else {
                    int depth = 0;
                    size_t k = b0;
                    while (k < toks.size()) {
                        const std::string& st = toks[k].text;
                        if (st == "(" || st == "[" || st == "{") ++depth;
                        else if (st == ")" || st == "]" || st == "}") --depth;
                        else if (st == ";" && depth == 0) { b1 = k + 1; break; }
                        ++k;
                    }
                }
                if (b1 > b0) {
                    for (size_t k = b0; k < b1; ++k)
                        if (toks[k].text == "break" || toks[k].text == "continue" || toks[k].text == "for")
                            match = false;
                } else {
                    match = false;
                }
            } else {
                match = false;
            }
            if (match) {
                out.push_back({toks[i].ws, "{"});
                for (int k = 0; k < bound; ++k) {
                    Tok pre[] = {{" ", "{"}, {" ", "int"}, {" ", var}, {" ", "="}, {" ", itos(k)}, {"", ";"}};
                    out.insert(out.end(), pre, pre + 6);
                    out.insert(out.end(), toks.begin() + b0, toks.begin() + b1);
                    out.push_back({" ", "}"});
                }
                out.push_back({" ", "}"});
                i = b1;
                continue;
            }
        }
        out.push_back(toks[i]);
        ++i;
    }
    toks.swap(out);
    return true;
}

bool Translation::r_clip(Toks& toks) {
    Toks out;
    size_t i = 0;
    std::string e;
    while (i < toks.size()) {
        if (toks[i].text == "clip" && i + 1 < toks.size() && toks[i + 1].text == "(") {
            long j = match_close(toks, i + 1, "(", ")", &e);
            if (j < 0) return fail(e);
            std::string prev = out.empty() ? ";" : out.back().text;
            if (prev != ";" && prev != "{" && prev != "}" && prev != ")" && prev != "else")
                unhandled("clip() not in statement position");
            Tok a[] = {{toks[i].ws, "{"}, {" ", "if"}, {" ", "(any(("}};
            out.insert(out.end(), a, a + 3);
            out.insert(out.end(), toks.begin() + i + 2, toks.begin() + j);
            Tok b[] = {{"", ")"}, {" ", "<"}, {" ", "0)"}, {"", ")"}, {" ", "discard"}, {" ", ";"}, {" ", "}"}};
            out.insert(out.end(), b, b + 7);
            i = (size_t)j + 1;
            continue;
        }
        out.push_back(toks[i]);
        ++i;
    }
    toks.swap(out);
    return true;
}

bool Translation::r_ctor(const Toks& toks, Toks* outp, size_t depth) {
    if (depth > kMaxRecursion) return fail("constructor nesting too deep");
    Toks& out = *outp;
    size_t i = 0;
    std::string e;
    while (i < toks.size()) {
        const std::string& s = toks[i].text;
        if (type_re(s) && s.back() >= '2' && s.back() <= '4' && i + 1 < toks.size() && toks[i + 1].text == "(" &&
            !(!out.empty() && type_re(out.back().text))) {
            long j = match_close(toks, i + 1, "(", ")", &e);
            if (j < 0) return fail(e);
            std::vector<Toks> args = split_top(toks, i + 2, (size_t)j);
            if (args.size() == 1 && s.find('x') == std::string::npos) {
                Tok a[] = {{toks[i].ws, "(("}, {"", s}, {"", ")"}, {"", "("}};
                out.insert(out.end(), a, a + 4);
                if (!r_ctor(args[0], &out, depth + 1)) return false;
                Tok b = {"", "))"};
                out.push_back(b);
                i = (size_t)j + 1;
                continue;
            }
        }
        out.push_back(toks[i]);
        ++i;
    }
    return true;
}

// a bare integer literal as an argument of a standard-library function becomes a float literal
bool Translation::r_intlit(Toks& toks) {
    std::string e;
    for (size_t i = 0; i + 1 < toks.size(); ++i) {
        const std::string& s = toks[i].text;
        if (is_intrinsic(s) && toks[i + 1].text == "(" && !(i && toks[i - 1].text == ".")) {
            long j = match_close(toks, i + 1, "(", ")", &e);
            if (j < 0) return fail(e);
            std::vector<Range> parts = split_top_ranges(toks, i + 2, (size_t)j);
            for (size_t k = 0; k < parts.size(); ++k)
                if (parts[k].b - parts[k].a == 1 && is_all_digits(toks[parts[k].a].text)) toks[parts[k].a].text += ".0";
        }
    }
    return true;
}

// cache_mat0[expr] -> c[base + (expr)] (+ .xyz for float3 arrays)
bool Translation::r_alias(const Toks& toks, Toks* outp, size_t depth) {
    if (depth > kMaxRecursion) return fail("alias nesting too deep");
    Toks& out = *outp;
    size_t i = 0;
    std::string e;
    while (i < toks.size()) {
        const std::string& s = toks[i].text;
        if (alias_.count(s) && i + 1 < toks.size() && toks[i + 1].text == "[") {
            long j = match_close(toks, i + 1, "[", "]", &e);
            if (j < 0) return fail(e);
            int base = alias_[s];
            std::map<std::string, std::string>::const_iterator at = alias_type_.find(s);
            bool is3 = (at == alias_type_.end() ? std::string("float4") : at->second) == "float3";
            Tok a[] = {{toks[i].ws, is3 ? "(" : ""}, {"", "c"}, {"", "["}, {"", itos(base)}, {" ", "+"}, {" ", "("}};
            out.insert(out.end(), a, a + 6);
            Toks inner(toks.begin() + i + 2, toks.begin() + j);
            if (!r_alias(inner, &out, depth + 1)) return false;
            Tok b[] = {{"", ")"}, {"", "]"}};
            out.insert(out.end(), b, b + 2);
            if (is3) { Tok c = {"", ".xyz)"}; out.push_back(c); }
            i = (size_t)j + 1;
            continue;
        }
        out.push_back(toks[i]);
        ++i;
    }
    return true;
}

// ---- items
bool Translation::emit() {
    for (size_t i = 0; i < kept_.size(); ++i) census(*kept_[i]);
    std::string wrapper;
    if (!make_wrapper(&wrapper)) return false;   // also rewrites the semantics of the entry's structs in place
    for (size_t i = 0; i < kept_.size(); ++i) {
        Item* it = kept_[i];
        if (it->kind == Kind::Var && alias_.count(it->name)) {
            std::string ty;
            for (size_t k = 0; k < it->toks.size(); ++k)
                if (it->toks[k].text == "float3" || it->toks[k].text == "float4") { ty = it->toks[k].text; break; }
            if (ty.empty()) return fail("internal: alias without float3/float4");
            alias_type_[it->name] = ty;
        }
    }
    // sampler usage types for untyped `sampler`
    std::vector<const std::string*> alltext;
    for (size_t i = 0; i < kept_.size(); ++i)
        for (size_t k = 0; k < kept_[i]->toks.size(); ++k) alltext.push_back(&kept_[i]->toks[k].text);
    std::map<std::string, std::string> sampler_use;
    for (size_t k = 0; k < alltext.size(); ++k) {
        const std::string& s = *alltext[k];
        // ^tex(1D|2D|3D|CUBE|Cube)(proj|bias|lod|grad)?$
        if (s.compare(0, 3, "tex") == 0) {
            std::string kind;
            size_t p = 3;
            if (s.compare(p, 2, "1D") == 0 || s.compare(p, 2, "2D") == 0 || s.compare(p, 2, "3D") == 0) { kind = s.substr(p, 2); p += 2; }
            else if (s.compare(p, 4, "CUBE") == 0) { kind = "CUBE"; p += 4; }
            else if (s.compare(p, 4, "Cube") == 0) { kind = "CUBE"; p += 4; }
            if (!kind.empty()) {
                std::string suf = s.substr(p);
                if ((suf.empty() || suf == "proj" || suf == "bias" || suf == "lod" || suf == "grad") && k + 2 < alltext.size() &&
                    *alltext[k + 1] == "(")
                    sampler_use.insert(std::make_pair(*alltext[k + 2], kind));
            }
        }
        if (s == "texDepth2D" && k + 2 < alltext.size() && *alltext[k + 1] == "(")
            sampler_use.insert(std::make_pair(*alltext[k + 2], std::string("2D")));
    }
    std::vector<std::string> pieces;
    std::set<int> used_units;
    for (size_t i = 0; i < kept_.size(); ++i) {
        Item* it = kept_[i];
        if (it->kind != Kind::Var) continue;
        const Toks& t = it->toks;
        bool any = false;
        for (size_t k = 0; k < t.size(); ++k)
            if (is_sampler_type(t[k].text)) any = true;
        if (any) {
            int k = find_text(t, "register");
            if (k >= 0) {
                if ((size_t)k + 2 >= t.size()) return fail("internal: register without register name");
                const std::string& reg = t[k + 2].text;
                if (letter_digits(reg, 's')) used_units.insert((int)py_int(reg.substr(1)));
            }
        }
    }
    for (size_t i = 0; i < kept_.size(); ++i) {
        Item* it = kept_[i];
        Toks toks;
        if (it->kind == Kind::Var) {
            bool skip = false;
            if (!emit_var(*it, sampler_use, used_units, &toks, &skip)) return false;
            if (skip) continue;
        } else if (it->kind == Kind::Struct) {
            if (!emit_struct(*it, &toks)) return false;
        } else if (it->kind == Kind::Typedef) {
            if (!emit_typedef(*it, &toks)) return false;
        } else if (it->kind == Kind::Func) {
            if (!emit_func(*it, &toks)) return false;
        } else {
            toks = it->toks;
        }
        r_idents(toks);
        if (it->kind == Kind::Func || it->kind == Kind::Var) {
            r_attrs(toks);
            if (!r_unroll(toks)) return false;
            if (!r_clip(toks)) return false;
            Toks c;
            if (!r_ctor(toks, &c, 0)) return false;
            toks.swap(c);
            if (!r_intlit(toks)) return false;
            if (!alias_.empty()) {
                Toks a;
                if (!r_alias(toks, &a, 0)) return false;
                toks.swap(a);
            }
        }
        std::string piece = untok(toks);
        size_t a = 0, b = piece.size();                    // .strip('\n')
        while (a < b && piece[a] == '\n') ++a;
        while (b > a && piece[b - 1] == '\n') --b;
        pieces.push_back(piece.substr(a, b - a));
        for (size_t k = 0; k < toks.size(); ++k)
            if (is_id(toks[k].text)) used_words_.insert(toks[k].text);
    }
    std::string def_join;
    for (size_t i = 0; i < defines_.size(); ++i) {
        if (i) def_join += '#';
        def_join += defines_[i];
    }
    std::string header = "// generated by hlsl2cg.py v1 from " + path_basename(main_id_) + ":" + opt_.entry + " (" +
                         (opt_.stage == Stage::Vertex ? "vs" : "ps") + ") defines=[" + def_join + "]\n" +
                         "// PROTOTYPE OUTPUT: never compiled by SceShaccCg.\n";
    std::string body = prelude();
    for (size_t i = 0; i < pieces.size(); ++i) {
        if (i) body += "\n\n";
        body += pieces[i];
    }
    body += "\n\n";
    body += wrapper;
    body = collapse_blank_lines(body);
    if (!opt_.keep_half)
        body = half_to_float(body);              // half/fixed -> float, see docs/SHADERS.md 10
    text_ = header + body;
    finish_manifest();
    res_->cg = text_;
    return true;
}

// overloads and wrappers that make HLSL's implicit conversions explicit; only those the program uses
std::string Translation::prelude() {
    std::vector<std::string> out;
    for (std::set<std::string>::const_iterator n = tex_used_.begin(); n != tex_used_.end(); ++n) {
        const TexWrap* w = tex_wrap(*n);
        for (int e = 0; e < w->n; ++e) {
            const TexWrapEnt& ent = w->ent[e];
            std::string params, args;
            if (ent.extra) {
                for (int k = 0; k < 2; ++k) {
                    params += std::string(", ") + ent.extra + " g" + itos(k);
                    args += ", g" + itos(k);
                }
            }
            if (*n == "tex2Dproj") {
                out.push_back(std::string("float4 fuel_tex2Dproj(") + ent.sampler + " s, " + ent.coord +
                              " t) { return (float4)tex2D(s, t.xy / t.w); }");
            } else {
                out.push_back(std::string("float4 fuel_") + *n + "(" + ent.sampler + " s, " + ent.coord + " t" + params +
                              ") { return (float4)" + *n + "(s, t" + ent.swz + args + "); }");
            }
        }
    }
    for (const std::string& n : lod_bias_used_) {
        out.push_back(std::string("uniform float ") + kLodBiasPrefix + n + ";");
        for (int c = 2; c <= 4; ++c)
            out.push_back("float4 fuel_tex2D_" + n + "(sampler2D s, float" + itos(c) + " t) { return (float4)tex2Dbias(s, float4(t.xy, 0.0, " +
                          kLodBiasPrefix + n + ")); }");
    }
    if (cube_strip_used_) {
        out.push_back(CubeStripFunction(opt_.cube_strip_size));
        out.push_back("float4 fuel_cubeStripNegZ(sampler2D s, float3 d) { return fuel_cubeStrip(s, float3(d.xy, -d.z)); }");
    }
    if (used_words_.count("dot")) {
        static const char* const pairs[6][2] = {{"float4", "float3"}, {"float3", "float4"}, {"float4", "float2"},
                                                {"float2", "float4"}, {"float3", "float2"}, {"float2", "float3"}};
        for (int i = 0; i < 6; ++i) {
            std::string a = pairs[i][0], b = pairs[i][1];
            int n = std::min(a.back() - '0', b.back() - '0');
            std::string sw = std::string(".") + std::string("xyzw").substr(0, (size_t)n);
            out.push_back("float dot(" + a + " a, " + b + " b) { return dot(a" + sw + ", b" + sw + "); }");
        }
    }
    static const char* const roots[] = {"rsqrt", "sqrt"};  // D3D9 rsq takes the absolute value; compressed normals rely on it
    for (const char* name : roots)
        if (used_words_.count(std::string("fuel_") + name))
            out.push_back(std::string("float fuel_") + name + "(float x) { return " + name + "(abs(x)); }");
    if (opt_.keep_half) {
        // Mixed half/float overloads so original HLSL half lighting compiles cleanly in SceShaccCg without ambiguity.
        for (int n = 1; n <= 4; ++n) {
            const std::string h = n == 1 ? "half" : "half" + itos(n);
            const std::string f = n == 1 ? "float" : "float" + itos(n);
            const std::string sh = "(" + h + ")(half)";
            out.push_back(h + " lerp(" + h + " a, " + h + " b, float t) { return a + (b - a) * (half)t; }");
            out.push_back(h + " lerp(" + f + " a, " + f + " b, half t) { return (" + h + ")a + ((" + h + ")b - (" + h + ")a) * t; }");
            out.push_back(h + " lerp(" + h + " a, " + f + " b, half t) { return a + ((" + h + ")b - a) * t; }");
            out.push_back(h + " lerp(" + f + " a, " + h + " b, half t) { return (" + h + ")a + (b - (" + h + ")a) * t; }");
            out.push_back(h + " lerp(" + h + " a, " + f + " b, float t) { return a + ((" + h + ")b - a) * (half)t; }");
            out.push_back(h + " lerp(" + f + " a, " + h + " b, float t) { return (" + h + ")a + (b - (" + h + ")a) * (half)t; }");
            out.push_back(h + " min(" + h + " a, float b) { return min(a, " + sh + "b); }");
            out.push_back(h + " min(float a, " + h + " b) { return min(" + sh + "a, b); }");
            out.push_back(h + " max(" + h + " a, float b) { return max(a, " + sh + "b); }");
            out.push_back(h + " max(float a, " + h + " b) { return max(" + sh + "a, b); }");
            out.push_back(h + " pow(" + h + " a, float b) { return pow(a, " + sh + "b); }");
            out.push_back(h + " clamp(" + h + " x, float a, float b) { return clamp(x, " + sh + "a, " + sh + "b); }");
            out.push_back(h + " step(" + h + " a, float b) { return step(a, " + sh + "b); }");
            out.push_back(h + " step(float a, " + h + " b) { return step(" + sh + "a, b); }");
            if (n >= 2) {
                out.push_back(h + " lerp(" + h + " a, " + h + " b, " + f + " t) { return a + (b - a) * (" + h + ")t; }");
                out.push_back(h + " lerp(" + f + " a, " + f + " b, " + h + " t) { return (" + h + ")a + ((" + h + ")b - (" + h + ")a) * t; }");
                out.push_back("half dot(" + h + " a, " + f + " b) { return dot(a, (" + h + ")b); }");
                out.push_back("half dot(" + f + " a, " + h + " b) { return dot((" + h + ")a, b); }");
                out.push_back(h + " reflect(" + h + " i, " + f + " n) { return reflect(i, (" + h + ")n); }");
                out.push_back(h + " reflect(" + f + " i, " + h + " n) { return reflect((" + h + ")i, n); }");
                out.push_back(h + " min(" + h + " a, " + f + " b) { return min(a, (" + h + ")b); }");
                out.push_back(h + " min(" + f + " a, " + h + " b) { return min((" + h + ")a, b); }");
                out.push_back(h + " max(" + h + " a, " + f + " b) { return max(a, (" + h + ")b); }");
                out.push_back(h + " max(" + f + " a, " + h + " b) { return max((" + h + ")a, b); }");
                out.push_back(h + " min(half a, " + h + " b) { return min((" + h + ")a, b); }");
                out.push_back(h + " max(half a, " + h + " b) { return max((" + h + ")a, b); }");
                out.push_back(h + " min(" + h + " a, half b) { return min(a, (" + h + ")b); }");
                out.push_back(h + " max(" + h + " a, half b) { return max(a, (" + h + ")b); }");
                out.push_back(h + " pow(" + h + " a, half b) { return pow(a, (" + h + ")b); }");
            }
        }
        out.push_back("half3 mul(half3 v, float4x3 m) { return mul(v, (half3x3)m); }");
        out.push_back("half3 mul(half3 v, float3x3 m) { return mul(v, (half3x3)m); }");
        out.push_back("half3 mul(float3 v, half3x3 m) { return mul((half3)v, m); }");
        out.push_back("half fuel_rsqrt(half x) { return rsqrt(abs(x)); }");
        out.push_back("half fuel_sqrt(half x) { return sqrt(abs(x)); }");
        out.push_back("half2 fuel_rsqrt(half2 x) { return rsqrt(abs(x)); }");
        out.push_back("half3 fuel_rsqrt(half3 x) { return rsqrt(abs(x)); }");
        out.push_back("half4 fuel_rsqrt(half4 x) { return rsqrt(abs(x)); }");
    }
    if (used_words_.count("mul")) out.push_back("float3 mul(float3 v, float4x3 m) { return mul(v, (float3x3)m); }");
    // Intrinsics with leading scalar arguments and a later vector argument: HLSL promotes the scalars, SceShaccCg picks the scalar
    // overload and splats the x result (see SCALAR_FIRST in tools/hlsl2cg.py). Entry: word, scalar parameters, vector parameters.
    static const struct { const char* name; int ns, nv; } scalar_first[] = {
        {"atan2", 1, 1}, {"clamp", 1, 2}, {"fmod", 1, 1}, {"lerp", 2, 1}, {"max", 1, 1},
        {"min", 1, 1},   {"pow", 1, 1},   {"smoothstep", 2, 1}, {"step", 1, 1}};  // sorted by name
    for (size_t w = 0; w < sizeof(scalar_first) / sizeof(scalar_first[0]); ++w) {
        if (!used_words_.count(scalar_first[w].name)) continue;
        const int ns = scalar_first[w].ns, nv = scalar_first[w].nv;
        for (int n = 2; n <= 4; ++n) {
            const std::string vt = "float" + itos(n);
            std::string params, args;
            for (int k = 0; k < ns; ++k) {
                const char c = "abc"[k];
                params += (k ? ", float " : "float ") + std::string(1, c);
                std::string splat = vt + "(";
                for (int j = 0; j < n; ++j) splat += (j ? ", " : "") + std::string(1, c);
                args += (k ? ", " : "") + splat + ")";
            }
            for (int k = 0; k < nv; ++k) {
                const char c = "xyz"[k];
                params += ", " + vt + " " + std::string(1, c);
                args += ", " + std::string(1, c);
            }
            out.push_back(vt + " " + scalar_first[w].name + "(" + params + ") { return " + scalar_first[w].name + "(" + args + "); }");
        }
    }
    if (out.empty()) return "";
    return "// prelude: explicit forms of HLSL implicit conversions (see docs/SHADERS.md 10)\n" + join(out, "\n") + "\n\n";
}

bool Translation::emit_var(Item& it, const std::map<std::string, std::string>& sampler_use, std::set<int>& used_units, Toks* outp,
                           bool* skip) {
    Toks toks = it.toks;
    *skip = false;
    bool has_reg = false;
    std::vector<std::string> reg;
    int k = find_text(toks, "register");
    if (k >= 0) {
        int close = find_text(toks, ")", (size_t)k);
        if (close < 0) return fail("internal: register without ')'");
        for (int i = k + 2; i < close; ++i)
            if (toks[i].text != ",") reg.push_back(toks[i].text);
        if (reg.empty()) return fail("internal: register() without arguments");
        has_reg = true;
        // remove ': register(...)'   (toks[:k-1] + toks[close+1:]; k == 0 is the Python negative-index quirk)
        size_t keepn = k >= 1 ? (size_t)k - 1 : toks.size() - 1;
        Toks nt(toks.begin(), toks.begin() + keepn);
        nt.insert(nt.end(), toks.begin() + close + 1, toks.end());
        toks.swap(nt);
    }
    // samplers
    for (size_t i = 0; i < toks.size(); ++i) {
        const std::string& s = toks[i].text;
        if (!is_sampler_type(s)) continue;
        if (i + 1 >= toks.size()) return fail("internal: sampler without name");
        std::string name = toks[i + 1].text;
        std::string typ;
        if (!sampler_type_name(s, &typ)) {
            std::map<std::string, std::string>::const_iterator f = sampler_use.find(name);
            typ = "sampler" + (f == sampler_use.end() ? std::string("2D") : f->second);
        }
        if (is_cube_strip(name)) typ = "sampler2D";
        int unit;
        if (has_reg && letter_digits(reg.back(), 's')) {
            unit = (int)py_int(reg.back().substr(1));
        } else {
            unit = 0;
            while (used_units.count(unit)) ++unit;
            used_units.insert(unit);
        }
        Sampler sm;
        sm.name = name; sm.type = typ; sm.unit = unit;
        sm.has_register = has_reg;
        if (has_reg) sm.d3d_register = reg.back();
        man().samplers.push_back(sm);
        Tok a[] = {{"", "uniform"}, {" ", typ}, {" ", name}, {" ", ":"}, {" ", "TEXUNIT" + itos(unit)}, {"", ";"}};
        outp->assign(a, a + 6);
        return true;
    }
    bool is_static = has_text(toks, "static");
    bool has_init = has_text(toks, "=");
    if (!is_static && !has_init) {
        // uniform float4 name[N] / struct instance
        Uniform ent;
        ent.name = it.name;
        std::string typ = "?";
        for (size_t i = 0; i < toks.size(); ++i)
            if (type_re(toks[i].text) || struct_by_name_.count(toks[i].text)) { typ = toks[i].text; break; }
        ent.type = typ;
        ent.vs = has_reg && reg[0] == "vs";
        if (has_reg && letter_digits(reg.back(), 'c')) { ent.has_register = true; ent.d3d_register = (int)py_int(reg.back().substr(1)); }
        int b = find_text(toks, "[");
        if (b >= 0) {
            int e = find_text(toks, "]", (size_t)b);
            if (e < 0) return fail("internal: '[' without ']'");
            ent.has_array = true;
            for (int i = b; i <= e; ++i) ent.array += toks[i].text;
        }
        if (struct_by_name_.count(typ)) {
            ent.has_members = true;
            if (!struct_members_regs(typ, &ent.members)) return false;
        }
        if (!alias_.count(it.name)) {
            man().uniforms.push_back(ent);
        } else {
            ent.alias_of_c = true;
            man().uniforms.push_back(ent);
            *skip = true;
            return true;
        }
        Toks nt;
        for (size_t i = 0; i < toks.size(); ++i)
            if (toks[i].text != "const") nt.push_back(toks[i]);
        toks.swap(nt);
        if (!has_text(toks, "uniform")) {
            if (toks.empty()) return fail("internal: empty declaration");
            Toks u;
            Tok first = {toks[0].ws, "uniform"};
            u.push_back(first);
            for (size_t i = 0; i < toks.size(); ++i) {
                Tok x = toks[i];
                if (i == 0) x.ws = " ";
                u.push_back(x);
            }
            toks.swap(u);
        }
    }
    outp->swap(toks);
    return true;
}

bool Translation::struct_members_regs(const std::string& sname, std::vector<UniformMember>* res) {
    std::map<std::string, Item*>::const_iterator f = struct_by_name_.find(sname);
    if (f == struct_by_name_.end()) return true;
    const Toks& t = f->second->toks;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i].text == "register" && i > 1) {
            if (i + 2 >= t.size()) return fail("internal: register without register name");
            UniformMember m;
            m.name = t[i - 2].text;
            m.d3d_register = t[i + 2].text;
            res->push_back(m);
        }
    }
    return true;
}

bool Translation::emit_struct(Item& it, Toks* out) {
    const Toks& toks = it.toks;
    std::string e;
    size_t i = 0;
    while (i < toks.size()) {
        if (toks[i].text == ":" && i + 1 < toks.size() && toks[i + 1].text == "register") {
            long close = match_close(toks, i + 2, "(", ")", &e);
            if (close < 0) return fail(e);
            bool any = false;
            for (long k = (long)i + 3; k < close; ++k)
                if (toks[k].text != ",") any = true;
            if (!any) return fail("internal: register() without arguments");
            i = (size_t)close + 1;
            continue;
        }
        out->push_back(toks[i]);
        // D3D9 shader model 3 does not clamp a COLOR interpolator, the Vita clamps it to 0..1. The world particles pass their
        // emissive light in one, far above 1: (4.2, 1.4, 0.85) for the red signal smoke, which clamped comes out white.
        // Wheel dust (sfx.h) passes the sky light of its shadowed side in one, 4.15 in the blue at night. Plants and grass pass
        // twice their colour: the red of desert soil goes above 1, clamped the dry grass of the canyon was grey-green.
        if (toks[i].text == "COLOR0" && i >= 2 &&
            ((it.name == "VS_ScatOutput" && toks[i - 2].text == "emissive") ||
             (it.name == "VS_SfxSoftOut" && toks[i - 2].text == "skylight") ||
             (it.name == "VS_GroundRotShapeOutput" && toks[i - 2].text == "vcolor")))
            out->back().text = "TEXCOORD9";
        ++i;
    }
    return true;     // rewrite_struct_semantics is a no-op in the Python
}

// typedef struct { ... } NAME ;   ->   struct NAME { ... } ;
bool Translation::emit_typedef(Item& it, Toks* out) {
    const Toks& t = it.toks;
    if (t.size() < 3) return fail("internal: short typedef");
    if (t[1].text != "struct" || t[2].text != "{") {
        unhandled("typedef of non-struct");
        *out = t;
        return true;
    }
    if (t.size() < 5) return fail("internal: short typedef");
    std::string name = t[t.size() - 2].text;
    Tok a = {t[0].ws, "struct"}, b = {" ", name};
    out->push_back(a);
    out->push_back(b);
    out->insert(out->end(), t.begin() + 2, t.end() - 2);
    out->push_back(t.back());
    return true;
}

// default arguments -> overload
bool Translation::emit_func(Item& it, Toks* out) {
    const Toks& toks = it.toks;
    std::string e;
    int p = find_text(toks, "(");
    // The port's clip space has z = 2 d - 1 (ClipZFixup), so texDepth2D returns a sampled depth d in that space, like
    // the shader's own position.z / w. gInvProjMatrix is composed with the same mapping (uniform_layout.cpp). The sample
    // is taken at full precision: a half cannot resolve the depths near 1.
    if (p > 0 && it.toks[(size_t)p - 1].text == "texDepth2D") {
        for (size_t i = (size_t)p; i < it.toks.size(); ++i) {
            if (it.toks[i].text == "tex2D") it.toks[i].text = "f4tex2D";
            if (it.toks[i].text != "return") continue;
            size_t j = i + 1;
            while (j < it.toks.size() && it.toks[j].text != ";") ++j;
            if (j == it.toks.size()) return fail("texDepth2D: return without ';'");
            const Tok open[] = {{" ", "2.0"}, {" ", "*"}, {" ", "("}};
            const Tok close[] = {{"", ")"}, {" ", "-"}, {" ", "1.0"}};
            it.toks.insert(it.toks.begin() + (long)j, close, close + 3);
            it.toks.insert(it.toks.begin() + (long)i + 1, open, open + 3);
            i += 3;
        }
    }
    long q = match_close(toks, (size_t)p, "(", ")", &e);
    if (q < 0) return fail(e);
    std::vector<Toks> params = split_top(toks, (size_t)p + 1, (size_t)q);
    bool any_default = false;
    for (size_t i = 0; i < params.size(); ++i)
        if (has_text(params[i], "=")) any_default = true;
    if (!any_default) {
        *out = toks;
        return true;
    }
    std::vector<Toks> clean, defaults;
    for (size_t i = 0; i < params.size(); ++i) {
        int k = find_text(params[i], "=");
        if (k >= 0) {
            defaults.push_back(Toks(params[i].begin() + k + 1, params[i].end()));
            clean.push_back(Toks(params[i].begin(), params[i].begin() + k));
        } else {
            clean.push_back(params[i]);
        }
    }
    Toks full(toks.begin(), toks.begin() + p + 1);
    for (size_t n = 0; n < clean.size(); ++n) {
        if (n) { Tok c = {" ", ","}; full.push_back(c); }
        full.insert(full.end(), clean[n].begin(), clean[n].end());
    }
    full.insert(full.end(), toks.begin() + q, toks.end());
    size_t nd = defaults.size();
    size_t nshort = clean.size() - nd;
    if (p < 1) return fail("internal: function without name");
    Toks ret(toks.begin(), toks.begin() + p - 1);
    std::string fname = toks[p - 1].text;
    if (opt_.entry == fname) unhandled("default parameter on entry point");
    Toks sp;
    std::vector<std::string> argn;
    for (size_t n = 0; n < nshort; ++n) {
        if (n) { Tok c = {" ", ","}; sp.push_back(c); }
        sp.insert(sp.end(), clean[n].begin(), clean[n].end());
        Param pr;
        if (!parse_param(clean[n], &pr, &e)) return fail(e);
        argn.push_back(pr.name);
    }
    std::vector<std::string> dparts;
    for (size_t n = 0; n < defaults.size(); ++n) dparts.push_back(py_strip(untok(defaults[n])));
    argn.push_back(join(dparts, ", "));
    std::string call = fname + "(" + join(argn, ", ") + ")";
    bool is_void = false;
    for (size_t i = 0; i < ret.size(); ++i)
        if (ret[i].text == "void") is_void = true;
    std::string over = "\n" + py_strip(untok(ret)) + " " + fname + "(" + py_strip(untok(sp)) + ")\n{\n\t" +
                       (is_void ? "" : "return ") + call + ";\n}";
    *out = full;
    Toks ot = tokenize(over);
    out->insert(out->end(), ot.begin(), ot.end());
    return true;
}

// ---- entry wrapper
bool Translation::make_wrapper(std::string* wrapper) {
    Item* it = entry_item_;
    const Toks& toks = it->toks;
    std::string e;
    int p = find_text(toks, "(");
    long q = match_close(toks, (size_t)p, "(", ")", &e);
    if (q < 0) return fail(e);
    std::vector<std::string> ret;
    {
        size_t lim = p >= 1 ? (size_t)p - 1 : toks.size() - 1;
        for (size_t i = 0; i < lim; ++i)
            if (!is_qualifier(toks[i].text)) ret.push_back(toks[i].text);
    }
    bool has_retsem = false;
    std::string retsem;
    if ((size_t)q + 1 >= toks.size()) return fail("internal: function ends at ')'");
    if (toks[q + 1].text == ":") {
        if ((size_t)q + 2 >= toks.size()) return fail("internal: missing return semantic");
        has_retsem = true;
        retsem = toks[q + 2].text;
    }
    std::vector<Param> params;
    {
        std::vector<Toks> sp = split_top(toks, (size_t)p + 1, (size_t)q);
        for (size_t i = 0; i < sp.size(); ++i) {
            if (sp[i].empty()) continue;
            Param pr;
            if (!parse_param(sp[i], &pr, &e)) return fail(e);
            params.push_back(pr);
        }
    }
    bool is_void = ret.size() == 1 && ret[0] == "void";
    std::vector<size_t> out_params;
    for (size_t i = 0; i < params.size(); ++i) {
        const std::vector<std::string>& qu = params[i].quals;
        if (std::find(qu.begin(), qu.end(), "out") != qu.end() || std::find(qu.begin(), qu.end(), "inout") != qu.end())
            out_params.push_back(i);
    }
    if (out_params.size() > 1) return fail("entry point with several out parameters");
    if (!out_params.empty() && !is_void) return fail("entry point with return value and out parameter");
    std::vector<std::string> wparams, pre, args;
    int attr_n = 0;
    struct InStruct { std::string ty; size_t idx; std::string name; };
    std::vector<InStruct> in_structs;
    const bool vs = opt_.stage == Stage::Vertex;
    for (size_t pi = 0; pi < params.size(); ++pi) {
        const Param& prm = params[pi];
        const std::string& n = prm.name;
        const std::string& ty = prm.type;
        if (!out_params.empty() && out_params[0] == pi) {
            pre.push_back(ty + " " + n + ";");
            args.push_back(n);
            out_struct_ = ty;
            continue;
        }
        if (prm.has_sem && prm.sem == "VPOS") {
            wparams.push_back("float4 " + n + "_wpos : WPOS");
            pre.push_back(ty + " " + n + " = " + n + "_wpos.xy - float2(" + opt_.wpos_bias + ", " + opt_.wpos_bias + ");");
            args.push_back(n);
            man().uses_wpos = true;
            continue;
        }
        if (prm.has_sem && vs) {
            std::string sem = vs_in_semantic(prm.sem, n, ty, &attr_n);
            std::string vty = vs_in_type(ty);
            wparams.push_back(vty + " " + n + " : " + sem);
            args.push_back(vty == ty ? n : "(" + ty + ")" + n);
            continue;
        }
        if (prm.has_sem) {
            wparams.push_back(ty + " " + n + " : " + prm.sem);
        } else {
            wparams.push_back(ty + " " + n);
            if (vs) {
                InStruct s = {ty, wparams.size() - 1, n};
                in_structs.push_back(s);
            }
        }
        args.push_back(n);
    }
    if (vs) {
        std::string outname = !out_params.empty() ? params[out_params[0]].type : join(ret, " ");
        for (size_t i = 0; i < in_structs.size(); ++i) {
            if (in_structs[i].ty == outname) {
                if (!split_shared_struct(in_structs[i].ty, in_structs[i].idx, in_structs[i].name, wparams, pre, &attr_n)) return false;
            } else {
                if (!rewrite_in_struct(in_structs[i].ty, &attr_n, 0)) return false;
            }
        }
    }
    // out struct / return
    std::string rtype, retsem2, call, tail, sname;
    if (!out_params.empty()) {
        rtype = out_struct_;
        const Param& op = params[out_params[0]];
        if (op.has_sem && !op.sem.empty())    // out float4 oPosition : POSITION  (the semantic moves to the return value)
            retsem2 = " : " + (op.sem == "POSITION0" ? std::string("POSITION") : op.sem == "COLOR0" ? std::string("COLOR") : op.sem);
        call = ren(opt_.entry) + "(" + join(args, ", ") + ");";
        tail = "\treturn " + op.name + ";";
        sname = rtype;
    } else {
        rtype = join(ret, " ");
        if (has_retsem && !retsem.empty())
            retsem2 = " : " + ((retsem == "COLOR" || retsem == "COLOR0") ? std::string("COLOR") : retsem);
        call = !is_void ? rtype + " r = " + ren(opt_.entry) + "(" + join(args, ", ") + ");" : ren(opt_.entry) + "(" + join(args, ", ") + ");";
        tail = !is_void ? "\treturn r;" : "";
        sname = rtype;
    }
    finish_out_struct(sname);
    if (!err_.empty()) return false;
    if (opt_.stage == Stage::Pixel && man().color_targets == 1 && (!out_params.empty() || !is_void)) {
        const std::string ret_var = !out_params.empty() ? params[out_params[0]].name : std::string("r");
        wparams.push_back("uniform float4 gAlphaTest");
        tail = "\tfloat _fuel_a = floor(saturate(" + ret_var + ".w) * 255.0f + 0.5f);\n"
               "\tif (gAlphaTest.z != 0.0f && !(_fuel_a > gAlphaTest.x)) discard;\n"
               "\treturn " + ret_var + ";";
    }
    std::string w = rtype + " " + opt_.cg_entry + "(" + join(wparams, ", ") + ")" + retsem2 + "\n{\n";
    for (size_t i = 0; i < pre.size(); ++i) w += "\t" + pre[i] + "\n";
    w += "\t" + call + "\n" + tail + "\n}\n";
    *wrapper = w;
    return true;
}

// a struct that is the vertex input and the output: the input gets a copy NAME_fuel_in whose semantics are ATTRn;
// the wrapper copies its members into the original struct, which keeps the output semantics.
bool Translation::split_shared_struct(const std::string& sname, size_t idx, const std::string& pname, std::vector<std::string>& wparams,
                                      std::vector<std::string>& pre, int* attr_n) {
    std::map<std::string, Item*>::iterator f = struct_by_name_.find(sname);
    if (f == struct_by_name_.end()) return fail("internal: unknown struct " + sname);
    Item* it = f->second;
    extra_.push_back(Item());
    Item* cp = &extra_.back();
    cp->toks = it->toks;
    cp->kind = Kind::Struct;
    cp->name = sname + "_fuel_in"; cp->has_name = true;
    cp->names.insert(cp->name);
    for (size_t i = 0; i < cp->toks.size(); ++i)
        if (cp->toks[i].text == sname) cp->toks[i].text = cp->name;
    struct_by_name_[cp->name] = cp;
    if (!rewrite_in_struct(cp->name, attr_n, 0)) return false;
    std::vector<std::string> members;
    const Toks& t = cp->toks;
    for (size_t k = 2; k + 2 < t.size(); ++k)
        if (t[k].text == ":" && t[k + 2].text == ";" && t[k + 1].text != "register") members.push_back(t[k - 1].text);
    size_t pos = kept_.size();
    for (size_t k = 0; k < kept_.size(); ++k)
        if (kept_[k] == it) { pos = k; break; }
    if (pos == kept_.size()) return fail("internal: shared struct is not kept");
    kept_.insert(kept_.begin() + pos + 1, cp);
    wparams[idx] = cp->name + " " + pname + "_in";
    pre.push_back(sname + " " + pname + ";");
    for (size_t m = 0; m < members.size(); ++m) pre.push_back(pname + "." + members[m] + " = " + pname + "_in." + members[m] + ";");
    return true;
}

std::string Translation::vs_in_type(const std::string& ty) {
    std::string suf;
    if (int_type(ty, &suf)) return "float" + suf;
    return ty;
}

std::string Translation::vs_in_semantic(const std::string& sem, const std::string& name, const std::string& ty, int* attr_n) {
    std::string usage, idx;
    if (!known_semantic(sem, &usage, &idx)) {
        unhandled("vertex input semantic: " + sem);
        return sem;
    }
    VsInput v;
    v.name = name; v.usage = usage; v.index = (int)py_int(idx); v.type = ty;
    int n = (*attr_n)++;
    v.cg = "ATTR" + itos(n);
    man().vs_inputs.push_back(v);
    if (n >= 16) unhandled("more than 16 vertex attributes");
    return v.cg;
}

bool Translation::rewrite_in_struct(const std::string& sname, int* attr_n, size_t depth) {
    if (depth > kMaxRecursion) return fail("struct nesting too deep");
    std::map<std::string, Item*>::iterator f = struct_by_name_.find(sname);
    if (f == struct_by_name_.end()) return fail("unknown input struct " + sname);
    Toks& toks = f->second->toks;
    for (size_t i = 0; i < toks.size(); ++i) {
        if (toks[i].text == ":" && i + 2 < toks.size() && toks[i + 2].text == ";" && is_id(toks[i + 1].text) &&
            toks[i + 1].text != "register") {
            if (i < 2) return fail("internal: semantic without declarator");
            std::string name = toks[i - 1].text;
            std::string ty = toks[i - 2].text;
            toks[i + 1].text = vs_in_semantic(toks[i + 1].text, name, ty, attr_n);
            toks[i - 2].text = vs_in_type(ty);
        } else if (toks[i].text == ";" && i >= 2 && struct_by_name_.count(toks[i - 2].text) && toks[i - 2].text != sname) {
            if (!rewrite_in_struct(toks[i - 2].text, attr_n, depth + 1)) return false;
        }
    }
    return true;
}

void Translation::finish_out_struct(const std::string& sname) {
    std::vector<std::string> sems;
    std::map<std::string, Item*>::iterator f = struct_by_name_.find(sname);
    if (f != struct_by_name_.end()) rewrite_out_struct(f->second, &sems, 0);
    else if (type_re(sname)) sems.push_back("COLOR");
    man().outputs = sems;
    if (opt_.stage == Stage::Pixel) {
        int colors = 0;
        for (size_t i = 0; i < sems.size(); ++i)
            if (sems[i].compare(0, 5, "COLOR") == 0) colors++;
        man().has_color_targets = true;
        man().color_targets = colors;
        if (colors > 1) unhandled("MRT: pixel shader writes " + itos(colors) + " colour outputs");
    }
}

void Translation::rewrite_out_struct(Item* it, std::vector<std::string>* sems, size_t depth) {
    if (depth > kMaxRecursion) { fail("struct nesting too deep"); return; }
    Toks& toks = it->toks;
    for (size_t i = 0; i < toks.size(); ++i) {
        if (toks[i].text == ":" && i + 2 < toks.size() && toks[i + 2].text == ";" && is_id(toks[i + 1].text)) {
            std::string s = toks[i + 1].text;
            if (opt_.stage == Stage::Vertex && s == "POSITION0") {
                toks[i + 1].text = "POSITION";
                s = "POSITION";
            }
            if (opt_.stage == Stage::Vertex && s.compare(0, 3, "CLP") == 0) unhandled("clip-distance output semantic " + s);
            sems->push_back(s);
        } else if (toks[i].text == ";" && i >= 2 && struct_by_name_.count(toks[i - 2].text) && toks[i - 2].text != it->name) {
            rewrite_out_struct(struct_by_name_[toks[i - 2].text], sems, depth + 1);
        }
    }
}

void Translation::finish_manifest() {
    int n = (int)man().samplers.size();
    if (n > 16) unhandled("more than 16 samplers (" + itos(n) + ")");
    for (size_t i = 0; i < man().samplers.size(); ++i)
        if (man().samplers[i].unit >= 16) unhandled("texture unit >= 16");
    for (std::set<std::string>::const_iterator c = calls_.begin(); c != calls_.end(); ++c) {
        bool defined = false;
        for (size_t i = 0; i < kept_.size(); ++i)
            if (kept_[i]->names.count(*c)) { defined = true; break; }
        if (!defined && !is_intrinsic(*c) && !type_re(*c)) unhandled("call to unknown function " + *c);
        else if (is_intrinsic(*c) && intrinsic_none(*c)) unhandled("intrinsic without Cg equivalent: " + *c);
    }
}

}  // namespace
}  // namespace detail

bool translate(const std::string& file, const Options& opt, ResolveFn resolve, void* user, Result* result) {
    *result = Result();
    detail::Translation tr(file, opt, resolve, user, result);
    result->ok = tr.run();
    if (!result->ok) result->error = tr.error();
    return result->ok;
}

}  // namespace hlsl2cg
