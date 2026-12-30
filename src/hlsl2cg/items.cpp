// Python: "item splitter and helpers" section of hlsl2cg.py (toplevel, split_items, match_close, split_top, classify,
// parse_param).
#include "internal.h"

namespace hlsl2cg {
namespace detail {

static int find_text(const Toks& t, const char* s, size_t from = 0) {
    for (size_t i = from; i < t.size(); ++i)
        if (t[i].text == s) return (int)i;
    return -1;
}

// toplevel(texts[:end]) contains '=' : the texts not inside () or [].
bool toplevel_has_eq(const std::vector<std::string>& texts, size_t end) {
    int d = 0;
    for (size_t i = 0; i < end && i < texts.size(); ++i) {
        const std::string& s = texts[i];
        if (s == "(" || s == "[") d++;
        else if (s == ")" || s == "]") d--;
        else if (d == 0 && s == "=") return true;
    }
    return false;
}

bool split_items(const Toks& toks, std::vector<Item>* items, std::string* err) {
    Item cur;
    int depth = 0;
    for (size_t n = 0; n < toks.size(); ++n) {
        cur.toks.push_back(toks[n]);
        const std::string& s = toks[n].text;
        if (s == "{") {
            depth++;
        } else if (s == "}") {
            depth--;
            if (depth == 0 && cur.toks[0].text != "struct" && cur.toks[0].text != "typedef") {
                std::vector<std::string> texts;
                for (size_t i = 0; i < cur.toks.size(); ++i) texts.push_back(cur.toks[i].text);
                int k = find_text(cur.toks, "{");
                if (k < 0) { *err = "internal: no '{' in item"; return false; }
                if (!toplevel_has_eq(texts, (size_t)k)) {
                    items->push_back(Item());
                    items->back().toks.swap(cur.toks);
                    cur.toks.clear();
                }
            }
        } else if (s == ";" && depth == 0) {
            items->push_back(Item());
            items->back().toks.swap(cur.toks);
            cur.toks.clear();
        }
    }
    if (!cur.toks.empty()) {
        *err = "trailing tokens after last item: " + untok(cur.toks).substr(0, 60);
        return false;
    }
    return true;
}

long match_close(const Toks& toks, size_t i, const char* o, const char* c, std::string* err) {
    int d = 0;
    for (size_t j = i; j < toks.size(); ++j) {
        const std::string& s = toks[j].text;
        if (s == o) d++;
        else if (s == c) {
            d--;
            if (d == 0) return (long)j;
        }
    }
    *err = std::string("unbalanced ") + o;
    return -1;
}

std::vector<Range> split_top_ranges(const Toks& toks, size_t from, size_t to) {
    std::vector<Range> parts;
    size_t start = from;
    int d = 0;
    bool any_cur = false;
    for (size_t i = from; i < to; ++i) {
        const std::string& s = toks[i].text;
        if (s == "(" || s == "[" || s == "{") d++;
        else if (s == ")" || s == "]" || s == "}") d--;
        if (s == "," && d == 0) {
            Range r = {start, i};
            parts.push_back(r);
            start = i + 1;
            any_cur = false;
        } else {
            any_cur = true;
        }
    }
    if (any_cur || !parts.empty()) {
        Range r = {start, to};
        parts.push_back(r);
    }
    return parts;
}

std::vector<Toks> split_top(const Toks& toks, size_t from, size_t to) {
    std::vector<Range> r = split_top_ranges(toks, from, to);
    std::vector<Toks> res;
    for (size_t i = 0; i < r.size(); ++i) res.push_back(Toks(toks.begin() + r[i].a, toks.begin() + r[i].b));
    return res;
}

void classify(Item* item) {
    std::vector<std::string> t;
    for (size_t i = 0; i < item->toks.size(); ++i) t.push_back(item->toks[i].text);
    size_t n = t.size();
    item->names.clear();
    int lb = -1, lp = -1;
    for (size_t i = 0; i < n; ++i) {
        if (lb < 0 && t[i] == "{") lb = (int)i;
        if (lp < 0 && t[i] == "(") lp = (int)i;
    }
    if (t[0] == "typedef") {
        item->kind = Kind::Typedef;
        item->name = n >= 2 ? t[n - 2] : t[0]; item->has_name = true;
        item->names.insert(item->name);
    } else if (t[0] == "struct" && n > 2 && t[2] == "{") {
        item->kind = Kind::Struct;
        item->name = t[1]; item->has_name = true;
        item->names.insert(t[1]);
    } else if (t[n - 1] == "}" && lb >= 0 && lp >= 0 && lp < lb && !toplevel_has_eq(t, (size_t)lb)) {
        item->kind = Kind::Func;
        item->name = lp >= 1 ? t[lp - 1] : t[n - 1]; item->has_name = true;
        item->names.insert(item->name);
    } else {
        item->kind = Kind::Var;
        int d = 0;
        for (size_t k = 0; k < n; ++k) {
            const std::string& s = t[k];
            if (s == "(" || s == "[" || s == "{") d++;
            else if (s == ")" || s == "]" || s == "}") d--;
            else if (d == 0 && is_id(s) && k + 1 < n &&
                     (t[k + 1] == "[" || t[k + 1] == "=" || t[k + 1] == ";" || t[k + 1] == "," || t[k + 1] == ":"))
                item->names.insert(s);
        }
        item->has_name = !item->names.empty();
        item->name = item->has_name ? *item->names.begin() : std::string();
    }
    item->deps.clear();
    for (size_t i = 0; i < n; ++i)
        if (is_id(t[i])) item->deps.insert(t[i]);
}

// -> dict(quals, type, name, sem, default, array)
bool parse_param(const Toks& ptoks_in, Param* out, std::string* err) {
    size_t end = ptoks_in.size();
    int k = find_text(ptoks_in, "=");
    if (k >= 0) end = (size_t)k;
    // the Python slices ptoks/texts at each step; we only keep the end index
    Toks ptoks(ptoks_in.begin(), ptoks_in.begin() + end);
    out->has_sem = false;
    k = find_text(ptoks, ":");
    if (k >= 0) {
        if ((size_t)k + 1 >= ptoks.size()) { *err = "internal: parse_param semantic index"; return false; }
        out->has_sem = true;
        out->sem = ptoks[k + 1].text;
        ptoks.resize((size_t)k);
    }
    k = find_text(ptoks, "[");
    if (k >= 0) ptoks.resize((size_t)k);
    if (ptoks.empty()) { *err = "internal: parse_param empty"; return false; }
    out->name = ptoks.back().text;
    out->quals.clear();
    std::string type;
    bool first = true;
    for (size_t i = 0; i + 1 < ptoks.size(); ++i) {
        const std::string& x = ptoks[i].text;
        if (is_qualifier(x)) out->quals.push_back(x);
        else {
            if (!first) type += ' ';
            type += x;
            first = false;
        }
    }
    out->type = type;
    return true;
}

}  // namespace detail
}  // namespace hlsl2cg
