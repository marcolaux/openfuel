// Python: the "tables" section of hlsl2cg.py (type/semantic/intrinsic tables and small string helpers).
#include <cctype>
#include <cstring>
#include "internal.h"

namespace hlsl2cg {
namespace detail {

std::string py_strip(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && py_space(s[a])) ++a;
    while (b > a && py_space(s[b - 1])) --b;
    return s.substr(a, b - a);
}
std::string py_lstrip(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && py_space(s[a])) ++a;
    return s.substr(a);
}
std::vector<std::string> py_split_ws(const std::string& s) {
    std::vector<std::string> r;
    size_t i = 0, n = s.size();
    while (i < n) {
        while (i < n && py_space(s[i])) ++i;
        size_t b = i;
        while (i < n && !py_space(s[i])) ++i;
        if (i > b) r.push_back(s.substr(b, i - b));
    }
    return r;
}
bool is_id(const std::string& s) { return !s.empty() && (py_alpha(s[0]) || s[0] == '_'); }
std::string py_lower(const std::string& s) {
    std::string r = s;
    for (size_t i = 0; i < r.size(); ++i)
        if (r[i] >= 'A' && r[i] <= 'Z') r[i] = (char)(r[i] - 'A' + 'a');
    return r;
}
bool in_list(const char* const* list, const std::string& s) {
    for (; *list; ++list)
        if (s == *list) return true;
    return false;
}
long long py_int(const std::string& s) {
    long long v = 0;
    for (size_t i = 0; i < s.size() && py_digit(s[i]); ++i) {
        v = v * 10 + (s[i] - '0');
        if (v > 1000000000LL) v = 1000000000LL;
    }
    return v;
}

// TYPE_RE = ^(float|half|int|uint|bool|double|fixed)([1-4](x[1-4])?)?$
bool type_re(const std::string& s) {
    static const char* const bases[] = {"float", "half", "int", "uint", "bool", "double", "fixed", NULL};
    for (const char* const* b = bases; *b; ++b) {
        size_t n = strlen(*b);
        if (s.compare(0, n, *b) != 0 || s.size() < n) continue;
        size_t r = s.size() - n;
        if (r == 0) return true;
        if (s[n] < '1' || s[n] > '4') continue;
        if (r == 1) return true;
        if (r == 3 && s[n + 1] == 'x' && s[n + 2] >= '1' && s[n + 2] <= '4') return true;
    }
    return false;
}

// KNOWN_SEMANTICS = ^(POSITION|NORMAL|...|ATTR)(\d*)$
bool known_semantic(const std::string& s, std::string* usage, std::string* idx) {
    static const char* const names[] = {"POSITION", "NORMAL", "TANGENT", "BINORMAL", "COLOR", "TEXCOORD", "BLENDINDICES",
                                        "BLENDWEIGHT", "VPOS", "VFACE", "FOG", "PSIZE", "DEPTH", "CLP", "ATTR", NULL};
    for (const char* const* b = names; *b; ++b) {
        size_t n = strlen(*b);
        if (s.size() < n || s.compare(0, n, *b) != 0) continue;
        bool digits = true;
        for (size_t i = n; i < s.size(); ++i)
            if (!py_digit(s[i])) { digits = false; break; }
        if (!digits) continue;
        if (usage) *usage = *b;
        if (idx) *idx = s.substr(n);
        return true;
    }
    return false;
}

// INT_TYPE = ^(int|uint)([1-4])?$
bool int_type(const std::string& s, std::string* suffix) {
    size_t n = s.compare(0, 4, "uint") == 0 ? 4 : (s.compare(0, 3, "int") == 0 ? 3 : 0);
    if (!n) return false;
    if (s.size() == n) { if (suffix) suffix->clear(); return true; }
    if (s.size() == n + 1 && s[n] >= '1' && s[n] <= '4') { if (suffix) *suffix = s.substr(n); return true; }
    return false;
}

bool is_sampler_type(const std::string& s) {
    static const char* const l[] = {"sampler", "sampler1D", "sampler2D", "sampler3D", "samplerCUBE", "samplerCube", NULL};
    return in_list(l, s);
}
bool sampler_type_name(const std::string& s, std::string* out) {
    if (s == "sampler") return false;
    *out = (s == "samplerCube") ? "samplerCUBE" : s;
    return true;
}

bool is_intrinsic(const std::string& s) {
    static const char* const l[] = {
        "abs", "acos", "all", "any", "asin", "atan", "atan2", "ceil", "clamp", "cos", "cosh", "cross", "degrees",
        "determinant", "distance", "dot", "exp", "exp2", "floor", "fmod", "frac", "frexp", "isfinite", "isinf", "isnan",
        "ldexp", "length", "lerp", "log", "log10", "log2", "max", "min", "modf", "mul", "noise", "normalize", "pow",
        "radians", "reflect", "refract", "round", "rsqrt", "saturate", "sign", "sin", "sincos", "sinh", "smoothstep",
        "sqrt", "step", "tan", "tanh", "transpose", "trunc", "ddx", "ddy", "fwidth", "faceforward", "lit",
        "tex1D", "tex2D", "tex3D", "texCUBE", "tex1Dproj", "tex2Dproj", "tex3Dproj", "texCUBEproj",
        "tex1Dbias", "tex2Dbias", "tex3Dbias", "texCUBEbias", "tex1Dlod", "tex2Dlod", "tex3Dlod", "texCUBElod",
        "tex1Dgrad", "tex2Dgrad", "tex3Dgrad", "texCUBEgrad",
        "clip", "texCube", "D3DCOLORtoUBYTE4", "abort", "asm", NULL};
    return in_list(l, s);
}
bool intrinsic_none(const std::string& s) { return s == "D3DCOLORtoUBYTE4" || s == "abort" || s == "asm"; }

bool is_qualifier(const std::string& s) {
    static const char* const l[] = {"in", "out", "inout", "const", "uniform", "static", "extern", "shared", "volatile",
                                    "row_major", "column_major", "linear", "nointerpolation", "centroid", "precise",
                                    "inline", NULL};
    return in_list(l, s);
}
bool is_attr_name(const std::string& s) {
    static const char* const l[] = {"unroll", "loop", "branch", "flatten", "fastopt", "forcecase", "call", NULL};
    return in_list(l, s);
}
bool is_unsupported_word(const std::string& s) {
    static const char* const l[] = {"technique", "pass", "cbuffer", "tbuffer", "texture", "Texture2D", "SamplerState",
                                    "asm", "interface", "class", "namespace", "switch", "sampler_state", "compile", NULL};
    return in_list(l, s);
}
bool is_renamed_reserved(const std::string& s) {
    static const char* const reserved[] = {
        "asm", "asm_fragment", "auto", "break", "case", "catch", "char", "class", "column_major", "compile",
        "const_cast", "continue", "decl", "default", "delete", "discard", "do", "dword", "dynamic_cast", "emit", "enum",
        "explicit", "extern", "external", "false", "fixed", "friend", "get", "goto", "half", "inline", "interface",
        "long", "matrix", "mutable", "namespace", "new", "operator", "packed", "pass", "pixelfragment", "pixelshader",
        "private", "protected", "public", "reinterpret_cast", "row_major", "shared", "short", "signed", "sizeof",
        "static_cast", "string", "switch", "technique", "template", "texture", "this", "throw", "true", "try",
        "typedef", "typeid", "typename", "union", "unsigned", "using", "vertexfragment", "vertexshader", "virtual",
        "volatile", NULL};
    static const char* const excluded[] = {
        "asm", "discard", "half", "fixed", "const_cast", "compile", "true", "false", "row_major", "column_major",
        "inline", "volatile", "extern", "shared", "static_cast", "typedef", "union", "switch", "default", "case",
        "enum", "class", "goto", "break", "continue", "do", "catch", "auto", "char", "long", "short", "signed",
        "unsigned", "try", "throw", "this", "typename", "template", "sizeof", "using", "virtual", "new", "delete",
        "operator", "namespace", "private", "protected", "public", "friend", "explicit", "mutable", "interface",
        "dynamic_cast", "reinterpret_cast", "typeid", "packed", NULL};
    return in_list(reserved, s) && !in_list(excluded, s);
}

const TexWrap* tex_wrap(const std::string& name) {
    static const TexWrap t[] = {
        {"tex1D", 1, {{"sampler1D", "float", "", NULL}}},
        {"tex2D", 3, {{"sampler2D", "float2", "", NULL}, {"sampler2D", "float3", ".xy", NULL}, {"sampler2D", "float4", ".xy", NULL}}},
        {"tex3D", 2, {{"sampler3D", "float3", "", NULL}, {"sampler3D", "float4", ".xyz", NULL}}},
        {"texCUBE", 2, {{"samplerCUBE", "float3", "", NULL}, {"samplerCUBE", "float4", ".xyz", NULL}}},
        {"tex1Dproj", 1, {{"sampler1D", "float4", "", NULL}}}, {"tex1Dbias", 1, {{"sampler1D", "float4", "", NULL}}},
        {"tex1Dlod", 1, {{"sampler1D", "float4", "", NULL}}},
        {"tex2Dproj", 1, {{"sampler2D", "float4", "", NULL}}}, {"tex2Dbias", 1, {{"sampler2D", "float4", "", NULL}}},
        {"tex2Dlod", 1, {{"sampler2D", "float4", "", NULL}}},
        {"tex3Dproj", 1, {{"sampler3D", "float4", "", NULL}}}, {"tex3Dbias", 1, {{"sampler3D", "float4", "", NULL}}},
        {"tex3Dlod", 1, {{"sampler3D", "float4", "", NULL}}},
        {"texCUBEproj", 1, {{"samplerCUBE", "float4", "", NULL}}}, {"texCUBEbias", 1, {{"samplerCUBE", "float4", "", NULL}}},
        {"texCUBElod", 1, {{"samplerCUBE", "float4", "", NULL}}},
        {"tex1Dgrad", 1, {{"sampler1D", "float", "", "float"}}},
        {"tex2Dgrad", 1, {{"sampler2D", "float2", "", "float2"}}},
        {"tex3Dgrad", 1, {{"sampler3D", "float3", "", "float3"}}},
        {"texCUBEgrad", 1, {{"samplerCUBE", "float3", "", "float3"}}},
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); ++i)
        if (name == t[i].name) return &t[i];
    return NULL;
}

// ^(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?  -> end of the numeric core, or npos
static size_t num_core(const std::string& s) {
    size_t i = 0, n = s.size();
    if (i < n && py_digit(s[i])) {
        while (i < n && py_digit(s[i])) ++i;
        if (i < n && s[i] == '.') ++i;
        while (i < n && py_digit(s[i])) ++i;
    } else if (i + 1 < n && s[i] == '.' && py_digit(s[i + 1])) {
        ++i;
        while (i < n && py_digit(s[i])) ++i;
    } else {
        return std::string::npos;
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        size_t j = i + 1;
        if (j < n && (s[j] == '+' || s[j] == '-')) ++j;
        if (j < n && py_digit(s[j])) {
            while (j < n && py_digit(s[j])) ++j;
            i = j;
        }
    }
    return i;
}
bool is_half_literal(const std::string& s) {
    size_t e = num_core(s);
    return e != std::string::npos && e + 1 == s.size() && (s[e] == 'h' || s[e] == 'H');
}
bool is_all_digits(const std::string& s) {
    if (s.empty()) return false;
    for (size_t i = 0; i < s.size(); ++i)
        if (!py_digit(s[i])) return false;
    return true;
}

// ---- tokenizer
Toks tokenize(const std::string& text) {
    Toks toks;
    std::string ws;
    size_t p = 0, n = text.size();
    while (p < n) {
        char c = text[p];
        size_t b = p;
        if (py_space(c)) {
            while (p < n && py_space(text[p])) ++p;
            ws = text.substr(b, p - b);
            continue;
        }
        if (py_alpha(c) || c == '_') {
            while (p < n && py_word(text[p])) ++p;
        } else if (c == '0' && p + 2 < n + 0 && (text[p + 1] == 'x' || text[p + 1] == 'X') &&
                   isxdigit((unsigned char)text[p + 2])) {
            p += 2;
            while (p < n && isxdigit((unsigned char)text[p])) ++p;
            while (p < n && (text[p] == 'u' || text[p] == 'U' || text[p] == 'l' || text[p] == 'L')) ++p;
        } else if (py_digit(c) || (c == '.' && p + 1 < n && py_digit(text[p + 1]))) {
            if (py_digit(c)) {
                while (p < n && py_digit(text[p])) ++p;
                if (p < n && text[p] == '.') ++p;
                while (p < n && py_digit(text[p])) ++p;
            } else {
                ++p;
                while (p < n && py_digit(text[p])) ++p;
            }
            if (p < n && (text[p] == 'e' || text[p] == 'E')) {
                size_t j = p + 1;
                if (j < n && (text[j] == '+' || text[j] == '-')) ++j;
                if (j < n && py_digit(text[j])) {
                    while (j < n && py_digit(text[j])) ++j;
                    p = j;
                }
            }
            while (p < n && py_alpha(text[p])) ++p;
        } else {
            static const char* const two[] = {"==", "!=", "<=", ">=", "&&", "||", "++", "--", "+=", "-=", "*=", "/=", "%=", "<<", ">>", NULL};
            size_t len = 1;
            if (p + 1 < n)
                for (const char* const* o = two; *o; ++o)
                    if (text[p] == (*o)[0] && text[p + 1] == (*o)[1]) { len = 2; break; }
            p += len;
        }
        Tok t;
        t.ws.swap(ws);
        t.text = text.substr(b, p - b);
        ws.clear();
        toks.push_back(t);
    }
    return toks;
}

std::string untok(const Toks& t) { return untok(t, 0, t.size()); }
std::string untok(const Toks& t, size_t from, size_t to) {
    std::string r;
    for (size_t i = from; i < to && i < t.size(); ++i) {
        r += t[i].ws;
        r += t[i].text;
    }
    return r;
}

}  // namespace detail
}  // namespace hlsl2cg
