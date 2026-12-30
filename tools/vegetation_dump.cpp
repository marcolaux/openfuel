// Host tool: writes the vegetation the port generates around a point, for comparison with the retail trace.
//   vegetation_dump GAME_ROOT x z radius OUT.txt [v [HALF]]
// Lines: "p layer cellX cellZ x y z type quat[4] scale light" per plant and, with "v", "v lod atlas <36 bytes hex>"
// per vertex of its near and far mesh.
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/retail_vegetation.h"
#include "fuelgx/world_streaming.h"

#include <chrono>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>

using namespace fuelgx;

int main(int argc, char** argv)
{
    if (argc < 6)
        return fprintf(stderr, "usage: vegetation_dump GAME_ROOT x z radius OUT.txt [v [HALF]]\n"), 2;
    const std::string root = argv[1];
    const float x = strtof(argv[2], nullptr), z = strtof(argv[3], nullptr), radius = strtof(argv[4], nullptr);
    const std::string usa1 = root + "/WORLD/USA1.DPC";

    SharedArchiveCatalog catalog;
    if (!catalog.AddArchive(usa1.c_str()) || !catalog.AddArchive((root + "/DATAS/SHARED.DPC").c_str()))
        return fprintf(stderr, "cannot index the archives\n"), 1;
    WorldTerrainBuildOptions opts;
    opts.hasExplicitFocus = true;
    opts.explicitFocus = {x, 0.0f, z};
    WorldTerrain terrain;
    if (!LoadWorldTerrainFromFile(usa1.c_str(), &terrain, &opts))
        return fprintf(stderr, "cannot load the terrain\n"), 1;
    RetailVegetation veg;
    auto t0 = std::chrono::steady_clock::now();
    if (!veg.Load(terrain, MakeTerrainCatalogBridge(&catalog)))
        return fprintf(stderr, "cannot load the vegetation\n"), 1;
    // Set NO_CLEARINGS to see what the races and points of interest keep away.
    if (!getenv("NO_CLEARINGS"))
    {
        CareerCatalog career;
        const std::string story = root + "/GameTsc/Story/";
        const auto text = [&](const char* name) {
            std::string s;
            if (FILE* t = fopen((story + name).c_str(), "rb"))
            {
                char buffer[65536];
                for (size_t got; (got = fread(buffer, 1, sizeof(buffer), t)) > 0;)
                    s.append(buffer, got);
                fclose(t);
            }
            return s;
        };
        const std::string hubs = text("hubinfos.tsc"), pois = text("poi.tsc");
        ParseHubInfosFromTscText(hubs.data(), hubs.size(), &career);
        ParsePoiFromTscText(pois.data(), pois.size(), &career);
        std::vector<VegetationClearing> clearings;
        std::vector<RaceCourse> courses;
        for (const char* name : {"miss_official.tsc", "missChallenge.tsc"})
        {
            ParseEmdCoursesFromTscFile((story + name).c_str(), &courses);
            AppendCourseClearings(courses, career, &clearings);
        }
        ExtractMissionCoursesFromDpcFile(usa1.c_str(), &courses);
        AppendCourseClearings(courses, career, &clearings);
        AppendPoiClearings(career, &clearings);
        printf("%zu clearings\n", clearings.size());
        veg.SetClearings(std::move(clearings));
    }
    auto seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(); };
    printf("loaded in %.2f s, %zu trees, %zu bushes\n", seconds(), veg.trees.size(), veg.bushes.size());
    for (size_t i = 0; i < veg.atlasMaterialLinkIds.size(); ++i)
    {
        DpcMaterial m;
        const bool ok = catalog.FindMaterialByLinkId(veg.atlasMaterialLinkIds[i], &m);
        printf("atlas %zu material %08x bitmap %08x flags %08x\n", i, veg.atlasMaterialLinkIds[i],
               ok ? m.textureLinkIds[0] : 0u, ok ? m.flags : 0u);
    }
    FILE* f = fopen(argv[5], "w");
    if (!f)
        return 1;
    t0 = std::chrono::steady_clock::now();
    const int32_t x0 = static_cast<int32_t>(floorf((x - radius) / 20.0f)), x1 = static_cast<int32_t>(floorf((x + radius) / 20.0f));
    const int32_t z0 = static_cast<int32_t>(floorf((z - radius) / 20.0f)), z1 = static_cast<int32_t>(floorf((z + radius) / 20.0f));
    uint32_t count[2] = {}, cells = 0;
    std::vector<uint8_t> bytes;
    for (int layer = 0; layer < 2; ++layer)
        for (int32_t cz = z0; cz <= z1; ++cz)
            for (int32_t cx = x0; cx <= x1; ++cx)
            {
                ++cells;
                const VegetationLayer l = layer ? VegetationLayer::Bushes : VegetationLayer::Trees;
                const VegetationPlant p = veg.PlantAt(l, cx, cz);
                if (!p.type)
                    continue;
                ++count[layer];
                const VegetationTransform t = veg.TransformOf(l, p);
                const float light = veg.GroundLight(p.pos.x, p.pos.z, true);
                fprintf(f, "p %d %d %d %.4f %.4f %.4f %u %.5f %.5f %.5f %.5f %.5f %.5f\n", layer, cx, cz, p.pos.x,
                        p.pos.y, p.pos.z, p.type, t.quat[0], t.quat[1], t.quat[2], t.quat[3], t.scale, light);
                if (argc < 7)
                    continue;
                const VegetationType& type = (layer ? veg.bushes : veg.trees)[p.type - 1u];
                for (int lod = 0; lod < 2; ++lod)
                    for (const VegetationMeshPart& part : (lod ? type.farMesh : type.nearMesh).parts)
                    {
                        bytes.resize(part.vertices.size() * kVegetationVertexStride);
                        EmitVegetationPart(part, t, light, bytes.data());
                        for (size_t k = 0; k < part.vertices.size(); ++k)
                        {
                            fprintf(f, "v %d %u ", lod, part.atlas);
                            for (uint32_t b = 0; b < 36u; ++b)
                                fprintf(f, "%02x", bytes[k * 36u + b]);
                            fputc('\n', f);
                        }
                    }
            }
    printf("%u trees, %u bushes of %u lattice points in %.3f s\n", count[0], count[1], cells, seconds());
    if (argc > 7)
    {
        // Grass of the square "g HALF" metres around the point, lines "g <36 bytes hex>".
        const int32_t half = atoi(argv[7]) / 16 * 16;
        t0 = std::chrono::steady_clock::now();
        uint32_t tufts = 0;
        bytes.clear();
        for (int32_t gz = -half; gz < half; gz += 16)
            for (int32_t gx = -half; gx < half; gx += 16)
                tufts += veg.EmitGrass(static_cast<int32_t>(x) + gx, static_cast<int32_t>(z) + gz, 16, &bytes);
        printf("%u tufts on %d m2 in %.3f s\n", tufts, 4 * half * half, seconds());
        for (size_t k = 0; k < bytes.size(); k += kVegetationVertexStride)
        {
            fprintf(f, "g ");
            for (uint32_t b = 0; b < kVegetationVertexStride; ++b)
                fprintf(f, "%02x", bytes[k + b]);
            fputc('\n', f);
        }
    }
    fclose(f);
    return 0;
}
