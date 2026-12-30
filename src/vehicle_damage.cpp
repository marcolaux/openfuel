#include "fuelgx/vehicle_damage.h"

#include <algorithm>
#include <cmath>

namespace fuelgx
{
namespace
{

constexpr float kDiagonal = 0.707f;
constexpr float kDirections[kDamageParts][3] = {{kDiagonal, 0, kDiagonal},   {0, 0, 1},  {-kDiagonal, 0, kDiagonal}, {-1, 0, 0},
                                                {-kDiagonal, 0, -kDiagonal}, {0, 0, -1}, {kDiagonal, 0, -kDiagonal}, {1, 0, 0},
                                                {0, 1, 0},                   {0, 0, 0}};
// Which half sizes of the body make the radius (0x00A060E8)
constexpr float kReach[kDamageParts][3] = {{1, 0, 1}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}, {1, 0, 1},
                                           {1, 0, 0}, {1, 0, 1}, {0, 0, 1}, {1, 0, 1}, {1, 0, 1}};

float SquaredDistance(const Vec3f& a, const Vec3f& b)
{
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z;
}

} // namespace

uint32_t DamageSmokeStage(const float (&damage)[kDamageParts])
{
    const float worst = *std::max_element(damage, damage + kDamageParts);
    return worst >= 0.85f ? 2u : worst >= 0.6f ? 1u : 0u;
}

void AssignDamageSmokes(DamageSmokes* s, const DamageSmokeWish* wishes, uint32_t count, uint32_t most)
{
    most = std::min(most, kMaxDamageSmokes);
    const auto wishOf = [&](uint32_t vehicle) -> const DamageSmokeWish* {
        for (uint32_t i = 0u; i < count; ++i)
            if (wishes[i].vehicle == vehicle && wishes[i].stage != 0u)
                return &wishes[i];
        return nullptr;
    };
    const auto give = [&](uint32_t slot, const DamageSmokeWish& w) {
        s->vehicle[slot] = w.vehicle;
        s->stage[slot] = w.stage;
        s->at[slot] = w.at;
    };
    for (uint32_t i = 0u; i < kMaxDamageSmokes; ++i)
    {
        const DamageSmokeWish* w = i < most && s->vehicle[i] != ~0u ? wishOf(s->vehicle[i]) : nullptr;
        if (w)
            give(i, *w);
        else
        {
            s->vehicle[i] = ~0u;
            s->stage[i] = 0u; // `at` stays: what is in the air is drawn from there
        }
    }
    const auto has = [&](uint32_t vehicle) {
        return std::find(s->vehicle, s->vehicle + kMaxDamageSmokes, vehicle) != s->vehicle + kMaxDamageSmokes;
    };
    if (const DamageSmokeWish* player = wishOf(0u))
        if (most != 0u && !has(0u))
        {
            uint32_t slot = 0u;
            while (slot + 1u < most && s->vehicle[slot] != ~0u)
                ++slot;
            give(slot, *player);
        }
    for (uint32_t i = 0u; i < most; ++i)
    {
        if (s->vehicle[i] != ~0u)
            continue;
        const DamageSmokeWish* best = nullptr;
        for (uint32_t k = 0u; k < count; ++k)
            if (wishes[k].stage != 0u && !has(wishes[k].vehicle) && (!best || wishes[k].distance < best->distance))
                best = &wishes[k];
        if (!best)
            break;
        give(i, *best);
    }
}

void ResetVehicleDents(VehicleDents* d)
{
    std::fill(d->shown, d->shown + kDamageParts, 0.0f);
    std::fill(d->moved.begin(), d->moved.end(), uint8_t{0});
    d->any = false;
}

bool VehicleDentsAreOld(const VehicleDents& d, const float (&damage)[kDamageParts])
{
    for (uint32_t i = 0u; i < kDamageParts; ++i)
        if (std::fabs(damage[i] - d.shown[i]) > 0.01f)
            return true;
    return false;
}

namespace
{
// Which points lie in any of the balls. True when one came in or went out.
bool MarkDents(const VehicleDentMesh& mesh, const DamageBall* balls, uint32_t count, std::vector<uint8_t>* moved, bool* any)
{
    if (moved->size() != mesh.points.size())
        moved->assign(mesh.points.size(), uint8_t{0});
    bool changed = false;
    for (size_t i = 0u; i < mesh.points.size(); ++i)
    {
        const VehicleDentMesh::Point& p = mesh.points[i];
        const Vec3f at = {p.at[0] / 1024.0f, p.at[1] / 1024.0f, p.at[2] / 1024.0f};
        bool hit = false;
        for (uint32_t b = 0u; b < count && !hit; ++b)
            hit = SquaredDistance(at, balls[b].center) < balls[b].radius * balls[b].radius;
        *any = *any || hit;
        changed = changed || hit != ((*moved)[i] != 0u);
        (*moved)[i] = hit;
    }
    return changed;
}

void WriteDents(const VehicleDentMesh& mesh, const std::vector<uint8_t>& moved, float* stream)
{
    for (size_t i = 0u; i < mesh.points.size() && i < moved.size(); ++i)
    {
        const VehicleDentMesh::Point& p = mesh.points[i];
        const float scale = moved[i] ? 1.0f / 4096.0f : 0.0f;
        const float offset[3] = {p.offset[0] * scale, p.offset[1] * scale, p.offset[2] * scale};
        for (uint32_t k = 0u; k < p.count; ++k)
            std::copy(offset, offset + 3, stream + mesh.vertices[p.first + k] * 3u);
    }
}
} // namespace

DamageBall MakeDamageBall(const Vec3f& c, const Vec3f& half, uint32_t part, float damage)
{
    const float* d = kDirections[part];
    const float* r = kReach[part];
    return {{c.x + d[0] * half.x, c.y + d[1] * half.y, c.z + d[2] * half.z},
            (r[0] * half.x + r[1] * half.y + r[2] * half.z) * damage / (r[0] + r[1] + r[2])};
}

bool DentPointsInBalls(const VehicleDentMesh& mesh, const DamageBall* balls, uint32_t count, std::vector<uint8_t>* moved,
                       float* stream)
{
    bool any = false;
    MarkDents(mesh, balls, count, moved, &any);
    WriteDents(mesh, *moved, stream);
    return any;
}

bool UpdateVehicleDents(const VehicleDentMesh& mesh, const Vec3f& bodyCenter, const Vec3f& bodyHalf,
                        const float (&damage)[kDamageParts], VehicleDents* d)
{
    if (!VehicleDentsAreOld(*d, damage))
        return false;
    std::copy(damage, damage + kDamageParts, d->shown);

    DamageBall balls[kDamageParts];
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < kDamageParts; ++i)
    {
        if (damage[i] <= 0.0f)
            continue;
        const DamageBall ball = MakeDamageBall(bodyCenter, bodyHalf, i, damage[i]);
        if (ball.radius <= 0.0f)
            continue;
        balls[count++] = ball;
    }

    d->any = false;
    return !mesh.points.empty() && MarkDents(mesh, balls, count, &d->moved, &d->any);
}

void WriteVehicleDents(const VehicleDentMesh& mesh, const VehicleDents& d, float* stream) { WriteDents(mesh, d.moved, stream); }

} // namespace fuelgx
