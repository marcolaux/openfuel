// src/retail_automesh.cpp
//
// Portable generator of the retail props, see retail_automesh.h. The drawing is part of world_streaming.cpp.

#include "fuelgx/retail_automesh.h"

#include <algorithm>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "fuelgx/tunable.h"
#include "retail_ground_field.h"

namespace fuelgx
{

namespace
{

using retail_ground::Clamp01;
using retail_ground::FlatPlace;
using retail_ground::FloorToInt;
using retail_ground::GroundField;
using retail_ground::NearRoad;
using retail_ground::StoreDown;

// 1: no small or large prop where dunes raise the ground by more than a metre, 0: as before 2026-12-28. For props made from then on.
tune::Tunable gPropDunes("propdunes", 1);

constexpr uint32_t kMapHumidity = 2u, kMapPopulation = 8u, kMapPlain = 18u;
constexpr double kNoiseX = 12.317513465881348f, kNoiseZ = 10.193577766418457f, kNoiseShift = 931.9282836914062f;
constexpr double kByteToUnit = 0.003921569f;
constexpr double kJitterOffset = 37.8998985f;
constexpr float kNear = 50.0f; // CloseToRoad, FarFromRoad, ParalelRoad

struct Quat
{
    float x, y, z, w;
};
Quat Turn(const Vec3f& axis, float angle)
{
    const float s = sinf(angle * 0.5f);
    return {axis.x * s, axis.y * s, axis.z * s, cosf(angle * 0.5f)};
}
// b after a (0x00410260).
Quat Then(const Quat& a, const Quat& b)
{
    return {a.x * b.w + b.x * a.w + (a.z * b.y - a.y * b.z), a.y * b.w + b.y * a.w + (a.x * b.z - a.z * b.x),
            a.z * b.w + b.z * a.w + (a.y * b.x - a.x * b.y), a.w * b.w - (a.x * b.x + a.y * b.y + a.z * b.z)};
}
// Shortest turn between two unit vectors (0x006443A0).
Quat Between(const Vec3f& from, const Vec3f& to)
{
    Quat q = {from.y * to.z - from.z * to.y, from.z * to.x - from.x * to.z, from.x * to.y - from.y * to.x,
              1.0f + from.x * to.x + from.y * to.y + from.z * to.z};
    const float len = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (len < 1e-3f)
        return fabsf(from.y) < 0.9f ? Quat{0.0f, 1.0f, 0.0f, 0.0f} : Quat{1.0f, 0.0f, 0.0f, 0.0f};
    return {q.x / len, q.y / len, q.z / len, q.w / len};
}
void Rows(const Quat& q, float out[3][3])
{
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z, xw = q.x * q.w, yw = q.y * q.w, zw = q.z * q.w;
    const float m[3][3] = {{1.0f - 2.0f * (yy + zz), 2.0f * (xy + zw), 2.0f * (xz - yw)},
                           {2.0f * (xy - zw), 1.0f - 2.0f * (xx + zz), 2.0f * (yz + xw)},
                           {2.0f * (xz + yw), 2.0f * (yz - xw), 1.0f - 2.0f * (xx + yy)}};
    memcpy(out, m, sizeof(m));
}

// Unit vector across the road from it towards a point; false on the centre line.
bool AwayFromRoad(const NearRoad& road, float x, float z, float* ex, float* ez)
{
    const float dx = x - road.x, dz = z - road.z;
    const float side = road.dirX * dz - road.dirZ * dx;
    if (dx * dx + dz * dz <= 1e-6f || side == 0.0f)
        return false;
    *ex = side > 0.0f ? -road.dirZ : road.dirZ;
    *ez = side > 0.0f ? road.dirX : -road.dirX;
    return true;
}

struct Keyword
{
    const char* text;
    PropRule::Flag flag;
};
constexpr Keyword kFlags[] = {
    {"OnHub", PropRule::kOnHub}, {"NoHub", PropRule::kNoHub}, {"AtTheWind", PropRule::kAtTheWind},
    {"InDeepWater", PropRule::kInDeepWater}, {"InShallowWater", PropRule::kInShallowWater},
    {"OnLakeBeach", PropRule::kOnLakeBeach}, {"FarFromRoad", PropRule::kFarFromRoad}, {"OnTerra", PropRule::kOnTerra},
    {"CloseToRoad", PropRule::kCloseToRoad}, {"OnRockyArea", PropRule::kOnRockyArea},
    {"GulchSide", PropRule::kGulchSide}, {"RoadMiddle", PropRule::kRoadMiddle},
    {"GroundNormal", PropRule::kGroundNormal}, {"ParalelRoad", PropRule::kParallelRoad},
    {"DownHill", PropRule::kDownHill}, {"CultivatedField", PropRule::kCultivatedField},
    {"CountryPopulation", PropRule::kCountry}, {"TownPopulation", PropRule::kTown}, {"CityPopulation", PropRule::kCity},
    {"OnATVPark", PropRule::kOnAtvPark}, {"TakeStoneColor", PropRule::kTakeStoneColor},
    {"OnStormed", PropRule::kOnStormed}, {"OnIncinerated", PropRule::kOnIncinerated},
    {"OnFlooded", PropRule::kOnFlooded}, {"OnSanded", PropRule::kOnSanded}, {"OnSnowed", PropRule::kOnSnowed},
    {"NoSnowed", PropRule::kNoSnowed}, {"NoStormed", PropRule::kNoStormed},
    {"NoIncinerated", PropRule::kNoIncinerated}, {"NoFlooded", PropRule::kNoFlooded},
    {"NoSanded", PropRule::kNoSanded}, {"OnFrozen", PropRule::kOnFrozen}, {"OnDesert", PropRule::kOnDesert},
    {"OnMountain", PropRule::kOnMountain}, {"NoFrozen", PropRule::kNoFrozen}, {"NoDesert", PropRule::kNoDesert},
    {"NoMountain", PropRule::kNoMountain}, {"OnForest", PropRule::kOnForest}, {"NoForest", PropRule::kNoForest},
    {"NoOcclusion", PropRule::kNoOcclusion}, {"LinePosition", PropRule::kLinePosition},
    {"ShortCut", PropRule::kShortCut}, {"RunWay", PropRule::kRunWay}, {"HighWay", PropRule::kHighWay},
    {"BigTarmacRoad", PropRule::kBigTarmac}, {"NormalTarmacRoad", PropRule::kNormalTarmac},
    {"SmallTarmacRoad", PropRule::kSmallTarmac}, {"BigDirtRoad", PropRule::kBigDirt},
    {"NormalDirtRoad", PropRule::kNormalDirt}, {"SmallDirtRoad", PropRule::kSmallDirt},
    {"FieldRoad", PropRule::kFieldRoad}, {"GoatPath", PropRule::kGoatPath},
};

struct Number
{
    const char* text; // followed by the value without a space
    float PropRule::*field;
    float scale;
};
constexpr Number kNumbers[] = {
    {"MaxDistToRoad", &PropRule::maxRoad, 1.0f},
    {"MinDistToRoad", &PropRule::minRoad, 1.0f},
    {"SideDist", &PropRule::side, 1.0f},
    {"ExteriorCurveMinCurve", &PropRule::exteriorMin, 1.0f},
    {"ExteriorCurveMaxCurve", &PropRule::exteriorMax, 1.0f},
    {"InteriorCurveMinCurve", &PropRule::interiorMin, 1.0f},
    {"InteriorCurveMaxCurve", &PropRule::interiorMax, 1.0f},
    {"MiddleDist", &PropRule::middle, 1.0f},
    {"Probability", &PropRule::probability, 0.01f},
    {"CrossingDist", &PropRule::crossing, 1.0f},
    {"Frequency", &PropRule::frequency, 1.0f},
    {"Phase", &PropRule::phase, 1.0f},
    {"GroundMaxPente", &PropRule::slope, 0.01f},
    {"GroundMaxTrou", &PropRule::bump, 0.01f},
    {"HumidityMin", &PropRule::humidityMin, 0.01f},
    {"HumidityMax", &PropRule::humidityMax, 0.01f},
    {"RoughnessMin", &PropRule::roughnessMin, 0.01f},
    {"RoughnessMax", &PropRule::roughnessMax, 0.01f},
    {"OnTerraMiddle", &PropRule::placeMax, 1.0f}, // also reads the two below, which then have their say
    {"OnTerraMiddleMax", &PropRule::placeMax, 1.0f},
    {"OnTerraMiddleMin", &PropRule::placeMin, 1.0f},
};

struct Named
{
    const char* text;
    float PropRule::*field;
    float value;
};
constexpr Named kNamed[] = {
    {"VeryFlatGround", &PropRule::slope, 0.05f},   {"FlatGround", &PropRule::slope, 0.3f},
    {"EdgyGround", &PropRule::slope, 1.5f},        {"VeryRare", &PropRule::probability, 0.01f},
    {"FairlyRare", &PropRule::probability, 0.05f}, {"FairlyFrequent", &PropRule::probability, 0.2f},
    {"VeryFrequent", &PropRule::probability, 1.0f},
};

// Flag that lets a rule run along a road type, kFlagCount where any does.
PropRule::Flag RoadFlag(uint32_t type)
{
    switch (type)
    {
    case 4: case 5: return PropRule::kGoatPath;
    case 6: return PropRule::kFieldRoad;
    case 8: return PropRule::kNormalDirt;
    case 9: return PropRule::kBigDirt;
    case 10: return PropRule::kSmallTarmac;
    case 11: return PropRule::kNormalTarmac;
    case 12: return PropRule::kBigTarmac;
    case 18: return PropRule::kHighWay;
    case 19: return PropRule::kRunWay;
    default: return PropRule::kFlagCount; // small dirt roads (7) and the rest never get props
    }
}

// Radius of the circle through the ends of two chords (0x0078E1F0).
double CurveRadius(double ax, double az, double bx, double bz)
{
    const double a = sqrt(ax * ax + az * az), b = sqrt(bx * bx + bz * bz);
    const double c = sqrt((ax + bx) * (ax + bx) + (az + bz) * (az + bz));
    const double area = (a + b + c) * (c - a + b) * (b - c + a) * (a - b + c);
    if (area <= 0.0 || sqrt(area) <= 1e-6)
        return 1e11;
    return a * b * c / sqrt(area);
}

bool InRange(float lo, float hi, double radius) { return lo >= 0.0f && (hi <= 0.0f || (lo <= radius && radius <= hi)); }

// Where the line comes back to within 50 to 300 m of `p` after a detour of more than half that (0x0078E030).
bool FindShortCut(const std::vector<Vec2f>& line, const Vec2f& p, size_t from, int32_t step, Vec2f* target)
{
    const auto dist = [](const Vec2f& a, const Vec2f& b) { return hypotf(b.x - a.x, b.y - a.y); };
    float air = dist(p, line[from]), path = air, best = 1e6f;
    for (size_t i = from; air <= 300.0f;)
    {
        if (air > 50.0f && air < 300.0f && path / air > 1.5f && air < best)
        {
            best = air;
            *target = line[i];
        }
        if (i == (step < 0 ? 0u : line.size() - 1u))
            break;
        const size_t next = step < 0 ? i - 1u : i + 1u;
        path += dist(line[i], line[next]);
        i = next;
        air = dist(p, line[i]);
    }
    return best < 1e6f;
}

constexpr float kLeafSplit = 2.0625f, kRootLeaf = 12288.0f, kSmallestLeaf = 24.0f;
constexpr float kLeafLimit[kPropListCount] = {100.0f, 400.0f, 400.0f, 200.0f};

} // namespace

float PropLeafMeters(const Vec3f& eye, float x, float z)
{
    float size = kRootLeaf, x0 = floorf(x / size) * size, z0 = floorf(z / size) * size;
    while (size > kSmallestLeaf)
    {
        const float half = size * 0.5f, dx = x0 + half - eye.x, dz = z0 + half - eye.z;
        if (dx * dx + dz * dz >= size * kLeafSplit * size * kLeafSplit)
            break;
        size = half;
        x0 += x >= x0 + half ? half : 0.0f;
        z0 += z >= z0 + half ? half : 0.0f;
    }
    return size;
}

bool RetailAutoMesh::Shows(PropList kind, const PropRule& rule, float leaf)
{
    if (leaf >= kLeafLimit[kind])
        return false;
    if (rule.Has(PropRule::kNoOcclusion))
        return true;
    if ((leaf > 30.0f || kind == kPropRoad) && rule.viewRange > 0.0f &&
        leaf > (leaf * 0.707106f + rule.viewRange) / kLeafSplit)
        return false;
    return leaf <= 30.0f || rule.radius >= 0.033f * leaf;
}

float RetailAutoMesh::Reach(PropList kind, const PropRule& rule) const
{
    float leaf = kSmallestLeaf;
    while (Shows(kind, rule, leaf * 2.0f))
        leaf *= 2.0f;
    // The parent of the leaf was split, so its middle is nearer than this.
    const float far = leaf * 2.0f * (kLeafSplit + 0.7072f);
    return rule.viewRange > 0.0f ? std::min(rule.viewRange, far) : far;
}

void RetailAutoMesh::ParseRules(const char* text, size_t size, PropList kind, const PropObjectLookup& objects)
{
    std::vector<PropRule>& out = rules_[kind];
    out.clear();
    int number = 0; // keeps its value where a keyword is not followed by one
    const char* const end = text + size;
    std::vector<std::string> words;
    for (const char* p = text; p < end;)
    {
        const char* eol = static_cast<const char*>(memchr(p, '\n', static_cast<size_t>(end - p)));
        eol = eol != nullptr ? eol : end;
        words.clear();
        while (p < eol && *p != ';')
        {
            const char* w = p;
            while (p < eol && *p != ';' && !strchr(" \t\r", *p))
                ++p;
            if (p > w)
                words.emplace_back(w, p);
            else
                ++p;
        }
        p = eol + 1;
        if (words.size() < 2u || strcasecmp(words[0].c_str(), "ADDMESH:") != 0)
            continue;
        const PropObject object = objects(words[1]);
        PropRule r;
        r.name = words[1];
        r.radius = object.radius;
        r.viewRange = object.viewRange;
        bool place = false;
        constexpr size_t kMaxWords = 17u; // the original looks at 15 keywords
        for (size_t i = 2; i < std::min(words.size(), kMaxWords); ++i)
        {
            const char* w = words[i].c_str();
            for (const Keyword& k : kFlags)
                if (strcasecmp(w, k.text) == 0)
                    r.flags |= uint64_t{1} << k.flag;
            if (strcasecmp(w, "OnATVPark") == 0)
                r.flags |= uint64_t{1} << PropRule::kOnTerra;
            for (const Number& k : kNumbers)
            {
                const size_t length = strlen(k.text);
                if (strncasecmp(w, k.text, length) != 0)
                    continue;
                sscanf(w + length, "%d", &number);
                r.*k.field = StoreDown(static_cast<double>(number) * k.scale);
                if (k.field == &PropRule::placeMax || k.field == &PropRule::placeMin)
                {
                    r.*k.field = std::max(r.*k.field, 0.01f);
                    r.flags |= uint64_t{1} << PropRule::kOnTerra;
                    place = true;
                }
            }
            r.frequency = std::max(r.frequency, 5.0f);
            for (const Named& k : kNamed)
                if (strcasecmp(w, k.text) == 0)
                    r.*k.field = k.value;
        }
        // Lines of the other lists; the size decides between the two for the open land.
        PropList own = kind;
        if (kind != kPropRoad)
            own = place ? kPropPlace : (r.radius < 0.0f || r.radius >= 1000.0f) ? kPropListCount
                                       : r.radius < 10.0f                       ? kPropSmall
                                                                                : kPropLarge;
        if (own != kind)
            continue;
        r.shift = StoreDown(static_cast<double>(out.size()) * 0.02597731f);
        out.push_back(std::move(r));
    }
    largestReach_[kind] = 0.0f;
    std::vector<Draw>& draws = draws_[kind];
    draws.clear();
    for (const PropRule& r : out)
    {
        draws.push_back({r.shift * kNoiseShift, r.probability, Reach(kind, r), r.Has(PropRule::kNoHub), r.Has(PropRule::kOnHub)});
        largestReach_[kind] = std::max(largestReach_[kind], draws.back().reach);
    }
}

void RetailAutoMesh::LoadRules(const char* autoMesh, size_t autoMeshSize, const char* roadMesh, size_t roadMeshSize,
                               const PropObjectLookup& objects)
{
    for (PropList kind : {kPropPlace, kPropLarge, kPropSmall})
        ParseRules(autoMesh, autoMeshSize, kind, objects);
    ParseRules(roadMesh, roadMeshSize, kPropRoad, objects);
}

void RetailAutoMesh::SetWorld(const RetailVegetation& vegetation)
{
    world_ = std::make_shared<const RetailVegetation>(vegetation.PlacementCopy());
    field_ = world_->Field();
    for (int i = 0; i < 256; ++i)
        noise_[i] = StoreDown(world_->NoiseByte(0.0, 0.0, i) * kByteToUnit);
}

// ---------------------------------------------------------------------------------------------------------

float RetailAutoMesh::Height(float x, float z) const { return field_->Height(floorf(x + 0.5f), floorf(z + 0.5f)); }

// 0x0064E130.
Vec3f RetailAutoMesh::Normal(float x, float z, float reach) const
{
    const float dx = Height(x - reach, z) - Height(x + reach, z), dz = Height(x, z - reach) - Height(x, z + reach);
    const float dy = 2.0f * reach, inv = 1.0f / sqrtf(dx * dx + dy * dy + dz * dz);
    return {dx * inv, dy * inv, dz * inv};
}

// Twice the colour of the rock in the ground, in steps of a byte (0x004DF430, end of 0x0078B6B0).
Vec3f RetailAutoMesh::StoneColour(const Vec3f& pos) const
{
    const Vec3f normal = Normal(pos.x, pos.z, 1.0f);
    retail_ground::GroundPoint point;
    field_->Evaluate(pos.x, pos.z, &point);
    point.height = pos.y;
    field_->CliffExact(pos.x, pos.z, normal, &point.cliff);
    retail_ground::GroundSurface surface;
    field_->Surface(point, normal, 1.0f, &surface);
    const auto store = [](float v) { return floorf(Clamp01(v * 2.0f) * 255.0f + 0.5f) / 255.0f; };
    return {store(surface.stone.r), store(surface.stone.g), store(surface.stone.b)};
}

struct RetailAutoMesh::Climate
{
    float height, population, humidity, roughness;
    float biome[kVegBiomeCount];
};

RetailAutoMesh::Climate RetailAutoMesh::ClimateAt(float x, float y, float z) const
{
    Climate c;
    c.height = y;
    c.population = field_->Map(kMapPopulation, x, z);
    // The game rounds down, so a saturated map reads just below 1. "HumidityMax100" is rounded down as well and would
    // refuse a full 1.
    c.humidity = std::min(Clamp01(field_->Map(kMapHumidity, x, z)), 0.99999988f);
    c.roughness = field_->RoughnessClass(x, z);
    Vec3f normal;
    world_->SmoothHeight(x, z, &normal);
    world_->Biome(x, z, y, normal, c.biome);
    return c;
}

// 0x0078B470.
bool RetailAutoMesh::Suits(const PropRule& r, const Climate& c)
{
    const auto share = [&](PropRule::Flag on, PropRule::Flag no, float value, float limit)
    { return !(r.Has(on) && value < limit) && !(r.Has(no) && value > limit); };
    return share(PropRule::kOnForest, PropRule::kNoForest, c.biome[kVegBiomeForest], 0.5f) &&
           !(r.Has(PropRule::kCountry) && (c.population < 0.1f || c.population > 0.5f)) &&
           !(r.Has(PropRule::kTown) && (c.population < 0.5f || c.population > 0.75f)) &&
           !(r.Has(PropRule::kCity) && c.population < 0.75f) &&
           share(PropRule::kOnStormed, PropRule::kNoStormed, c.biome[kVegBiomeStormed], 0.5f) &&
           share(PropRule::kOnIncinerated, PropRule::kNoIncinerated, c.biome[kVegBiomeIncinerated], 0.5f) &&
           share(PropRule::kOnSnowed, PropRule::kNoSnowed, c.biome[kVegBiomeSnow], 0.5f) &&
           share(PropRule::kOnFlooded, PropRule::kNoFlooded, c.biome[kVegBiomeFlooded], 0.5f) &&
           share(PropRule::kOnSanded, PropRule::kNoSanded, c.biome[kVegBiomeSanded], 0.5f) &&
           share(PropRule::kOnMountain, PropRule::kNoMountain, c.height, 1000.0f) &&
           share(PropRule::kNoDesert, PropRule::kOnDesert, c.humidity, 0.33f) &&
           share(PropRule::kOnFrozen, PropRule::kNoFrozen, c.height, 2000.0f) && c.humidity >= r.humidityMin &&
           c.humidity <= r.humidityMax && c.roughness >= r.roughnessMin && c.roughness <= r.roughnessMax;
}

// The four corners of the object on the ground (0x0074F9B0).
bool RetailAutoMesh::Flat(const PropRule& rule, float x, float z) const
{
    const float r = rule.radius;
    const float h[4] = {Height(x - r, z - r), Height(x - r, z + r), Height(x + r, z - r), Height(x + r, z + r)};
    const auto range = std::minmax_element(h, h + 4);
    if (*range.second - *range.first > rule.slope * r)
        return false;
    const float sx = (h[2] + h[3] - h[0] - h[1]) / (4.0f * r), sz = (h[1] + h[3] - h[0] - h[2]) / (4.0f * r);
    const float twist = fabsf(h[0] + h[3] - h[1] - h[2]) * 0.5f;
    return twist / sqrtf(1.0f + sx * sx + sz * sz) <= rule.bump * r;
}

bool RetailAutoMesh::Free(const PropRule& rule, const Vec3f& pos) const
{
    return !world_->ClearingBlocks(pos, rule.radius) && !world_->CourseBlocks(pos.x, pos.z, rule.radius);
}

namespace
{

// Nearness of the hub the game starts from (0x0078A000).
bool OnHub(float x, float z) { return hypotf(x + 50900.0f, z + 31400.0f) < 500.0f; }

// The chain of random numbers of a cell: each rule draws the next one from the last. The game stores the key of the noise
// as a float, rounded down, before it takes the whole part. Up to 2^24 that gives the same whole part, and the keys of the
// world stay below 3e6, so the store is left out here.
struct CellNoise
{
    const float* unit; // of each place in the noise
    float x, z, row, last;

    CellNoise(const RetailVegetation& world, const float* units, float originX, float originZ) : unit(units)
    {
        last = Unit(originZ * kNoiseZ + originX * kNoiseX);
        const uint8_t jitter = world.NoiseByte(0.0, 0.0, originZ * kNoiseZ + originX * kNoiseX + kJitterOffset);
        x = originX + static_cast<float>(jitter & 15u);
        z = originZ + static_cast<float>(jitter >> 4);
        row = StoreDown(z * kNoiseZ);
    }
    float Unit(double key) const
    {
        const int32_t whole = static_cast<int32_t>(key);
        return unit[(whole - (static_cast<double>(whole) > key ? 1 : 0)) & 0xFF];
    }
    float Next(double shift)
    {
        last = Unit((shift + x + last) * kNoiseX + row);
        return last;
    }
    float Second() const { return Unit((last * kNoiseShift + x) * kNoiseX + row); }
};

bool PassesHub(const RetailAutoMesh::Draw& draw, bool onHub) { return onHub ? !draw.noHub : !draw.onHub; }

} // namespace

float RetailAutoMesh::CellReach(PropList kind, int32_t cellX, int32_t cellZ) const
{
    const float size = PropCellMeters(kind);
    CellNoise noise(*world_, noise_, static_cast<float>(cellX) * size, static_cast<float>(cellZ) * size);
    const bool onHub = OnHub(noise.x, noise.z);
    float reach = 0.0f;
    for (const Draw& draw : draws_[kind])
        if (noise.Next(draw.shift) <= draw.probability && PassesHub(draw, onHub))
            reach = std::max(reach, draw.reach);
    return reach;
}

bool RetailAutoMesh::CellProp(PropList kind, int32_t cellX, int32_t cellZ, Prop* out) const
{
    const float size = PropCellMeters(kind);
    const float x0 = static_cast<float>(cellX) * size, z0 = static_cast<float>(cellZ) * size;
    FlatPlace place = {};
    const bool onPlace = kind == kPropPlace ? field_->PlaceNear(x0, z0, x0 + size, z0 + size, &place)
                                            : field_->PlaceAt(x0, z0, &place);
    const uint8_t placeKind = onPlace ? place.kind : 0u;
    if (placeKind == 5u || placeKind == 6u || (kind == kPropPlace) != (placeKind == 1u))
        return false;
    // The original looks for the place first and draws nothing while the middle of it lies in another cell.
    if (kind == kPropPlace && (FloorToInt(place.x / size) != cellX || FloorToInt(place.z / size) != cellZ))
        return false;
    const float placeHalf =
        onPlace ? StoreDown(std::min(place.halfU, place.halfV) - 1.0 / static_cast<double>(place.edgeInv)) : 0.0f;
    if (Clamp01(field_->Map(kMapPlain, x0, z0)) > 0.5f)
        return false;

    CellNoise noise(*world_, noise_, x0, z0);
    const Vec3f cell = {noise.x, Height(noise.x, noise.z), noise.z};
    const bool onHub = OnHub(cell.x, cell.z);
    bool haveClimate = false, haveRoad = false;
    Climate climate;
    NearRoad road;
    const auto suits = [&](const PropRule& rule)
    {
        if (!haveClimate)
            climate = ClimateAt(cell.x, cell.y, cell.z);
        haveClimate = true;
        return Suits(rule, climate);
    };
    const auto nearRoad = [&]() -> const NearRoad&
    {
        if (!haveRoad)
            field_->NearestRoadLine(cell.x, cell.z, &road);
        haveRoad = true;
        return road;
    };

    struct Candidate
    {
        uint16_t rule;
        Vec3f pos;
        float angle;
        bool moved;
    };
    std::vector<Candidate> candidates;
    const std::vector<PropRule>& rules = rules_[kind];
    for (size_t index = 0; index < rules.size(); ++index)
    {
        const Draw& draw = draws_[kind][index];
        if (noise.Next(draw.shift) > draw.probability || !PassesHub(draw, onHub))
            continue;
        const PropRule& rule = rules[index];
        if (haveClimate && !Suits(rule, climate))
            continue;
        const float second = noise.Second();
        Candidate c = {static_cast<uint16_t>(index), cell, rule.Has(PropRule::kAtTheWind) ? 0.0f : second * 6.28f, false};
        const auto moveTo = [&](float x, float z)
        {
            c.pos = {x, Height(x, z), z};
            c.moved = true;
        };
        const bool park = rule.Has(PropRule::kOnAtvPark);
        float ex, ez;
        if (placeKind == 1u)
        {
            if (park || rule.placeMax <= 0.0f || placeHalf > rule.placeMax || placeHalf < rule.placeMin)
                continue;
            moveTo(place.x, place.z);
            c.angle = atan2f(place.vx, place.vz);
            if (!suits(rule))
                continue;
        }
        else if (placeKind == 2u || placeKind == 3u)
        {
            // Beside the lay-by, behind the shoulder of its road. (The original only looks for the road if an
            // uninitialised pointer is not null, which it practically never is.)
            if (park || !rule.Has(PropRule::kOnTerra) || rule.placeMax > 0.0f || !nearRoad().found ||
                !AwayFromRoad(road, cell.x, cell.z, &ex, &ez))
                continue;
            const float away = retail_ground::RoadType(road.type).roadHalf + rule.radius;
            moveTo(road.x + ex * away, road.z + ez * away);
            if (field_->ShoulderDistance(c.pos.x, c.pos.z, road.line) < rule.radius || !suits(rule))
                continue;
        }
        else
        {
            if (placeKind == 4u ? !park : rule.Has(PropRule::kOnTerra))
                continue;
            const bool middle = rule.Has(PropRule::kRoadMiddle);
            if (middle)
            {
                if (nearRoad().shoulder >= 25.0f || !AwayFromRoad(road, cell.x, cell.z, &ex, &ez))
                    continue;
                const float away = retail_ground::RoadType(road.type).hardHalf * 0.5f;
                moveTo(road.x + ex * away, road.z + ez * away);
                if (field_->ShoulderDistance(c.pos.x, c.pos.z, road.line) < rule.radius)
                    continue;
            }
            else if (nearRoad().shoulder > rule.maxRoad || road.shoulder < rule.minRoad)
                continue;
            if (rule.Has(PropRule::kInDeepWater) || rule.Has(PropRule::kInShallowWater) ||
                rule.Has(PropRule::kOnLakeBeach) || !suits(rule) || (gPropDunes.get() != 0 && field_->DuneRise(c.pos) > 1.0f))
                continue;
            const float room = field_->ShoulderDistance(c.pos.x, c.pos.z, GroundField::kAnyLine) - rule.radius;
            if ((!middle && !rule.Has(PropRule::kOnTerra) && room < 1.0f) ||
                (rule.Has(PropRule::kOnRockyArea) && field_->RockyArea(c.pos.x, c.pos.z) < second * 0.9f + 0.1f) ||
                (rule.Has(PropRule::kCloseToRoad) && room > kNear) || (rule.Has(PropRule::kFarFromRoad) && room < kNear))
                continue;
            float lineX, lineZ;
            const bool gulch = field_->GulchAt(c.pos.x, c.pos.z, &lineX, &lineZ);
            if (gulch != rule.Has(PropRule::kGulchSide) || field_->LakeDepth(c.pos) > 0.001f ||
                field_->FieldAt(c.pos.x, c.pos.z) != rule.Has(PropRule::kCultivatedField))
                continue;
            if (gulch)
            {
                const float dx = lineX - c.pos.x, dz = lineZ - c.pos.z, len = hypotf(dx, dz);
                const float ux = len > 0.001f ? dx / len : dx, uz = len > 0.001f ? dz / len : dz;
                moveTo(lineX + ux * 10.0f, lineZ + uz * 10.0f);
                c.angle = atan2f(-ux, -uz);
            }
            if (!Flat(rule, c.pos.x, c.pos.z))
                continue;
        }
        if (rule.Has(PropRule::kDownHill))
        {
            Vec3f n;
            world_->SmoothHeight(c.pos.x, c.pos.z, &n);
            c.angle = atan2f(-n.x, -n.z);
        }
        else if (rule.Has(PropRule::kParallelRoad) && nearRoad().shoulder < kNear)
        {
            if (!AwayFromRoad(road, c.pos.x, c.pos.z, &ex, &ez))
                continue;
            c.angle = atan2f(-ex, -ez); // faces the road
        }
        candidates.push_back(c);
    }
    if (candidates.empty())
        return false;
    const Vec3f& first = candidates[0].pos;
    const double pick = world_->NoiseByte(0.0, 0.0, first.z * kNoiseZ + first.x * kNoiseX) * kByteToUnit * 0.999000013f;
    const Candidate& c = candidates[static_cast<size_t>(pick * static_cast<double>(candidates.size()))];
    const PropRule& rule = rules[c.rule];
    if (c.moved)
    {
        FlatPlace there = {};
        if ((field_->PlaceAt(c.pos.x, c.pos.z, &there) ? there.kind : 0u) != placeKind)
            return false;
    }
    if (!Free(rule, c.pos))
        return false;

    Quat q = Turn({0.0f, 1.0f, 0.0f}, c.angle);
    if (rule.Has(PropRule::kGroundNormal))
    {
        const bool far = hypotf(c.pos.x - cell.x, c.pos.z - cell.z) > 0.5f;
        q = Then(q, Between({0.0f, 1.0f, 0.0f}, Normal(c.pos.x, c.pos.z, far ? 2.0f : 4.0f)));
    }
    out->kind = kind;
    out->rule = c.rule;
    out->pos = c.pos;
    Rows(q, out->rows);
    out->colour = rule.Has(PropRule::kTakeStoneColor) ? StoneColour(c.pos) : Vec3f{1.0f, 1.0f, 1.0f};
    return true;
}

// ---------------------------------------------------------------------------------------------------------

void RetailAutoMesh::RoadsNear(float x, float z, float reach, std::vector<uint32_t>* lines) const
{
    const retail_ground::RoadNetwork& roads = field_->World().roads;
    roads.Query(x - reach, z - reach, x + reach, z + reach, lines);
    // The original asks for the types one by one and compares the whole byte, so the separate lines never answer.
    const auto bare = [&](uint32_t line)
    { return roads.Line(line).separate != 0u || RoadFlag(roads.Line(line).type) == PropRule::kFlagCount; };
    lines->erase(std::remove_if(lines->begin(), lines->end(), bare), lines->end());
}

void RetailAutoMesh::RoadProps(uint32_t line, std::vector<Prop>* out) const
{
    const retail_ground::RoadNetwork& roads = field_->World().roads;
    const uint32_t type = roads.Line(line).type;
    const PropRule::Flag flag = RoadFlag(type);
    if (flag == PropRule::kFlagCount || roads.Line(line).separate != 0u)
        return;
    const auto widest = [&](bool atEnd) // of the roads that meet at an end (0x006F59A0)
    {
        std::vector<uint32_t> node;
        roads.AtNode(line, atEnd, &node);
        float width = 0.0f;
        for (uint32_t i : node)
            width = std::max(width, retail_ground::RoadType(roads.Line(i).type).flatHalf);
        return width;
    };
    const float width0 = widest(false), width1 = widest(true);
    const std::vector<Vec2f> centre = retail_ground::RoadCentreLine(roads, line);
    if (centre.size() < 2u)
        return;

    struct Post
    {
        Vec2f pos;
        size_t segment;
    };
    std::vector<Vec2f> points;
    std::vector<Post> posts;
    for (const float side : {1.0f, -1.0f, 0.0f})
    {
        float offset = INFINITY, length = 0.0f;
        for (size_t index = 0; index < rules_[kPropRoad].size(); ++index)
        {
            const PropRule& rule = rules_[kPropRoad][index];
            if ((side == 0.0f ? rule.middle : rule.side) > 1000.0f || !rule.Has(flag))
                continue;
            const float want =
                side == 0.0f ? rule.middle : (retail_ground::RoadType(type).roadHalf + rule.side) * side;
            if (want != offset)
            {
                offset = want;
                points = retail_ground::OffsetLine(centre, offset);
                length = 0.0f;
                for (size_t i = 0; i + 1u < points.size(); ++i)
                    length += hypotf(points[i + 1u].x - points[i].x, points[i + 1u].y - points[i].y);
            }
            constexpr size_t kMaxPosts = 512u;
            const float perMetre = 1.0f / rule.frequency;
            const size_t most = std::min(kMaxPosts, static_cast<size_t>(FloorToInt(length * perMetre + 0.999999f) + 1));
            posts.clear();
            float at = rule.phase;
            for (size_t i = 0; i + 1u < points.size() && posts.size() < most; ++i)
            {
                const float dx = points[i + 1u].x - points[i].x, dz = points[i + 1u].y - points[i].y;
                const float len = hypotf(dx, dz);
                for (; at < len && posts.size() < most; at += rule.frequency)
                    posts.push_back({{points[i].x + dx * (at / len), points[i].y + dz * (at / len)}, i});
                at -= len;
            }
            const int32_t count = static_cast<int32_t>(posts.size());
            const float firstMetre = rule.crossing + width0;
            const float lastMetre = rule.phase + static_cast<float>(count) * rule.frequency - rule.frequency -
                                    (rule.frequency + rule.crossing + width1);
            const int32_t window = FloorToInt(100.0f * perMetre + 0.999999f);
            for (int32_t i = 1; i < count - 1; ++i)
            {
                const float along = rule.phase + static_cast<float>(i) * rule.frequency;
                const Vec2f p = posts[static_cast<size_t>(i)].pos;
                if (along < firstMetre || along > lastMetre ||
                    world_->Noise(0.0, 0.0, StoreDown(p.x * kNoiseX + p.y * kNoiseZ)) > rule.probability)
                    continue;
                double radius = 1e15, bend = 0.0;
                for (int32_t w = window; w > 0; --w)
                {
                    const Vec2f a = posts[static_cast<size_t>(std::max(i - w, 0))].pos;
                    const Vec2f b = posts[static_cast<size_t>(std::min(i + w, count - 1))].pos;
                    const double ax = p.x - a.x, az = p.y - a.y, bx = b.x - p.x, bz = b.y - p.y;
                    const double r = CurveRadius(ax, az, bx, bz);
                    if (r < radius)
                    {
                        radius = r;
                        bend = az * bx - bz * ax;
                    }
                }
                if (bend * side <= 0.0 ? !InRange(rule.interiorMin, rule.interiorMax, radius)
                                       : !InRange(rule.exteriorMin, rule.exteriorMax, radius))
                    continue;
                const uint16_t id = static_cast<uint16_t>(index);
                const Vec3f here = {p.x, 0.0f, p.y};
                if (rule.Has(PropRule::kLinePosition))
                {
                    const Vec2f n = posts[static_cast<size_t>(i + 1)].pos;
                    const Vec3f next = {n.x, 0.0f, n.y};
                    RoadProp(id, side > 0.0f ? here : next, side > 0.0f ? next : here, true, false, out);
                    continue;
                }
                const size_t segment = posts[static_cast<size_t>(i)].segment;
                float dx = points[segment + 1u].x - points[segment].x, dz = points[segment + 1u].y - points[segment].y;
                const float len = std::max(hypotf(dx, dz), 0.001f);
                dx /= len;
                dz /= len;
                float tx = side < 0.0f ? -dx : dx, tz = side < 0.0f ? -dz : dz;
                const bool shortCut = rule.Has(PropRule::kShortCut);
                if (shortCut)
                {
                    Vec2f target;
                    if (!FindShortCut(points, p, segment, -1, &target) &&
                        !FindShortCut(points, p, segment + 1u, 1, &target))
                        continue;
                    tx = target.x - p.x;
                    tz = target.y - p.y;
                    const float d = hypotf(tx, tz);
                    tx /= d;
                    tz /= d;
                    if ((tz * dx - tx * dz) * side < 0.0f)
                        continue;
                }
                RoadProp(id, here, {p.x + tx * rule.radius, 0.0f, p.y + tz * rule.radius}, false, shortCut, out);
            }
        }
    }
}

// 0x0078D7C0: a prop at `a`, or half way to `b`, that looks across the line from `a` to `b`.
void RetailAutoMesh::RoadProp(uint16_t index, Vec3f a, Vec3f b, bool between, bool level, std::vector<Prop>* out) const
{
    const PropRule& rule = rules_[kPropRoad][index];
    const auto clearOfRoad = [&](const Vec3f& from, const Vec3f& pos)
    {
        NearRoad road;
        field_->NearestRoadLine(from.x, from.z, &road);
        return !road.found || hypotf(road.x - pos.x, road.z - pos.z) >=
                                  fabsf(retail_ground::RoadType(road.type).roadHalf + rule.side) - 1.0f;
    };
    a.y = Height(a.x, a.z);
    b.y = Height(b.x, b.z);
    const Vec3f pos = between ? Vec3f{(a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f} : a;
    if (rule.side < 1000.0f && !(clearOfRoad(a, a) && (!between || clearOfRoad(b, b))))
        return;
    if (field_->OnPlace(pos.x, pos.z) || !Suits(rule, ClimateAt(a.x, a.y, a.z)) || !Free(rule, pos) ||
        !Flat(rule, pos.x, pos.z))
        return;
    const float dx = b.x - pos.x, dy = b.y - pos.y, dz = b.z - pos.z;
    const float flat = std::max(sqrtf(dx * dx + dz * dz), 1e-3f), len = sqrtf(flat * flat + dy * dy);
    const Vec3f ahead = {dx / flat, 0.0f, dz / flat};
    const Vec3f slope = level ? ahead : Vec3f{dx / len, dy / len, dz / len};
    const Quat turn = Then(Turn({0.0f, 1.0f, 0.0f}, 1.57f), Between({0.0f, 0.0f, 1.0f}, ahead));
    Prop prop;
    prop.kind = kPropRoad;
    prop.rule = index;
    prop.pos = pos;
    Rows(Then(turn, rule.Has(PropRule::kGroundNormal)
                        ? Between({0.0f, 1.0f, 0.0f}, Normal(pos.x, pos.z, rule.radius))
                        : Between(ahead, slope)),
         prop.rows);
    out->push_back(prop);
}

} // namespace fuelgx
