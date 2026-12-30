// d3d9trace: frame reports from an apitrace D3D9 trace. Usage: see PrintUsage().
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "device_state.h"
#include "image.h"

using namespace d3dt;
namespace fs = std::filesystem;

namespace {

// ---------------------------------------------------------------- text helpers

std::string Format(const char* f, ...) {
    char buf[1024];
    va_list a;
    va_start(a, f);
    vsnprintf(buf, sizeof buf, f, a);
    va_end(a);
    return buf;
}

std::string Num(double v) { return std::isfinite(v) ? Format(std::fabs(v) >= 1000 ? "%.9g" : "%.7g", v) : "null"; }

template <class T> std::string NumList(const T* v, size_t n) {
    std::string s = "[";
    for (size_t k = 0; k < n; ++k) s += (k ? "," : "") + Num(double(v[k]));
    return s + "]";
}

std::string Quote(const std::string& s) {
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        if (uint8_t(c) >= 32) o += c;
    }
    return o + "\"";
}

struct Json { // one flat object, values are already JSON
    std::string s = "{";
    Json& Add(const std::string& key, const std::string& value) {
        if (s.size() > 1) s += ',';
        s += Quote(key) + ':' + value;
        return *this;
    }
    Json& Int(const std::string& key, int64_t v) { return Add(key, std::to_string(v)); }
    Json& Str(const std::string& key, const std::string& v) { return Add(key, Quote(v)); }
    std::string End() const { return s + "}"; }
};

template <class T> std::string JsonArray(const std::vector<T>& v) {
    std::string s = "[";
    for (size_t k = 0; k < v.size(); ++k) s += (k ? "," : "") + v[k];
    return s + "]";
}

const char* const kUsage[] = {"POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL", "PSIZE", "TEXCOORD", "TANGENT", "BINORMAL", "TESSFACTOR", "POSITIONT", "COLOR", "FOG", "DEPTH", "SAMPLE"};
const char* const kDeclType[] = {"FLOAT1", "FLOAT2", "FLOAT3", "FLOAT4", "D3DCOLOR", "UBYTE4", "SHORT2", "SHORT4", "UBYTE4N", "SHORT2N", "SHORT4N", "USHORT2N", "USHORT4N", "UDEC3", "DEC3N", "FLOAT16_2", "FLOAT16_4", "UNUSED"};
const char* const kPrimitive[] = {"?", "points", "lines", "linestrip", "triangles", "strip", "fan"};
const char* const kBlend[] = {"?", "ZERO", "ONE", "SRCCOLOR", "INVSRCCOLOR", "SRCALPHA", "INVSRCALPHA", "DESTALPHA", "INVDESTALPHA", "DESTCOLOR", "INVDESTCOLOR", "SRCALPHASAT", "BOTHSRCALPHA", "BOTHINVSRCALPHA", "BLENDFACTOR", "INVBLENDFACTOR"};
const char* const kCompare[] = {"?", "NEVER", "LESS", "EQUAL", "LESSEQUAL", "GREATER", "NOTEQUAL", "GREATEREQUAL", "ALWAYS"};
const char* const kFilter[] = {"NONE", "POINT", "LINEAR", "ANISOTROPIC"};
const char* const kAddress[] = {"?", "WRAP", "MIRROR", "CLAMP", "BORDER", "MIRRORONCE"};

template <size_t N> std::string Name(const char* const (&table)[N], uint32_t v) { return v < N ? table[v] : std::to_string(v); }

struct StateName { int state; const char* name; char kind; }; // kind: b blend, c compare, h hex, f float, i integer
const StateName kStates[] = {
    {7, "ZENABLE", 'i'}, {8, "FILLMODE", 'i'}, {14, "ZWRITEENABLE", 'i'}, {15, "ALPHATESTENABLE", 'i'}, {19, "SRCBLEND", 'b'}, {20, "DESTBLEND", 'b'}, {22, "CULLMODE", 'u'}, {23, "ZFUNC", 'c'},
    {24, "ALPHAREF", 'i'}, {25, "ALPHAFUNC", 'c'}, {27, "ALPHABLENDENABLE", 'i'}, {28, "FOGENABLE", 'i'}, {52, "STENCILENABLE", 'i'}, {53, "STENCILFAIL", 'i'},
    {54, "STENCILZFAIL", 'i'}, {55, "STENCILPASS", 'i'}, {56, "STENCILFUNC", 'c'}, {57, "STENCILREF", 'i'}, {58, "STENCILMASK", 'h'}, {59, "STENCILWRITEMASK", 'h'},
    {152, "CLIPPLANEENABLE", 'i'}, {161, "MULTISAMPLEANTIALIAS", 'i'}, {168, "COLORWRITEENABLE", 'h'}, {171, "BLENDOP", 'i'}, {174, "SCISSORTESTENABLE", 'i'},
    {175, "SLOPESCALEDEPTHBIAS", 'f'}, {185, "TWOSIDEDSTENCILMODE", 'i'}, {186, "CCW_STENCILFAIL", 'i'}, {187, "CCW_STENCILZFAIL", 'i'}, {188, "CCW_STENCILPASS", 'i'},
    {189, "CCW_STENCILFUNC", 'c'}, {190, "COLORWRITEENABLE1", 'h'}, {193, "BLENDFACTOR", 'h'}, {194, "SRGBWRITEENABLE", 'i'}, {195, "DEPTHBIAS", 'f'},
    {206, "SEPARATEALPHABLENDENABLE", 'i'}, {207, "SRCBLENDALPHA", 'b'}, {208, "DESTBLENDALPHA", 'b'}, {209, "BLENDOPALPHA", 'i'}};

std::string StateValue(const StateName& n, uint32_t v) {
    float f;
    memcpy(&f, &v, 4);
    switch (n.kind) {
    case 'b': return Quote(Name(kBlend, v));
    case 'c': return Quote(Name(kCompare, v));
    case 'u': return v == 1 ? "\"NONE\"" : v == 2 ? "\"CW\"" : "\"CCW\"";
    case 'h': return Quote(Format("0x%X", v));
    case 'f': return Num(f);
    default: return std::to_string(v);
    }
}

// ---------------------------------------------------------------- geometry

unsigned VertexCount(uint32_t primitive, uint32_t count) {
    switch (primitive) {
    case 1: return count;
    case 2: return count * 2;
    case 3: return count + 1;
    case 4: return count * 3;
    default: return count + 2;
    }
}
uint32_t Triangles(const DrawCall& d) { return d.primitive >= 4 ? d.primCount : 0; }

float HalfToFloat(uint16_t h) {
    int e = (h >> 10) & 31, m = h & 1023;
    float v = e == 0 ? std::ldexp(float(m), -24) : std::ldexp(float(m + 1024), e - 25);
    return h & 0x8000 ? -v : v;
}

Vec4 DecodeElement(const uint8_t* p, uint32_t type) {
    Vec4 v = {0, 0, 0, 1};
    float f[4];
    int16_t s[4];
    uint16_t u[4];
    static const uint8_t kSize[] = {4, 8, 12, 16, 4, 4, 4, 8, 4, 4, 8, 4, 8, 4, 4, 4, 8, 0};
    unsigned n = type < 18 ? kSize[type] : 0;
    memcpy(f, p, n);
    memcpy(s, p, std::min(8u, n));
    memcpy(u, p, std::min(8u, n));
    switch (type) {
    case 0: case 1: case 2: case 3: for (unsigned k = 0; k <= type; ++k) v[k] = f[k]; break;
    case 4: v = {p[2] / 255.0, p[1] / 255.0, p[0] / 255.0, p[3] / 255.0}; break;
    case 5: v = {double(p[0]), double(p[1]), double(p[2]), double(p[3])}; break;
    case 8: v = {p[0] / 255.0, p[1] / 255.0, p[2] / 255.0, p[3] / 255.0}; break;
    case 6: case 7: for (unsigned k = 0; k < (type == 6 ? 2u : 4u); ++k) v[k] = s[k]; break;
    case 9: case 10: for (unsigned k = 0; k < (type == 9 ? 2u : 4u); ++k) v[k] = s[k] / 32767.0; break;
    case 11: case 12: for (unsigned k = 0; k < (type == 11 ? 2u : 4u); ++k) v[k] = u[k] / 65535.0; break;
    case 15: case 16: for (unsigned k = 0; k < (type == 15 ? 2u : 4u); ++k) v[k] = HalfToFloat(u[k]); break;
    default: break;
    }
    return v;
}

struct Geometry {
    std::vector<uint32_t> order;   // vertex index per corner, already including the base vertex
    std::vector<uint32_t> unique;
};

Geometry CollectVertices(const DeviceState& s, const DrawCall& d) {
    Geometry g;
    unsigned n = VertexCount(d.primitive, d.primCount);
    if (d.indexed && s.indices) {
        bool wide = s.indices->format == 102;
        const auto& data = s.indices->data;
        for (unsigned k = 0; k < n; ++k) {
            size_t off = size_t(d.firstIndex + k) * (wide ? 4 : 2);
            if (off + (wide ? 4 : 2) > data.size()) break;
            uint32_t v = 0;
            memcpy(&v, &data[off], wide ? 4 : 2);
            g.order.push_back(uint32_t(int64_t(v) + d.baseVertex));
        }
    } else {
        for (unsigned k = 0; k < n; ++k) g.order.push_back(d.firstVertex + k);
    }
    g.unique = g.order;
    std::sort(g.unique.begin(), g.unique.end());
    g.unique.erase(std::unique(g.unique.begin(), g.unique.end()), g.unique.end());
    return g;
}

const uint8_t* ElementAddress(const DeviceState& s, const DrawCall& d, const VertexElement& e, uint32_t vertex) {
    if (d.userData) {
        size_t off = size_t(vertex) * d.userStride + e.offset;
        return off + 16 <= d.userSize + 16u && off < d.userSize ? d.userData + off : nullptr;
    }
    const Stream& st = s.streams[e.stream & 15];
    if (!st.buffer) return nullptr;
    size_t off = st.offset + size_t(vertex) * st.stride + e.offset;
    return off + 4 <= st.buffer->data.size() ? st.buffer->data.data() + off : nullptr;
}

struct Range {
    double lo[4] = {INFINITY, INFINITY, INFINITY, INFINITY}, hi[4] = {-INFINITY, -INFINITY, -INFINITY, -INFINITY};
    void Add(const double* v, int n) {
        for (int k = 0; k < n; ++k) {
            lo[k] = std::min(lo[k], v[k]);
            hi[k] = std::max(hi[k], v[k]);
        }
    }
    std::string Text(int n) const { return "[" + NumList(lo, size_t(n)) + "," + NumList(hi, size_t(n)) + "]"; }
};

struct Shaded {
    bool ok = false;
    std::string error;
    Range world, screen, view;
    std::vector<Range> outputs;
    std::vector<Vec4> positions; // clip space, parallel to Geometry::unique
};

bool Invert(const double in[4][4], double out[4][4]) {
    double a[4][8] = {};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) a[r][c] = in[r][c];
        a[r][4 + r] = 1;
    }
    for (int c = 0; c < 4; ++c) {
        int p = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
        if (a[p][c] == 0) return false;
        std::swap(a[p], a[c]);
        double f = 1 / a[c][c];
        for (double& x : a[c]) x *= f;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            double g = a[r][c];
            for (int k = 0; k < 8; ++k) a[r][k] -= g * a[c][k];
        }
    }
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) out[r][c] = a[r][4 + c];
    return true;
}

// Runs the vertex shader for every vertex the draw references.
Shaded ShadeVertices(const DeviceState& s, const DrawCall& d, const Geometry& g) {
    Shaded out;
    if (!s.vs || !s.decl) {
        out.error = "no vertex shader";
        return out;
    }
    VertexInterpreter vm(*s.vs, s.vsConst);
    struct Fetch { const VertexElement* e; unsigned reg; };
    std::vector<Fetch> fetch;
    for (auto& in : s.vs->inputs)
        for (auto& e : s.decl->elements)
            if (e.usage == in.usage && e.index == in.index) fetch.push_back({&e, in.reg & 15});
    int posReg = -1;
    for (auto& o : s.vs->outputs)
        if (o.usage == 0 && o.index == 0) posReg = int(o.reg);
    if (posReg < 0) {
        out.error = "no position output";
        return out;
    }
    double proj[4][4], inv[4][4];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) proj[r][c] = double(s.vsConst[25 + r][c]);
    bool toWorld = s.vs->used[20] && s.vs->used[25] && Invert(proj, inv);
    out.outputs.resize(12);
    out.positions.reserve(g.unique.size());
    for (uint32_t v : g.unique) {
        Vec4 in[16], res[12];
        for (auto& x : in) x = {0, 0, 0, 1};
        for (auto& x : res) x = {0, 0, 0, 0};
        for (auto& f : fetch) {
            const uint8_t* p = ElementAddress(s, d, *f.e, v);
            if (p) in[f.reg] = DecodeElement(p, f.e->type);
        }
        if (!vm.Run(in, res)) {
            out.error = vm.Error();
            return out;
        }
        for (auto& o : s.vs->outputs)
            if (int(o.reg) != posReg) out.outputs[o.reg].Add(res[o.reg].data(), 4);
        const Vec4& p = res[posReg];
        out.positions.push_back(p);
        if (p[3] > 0) {
            double sc[2] = {p[0] / p[3], p[1] / p[3]};
            out.screen.Add(sc, 2);
        }
        if (toWorld) {
            double view[4] = {}, world[3];
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c) view[r] += inv[r][c] * p[size_t(c)];
            if (view[3] != 0)
                for (int k = 0; k < 3; ++k) view[k] /= view[3];
            for (int c = 0; c < 3; ++c) {
                world[c] = double(s.vsConst[24][c]);
                for (int r = 0; r < 3; ++r) world[c] += (view[r] - double(s.vsConst[20 + r][3])) * double(s.vsConst[20 + r][c]);
            }
            out.world.Add(world, 3);
            out.view.Add(&view[2], 1);
        }
    }
    out.ok = true;
    return out;
}

// ---------------------------------------------------------------- classification

std::string Category(const DeviceState& s) {
    std::string vf = s.vs ? s.vs->File() : "", ve = s.vs ? s.vs->Entry() : "", pf = s.ps ? s.ps->File() : "", pe = s.ps ? s.ps->Entry() : "";
    auto has = [](const std::string& a, const char* b) { return a.find(b) != std::string::npos; };
    if (pf == "fx.phl" || pf == "fx_blur.phl" || pf == "fx_heat.phl") return "post";
    if (has(ve, "shadow") || has(pe, "ph_shadow")) {
        if (has(vf, "ground.")) return "shadow:ground";
        if (has(vf, "ground")) return "shadow:vegetation";
        if (has(vf, "skin")) return "shadow:skin";
        return "shadow:mesh";
    }
    std::string prefix = has(ve, "gbuffer") || has(pe, "gbuffer") ? "gbuffer:" : "";
    if (has(vf, "warp")) return prefix + "sky";
    if (has(vf, "ground_water") || has(pf, "water")) return "water";
    if (has(vf, "ground_rotshape")) return prefix + "vegetation:ground_rotshape";
    if (has(vf, "ground_gmesh")) return prefix + "vegetation:ground_gmesh";
    if (has(vf, "ground_element")) return prefix + "ground_element";
    if (has(vf, "ground")) return prefix + "ground";
    if (has(vf, "scat_rotshape")) return prefix + "mesh:rotshape";
    if (has(vf, "scat_skin") || has(vf, "skin")) return prefix + "mesh:skin";
    if (has(vf, "scat_mesh")) return prefix + (has(ve, "car") ? "mesh:car" : "mesh");
    if (has(vf, "mesh")) return prefix + "mesh:nonscattering";
    if (has(vf, "omni")) return "omni";
    if (has(vf, "decal")) return "decal";
    if (has(vf, "flare")) return "flare";
    if (has(vf, "vizquery")) return "vizquery";
    if (has(ve, "2d")) return "2d";
    if (has(ve, "vh_3d")) return "3d";
    return "sfx:" + vf;
}

// ---------------------------------------------------------------- report writer

struct Pass {
    int index = 0;
    std::string targets, depth;
    Viewport viewport;
    int firstDraw = -1, lastDraw = -1;
    uint64_t draws = 0, tris = 0;
    std::map<std::string, std::pair<int, uint64_t>> categories, shaders;
    std::vector<std::string> notes;
    std::set<std::string> reads;
};

struct CategoryStats {
    uint64_t draws = 0, tris = 0, verts = 0;
    std::set<int> vertexBuffers;
    std::map<std::string, std::pair<int, uint64_t>> shaders, textures;
    double nearest = INFINITY, farthest = 0;
};

class Reporter {
public:
    Reporter(DeviceState& state, fs::path root) : s_(state), root_(std::move(root)) {}

    void Begin(const std::string& name) {
        name_ = name;
        dir_ = root_ / name;
        fs::create_directories(dir_);
        fs::create_directories(root_ / "textures");
        fs::create_directories(root_ / "shaders");
        draws_.open(dir_ / "draws.jsonl");
        events_.open(dir_ / "events.jsonl");
        passes_.clear();
        categories_.clear();
        constants_.clear();
        camera_.clear();
        drawIndex_ = 0;
        firstCall_ = 0;
        NewPass();
        active_ = true;
    }
    bool Active() const { return active_; }

    void Draw(const DrawCall& d) {
        if (!firstCall_) firstCall_ = d.call;
        CheckPass();
        Pass& pass = passes_.back();
        std::string cat = Category(s_);
        Geometry g = CollectVertices(s_, d);
        Shaded sh = ShadeVertices(s_, d, g);
        uint32_t tris = Triangles(d);

        Json j;
        j.Int("i", drawIndex_).Int("call", int64_t(d.call)).Int("pass", pass.index).Str("cat", cat);
        j.Str("prim", Name(kPrimitive, d.primitive)).Int("prims", d.primCount).Int("verts", int64_t(g.unique.size()));
        if (d.indexed) j.Int("base", d.baseVertex).Int("start", d.firstIndex).Int("ib", s_.indices ? s_.indices->id : 0);
        else if (d.userData) j.Int("up", 1);
        else j.Int("first", d.firstVertex);
        std::vector<std::string> rts;
        for (auto& t : s_.targets)
            if (t.tex) rts.push_back(Quote(Describe(t)));
        j.Add("rt", JsonArray(rts));
        if (s_.depth.tex) j.Str("ds", Describe(s_.depth));
        const Viewport& v = s_.viewport;
        j.Add("vp", Format("[%u,%u,%u,%u,%g,%g]", v.x, v.y, v.w, v.h, double(v.minZ), double(v.maxZ)));
        std::string vsText = s_.vs ? s_.vs->SourceText() : "none", psText = s_.ps ? s_.ps->SourceText() : "none";
        if (s_.vs) {
            WriteShader(*s_.vs);
            j.Str("vs", s_.vs->id).Str("vs_src", vsText);
        }
        if (s_.ps) {
            WriteShader(*s_.ps);
            j.Str("ps", s_.ps->id).Str("ps_src", psText);
        }

        CategoryStats& cs = categories_[cat];
        std::vector<std::string> tex;
        if (s_.ps)
            for (auto& [slot, name] : s_.ps->samplers) tex.push_back(TextureJson(slot, name, pass, cs, tris));
        if (s_.vs)
            for (auto& [slot, name] : s_.vs->samplers) tex.push_back(TextureJson(slot + 16, "vs:" + name, pass, cs, tris));
        j.Add("tex", JsonArray(tex));

        Json rs;
        for (auto& n : kStates)
            if (s_.renderStates[n.state] != s_.defaultRenderStates[n.state]) rs.Add(n.name, StateValue(n, s_.renderStates[n.state]));
        j.Add("rs", rs.End());

        if (s_.decl) {
            std::vector<std::string> el;
            for (auto& e : s_.decl->elements) el.push_back(Quote(Format("%u+%u %s %s%u", e.stream, e.offset, Name(kDeclType, e.type).c_str(), Name(kUsage, e.usage).c_str(), e.index)));
            j.Int("decl", s_.decl->id).Add("elements", JsonArray(el));
            std::vector<std::string> st;
            std::set<uint32_t> seen;
            for (auto& e : s_.decl->elements)
                if (seen.insert(e.stream).second) {
                    const Stream& q = s_.streams[e.stream & 15];
                    if (d.userData) st.push_back(Format("{\"up\":1,\"stride\":%u}", d.userStride));
                    else if (q.buffer) {
                        st.push_back(Format("{\"vb\":%d,\"offset\":%u,\"stride\":%u,\"size\":%zu}", q.buffer->id, q.offset, q.stride, q.buffer->data.size()));
                        cs.vertexBuffers.insert(q.buffer->id);
                    }
                }
            j.Add("streams", JsonArray(st));
        }
        if (sh.ok) {
            if (std::isfinite(sh.world.lo[0])) {
                // Shadow draws are relative to the light's eye, which is never uploaded: no world position.
                if (cat.rfind("shadow", 0) != 0) j.Add("world_bbox", sh.world.Text(3));
                j.Add("view_z", "[" + Num(sh.view.lo[0]) + "," + Num(sh.view.hi[0]) + "]");
                cs.nearest = std::min(cs.nearest, std::max(0.0, sh.view.lo[0]));
                cs.farthest = std::max(cs.farthest, sh.view.hi[0]);
            }
            if (std::isfinite(sh.screen.lo[0])) j.Add("ndc_bbox", sh.screen.Text(2));
            Json o;
            for (auto& r : s_.vs->outputs)
                if (std::isfinite(sh.outputs[r.reg].lo[0]) && r.reg < 12) o.Add(Name(kUsage, r.usage) + std::to_string(r.index), sh.outputs[r.reg].Text(4));
            j.Add("vs_out", o.End());
        } else {
            j.Str("vs_error", sh.error);
        }
        if (s_.vs) j.Add("vsc", Constants(*s_.vs, s_.vsConst, cat, "vs "));
        if (s_.ps) j.Add("psc", Constants(*s_.ps, s_.psConst, cat, "ps "));
        draws_ << j.End() << '\n';

        cs.draws++;
        cs.tris += tris;
        cs.verts += g.unique.size();
        std::string key = (s_.vs ? s_.vs->id + " " + s_.vs->SourceText() : std::string("-")) + " / " + (s_.ps ? s_.ps->id + " " + s_.ps->SourceText() : std::string("-"));
        for (auto* m : {&cs.shaders[key], &pass.shaders[key], &pass.categories[cat]}) {
            m->first++;
            m->second += tris;
        }
        if (pass.firstDraw < 0) pass.firstDraw = drawIndex_;
        pass.lastDraw = drawIndex_;
        pass.draws++;
        pass.tris += tris;
        for (auto& t : s_.targets)
            if (t.tex) t.tex->lastWriter = pass.index;
        if (camera_.empty() && cat == "ground" && s_.targets[0].tex && s_.targets[0].tex->width >= 1024) WriteCamera();
        ++drawIndex_;
    }

    void Clear(uint64_t call, uint32_t flags, uint32_t color, float z, uint32_t stencil, uint32_t rects) {
        CheckPass();
        std::string what = Format("clear%s%s%s color=0x%08X z=%g stencil=%u%s", flags & 1 ? " target" : "", flags & 2 ? " depth" : "", flags & 4 ? " stencil" : "", color, double(z), stencil, rects ? " (rect)" : "");
        passes_.back().notes.push_back(what);
        events_ << Json().Str("type", "clear").Int("call", int64_t(call)).Int("before_draw", drawIndex_).Int("pass", passes_.back().index).Str("what", what).End() << '\n';
    }

    void Stretch(uint64_t call, const SurfaceRef& a, const SurfaceRef& b, uint32_t filter, bool rects) {
        std::string what = "StretchRect " + Describe(a) + " (written by pass " + std::to_string(a.tex->lastWriter) + ") -> " + Describe(b) + " " + Name(kFilter, filter) + (rects ? " (rect)" : "");
        passes_.back().notes.push_back("after draw " + std::to_string(drawIndex_ - 1) + ": " + what);
        events_ << Json().Str("type", "stretchrect").Int("call", int64_t(call)).Int("before_draw", drawIndex_).Int("pass", passes_.back().index).Str("what", what).End() << '\n';
    }

    void End(uint64_t lastCall) {
        draws_.close();
        events_.close();
        WriteConstants();
        WriteFrameMd(lastCall);
        active_ = false;
        for (auto& p : allTargets_) p->lastWriter = -1;
        allTargets_.clear();
        s_.passIndex = 0;
    }

private:
    static std::string Describe(const SurfaceRef& r) {
        std::string s = Format("%s %ux%u %s", r.tex->Label().c_str(), r.Width(), r.Height(), GetFormat(r.tex->format).name.c_str());
        if (r.tex->faces > 1) s += Format(" face%u", r.face);
        if (r.level) s += Format(" mip%u", r.level);
        return s;
    }

    void NewPass() {
        Pass p;
        p.index = int(passes_.size());
        for (int n = 0; n < 4; ++n) {
            passTargets_[n] = s_.targets[n];
            if (s_.targets[n].tex) {
                p.targets += (p.targets.empty() ? "" : " + ") + Describe(s_.targets[n]);
                allTargets_.insert(s_.targets[n].tex);
            }
        }
        passDepth_ = s_.depth;
        passViewport_ = s_.viewport;
        p.depth = s_.depth.tex ? Describe(s_.depth) : "-";
        p.viewport = s_.viewport;
        passes_.push_back(std::move(p));
        s_.passIndex = passes_.back().index;
    }

    void CheckPass() {
        bool same = passDepth_ == s_.depth && passViewport_ == s_.viewport;
        for (int n = 0; n < 4; ++n) same = same && passTargets_[n] == s_.targets[n];
        if (same) return;
        if (passes_.back().draws == 0 && passes_.back().notes.empty()) passes_.pop_back();
        NewPass();
    }

    std::string TextureJson(unsigned slot, const std::string& name, Pass& pass, CategoryStats& cs, uint32_t tris) {
        Json j;
        j.Int("s", slot).Str("name", name);
        if (slot >= 24 || !s_.textures[slot]) return j.Add("tex", "null").End();
        Texture& t = *s_.textures[slot];
        j.Str("id", t.Label()).Add("size", Format("[%u,%u]", t.width, t.height)).Str("fmt", GetFormat(t.format).name).Int("mips", t.levelCount);
        std::string label;
        if (t.IsTarget() && !(t.levels[0].data.size() && t.lastWriter < 0)) {
            label = Format("%s %ux%u %s", t.Label().c_str(), t.width, t.height, GetFormat(t.format).name.c_str());
            j.Int("written_by_pass", t.lastWriter);
            pass.reads.insert(name + "=" + label + (t.lastWriter < 0 ? " (previous frame)" : " (pass " + std::to_string(t.lastWriter) + ")"));
        } else {
            std::string file = WriteTexture(t);
            j.Str("hash", file).Str("file", "textures/" + file + ".png");
            label = Format("%s.png %ux%u %s", file.c_str(), t.width, t.height, GetFormat(t.format).name.c_str());
        }
        auto& use = cs.textures[name + " " + label];
        use.first++;
        use.second += tris;
        const uint32_t* q = s_.samplers[slot];
        j.Str("addr", Name(kAddress, q[1]) + "/" + Name(kAddress, q[2]) + (t.faces > 1 ? "/" + Name(kAddress, q[3]) : ""));
        j.Str("filter", Name(kFilter, q[5]) + "/" + Name(kFilter, q[6]) + "/" + Name(kFilter, q[7]));
        if (q[10] > 1) j.Int("aniso", q[10]);
        float bias;
        memcpy(&bias, &q[8], 4);
        if (bias != 0) j.Add("lodbias", Num(double(bias)));
        if (q[9]) j.Int("maxmip", q[9]);
        if (q[11]) j.Int("srgb", q[11]);
        if (q[1] == 4 || q[2] == 4) j.Str("border", Format("0x%08X", q[4]));
        return j.End();
    }

    std::string WriteTexture(Texture& t) {
        if (t.dirty) {
            uint64_t h = 0xCBF29CE484222325ull;
            for (auto& l : t.levels) h = (h ^ Fnv1a(l.data.data(), l.data.size())) * 0x100000001B3ull;
            t.hash = h ^ (uint64_t(t.format) << 32) ^ (uint64_t(t.width) << 16) ^ t.height;
            t.dirty = false;
        }
        std::string name = Format("%016llx", static_cast<unsigned long long>(t.hash));
        if (!writtenTextures_.insert(t.hash).second) return name;
        fs::path base = root_ / "textures" / name;
        if (fs::exists(base.string() + ".dds")) return name;
        const Level& top = t.levels[0];
        auto rgba = Decode(t.format, top.width, top.height, top.data.data(), top.data.size(), top.pitch);
        if (!rgba.empty()) WritePng(base.string() + ".png", rgba, top.width, top.height);
        std::vector<MipData> mips;
        for (uint32_t l = 0; l < t.levelCount; ++l)
            if (t.levels[l].pitch) mips.push_back({t.levels[l].width, t.levels[l].height, t.levels[l].pitch, &t.levels[l].data});
        WriteDds(base.string() + ".dds", t.format, mips);
        return name;
    }

    void WriteShader(Shader& sh) {
        if (sh.written) return;
        sh.written = true;
        std::ofstream f(root_ / "shaders" / (sh.id + ".asm"));
        f << "// " << sh.id << "\n";
        for (auto& src : sh.source) {
            f << "// source " << src.file << " : " << src.entry << "\n";
            for (auto& d : src.defines) f << "//   defines: " << d << "\n";
        }
        if (sh.vertex) {
            f << "// engine constants used:\n";
            for (auto& c : sh.named) f << "//   c" << c.reg << " x" << c.count << "  " << c.name << "\n";
        }
        f << sh.assembly << "\n";
    }

    std::string Constants(const Shader& sh, const float (*regs)[4], const std::string& cat, const char* stage) {
        Json j;
        auto add = [&](const std::string& name, unsigned reg, unsigned count) {
            count = std::min(count, 256 - reg);
            std::string v = NumList(regs[reg], size_t(count) * 4);
            j.Add(name, v);
            if (count <= 16) constants_[stage + name][v].insert(cat);
        };
        for (auto& c : sh.named)
            if (c.set == 'c') add(c.name, c.reg, c.count);
        if (sh.vertex && sh.relative) add("CACHE_MATRIX(a0 relative)", 125, 128);
        return j.End();
    }

    void WriteCamera() {
        const auto* c = s_.vsConst;
        double r[3][3], eye[3];
        for (int i = 0; i < 3; ++i) {
            eye[i] = double(c[24][i]);
            for (int k = 0; k < 3; ++k) r[i][k] = double(c[20 + i][k]);
        }
        double det = r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) - r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0]) + r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
        double view[4][4] = {}, vp[4][4] = {};
        for (int i = 0; i < 4; ++i) {
            double t = 0;
            for (int k = 0; k < 3; ++k) {
                view[i][k] = double(c[20 + i][k]);
                t += view[i][k] * eye[k];
            }
            view[i][3] = double(c[20 + i][3]) - t;
        }
        for (int i = 0; i < 4; ++i)
            for (int k = 0; k < 4; ++k)
                for (int m = 0; m < 4; ++m) vp[i][k] += double(c[25 + i][m]) * view[m][k];
        double a = double(c[27][2]), b = double(c[27][3]);
        double fovY = 2 * std::atan(1 / double(c[26][1])) * 180 / M_PI, fovX = 2 * std::atan(1 / double(c[25][0])) * 180 / M_PI;
        double yaw = std::atan2(r[2][0], r[2][2]);
        std::ofstream f(dir_ / "camera.json");
        f << "{\n  \"convention\": \"column vectors, rows listed: clip = projection * view * world; +z of view space is forward\",\n"
          << "  \"call\": " << firstCall_ << ",\n  \"eye\": " << NumList(eye, 3) << ",\n  \"eye_world_constant_c3\": " << NumList(c[3], 4)
          << ",\n  \"right\": " << NumList(r[0], 3) << ",\n  \"up\": " << NumList(r[1], 3) << ",\n  \"forward\": " << NumList(r[2], 3)
          << ",\n  \"yaw_rad_atan2_fx_fz\": " << Num(yaw) << ",\n  \"pitch_rad\": " << Num(std::asin(std::clamp(r[2][1], -1.0, 1.0)))
          << ",\n  \"view_rotation_determinant\": " << Num(det) << ",\n  \"view\": " << NumList(&view[0][0], 16) << ",\n  \"projection\": " << NumList(&c[25][0], 16)
          << ",\n  \"view_projection\": " << NumList(&vp[0][0], 16) << ",\n  \"fov_y_deg\": " << Num(fovY) << ",\n  \"fov_x_deg\": " << Num(fovX)
          << ",\n  \"near\": " << Num(-b / a) << ",\n  \"far\": " << Num(a == 1 ? INFINITY : b / (1 - a))
          << ",\n  \"viewport\": [" << s_.viewport.w << "," << s_.viewport.h << "],\n  \"time_c108\": " << NumList(c[108], 4) << "\n}\n";
        camera_ = "written";
    }

    void WriteConstants() {
        std::ofstream f(dir_ / "constants.md");
        f << "# Constants by name, " << name_ << "\n\nEvery distinct value of each named constant in this frame with the draw categories using it (names with more than 8 values are cut).\n\n";
        for (auto& [name, values] : constants_) {
            f << "- `" << name << "` (" << values.size() << " values)\n";
            size_t n = 0;
            for (auto& [v, cats] : values) {
                if (++n > 8) break;
                f << "  - `" << v << "`";
                for (auto& c : cats) f << " " << c;
                f << "\n";
            }
        }
    }

    void WriteFrameMd(uint64_t lastCall) {
        std::ofstream f(dir_ / "frame.md");
        uint64_t draws = 0, tris = 0;
        for (auto& p : passes_) {
            draws += p.draws;
            tris += p.tris;
        }
        f << "# Frame " << s_.frame << " (" << name_ << ")\n\nCalls " << firstCall_ << ".." << lastCall << ", " << draws << " draws, " << tris << " triangles, " << passes_.size() << " passes.\n\n";
        f << "## Totals by category\n\n| category | draws | triangles | vertices | vertex buffers | nearest..farthest view z |\n|---|---|---|---|---|---|\n";
        for (auto& [n, c] : categories_)
            f << "| " << n << " | " << c.draws << " | " << c.tris << " | " << c.verts << " | " << c.vertexBuffers.size() << " | "
              << (std::isfinite(c.nearest) ? Format("%.1f..%.1f", c.nearest, c.farthest) : std::string("-")) << " |\n";
        f << "\n## Passes\n\nA pass is a run of draws with the same targets, depth surface and viewport.\n\n";
        for (auto& p : passes_) {
            f << "### Pass " << p.index << ": " << (p.targets.empty() ? "no target" : p.targets) << "\n\ndepth " << p.depth << ", viewport "
              << p.viewport.x << "," << p.viewport.y << " " << p.viewport.w << "x" << p.viewport.h << ", " << p.draws << " draws";
            if (p.draws) f << " (" << p.firstDraw << ".." << p.lastDraw << ")";
            f << ", " << p.tris << " triangles\n\n";
            for (auto& n : p.notes) f << "- " << n << "\n";
            for (auto& r : p.reads) f << "- reads " << r << "\n";
            for (auto& [n, c] : p.categories) f << "- " << n << ": " << c.first << " draws, " << c.second << " triangles\n";
            if (p.shaders.size() <= 4)
                for (auto& [n, c] : p.shaders) f << "  - " << n << ": " << c.first << "\n";
            f << "\n";
        }
        f << "## Shaders and textures by category\n\n";
        for (auto& [n, c] : categories_) {
            f << "### " << n << "\n\n";
            for (auto& [k, v] : c.shaders) f << "- " << v.first << " draws, " << v.second << " triangles: " << k << "\n";
            std::vector<std::pair<std::string, std::pair<int, uint64_t>>> t(c.textures.begin(), c.textures.end());
            std::sort(t.begin(), t.end(), [](auto& a, auto& b) { return a.second.second > b.second.second; });
            f << "\nTextures (" << t.size() << " bindings, by triangles):\n\n";
            for (size_t k = 0; k < t.size() && k < 60; ++k) f << "- " << t[k].first << ": " << t[k].second.first << " draws, " << t[k].second.second << " triangles\n";
            f << "\n";
        }
    }

    DeviceState& s_;
    fs::path root_, dir_;
    std::string name_, camera_;
    std::ofstream draws_, events_;
    std::vector<Pass> passes_;
    std::map<std::string, CategoryStats> categories_;
    std::map<std::string, std::map<std::string, std::set<std::string>>> constants_;
    SurfaceRef passTargets_[4], passDepth_;
    Viewport passViewport_;
    std::set<uint64_t> writtenTextures_;
    std::set<TexturePtr> allTargets_;
    int drawIndex_ = 0;
    uint64_t firstCall_ = 0;
    bool active_ = false;
};

// ---------------------------------------------------------------- driver

void Play(TraceReader& reader, DeviceState& state, const std::function<bool()>& done) {
    struct Pending { Call call; Arena arena; };
    std::deque<Pending> pool;
    std::vector<Pending*> free;
    std::unordered_map<uint64_t, Pending*> open;
    Call leave;
    Arena leaveArena;
    pool.emplace_back();
    Pending* next = &pool.back();
    while (!done()) {
        next->arena.Reset();
        // An enter event fills `next`; a leave event is parsed into it as well and then matched with its enter.
        TraceReader::Event e = reader.Next(next->call, next->arena);
        if (e == TraceReader::Event::End) break;
        if (e == TraceReader::Event::Enter) {
            state.Enter(next->call);
            open[next->call.no] = next;
            if (free.empty()) {
                pool.emplace_back();
                next = &pool.back();
            } else {
                next = free.back();
                free.pop_back();
            }
        } else {
            auto it = open.find(next->call.no);
            if (it == open.end()) continue;
            state.Leave(it->second->call, next->call);
            free.push_back(it->second);
            open.erase(it);
        }
    }
}

std::map<uint64_t, std::vector<SourceName>> LoadNames(const std::string& path) {
    std::map<uint64_t, std::vector<SourceName>> out;
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        std::vector<std::string> col;
        std::stringstream ss(line);
        std::string c;
        while (std::getline(ss, c, '\t')) col.push_back(c);
        if (col.size() < 4) continue;
        SourceName n{col[2], col[3], {}};
        if (col.size() > 4) {
            std::stringstream d(col[4]);
            while (std::getline(d, c, '|')) n.defines.push_back(c);
        }
        out[std::stoull(col[0], nullptr, 16)].push_back(n);
    }
    return out;
}

int Scan(const std::string& trace, const std::string& names, const std::string& outPath) {
    TraceReader reader(trace);
    DeviceState s;
    s.sourceNames = LoadNames(names);
    std::ofstream out(outPath);
    out << "frame\tdraws\ttriangles\tmaxdraws2d\ttime\tdtime\teye_x\teye_y\teye_z\tyaw\tpitch\tfovy\tnew_textures\n";
    uint64_t draws = 0, tris = 0, draws2d = 0;
    std::string camera;
    s.onDraw = [&](const DrawCall& d) {
        ++draws;
        tris += Triangles(d);
        if (!s.vs) return;
        const char* file = s.vs->File();
        if (!strcmp(file, "base.vhl")) ++draws2d;
        if (camera.empty() && !strcmp(file, "ground.vhl") && !strcmp(s.vs->Entry(), "vh_base") && s.targets[0].tex && s.targets[0].tex->width >= 1024) {
            const auto* c = s.vsConst;
            camera = Format("%.4f\t%.5f\t%.3f\t%.3f\t%.3f\t%.4f\t%.4f\t%.3f", double(c[108][2]), double(c[108][1]), double(c[24][0]), double(c[24][1]), double(c[24][2]),
                            std::atan2(double(c[22][0]), double(c[22][2])), std::asin(std::clamp(double(c[22][1]), -1.0, 1.0)), 2 * std::atan(1 / double(c[26][1])) * 180 / M_PI);
        }
    };
    s.onPresent = [&](uint64_t) {
        out << s.frame << '\t' << draws << '\t' << tris << '\t' << draws2d << '\t' << (camera.empty() ? "\t\t\t\t\t\t\t" : camera) << '\n';
        draws = tris = draws2d = 0;
        camera.clear();
    };
    Play(reader, s, [] { return false; });
    printf("%llu frames, stopped: %s\n", static_cast<unsigned long long>(s.frame), reader.EndReason().c_str());
    for (auto& u : s.unhandled) printf("unhandled %s: %llu\n", u.first.c_str(), static_cast<unsigned long long>(u.second));
    return 0;
}

int Report(const std::string& trace, const std::string& names, const std::string& outDir, const std::map<uint64_t, std::string>& frames) {
    TraceReader reader(trace);
    DeviceState s;
    s.sourceNames = LoadNames(names);
    Reporter r(s, outDir);
    s.onDraw = [&](const DrawCall& d) { if (r.Active()) r.Draw(d); };
    s.onClear = [&](uint64_t c, uint32_t f, uint32_t col, float z, uint32_t st, uint32_t n) { if (r.Active()) r.Clear(c, f, col, z, st, n); };
    s.onStretch = [&](uint64_t c, const SurfaceRef& a, const SurfaceRef& b, uint32_t f, bool n) { if (r.Active()) r.Stretch(c, a, b, f, n); };
    s.onPresent = [&](uint64_t next) {
        if (r.Active()) {
            r.End(next - 1);
            printf("frame %llu done\n", static_cast<unsigned long long>(s.frame));
            fflush(stdout);
        }
        auto it = frames.find(s.frame + 1);
        if (it != frames.end()) r.Begin(it->second);
    };
    uint64_t last = frames.rbegin()->first;
    Play(reader, s, [&] { return s.frame > last; });
    for (auto& u : s.unhandled) printf("unhandled %s: %llu\n", u.first.c_str(), static_cast<unsigned long long>(u.second));
    return 0;
}

// Decoded input vertices, shaded position and index list of one draw, as CSV.
int Mesh(const std::string& trace, const std::string& names, const std::string& outPath, uint64_t frame, uint64_t draw) {
    TraceReader reader(trace);
    DeviceState s;
    s.sourceNames = LoadNames(names);
    uint64_t index = 0;
    bool done = false;
    s.onPresent = [&](uint64_t) { index = 0; };
    s.onDraw = [&](const DrawCall& d) {
        if (s.frame != frame || index++ != draw || !s.decl) return;
        std::ofstream f(outPath);
        Geometry g = CollectVertices(s, d);
        Shaded sh = ShadeVertices(s, d, g);
        f << "vertex";
        for (auto& e : s.decl->elements) {
            std::string n = Name(kUsage, e.usage) + std::to_string(e.index);
            f << ',' << n << ".x," << n << ".y," << n << ".z," << n << ".w";
        }
        f << ",clip.x,clip.y,clip.z,clip.w\n";
        for (size_t k = 0; k < g.unique.size(); ++k) {
            f << g.unique[k];
            for (auto& e : s.decl->elements) {
                const uint8_t* p = ElementAddress(s, d, e, g.unique[k]);
                Vec4 v = p ? DecodeElement(p, e.type) : Vec4{};
                for (double x : v) f << ',' << Num(x);
            }
            if (sh.ok)
                for (double x : sh.positions[k]) f << ',' << Num(x);
            f << '\n';
        }
        f << "# " << Name(kPrimitive, d.primitive) << " indices:";
        for (uint32_t v : g.order) f << ' ' << v;
        f << '\n';
        done = true;
    };
    Play(reader, s, [&] { return done || s.frame > frame; });
    if (!done) fprintf(stderr, "draw %llu not found in frame %llu\n", static_cast<unsigned long long>(draw), static_cast<unsigned long long>(frame));
    return done ? 0 : 1;
}

// Decoded input vertices and index lists of all draws of one category in one frame. One line per draw ("d index category"),
// one per vertex ("v index elements...") and one with the triangle indices ("i ...").
int Meshes(const std::string& trace, const std::string& names, const std::string& outPath, uint64_t frame, const std::string& category) {
    TraceReader reader(trace);
    DeviceState s;
    s.sourceNames = LoadNames(names);
    std::ofstream f(outPath);
    uint64_t index = 0, count = 0;
    s.onPresent = [&](uint64_t) { index = 0; };
    s.onDraw = [&](const DrawCall& d) {
        if (s.frame != frame) return;
        const uint64_t id = index++;
        if (!s.decl || Category(s).find(category) == std::string::npos) return;
        Geometry g = CollectVertices(s, d);
        f << "d " << id << ' ' << Category(s) << '\n';
        for (uint32_t v : g.unique) {
            f << "v " << v;
            for (auto& e : s.decl->elements) {
                const uint8_t* p = ElementAddress(s, d, e, v);
                Vec4 value = p ? DecodeElement(p, e.type) : Vec4{};
                for (double x : value) f << ' ' << Num(x);
            }
            f << '\n';
        }
        f << 'i';
        for (uint32_t v : g.order) f << ' ' << v;
        f << '\n';
        ++count;
    };
    Play(reader, s, [&] { return s.frame > frame; });
    printf("%llu draws\n", static_cast<unsigned long long>(count));
    return count ? 0 : 1;
}

int PrintUsage() {
    fprintf(stderr,
            "usage: d3d9trace scan   TRACE NAMES.tsv OUT.tsv                    one line per frame: draws, triangles, camera\n"
            "       d3d9trace report TRACE NAMES.tsv OUTDIR name=frame ...       full reports of the given frames\n"
            "       d3d9trace mesh   TRACE NAMES.tsv OUT.csv frame draw          vertices and indices of one draw\n"
            "       d3d9trace meshes TRACE NAMES.tsv OUT.txt frame CATEGORY      the same for all draws whose category contains CATEGORY\n"
            "NAMES.tsv comes from shader_names.py. Frame N is everything before Present number N (counted from 0).\n");
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    std::string cmd = argc > 1 ? argv[1] : "";
    try {
        if (cmd == "scan" && argc == 5) return Scan(argv[2], argv[3], argv[4]);
        if (cmd == "mesh" && argc == 7) return Mesh(argv[2], argv[3], argv[4], std::stoull(argv[5]), std::stoull(argv[6]));
        if (cmd == "meshes" && argc == 7) return Meshes(argv[2], argv[3], argv[4], std::stoull(argv[5]), argv[6]);
        if (cmd == "report" && argc > 5) {
            std::map<uint64_t, std::string> frames;
            for (int k = 5; k < argc; ++k) {
                std::string a = argv[k];
                size_t eq = a.find('=');
                if (eq == std::string::npos) return PrintUsage();
                frames[std::stoull(a.substr(eq + 1))] = a.substr(0, eq);
            }
            return Report(argv[2], argv[3], argv[4], frames);
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "d3d9trace: %s\n", e.what());
        return 1;
    }
    return PrintUsage();
}
