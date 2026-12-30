// Compares the vehicle step with the original game's, which was executed in an x86 emulator for the same inputs
// (tests/retail_vehicle_dynamics_vectors.h). Both run freely from the same start, so deviations add up over a run.
#include "retail_vehicle_dynamics_vectors.h"

#include <fenv.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

using namespace fuelgx;
using namespace retail_vectors;

namespace
{
int g_failures = 0;

struct Plane
{
    float slopeX, slopeZ;
    float Height(float x, float z) const { return slopeX * x + slopeZ * z; }
};

// 4 m cells like the game's terrain. Order and diagonal match the recorded runs: the contact solver depends on both.
int PlaneTriangles(void* user, const float centre[3], float radius, RetailTriangle* out, int maxTriangles)
{
    const Plane& plane = *static_cast<const Plane*>(user);
    const auto vertex = [&plane](float* v, int x, int z) {
        v[0] = 4.0f * (float)x;
        v[2] = 4.0f * (float)z;
        v[1] = plane.Height(v[0], v[2]);
    };
    const int x0 = (int)floorf((centre[0] - radius) / 4.0f), x1 = (int)floorf((centre[0] + radius) / 4.0f);
    const int z0 = (int)floorf((centre[2] - radius) / 4.0f), z1 = (int)floorf((centre[2] + radius) / 4.0f);
    int count = 0;
    for (int x = x0; x <= x1; ++x)
        for (int z = z0; z <= z1 && count + 2 <= maxTriangles; ++z, count += 2)
        {
            vertex(out[count].a, x, z);
            vertex(out[count].b, x, z + 1);
            vertex(out[count].c, x + 1, z + 1);
            vertex(out[count + 1].a, x, z);
            vertex(out[count + 1].b, x + 1, z + 1);
            vertex(out[count + 1].c, x + 1, z);
        }
    return count;
}

bool PlaneBelow(void* user, const float position[3], float* height, float normal[3])
{
    const Plane& plane = *static_cast<const Plane*>(user);
    *height = plane.Height(position[0], position[2]);
    const float inverse = 1.0f / sqrtf(1.0f + plane.slopeX * plane.slopeX + plane.slopeZ * plane.slopeZ);
    normal[0] = -plane.slopeX * inverse;
    normal[1] = inverse;
    normal[2] = -plane.slopeZ * inverse;
    return true;
}

float Distance(const float a[3], const float b[3])
{
    return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

void SetPose(RetailVehicleDynamics* state, const Run& run)
{
    const float sr = sinf(run.roll * 0.5f), cr = cosf(run.roll * 0.5f), sy = sinf(run.yaw * 0.5f), cy = cosf(run.yaw * 0.5f);
    float* q = state->orientation;
    q[0] = sy * sr, q[1] = sy * cr, q[2] = cy * sr, q[3] = cy * cr;
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float left[3] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)};
    const float up[3] = {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)};
    const float forward[3] = {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
    memcpy(state->left, left, sizeof(left));
    memcpy(state->up, up, sizeof(up));
    memcpy(state->forward, forward, sizeof(forward));
    memcpy(state->velocity, run.velocity, sizeof(run.velocity));
    memcpy(state->lastVelocity, run.velocity, sizeof(run.velocity));
    memcpy(state->angularVelocity, run.spin, sizeof(run.spin));
}

// One of the three made-up vehicles
struct Vehicle
{
    float params[kRetailVehicleParamCount] = {};
    RetailVehicleSetup setup;

    explicit Vehicle(int which)
    {
        const auto use = [&](const auto& list)
        {
            for (const Param& p : list)
                params[p.number] = p.value;
        };
        if (which == 0)
            use(kCarParams);
        else if (which == 1)
            use(kBikeParams);
        else
            use(kSixParams);
        setup.params = params;
        setup.geometry = which == 0 ? CarGeometry() : which == 1 ? BikeGeometry() : SixGeometry();
    }
    Vehicle(const Vehicle&) = delete;
};

// 0x005CAE60 and 0x005273B0 on the slope y = 0.15 x - 0.1 z
void ComparePlacement()
{
    const float heights[3] = {0.25f, 0.268f, 0.2553331f};
    const float ground[3] = {3.0f, -0.05f, 5.0f}, normal[3] = {-0.15f, 1.0f, 0.1f};
    const float yaws[2] = {0.7f, -1.9f};
    const float turned[2][4] = {{0.0210f, 0.3415f, 0.0866f, 0.9356f}, {0.0890f, -0.8102f, 0.0029f, 0.5794f}};
    for (int v = 0; v < 3; ++v)
        for (int y = 0; y < 2; ++y)
        {
            const Vehicle vehicle(v);
            RetailVehicleDynamics state;
            PlaceRetailVehicle(&state, vehicle.setup, ground, normal, yaws[y]);
            const float at[3] = {ground[0], ground[1] + heights[v], ground[2]};
            float turn = 0.0f;
            for (int k = 0; k < 4; ++k)
                turn = fmaxf(turn, fabsf(state.orientation[k] - turned[y][k]));
            if (!(Distance(state.position, at) < 1.0e-5f) || !(turn < 1.0e-4f))
            {
                fprintf(stderr, "FAIL: vehicle %d is not placed like the original does\n", v);
                ++g_failures;
            }
        }
}

void Compare(const Run& run)
{
    const Vehicle vehicle(run.vehicle);
    const RetailVehicleSetup& setup = vehicle.setup;

    Plane plane = {run.slopeX, run.slopeZ};
    RetailGround ground;
    ground.user = &plane;
    ground.triangles = PlaneTriangles;
    ground.below = PlaneBelow;

    float weights[kRetailSurfaceSlots] = {};
    weights[run.surface] = 1.0f;
    RetailWheelSurface surfaces[kRetailMaxWheels];
    for (RetailWheelSurface& surface : surfaces)
        surface = MixRetailSurface(weights, run.wetness);

    RetailVehicleDynamics state;
    const float origin[3] = {0.0f, run.lift, 0.0f};
    InitRetailVehicle(&state, setup, origin, run.yaw);
    SetPose(&state, run);

    float position = 0, velocity = 0, spin = 0, up = 0, rpm = 0, steer = 0;
    float damage = 0;
    int gears = 0, wrecks = 0, frame = 0, next = 0;
    for (int s = 0; s < run.segmentCount; ++s)
        for (int i = 0; i < run.segments[s].frames; ++i)
        {
            const Segment& segment = run.segments[s];
            RetailVehicleInput input;
            input.throttle = segment.throttle;
            input.brake = segment.brake;
            input.steer = segment.steer;
            input.lean = segment.lean;
            input.handbrake = segment.handbrake != 0;
            StepRetailVehicle(&state, setup, input, surfaces, ground, 1.0f / 60.0f);
            ++frame;
            if (next >= run.sampleCount || run.samples[next].frame != frame)
                continue;
            const Sample& sample = run.samples[next++];
            position = fmaxf(position, Distance(state.position, sample.position));
            velocity = fmaxf(velocity, Distance(state.velocity, sample.velocity));
            spin = fmaxf(spin, Distance(state.angularVelocity, sample.angularVelocity));
            up = fmaxf(up, Distance(state.up, sample.up));
            rpm = fmaxf(rpm, fabsf(state.displayRpm - sample.displayRpm));
            steer = fmaxf(steer, fabsf(state.steerAngle - sample.steerAngle));
            gears += state.gear != sample.gear;
            float worst = 0.0f;
            for (const float part : state.damage)
                worst = fmaxf(worst, part);
            damage = fmaxf(damage, fabsf(worst - sample.damage));
            wrecks += state.wrecked != (sample.wrecked != 0);
        }
    printf("  %-12s %3d frames: position %.2e m, velocity %.2e m/s, spin %.2e rad/s, up %.2e, rpm %.2e, steer %.2e, gear %d, damage %.2e\n",
           run.name, frame, position, velocity, spin, up, rpm, steer, gears, damage);
    // Not-a-number must fail too, hence the negated comparisons.
    if (next != run.sampleCount || !(position < 0.02f) || !(velocity < 0.02f) || !(spin < 0.02f) || !(up < 0.01f) ||
        !(rpm < 10.0f) || !(steer < 0.002f) || gears != 0 ||
        !(damage < 0.01f) || wrecks != 0)
    {
        fprintf(stderr, "FAIL: %s deviates from the original step\n", run.name);
        ++g_failures;
    }
}

// The tornado: its push (0x00681540), and that it takes a vehicle after a second (0x00528E40)
void TestStorm()
{
    const auto check = [](bool ok, const char* what)
    {
        if (!ok)
            fprintf(stderr, "FAIL: storm: %s\n", what), ++g_failures;
    };
    RetailStorm storm;
    float f[3];
    const float outside[3] = {52.0f, 0.0f, 0.0f}, east[3] = {40.0f, 0.0f, 0.0f}, high[3] = {0.0f, 200.0f, 0.0f};
    check(!RetailStormForce(storm, outside, 1.0f, 1000.0f, f) && RetailStormForce(storm, outside, 3.0f, 1000.0f, f), "its reach");
    check(RetailStormForce(storm, east, 1.0f, 1000.0f, f) && fabsf(f[0] + 6000.0f) < 1.0f && fabsf(f[1] - 4500.0f) < 1.0f &&
              fabsf(f[2] - 7500.0f) < 1.0f, "inwards, up and from +x towards +z at the ground");
    check(RetailStormForce(storm, high, 1.0f, 1000.0f, f) && fabsf(f[1] - 1.15f * 30000.0f) < 1.0f, "outwards high up");
    check(RetailStormForce(storm, east, 1.0f, 10.0f, f) && fabsf(sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]) - 1500.0f) < 1.0f,
          "at most 150 m/s^2");

    Vehicle vehicle(0);
    Plane plane = {0.0f, 0.0f};
    RetailGround ground;
    ground.user = &plane;
    ground.triangles = &PlaneTriangles;
    ground.below = &PlaneBelow;
    float tarmac[kRetailSurfaceSlots] = {};
    tarmac[0] = 1.0f;
    RetailWheelSurface surfaces[kRetailMaxWheels];
    for (int w = 0; w < kRetailMaxWheels; ++w)
        surfaces[w] = MixRetailSurface(tarmac, 0.0f);
    RetailVehicleDynamics state;
    const float at[3] = {0.0f, 0.0f, 0.0f}, up[3] = {0.0f, 1.0f, 0.0f};
    PlaceRetailVehicle(&state, vehicle.setup, at, up, 0.0f);
    storm.force = 0.0f; // Only the taking
    storm.at[0] = 20.0f;
    RetailVehicleInput input;
    input.storm = &storm;
    int taken = 0;
    for (int i = 1; i <= 120; ++i)
    {
        StepRetailVehicle(&state, vehicle.setup, input, surfaces, ground, 1.0f / 60.0f);
        if (state.carried && taken == 0)
            taken = i;
    }
    const float seconds = static_cast<float>(120 - taken) / 60.0f;
    const float expected = 3.0f * -vehicle.params[288] * seconds;
    check(taken >= 60 && taken <= 62 && state.wrecked, "taken after a second");
    check(fabsf(state.velocity[1] - expected) < 0.1f * expected, "rises with three times its weight");
    storm.at[0] = 60.0f;
    PlaceRetailVehicle(&state, vehicle.setup, at, up, 0.0f);
    for (int i = 0; i < 120; ++i)
        StepRetailVehicle(&state, vehicle.setup, input, surfaces, ground, 1.0f / 60.0f);
    check(!state.carried && !state.wrecked && state.stormTime == 0.0f, "left alone 60 m away");
}
} // namespace

int main()
{
    fesetround(FE_DOWNWARD); // The vectors were recorded in the rounding mode the game sets
    for (const Run& run : kRuns)
        Compare(run);
    ComparePlacement();
    TestStorm();
    if (g_failures == 0)
        printf("retail_vehicle_dynamics_test OK\n");
    return g_failures == 0 ? 0 : 1;
}
