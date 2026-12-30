// Road network of the retail ground generator (FUEL.exe TerraRoad, 0x006F8000..0x006FE000): the GwRoad_Z
// polylines, the smoothed centre lines and height profiles built from them, and the corridor that every
// road segment carves into the terrain (0x006FCAA0).
#pragma once

#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "fuelgx/world_terrain.h"

namespace fuelgx
{
namespace retail_ground
{

constexpr uint32_t kRoadTypeCount = 19;
constexpr uint16_t kNoDecal = 0xFFFu;

// The game runs the FPU with 53 bits and rounds down on every store.
inline float StoreDown(double v)
{
    const float f = static_cast<float>(v);
    return static_cast<double>(f) > v ? std::nextafterf(f, -INFINITY) : f;
}

// Per-type parameters of the generator (0x00A677E0, stride 0x200). Metres unless noted.
struct RoadTypeParams
{
    float influence;       // +0x00 lateral reach of a segment
    float shoulderDrop;    // +0x24
    float shoulderLift;    // +0x28
    float ripple;          // +0x2C
    float crown;           // +0x34
    float keepsOwnJunction; // +0x38 > 0: never widened at a junction
    float blendWidth;      // +0x4C
    float ditchWidth;      // +0x50
    float ditchDepth;      // +0x54
    float roughEdgeStart;  // +0x5C
    float nodeFlat;        // +0x70
    float waveHeight;      // +0x7C
    float waveLength;      // +0x80
    float bankScale;       // +0x8C
    float roughEdgeMax;    // +0x90
    float roughEdgeMin;    // +0x94
    float straightProfile; // +0xA0
    float rank;            // +0xA4
    uint16_t decalId;      // +0xA8
    uint16_t decalIdWorn;  // +0xAC
    float outerHalf;       // +0xBC
    float flatHalf;        // +0xC4
    float hardHalf;        // +0xC8
    float roadHalf;        // +0xCC
    float smoothCount;     // +0x1E4
    float smoothMin;       // +0x1E8
    float smoothLength;    // +0x1F0
    bool carves;           // +0x1F9 && +0x1FB
    bool routable;         // +0x1FB
    bool guides;           // +0x1F8 props look for this road
    bool attractsFlats;    // +0x1FC
};
const RoadTypeParams& RoadType(uint32_t type);

struct RoadSegment
{
    float x0, z0, x1, z1;
    float dirX, dirZ; // unit
    float length;
    float perpOffset;  // dirZ * x0 - dirX * z0
    float alongOffset; // (dir / length) . p0
    float bend0, bend1;
    float width0, width1;
    float bank0, bank1;
    float distance; // metres from the start of the smoothed chain, 0.1 m steps
    uint32_t polyline;
    uint32_t firstSample; // into RoadPath::heights
    uint8_t type;
    bool openEnds;

    // Distance to the segment; `along` receives the unclamped parameter, `side` the signed lateral offset.
    float Distance(float x, float z, float* along, float* side) const;

    // The direction over the unrounded length, as the game keeps it (+0x18).
    Vec2f DirPerLength() const
    {
        const double dx = x1 - x0, dz = z1 - z0;
        const double len = std::sqrt(static_cast<double>(StoreDown(dx * dx + dz * dz)));
        return len > 0.0 ? Vec2f{StoreDown(dirX / len), StoreDown(dirZ / len)} : Vec2f{0.0f, 0.0f};
    }
};

struct RoadPath
{
    std::vector<RoadSegment> segments;
    std::vector<int16_t> heights; // per segment: integer base, then centimetre offsets every 2 m
    float ProfileHeight(const RoadSegment& segment, float along) const;
};

// Compact copy of the GwRoad_Z polylines with a node and an area lookup.
class RoadNetwork
{
public:
    static constexpr uint32_t kGridDim = 128;

    bool Parse(const uint8_t* gwRoadPayload, size_t size);
    bool Empty() const { return m_polylines.empty(); }

    struct Polyline
    {
        uint32_t firstPoint : 24;
        uint32_t type : 8;
        int16_t baseX, baseZ; // 2 m units
        uint16_t count;
        uint16_t separate; // raw 0x80 bit: not part of the routed network
    };
    const Polyline& Line(uint32_t index) const { return m_polylines[index]; }
    uint32_t LineCount() const { return static_cast<uint32_t>(m_polylines.size()); }
    Vec2f Point(const Polyline& line, uint32_t index) const;
    float RawLength(const Polyline& line) const;
    void Bounds(const Polyline& line, float* minX, float* minZ, float* maxX, float* maxZ) const;
    // First (0, 1) and last (2, 3) x and z cell of the area lookup of the original that a rectangle touches
    void RetailCells(float minX, float minZ, float maxX, float maxZ, int32_t* cells) const;
    // Indices of polylines whose points touch the rectangle; sorted, unique.
    void Query(float minX, float minZ, float maxX, float maxZ, std::vector<uint32_t>* out) const;
    // Polylines meeting at an end point of `line`, `line` included.
    void AtNode(uint32_t line, bool atEnd, std::vector<uint32_t>* out) const;

private:
    void PointQuarter(const Polyline& line, uint32_t index, int32_t* x, int32_t* z) const;
    BigBytes m_points; // 3 bytes: 12-bit x, 12-bit z, quarter metres from the base
    std::vector<Polyline> m_polylines;
    std::vector<uint32_t> m_cellOffsets;
    std::vector<uint32_t> m_cellEntries;
    float m_minX = 0.0f, m_minZ = 0.0f, m_maxX = 0.0f, m_maxZ = 0.0f;
};

// Height of the untouched landscape (no roads, gulches or flat places).
class BaseHeightSource
{
public:
    virtual float BaseHeight(float x, float z) = 0;

protected:
    ~BaseHeightSource() = default;
};

// Builds the smoothed centre line and height profile of one polyline (0x006F9680 / 0x006F9150).
std::shared_ptr<RoadPath> BuildRoadPath(const RoadNetwork& network, uint32_t line, BaseHeightSource* base);

// The smoothed centre line of a polyline moved sideways by `offset` metres, to the right of its direction for positive
// ones (0x006F8EA0, 0x006F7360).
std::vector<Vec2f> RoadCentreLine(const RoadNetwork& network, uint32_t line);
std::vector<Vec2f> OffsetLine(const std::vector<Vec2f>& points, float offset);

} // namespace retail_ground
} // namespace fuelgx
