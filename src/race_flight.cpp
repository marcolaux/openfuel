#include "fuelgx/race_flight.h"
#include "fuelgx/dpc_loader.h"
#include "fuelgx/world_axes.h"
#ifdef __vita__
#include "fuelgx/vehicle_debris.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

#ifdef __vita__
#include "bitmap_adapt.h"
#include "fuelgx/formats.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/retail_light.h"
#include "gxm_internal.h"
#endif

namespace fuelgx {

namespace {

// Row vectors: every row turns about +Y by the anchor's heading, the position then moves to the anchor.
void MoveToAnchor(const RtcCutscenePlayer& player, Mat4* m)
{
    const float c = std::cos(player.anchorYawRad), s = std::sin(player.anchorYawRad);
    for (int row = 0; row < 4; ++row)
    {
        const float x = m->m[row * 4], z = m->m[row * 4 + 2];
        m->m[row * 4] = x * c + z * s;
        m->m[row * 4 + 2] = z * c - x * s;
    }
    m->m[12] += player.anchorPos.x;
    m->m[13] += player.anchorPos.y;
    m->m[14] += player.anchorPos.z;
}

// How far the hook is below the helicopter: with the vehicle at first, and when it lets go.
constexpr float kHookDrawnIn = 7.0f, kHookLetDown = 18.7f;

Vec3f Turned(const float* row, float c, float s)
{
    return {row[0] * c + row[2] * s, row[1], row[2] * c - row[0] * s};
}

Vec3f Mixed(const Vec3f& a, const Vec3f& b, float share)
{
    return {a.x + (b.x - a.x) * share, a.y + (b.y - a.y) * share, a.z + (b.z - a.z) * share};
}

// The first Animation_Z of an archive, the only one the flight's has.
bool ReadClip(const char* path, WorldClip* out)
{
    FILE* f = path ? fopen(path, "rb") : nullptr;
    if (!f)
        return false;
    uint8_t head[0x720];
    std::vector<uint8_t> packed, body;
    const auto u32 = [](const uint8_t* at) { uint32_t v; std::memcpy(&v, at, sizeof(v)); return v; };
    if (fread(head, 1u, sizeof(head), f) == sizeof(head))
    {
        size_t block = 0x800u;
        for (uint32_t b = 0u; b < std::min(u32(head + 0x104u), 64u) && body.empty(); ++b)
        {
            size_t object = block;
            for (uint32_t i = 0u; i < u32(head + 0x120u + b * 24u); ++i)
            {
                uint8_t record[24]; // size, header, body, packed body, class, link
                if (fseek(f, static_cast<long>(object), SEEK_SET) != 0 || fread(record, 1u, 24u, f) != 24u)
                    break;
                const uint32_t size = u32(record + 8u), packedSize = u32(record + 12u);
                if (u32(record + 16u) == kClassCrcAnimationZ && size <= 0x100000u && packedSize <= 0x100000u)
                {
                    body.resize(size);
                    packed.resize(packedSize);
                    std::vector<uint8_t>& read = packedSize ? packed : body;
                    if (fseek(f, static_cast<long>(u32(record + 4u)), SEEK_CUR) != 0 ||
                        fread(read.data(), 1u, read.size(), f) != read.size() ||
                        (packedSize && !dpc::UnpackDecodeRS(packed.data(), packedSize, body.data(), size)))
                        body.clear();
                    break;
                }
                object += 24u + u32(record);
            }
            block += (u32(head + 0x124u + b * 24u) + 0x7FFu) & ~0x7FFu;
        }
    }
    fclose(f);
    return !body.empty() && ParseWorldClip(body.data(), body.size(), out);
}

} // namespace

bool EvaluateFlightEffect(const RtcCutscenePlayer& player, uint32_t effectNameCrc, Mat4* world)
{
    if (!world || player.sequenceIndex >= player.scene.sequences.size())
        return false;
    for (const RtcAgentTrack& track : player.scene.sequences[player.sequenceIndex].agentTracks)
    {
        bool on = false;
        for (const RtcMessageTimeKey& key : track.agentMsgs)
            for (const RtcMsg20& message : key.messages)
                if (key.timeSec <= player.timeSec && message.targetCrc == effectNameCrc &&
                    (message.msgId == kRtcEffectOn || message.msgId == kRtcEffectOff))
                    on = message.msgId == kRtcEffectOn;
        if (!on)
            continue;
        if (!EvaluateRtcNodeWorld(player.scene, player.sequenceIndex, track.targetNodeNameCrc, player.timeSec, world))
            return false;
        MoveToAnchor(player, world);
        for (int row = 0; row < 3; ++row) // The node's place and direction count, not its size (0x00677C20)
        {
            float* const v = world->m + 4 * row;
            const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            for (int k = 0; k < 3; ++k)
                v[k] = length > 1.0e-6f ? v[k] / length : (k == row ? 1.0f : 0.0f);
        }
        return true;
    }
    return false;
}

bool EvaluateRaceFlight(const RtcCutscenePlayer& player, RaceFlightPose* out)
{
    Mat4 helicopter = {}, vehicle = {};
    if (!out || !EvaluateRtcNodeWorld(player.scene, player.sequenceIndex, kFlightHelicopterNode, player.timeSec, &helicopter) ||
        !EvaluateRtcNodeWorld(player.scene, player.sequenceIndex, kFlightVehicleNode, player.timeSec, &vehicle))
        return false;
    const float c = std::cos(player.anchorYawRad), s = std::sin(player.anchorYawRad);
    MoveToAnchor(player, &helicopter);
    out->helicopter = helicopter;
    out->vehicleOffset = {vehicle.m[12] * c + vehicle.m[14] * s, vehicle.m[13], vehicle.m[14] * c - vehicle.m[12] * s};
    out->left = Turned(vehicle.m, c, s);
    out->up = Turned(vehicle.m + 4, c, s);
    out->forward = Turned(vehicle.m + 8, c, s);
    out->hookOffset = out->vehicleOffset;
    out->ropesFree = 0.0f;
    Mat4 hook = {};
    if (EvaluateRtcNodeWorld(player.scene, player.sequenceIndex, kFlightHookNode, player.timeSec, &hook))
        out->hookOffset = {hook.m[12] * c + hook.m[14] * s, hook.m[13], hook.m[14] * c - hook.m[12] * s};
    if (out->hookOffset.y > out->vehicleOffset.y + 0.3f) // at most 7 cm apart while it hangs
    {
        const float below = helicopter.m[13] - player.anchorPos.y - out->hookOffset.y;
        out->ropesFree = std::max(0.0f, std::min(1.0f, (kHookLetDown - below) / (kHookLetDown - kHookDrawnIn)));
    }
    return true;
}

void FlightVehicleAxes(const RaceFlightPose& pose, Vec3f* left, Vec3f* up, Vec3f* forward)
{
    const float air = std::max(0.0f, std::min(1.0f, pose.vehicleOffset.y - 0.05f)); // down is within 5 cm
    if (air <= 0.0f)
        return;
    *forward = axes::NormalizeOr(Mixed(*forward, pose.forward, air), pose.forward);
    *left = axes::NormalizeOr(axes::Cross(Mixed(*up, pose.up, air), *forward), pose.left);
    *up = axes::Cross(*forward, *left);
}

bool FlightBeamsShown(float hour)
{
    const float day = std::max(0.0f, std::min(1.0f, std::min(hour - 5.5f, 18.5f - hour)));
    return day < 0.8f;
}

bool LoadFlightRopes(const char* archivePath, const DpcScene& scene, FlightRopes* out)
{
    *out = FlightRopes();
    WorldClip clip;
    if (scene.skels.empty() || !ReadClip(archivePath, &clip))
        return false;
    // Nearly all of the 318 tracks are for nodes without a mesh.
    const std::vector<DpcSkelBone>& bones = scene.skels[0].bones;
    clip.tracks.erase(std::remove_if(clip.tracks.begin(), clip.tracks.end(),
                                     [&bones](const WorldClip::Track& t) {
                                         return std::none_of(bones.begin(), bones.end(), [&t](const DpcSkelBone& b) {
                                             return b.boneNameCrc == t.boneCrc;
                                         });
                                     }),
                      clip.tracks.end());
    std::vector<const DpcSkin*> skins;
    for (const DpcSkin& skin : scene.skins)
        skins.push_back(&skin);
    if (!BuildWorldSkinRig(skins, scene.skels[0], clip, nullptr, false, &out->rig))
        return false;
    for (const DpcMesh& mesh : scene.meshes)
        for (size_t g = 0u; g < mesh.groups.size(); ++g)
        {
            const WorldSkinPalette* palette = out->rig.FindPalette(mesh.linkId, static_cast<uint32_t>(g));
            if (mesh.groups[g].materialLinkId != kFlightRopeMaterial || !palette || palette->boneCount < 5u)
                continue;
            for (int i = 0; i < 4; ++i)
                out->bones[i] = palette->bones[i + 1];
            out->ready = true;
        }
    return out->ready;
}

void FlightRopeSwing(const FlightRopes& ropes, float timeSec, const Vec3f (&rest)[4], Vec3f (&swing)[4])
{
    std::vector<Mat4> skin;
    const bool posed = ropes.ready && EvalWorldSkin(ropes.rig, ropes.rig.clip, timeSec, &skin);
    for (int i = 0; i < 4; ++i)
    {
        swing[i] = {0.0f, 0.0f, 0.0f};
        if (!posed)
            continue;
        const float* m = skin[ropes.bones[i]].m;
        const Vec3f& p = rest[i];
        swing[i] = {p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12] - p.x, p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13] - p.y,
                    p.x * m[2] + p.y * m[6] + p.z * m[10] + m[14] - p.z};
    }
}

void FlightRopeShifts(const Mat4& helicopter, const FlightLoad& load, const Vec3f (&rest)[4], Vec3f (&shift)[4])
{
    const float middle = 0.25f * (rest[0].z + rest[1].z + rest[2].z + rest[3].z);
    for (int i = 0; i < 4; ++i)
    {
        // Within the vehicle's box, so that the ropes end on the vehicle and not beside it
        const float side = (rest[i].x > 0.0f ? 0.35f : -0.35f) * load.size.x;
        const float along = (rest[i].z > middle ? 0.3f : -0.3f) * load.size.z;
        const float high = 0.6f * load.size.y;
        const float d[3] = {load.at.x + load.left.x * side + load.up.x * high + load.forward.x * along - helicopter.m[12],
                            load.at.y + load.left.y * side + load.up.y * high + load.forward.y * along - helicopter.m[13],
                            load.at.z + load.left.z * side + load.up.z * high + load.forward.z * along - helicopter.m[14]};
        float model[3]; // the helicopter's matrix is a rotation with one scale
        for (int axis = 0; axis < 3; ++axis)
        {
            const float* a = helicopter.m + 4 * axis;
            model[axis] = (d[0] * a[0] + d[1] * a[1] + d[2] * a[2]) / (a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
        }
        shift[i] = {model[0] - rest[i].x, model[1] - rest[i].y, model[2] - rest[i].z};
    }
}

Mat4 FlightRotorMatrix(int rotor, float timeSec, const Mat4& helicopter)
{
    const FlightRotor& r = kFlightRotors[rotor];
    const float angle = std::fmod(timeSec * r.radPerSec, 6.2831853f), c = std::cos(angle), s = std::sin(angle);
    const float local[4][3] = {{c, 0.0f, -s}, {0.0f, 1.0f, 0.0f}, {s, 0.0f, c}, {-r.axleZ * s, 0.0f, r.axleZ - r.axleZ * c}};
    Mat4 out = helicopter;
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 3; ++col)
            out.m[row * 4 + col] = local[row][0] * helicopter.m[col] + local[row][1] * helicopter.m[4 + col] +
                                   local[row][2] * helicopter.m[8 + col] + (row == 3 ? helicopter.m[12 + col] : 0.0f);
    return out;
}

#ifdef __vita__

namespace {

// The lower ends of the ropes: the vertices of each of the bone slots 1..4, on the average. Slot 0 is the hull.
bool FindRopeEnds(const DpcMesh& mesh, const DpcDrawGroup& group, Vec3f (&ends)[4])
{
    if (group.vbIndex >= mesh.vbs.size())
        return false;
    const DpcVertexStream& vb = mesh.vbs[group.vbIndex];
    const size_t first = static_cast<size_t>(group.baseVertexIndex + group.minVertexIndex);
    if (vb.stride < 44u || (first + group.numVertices) * vb.stride > vb.bytes.size())
        return false;
    uint32_t count[4] = {};
    Vec3f sum[4] = {};
    for (uint32_t v = 0u; v < group.numVertices; ++v)
    {
        const uint8_t* at = vb.bytes.data() + (first + v) * vb.stride;
        float pos[3], index = 0.0f;
        std::memcpy(pos, at, sizeof(pos));
        std::memcpy(&index, at + 28u, sizeof(index)); // six registers a bone
        const int slot = static_cast<int>(index / 6.0f) - 1;
        if (slot < 0 || slot >= 4)
            continue;
        sum[slot] = {sum[slot].x + pos[0], sum[slot].y + pos[1], sum[slot].z + pos[2]};
        ++count[slot];
    }
    for (int i = 0; i < 4; ++i)
    {
        if (count[i] == 0u)
            return false;
        const float n = 1.0f / static_cast<float>(count[i]);
        ends[i] = {sum[i].x * n, sum[i].y * n, sum[i].z * n};
    }
    return true;
}

// The skin's bind pose, with the ropes' bones 1..4 moved (BlendMatPacket_Z and MorphConstant_Z).
void UploadRopePalette(Renderer* r, const Vec3f (&shift)[4])
{
    UploadIdentityBonePalette(r);
    if (uint8_t* block = static_cast<uint8_t*>(r->AcquireStateBlock(19)))
    {
        float* regs = reinterpret_cast<float*>(block + 0x10u);
        for (int i = 0; i < 4; ++i)
        {
            float* bone = regs + (i + 1) * 24;
            bone[3] = shift[i].x;
            bone[7] = shift[i].y;
            bone[11] = shift[i].z;
        }
    }
}

} // namespace

bool BuildGxmFlightHelicopter(Renderer* r, GxmFlightHelicopter* out, const char* archivePath, uint32_t handleBase)
{
    const std::unique_ptr<DpcScene> scene(new DpcScene());
    if (!r || !out || !LoadDpcSceneFromFile(archivePath, scene.get()))
        return false;
    if (!UploadSceneToGxm(r, *scene, &out->gpu, handleBase, true))
        return false;
    RegisterChaseCameraSceneHandles(&out->gpu);
    for (size_t i = 0u; i < out->gpu.submeshes.size(); ++i)
    {
        const GxmDrawSubmesh& sub = out->gpu.submeshes[i];
        if (sub.materialLinkId != kFlightRopeMaterial)
            continue;
        for (const DpcMesh& mesh : scene->meshes)
            if (mesh.linkId == sub.meshLinkId && sub.groupIndex < mesh.groups.size() &&
                FindRopeEnds(mesh, mesh.groups[sub.groupIndex], out->ropeEnds))
                out->ropeSubmesh = static_cast<int32_t>(i);
    }
    for (const DpcMesh& mesh : scene->meshes)
    {
        if (mesh.header.nameCrc == kFlightBeamMesh)
            out->beamMeshLink = mesh.linkId;
        for (size_t i = 0u; i < out->gpu.submeshes.size(); ++i)
            for (int rotor = 0; rotor < 2; ++rotor)
                if (mesh.header.nameCrc == kFlightRotors[rotor].mesh && out->gpu.submeshes[i].meshLinkId == mesh.linkId)
                    out->rotorSubmeshes[rotor] = static_cast<int32_t>(i);
    }
    LoadFlightRopes(archivePath, *scene, &out->ropes);
    out->built = !out->gpu.submeshes.empty();
    return out->built;
}

void ReleaseGxmFlightHelicopter(Renderer* r, GxmFlightHelicopter* pack)
{
    if (pack->built)
    {
        UnregisterChaseCameraSceneHandles(&pack->gpu);
        ReleaseUploadedScene(r, &pack->gpu);
    }
    *pack = GxmFlightHelicopter();
}

uint32_t DrawFlightHelicopter(Renderer* r, const GxmFlightHelicopter& pack, const Mat4& world, float timeSec,
                              const FlightLoad* load, float ropesFree, bool beams)
{
    if (!pack.built)
        return 0u;
    QueueItem& q = CurrentQueueItem();
    const uint8_t savedSortA = q.sortA(), savedSortB = q.sortB(), savedSortC = q.sortC(), savedVariant = q.variant();
    const uint16_t savedMaskOr = q.featureMaskOr(), savedMaskAnd = q.featureMaskAnd(), savedFlags = q.renderFlags();
    q.setSort(1u, 0u, 0u);
    q.setVariant(RetailSceneVariant());
    q.setFeatureMaskOr(0u);
    q.setFeatureMaskAnd(0xFFFFu);
    UploadIdentityBonePalette(r); // the skin in its bind pose
    uint32_t drawn = 0u;
    for (size_t i = 0u; i < pack.gpu.submeshes.size(); ++i)
    {
        const GxmDrawSubmesh& sub = pack.gpu.submeshes[i];
        if (!sub.material || (!beams && sub.meshLinkId == pack.beamMeshLink))
            continue;
        Mat4 pose = world;
        for (int rotor = 0; rotor < 2; ++rotor)
            if (pack.rotorSubmeshes[rotor] == static_cast<int32_t>(i))
                pose = FlightRotorMatrix(rotor, timeSec, world);
        uint32_t matFlags = 0u;
        std::memcpy(&matFlags, reinterpret_cast<const uint8_t*>(sub.material) + bitmap::kMatOffFlags, 4u);
        // As the vehicles: alpha test for bit 0x2, the rotor discs and the glass blended after the rest.
        const bool blended = (matFlags & kMaterialBlended) != 0u;
        uint32_t flags = flag::kDefault;
        if ((matFlags & 0x2u) == 0u)
            flags |= flag::kAlphaTestOff;
        if (blended)
            flags = (flags | flag::kBlend) & ~static_cast<uint32_t>(flag::kDepthWrite);
        q.setSort(blended ? 2u : 1u, 0u, 0u);
        r->SetObjectMatrix(pose);
        r->SetMaterial(sub.material);
        q.setRenderFlags(WithMaterialCull(static_cast<uint16_t>(flags), matFlags));
        const bool rope = load && static_cast<int32_t>(i) == pack.ropeSubmesh;
        if (rope)
        {
            Vec3f shift[4];
            FlightRopeShifts(world, *load, pack.ropeEnds, shift);
            if (ropesFree > 0.0f)
            {
                Vec3f swing[4];
                FlightRopeSwing(pack.ropes, timeSec, pack.ropeEnds, swing);
                for (int k = 0; k < 4; ++k)
                    shift[k] = Mixed(shift[k], swing[k], ropesFree);
            }
            UploadRopePalette(r, shift);
        }
        if (r->EnqueueDrawItem(&sub.mesh, 0u) >= 0)
            ++drawn;
        if (rope)
            UploadIdentityBonePalette(r);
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
