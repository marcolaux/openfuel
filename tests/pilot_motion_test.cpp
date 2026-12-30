// tests/pilot_motion_test.cpp
//
// The rules by which a driver's animations are chosen (fuelgx/pilot_motion.h) with made-up clips. The same code was
// compared with the original 0x005D46B0 outside the repository (docs/VEHICLE_EFFECTS.md).
#include "fuelgx/pilot_motion.h"

#include <cmath>
#include <cstdio>

using namespace fuelgx;

namespace
{

int g_checks = 0, g_failures = 0;

#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                       \
        }                                                                                                              \
    } while (0)

constexpr float kDt = 1.0f / 32.0f;
PilotClipSet g_clips;

// Every clip lasts one second.
void MakeClips()
{
    for (uint32_t c = 1u; c < kDriverClassCount; ++c)
        for (int s = 0; s < kPilotStateCount; ++s)
        {
            PilotClip* clip = g_clips.Add(PilotClipName(static_cast<DriverClass>(c), s));
            CHECK(clip != nullptr);
            clip->duration = 1.0f;
            clip->tracks.resize(1u);
        }
}

PilotMotionInput Driving(float speed)
{
    PilotMotionInput in;
    in.dt = kDt;
    in.player = true;
    in.speed = speed;
    in.topSpeedKmh = 200.0f;
    return in;
}

void Run(PilotMotion* m, const PilotMotionInput& in, float seconds)
{
    for (float t = 0.0f; t < seconds; t += in.dt)
        StepPilotMotion(m, &g_clips, in);
}

float Weight(const PilotMotion& m, int state)
{
    for (int l = 1; l < 3; ++l)
        if (m.state[l] == state)
            return m.weight[l];
    return 0.0f;
}

PilotMotion New(DriverClass cls)
{
    PilotMotion m;
    ResetPilotMotion(&m, cls);
    return m;
}

void TestTurning()
{
    PilotMotion m = New(DriverClass::Bike);
    PilotMotionInput in = Driving(10.0f);
    in.steer = 0.9f; // Not enough
    Run(&m, in, 1.0f);
    CHECK(Weight(m, kPilotRight) == 0.0f);
    in.steer = 1.0f;
    StepPilotMotion(&m, &g_clips, in); // Takes a layer
    CHECK(Weight(m, kPilotRight) == 0.0f && m.state[1] == kPilotRight);
    StepPilotMotion(&m, &g_clips, in); // Bikes: 2 per second
    CHECK(std::fabs(Weight(m, kPilotRight) - 2.0f * kDt) < 1.0e-5f);
    Run(&m, in, 1.0f);
    CHECK(Weight(m, kPilotRight) == 1.0f);
    in.steer = 0.0f; // Fades at 1.5 per second
    StepPilotMotion(&m, &g_clips, in);
    CHECK(std::fabs(Weight(m, kPilotRight) - (1.0f - 1.5f * kDt)) < 1.0e-5f);
    Run(&m, in, 1.0f);
    CHECK(m.state[1] == kPilotFree && m.state[2] == kPilotFree);
    in.steer = -1.0f;
    Run(&m, in, 1.0f);
    CHECK(Weight(m, kPilotLeft) == 1.0f);
}

void TestSpeedAndGround()
{
    PilotMotion m = New(DriverClass::Bike);
    PilotMotionInput in = Driving(45.0f); // Limit: .85 * 200 km/h * .87 = 41 m/s
    Run(&m, in, 1.0f);
    CHECK(Weight(m, kPilotTuck) == 1.0f);

    m = New(DriverClass::Bike);
    in = Driving(25.0f);
    in.roughness = 0.01f;
    Run(&m, in, 1.0f);
    CHECK(std::fabs(Weight(m, kPilotOffroad) - 0.5f) < 1.0e-4f);

    // Drift: only while the rear tyres slide and the vehicle moves sideways
    m = New(DriverClass::Bike);
    in = Driving(15.0f);
    in.steer = 0.8f;
    in.sideSpeed = 2.0f;
    Run(&m, in, 0.5f);
    CHECK(Weight(m, kPilotDriftRight) == 0.0f);
    in.rearSliding = true;
    Run(&m, in, 1.0f);
    CHECK(Weight(m, kPilotDriftRight) == 1.0f && m.levelChest);
}

void TestJump()
{
    PilotMotion m = New(DriverClass::Bike);
    PilotMotionInput in = Driving(20.0f);
    Run(&m, in, 0.5f);
    in.wheelContact = false;
    for (; in.airTime < 1.5f; in.airTime += kDt)
    {
        StepPilotMotion(&m, &g_clips, in);
        if (in.airTime <= 0.8f)
            CHECK(Weight(m, kPilotJump) == 0.0f && !m.landing);
    }
    CHECK(Weight(m, kPilotJump) == 1.0f && m.landing && !m.trick);

    in.airTime = 2.5f; // High and still climbing: one trick
    in.climbSpeed = 9.0f;
    StepPilotMotion(&m, &g_clips, in);
    CHECK(m.trick && m.gesture >= kPilotTrick1 && m.gesture < kPilotTrick1 + 3);

    in = Driving(20.0f);
    StepPilotMotion(&m, &g_clips, in);
    CHECK(m.gesture == kPilotLand && Weight(m, kPilotLand) == 1.0f && !m.trick && !m.landing);
    Run(&m, in, 2.5f);
    CHECK(m.gesture == kPilotFree && Weight(m, kPilotLand) == 0.0f);
}

void TestHit()
{
    PilotMotion m = New(DriverClass::Quad);
    PilotMotionInput in = Driving(10.0f);
    in.hitSpeed = 3.9f;
    StepPilotMotion(&m, &g_clips, in);
    CHECK(m.gesture == kPilotFree);
    in.hitSpeed = 4.1f;
    StepPilotMotion(&m, &g_clips, in);
    CHECK(m.gesture == kPilotImpact && Weight(m, kPilotImpact) == 1.0f);
}

void TestStanding()
{
    PilotMotion m = New(DriverClass::Bike);
    PilotMotionInput in = Driving(0.0f);
    StepPilotMotion(&m, &g_clips, in);
    CHECK(m.phase == 0u && m.gesture == kPilotStand0);
    Run(&m, in, 9.0f); // Foot down after five seconds, then small moves
    CHECK(m.phase == 2u);
    in.pedal = true;
    StepPilotMotion(&m, &g_clips, in);
    CHECK(m.phase == 3u && m.gesture == kPilotStand0);
    in = Driving(5.0f);
    StepPilotMotion(&m, &g_clips, in);
    CHECK(m.phase == 4u && m.gesture == kPilotFree);

    m = New(DriverClass::Truck); // Has no foot to put down
    in = Driving(0.0f);
    Run(&m, in, 12.0f);
    CHECK(m.phase == 0u);
}

void TestGestures()
{
    PilotMotion m = New(DriverClass::BikeTrail);
    int last = -1;
    for (int i = 0; i < 200; ++i)
    {
        const int s = StartPilotGesture(&m, kPilotStand1, 3);
        CHECK(s >= kPilotStand1 && s < kPilotStand1 + 3 && s != last);
        last = s;
    }
    PilotRankGesture(&m, true, true);
    CHECK(m.gesture >= kPilotPassedRight && m.gesture < kPilotPassedRight + 4);
    PilotRankGesture(&m, false, false);
    CHECK(m.gesture >= kPilotAngryLeft && m.gesture < kPilotAngryLeft + 4);
    PilotFinishGesture(&m, 0);
    CHECK(m.gesture == kPilotWin);
    PilotFinishGesture(&m, 7);
    CHECK(m.gesture == kPilotWin + 3);
}

void TestLayers()
{
    PilotMotion m = New(DriverClass::Bike);
    PilotLayer out[3];
    CHECK(PilotLayers(m, g_clips, out) == 1u && out[0].clip == g_clips.Find(m.cls, kPilotIdle));
    // The more important one lies on top, whichever layer it has
    m.state[1] = kPilotImpact;
    m.state[2] = kPilotRight;
    m.weight[1] = m.weight[2] = 0.5f;
    CHECK(PilotLayers(m, g_clips, out) == 3u);
    CHECK(out[1].clip == g_clips.Find(m.cls, kPilotRight) && out[2].clip == g_clips.Find(m.cls, kPilotImpact));
    m.cls = DriverClass::None;
    CHECK(PilotLayers(m, g_clips, out) == 0u);
}

} // namespace

int main()
{
    MakeClips();
    TestTurning();
    TestSpeedAndGround();
    TestJump();
    TestHit();
    TestStanding();
    TestGestures();
    TestLayers();
    std::printf("pilot_motion_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
