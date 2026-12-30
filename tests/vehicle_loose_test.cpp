// Host test of src/vehicle_loose.cpp: the authored lines, when a part comes loose and falls off, how it swings within its
// box and how the fallen part comes to rest. Synthetic vehicle, no game data.
#include <cmath>
#include <cstdio>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/vehicle_loose.h"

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

constexpr float kDt = 1.0f / 60.0f;

Mat4 At(float x, float y, float z)
{
    Mat4 m = {};
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1.0f;
    m.m[12] = x;
    m.m[13] = y;
    m.m[14] = z;
    return m;
}

LooseBox Box(const Vec3f& center, const Vec3f& half)
{
    LooseBox b;
    b.axes[0] = {1.0f, 0.0f, 0.0f};
    b.axes[1] = {0.0f, 1.0f, 0.0f};
    b.axes[2] = {0.0f, 0.0f, 1.0f};
    b.center = center;
    b.half = half;
    return b;
}

// A door on the left: hinge in front, handle 1 m behind it, opens 0.6 m to the outside
VehicleLoosePart Door()
{
    VehicleLoosePart p;
    p.rule.axes = 2u;
    p.rule.spring = 100.0f;
    p.rule.damping = 10.0f;
    p.pivot = {1.0f, 0.5f, 0.5f};
    p.rest = {1.0f, 0.5f, -0.5f};
    p.limit = Box({1.3f, 0.5f, -0.3f}, {0.3f, 0.1f, 0.2f});
    p.canBeHit = true;
    p.hit = Box({1.0f, 0.5f, 0.0f}, {0.05f, 0.4f, 0.5f});
    p.bodyCenter = {1.0f, 0.5f, 0.0f};
    p.bodyHalf = {0.05f, 0.4f, 0.5f};
    return p;
}

float Flat(void*, float, float) { return 0.0f; }

void TestLines()
{
    VehicleLooseRule r;
    CHECK(ParseVehicleLooseRule("V:DYN:2 \"DoorL\" \"POINT=DYN_POINT2+BOX=DYN_LIMIT2+GRAVITY=9.81+SPRING=100+DAMPING=10\" AxeY", &r));
    CHECK(r.number == 2u && r.axes == 2u && !r.fromStart);
    CHECK(r.pointCrc == DpcNameId("DYN_POINT2") && r.boxCrc == DpcNameId("DYN_LIMIT2"));
    CHECK(std::fabs(r.gravity - 9.81f) < 1e-4f && r.spring == 100.0f && r.damping == 10.0f);
    CHECK(ParseVehicleLooseRule("V:DYN:3 \"Flap\" \"POINT=DYN_POINT3+BOX=DYN_LIMIT3+GRAVITY=40+SPRING=150+DAMPING=10\" AxeX AUTOSTART ", &r));
    CHECK(r.axes == 1u && r.fromStart && r.gravity == 40.0f);
    CHECK(ParseVehicleLooseRule("V:DYN:1 \"Add\" \"POINT=A+BOX=B+GRAVITY=9.81+SPRING=200+DAMPING=20\" \"POINT=C+BOX=D+GRAVITY=1+SPRING=2+DAMPING=3\" AxeXZ", &r));
    CHECK(r.axes == 5u && r.spring == 200.0f && r.pointCrc == DpcNameId("A"));
    const float degree = 3.14159265f / 180.0f;
    CHECK(ParseVehicleLooseRule("V:DYN:4 \"Engine\" RPM=0.5", &r));
    CHECK(r.number == 4u && r.motion == LooseMotion::Shake && r.axes == 0u && std::fabs(r.amount - 0.5f * degree) < 1e-6f);
    CHECK(ParseVehicleLooseRule("V:DYN:1 \"Engine\" RPM", &r) && std::fabs(r.amount - 1.2f * degree) < 1e-6f);
    CHECK(ParseVehicleLooseRule("V:DYN:1 \"Add1\" RPM=0,3", &r) && std::fabs(r.amount - 1.2f * degree) < 1e-6f); // as the original reads it
    CHECK(ParseVehicleLooseRule("V:DYN:2 \"Engine\" TPM=4", &r) && r.motion == LooseMotion::Turn && r.amount == 4.0f);
    CHECK(!ParseVehicleLooseRule("V:DYN:2 \"RPM\"", &r)); // only a name
    CHECK(!ParseVehicleLooseRule("V:DYN:3 \"Wheel\" \"POINT=A+BOX=B+GRAVITY=40+SPRING=1+DAMPING=5\" AxeXYZ AUTOSTART LIMB=C", &r));
    CHECK(!ParseVehicleLooseRule("V:LINK \"DoorR\" \"X_LOD1\" LOD1 DYN:2", &r));
    CHECK(ParseVehicleLooseNumber("V:LINK \"DoorR\" \"X_LOD1\" LOD1 DYN:2") == 2u);
    CHECK(ParseVehicleLooseNumber("V:LINK \"DoorR\" \"DYN:7\" LOD1") == 0u);
}

void TestHits()
{
    const std::vector<VehicleLoosePart> parts = {Door()};
    const Vec3f center = {0.0f, 0.5f, 0.0f}, half = {1.0f, 0.6f, 2.0f};
    VehicleLoose s;
    float damage[kDamageParts] = {};
    HitVehicleLoose(parts, center, half, damage, &s);
    CHECK(s.parts[0].mode == LoosePartState::kFast && s.parts[0].total == 0.0f);
    int loose = 0, off = 0;
    float before = 0.0f;
    for (int hit = 1; hit <= 400 && !off; ++hit)
    {
        for (float& d : damage)
            d = 0.6f + 0.02f * static_cast<float>(hit % 2); // always a little new
        s.seen[0] = 0.5f; // no repair
        for (float& seen : s.seen)
            seen = 0.5f;
        HitVehicleLoose(parts, center, half, damage, &s);
        CHECK(s.parts[0].total > before);
        before = s.parts[0].total;
        if (!loose && s.parts[0].mode == LoosePartState::kLoose)
        {
            loose = hit;
            CHECK(s.parts[0].total > 1.6f);
        }
        StepVehicleLoose(parts, At(0.0f, 1.0f, 0.0f), Flat, nullptr, kDt, &s);
        if (s.parts[0].mode == LoosePartState::kOff)
        {
            off = hit;
            CHECK(s.parts[0].total > 30.0f);
        }
    }
    CHECK(loose > 0 && off > loose);
    HitVehicleLoose(parts, center, half, damage, &s); // nothing new
    CHECK(s.parts[0].total == before);
    float repaired[kDamageParts] = {};
    HitVehicleLoose(parts, center, half, repaired, &s);
    CHECK(s.parts[0].mode == LoosePartState::kFast && s.parts[0].total == 0.0f);
}

void TestSwing()
{
    std::vector<VehicleLoosePart> parts = {Door()};
    parts[0].rule.fromStart = true;
    VehicleLoose s;
    float widest = 0.0f, x = 0.0f, speed = 0.0f;
    for (int i = 0; i < 240; ++i)
    {
        if (i >= 60 && i < 120) // pushed to the right: the door stays behind and opens
            speed -= 8.0f * kDt;
        x += speed * kDt;
        StepVehicleLoose(parts, At(x, 1.0f, 0.0f), Flat, nullptr, kDt, &s);
        const LoosePartState& p = s.parts[0];
        CHECK(p.mode == LoosePartState::kLoose);
        CHECK(p.point.x >= 0.999f && p.point.x <= 1.601f && p.point.z >= -0.501f && p.point.z <= -0.099f);
        const Mat4 swing = LoosePartSwing(parts[0], p);
        // The hinge stays, and the turn is a pure one about Y
        const float hinge = parts[0].pivot.x * swing.m[0] + parts[0].pivot.z * swing.m[8] + swing.m[12];
        CHECK(std::fabs(hinge - parts[0].pivot.x) < 1e-4f && std::fabs(swing.m[5] - 1.0f) < 1e-5f);
        const float handle = parts[0].rest.x * swing.m[0] + parts[0].rest.z * swing.m[8] + swing.m[12];
        if (i < 60)
            CHECK(std::fabs(handle - 1.0f) < 1e-3f);
        widest = std::fmax(widest, handle);
    }
    CHECK(widest > 1.03f);
    StepVehicleLoose(parts, At(500.0f, 1.0f, 0.0f), Flat, nullptr, kDt, &s); // put somewhere else
    CHECK(s.parts[0].point.x == 1.0f && s.parts[0].velocity.x == 0.0f);
}

void TestFall()
{
    const std::vector<VehicleLoosePart> parts = {Door()};
    VehicleLoose s;
    s.parts[0].mode = LoosePartState::kLoose;
    s.parts[0].point = {1.2f, 0.5f, -0.5f};
    float z = 0.0f;
    for (int i = 0; i < 600; ++i)
    {
        z += 15.0f * kDt; // 54 km/h
        if (i == 5)
            s.parts[0].total = 31.0f;
        StepVehicleLoose(parts, At(0.0f, 1.0f, z), Flat, nullptr, kDt, &s);
        if (i < 5)
            continue;
        const Mat4& w = s.parts[0].world;
        CHECK(s.parts[0].mode == LoosePartState::kOff);
        CHECK(std::isfinite(w.m[13]));
        for (int k = 0; k < 8; ++k)
        {
            const Vec3f c = {1.0f + ((k & 1) ? 0.05f : -0.05f), 0.5f + ((k & 2) ? 0.4f : -0.4f), (k & 4) ? 0.5f : -0.5f};
            CHECK(c.x * w.m[1] + c.y * w.m[5] + c.z * w.m[9] + w.m[13] > -0.05f); // not through the ground
        }
    }
    const LoosePartState& p = s.parts[0];
    CHECK(p.still >= 0.5f); // at rest
    const float height = 1.0f * p.world.m[1] + 0.5f * p.world.m[5] + p.world.m[13];
    CHECK(height < 0.15f); // lying flat
    const float along = p.world.m[14];
    CHECK(along > 2.0f && along < 60.0f);
    ResetVehicleLoose(&s);
    CHECK(s.parts[0].mode == LoosePartState::kFast);
}

void TestEngine()
{
    VehicleLoosePart engine, fan;
    engine.rule.motion = LooseMotion::Shake;
    engine.rule.amount = 0.02f;
    engine.pivot = {0.1f, 0.7f, -1.2f};
    fan.rule.motion = LooseMotion::Turn;
    fan.rule.amount = 2.0f;
    const std::vector<VehicleLoosePart> parts = {engine, fan, Door()};
    VehicleLoose s;
    CHECK(!LoosePartMoves(s.parts[0]));
    float most = 0.0f, least = 0.0f;
    int turns = 0;
    float before = 0.0f;
    for (int i = 0; i < 600; ++i) // 3000 rpm, 30 radians a second, for 10 s
    {
        StepVehicleEngineParts(parts, 3000.0f, 1.0f, false, kDt, &s);
        StepVehicleLoose(parts, At(0.0f, 0.0f, 0.1f * i), Flat, nullptr, kDt, &s);
        most = std::max(most, s.parts[0].angle);
        least = std::min(least, s.parts[0].angle);
        turns += before < 0.0f && s.parts[0].angle >= 0.0f;
        before = s.parts[0].angle;
    }
    CHECK(most > 0.0395f && most <= 0.04f && least < -0.0395f && least >= -0.04f);
    CHECK(turns >= 47 && turns <= 48);
    CHECK(LoosePartMoves(s.parts[0]) && s.parts[0].mode == LoosePartState::kFast);
    CHECK(s.parts[2].angle == 0.0f && !LoosePartMoves(s.parts[2]));
    CHECK(std::fabs(std::remainder(s.parts[1].angle + 120.0f, 2.0f * 3.14159265f)) < 0.01f); // 12 radians a second, backwards
    const float still = s.parts[1].angle;
    StepVehicleEngineParts(parts, 3000.0f, 0.0f, true, kDt, &s);
    CHECK(s.parts[1].angle > still);
    CHECK(std::fabs(s.parts[0].angle) <= 0.01f + 1e-6f); // a quarter without throttle
    s.parts[0].angle = 0.04f; // about its own origin and the long axis of the vehicle
    const Mat4 m = LoosePartSwing(engine, s.parts[0]);
    const Vec3f& p = engine.pivot;
    CHECK(std::fabs(p.x * m.m[0] + p.y * m.m[4] + m.m[12] - p.x) < 1e-6f && std::fabs(p.x * m.m[1] + p.y * m.m[5] + m.m[13] - p.y) < 1e-6f);
    CHECK(m.m[10] == 1.0f && m.m[14] == 0.0f && std::fabs(m.m[1] - std::sin(0.04f)) < 1e-6f);
}

} // namespace

int main()
{
    TestLines();
    TestHits();
    TestSwing();
    TestFall();
    TestEngine();
    std::printf("vehicle_loose_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
