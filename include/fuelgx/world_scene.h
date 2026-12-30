// fuelgx/world_scene.h
//
// Portable C++17 world scene-graph loader & PS Vita GXM 3D world/skybox draw submitter for FUEL (.DPC):
//   - ClassManager_Z complete class CRC registry (0x0068A2C0, 0x0081CF40, 0x00691B50, 0x004D8380)
//   - Low-memory block-streamed .DPC BigFile world loader (FILE* on host, sceIo* on PS Vita)
//   - World_Z (0x007AB360), Node_Z (0x00771D20) + topological row-major D3D worldMatrix composition
//   - Warp_Z / WarpPc_Z skybox (0x00805100 / 0x00849AD0 / 0x00875930)
//   - MaterialAnim_Z (0x00800570) -> Material_Z link resolution
//   - Light_Z (0x007CAB90), LightData_Z (0x007CABC0), HFog_Z (0x007C1C90), HFogData_Z (0x007C1CC0)
//   - Omni_Z (0x00690B50), Camera_Z (0x00664740), LodData_Z (0x00883AB0)
//   - UserDefine_Z (0x007B1CD0 / 0x00686250), GameObj_Z (0x007B7560 / 0x0077C270)
//   - RotShape_Z / RotShapePc_Z (0x0087C8C0) and RotShapeData_Z (0x0087CB40)
//   - Under __vita__, GxmWorldRenderPack + EnqueueWorldDraws skybox, lighting/fog, frustum/distance culling
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti on both 64-bit host and 32-bit PS Vita.
#pragma once

#include <memory>
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <unordered_map>
#include <vector>

#include "fuelgx/batch_ring.h"
#include "fuelgx/occlusion.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/retail_decals.h"
#include "fuelgx/world_lod.h"
#include "fuelgx/world_search.h"
#include "fuelgx/world_skin.h"

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// 1. ClassManager_Z compile-time Name_Z::GetID CRC32 & class registry
// ---------------------------------------------------------------------------------------------------------

// Compile-time equivalent of DpcNameId / Name_Z::GetID (0x00669160): ASCII 'A'..'Z' folded to 'a'..'z',
// MSB-first 0x04C11DB7 polynomial table stepped right.
constexpr uint32_t ConstZounaNameId(const char* name, uint32_t seed = 0u)
{
    if (!name)
        return seed;
    uint32_t crc = seed;
    for (size_t i = 0u; name[i] != '\0'; ++i)
    {
        uint8_t ch = static_cast<uint8_t>(name[i]);
        if (ch >= 0x41u && ch <= 0x5Au)
            ch = static_cast<uint8_t>(ch + 0x20u);
        uint32_t c = ((static_cast<uint32_t>(ch) ^ crc) & 0xFFu) << 24;
        for (int b = 0; b < 8; ++b)
            c = (c & 0x80000000u) ? ((c << 1) ^ 0x04C11DB7u) : (c << 1);
        crc = (crc >> 8) ^ c;
    }
    return crc;
}

// Core engine & archive class CRCs (complementing kClassCrcMeshZ..kClassCrcMaterialObjZ in dpc_mesh.h).
constexpr uint32_t kClassCrcBaseObjectZ      = ConstZounaNameId("BaseObject_Z");      // 0xCF1F59B9
constexpr uint32_t kClassCrcResourceObjectZ  = ConstZounaNameId("ResourceObject_Z");  // 0x3030839E
constexpr uint32_t kClassCrcObjectZ          = ConstZounaNameId("Object_Z");          // 0x58B4E04B
constexpr uint32_t kClassCrcObjectDataZ      = ConstZounaNameId("ObjectData_Z");      // 0x1F51EEDA
constexpr uint32_t kClassCrcObjectDatasZ     = ConstZounaNameId("ObjectDatas_Z");     // 0xC7DC09C6
constexpr uint32_t kClassCrcPointsZ          = ConstZounaNameId("Points_Z");          // 0x1D313D23
constexpr uint32_t kClassCrcPointsDataZ      = ConstZounaNameId("PointsData_Z");      // 0x84184DCC
constexpr uint32_t kClassCrcWorldZ           = ConstZounaNameId("World_Z");           // 0x39B67ECB
constexpr uint32_t kClassCrcSubWorldZ        = ConstZounaNameId("SubWorld_Z");        // 0x1A85B5B2
constexpr uint32_t kClassCrcGenWorldSurfaceZ = ConstZounaNameId("GenWorldSurface_Z"); // 0xDC4011D6
constexpr uint32_t kClassCrcWorldRefZ        = ConstZounaNameId("WorldRef_Z");        // 0xAD3B9375
constexpr uint32_t kClassCrcWarpZ            = ConstZounaNameId("Warp_Z");            // 0x4274C167
#ifndef FUELGX_WORLD_TERRAIN_CLASS_CRCS_DEFINED
#define FUELGX_WORLD_TERRAIN_CLASS_CRCS_DEFINED
constexpr uint32_t kClassCrcGenWorldZ        = ConstZounaNameId("GenWorld_Z");        // 0x31FA94AE
constexpr uint32_t kClassCrcBinaryZ          = ConstZounaNameId("Binary_Z");          // 0x86B29C80
constexpr uint32_t kClassCrcGwRoadZ          = ConstZounaNameId("GwRoad_Z");          // 0xE53AC75F
constexpr uint32_t kClassCrcSplineZ          = ConstZounaNameId("Spline_Z");          // 0x43A9B06F
constexpr uint32_t kClassCrcSplineGraphZ     = ConstZounaNameId("SplineGraph_Z");     // 0x71E0C01C
constexpr uint32_t kClassCrcNodeZ            = ConstZounaNameId("Node_Z");            // 0x85D02528
constexpr uint32_t kClassCrcUserDefineZ      = ConstZounaNameId("UserDefine_Z");      // 0x52F79F96
constexpr uint32_t kClassCrcMaterialAnimZ    = ConstZounaNameId("MaterialAnim_Z");    // 0xE48C96A6
#endif
constexpr uint32_t kClassCrcHFieldZ          = ConstZounaNameId("HField_Z");          // 0xB92AD088
constexpr uint32_t kClassCrcMeshDataZ        = ConstZounaNameId("MeshData_Z");        // 0xD8220A84
constexpr uint32_t kClassCrcSurfaceDatasZ    = ConstZounaNameId("SurfaceDatas_Z");    // 0xDF6328C1
constexpr uint32_t kClassCrcLodDataZ         = ConstZounaNameId("LodData_Z");         // 0xCB651EC3
constexpr uint32_t kClassCrcFontsZ           = ConstZounaNameId("Fonts_Z");           // 0x5B8D8B5E
constexpr uint32_t kClassCrcLightZ           = ConstZounaNameId("Light_Z");           // 0x7259FBDF
constexpr uint32_t kClassCrcLightDataZ       = ConstZounaNameId("LightData_Z");       // 0x329378EA
constexpr uint32_t kClassCrcHFogZ            = ConstZounaNameId("HFog_Z");            // 0xA313451C
constexpr uint32_t kClassCrcHFogDataZ        = ConstZounaNameId("HFogData_Z");        // 0xBF5BDA72
constexpr uint32_t kClassCrcOmniZ            = ConstZounaNameId("Omni_Z");            // 0x20C0683D
constexpr uint32_t kClassCrcFlareZ           = ConstZounaNameId("Flare_Z");           // 0x8351AF97
constexpr uint32_t kClassCrcFlareDataZ       = ConstZounaNameId("FlareData_Z");       // 0x5314692D
constexpr uint32_t kClassCrcCameraZ          = ConstZounaNameId("Camera_Z");          // 0xFCC62509
constexpr uint32_t kClassCrcGameZ            = ConstZounaNameId("Game_Z");            // 0xEE9E9B4B
constexpr uint32_t kClassCrcGameObjZ         = ConstZounaNameId("GameObj_Z");         // 0xF42D99BD
constexpr uint32_t kClassCrcTxtZ             = ConstZounaNameId("Txt_Z");             // 0xFF99AB2A
constexpr uint32_t kClassCrcRotShapeZ        = ConstZounaNameId("RotShape_Z");        // 0x33A508E6
constexpr uint32_t kClassCrcRotShapeDataZ    = ConstZounaNameId("RotShapeData_Z");    // 0x60E9F5C0
constexpr uint32_t kClassCrcParticlesZ       = ConstZounaNameId("Particles_Z");       // 0xC56963DE
constexpr uint32_t kClassCrcParticlesDataZ   = ConstZounaNameId("ParticlesData_Z");   // 0x38E481D7
constexpr uint32_t kClassCrcEmiterZ          = ConstZounaNameId("Emiter_Z");          // 0x02F538A1
constexpr uint32_t kClassCrcTreeZ            = ConstZounaNameId("Tree_Z");            // 0xABC17057
constexpr uint32_t kClassCrcRoadZ            = ConstZounaNameId("Road_Z");            // 0x45B01324
constexpr uint32_t kClassCrcGraphZ           = ConstZounaNameId("Graph_Z");           // 0x52E7BB7B
constexpr uint32_t kClassCrcSplineZoneZ      = ConstZounaNameId("SplineZone_Z");      // 0xB77BBE8B
constexpr uint32_t kClassCrcCameraZoneZ      = ConstZounaNameId("CameraZone_Z");      // 0xED2FCFE6
constexpr uint32_t kClassCrcOccluderZ        = ConstZounaNameId("Occluder_Z");        // 0x044F5CD4
constexpr uint32_t kClassCrcCollisionVolZ    = ConstZounaNameId("CollisionVol_Z");    // 0x8EF49632
#ifndef FUELGX_SOUND_Z_CLASS_CRC_DEFINED
#define FUELGX_SOUND_Z_CLASS_CRC_DEFINED
constexpr uint32_t kClassCrcSoundZ           = ConstZounaNameId("Sound_Z");           // 0x329ECCE8
#endif
constexpr uint32_t kClassCrcAnimationZ       = ConstZounaNameId("Animation_Z");       // 0x46107D89
constexpr uint32_t kClassCrcAnimFrameZ       = ConstZounaNameId("AnimFrame_Z");       // 0xF56DAEC1
constexpr uint32_t kClassCrcRtcZ             = ConstZounaNameId("Rtc_Z");             // 0x2A11CEE8

static_assert(ConstZounaNameId("Mesh_Z") == kClassCrcMeshZ, "ConstZounaNameId must match DpcNameId");
static_assert(ConstZounaNameId("MaterialAnim_Z") == 0xE48C96A6u, "MaterialAnim_Z CRC check");
static_assert(ConstZounaNameId("World_Z") == 0x39B67ECBu, "World_Z CRC check");
static_assert(ConstZounaNameId("Node_Z") == 0x85D02528u, "Node_Z CRC check");
static_assert(ConstZounaNameId("Warp_Z") == 0x4274C167u, "Warp_Z CRC check");

struct ZounaClassInfo
{
    uint32_t classCrc;
    const char* className;
    const char* parentClassName;
};

// Returns the canonical Zouna class name for `classCrc`, or nullptr if unknown / 0.
const char* GetZounaClassName(uint32_t classCrc);
const ZounaClassInfo* FindZounaClassInfo(uint32_t classCrc);
const ZounaClassInfo* GetZounaClassTable(size_t* outCount);

// ---------------------------------------------------------------------------------------------------------
// 2. Decoded world scene-graph record types
// ---------------------------------------------------------------------------------------------------------

struct WorldRecord
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    uint32_t rootNodeLinkId = 0;
    uint32_t warpLinkId = 0; // Skybox Warp_Z linkId
    uint32_t gameObjLinkId = 0;
    uint32_t subWorldLinkId = 0;
    uint32_t genWorldLinkId = 0;
    uint32_t worldChecksum = 0;

    std::vector<uint32_t> resourceLinkIds;
    std::string scriptText;

    uint32_t displaySeadGridCount = 0;
    uint32_t displaySeadEntryCount = 0;
    uint32_t collideSeadGridCount = 0;
    uint32_t collideSeadEntryCount = 0;
    Vec3f bboxMin = {0.0f, 0.0f, 0.0f};
    Vec3f bboxMax = {0.0f, 0.0f, 0.0f};
    bool hasBounds = false;

    std::vector<uint32_t> cameraZoneLinkIds;
    std::vector<uint32_t> occluderLinkIds;
    std::vector<uint32_t> splineZoneLinkIds;
    std::vector<uint32_t> splineLinkIds;
    std::vector<uint32_t> navLinkIds;
    std::vector<uint32_t> extraZoneLinkIds;
    uint32_t reservedTailWord = 0;
    std::vector<uint32_t> materialAnimLinkIds;
};

struct WorldNode
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;

    uint32_t parentLinkId = 0;
    uint32_t headSonLinkId = 0;
    uint32_t prevLinkId = 0;
    uint32_t nextLinkId = 0;

    uint32_t objectLinkId = 0;
    uint32_t objectDatasLinkId = 0;
    uint32_t lightLinkId = 0;
    uint32_t hfogLinkId = 0;
    uint32_t userDefineLinkId = 0;
    uint32_t radiosityBitmapLinkId0 = 0;
    uint32_t radiosityBitmapLinkId1 = 0;

    uint32_t flags = 0;
    Vec3f localTranslation = {0.0f, 0.0f, 0.0f};
    Vec4f localRotation = {0.0f, 0.0f, 0.0f, 1.0f}; // Quaternion (x, y, z, w)
    float localScale = 1.0f;
    Vec3f localScale3 = {1.0f, 1.0f, 1.0f};

    Vec4f worldRotation = {0.0f, 0.0f, 0.0f, 1.0f};
    float worldScale = 1.0f;
    Vec4f color = {1.0f, 1.0f, 1.0f, 1.0f};

    Mat4 serializedWorldMatrix = {};
    bool hasSerializedWorldMatrix = false;

    // Row-major D3D row-vector convention (p_world = p_local * worldMatrix; row 3 = world translation).
    Mat4 worldMatrix = {};

    Vec3f bsphereCenter = {0.0f, 0.0f, 0.0f};
    float bsphereRadius = -1.0f;
    Vec3f worldBsphereCenter = {0.0f, 0.0f, 0.0f};
    float worldBsphereRadius = 0.0f;

    int32_t parentIndex = -1;
    std::vector<int32_t> childIndices;

    // Which missions show the node (ResolveNodeConditions): kNodeAlwaysShown, kNodeNeverShown, or the number N of
    // the one career race "CR<N>-..." that does.
    int16_t shownInRace = 0;
    int16_t shownAtGate = -1; // >= 0: a popping checkpoint, shown only while this is the next gate of that race
    bool blocksRoad = false; // User define IA_BLOCK_ROAD: computer drivers keep off the road under it while it is shown
};

constexpr uint32_t kNodeCollides = 0x08000000u; // WorldNode::flags

constexpr int16_t kNodeAlwaysShown = 0;
// WorldNode::flags. A far-visible node (0x0065C250) is not in the DisplaySEAD but in a list of the world that is drawn
// up to the far plane; only its own fade distance limits it.
constexpr uint32_t kNodeFarVisible = 0x00000800u;
constexpr uint32_t kNodeNotInDisplaySead = 0x00020000u;
constexpr int16_t kNodeNeverShown = -1; // hidden outside of races, and no single career race shows it

inline bool NodeIsShown(int16_t shownInRace, int32_t activeCareerRace)
{
    return shownInRace == kNodeAlwaysShown || (shownInRace > 0 && shownInRace == activeCareerRace);
}

// `raceGate`: index of the next gate within the lap, -1 outside of a race.
inline bool NodeIsShown(const WorldNode& node, int32_t activeCareerRace, int32_t raceGate)
{
    return NodeIsShown(node.shownInRace, activeCareerRace) && (node.shownAtGate < 0 || node.shownAtGate == raceGate);
}

struct WorldWarpFace
{
    Vec3f positions[4] = {};
    Vec2f uvs[4] = {};
    uint32_t rawMaterialLinkId = 0;
    uint32_t materialLinkId = 0; // Resolved via MaterialAnimLink -> Material_Z
    bool enabled = true;
};

struct WorldWarp
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    uint32_t flags = 0; // Bit 0x80 disables all faces; bit (1 << f) disables face f
    Vec3f corners[8] = {};
    float paramA = 0.0f;
    float paramB = 0.0f;
    float radius = 50.0f;
    uint32_t faceMaterialLinkIds[6] = {};
    uint32_t resolvedFaceMaterialLinkIds[6] = {};
    uint32_t extraLinkId = 0;
    std::vector<uint32_t> extraLinkIds;
    WorldWarpFace faces[6] = {};
};

struct MaterialAnimLink
{
    uint32_t animLinkId = 0;
    uint32_t nameCrc = 0;
    uint32_t matLinkId = 0;
    uint32_t firstTexLinkId = 0;
    float maxTime = 0.0f;
    uint8_t playFlags = 0;
};

struct WorldLight
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    Vec4f rotation = {0.0f, 0.0f, 0.0f, 1.0f};
    Vec3f direction = {0.0f, 1.0f, 0.0f};
    Vec3f color = {1.0f, 1.0f, 1.0f};
    float intensity = 1.0f;
    Vec3f ambient = {0.3f, 0.3f, 0.3f};
    Vec3f position = {0.0f, 0.0f, 0.0f};
};

struct WorldLightData
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    uint32_t flags = 0;
    Vec3f direction = {0.0f, 1.0f, 0.0f};
    Vec3f color = {1.0f, 1.0f, 1.0f};
    Vec3f position = {0.0f, 0.0f, 0.0f};
    uint32_t lightFlags = 0;
    Vec3f ambient = {0.3f, 0.3f, 0.3f};
};

struct WorldHFog
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    Mat4 localMatrix = {};
    Vec4f rotation = {0.0f, 0.0f, 0.0f, 1.0f};
    Vec3f color = {0.7f, 0.78f, 0.88f};
    Vec3f position = {0.0f, 0.0f, 0.0f};
    Vec3f scale = {1.0f, 1.0f, 1.0f};
    float startDist = 100.0f;
    float endDist = 2000.0f;
    float density = 1.0f;
    bool active = false;
};

struct WorldHFogData
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    uint32_t flags = 0;
    Mat4 fogMatrix = {};
    Vec3f color = {0.7f, 0.78f, 0.88f};
    float startDist = 100.0f;
    float endDist = 2000.0f;
    float density = 1.0f;
    bool active = false;
};

struct WorldOmni
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    Mat4 localMatrix = {};
    Mat4 projMatrix = {};
    Vec3f position = {0.0f, 0.0f, 0.0f};
    Vec3f worldPosition = {0.0f, 0.0f, 0.0f};
    Vec3f color = {1.0f, 1.0f, 1.0f};
    float luminance = 1.0f;
    Vec3f scaledColor = {1.0f, 1.0f, 1.0f};
    Vec3f attenuation = {1.0f, 0.0f, 0.01f};
    float spotInner = 0.0f;
    float spotOuter = 0.0f;
    float radius = 10.0f;
    uint32_t textureLinkIds[2] = {};
    uint32_t ownerNodeLinkId = 0;
};

struct WorldCamera
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    float fovRadians = 1.04719755f;
    float rollRadians = 0.0f;
    float nearZ = 0.25f;
    float farZ = 5000.0f;
    uint32_t targetNodeLinkId = 0;
    uint32_t ownerNodeLinkId = 0;
    Vec3f worldEye = {0.0f, 2.0f, -6.0f};
    Vec3f worldTarget = {0.0f, 1.0f, 0.0f};
    Vec3f worldUp = {0.0f, 1.0f, 0.0f};
    bool hasWorldPose = false;
};

struct WorldLodData
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    uint32_t flags = 0;
    std::vector<uint32_t> partDataLinkIds;
    uint32_t extraLinkId = 0;
    bool hasInlineLight = false;
    WorldLightData inlineLight;
    uint32_t lightObjectLinkId = 0;
};

struct WorldLodLink
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    DpcDrawRange drawRange;
    std::vector<uint32_t> partLinkIds;
    uint32_t skelLinkId = 0;
    uint32_t userDefineLinkId = 0;
};

// Particles_Z: a particle effect of one or more emitters (world_particles.h simulates it).
struct ParticleKey
{
    float time = 0.0f; // 0..1 of the emitter duration or of the particle life
    float value[4] = {};
};

struct ParticleTrack
{
    bool stepped = false; // no interpolation
    std::vector<ParticleKey> keys;
};

constexpr uint32_t kParticleLoop = 0x1u;        // starts again after the duration
constexpr uint32_t kParticleBurst = 0x8u;       // one second worth of particles at the start
constexpr uint32_t kParticleFromDisc = 0x40u;   // from a disc through a second disc above it
constexpr uint32_t kParticleFromBox = 0x80u;    // straight up from a rectangle
constexpr uint32_t kParticleLocalSpace = 0x200u; // moves with the node
constexpr uint32_t kParticleWind = 0x4000u;     // the wind of the weather bends it (wind::Bend)
// Not used here: 0x400 collision, 0x2 / 0x4 / 0x20 fixed axes.

struct ParticleEmitterDef
{
    int16_t maxCount = 0;
    int16_t rate = 0;           // particles per second
    float duration = 0.0f;      // s
    float speed = 0.0f;         // m/s
    float rotationSpeed = 0.0f; // rad/s
    float shape[4] = {};        // tilt, its range, turn, its range (rad); disc: radius, height, second radius; box: z, -, x
    float life = 0.0f;          // s
    float scaleX = 0.0f;        // m
    float scaleY = 0.0f;
    float swirlAmplitude = 0.0f; // m
    float swirlPeriod = 0.0f;    // s
    float variation = 0.0f;      // random share of the swirl
    float gravity = 0.0f;        // m/s^2
    uint32_t flags = 0;
    ParticleTrack birthTrack;      // over the duration: life, speed
    ParticleTrack emitterTrack;    // over the duration: scale, rotation speed, rate, gravity
    ParticleTrack lifeTrack;       // over the life: x scale, rotation speed, velocity, alpha
    ParticleTrack scaleYTrack;     // over the life
    ParticleTrack birthColorTrack; // over the duration
    ParticleTrack lifeColorTrack;  // over the life
    ParticleTrack gravityTrack;    // over the life
    uint32_t materialLinkId = 0;   // MaterialAnim_Z or Material_Z
};

struct ParticlesDef
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    std::vector<ParticleEmitterDef> emitters;
};

struct WorldUserDefine
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    std::string text;
};

struct WorldGameObjEntry
{
    std::string name;
    uint32_t tagCrc = 0;
    std::vector<uint32_t> objectLinkIds;
};

struct WorldGameObj
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    std::vector<WorldGameObjEntry> entries;
};

struct WorldRotShape
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    std::vector<Vec3f> localPositions;
    std::vector<Vec4f> rotations;
    std::vector<uint32_t> materialIndices;
    std::vector<uint32_t> extraIndices;
    std::vector<Vec3f> sizeParams; // 2 Vec3f entries per billboard (top-left, bottom-right offsets)
    std::vector<Vec2f> uvs;        // 4 Vec2f entries per billboard
    std::vector<uint32_t> materialLinkIds;
    std::vector<uint32_t> resolvedMaterialLinkIds;
    float nearFade = 0.0f; // +0x9C, as DpcDrawRange::nearFade: 0x008834F0 gives it to 0x00672950
    uint16_t billboardType = 0;
};

struct WorldRotShapeData
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    uint32_t flags = 0;
    uint32_t entryCount = 0;
};

struct WorldLightingState
{
    Vec3f sunDir = {0.45f, 0.78f, -0.43f}; // Unit vector toward sun
    Vec3f sunColor = {1.0f, 0.96f, 0.88f};
    Vec3f ambientColor = {0.38f, 0.42f, 0.48f};
    Vec3f skyDir = {0.0f, 1.0f, 0.0f};
    Vec3f skyColor = {0.38f, 0.42f, 0.48f};
    Vec3f skyAmbient = {0.38f, 0.42f, 0.48f};

    bool fogEnabled = false;
    Vec3f fogColor = {0.65f, 0.75f, 0.88f};
    float fogStart = 150.0f;
    float fogEnd = 2500.0f;
    float fogDensity = 0.0f;
    Vec4f fogPlane = {0.0f, 0.0f, 0.0f, 1.0f};
};

struct WorldScene
{
    char versionString[256] = {};
    bool isLegacy07 = false;
    uint32_t blockCount = 0;
    uint32_t totalObjects = 0;
    uint32_t streamedObjects = 0;
    uint32_t unknownClassObjects = 0;
    uint32_t framingErrors = 0;
    uint32_t decompressionErrors = 0;
    uint32_t payloadParseErrors = 0;

    std::vector<WorldRecord> worlds;
    std::vector<WorldNode> nodes;
    std::vector<WorldWarp> warps;
    std::vector<MaterialAnimLink> materialAnims;
    std::vector<WorldLight> lights;
    std::vector<WorldLightData> lightDatas;
    std::vector<WorldHFog> hfogs;
    std::vector<WorldHFogData> hfogDatas;
    std::vector<WorldOmni> omnis;
    std::vector<WorldCamera> cameras;
    std::vector<WorldLodData> lodDatas;
    std::vector<WorldLodLink> lodLinks;
    std::vector<WorldUserDefine> userDefines;
    std::vector<ParticlesDef> particles;
    std::vector<WorldGameObj> gameObjs;
    std::vector<WorldRotShape> rotShapes;
    std::vector<WorldRotShapeData> rotShapeDatas;

    Vec3f bboxMin = {0.0f, 0.0f, 0.0f};
    Vec3f bboxMax = {0.0f, 0.0f, 0.0f};
    bool hasBounds = false;

    // Resolves `linkOrAnimId` through `materialAnims` (`animLinkId -> matLinkId`); returns `linkOrAnimId` if not an anim.
    uint32_t ResolveMaterialLinkId(uint32_t linkOrAnimId) const;

    const WorldNode* FindNode(uint32_t linkId) const;
    int32_t FindNodeIndex(uint32_t linkId) const;
    const WorldWarp* FindWarp(uint32_t linkId) const;
    const WorldLight* FindLight(uint32_t linkId) const;
    const WorldLightData* FindLightData(uint32_t linkId) const;
    const WorldHFog* FindHFog(uint32_t linkId) const;
    const WorldLodData* FindLodData(uint32_t linkId) const;
    const WorldUserDefine* FindUserDefine(uint32_t linkId) const;
    const WorldRotShape* FindRotShape(uint32_t linkId) const;
};

// Free-function alias for `ws.ResolveMaterialLinkId(linkOrAnimId)`.
inline uint32_t ResolveMaterialLinkId(const WorldScene& ws, uint32_t linkOrAnimId)
{
    return ws.ResolveMaterialLinkId(linkOrAnimId);
}

// ---------------------------------------------------------------------------------------------------------
// 3. Transform math, raw record parsers, hierarchy evaluator & block-streamed loaders
// ---------------------------------------------------------------------------------------------------------

// Builds a row-major D3D local transform matrix (row-vector convention: p' = p * M; row 3 = translation).
Mat4 BuildNodeLocalMatrix(const Vec3f& translation, const Vec4f& rotationQuat, const Vec3f& scale);
// Multiplies two row-major 4x4 matrices (`out = a * b`, applying `a` first then `b` to row vectors).
Mat4 MulMat4RowMajor(const Mat4& a, const Mat4& b);

// Objects that no longer are where the map has them, and the pieces of broken ones (loose_objects.h).
struct MovedObjects
{
    struct Pose
    {
        bool gone = false; // Broken: not drawn
        Vec3f from, to;    // A point p of the object is now at (p - from) * turn + to
        float turn[3][3];
    };
    struct Piece
    {
        uint32_t lodLinkId = 0;
        float scale = 1.0f;
        Mat4 world;
        bool flies = false; // Nothing hits it, its clip runs at any distance, and all of it is seen up to kObjectViewDistance
        bool hollow = false; // Nothing hits it and its clip runs at any distance, but it ends with the view like the rest
        uint8_t clip = 0u;   // Of WorldSkinRig: 1 = the other one
        float alpha = 1.0f;
    };
    std::unordered_map<uint32_t, Pose> nodes; // By Node_Z link
    std::vector<Piece> pieces;
    uint32_t filter[16] = {};                 // Which low bits of a link occur in `nodes`

    void Clear();
    void Add(uint32_t nodeLinkId, const Pose& pose);
    const Pose* Find(uint32_t nodeLinkId) const
    {
        if ((filter[(nodeLinkId >> 5) & 15u] >> (nodeLinkId & 31u) & 1u) == 0u)
            return nullptr;
        const auto it = nodes.find(nodeLinkId);
        return it != nodes.end() ? &it->second : nullptr;
    }
};
Vec3f MovedPoint(const MovedObjects::Pose& pose, const Vec3f& point);
Mat4 MovedMatrix(const MovedObjects::Pose& pose, const Mat4& world);

bool ParseWorldPayload(const uint8_t* data, size_t size, WorldRecord* out);
bool ParseNodePayload(const uint8_t* data, size_t size, WorldNode* out);
bool ParseWarpPayload(const uint8_t* data, size_t size, WorldWarp* out);
bool ParseMaterialAnimPayload(const uint8_t* data, size_t size, MaterialAnimLink* out);
bool ParseLightPayload(const uint8_t* data, size_t size, WorldLight* out);
bool ParseLightDataPayload(const uint8_t* data, size_t size, WorldLightData* out);
bool ParseHFogPayload(const uint8_t* data, size_t size, WorldHFog* out);
bool ParseHFogDataPayload(const uint8_t* data, size_t size, WorldHFogData* out);
bool ParseOmniPayload(const uint8_t* data, size_t size, WorldOmni* out);
bool ParseCameraPayload(const uint8_t* data, size_t size, WorldCamera* out);
bool ParseLodDataPayload(const uint8_t* data, size_t size, WorldLodData* out);
bool ParseUserDefinePayload(const uint8_t* data, size_t size, WorldUserDefine* out);
bool ParseParticlesPayload(const uint8_t* data, size_t size, ParticlesDef* out);

// Sets WorldNode::shownInRace from the user defines, with the rules of the retail mission code:
//  - CONDITION_OBJECT + DEFAULTHIDE (0x00513010) hides the node; the first word SONS adds all its descendants. Only
//    UNHIDE_M_RUNNING CR<N>-... shows them again, while that race runs.
//  - the EditRaceCheck nodes of a MISSION_COURSE with EditRacePoppingCheckpoint are hidden with all their
//    descendants (0x004F4DB0): they are the checkpoint models of the race. While it runs only the one of the next gate
//    is shown (0x004F73B0): WorldNode::shownAtGate.
//  - IA_BLOCK_ROAD (0x0055EDD0) sets WorldNode::blocksRoad.
void ResolveNodeConditions(std::vector<WorldNode>* nodes, const std::vector<WorldUserDefine>& userDefines);
// Number N of the race CR<N>-... that streams the WorldRef_Z of a node with this user define in at its start and out at
// its end (CONDITION_OBJECT + STREAM_M_TELEPORT / UNSTREAM_M_END, 0x00513630); 0 = none.
int32_t RaceThatStreams(const std::string& userDefineText);
// True when no texel of a DXT1 or DXT5 bitmap (all mips) is below alpha 0.5.
// Without pixels: what NoteSolidBitmap found while they were there.
bool BitmapIsSolid(const DpcBitmap& bitmap);
// The large triangles of a draw of a mesh whose vertices are still in memory. Its walls begin at this radius.
constexpr float kLeastWallRadius = 3.0f;
void PickWalls(const DpcMesh& mesh, uint32_t groupIndex, OccluderPicker* picker);
// Texels of the first mip below alpha 0.5, in percent; without pixels as BitmapIsSolid.
int BitmapEmptyPercent(const DpcBitmap& bitmap);
// The only texel of the last mip, the mean of the texture. False for other formats than DXT1 and DXT5, or without that mip.
bool BitmapMean(const DpcBitmap& bitmap, uint8_t rgba[4]);

// Whether it is drawn with a specular map and a specular colour (PartLook::kGloss, world_lod.h).
bool HasGloss(const EngineMaterial* mat);
void NoteSolidBitmap(DpcBitmap* bitmap);
bool ParseGameObjPayload(const uint8_t* data, size_t size, WorldGameObj* out);
bool ParseRotShapePayload(const uint8_t* data, size_t size, uint32_t objectFlags, WorldRotShape* out);
bool ParseRotShapeDataPayload(const uint8_t* data, size_t size, WorldRotShapeData* out);

// Builds parent -> children indices (`headSonLinkId` + `nextLinkId` and `parentLinkId`), computes row-major
// `worldMatrix` for every `Node_Z` in topological root-to-leaf order, and resolves linked camera/omni/material/fog poses.
bool EvaluateWorldHierarchy(WorldScene* ws);

bool LoadWorldSceneFromMemory(const uint8_t* data, size_t size, WorldScene* out);
bool LoadWorldSceneFromFile(const char* path, WorldScene* out);

// ---------------------------------------------------------------------------------------------------------
// 4. Spawn & lighting query helpers
// ---------------------------------------------------------------------------------------------------------

bool FindCameraSpawn(const WorldScene& ws, Vec3f* outEye, Vec3f* outTarget, float* outFov = nullptr);
bool FindVehicleSpawnFromNodes(const WorldScene& ws, Vec3f* outPos, float* outYaw = nullptr);
void ResolveActiveSunAndFog(const WorldScene& ws, WorldLightingState* out);

// ---------------------------------------------------------------------------------------------------------
// 5. PS Vita GXM 3D World & Skybox Render Integration
// ---------------------------------------------------------------------------------------------------------
#ifdef __vita__

struct WorldDrawStats
{
    uint32_t skyboxFacesQueued = 0;
    uint32_t totalInstances = 0;
    uint32_t visibleInstances = 0;
    uint32_t culledByDistance = 0;
    uint32_t culledByFrustum = 0;
    uint32_t culledBySize = 0;
    uint32_t culledByWalls = 0u, wallTriangles = 0u; // fully behind the walls of others (occlusion.h)
    uint32_t batchedSubmeshes = 0;    // drawn inside a GxmWorldStaticBatch
    uint32_t reducedLodInstances = 0; // drawn with a part other than 0
    uint32_t submeshesQueued = 0;
    uint32_t skinnedSubmeshesQueued = 0;
    uint32_t billboardInstancesQueued = 0;
    uint32_t trianglesQueued = 0;
};

struct GxmWorldSkyboxFace
{
    EngineMesh mesh;
    const EngineMaterial* material = nullptr;
    uint32_t materialLinkId = 0;
    bool enabled = false;
};

struct GxmWorldSubmeshRef
{
    EngineMesh mesh;
    Vec3f localCenter = {0.0f, 0.0f, 0.0f}; // bounds of this draw group alone, object space
    float localRadius = -1.0f;              // < 0: unknown, only the instance bounds are tested
    Vec3f localHalf = {0.0f, 0.0f, 0.0f};   // of the box around them
    const EngineMaterial* material = nullptr;
    uint32_t groupIndex = 0;                // DpcMesh::groups
    uint32_t materialFlags = 0;
    float opacity = 1.0f;
    bool usesSkinning = false;
    uint32_t meshLinkId = 0;
    const WorldSkinPalette* skinPalette = nullptr; // null: rest pose
    bool isTranslucent = false;
    bool twoSided = false;
    int32_t batchIndex = -1;      // GxmWorldRenderPack::batches, -1: always drawn on its own
    uint32_t batchFirstIndex = 0; // this copy's indices in GxmWorldRenderPack::batchIndices
    uint32_t batchIndexCount = 0;
    bool solidCaster = false;     // casts through GxmWorldLodPart::casterMeshes or the caster buffer
    bool noCaster = false;        // mostly holes (casterholes): casts no shadow
    bool alphaCaster = false;     // casts through the caster buffer when casterSpan[1] is not empty
    uint32_t firstPiece = 0, pieceCount = 0; // of GxmWorldRenderPack::pieces (mesh_pieces.h); count 0: drawn whole
};

// Small opaque draw groups with the same material (trees, tyres, signs), one copy per instance with the node transform
// applied. The copies visible in a frame are drawn with one call through a per-frame index list.
// EnqueueWorldDraws runs up to three times in a frame (shadow slice 0, one of the slices 1 - 3, the view). Each use needs its
// own indices and mesh record until the GPU is done with the frame: 3 uses x (3 display buffers + the frame being built).
constexpr uint32_t kBatchFrameSlots = kBatchRingUses;

struct GxmWorldStaticBatch
{
    EngineMesh mesh;
    const EngineMaterial* material = nullptr;
    bool twoSided = false;
    mutable EngineMesh frameMesh[kBatchFrameSlots];         // index range of `mesh` of each use
    mutable float nearestDist = 0.0f;                       // this frame
    mutable float nearestDepth = 0.0f;                      // this frame
    mutable bool inBeam = false;                            // this frame (headcull)
    mutable std::vector<const GxmWorldSubmeshRef*> visible; // this frame
};

// Shadow casters. The caster shaders read of a material only the diffuse alpha (clip(a - .5) in ph_shadow). So groups with a
// solid diffuse map (BitmapIsSolid) need no material and runs of them are one draw. Small parts are also copied into one
// buffer per pack with the node transform applied: one draw per GxmWorldCasterClass, whatever the number of objects. The
// alpha tested groups share a class when diffuse map and texture matrix are the same.
struct GxmWorldCasterMesh
{
    EngineMesh mesh;
    bool twoSided = false;
    uint32_t firstPiece = 0, pieceCount = 0; // of GxmWorldRenderPack::pieces; count 0: drawn whole
};
// Sorts solid groups and joins those that follow each other in the index buffer.
void MergeCasterRuns(std::vector<GxmWorldCasterMesh>* meshes);
// `boxcull`: may this pass test boxes after the spheres? (casters: a shadow slice)
bool BoxCullOn(bool casters);
// Between BeginRetailShadowSlice and EndRetailShadows. `solid`: without the alpha test, any material will do.
bool EnqueueStaticCaster(Renderer* r, const EngineMaterial* material, const EngineMesh* mesh, bool twoSided, bool solid);
struct GxmWorldCasterClass
{
    const EngineMaterial* material = nullptr; // null: solid
    bool twoSided = false;
    mutable std::vector<uint32_t> visible;    // this slice: indices in GxmWorldRenderPack::casterRanges
};
struct GxmWorldCasterRange
{
    uint32_t classIndex = 0;
    uint32_t firstIndex = 0; // in GxmWorldRenderPack::casterIndices
    uint32_t indexCount = 0;
    Vec3f center = {}, half = {}; // its box in the world
};
constexpr uint32_t kPieceMeshes = 64u; // most draws of pieces in one use of a pack (kBatchFrameSlots); beyond that they are drawn whole
constexpr uint32_t kCasterFrameSlots = 8u; // two slices per frame x (3 display buffers + the frame being built)

// One Lod_Z part: a run of GxmWorldRenderPack::boundSubmeshes and the part's own Mesh_Z draw range.
struct GxmWorldLodPart
{
    uint32_t firstSubmesh = 0;
    uint32_t submeshCount = 0;
    uint32_t firstCasterMesh = 0; // GxmWorldRenderPack::casterMeshes, when casterSpan[0] is empty
    uint32_t casterMeshCount = 0;
    bool casterCoversAll = false; // nothing is left to draw group by group
    bool heavy = false;           // IsHeavy (world_lod.h)
    PartLook look;
    struct CasterSpan // of GxmWorldRenderPack::casterRanges, count 0: not in the caster buffer
    {
        uint32_t first = 0;
        uint32_t count = 0;
    };
    CasterSpan casterSpan[2];     // solid groups, alpha tested groups
    uint32_t firstWall = 0, wallCount = 0; // of GxmWorldRenderPack::walls
    float fadeDistance = 0.0f;
    DpcDrawRange range;
};

struct GxmWorldInstance
{
    uint32_t nodeIndex = 0;
    uint32_t nodeLinkId = 0;
    uint32_t objectLinkId = 0;
    Mat4 worldMatrix = {};
    Vec3f worldCenter = {0.0f, 0.0f, 0.0f};
    float worldRadius = 1.0f;
    float matrixScale = 1.0f;
    // Retail draw rules (world_lod.h). Exactly one part is drawn; a direct Mesh_Z has a single part.
    Vec3f pivot = {0.0f, 0.0f, 0.0f};   // node world position, the distance reference of the retail formulas
    float nodeScale = 1.0f;
    float alpha = 1.0f;                 // node colour w
    int16_t shownInRace = 0;            // WorldNode::shownInRace
    bool farVisible = false;            // kNodeFarVisible
    bool walls = false;                 // a part has some
    bool solid = false;                 // kNodeCollides
    float fadeDistance = 0.0f;          // of the node's object
    DpcDrawRange range;
    std::vector<GxmWorldLodPart> parts; // Lod_Z order; submeshCount 0 = this part is not loaded
    mutable int16_t currentPart = -1;   // part drawn last (switch hysteresis)
    mutable KeptLook keptLook;
    const WorldSkinRig* skinRig = nullptr;
    mutable WorldClipClock clipClock;
};

// A node whose object is a RotShape_Z: drawn quad by quad (retail_decals.h).
struct GxmWorldRotShapeInstance
{
    uint32_t nodeIndex = 0;
    uint32_t setIndex = 0;
    Mat4 worldMatrix = {};
    Vec3f worldCenter = {0.0f, 0.0f, 0.0f};
    float worldRadius = 1.0f;
    Vec3f pivot = {0.0f, 0.0f, 0.0f}; // the draw rules of GxmWorldInstance
    float nodeScale = 1.0f;
    float alpha = 1.0f;
    bool farVisible = false;
};

struct GxmWorldRenderPack
{
    bool skipTestedCasters = false; // casterskip 1, set on streamed archives
    WorldLightingState lighting;
    int32_t activeCareerRace = 0; // N of the running career race CR<N>: shows its instances
    float worldTimeSec = 0.0f;    // clock of the skin clips
    const MovedObjects* moved = nullptr;
    const FallenNodes* fallen = nullptr;

    bool hasSkybox = false;
    uint32_t skyboxWarpLinkId = 0;
    float skyboxRadius = 50.0f;
    VertexBuffer* skyboxVb = nullptr;
    IndexBuffer* skyboxIb = nullptr;
    GxmWorldSkyboxFace skyboxFaces[6] = {};

    std::vector<VertexBuffer*> ownedVertexBuffers;
    mutable std::vector<IndexBuffer*> ownedIndexBuffers; // one more when batchRing grows

    alignas(16) uint8_t fallbackWorldMaterial[0xC4] = {};
    alignas(16) uint8_t fallbackSkyboxMaterial[0xC4] = {};

    std::vector<GxmWorldSubmeshRef> boundSubmeshes;
    std::vector<GxmWorldInstance> instances;
    std::vector<SearchSphere> searchSpheres; // one for each of `instances`
    std::vector<OccluderTriangle> walls; // the large solid triangles of the parts (occlusion.h)
    std::vector<uint32_t> greatInstances; // with walls and at least GreatWallKeptRadius()
    std::vector<RetailRotShapeSet> rotShapeSets;
    std::vector<GxmWorldRotShapeInstance> rotShapeInstances;

    std::vector<GxmWorldStaticBatch> batches;
    std::vector<uint16_t> batchIndices;     // of all copies
    Vec3f batchOrigin = {0.0f, 0.0f, 0.0f}; // batch vertices are relative to it (float precision)
    mutable IndexBuffer* batchFrameIb = nullptr; // the lists of the last kBatchFrameSlots uses (batchRing)
    mutable BatchRing batchRing;
    mutable uint32_t batchFrameSlot = 0;

    std::vector<DpcMeshPiece> pieces; // of great draws, in the object's own space
    mutable uint32_t pieceSlot = 0;
    mutable std::vector<EngineMesh> pieceMesh; // [kBatchFrameSlots][kPieceMeshes], empty without pieces

    std::vector<GxmWorldCasterMesh> casterMeshes;
    std::vector<GxmWorldCasterClass> casterClasses;
    std::vector<GxmWorldCasterRange> casterRanges;
    std::vector<uint16_t> casterIndices; // of all parts in the caster buffer, whose vertices are relative to batchOrigin
    EngineMesh casterMesh;               // the caster buffer; stream0 null: none
    uint32_t casterSlotIndices = 0;      // size of one of the kCasterFrameSlots regions of casterMesh.indices
    mutable uint32_t casterFrameSlot = 0;
    mutable std::vector<EngineMesh> casterFrameMesh; // [slot][class]
};

// Objects that a scene's nodes reference in another archive (the hub sub-archives instance the mist cards
// whose RotShape_Z and Material_Z live in USA1.DPC).
struct RotShapeSource
{
    const std::unordered_map<uint32_t, WorldRotShape>* shapes = nullptr;
    const EngineMaterial* (*material)(void* context, uint32_t materialLinkId) = nullptr;
    void* context = nullptr;
    const std::unordered_map<uint32_t, WorldSkinRig>* skinRigs = nullptr; // by Lod_Z link
};

// Fixes up `gpuScene->submeshes[i].material` in place when `sub.materialLinkId` is a `MaterialAnim_Z` linkId in `ws`.
uint32_t FixupUploadedSceneMaterialAnims(const WorldScene& ws, GxmUploadedScene* gpuScene);

// Builds skybox (`Warp_Z`) VB/IB and pre-binds all drawable `Node_Z`s (`Lod_Z -> Skin_Z/Mesh_Z/Surface_Z`, direct
// `Mesh_Z`/`Surface_Z`, and `RotShape_Z`, its own or one of `external`) against `gpuScene`.
bool BuildGxmWorldRenderPack(Renderer* r, const WorldScene& ws, const DpcScene& geomScene,
                             const GxmUploadedScene& gpuScene, GxmWorldRenderPack* out,
                             const RotShapeSource* external = nullptr);
bool BuildGxmWorldRenderPack(Renderer* r, const WorldScene& ws, const DpcScene& geomScene,
                             GxmUploadedScene* gpuScene, GxmWorldRenderPack* out);

// BuildGxmWorldRenderPack in pieces, for an archive that comes while the player drives: Go once a picture with the same arguments until
// it is true. `out` may be released at any time in between, together with this. The scenes must stay as they are until the end.
class UploadPieces; // upload_pieces.h
// What a walk through all vertices of each draw group tells, for WorldPackWork. Any thread may make it once the scene is complete.
struct DrawGroupMeasure
{
    Vec3f center = {0.0f, 0.0f, 0.0f}, half = {0.0f, 0.0f, 0.0f};
    float radius = -1.0f;  // below 0: not known
    bool castable = false; // a list of whole triangles with vertices of the usual size, all of them there
};
struct DrawGroupMeasures
{
    std::vector<uint32_t> first; // of each mesh
    std::vector<DrawGroupMeasure> groups;
};
void MeasureDrawGroups(const DpcScene& scene, DrawGroupMeasures* out);
class WorldPackWork
{
public:
    WorldPackWork();
    ~WorldPackWork();
    bool Go(Renderer* r, const WorldScene& ws, const DpcScene& geomScene, const GxmUploadedScene& gpuScene, GxmWorldRenderPack* out,
            const RotShapeSource* external, UploadPieces* pieces, const DrawGroupMeasures* measures = nullptr);

private:
    struct State;
    std::unique_ptr<State> state_;
};

// Configures sun/ambient (slot 14) + fog (slot 15), enqueues the skybox centered at `view.eye`, culls `Node_Z`
// instances by frustum, `maxDrawDist`, projected size and the retail fade distances, picks one Lod_Z part per
// instance (world_lod.h) and enqueues its submeshes into `r->EnqueueDrawItem`.
bool WallCullOn(); // tunable wallcull
// Enters the walls of its instances into view.walls, before anything is tested against them.
void EnterWorldWalls(const GxmWorldRenderPack& pack, const WorldCullView& view, float maxDrawDist);
bool LandHideOn(); // tunable landhide: the walls are loaded
float GreatWallRadius(); // tunable wallradius: things of at least so many metres are great walls
float GreatWallKeptRadius(); // tunable wallload: of these the triangles are kept while a place loads
bool LandHideUsed(bool needed); // and hide the ground: 1 always, 3 when `needed`, 2 never (so that a drive can switch between 2 and 1 or 3)
// The same of the great ones into `out`, before the workers begin.
void CollectGreatWalls(const GxmWorldRenderPack& pack, const WorldCullView& view, float maxDrawDist, GreatWalls* out);
uint32_t EnqueueWorldDraws(Renderer* r, const GxmWorldRenderPack& pack,
                           const WorldCullView& view, float maxDrawDist,
                           WorldDrawStats* statsOut = nullptr);

void ReleaseGxmWorldRenderPack(Renderer* r, GxmWorldRenderPack* pack);

#endif // __vita__

} // namespace fuelgx
