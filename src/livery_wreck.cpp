// src/livery_wreck.cpp, see include/fuelgx/livery_wreck.h
#include "fuelgx/livery_wreck.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fuelgx/world_terrain.h"
#ifdef __vita__
#include <psp2/kernel/sysmem.h>

#include "fuelgx/gxm_buffers.h"
#include "fuelgx/heap_room.h"
#include "fuelgx/vita_platform.h"
#include "gxm_internal.h"
#endif

namespace fuelgx
{

namespace
{

constexpr float kHoldMeters = 50.0f;
constexpr float kReach = 1.6f;       // 0x009DC470
constexpr float kStrength = 2.0f;    // 1 + 1, the two shares 0x004ED6E0 passes to 0x006A2480
constexpr float kDiagonal = 0.707f;  // 0x009DC0C8
constexpr float kStep = 1.0f / 60.0f;
constexpr uint32_t kSettleSteps = 240u; // until what has come off lies still

} // namespace

const DamageBall kWreckBlow[kWreckBlows] = {
    {{kDiagonal, 0.0f, kDiagonal}, kReach},   {{0.0f, 0.0f, 1.0f}, kReach},  {{-kDiagonal, 0.0f, kDiagonal}, kReach},
    {{-1.0f, 0.0f, 0.0f}, kReach},            {{-kDiagonal, 0.0f, -kDiagonal}, kReach}, {{0.0f, 0.0f, -1.0f}, kReach},
    {{kDiagonal, 0.0f, -kDiagonal}, kReach},  {{1.0f, 0.0f, 0.0f}, kReach},  {{0.0f, 1.0f, 0.0f}, kReach},
    {{0.0f, 0.0f, 0.0f}, kReach}};

int32_t ChooseLiveryWreck(const WreckPlace* places, uint32_t count, int32_t held)
{
    const WreckPlace* nearest = nullptr;
    const WreckPlace* now = nullptr;
    for (uint32_t i = 0u; i < count; ++i)
    {
        const bool isHeld = static_cast<int32_t>(places[i].livery) == held;
        if (!(places[i].distance < (isHeld ? kWreckForgetMeters : kWreckReadMeters)))
            continue;
        if (isHeld)
            now = &places[i];
        if (!nearest || places[i].distance < nearest->distance)
            nearest = &places[i];
    }
    if (now && nearest->distance > now->distance - kHoldMeters)
        nearest = now;
    return nearest ? static_cast<int32_t>(nearest->livery) : -1;
}

bool WantsFullWreck(float distance, bool have)
{
    return distance < (have ? kWreckFullForgetMeters : kWreckFullReadMeters);
}

VehicleState LiveryWreckState(const VehicleModel& model, const Vec3f& at, const Vec3f& up)
{
    float axis[3][3];
    AxesOnGround(up, axis);
    // BuildVehicleChassisWorldMatrix turns the model by forwardYawOffsetRad: taken back here, the axes are those of the model
    const float c = std::cos(model.forwardYawOffsetRad), s = std::sin(model.forwardYawOffsetRad);
    VehicleState state;
    state.position = at;
    state.left = {axis[0][0] * c + axis[2][0] * s, axis[0][1] * c + axis[2][1] * s, axis[0][2] * c + axis[2][2] * s};
    state.up = up;
    state.forward = {axis[2][0] * c - axis[0][0] * s, axis[2][1] * c - axis[0][1] * s, axis[2][2] * c - axis[0][2] * s};
    return state;
}

void SmashLiveryWreck(const VehicleModel& model, const VehicleState& state, WreckDamage* out)
{
    *out = WreckDamage();
    const VehicleDentMesh& mesh = model.rig.dents;
    if (!mesh.points.empty())
    {
        out->offsets.assign(mesh.vertexCount * 3u, 0.0f);
        out->dented = DentPointsInBalls(mesh, kWreckBlow, kWreckBlows, &out->moved, out->offsets.data());
    }
    for (const DamageBall& blow : kWreckBlow)
        ShakeVehicleLoose(model.rig.loose, blow, kStrength, &out->loose);
    // The ground here is the plane the wreck stands on.
    struct Plane
    {
        Vec3f at, up;
    } plane = {state.position, state.up};
    const LooseGroundFn ground = [](void* user, float x, float z) {
        const Plane& p = *static_cast<const Plane*>(user);
        return p.at.y - (p.up.x * (x - p.at.x) + p.up.z * (z - p.at.z)) / std::max(0.1f, p.up.y);
    };
    const Mat4 chassis = BuildVehicleChassisWorldMatrix(model, state);
    for (uint32_t i = 0u; i < kSettleSteps && !model.rig.loose.empty(); ++i)
        StepVehicleLoose(model.rig.loose, chassis, ground, &plane, kStep, &out->loose);
}

#ifdef __vita__

namespace
{

constexpr uint32_t kFarHandles = 0x35000000u, kFullHandles = 0x36000000u;
constexpr uint32_t kFarBytes = 1280u * 1024u, kFullBytes = 3u * 1024u * 1024u; // what they may take
constexpr uint32_t kTexturesPerStep = 128u * 1024u;

} // namespace

// Leaves alone what gxm_texture.cpp keeps back of both memories.
bool GpuHasRoom(uint32_t bytes)
{
    SceKernelFreeMemorySizeInfo left;
    std::memset(&left, 0, sizeof(left));
    left.size = sizeof(left);
    if (sceKernelGetFreeMemorySize(&left) < 0)
        return true;
    // With their sign: below zero when the program has more than its share
    return static_cast<int64_t>(left.size_user) >= 24 * 1024 * 1024 + static_cast<int64_t>(bytes) ||
           static_cast<int64_t>(left.size_cdram) >= 16 * 1024 * 1024 + static_cast<int64_t>(bytes);
}

bool LiveryWreckVehicle::Open(const MultiCategoryVehicleBank* bank)
{
    bank_ = bank;
    far_.slot.handleBase = kFarHandles;
    full_.slot.handleBase = kFullHandles;
    open_ = bank && job_.Open("fuelgx_wreck", 10, [this] { Read(); }, 256);
    return open_;
}

void LiveryWreckVehicle::Read()
{
    const uint64_t start = platform::GetProcessTimeMicros();
    Load& l = load_;
    l.ok = bank_->StreamSinglePlayableVehicleScene(l.target.vehicle, &l.scene, &l.catalog, nullptr, l.full ? kFullBytes : kFarBytes,
                                                   l.full ? CategoryVehicleLod::Lod1 : CategoryVehicleLod::Lod3, l.target.liverySet,
                                                   l.full ? 512u : 256u, l.full ? 256u : 128u) &&
           !l.catalog.vehicles.empty() && !l.catalog.vehicles[0].rig.parts.empty();
    if (l.ok)
    {
        const VehicleModel& model = l.catalog.vehicles[0];
        l.state = LiveryWreckState(model, l.target.at, l.target.up);
        SmashLiveryWreck(model, l.state, &l.damage);
        if (l.full) // the shadow comes from the simple model: without the second copy of all parts that casts it
        {
            std::vector<DpcMesh>& meshes = l.scene.meshes;
            meshes.erase(std::remove_if(meshes.begin(), meshes.end(), [](const DpcMesh& m) { return !m.isVehiclePart; }), meshes.end());
        }
    }
    l.micros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
}

void LiveryWreckVehicle::Release(Renderer* r, Part* part)
{
    if (part->ready || !part->slot.gpu.bitmapStorage.empty())
        ReleasePlayerVehicleSlot(r, &part->slot);
    part->ready = false;
    part->refused = false;
}

void LiveryWreckVehicle::Refuse(Part* part, const char* why)
{
    part->refused = true;
    FUELGX_LOG("[wreck] livery %d: no %s model (%s)%s\n", static_cast<int>(target_.livery), part == &full_ ? "full" : "simple", why,
               part == &full_ ? "" : ", the rusty car stands there");
}

bool LiveryWreckVehicle::Wanted(const Load& load) const
{
    return load.target.livery == target_.livery && (!load.full || WantsFullWreck(target_.distance, true));
}

void LiveryWreckVehicle::Step(Renderer* r, const Target& target, const SharedEnvCubemap* env)
{
    if (!open_ || (target.livery < 0 && target_.livery < 0 && phase_ == Phase::Idle))
        return;
    const uint64_t start = platform::GetProcessTimeMicros();
    if (target.livery != target_.livery)
    {
        Release(r, &full_);
        Release(r, &far_);
    }
    target_ = target;
    if ((full_.ready || full_.refused) && !WantsFullWreck(target_.distance, true))
        Release(r, &full_);

    if (phase_ == Phase::Reading)
    {
        if (!job_.TakeResult(false))
            return;
        Part& part = load_.full ? full_ : far_;
        phase_ = Phase::Idle;
        longestStep_ = 0u;
        if (Wanted(load_) && load_.ok)
            phase_ = Phase::Textures;
        else
        {
            if (Wanted(load_))
                Refuse(&part, "not read");
            load_ = Load();
        }
    }
    else if (phase_ == Phase::Textures)
    {
        Part& part = load_.full ? full_ : far_;
        if (!Wanted(load_))
        {
            Release(r, &part);
            load_ = Load();
            phase_ = Phase::Idle;
        }
        else if (UploadSceneBitmaps(&load_.scene, &part.slot.gpu, part.slot.handleBase, kTexturesPerStep))
            Finish(r, env);
        longestStep_ = std::max(longestStep_, static_cast<uint32_t>(platform::GetProcessTimeMicros() - start));
    }
    else if (target_.livery >= 0)
    {
        const bool far = !far_.ready && !far_.refused;
        const bool full = !far && !full_.ready && !full_.refused && WantsFullWreck(target_.distance, false);
        if (!far && !full)
            return;
        Part& part = far ? far_ : full_;
        const uint32_t bytes = far ? kFarBytes : kFullBytes;
        if (!HeapHasRoom(2u * bytes, "wreck") || !GpuHasRoom(bytes))
        {
            Refuse(&part, "no room");
            return;
        }
        load_ = Load();
        load_.target = target_;
        load_.full = full;
        phase_ = Phase::Reading;
        job_.Start();
    }
}

void LiveryWreckVehicle::Finish(Renderer* r, const SharedEnvCubemap* env)
{
    const uint64_t start = platform::GetProcessTimeMicros();
    phase_ = Phase::Idle;
    Part& part = load_.full ? full_ : far_;
    GxmPlayerVehicleSlot& slot = part.slot;
    uint32_t meshBytes = 0u;
    ComputeDpcSceneMemoryFootprint(load_.scene, &meshBytes, nullptr);
    const uint32_t textureBytes = slot.gpu.bitmapBytes;
    slot.scene = std::move(load_.scene);
    slot.catalog = std::move(load_.catalog);
    if (!UploadVehicleSlot(r, &slot, env))
    {
        ReleasePlayerVehicleSlot(r, &slot);
        Refuse(&part, "no buffers");
    }
    else
    {
        slot.loadedGlobalIdx = load_.target.vehicle;
        slot.loadedLivery = load_.target.liverySet;
        slot.loose = load_.damage.loose;
        const size_t bytes = load_.damage.offsets.size() * sizeof(float);
        VertexBuffer* const dents = slot.dentBuffers[slot.dentShown]; // new: no picture reads it yet
        if (void* to = load_.damage.dented && dents ? gxm::LockVertexBuffer(dents, 0, 0, 0) : nullptr)
        {
            std::memcpy(to, load_.damage.offsets.data(), bytes);
            gxm::UnlockVertexBuffer(dents);
            slot.dents.any = true;
            slot.dents.moved = std::move(load_.damage.moved);
        }
        part.state = load_.state;
        part.ready = true;
        uint32_t off = 0u, hanging = 0u;
        for (const LoosePartState& p : slot.loose.parts)
        {
            off += p.mode == LoosePartState::kOff;
            hanging += p.mode == LoosePartState::kLoose;
        }
        FUELGX_LOG("[wreck] livery %d: %s model of vehicle %u at %.1f %.1f %.1f, %.0f m away, %u KiB meshes, %u KiB textures, %u groups, dents %d, "
                   "%u parts off, %u hanging; read beside in %u ms, longest step %u us\n",
                   static_cast<int>(load_.target.livery), load_.full ? "full" : "simple", static_cast<unsigned>(load_.target.vehicle),
                   static_cast<double>(part.state.position.x), static_cast<double>(part.state.position.y),
                   static_cast<double>(part.state.position.z), static_cast<double>(target_.distance), static_cast<unsigned>(meshBytes >> 10), static_cast<unsigned>(textureBytes >> 10),
                   static_cast<unsigned>(slot.gpu.submeshes.size()), slot.dents.any ? 1 : 0, static_cast<unsigned>(off),
                   static_cast<unsigned>(hanging), static_cast<unsigned>(load_.micros / 1000u),
                   static_cast<unsigned>(std::max(longestStep_, static_cast<uint32_t>(platform::GetProcessTimeMicros() - start))));
    }
    load_ = Load();
}

void LiveryWreckVehicle::Close(Renderer* r)
{
    job_.Stop();
    open_ = false;
    phase_ = Phase::Idle;
    target_ = Target();
    Release(r, &full_);
    Release(r, &far_);
    load_ = Load();
}

bool LiveryWreckVehicle::Box(uint32_t livery, Vec3f* lo, Vec3f* hi) const
{
    const Part& part = full_.ready ? full_ : far_;
    if (target_.livery != static_cast<int32_t>(livery) || !part.ready)
        return false;
    const VehicleModel& model = part.slot.catalog.vehicles[0];
    *lo = model.bboxMin;
    *hi = model.bboxMax;
    lo->y += model.groundClearanceOffsetY;
    hi->y += model.groundClearanceOffsetY;
    return true;
}

uint32_t LiveryWreckVehicle::Draw(Renderer* r, const Vec3f& eye, bool receiveShadows) const
{
    const float x = eye.x - target_.at.x, y = eye.y - target_.at.y, z = eye.z - target_.at.z;
    const bool close = x * x + y * y + z * z < kWreckFullDrawMeters * kWreckFullDrawMeters;
    const Part& part = full_.ready && (close || !far_.ready) ? full_ : far_;
    if (!part.ready)
        return 0u;
    const bool lamps = VehicleHeadlights();
    SetVehicleHeadlights(false);
    uint32_t drawn = 0u;
    EnqueuePlayerVehicleSlotDraws(r, part.slot, part.state, nullptr, &drawn, 0u, receiveShadows && close);
    SetVehicleHeadlights(lamps);
    return drawn;
}

uint32_t LiveryWreckVehicle::DrawShadow(Renderer* r, const EngineMaterial* fallback) const
{
    uint32_t drawn = 0u;
    if (far_.ready)
        EnqueuePlayerVehicleSlotDraws(r, far_.slot, far_.state, fallback, &drawn, 0u, false, true);
    return drawn;
}

#endif // __vita__

} // namespace fuelgx
