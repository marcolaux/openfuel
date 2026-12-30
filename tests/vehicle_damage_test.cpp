// Host test of src/vehicle_damage.cpp: when a vehicle smokes and which ones do, where a hit dents the body and how the
// shape comes back after a repair. Synthetic vehicle, no game data.
#include <cmath>
#include <cstdio>
#include <vector>

#include "fuelgx/vehicle_damage.h"

using namespace fuelgx;

namespace
{

int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
        }                                                                                                              \
    } while (0)

DamageSmokeWish Wish(uint32_t vehicle, uint32_t stage, float distance)
{
    DamageSmokeWish w;
    w.vehicle = vehicle;
    w.stage = stage;
    w.distance = distance;
    w.at = {static_cast<float>(vehicle), 0.0f, 0.0f};
    return w;
}

void TestSmoke()
{
    float damage[kDamageParts] = {};
    CHECK(DamageSmokeStage(damage) == 0u);
    damage[7] = 0.59f;
    CHECK(DamageSmokeStage(damage) == 0u);
    damage[7] = 0.6f;
    CHECK(DamageSmokeStage(damage) == 1u);
    damage[2] = 0.9f;
    CHECK(DamageSmokeStage(damage) == 2u);

    DamageSmokes s;
    DamageSmokeWish w[4] = {Wish(3u, 1u, 40.0f), Wish(5u, 1u, 10.0f), Wish(6u, 0u, 1.0f), Wish(7u, 2u, 90.0f)};
    AssignDamageSmokes(&s, w, 4u, 2u);
    CHECK(s.vehicle[0] == 5u && s.vehicle[1] == 3u && s.vehicle[2] == ~0u); // the nearest; without damage none
    w[3].distance = 1.0f;
    AssignDamageSmokes(&s, w, 4u, 2u);
    CHECK(s.vehicle[0] == 5u && s.vehicle[1] == 3u); // who smokes keeps on
    w[2] = Wish(0u, 2u, 5.0f);
    AssignDamageSmokes(&s, w, 4u, 2u);
    CHECK(s.vehicle[1] == 0u && s.stage[1] == 2u); // the player always
    AssignDamageSmokes(&s, w, 4u, 4u);
    CHECK(s.vehicle[0] == 5u && s.vehicle[1] == 0u && s.vehicle[2] == 7u && s.vehicle[3] == 3u);
    w[1].stage = 0u;
    AssignDamageSmokes(&s, w, 4u, 4u);
    CHECK(s.vehicle[0] == ~0u && s.stage[0] == 0u && s.vehicle[1] == 0u);
    AssignDamageSmokes(&s, w, 4u, 0u);
    for (uint32_t i = 0u; i < kMaxDamageSmokes; ++i)
        CHECK(s.vehicle[i] == ~0u && s.stage[i] == 0u);
}

constexpr Vec3f kCenter = {0.0f, 0.0f, 0.0f}, kHalf = {1.0f, 0.5f, 2.0f};

VehicleDentMesh MakeMesh()
{
    VehicleDentMesh mesh;
    // A point in the middle of the nose with two vertices, one at the tail, one in the middle
    const auto point = [&](float x, float y, float z, uint16_t first, uint16_t count) {
        VehicleDentMesh::Point p;
        p.at[0] = static_cast<int16_t>(x * 1024.0f);
        p.at[1] = static_cast<int16_t>(y * 1024.0f);
        p.at[2] = static_cast<int16_t>(z * 1024.0f);
        p.offset[2] = z > 0.0f ? -409 : 409;
        p.first = first;
        p.count = count;
        mesh.points.push_back(p);
    };
    point(0.0f, 0.0f, 1.9f, 0u, 2u);
    point(0.0f, 0.0f, -1.9f, 2u, 1u);
    point(0.0f, 0.0f, 0.0f, 3u, 1u);
    mesh.vertices = {4u, 1u, 0u, 2u};
    mesh.vertexCount = 5u;
    return mesh;
}

void TestDents()
{
    const VehicleDentMesh mesh = MakeMesh();
    const DamageBall front = MakeDamageBall(kCenter, kHalf, 1u, 0.5f);
    CHECK(front.center.z == 2.0f && front.center.x == 0.0f && front.radius == 0.5f); // half the width x damage
    const DamageBall corner = MakeDamageBall(kCenter, kHalf, 0u, 1.0f);
    CHECK(std::fabs(corner.radius - 1.5f) < 1.0e-6f && std::fabs(corner.center.x - 0.707f) < 1.0e-6f);

    VehicleDents d;
    std::vector<float> stream(15u, 0.0f);
    float damage[kDamageParts] = {};
    CHECK(!UpdateVehicleDents(mesh, kCenter, kHalf, damage, &d));
    damage[1] = 0.009f;
    CHECK(!UpdateVehicleDents(mesh, kCenter, kHalf, damage, &d)); // too little to see
    damage[1] = 0.05f;
    CHECK(!UpdateVehicleDents(mesh, kCenter, kHalf, damage, &d) && !d.any); // 5 cm do not reach the point
    damage[1] = 0.5f;
    CHECK(UpdateVehicleDents(mesh, kCenter, kHalf, damage, &d) && d.any);
    WriteVehicleDents(mesh, d, stream.data());
    CHECK(std::fabs(stream[4u * 3u + 2u] + 409.0f / 4096.0f) < 1.0e-6f && stream[1u * 3u + 2u] == stream[4u * 3u + 2u]);
    CHECK(stream[2] == 0.0f && stream[2u * 3u + 2u] == 0.0f && stream[3u * 3u + 2u] == 0.0f);
    CHECK(!UpdateVehicleDents(mesh, kCenter, kHalf, damage, &d));

    for (float& part : damage)
        part = 0.0f;
    CHECK(UpdateVehicleDents(mesh, kCenter, kHalf, damage, &d) && !d.any); // repaired
    WriteVehicleDents(mesh, d, stream.data()); // whatever the buffer showed before
    for (const float v : stream)
        CHECK(v == 0.0f);

    damage[1] = 0.5f;
    UpdateVehicleDents(mesh, kCenter, kHalf, damage, &d);
    ResetVehicleDents(&d);
    CHECK(!d.any && d.shown[1] == 0.0f && VehicleDentsAreOld(d, damage));
    WriteVehicleDents(mesh, d, stream.data()); // nothing worked out yet: nothing written
    CHECK(stream[4u * 3u + 2u] == 0.0f);
    CHECK(!UpdateVehicleDents(VehicleDentMesh(), kCenter, kHalf, damage, &d)); // a vehicle that cannot be dented
}

} // namespace

int main()
{
    TestSmoke();
    TestDents();
    std::printf("vehicle_damage_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures != 0;
}
