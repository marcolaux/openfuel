// Host test of src/livery_wreck.cpp: which wreck is in memory, how it stands, and what the ten blows leave. Synthetic vehicle.
#include <cmath>
#include <cstdio>

#include "fuelgx/livery_wreck.h"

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

void TestChoice()
{
    CHECK(ChooseLiveryWreck(nullptr, 0u, -1) == -1);
    CHECK(ChooseLiveryWreck(nullptr, 0u, 7) == -1);
    const WreckPlace far[] = {{7u, 550.0f}};
    CHECK(ChooseLiveryWreck(far, 1u, -1) == -1); // not yet
    CHECK(ChooseLiveryWreck(far, 1u, 7) == 7);   // still
    const WreckPlace gone[] = {{7u, 601.0f}};
    CHECK(ChooseLiveryWreck(gone, 1u, 7) == -1);
    const WreckPlace two[] = {{7u, 240.0f}, {9u, 200.0f}};
    CHECK(ChooseLiveryWreck(two, 2u, -1) == 9);
    CHECK(ChooseLiveryWreck(two, 2u, 7) == 7); // no back and forth between two
    const WreckPlace passed[] = {{7u, 260.0f}, {9u, 200.0f}};
    CHECK(ChooseLiveryWreck(passed, 2u, 7) == 9);
    CHECK(!WantsFullWreck(161.0f, false) && WantsFullWreck(159.0f, false));
    CHECK(WantsFullWreck(219.0f, true) && !WantsFullWreck(221.0f, true));
}

// "AddVehicleLivery ... 2" and "3" are LIVERY_03 and LIVERY_04 on the wreck; the player gets LIVERY_04 to 06 and 07 to 09.
void TestLivery()
{
    CHECK(WreckLivery(2u) == 2u && WreckLivery(3u) == 3u);
}

bool Near(const float* a, float x, float y, float z)
{
    return std::fabs(a[0] - x) < 1e-4f && std::fabs(a[1] - y) < 1e-4f && std::fabs(a[2] - z) < 1e-4f;
}

void TestStanding()
{
    VehicleModel model;
    model.groundClearanceOffsetY = 0.2f;
    for (const float yaw : {0.0f, 1.2f}) // the model's own axes have no heading, whichever way it looks at rest
    {
        model.forwardYawOffsetRad = yaw;
        const Mat4 m = BuildVehicleChassisWorldMatrix(model, LiveryWreckState(model, {10.0f, 5.0f, 20.0f}, {0.0f, 1.0f, 0.0f}));
        CHECK(Near(m.m, 1.0f, 0.0f, 0.0f) && Near(m.m + 4, 0.0f, 1.0f, 0.0f) && Near(m.m + 8, 0.0f, 0.0f, 1.0f));
        CHECK(Near(m.m + 12, 10.0f, 5.2f, 20.0f));
    }
    const Mat4 m = BuildVehicleChassisWorldMatrix(model, LiveryWreckState(model, {0.0f, 0.0f, 0.0f}, {0.6f, 0.8f, 0.0f}));
    CHECK(Near(m.m + 4, 0.6f, 0.8f, 0.0f) && Near(m.m, 0.8f, -0.6f, 0.0f) && Near(m.m + 8, 0.0f, 0.0f, 1.0f));
}

VehicleLoosePart Plate(float z)
{
    VehicleLoosePart p;
    p.rule.axes = 1u;
    p.rule.spring = 100.0f;
    p.rule.damping = 10.0f;
    p.pivot = {0.0f, 0.8f, z};
    p.rest = {0.0f, 0.5f, z};
    p.limit.axes[0] = {1.0f, 0.0f, 0.0f};
    p.limit.axes[1] = {0.0f, 1.0f, 0.0f};
    p.limit.axes[2] = {0.0f, 0.0f, 1.0f};
    p.limit.center = p.rest;
    p.limit.half = {0.1f, 0.1f, 0.3f};
    p.canBeHit = true;
    p.hit = p.limit;
    p.hit.center = {0.0f, 0.6f, z};
    p.hit.half = {0.3f, 0.2f, 0.02f};
    p.bodyCenter = p.hit.center;
    p.bodyHalf = p.hit.half;
    return p;
}

void TestSmash()
{
    VehicleModel model;
    VehicleDentMesh& mesh = model.rig.dents;
    mesh.vertexCount = 4u;
    const float z[3] = {0.0f, 2.5f, 2.7f}; // 1 m + 1.6 m is as far as the blows reach
    for (uint16_t i = 0u; i < 3u; ++i)
    {
        VehicleDentMesh::Point p;
        p.at[2] = static_cast<int16_t>(z[i] * 1024.0f);
        p.offset[0] = 4096;
        p.first = i;
        p.count = 1u;
        mesh.points.push_back(p);
        mesh.vertices.push_back(static_cast<uint16_t>(i + 1u));
    }
    model.rig.loose = {Plate(1.0f), Plate(2.4f), Plate(4.0f)};
    model.rig.loose[0].hit.half = {0.7f, 0.6f, 0.02f}; // as wide as a car: three blows fall close to it, over 30 in all
    const Vec3f at = {100.0f, 50.0f, -30.0f}, up = {0.28f, 0.96f, 0.0f};
    const VehicleState state = LiveryWreckState(model, at, up);
    WreckDamage d;
    SmashLiveryWreck(model, state, &d);
    CHECK(d.dented && d.offsets.size() == 12u && d.moved.size() == 3u);
    CHECK(d.offsets[0] == 0.0f && d.offsets[3] == 1.0f && d.offsets[6] == 1.0f && d.offsets[9] == 0.0f);
    CHECK(d.loose.parts[0].mode == LoosePartState::kOff);   // in the middle of a blow
    CHECK(d.loose.parts[1].mode == LoosePartState::kLoose); // reached by the edge of one
    CHECK(d.loose.parts[2].mode == LoosePartState::kFast);  // out of reach
    // What has come off lies on the ground, which leans too
    const LoosePartState& off = d.loose.parts[0];
    const Vec3f c = model.rig.loose[0].bodyCenter;
    float middle[3];
    for (int k = 0; k < 3; ++k)
        middle[k] = c.x * off.world.m[k] + c.y * off.world.m[4 + k] + c.z * off.world.m[8 + k] + off.world.m[12 + k];
    const float height = (middle[0] - at.x) * up.x + (middle[1] - at.y) * up.y + (middle[2] - at.z) * up.z;
    CHECK(height > -0.05f && height < 0.35f);
    CHECK(std::fabs(middle[0] - at.x) < 4.0f && std::fabs(middle[2] - at.z) < 4.0f);

    WreckDamage again;
    SmashLiveryWreck(model, state, &again);
    CHECK(again.offsets == d.offsets && again.loose.parts[0].world.m[12] == off.world.m[12]);
    SmashLiveryWreck(VehicleModel(), state, &again); // a model without dents or loose parts
    CHECK(!again.dented && again.offsets.empty());
}

} // namespace

int main()
{
    TestChoice();
    TestLivery();
    TestStanding();
    TestSmash();
    std::printf("livery_wreck_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
