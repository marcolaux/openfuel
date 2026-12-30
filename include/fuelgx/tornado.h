// fuelgx/tornado.h
//
// The big tornado of the original, SpecialEffectsTornado_G: 0x005E6860 its numbers, 0x005E82D0 the funnel, 0x005E5E40 the discs of cloud
// above it, 0x005E8CA0 the dust at its foot. In a race with a tornado it goes along the straight line from the start to the finish at
// 25 m/s, 100 m to one side of it (0x00631BD0, 0x005BE880).
#pragma once

#include <stdint.h>

#include "fuelgx/renderer.h"
#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#endif

namespace fuelgx
{

struct DpcBitmap;

namespace tornado
{

constexpr uint32_t kRings = 32u, kColumns = 16u; // the last column lies on the first
constexpr uint32_t kFunnelVertices = kRings * kColumns, kFunnelIndices = (kRings - 1u) * (kColumns - 1u) * 6u;
constexpr uint32_t kDiscs = 2u, kDiscSide = 5u;
constexpr uint32_t kDiscVertices = kDiscSide * kDiscSide, kDiscIndices = (kDiscSide - 1u) * (kDiscSide - 1u) * 6u;
constexpr uint32_t kOriginalSmoke = 200u, kMaxSmoke = 64u; // quads
constexpr uint32_t kSmokeLevels = 6u, kSmokeVertices = 2u * kSmokeLevels, kSmokeIndices = 6u * (kSmokeLevels - 1u); // of a quad
constexpr float kSpeed = 25.0f;
constexpr float kDrawRange = 10000.0f;

struct Path
{
    Vec3f from, to;
};
// From 300 m ahead of the start to 300 m beyond the finish, on the side to which the finish lies.
Path PathOfRace(const Vec3f& start, float startYaw, const Vec3f& finish);

struct Smoke
{
    float bright, age, ageing, angle, turning, roll, rolling;
};

struct State
{
    Vec3f foot = {0.0f, 0.0f, 0.0f}, to = {0.0f, 0.0f, 0.0f};
    float topY = 0.0f; // of the clouds, follows slowly
    float time = 0.0f, sway = 0.0f, bend = 0.0f;
    Vec3f bendFrom = {0.0f, 0.0f, 0.0f}, bendTo = {0.0f, 0.0f, 0.0f}; // tangent at the top
    uint32_t seed = 0u; // 0: not started
    Smoke smoke[kMaxSmoke] = {};
    float around[4] = {}; // Height of the ground 75 m to +x, +z, -x and -z of the foot
    uint32_t nextAround = 0u;
};

using Ground = float (*)(float x, float z, void* user); // Height of the land, at any distance

void Start(State* t, const Path& path, float cameraY, Ground ground, void* user);
void Step(State* t, float cameraY, Ground ground, void* user, float dt);
float Alpha(const State& t); // comes up in 2 s

// Vertices are relative to the foot.
struct Vertex // TornadoVertex_Z
{
    float pos[3], normal[3], uvAlphaAdd[4], tangent[3], binormal[3];
};
static_assert(sizeof(Vertex) == 64u, "TornadoVertex_Z stride");
struct SmokeVertex // TornadoSmokeVertex_Z
{
    float pos[3], normal[3];
    uint16_t uvBrightAlpha[4];
    float axis[3], rollDistanceAngleSize[4];
};
static_assert(sizeof(SmokeVertex) == 60u, "TornadoSmokeVertex_Z stride");

Vec3f TopOffset(const State& t);
Vec3f CentreAt(const State& t, float share); // of the funnel, 0 at the foot
float RadiusAt(float share);
// Comes up from the ground over `edge` metres, 0: cut off hard by it.
void BuildFunnel(const State& t, float edge, Vertex out[kFunnelVertices]);
void BuildFunnelIndices(uint16_t out[kFunnelIndices]); // clockwise from outside
// Lying flat around its own middle, seen from below.
void BuildDisc(float halfSize, float alpha, Vertex out[kDiscVertices]);
void BuildDiscIndices(uint16_t out[kDiscIndices]);
struct DiscPlace
{
    Vec3f middle; // in the world
    float yaw;
};
DiscPlace DiscAt(const State& t, uint32_t disc);
extern const float kDiscHalfSize[kDiscs], kDiscAlpha[kDiscs];
// `quads` up to kMaxSmoke, kSmokeVertices each, as dense as those of the original's 200 it stands for. A quad is cut into level bands
// and comes up from the ground over `edge` metres; the original fades by the depth behind it. 0: cut off hard by the ground.
void BuildSmoke(const State& t, uint32_t quads, const Vec3f& eye, float edge, SmokeVertex* out);
void BuildSmokeIndices(uint16_t* out); // kMaxSmoke quads

// The things that fly about (0x005BD590, chosen by 0x005BD430). One of each model at a time.
struct WreckageModel
{
    const char* name;
    uint8_t kind;  // 0 thrown up and whirled round, 1 thrown along the ground, 2 falls in front of the player, 3 comes from the side
    bool large;    // more than 0.5 m in radius: lies longer near the player
};
constexpr uint32_t kWreckageModels = 17u, kFirstTree = 9u, kTrees = 6u;
extern const WreckageModel kWreckageModel[kWreckageModels];
struct Flying
{
    bool flies = false, pulled = false;
    Vec3f at, velocity, spin; // spin: axis times radians per second
    float turn[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float age = 0.0f, life = 30.0f;
};
// How long a piece stays, looked at once a second (0x00533EC0): 10 s near the player, 5 s from 200 m on, a large one within 100 m 30 s
float WreckageLife(float life, bool large, float distance);
struct Wreckage
{
    Flying pieces[kWreckageModels];
    uint32_t flying = 0u, thrown = 0u, seed = 0x2545F491u;
    float wait = 1.0f;
};
struct Watcher // The player's vehicle
{
    Vec3f at, velocity, forward;
};
// Around the foot: whether trees stand within 20 m, and how dense they are, 0..1
struct Woods
{
    bool near = false;
    float density = 0.0f;
};
// `most` pieces at a time with the `solid` ones, only models with their bit in `models`. What is thrown at the player can hit vehicles
// (+0xEA9 = 0): the car, the trailer, and trees and boulders while the player is within 250 m. Such a piece is not moved here: the
// result is its model, and `thrown` how it starts; -1: none. The others touch nothing but the ground.
int StepWreckage(Wreckage* w, const State& t, const Watcher& player, const Woods& woods, uint32_t most, uint32_t solid,
                 uint32_t models, Ground ground, void* user, float dt, Flying* thrown);
Mat4 WreckageMatrix(const Flying& piece);

} // namespace tornado

constexpr uint32_t kTornadoBitmaps = 5u; // funnel: colour, normals; discs: colour, normals; smoke
constexpr uint32_t kTornadoBitmapLinkIds[kTornadoBitmaps] = {0x8A32CD3Fu, 0x72A384B2u, 0x7383C071u, 0x329B57EDu, 0xDF625C37u};

#ifdef __vita__

struct GxmTornado
{
    bool built = false;
    alignas(16) uint8_t bitmapRec[kTornadoBitmaps][0x34] = {};
    alignas(16) uint8_t materialRec[3][0xC4] = {}; // funnel, discs, smoke
    VertexBuffer* funnel[kFrameSets] = {};
    VertexBuffer* smoke[kFrameSets] = {};
    VertexBuffer* discs = nullptr;
    IndexBuffer* funnelIndices = nullptr;
    IndexBuffer* discIndices = nullptr;
    IndexBuffer* smokeIndices = nullptr;
    EngineMesh funnelMesh[kFrameSets], smokeMesh[kFrameSets], discMesh[tornado::kDiscs];
};

void* ResolveTornadoBitmap(uint32_t handle);
// Buffers and textures of 1.5 MB; the pixels are not needed afterwards.
bool BuildGxmTornado(Renderer* r, GxmTornado* out, const DpcBitmap bitmaps[kTornadoBitmaps]);
// One draw for the funnel, one for each disc, one for the smoke. Returns the draws.
uint32_t DrawTornado(Renderer* r, GxmTornado* pack, const tornado::State& t, const Vec3f& eye, uint32_t discs, uint32_t smokeQuads,
                     float edge);
void ReleaseGxmTornado(Renderer* r, GxmTornado* pack);

#endif // __vita__

} // namespace fuelgx
