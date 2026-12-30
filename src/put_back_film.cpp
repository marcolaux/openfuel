#include "fuelgx/put_back_film.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#ifdef __vita__
#include "fuelgx/formats.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/menu_stage.h"
#include "fuelgx/retail_light.h"
#include "fuelgx/tunable.h"
#include "bitmap_adapt.h"
#include "gxm_internal.h"
#endif

namespace fuelgx {

bool PutBackClock::Waits(const VehicleRecovery& recovery) const
{
    return recovery.active && recovery.time >= VehicleRecovery::kMoveTime && !released_;
}

bool PutBackClock::Stops(const VehicleRecovery& recovery) const { return Waits(recovery); }

bool PutBackClock::Hold(const VehicleRecovery& recovery, float dt, bool loading)
{
    if (!recovery.active || recovery.time < VehicleRecovery::kMoveTime)
    {
        waited_ = quiet_ = 0.0f;
        released_ = false;
    }
    if (!Waits(recovery))
        return false;
    waited_ += dt;
    quiet_ = loading ? 0.0f : quiet_ + dt;
    released_ = quiet_ > kQuietTime || waited_ > kLongestWait;
    return !released_;
}

float PutBackClock::Time(const VehicleRecovery& recovery) const
{
    if (!recovery.active)
        return -1.0f;
    if (recovery.time < VehicleRecovery::kMoveTime)
        return recovery.time;
    if (!Waits(recovery))
        return kOutStart + (recovery.time - VehicleRecovery::kMoveTime);
    const float t = recovery.time + waited_;
    return t < kLoopEnd ? t : kLoopStart + std::fmod(t - kLoopStart, kLoopEnd - kLoopStart);
}

std::vector<PutBackPart> PutBackParts(const RtcScene& scene)
{
    std::vector<PutBackPart> parts;
    if (!scene.sequences.empty())
        for (const RtcAnimBinding& b : scene.sequences[0].animBindings)
            parts.push_back({b.words[1], b.words[3]});
    return parts;
}

std::vector<PutBackLayer> PutBackLayers(const DpcMesh& mesh, const DpcDrawGroup& group)
{
    std::vector<PutBackLayer> layers;
    if (group.primType != PrimitiveTriangleList || group.vbIndex >= mesh.vbs.size() || group.ibIndex >= mesh.ibs.size())
        return layers;
    const DpcVertexStream& vb = mesh.vbs[group.vbIndex];
    const std::vector<uint16_t>& indices = mesh.ibs[group.ibIndex].indices;
    if (vb.stride < 12u || static_cast<size_t>(group.startIndex) + group.primCount * 3u > indices.size())
        return layers;

    struct Flat
    {
        float y;
        std::vector<Vec2f> corners; // three a triangle
    };
    std::vector<Flat> flats;
    for (uint32_t t = 0u; t < group.primCount; ++t)
    {
        Vec3f p[3];
        for (uint32_t k = 0u; k < 3u; ++k)
        {
            const size_t at = static_cast<size_t>(indices[group.startIndex + t * 3u + k] + group.baseVertexIndex) * vb.stride;
            if (at + 12u > vb.bytes.size())
                return {};
            std::memcpy(&p[k], &vb.bytes[at], 12u);
        }
        if (std::fabs(p[1].y - p[0].y) > 1e-3f || std::fabs(p[2].y - p[0].y) > 1e-3f)
            return {};
        size_t f = 0u;
        while (f < flats.size() && std::fabs(flats[f].y - p[0].y) > 1e-3f)
            ++f;
        if (f == flats.size())
            flats.push_back({p[0].y, {}});
        for (const Vec3f& c : p)
            flats[f].corners.push_back({c.x, c.z});
    }

    const auto same = [](const Vec2f& a, const Vec2f& b) { return a.x == b.x && a.y == b.y; };
    for (const Flat& flat : flats)
    {
        PutBackLayer layer;
        layer.y = flat.y;
        std::vector<Vec2f>& strip = layer.strip;
        std::vector<bool> used(flat.corners.size() / 3u, false);
        for (size_t first = 0u; first < used.size(); ++first)
        {
            if (used[first])
                continue;
            used[first] = true;
            const Vec2f* c = &flat.corners[first * 3u];
            // The corner that no other free triangle shares goes first, so that the strip can go on over the other two.
            uint32_t start = 0u;
            for (uint32_t k = 0u; k < 3u; ++k)
                for (size_t t = first + 1u; t < used.size(); ++t)
                {
                    uint32_t shared = 0u;
                    for (uint32_t m = 0u; m < 3u; ++m)
                        shared += same(flat.corners[t * 3u + m], c[(k + 1u) % 3u]) || same(flat.corners[t * 3u + m], c[(k + 2u) % 3u]) ? 1u : 0u;
                    if (!used[t] && shared == 2u)
                        start = k;
                }
            if (!strip.empty())
            {
                strip.push_back(strip.back());
                strip.push_back(c[start]);
            }
            for (uint32_t k = 0u; k < 3u; ++k)
                strip.push_back(c[(start + k) % 3u]);
            for (bool grown = true; grown;)
            {
                grown = false;
                for (size_t t = first + 1u; t < used.size() && !grown; ++t)
                {
                    if (used[t])
                        continue;
                    const Vec2f a = strip[strip.size() - 2u], b = strip.back();
                    const Vec2f* n = &flat.corners[t * 3u];
                    for (uint32_t m = 0u; m < 3u && !grown; ++m)
                        if ((same(n[(m + 1u) % 3u], a) && same(n[(m + 2u) % 3u], b)) || (same(n[(m + 1u) % 3u], b) && same(n[(m + 2u) % 3u], a)))
                        {
                            strip.push_back(n[m]);
                            used[t] = grown = true;
                        }
                }
            }
        }
        layers.push_back(std::move(layer));
    }
    return layers;
}

uint8_t PutBackLayerAlpha(float opacity, uint32_t i)
{
    const float exact = std::min(std::max(opacity, 0.0f), 1.0f) * 255.0f;
    return static_cast<uint8_t>(std::min(std::floor(exact) + (exact > std::floor(exact) && (i & 1u) != 0u ? 1.0f : 0.0f), 255.0f));
}

#ifdef __vita__

namespace gxm
{
void DrawFlatStrip(Renderer* r, const Vec2f* points, uint32_t count, float depth, uint32_t colour); // gxm_draw2d.cpp
}

namespace
{
// 1: the black sheet and its shadow are drawn by the program of the 2D, which only gives a colour. 0: as all of the film by that of the
// lit world, which works out the same black at about 24 ms per million pixels, and the shadow alone covers up to 4.8 million.
tune::Tunable gPutBackFlat("putbackflat", 1);

// Whether a material is black whatever the light: neither colour nor glow.
bool BlackMaterial(const EngineMaterial* material)
{
    const uint8_t* const rec = reinterpret_cast<const uint8_t*>(material);
    float colour[3], glow[3];
    std::memcpy(colour, rec + 0x0Cu, sizeof(colour));
    std::memcpy(glow, rec + 0x1Cu, sizeof(glow));
    return colour[0] == 0.0f && colour[1] == 0.0f && colour[2] == 0.0f && glow[0] == 0.0f && glow[1] == 0.0f && glow[2] == 0.0f;
}

// Behind the letters and the dirt, and drawn before them: the sheet first, its shadow where the sheet does not hide it.
uint32_t DrawBlackLayers(Renderer* r, const GxmPutBackFilm& film, const ChaseCameraState& cam, float timeSec)
{
    static std::vector<Vec2f> points;
    uint32_t drawn = 0u;
    for (const bool solid : {true, false})
    {
        CurrentQueueItem().setDepthKey(solid ? 7.0f : 6.0f);
        for (const GxmPutBackFilm::Draw& d : film.draws)
        {
            Mat4 w = {};
            if (d.black.empty() || (d.opacity >= 1.0f) != solid || !EvaluateRtcNodeWorld(film.scene, 0u, d.nodeCrc, timeSec, &w))
                continue;
            ++drawn;
            for (uint32_t i = 0u; i < d.black.size(); ++i)
            {
                const PutBackLayer& layer = d.black[i];
                const Vec3f at = {w.m[4] * layer.y + w.m[12] - cam.eye.x, w.m[5] * layer.y + w.m[13] - cam.eye.y,
                                  w.m[6] * layer.y + w.m[14] - cam.eye.z};
                const Mat4& c = cam.cameraWorldMatrix; // rows: right, up, forward
                const auto along = [&](uint32_t row, float x, float y, float z) { return c.m[row] * x + c.m[row + 1u] * y + c.m[row + 2u] * z; };
                const float depth = along(8u, at.x, at.y, at.z); // the whole layer: it faces the camera
                if (depth < 0.02f)
                    continue;
                const float rx = cam.projMatrix.m[0] / depth, ry = cam.projMatrix.m[5] / depth;
                const float x0 = along(0u, at.x, at.y, at.z) * rx, y0 = along(4u, at.x, at.y, at.z) * ry;
                const float xx = along(0u, w.m[0], w.m[1], w.m[2]) * rx, xy = along(4u, w.m[0], w.m[1], w.m[2]) * ry;
                const float zx = along(0u, w.m[8], w.m[9], w.m[10]) * rx, zy = along(4u, w.m[8], w.m[9], w.m[10]) * ry;
                points.resize(layer.strip.size());
                for (size_t p = 0u; p < points.size(); ++p)
                    points[p] = {x0 + layer.strip[p].x * xx + layer.strip[p].y * zx, y0 + layer.strip[p].x * xy + layer.strip[p].y * zy};
                gxm::DrawFlatStrip(r, points.data(), static_cast<uint32_t>(points.size()), depth,
                                   static_cast<uint32_t>(PutBackLayerAlpha(d.opacity, i)) << 24);
            }
        }
    }
    return drawn;
}

constexpr float kSceneHour = 12.0f, kSceneLight = 0.3f; // of a scene on top of the game's (0x0068F910, 0x0068FFD0)
}

bool BuildGxmPutBackFilm(Renderer* r, GxmPutBackFilm* out, const char* archivePath, uint32_t handleBase)
{
    const std::unique_ptr<DpcScene> meshes(new DpcScene());
    if (!r || !out || !LoadRtcSceneFromFile(archivePath, &out->scene) || !LoadDpcSceneFromFile(archivePath, meshes.get()) ||
        !UploadSceneToGxm(r, *meshes, &out->gpu, handleBase, true, meshes.get()))
        return false;
    RegisterChaseCameraSceneHandles(&out->gpu);
    for (const PutBackPart& part : PutBackParts(out->scene))
        for (size_t i = 0u; i < out->gpu.submeshes.size(); ++i)
            if (out->gpu.submeshes[i].meshLinkId == part.meshLink && out->gpu.submeshes[i].material)
            {
                const GxmDrawSubmesh& sub = out->gpu.submeshes[i];
                GxmPutBackFilm::Draw draw;
                draw.submesh = static_cast<uint32_t>(i);
                draw.nodeCrc = part.nodeCrc;
                std::memcpy(&draw.opacity, reinterpret_cast<const uint8_t*>(sub.material) + bitmap::kMatOffFade, 4u);
                if (const DpcMesh* mesh = BlackMaterial(sub.material) ? meshes->FindMesh(part.meshLink) : nullptr)
                    if (sub.groupIndex < mesh->groups.size())
                        draw.black = PutBackLayers(*mesh, mesh->groups[sub.groupIndex]);
                out->draws.push_back(std::move(draw));
            }
    out->built = !out->draws.empty();
    return out->built;
}

void ReleaseGxmPutBackFilm(Renderer* r, GxmPutBackFilm* film)
{
    if (film->built)
    {
        UnregisterChaseCameraSceneHandles(&film->gpu);
        ReleaseUploadedScene(r, &film->gpu);
    }
    *film = GxmPutBackFilm();
}

uint32_t DrawPutBackFilm(Renderer* r, const GxmPutBackFilm& film, float timeSec)
{
    RtcCameraPose pose;
    if (!film.built || !EvaluateRtcCamera(film.scene, 0u, timeSec, &pose))
        return 0u;
    ChaseCameraState cam;
    ApplyRtcPoseToChaseCamera(pose, nullptr, &cam);
    Mat4 projection = cam.projMatrix;
    projection.m[10] *= kMenuStageDepthShare; // before anything of the world, whose depth may still be there
    projection.m[14] *= kMenuStageDepthShare;

    RetailLightInputs in;
    in.eye = cam.eye;
    in.minGroundY = cam.eye.y;
    in.hour = kSceneHour;
    in.plain = true;
    RetailLight light;
    EvaluateRetailLight(in, &light);
    for (Vec3f* c : {&light.sunColor, &light.ambient, &light.skyColor})
        *c = {c->x * kSceneLight, c->y * kSceneLight, c->z * kSceneLight};
    // The haze reaches from the eye of the viewport, and that is the game's camera, kilometres from this scene, which stands
    // at the origin so that its small parts fit together. Within its 3 m there is none.
    light.scatter[1][0] = 0.0f;

    r->SetProjectionMatrix(projection);
    r->SetViewMatrix(cam.cameraWorldMatrix);
    UploadRetailLight(r, light);
    SetOverlayScene(true);
    uint32_t drawn = 0u, nodeCrc = 0u;
    const bool flat = gPutBackFlat.get() != 0;
    if (flat)
    {
        r->Virtual106(); // the 2D before and after belongs to other batches
        drawn += DrawBlackLayers(r, film, cam, timeSec);
        r->Virtual106();
    }
    QueueItem& q = CurrentQueueItem();
    q.setKind(1u);
    q.setVariant(6u);
    q.setFeatureMaskOr(0u);
    q.setFeatureMaskAnd(0xFFFFu);
    q.setDepthKey(5.0f);
    q.setTargetDescriptor(0u);
    q.setSpecialBitmap(5, 0u);
    UploadIdentityBonePalette(r);
    Mat4 world = {};
    bool placed = false;
    for (const GxmPutBackFilm::Draw& d : film.draws)
    {
        if (flat && !d.black.empty())
            continue;
        if (!placed || d.nodeCrc != nodeCrc)
        {
            nodeCrc = d.nodeCrc;
            placed = EvaluateRtcNodeWorld(film.scene, 0u, nodeCrc, timeSec, &world);
            if (!placed)
                continue;
        }
        const GxmDrawSubmesh& sub = film.gpu.submeshes[d.submesh];
        uint32_t matFlags = 0u;
        std::memcpy(&matFlags, reinterpret_cast<const uint8_t*>(sub.material) + bitmap::kMatOffFlags, 4u);
        const bool blended = (matFlags & kMaterialBlended) != 0u;
        uint32_t flags = flag::kDefault;
        if ((matFlags & 0x2u) == 0u)
            flags |= flag::kAlphaTestOff;
        if (blended)
            flags = (flags | flag::kBlend) & ~static_cast<uint32_t>(flag::kDepthWrite);
        q.setSort(blended ? 2u : 1u, 0u, 0u);
        r->SetObjectMatrix(world);
        r->SetMaterial(sub.material);
        q.setRenderFlags(WithMaterialCull(static_cast<uint16_t>(flags), matFlags));
        if (r->EnqueueDrawItem(&sub.mesh, 0u) >= 0)
            ++drawn;
    }
    SetOverlayScene(false);
    return drawn;
}

#endif // __vita__

} // namespace fuelgx
