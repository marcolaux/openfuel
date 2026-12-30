// tests/retail_camera_test.cpp
//
// The player camera against the original function (retail_camera_vectors.h): all three views, acceleration, turns, a slide,
// jumps, stick look and recentring, view changes, boost, braking and driving backwards.
#include "fuelgx/retail_camera.h"

#include <math.h>
#include <stdio.h>

#include <algorithm>

#include "retail_camera_vectors.h"

using namespace fuelgx;

namespace
{

int g_failures = 0;

#define CHECK(cond, ...)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

double Ground(double x, double z)
{
    return 0.06 * x - 0.04 * z + 0.6 * sin(0.09 * z) * cos(0.07 * x);
}

float GroundHeight(void*, const float position[3], bool* onObject)
{
    *onObject = false;
    return static_cast<float>(Ground(position[0], position[2]));
}

struct Params
{
    float values[1000] = {};
    Params()
    {
        for (const camera_vectors::Param& p : camera_vectors::kParams)
            values[p.number] = p.value;
    }
};

double Distance(const float a[3], const float b[3])
{
    return sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

void TestAgainstOriginal()
{
    const Params params;
    RetailCameraWorld world;
    world.groundHeight = &GroundHeight;
    RetailCameraState camera;
    camera.clearance = 0.5f;
    camera.hasClearance = true;

    // Not a divisor of the 1 s the view stays turned: the original rounds down and would end it one frame apart
    const double dt = 0.017;
    double yaw = 0.3, x = 10.0, z = -20.0, h = 0.5, vy = 0.0, speed = 0.0, air = 0.0, last[3] = {};
    double y = Ground(x, z) + h;
    int frame = 0;
    const camera_vectors::Sample* sample = camera_vectors::kSamples;
    const camera_vectors::Sample* const end = sample + sizeof(camera_vectors::kSamples) / sizeof(*sample);
    double worstEye = 0.0, worstTarget = 0.0, worstFov = 0.0, worstRoll = 0.0;
    for (const camera_vectors::Segment& s : camera_vectors::kSegments)
    {
        if (s.jump > 0.0)
        {
            vy = s.jump;
            air = 1e-3;
        }
        for (int i = 0; i < s.frames; ++i)
        {
            yaw += s.yawRate * dt;
            speed += s.accel * dt;
            const double nx = x + sin(yaw) * speed * dt, nz = z + cos(yaw) * speed * dt;
            if (air > 0.0)
            {
                vy -= 9.81 * dt;
                h += vy * dt;
                air += dt;
                if (h < 0.5)
                {
                    h = 0.5;
                    air = 0.0;
                }
            }
            const double ny = Ground(nx, nz) + h;
            const double velocity[3] = {(nx - x) / dt, (ny - y) / dt, (nz - z) / dt};
            x = nx;
            y = ny;
            z = nz;
            const double sy = sin(yaw / 2), cy = cos(yaw / 2), sx = sin(s.pitch / 2), cx = cos(s.pitch / 2);
            const double sz = sin(s.roll / 2), cz = cos(s.roll / 2);
            const double q[4] = {cy * sx * cz + sy * cx * sz, sy * cx * cz - cy * sx * sz, cy * cx * sz - sy * sx * cz,
                                 cy * cx * cz + sy * sx * sz};
            const double position[3] = {x, y, z};

            RetailCameraVehicle car;
            for (int k = 0; k < 4; ++k)
                car.orientation[k] = static_cast<float>(q[k]);
            for (int k = 0; k < 3; ++k)
            {
                car.position[k] = static_cast<float>(position[k]);
                car.velocity[k] = static_cast<float>(velocity[k]);
                car.frameAccel[k] = static_cast<float>((velocity[k] - last[k]) / dt);
                last[k] = velocity[k];
            }
            car.angularVelocity[1] = static_cast<float>(s.yawRate);
            car.gear = s.gear;
            car.sliding = s.sliding != 0 && !(air > 0.0);
            car.wheelContact = !(air > 0.0);
            car.boost = s.boost != 0;
            car.airTime = static_cast<float>(air);
            car.height = static_cast<float>(h);
            if (i == 0 && s.nextView)
                camera.view = NextRetailCameraView(camera.view);
            StepRetailCamera(&camera, params.values, car, world, s.lookX, s.lookY, static_cast<float>(dt));

            ++frame;
            if (sample == end || sample->frame != frame)
                continue;
            CHECK(static_cast<int>(camera.view) == sample->view, "frame %d: view %d", frame, static_cast<int>(camera.view));
            const double eye = Distance(camera.eye, sample->eye), target = Distance(camera.target, sample->target);
            // The target of the hood view is 100 m away
            CHECK(eye < 0.005 && target < 0.02, "frame %d view %d: eye off by %.4f m, target by %.4f m", frame,
                  sample->view, eye, target);
            CHECK(fabs(camera.fov43Deg - sample->fov43) < 0.002, "frame %d: fov %.4f, original %.4f", frame,
                  static_cast<double>(camera.fov43Deg), static_cast<double>(sample->fov43));
            CHECK(fabs(camera.rollRad - sample->roll) < 1e-4, "frame %d: roll %.6f, original %.6f", frame,
                  static_cast<double>(camera.rollRad), static_cast<double>(sample->roll));
            CHECK(fabs(camera.nearZ - sample->nearZ) < 0.005, "frame %d: near %.4f, original %.4f", frame,
                  static_cast<double>(camera.nearZ), static_cast<double>(sample->nearZ));
            worstEye = std::max(worstEye, eye);
            worstTarget = std::max(worstTarget, target);
            worstFov = std::max(worstFov, static_cast<double>(fabsf(camera.fov43Deg - sample->fov43)));
            worstRoll = std::max(worstRoll, static_cast<double>(fabsf(camera.rollRad - sample->roll)));
            ++sample;
        }
    }
    CHECK(sample == end, "samples left over");
    printf("retail_camera_test: %d frames, worst eye %.2f mm, target %.2f mm, fov %.5f deg, roll %.6f rad\n", frame,
           worstEye * 1000.0, worstTarget * 1000.0, worstFov, worstRoll);
}

int WallContact(void*, const float centre[3], float radius, RetailCameraContact* out, int maxContacts)
{
    const float gap = centre[2] + 2.0f; // Solid below z = -2
    if (gap >= radius || maxContacts < 1)
        return 0;
    *out = {{centre[0], centre[1], -2.0f}, {0.0f, 0.0f, 1.0f}, gap};
    return 1;
}

float FlatGround(void*, const float*, bool* onObject)
{
    *onObject = false;
    return 0.0f;
}

void TestWallAndCut()
{
    const Params params;
    RetailCameraWorld world;
    world.groundHeight = &FlatGround;
    RetailCameraVehicle car;
    car.position[1] = car.height = 0.5f;
    RetailCameraState free;
    for (int i = 0; i < 30; ++i)
        StepRetailCamera(&free, params.values, car, world, 0.0f, 0.0f, 1.0f / 60.0f);
    CHECK(free.eye[2] < -2.2f, "rest eye z %.3f", static_cast<double>(free.eye[2]));

    world.contacts = &WallContact;
    RetailCameraState blocked;
    car.velocity[2] = -3.0f; // Reversing towards the wall
    for (car.position[2] = 6.0f; car.position[2] > 0.0f; car.position[2] -= 0.05f)
        StepRetailCamera(&blocked, params.values, car, world, 0.0f, 0.0f, 1.0f / 60.0f);
    car.position[2] = car.velocity[2] = 0.0f;
    CHECK(blocked.eye[2] > -2.0f, "the camera must stay on this side of the wall, eye z %.3f",
          static_cast<double>(blocked.eye[2]));

    // A cut puts the camera at rest behind the new place at once
    world.contacts = nullptr;
    car.position[0] = 500.0f;
    free.snap = true;
    StepRetailCamera(&free, params.values, car, world, 0.0f, 0.0f, 1.0f / 60.0f);
    CHECK(fabsf(free.eye[0] - 500.0f) < 0.05f && !free.snap, "eye x %.3f after a cut", static_cast<double>(free.eye[0]));
}

void TestHelpers()
{
    CHECK(fabsf(RetailVerticalFovDeg(90.0f) - 73.7398f) < 1e-3f, "4:3 conversion");
    CHECK(RetailLookAxis(0.5f) == 0.0f && RetailLookAxis(-0.4f) == 0.0f, "dead zone of the camera stick");
    CHECK(fabsf(RetailLookAxis(1.0f) - 0.5f) < 1e-6f && fabsf(RetailLookAxis(-0.75f) + 0.25f) < 1e-6f, "camera stick");
    CHECK(RetailLookAxis(NAN) == 0.0f, "camera stick, not a number");
    RetailCameraView view = RetailCameraView::Near;
    view = NextRetailCameraView(view);
    CHECK(view == RetailCameraView::Hood, "near -> hood");
    view = NextRetailCameraView(view);
    CHECK(view == RetailCameraView::Far, "hood -> far");
    CHECK(NextRetailCameraView(view) == RetailCameraView::Near, "far -> near");
}

} // namespace

int main()
{
    TestAgainstOriginal();
    TestWallAndCut();
    TestHelpers();
    if (g_failures)
    {
        printf("retail_camera_test: %d FAILURES\n", g_failures);
        return 1;
    }
    printf("retail_camera_test: PASS\n");
    return 0;
}
