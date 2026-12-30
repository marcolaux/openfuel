// Composite surface of the retail ground: which materials cover a point, in which colours, with which road
// decal. Port of FUEL.exe 0x0063E310 (the 20 nodes evaluated for 0x007DCB00) and 0x006AC120.
#include "retail_ground_field.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>

namespace fuelgx
{
namespace retail_ground
{
namespace
{
// Not inside Surface(): the workers enter it at the same time and the compiler's guard is no lock here.
const PlaceCell kNoPlaces;
const CorridorCell kNoCorridors;


// Binary slots of the surface maps (value range 0..1).
constexpr uint32_t kMapGrass = 2, kMapRegionB = 3, kMapRegionA = 4, kMapRegionC = 5, kMapRegionD = 6,
                   kMapGrassTuft = 7, kMapDark = 13;

// Look of the road types; the shape columns are in RoadTypeParams (0x00A677E0, stride 0x200).
struct RoadLook
{
    GroundColour edgeA; // +0x04
    GroundColour edgeB; // +0x14
    float paved;        // +0x38 share of the road that is tarmac
    GroundColour centre; // +0x3C
    float reach;        // +0x60
    float gravel;       // +0x64
    float gravelWorn;   // +0x68
    float widthMin;     // +0x98
    float widthMax;     // +0x9C
    float decalRate;    // +0xB0 texture repeat per half width
    float cutoff;       // +0xD4
};
constexpr RoadLook kRoadLooks[kRoadTypeCount] = {
    {{0.379412f, 0.329412f, 0.247059f}, {0.379412f, 0.329412f, 0.247059f}, 0.0f,
     {0.455294f, 0.395294f, 0.296471f}, 4.0f, 1.0f, 0.66f, 0.33f, 1.0f, 1.0f, 19.0f}, // 0
    {{0.379412f, 0.329412f, 0.247059f}, {0.379412f, 0.329412f, 0.247059f}, 0.0f,
     {0.455294f, 0.395294f, 0.296471f}, 4.0f, 1.0f, 0.66f, 0.33f, 1.0f, 1.0f, 19.0f}, // 1
    {{0.379412f, 0.329412f, 0.247059f}, {0.379412f, 0.329412f, 0.247059f}, 0.0f,
     {0.455294f, 0.395294f, 0.296471f}, 4.0f, 1.0f, 0.66f, 0.33f, 1.0f, 1.0f, 19.0f}, // 2
    {{0.379412f, 0.329412f, 0.247059f}, {0.379412f, 0.329412f, 0.247059f}, 0.0f,
     {0.455294f, 0.395294f, 0.296471f}, 4.0f, 1.0f, 0.66f, 0.33f, 1.0f, 1.0f, 19.0f}, // 3
    {{0.379412f, 0.329412f, 0.247059f}, {0.379412f, 0.329412f, 0.247059f}, 0.0f,
     {0.455294f, 0.395294f, 0.296471f}, 4.0f, 1.0f, 0.66f, 0.33f, 1.0f, 1.0f, 7.0f}, // 4
    {{0.379412f, 0.329412f, 0.247059f}, {0.379412f, 0.329412f, 0.247059f}, 0.0f,
     {0.455294f, 0.395294f, 0.296471f}, 4.0f, 1.0f, 0.66f, 0.33f, 1.0f, 1.0f, 8.0f}, // 5
    {{0.379412f, 0.329412f, 0.247059f}, {0.379412f, 0.329412f, 0.247059f}, 0.0f,
     {0.455294f, 0.395294f, 0.296471f}, 4.0f, 1.0f, 0.66f, 1.0f, 1.0f, 1.0f, 15.0f}, // 6
    {{0.379412f, 0.329412f, 0.247059f}, {0.379412f, 0.329412f, 0.247059f}, 0.0f,
     {0.455294f, 0.395294f, 0.296471f}, 4.0f, 1.0f, 0.66f, 1.0f, 1.0f, 0.33f, 17.0f}, // 7
    {{0.379412f, 0.329412f, 0.247059f}, {0.379412f, 0.329412f, 0.247059f}, 0.0f,
     {0.455294f, 0.395294f, 0.296471f}, 4.0f, 0.66f, 0.33f, 1.0f, 1.0f, 0.33f, 19.0f}, // 8
    {{0.379412f, 0.329412f, 0.247059f}, {0.379412f, 0.329412f, 0.247059f}, 0.0f,
     {0.455294f, 0.395294f, 0.296471f}, 4.0f, 0.33f, 0.0f, 1.0f, 1.0f, 0.33f, 22.0f}, // 9
    {{0.078431f, 0.078431f, 0.078431f}, {0.019608f, 0.019608f, 0.019608f}, 1.0f,
     {0.094118f, 0.094118f, 0.094118f}, 4.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 20.0f}, // 10
    {{0.078431f, 0.078431f, 0.078431f}, {0.019608f, 0.019608f, 0.019608f}, 1.0f,
     {0.094118f, 0.094118f, 0.094118f}, 4.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 22.5f}, // 11
    {{0.078431f, 0.078431f, 0.078431f}, {0.019608f, 0.019608f, 0.019608f}, 1.0f,
     {0.094118f, 0.094118f, 0.094118f}, 4.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 26.0f}, // 12
    {{0.28125f, 0.15f, 0.075f}, {0.28125f, 0.15f, 0.075f}, 0.0f,
     {0.3375f, 0.18f, 0.09f}, 4.0f, 1.0f, 0.66f, 1.0f, 1.0f, 1.0f, 16.0f}, // 13
    {{0.078431f, 0.078431f, 0.078431f}, {0.019608f, 0.019608f, 0.019608f}, 1.0f,
     {0.094118f, 0.094118f, 0.094118f}, 4.0f, 1.0f, 0.66f, 1.0f, 1.0f, 1.0f, 27.0f}, // 14
    {{0.078431f, 0.078431f, 0.078431f}, {0.019608f, 0.019608f, 0.019608f}, 1.0f,
     {0.094118f, 0.094118f, 0.094118f}, 4.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 18.0f}, // 15
    {{0.28125f, 0.15f, 0.075f}, {0.28125f, 0.15f, 0.075f}, 0.0f,
     {0.3375f, 0.18f, 0.09f}, 4.0f, 0.33f, 0.0f, 1.0f, 1.0f, 1.0f, 16.0f}, // 16
    {{0.078431f, 0.078431f, 0.078431f}, {0.019608f, 0.019608f, 0.019608f}, 1.0f,
     {0.094118f, 0.094118f, 0.094118f}, 4.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 27.0f}, // 17
    {{0.078431f, 0.078431f, 0.078431f}, {0.019608f, 0.019608f, 0.019608f}, 1.0f,
     {0.094118f, 0.094118f, 0.094118f}, 4.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 41.0f}, // 18
};

// Entry of the "GenWorld Colors" script for every colour the generator uses; -1 = constant of the executable
// that this composition never reads.
constexpr int8_t kColourEntry[kGroundColourCount] = {
    0, 2, 4, 6, 8, 10, 12, 14, 16, -1, -1, -1, -1, -1, 18, 20, 22, 30,
    28, 36, 38, 46, 44, 52, 54, 62, 60, 68, 70, 78, 71, 79, 86, 94, 92, 100,
    26, 42, 58, 74, 89, 34, 50, 66, 82, 97, 24, 40, 56, 72, 87, 32, 48, 64,
    80, 95, 102, 104, 103, 1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 31,
    29, 37, 39, 47, 45, 53, 55, 63, 61, 69, 71, 79, 75, 77, 87, 95, 93, 101,
    27, 35, 43, 51, 59, 67, 75, 77, 91, 99, 25, 33, 41, 49, 57, 65, 73, 81,
    90, 98, 105, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117,
};

// Signed quartic S-curve on 0..1.
float QuarticS(float t)
{
    const float x = 2.0f * t - 1.0f, a = std::fabs(x);
    return ((4.0f - a) * x * x + (4.0f - 6.0f * a)) * x * 0.5f + 0.5f;
}

// 0 below a - soft, a ramp up to 1 at a, 0 from b on (0x006A57F0; the ramp past b that its callers ask for
// never shows).
float Window(float v, float a, float b, float soft)
{
    if (v >= b)
        return 0.0f;
    return Clamp01((v - (a - soft)) / soft);
}

GroundColour Mix(const GroundColour& a, const GroundColour& b, float t)
{
    return {Lerp(a.r, b.r, t), Lerp(a.g, b.g, t), Lerp(a.b, b.b, t)};
}
void Add(GroundColour* sum, const GroundColour& c, float weight)
{
    sum->r += c.r * weight;
    sum->g += c.g * weight;
    sum->b += c.b * weight;
}
GroundColour Scale(const GroundColour& a, float k) { return {a.r * k, a.g * k, a.b * k}; }

} // namespace

bool Lake::CoversCell(float px, float pz) const
{
    const float u = (px - (x - radius)) * invCell, v = (pz - (z - radius)) * invCell;
    if (u < 0.0f || v < 0.0f)
        return false;
    const int32_t ix = static_cast<int32_t>(u), iz = static_cast<int32_t>(v);
    if (ix >= dim || iz >= dim)
        return false;
    const uint32_t bit = static_cast<uint32_t>(iz * dim + ix);
    return (cells[bit >> 5] >> (bit & 31u)) & 1u;
}

float GroundWorld::LakeDepth(float x, float y, float z) const
{
    float depth = 0.0f;
    for (const Lake& lake : lakes)
        if (lake.y - y > depth && lake.Covers(x, z))
            depth = lake.y - y;
    return depth;
}

bool GroundWorld::NearLake(float x, float z) const
{
    for (const Lake& lake : lakes)
        if (lake.Covers(x, z))
            return true;
    return false;
}

// Every lake floods the map from its centre, cell by cell, as long as some of the landscape in the cell lies
// below its level (0x006FF600 / 0x006FFBC0). Positions, levels and radii are constants of 0x006FFDD0.
void GroundWorld::BuildLakes()
{
    static constexpr float kLakes[][4] = {
        {410.0f, 1770.0f, 1683.0f, 7000.0f},      {-50480.0f, 755.0f, -24970.0f, 7000.0f},
        {-35408.0f, 700.0f, -29217.0f, 7000.0f},  {49250.0f, 760.0f, 9033.0f, 16000.0f},
        {-56250.0f, 960.0f, -530.0f, 14000.0f},   {-39600.0f, 1595.0f, 26050.0f, 7000.0f},
        {-13900.0f, 1350.0f, 46000.0f, 9000.0f},  {-60000.0f, 550.0f, -60000.0f, 12000.0f},
        {-27039.0f, 787.0f, -28552.0f, 100.0f},   {-27450.0f, 785.0f, -28500.0f, 130.0f},
        {-27394.0f, 779.0f, -28697.0f, 100.0f},   {-58354.68f, 979.19f, 2106.09f, 100.0f},
        {-58166.54f, 976.64f, 1948.2f, 100.0f},   {-58093.38f, 981.81f, 1596.13f, 100.0f},
        {-57740.19f, 972.61f, 940.79f, 100.0f},   {-57511.55f, 965.55f, 880.25f, 100.0f},
        {-57509.59f, 960.24f, 642.74f, 100.0f},   {-57462.63f, 960.86f, 419.55f, 100.0f},
        {-57274.5f, 959.54f, 536.01f, 100.0f},
    };
    lakes.clear();
    if (!maps[0].IsValid())
        return;
    GroundMap height;
    height.Init(&maps[0], kHeightRange);
    std::vector<int32_t> open;
    for (const float (&k)[4] : kLakes)
    {
        const bool pond = k[3] < 1000.0f;
        const float cell = pond ? k[3] / 16.0f : 100.0f;
        Lake lake;
        lake.x = k[0];
        lake.y = k[1];
        lake.z = k[2];
        lake.radius = k[3];
        lake.invCell = 1.0f / cell;
        lake.dim = static_cast<int32_t>(2.0f * k[3] / cell + 0.5f) - 1;
        const size_t words = static_cast<size_t>(lake.dim * lake.dim + 31) / 32u;
        lake.cells.assign(words, pond ? ~0u : 0u);
        const float x0 = k[0] - k[3], z0 = k[2] - k[3];
        const auto visit = [&](int32_t ix, int32_t iz)
        {
            if (ix < 0 || iz < 0 || ix >= lake.dim || iz >= lake.dim)
                return;
            const int32_t index = iz * lake.dim + ix;
            uint32_t& word = lake.cells[static_cast<size_t>(index >> 5)];
            const uint32_t bit = 1u << (index & 31);
            if (word & bit)
                return;
            word |= bit;
            for (int32_t s = 0; s < 100; ++s)
            {
                const float px = x0 + static_cast<float>(ix) * cell + 5.0f + static_cast<float>(s % 10) * 10.0f;
                const float pz = z0 + static_cast<float>(iz) * cell + 5.0f + static_cast<float>(s / 10) * 10.0f;
                if (height.Eval(px, pz) < lake.y)
                {
                    open.push_back(index);
                    break;
                }
            }
        };
        if (!pond)
            visit(static_cast<int32_t>(k[3] / cell), static_cast<int32_t>(k[3] / cell));
        while (!open.empty())
        {
            const int32_t ix = open.back() % lake.dim, iz = open.back() / lake.dim;
            open.pop_back();
            visit(ix + 1, iz);
            visit(ix - 1, iz);
            visit(ix, iz + 1);
            visit(ix, iz - 1);
        }
        lakes.push_back(std::move(lake));
    }
}

bool ParseGroundColours(const char* text, size_t size, GroundColour* colours)
{
    // { ItemColor { "date" r g b } } entries.
    std::vector<GroundColour> entries;
    const std::string s(text, size);
    if (s.find("GenWorld Colors") == std::string::npos)
        return false;
    for (size_t at = s.find("ItemColor"); at != std::string::npos; at = s.find("ItemColor", at + 1u))
    {
        const size_t open = s.find('"', at);
        const size_t close = open == std::string::npos ? open : s.find('"', open + 1u);
        if (close == std::string::npos)
            break;
        const char* p = s.c_str() + close + 1u;
        float v[3];
        for (float& c : v)
        {
            char* end = nullptr;
            c = static_cast<float>(std::strtol(p, &end, 10)) / 255.0f;
            p = end;
        }
        entries.push_back({v[0], v[1], v[2]});
    }
    for (uint32_t i = 0; i < kGroundColourCount; ++i)
    {
        const int entry = kColourEntry[i];
        if (entry >= static_cast<int>(entries.size()))
            return false;
        colours[i] = entry >= 0 ? entries[static_cast<size_t>(entry)] : GroundColour{0.0f, 0.0f, 0.0f};
    }
    return true;
}

// Colour of one material family in the four climate regions (0x006B0750, 0x006B22E0, 0x006B3130). The rows
// name the colours for dry ground, regions A, C, B and D; every colour has a second variant 54 entries on.
GroundColour GroundField::RegionColour(const RegionWeights& w, const uint8_t (&rows)[5]) const
{
    const GroundColour* c = m_world->colours;
    const auto variant = [&](uint8_t row)
    {
        // The executable blends this one with itself.
        return row == 54u ? c[row] : Mix(c[row], c[row + 54u], w.variant);
    };
    GroundColour sum = Scale(variant(rows[0]), w.rest);
    const float weights[4] = {w.a, w.c, w.b, w.d};
    for (int i = 0; i < 4; ++i)
    {
        if (weights[i] > 0.025f)
            Add(&sum, variant(rows[i + 1]), weights[i]);
    }
    return Scale(sum, w.norm);
}

// Road bed, gravel, decal and shoulder colours (0x006FBAB0). Returns how much of the point is road.
float GroundField::RoadSurface(const CorridorCell& cell, float x, float z, RoadCover* r)
{
    const float rough = Roughness(x, z);
    float decalNearest = 1e7f, looseNearest = 1e7f, looseFade = 1.0f;
    float nearest = 100.0f, ripple = 1.0f, inner = 1.0f, gravel = 1.0f, gravelWorn = 1.0f;
    float first = 1e9f, last = -1e9f;
    float firstDir[2] = {0.0f, 0.0f}, lastDir[2] = {0.0f, 0.0f};
    GroundColour centre = {0.0f, 0.0f, 0.0f};
    float weightSum = 0.0f, cover = 0.0f, potholes = -1.0f;
    const RoadTypeParams* widest = nullptr;
    int64_t firstLine = -1, decalLine = -1, looseLine = -1;
    bool decalSeparate = false, haveDecal = false, before = false, within = false, beyond = false;

    for (int pass = 0; pass < 2; ++pass)
    {
        for (const uint16_t index : cell.newestFirst)
        {
            const CorridorRoad& entry = cell.roads[index];
            if (!entry.Reaches(x, z))
                continue;
            const RoadPath& path = *entry.path;
            const RoadSegment& s = *entry.segment;
            const bool separate = s.openEnds;
            if (separate != (pass == 0))
                continue;
            const RoadTypeParams& t = RoadType(s.type);
            const RoadLook& look = kRoadLooks[s.type];
            float along, side;
            const float d = s.Distance(x, z, &along, &side);
            if (d > look.cutoff)
                continue;
            r->edge = std::max(r->edge, t.outerHalf - d);
            r->reach = std::max(r->reach, look.reach);
            r->level = std::min(r->level, path.ProfileHeight(s, along));
            const float u = Clamp01(along);
            const float bend =
                std::clamp((u * s.bend1 + (1.0f - u) * s.bend0) * u * (1.0f - u) * s.length, -4.0f, 4.0f);
            const float signedD = (u > 0.0f && u < 1.0f) ? side : (side <= 0.0f ? -d : d);
            float w = d;
            if (std::fabs(bend) > 0.0001f)
                w = std::fabs(signedD + bend);
            const float order = w - std::fabs(side) * 0.0001f;
            w /= Lerp(s.width0, s.width1, SmoothS(u));
            if (t.roughEdgeStart < w)
                w = (w - t.roughEdgeStart) / ((t.roughEdgeMax - t.roughEdgeMin) * rough + t.roughEdgeMin) +
                    t.roughEdgeStart;
            r->inside = std::max(r->inside, t.roadHalf - w);
            if (w >= t.outerHalf)
                continue;
            nearest = std::min(nearest, w);
            const float metres = s.distance + s.length * along;
            if (widest == nullptr || widest->outerHalf < t.outerHalf)
                widest = &t;
            if (firstLine < 0)
                firstLine = s.polyline;
            if (firstLine != static_cast<int64_t>(s.polyline))
                r->crossing = 1.0f;
            if (metres < first)
            {
                first = metres;
                firstDir[0] = s.dirX;
                firstDir[1] = s.dirZ;
            }
            if (metres > last)
            {
                last = metres;
                lastDir[0] = s.dirX;
                lastDir[1] = s.dirZ;
            }
            const float share = Clamp01(
                ((((look.widthMax - look.widthMin) * SmoothS(rough) + look.widthMin) * t.hardHalf - w) + 2.75f) *
                0.1818182f);
            if (share > 0.01f)
            {
                if (potholes < 0.0f)
                    potholes = Potholes(x, z);
                r->holes += potholes * t.crown * share;
            }
            const float rate = 0.5f / (t.roadHalf - 0.5f);
            const float across = (signedD + bend) * rate + 0.5f;
            if (across > -0.4f && across < 1.4f)
                ripple = std::min(ripple, t.ripple);
            const float border = Clamp01(w - (t.roadHalf - 1.5f));
            if (t.decalId != kNoDecal)
            {
                const int64_t line = s.polyline;
                bool take = decalLine < 0;
                if (!take)
                {
                    if (decalLine == line)
                        take = order < decalNearest;
                    else if (separate)
                        take = (across > -0.8f && across < 1.8f && !decalSeparate) || order < decalNearest;
                    else if (!decalSeparate)
                        take = order < decalNearest;
                }
                r->paved = std::max(r->paved, (1.0f - border) * look.paved);
                if (take)
                {
                    if (across > -0.45f && across < 1.45f)
                    {
                        if (across > 0.0f && across < 1.0f)
                        {
                            before |= along < 0.0f;
                            within |= along >= 0.0f && along <= 1.0f;
                            beyond |= along > 1.0f;
                        }
                        r->decalU = across;
                        r->decalV = look.decalRate * rate * metres;
                        haveDecal = true;
                        decalSeparate = separate;
                    }
                    r->decal = t.decalId;
                    if (across <= 0.0f || across >= 1.0f)
                    {
                        r->decalAlpha = 0.0f;
                        if (separate && order < looseNearest)
                        {
                            looseNearest = order;
                            if (across > 0.5f && across < 1.8f)
                                looseFade = Clamp01(1.0f - (1.8f - across) * 4.0f);
                            else if (across <= 0.5f && across > -0.8f)
                                looseFade = Clamp01(1.0f - (across + 0.8f) * 4.0f);
                        }
                    }
                    else
                    {
                        r->decalAlpha = (!separate && looseLine != line) ? looseFade : 1.0f;
                    }
                    decalLine = line;
                    decalNearest = order;
                    if (separate)
                        looseLine = line;
                }
            }
            inner = std::min(inner, border);
            gravel = std::min(gravel, look.gravel);
            gravelWorn = std::min(gravelWorn, look.gravelWorn);
            Add(&r->colour, Mix(look.edgeA, look.edgeB, rough), share);
            Add(&centre, look.centre, share);
            weightSum += share;
            cover = std::max(cover, share);
        }
    }
    if (!(haveDecal && (within || before == beyond)))
        r->decalAlpha = 0.0f;
    if (r->decalAlpha < 0.01f)
        r->decal = kNoDecal;
    if (widest != nullptr)
    {
        const float in = widest->flatHalf - nearest;
        if (in > 0.0f && in < widest->ditchWidth)
        {
            const float v = SmoothS(std::fabs(2.0f * in / widest->ditchWidth - 1.0f));
            r->ditch = Clamp01((1.0f - v * v) * widest->ditchDepth * 2.0f);
        }
    }
    if (weightSum <= 1e-7f)
        return 0.0f;
    const float inv = 1.0f / weightSum;
    r->colour = Mix(Scale(r->colour, inv), Scale(centre, inv), inner);
    r->holes *= inv;
    if (r->crossing < 0.5f && lastDir[0] * firstDir[0] + lastDir[1] * firstDir[1] < 0.0f)
        r->crossing = 1.0f;
    if (ripple > 0.01f)
        cover *= 1.0f - ripple * (std::cos(std::clamp(nearest * 2.5f, -6.28f, 6.28f)) + 1.0f) * 0.5f;
    r->gravel = gravel > 0.01f ? (Clamp01(SmoothS(Plasma(kMat50, x, z))) * (gravel - gravelWorn) + gravelWorn) *
                                     (1.0f - r->paved)
                               : 0.0f;
    return cover;
}

// Fields between the plains of the farming regions (0x006B9100): 0 none, 1 stubble, 2 crop.
float GroundField::RoughnessClass(float x, float z) { return QuarticS(Clamp01(Plasma(kMat100f, x, z))); }

float GroundField::RockyArea(float x, float z)
{
    const float dry = (1.0f - Clamp01(Map(kMapGrass, x, z))) * 0.2f;
    const float a = Clamp01(Plasma(kMat20000, x, z) + dry);
    return Clamp01(SmoothS(a * a) - SteepS(Clamp01(Plasma(kMat500, x, z) - dry)) * 0.8f);
}

bool GroundField::FieldAt(float x, float z)
{
    const float density = Map(8u, x, z);
    if (density <= 0.25f || density >= 0.75f)
        return false;
    GroundPoint point;
    GroundSurface surface;
    Evaluate(x, z, &point);
    Surface(point, point.mapNormal, 1.0f, &surface);
    return surface.field != 0u;
}

uint32_t GroundField::FieldKind(float x, float z, float height, const Vec3f& normal, float grass, float grassMap,
                                float flatShare, float roadGap, GroundColour* colour)
{
    if (normal.y <= 0.8707f || height >= 1500.0f)
        return 0u;
    const float density = Map(8u, x, z);
    if (density <= 0.25f || density >= 0.75f)
        return 0u;
    const float shift = Clamp01(Plasma(kMat3000, x, z)) * 150.0f;
    float fu = (x + shift) * 0.005f, fv = (z + shift) * 0.005f;
    const int32_t iu = FloorToInt(fu), iv = FloorToInt(fv);
    fu -= static_cast<float>(iu);
    fv -= static_cast<float>(iv);
    const float cx = static_cast<float>(iu) * 200.0f + 100.0f, cz = static_cast<float>(iv) * 200.0f + 100.0f;
    const float pick = Hash(cx, cz, 0.0f);
    uint32_t kind = 0u;
    if (pick > 0.3f && grassMap > 0.2f && flatShare < 0.5f && roadGap > 4.0f)
    {
        Vec3f n;
        MapHeight(cx, cz, &n);
        if (n.y > 0.98f)
        {
            const GroundColour* c = m_world->colours;
            const uint32_t lush = pick < 0.33f ? 7u : (pick < 0.66f ? 3u : 62u);
            kind = pick < 0.33f ? 1u : 2u;
            *colour = Mix(c[lush + 1u], c[lush], Clamp01((grass - 0.25f) * 1.8f));
        }
    }
    if (fu <= 0.0125f || fv <= 0.0125f || fu >= 0.9875f || fv >= 0.9875f)
        return 0u;
    const float ragged = Clamp01((SmoothS(Plasma(kMat10a, x, z)) + Plasma(kMat100a, x, z)) * 0.5f);
    if (roadGap <= 3.0f * ragged + 1.0f)
        return 0u;
    const float border = (ragged + 0.5f) * 0.025f;
    if (fu <= border || fv <= border || fu >= 1.0f - border || fv >= 1.0f - border)
        return 0u;
    return kind;
}

void GroundField::Surface(const GroundPoint& p, const Vec3f& normal, float canopyLight, GroundSurface* out)
{
    const float x = p.x, z = p.z, height = p.height, ny = normal.y;
    const GroundColour* c = m_world->colours;
    const int32_t cx = FloorToInt(x / kFormCellMetres), cz = FloorToInt(z / kFormCellMetres);
    const PlaceCell& places = p.distant ? kNoPlaces : Places(cx, cz);
    GroundSurface& s = *out;
    s = GroundSurface();

    // Flat places (0x0079B480).
    float flat = 0.0f, bare = 0.0f, dirt = 0.0f, rocky = 0.0f, dusty = 0.0f, firm = 0.0f;
    {
        float sum = 0.0f, keep = 1.0f, inset = -1.0f;
        for (const FlatPlace& f : places.flats)
        {
            if (!f.BoxOverlaps(x, z, 0.0f))
                continue;
            if (inset < 0.0f)
                inset = Roughness(x, z) * 5.0f;
            const float d = f.Inside(x, z, inset);
            if (d <= 0.0f)
                continue;
            const float w = Clamp01(d * f.edgeInv);
            sum += w;
            flat += w;
            dirt += f.extra[1] * w;
            rocky += f.extra[3] * w;
            dusty += f.extra[2] * w;
            keep += (1.0f - f.stony) * w;
            bare += f.extra[0] * w;
        }
        if (sum > 1e-6f)
        {
            const float inv = 1.0f / sum;
            flat *= inv;
            dirt *= inv;
            rocky *= inv;
            dusty *= inv;
            bare *= inv;
            firm = 1.0f - inv * keep;
        }
        else
        {
            firm = 1.0f;
        }
    }

    // Grass by climate and slope (0x004DDC10).
    const float grassMap = Clamp01(Map(kMapGrass, x, z));
    const float slope = std::sqrt(normal.x * normal.x + normal.z * normal.z);
    const float grass =
        Clamp01(grassMap - slope * Clamp01((1.0f - grassMap * grassMap) - (1.0f - grassMap) * (1.0f - grassMap)));

    // Roads (0x006B9BB0).
    RoadCover road;
    float bed = 0.0f;
    const CorridorCell& cell = p.distant ? kNoCorridors : Corridors(cx, cz);
    if (!cell.roads.empty())
        bed = RoadSurface(cell, x, z, &road);
    float roadShare = Clamp01(Clamp01(1.0f - (rocky + dirt)) * bare + bed);
    {
        float in = road.inside;
        if (in >= 1.0f)
            in = 1.0f - (in - 1.0f) * 0.25f;
        road.gravel = Clamp01(Clamp01(in) * 0.5f + road.gravel);
    }
    float tarmac = road.paved;
    float holes = Clamp01((grass - 0.66f) * 10.0f) * road.holes;
    holes = Clamp01((Clamp01(ny * 1.02f) - 0.99f) * 100.0f * (1.0f - flat) * holes);
    float crossing = 0.0f;
    if (road.crossing > 0.01f && ny < 0.95f)
    {
        const float steep = Clamp01((0.95f - ny) * 20.0f), rest = 1.0f - steep;
        crossing = road.crossing * steep;
        roadShare *= rest;
        road.paved *= rest;
        road.decalAlpha *= rest;
        tarmac *= rest;
        holes *= rest;
        road.gravel *= rest;
    }
    const float roadGap = road.edge <= 0.0f ? 1000.0f : 0.0f;

    // Water standing in lakes and gulches (0x006ACF80, 0x006B9560).
    const float lakeDepth = m_world->LakeDepth(x, height, z);
    float depth = std::max(p.gulchDepth, lakeDepth), shore = 2.0f, gulchShare = 0.0f;
    if (p.gulchDepth >= 0.001f)
    {
        const float level = std::max(0.5f, std::min(p.gulchDepth, height + p.gulchDepth - p.gulchLevel));
        shore = std::max(2.0f, level);
        const float g = std::max(0.0f, p.gulchDepth - level), l = std::max(0.0f, lakeDepth - 2.0f);
        gulchShare = g + l <= 0.0001f ? 1.0f : g / (g + l);
    }
    if (depth > 0.0f && gulchShare > 0.99f)
    {
        float limit = shore, dry = 1.0f;
        if (road.edge > 0.0f && road.reach > 0.0f)
        {
            limit += std::max(0.0f, road.level - height - 2.0f);
            dry = 1.0f - road.edge / road.reach;
        }
        const float open = Clamp01(Clamp01((p.mapNormal.y - 0.707f) * 3.41297f) * dry - flat);
        if (limit < depth)
            depth = limit + (depth - limit) * open;
    }
    const float below = depth - shore; // > 0: under the water plane
    const bool wet = depth > 0.0f;

    const float angle = std::acos(Clamp01(ny));
    const float plainMap = p.flatten;
    const float highLine = 3000.0f - normal.z * 500.0f;

    // Snow, sand level, strata (0x004DE750, 0x006BB070, 0x004DEA60).
    float snow = 0.0f;
    if (below <= 0.0f)
        // By the height and slope of the map, not of the finished ground: steps and bumps on a snowy hill stay white.
        snow = Clamp01(SnowCover(p.mapHeight, p.mapNormal) - (2.0f - roadShare) * roadShare);
    uint8_t mound = 0;
    if (p.onBump)
        mound = MoundKind(places, x, z);
    float sand = mound == 3u ? 1.0f : 0.0f;
    if (mound == 0u)
    {
        const float over = p.mesaHeight + 0.01f < height ? 0.0f : std::max(0.0f, p.mesaHeight - p.mapHeight);
        sand = Clamp01(over * 10.0f - snow + dusty);
    }
    const float n500 = Clamp01(Plasma(kMat500, x, z));
    float strata = std::sin((n500 * 500.0f + height) * 0.01f) * 0.75f +
                   std::sin((n500 * 100.0f + height) * 0.2f) * 0.25f;
    strata = (2.0f - std::fabs(strata)) * strata;
    strata = Clamp01(Clamp01(1.0f - (ny - 0.8f) * 5.0f) * strata * 0.2f);

    // Climate regions (0x006BB1F0).
    RegionWeights region;
    region.variant = Clamp01(Plasma(kMat6, x, z));
    region.a = Map(kMapRegionA, x, z) * 1.3f - 0.15f + Plasma(kMat100c, x, z) * 0.1f;
    region.a = Clamp01(region.a);
    region.b = 0.0f;
    if (region.a < 1.0f)
    {
        const float b = Clamp01(Map(kMapRegionB, x, z) * 1.2f - 0.1f + Plasma(kMat100b, x, z) * 0.05f);
        region.a = region.variant * b * 0.5f + region.a;
        region.b = Clamp01(b - region.a);
        region.a = Clamp01(region.a);
    }
    region.c = Clamp01(Map(kMapRegionC, x, z) * 1.2f - 0.1f + Plasma(kMat100e, x, z) * 0.05f);
    region.d = Clamp01(Map(kMapRegionD, x, z) * 1.2f - 0.1f + Plasma(kMat100d, x, z) * 0.05f);
    {
        const float sum = region.a + region.b + region.c + region.d;
        region.rest = Clamp01(1.0f - sum);
        region.norm = 1.0f / (region.rest + sum);
    }
    const float n100 = Plasma(kMat100f, x, z);
    float stony = n100;
    stony = Clamp01((Clamp01((0.9f - ny) * 10.0f) + QuarticS(Clamp01(stony))) - (1.0f - firm));

    // Bare rock (0x006B8D80).
    float cliff = 0.0f, rock = 0.0f;
    if (roadShare <= 0.95f)
    {
        rock = Clamp01(p.cliff + Window(angle, 0.7853982f, 17.45329f, 0.08726647f));
        cliff = Clamp01(p.cliff);
        if (highLine < height)
            cliff = rock = 1.0f;
        rock = Clamp01(rock - flat - roadShare - crossing);
        cliff = Clamp01(cliff - flat - roadShare - crossing);
        if (wet)
        {
            const float bank = SmoothS((1.0f - sand) * grass) + rock;
            rock = (1.0f - Clamp01(ny * 10.0f - 5.0f)) * bank;
        }
        rock = Clamp01(rock - snow - sand);
        cliff = Clamp01(cliff - snow - sand);
    }

    // Fields and soil colour (0x006B9100, 0x006B9F40).
    GroundColour fieldColour = {0.0f, 0.0f, 0.0f};
    s.field = FieldKind(x, z, height, normal, grass, grassMap, flat, roadGap, &fieldColour);
    s.occlusion = Map(kMapOcclusion, x, z) * canopyLight;
    GroundColour soil = c[7];
    float dark = 0.0f;
    if (below <= 0.0f)
    {
        const float green = Clamp01(grass * 1.25f);
        soil = s.field == 2u ? fieldColour
                             : Mix(Mix(c[8], c[67], region.variant), Mix(c[7], c[66], region.variant), green);
        const float light = (1.0f - (1.0f - flat) * road.ditch * 0.5f) * s.occlusion;
        if (light < 0.99f)
            soil = Mix(Mix(Mix(c[121], c[122], region.variant), Mix(c[119], c[120], region.variant), green), soil,
                       light);
        dark = std::min(0.9f, SteepS(Clamp01(Map(kMapDark, x, z))));
        if (dark > 0.01f)
        {
            const float sum = soil.r + soil.g + soil.b; // weights 1, 1, 1 (0x00A066F0)
            const float k = ((1.0f - s.occlusion) + 1.0f) * dark, dim = s.occlusion * 0.25f + 0.75f;
            const float grey = dim * ((0.2f - sum) * 0.75f + sum);
            soil = Mix(soil, {grey, grey, grey}, k);
        }
    }

    // Tufts (0x004DE5D0, 0x006BD200).
    const float n5b = 2.0f * n500 * n500;
    s.tufts = Clamp01(SteepS(Map(kMapGrassTuft, x, z)) - SteepS(n5b * 0.5f) * 0.95f);
    if (p.mapNormal.y < 0.707f)
        s.tufts *= std::max(0.0f, 1.0f - (0.707f - p.mapNormal.y) * 100.0f);
    s.tufts = Clamp01(s.tufts);
    if (!wet && 3000.0f - p.mapNormal.z * 500.0f - 200.0f >= height)
        s.tuftCover = (1.0f - cliff) * ny * ny * s.tufts;

    // Turf (0x006BA610).
    float turf = 0.0f, turfB = 0.0f, turfC = 0.0f, turfD = 0.0f;
    if (!wet && cliff <= 0.5f && s.field != 1u && highLine >= height)
    {
        const float n10 = QuarticS(Clamp01(Plasma(kMat10a, x, z)));
        float t = (1.0f - bare) + dirt * n10;
        t -= (2.0f - roadShare) * roadShare;
        t -= crossing * (2.0f - crossing);
        if (t > 0.1f)
        {
            const float patch = Clamp01(std::fabs((Plasma(kMat200, x, z) + Plasma(kMat10a, x, z)) * 0.5f));
            if (grass >= 0.05f)
                t *= EaseOut2(Clamp01(patch * 20.0f));
            else if (grass >= 0.01f)
                t *= EaseOut4(Clamp01(((grass - 0.01f) * 25.0f - 0.5f) * 2.0f + patch));
            else
                t = 0.0f;
        }
        // Retail subtracts the cliff share when an uninitialised byte (+0x308) is set, which it nearly always is.
        t -= cliff;
        t = t - sand - snow;
        t -= Clamp01((Plasma(kMat4, x, z) - 1.3f) * 10.0f);
        const float steepTurf = Window(angle, 0.0f, 0.6108652f, 0.08726647f) * t;
        turf = Window(angle, 0.0f, 0.5235988f, 0.08726647f) * t;
        turfC = turfD = turf;
        const float e = 1.0f - Clamp01(n10 + 0.15f), e2 = e * e, e4 = e2 * e2;
        turfB = Clamp01(e4 * e4 * roadShare + steepTurf);
        turf = Clamp01(turf);
    }
    {
        const float extra = (1.0f - roadShare) * rocky;
        turf = Clamp01(turf + extra);
        turfB = Clamp01(turfB + extra);
        const float cut = Clamp01(1.0f - 2.0f * Clamp01((grass - 0.33f) * 1.5625f + dark)) * 0.8f;
        turfC = turfD = Clamp01(turf - cut);
    }

    // Scree (0x006B8980).
    float scree = 0.0f, boulders = 0.0f;
    if (roadShare <= 0.95f)
    {
        if (mound != 0u)
        {
            (mound == 1u ? scree : boulders) = 1.0f;
        }
        else
        {
            scree = Clamp01(SteepS(EaseOut2(std::fabs(n100)))) *
                        Window(angle, 0.5235988f, 0.7853982f, 0.08726647f) -
                    turf;
            float big = 0.0f;
            if (wet && roadGap > 1.0f)
            {
                scree = EaseOut2(Clamp01(ny * 10.0f - 5.0f));
                if (scree > 0.0f)
                {
                    scree *= QuarticS(EaseOut2(Clamp01(1.0f - n100)));
                    big = QuarticS(Plasma(kMat10c, x, z));
                }
            }
            const float v = Clamp01(QuarticS(Clamp01(scree - roadShare + crossing)) - sand - snow);
            boulders = v * big;
            scree = v * (1.0f - big);
        }
    }

    const float sandCover = EaseOut2(Clamp01(sand - (roadShare + turf + snow)));

    // Material layers (0x006BB670).
    {
        float w[40] = {};
        const float hard = tarmac * roadShare, loose = (1.0f - tarmac) * roadShare;
        const float stage = road.gravel * 3.0f;
        const float plain = Clamp01(plainMap - roadShare), land = 1.0f - plain;
        w[13] = Clamp01(1.0f - stage) * loose;
        w[25] = Clamp01(1.0f - std::fabs(1.0f - stage)) * loose;
        w[2] = Clamp01(1.0f - std::fabs(2.0f - stage)) * loose;
        w[14] = Clamp01(1.0f - std::fabs(3.0f - stage)) * loose;
        w[11] = hard;
        w[22] = turf * grass * land;
        w[15] = Clamp01(rock - boulders - scree - turf) * land;
        w[5] = land * boulders;
        w[3] = land * scree;
        w[8] = snow * land;
        w[6] = land * sandCover;
        w[24] = plain; // cracked clay of the dry plains
        const float covered =
            std::max({loose, w[22], plain, w[5], w[8], w[3], w[11], w[15], w[6]});
        const float steep = Clamp01((1.0f - Clamp01((ny - 0.866f) * 7.462687f)) - sandCover), level = 1.0f - steep;
        const float soft = 1.0f - stony;
        float rest = (1.0f - covered) * level;
        w[28] = steep * (1.0f - covered);
        w[29] = (w[3] + w[5]) * steep;
        w[5] *= level;
        w[32] = rest * stony;
        rest *= soft;
        w[30] = grass * rest;
        // Bare soil, dry and cracked (0x006BBB67, a store the decompiler loses)
        w[0] = (1.0f - grass) * rest;
        w[38] = w[6] * stony;
        w[6] *= soft;
        w[3] *= level * soft;
        w[26] = w[3] * stony;
        w[34] = w[15] * stony;
        w[15] *= soft;
        if (s.field == 1u)
        {
            w[10] = std::min(1.0f, w[0] + w[6]);
            w[0] = w[6] = 0.0f;
        }
        const float blend = Clamp01(SteepS(Plasma(kMat10b, x, z)));
        for (uint32_t i : {38u, 34u, 32u, 30u, 11u, 15u, 22u, 0u, 3u, 8u, 26u})
        {
            if (w[i] <= 0.025f)
                continue;
            w[i + 1u] = w[i] * (1.0f - blend);
            w[i] *= blend;
        }
        if (w[6] > 0.025f)
        {
            const bool under = wet && depth > shore - 1.0f;
            const float v = w[6];
            w[6] = 0.0f;
            w[under ? 36 : 6] = v * blend;
            w[under ? 37 : 7] = v * (1.0f - blend);
        }
        float sum = 0.0f;
        uint32_t count = 0;
        uint8_t ids[40];
        for (uint8_t i = 0; i < 40u; ++i)
        {
            if (w[i] <= 0.025f)
                continue;
            sum += w[i];
            w[count] = w[i];
            ids[count++] = i;
        }
        // Exchange sort, so that equal weights end up in the order of the original.
        for (uint32_t i = 0; i < std::min(count, 4u); ++i)
        {
            for (uint32_t j = i + 1u; j < count; ++j)
            {
                if (w[i] < w[j])
                {
                    std::swap(w[i], w[j]);
                    std::swap(ids[i], ids[j]);
                }
            }
            s.layerId[i] = ids[i];
            s.layerWeight[i] = w[i];
        }
        if (sum > 0.0f)
            for (float& v : s.layerWeight)
                v /= sum;
    }

    // Colours of soil, sand and rock (0x006BACF0, 0x004DF430).
    static constexpr uint8_t kRows[6][5] = {{16, 20, 32, 24, 28}, {17, 21, 33, 25, 29}, {18, 22, 34, 26, 30},
                                            {19, 23, 35, 27, 31}, {46, 47, 50, 48, 49}, {51, 52, 55, 53, 54}};
    static constexpr uint8_t kRowsLight[2][5] = {{36, 37, 40, 38, 39}, {41, 42, 45, 43, 44}};
    const float moist = Clamp01(strata * 0.2f + (std::sqrt(grass) - 0.333f) * 1.8f);
    GroundColour ground = Mix(RegionColour(region, kRows[1]), RegionColour(region, kRows[0]), moist);
    GroundColour gravelColour = Mix(RegionColour(region, kRows[3]), RegionColour(region, kRows[2]), moist);
    {
        const GroundColour base = ground;
        ground = Mix(base, c[58], region.d * plainMap);
        if (sandCover > 1e-6f)
            ground = Mix(base, {1.0f, 1.0f, 1.0f}, sandCover * 0.33f);
        if (dark > 0.01f)
        {
            ground = Mix(base, {0.4f, 0.35f, 0.35f}, dark);
            gravelColour = Mix(gravelColour, {0.4f, 0.35f, 0.35f}, dark);
        }
    }
    const float stain = Clamp01(strata * 0.2f + std::sqrt(grass));
    const GroundColour rockDark = Mix(RegionColour(region, kRows[5]), RegionColour(region, kRows[4]), stain);
    const GroundColour rockLight = Mix(RegionColour(region, kRowsLight[1]), RegionColour(region, kRowsLight[0]), stain);

    s.stone = rockDark;

    // Final colours (0x006BC230).
    GroundColour a = Mix(ground, soil, turfD), b = Mix(ground, soil, turfC);
    const float rockCover = Clamp01((scree + boulders + rock) - turf);
    if (rockCover > 0.025f)
    {
        const GroundColour k = Mix(rockDark, rockLight, rock);
        a = Mix(a, k, rockCover);
        b = Mix(b, k, rockCover);
    }
    s.road = road.colour;
    if (roadShare > 0.025f)
    {
        s.road = Mix(gravelColour, c[14], tarmac);
        a = Mix(a, s.road, roadShare);
        b = Mix(b, s.road, roadShare);
    }
    if (snow > 0.025f)
    {
        a = Mix(a, c[56], snow);
        b = Mix(b, c[56], snow);
    }
    {
        float v = Clamp01((s.tufts * grassMap - 0.5f) * 2.0f);
        v = highLine - 200.0f < height ? 0.0f : v * v;
        s.far = Mix(Mix(a, c[57], Clamp01(v - cliff)), c[56], snow * 0.1f);
    }
    const float damp = wet && shore - 1.0f < depth ? 1.0f - Clamp01((depth - (shore - 1.0f)) * 2.0f) * 0.33f : 1.0f;
    s.near = Scale(a, damp);
    s.mid = Scale(b, damp);
    s.soil = soil;
    if (below > 0.0f)
    {
        const float mud = Clamp01(sandCover + rock);
        const float keep = Clamp01(below * 0.1f + (mud + 1.0f) * 0.5f);
        s.water = Scale(c[0], keep);
        Add(&s.water, ground, (1.0f - keep) * 0.5f);
    }
    else
    {
        s.water = c[0];
    }

    s.grass = grass;
    s.regionA = region.a;
    s.waterDepth = depth;
    s.waterShore = shore;
    s.gulchShare = gulchShare;
    s.stony = stony;
    s.roadShare = roadShare;
    s.tarmac = tarmac;
    s.holes = holes;
    s.gravel = road.gravel;
    s.scree = scree;
    s.boulders = boulders;
    s.turfThin = turfC;
    s.decal = road.decal;
    s.decalAlpha = road.decalAlpha;
    s.decalU = road.decalU;
    s.decalV = road.decalV;
    s.snow = snow;
    s.sand = sandCover;
    s.cliff = cliff;
    s.rock = rock;
    s.turf = turf;
    s.turfEdge = turfB;
}

float WaterLevel(const GroundPoint& point, const GroundSurface& s)
{
    return s.waterDepth > s.waterShore + 0.01f ? point.height + s.waterDepth - s.waterShore : kNoWater;
}

void SurfaceTypes(const GroundPoint& point, const GroundSurface& s, float (&w)[kSurfaceTypeCount])
{
    std::fill(std::begin(w), std::end(w), 0.0f);
    if (WaterLevel(point, s) != kNoWater)
    {
        w[kTerrainSpTarmac] = 1.0f;
        return;
    }
    const float plain = Clamp01(point.flatten - s.roadShare), land = 1.0f - plain;
    const float open = land * (1.0f - s.roadShare), smooth = 1.0f - s.stony;
    const float loose = 1.0f - s.tarmac;
    w[kTerrainSpTarmac] = s.tarmac * land * s.roadShare;
    w[kTerrainSpFlatDirtRoad] = Clamp01((1.0f - s.gravel) * loose * s.roadShare + plain);
    w[kTerrainSpRoughDirtRoad] = loose * land * s.gravel * s.roadShare;
    const float grass = s.turfThin * (1.0f - w[kTerrainSpTarmac]) * open;
    w[kTerrainSpFlatGrass] = grass * smooth;
    w[kTerrainSpRoughGrass] = grass * s.stony;
    w[kTerrainSpFlatRock] = s.cliff * open * smooth;
    w[kTerrainSpRoughRock] = s.cliff * open * s.stony;
    w[kTerrainSpSmallStones] = s.boulders * open; // This way round, also in recordings of the running game
    w[kTerrainSpBigStones] = s.scree * open;
    w[kTerrainSpFlatSand] = s.sand * open * smooth;
    w[kTerrainSpRoughSand] = s.sand * open * s.stony;
    w[kTerrainSpSoftSnow] = s.snow * open;
    const float earth = (1.0f - s.turf - s.cliff - s.boulders - s.scree - s.sand - s.snow) * open;
    w[kTerrainSpFlatEarth] = earth * smooth;
    w[kTerrainSpRoughEarth] = earth * s.stony;
    float sum = 0.0f;
    for (float& v : w)
    {
        v = SmoothS(Clamp01(v));
        sum += v;
    }
    if (sum > 0.0f)
        for (float& v : w)
            v /= sum;
}

} // namespace retail_ground
} // namespace fuelgx
