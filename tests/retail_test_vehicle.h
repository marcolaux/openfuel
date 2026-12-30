// The made-up vehicles of retail_vehicle_dynamics_vectors.h as VehicleSpecEntry, for tests that need something to drive.
#pragma once

#include "fuelgx/vehicle_specs.h"
#include "retail_vehicle_dynamics_vectors.h"

namespace retail_test
{

template <size_t N>
std::vector<float> Params(const retail_vectors::Param (&list)[N])
{
    std::vector<float> values(static_cast<size_t>(fuelgx::kRetailVehicleParamCount), 0.0f);
    for (const retail_vectors::Param& p : list)
        values[static_cast<size_t>(p.number)] = p.value;
    return values;
}

// What the computer drivers plan with: top speeds in km/h, seconds to 100 km/h, climb angle; size of all boxes
inline void SetDriverData(fuelgx::VehicleSpecEntry* spec)
{
    const float data[][2] = {{619, 160.0f}, {620, 120.0f}, {623, 5.0f}, {624, 6.0f}, {626, 45.0f}};
    for (const auto& d : data)
        spec->retailParams[static_cast<size_t>(d[0])] = d[1];
    spec->retailShape.width = 2.0f * spec->retailShape.outerHalfExtents[0];
    spec->retailShape.length = 2.0f * spec->retailShape.outerHalfExtents[2];
}

inline fuelgx::VehicleSpecEntry CarSpec()
{
    fuelgx::VehicleSpecEntry spec;
    spec.hasPhysics = true;
    spec.vehClass = "MUSCLE";
    spec.terrainType = "ROAD";
    spec.physics.massKg = 1200.0f;
    spec.retailParams = Params(retail_vectors::kCarParams);
    spec.retailShape = retail_vectors::CarGeometry();
    SetDriverData(&spec);
    return spec;
}

inline fuelgx::VehicleSpecEntry BikeSpec()
{
    fuelgx::VehicleSpecEntry spec;
    spec.hasPhysics = true;
    spec.vehClass = "BIKE";
    spec.terrainType = "OFF";
    spec.physics.massKg = 200.0f;
    spec.retailParams = Params(retail_vectors::kBikeParams);
    spec.retailShape = retail_vectors::BikeGeometry();
    SetDriverData(&spec);
    return spec;
}

} // namespace retail_test
