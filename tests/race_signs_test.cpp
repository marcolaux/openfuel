// Host test of the sign rules (fuelgx/race_signs.h, vista_signs.h) with a synthetic course.
#include "fuelgx/race_signs.h"
#include "fuelgx/vista_signs.h"

#include <cmath>
#include <cstdio>

using namespace fuelgx;

namespace
{
int gFail = 0;
#define CHECK(c)                                        \
    do                                                  \
    {                                                   \
        if (!(c))                                       \
        {                                               \
            std::printf("FAIL line %d: %s\n", __LINE__, #c); \
            ++gFail;                                    \
        }                                               \
    } while (0)

uint32_t Count(const std::vector<MovedObjects::Piece>& pieces, RaceSign sign)
{
    uint32_t n = 0u;
    for (const MovedObjects::Piece& p : pieces)
        n += p.lodLinkId == 100u + static_cast<uint32_t>(sign) ? 1u : 0u;
    return n;
}

RaceCheckpointGate Gate(float x, float z, uint32_t type, float halfWidth)
{
    RaceCheckpointGate g;
    g.center = {x, 50.0f, z};
    g.typeFlag = type;
    g.halfWidth = halfWidth;
    return g;
}
} // namespace

int main()
{
    RaceSignModels models;
    for (uint32_t i = 0u; i < kRaceSignCount; ++i)
        models.lod[i] = 100u + i;
    RaceSignWorld world;
    world.ground = [](void*, const Vec3f&) { return 10.0f; };

    std::vector<MovedObjects::Piece> out;
    // Free ride: start signs at least 20 m wide, sunk .3 m into the ground, front towards the drivers.
    AddStartSigns(models, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, 4.0f, world, &out);
    CHECK(out.size() == 3u && Count(out, RaceSign::StartLeft) == 1u && Count(out, RaceSign::StartMiddle) == 1u);
    CHECK(std::fabs(out[0].world.m[12] - 10.0f) < 1e-4f && std::fabs(out[1].world.m[12] + 10.0f) < 1e-4f);
    CHECK(std::fabs(out[0].world.m[13] - 9.7f) < 1e-4f && out[0].world.m[10] < 0.0f);

    RaceCourse course;
    course.source = RaceCourseSource::EmdScript;
    course.startPos = {0.0f, 0.0f, 0.0f};
    course.checkpoints = {Gate(0.0f, 100.0f, 1u, 4.0f), Gate(0.0f, 200.0f, 2u, 20.0f), Gate(0.0f, 300.0f, 0u, 8.0f),
                          Gate(0.0f, 400.0f, 4u, 8.0f)};
    course.finishGate = Gate(0.0f, 500.0f, 0u, 6.0f);
    course.hasFinishGate = true;
    out.clear();
    AddRaceSigns(models, course, 0u, 6.0f, world, &out);
    CHECK(Count(out, RaceSign::FlagLeft) == 1u && Count(out, RaceSign::FlagRight) == 1u);
    CHECK(Count(out, RaceSign::FlagLeft02) == 1u && Count(out, RaceSign::FlagRight02) == 1u);
    CHECK(Count(out, RaceSign::Light) == 2u);
    CHECK(Count(out, RaceSign::StartLeft) == 2u && Count(out, RaceSign::FinishMiddle) == 1u &&
          Count(out, RaceSign::StartMiddle) == 1u);
    CHECK(out[0].world.m[12] == 8.0f); // half width of a flag is at least 8 m

    // No lamps at a gate without flags; circuits have no finish sign; races of the map bring their own signs.
    out.clear();
    course.rawNbLoop = 2u;
    AddRaceSigns(models, course, 2u, 6.0f, world, &out);
    CHECK(Count(out, RaceSign::Light) == 0u && Count(out, RaceSign::FinishMiddle) == 0u);
    out.clear();
    course.source = RaceCourseSource::MissionCourseScene;
    AddRaceSigns(models, course, ~0u, 6.0f, world, &out);
    CHECK(Count(out, RaceSign::StartMiddle) == 0u && Count(out, RaceSign::Light) == 0u);

    // Vista points: upright and unturned on the ground, nothing hits them; found ones wave and thin out in front of the player.
    out.clear();
    AddVistaSign(0u, {}, true, &out); // not in the archive
    CHECK(out.empty());
    AddVistaSign(7u, {5.0f, 20.0f, 9.0f}, false, &out);
    AddVistaSign(7u, {105.0f, 21.0f, 9.0f}, true, &out);
    AddStartSigns(models, {100.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, 4.0f, world, &out);
    CHECK(out[0].hollow && !out[0].flies && out[0].clip == kVistaClipRolledUp && out[1].clip == kVistaClipWaving);
    CHECK(out[0].world.m[0] == 1.0f && out[0].world.m[10] == 1.0f && out[0].world.m[13] == 20.0f);
    const float at[4][2] = {{5.0f, 1.0f}, {95.0f, 0.5f}, {104.0f, 0.1f}, {105.0f, 0.1f}}; // where the player is, opacity
    for (const float (&a)[2] : at)
    {
        FadeVistaSigns(7u, {a[0], -500.0f, 9.0f}, &out); // the height does not count
        CHECK(out[0].alpha == 1.0f && std::fabs(out[1].alpha - a[1]) < 1e-5f && out[2].alpha == 1.0f);
    }

    std::printf("race_signs_test: %s\n", gFail ? "FAILED" : "PASS");
    return gFail ? 1 : 0;
}
