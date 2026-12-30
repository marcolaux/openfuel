#include "fuelgx/loose_objects.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fuelgx/ai_traffic.h"
#include "fuelgx/physic_collision.h"
#include "fuelgx/tornado.h"
#include "fuelgx/vehicle_specs.h"
#include "fuelgx/world_streaming.h"

namespace fuelgx
{

namespace
{

constexpr uint32_t kSolidShape = 2u;
constexpr size_t kMaxBodies = 160u;       // Memory: 3 KiB each
constexpr size_t kMaxStepped = 32u;       // Per frame
constexpr uint32_t kIdleFrames = 120u;    // Untouched objects are forgotten when nothing was near for so long
constexpr float kForgetMeters = 500.0f;   // Pieces only (0x00531660)
constexpr float kFallenMeters = 500.0f;   // Below the vehicles (0x00531710)
// A piece that gets no farther than this in the time creeps or trembles (LayDownCreeping)
constexpr float kCreepSec = 3.0f, kCreepMeters = 0.3f, kCreepHalfTurnCos = 0.98877f; // 0.3 rad
constexpr float kCreepUnrest = 2.0f;
// The same with SetRetailLooseSaving. `unrest` takes seconds to fade after a hard hit, so only the way counts and the speed now.
constexpr float kStillSec = 0.5f, kStillMeters = 0.1f, kStillHalfTurnCos = 0.9992f; // 0.08 rad
constexpr float kStillSpeed = 0.3f;
// One that slept gets up with all that touch it, as its support may be gone. In this time it would have fallen 0.2 m.
constexpr float kWokenSec = 0.2f, kWokenMeters = 0.02f, kWokenHalfTurnCos = 0.99995f; // 0.02 rad
constexpr int kBreakIdBase = kObstacleWorld + 0x10000;
constexpr int kBodyIdBase = kObstacleWorld + 0x20000;

Vec3f At(const float (&v)[3])
{
    return {v[0], v[1], v[2]};
}

float DistanceSquared(const Vec3f& a, const Vec3f& b)
{
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z;
}

float Speed(const RetailVehicleDynamics& d)
{
    return std::sqrt(d.velocity[0] * d.velocity[0] + d.velocity[1] * d.velocity[1] + d.velocity[2] * d.velocity[2]);
}

// Rows are the images of the axes
void RowsOf(const float (&q)[4], float (&rows)[3][3])
{
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float r[3][3] = {{1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y + w * z), 2.0f * (x * z - w * y)},
                           {2.0f * (x * y - w * z), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z + w * x)},
                           {2.0f * (x * z + w * y), 2.0f * (y * z - w * x), 1.0f - 2.0f * (x * x + y * y)}};
    memcpy(rows, r, sizeof(r));
}

void QuaternionOf(const float (&r)[3][3], float (&q)[4])
{
    const float trace = r[0][0] + r[1][1] + r[2][2];
    if (trace > 0.0f)
    {
        const float s = 2.0f * std::sqrt(trace + 1.0f);
        q[0] = (r[1][2] - r[2][1]) / s;
        q[1] = (r[2][0] - r[0][2]) / s;
        q[2] = (r[0][1] - r[1][0]) / s;
        q[3] = 0.25f * s;
        return;
    }
    const int i = r[0][0] > r[1][1] ? (r[0][0] > r[2][2] ? 0 : 2) : (r[1][1] > r[2][2] ? 1 : 2);
    const int j = (i + 1) % 3, k = (i + 2) % 3;
    const float s = 2.0f * std::sqrt(std::max(0.0f, 1.0f + r[i][i] - r[j][j] - r[k][k]));
    q[i] = 0.25f * s;
    q[j] = (r[i][j] + r[j][i]) / s;
    q[k] = (r[i][k] + r[k][i]) / s;
    q[3] = (r[j][k] - r[k][j]) / s;
}

} // namespace

bool MakeLooseShape(const DpcLod& lod, float scale, RetailLooseShape* out)
{
    *out = RetailLooseShape();
    out->density = lod.density;
    for (const DpcCollisionBox& box : lod.collisionBoxes)
    {
        if ((box.flags & kSolidShape) == 0u || out->boxCount == RetailLooseShape::kMaxBoxes)
            continue;
        RetailLooseShape::Box& to = out->boxes[out->boxCount++];
        for (int r = 0; r < 3; ++r)
        {
            to.centre[r] = box.rows[r][3] * scale;
            to.half[r] = box.half[r] * scale;
            std::copy(box.rows[r], box.rows[r] + 3, to.axis[r]);
        }
    }
    for (const DpcCollisionSphere& sphere : lod.collisionSpheres)
    {
        if ((sphere.flags & kSolidShape) == 0u || out->sphereCount == RetailLooseShape::kMaxSpheres)
            continue;
        RetailLooseShape::Sphere& to = out->spheres[out->sphereCount++];
        to.centre[0] = sphere.center.x * scale;
        to.centre[1] = sphere.center.y * scale;
        to.centre[2] = sphere.center.z * scale;
        to.radius = sphere.radius * scale;
    }
    return FinishRetailLooseShape(out);
}

const RetailLooseShape* LooseObjects::ShapeOf(const DpcLod& lod, float scale)
{
    uint32_t bits;
    memcpy(&bits, &scale, sizeof(bits));
    std::unique_ptr<RetailLooseShape>& shape = shapes_[(static_cast<uint64_t>(lod.linkId) << 32) | bits];
    if (!shape)
    {
        shape.reset(new RetailLooseShape());
        if (!MakeLooseShape(lod, scale, shape.get()))
            shape->mass = 0.0f;
    }
    return shape->mass > 0.0f ? shape.get() : nullptr;
}

LooseObjects::Body* LooseObjects::Add(const DpcLod& lod, uint32_t node, const Mat4& world, bool spawned)
{
    if (bodies_.size() >= kMaxBodies)
        return nullptr;
    float rows[3][3];
    float scale = 1.0f;
    for (int r = 0; r < 3; ++r)
    {
        const float* row = world.m + 4 * r;
        const float length = std::sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);
        if (!(length > 1.0e-6f))
            return nullptr;
        if (r == 0 && std::fabs(length - 1.0f) > 1.0e-3f)
            scale = length;
        for (int k = 0; k < 3; ++k)
            rows[r][k] = row[k] / length;
    }
    const RetailLooseShape* shape = ShapeOf(lod, scale);
    if (!shape)
        return nullptr;
    if (spare_.empty())
        bodies_.emplace_back(new Body());
    else
    {
        bodies_.push_back(std::move(spare_.back()));
        spare_.pop_back();
        *bodies_.back() = Body();
    }
    Body& body = *bodies_.back();
    body.node = node;
    body.lod = lod.linkId;
    body.scale = scale;
    body.serial = ++serial_;
    body.sounds[0] = lod.hitSoundLinkIds[0];
    body.sounds[1] = lod.hitSoundLinkIds[1];
    body.setup.loose = shape;
    std::copy(world.m + 12, world.m + 15, body.place);
    QuaternionOf(rows, body.orientation);
    InitRetailLoose(&body.state, *shape, body.place, body.orientation, spawned);
    if (node != 0u)
        nodes_.insert(node);
    return &body;
}

int LooseObjects::BreakId(uint32_t nodeLinkId)
{
    const auto it = std::find(breakable_.begin(), breakable_.end(), nodeLinkId);
    const int index = static_cast<int>(it - breakable_.begin());
    if (it == breakable_.end())
        breakable_.push_back(nodeLinkId);
    return kBreakIdBase + index;
}

void LooseObjects::Gather(const Usa1SectorStreamer& streamer, const PhysicWorldIndex& world, TerrainSampleFn terrainFn,
                          void* terrainUser, const RetailSurfaceSource* surfaces, float dt, VehicleStepBatch* batch)
{
    struct Reach
    {
        Vec3f centre;
        float radius;
    };
    static std::vector<Reach> movers;
    static std::vector<uint32_t> near;
    static std::vector<uint8_t> chosen;
    if (chosen.capacity() == 0u) // Once, so that nothing takes memory while playing
    {
        movers.reserve(64u);
        near.reserve(1024u);
        chosen.reserve(kMaxBodies);
    }
    if (bodies_.capacity() == 0u)
    {
        bodies_.reserve(kMaxBodies);
        moved_.pieces.reserve(kMaxBodies);
        breakable_.reserve(256u);
        vehicles_.reserve(16u);
        hits_.reserve(kMaxHits);
        touched_.reserve(kMaxBodies);
    }
    dt_ = dt;
    movers.clear();
    breakable_.clear();
    batch->Vehicles(&vehicles_);
    // As far as StepRetailVehicles puts two together
    const auto addMover = [&](const RetailVehicleDynamics& d)
    { movers.push_back({At(d.position), d.boundingRadius + Speed(d) * dt + 1.0f}); };
    chosen.assign(bodies_.size(), 0u);
    stepped_ = 0u;
    const auto choose = [&](size_t index)
    {
        Body& body = *bodies_[index];
        if (chosen[index] || stepped_ >= kMaxStepped)
            return;
        chosen[index] = 1u;
        ++stepped_;
        body.idle = 0u;
        batch->AddLoose(kBodyIdBase + static_cast<int>(index), &body.state, &body.setup, terrainFn, terrainUser, surfaces);
        if (body.state.frozen < 0.0f)
            addMover(body.state);
    };

    for (const RetailVehicleDynamics* vehicle : vehicles_)
        if (vehicle->ready)
            addMover(*vehicle);
    // What the tornado reaches does not sleep
    if (const RetailStorm* storm = surfaces ? surfaces->storm : nullptr)
        for (const std::unique_ptr<Body>& body : bodies_)
        {
            const RetailVehicleDynamics& d = body->state;
            const float x = d.position[0] - storm->at[0], z = d.position[2] - storm->at[2], reach = storm->radius + d.boundingRadius;
            if (d.frozen < 0.0f && x * x + z * z < reach * reach)
                body->state.restTime = 0.0f;
        }
    for (size_t i = 0u; i < bodies_.size(); ++i)
        if (bodies_[i]->state.frozen < 0.0f && !RetailLooseSleeps(bodies_[i]->state))
            choose(i);
    for (size_t m = 0u; m < movers.size(); ++m)
    {
        const Reach mover = movers[m];
        QueryWorldCollidersNear(world, mover.centre.x, mover.centre.z, mover.radius, &near);
        for (const uint32_t index : near)
        {
            const OrientedBox3D& shape = world.colliders[index];
            const float reach = mover.radius + shape.boundingRadius;
            if (shape.prop != PropKind::Loose || IsBody(shape.sourceNodeLinkId) ||
                DistanceSquared(shape.center, mover.centre) > reach * reach)
                continue;
            const WorldNode* node = nullptr;
            const DpcLod* lod = nullptr;
            if (streamer.FindObject(shape.sourceNodeLinkId, &node, &lod) && Add(*lod, node->linkId, node->worldMatrix, false))
                chosen.push_back(0u);
        }
        for (size_t i = 0u; i < bodies_.size(); ++i)
        {
            const RetailVehicleDynamics& d = bodies_[i]->state;
            const float reach = mover.radius + d.boundingRadius;
            if (!chosen[i] && DistanceSquared(At(d.position), mover.centre) < reach * reach)
                choose(i);
        }
    }
}

void LooseObjects::Break(const Usa1SectorStreamer& streamer, uint32_t nodeLinkId, PhysicWorldIndex* world)
{
    const MovedObjects::Pose* known = moved_.Find(nodeLinkId);
    const WorldNode* node = nullptr;
    const DpcLod* lod = nullptr;
    if ((known && known->gone) || !streamer.FindObject(nodeLinkId, &node, &lod))
        return;
    // The pieces stand where the object stood until something touches them (0x00515CC0)
    for (const uint32_t link : lod->pieceLinkIds)
        if (const DpcLod* piece = streamer.FindLod(link))
            Add(*piece, 0u, node->worldMatrix, true);
    MovedObjects::Pose gone = {};
    gone.gone = true;
    moved_.Add(nodeLinkId, gone);
    SetNodeGone(world, nodeLinkId, true);
    touched_.push_back({nodeLinkId, {node->worldMatrix.m[12], node->worldMatrix.m[13], node->worldMatrix.m[14]}});
    ++broken_;
}

void LooseObjects::Forget(size_t index)
{
    std::unique_ptr<Body> gone = std::move(bodies_[index]);
    bodies_[index] = std::move(bodies_.back());
    bodies_.pop_back();
    if (spare_.size() < std::min(spare_.capacity(), kMaxSpare))
        spare_.push_back(std::move(gone));
}

void LooseObjects::Prepare(const Usa1SectorStreamer& streamer, const uint32_t* lodLinkIds, uint32_t count)
{
    for (uint32_t i = 0u; i < count; ++i)
        if (const DpcLod* lod = streamer.FindLod(lodLinkIds[i]))
            ShapeOf(*lod, 1.0f);
    near_.reserve(1024u);
    spare_.reserve(kMaxSpare);
    while (spare_.size() < kMaxSpare)
        spare_.emplace_back(new Body());
}

bool LooseObjects::Throw(const Usa1SectorStreamer& streamer, uint32_t lodLinkId, const float at[3], const float turn[4],
                         const float velocity[3], const float spin[3], bool large)
{
    const DpcLod* lod = streamer.FindLod(lodLinkId);
    if (!lod)
        return false;
    float q[4], rows[3][3];
    std::copy(turn, turn + 4, q);
    RowsOf(q, rows);
    Mat4 world = Mat4();
    for (int r = 0; r < 3; ++r)
        std::copy(rows[r], rows[r] + 3, world.m + 4 * r);
    std::copy(at, at + 3, world.m + 12);
    world.m[15] = 1.0f;
    Body* const body = Add(*lod, 0u, world, true);
    if (!body)
        return false;
    body->state.frozen = -1.0f;
    body->state.stormProof = body->thrown = true;
    body->large = large;
    std::copy(velocity, velocity + 3, body->state.velocity);
    std::copy(velocity, velocity + 3, body->before);
    std::copy(spin, spin + 3, body->state.angularVelocity);
    return true;
}

uint32_t LooseObjects::thrownCount() const
{
    uint32_t count = 0u;
    for (const std::unique_ptr<Body>& body : bodies_)
        count += body->thrown ? 1u : 0u;
    return count;
}

bool LooseObjects::BreakWithin(const Usa1SectorStreamer& streamer, const Vec3f& foot, float radius, uint32_t mostBodies,
                               PhysicWorldIndex* world)
{
    if (bodies_.size() >= std::min<size_t>(mostBodies, kMaxBodies))
        return false;
    QueryWorldCollidersNear(*world, foot.x, foot.z, radius, &near_);
    for (const uint32_t index : near_)
    {
        const OrientedBox3D& shape = world->colliders[index];
        if (shape.prop != PropKind::Breaks || DistanceSquared(shape.center, foot) > radius * radius)
            continue;
        const uint32_t before = broken_;
        Break(streamer, shape.sourceNodeLinkId, world);
        if (broken_ == before)
            continue;
        RefreshMoved(world);
        return true;
    }
    return false;
}

// 0x00531710: a hit of more than 1 m/s is heard, and then the object rests. What it gathers meanwhile is heard after.
void LooseObjects::SoundHit(Body* body)
{
    // What the tornado throws sounds on the ground too, by the speed at which it closes in (0x005341B0). The step does not
    // tell that speed: it is the velocity before against the push, which is what the velocity changed by beyond falling. The
    // change itself would be too small, as a corner that hits first turns the piece instead of stopping it.
    if (body->thrown)
    {
        const float* const v = body->state.velocity;
        const float* const b = body->before;
        const float x = v[0] - b[0], y = v[1] - b[1] + 9.81f * dt_, z = v[2] - b[2];
        const float push = std::sqrt(x * x + y * y + z * z);
        if (push > 0.5f)
            body->state.hitSpeed = std::max(body->state.hitSpeed, -(b[0] * x + b[1] * y + b[2] * z) / push);
        std::copy(v, v + 3, body->before);
    }
    if (body->quiet > 0.0f)
    {
        body->quiet -= dt_;
        return;
    }
    const float speed = body->state.hitSpeed;
    if (speed <= kLooseHitSpeed)
        return;
    body->state.hitSpeed = 0.0f;
    body->quiet = kLooseHitRestSec;
    // The two keys the other way round for thrown ones
    const uint32_t sound = body->sounds[(speed > kLooseHardHitSpeed) != body->thrown ? 1 : 0];
    if (sound == 0u || hits_.size() >= kMaxHits)
        return;
    LooseHit hit;
    hit.object = body->serial;
    hit.soundLinkId = sound;
    std::copy(body->state.position, body->state.position + 3, hit.at);
    hit.speed = speed;
    hit.scale = body->scale;
    hit.thrown = body->thrown;
    hits_.push_back(hit);
}

// Pieces that lie on one another tremble or creep for minutes just above the rest limit of the original (0x0070B5D0), which has
// no remedy for it. Not from the original: whoever gets nowhere for 3 s sleeps, until something touches it.
void LooseObjects::LayDownCreeping(Body* body)
{
    RetailVehicleDynamics& d = body->state;
    if (body->idle != 0u || body->thrown || d.frozen >= 0.0f || RetailLooseSleeps(d))
    {
        body->creep.time = body->still.time = 0.0f;
        body->slept = d.frozen < 0.0f;
        return;
    }
    // Whether it has got no farther than that within `sec`; every `sec` it is looked at anew
    const auto stays = [&](Stay* at, float sec, float meters, float halfTurnCos)
    {
        bool stayed = false;
        if (at->time > 0.0f)
        {
            at->time += dt_;
            if (at->time < sec)
                return false;
            float turn = 0.0f;
            for (int k = 0; k < 4; ++k)
                turn += at->turn[k] * d.orientation[k];
            stayed = DistanceSquared(At(d.position), At(at->from)) < meters * meters && std::fabs(turn) > halfTurnCos;
        }
        at->time = dt_;
        std::copy(d.position, d.position + 3, at->from);
        std::copy(d.orientation, d.orientation + 4, at->turn);
        return stayed;
    };
    bool asleep = stays(&body->creep, kCreepSec, kCreepMeters, kCreepHalfTurnCos) && d.unrest < kCreepUnrest;
    if (RetailLooseSaving())
    {
        const bool woken = body->slept;
        const bool first = body->still.time <= 0.0f;
        const bool still = woken ? stays(&body->still, kWokenSec, kWokenMeters, kWokenHalfTurnCos)
                                 : stays(&body->still, kStillSec, kStillMeters, kStillHalfTurnCos);
        if (woken && !first && body->still.time <= dt_) // the short span is over
            body->slept = false;
        asleep = (still && Speed(d) < kStillSpeed) || asleep;
    }
    if (!asleep)
        return;
    d.restTime = 2.0f;
    body->creep.time = body->still.time = 0.0f;
}

void LooseObjects::Finish(const Usa1SectorStreamer& streamer, const Vec3f& eye, PhysicWorldIndex* world)
{
    static std::vector<uint32_t> hit;
    if (hit.capacity() == 0u)
        hit.reserve(64u);
    hit.clear();
    const auto note = [&](const RetailVehicleDynamics& d)
    {
        for (int i = 0; i < d.brokenCount; ++i)
        {
            const int index = d.broken[i] - kBreakIdBase;
            if (index >= 0 && index < static_cast<int>(breakable_.size()))
                hit.push_back(breakable_[static_cast<size_t>(index)]);
        }
    };
    for (const RetailVehicleDynamics* vehicle : vehicles_)
        note(*vehicle);
    for (const std::unique_ptr<Body>& body : bodies_)
        if (body->idle == 0u)
            note(body->state);
    for (const uint32_t node : hit)
        Break(streamer, node, world);

    for (size_t i = 0u; i < bodies_.size();)
    {
        Body& body = *bodies_[i];
        const float* at = body.state.position;
        SoundHit(&body);
        LayDownCreeping(&body);
        ++body.idle;
        bool forget = false;
        if (body.node == 0u)
        {
            const float x = at[0] - eye.x, y = at[1] - eye.y, z = at[2] - eye.z;
            const float square = x * x + y * y + z * z;
            forget = square > kForgetMeters * kForgetMeters;
            if (body.thrown)
            {
                const float before = body.age;
                body.age += dt_;
                if (std::floor(before) != std::floor(body.age))
                    body.life = tornado::WreckageLife(body.life, body.large, std::sqrt(square));
                forget = forget || body.age > body.life;
            }
        }
        else if (body.state.frozen > 0.0f)
        {
            forget = body.idle > kIdleFrames;
        }
        else if (at[1] < body.place[1] - kFallenMeters)
        {
            InitRetailLoose(&body.state, *body.setup.loose, body.place, body.orientation, false);
            body.quiet = 0.0f;
            SetNodeGone(world, body.node, false);
            moved_.nodes.erase(body.node);
        }
        if (!forget)
        {
            ++i;
            continue;
        }
        if (body.node != 0u)
            nodes_.erase(body.node);
        Forget(i);
    }
    RefreshMoved(world);
}

void LooseObjects::RefreshMoved(PhysicWorldIndex* world)
{
    moved_.pieces.clear();
    for (const std::unique_ptr<Body>& body : bodies_)
    {
        const RetailVehicleDynamics& d = body->state;
        if (body->node != 0u && d.frozen > 0.0f)
            continue;
        const bool isNew = body->node != 0u && !moved_.Find(body->node);
        if (body->node != 0u && !isNew && body->idle > 1u)
            continue; // Has not been moved
        float origin[3], rows[3][3];
        RetailVehicleOrigin(d, origin);
        RowsOf(d.orientation, rows);
        if (body->node == 0u)
        {
            MovedObjects::Piece piece;
            piece.lodLinkId = body->lod;
            piece.scale = body->scale;
            piece.flies = body->thrown;
            piece.world = Mat4();
            piece.world.m[15] = 1.0f;
            for (int r = 0; r < 3; ++r)
                for (int k = 0; k < 3; ++k)
                    piece.world.m[4 * r + k] = rows[r][k] * body->scale;
            std::copy(origin, origin + 3, piece.world.m + 12);
            moved_.pieces.push_back(piece);
            continue;
        }
        float before[3][3];
        RowsOf(body->orientation, before);
        MovedObjects::Pose pose = {};
        pose.from = At(body->place);
        pose.to = At(origin);
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 3; ++k)
                pose.turn[r][k] = before[0][r] * rows[0][k] + before[1][r] * rows[1][k] + before[2][r] * rows[2][k];
        moved_.Add(body->node, pose);
        if (isNew)
        {
            SetNodeGone(world, body->node, true);
            touched_.push_back({body->node, pose.from});
        }
    }
}

bool LooseObjects::Touches(const Vec3f& centre, float radius) const
{
    for (const std::unique_ptr<Body>& body : bodies_)
    {
        const RetailVehicleDynamics& d = body->state;
        const float reach = radius + d.boundingRadius;
        if (DistanceSquared(At(d.position), centre) > reach * reach)
            continue;
        float origin[3], rows[3][3];
        RetailVehicleOrigin(d, origin);
        RowsOf(d.orientation, rows);
        const auto turn = [&rows](const float v[3], float out[3])
        {
            for (int k = 0; k < 3; ++k)
                out[k] = v[0] * rows[0][k] + v[1] * rows[1][k] + v[2] * rows[2][k];
        };
        const RetailLooseShape& shape = *body->setup.loose;
        for (int i = 0; i < shape.boxCount; ++i)
        {
            const RetailLooseShape::Box& box = shape.boxes[i];
            float middle[3], axis[3][3];
            turn(box.centre, middle);
            for (int k = 0; k < 3; ++k)
            {
                middle[k] += origin[k];
                turn(box.axis[k], axis[k]);
            }
            if (SphereTouchesBox(centre, radius, middle, axis, box.half))
                return true;
        }
        for (int i = 0; i < shape.sphereCount; ++i)
        {
            float middle[3];
            turn(shape.spheres[i].centre, middle);
            const float touch = radius + shape.spheres[i].radius;
            if (DistanceSquared({middle[0] + origin[0], middle[1] + origin[1], middle[2] + origin[2]}, centre) < touch * touch)
                return true;
        }
    }
    return false;
}

void LooseObjects::Apply(PhysicWorldIndex* world) const
{
    for (const auto& entry : moved_.nodes)
        SetNodeGone(world, entry.first, true);
}

void LooseObjects::Remove(uint32_t nodeLinkId, PhysicWorldIndex* world)
{
    if (nodes_.erase(nodeLinkId) != 0u)
        for (size_t i = bodies_.size(); i-- > 0u;)
            if (bodies_[i]->node == nodeLinkId)
                Forget(i);
    MovedObjects::Pose pose = {};
    pose.gone = true;
    moved_.Add(nodeLinkId, pose);
    SetNodeGone(world, nodeLinkId, true);
}

void LooseObjects::Restore(uint32_t nodeLinkId, PhysicWorldIndex* world)
{
    if (nodes_.erase(nodeLinkId) != 0u)
        for (size_t i = bodies_.size(); i-- > 0u;)
            if (bodies_[i]->node == nodeLinkId)
                Forget(i);
    if (moved_.nodes.erase(nodeLinkId) != 0u)
        SetNodeGone(world, nodeLinkId, false);
}

void LooseObjects::Reset(PhysicWorldIndex* world)
{
    for (const auto& entry : moved_.nodes)
        SetNodeGone(world, entry.first, false);
    bodies_.clear();
    nodes_.clear();
    breakable_.clear();
    vehicles_.clear();
    hits_.clear();
    moved_.Clear();
    stepped_ = broken_ = 0u;
}

constexpr size_t kMaxObstacleFaces = 4096u; // The densest props have 1,900 within reach

int CollectWorldObstacles(const PhysicWorldIndex& world, LooseObjects* loose, const Vec3f& centre, float radius, RetailObstacle* out,
                          int count, int maxObstacles)
{
    static std::vector<uint32_t> near;
    static std::vector<WorldTriangle> found(kMaxObstacleFaces);
    static std::vector<RetailTriangle> faces(kMaxObstacleFaces);
    size_t faceCount = 0u;
    QueryWorldCollidersNear(world, centre.x, centre.z, radius, &near);
    for (uint32_t index : near)
    {
        if (count >= maxObstacles)
            break;
        const OrientedBox3D& box = world.colliders[index];
        const float reach = radius + box.boundingRadius;
        if ((box.isTriggerOrVolume && box.mesh < 0) || DistanceSquared(box.center, centre) > reach * reach)
            continue;
        if (box.prop == PropKind::Loose && loose->IsBody(box.sourceNodeLinkId))
            continue;
        RetailObstacle& o = out[count];
        o = RetailObstacle();
        o.breaks = box.prop == PropKind::Breaks;
        o.id = o.breaks ? loose->BreakId(box.sourceNodeLinkId) : kObstacleWorld + count;
        if (box.mesh >= 0)
        {
            const uint32_t n = CollectWorldTriangles(world, index, centre, radius, found.data(),
                                                     static_cast<uint32_t>(kMaxObstacleFaces - faceCount));
            if (n == 0u)
                continue;
            o.shape = RetailShape::kFaces;
            o.faces = faces.data() + faceCount;
            o.faceCount = static_cast<int>(n);
            for (uint32_t i = 0u; i < n; ++i)
                faces[faceCount++] = {{found[i].a.x, found[i].a.y, found[i].a.z},
                                      {found[i].b.x, found[i].b.y, found[i].b.z},
                                      {found[i].c.x, found[i].c.y, found[i].c.z}};
            ++count;
            continue;
        }
        const float middle[3] = {box.center.x, box.center.y, box.center.z};
        const float half[3] = {box.halfExtents.x, box.halfExtents.y, box.halfExtents.z};
        std::copy(middle, middle + 3, o.centre);
        std::copy(half, half + 3, o.half);
        if (box.isSphere)
            o.shape = RetailShape::kSphere;
        for (int k = 0; k < 3; ++k)
        {
            const float axis[3] = {box.axes[k].x, box.axes[k].y, box.axes[k].z};
            std::copy(axis, axis + 3, o.axis[k]);
        }
        ++count;
    }
    return count;
}

} // namespace fuelgx
