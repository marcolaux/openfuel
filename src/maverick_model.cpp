// maverick_model.cpp - see maverick_model.h
#ifdef __vita__

#include "fuelgx/maverick_model.h"

#include <algorithm>
#include <psp2/kernel/processmgr.h>

#include "fuelgx/heap_room.h"
#include "fuelgx/ingame_vehicle.h"
#include "gxm_internal.h"

namespace fuelgx
{

namespace
{
constexpr uint32_t kHandleBase = 0x32000000u;       // between the shared vehicles' and the player's (kDefaultPlayerVehicleHandleBase)
constexpr uint32_t kTexturesPerPicture = 128u * 1024u;
constexpr uint32_t kMaxSceneBytes = 1536u * 1024u;  // The largest of the 15 has 1.2 MiB
} // namespace

// The same detail and texture sizes as the shared vehicles
void MaverickModel::Read()
{
    const uint64_t start = sceKernelGetProcessTimeWide();
    m_read = false;
    if (HeapHasRoom(2u * kMaxSceneBytes, "Maverick") && GpuHasRoom(kMaxSceneBytes))
    {
        MultiCategoryShowcaseOptions options;
        options.maxTotalSceneBytes = kMaxSceneBytes;
        options.maxDiffuseDim = 256u;
        options.maxAuxTextureDim = 128u;
        options.preferredLod = CategoryVehicleLod::Lod3;
        options.raceSpecs = &m_spec;
        options.raceSpecCount = 1u;
        std::vector<int32_t> specs;
        m_read = m_bank->BuildMultiCategoryShowcaseScene(&m_scene, &m_catalog, &specs, &options, &m_stats) &&
                 m_catalog.vehicles.size() == 1u && specs.size() == 1u && specs[0] == m_spec;
    }
    m_readMicros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start);
}

// Some textures, or when all are there the meshes. False: more to do.
bool MaverickModel::Upload(Renderer* r, const Shared& shared)
{
    const uint64_t start = sceKernelGetProcessTimeWide();
    const bool more = m_nextTextures && !UploadSceneBitmaps(&m_scene, &m_gpu, kHandleBase, kTexturesPerPicture);
    const bool meshes = !m_nextTextures;
    m_nextTextures = more;
    const bool uploaded = meshes && UploadSceneToGxm(r, m_scene, &m_gpu, kHandleBase, false, &m_scene);
    if (uploaded)
    {
        if (shared.reflections)
            PatchSceneMaterialsWithEnvCubemap(m_scene, &m_gpu, *shared.reflections, false);
        RegisterChaseCameraSceneHandles(&m_gpu);
        m_index = static_cast<uint32_t>(shared.catalog->vehicles.size());
        shared.catalog->vehicles.push_back(static_cast<VehicleModel&&>(m_catalog.vehicles[0]));
        shared.specIndices->resize(m_index, -1);
        shared.specIndices->push_back(m_spec);
    }
    m_longestMicros = std::max(m_longestMicros, static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start));
    if (!meshes)
        return false;
    if (uploaded)
        FUELGX_LOG("MAVERICK %08x loaded: mesh %u KiB, textures %u KiB, read in %u us, at most %u us in a picture\n",
                   static_cast<unsigned>(m_mesh), static_cast<unsigned>(m_stats.meshBytes / 1024u),
                   static_cast<unsigned>(m_stats.bitmapBytes / 1024u), static_cast<unsigned>(m_readMicros),
                   static_cast<unsigned>(m_longestMicros));
    else
        Fail(r);
    std::vector<DpcBitmap>().swap(m_scene.bitmaps);
    std::vector<DpcMesh>().swap(m_scene.meshes);
    m_catalog = VehicleCatalog();
    return true;
}

void MaverickModel::Fail(Renderer* r)
{
    ReleaseUploadedScene(r, &m_gpu);
    FUELGX_LOG("MAVERICK %08x NOT LOADED, another vehicle of its class stands in\n", static_cast<unsigned>(m_mesh));
}

void MaverickModel::Update(Renderer* r, const Shared& shared, const std::vector<HubTrafficZoneDef>& zones, const Vec3f& player, bool wait)
{
    if (shared.catalog->vehicles.empty())
        return;
    const uint32_t wanted = MaverickToLoad(zones.data(), static_cast<uint32_t>(zones.size()), player, m_mesh);
    if (wanted != m_mesh)
    {
        // Never waits for the thread while driving
        if (m_job.Busy() && !m_job.TakeResult(wait))
            return;
        Release(r, shared);
        m_mesh = wanted;
        m_spec = wanted != 0u ? shared.specs->FindEntryByMeshIdCrc(wanted) : -1;
        const std::vector<int32_t>& have = *shared.specIndices;
        if (m_spec >= 0 && std::find(have.begin(), have.end(), m_spec) == have.end())
        {
            m_bank = shared.bank;
            m_stats = MultiCategoryShowcaseStats();
            if (m_job.Open("fuel_maverick", 2, [this] { Read(); }, 256))
                m_job.Start();
        }
    }
    if (m_job.Busy() && m_job.TakeResult(wait))
    {
        m_job.Stop(); // gives the stack back
        m_uploading = m_nextTextures = m_read;
        m_longestMicros = 0u;
        if (!m_read)
            Fail(r);
    }
    else if (m_uploading)
        m_uploading = !Upload(r, shared);
    while (wait && m_uploading)
        m_uploading = !Upload(r, shared);
    // Until then the vehicle is not there; without its model another one stands in
    shared.traffic->standInFor = m_job.Busy() || m_uploading ? 0u : m_mesh;
}

void MaverickModel::Release(Renderer* r, const Shared& shared)
{
    m_job.Stop(); // lets it end
    if (m_index != kNoExtraVehicle || m_uploading)
    {
        for (HubTrafficVehicle& vehicle : shared.traffic->vehicles)
            if (vehicle.active && vehicle.vehicleModelIdx == m_index)
                vehicle = HubTrafficVehicle();
        if (!m_uploading && shared.catalog->vehicles.size() == m_index + 1u)
        {
            shared.catalog->vehicles.pop_back();
            shared.specIndices->resize(m_index);
        }
        if (!m_uploading)
            UnregisterChaseCameraSceneHandles(&m_gpu);
        ReleaseUploadedScene(r, &m_gpu);
        FUELGX_LOG("MAVERICK %08x released\n", static_cast<unsigned>(m_mesh));
    }
    m_uploading = false;
    m_index = kNoExtraVehicle;
    m_mesh = 0u;
    m_scene = DpcScene();
    m_catalog = VehicleCatalog();
}

} // namespace fuelgx

#endif // __vita__
