#include "fuelgx/coarse_shadow.h"

#ifdef __vita__

#include <algorithm>
#include <memory>
#include <string.h>
#include <utility>
#include <vector>

#include "fuelgx/background_job.h"
#include "fuelgx/coarse_mesh.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/heap_room.h"
#include "fuelgx/renderer.h"
#include "fuelgx/tunable.h"
#include "fuelgx/vita_platform.h"
#include "gxm_internal.h"

namespace fuelgx
{
namespace
{

// > 0: millimetres the surface may move. Read when a vehicle is loaded; after that 0 switches back to the full mesh at once.
tune::Tunable gCoarseShadow("coarseshadow", 0);

constexpr uint32_t kDirections = 32u;
constexpr float kTexel = 0.025f; // metres; those of the shadow map are 0.07 to 0.11 in races
constexpr uint32_t kWorkBytes = 6u * 1024u * 1024u; // of the heap while the thread is at it

struct Piece
{
    uint32_t meshIndex = 0u, groupIndex = 0u;
    int32_t baseVertex = 0;
    bool bothSides = false;
    bool standing = false; // a vehicle, not its driver
    std::vector<float> vertices; // position and bone slot
    std::vector<uint16_t> list;  // full, then coarse
    uint32_t before = 0u;        // triangles
};

struct Request
{
    GxmUploadedScene* target = nullptr;
    std::vector<Piece> pieces;
    float error = 0.0f;
    uint32_t micros = 0u;
};

std::vector<std::unique_ptr<Request>> g_waiting; // the game's thread only
std::unique_ptr<Request> g_atWork;               // the thread's between Start() and TakeResult()
BackgroundJob g_job;
bool g_open = false;

void Work()
{
    const uint64_t start = platform::GetProcessTimeMicros();
    for (Piece& p : g_atWork->pieces)
    {
        const CoarseSource source = {reinterpret_cast<const uint8_t*>(p.vertices.data()), static_cast<uint32_t>(p.vertices.size() / 4u),
                                     16u, 12u};
        p.list = CoarseCaster(source, p.list, kDirections, kTexel, p.bothSides, p.standing, g_atWork->error);
        std::vector<float>().swap(p.vertices);
    }
    g_atWork->micros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
}

void Finish(Renderer* r, Request& done)
{
    size_t indices = 0u;
    uint32_t before = 0u;
    for (const Piece& p : done.pieces)
    {
        indices += p.list.size();
        before += p.before;
    }
    IndexBuffer* ib = indices ? r->CreateIndexBuffer(static_cast<uint32_t>(indices), BufferPoolManaged | BufferWriteOnly) : nullptr;
    if (!ib)
        return;
    GxmUploadedScene& scene = *done.target;
    scene.indexBuffers.push_back(ib); // freed with the scene
    uint16_t* to = static_cast<uint16_t*>(gxm::LockIndexBuffer(ib, 0u, 0u, 0u));
    if (!to)
        return;
    scene.coarseMeshes.assign(scene.submeshes.size(), EngineMesh());
    uint32_t at = 0u;
    for (const Piece& p : done.pieces)
    {
        memcpy(to + at, p.list.data(), p.list.size() * sizeof(uint16_t));
        for (size_t i = 0u; i < scene.submeshes.size(); ++i)
        {
            const GxmDrawSubmesh& sub = scene.submeshes[i];
            if (sub.isSurface || sub.meshIndex != p.meshIndex || sub.groupIndex != p.groupIndex)
                continue;
            EngineMesh& mesh = scene.coarseMeshes[i];
            mesh = sub.mesh;
            mesh.indices = ib;
            mesh.primType = PrimitiveTriangleList;
            mesh.startIndex = at;
            mesh.primCount = static_cast<uint32_t>(p.list.size() / 3u);
        }
        at += static_cast<uint32_t>(p.list.size());
    }
    gxm::UnlockIndexBuffer(ib);
    FUELGX_LOG("[shadow] coarse caster: %u of %u triangles, %u ms in the background\n", static_cast<unsigned>(indices / 3u),
               static_cast<unsigned>(before), static_cast<unsigned>(done.micros / 1000u));
}

} // namespace

void AskCoarseShadow(const DpcScene& scene, GxmUploadedScene* target)
{
    ForgetCoarseShadow(target);
    if (gCoarseShadow.get() <= 0 || !target || !HeapHasRoom(kWorkBytes, "coarse shadow"))
        return;
    std::unique_ptr<Request> request(new Request());
    request->target = target;
    request->error = 0.001f * static_cast<float>(gCoarseShadow.get());
    for (const GxmDrawSubmesh& sub : target->submeshes)
    {
        if (sub.isSurface || !sub.usesSkinning || (sub.mesh.shaderId != 2u && sub.mesh.shaderId != 4u))
            continue; // the two formats with four float bone slots at +28
        const DpcMesh& mesh = scene.meshes[sub.meshIndex];
        const DpcDrawGroup& g = mesh.groups[sub.groupIndex];
        const DpcVertexStream& vb = mesh.vbs[g.vbIndex];
        const std::vector<uint16_t>& ib = mesh.ibs[g.ibIndex].indices;
        const bool strip = g.primType == PrimitiveTriangleStrip;
        const uint32_t stride = sub.mesh.stride;
        if (stride < 32u || g.startIndex + (strip ? g.primCount + 2u : 3u * g.primCount) > ib.size())
            continue;
        Piece p;
        p.meshIndex = sub.meshIndex;
        p.groupIndex = sub.groupIndex;
        p.before = g.primCount;
        const DpcMaterial* material = scene.FindMaterial(g.materialLinkId);
        p.bothSides = material && MaterialDrawsTwoSided(material->flags);
        p.standing = sub.mesh.shaderId == 2u;
        uint32_t most = 0u;
        for (uint32_t t = 0u; t < g.primCount; ++t)
        {
            const uint32_t first = g.startIndex + (strip ? t : 3u * t), odd = strip ? t & 1u : 0u;
            for (const uint16_t v : {ib[first], ib[first + 1u + odd], ib[first + 2u - odd]})
            {
                p.list.push_back(v);
                most = std::max<uint32_t>(most, v);
            }
        }
        const int64_t end = static_cast<int64_t>(g.baseVertexIndex) + most;
        if (g.baseVertexIndex < 0 || static_cast<size_t>(end + 1) * stride > vb.bytes.size())
            continue;
        p.vertices.resize(4u * (static_cast<size_t>(most) + 1u));
        for (uint32_t v = 0u; v <= most; ++v)
        {
            const uint8_t* from = vb.bytes.data() + static_cast<size_t>(g.baseVertexIndex + static_cast<int32_t>(v)) * stride;
            memcpy(&p.vertices[4u * v], from, 12u);
            memcpy(&p.vertices[4u * v + 3u], from + 28u, 4u);
        }
        request->pieces.push_back(std::move(p));
    }
    if (!request->pieces.empty())
        g_waiting.push_back(std::move(request));
}

void ForgetCoarseShadow(const GxmUploadedScene* target)
{
    for (size_t i = g_waiting.size(); i-- > 0u;)
        if (g_waiting[i]->target == target)
            g_waiting.erase(g_waiting.begin() + static_cast<std::ptrdiff_t>(i));
    if (g_atWork && g_atWork->target == target)
        g_atWork->target = nullptr; // the thread does not look at it
}

void StepCoarseShadow(Renderer* r)
{
    if (g_atWork)
    {
        if (!g_job.TakeResult(false))
            return;
        if (g_atWork->target)
            Finish(r, *g_atWork);
        g_atWork.reset();
    }
    if (g_waiting.empty())
        return;
    if (!g_open)
        g_open = g_job.Open("fuelgx_shadow", 10, Work, 64);
    if (!g_open)
    {
        g_waiting.clear();
        return;
    }
    g_atWork = std::move(g_waiting.front());
    g_waiting.erase(g_waiting.begin());
    g_job.Start();
}

const EngineMesh* CasterMesh(const GxmUploadedScene& scene, size_t index)
{
    return index < scene.coarseMeshes.size() && scene.coarseMeshes[index].stream0 && gCoarseShadow.get() > 0 ? &scene.coarseMeshes[index]
                                                                                                         : &scene.submeshes[index].mesh;
}

} // namespace fuelgx

#endif // __vita__
