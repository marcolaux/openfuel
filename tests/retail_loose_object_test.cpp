// Loose objects: mass, falling, resting, sleeping, what sets them off, and vehicles against them and breakable obstacles.
#include "retail_test_vehicle.h"

#include <cmath>
#include <cstdio>

using namespace fuelgx;

namespace
{

int g_failures = 0;

void Check(bool ok, const char* what)
{
    if (!ok)
    {
        fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

bool Near(float a, float b, float tolerance)
{
    return fabsf(a - b) <= tolerance;
}

struct World
{
    RetailObstacle obstacle;
    int obstacleCount = 0;
};

int Triangles(void*, const float*, float, RetailTriangle* out, int maxTriangles)
{
    if (maxTriangles < 2)
        return 0;
    out[0] = {{-500.0f, 0.0f, -500.0f}, {-500.0f, 0.0f, 500.0f}, {500.0f, 0.0f, 500.0f}};
    out[1] = {{-500.0f, 0.0f, -500.0f}, {500.0f, 0.0f, 500.0f}, {500.0f, 0.0f, -500.0f}};
    return 2;
}

int Obstacles(void* user, const float*, float, RetailObstacle* out, int maxObstacles)
{
    const World* world = static_cast<const World*>(user);
    if (world->obstacleCount == 0 || maxObstacles < 1)
        return 0;
    out[0] = world->obstacle;
    return 1;
}

bool Below(void*, const float*, float* height, float normal[3])
{
    *height = 0.0f;
    normal[0] = normal[2] = 0.0f;
    normal[1] = 1.0f;
    return true;
}

RetailGround Ground(World* world)
{
    RetailGround ground;
    ground.user = world;
    ground.triangles = Triangles;
    ground.obstacles = Obstacles;
    ground.below = Below;
    return ground;
}

RetailLooseShape Crate(float hx, float hy, float hz)
{
    RetailLooseShape shape;
    shape.boxCount = 1;
    shape.boxes[0].centre[1] = hy;
    shape.boxes[0].half[0] = hx;
    shape.boxes[0].half[1] = hy;
    shape.boxes[0].half[2] = hz;
    Check(FinishRetailLooseShape(&shape), "a box has a mass");
    return shape;
}

const float kUpright[4] = {0.0f, 0.0f, 0.0f, 1.0f};

void TestMass()
{
    const RetailLooseShape big = Crate(1.0f, 0.5f, 0.5f); // 2 m3 at 50 kg
    Check(Near(big.mass, 100.0f, 0.01f) && Near(big.centreOfMass[1], 0.5f, 1e-5f), "mass by density");
    Check(Near(1.0f / big.inverseInertia[0], 100.0f * 0.5f / 3.0f, 0.02f), "inertia of a box");
    const RetailLooseShape small = Crate(0.25f, 0.25f, 0.25f); // 0.125 m3
    Check(Near(small.mass, 0.625f, 0.002f), "small objects weigh 5 kg/m3");
    RetailLooseShape none;
    Check(!FinishRetailLooseShape(&none), "no shape, no mass");
    RetailLooseShape ball;
    ball.sphereCount = 1;
    ball.spheres[0].radius = 0.5f;
    Check(FinishRetailLooseShape(&ball) && Near(ball.mass, 5.0f * 4.1762f * 0.125f, 0.002f), "mass of a sphere");
}

void TestRest()
{
    World world;
    const RetailGround ground = Ground(&world);
    const RetailLooseShape shape = Crate(0.5f, 0.5f, 0.5f);
    RetailVehicleSetup setup;
    setup.loose = &shape;
    RetailVehicleDynamics state;
    const float high[3] = {0.0f, 2.0f, 0.0f};
    InitRetailLoose(&state, shape, high, kUpright, true);
    Check(!RetailLooseSleeps(state), "a piece that broke off is awake");
    for (int i = 0; i < 60; ++i)
        StepRetailVehicle(&state, setup, RetailVehicleInput(), nullptr, ground, 1.0f / 60.0f);
    Check(state.position[1] == 2.5f, "nothing falls before it is touched");

    InitRetailLoose(&state, shape, high, kUpright, true);
    state.frozen = -1.0f;
    float lowest = 9.0f;
    int frames = 0;
    for (; frames < 1200 && !RetailLooseSleeps(state); ++frames)
    {
        StepRetailVehicle(&state, setup, RetailVehicleInput(), nullptr, ground, 1.0f / 60.0f);
        lowest = fminf(lowest, state.position[1]);
    }
    float origin[3];
    RetailVehicleOrigin(state, origin);
    Check(lowest > 0.3f && Near(origin[1], 0.0f, 0.06f), "a crate comes to rest on the ground");
    Check(frames > 120 && frames < 600, "it falls asleep about two seconds later");
    const float x = state.position[0], y = state.position[1];
    StepRetailVehicle(&state, setup, RetailVehicleInput(), nullptr, ground, 1.0f / 60.0f);
    Check(state.position[0] == x && state.position[1] == y, "asleep it does not move");
}

struct Car
{
    VehicleSpecEntry spec = retail_test::CarSpec();
    RetailVehicleSetup setup;
    RetailVehicleDynamics state;
    RetailWheelSurface surfaces[kRetailMaxWheels];

    explicit Car(float speed)
    {
        setup.params = spec.retailParams.data();
        setup.geometry = spec.retailShape;
        const float origin[3] = {0.0f, 0.0f, -4.5f};
        InitRetailVehicle(&state, setup, origin, 0.0f);
        state.velocity[2] = speed;
        float asphalt[kRetailSurfaceSlots] = {1.0f};
        for (RetailWheelSurface& surface : surfaces)
            surface = MixRetailSurface(asphalt, 0.0f);
        for (int w = 0; w < state.wheelCount; ++w)
            state.wheels[w].jointSpeed = speed;
    }
};

void TestHit()
{
    World world;
    const RetailGround ground = Ground(&world);
    const RetailLooseShape shape = Crate(0.6f, 0.5f, 0.6f);
    RetailVehicleSetup looseSetup;
    looseSetup.loose = &shape;
    RetailVehicleDynamics loose;
    const float place[3] = {};
    InitRetailLoose(&loose, shape, place, kUpright, false);
    Check(RetailLooseSleeps(loose), "an object of the map sleeps");
    Car car(15.0f);
    RetailVehicleStep steps[2];
    steps[0] = {&car.state, &car.setup, RetailVehicleInput(), car.surfaces, &ground, 0};
    steps[1] = {&loose, &looseSetup, RetailVehicleInput(), nullptr, &ground, 1};
    for (int i = 0; i < 90; ++i)
        StepRetailVehicles(steps, 2, 1.0f / 60.0f);
    Check(loose.frozen < 0.0f && loose.position[2] > 1.0f, "a car knocks a crate away");
    Check(car.state.position[2] > -3.0f, "and drives on");
}

void TestBreak()
{
    for (const float speed : {2.0f, 15.0f})
    {
        World world;
        world.obstacleCount = 1;
        world.obstacle.id = 77;
        world.obstacle.breaks = true;
        world.obstacle.centre[1] = 1.0f;
        world.obstacle.half[0] = 3.0f;
        world.obstacle.half[1] = 1.0f;
        world.obstacle.half[2] = 0.2f;
        const RetailGround ground = Ground(&world);
        Car car(speed);
        car.spec.retailParams[575] = 5.0f;
        car.setup.params = car.spec.retailParams.data();
        if (speed < 5.0f)
            car.state.position[2] += 1.0f;
        bool broken = false;
        for (int i = 0; i < 150 && !broken; ++i)
        {
            StepRetailVehicle(&car.state, car.setup, RetailVehicleInput(), car.surfaces, ground, 1.0f / 60.0f);
            broken = car.state.brokenCount == 1 && car.state.broken[0] == 77;
        }
        if (speed < 5.0f)
            Check(!broken && car.state.position[2] < 0.0f, "a slow car stops at what can break");
        else
            Check(broken && car.state.velocity[2] > 8.0f, "a fast one breaks it and drives on");
    }
}

} // namespace

int main()
{
    TestMass();
    TestRest();
    TestHit();
    TestBreak();
    if (g_failures == 0)
        printf("retail_loose_object_test OK\n");
    return g_failures == 0 ? 0 : 1;
}
