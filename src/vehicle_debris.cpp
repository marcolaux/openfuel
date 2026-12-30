#include "fuelgx/vehicle_debris.h"

#include <cmath>
#include <cstring>

#ifdef __vita__
#include <memory>

#include "bitmap_adapt.h"
#include "fuelgx/formats.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/retail_light.h"
#include "gxm_internal.h"
#endif

namespace fuelgx
{
namespace
{

constexpr float kGravity = 9.81f;
// The engine looks at a piece once every 32 frames and removes it when its age, counted in such visits, is above 2 s:
// at the fourth visit at 60 frames a second (0x00683871, 0x00533EC0). The first visit comes 1 to 32 frames after the launch.
constexpr float kVisit = 32.0f / 60.0f;
constexpr int kVisits = 4;

float Random(uint32_t* state) // 0..1
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return static_cast<float>(x >> 8) / 16777216.0f;
}

} // namespace

void ThrowDebris(VehicleDebris* debris, const Vec3f& point, int count)
{
    uint32_t next = 0u;
    for (; count > 0; --count)
    {
        // Rounded to the nearest number, so the first kind is half as likely as the others and one throw in eight is empty
        const long kind = std::lrint(Random(&debris->random) * 3.99f);
        const float up = (Random(&debris->random) * 3.0f + 1.0f) * 3.0f;
        const float x = (Random(&debris->random) * 4.0f - 2.0f) * 3.0f;
        const float z = (Random(&debris->random) * 4.0f - 2.0f) * 3.0f;
        if (kind >= static_cast<long>(kDebrisKinds))
            continue;
        while (next < kMaxDebris && debris->pieces[next].life > 0.0f)
            ++next;
        if (next == kMaxDebris)
            return;
        DebrisPiece& piece = debris->pieces[next];
        piece = DebrisPiece();
        piece.kind = static_cast<uint8_t>(kind);
        piece.origin = point;
        piece.velocity = {x, up, z};
        piece.spin = {x - z, up, x + z};
        piece.yaw = std::atan2(x, z);
        piece.life = kVisit * (static_cast<float>(kVisits - 1) + Random(&debris->random));
        ++debris->live;
    }
}

void StepDebris(VehicleDebris* debris, float dt)
{
    if (debris->live == 0u)
        return;
    for (DebrisPiece& piece : debris->pieces)
    {
        if (piece.life <= 0.0f)
            continue;
        piece.age += dt;
        if (piece.age < piece.life)
            continue;
        piece.life = 0.0f;
        --debris->live;
    }
}

Mat4 DebrisPose(const DebrisPiece& piece, const Vec3f& centre)
{
    const float cy = std::cos(piece.yaw), sy = std::sin(piece.yaw);
    float rows[3][3] = {{cy, 0.0f, -sy}, {0.0f, 1.0f, 0.0f}, {sy, 0.0f, cy}};
    const auto turned = [&](const float (*m)[3], int k) {
        return centre.x * m[0][k] + centre.y * m[1][k] + centre.z * m[2][k];
    };
    const float t = piece.age;
    const float at[3] = {piece.origin.x + piece.velocity.x * t + turned(rows, 0),
                         piece.origin.y + piece.velocity.y * t - 0.5f * kGravity * t * t + turned(rows, 1),
                         piece.origin.z + piece.velocity.z * t + turned(rows, 2)};

    const float w = std::sqrt(piece.spin.x * piece.spin.x + piece.spin.y * piece.spin.y + piece.spin.z * piece.spin.z);
    if (w > 1.0e-6f)
    {
        const float axis[3] = {piece.spin.x / w, piece.spin.y / w, piece.spin.z / w};
        const float c = std::cos(w * t), s = std::sin(w * t);
        for (float (&v)[3] : rows)
        {
            const float along = (v[0] * axis[0] + v[1] * axis[1] + v[2] * axis[2]) * (1.0f - c);
            const float cross[3] = {axis[1] * v[2] - axis[2] * v[1], axis[2] * v[0] - axis[0] * v[2],
                                    axis[0] * v[1] - axis[1] * v[0]};
            for (int k = 0; k < 3; ++k)
                v[k] = v[k] * c + cross[k] * s + axis[k] * along;
        }
    }
    Mat4 m = {};
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k)
            m.m[i * 4 + k] = rows[i][k];
    for (int k = 0; k < 3; ++k)
        m.m[12 + k] = at[k] - turned(rows, k);
    m.m[15] = 1.0f;
    return m;
}

bool TakeDebrisScene(const DpcScene& archive, DpcScene* out)
{
    *out = DpcScene();
    for (const uint32_t name : kDebrisNames)
    {
        const DpcMesh* mesh = nullptr;
        for (const DpcLod& lod : archive.lods)
            if (lod.header.nameCrc == name && !lod.partLinkIds.empty())
                mesh = archive.FindMesh(lod.partLinkIds[0]);
        if (!mesh || mesh->groups.empty())
            return false;
        out->meshes.push_back(*mesh);
        const DpcMaterial* material = archive.FindMaterial(mesh->groups[0].materialLinkId);
        if (!material)
            return false;
        if (!out->FindMaterial(material->linkId))
            out->materials.push_back(*material);
        const DpcBitmap* bitmap = archive.FindBitmap(material->textureLinkIds[0]);
        if (bitmap && !out->FindBitmap(bitmap->linkId))
            out->bitmaps.push_back(*bitmap);
    }
    return true;
}

#ifdef __vita__

bool BuildGxmVehicleDebris(Renderer* r, GxmVehicleDebris* out, const char* archivePath, uint32_t handleBase)
{
    const std::unique_ptr<DpcScene> archive(new DpcScene()), scene(new DpcScene());
    if (!LoadDpcSceneFromFile(archivePath, archive.get()) || !TakeDebrisScene(*archive, scene.get()) ||
        !UploadSceneToGxm(r, *scene, &out->gpu, handleBase, true))
        return false;
    RegisterChaseCameraSceneHandles(&out->gpu);
    out->built = true;
    for (uint32_t kind = 0u; kind < kDebrisKinds; ++kind)
    {
        const DpcMesh& mesh = scene->meshes[kind];
        const Vec3f &lo = mesh.bboxMin, &hi = mesh.bboxMax;
        out->centre[kind] = {(lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f};
        out->radius[kind] = 0.5f * std::sqrt((hi.x - lo.x) * (hi.x - lo.x) + (hi.y - lo.y) * (hi.y - lo.y) +
                                             (hi.z - lo.z) * (hi.z - lo.z));
        for (size_t i = 0u; i < out->gpu.submeshes.size(); ++i)
            if (out->gpu.submeshes[i].meshLinkId == mesh.linkId && out->gpu.submeshes[i].material)
                out->submesh[kind] = static_cast<int32_t>(i);
        out->built = out->built && out->submesh[kind] >= 0;
    }
    return out->built;
}

void ReleaseGxmVehicleDebris(Renderer* r, GxmVehicleDebris* pack)
{
    UnregisterChaseCameraSceneHandles(&pack->gpu);
    ReleaseUploadedScene(r, &pack->gpu);
    pack->built = false;
}

uint32_t DrawVehicleDebris(Renderer* r, const GxmVehicleDebris& pack, const VehicleDebris& debris, const Vec3f& eye,
                           const Vec3f& forward)
{
    if (!pack.built || debris.live == 0u)
        return 0u;
    QueueItem& q = CurrentQueueItem();
    const uint8_t savedSortA = q.sortA(), savedSortB = q.sortB(), savedSortC = q.sortC(), savedVariant = q.variant();
    const uint16_t savedMaskOr = q.featureMaskOr(), savedMaskAnd = q.featureMaskAnd(), savedFlags = q.renderFlags();
    q.setSort(1u, 0u, 0u);
    q.setVariant(RetailSceneVariant());
    q.setFeatureMaskOr(0u);
    q.setFeatureMaskAnd(0xFFFFu);
    uint32_t drawn = 0u;
    for (const DebrisPiece& piece : debris.pieces)
    {
        if (piece.life <= 0.0f)
            continue;
        const Mat4 pose = DebrisPose(piece, pack.centre[piece.kind]);
        const float depth = (pose.m[12] - eye.x) * forward.x + (pose.m[13] - eye.y) * forward.y +
                            (pose.m[14] - eye.z) * forward.z;
        if (depth < 0.1f || depth > pack.radius[piece.kind] * 900.0f) // About one pixel at 544 lines
            continue;
        const GxmDrawSubmesh& sub = pack.gpu.submeshes[static_cast<size_t>(pack.submesh[piece.kind])];
        uint32_t matFlags = 0u;
        std::memcpy(&matFlags, reinterpret_cast<const uint8_t*>(sub.material) + bitmap::kMatOffFlags, 4u);
        r->SetObjectMatrix(pose);
        r->SetMaterial(sub.material);
        q.setRenderFlags(WithMaterialCull(static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff), matFlags));
        if (r->EnqueueDrawItem(&sub.mesh, 0u) >= 0)
            ++drawn;
    }
    q.setSort(savedSortA, savedSortB, savedSortC);
    q.setVariant(savedVariant);
    q.setFeatureMaskOr(savedMaskOr);
    q.setFeatureMaskAnd(savedMaskAnd);
    q.setRenderFlags(savedFlags);
    return drawn;
}

#endif // __vita__

} // namespace fuelgx
