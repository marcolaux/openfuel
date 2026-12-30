#include "fuelgx/mesh_order.h"

#ifdef __vita__

#include <atomic>

#include "fuelgx/tunable.h"
#include "fuelgx/vita_platform.h"
#include "gxm_internal.h"

namespace fuelgx
{
namespace
{

tune::Tunable gTriOrder("triorder", 0); // read when a mesh is loaded: `set` in perf.cfg before the start
std::atomic<uint32_t> g_streamedMeshes{0u}, g_streamedTriangles{0u}, g_streamedMicros{0u};

} // namespace

void OrderSceneTriangles(DpcScene* scene, bool world, const char* what)
{
    const int level = gTriOrder.get();
    if (level <= 0 || !scene || scene->meshes.empty())
        return;
    const uint64_t start = platform::GetProcessTimeMicros();
    const auto blended = [scene](uint32_t link) {
        const DpcMaterial* m = scene->FindMaterial(link);
        return !m || (m->flags & kMaterialBlended) != 0u;
    };
    TriangleOrder order(kOrderKept);
    VertexWorkScratch scratch;
    OrderedTriangles sum;
    for (DpcMesh& mesh : scene->meshes)
    {
        OrderMeshTriangles(&mesh, blended, &order, &scratch, &sum);
        if (world && level >= 2)
            RenumberMeshVertices(&mesh);
    }
    FUELGX_LOG("[order] %s: %u of %u triangles sorted, vertices worked on %u -> %u, %u us\n", what, static_cast<unsigned>(sum.sorted),
               static_cast<unsigned>(sum.seen), static_cast<unsigned>(sum.before), static_cast<unsigned>(sum.after),
               static_cast<unsigned>(platform::GetProcessTimeMicros() - start));
}

void OrderStreamedMesh(DpcMesh* mesh, bool (*blended)(void* user, uint32_t materialLinkId), void* user)
{
    const int level = gTriOrder.get();
    if (level <= 0)
        return;
    const uint64_t start = platform::GetProcessTimeMicros();
    TriangleOrder order(kOrderKept);
    VertexWorkScratch scratch;
    OrderedTriangles sum;
    OrderMeshTriangles(mesh, [=](uint32_t link) { return blended(user, link); }, &order, &scratch, &sum);
    if (level >= 2)
        RenumberMeshVertices(mesh);
    // Several threads read; the sums are for the log only.
    const uint32_t micros = g_streamedMicros += static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
    const uint32_t seen = g_streamedTriangles += sum.seen, meshes = ++g_streamedMeshes;
    if (meshes % 256u == 0u)
        FUELGX_LOG("[order] %u meshes of the world so far: %u triangles, %u us\n", static_cast<unsigned>(meshes),
                   static_cast<unsigned>(seen), static_cast<unsigned>(micros));
}

} // namespace fuelgx

#endif
