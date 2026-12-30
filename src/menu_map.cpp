#include "fuelgx/menu_map.h"

#include "fuelgx/menu_script.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fuelgx
{

namespace
{

// PP 321..339
constexpr float kExtents[kMapZones] = {35000.0f, 26000.0f, 39900.0f, 26850.0f, 38000.0f, 57245.0f, 47370.0f, 24900.0f,
                                       27100.0f, 20150.0f, 21650.0f, 20250.0f, 46150.0f, 31000.0f, 26500.0f, 27000.0f,
                                       23250.0f, 29300.0f, 32500.0f};
constexpr uint32_t kTileBase[kMapLevels] = {378u, 379u, 383u, 399u, 463u}; // 0x004AE7D0

// Measured from the PC original's map picture (map_top.png); metres.
constexpr MapPoint kZoneVertices[] = {
    {-65840, -65480}, {66200, -65480}, {-65840, 65300}, {66200, 65300}, {-36670, -65480},
    {-36900, -56340}, {-41560, -44000}, {-51820, -40200}, {-65840, -40200}, {-31700, -40290},
    {-33820, -27400}, {-33420, -12570}, {-38260, -10450}, {-45490, -14970}, {-54530, -18360},
    {-65840, -18360}, {-25140, -42330}, {-23330, -42100}, {-9320, -33370}, {180, -33100},
    {6960, -33280}, {20440, -36450}, {-22430, -3440}, {-17910, -9770}, {-9770, -12480},
    {7420, -10450}, {180, -11940}, {17820, -65480}, {20300, -55440}, {38620, -65480},
    {40880, -52730}, {44040, -46850}, {47440, -42550}, {66200, -42330}, {43590, -35990},
    {37260, -37800}, {31380, -38260}, {25500, -37800}, {43820, -25140}, {46080, -15870},
    {66200, -15870}, {21890, -25590}, {27760, -16100}, {32510, -12030}, {39520, -14970},
    {12390, -19260}, {13750, -1630}, {15100, 3800}, {14880, 9000}, {10810, 13750},
    {31830, -720}, {30480, 4700}, {30700, 13290}, {33190, 20170}, {22340, 16010},
    {-22660, -720}, {-22430, 5160}, {-17910, 11490}, {-6150, 14200}, {-3890, 26410},
    {-3890, 40340}, {-38710, -720}, {-39160, 5160}, {-44130, 19850}, {-65840, 18270},
    {-37350, 25960}, {-26050, 42690}, {-24240, 43820}, {-14740, 41780}, {-33730, 48110},
    {-43230, 53540}, {-51820, 65300}, {32060, 1090}, {49920, 3800}, {66200, 4020},
    {38620, 19400}, {50830, 21210}, {66200, 21340}, {29800, 38390}, {36360, 40650},
    {45850, 38170}, {56710, 38390}, {66200, 40650}, {180, 40430}, {8770, 40430}, {20080, 44500},
    {14650, 51280}, {8550, 65300},
};
// One polygon per zone, in the order of hubinfos.tsc "SetHubTargetInfos".
constexpr uint8_t kZone0[] = {8, 7, 6, 9, 10, 11, 12, 13, 14, 15};  // YELLOWSTONE
constexpr uint8_t kZone1[] = {0, 4, 5, 6, 7, 8};  // ISLANDS
constexpr uint8_t kZone2[] = {9, 16, 17, 18, 19, 20, 21, 41, 45, 25, 26, 24, 23, 22, 11, 10};  // MOUNTAIN 3
constexpr uint8_t kZone3[] = {22, 23, 24, 26, 25, 46, 47, 48, 49, 58, 57, 56, 55};  // CRATER LAKE
constexpr uint8_t kZone4[] = {15, 14, 13, 12, 61, 62, 63, 64};  // VALLEY 1
constexpr uint8_t kZone5[] = {12, 11, 22, 55, 56, 57, 58, 59, 60, 68, 67, 66, 65, 63, 62, 61};  // VALLEY 2
constexpr uint8_t kZone6[] = {64, 63, 65, 66, 67, 69, 70, 71, 2};  // MOUNTAIN 1
constexpr uint8_t kZone7[] = {71, 70, 69, 67, 68, 60, 83, 84, 85, 86, 87};  // MOUNTAIN 2
constexpr uint8_t kZone8[] = {87, 86, 85, 78, 79, 80, 81, 82, 3};  // GRAND CANYON
constexpr uint8_t kZone9[] = {72, 73, 74, 77, 76, 75, 53, 52, 51};  // LAKE POWELL
constexpr uint8_t kZone10[] = {53, 75, 76, 77, 82, 81, 80, 79, 78};  // CHELLY CANYON
constexpr uint8_t kZone11[] = {43, 44, 39, 40, 74, 73, 72, 50};  // BOYSEN CANYON
constexpr uint8_t kZone12[] = {41, 42, 43, 50, 72, 51, 52, 53, 54, 49, 48, 47, 46, 25, 45};  // VALLEY 3
constexpr uint8_t kZone13[] = {58, 49, 54, 53, 78, 85, 84, 83, 60, 59};  // SAND DUNES
constexpr uint8_t kZone14[] = {21, 37, 36, 35, 34, 38, 39, 44, 43, 42, 41};  // FIELDS
constexpr uint8_t kZone15[] = {34, 32, 33, 40, 39, 38};  // CRATER OF THE MOON
constexpr uint8_t kZone16[] = {29, 1, 33, 32, 31, 30};  // SALT LAKE
constexpr uint8_t kZone17[] = {27, 29, 30, 31, 32, 34, 35, 36, 37, 21, 28};  // VALLEY 4
constexpr uint8_t kZone18[] = {4, 27, 28, 21, 20, 19, 18, 17, 16, 9, 6, 5};  // MOUNT RAINIER
constexpr struct ZoneOutline
{
    const uint8_t* v;
    uint8_t n;
} kOutlines[kMapZones] = {
    {kZone0, sizeof(kZone0)}, {kZone1, sizeof(kZone1)}, {kZone2, sizeof(kZone2)}, {kZone3, sizeof(kZone3)},
    {kZone4, sizeof(kZone4)}, {kZone5, sizeof(kZone5)}, {kZone6, sizeof(kZone6)}, {kZone7, sizeof(kZone7)},
    {kZone8, sizeof(kZone8)}, {kZone9, sizeof(kZone9)}, {kZone10, sizeof(kZone10)},
    {kZone11, sizeof(kZone11)}, {kZone12, sizeof(kZone12)}, {kZone13, sizeof(kZone13)},
    {kZone14, sizeof(kZone14)}, {kZone15, sizeof(kZone15)}, {kZone16, sizeof(kZone16)},
    {kZone17, sizeof(kZone17)}, {kZone18, sizeof(kZone18)},
};

// The outlines as points: the measured ones until MapSetZoneOutline replaces them.
std::vector<std::vector<MapPoint>>& Outlines()
{
    static std::vector<std::vector<MapPoint>> all = [] {
        std::vector<std::vector<MapPoint>> v(kMapZones);
        for (uint32_t z = 0u; z < kMapZones; ++z)
            for (uint32_t i = 0u; i < kOutlines[z].n; ++i)
                v[z].push_back(kZoneVertices[kOutlines[z].v[i]]);
        return v;
    }();
    return all;
}

const std::vector<MapPoint>& Outline(uint32_t zone) { return Outlines()[zone % kMapZones]; }

float Cross(MapPoint a, MapPoint b, MapPoint c) { return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x); }

} // namespace

void MapSetZoneOutline(uint32_t zone, const std::vector<MapPoint>& points)
{
    if (points.size() >= 3u)
        Outlines()[zone % kMapZones] = points;
}

bool MapOutlineFromEdges(const std::vector<std::pair<MapPoint, MapPoint>>& edges, std::vector<MapPoint>* out)
{
    out->clear();
    if (edges.size() < 3u)
        return false;
    const auto same = [](MapPoint a, MapPoint b) { return std::fabs(a.x - b.x) < 1.0f && std::fabs(a.z - b.z) < 1.0f; };
    std::vector<bool> used(edges.size(), false);
    used[0] = true;
    out->push_back(edges[0].first);
    MapPoint end = edges[0].second;
    for (size_t step = 1u; step < edges.size(); ++step)
    {
        size_t next = edges.size();
        for (size_t i = 0u; i < edges.size() && next == edges.size(); ++i)
            if (!used[i] && (same(edges[i].first, end) || same(edges[i].second, end)))
                next = i;
        if (next == edges.size())
            return false;
        used[next] = true;
        out->push_back(end);
        end = same(edges[next].first, end) ? edges[next].second : edges[next].first;
    }
    return same(end, out->front());
}

float MapZoneExtent(uint32_t zone) { return kExtents[zone % kMapZones]; }

size_t MapZoneOutline(uint32_t zone, const MapPoint** points)
{
    const std::vector<MapPoint>& o = Outline(zone);
    *points = o.data();
    return o.size();
}

MapPoint MapZoneCentre(uint32_t zone)
{
    const std::vector<MapPoint>& o = Outline(zone);
    MapPoint lo = o[0], hi = o[0];
    for (const MapPoint& p : o)
    {
        lo.x = std::min(lo.x, p.x), lo.z = std::min(lo.z, p.z);
        hi.x = std::max(hi.x, p.x), hi.z = std::max(hi.z, p.z);
    }
    return {(lo.x + hi.x) * 0.5f, (lo.z + hi.z) * 0.5f};
}

int32_t MapZoneAt(MapPoint p)
{
    for (uint32_t z = 0u; z < kMapZones; ++z)
    {
        const std::vector<MapPoint>& o = Outline(z);
        bool in = false;
        for (size_t i = 0u, j = o.size() - 1u; i < o.size(); j = i++)
            if ((o[i].z > p.z) != (o[j].z > p.z) && p.x < (o[j].x - o[i].x) * (p.z - o[i].z) / (o[j].z - o[i].z) + o[i].x)
                in = !in;
        if (in)
            return static_cast<int32_t>(z);
    }
    return -1;
}

void MapZoneTriangles(uint32_t zone, std::vector<MapPoint>* out) // ear clipping
{
    std::vector<MapPoint> p = Outline(zone);
    float area = 0.0f;
    for (size_t i = 1u; i + 1u < p.size(); ++i)
        area += Cross(p[0], p[i], p[i + 1u]);
    if (area < 0.0f)
        std::reverse(p.begin(), p.end());
    while (p.size() > 2u)
    {
        const size_t n = p.size();
        size_t ear = n;
        for (size_t i = 0u; i < n && ear == n; ++i)
        {
            const MapPoint a = p[(i + n - 1u) % n], b = p[i], c = p[(i + 1u) % n];
            if (Cross(a, b, c) <= 0.0f)
                continue;
            bool empty = true;
            for (size_t k = 0u; k < n && empty; ++k)
                if (k != i && k != (i + n - 1u) % n && k != (i + 1u) % n)
                    empty = !(Cross(a, b, p[k]) >= 0.0f && Cross(b, c, p[k]) >= 0.0f && Cross(c, a, p[k]) >= 0.0f);
            if (empty)
                ear = i;
        }
        if (ear == n) // points on a line: drop one
            ear = 0u;
        else
        {
            out->push_back(p[(ear + n - 1u) % n]);
            out->push_back(p[ear]);
            out->push_back(p[(ear + 1u) % n]);
        }
        p.erase(p.begin() + static_cast<std::ptrdiff_t>(ear));
    }
}

size_t MapClipPolygon(const MapPoint* in, size_t n, float x0, float z0, float x1, float z1, MapPoint* out)
{
    MapPoint a[16], b[16];
    n = std::min<size_t>(n, 8u);
    std::copy(in, in + n, a);
    MapPoint* src = a;
    MapPoint* dst = b;
    for (int edge = 0; edge < 4; ++edge)
    {
        const auto inside = [&](MapPoint p) {
            return edge == 0 ? p.x >= x0 : (edge == 1 ? p.x <= x1 : (edge == 2 ? p.z >= z0 : p.z <= z1));
        };
        const auto cut = [&](MapPoint p, MapPoint q) {
            const float t = edge < 2 ? ((edge == 0 ? x0 : x1) - p.x) / (q.x - p.x) : ((edge == 2 ? z0 : z1) - p.z) / (q.z - p.z);
            return MapPoint{p.x + (q.x - p.x) * t, p.z + (q.z - p.z) * t};
        };
        size_t m = 0u;
        for (size_t i = 0u; i < n && m + 2u <= 16u; ++i)
        {
            const MapPoint p = src[i], q = src[(i + 1u) % n];
            if (inside(p))
                dst[m++] = p;
            if (inside(p) != inside(q))
                dst[m++] = cut(p, q);
        }
        n = m;
        std::swap(src, dst);
    }
    std::copy(src, src + n, out);
    return n;
}

uint32_t MapTileNumber(const MapTile& t)
{
    return kTileBase[t.level % kMapLevels] + (static_cast<uint32_t>(t.row) << t.level) + t.col;
}

uint32_t MapTileMaterial(const MapTile& t)
{
    char name[24];
    std::snprintf(name, sizeof(name), "CLIPMAPS_%u", static_cast<unsigned>(MapTileNumber(t)));
    return MenuNameId(name);
}

uint32_t MapTileLevel(float pixelsPerMetre)
{
    uint32_t level = 0u;
    // A tile has 512 texels; up to a quarter more pixels than texels are not worth four times the tiles.
    while (level + 1u < kMapLevels && 512.0f / MapTileSize(level) < pixelsPerMetre * 0.8f)
        ++level;
    return level;
}

void MapVisibleTiles(uint32_t level, float x0, float z0, float x1, float z1, size_t max, std::vector<MapTile>* out)
{
    out->clear();
    const float size = MapTileSize(level);
    const int32_t n = 1 << level;
    const auto index = [&](float v) { return std::min(n - 1, std::max(0, static_cast<int32_t>(std::floor((v + kMapHalf) / size)))); };
    for (int32_t row = index(z0); row <= index(z1); ++row)
        for (int32_t col = index(x0); col <= index(x1); ++col)
            out->push_back({static_cast<uint8_t>(level), static_cast<uint8_t>(col), static_cast<uint8_t>(row)});
    const float cx = (x0 + x1) * 0.5f, cz = (z0 + z1) * 0.5f;
    const auto far = [&](const MapTile& t) {
        const float dx = (static_cast<float>(t.col) + 0.5f) * size - kMapHalf - cx;
        const float dz = (static_cast<float>(t.row) + 0.5f) * size - kMapHalf - cz;
        return dx * dx + dz * dz;
    };
    std::sort(out->begin(), out->end(), [&](const MapTile& a, const MapTile& b) { return far(a) < far(b); });
    if (out->size() > max)
        out->resize(max);
}

bool MapStepTiles(const std::vector<MapTile>& wanted, size_t add, std::vector<MapTile>* resident)
{
    const MapTile base;
    const auto has = [](const std::vector<MapTile>& v, const MapTile& t) { return std::find(v.begin(), v.end(), t) != v.end(); };
    bool changed = false;
    if (!has(*resident, base))
    {
        resident->insert(resident->begin(), base);
        changed = true;
    }
    size_t missing = 0u;
    for (const MapTile& t : wanted)
    {
        if (has(*resident, t))
            continue;
        if (!add)
        {
            ++missing;
            continue;
        }
        if (resident->size() >= kMapMaxTiles)
        {
            const auto old = std::find_if(resident->begin(), resident->end(),
                                          [&](const MapTile& r) { return !(r == base) && !has(wanted, r); });
            if (old == resident->end())
                break;
            resident->erase(old);
        }
        resident->push_back(t);
        --add;
        changed = true;
    }
    if (missing == 0u)
    {
        const size_t before = resident->size();
        resident->erase(std::remove_if(resident->begin(), resident->end(),
                                       [&](const MapTile& r) { return !(r == base) && !has(wanted, r); }),
                        resident->end());
        changed = changed || before != resident->size();
    }
    return changed;
}

MapView MapViewFor(float extent, MapPoint cursor)
{
    MapView v;
    v.extent = std::min(kMapOverviewExtent, std::max(kMapCloseExtent, extent));
    const float f = std::min(1.0f, std::max(0.0f, (kMapOverviewExtent - v.extent) / (kMapOverviewExtent - kMapFollowExtent)));
    v.centre = {std::min(kMapHalf, std::max(-kMapHalf, cursor.x)) * f, std::min(kMapHalf, std::max(-kMapHalf, cursor.z)) * f};
    return v;
}

int32_t MapItemAt(const MenuMapData& data, MapPoint p, float radius, bool all)
{
    int32_t best = -1;
    float bestSq = radius * radius;
    for (size_t i = 0u; i < data.items.size(); ++i)
    {
        const MapItem& it = data.items[i];
        if (!it.placed)
            continue;
        if (!all && it.kind != MapItemKind::Camp)
            continue;
        const float dx = it.pos.x - p.x, dz = it.pos.z - p.z;
        const float sq = dx * dx + dz * dz;
        if (sq <= bestSq)
        {
            best = static_cast<int32_t>(i);
            bestSq = sq;
        }
    }
    return best;
}

} // namespace fuelgx
