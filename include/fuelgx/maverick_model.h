// fuelgx/maverick_model.h
//
// The model of the Maverick whose zone is near, in free ride (docs/VEHICLE_DYNAMICS.md, "Free-ride traffic"). It stands behind the
// shared vehicles in their catalog, but has a scene of its own, which goes when the zone is left. The 15 zones lie so far apart that
// there is never more than one.
#pragma once

#ifdef __vita__

#include "fuelgx/ai_traffic.h"
#include "fuelgx/background_job.h"
#include "fuelgx/pilot_vehicle_stream.h"

namespace fuelgx
{

class MaverickModel
{
public:
    // What the shared vehicles are kept in; the same for all calls.
    struct Shared
    {
        const MultiCategoryVehicleBank* bank = nullptr;
        const VehicleSpecDatabase* specs = nullptr;
        const SharedEnvCubemap* reflections = nullptr;
        VehicleCatalog* catalog = nullptr;
        std::vector<int32_t>* specIndices = nullptr;
        HubTrafficPack* traffic = nullptr;
    };

    // In every picture of the free ride: reads the model in a thread of its own, uploads it over several pictures, lets it go when its zone is
    // far. `wait`: it is there when this returns.
    void Update(Renderer* r, const Shared& shared, const std::vector<HubTrafficZoneDef>& zones, const Vec3f& player, bool wait = false);
    // Before the shared vehicles change, and at the end.
    void Release(Renderer* r, const Shared& shared);

    // For the drawing: its place in the catalog, if it is there, and its scene.
    ExtraVehicleModel Extra() const { return {m_index, &m_scene, &m_gpu}; }

private:
    void Read();
    bool Upload(Renderer* r, const Shared& shared);
    void Fail(Renderer* r);

    uint32_t m_mesh = 0u; // Of the zone near which one is, 0: none
    uint32_t m_index = kNoExtraVehicle;
    DpcScene m_scene;
    GxmUploadedScene m_gpu;
    bool m_uploading = false;
    bool m_nextTextures = false; // else the meshes
    uint32_t m_longestMicros = 0u; // of what one picture had to do

    // The job's while it runs
    const MultiCategoryVehicleBank* m_bank = nullptr;
    int32_t m_spec = -1;
    bool m_read = false;
    uint32_t m_readMicros = 0u;
    VehicleCatalog m_catalog;
    MultiCategoryShowcaseStats m_stats;
    BackgroundJob m_job; // last: its end comes before that of the data
};

} // namespace fuelgx

#endif // __vita__
