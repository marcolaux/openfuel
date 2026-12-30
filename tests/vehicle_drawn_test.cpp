// The drawn pose (src/vehicle_drawn.cpp) against values of the original game on made-up vehicles
// (tests/vehicle_drawn_vectors.h). The drawn state runs freely over the frames of a run.
#include "vehicle_drawn_vectors.h"

#include "fuelgx/vehicle_drawn.h"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace fuelgx;

namespace
{

float Worst(const float* a, const float* b, int n)
{
    float worst = 0.0f;
    for (int i = 0; i < n; ++i)
        worst = std::fmax(worst, std::fabs(a[i] - b[i]));
    return worst;
}

} // namespace

int main()
{
    int failures = 0;
    for (const drawn_vectors::Run& run : drawn_vectors::kRuns)
    {
        if (run.wheelCount > kRetailMaxWheels)
        {
            std::printf("vehicle_drawn %-10s skipped: %d wheels\n", run.name, run.wheelCount);
            continue;
        }
        float params[kRetailVehicleParamCount] = {};
        for (int i = 0; i < run.paramCount; ++i)
            params[run.params[i].number] = run.params[i].value;
        DrawnVehicle drawn;
        std::memcpy(drawn.wheelAxis, run.wheelAxis, sizeof(drawn.wheelAxis));
        std::memcpy(drawn.compression, run.travel, sizeof(drawn.compression));
        float body = 0.0f, lean = 0.0f, axis = 0.0f, travel = 0.0f, extra = 0.0f;
        for (int f = 0; f < run.frameCount; ++f)
        {
            const drawn_vectors::Frame& in = run.frames[f];
            static RetailVehicleDynamics d;
            d = RetailVehicleDynamics();
            std::memcpy(d.left, in.left, sizeof(in.left));
            std::memcpy(d.up, in.up, sizeof(in.up));
            std::memcpy(d.forward, in.forward, sizeof(in.forward));
            std::memcpy(d.velocity, in.velocity, sizeof(in.velocity));
            std::memcpy(d.angularVelocity, in.angularVelocity, sizeof(in.angularVelocity));
            std::memcpy(d.smoothedGround, in.ground, sizeof(in.ground));
            d.steerLinear = in.steerLinear;
            d.speed = in.speed;
            d.forwardSpeed = in.forwardSpeed;
            d.wheelCount = run.wheelCount;
            d.wrecked = in.wrecked != 0;
            for (int w = 0; w < run.wheelCount; ++w)
            {
                std::memcpy(d.wheels[w].drawnAxis, in.wheels[w].drawnAxis, sizeof(d.wheels[w].drawnAxis));
                d.wheels[w].compression = in.wheels[w].compression;
                d.wheels[w].shownCompression = in.wheels[w].shownCompression;
            }
            StepDrawnVehicle(&drawn, d, params, in.steer, in.dt);
            body = std::fmax(body, Worst(drawn.left, in.drawnLeft, 3));
            body = std::fmax(body, Worst(drawn.up, in.drawnUp, 3));
            body = std::fmax(body, Worst(drawn.forward, in.drawnForward, 3));
            extra = std::fmax(extra, Worst(drawn.left, in.left, 3));
            if (params[29] > 1.0f)
                lean = std::fmax(lean, std::fabs(drawn.lean - in.lean));
            for (int side = 0; side < 2; ++side)
                axis = std::fmax(axis, Worst(drawn.wheelAxis[side], in.wheelAxis[side], 3));
            travel = std::fmax(travel, Worst(drawn.compression, in.travel, run.wheelCount));
        }
        // Near level the original's roll (an `acos`) is only good to about 1e-5
        const bool ok = body < 3.0e-5f && lean < 3.0e-5f && axis < 1.0e-5f && travel < 1.0e-5f;
        failures += ok ? 0 : 1;
        std::printf("vehicle_drawn %-10s %s: body %.1e lean %.1e axis %.1e travel %.1e (body turned %.2f from the "
                    "simulated one)\n",
                    run.name, ok ? "ok" : "FAILED", body, lean, axis, travel, extra);
    }
    return failures == 0 ? 0 : 1;
}
