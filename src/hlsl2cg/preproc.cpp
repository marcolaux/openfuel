// Python: "preprocessor" section of hlsl2cg.py (strip_comments, load_source, Preproc incl. the #if evaluator).
#include <cstdio>
#include <cstdlib>
#include "internal.h"

namespace hlsl2cg {
namespace detail {

static const size_t kMaxPreprocessed = 16u << 20;      // bytes of preprocessed text; bounds macro blow-up
static const size_t kMaxHide = 200;                     // macro expansion nesting (Python would hit its recursion limit)

std::string path_basename(const std::string& id) {
    size_t p = id.find_last_of("/\\:");
    return p == std::string::npos ? id : id.substr(p + 1);
}

// strip_comments(t).split('\n')
void strip_comments(const std::string& raw, std::vector<std::string>* lines) {
    std::string t;
    t.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {                      // \r\n -> \n, \r -> \n
        if (raw[i] == '\r') {
            t += '\n';
            if (i + 1 < raw.size() && raw[i + 1] == '\n') ++i;
        } else {
            t += raw[i];
        }
    }
    std::string u;                                                  // /\*.*?\*/ -> as many \n as the comment had
    size_t i = 0;
    for (;;) {
        size_t a = t.find("/*", i);
        size_t b = a == std::string::npos ? a : t.find("*/", a + 2);
        if (b == std::string::npos) { u.append(t, i, std::string::npos); break; }
        u.append(t, i, a - i);
        for (size_t k = a; k < b + 2; ++k)
            if (t[k] == '\n') u += '\n';
        i = b + 2;
    }
    std::string v;                                                  // //[^\n]* -> ''
    for (i = 0; i < u.size();) {
        if (u[i] == '/' && i + 1 < u.size() && u[i + 1] == '/') {
            while (i < u.size() && u[i] != '\n') ++i;
        } else {
            v += u[i++];
        }
    }
    std::string w;                                                  // \\\n -> ' '
    for (i = 0; i < v.size(); ++i) {
        if (v[i] == '\\' && i + 1 < v.size() && v[i + 1] == '\n') { w += ' '; ++i; }
        else w += v[i];
    }
    lines->clear();
    size_t s = 0;
    for (;;) {
        size_t e = w.find('\n', s);
        if (e == std::string::npos) { lines->push_back(w.substr(s)); break; }
        lines->push_back(w.substr(s, e - s));
        s = e + 1;
    }
}

// ---- Python expression evaluator for #if (the Python calls eval() on a restricted character set)
namespace {
struct PyEval {
    std::string s; size_t p = 0; std::string err; int dead = 0;   // dead: inside a short-circuited operand (no run-time errors)
    bool ws() { while (p < s.size() && py_space(s[p])) ++p; return true; }
    bool at(const char* op) { ws(); return s.compare(p, strlen_(op), op) == 0; }
    static size_t strlen_(const char* o) { size_t n = 0; while (o[n]) ++n; return n; }
    bool word(const char* w) {                       // keyword at p, not followed by a letter
        ws();
        size_t n = strlen_(w);
        if (s.compare(p, n, w) != 0) return false;
        return !(p + n < s.size() && py_alpha(s[p + n]));
    }
    bool fail(const char* m) { if (err.empty()) err = m; return false; }
    bool rt_fail(const char* m) { return dead > 0 ? true : fail(m); }
    // each parse function returns false on error
    bool or_test(long long* v) {
        if (!and_test(v)) return false;
        while (word("or")) { p += 2; long long r; bool d = *v != 0; dead += d; bool ok = and_test(&r); dead -= d; if (!ok) return false; if (!*v) *v = r; }
        return true;
    }
    bool and_test(long long* v) {
        if (!not_test(v)) return false;
        while (word("and")) { p += 3; long long r; bool d = *v == 0; dead += d; bool ok = not_test(&r); dead -= d; if (!ok) return false; if (*v) *v = r; }
        return true;
    }
    bool not_test(long long* v) {
        if (word("not")) { p += 3; long long r; if (!not_test(&r)) return false; *v = !r; return true; }
        return comparison(v);
    }
    bool cmpop(int* op) {
        ws();
        if (at("<=")) { p += 2; *op = 1; return true; }
        if (at(">=")) { p += 2; *op = 2; return true; }
        if (at("==")) { p += 2; *op = 3; return true; }
        if (at("!=")) { p += 2; *op = 4; return true; }
        if (at("<<") || at("<>")) return false;
        if (at(">>")) return false;
        if (at("<")) { p += 1; *op = 5; return true; }
        if (at(">")) { p += 1; *op = 6; return true; }
        return false;
    }
    bool comparison(long long* v) {
        long long a;
        if (!bor(&a)) return false;
        int op;
        bool chained = false, result = true;
        while (cmpop(&op)) {
            long long b;
            if (!bor(&b)) return false;
            bool r = op == 1 ? a <= b : op == 2 ? a >= b : op == 3 ? a == b : op == 4 ? a != b : op == 5 ? a < b : a > b;
            result = result && r;
            chained = true;
            a = b;
        }
        if (chained) { *v = result ? 1 : 0; return true; }
        *v = a;
        return true;
    }
    bool bor(long long* v) {
        if (!bxor(v)) return false;
        for (;;) { ws(); if (p < s.size() && s[p] == '|' && !at("||")) { ++p; long long r; if (!bxor(&r)) return false; *v |= r; } else return true; }
    }
    bool bxor(long long* v) {
        if (!band(v)) return false;
        for (;;) { ws(); if (p < s.size() && s[p] == '^') { ++p; long long r; if (!band(&r)) return false; *v ^= r; } else return true; }
    }
    bool band(long long* v) {
        if (!shift(v)) return false;
        for (;;) { ws(); if (p < s.size() && s[p] == '&') { ++p; long long r; if (!shift(&r)) return false; *v &= r; } else return true; }
    }
    bool shift(long long* v) {
        if (!arith(v)) return false;
        for (;;) {
            ws();
            bool l = at("<<"), r = at(">>");
            if (!l && !r) return true;
            p += 2;
            long long b;
            if (!arith(&b)) return false;
            if (b < 0) { if (!rt_fail("negative shift count")) return false; b = 0; }
            if (l) { if (b > 62) { if (!rt_fail("shift too large")) return false; b = 0; } *v = (long long)((unsigned long long)*v << b); }
            else *v = b > 62 ? (*v < 0 ? -1 : 0) : (*v >> b);
        }
    }
    bool arith(long long* v) {
        if (!term(v)) return false;
        for (;;) {
            ws();
            if (p < s.size() && (s[p] == '+' || s[p] == '-')) {
                char c = s[p++]; long long r;
                if (!term(&r)) return false;
                *v = c == '+' ? *v + r : *v - r;
            } else return true;
        }
    }
    bool term(long long* v) {
        if (!factor(v)) return false;
        for (;;) {
            ws();
            if (at("**")) return true;                       // handled in power()
            if (at("//") || (p < s.size() && (s[p] == '*' || s[p] == '%'))) {
                char c = s[p]; if (c == '/') p += 2; else ++p;
                long long r;
                if (!factor(&r)) return false;
                if (c == '*') *v = *v * r;
                else {
                    if (r == 0) { if (!rt_fail("division by zero")) return false; *v = 0; continue; }
                    long long q = *v / r, m = *v % r;
                    if (m != 0 && ((m < 0) != (r < 0))) { q -= 1; m += r; }
                    *v = c == '/' ? q : m;
                }
            } else return true;
        }
    }
    bool factor(long long* v) {
        ws();
        if (p < s.size() && (s[p] == '+' || s[p] == '-' || s[p] == '~')) {
            char c = s[p++];
            if (!factor(v)) return false;
            *v = c == '+' ? *v : c == '-' ? -*v : ~*v;
            return true;
        }
        return power(v);
    }
    bool power(long long* v) {
        if (!atom(v)) return false;
        ws();
        if (at("**")) {
            p += 2;
            long long e;
            if (!factor(&e)) return false;
            if (e < 0) { if (!rt_fail("negative power")) return false; e = 0; }
            long long r = 1;
            for (long long k = 0; k < e && k < 64; ++k) r *= *v;
            *v = r;
        }
        return true;
    }
    bool atom(long long* v) {
        ws();
        if (p < s.size() && s[p] == '(') {
            ++p;
            if (!or_test(v)) return false;
            ws();
            if (p < s.size() && s[p] == ')') { ++p; return true; }
            return fail("expected )");
        }
        if (p < s.size() && py_digit(s[p])) {
            size_t b = p;
            while (p < s.size() && py_digit(s[p])) ++p;
            if (p - b > 1 && s[b] == '0')
                for (size_t k = b; k < p; ++k)
                    if (s[k] != '0') return fail("leading zeros in decimal integer literal");
            *v = py_int(s.substr(b, p - b));
            return true;
        }
        return fail("syntax error");
    }
};
}  // namespace

static std::string replace_all(const std::string& s, const char* from, const char* to) {
    std::string r;
    size_t n = 0;
    while (from[n]) ++n;
    size_t i = 0;
    for (;;) {
        size_t a = s.find(from, i);
        if (a == std::string::npos) { r.append(s, i, std::string::npos); break; }
        r.append(s, i, a - i);
        r += to;
        i = a + n;
    }
    return r;
}

Preproc::Preproc(const std::vector<std::string>& defines, ResolveFn resolve, void* user) : resolve_(resolve), user_(user) {
    for (size_t i = 0; i < defines.size(); ++i) {
        Macro m; m.body = "1";
        macros_[defines[i]] = m;
    }
    Macro m; m.body = "1";
    macros_["_PC"] = m;
}

// "text[j] == '(' ; returns (args, index after ')')"
Preproc::Status Preproc::parse_args(const std::string& text, size_t j, std::vector<std::string>* args, size_t* next) {
    int depth = 0;
    std::string cur;
    for (size_t i = j; i < text.size(); ++i) {
        char c = text[i];
        if (c == '(') {
            depth++;
            if (depth > 1) cur += c;
        } else if (c == ')') {
            depth--;
            if (depth == 0) {
                args->push_back(py_strip(cur));
                *next = i + 1;
                return kOk;
            }
            cur += c;
        } else if (c == ',' && depth == 1) {
            args->push_back(py_strip(cur));
            cur.clear();
        } else {
            cur += c;
        }
    }
    return kNeedMore;
}

Preproc::Status Preproc::expand(const std::string& text, std::string* result) {
    if (hide_.size() > kMaxHide) { err_ = "macro expansion nested too deep"; return kError; }
    std::string out;
    size_t i = 0, n = text.size();
    for (;;) {
        if (i >= n) break;
        size_t s = i;
        while (s < n && !(py_alpha(text[s]) || text[s] == '_')) ++s;
        if (s >= n) { out.append(text, i, std::string::npos); break; }
        size_t e = s;
        while (e < n && py_word(text[e])) ++e;
        std::string name = text.substr(s, e - s);
        std::map<std::string, Macro>::const_iterator mi = macros_.find(name);
        bool hidden = false;
        for (size_t h = 0; h < hide_.size(); ++h)
            if (hide_[h] == name) { hidden = true; break; }
        if ((s > 0 && (py_alpha(text[s - 1]) || py_digit(text[s - 1]) || text[s - 1] == '_')) || mi == macros_.end() || hidden) {
            out.append(text, i, e - i);
            i = e;
            continue;
        }
        const Macro& mac = mi->second;
        out.append(text, i, s - i);
        if (!mac.fn) {
            hide_.push_back(name);
            std::string sub;
            Status st = expand(mac.body, &sub);
            hide_.pop_back();
            if (st != kOk) return st;
            out += sub;
            i = e;
            continue;
        }
        size_t j = e;
        while (j < n && (text[j] == ' ' || text[j] == '\t' || text[j] == '\n')) ++j;
        if (j >= n) return kNeedMore;
        if (text[j] != '(') {
            out += name;
            i = e;
            continue;
        }
        std::vector<std::string> args;
        size_t k = 0;
        Status st = parse_args(text, j, &args, &k);
        if (st != kOk) return st;
        if (mac.params.empty() && args.size() == 1 && args[0].empty()) args.clear();
        if (args.size() != mac.params.size()) {
            char buf[64];
            snprintf(buf, sizeof buf, ": %d args, expected %d", (int)args.size(), (int)mac.params.size());
            err_ = "macro " + name + buf;
            return kError;
        }
        for (size_t a = 0; a < args.size(); ++a) {
            std::string ex;
            st = expand(args[a], &ex);
            if (st != kOk) return st;
            args[a].swap(ex);
        }
        std::string sub;                                   // IDENT_RE.sub(amap.get(m, m), body)
        const std::string& body = mac.body;
        size_t b = 0, bn = body.size();
        while (b < bn) {
            if (py_alpha(body[b]) || body[b] == '_') {
                size_t be = b;
                while (be < bn && py_word(body[be])) ++be;
                std::string id = body.substr(b, be - b);
                int found = -1;                            // dict(zip(...)): the last duplicate wins
                for (size_t q = mac.params.size(); q-- > 0;)
                    if (mac.params[q] == id) { found = (int)q; break; }
                if (found >= 0) sub += args[(size_t)found]; else sub += id;
                b = be;
            } else {
                sub += body[b++];
            }
        }
        hide_.push_back(name);
        std::string ex;
        st = expand(sub, &ex);
        hide_.pop_back();
        if (st != kOk) return st;
        out += ex;
        i = k;
    }
    result->swap(out);
    return kOk;
}

// Expand lines[idx], joining following lines if a macro call is unbalanced. -> (text, next idx)
bool Preproc::expand_lines(const std::vector<std::string>& lines, size_t* idx, std::string* result) {
    std::string text = lines[*idx];
    ++*idx;
    for (;;) {
        std::string r;
        Status st = expand(text, &r);
        if (st == kOk) { result->swap(r); return true; }
        if (st == kError) return false;
        if (*idx >= lines.size()) { result->swap(text); return true; }
        text += '\n';
        text += lines[*idx];
        ++*idx;
    }
}

bool Preproc::eval_if(const std::string& expr_in) {
    // defined(X) / defined X
    std::string expr;
    size_t n = expr_in.size();
    for (size_t i = 0; i < n;) {
        if (expr_in.compare(i, 7, "defined") == 0) {
            size_t j = i + 7, k = j;
            bool ok = false;
            std::string nm;
            size_t endp = 0;
            while (k < n && py_space(expr_in[k])) ++k;
            if (k < n && expr_in[k] == '(') {
                ++k;
                while (k < n && py_space(expr_in[k])) ++k;
                size_t b = k;
                while (k < n && py_word(expr_in[k])) ++k;
                if (k > b) {
                    size_t m = k;
                    while (m < n && py_space(expr_in[m])) ++m;
                    if (m < n && expr_in[m] == ')') { ok = true; nm = expr_in.substr(b, k - b); endp = m + 1; }
                }
            }
            if (!ok) {
                k = j;
                while (k < n && py_space(expr_in[k])) ++k;
                if (k > j) {
                    size_t b = k;
                    while (k < n && py_word(expr_in[k])) ++k;
                    if (k > b) { ok = true; nm = expr_in.substr(b, k - b); endp = k; }
                }
            }
            if (ok) {
                expr += macros_.count(nm) ? '1' : '0';
                i = endp;
                continue;
            }
        }
        expr += expr_in[i++];
    }
    {
        std::string ex;
        Status st = expand(expr, &ex);
        if (st == kError) return false;
        if (st == kOk) expr.swap(ex);                      // NeedMore: expression left as it is
    }
    {   // every remaining identifier -> '0' ('true' -> '1')
        std::string r;
        for (size_t i = 0; i < expr.size();) {
            if (py_alpha(expr[i]) || expr[i] == '_') {
                size_t e = i;
                while (e < expr.size() && py_word(expr[e])) ++e;
                r += expr.compare(i, e - i, "true") == 0 && e - i == 4 ? '1' : '0';
                i = e;
            } else {
                r += expr[i++];
            }
        }
        expr.swap(r);
    }
    // Python: re.sub(r'(\d)[uUlL]+\b', ...) cannot match any more (no letters are left after the step above).
    expr = replace_all(expr, "&&", " and ");
    expr = replace_all(expr, "||", " or ");
    {
        std::string r;
        for (size_t i = 0; i < expr.size(); ++i) {
            if (expr[i] == '!' && !(i + 1 < expr.size() && expr[i + 1] == '=')) r += " not ";
            else r += expr[i];
        }
        expr.swap(r);
    }
    expr = replace_all(expr, "/", "//");
    for (size_t i = 0; i < expr.size(); ++i) {
        char c = expr[i];
        bool okc = py_digit(c) || py_space(c) || c == '(' || c == ')' || c == '<' || c == '>' || c == '=' || c == '!' ||
                   c == '+' || c == '-' || c == '*' || c == '/' || c == '%' || c == 'a' || c == 'n' || c == 'd' ||
                   c == 'o' || c == 'r' || c == 't' || c == '&' || c == '|' || c == '^' || c == '~';
        if (!okc) { err_ = "cannot evaluate #if: " + expr; return false; }
    }
    PyEval ev;
    ev.s = expr;
    long long v = 0;
    bool ok = ev.or_test(&v);
    if (ok) { ev.ws(); if (ev.p != ev.s.size()) { ev.err = "syntax error"; ok = false; } }
    if (!ok) { err_ = "cannot evaluate #if '" + expr + "': " + ev.err; return false; }
    return v != 0;
}

bool Preproc::run(const std::string& name, const std::string& from, std::string* err) {
    std::string id, text;
    if (!resolve_ || !resolve_(user_, name, from, &id, &text)) {
        *err = (from.empty() ? "source file not found: " : "include not found: ") + name;
        return false;
    }
    if (from.empty()) main_id = id;
    std::map<std::string, std::vector<std::string> >::iterator it = cache_.find(id);
    if (it == cache_.end()) {
        std::vector<std::string> lines;
        strip_comments(text, &lines);
        it = cache_.insert(std::make_pair(id, lines)).first;
    }
    if (!run_lines(it->second, id, name)) { *err = err_; return false; }
    return true;
}

struct IfState { bool active_before, taken, in_else; };

bool Preproc::run_lines(const std::vector<std::string>& lines, const std::string& id, const std::string& file) {
    (void)file;
    depth_++;
    if (depth_ > 24) { err_ = "include depth"; return false; }
    std::vector<IfState> stack;
    bool active = true;
    size_t i = 0;
    while (i < lines.size()) {
        const std::string& line = lines[i];
        std::string ls = py_lstrip(line);
        if (!ls.empty() && ls[0] == '#') {
            ++i;
            std::string d = py_strip(ls.substr(1));
            size_t ce = 0;
            while (ce < d.size() && py_word(d[ce])) ++ce;
            if (ce == 0) continue;
            std::string cmd = d.substr(0, ce);
            size_t rs = ce;
            while (rs < d.size() && py_space(d[rs])) ++rs;
            std::string rest = py_strip(d.substr(rs));
            if (cmd == "if" || cmd == "ifdef" || cmd == "ifndef") {
                bool v;
                if (active) {
                    if (cmd == "if") {
                        v = eval_if(rest);
                        if (!err_.empty()) return false;
                    } else {
                        std::vector<std::string> w = py_split_ws(rest);
                        if (w.empty()) { err_ = "internal: " + cmd + " without name"; return false; }
                        bool def = macros_.count(w[0]) != 0;
                        v = cmd == "ifdef" ? def : !def;
                    }
                } else {
                    v = false;
                }
                IfState s = {active, v, false};
                stack.push_back(s);
                active = active && v;
            } else if (cmd == "elif") {
                if (stack.empty()) { err_ = "internal: #elif without #if"; return false; }
                IfState& s = stack.back();
                bool v = false;
                if (s.active_before && !s.taken) {
                    v = eval_if(rest);
                    if (!err_.empty()) return false;
                }
                s.taken = s.taken || v;
                s.in_else = false;
                active = s.active_before && v;
            } else if (cmd == "else") {
                if (stack.empty()) { err_ = "internal: #else without #if"; return false; }
                IfState& s = stack.back();
                active = s.active_before && !s.taken;
                s.taken = true;
                s.in_else = true;
            } else if (cmd == "endif") {
                if (stack.empty()) { err_ = "internal: #endif without #if"; return false; }
                active = stack.back().active_before;
                stack.pop_back();
            } else if (!active) {
                // skipped
            } else if (cmd == "define") {
                size_t ne = 0;
                while (ne < rest.size() && py_word(rest[ne])) ++ne;
                if (ne == 0) { err_ = "bad #define: " + rest; return false; }
                std::string name = rest.substr(0, ne);
                Macro m;
                if (ne < rest.size() && rest[ne] == '(') {
                    size_t close = rest.find(')');
                    if (close == std::string::npos) { err_ = "internal: #define without ')'"; return false; }
                    std::string plist = rest.substr(ne + 1, close - (ne + 1));
                    size_t a = 0;
                    for (;;) {
                        size_t c = plist.find(',', a);
                        std::string p = py_strip(plist.substr(a, c == std::string::npos ? std::string::npos : c - a));
                        if (!p.empty()) m.params.push_back(p);
                        if (c == std::string::npos) break;
                        a = c + 1;
                    }
                    m.fn = true;
                    m.body = py_strip(rest.substr(close + 1));
                } else {
                    m.body = py_strip(rest.substr(ne));
                }
                macros_[name] = m;
            } else if (cmd == "undef") {
                std::vector<std::string> w = py_split_ws(rest);
                if (w.empty()) { err_ = "internal: #undef without name"; return false; }
                macros_.erase(w[0]);
            } else if (cmd == "include") {
                size_t e = 0;
                std::string nm;
                bool ok = !rest.empty() && (rest[0] == '"' || rest[0] == '<');   // ["<]([^">]+)[">]
                if (ok) {
                    e = 1;
                    while (e < rest.size() && rest[e] != '"' && rest[e] != '>') ++e;
                    ok = e > 1 && e < rest.size();
                    if (ok) nm = rest.substr(1, e - 1);
                }
                if (!ok) { err_ = "bad #include: " + rest; return false; }
                std::string e2;
                if (!run(nm, id, &e2)) { err_ = e2; return false; }
            } else if (cmd == "pragma" || cmd == "line" || cmd == "error" || cmd == "warning") {
                if (cmd == "error") { err_ = "#error " + rest; return false; }
            } else {
                err_ = "unknown directive #" + cmd;
                return false;
            }
            continue;
        }
        if (active) {
            if (!py_strip(line).empty()) {
                std::string text;
                if (!expand_lines(lines, &i, &text)) return false;
                out_bytes_ += text.size() + 1;
                if (out_bytes_ > kMaxPreprocessed) { err_ = "preprocessed text too large"; return false; }
                out.push_back(text);
            } else {
                ++i;
            }
        } else {
            ++i;
        }
    }
    if (!stack.empty()) { err_ = "unterminated #if in " + path_basename(id); return false; }
    depth_--;
    return true;
}

}  // namespace detail
}  // namespace hlsl2cg
