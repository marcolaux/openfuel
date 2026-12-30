// How the original draws a vehicle that runs the simulation: a bike's body leans further than the simulated one, and
// front wheels and wheel heights follow smoothly. Nothing here feeds back into the simulation.
#pragma once

#include "fuelgx/retail_vehicle_dynamics.h"

namespace fuelgx
{

struct DrawnVehicle
{
    bool ready = false; // False = draw the simulated pose

    // The body turns about the origin of the model
    float left[3] = {1.0f, 0.0f, 0.0f}, up[3] = {0.0f, 1.0f, 0.0f}, forward[3] = {0.0f, 0.0f, 1.0f};
    float originShift[3] = {}; // From the simulated to the drawn origin of the body

    bool leaning = false; // `lean` is known
    float lean = 0.0f;    // Bikes: roll of the body, > 0 lowers the right side
    float wheelAxis[2][3] = {{0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}}; // Wheels 0 and 2: rolling direction, body space
    float steerRad[2] = {}; // Its angle, > 0 to the left
    float compression[kRetailMaxWheels] = {};                         // Per wheel of RetailVehicleDynamics
};

// After each step of the simulation (0x00529CE0, 0x005CAF40). `params` = VehiclePP values, `steer` = the stick, -1..1.
void StepDrawnVehicle(DrawnVehicle* drawn, const RetailVehicleDynamics& d, const float* params, float steer, float dt);

// After a vehicle was put somewhere else (0x005273B0)
void PlaceDrawnVehicle(DrawnVehicle* drawn, const RetailVehicleDynamics& d, const float* params);

} // namespace fuelgx
