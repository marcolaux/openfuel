#include "fuelgx/menu_stage.h"

#include "fuelgx/vita_platform.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#include "fuelgx/ingame_vehicle.h"
#endif

namespace fuelgx
{

void MenuStageValues::Parse(const char* text, size_t size)
{
    const struct { int n; float* value; } known[] = {
        {62, &lift}, {63, &hour}, {64, &direct}, {65, &sky}, {66, &vehicleFov}, {67, &vehicleSize}, {68, &vehicleRect[0]},
        {69, &vehicleRect[1]}, {70, &vehicleRect[2]}, {71, &vehicleRect[3]}, {72, &vehicleTilt}};
    for (const char *p = text, *end = text + size; p < end;)
    {
        const char* line = p;
        while (p < end && *p != '\n')
            ++p;
        const size_t len = std::min<size_t>(static_cast<size_t>(p - line), 63u);
        ++p;
        char buf[64];
        std::memcpy(buf, line, len);
        buf[len] = '\0';
        if (std::strncmp(buf, "PP ", 3u) != 0)
            continue;
        char* rest = nullptr;
        const long n = std::strtol(buf + 3, &rest, 10);
        char* after = nullptr;
        const float value = std::strtof(rest, &after);
        if (after == rest || !std::isfinite(value))
            continue;
        if (n >= 300 && n <= 314)
            driver[(n - 300) / 3][(n - 300) % 3] = value;
        for (const auto& k : known)
            if (k.n == n)
                *k.value = value;
    }
}

float MenuStageFollow(float rate, float dt) { return 1.0f - std::pow(rate, -30.303f * dt); }

namespace
{

// The other way round than the object's lean: world vector as the leaning camera sees it.
Vec3f Unlean(const Vec3f& v, float c, float s) { return {v.x, v.y * c - v.z * s, v.y * s + v.z * c}; }

} // namespace

MenuStageCamera MakeMenuStageCamera(const Vec3f& offset, float tilt, float fovRad, const float rect[4], float screenW, float screenH)
{
    const float c = std::cos(tilt), s = std::sin(tilt);
    axes::CameraBasis b;
    b.right = {-1.0f, 0.0f, 0.0f};
    b.up = Unlean({0.0f, 1.0f, 0.0f}, c, s);
    b.forward = Unlean({0.0f, 0.0f, 1.0f}, c, s);
    MenuStageCamera cam;
    cam.world = axes::CameraToWorld(b, Unlean({-offset.x, -offset.y, -offset.z}, c, s));

    // The rectangle lies in the 16:9 part of the screen.
    const float bandH = screenW * 0.5625f, top = (screenH - bandH) * 0.5f;
    const float w = rect[1] - rect[0], h = (rect[3] - rect[2]) * bandH / screenH;
    const float midX = rect[0] + rect[1] - 1.0f, midY = 1.0f - 2.0f * (top + (rect[2] + rect[3]) * 0.5f * bandH) / screenH;
    const float tanY = 0.75f * std::tan(fovRad * 0.5f);
    const float tanX = tanY * (w * screenW) / (h * screenH);
    cam.projection = axes::PerspectiveProjection(tanX, tanY, 0.1f, 100.0f);
    float* m = cam.projection.m;
    // With directbb=1 the world is drawn into the pass of the finished picture and its depth is still there: the stage
    // takes the nearest part of the depth range, so nothing of the world can be in front of it.
    m[10] *= kMenuStageDepthShare;
    m[14] *= kMenuStageDepthShare;
    m[0] *= w;
    m[5] *= h;
    m[8] = midX;
    m[9] = midY;
    return cam;
}

#ifdef __vita__

namespace
{

constexpr float kRestSeconds = 0.3f; // own choice: every load reads and unpacks a few MB
constexpr float kFollowRate = 1.1f;
constexpr float kStageLight = 0.3f; // 0x0068FFD0
constexpr float kDriverRect[4] = {0.2f, 1.0f, 0.0f, 1.0f};
constexpr float kDriverFov = 1.0f;
constexpr float kDriverRadius = 2.581338f; // of IT_PILOT_SKIN, used until the archive has given its own

bool SameOutfit(const PilotOutfitDescriptor& a, const PilotOutfitDescriptor& b)
{
    return a.legsVariant == b.legsVariant && a.torsoVariant == b.torsoVariant && a.helmetVariant == b.helmetVariant &&
           a.livery[0] == b.livery[0] && a.livery[1] == b.livery[1] && a.livery[2] == b.livery[2] && a.skin == b.skin;
}

} // namespace

const GxmPlayerVehicleSlot* MenuStage::Vehicle(const Context& c) const
{
    for (const GxmPlayerVehicleSlot* s : {c.playerVehicle, &slot_})
        if (s && !s->catalog.vehicles.empty() && s->loadedGlobalIdx == view_.vehicle && s->loadedLivery == view_.livery)
            return s;
    // Another livery of the same vehicle stays until the new one is there.
    for (const GxmPlayerVehicleSlot* s : {&slot_, c.playerVehicle})
        if (s && !s->catalog.vehicles.empty() && s->loadedGlobalIdx == view_.vehicle)
            return s;
    return nullptr;
}

const PilotOutfitAsset* MenuStage::Driver(const Context& c) const
{
    if (c.playerOutfit && c.playerOutfit->gpuUploaded && SameOutfit(c.playerOutfit->desc, view_.outfit))
        return c.playerOutfit;
    if (outfit_.gpuUploaded)
        return &outfit_;
    return c.playerOutfit && c.playerOutfit->gpuUploaded ? c.playerOutfit : nullptr;
}

void MenuStage::ScreenBox(float screenW, float screenH, int box[4]) const
{
    const bool vehicle = shown_ == MenuStageView::Kind::Vehicle;
    const MenuStageCamera cam = MakeMenuStageCamera(offset_, 0.0f, vehicle ? values.vehicleFov : kDriverFov,
                                                    vehicle ? values.vehicleRect : kDriverRect, screenW, screenH);
    const float z = std::max(offset_.z, 0.01f), radius = vehicle ? z * values.vehicleSize : kDriverRadius;
    const float w = z * cam.projection.m[11] + cam.projection.m[15];
    const float x = (z * cam.projection.m[8] / w * 0.5f + 0.5f) * screenW, y = (0.5f - z * cam.projection.m[9] / w * 0.5f) * screenH;
    const float hx = 0.25f * radius * cam.projection.m[0] / w * screenW, hy = 0.25f * radius * cam.projection.m[5] / w * screenH;
    box[0] = static_cast<int>(x - hx);
    box[1] = static_cast<int>(y - hy);
    box[2] = static_cast<int>(x + hx);
    box[3] = static_cast<int>(y + hy);
}

void MenuStage::Release(Renderer* r)
{
    if (!slot_.catalog.vehicles.empty())
        ReleasePlayerVehicleSlot(r, &slot_);
    if (outfit_.gpuUploaded)
        ReleasePilotOutfitGxm(r, &outfit_);
    outfit_ = PilotOutfitAsset();
}

uint32_t MenuStage::bytes() const
{
    return slot_.gpu.bitmapBytes + outfit_.gpuScene.bitmapBytes + (outfit_.gpuUploaded ? outfit_.meshBytes : 0u);
}

void MenuStage::Step(const Context& c, const MenuStageView& view, float dt, bool loadNow)
{
    if (view.kind != shown_)
    {
        Release(c.r);
        shown_ = view.kind;
        time_ = 0.0f;
        placed_ = false;
        rest_ = kRestSeconds; // the first one at once
    }
    const bool changed = view.vehicle != view_.vehicle || view.livery != view_.livery || !SameOutfit(view.outfit, view_.outfit);
    if (changed)
    {
        failed_ = false;
        if (view.vehicle != view_.vehicle)
            placed_ = false;
        rest_ = std::min(rest_, 0.0f);
    }
    view_ = view;
    time_ += dt;
    rest_ += dt;
    if (view.kind == MenuStageView::Kind::None || failed_)
        return;

    if (rest_ >= kRestSeconds || loadNow)
    {
        const uint64_t start = platform::GetProcessTimeMicros();
        bool loaded = false;
        if (view.kind == MenuStageView::Kind::Vehicle && c.bank)
        {
            const GxmPlayerVehicleSlot* have = Vehicle(c);
            if (!have || have->loadedLivery != view.livery)
            {
                slot_.handleBase = kVehicleHandleBase;
                failed_ = !ActivatePlayerVehicleOnGxm(c.r, *c.bank, view.vehicle, &slot_, c.env && c.env->loaded ? c.env : nullptr,
                                                      view.livery);
                loaded = true;
            }
        }
        else if (view.kind == MenuStageView::Kind::Driver && c.pilots && c.pilots->IsOpen())
        {
            const PilotOutfitAsset* have = Driver(c);
            if (!have || !SameOutfit(have->desc, view.outfit))
            {
                PilotOutfitAsset next;
                if (outfit_.gpuUploaded)
                    ReleasePilotOutfitGxm(c.r, &outfit_);
                outfit_ = PilotOutfitAsset();
                failed_ = !c.pilots->StreamOutfit(view.outfit, &next, 512u);
                if (!failed_)
                {
                    outfit_ = std::move(next);
                    failed_ = !UploadPilotOutfitToGxm(c.r, &outfit_, kDriverHandleBase);
                    if (!failed_ && c.env && c.env->loaded)
                        PatchSceneMaterialsWithEnvCubemap(outfit_.scene, &outfit_.gpuScene, *c.env, false);
                    std::vector<DpcBitmap>().swap(outfit_.scene.bitmaps);
                    std::vector<DpcMesh>().swap(outfit_.scene.meshes);
                }
                loaded = true;
            }
        }
        if (loaded)
        {
            ++loads_;
            loadMicros_ = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
        }
    }

    Vec3f goal = offset_;
    if (view.kind == MenuStageView::Kind::Vehicle)
    {
        const GxmPlayerVehicleSlot* s = Vehicle(c);
        PlayableVehicleDescriptor desc;
        if (!s || !c.bank->GetPlayableVehicleDescriptor(view.vehicle, &desc))
            return;
        const VehicleModel& model = s->catalog.vehicles[0];
        const Vec3f& d = model.dimensions;
        const float radius = desc.objectRadius > 0.1f ? desc.objectRadius : 0.5f * std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        goal.z = radius / values.vehicleSize;
        goal.x = 0.0f;
        goal.y = -values.lift * goal.z + model.groundClearanceOffsetY;
    }
    else
    {
        const float* p = values.driver[static_cast<size_t>(view.part)];
        const PilotOutfitAsset* o = Driver(c);
        const float measured = o && !o->scene.lods.empty() ? o->scene.lods[0].header.bsphereRadius : 0.0f;
        const float radius = measured > 0.1f ? measured : kDriverRadius;
        goal = {p[0] * radius, p[1] * radius, p[2] * radius};
    }
    const float k = placed_ ? MenuStageFollow(kFollowRate, dt) : 1.0f;
    offset_ = {offset_.x + (goal.x - offset_.x) * k, offset_.y + (goal.y - offset_.y) * k, offset_.z + (goal.z - offset_.z) * k};
    placed_ = true;
}

void MenuStage::Draw(const Context& c, uint32_t* outDraws)
{
    if (outDraws)
        *outDraws = 0u;
    if (shown_ == MenuStageView::Kind::None || !placed_)
        return;
    const bool vehicle = shown_ == MenuStageView::Kind::Vehicle;
    const float tilt = vehicle ? values.vehicleTilt : 0.0f;
    MenuStageCamera cam = MakeMenuStageCamera(offset_, tilt, vehicle ? values.vehicleFov : kDriverFov,
                                                    vehicle ? values.vehicleRect : kDriverRect, 960.0f, 544.0f);

    const Vec3f at = {c.eye.x - cam.world.m[12], c.eye.y - cam.world.m[13], c.eye.z - cam.world.m[14]}; // the object's origin
    cam.world.m[12] = c.eye.x;
    cam.world.m[13] = c.eye.y;
    cam.world.m[14] = c.eye.z;

    RetailLightInputs in;
    in.eye = c.eye;
    in.minGroundY = c.eye.y;
    in.hour = values.hour;
    in.plain = true;
    RetailLight light;
    EvaluateRetailLight(in, &light);
    const float direct = kStageLight * values.direct, sky = kStageLight * values.sky;
    light.sunColor = {light.sunColor.x * direct, light.sunColor.y * direct, light.sunColor.z * direct};
    light.ambient = {light.ambient.x * direct, light.ambient.y * direct, light.ambient.z * direct};
    light.skyColor = {light.skyColor.x * sky, light.skyColor.y * sky, light.skyColor.z * sky};
    const float cosT = std::cos(tilt), sinT = std::sin(tilt);
    light.lightDir = Unlean(light.lightDir, cosT, sinT);
    light.skyDir = Unlean(light.skyDir, cosT, sinT);

    Renderer* r = c.r;
    r->SetProjectionMatrix(cam.projection);
    r->SetViewMatrix(cam.world);
    UploadRetailLight(r, light);
    SetOverlayScene(true);
    QueueItem& q = CurrentQueueItem();
    q.setKind(1u);
    q.setSort(1u, 0u, 0u);
    q.setVariant(6u);
    q.setFeatureMaskOr(0u);
    q.setFeatureMaskAnd(0xFFFFu);
    q.setRenderFlags(static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff));
    q.setDepthKey(5.0f);
    q.setTargetDescriptor(0u);
    if (!ApplySharedEnvCubemapToQueueItem(c.env, &q))
        q.setSpecialBitmap(5, 0u);

    const float yaw = std::fmod(time_, 6.2831853f); // 1 radian a second
    uint32_t drawn = 0u;
    if (vehicle)
    {
        PlayableVehicleDescriptor desc;
        if (const GxmPlayerVehicleSlot* s = Vehicle(c); s && c.bank->GetPlayableVehicleDescriptor(view_.vehicle, &desc))
        {
            const VehicleModel& model = s->catalog.vehicles[0];
            const float mid = desc.collisionCenterZ;
            VehicleState state;
            InitVehicleState(&state, &model, {at.x - std::sin(yaw) * mid, at.y - model.groundClearanceOffsetY, at.z - std::cos(yaw) * mid},
                             yaw, nullptr, nullptr);
            SetVehicleHeadlights(false); // The garage
            EnqueuePlayerVehicleSlotDraws(r, *s, state, nullptr, &drawn, view_.paint);
        }
    }
    else if (const PilotOutfitAsset* o = Driver(c))
    {
        const float cy = std::cos(yaw), sy = std::sin(yaw);
        Mat4 world = {};
        world.m[0] = cy;
        world.m[2] = -sy;
        world.m[5] = 1.0f;
        world.m[8] = sy;
        world.m[10] = cy;
        world.m[12] = at.x;
        world.m[13] = at.y;
        world.m[14] = at.z;
        world.m[15] = 1.0f;
        if (EnqueueStandingPilotDraws(r, *o, world, time_))
            drawn = static_cast<uint32_t>(o->gpuScene.submeshes.size());
    }
    SetOverlayScene(false);
    if (outDraws)
        *outDraws = drawn;
}

#endif // __vita__

} // namespace fuelgx
