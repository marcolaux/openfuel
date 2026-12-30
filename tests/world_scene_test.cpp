// tests/world_scene_test.cpp
//
// Host unit test for fuelgx/world_scene.h:
//   1. Synthetic tests for ClassManager_Z CRC lookups, Node_Z row-major D3D hierarchy transform composition,
//      MaterialAnim_Z -> Material_Z link resolution, and synthetic BigFile .DPC world record decoding.
//   2. Live runtime tests opening retail archives read-only from $FUEL_GAME_DIR or $HOME/Projects/fuel-game
//      (WORLD/MENU.DPC, WORLD/GLOBAL.DPC, WORLD/USA1_HUB_SALTLAKE_37923066.DPC, WORLD/USA1_CR1_57AD4EF1.DPC,
//       WORLD/CHALGE1.DPC, and DATAS/VEH.DPC). Skips cleanly returning 0 when retail archives are absent.
//
// Strictly zero retail game bytes, strings, or asset data are embedded in this file.

#include "fuelgx/world_scene.h"
#include "fuelgx/tunable.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <string>
#include <unordered_set>
#include <vector>

namespace
{

using namespace fuelgx;

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond, ...)                                                           \
    do                                                                             \
    {                                                                              \
        ++g_checks;                                                                \
        if (!(cond))                                                               \
        {                                                                          \
            fprintf(stderr, "FAIL [%s:%d]: ", __FILE__, __LINE__);                 \
            fprintf(stderr, __VA_ARGS__);                                          \
            fprintf(stderr, "\n");                                                 \
            ++g_failures;                                                          \
        }                                                                          \
    } while (0)

bool FileExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool DirExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

void AppendLe16(std::vector<uint8_t>* buf, uint16_t v)
{
    buf->push_back(static_cast<uint8_t>(v & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void AppendLe32(std::vector<uint8_t>* buf, uint32_t v)
{
    buf->push_back(static_cast<uint8_t>(v & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void AppendLeF32(std::vector<uint8_t>* buf, float f)
{
    uint32_t bits = 0u;
    memcpy(&bits, &f, sizeof(float));
    AppendLe32(buf, bits);
}

void AppendVec3(std::vector<uint8_t>* buf, float x, float y, float z)
{
    AppendLeF32(buf, x);
    AppendLeF32(buf, y);
    AppendLeF32(buf, z);
}

void AppendVec4(std::vector<uint8_t>* buf, float x, float y, float z, float w)
{
    AppendLeF32(buf, x);
    AppendLeF32(buf, y);
    AppendLeF32(buf, z);
    AppendLeF32(buf, w);
}

void AppendMat4(std::vector<uint8_t>* buf, const Mat4& m)
{
    for (int i = 0; i < 16; ++i)
        AppendLeF32(buf, m.m[i]);
}

Mat4 MakeIdentityMat4()
{
    Mat4 m = {};
    m.m[0] = 1.0f;
    m.m[5] = 1.0f;
    m.m[10] = 1.0f;
    m.m[15] = 1.0f;
    return m;
}

bool IsFiniteMat(const Mat4& m)
{
    for (int i = 0; i < 16; ++i)
    {
        if (!isfinite(m.m[i]))
            return false;
    }
    return true;
}

void AppendResourceRecord(std::vector<uint8_t>* block, uint32_t classCrc, uint32_t linkId,
                          uint32_t nameCrc, const std::vector<uint8_t>& body)
{
    const uint32_t headerSize = 4u;
    const uint32_t unpSize = static_cast<uint32_t>(body.size());
    const uint32_t dataSize = headerSize + unpSize;
    AppendLe32(block, dataSize);
    AppendLe32(block, headerSize);
    AppendLe32(block, unpSize);
    AppendLe32(block, 0u); // uncompressed
    AppendLe32(block, classCrc);
    AppendLe32(block, linkId);
    AppendLe32(block, nameCrc);
    block->insert(block->end(), body.begin(), body.end());
}

void AppendObjectRecord(std::vector<uint8_t>* block, uint32_t classCrc, uint32_t linkId,
                        uint32_t nameCrc, uint32_t datasLinkId, uint32_t objFlags,
                        const std::vector<uint8_t>& body)
{
    std::vector<uint8_t> hdr(0x62u, 0u);
    memcpy(hdr.data() + 0x00u, &nameCrc, 4u);
    memcpy(hdr.data() + 0x04u, &datasLinkId, 4u);
    const float radius = 5.0f;
    memcpy(hdr.data() + 0x08u + 0x1Cu, &radius, 4u);
    memcpy(hdr.data() + 0x08u + 0x54u, &objFlags, 4u);

    const uint32_t headerSize = static_cast<uint32_t>(hdr.size());
    const uint32_t unpSize = static_cast<uint32_t>(body.size());
    const uint32_t dataSize = headerSize + unpSize;
    AppendLe32(block, dataSize);
    AppendLe32(block, headerSize);
    AppendLe32(block, unpSize);
    AppendLe32(block, 0u);
    AppendLe32(block, classCrc);
    AppendLe32(block, linkId);
    block->insert(block->end(), hdr.begin(), hdr.end());
    block->insert(block->end(), body.begin(), body.end());
}

// ---------------------------------------------------------------------------------------------------------
// 1. Synthetic Unit Tests
// ---------------------------------------------------------------------------------------------------------

void TestClassManagerRegistry()
{
    size_t tableCount = 0u;
    const ZounaClassInfo* table = GetZounaClassTable(&tableCount);
    CHECK(table != nullptr && tableCount >= 140u, "ClassManager_Z table too small (%zu)", tableCount);

    std::unordered_set<uint32_t> seenCrcs;
    for (size_t i = 0u; i < tableCount; ++i)
    {
        CHECK(table[i].className != nullptr && table[i].className[0] != '\0', "empty class name at %zu", i);
        const uint32_t runtimeCrc = DpcNameId(table[i].className);
        CHECK(table[i].classCrc == runtimeCrc,
              "CRC mismatch for %s: table=0x%08X runtime=0x%08X",
              table[i].className, table[i].classCrc, runtimeCrc);
        CHECK(seenCrcs.insert(table[i].classCrc).second,
              "duplicate class CRC 0x%08X (%s)", table[i].classCrc, table[i].className);
        const char* lookedUp = GetZounaClassName(table[i].classCrc);
        CHECK(lookedUp != nullptr && strcmp(lookedUp, table[i].className) == 0,
              "GetZounaClassName failed for %s", table[i].className);
    }

    static const char* const kRequiredClasses[] = {
        "World_Z", "Node_Z", "Warp_Z", "Mesh_Z", "MeshData_Z", "Surface_Z", "SurfaceDatas_Z",
        "Lod_Z", "LodData_Z", "Skin_Z", "Skel_Z", "Bitmap_Z", "Material_Z", "MaterialAnim_Z",
        "MaterialObj_Z", "Fonts_Z", "Light_Z", "LightData_Z", "HFog_Z", "HFogData_Z", "Omni_Z",
        "Camera_Z", "GameObj_Z", "UserDefine_Z", "RotShape_Z", "RotShapeData_Z", "Particles_Z",
        "ParticlesData_Z", "GenWorld_Z", "GwRoad_Z", "Binary_Z", "Spline_Z", "SplineGraph_Z",
        "SplineZone_Z", "CameraZone_Z", "Occluder_Z", "CollisionVol_Z", "WorldRef_Z", "Sound_Z",
        "Animation_Z", "Rtc_Z",
    };
    for (size_t i = 0u; i < sizeof(kRequiredClasses) / sizeof(kRequiredClasses[0]); ++i)
    {
        const char* name = GetZounaClassName(DpcNameId(kRequiredClasses[i]));
        CHECK(name != nullptr && strcmp(name, kRequiredClasses[i]) == 0,
              "required class missing: %s", kRequiredClasses[i]);
    }

    CHECK(GetZounaClassName(0u) == nullptr, "CRC 0 should return nullptr");
    CHECK(GetZounaClassName(0x11223344u) == nullptr, "unknown CRC should return nullptr");
}

void TestNodeHierarchyTransforms()
{
    WorldScene ws;

    // Root at (100, 10, 50), scale 2.0, identity rotation.
    WorldNode root;
    root.linkId = 10u;
    root.headSonLinkId = 20u;
    root.localTranslation = {100.0f, 10.0f, 50.0f};
    root.localRotation = {0.0f, 0.0f, 0.0f, 1.0f};
    root.localScale = 2.0f;

    // Child at local (5, 0, 0), rotated +90 deg around Y: q = (0, sin(pi/4), 0, cos(pi/4)).
    // Under Zouna Mat4x4::SetTRS (row-vector convention):
    //   row 0 = (0, 0, -1), row 1 = (0, 1, 0), row 2 = (1, 0, 0), row 3 = (5, 0, 0).
    // Composed with root (scale 2 + translate (100, 10, 50)):
    //   child world pos = (5*2 + 100, 0 + 10, 0 + 50) = (110, 10, 50).
    const float s45 = 0.70710678f;
    WorldNode child;
    child.linkId = 20u;
    child.parentLinkId = 10u;
    child.headSonLinkId = 30u;
    child.localTranslation = {5.0f, 0.0f, 0.0f};
    child.localRotation = {0.0f, s45, 0.0f, s45};
    child.localScale = 1.0f;

    // Grandchild at local (3, 2, 0):
    //   in child space: (3,2,0) * rotY90 + (5,0,0) = (5, 2, -3).
    //   in world space: (5*2 + 100, 2*2 + 10, -3*2 + 50) = (110, 14, 44).
    WorldNode grandChild;
    grandChild.linkId = 30u;
    grandChild.parentLinkId = 20u;
    grandChild.localTranslation = {3.0f, 2.0f, 0.0f};
    grandChild.localRotation = {0.0f, 0.0f, 0.0f, 1.0f};
    grandChild.localScale = 0.5f;

    ws.nodes.push_back(grandChild); // Intentionally out-of-order to test topological sort!
    ws.nodes.push_back(root);
    ws.nodes.push_back(child);

    CHECK(EvaluateWorldHierarchy(&ws), "EvaluateWorldHierarchy failed on synthetic tree");

    const WorldNode* rNode = ws.FindNode(10u);
    const WorldNode* cNode = ws.FindNode(20u);
    const WorldNode* gNode = ws.FindNode(30u);
    CHECK(rNode && cNode && gNode, "FindNode failed");
    if (rNode && cNode && gNode)
    {
        CHECK(rNode->parentIndex == -1 && rNode->childIndices.size() == 1u, "root links wrong");
        CHECK(cNode->parentIndex == 1 && cNode->childIndices.size() == 1u, "child links wrong");
        CHECK(gNode->parentIndex == 2 && gNode->childIndices.empty(), "grandchild links wrong");

        CHECK(fabsf(cNode->worldMatrix.m[12] - 110.0f) < 1e-3f &&
              fabsf(cNode->worldMatrix.m[13] - 10.0f) < 1e-3f &&
              fabsf(cNode->worldMatrix.m[14] - 50.0f) < 1e-3f,
              "child world pos mismatch (%.3f, %.3f, %.3f)",
              cNode->worldMatrix.m[12], cNode->worldMatrix.m[13], cNode->worldMatrix.m[14]);

        CHECK(fabsf(gNode->worldMatrix.m[12] - 110.0f) < 1e-3f &&
              fabsf(gNode->worldMatrix.m[13] - 14.0f) < 1e-3f &&
              fabsf(gNode->worldMatrix.m[14] - 44.0f) < 1e-3f,
              "grandchild world pos mismatch (%.3f, %.3f, %.3f)",
              gNode->worldMatrix.m[12], gNode->worldMatrix.m[13], gNode->worldMatrix.m[14]);
        CHECK(fabsf(gNode->worldScale - 1.0f) < 1e-3f, "grandchild world scale expected 2*1*0.5 = 1.0, got %.3f",
              gNode->worldScale);
    }
}

// Hidden nodes of the retail mission code: CONDITION_OBJECT and popping checkpoints.
void TestNodeConditions()
{
    std::vector<WorldUserDefine> defines(6u);
    const char* const texts[6] = {
        "CONDITION_OBJECT\n\rDEFAULTHIDE\n\rUNHIDE_M_RUNNING CR12-Area-CP\n\rIA_BLOCK_ROAD",
        "CONDITION_OBJECT SONS\n\rDEFAULTHIDE",
        "CONDITION_OBJECT\n\rRESET_M_START CR12-Area-CP",
        "MISSION_COURSE\n\rEditRaceName CR14-Area-CP\n\rEditRacePoppingCheckpoint",
        "editRaceCheck",
        "MISSION_COURSE\n\rEditRaceName CR13-Area-CP",
    };
    for (uint32_t i = 0u; i < 6u; ++i)
    {
        defines[i].linkId = 0x100u + i;
        defines[i].text = texts[i];
    }
    struct Case { uint32_t link, parent, define; int16_t expected; int16_t gate = -1; uint32_t son = 0u, next = 0u; };
    const Case cases[] = {
        {1u, 0u, 0x100u, 12},                // shown in race 12
        {2u, 1u, 0u, kNodeAlwaysShown},      // without SONS the son stays
        {3u, 0xFFFFu, 0x101u, kNodeNeverShown},
        {4u, 3u, 0u, kNodeNeverShown},       // SONS: all descendants
        {5u, 4u, 0u, kNodeNeverShown},
        {6u, 0u, 0x102u, kNodeAlwaysShown},  // no DEFAULTHIDE
        {7u, 0u, 0x103u, kNodeAlwaysShown, -1, 8u}, // course with popping checkpoints
        {8u, 7u, 0x104u, 14, 0, 9u, 10u},
        {9u, 8u, 0u, 14, 0},
        {10u, 7u, 0u, kNodeAlwaysShown, -1, 0u, 13u}, // start gantry
        {13u, 7u, 0x104u, 14, 1},
        {11u, 0u, 0x105u, kNodeAlwaysShown}, // course with permanent checkpoints
        {12u, 11u, 0x104u, kNodeAlwaysShown},
    };
    std::vector<WorldNode> nodes;
    for (const Case& c : cases)
    {
        WorldNode n;
        n.linkId = c.link;
        n.parentLinkId = c.parent;
        n.userDefineLinkId = c.define;
        n.headSonLinkId = c.son;
        n.nextLinkId = c.next;
        nodes.push_back(n);
    }
    ResolveNodeConditions(&nodes, defines);
    CHECK(nodes[0].blocksRoad && !nodes[1].blocksRoad && !nodes[2].blocksRoad, "IA_BLOCK_ROAD");
    for (size_t i = 0u; i < nodes.size(); ++i)
        CHECK(nodes[i].shownInRace == cases[i].expected, "node %u shownInRace %d, expected %d", cases[i].link,
              nodes[i].shownInRace, cases[i].expected);
    for (size_t i = 0u; i < nodes.size(); ++i)
        CHECK(nodes[i].shownAtGate == cases[i].gate, "node %u shownAtGate %d", cases[i].link, nodes[i].shownAtGate);
    CHECK(NodeIsShown(nodes[7], 14, 0) && !NodeIsShown(nodes[7], 14, 1) && !NodeIsShown(nodes[7], 14, -1) &&
              !NodeIsShown(nodes[7], 12, 0) && NodeIsShown(nodes[0], 12, -1),
          "a popping checkpoint is there while it is the next one");
    CHECK(!NodeIsShown(12, -1) && !NodeIsShown(12, 0) && !NodeIsShown(12, 13) && NodeIsShown(12, 12), "race node");
    CHECK(!NodeIsShown(kNodeNeverShown, -1) && NodeIsShown(kNodeAlwaysShown, 5), "constant visibility");
}

void TestSyntheticWorldContainerAndQueries()
{
    std::vector<uint8_t> block;
    uint32_t objCount = 0u;

    // 1. MaterialAnim_Z (linkId 500 -> matLinkId 600)
    {
        std::vector<uint8_t> b;
        AppendLe32(&b, 1u);   // 1 texture keyframe
        AppendLe32(&b, 700u); // texLinkId
        AppendLeF32(&b, 0.0f);
        for (int t = 0; t < 8; ++t)
        {
            AppendLe16(&b, 0u);
            AppendLe32(&b, 0u);
        }
        AppendLe32(&b, 0u);
        AppendLe32(&b, 0u);
        AppendLe32(&b, 600u); // matLinkId
        AppendLeF32(&b, 2.5f);
        b.push_back(1u);
        AppendResourceRecord(&block, kClassCrcMaterialAnimZ, 500u, 0xAAAA0001u, b);
        ++objCount;
    }

    // 2. Warp_Z skybox (linkId 50, face 0..5 referencing anim 500 and direct material 601)
    {
        std::vector<uint8_t> b;
        AppendLe32(&b, 0u); // flags (all 6 faces enabled)
        for (int c = 0; c < 8; ++c)
            AppendVec3(&b, (c & 1) ? 50.0f : -50.0f, (c & 2) ? 50.0f : -50.0f, (c & 4) ? 50.0f : -50.0f);
        AppendLeF32(&b, 1.0f);
        AppendLeF32(&b, 1.0f);
        AppendLeF32(&b, 50.0f);
        for (int f = 0; f < 6; ++f)
            AppendLe32(&b, (f < 5) ? 500u : 601u);
        AppendLe32(&b, 0u);
        AppendLe32(&b, 0u);
        AppendResourceRecord(&block, kClassCrcWarpZ, 50u, 0xAAAA0002u, b);
        ++objCount;
    }

    // 3. LightData_Z (linkId 70)
    {
        std::vector<uint8_t> b;
        AppendLe32(&b, 0u);
        AppendVec3(&b, 0.0f, -0.8f, 0.6f); // downward propagation -> ResolveActiveSunAndFog flips Y >= 0
        AppendVec3(&b, 1.0f, 0.9f, 0.8f);
        AppendVec3(&b, 0.0f, 100.0f, 0.0f);
        AppendLe32(&b, 1u);
        AppendVec3(&b, 0.25f, 0.30f, 0.35f);
        AppendResourceRecord(&block, kClassCrcLightDataZ, 70u, 0xAAAA0003u, b);
        ++objCount;
    }

    // 4. HFogData_Z (linkId 80), Light_Z (linkId 81), HFog_Z (linkId 82)
    {
        std::vector<uint8_t> b;
        AppendLe32(&b, 0u);
        Mat4 fm = MakeIdentityMat4();
        fm.m[0] = 1200.0f;
        fm.m[5] = 200.0f;
        fm.m[10] = 1200.0f;
        AppendMat4(&b, fm);
        AppendVec3(&b, 0.5f, 0.6f, 0.7f);
        b.push_back(1u); // active = true
        AppendResourceRecord(&block, kClassCrcHFogDataZ, 80u, 0xAAAA0004u, b);
        ++objCount;
    }
    {
        std::vector<uint8_t> b;
        AppendVec4(&b, 0.0f, 0.0f, 0.0f, 1.0f);
        AppendVec3(&b, 0.0f, -0.8f, 0.6f);
        AppendVec3(&b, 1.0f, 0.9f, 0.8f);
        AppendLeF32(&b, 1.0f);
        AppendVec3(&b, 0.25f, 0.30f, 0.35f);
        AppendVec3(&b, 0.0f, 100.0f, 0.0f);
        AppendObjectRecord(&block, kClassCrcLightZ, 81u, 0xAAAA0014u, 70u, 0u, b);
        ++objCount;
    }
    {
        std::vector<uint8_t> b;
        Mat4 fm = MakeIdentityMat4();
        fm.m[0] = 1500.0f;
        fm.m[5] = 250.0f;
        fm.m[10] = 1500.0f;
        AppendMat4(&b, fm);
        AppendVec4(&b, 0.0f, 0.0f, 0.0f, 1.0f);
        AppendVec3(&b, 0.55f, 0.65f, 0.75f);
        AppendVec3(&b, 0.0f, 0.0f, 0.0f);
        AppendVec3(&b, 1500.0f, 250.0f, 1500.0f);
        b.push_back(1u);
        AppendObjectRecord(&block, kClassCrcHFogZ, 82u, 0xAAAA0024u, 80u, 0u, b);
        ++objCount;
    }

    // 5. UserDefine_Z (linkId 90: "[PLAYER_SPAWN=1;YAW=0]")
    {
        const char* txt = "[PLAYER_SPAWN=1;YAW=0]";
        std::vector<uint8_t> b;
        const uint32_t len = static_cast<uint32_t>(strlen(txt));
        AppendLe32(&b, len);
        b.insert(b.end(), reinterpret_cast<const uint8_t*>(txt), reinterpret_cast<const uint8_t*>(txt) + len);
        AppendResourceRecord(&block, kClassCrcUserDefineZ, 90u, 0xAAAA0005u, b);
        ++objCount;
    }

    // 6. Camera_Z (linkId 95, targetNodeLinkId = 102)
    {
        std::vector<uint8_t> b;
        AppendLeF32(&b, 1.15f); // fovRadians
        AppendLeF32(&b, 0.0f);  // roll
        AppendLe32(&b, 102u);   // targetNodeLinkId
        AppendObjectRecord(&block, kClassCrcCameraZ, 95u, 0xAAAA0006u, 0u, 0u, b);
        ++objCount;
    }

    // 7. Omni_Z (linkId 96), RotShape_Z (linkId 97), GameObj_Z (linkId 98), LodData_Z (linkId 99)
    {
        std::vector<uint8_t> b;
        Mat4 lm = MakeIdentityMat4();
        lm.m[12] = 1.0f; lm.m[13] = 2.0f; lm.m[14] = 3.0f;
        AppendMat4(&b, lm);
        AppendMat4(&b, MakeIdentityMat4());
        AppendVec3(&b, 1.0f, 0.5f, 0.25f);
        AppendLeF32(&b, 2.0f);
        AppendVec3(&b, 2.0f, 1.0f, 0.5f);
        AppendVec3(&b, 1.0f, 0.1f, 0.01f);
        AppendLeF32(&b, 0.0f);
        AppendLeF32(&b, 0.0f);
        AppendLeF32(&b, 0.0f);
        AppendLeF32(&b, 0.0f);
        AppendLeF32(&b, 0.0f);
        AppendLeF32(&b, 25.0f); // radius
        AppendLe32(&b, 0u);
        AppendLe32(&b, 0u);
        AppendObjectRecord(&block, kClassCrcOmniZ, 96u, 0xAAAA0007u, 0u, 0u, b);
        ++objCount;
    }
    {
        std::vector<uint8_t> b;
        AppendLe32(&b, 1u); // 1 billboard
        AppendVec3(&b, 0.0f, 3.0f, 0.0f);
        AppendLe32(&b, 0u); // 0 quats
        AppendLe32(&b, 1u); // 1 mat index
        AppendLe32(&b, 0u);
        AppendLe32(&b, 2u); // 2 sizeParams
        AppendVec3(&b, -1.5f, 2.0f, 0.0f);
        AppendVec3(&b, 1.5f, -2.0f, 0.0f);
        AppendLe32(&b, 4u); // 4 UVs
        AppendLeF32(&b, 0.0f); AppendLeF32(&b, 0.0f);
        AppendLeF32(&b, 1.0f); AppendLeF32(&b, 0.0f);
        AppendLeF32(&b, 0.0f); AppendLeF32(&b, 1.0f);
        AppendLeF32(&b, 1.0f); AppendLeF32(&b, 1.0f);
        AppendLe32(&b, 1u); // 1 material link (referencing anim 500!)
        AppendLe32(&b, 500u);
        AppendLeF32(&b, 100.0f);
        AppendLe16(&b, 1u);
        AppendObjectRecord(&block, kClassCrcRotShapeZ, 97u, 0xAAAA0008u, 0u, 0u, b);
        ++objCount;
    }
    {
        std::vector<uint8_t> b;
        AppendLe32(&b, 1u); // 1 entry
        const char* ename = "TEST_SET";
        AppendLe32(&b, 8u);
        b.insert(b.end(), reinterpret_cast<const uint8_t*>(ename), reinterpret_cast<const uint8_t*>(ename) + 8);
        AppendLe32(&b, 0x1234u);
        AppendLe32(&b, 2u);
        AppendLe32(&b, 96u);
        AppendLe32(&b, 97u);
        AppendResourceRecord(&block, kClassCrcGameObjZ, 98u, 0xAAAA0009u, b);
        ++objCount;
    }
    {
        std::vector<uint8_t> b;
        AppendLe32(&b, 3u); // flags
        AppendLe32(&b, 1u); // 1 part
        AppendLe32(&b, 777u);
        AppendLe32(&b, 0u);
        b.push_back(0u); // hasInlineLight = 0
        AppendResourceRecord(&block, kClassCrcLodDataZ, 99u, 0xAAAA000Au, b);
        ++objCount;
    }

    // 8. Three Node_Z records: root (100), camera node (101), spawn/target node (102)
    auto makeNodeBytes = [](uint32_t parent, uint32_t headSon, uint32_t prev, uint32_t next,
                            uint32_t obj, uint32_t userDef, uint32_t light,
                            float tx, float ty, float tz) {
        std::vector<uint8_t> b;
        AppendLe32(&b, parent);
        AppendLe32(&b, headSon);
        AppendLe32(&b, prev);
        AppendLe32(&b, next);
        AppendLe32(&b, obj);
        AppendLe32(&b, 0u);
        AppendLe32(&b, userDef);
        AppendLe32(&b, light);
        AppendLe32(&b, 0u);
        AppendLe32(&b, 0u);

        uint8_t blk[0x82] = {};
        const float one = 1.0f;
        const float negOne = -1.0f;
        memcpy(blk + 0x0Cu, &one, 4u);
        memcpy(blk + 0x10u, &tx, 4u);
        memcpy(blk + 0x14u, &ty, 4u);
        memcpy(blk + 0x18u, &tz, 4u);
        const uint32_t dirtyFlag = 0x10u; // compute from local TRS
        memcpy(blk + 0x1Cu, &dirtyFlag, 4u);
        memcpy(blk + 0x2Cu, &one, 4u);
        memcpy(blk + 0x30u, &one, 4u);
        memcpy(blk + 0x34u, &one, 4u);
        memcpy(blk + 0x5Cu, &negOne, 4u);
        b.insert(b.end(), blk, blk + sizeof(blk));

        Mat4 wm = MakeIdentityMat4();
        wm.m[12] = tx; wm.m[13] = ty; wm.m[14] = tz;
        AppendMat4(&b, wm);
        return b;
    };

    AppendResourceRecord(&block, kClassCrcNodeZ, 100u, 0xBBBB0001u,
                         makeNodeBytes(0u, 101u, 0u, 0u, 0u, 0u, 70u, 10.0f, 0.0f, 20.0f));
    ++objCount;
    AppendResourceRecord(&block, kClassCrcNodeZ, 101u, 0xBBBB0002u,
                         makeNodeBytes(100u, 0u, 0u, 102u, 95u, 0u, 0u, 0.0f, 5.0f, -15.0f));
    ++objCount;
    AppendResourceRecord(&block, kClassCrcNodeZ, 102u, 0xBBBB0003u,
                         makeNodeBytes(100u, 0u, 101u, 0u, 97u, 90u, 0u, 4.0f, 1.0f, 6.0f));
    ++objCount;

    // 9. World_Z record (linkId 1)
    {
        std::vector<uint8_t> b;
        AppendLe32(&b, 100u); // rootNodeLinkId
        AppendLe32(&b, 50u);  // warpLinkId
        AppendLe32(&b, 98u);  // gameObjLinkId
        AppendLe32(&b, 0u);
        AppendLe32(&b, 0u);
        AppendLe32(&b, 0xCAFEBABEu);
        AppendLe32(&b, 1u);   // resourceLinkIds
        AppendLe32(&b, 500u);
        AppendLe32(&b, 0u);   // scriptLen
        // 2 empty SeadHandle_Z blocks (0x40 header + 0 grid + 0 entries each)
        for (int s = 0; s < 2; ++s)
        {
            b.insert(b.end(), 0x40u, 0u);
            AppendLe32(&b, 0u);
            AppendLe32(&b, 0u);
        }
        for (int a = 0; a < 6; ++a)
            AppendLe32(&b, 0u);
        AppendLe32(&b, 0u); // reserved word
        AppendLe32(&b, 1u); // materialAnimLinkIds
        AppendLe32(&b, 500u);
        AppendResourceRecord(&block, kClassCrcWorldZ, 1u, 0xCCCC0001u, b);
        ++objCount;
    }

    // Wrap into a 0x800-aligned BigFile .DPC container.
    std::vector<uint8_t> dpc(0x800u, 0u);
    const char* syntheticVer = "SYNTH_V1.09";
    memcpy(dpc.data(), syntheticVer, strlen(syntheticVer));
    const uint32_t blockCount = 1u;
    const uint32_t blockBytes = static_cast<uint32_t>(block.size());
    memcpy(dpc.data() + 0x104u, &blockCount, 4u);
    memcpy(dpc.data() + 0x120u, &objCount, 4u);
    memcpy(dpc.data() + 0x124u, &blockBytes, 4u);
    const size_t paddedBlock = (block.size() + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    dpc.resize(0x800u + paddedBlock, 0u);
    memcpy(dpc.data() + 0x800u, block.data(), block.size());

    WorldScene ws;
    CHECK(LoadWorldSceneFromMemory(dpc.data(), dpc.size(), &ws), "synthetic LoadWorldSceneFromMemory failed");
    CHECK(ws.unknownClassObjects == 0u && ws.framingErrors == 0u && ws.payloadParseErrors == 0u,
          "synthetic container errors (%u/%u/%u)", ws.unknownClassObjects, ws.framingErrors, ws.payloadParseErrors);
    CHECK(ws.worlds.size() == 1u && ws.nodes.size() == 3u && ws.warps.size() == 1u, "synthetic core counts wrong");

    // MaterialAnim_Z -> Material_Z resolution
    CHECK(ws.ResolveMaterialLinkId(500u) == 600u, "MaterialAnim 500 should resolve to 600");
    CHECK(ResolveMaterialLinkId(ws, 601u) == 601u, "Direct material 601 should stay 601");
    CHECK(ws.warps[0].faces[0].materialLinkId == 600u && ws.warps[0].faces[5].materialLinkId == 601u,
          "Warp_Z face MaterialAnim resolution failed");
    CHECK(ws.rotShapes.size() == 1u && ws.rotShapes[0].resolvedMaterialLinkIds[0] == 600u,
          "RotShape_Z MaterialAnim resolution failed");

    // UserDefine_Z decoding
    const WorldUserDefine* ud = ws.FindUserDefine(90u);
    CHECK(ud != nullptr && ud->text == "PLAYER_SPAWN=1\nYAW=0",
          "UserDefine_Z sanitization mismatch: '%s'", ud ? ud->text.c_str() : "(null)");

    // Camera_Z & vehicle spawn queries (root at (10,0,20) + cam at (0,5,-15) = (10,5,5); target at (14,1,26))
    Vec3f eye = {}, target = {}, vehPos = {};
    float fov = 0.0f, yaw = 0.0f;
    CHECK(FindCameraSpawn(ws, &eye, &target, &fov), "FindCameraSpawn failed");
    CHECK(fabsf(eye.x - 10.0f) < 1e-3f && fabsf(eye.y - 5.0f) < 1e-3f && fabsf(eye.z - 5.0f) < 1e-3f,
          "camera eye mismatch");
    CHECK(fabsf(target.x - 14.0f) < 1e-3f && fabsf(target.y - 1.0f) < 1e-3f && fabsf(target.z - 26.0f) < 1e-3f,
          "camera target mismatch");
    CHECK(fabsf(fov - 1.15f) < 1e-3f, "camera fov mismatch");

    CHECK(FindVehicleSpawnFromNodes(ws, &vehPos, &yaw), "FindVehicleSpawnFromNodes failed");
    CHECK(fabsf(vehPos.x - 14.0f) < 1e-3f && fabsf(vehPos.y - 1.0f) < 1e-3f && fabsf(vehPos.z - 26.0f) < 1e-3f,
          "vehicle spawn pos mismatch");

    // Sun & fog resolution
    WorldLightingState light;
    ResolveActiveSunAndFog(ws, &light);
    CHECK(light.sunDir.y > 0.7f, "sunDir should point into upper hemisphere (y=%.3f)", light.sunDir.y);
    CHECK(light.fogEnabled && light.fogEnd > light.fogStart, "HFogData_Z should enable fog");
}

// ---------------------------------------------------------------------------------------------------------
// 2. Live Retail .DPC World & Vehicle Scene-Graph Verification
// ---------------------------------------------------------------------------------------------------------

// The retail strip of one billboard: corner selectors and uvs of the captured mist draw.
void TestRotShapeQuadVertices()
{
    WorldRotShape rs;
    rs.localPositions = {{1.0f, 2.0f, 3.0f}};
    rs.sizeParams = {{-4.0f, 5.0f, 0.0f}, {4.0f, 0.0f, 0.0f}};
    rs.uvs = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    float v[4][10];
    CHECK(BuildRotShapeQuadVertices(rs, 0u, v), "quad 0 must build");
    CHECK(!BuildRotShapeQuadVertices(rs, 1u, v), "quad 1 does not exist");
    const float expect[4][4] = {{1.0f, 1.0f, 1.0f, 0.0f},  // corner x, y, u, v
                                {0.0f, 1.0f, 0.0f, 0.0f},
                                {1.0f, 0.0f, 1.0f, 1.0f},
                                {0.0f, 0.0f, 0.0f, 1.0f}};
    for (int i = 0; i < 4; ++i)
        CHECK(v[i][0] == expect[i][0] && v[i][1] == expect[i][1] && v[i][8] == expect[i][2] && v[i][9] == expect[i][3],
              "vertex %d: pos %.0f %.0f uv %.0f %.0f", i, v[i][0], v[i][1], v[i][8], v[i][9]);
}

void ValidateWorldArchiveInvariants(const char* label, const WorldScene& ws, float maxSerializedDiffTol)
{
    CHECK(ws.framingErrors == 0u, "%s: framingErrors=%u", label, ws.framingErrors);
    CHECK(ws.decompressionErrors == 0u, "%s: decompressionErrors=%u", label, ws.decompressionErrors);
    CHECK(ws.payloadParseErrors == 0u, "%s: payloadParseErrors=%u", label, ws.payloadParseErrors);
    CHECK(ws.unknownClassObjects == 0u, "%s: unknownClassObjects=%u", label, ws.unknownClassObjects);

    float maxDiff = 0.0f;
    for (size_t i = 0u; i < ws.nodes.size(); ++i)
    {
        const WorldNode& n = ws.nodes[i];
        CHECK(IsFiniteMat(n.worldMatrix), "%s: node[%zu] (link=%u) has non-finite worldMatrix", label, i, n.linkId);
        if (n.hasSerializedWorldMatrix && (n.flags & 0x10u) == 0u)
        {
            for (int k = 0; k < 16; ++k)
            {
                const float d = fabsf(n.worldMatrix.m[k] - n.serializedWorldMatrix.m[k]);
                if (d > maxDiff)
                    maxDiff = d;
            }
        }
    }
    CHECK(maxDiff <= maxSerializedDiffTol,
          "%s: evaluated vs serialized Node_Z worldMatrix maxDiff=%.6f > tol=%.6f",
          label, maxDiff, maxSerializedDiffTol);

    for (size_t wi = 0u; wi < ws.warps.size(); ++wi)
    {
        const WorldWarp& w = ws.warps[wi];
        CHECK(isfinite(w.radius) && w.radius > 0.0f, "%s: warp[%zu] invalid radius", label, wi);
        for (int f = 0; f < 6; ++f)
        {
            CHECK(w.faces[f].materialLinkId != 0u, "%s: warp[%zu] face[%d] missing materialLinkId", label, wi, f);
        }
    }

    WorldLightingState light;
    ResolveActiveSunAndFog(ws, &light);
    const float sunLen = sqrtf(light.sunDir.x * light.sunDir.x +
                               light.sunDir.y * light.sunDir.y +
                               light.sunDir.z * light.sunDir.z);
    CHECK(isfinite(sunLen) && fabsf(sunLen - 1.0f) < 1e-2f, "%s: non-unit sunDir", label);

    if (!ws.nodes.empty())
    {
        Vec3f eye = {}, target = {}, vehPos = {};
        float fov = 0.0f, yaw = 0.0f;
        CHECK(FindCameraSpawn(ws, &eye, &target, &fov) && isfinite(eye.x) && isfinite(target.x) && fov > 0.1f,
              "%s: FindCameraSpawn failed", label);
        CHECK(FindVehicleSpawnFromNodes(ws, &vehPos, &yaw) && isfinite(vehPos.x) && isfinite(yaw),
              "%s: FindVehicleSpawnFromNodes failed", label);
    }
}

} // namespace

int main()
{
    TestClassManagerRegistry();
    TestNodeHierarchyTransforms();
    TestNodeConditions();
    TestSyntheticWorldContainerAndQueries();
    TestRotShapeQuadVertices();
    if (g_failures != 0)
    {
        fprintf(stderr, "world_scene_test: %d synthetic failure(s)\n", g_failures);
        return 1;
    }

    std::string gameDir;
    if (const char* envDir = getenv("FUEL_GAME_DIR"))
    {
        if (envDir[0] != '\0')
            gameDir = envDir;
    }
    if (gameDir.empty())
    {
        if (const char* home = getenv("HOME"))
            gameDir = std::string(home) + "/Projects/fuel-game";
    }

    const std::string worldDir = gameDir + "/WORLD";
    const std::string datasDir = gameDir + "/DATAS";
    if (gameDir.empty() || !DirExists(worldDir))
    {
        printf("world_scene_test: synthetic checks ok (%d checks); retail tests SKIPPED (no %s)\n",
               g_checks, worldDir.c_str());
        return 0;
    }

    // 1. WORLD/MENU.DPC
    {
        const std::string path = worldDir + "/MENU.DPC";
        if (FileExists(path))
        {
            WorldScene ws;
            CHECK(LoadWorldSceneFromFile(path.c_str(), &ws), "LoadWorldSceneFromFile(WORLD/MENU.DPC) failed");
            ValidateWorldArchiveInvariants("WORLD/MENU.DPC", ws, 1e-3f);
            CHECK(ws.worlds.size() == 1u, "MENU.DPC expected 1 World_Z, got %zu", ws.worlds.size());
            CHECK(ws.nodes.size() == 2u, "MENU.DPC expected 2 Node_Z, got %zu", ws.nodes.size());
            CHECK(ws.warps.size() == 1u, "MENU.DPC expected 1 Warp_Z, got %zu", ws.warps.size());
            CHECK(ws.lightDatas.size() == 1u, "MENU.DPC expected 1 LightData_Z, got %zu", ws.lightDatas.size());
            CHECK(ws.gameObjs.size() == 1u, "MENU.DPC expected 1 GameObj_Z, got %zu", ws.gameObjs.size());
            CHECK(ws.materialAnims.size() == 39u, "MENU.DPC expected 39 MaterialAnim_Z, got %zu", ws.materialAnims.size());

            // Verify Warp_Z skybox & Surface_Z MaterialAnim_Z linkIds resolve against DpcScene materials!
            DpcScene geom;
            CHECK(LoadDpcSceneFromFile(path.c_str(), &geom), "LoadDpcSceneFromFile(WORLD/MENU.DPC) failed");
            if (!ws.warps.empty())
            {
                for (int f = 0; f < 6; ++f)
                {
                    const uint32_t matId = ws.ResolveMaterialLinkId(ws.warps[0].faceMaterialLinkIds[f]);
                    CHECK(geom.FindMaterial(matId) != nullptr,
                          "MENU.DPC Warp_Z face[%d] anim=%u -> mat=%u missing in DpcScene",
                          f, ws.warps[0].faceMaterialLinkIds[f], matId);
                }
            }
            if (!geom.surfaces.empty())
            {
                uint32_t resolvedGroups = 0u;
                for (size_t gi = 0u; gi < geom.surfaces[0].triGroups.size(); ++gi)
                {
                    const uint32_t rawId = geom.surfaces[0].triGroups[gi].materialLinkId;
                    if (geom.FindMaterial(ws.ResolveMaterialLinkId(rawId)) != nullptr)
                        ++resolvedGroups;
                }
                CHECK(resolvedGroups == geom.surfaces[0].triGroups.size(),
                      "MENU.DPC surface triGroups resolved %u/%zu materials",
                      resolvedGroups, geom.surfaces[0].triGroups.size());
            }

            // Cross-check LoadWorldSceneFromMemory vs LoadWorldSceneFromFile.
            FILE* f = fopen(path.c_str(), "rb");
            CHECK(f != nullptr, "fopen MENU.DPC");
            if (f)
            {
                fseek(f, 0, SEEK_END);
                const size_t sz = static_cast<size_t>(ftell(f));
                fseek(f, 0, SEEK_SET);
                std::vector<uint8_t> buf(sz);
                CHECK(fread(buf.data(), 1u, sz, f) == sz, "fread MENU.DPC");
                fclose(f);
                WorldScene wsm;
                CHECK(LoadWorldSceneFromMemory(buf.data(), buf.size(), &wsm), "LoadWorldSceneFromMemory(MENU.DPC)");
                CHECK(wsm.nodes.size() == ws.nodes.size() && wsm.materialAnims.size() == ws.materialAnims.size(),
                      "MENU.DPC memory vs file mismatch");
            }
            printf("world_scene_test: WORLD/MENU.DPC ok (worlds=%zu nodes=%zu warps=%zu matAnims=%zu)\n",
                   ws.worlds.size(), ws.nodes.size(), ws.warps.size(), ws.materialAnims.size());
        }
    }

    // 2. WORLD/GLOBAL.DPC
    {
        const std::string path = worldDir + "/GLOBAL.DPC";
        if (FileExists(path))
        {
            WorldScene ws;
            CHECK(LoadWorldSceneFromFile(path.c_str(), &ws), "LoadWorldSceneFromFile(WORLD/GLOBAL.DPC) failed");
            ValidateWorldArchiveInvariants("WORLD/GLOBAL.DPC", ws, 1e-3f);
            CHECK(ws.worlds.size() == 1u && ws.nodes.size() == 1u && ws.warps.size() == 1u &&
                  ws.lightDatas.size() == 1u && ws.materialAnims.size() == 1u,
                  "GLOBAL.DPC unexpected counts");
            printf("world_scene_test: WORLD/GLOBAL.DPC ok (worlds=%zu nodes=%zu warps=%zu)\n",
                   ws.worlds.size(), ws.nodes.size(), ws.warps.size());
        }
    }

    // 3. WORLD/USA1_HUB_SALTLAKE_37923066.DPC
    {
        const std::string path = worldDir + "/USA1_HUB_SALTLAKE_37923066.DPC";
        if (FileExists(path))
        {
            WorldScene ws;
            CHECK(LoadWorldSceneFromFile(path.c_str(), &ws),
                  "LoadWorldSceneFromFile(USA1_HUB_SALTLAKE_37923066.DPC) failed");
            ValidateWorldArchiveInvariants("USA1_HUB_SALTLAKE_37923066.DPC", ws, 0.05f);
            CHECK(ws.nodes.size() == 602u, "USA1_HUB_SALTLAKE expected 602 Node_Z, got %zu", ws.nodes.size());
            CHECK(ws.rotShapes.size() == 2u && ws.rotShapeDatas.size() == 2u,
                  "USA1_HUB_SALTLAKE expected 2 RotShape_Z/RotShapeData_Z, got %zu/%zu",
                  ws.rotShapes.size(), ws.rotShapeDatas.size());
            CHECK(ws.userDefines.size() == 25u, "USA1_HUB_SALTLAKE expected 25 UserDefine_Z, got %zu",
                  ws.userDefines.size());
            CHECK(ws.materialAnims.size() == 6u, "USA1_HUB_SALTLAKE expected 6 MaterialAnim_Z, got %zu",
                  ws.materialAnims.size());
            printf("world_scene_test: USA1_HUB_SALTLAKE_37923066.DPC ok (nodes=%zu rotShapes=%zu userDefines=%zu)\n",
                   ws.nodes.size(), ws.rotShapes.size(), ws.userDefines.size());
        }
    }

    // 4. WORLD/USA1_CR1_57AD4EF1.DPC
    {
        const std::string path = worldDir + "/USA1_CR1_57AD4EF1.DPC";
        if (FileExists(path))
        {
            WorldScene ws;
            CHECK(LoadWorldSceneFromFile(path.c_str(), &ws),
                  "LoadWorldSceneFromFile(USA1_CR1_57AD4EF1.DPC) failed");
            ValidateWorldArchiveInvariants("USA1_CR1_57AD4EF1.DPC", ws, 0.05f);
            CHECK(ws.nodes.size() == 84u, "USA1_CR1 expected 84 Node_Z, got %zu", ws.nodes.size());
            CHECK(ws.rotShapes.size() == 2u && ws.userDefines.size() == 2u,
                  "USA1_CR1 expected 2 RotShape_Z & 2 UserDefine_Z, got %zu/%zu",
                  ws.rotShapes.size(), ws.userDefines.size());
            printf("world_scene_test: USA1_CR1_57AD4EF1.DPC ok (nodes=%zu rotShapes=%zu userDefines=%zu)\n",
                   ws.nodes.size(), ws.rotShapes.size(), ws.userDefines.size());
        }
    }

    // 5. WORLD/CHALGE1.DPC (53 MB streamed block-by-block)
    {
        const std::string path = worldDir + "/CHALGE1.DPC";
        if (FileExists(path))
        {
            WorldScene ws;
            CHECK(LoadWorldSceneFromFile(path.c_str(), &ws), "LoadWorldSceneFromFile(WORLD/CHALGE1.DPC) failed");
            ValidateWorldArchiveInvariants("WORLD/CHALGE1.DPC", ws, 0.02f);
            CHECK(ws.worlds.size() == 1u, "CHALGE1.DPC expected 1 World_Z, got %zu", ws.worlds.size());
            CHECK(ws.nodes.size() == 155u, "CHALGE1.DPC expected 155 Node_Z, got %zu", ws.nodes.size());
            CHECK(ws.warps.size() == 1u, "CHALGE1.DPC expected 1 Warp_Z, got %zu", ws.warps.size());
            CHECK(ws.lightDatas.size() == 1u, "CHALGE1.DPC expected 1 LightData_Z, got %zu", ws.lightDatas.size());
            CHECK(ws.lodDatas.size() == 120u, "CHALGE1.DPC expected 120 LodData_Z, got %zu", ws.lodDatas.size());
            CHECK(ws.userDefines.size() == 121u, "CHALGE1.DPC expected 121 UserDefine_Z, got %zu", ws.userDefines.size());
            CHECK(ws.gameObjs.size() == 1u, "CHALGE1.DPC expected 1 GameObj_Z, got %zu", ws.gameObjs.size());
            CHECK(ws.materialAnims.size() == 40u, "CHALGE1.DPC expected 40 MaterialAnim_Z, got %zu",
                  ws.materialAnims.size());

            uint32_t nodesWithUserDef = 0u;
            for (size_t ni = 0u; ni < ws.nodes.size(); ++ni)
            {
                if (ws.nodes[ni].userDefineLinkId != 0u &&
                    ws.FindUserDefine(ws.nodes[ni].userDefineLinkId) != nullptr)
                {
                    ++nodesWithUserDef;
                }
            }
            CHECK(nodesWithUserDef >= 100u,
                  "CHALGE1.DPC expected >=100 Node_Z->Lod_Z->UserDefine_Z links, got %u", nodesWithUserDef);

            printf("world_scene_test: WORLD/CHALGE1.DPC ok (worlds=%zu nodes=%zu warps=%zu lodDatas=%zu userDefines=%zu matAnims=%zu)\n",
                   ws.worlds.size(), ws.nodes.size(), ws.warps.size(),
                   ws.lodDatas.size(), ws.userDefines.size(), ws.materialAnims.size());
        }
    }

    // 6. DATAS/VEH.DPC (54 Node_Z + Omni_Z + LodData_Z + GameObj_Z + streamed bank)
    {
        const std::string path = datasDir + "/VEH.DPC";
        if (FileExists(path))
        {
            WorldScene ws;
            CHECK(LoadWorldSceneFromFile(path.c_str(), &ws), "LoadWorldSceneFromFile(DATAS/VEH.DPC) failed");
            ValidateWorldArchiveInvariants("DATAS/VEH.DPC", ws, 1e-2f);
            CHECK(ws.nodes.size() == 54u, "VEH.DPC expected 54 Node_Z, got %zu", ws.nodes.size());
            CHECK(ws.omnis.size() == 1u, "VEH.DPC expected 1 Omni_Z, got %zu", ws.omnis.size());
            CHECK(ws.lodDatas.size() == 18u, "VEH.DPC expected 18 LodData_Z, got %zu", ws.lodDatas.size());
            CHECK(ws.gameObjs.size() == 5u, "VEH.DPC expected 5 GameObj_Z, got %zu", ws.gameObjs.size());
            CHECK(ws.userDefines.size() == 61u, "VEH.DPC expected 61 UserDefine_Z, got %zu", ws.userDefines.size());
            CHECK(ws.streamedObjects >= 220u, "VEH.DPC expected >=220 streamedObjects, got %u", ws.streamedObjects);
            printf("world_scene_test: DATAS/VEH.DPC ok (nodes=%zu omnis=%zu lodDatas=%zu gameObjs=%zu userDefines=%zu streamed=%u)\n",
                   ws.nodes.size(), ws.omnis.size(), ws.lodDatas.size(),
                   ws.gameObjs.size(), ws.userDefines.size(), ws.streamedObjects);
        }
    }

    // 7. Stage R2 class CRC registry invariants for CollisionVol_Z, RotShape_Z, GenWorld_Z, and MaterialAnim_Z.
    CHECK(GetZounaClassName(kClassCrcCollisionVolZ) != nullptr, "CollisionVol_Z class name missing");
    CHECK(GetZounaClassName(kClassCrcRotShapeZ) != nullptr, "RotShape_Z class name missing");
    CHECK(GetZounaClassName(kClassCrcGenWorldZ) != nullptr, "GenWorld_Z class name missing");
    CHECK(GetZounaClassName(kClassCrcMaterialAnimZ) != nullptr, "MaterialAnim_Z class name missing");

    // 8. BitmapIsSolid: which diffuse maps let a shadow caster do without the alpha test.
    {
        DpcBitmap bm;
        CHECK(!BitmapIsSolid(bm), "a bitmap that is not loaded is not solid");
        bm.formatCode = 14u; // DXT1
        bm.pixels = {0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF}; // c0 > c1: four colours, index 3 is one of them
        CHECK(BitmapIsSolid(bm), "DXT1 four colour block");
        bm.pixels = {0x00, 0x00, 0xFF, 0xFF, 0xAA, 0xAA, 0xAA, 0x6A}; // c0 < c1: indices 1 and 2 only
        CHECK(BitmapIsSolid(bm), "DXT1 three colour block without index 3");
        bm.pixels[7] = 0xEA; // one texel with index 3
        CHECK(!BitmapIsSolid(bm), "DXT1 transparent texel");
        bm.formatCode = 16u; // DXT5
        bm.pixels.assign(16u, 0u);
        bm.pixels[0] = 255u;
        bm.pixels[1] = 100u;
        CHECK(BitmapIsSolid(bm), "DXT5 all texels a0");
        bm.pixels[2] = 6u; // texel 0: (2 * 255 + 5 * 100) / 7 = 144
        CHECK(BitmapIsSolid(bm), "DXT5 interpolated alpha above 0.5");
        bm.pixels[2] = 7u; // (255 + 6 * 100) / 7 = 122
        CHECK(!BitmapIsSolid(bm), "DXT5 interpolated alpha below 0.5");
        NoteSolidBitmap(&bm);
        bm.pixels.clear();
        CHECK(!BitmapIsSolid(bm), "holes are still known without the pixels");
        // BitmapMean: the smallest mip, one texel
        uint8_t mean[4] = {};
        DpcBitmap one;
        one.width = one.height = 4;
        one.mipsMinusOne = 2u;
        one.formatCode = 14u;
        one.pixels.assign(24u, 0u);
        one.pixels[16] = 0x00; // c0 = pure red, c1 = black, index 2: two thirds of red
        one.pixels[17] = 0xF8;
        one.pixels[20] = 2u;
        CHECK(BitmapMean(one, mean) && mean[0] == 170u && mean[1] == 0u && mean[2] == 0u && mean[3] == 255u, "DXT1 mean");
        one.formatCode = 16u;
        one.pixels.assign(48u, 0u);
        one.pixels[32] = 64u; // a0 = 64, index 0
        one.pixels[40] = one.pixels[41] = 0xFF; // white
        CHECK(BitmapMean(one, mean) && mean[0] == 255u && mean[1] == 255u && mean[2] == 255u && mean[3] == 64u, "DXT5 mean");
        one.mipsMinusOne = 1u;
        CHECK(!BitmapMean(one, mean), "no mip of one texel: no mean");
        bm.pixels.assign(16u, 0u);
        bm.pixels[0] = 255u;
        NoteSolidBitmap(&bm);
        bm.pixels.clear();
        CHECK(BitmapIsSolid(bm), "a solid bitmap stays solid without the pixels");
        bm.pixels.assign(16u, 0xFFu);
        bm.formatCode = 1u;
        CHECK(!BitmapIsSolid(bm), "other formats count as not solid");

        // BitmapEmptyPercent: the holes of the first mip.
        DpcBitmap cut;
        cut.formatCode = 14u;
        cut.width = 8;
        cut.height = 4;
        cut.pixels = {0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // all 16 texels empty
                      0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF,  // four colours: none
                      0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}; // a later mip: not counted
        CHECK(BitmapEmptyPercent(cut) == 50, "DXT1 half empty");
        cut.formatCode = 16u;
        cut.width = 4;
        cut.pixels.assign(16u, 0u);
        CHECK(BitmapEmptyPercent(cut) == 100, "DXT5 empty");
        NoteSolidBitmap(&cut);
        CHECK(cut.emptyPercent == 0u, "the holes are not counted with casterholes off");
        tune::Set("casterholes", 45, false);
        NoteSolidBitmap(&cut);
        tune::Set("casterholes", 0, false);
        cut.pixels.clear();
        CHECK(BitmapEmptyPercent(cut) == 100, "the holes are still known without the pixels");
    }

    if (g_failures != 0)
    {
        fprintf(stderr, "world_scene_test: %d failure(s) out of %d checks\n", g_failures, g_checks);
        return 1;
    }
    printf("world_scene_test: PASS (%d checks, 0 failures)\n", g_checks);
    return 0;
}
