#include "shader.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>

namespace d3dt {

uint64_t Fnv1a(const void* data, size_t size) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = 0xCBF29CE484222325ull;
    for (size_t n = 0; n < size; ++n) h = (h ^ p[n]) * 0x100000001B3ull;
    return h;
}

namespace {

enum Op : unsigned {
    kNop = 0, kMov = 1, kAdd, kSub, kMad, kMul, kRcp, kRsq, kDp3, kDp4, kMin, kMax, kSlt, kSge, kExp, kLog, kLit, kDst, kLrp, kFrc,
    kM4x4, kM4x3, kM3x4, kM3x3, kM3x2, kCall, kCallNz, kLoop, kRet, kEndLoop, kLabel, kDcl, kPow, kCrs, kSgn, kAbs, kNrm, kSinCos,
    kRep, kEndRep, kIf, kIfc, kElse, kEndIf, kBreak, kBreakC, kMova, kDefB, kDefI,
    kExpP = 78, kLogP = 79, kDef = 81, kCmp = 88, kDp2Add = 90, kSetP = 94, kTexLdl = 95, kBreakP = 96, kComment = 0xFFFE, kEnd = 0xFFFF
};
enum Reg : unsigned { rTemp = 0, rInput = 1, rConst = 2, rAddr = 3, rRast = 4, rAttr = 5, rOutput = 6, rConstInt = 7, rSampler = 10, rConstBool = 14, rLoop = 15, rPredicate = 19 };

unsigned RegType(uint32_t t) { return ((t >> 28) & 7) | ((t >> 8) & 0x18); }
unsigned RegNum(uint32_t t) { return t & 0x7FF; }
bool Relative(uint32_t t) { return t & 0x2000; }

struct Ctab {
    const uint8_t* p;
    size_t size;
    template <class T> T At(size_t off) const {
        T v{};
        if (off + sizeof(T) <= size) memcpy(&v, p + off, sizeof(T));
        return v;
    }
    std::string Str(size_t off) const {
        std::string s;
        while (off < size && p[off]) s.push_back(char(p[off++]));
        return s;
    }
    // D3DXSHADER_TYPEINFO: Class, Type, Rows, Columns, Elements, StructMembers (u16), StructMemberInfo (u32)
    unsigned Flatten(const std::string& name, char set, unsigned reg, unsigned limit, size_t type, std::vector<NamedConstant>& out) const {
        unsigned cls = At<uint16_t>(type), rows = At<uint16_t>(type + 4), cols = At<uint16_t>(type + 6);
        unsigned elements = std::max<unsigned>(1, At<uint16_t>(type + 8)), members = At<uint16_t>(type + 10);
        size_t info = At<uint32_t>(type + 12);
        unsigned start = reg;
        if (cls == 5) { // struct
            for (unsigned e = 0; e < elements; ++e)
                for (unsigned m = 0; m < members && reg < limit; ++m) {
                    std::string child = name + (elements > 1 ? "[" + std::to_string(e) + "]" : "") + "." + Str(At<uint32_t>(info + m * 8));
                    reg += Flatten(child, set, reg, limit, At<uint32_t>(info + m * 8 + 4), out);
                }
            return reg - start;
        }
        unsigned each = cls == 2 ? rows : cls == 3 ? cols : 1;
        unsigned count = std::min(each * elements, limit - reg);
        out.push_back({name, set, reg, count});
        return each * elements;
    }
};

} // namespace

std::string Shader::SourceText() const {
    std::string s;
    for (auto& src : source) {
        if (!s.empty()) s += " = ";
        s += src.file + ":" + src.entry + " [" + (src.defines.empty() ? "" : src.defines[0]) + "]";
    }
    return s.empty() ? "?" : s;
}

void Shader::Parse() {
    static const char kSets[] = {'b', 'i', 'c', 's'};
    vertex = !code.empty() && (code[0] >> 16) == 0xFFFE;
    used.assign(256, false);
    for (size_t i = 1; i < code.size();) {
        uint32_t t = code[i];
        unsigned op = t & 0xFFFF;
        if (op == kEnd) break;
        if (op == kComment) {
            unsigned len = (t >> 16) & 0x7FFF;
            if (len > 1 && code[i + 1] == 0x42415443) { // "CTAB"
                Ctab c{reinterpret_cast<const uint8_t*>(&code[i + 2]), (len - 1) * 4u};
                unsigned n = c.At<uint32_t>(12);
                size_t info = c.At<uint32_t>(16);
                for (unsigned k = 0; k < n; ++k) {
                    size_t e = info + k * 20;
                    std::string name = c.Str(c.At<uint32_t>(e));
                    char set = kSets[c.At<uint16_t>(e + 4) & 3];
                    unsigned reg = c.At<uint16_t>(e + 6), count = c.At<uint16_t>(e + 8);
                    if (set == 's') {
                        for (unsigned m = 0; m < count; ++m) samplers.emplace_back(reg + m, name);
                    } else {
                        c.Flatten(name, set, reg, reg + count, c.At<uint32_t>(e + 12), constants);
                    }
                }
            }
            i += len + 1;
            continue;
        }
        unsigned len = (t >> 24) & 15;
        if (op == kDef) {
            Vec4 v;
            for (int k = 0; k < 4; ++k) {
                float f;
                memcpy(&f, &code[i + 2 + k], 4);
                v[k] = f;
            }
            defs[RegNum(code[i + 1])] = v;
        } else if (op == kDcl) {
            uint32_t d = code[i + 1], r = code[i + 2];
            RegisterSemantic s{RegNum(r), d & 31, (d >> 16) & 15, (r >> 16) & 15};
            if (RegType(r) == rInput) inputs.push_back(s);
            else if (RegType(r) == rOutput) outputs.push_back(s);
        } else if (op != kDefI && op != kDefB) {
            for (unsigned k = 1; k <= len; ++k) {
                uint32_t p = code[i + k];
                if (!(p & 0x80000000u) || RegType(p) != rConst) continue;
                if (Relative(p)) relative = true;
                else if (RegNum(p) < 256) used[RegNum(p)] = true;
            }
        }
        i += len + 1;
    }
    for (auto& d : defs)
        if (d.first < 256) used[d.first] = false;
}

std::vector<NamedConstant> EngineVertexConstants(const Shader& s) {
    struct Row { const char* name; unsigned reg, count; };
    // fuel-game/shaders/VS_Const.h with MAX_OMNI 3
    static const Row kCommon[] = {
        {"VIEWPORT_HALF_SIZE.xy_INV_RDR_SIZE.zw", 1, 1}, {"VIEWPORT_RDR_CENTER.xy_INV_DIST_FADE.z", 2, 1}, {"EYE_WORLD", 3, 1}, {"CAM_WUP", 4, 1}, {"CAM_WSIDE", 5, 1},
        {"C_SCATTERCONSTANTS1", 6, 1}, {"C_SCATTERCONSTANTS2", 7, 1}, {"C_TERM_MULTIPLIERS", 8, 1}, {"C_BETA_1", 9, 1}, {"C_BETA_DASH_1", 10, 1},
        {"C_BETA_2", 11, 1}, {"C_BETA_DASH_2", 12, 1}, {"C_BETA_1_PLUS_2", 13, 1}, {"C_ONE_OVER_BETA_1_PLUS_2", 14, 1}, {"C_HG", 15, 1}, {"C_SCATTERCONSTANTS3", 16, 1},
        {"C_GROUND_FADE_MIN.x_OVERMAXMIN.y_INVTEXSCALE.z", 17, 1}, {"C_GROUND_WINDX", 18, 1}, {"C_GROUND_WINDZ", 19, 1},
        {"VIEW_MAT", 20, 4}, {"VIEW_TRANS", 24, 1}, {"PROJ_MAT", 25, 4}, {"WORLD_MAT", 29, 4}, {"EYE_LOCAL", 33, 1},
        {"SHADOWMAP_MAT", 34, 4}, {"SHADOWMAP_VIEWPOS", 38, 1}, {"SHADOWMAP_VERTEX_BIAS.x_ADDBIAS.y_TEXTURE_SIZE.z", 39, 1},
        {"SLICE_MAT0", 40, 4}, {"SLICE_MAT1", 44, 4}, {"SLICE_MAT2", 48, 4}, {"SLICE_MAT3", 52, 4},
        {"MTL_MAT", 56, 2}, {"MTL_DIFFUSE", 58, 1}, {"MTL_EMISSIVE", 59, 1}, {"MTL_SPECULAR", 60, 1}, {"MTL_PARAMS", 61, 1}, {"MTL_FALLOFF", 62, 1},
        {"GOURAUD_DFLT", 63, 1}, {"DLIGHT_DIR", 64, 1}, {"DLIGHT_AMBIENT", 65, 1}, {"DLIGHT_COLOR", 66, 1}, {"DSKY_DIR", 67, 1}, {"DSKY_COLOR", 68, 1}, {"DSKY_AMBIENT", 69, 1},
        {"FOG_PLANE", 70, 1}, {"FOG_COLOR.xyz_ON.w", 71, 1},
        {"OMNI_0_POS", 72, 1}, {"OMNI_0_DIR", 73, 1}, {"OMNI_0_COLOR", 74, 1}, {"OMNI_0_ATT", 75, 1}, {"OMNI_0_PROJMATTEX", 76, 4}, {"OMNI_0_WORLDTOLOCAL", 80, 4},
        {"OMNI_1_POS", 84, 1}, {"OMNI_1_DIR", 85, 1}, {"OMNI_1_COLOR", 86, 1}, {"OMNI_1_ATT", 87, 1}, {"OMNI_1_PROJMATTEX", 88, 4}, {"OMNI_1_WORLDTOLOCAL", 92, 4},
        {"OMNI_2_POS", 96, 1}, {"OMNI_2_DIR", 97, 1}, {"OMNI_2_COLOR", 98, 1}, {"OMNI_2_ATT", 99, 1}, {"OMNI_2_PROJMATTEX", 100, 4}, {"OMNI_2_WORLDTOLOCAL", 104, 4},
        {"C_DEFAULT0(.25,dtime,time,.75)", 108, 1}, {"C_DEFAULT1(0,.5,1,2)", 109, 1}, {"C_DEFAULT2(inv16..inv16384)", 110, 1}, {"C_SINCOS", 111, 3},
        {"C_USER0", 114, 1}, {"C_USER1", 115, 1}, {"C_USER2", 116, 1}, {"C_USER3", 117, 1}, {"C_USER4", 118, 1}, {"C_USER5", 119, 1}, {"C_USER6", 120, 1}, {"C_USER7", 121, 1}};
    // registers 122+ are shared by several features; the shader file decides
    static const Row kWater[] = {{"C_WATER0", 122, 1}, {"C_WATER1", 123, 1}, {"C_WATER2", 124, 1}, {"C_WATER3", 125, 1}, {"C_WATER4", 126, 1}, {"C_WATER5", 127, 1}, {"C_WATER6", 128, 1}, {"C_WATER7", 129, 1}};
    static const Row kShape[] = {{"VIZQUERY_XYZ_SIZE", 122, 1}, {"VIZQUERY_RESULT", 123, 1}, {"RSHAPE_PIVOT", 125, 1}, {"RSHAPE_UPLEFT.xyz_SCALE.w", 126, 1}, {"RSHAPE_DWRIGHT", 127, 1}};
    static const Row kParticle[] = {{"PARTICLE_CAM_X.xyz_COS.w", 125, 1}, {"PARTICLE_CAM_Y.xyz_SIN.w", 126, 1}, {"PARTICLE_POS.xyz_COEFF.w", 127, 1}, {"PARTICLE_COLOR", 128, 1}, {"PARTICLE_SCALE_XY", 129, 1}};
    static const Row kSkin[] = {{"C_MORPH_RATIO", 122, 1}, {"CACHE_MATRIX", 125, 128}};
    static const Row kMorph[] = {{"C_MORPH_RATIO", 122, 1}, {"C_TARGET_MORPH", 125, 9}};
    static const Row kFlare[] = {{"FLARE_VECXY_ALPHA_SIZE", 125, 1}};

    std::vector<NamedConstant> out;
    std::vector<bool> done(256, false);
    auto add = [&](const Row* rows, size_t n) {
        for (size_t k = 0; k < n; ++k) {
            bool any = false;
            for (unsigned r = rows[k].reg; r < rows[k].reg + rows[k].count && r < 256; ++r) any = any || (s.used[r] && !done[r]);
            if (!any) continue;
            out.push_back({rows[k].name, 'c', rows[k].reg, rows[k].count});
            for (unsigned r = rows[k].reg; r < rows[k].reg + rows[k].count && r < 256; ++r) done[r] = true;
        }
    };
    add(kCommon, sizeof kCommon / sizeof *kCommon);
    std::string file = s.File();
    if (file.find("water") != std::string::npos) add(kWater, 8);
    else if (file.find("skin") != std::string::npos) add(kSkin, 2);
    else if (file.find("particle") != std::string::npos) add(kParticle, 5);
    else if (file.find("rotshape") != std::string::npos) add(kShape, 5);
    else if (file.find("flare") != std::string::npos) add(kFlare, 1);
    else if (file.find("mesh") != std::string::npos) add(kMorph, 2);
    for (unsigned r = 0; r < 253; ++r)
        if (s.used[r] && !done[r]) out.push_back({"c" + std::to_string(r), 'c', r, 1});
    return out;
}

VertexInterpreter::VertexInterpreter(const Shader& shader, const float (*constants)[4]) : shader_(shader), consts_(256) {
    for (int r = 0; r < 256; ++r)
        for (int k = 0; k < 4; ++k) consts_[r][k] = constants[r][k];
    for (auto& d : shader.defs)
        if (d.first < 256) consts_[d.first] = d.second;
    std::vector<size_t> stack;
    for (size_t i = 1; i < shader.code.size();) {
        uint32_t t = shader.code[i];
        unsigned op = t & 0xFFFF;
        if (op == kEnd) break;
        if (op == kComment) {
            i += ((t >> 16) & 0x7FFF) + 1;
            continue;
        }
        unsigned len = (t >> 24) & 15;
        const uint32_t* p = &shader.code[i + 1];
        if (op == kDefI) {
            ints_[RegNum(p[0])] = {int(p[1]), int(p[2]), int(p[3]), int(p[4])};
        } else if (op == kDefB) {
            bools_[RegNum(p[0])] = p[1] != 0;
        } else if (op != kDef && op != kDcl && op != kNop) {
            Ins ins{op, (t >> 16) & 0xFF, unsigned(i + 1), len, (t & 0x10000000) != 0};
            size_t at = ins_.size();
            if (op == kIf || op == kIfc || op == kLoop || op == kRep) stack.push_back(at);
            if (op == kElse && !stack.empty()) {
                ins_[stack.back()].jump = int(at);
                stack.back() = at;
            }
            if ((op == kEndIf || op == kEndLoop || op == kEndRep) && !stack.empty()) {
                ins_[stack.back()].jump = int(at);
                ins.jump = int(stack.back());
                stack.pop_back();
            }
            ins_.push_back(ins);
        }
        i += len + 1;
    }
}

double VertexInterpreter::Src(size_t& tok, Vec4& out) {
    uint32_t t = shader_.code[tok++];
    unsigned num = RegNum(t);
    int offset = 0;
    if (Relative(t)) {
        uint32_t a = shader_.code[tok++];
        offset = RegType(a) == rLoop ? loopReg_ : int(addr_[(a >> 16) & 3]);
    }
    static const Vec4 zero{};
    const Vec4* r = &zero;
    Vec4 tmp{};
    switch (RegType(t)) {
    case rTemp: r = &temp_[num & 31]; break;
    case rInput: r = &in_[(int(num) + offset) & 15]; break;
    case rConst: {
        int n = int(num) + offset;
        if (n >= 0 && n < 256) r = &consts_[n];
        break;
    }
    case rAddr: r = &addr_; break;
    case rPredicate: r = &pred_; break;
    case rConstBool: {
        auto it = bools_.find(num);
        tmp.fill(it != bools_.end() && it->second ? 1 : 0);
        r = &tmp;
        break;
    }
    case rConstInt:
    case rLoop:
    case rSampler: break;
    default: error_ = "register type " + std::to_string(RegType(t));
    }
    unsigned mod = (t >> 24) & 15;
    Vec4 v = *r;
    for (int k = 0; k < 4; ++k) {
        double x = v[(t >> (16 + k * 2)) & 3];
        if (mod == 11 || mod == 12) x = std::fabs(x);
        if (mod == 1 || mod == 12) x = -x;
        if (mod == 13) x = x != 0 ? 0 : 1;
        out[k] = x;
    }
    return out[0];
}

static bool Compare(unsigned control, double a, double b) {
    switch (control & 7) {
    case 1: return a > b;
    case 2: return a == b;
    case 3: return a >= b;
    case 4: return a < b;
    case 5: return a != b;
    case 6: return a <= b;
    default: return false;
    }
}

bool VertexInterpreter::Run(const Vec4* in, Vec4* out) {
    in_ = in;
    outRegs_ = out;
    for (auto& t : temp_) t.fill(0);
    addr_.fill(0);
    struct Loop { size_t start; int left, step, savedReg; };
    std::vector<Loop> loops;
    size_t steps = 0;
    auto mul = [](double a, double b) { return a == 0 || b == 0 ? 0.0 : a * b; };
    for (size_t pc = 0; pc < ins_.size(); ++pc) {
        if (++steps > 100000) { error_ = "endless loop"; return false; }
        const Ins& ins = ins_[pc];
        size_t tok = ins.first;
        Vec4 a{}, b{}, c{}, d{};
        auto breakLoop = [&] {
            size_t depth = 1;
            while (++pc < ins_.size()) {
                if (ins_[pc].op == kLoop || ins_[pc].op == kRep) ++depth;
                if ((ins_[pc].op == kEndLoop || ins_[pc].op == kEndRep) && --depth == 0) break;
            }
            loopReg_ = loops.back().savedReg;
            loops.pop_back();
        };
        switch (ins.op) {
        case kIf: if (Src(tok, a) == 0) pc = size_t(ins.jump); continue;
        case kIfc: Src(tok, a); Src(tok, b); if (!Compare(ins.control, a[0], b[0])) pc = size_t(ins.jump); continue;
        case kElse: pc = size_t(ins.jump); continue;
        case kEndIf: continue;
        case kRep:
        case kLoop: {
            if (ins.op == kLoop) ++tok;
            auto it = ints_.find(RegNum(shader_.code[tok]));
            std::array<int, 4> n = it == ints_.end() ? std::array<int, 4>{} : it->second;
            if (n[0] <= 0) { pc = size_t(ins.jump); continue; }
            loops.push_back({pc, n[0], n[2], loopReg_});
            if (ins.op == kLoop) loopReg_ = n[1];
            continue;
        }
        case kEndRep:
        case kEndLoop:
            loopReg_ += ins.op == kEndLoop ? loops.back().step : 0;
            if (--loops.back().left > 0) pc = loops.back().start;
            else { loopReg_ = loops.back().savedReg; loops.pop_back(); }
            continue;
        case kBreak: breakLoop(); continue;
        case kBreakC: Src(tok, a); Src(tok, b); if (Compare(ins.control, a[0], b[0])) breakLoop(); continue;
        case kBreakP: if (Src(tok, a) != 0) breakLoop(); continue;
        case kRet: return true;
        default: break;
        }
        uint32_t dst = shader_.code[tok++];
        if (Relative(dst)) { error_ = "relative destination"; return false; }
        Vec4 mask;
        mask.fill(1);
        if (ins.predicated) Src(tok, mask);
        switch (ins.op) {
        case kMov: case kMova: Src(tok, d); break;
        case kAdd: Src(tok, a); Src(tok, b); for (int k = 0; k < 4; ++k) d[k] = a[k] + b[k]; break;
        case kSub: Src(tok, a); Src(tok, b); for (int k = 0; k < 4; ++k) d[k] = a[k] - b[k]; break;
        case kMad: Src(tok, a); Src(tok, b); Src(tok, c); for (int k = 0; k < 4; ++k) d[k] = mul(a[k], b[k]) + c[k]; break;
        case kMul: Src(tok, a); Src(tok, b); for (int k = 0; k < 4; ++k) d[k] = mul(a[k], b[k]); break;
        case kRcp: Src(tok, a); d.fill(a[0] == 0 ? FLT_MAX : 1 / a[0]); break;
        case kRsq: Src(tok, a); d.fill(a[0] == 0 ? FLT_MAX : 1 / std::sqrt(std::fabs(a[0]))); break;
        case kDp3: Src(tok, a); Src(tok, b); d.fill(mul(a[0], b[0]) + mul(a[1], b[1]) + mul(a[2], b[2])); break;
        case kDp4: Src(tok, a); Src(tok, b); d.fill(mul(a[0], b[0]) + mul(a[1], b[1]) + mul(a[2], b[2]) + mul(a[3], b[3])); break;
        case kDp2Add: Src(tok, a); Src(tok, b); Src(tok, c); d.fill(a[0] * b[0] + a[1] * b[1] + c[0]); break;
        case kMin: Src(tok, a); Src(tok, b); for (int k = 0; k < 4; ++k) d[k] = std::min(a[k], b[k]); break;
        case kMax: Src(tok, a); Src(tok, b); for (int k = 0; k < 4; ++k) d[k] = std::max(a[k], b[k]); break;
        case kSlt: Src(tok, a); Src(tok, b); for (int k = 0; k < 4; ++k) d[k] = a[k] < b[k]; break;
        case kSge: Src(tok, a); Src(tok, b); for (int k = 0; k < 4; ++k) d[k] = a[k] >= b[k]; break;
        case kExp: case kExpP: Src(tok, a); d.fill(std::exp2(a[0])); break;
        case kLog: case kLogP: Src(tok, a); d.fill(a[0] == 0 ? -FLT_MAX : std::log2(std::fabs(a[0]))); break;
        case kPow: Src(tok, a); Src(tok, b); d.fill(std::pow(std::fabs(a[0]), b[0])); break;
        case kLit:
            Src(tok, a);
            d = {1, std::max(a[0], 0.0), a[0] > 0 ? std::pow(std::max(a[1], 0.0), std::clamp(a[3], -127.9961, 127.9961)) : 0, 1};
            break;
        case kDst: Src(tok, a); Src(tok, b); d = {1, a[1] * b[1], a[2], b[3]}; break;
        case kLrp: Src(tok, a); Src(tok, b); Src(tok, c); for (int k = 0; k < 4; ++k) d[k] = a[k] * (b[k] - c[k]) + c[k]; break;
        case kCmp: Src(tok, a); Src(tok, b); Src(tok, c); for (int k = 0; k < 4; ++k) d[k] = a[k] >= 0 ? b[k] : c[k]; break;
        case kFrc: Src(tok, a); for (int k = 0; k < 4; ++k) d[k] = a[k] - std::floor(a[k]); break;
        case kAbs: Src(tok, a); for (int k = 0; k < 4; ++k) d[k] = std::fabs(a[k]); break;
        case kSgn: Src(tok, a); for (int k = 0; k < 4; ++k) d[k] = (a[k] > 0) - (a[k] < 0); break;
        case kCrs:
            Src(tok, a); Src(tok, b);
            d = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0], 0};
            break;
        case kNrm: {
            Src(tok, a);
            double n = a[0] * a[0] + a[1] * a[1] + a[2] * a[2];
            n = n == 0 ? FLT_MAX : 1 / std::sqrt(n);
            for (int k = 0; k < 4; ++k) d[k] = a[k] * n;
            break;
        }
        case kSinCos: Src(tok, a); d = {std::cos(a[0]), std::sin(a[0]), 0, 0}; break;
        case kSetP: Src(tok, a); Src(tok, b); for (int k = 0; k < 4; ++k) d[k] = Compare(ins.control, a[k], b[k]); break;
        case kM4x4: case kM4x3: case kM3x4: case kM3x3: case kM3x2: {
            Src(tok, a);
            uint32_t m = shader_.code[tok];
            int rows = ins.op == kM4x4 || ins.op == kM3x4 ? 4 : ins.op == kM3x2 ? 2 : 3;
            int cols = ins.op == kM4x4 || ins.op == kM4x3 ? 4 : 3;
            for (int k = 0; k < rows; ++k) {
                const Vec4& r = consts_[(RegNum(m) + unsigned(k)) & 255];
                for (int j = 0; j < cols; ++j) d[k] += a[j] * r[j];
            }
            break;
        }
        default: error_ = "opcode " + std::to_string(ins.op); return false;
        }
        Vec4* r = nullptr;
        unsigned num = RegNum(dst);
        switch (RegType(dst)) {
        case rTemp: r = &temp_[num & 31]; break;
        case rAddr: r = &addr_; break;
        case rOutput: r = &outRegs_[num < 12 ? num : 11]; break;
        case rPredicate: r = &pred_; break;
        default: error_ = "destination type " + std::to_string(RegType(dst)); return false;
        }
        bool saturate = (dst >> 20) & 1;
        for (int k = 0; k < 4; ++k) {
            if (!((dst >> (16 + k)) & 1) || mask[k] == 0) continue;
            double x = d[k];
            if (saturate) x = std::clamp(x, 0.0, 1.0);
            if (ins.op == kMova) x = std::floor(x + 0.5);
            (*r)[k] = x;
        }
        if (!error_.empty()) return false;
    }
    return true;
}

} // namespace d3dt
