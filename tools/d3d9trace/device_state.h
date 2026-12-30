// Replays the state changing calls of a D3D9 trace into plain data.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "shader.h"
#include "trace_reader.h"

namespace d3dt {

struct Level {
    uint32_t width = 0, height = 0, pitch = 0;
    std::vector<uint8_t> data;
};

struct Texture {
    int id = 0;
    std::string kind = "texture"; // texture, cube, depth, backbuffer
    uint32_t width = 0, height = 0, usage = 0, format = 0, pool = 0, levelCount = 1, faces = 1;
    std::vector<Level> levels; // [face * levelCount + level]
    uint64_t hash = 0;
    bool dirty = true;
    int lastWriter = -1;       // pass index of the current frame, -1 = before this frame
    bool IsTarget() const { return kind != "texture" || (usage & 3); }
    std::string Label() const; // RT12 / DS3 / BB1 / T45
};
using TexturePtr = std::shared_ptr<Texture>;

struct SurfaceRef {
    TexturePtr tex;
    uint32_t face = 0, level = 0;
    bool operator==(const SurfaceRef& o) const { return tex == o.tex && face == o.face && level == o.level; }
    uint32_t Width() const { return std::max(1u, tex->width >> level); }
    uint32_t Height() const { return std::max(1u, tex->height >> level); }
};

struct Buffer {
    int id = 0;
    bool index = false;
    uint32_t format = 0, usage = 0;
    uint64_t createdCall = 0;
    std::vector<uint8_t> data;
};
using BufferPtr = std::shared_ptr<Buffer>;

struct VertexElement {
    uint32_t stream, offset, type, method, usage, index;
};
struct Declaration {
    int id = 0;
    std::vector<VertexElement> elements;
};

struct Stream {
    BufferPtr buffer;
    uint32_t offset = 0, stride = 0;
};
struct Viewport {
    uint32_t x = 0, y = 0, w = 0, h = 0;
    float minZ = 0, maxZ = 1;
    bool operator==(const Viewport& o) const { return x == o.x && y == o.y && w == o.w && h == o.h && minZ == o.minZ && maxZ == o.maxZ; }
};

struct DrawCall {
    uint64_t call = 0;
    uint32_t primitive = 0, primCount = 0, firstVertex = 0, firstIndex = 0, minVertex = 0, numVertices = 0;
    int32_t baseVertex = 0;
    bool indexed = false;
    const uint8_t* userData = nullptr; // DrawPrimitiveUP
    uint32_t userSize = 0, userStride = 0;
};

class DeviceState {
public:
    DeviceState();

    std::shared_ptr<Shader> vs, ps;
    std::shared_ptr<Declaration> decl;
    Stream streams[16];
    BufferPtr indices;
    TexturePtr textures[24]; // 0..15 pixel samplers, 16+ = vertex samplers (D3DVERTEXTEXTURESAMPLER0..3 at 17..20)
    uint32_t samplers[24][14] = {};
    uint32_t renderStates[256] = {};
    uint32_t defaultRenderStates[256] = {};
    float vsConst[256][4] = {};
    float psConst[256][4] = {};
    SurfaceRef targets[4], depth;
    Viewport viewport;
    uint64_t frame = 0;       // number of finished Present calls
    int passIndex = 0;        // maintained by the reporter, stored in Texture::lastWriter

    // observers
    std::function<void(const DrawCall&)> onDraw;
    std::function<void(uint64_t call, uint32_t flags, uint32_t color, float z, uint32_t stencil, uint32_t rects)> onClear;
    std::function<void(uint64_t call, const SurfaceRef& src, const SurfaceRef& dst, uint32_t filter, bool hasRects)> onStretch;
    std::function<void(uint64_t firstCallOfNextFrame)> onPresent;

    void Enter(const Call& call);
    void Leave(const Call& enter, const Call& leave);

    std::map<uint64_t, std::vector<SourceName>> sourceNames; // by FNV of the bytecode
    std::map<std::string, uint64_t> unhandled;

private:
    struct MapTarget {
        BufferPtr buffer;
        SurfaceRef surface;
        size_t offset = 0;
        uint32_t pitch = 0;
    };
    using Handler = void (DeviceState::*)(const Call&, const Call&);
    struct Entry { Handler enter = nullptr, leave = nullptr; };
    int Find(FunctionSig* sig);
    SurfaceRef Surface(uint64_t ptr) const;
    void MapSurface(const SurfaceRef& s, const Value& locked, const Value& rect);
    void InitLevels(Texture& t);

#define D3DT_HANDLERS(X) \
    X(Memcpy) X(SetVsConst) X(SetPsConst) X(SetRenderState) X(SetSamplerState) X(SetTexture) X(SetStreamSource) X(SetIndices) \
    X(SetVs) X(SetPs) X(SetDecl) X(SetRenderTarget) X(SetDepth) X(SetViewport) X(Clear) X(StretchRect) X(UpdateSurface) \
    X(Draw) X(DrawIndexed) X(DrawUp) X(Present) \
    X(CreateDevice) X(CreateTexture) X(CreateCube) X(CreateDepth) X(CreateVb) X(CreateIb) X(CreateDecl) X(CreateVs) X(CreatePs) \
    X(GetSurfaceLevel) X(GetCubeSurface) X(GetBackBuffer) X(GetDepthSurface) X(LockBuffer) X(LockTexture) X(LockSurface)
#define X(n) void H##n(const Call& e, const Call& l);
    D3DT_HANDLERS(X)
#undef X
    void CreateShader(const Call& e, const Call& l, bool vertex);

    std::unordered_map<std::string, int> names_;
    std::vector<Entry> entries_;
    std::unordered_map<uint64_t, TexturePtr> textures_;
    std::unordered_map<uint64_t, SurfaceRef> surfaces_;
    std::unordered_map<uint64_t, BufferPtr> buffers_;
    std::unordered_map<uint64_t, std::shared_ptr<Shader>> shaders_;
    std::unordered_map<uint64_t, std::shared_ptr<Shader>> shadersByHash_;
    std::unordered_map<uint64_t, std::shared_ptr<Declaration>> decls_;
    std::unordered_map<uint64_t, MapTarget> mapped_;
    TexturePtr backBuffer_, autoDepth_;
    int nextId_ = 1;
};

} // namespace d3dt
