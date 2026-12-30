#include "fuelgx/mesh_pieces.h"

#ifdef __vita__

#include <unordered_map>

#include "fuelgx/tunable.h"
#include "fuelgx/vita_platform.h"
#include "fuelgx/world_scene.h"
#include "gxm_internal.h"

namespace fuelgx
{
namespace
{

tune::Tunable gCutBig("cutbig", 0); // world_scene.cpp; 0 while an archive is read: its draws stay whole

// The largest scale with which the nodes place each mesh.
std::unordered_map<uint32_t, float> PlacedScales(const DpcScene& scene, const WorldScene& placed)
{
    std::unordered_map<uint32_t, float> scales;
    const auto part = [&](uint32_t link, float scale) {
        const DpcSkin* skin = scene.FindSkin(link);
        for (size_t i = 0u; i < (skin ? skin->meshLinkIds.size() : 1u); ++i)
        {
            float& s = scales[skin ? skin->meshLinkIds[i] : link];
            s = std::max(s, scale);
        }
    };
    for (const WorldNode& n : placed.nodes)
    {
        if (n.objectLinkId == 0u)
            continue;
        const float* m = n.worldMatrix.m;
        const float scale = sqrtf(std::max({m[0] * m[0] + m[1] * m[1] + m[2] * m[2], m[4] * m[4] + m[5] * m[5] + m[6] * m[6],
                                            m[8] * m[8] + m[9] * m[9] + m[10] * m[10]}));
        const std::vector<uint32_t>* parts = nullptr;
        if (const DpcLod* lod = scene.FindLod(n.objectLinkId))
            parts = &lod->partLinkIds;
        for (size_t i = 0u; !parts && i < placed.lodLinks.size(); ++i)
            if (placed.lodLinks[i].linkId == n.objectLinkId)
                parts = &placed.lodLinks[i].partLinkIds;
        if (!parts)
            part(n.objectLinkId, scale);
        else
            for (const uint32_t p : *parts)
                part(p, scale);
    }
    return scales;
}

} // namespace

void CutSceneTriangles(DpcScene* scene, const WorldScene& placed, const char* what)
{
    if (gCutBig.get() <= 0 || !scene || scene->meshes.empty())
        return;
    const uint64_t start = platform::GetProcessTimeMicros();
    const auto blended = [scene](uint32_t link) {
        const DpcMaterial* m = scene->FindMaterial(link);
        return !m || (m->flags & 0x3020u) != 0u || m->opacity < 0.999f; // as GxmWorldSubmeshRef::isTranslucent
    };
    const std::unordered_map<uint32_t, float> scales = PlacedScales(*scene, placed);
    MeshCutter cutter;
    for (DpcMesh& mesh : scene->meshes)
    {
        const auto scale = scales.find(mesh.linkId);
        if (scale != scales.end())
            cutter.Cut(&mesh, blended, scale->second);
    }
    FUELGX_LOG("[cut] %s: %u of %u triangles in %u pieces, %u bytes, %u us\n", what, static_cast<unsigned>(cutter.cut),
               static_cast<unsigned>(cutter.seen), static_cast<unsigned>(cutter.pieces),
               static_cast<unsigned>(cutter.pieces * sizeof(DpcMeshPiece)), static_cast<unsigned>(platform::GetProcessTimeMicros() - start));
}

} // namespace fuelgx

#endif
