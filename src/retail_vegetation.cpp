// src/retail_vegetation.cpp
//
// Portable generator of the retail vegetation, see retail_vegetation.h. The drawing is in retail_vegetation_gxm.cpp.

#include "fuelgx/retail_vegetation.h"
#include "fuelgx/retail_noise.h"

#include <algorithm>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "retail_ground.h"

namespace fuelgx
{

namespace
{


constexpr float kTreeJitterOffset = 33.13f;
constexpr float kBushJitterOffset = 37.82f;
constexpr float kMaxVegetationHeight = 3000.0f;
constexpr float kMinGroundNormalY = 0.866f;
constexpr float kClearingRadius = 5.0f;

// Per GwRoad_Z type (records of 0x200 bytes at 0x00A67800); types 0 - 3, 14 and 17 have no vegetation rules.
struct RoadClearance
{
    float clear;         // +0xB0, nothing grows closer to the centre line
    float embankment;    // -0x20, closer than this the ground must be flatter than 45 degrees
};
constexpr uint32_t kRoadTypes = 19;
constexpr RoadClearance kRoadClearance[kRoadTypes] = {
    {0.0f, 0.0f},   {0.0f, 0.0f},   {0.0f, 0.0f},   {0.0f, 0.0f},   {6.0f, 16.0f},  {7.0f, 17.0f},  {9.0f, 24.0f},
    {11.5f, 27.0f}, {14.0f, 29.0f}, {16.0f, 33.0f}, {11.5f, 32.0f}, {14.0f, 34.5f}, {16.5f, 39.0f}, {24.0f, 26.0f},
    {0.0f, 0.0f},   {24.0f, 28.0f}, {24.0f, 26.0f}, {0.0f, 0.0f},   {32.0f, 54.0f},
};
constexpr float kNoRoadHalfWidth = 20.0f;
constexpr float kRoadReach = 60.0f;
constexpr float kMaxCliff = 0.1f;

constexpr int32_t kBoxGridDim = 64;
constexpr float kBoxGridCell = kFuelContinentSpanMeters / static_cast<float>(kBoxGridDim);

float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

int32_t Floor(double v) { return static_cast<int32_t>(floor(v)); }

// 0..1 -> 0..1 with a very steep middle (inlined all over the generator).
// The game runs the x87 unit with rounding towards minus infinity, which also shows in every stored float.
float StoreFloat(double v)
{
    const float f = static_cast<float>(v);
    return static_cast<double>(f) > v ? nextafterf(f, -INFINITY) : f;
}

constexpr double kJitterStep = 1.2f;

float Sharpen(float v)
{
    const float s = v + v - 1.0f;
    float k = s <= 0.0f ? s + 1.0f : 1.0f - s;
    k *= k;
    k *= k;
    k *= k;
    return 0.5f + 0.5f * (s <= 0.0f ? k - 1.0f : 1.0f - k);
}

Vec3f Normalized(const Vec3f& v)
{
    const float l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 1e-6f ? Vec3f{v.x / l, v.y / l, v.z / l} : v;
}

void QuatAxisAngle(const Vec3f& axis, float angle, float q[4])
{
    const float s = sinf(0.5f * angle);
    q[0] = axis.x * s;
    q[1] = axis.y * s;
    q[2] = axis.z * s;
    q[3] = cosf(0.5f * angle);
}

Vec3f QuatRotate(const float q[4], const Vec3f& v)
{
    const float tx = v.x * q[3] + v.z * q[1] - v.y * q[2];
    const float ty = v.y * q[3] + v.x * q[2] - v.z * q[0];
    const float tz = v.z * q[3] + v.y * q[0] - v.x * q[1];
    const float tw = -v.x * q[0] - v.y * q[1] - v.z * q[2];
    return {tz * q[1] + tx * q[3] - tw * q[0] - ty * q[2], tx * q[2] + ty * q[3] - tw * q[1] - tz * q[0],
            ty * q[0] + tz * q[3] - tw * q[2] - tx * q[1]};
}

// b after a.
void QuatMul(const float a[4], const float b[4], float out[4])
{
    out[0] = a[0] * b[3] + b[0] * a[3] + (a[2] * b[1] - a[1] * b[2]);
    out[1] = a[1] * b[3] + b[1] * a[3] + (a[0] * b[2] - a[2] * b[0]);
    out[2] = a[2] * b[3] + b[2] * a[3] + (a[1] * b[0] - a[0] * b[1]);
    out[3] = a[3] * b[3] - (a[0] * b[0] + a[1] * b[1] + a[2] * b[2]);
}

// Shortest rotation from +Y to the unit vector `to`.
void QuatFromUp(const Vec3f& to, float q[4])
{
    const float w = 1.0f + to.y;
    if (w < 1e-6f)
    {
        q[0] = 1.0f;
        q[1] = q[2] = q[3] = 0.0f;
        return;
    }
    const float n = 1.0f / sqrtf(to.z * to.z + to.x * to.x + w * w);
    q[0] = to.z * n;
    q[1] = 0.0f;
    q[2] = -to.x * n;
    q[3] = w * n;
}

uint32_t ReadU32(const std::vector<uint8_t>& b, size_t at)
{
    uint32_t v = 0;
    if (at + 4u <= b.size())
        memcpy(&v, b.data() + at, 4u);
    return v;
}

// The sliders of a "GenWorld Arbre" script are named by the date they were added to the editor.
void ParseTypeScript(const char* text, size_t size, VegetationType* out)
{
    struct RangeKey
    {
        const char* name;
        uint32_t biome;
    };
    static constexpr RangeKey kRanges[] = {
        {"12/11/2007 19:32", kVegBiomeCore},        {"12/11/2007 19:33", kVegBiomeAltitude},
        {"12/11/2007 19:34", kVegBiomeForest},      {"17/04/2008 19:32", kVegBiomeStormed},
        {"17/04/2008 19:33", kVegBiomeIncinerated}, {"17/04/2008 19:34", kVegBiomeFlooded},
        {"17/04/2008 19:35", kVegBiomeSanded},      {"17/04/2008 19:36", kVegBiomeSnow},
    };
    for (auto& r : out->range)
    {
        r[0] = -1e9f;
        r[1] = 1e9f;
    }
    const std::string script(text, size);
    size_t at = 0;
    while ((at = script.find('"', at)) != std::string::npos)
    {
        const size_t end = script.find('"', at + 1u);
        if (end == std::string::npos)
            break;
        const std::string name = script.substr(at + 1u, end - at - 1u);
        char* next = nullptr;
        const float a = strtof(script.c_str() + end + 1u, &next);
        const float b = strtof(next, nullptr);
        at = end + 1u;
        if (name == "12/11/2007 19:25")
        {
            out->scaleLo = a * 0.01f - 0.001f;
            out->scaleHi = b * 0.01f + 0.001f;
        }
        else if (name == "12/11/2007 19:29")
            out->lean = a * 0.01f;
        else if (name == "12/11/2007 19:30")
            out->tiltRadians = a * 0.017453292f;
        else if (name == "12/11/2007 20:01")
            out->weight = a * 0.01f;
        else if (name == "12/11/2007 20:00")
            out->flags = static_cast<uint32_t>(a);
        else if (name == "25/01/2009 13:52")
            out->trunkRadius = a * 0.01f;
        else
            for (const RangeKey& key : kRanges)
                if (name == key.name)
                {
                    out->range[key.biome][0] = a * 0.01f - 0.001f;
                    out->range[key.biome][1] = b * 0.01f + 0.001f;
                }
    }
}

uint8_t PackSignedByte(float v)
{
    return static_cast<uint8_t>(Floor(static_cast<double>(v) * 127.0 + 127.0) & 0xFF);
}

int16_t PackShort(float v)
{
    const int32_t i = Floor(v);
    return static_cast<int16_t>(i < -32768 ? -32768 : (i > 32767 ? 32767 : i));
}

uint8_t PackWind(float v)
{
    const int32_t i = Floor(v * 16.0f);
    return static_cast<uint8_t>(i < 0 ? 0 : (i > 255 ? 255 : i));
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// World grids
// ---------------------------------------------------------------------------------------------------------

void VegetationGridSampler::Patch(double u, double v, float* fu, float* fv) const
{
    const int32_t cx = Floor(u), cz = Floor(v);
    *fu = static_cast<float>(u - cx);
    *fv = static_cast<float>(v - cz);
    if (cx == cellX_ && cz == cellZ_)
        return;
    cellX_ = cx;
    cellZ_ = cz;
    const auto mirror = [](int32_t i, int32_t n) {
        if (i < 0)
            i = -i;
        if (i >= n)
            i = 2 * (n - 1) - i;
        return static_cast<uint32_t>(i < 0 ? 0 : i);
    };
    for (int32_t j = 0; j < 4; ++j)
        for (int32_t i = 0; i < 4; ++i)
            texel_[j][i] = static_cast<float>(
                grid->SampleRawTexel(mirror(cx + i - 1, static_cast<int32_t>(grid->info.width)),
                                     mirror(cz + j - 1, static_cast<int32_t>(grid->info.height))));
}

float VegetationGridSampler::Sample(float x, float z) const
{
    return SampleWithGradient(x, z, nullptr, nullptr);
}

float VegetationGridSampler::SampleWithGradient(float x, float z, float* dx, float* dz) const
{
    if (!grid)
        return 0.0f;
    const float scale = static_cast<float>(grid->info.width) * (1.0f / kFuelContinentSpanMeters);
    float s = 0.0f, t = 0.0f;
    Patch(static_cast<double>(x) * scale + 0.5 * grid->info.width,
          static_cast<double>(z) * scale + 0.5 * grid->info.height, &s, &t);
    const auto weights = [](float f, float w[4]) {
        const float g = 1.0f - f;
        w[0] = g * g * g * (1.0f / 6.0f);
        w[1] = (4.0f + f * f * (3.0f * f - 6.0f)) * (1.0f / 6.0f);
        w[2] = (4.0f + g * g * (3.0f * g - 6.0f)) * (1.0f / 6.0f);
        w[3] = f * f * f * (1.0f / 6.0f);
    };
    const auto slopes = [](float f, float w[4]) {
        const float g = 1.0f - f;
        w[0] = -0.5f * g * g;
        w[1] = f * (1.5f * f - 2.0f);
        w[2] = g * (2.0f - 1.5f * g);
        w[3] = 0.5f * f * f;
    };
    float wx[4], wz[4], row[4];
    weights(s, wx);
    weights(t, wz);
    float value = 0.0f;
    for (int j = 0; j < 4; ++j)
    {
        row[j] = texel_[j][0] * wx[0] + texel_[j][1] * wx[1] + texel_[j][2] * wx[2] + texel_[j][3] * wx[3];
        value += row[j] * wz[j];
    }
    if (dx && dz)
    {
        float gx[4], gz[4];
        slopes(s, gx);
        slopes(t, gz);
        *dx = *dz = 0.0f;
        for (int j = 0; j < 4; ++j)
        {
            *dx += wz[j] * (texel_[j][0] * gx[0] + texel_[j][1] * gx[1] + texel_[j][2] * gx[2] + texel_[j][3] * gx[3]);
            *dz += gz[j] * row[j];
        }
        *dx *= valueScale * scale;
        *dz *= valueScale * scale;
    }
    return value * valueScale;
}

float RetailVegetation::SmoothHeight(float x, float z, Vec3f* normal) const
{
    float dx = 0.0f, dz = 0.0f;
    const float h = height_.SampleWithGradient(x, z, &dx, &dz);
    if (normal)
        *normal = Normalized({-dx, 1.0f, -dz});
    return h;
}

float RetailVegetation::AmbientGrid(float x, float z) const { return Clamp01(ambient_.Sample(x, z)); }

uint8_t RetailVegetation::NoiseByte(double x, double z, double offset) const
{
    return PlaceNoiseByte(x, z, offset);
}

float RetailVegetation::Noise(double x, double z, double offset) const
{
    return static_cast<float>(NoiseByte(x, z, offset)) * kNoiseByteToUnit;
}

// Midpoint displacement noise, 500 m base cells refined three times to 62.5 m (0x004DEBF0, 0x0045BB50).
float RetailVegetation::ForestFractal(float x, float z) const
{
    constexpr float kCells = 0.016f;
    constexpr int32_t kLevels = 3;
    const double u = static_cast<double>(x) * kCells, v = static_cast<double>(z) * kCells;
    const int32_t ix = Floor(u), iz = Floor(v);
    if (ix != fractal_.cellX || iz != fractal_.cellZ)
    {
        fractal_.cellX = ix;
        fractal_.cellZ = iz;
        // Corners in the order (0,0) (1,0) (1,1) (0,1).
        const auto baseHash = [](int32_t cx, int32_t cz) {
            const uint32_t h = (static_cast<uint32_t>(cx) + 11345236u) * 0x41543u + static_cast<uint32_t>(cz) * 0x47411u;
            return static_cast<float>(kPlaceNoise[(h >> 16) & 0xFFu]) * 0.00392156886f;
        };
        const auto detail = [](int32_t cx, int32_t cz) {
            const uint32_t h = static_cast<uint32_t>(cx) * 0x316C00u + static_cast<uint32_t>(cz) * 0x28C400u;
            return static_cast<float>(kPlaceNoise[(h >> 8) & 0xFFu]) - 127.5f;
        };
        const int32_t bx = ix >> kLevels, bz = iz >> kLevels;
        float c[4] = {baseHash(bx, bz), baseHash(bx + 1, bz), baseHash(bx + 1, bz + 1), baseHash(bx, bz + 1)};
        float amount = 0.00024522061f; // halves per level; the other factors keep these ratios
        constexpr float kEdgeBias = 0.2f, kCentreGain = 1.41421356f;
        for (int32_t level = kLevels; level > 0; --level)
        {
            const int32_t half = 1 << (level - 1);
            const int32_t x0 = ix & ~((1 << level) - 1), z0 = iz & ~((1 << level) - 1);
            const auto edge = [&](float a, float b, int32_t cx, int32_t cz) {
                const float mean = (a + b) * 0.5f;
                return (amount * mean + 0.00196078443f * fabsf(a - b) + amount * kEdgeBias) * detail(cx, cz) + mean;
            };
            const float sum = c[0] + c[1] + c[2] + c[3];
            const float centre =
                (sum + (amount * kCentreGain * sum + (fabsf(c[3] - c[1]) + fabsf(c[2] - c[0])) * 0.00392156886f +
                        amount * kCentreGain * 0.8f) * detail(x0 + half, z0 + half)) * 0.25f;
            const bool right = (ix & half) != 0, down = (iz & half) != 0;
            const float top = down ? 0.0f : edge(c[0], c[1], x0 + half, z0);
            const float bottom = down ? edge(c[3], c[2], x0 + half, z0 + 2 * half) : 0.0f;
            const float left = right ? 0.0f : edge(c[0], c[3], x0, z0 + half);
            const float rightMid = right ? edge(c[1], c[2], x0 + 2 * half, z0 + half) : 0.0f;
            float n[4];
            if (!down && !right)
                n[0] = c[0], n[1] = top, n[2] = centre, n[3] = left;
            else if (!down)
                n[0] = top, n[1] = c[1], n[2] = rightMid, n[3] = centre;
            else if (!right)
                n[0] = left, n[1] = centre, n[2] = bottom, n[3] = c[3];
            else
                n[0] = centre, n[1] = rightMid, n[2] = c[2], n[3] = bottom;
            memcpy(c, n, sizeof(c));
            amount *= 0.5f;
        }
        memcpy(fractal_.corner, c, sizeof(c));
    }
    const float s = static_cast<float>(u - ix), t = static_cast<float>(v - iz);
    const float* c = fractal_.corner;
    return Clamp01((c[0] * (1.0f - s) + c[1] * s) * (1.0f - t) + (c[3] * (1.0f - s) + c[2] * s) * t);
}

// ---------------------------------------------------------------------------------------------------------
// Placement rules
// ---------------------------------------------------------------------------------------------------------

float RetailVegetation::Density(float x, float z, const Vec3f& groundNormal) const
{
    const float f = ForestFractal(x, z);
    float d = Sharpen(forest_.Sample(x, z)) - Sharpen(f * f) * 0.95f;
    d = Clamp01(d);
    if (groundNormal.y < 0.707f)
        d *= fmaxf(1.0f - (0.707f - groundNormal.y) * 100.0f, 0.0f);
    return Clamp01(d);
}

float RetailVegetation::MeadowNoise(float x, float z) const
{
    using retail_ground::GroundField;
    return Clamp01(fabsf(field_->Plasma(GroundField::kMat200, x, z) + field_->Plasma(GroundField::kMat10a, x, z)) * 0.5f);
}

void RetailVegetation::Biome(float x, float z, float height, const Vec3f& n, float out[kVegBiomeCount]) const
{
    out[kVegBiomeCore] = Clamp01(core_.Sample(x, z));
    out[kVegBiomeAltitude] = Clamp01((2500.0f - height) * 0.00666666683f + 40.0f) * 0.01f;
    out[kVegBiomeForest] = Density(x, z, n);
    out[kVegBiomeStormed] = Clamp01(stormed_.Sample(x, z));
    out[kVegBiomeIncinerated] = Clamp01(incinerated_.Sample(x, z));
    out[kVegBiomeFlooded] = Clamp01(flooded_.Sample(x, z));
    out[kVegBiomeSanded] = Clamp01(sanded_.Sample(x, z));
    // Snow lies lower on north faces and not on steep ones (0x004DE850).
    const float above = Clamp01(height - (2500.0f + n.z * 250.0f));
    out[kVegBiomeSnow] = Sharpen(Clamp01(above - (1.0f - n.y) * 2.0f));
}

uint32_t RetailVegetation::SelectType(const std::vector<VegetationType>& types, const float biome[kVegBiomeCount],
                                      float random) const
{
    const auto fits = [&](const VegetationType& t) {
        for (uint32_t i = 0; i < kVegBiomeCount; ++i)
            if (biome[i] < t.range[i][0] || biome[i] > t.range[i][1])
                return false;
        return true;
    };
    float total = 0.0f;
    for (const VegetationType& t : types)
        if (fits(t))
            total += t.weight;
    if (total > 1.0f)
        random *= total;
    float sum = 0.0f;
    for (size_t i = 0; i < types.size(); ++i)
        if (fits(types[i]))
        {
            sum += types[i].weight;
            if (random <= sum)
                return static_cast<uint32_t>(i + 1u);
        }
    return 0u;
}

bool RetailVegetation::RoadBlocks(float x, float z, bool* nearRoad) const
{
    *nearRoad = false;
    float distance = 0.0f;
    uint32_t type = 0;
    if (!field_->NearestRoad(x, z, kRoadReach, &distance, &type) || type >= kRoadTypes)
        return false;
    *nearRoad = distance < kRoadClearance[type].embankment;
    return distance < kRoadClearance[type].clear;
}

bool RetailVegetation::ClearingBlocks(const Vec3f& pos, float radius) const
{
    if (boxCellStart_.empty())
        return false;
    const int32_t cx = Floor((pos.x + 0.5f * kFuelContinentSpanMeters) / kBoxGridCell);
    const int32_t cz = Floor((pos.z + 0.5f * kFuelContinentSpanMeters) / kBoxGridCell);
    if (cx < 0 || cz < 0 || cx >= kBoxGridDim || cz >= kBoxGridDim)
        return false;
    const size_t cell = static_cast<size_t>(cz) * kBoxGridDim + static_cast<size_t>(cx);
    for (uint32_t k = boxCellStart_[cell]; k < boxCellStart_[cell + 1u]; ++k)
    {
        const std::array<float, 16>& m = terrain->genWorld.clearingBoxes[boxOrder_[k]];
        const float d[3] = {pos.x - m[3], pos.y - m[7], pos.z - m[11]};
        float outside = 0.0f;
        for (int a = 0; a < 3; ++a)
        {
            const float p = fabsf(m[4 * a] * d[0] + m[4 * a + 1] * d[1] + m[4 * a + 2] * d[2]) - m[12 + a];
            if (p > 0.0f)
                outside += p * p;
        }
        if (outside <= radius * radius)
            return true;
    }
    return false;
}

// Half the width of the road a point lies on (0x006D1D70, raw centre lines); a fixed value beside the roads.
static float RoadHalfWidth(const retail_ground::RoadNetwork& roads, float x, float z)
{
    constexpr float kReach = 30.0f;
    constexpr uint32_t kNotDrivable = 14u;
    std::vector<uint32_t> lines;
    roads.Query(x - kReach, z - kReach, x + kReach, z + kReach, &lines);
    float nearest = kReach * kReach, half = -1.0f;
    for (uint32_t index : lines)
    {
        const retail_ground::RoadNetwork::Polyline& line = roads.Line(index);
        if (line.type == kNotDrivable)
            continue;
        Vec2f a = roads.Point(line, 0u);
        for (uint32_t i = 1; i < line.count; ++i)
        {
            const Vec2f b = roads.Point(line, i);
            const float dx = b.x - a.x, dz = b.y - a.y, length2 = dx * dx + dz * dz;
            const float t = length2 > 0.0f ? Clamp01(((x - a.x) * dx + (z - a.y) * dz) / length2) : 0.0f;
            const float ox = a.x + dx * t - x, oz = a.y + dz * t - z;
            if (ox * ox + oz * oz < nearest)
            {
                nearest = ox * ox + oz * oz;
                half = retail_ground::RoadType(line.type).roadHalf;
            }
            a = b;
        }
    }
    return nearest <= half * half && half > 0.0f ? half : kNoRoadHalfWidth;
}

void RetailVegetation::SetClearings(std::vector<VegetationClearing> clearings)
{
    clearings_ = std::move(clearings);
    largestClearing_ = 0.0f;
    for (VegetationClearing& c : clearings_)
    {
        if (c.addsRoadWidth)
            c.radius += RoadHalfWidth(ground_->roads, c.roadX, c.roadZ);
        c.addsRoadWidth = false;
        largestClearing_ = std::max(largestClearing_, c.radius);
    }
    std::sort(clearings_.begin(), clearings_.end(),
              [](const VegetationClearing& a, const VegetationClearing& b) { return a.x < b.x; });
}

bool RetailVegetation::CourseBlocks(float x, float z, float radius) const
{
    const float reach = largestClearing_ + radius;
    auto it = std::lower_bound(clearings_.begin(), clearings_.end(), x - reach,
                               [](const VegetationClearing& c, float v) { return c.x < v; });
    for (; it != clearings_.end() && it->x <= x + reach; ++it)
    {
        const VegetationClearing& c = *it;
        const float dx = x - c.x, dz = z - c.z;
        if (dx * dx + dz * dz >= (c.radius + radius) * (c.radius + radius))
            continue;
        const auto meets = [&](float plant, float centre) {
            const auto cell = [&](float v) { return Floor((v - c.gridOrigin) / c.gridCell); };
            return cell(plant - radius) <= cell(centre + c.gridReach) && cell(plant + radius) >= cell(centre - c.gridReach);
        };
        if (meets(x, c.x) && meets(z, c.z))
            return true;
    }
    return false;
}

bool RetailVegetation::FindSite(VegetationLayer layer, int32_t cellX, int32_t cellZ, Site* site) const
{
    const bool tree = layer == VegetationLayer::Trees;
    float x = static_cast<float>(cellX) * kVegetationLatticeMeters;
    float z = static_cast<float>(cellZ) * kVegetationLatticeMeters;
    const uint8_t jitter = NoiseByte(x, z, tree ? kTreeJitterOffset : kBushJitterOffset);
    x = StoreFloat(static_cast<double>(jitter & 15u) * kJitterStep + x);
    z = StoreFloat(static_cast<double>(jitter >> 4) * kJitterStep + z);

    site->smoothHeight = SmoothHeight(x, z, &site->normal);
    site->random = Noise(x, z);
    if (site->normal.y < kMinGroundNormalY || (tree && site->random >= Density(x, z, site->normal)))
        return false;
    bool nearRoad = false;
    if (RoadBlocks(x, z, &nearRoad))
        return false;
    if (field_->ExcludesPlants(x, z))
        return false;
    // Plants stand on the nearest node of the lattice the ground is drawn with.
    const float ground = field_->Height(floorf(x + 0.5f), floorf(z + 0.5f));
    if (ground > kMaxVegetationHeight || ground_->LakeDepth(x, ground, z) > 0.0f ||
        ClearingBlocks({x, ground, z}, kClearingRadius) || CourseBlocks(x, z, kClearingRadius))
        return false;
    if (nearRoad)
    {
        const float dx = field_->Height(x - 1.0f, z) - field_->Height(x + 1.0f, z);
        const float dz = field_->Height(x, z - 1.0f) - field_->Height(x, z + 1.0f);
        if (dx * dx + dz * dz > 4.0f) // steeper than 45 degrees
            return false;
    }
    retail_ground::GroundPoint point;
    retail_ground::GroundSurface surface;
    field_->Evaluate(x, z, &point);
    point.height = ground;
    // Not the 2 m lattice the ground near the camera is built from.
    field_->CliffExact(x, z, site->normal, &point.cliff);
    field_->Surface(point, site->normal, 1.0f, &surface);
    if (surface.field != 0u || surface.cliff > kMaxCliff)
        return false;
    site->pos = {x, ground, z};
    // 0.05f is above 1/20: west and north of the origin a plant without jitter falls into the cell before its own.
    constexpr double kPerLattice = 0.05f;
    site->typeCellX = Floor(x * kPerLattice);
    site->typeCellZ = Floor(z * kPerLattice);
    return true;
}

VegetationPlant RetailVegetation::Generate(VegetationLayer layer, int32_t cellX, int32_t cellZ) const
{
    VegetationPlant plant;
    Site site;
    if (!FindSite(layer, cellX, cellZ, &site))
        return plant;
    plant.pos = site.pos;
    plant.groundNormal = site.normal;

    // The original keeps one type per cell of 20 m (0x00783C50): the first plant that asks decides for the others.
    // Which one is first depends on the way the player came; rows are walked in ascending order here.
    Site first = site;
    bool found = site.typeCellX == cellX && site.typeCellZ == cellZ;
    for (int32_t dz = 0; dz < 2 && !found; ++dz)
        for (int32_t dx = 0; dx < 2 && !found; ++dx)
        {
            const int32_t cx = site.typeCellX + dx, cz = site.typeCellZ + dz;
            if (cx == cellX && cz == cellZ)
                found = true;
            else if (Site other; FindSite(layer, cx, cz, &other) && other.typeCellX == site.typeCellX &&
                                 other.typeCellZ == site.typeCellZ)
            {
                first = other;
                found = true;
            }
        }
    float biome[kVegBiomeCount];
    Biome(first.pos.x, first.pos.z, first.smoothHeight, first.normal, biome);
    plant.type = static_cast<uint16_t>(
        SelectType(layer == VegetationLayer::Trees ? trees : bushes, biome, first.random));
    return plant;
}

VegetationPlant RetailVegetation::PlantAt(VegetationLayer layer, int32_t cellX, int32_t cellZ) const
{
    std::vector<CachedPlant>& cache = cache_[layer == VegetationLayer::Trees ? 0 : 1];
    if (cache.empty())
        cache.resize(static_cast<size_t>(kCacheDim) * kCacheDim);
    CachedPlant& c = cache[static_cast<size_t>(cellZ & (kCacheDim - 1)) * kCacheDim +
                           static_cast<size_t>(cellX & (kCacheDim - 1))];
    if (c.x != cellX || c.z != cellZ)
        c = {cellX, cellZ, Generate(layer, cellX, cellZ)};
    return c.plant;
}

// ---------------------------------------------------------------------------------------------------------
// Appearance
// ---------------------------------------------------------------------------------------------------------

VegetationTransform RetailVegetation::TransformOf(VegetationLayer layer, const VegetationPlant& plant) const
{
    const VegetationType& type = (layer == VegetationLayer::Trees ? trees : bushes)[plant.type - 1u];
    constexpr double kChain = 931.9283f;
    const double x = plant.pos.x, z = plant.pos.z;
    const float n0 = Noise(x + 425.23886f, z);
    const float n1 = Noise(x + n0 * kChain, z);
    const float n2 = Noise(x + n1 * kChain, z);
    const float n3 = Noise(x + n2 * kChain, z);

    Vec3f up = Normalized({plant.groundNormal.x * type.lean, plant.groundNormal.y * type.lean + 1.0f - type.lean,
                           plant.groundNormal.z * type.lean});
    float q[4], yaw[4], arc[4];
    QuatAxisAngle({1.0f, 0.0f, 0.0f}, (n1 + n1 - 1.0f) * type.tiltRadians, q);
    up = QuatRotate(q, up);
    QuatAxisAngle({0.0f, 0.0f, 1.0f}, (n2 + n2 - 1.0f) * type.tiltRadians, q);
    up = QuatRotate(q, up);
    QuatAxisAngle({0.0f, 1.0f, 0.0f}, n3 * 6.28f, yaw);
    QuatFromUp(up, arc);

    VegetationTransform t;
    QuatMul(yaw, arc, t.quat);
    t.up = QuatRotate(t.quat, {0.0f, 1.0f, 0.0f});
    t.scale = ((1.0f - n0) * type.scaleHi + type.scaleLo * n0) * 6.0f;
    t.base = {plant.pos.x, plant.pos.y - 0.25f, plant.pos.z};
    return t;
}

VegetationTrunk RetailVegetation::TrunkOf(VegetationLayer layer, uint32_t type, const Vec3f& pos, float scale) const
{
    const bool tree = layer == VegetationLayer::Trees;
    const VegetationType& t = (tree ? trees : bushes)[type - 1u];
    if (t.flags & kVegetationNoCollision)
        return {};
    return {layer, pos, fminf(t.trunkRadius * scale, 2.0f)};
}

// 0x007727A0: every canopy within reach darkens the point with the square of the distance to its centre.
float RetailVegetation::CanopyNode(int32_t nodeX, int32_t nodeZ) const
{
    if (nodes_.empty())
        nodes_.resize(static_cast<size_t>(kCacheDim) * kCacheDim);
    CachedNode& node = nodes_[static_cast<size_t>(nodeZ & (kCacheDim - 1)) * kCacheDim +
                              static_cast<size_t>(nodeX & (kCacheDim - 1))];
    if (node.x == nodeX && node.z == nodeZ)
        return node.light;
    const float x = static_cast<float>(nodeX) * 5.0f, z = static_cast<float>(nodeZ) * 5.0f;
    float light = 1.0f;
    const auto shade = [&](VegetationLayer layer, float reach, float strength, float size) {
        const float half = (reach + 20.0f) * 0.5f;
        const int32_t x0 = Floor((x - half + 0.5f) * 0.05), x1 = Floor((x + half + 0.5f) * 0.05);
        const int32_t z0 = Floor((z - half + 0.5f) * 0.05), z1 = Floor((z + half + 0.5f) * 0.05);
        const std::vector<VegetationType>& types = layer == VegetationLayer::Trees ? trees : bushes;
        for (int32_t cz = z0; cz <= z1; ++cz)
            for (int32_t cx = x0; cx <= x1; ++cx)
            {
                const VegetationPlant p = PlantAt(layer, cx, cz);
                if (p.type == 0u)
                    continue;
                const float radius = fminf(types[p.type - 1u].canopyRadius * size * 5.0f, reach);
                if (!(radius > 0.0f))
                    continue;
                const float dx = p.pos.x - x, dz = p.pos.z - z;
                const float d = fminf(sqrtf(dx * dx + dz * dz) / radius, 1.0f);
                light *= d * d * strength + (1.0f - strength);
            }
    };
    shade(VegetationLayer::Trees, 30.0f, 1.0f, 1.0f);
    shade(VegetationLayer::Bushes, 15.0f, 0.75f, 0.75f);
    node = {nodeX, nodeZ, light};
    return light;
}

float RetailVegetation::CanopyLight(float x, float z) const
{
    const float u = x * 0.2f, v = z * 0.2f;
    const int32_t ix = Floor(u), iz = Floor(v);
    const float s = u - static_cast<float>(ix), t = v - static_cast<float>(iz);
    return (CanopyNode(ix, iz) * (1.0f - s) + CanopyNode(ix + 1, iz) * s) * (1.0f - t) +
           (CanopyNode(ix, iz + 1) * (1.0f - s) + CanopyNode(ix + 1, iz + 1) * s) * t;
}

float RetailVegetation::GroundLight(float x, float z, bool canopy) const
{
    return fmaxf(AmbientGrid(x, z) * (canopy ? CanopyLight(x, z) : 1.0f) * 0.8f - 0.3f, 0.0f);
}

RetailVegetation RetailVegetation::PlacementCopy() const
{
    RetailVegetation copy = *this;
    for (std::vector<VegetationType>* types : {&copy.trees, &copy.bushes})
        for (VegetationType& type : *types)
        {
            type.nearMesh = VegetationMesh();
            type.farMesh = VegetationMesh();
        }
    copy.field_ = std::make_shared<retail_ground::GroundField>(ground_.get());
    copy.grass_ = std::make_shared<GrassNodes>();
    return copy;
}

struct VegetationCanopy::Impl
{
    retail_ground::GroundLock lock;
    RetailVegetation vegetation;
    Vec3f eye = {0.0f, 0.0f, 0.0f};
};

VegetationCanopy::VegetationCanopy(const RetailVegetation& vegetation) : impl_(new Impl())
{
    impl_->vegetation = vegetation.PlacementCopy();
}

VegetationCanopy::~VegetationCanopy() = default;

void VegetationCanopy::SetEye(const Vec3f& eye)
{
    impl_->lock.Lock();
    impl_->eye = eye;
    impl_->lock.Unlock();
}

float VegetationCanopy::Light(void* self, float x, float, float z)
{
    constexpr float kReach = 250.0f;
    Impl& s = *static_cast<VegetationCanopy*>(self)->impl_;
    s.lock.Lock();
    const float dx = x - s.eye.x, dz = z - s.eye.z;
    const float light = dx * dx + dz * dz <= kReach * kReach ? s.vegetation.CanopyLight(x, z) : 1.0f;
    s.lock.Unlock();
    return light;
}

void EmitVegetationPart(const VegetationMeshPart& part, const VegetationTransform& t, float light, uint8_t* out)
{
    // The billboard axis is the same for the whole plant.
    const uint8_t up[4] = {PackSignedByte(t.up.z), PackSignedByte(t.up.y), PackSignedByte(t.up.x), 254u};
    for (const VegetationMeshVertex& v : part.vertices)
    {
        const Vec3f p = QuatRotate(t.quat, {v.pos.x * t.scale, v.pos.y * t.scale, v.pos.z * t.scale});
        const Vec3f n = QuatRotate(t.quat, v.normal);
        const float pos[3] = {t.base.x + p.x, t.base.y + p.y, t.base.z + p.z};
        memcpy(out, pos, 12u);
        const float side = v.side * t.scale, rise = v.up * t.scale;
        const int16_t s[4] = {PackShort(v.u * 16384.0f), PackShort(v.v * 16384.0f), PackShort(side * 256.0f),
                              PackShort(rise * 256.0f)};
        memcpy(out + 12, s, 8u);
        memcpy(out + 20, up, 4u);
        const float above = fmaxf((v.up + v.pos.y) * t.scale, 0.0f);
        const float sum = pos[0] + pos[2];
        const float share = 0.5f * ((sinf(0.1f * sum) + 1.0f) * 0.5f + (sinf(0.0674f * sum) + 1.0f) * 0.5f);
        out[24] = PackWind(above * share * 0.1f);
        out[25] = PackWind(above * (1.0f - share) * 0.1f);
        out[26] = fabsf(side) + fabsf(rise) >= 0.01f ? 1u : 0u;
        out[27] = 0u;
        out[28] = PackSignedByte(n.z);
        out[29] = PackSignedByte(n.y);
        out[30] = PackSignedByte(n.x);
        out[31] = 254u;
        const float shade = Clamp01(1.0f - (v.up + v.pos.y) * t.scale * 0.06666667f);
        out[32] = out[33] = out[34] = 128u;
        out[35] = static_cast<uint8_t>(Floor(Clamp01(1.0f - (1.0f - light) * shade) * 255.0f));
        out += kVegetationVertexStride;
    }
}

// ---------------------------------------------------------------------------------------------------------
// Grass
// ---------------------------------------------------------------------------------------------------------

// The ground around the tile being generated, on the 1 m lattice.
struct RetailVegetation::GrassNodes
{
    std::vector<retail_ground::GroundPoint> points;
    struct Cover { bool known = false; retail_ground::GroundSurface surface; };
    std::vector<Cover> covers;
};

namespace
{

constexpr double kGrassJitterOffset = 29.823713f;
constexpr double kGrassChain = 931.9283f;
constexpr float kGrassKinds = 5.9f;
constexpr size_t kGrassMaterialSlot = 40u; // of GenWorld_Z
// Weights of the atlas cells and their sizes (0x009FF02C, 0x009FF04C). A kind picks one of three cells.
constexpr float kGrassWeight[8] = {10.0f, 100.0f, 10.0f, 100.0f, 10.0f, 100.0f, 10.0f, 100.0f};
constexpr float kGrassSize[8] = {1.0f, 0.66f, 1.0f, 0.66f, 1.0f, 0.66f, 1.0f, 0.66f};

// The ground record keeps shares as bytes in 1/64.
float Share64(float v) { return static_cast<float>(Floor(v * 64.0f) & 0xFF) * 0.015625f; }
float Byte255(float v) { return static_cast<float>(Floor(Clamp01(v) * 255.0f + 0.5f)); }

void PackColour(const float rgb[3], float alpha, uint8_t* out)
{
    out[0] = static_cast<uint8_t>(Byte255(rgb[2]));
    out[1] = static_cast<uint8_t>(Byte255(rgb[1]));
    out[2] = static_cast<uint8_t>(Byte255(rgb[0]));
    out[3] = static_cast<uint8_t>(Byte255(alpha));
}

} // namespace

uint32_t RetailVegetation::EmitGrass(int32_t x0, int32_t z0, int32_t cells, std::vector<uint8_t>* vertices) const
{
    const int32_t dim = cells + 3;
    GrassNodes& nodes = *grass_;
    nodes.points.resize(static_cast<size_t>(dim) * static_cast<size_t>(dim));
    nodes.covers.assign(nodes.points.size(), GrassNodes::Cover());
    const auto at = [&](int32_t ix, int32_t iz)
    { return static_cast<size_t>((iz - z0 + 1) * dim + (ix - x0 + 1)); };
    for (int32_t iz = z0 - 1; iz < z0 + cells + 2; ++iz)
        for (int32_t ix = x0 - 1; ix < x0 + cells + 2; ++ix)
        {
            retail_ground::GroundPoint& p = nodes.points[at(ix, iz)];
            p = retail_ground::GroundPoint();
            p.x = static_cast<float>(ix);
            p.z = static_cast<float>(iz);
            field_->Evaluate(p.x, p.z, &p);
        }
    const auto height = [&](int32_t ix, int32_t iz) { return nodes.points[at(ix, iz)].height; };
    const auto normalAt = [&](int32_t ix, int32_t iz)
    { return Normalized({height(ix - 1, iz) - height(ix + 1, iz), 2.0f, height(ix, iz - 1) - height(ix, iz + 1)}); };

    uint32_t count = 0;
    for (int32_t iz = z0; iz < z0 + cells; ++iz)
        for (int32_t ix = x0; ix < x0 + cells; ++ix)
        {
            const uint8_t jitter = NoiseByte(ix, iz, kGrassJitterOffset);
            const float x = StoreFloat(static_cast<double>(jitter & 15u) * 0.06666667f + ix);
            const float z = StoreFloat(static_cast<double>(jitter >> 4) * 0.06666667f + iz);
            const int32_t nx = Floor(x + 0.5f), nz = Floor(z + 0.5f);
            GrassNodes::Cover& cover = nodes.covers[at(nx, nz)];
            const Vec3f n = normalAt(nx, nz);
            if (!cover.known)
            {
                cover.known = true;
                const float canopy = CanopyLight(static_cast<float>(nx), static_cast<float>(nz));
                field_->Surface(nodes.points[at(nx, nz)], n, canopy, &cover.surface);
            }
            const retail_ground::GroundSurface& g = cover.surface;
            float amount = Share64(g.turfEdge);
            if (amount <= 0.3f)
                continue;
            amount = amount * amount + 0.15f + (g.field > 1u ? 0.3f : 0.0f);

            const int32_t cx = Floor(x), cz = Floor(z);
            const float fx = x - static_cast<float>(cx), fz = z - static_cast<float>(cz);
            const float ground = (height(cx, cz) * (1.0f - fx) + height(cx + 1, cz) * fx) * (1.0f - fz) +
                                 (height(cx, cz + 1) * (1.0f - fx) + height(cx + 1, cz + 1) * fx) * fz;
            const float pos[3] = {x, ground - (1.0f - n.y) * 0.5f, z};

            const float r = Noise(x, z), r2 = r * r;
            // Taller on hard ground: byte 0x4A of the ground record (0x006A5500) is +0x234 of the surface (0x006BB1F0).
            float size = fmaxf((r2 * 0.5f + 0.75f) * (Share64(g.stony) + 0.5f) * amount, 1.0f);
            uint32_t cell = static_cast<uint32_t>(Floor(Share64(g.grass) * kGrassKinds));
            const float total = 1.0f / (kGrassWeight[cell] + kGrassWeight[cell + 1u] + kGrassWeight[cell + 2u]);
            const float pick = Noise(r2 * kGrassChain + x, z), first = kGrassWeight[cell] * total;
            if (first <= pick)
                cell += first + kGrassWeight[cell + 1u] * total <= pick ? 2u : 1u;
            size *= kGrassSize[cell];
            const float u0 = static_cast<float>(cell & 3u) * 0.25f, v0 = static_cast<float>(cell >> 2) * 0.25f;
            const float sway = (Noise(u0 * kGrassChain + x, z) + 1.0f) * 0.5f * 2.25f * size;
            const float share = 0.25f * ((sinf(x + z) + 1.0f) + (sinf(0.25f * (x + z)) + 1.0f));

            const float mid[3] = {g.mid.r, g.mid.g, g.mid.b}, road[3] = {g.road.r, g.road.g, g.road.b};
            const float blade[3] = {g.soil.r, g.soil.g, g.soil.b};
            const float onRoad = Share64(g.roadShare);
            float root[3];
            for (int k = 0; k < 3; ++k)
                root[k] = mid[k] + (road[k] - mid[k]) * onRoad;
            const float alpha = Clamp01(Share64(g.occlusion) * 0.8f + 0.2f);

            struct Corner { float u, v, side, up; bool blade; };
            const Corner corners[kGrassVertices] = {{0.0f, 0.25f, -0.75f, 0.0f, false},
                                                    {0.0f, 0.125f, -0.75f, 0.5f, true},
                                                    {0.125f, 0.0f, 0.0f, 1.0f, true},
                                                    {0.25f, 0.125f, 0.75f, 0.5f, false},
                                                    {0.25f, 0.25f, 0.75f, 0.0f, false}};
            size_t o = vertices->size();
            vertices->resize(o + kGrassVertices * kVegetationVertexStride);
            // Retail packs the normal twice, which costs one step.
            const auto pack = [](float v) { return static_cast<uint8_t>(PackSignedByte(v) - 1u); };
            const uint8_t normal[4] = {pack(n.z), pack(n.y), pack(n.x), 127u};
            for (const Corner& c : corners)
            {
                uint8_t* out = vertices->data() + o;
                memcpy(out, pos, 12u);
                const int16_t s[4] = {PackShort((u0 + c.u) * 16384.0f), PackShort((v0 + c.v) * 16384.0f),
                                      PackShort(c.side * size * 256.0f), PackShort(c.up * size * 256.0f)};
                memcpy(out + 12, s, 8u);
                memcpy(out + 20, normal, 4u);
                out[24] = PackWind(c.blade ? sway * share : 0.0f);
                out[25] = PackWind(c.blade ? sway * (1.0f - share) : 0.0f);
                out[26] = out[27] = 0u;
                memcpy(out + 28, normal, 4u);
                PackColour(c.blade ? blade : root, alpha, out + 32);
                o += kVegetationVertexStride;
            }
            ++count;
        }
    return count;
}

// ---------------------------------------------------------------------------------------------------------
// Loading
// ---------------------------------------------------------------------------------------------------------

bool RetailVegetation::LoadMesh(const TerrainCatalogBridge& bridge, uint32_t meshLinkId, VegetationMesh* out)
{
    uint32_t classCrc = 0;
    std::vector<uint8_t> body;
    DpcMesh mesh;
    if (meshLinkId == 0u || !bridge.fetchStreamedObject(bridge.ctx, meshLinkId, &classCrc, &body) ||
        classCrc != kClassCrcMeshZ || !ParseMeshPcPayload(body.data(), body.size(), 0u, &mesh, false))
        return false;
    for (const DpcDrawGroup& g : mesh.groups)
    {
        if (g.vbIndex >= mesh.vbs.size() || g.ibIndex >= mesh.ibs.size() || g.primType != PrimitiveTriangleList)
            continue;
        const DpcVertexStream& vb = mesh.vbs[g.vbIndex];
        const DpcIndexStream& ib = mesh.ibs[g.ibIndex];
        const size_t indexCount = static_cast<size_t>(g.primCount) * 3u;
        if (vb.stride != 36u || g.startIndex + indexCount > ib.indices.size())
            continue;
        VegetationMeshPart part;
        uint32_t material = g.materialLinkId;
        if (material == 0u && g.materialIndex >= 0 &&
            static_cast<size_t>(g.materialIndex) < mesh.materialLinkIds.size())
            material = mesh.materialLinkIds[static_cast<size_t>(g.materialIndex)];
        if (bridge.resolveMaterialAnim)
            material = bridge.resolveMaterialAnim(bridge.ctx, material);
        part.materialLinkId = material;
        const auto found = std::find(atlasMaterialLinkIds.begin(), atlasMaterialLinkIds.end(), material);
        part.atlas = static_cast<uint32_t>(found - atlasMaterialLinkIds.begin());
        if (found == atlasMaterialLinkIds.end())
            atlasMaterialLinkIds.push_back(material);

        std::vector<int32_t> remap(vb.vertexCount, -1);
        for (size_t k = 0; k < indexCount; ++k)
        {
            const int32_t v = static_cast<int32_t>(ib.indices[g.startIndex + k]) + g.baseVertexIndex;
            if (v < 0 || static_cast<uint32_t>(v) >= vb.vertexCount)
                return false;
            int32_t& slot = remap[static_cast<size_t>(v)];
            if (slot < 0)
            {
                slot = static_cast<int32_t>(part.vertices.size());
                const uint8_t* src = vb.bytes.data() + static_cast<size_t>(v) * 36u;
                VegetationMeshVertex mv;
                memcpy(&mv.pos, src, 12u);
                mv.normal = {(static_cast<float>(src[18]) - 128.0f) * 0.007874016f,
                             (static_cast<float>(src[17]) - 128.0f) * 0.007874016f,
                             (static_cast<float>(src[16]) - 128.0f) * 0.007874016f};
                memcpy(&mv.u, src + 20, 16u);
                part.vertices.push_back(mv);
            }
            part.indices.push_back(static_cast<uint16_t>(slot));
        }
        out->parts.push_back(static_cast<VegetationMeshPart&&>(part));
    }
    return !out->parts.empty();
}

bool RetailVegetation::LoadType(const TerrainCatalogBridge& bridge, uint32_t nodeLinkId, VegetationType* out)
{
    uint32_t classCrc = 0;
    std::vector<uint8_t> node, lod, script;
    if (!bridge.fetchStreamedObject(bridge.ctx, nodeLinkId, &classCrc, &node) || node.size() < 24u ||
        !bridge.fetchStreamedObject(bridge.ctx, ReadU32(node, 16u), &classCrc, &lod) || classCrc != kClassCrcLodZ ||
        lod.size() < 24u ||
        !bridge.fetchStreamedObject(bridge.ctx, ReadU32(lod, lod.size() - 4u), &classCrc, &script) ||
        script.size() < 4u)
        return false;
    ParseTypeScript(reinterpret_cast<const char*>(script.data() + 4u), script.size() - 4u, out);
    // A type without meshes still takes its share of the lattice points, as in the original.
    LoadMesh(bridge, ReadU32(lod, lod.size() - 24u), &out->nearMesh);
    LoadMesh(bridge, ReadU32(lod, lod.size() - 20u), &out->farMesh);
    for (const VegetationMesh* mesh : {&out->nearMesh, &out->farMesh})
        for (const VegetationMeshPart& part : mesh->parts)
            for (const VegetationMeshVertex& v : part.vertices)
                out->canopyRadius =
                    fmaxf(out->canopyRadius, sqrtf(v.pos.x * v.pos.x + v.pos.z * v.pos.z) + v.side);
    return true;
}

bool RetailVegetation::Load(const WorldTerrain& world, const TerrainCatalogBridge& bridge)
{
    *this = RetailVegetation();
    terrain = &world;
    problem = "no GenWorld_Z or heights";
    if (!bridge.fetchStreamedObject || !world.ground || !world.continentalGrid.IsValid() || world.genWorld.treeNodeLinkIds.empty())
        return false;
    ground_ = world.ground->World();
    field_ = std::make_shared<retail_ground::GroundField>(ground_.get());
    grass_ = std::make_shared<GrassNodes>();
    height_ = {};
    height_.grid = &world.continentalGrid;
    height_.valueScale = kFuelContinentVerticalMeters / world.continentalGrid.info.maxQuantValue;
    const auto bind = [&](VegetationGridSampler* s, uint32_t slot) {
        s->grid = world.GetBiomeGridBySlot(slot);
        s->valueScale = 0.015873017f;
        return s->grid != nullptr;
    };
    problem = "a biome grid is missing";
    if (!bind(&core_, 2u) || !bind(&forest_, 7u) || !bind(&ambient_, 9u) || !bind(&incinerated_, 13u) ||
        !bind(&stormed_, 14u) || !bind(&flooded_, 15u) || !bind(&sanded_, 16u))
        return false;

    const auto loadAll = [&](const std::vector<uint32_t>& links, std::vector<VegetationType>* out) {
        out->resize(links.size());
        for (size_t i = 0; i < links.size(); ++i)
            if (!LoadType(bridge, links[i], &(*out)[i]))
                return false;
        return true;
    };
    problem = "a tree or bush cannot be read";
    if (!loadAll(world.genWorld.treeNodeLinkIds, &trees) || !loadAll(world.genWorld.bushNodeLinkIds, &bushes))
        return false;
    problem = "no grass material";
    if (world.genWorld.materialLinkIds.size() <= kGrassMaterialSlot)
        return false;
    grassAtlas = static_cast<uint32_t>(atlasMaterialLinkIds.size());
    atlasMaterialLinkIds.push_back(world.genWorld.materialLinkIds[kGrassMaterialSlot]);

    // Clearing boxes per grid cell; a box is listed in every cell its bounding circle touches.
    std::vector<std::vector<uint16_t>> cells(static_cast<size_t>(kBoxGridDim) * kBoxGridDim);
    const auto& boxes = world.genWorld.clearingBoxes;
    for (size_t i = 0; i < boxes.size(); ++i)
    {
        const std::array<float, 16>& m = boxes[i];
        const float reach = sqrtf(m[12] * m[12] + m[13] * m[13] + m[14] * m[14]) + kClearingRadius;
        const auto cell = [](float v) {
            const int32_t c = Floor((v + 0.5f * kFuelContinentSpanMeters) / kBoxGridCell);
            return c < 0 ? 0 : (c >= kBoxGridDim ? kBoxGridDim - 1 : c);
        };
        for (int32_t z = cell(m[11] - reach); z <= cell(m[11] + reach); ++z)
            for (int32_t x = cell(m[3] - reach); x <= cell(m[3] + reach); ++x)
                cells[static_cast<size_t>(z) * kBoxGridDim + static_cast<size_t>(x)].push_back(static_cast<uint16_t>(i));
    }
    boxCellStart_.push_back(0u);
    for (const auto& c : cells)
    {
        boxOrder_.insert(boxOrder_.end(), c.begin(), c.end());
        boxCellStart_.push_back(static_cast<uint16_t>(boxOrder_.size()));
    }
    problem = "";
    loaded = true;
    return true;
}

VegetationCrown CrownOfCard(const VegetationMeshPart& card, const uint8_t* pixels, size_t bytes, int32_t width, int32_t height)
{
    VegetationCrown crown;
    if (card.vertices.empty() || width < 4 || height < 4 || bytes < static_cast<size_t>(width) * static_cast<size_t>(height))
        return crown;
    const VegetationMeshVertex& v = card.vertices[0];
    float low[4] = {v.side, v.up, v.u, v.v}, high[4] = {v.side, v.up, v.u, v.v};
    for (const VegetationMeshVertex& w : card.vertices)
    {
        const float at[4] = {w.side, w.up, w.u, w.v};
        for (int i = 0; i < 4; ++i)
        {
            low[i] = fminf(low[i], at[i]);
            high[i] = fmaxf(high[i], at[i]);
        }
    }
    constexpr int kAcross = 24, kUp = 48;
    int solid = 0;
    const auto texel = [](float t, int32_t size) { return std::min(std::max(static_cast<int32_t>(t * static_cast<float>(size)), 0), size - 1); };
    for (int j = 0; j < kUp; ++j)
        for (int i = 0; i < kAcross; ++i)
        {
            const int32_t x = texel(low[2] + (high[2] - low[2]) * (static_cast<float>(i) + 0.5f) / kAcross, width);
            const int32_t y = texel(low[3] + (high[3] - low[3]) * (static_cast<float>(j) + 0.5f) / kUp, height);
            const uint8_t* block = pixels + static_cast<size_t>(y / 4 * (width / 4) + x / 4) * 16u;
            uint64_t bits = 0u;
            for (int b = 0; b < 6; ++b)
                bits |= static_cast<uint64_t>(block[2 + b]) << (8 * b);
            const int code = static_cast<int>(bits >> (3 * (y % 4 * 4 + x % 4))) & 7, a = block[0], c = block[1];
            const int alpha = code == 0 ? a : code == 1 ? c : a > c ? ((8 - code) * a + (code - 1) * c) / 7
                                     : code == 6 ? 0 : code == 7 ? 255 : ((6 - code) * a + (code - 1) * c) / 5;
            solid += alpha >= 0x80;
        }
    // The trees of the game: with leaves 0.25 to 0.41, bare and burnt ones 0.06 to 0.21
    const float cover = static_cast<float>(solid) / static_cast<float>(kAcross * kUp);
    crown.height = high[1];
    crown.radius = cover * (high[0] - low[0]);
    crown.leafy = cover >= 0.235f;
    return crown;
}
} // namespace fuelgx
