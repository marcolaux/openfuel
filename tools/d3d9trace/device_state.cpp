#include "device_state.h"

#include <algorithm>
#include <cstdio>

#include "image.h"

namespace d3dt {

std::string Texture::Label() const {
    const char* p = kind == "depth" ? "DS" : kind == "backbuffer" ? "BB" : (usage & 3) ? "RT" : "T";
    return p + std::to_string(id);
}

DeviceState::DeviceState() {
    auto one = [](float f) { uint32_t u; memcpy(&u, &f, 4); return u; };
    // D3D9 defaults that differ from zero
    const std::pair<int, uint32_t> defaults[] = {
        {7, 1}, {8, 3}, {9, 2}, {14, 1}, {16, 1}, {19, 2}, {20, 1}, {22, 3}, {23, 4}, {25, 8}, {36, one(0)}, {37, one(1)}, {38, one(1)},
        {53, 1}, {54, 1}, {55, 1}, {56, 8}, {58, 0xFFFFFFFF}, {59, 0xFFFFFFFF}, {60, 0xFFFFFFFF}, {136, 1}, {137, 1}, {141, 1}, {142, 1}, {145, 1}, {146, 2},
        {154, one(1)}, {155, one(1)}, {156, 1}, {158, one(1)}, {161, 1}, {162, 0xFFFFFFFF}, {165, 0}, {166, one(64)}, {168, 15}, {170, one(0)}, {171, 1},
        {172, 3}, {173, 1}, {178, one(1)}, {179, one(1)}, {180, one(1)}, {182, one(1)}, {186, 1}, {187, 1}, {188, 1}, {189, 8}, {190, 15}, {191, 15}, {192, 15},
        {193, 0xFFFFFFFF}, {207, 2}, {208, 1}, {209, 1}};
    for (auto& d : defaults) renderStates[d.first] = defaultRenderStates[d.first] = d.second;
    for (auto& s : samplers) {
        s[1] = s[2] = s[3] = 1; // address u, v, w
        s[5] = s[6] = 1;        // mag, min
        s[10] = 1;              // max anisotropy
    }
    auto add = [&](const char* name, Handler enter, Handler leave) {
        names_[name] = int(entries_.size());
        entries_.push_back({enter, leave});
    };
#define E(name, h) add(name, &DeviceState::H##h, nullptr)
#define L(name, h) add(name, nullptr, &DeviceState::H##h)
#define DEV "IDirect3DDevice9::"
    E("memcpy", Memcpy);
    E(DEV "SetVertexShaderConstantF", SetVsConst);
    E(DEV "SetPixelShaderConstantF", SetPsConst);
    E(DEV "SetRenderState", SetRenderState);
    E(DEV "SetSamplerState", SetSamplerState);
    E(DEV "SetTexture", SetTexture);
    E(DEV "SetStreamSource", SetStreamSource);
    E(DEV "SetIndices", SetIndices);
    E(DEV "SetVertexShader", SetVs);
    E(DEV "SetPixelShader", SetPs);
    E(DEV "SetVertexDeclaration", SetDecl);
    E(DEV "SetRenderTarget", SetRenderTarget);
    E(DEV "SetDepthStencilSurface", SetDepth);
    E(DEV "SetViewport", SetViewport);
    E(DEV "Clear", Clear);
    E(DEV "StretchRect", StretchRect);
    E(DEV "UpdateSurface", UpdateSurface);
    E(DEV "DrawPrimitive", Draw);
    E(DEV "DrawIndexedPrimitive", DrawIndexed);
    E(DEV "DrawPrimitiveUP", DrawUp);
    E(DEV "Present", Present);
    L("IDirect3D9::CreateDevice", CreateDevice);
    L(DEV "CreateTexture", CreateTexture);
    L(DEV "CreateCubeTexture", CreateCube);
    L(DEV "CreateDepthStencilSurface", CreateDepth);
    L(DEV "CreateVertexBuffer", CreateVb);
    L(DEV "CreateIndexBuffer", CreateIb);
    L(DEV "CreateVertexDeclaration", CreateDecl);
    L(DEV "CreateVertexShader", CreateVs);
    L(DEV "CreatePixelShader", CreatePs);
    L(DEV "GetBackBuffer", GetBackBuffer);
    L(DEV "GetDepthStencilSurface", GetDepthSurface);
    L("IDirect3DTexture9::GetSurfaceLevel", GetSurfaceLevel);
    L("IDirect3DCubeTexture9::GetCubeMapSurface", GetCubeSurface);
    L("IDirect3DVertexBuffer9::Lock", LockBuffer);
    L("IDirect3DIndexBuffer9::Lock", LockBuffer);
    L("IDirect3DTexture9::LockRect", LockTexture);
    L("IDirect3DSurface9::LockRect", LockSurface);
    for (const char* n : {"D3DPERF_BeginEvent", "D3DPERF_EndEvent", "Direct3DCreate9", "IDirect3D9::CheckDepthStencilMatch", "IDirect3D9::CheckDeviceFormat",
                          "IDirect3D9::CheckDeviceFormatConversion", "IDirect3D9::GetAdapterDisplayMode", "IDirect3D9::GetAdapterIdentifier",
                          "IDirect3D9::GetDeviceCaps", DEV "BeginScene", DEV "EndScene", DEV "CreateQuery", DEV "GetRenderTarget", DEV "Release",
                          "IDirect3DSurface9::AddRef", "IDirect3DSurface9::GetDesc", "IDirect3DSurface9::GetDevice", "IDirect3DSurface9::Release",
                          "IDirect3DSurface9::UnlockRect", "IDirect3DTexture9::GetLevelCount", "IDirect3DTexture9::GetLevelDesc", "IDirect3DTexture9::Release",
                          "IDirect3DTexture9::UnlockRect", "IDirect3DVertexBuffer9::Release", "IDirect3DVertexBuffer9::Unlock", "IDirect3DIndexBuffer9::Release",
                          "IDirect3DIndexBuffer9::Unlock", DEV "SetTextureStageState"})
        add(n, nullptr, nullptr);
#undef DEV
#undef E
#undef L
}

int DeviceState::Find(FunctionSig* sig) {
    if (sig->handler < 0) {
        auto it = names_.find(sig->name);
        if (it == names_.end()) {
            names_[sig->name] = int(entries_.size());
            entries_.push_back({});
            unhandled[sig->name] = 0;
            it = names_.find(sig->name);
        }
        sig->handler = it->second;
    }
    return sig->handler;
}

void DeviceState::Enter(const Call& call) {
    const Entry& e = entries_[size_t(Find(call.sig))];
    if (e.enter) (this->*e.enter)(call, call);
    else if (!e.leave && !unhandled.empty()) {
        auto u = unhandled.find(call.sig->name);
        if (u != unhandled.end()) ++u->second;
    }
}

void DeviceState::Leave(const Call& enter, const Call& leave) {
    const Entry& e = entries_[size_t(Find(enter.sig))];
    if (e.leave && int32_t(leave.ret.Int()) >= 0) (this->*e.leave)(enter, leave);
}

SurfaceRef DeviceState::Surface(uint64_t ptr) const {
    auto it = surfaces_.find(ptr);
    return it == surfaces_.end() ? SurfaceRef{} : it->second;
}

void DeviceState::InitLevels(Texture& t) {
    if (!t.levelCount) {
        for (uint32_t s = std::max(t.width, t.height); s; s >>= 1) ++t.levelCount;
    }
    t.levels.resize(size_t(t.faces) * t.levelCount);
    for (uint32_t f = 0; f < t.faces; ++f)
        for (uint32_t l = 0; l < t.levelCount; ++l) {
            Level& v = t.levels[f * t.levelCount + l];
            v.width = std::max(1u, t.width >> l);
            v.height = std::max(1u, t.height >> l);
        }
}

// --- resources ---

void DeviceState::HCreateDevice(const Call&, const Call& l) {
    const Value& pp = l.Arg(5).Deref();
    auto make = [&](const char* kind, uint32_t format) {
        auto t = std::make_shared<Texture>();
        t->id = nextId_++;
        t->kind = kind;
        t->width = pp.Member("BackBufferWidth").U32();
        t->height = pp.Member("BackBufferHeight").U32();
        t->format = format;
        InitLevels(*t);
        return t;
    };
    backBuffer_ = make("backbuffer", pp.Member("BackBufferFormat").U32());
    autoDepth_ = make("depth", pp.Member("AutoDepthStencilFormat").U32());
    targets[0].tex = backBuffer_;
    depth.tex = autoDepth_;
}

void DeviceState::HCreateTexture(const Call& e, const Call& l) {
    auto t = std::make_shared<Texture>();
    t->id = nextId_++;
    t->width = e.Arg(1).U32();
    t->height = e.Arg(2).U32();
    t->levelCount = e.Arg(3).U32();
    t->usage = e.Arg(4).U32();
    t->format = e.Arg(5).U32();
    t->pool = e.Arg(6).U32();
    InitLevels(*t);
    textures_[l.Arg(7).Deref().Ptr()] = t;
}

void DeviceState::HCreateCube(const Call& e, const Call& l) {
    auto t = std::make_shared<Texture>();
    t->id = nextId_++;
    t->kind = "cube";
    t->width = t->height = e.Arg(1).U32();
    t->levelCount = e.Arg(2).U32();
    t->usage = e.Arg(3).U32();
    t->format = e.Arg(4).U32();
    t->pool = e.Arg(5).U32();
    t->faces = 6;
    InitLevels(*t);
    textures_[l.Arg(6).Deref().Ptr()] = t;
}

void DeviceState::HCreateDepth(const Call& e, const Call& l) {
    auto t = std::make_shared<Texture>();
    t->id = nextId_++;
    t->kind = "depth";
    t->width = e.Arg(1).U32();
    t->height = e.Arg(2).U32();
    t->format = e.Arg(3).U32();
    InitLevels(*t);
    surfaces_[l.Arg(7).Deref().Ptr()] = {t, 0, 0};
}

void DeviceState::HCreateVb(const Call& e, const Call& l) {
    auto b = std::make_shared<Buffer>();
    b->id = nextId_++;
    b->usage = e.Arg(2).U32();
    b->createdCall = e.no;
    b->data.resize(e.Arg(1).U32());
    buffers_[l.Arg(5).Deref().Ptr()] = b;
}

void DeviceState::HCreateIb(const Call& e, const Call& l) {
    HCreateVb(e, l);
    Buffer& b = *buffers_[l.Arg(5).Deref().Ptr()];
    b.index = true;
    b.format = e.Arg(3).U32();
}

void DeviceState::HCreateDecl(const Call& e, const Call& l) {
    auto d = std::make_shared<Declaration>();
    d->id = nextId_++;
    const Value& a = e.Arg(1);
    for (uint32_t n = 0; n < a.count; ++n) {
        const Value& s = a[n];
        if (s[0].U32() == 0xFF) break;
        d->elements.push_back({s[0].U32(), s[1].U32(), s[2].U32(), s[3].U32(), s[4].U32(), s[5].U32()});
    }
    decls_[l.Arg(2).Deref().Ptr()] = d;
}

void DeviceState::CreateShader(const Call& e, const Call& l, bool vertex) {
    const Value& repr = e.Arg(1); // [disassembly, bytecode]
    const Value* text = nullptr;
    const Value* blob = &repr;
    if (repr.type == VT::Array && repr.count == 2) {
        text = &repr[0];
        blob = &repr[1];
    }
    if (blob->type != VT::Blob) return;
    uint64_t hash = Fnv1a(blob->bytes, blob->count);
    std::shared_ptr<Shader>& s = shadersByHash_[hash];
    if (!s) {
        s = std::make_shared<Shader>();
        s->code.resize(blob->count / 4);
        memcpy(s->code.data(), blob->bytes, s->code.size() * 4);
        if (text && text->type == VT::String) s->assembly.assign(reinterpret_cast<const char*>(text->bytes), text->count);
        s->Parse();
        char id[32];
        snprintf(id, sizeof id, "%s_%08x", vertex ? "VS" : "PS", uint32_t(hash >> 32) ^ uint32_t(hash));
        s->id = id;
        auto it = sourceNames.find(hash);
        if (it != sourceNames.end()) s->source = it->second;
        s->named = vertex ? EngineVertexConstants(*s) : s->constants;
    }
    shaders_[l.Arg(2).Deref().Ptr()] = s;
}
void DeviceState::HCreateVs(const Call& e, const Call& l) { CreateShader(e, l, true); }
void DeviceState::HCreatePs(const Call& e, const Call& l) { CreateShader(e, l, false); }

void DeviceState::HGetSurfaceLevel(const Call& e, const Call& l) {
    auto it = textures_.find(e.Arg(0).Ptr());
    if (it != textures_.end()) surfaces_[l.Arg(2).Deref().Ptr()] = {it->second, 0, e.Arg(1).U32()};
}
void DeviceState::HGetCubeSurface(const Call& e, const Call& l) {
    auto it = textures_.find(e.Arg(0).Ptr());
    if (it != textures_.end()) surfaces_[l.Arg(3).Deref().Ptr()] = {it->second, e.Arg(1).U32(), e.Arg(2).U32()};
}
void DeviceState::HGetBackBuffer(const Call&, const Call& l) { surfaces_[l.Arg(4).Deref().Ptr()] = {backBuffer_, 0, 0}; }
void DeviceState::HGetDepthSurface(const Call&, const Call& l) {
    if (depth.tex) surfaces_[l.Arg(1).Deref().Ptr()] = depth;
}

void DeviceState::HLockBuffer(const Call& e, const Call& l) {
    auto it = buffers_.find(e.Arg(0).Ptr());
    if (it != buffers_.end()) mapped_[l.Arg(3).Deref().Ptr()] = {it->second, {}, e.Arg(1).U32(), 0};
}

void DeviceState::MapSurface(const SurfaceRef& s, const Value& locked, const Value& rect) {
    if (!s.tex) return;
    const Value& r = locked.Deref();
    uint32_t pitch = r[0].U32();
    FormatInfo f = GetFormat(s.tex->format);
    size_t offset = 0;
    const Value& q = rect.Deref();
    if (q.type == VT::Struct) offset = q[1].U32() / f.block * pitch + q[0].U32() / f.block * f.bytes;
    mapped_[r[1].Ptr()] = {nullptr, s, offset, pitch};
}
void DeviceState::HLockTexture(const Call& e, const Call& l) {
    auto it = textures_.find(e.Arg(0).Ptr());
    if (it != textures_.end()) MapSurface({it->second, 0, e.Arg(1).U32()}, l.Arg(2), e.Arg(3));
}
void DeviceState::HLockSurface(const Call& e, const Call& l) { MapSurface(Surface(e.Arg(0).Ptr()), l.Arg(1), e.Arg(2)); }

void DeviceState::HMemcpy(const Call& e, const Call&) {
    auto it = mapped_.find(e.Arg(0).Ptr());
    const Value& src = e.Arg(1);
    if (it == mapped_.end() || src.type != VT::Blob) {
        ++unhandled["memcpy to unknown address"];
        return;
    }
    MapTarget& m = it->second;
    std::vector<uint8_t>* data;
    if (m.buffer) {
        data = &m.buffer->data;
    } else {
        Texture& t = *m.surface.tex;
        Level& level = t.levels[m.surface.face * t.levelCount + m.surface.level];
        if (level.pitch != m.pitch || level.data.empty()) {
            level.pitch = m.pitch;
            level.data.assign(size_t(m.pitch) * Rows(t.format, level.height), 0);
        }
        t.dirty = true;
        data = &level.data;
    }
    if (m.offset < data->size()) memcpy(data->data() + m.offset, src.bytes, std::min<size_t>(src.count, data->size() - m.offset));
}

void DeviceState::HUpdateSurface(const Call& e, const Call&) {
    SurfaceRef s = Surface(e.Arg(1).Ptr()), d = Surface(e.Arg(3).Ptr());
    if (!s.tex || !d.tex || !e.Arg(2).IsNull() || !e.Arg(4).IsNull()) {
        ++unhandled["partial UpdateSurface"];
        return;
    }
    d.tex->levels[d.face * d.tex->levelCount + d.level] = s.tex->levels[s.face * s.tex->levelCount + s.level];
    d.tex->dirty = true;
}

// --- state ---

static void SetConst(float (*regs)[4], const Call& e) {
    uint32_t start = e.Arg(1).U32();
    const Value& a = e.Arg(2);
    for (uint32_t n = 0; n < a.count && start * 4 + n < 1024; ++n) regs[start + n / 4][n % 4] = a.items[n].Flt();
}
void DeviceState::HSetVsConst(const Call& e, const Call&) { SetConst(vsConst, e); }
void DeviceState::HSetPsConst(const Call& e, const Call&) { SetConst(psConst, e); }
void DeviceState::HSetRenderState(const Call& e, const Call&) { renderStates[e.Arg(1).U32() & 255] = e.Arg(2).U32(); }

static int SamplerSlot(uint32_t s) { return s < 16 ? int(s) : s >= 256 && s < 264 ? int(s - 256 + 16) : -1; }
void DeviceState::HSetSamplerState(const Call& e, const Call&) {
    int s = SamplerSlot(e.Arg(1).U32());
    if (s >= 0 && e.Arg(2).U32() < 14) samplers[s][e.Arg(2).U32()] = e.Arg(3).U32();
}
void DeviceState::HSetTexture(const Call& e, const Call&) {
    int s = SamplerSlot(e.Arg(1).U32());
    if (s < 0) return;
    uint64_t p = e.Arg(2).Ptr();
    auto it = p ? textures_.find(p) : textures_.end();
    textures[s] = it == textures_.end() ? nullptr : it->second;
}
void DeviceState::HSetStreamSource(const Call& e, const Call&) {
    uint32_t s = e.Arg(1).U32();
    if (s >= 16) return;
    uint64_t p = e.Arg(2).Ptr();
    auto it = p ? buffers_.find(p) : buffers_.end();
    streams[s] = {it == buffers_.end() ? nullptr : it->second, e.Arg(3).U32(), e.Arg(4).U32()};
}
void DeviceState::HSetIndices(const Call& e, const Call&) {
    uint64_t p = e.Arg(1).Ptr();
    auto it = p ? buffers_.find(p) : buffers_.end();
    indices = it == buffers_.end() ? nullptr : it->second;
}
void DeviceState::HSetVs(const Call& e, const Call&) {
    auto it = shaders_.find(e.Arg(1).Ptr());
    vs = it == shaders_.end() ? nullptr : it->second;
}
void DeviceState::HSetPs(const Call& e, const Call&) {
    auto it = shaders_.find(e.Arg(1).Ptr());
    ps = it == shaders_.end() ? nullptr : it->second;
}
void DeviceState::HSetDecl(const Call& e, const Call&) {
    auto it = decls_.find(e.Arg(1).Ptr());
    decl = it == decls_.end() ? nullptr : it->second;
}
void DeviceState::HSetRenderTarget(const Call& e, const Call&) {
    uint32_t n = e.Arg(1).U32();
    if (n >= 4) return;
    targets[n] = Surface(e.Arg(2).Ptr());
    if (n == 0 && targets[0].tex) viewport = {0, 0, targets[0].Width(), targets[0].Height(), 0, 1}; // D3D9 resets the viewport
}
void DeviceState::HSetDepth(const Call& e, const Call&) { depth = Surface(e.Arg(1).Ptr()); }
void DeviceState::HSetViewport(const Call& e, const Call&) {
    const Value& v = e.Arg(1).Deref();
    viewport = {v[0].U32(), v[1].U32(), v[2].U32(), v[3].U32(), v[4].Flt(), v[5].Flt()};
}

// --- actions ---

void DeviceState::HClear(const Call& e, const Call&) {
    if (onClear) onClear(e.no, e.Arg(3).U32(), e.Arg(4).U32(), e.Arg(5).Flt(), e.Arg(6).U32(), e.Arg(1).U32());
    if (targets[0].tex) targets[0].tex->lastWriter = passIndex;
}
void DeviceState::HStretchRect(const Call& e, const Call&) {
    SurfaceRef s = Surface(e.Arg(1).Ptr()), d = Surface(e.Arg(3).Ptr());
    if (!s.tex || !d.tex) return;
    if (onStretch) onStretch(e.no, s, d, e.Arg(5).U32(), !e.Arg(2).IsNull() || !e.Arg(4).IsNull());
    d.tex->lastWriter = passIndex;
}
void DeviceState::HDraw(const Call& e, const Call&) {
    DrawCall d;
    d.call = e.no;
    d.primitive = e.Arg(1).U32();
    d.firstVertex = e.Arg(2).U32();
    d.primCount = e.Arg(3).U32();
    if (onDraw) onDraw(d);
}
void DeviceState::HDrawIndexed(const Call& e, const Call&) {
    DrawCall d;
    d.call = e.no;
    d.indexed = true;
    d.primitive = e.Arg(1).U32();
    d.baseVertex = int32_t(e.Arg(2).Int());
    d.minVertex = e.Arg(3).U32();
    d.numVertices = e.Arg(4).U32();
    d.firstIndex = e.Arg(5).U32();
    d.primCount = e.Arg(6).U32();
    if (onDraw) onDraw(d);
}
void DeviceState::HDrawUp(const Call& e, const Call&) {
    DrawCall d;
    d.call = e.no;
    d.primitive = e.Arg(1).U32();
    d.primCount = e.Arg(2).U32();
    d.userData = e.Arg(3).bytes;
    d.userSize = e.Arg(3).count;
    d.userStride = e.Arg(4).U32();
    if (onDraw) onDraw(d);
}
void DeviceState::HPresent(const Call& e, const Call&) {
    if (onPresent) onPresent(e.no + 1);
    ++frame;
}

} // namespace d3dt
