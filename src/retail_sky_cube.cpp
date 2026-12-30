#include "fuelgx/retail_sky_cube.h"

#include <math.h>
#include <string.h>

#ifdef __vita__
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/gxm_textures.h"
#include "fuelgx/tunable.h"
#include "fuelgx/world_axes.h"
#include "fuelgx/world_lod.h"
#include "gxm_internal.h"
#include "gxm_shader_build.h"
#endif

namespace fuelgx
{
namespace
{
constexpr float kDomeRadius = 45000.0f; // as the sky dome
// Ground of the first camp in the cube faces of the retail trace (spawn, south, east; +-0.006), divided by its light.
constexpr Vec3f kGroundAlbedo = {0.117f, 0.127f, 0.117f};
} // namespace

Vec3f SkyCubeDirection(uint32_t face, uint32_t x, uint32_t y)
{
    const float u = (static_cast<float>(x) + 0.5f) * 2.0f / static_cast<float>(kSkyCubeSize) - 1.0f;
    const float v = (static_cast<float>(y) + 0.5f) * 2.0f / static_cast<float>(kSkyCubeSize) - 1.0f;
    switch (face)
    {
    case 0: return {1.0f, -v, -u};
    case 1: return {-1.0f, -v, u};
    case 2: return {u, 1.0f, v};
    case 3: return {u, -1.0f, -v};
    case 4: return {u, -v, 1.0f};
    default: return {-u, -v, -1.0f};
    }
}

Vec3f SkyCubeRadiance(const RetailLight& l, const Vec3f& eye, float groundY, const Vec3f& dir)
{
    const float inv = 1.0f / sqrtf(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    const Vec3f d = {dir.x * inv, dir.y * inv, dir.z * inv};
    const float above = fmaxf(eye.y - groundY, 1.0f);
    const bool ground = d.y < 0.0f && above < -d.y * kDomeRadius;
    const float dist = ground ? above / -d.y : kDomeRadius;
    const Vec3f p = {eye.x + d.x * dist, eye.y + d.y * dist, eye.z + d.z * dist};
    Vec3f ext, in;
    RetailScatter(l, eye, p, &ext, &in);
    if (!ground)
        return in;
    const float sun = 4.0f * fmaxf(l.lightDir.y, 0.0f); // gDSunColor = 4 x DLIGHT_COLOR
    return {in.x + ext.x * kGroundAlbedo.x * (sun * l.sunColor.x + l.skyColor.x),
            in.y + ext.y * kGroundAlbedo.y * (sun * l.sunColor.y + l.skyColor.y),
            in.z + ext.z * kGroundAlbedo.z * (sun * l.sunColor.z + l.skyColor.z)};
}

#ifdef __vita__
namespace
{
uint16_t ToHalf(float v)
{
    if (!(v > 6.1e-5f))
        return 0u;
    if (v > 65000.0f)
        v = 65000.0f;
    uint32_t bits;
    memcpy(&bits, &v, 4u);
    return static_cast<uint16_t>((bits - (112u << 23)) >> 13);
}

constexpr uint32_t kRowsPerPart = 8u; // 256 texels a frame
constexpr uint32_t kPartsPerFace = kSkyCubeSize / kRowsPerPart;
constexpr uint32_t kParts = 6u * kPartsPerFace;

struct SkyCube
{
    uint16_t slot = kNoTextureSlot;
    uint32_t part = kParts; // next part of a face to compute, kParts = up to date
    RetailLight light;  // state the current faces belong to
    Vec3f eye = {0.0f, 0.0f, 0.0f};
    float groundY = 0.0f;
    uint16_t texels[6][kSkyCubeSize * kSkyCubeSize][4];
};
SkyCube g_cube;

void ComputePart(SkyCube& c, uint32_t part)
{
    const uint32_t face = part / kPartsPerFace, row = (part % kPartsPerFace) * kRowsPerPart;
    for (uint32_t y = row; y < row + kRowsPerPart; ++y)
        for (uint32_t x = 0u; x < kSkyCubeSize; ++x)
        {
            // The shaders look the cube up with z negated (GetCubeMap, hlsl_math.h).
            Vec3f d = SkyCubeDirection(face, x, y);
            d.z = -d.z;
            const Vec3f v = SkyCubeRadiance(c.light, c.eye, c.groundY, d);
            uint16_t* t = c.texels[face][y * kSkyCubeSize + x];
            t[0] = ToHalf(v.x);
            t[1] = ToHalf(v.y);
            t[2] = ToHalf(v.z);
            t[3] = 0x3C00u;
        }
}

constexpr uint32_t kDrawnCubeSize = 128u; // hlsl2cg::Options::cube_strip_size

tune::Tunable gCubeEvery("cubeevery", 1); // 1 = 1 face/frame, > 1 = every nth frame after initial 6, 0 = freeze

// 1: a frozen cube is drawn a second time when all its ground tiles are there. Right after a jump coarse ones stand in, without the hills near by.
tune::Tunable gCubeAgain("cubeagain", 1);
constexpr uint32_t kCubeWaitFrames = 900u; // for these tiles

struct DrawnCube
{
    TargetHandle target = kNoTarget;
    bool failed = false;
    uint32_t face = 0u;  // next one
    uint32_t drawn = 0u; // faces since the start or the last visit to the menu, up to 6
    uint32_t tick = 0u;
    bool rough = false;    // a face of this round had stand-ins
    uint32_t waited = 0u; // frames since then
    Vec3f lastEye = {};   // of the last frame
    Vec3f lightDir = {};  // when the round began
    float screenLum = 0.0f;
    TargetDescriptor descriptor;
};
DrawnCube g_drawn;
} // namespace

void UpdateSkyCube(Renderer* r, const RetailLight& light, const Vec3f& eye, float groundY)
{
    SkyCube& c = g_cube;
    const bool first = c.slot == kNoTextureSlot;
    g_drawn.drawn = 0u;
    gameshader::SetGlobalCubeSlot(c.slot);
    // A new round starts when the finished one no longer fits.
    if (first || c.part >= kParts)
    {
        const Vec3f& a = c.light.lightDir;
        const Vec3f& b = light.lightDir;
        if (!first && a.x * b.x + a.y * b.y + a.z * b.z > 0.99995f && fabsf(c.light.screenLum - light.screenLum) < 0.01f &&
            fabsf(c.eye.y - eye.y) < 25.0f)
            return;
        c.light = light;
        c.eye = eye;
        c.groundY = groundY;
        c.part = 0u;
    }
    do
        ComputePart(c, c.part++);
    while (first && c.part < kParts);
    if (c.part < kParts)
        return;
    const bool strip = gxm::sb::ShaderLodBias(); // see CreateCubeTarget
    TextureCreateDesc d;
    d.engineFormat = 23u; // A16B16G16R16F
    d.width = static_cast<uint16_t>(kSkyCubeSize);
    d.height = static_cast<uint16_t>(strip ? 6u * kSkyCubeSize : kSkyCubeSize);
    d.cube = !strip;
    d.pixels = c.texels;
    const uint16_t slot = CreateTextureSlot(d);
    if (slot == kNoTextureSlot)
        return;
    if (c.slot != kNoTextureSlot)
        r->ReleaseTextureSlot(c.slot);
    c.slot = slot;
    gameshader::SetGlobalCubeSlot(slot);
}

void EnqueueCubeFace(Renderer* r, RetailGroundRenderer* ground, GxmSkyDomePack* sky, const RetailLight& light,
                     const Vec3f& eye, const Mat4& cameraWorld, const Mat4& projection)
{
    DrawnCube& c = g_drawn;
    if (!ground->Ready() || c.failed)
        return;
    const int every = gCubeEvery.get();
    if (every <= 0 && c.drawn >= 6u)
    {
        // Another round after a jump or when the light has clearly changed (8 degrees, a fifth of the brightness).
        const float dx = eye.x - c.lastEye.x, dz = eye.z - c.lastEye.z;
        const Vec3f &a = c.lightDir, &b = light.lightDir;
        if (dx * dx + dz * dz > 100.0f * 100.0f || a.x * b.x + a.y * b.y + a.z * b.z < 0.99f ||
            fabsf(light.screenLum - c.screenLum) > 0.2f * c.screenLum)
            c.drawn = 0u;
        else if (c.rough && (ground->CubeFinished() || ++c.waited > kCubeWaitFrames))
        {
            c.drawn = c.waited > kCubeWaitFrames ? 6u : 0u;
            c.rough = false;
        }
    }
    c.lastEye = eye;
    ground->SetCubeWanted(every > 0 || c.drawn < 6u || c.rough);
    if (c.drawn == 0u)
    {
        c.rough = false;
        c.waited = 0u;
        c.lightDir = light.lightDir;
        c.screenLum = light.screenLum;
    }
    if (c.drawn >= 6u)
    {
        if (every <= 0)
            return;
        if (every > 1 && (c.tick++ % static_cast<uint32_t>(every)) != 0u)
            return;
    }
    if (c.target == kNoTarget)
    {
        c.target = CreateCubeTarget(static_cast<uint16_t>(kDrawnCubeSize), "reflection cube");
        c.failed = c.target == kNoTarget;
    }
    if (c.failed || !SetCubeTargetFace(c.target, c.face, &c.descriptor))
        return;

    // The shaders look the cube up with z negated: the faces look along it. Rows as in the retail trace.
    static const axes::CameraBasis kFaces[6] = {
        {{0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}},
        {{0.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f}, {0.0f, -1.0f, 0.0f}},
        {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f}},
        {{-1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}},
    };
    const Mat4 camera = axes::CameraToWorld(kFaces[c.face], eye);
    const Mat4 projection90 = axes::PerspectiveProjection(1.0f, 1.0f, 1.0f, 50000.0f);
    r->SetViewMatrix(camera);
    r->SetProjectionMatrix(projection90);
    const bool drawn =
        ground->EnqueueCubeFace(MakeWorldCullView(camera, projection90, static_cast<float>(kDrawnCubeSize)), &c.descriptor);
    if (drawn)
        EnqueueSkyDome(r, sky, light, camera, projection90, &c.descriptor);
    r->SetProjectionMatrix(projection);
    r->SetViewMatrix(cameraWorld);
    if (!drawn)
        return;
    c.face = (c.face + 1u) % 6u;
    if (every <= 0 && gCubeAgain.get() > 0 && !ground->CubeFinished())
        c.rough = true;
    if (c.drawn < 6u)
        ++c.drawn;
    if (c.drawn == 6u)
        gameshader::SetGlobalCubeSlot(TargetTextureSlot(c.target));
}

void ReleaseSkyCube(Renderer* r)
{
    gameshader::SetGlobalCubeSlot(kNoTextureSlot);
    if (g_cube.slot != kNoTextureSlot)
        r->ReleaseTextureSlot(g_cube.slot);
    g_cube.slot = kNoTextureSlot;
    g_cube.part = kParts;
    if (g_drawn.target != kNoTarget)
        DestroyTarget(g_drawn.target);
    g_drawn = DrawnCube();
}
#endif

} // namespace fuelgx
