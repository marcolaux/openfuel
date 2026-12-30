// tests/retail_ai_driver_test.cpp
//
// The retail computer drivers (fuelgx/retail_ai_driver.h). The planning and path functions are compared with results
// recorded from the original code on made-up input (retail_ai_driver_vectors.h); a whole race checks the rest.
#include "../src/retail_ai_driver.cpp" // Reaches the internal steps

#include <stdio.h>
#include <stdlib.h>

#include "retail_ai_driver_vectors.h"

using namespace fuelgx;

namespace
{

int gFailures = 0;

void Check(bool ok, const char* what, double got, double want)
{
    if (ok)
        return;
    ++gFailures;
    printf("FAIL %s: %g, expected %g\n", what, got, want);
}

void Near(double got, double want, const char* what, double tolerance = 2e-3)
{
    Check(fabs(got - want) <= tolerance * std::max(1.0, fabs(want)), what, got, want);
}

RetailAiVehicleData Vehicle()
{
    const float* v = retail_ai_vectors::kVehicle;
    RetailAiVehicleData data;
    data.topSpeedRoadKmh = v[0];
    data.topSpeedOffRoadKmh = v[1];
    data.timeTo100Road = v[2];
    data.timeTo100OffRoad = v[3];
    data.climbAngleDeg = v[4];
    data.radius = retail_ai_vectors::kVehicleRadius;
    return data;
}

void TestPlans()
{
    const RetailAiVehicleData vehicle = Vehicle();
    for (const retail_ai_vectors::Plan& plan : retail_ai_vectors::kPlans)
    {
        const float origin[3] = {};
        RetailAiDriver d;
        InitRetailAiDriver(&d, origin, 0.0f, static_cast<RetailAiRole>(plan.role), plan.share, plan.index,
                           plan.courseTime, plan.difficulty);
        RetailAiRace race;
        race.player = &vehicle;
        race.playerSpeed = plan.playerSpeed;
        RetailAiStep step;
        step.vehicle = &vehicle;
        for (const float* s : plan.steps)
        {
            race.clock = s[1];
            step.remaining = s[2];
            race.playerRemaining = s[3];
            race.playerPosition[0] = s[4];
            step.rank = static_cast<int>(s[5]);
            memcpy(d.velocity, s + 6, sizeof(d.velocity));
            Near(PlanSpeed(&d, race, step, s[0]), s[9], "planned speed");
            Near(d.accel, s[10], "planned acceleration");
            Near(d.plannedTime, s[11], "planned time");
        }
    }
}

void TestCourses()
{
    const RetailAiVehicleData vehicle = Vehicle();
    for (const retail_ai_vectors::Course& course : retail_ai_vectors::kCourses)
    {
        RetailAiPath path;
        for (int i = 0; i < course.points; ++i)
            AppendRetailAiPath(&path, course.path[i][0], course.path[i][1], course.path[i][2]);
        RetailAiObstacle others[5];
        for (int i = 0; i < course.obstacles; ++i)
        {
            memcpy(others[i].position, course.obstacle[i], sizeof(others[i].position));
            memcpy(others[i].velocity, course.obstacle[i] + 3, sizeof(others[i].velocity));
            others[i].radius = course.obstacle[i][6];
            others[i].isPlayer = course.obstacle[i][7] != 0.0f;
        }
        RetailAiDriver d;
        memcpy(d.position, course.position, sizeof(d.position));
        memcpy(d.direction, course.direction, sizeof(d.direction));
        memcpy(d.seenVelocity, course.velocity, sizeof(d.seenVelocity));
        d.followLimit = 99.0f;
        RetailAiStep step;
        step.vehicle = &vehicle;
        step.path = &path;
        step.obstacles = others;
        step.obstacleCount = course.obstacles;
        // The vectors were made with one far object: vehicles beside only count where something else follows them
        RetailAiBlocks blocks;
        blocks.count = 1;
        blocks.list[0] = {99.0f, 100.0f, 9000.0f, 9001.0f, RetailAiBlockKind::Vehicle, 0};
        step.blocks = &blocks;
        memcpy(step.vehicleVelocity, course.velocity, sizeof(step.vehicleVelocity));
        FollowPath(&d, step);
        Near(d.aim[0], course.aim[0], "aim x");
        Near(d.aim[2], course.aim[2], "aim z");
        Near(d.followLimit, course.followLimit, "speed behind another vehicle");
        Check(d.curveCount == course.curves, "curves ahead", d.curveCount, course.curves);
        if (d.curveCount > 0)
        {
            Near(d.curves[0].angleDeg, course.curve[2], "curve angle", 5e-3);
            Near(d.curves[0].length, course.curve[3], "curve length", 5e-3);
        }
    }
}

RetailAiBox BoxAt(float x, float z, float yaw, float halfX, float halfZ)
{
    RetailAiBox box = {};
    box.x = x;
    box.z = z;
    box.axis[0][0] = box.axis[2][1] = cosf(yaw);
    box.axis[0][1] = -sinf(yaw);
    box.axis[2][0] = sinf(yaw);
    box.half[0] = halfX;
    box.half[1] = 1.0f;
    box.half[2] = halfZ;
    box.radius = sqrtf(halfX * halfX + 1.0f + halfZ * halfZ);
    box.flags = 7u;
    return box;
}

// Objects on a straight course towards +z, 8 m to either side; +x is to its left (0x00619D70, 0x006189B0).
void TestObjects()
{
    RetailAiVehicleData vehicle = Vehicle();
    vehicle.halfWidth = 1.0f;
    RetailAiPath path;
    for (int i = 0; i <= 12; ++i)
        AppendRetailAiPath(&path, 0.0f, 10.0f * i, 8.0f);
    RetailAiBlocks blocks;
    const auto block = [&](const RetailAiBox& box, bool passage) {
        BlockRetailAiPath(path, box, RetailAiBlockKind::Object, kRetailAiObjectMargin, vehicle.halfWidth, passage, &blocks);
    };
    block(BoxAt(-2.0f, 45.0f, 0.0f, 1.5f, 1.0f), false);
    Check(blocks.count == 1 && blocks.list[0].kind == RetailAiBlockKind::Object, "one object", blocks.count, 1);
    Near(blocks.list[0].from, 2.0 - 1.5 - 3.0, "right of its left end by half the vehicle and 2 m");
    Near(blocks.list[0].to, 2.0 + 1.5 + 3.0, "left of its right end");
    Check(blocks.list[0].start < 44.0f && blocks.list[0].end >= 46.0f, "along the course", blocks.list[0].start, 41.0);

    // The driver keeps to the open side
    RetailAiStep step;
    step.vehicle = &vehicle;
    step.path = &path;
    step.vehicleVelocity[2] = 20.0f;
    const auto aim = [&](const RetailAiBlocks* list) {
        RetailAiDriver d;
        d.position[2] = 32.0f;
        d.direction[2] = 1.0f;
        d.seenVelocity[2] = 20.0f;
        step.blocks = list;
        FollowPath(&d, step);
        return d.aim[0];
    };
    Check(fabsf(aim(nullptr)) < 0.1f, "straight on without objects", aim(nullptr), 0.0);
    Check(aim(&blocks) > 1.0f, "round the object", aim(&blocks), 1.0);

    // Boxes beside the course and movable ones do not matter; two boxes sort by distance
    block(BoxAt(-20.0f, 45.0f, 0.0f, 1.5f, 1.0f), false);
    RetailAiBox crate = BoxAt(0.0f, 60.0f, 0.0f, 1.0f, 1.0f);
    crate.flags = 0x10000007u;
    block(crate, false);
    crate.flags = 1u << 5;
    block(crate, false);
    Check(blocks.count == 1, "not in the way", blocks.count, 1);
    block(BoxAt(5.0f, 25.0f, 0.4f, 1.0f, 1.5f), false);
    Check(blocks.count == 2 && blocks.list[0].start < blocks.list[1].start, "in the order of the course", blocks.count, 2);

    // A passage shows the way to those who drive along its x axis; to the others it is an object
    blocks.count = 0;
    RetailAiBox gate = BoxAt(4.0f, 45.0f, -1.5707963f, 1.0f, 3.0f);
    gate.flags = kRetailAiBoxPassage;
    block(gate, true);
    Check(blocks.count == 1 && blocks.list[0].kind == RetailAiBlockKind::Passage, "passage", blocks.count, 1);
    Check(aim(&blocks) > 0.5f, "through the passage", aim(&blocks), 0.5);
    blocks.count = 0;
    block(gate, false);
    Check(blocks.count == 1 && blocks.list[0].kind == RetailAiBlockKind::Gap, "one of several gaps", blocks.count, 1);
    blocks.count = 0;
    gate = BoxAt(4.0f, 45.0f, 1.5707963f, 1.0f, 3.0f);
    gate.flags = kRetailAiBoxPassage;
    block(gate, true);
    Check(blocks.count == 1 && blocks.list[0].kind == RetailAiBlockKind::Object, "from the other side", blocks.count, 1);
}

void Flat(void*, float, float, float, float* height, float normal[3])
{
    *height = 0.0f;
    normal[0] = normal[2] = 0.0f;
    normal[1] = 1.0f;
}

// One driver alone on a 3 km course must arrive close to its planned time and stay on the track.
void TestRace()
{
    const RetailAiVehicleData vehicle = Vehicle();
    const auto trackX = [](float z) { return 30.0f * sinf(z * 0.006f); };
    const float start[3] = {0.0f, 0.0f, 0.0f};
    RetailAiDriver d;
    InitRetailAiDriver(&d, start, 0.0f, RetailAiRole::Steady, 1.0f, 0, 120.0f, 1);
    RetailAiGround ground;
    ground.sample = Flat;
    RetailAiRace race;
    race.playerPosition[2] = -5000.0f;
    race.playerRemaining = 8000.0f;
    const float dt = 1.0f / 30.0f;
    float worst = 0.0f;
    while (d.position[2] < 3000.0f && race.clock < 300.0f)
    {
        RetailAiPath path;
        const float from = floorf(d.position[2] / 10.0f) * 10.0f;
        for (int i = 0; i <= 20; ++i)
            AppendRetailAiPath(&path, trackX(from + 10.0f * i), from + 10.0f * i, 6.0f);
        RetailAiStep step;
        step.vehicle = &vehicle;
        step.path = &path;
        step.remaining = 3000.0f - d.position[2];
        memcpy(step.vehiclePosition, d.position, sizeof(step.vehiclePosition));
        memcpy(step.vehicleVelocity, d.velocity, sizeof(step.vehicleVelocity));
        StepRetailAiDriver(&d, race, step, ground, dt);
        race.clock += dt;
        worst = std::max(worst, fabsf(d.position[0] - trackX(d.position[2])));
    }
    Check(fabsf(race.clock - 120.0f) < 6.0f, "race time", race.clock, 120.0);
    Check(worst < 7.0f, "distance from the middle of the track", worst, 6.0);
}

// Within the tornado a driver keeps its way, rises with 15 m/s^2 and spins; once down again it wants to be put back (0x0061E080)
void TestStorm()
{
    const RetailAiVehicleData vehicle = Vehicle();
    const float start[3] = {0.0f, 0.0f, 0.0f};
    RetailAiDriver d;
    InitRetailAiDriver(&d, start, 0.0f, RetailAiRole::Steady, 1.0f, 0, 120.0f, 1);
    d.velocity[2] = 30.0f;
    RetailAiGround ground;
    ground.sample = Flat;
    const RetailAiRace race;
    const float dt = 1.0f / 30.0f;
    float highest = 0.0f;
    int inside = 0, frames = 0;
    for (; frames < 1200 && !d.resetWanted; ++frames)
    {
        RetailAiPath path;
        for (int i = 0; i <= 20; ++i)
            AppendRetailAiPath(&path, 0.0f, floorf(d.position[2] / 10.0f) * 10.0f + 10.0f * i, 6.0f);
        RetailAiStep step;
        step.vehicle = &vehicle;
        step.path = &path;
        step.remaining = 3000.0f - d.position[2];
        step.storm[2] = 50.0f;
        step.stormRadius = 50.0f;
        memcpy(step.vehiclePosition, d.position, sizeof(step.vehiclePosition));
        memcpy(step.vehicleVelocity, d.velocity, sizeof(step.vehicleVelocity));
        StepRetailAiDriver(&d, race, step, ground, dt);
        inside += d.inStorm ? 1 : 0;
        highest = std::max(highest, d.position[1]);
    }
    Check(inside >= 95 && inside <= 105, "frames inside at 30 m/s", inside, 100.0);
    Check(highest > 75.0f && highest < 250.0f, "height", highest, 160.0);
    Check(d.resetWanted && !d.lifted && !d.airborne, "down and wants to be put back", frames, 500.0);
    PlaceRetailAiDriver(&d, start, 0.0f);
    Check(!d.resetWanted && !d.lifted && !d.inStorm, "put back", 0.0, 0.0);
}

void TestRoles()
{
    int count[5] = {};
    for (int i = 0; i < 7; ++i)
    {
        float share = 0.0f;
        ++count[static_cast<int>(RetailAiRoleFor(i, 7, &share))];
        Check(share > 0.0f && share <= 1.0f, "share", share, 1.0);
    }
    Check(count[0] == 2 && count[1] == 4 && count[2] == 1, "roles of seven", count[1], 4);
}

} // namespace

int main()
{
    TestPlans();
    TestCourses();
    TestObjects();
    TestRace();
    TestStorm();
    TestRoles();
    if (gFailures)
        return 1;
    printf("retail_ai_driver_test: PASS\n");
    return 0;
}
