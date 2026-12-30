// Internal shared declarations of the hlsl2cg port (not part of the public API).
#pragma once
#include <set>
#include <string>
#include <vector>
#include "hlsl2cg.h"

namespace hlsl2cg {
namespace detail {

// Errors: a function that can fail takes `std::string* err` and sets it (non-empty) on failure.
// Python's TranslateError / IndexError / ValueError all map to this.

struct Tok { std::string ws, text; };    // Python: [ws, text]
typedef std::vector<Tok> Toks;

// ---- python str helpers (ASCII whitespace/word semantics; the sources are pure ASCII)
inline bool py_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
inline bool py_digit(char c) { return c >= '0' && c <= '9'; }
inline bool py_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
inline bool py_word(char c) { return py_alpha(c) || py_digit(c) || c == '_'; }
std::string py_strip(const std::string& s);
std::string py_lstrip(const std::string& s);
std::vector<std::string> py_split_ws(const std::string& s);
bool is_id(const std::string& s);                                   // hlsl2cg.py is_id
std::string py_lower(const std::string& s);
bool in_list(const char* const* list, const std::string& s);        // list is NULL-terminated
long long py_int(const std::string& s);                              // int() of a digit string (saturating)

// ---- tables (hlsl2cg.py "tables")
bool type_re(const std::string& s);                                  // TYPE_RE.match
bool known_semantic(const std::string& s, std::string* usage, std::string* idx);   // KNOWN_SEMANTICS.match
bool int_type(const std::string& s, std::string* suffix);            // INT_TYPE.match
bool is_sampler_type(const std::string& s);                          // s in SAMPLER_TYPES
bool sampler_type_name(const std::string& s, std::string* out);       // SAMPLER_TYPES[s]; false (None) for plain `sampler`
bool is_intrinsic(const std::string& s);
bool intrinsic_none(const std::string& s);                           // INTRINSICS[s] == 'none'
bool is_qualifier(const std::string& s);
bool is_attr_name(const std::string& s);
bool is_unsupported_word(const std::string& s);
bool is_renamed_reserved(const std::string& s);                      // RESERVED minus the exclusion list in r_idents
struct TexWrapEnt { const char* sampler; const char* coord; const char* swz; const char* extra; };   // extra: type of g0,g1 or NULL
struct TexWrap { const char* name; int n; TexWrapEnt ent[3]; };
const TexWrap* tex_wrap(const std::string& name);                    // TEX_WRAP.get
bool is_half_literal(const std::string& s);                          // ^(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?[hH]$
bool is_all_digits(const std::string& s);                            // ^\d+$

// ---- tokenizer (tokenize / untok)
Toks tokenize(const std::string& text);
std::string untok(const Toks& t);
std::string untok(const Toks& t, size_t from, size_t to);

// ---- preprocessor (strip_comments, Preproc)
void strip_comments(const std::string& raw, std::vector<std::string>* lines);
struct Macro { bool fn = false; std::vector<std::string> params; std::string body; };

class Preproc {
public:
    Preproc(const std::vector<std::string>& defines, ResolveFn resolve, void* user);
    bool run(const std::string& name, const std::string& from, std::string* err);
    std::vector<std::string> out;
    std::string main_id;                 // id of the main file as returned by the resolver

private:
    enum Status { kOk, kNeedMore, kError };
    Status parse_args(const std::string& text, size_t j, std::vector<std::string>* args, size_t* next);
    Status expand(const std::string& text, std::string* result);
    bool expand_lines(const std::vector<std::string>& lines, size_t* idx, std::string* result);
    bool eval_if(const std::string& expr);
    bool run_lines(const std::vector<std::string>& lines, const std::string& id, const std::string& file);
    std::map<std::string, Macro> macros_;
    std::vector<std::string> hide_;
    ResolveFn resolve_; void* user_;
    int depth_ = 0;
    size_t out_bytes_ = 0;
    std::string err_;
    std::map<std::string, std::vector<std::string> > cache_;   // load_source cache (per translation)
public:
    const std::string& error() const { return err_; }
};

std::string path_basename(const std::string& id);

// ---- item splitter and helpers
enum class Kind { None, Typedef, Struct, Func, Var };
struct Item {
    Toks toks;
    Kind kind = Kind::None;
    std::string name; bool has_name = false;
    std::set<std::string> names, deps;
};
bool toplevel_has_eq(const std::vector<std::string>& texts, size_t end);   // '=' in toplevel(texts[:end])
bool split_items(const Toks& toks, std::vector<Item>* items, std::string* err);
long match_close(const Toks& toks, size_t i, const char* o, const char* c, std::string* err);
std::vector<Toks> split_top(const Toks& toks, size_t from, size_t to);
struct Range { size_t a, b; };
std::vector<Range> split_top_ranges(const Toks& toks, size_t from, size_t to);
void classify(Item* item);
struct Param { std::vector<std::string> quals; std::string type, name; bool has_sem = false; std::string sem; };
bool parse_param(const Toks& ptoks, Param* out, std::string* err);

}  // namespace detail
}  // namespace hlsl2cg
