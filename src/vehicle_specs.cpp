// src/vehicle_specs.cpp
//
// Stage E6a implementation:
//   - Retail FUEL .tsc parsers (VehiclesParam.tsc, VehiclesDef.tsc, VehiclesUnlock.tsc)
//   - Unlock progression evaluator
//   - .DPC VehicleCatalog -> VehicleSpecDatabase matcher (exact CRC + archetype fallback)
//   - Slot-13 MaterialConstant_Z livery tint helper
//   - Adapter between VehicleState and the retail vehicle simulation (retail_vehicle_dynamics.h)

#include "fuelgx/vehicle_specs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace fuelgx
{
namespace
{

constexpr float kPi     = 3.14159265358979323846f;
constexpr float kTwoPi  = 6.28318530717958647692f;
constexpr uint32_t kMaxParamIndex = 678u;

inline float ClampF(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline int32_t ClampI32(int32_t v, int32_t lo, int32_t hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float WrapAnglePi(float a)
{
    while (a > kPi)
        a -= kTwoPi;
    while (a < -kPi)
        a += kTwoPi;
    return a;
}

inline Vec3f Sub3(const Vec3f& a, const Vec3f& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec3f AddScaled3(const Vec3f& a, const Vec3f& b, float s)
{
    return {a.x + b.x * s, a.y + b.y * s, a.z + b.z * s};
}

inline Vec3f Cross3(const Vec3f& a, const Vec3f& b)
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

inline Vec3f Normalize3(const Vec3f& v, const Vec3f& fallback = {0.0f, 1.0f, 0.0f})
{
    const float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (!(lenSq > 1.0e-12f) || !std::isfinite(lenSq))
        return fallback;
    const float inv = 1.0f / std::sqrt(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline bool EqualsIgnoreCaseAscii(const std::string& a, const char* b)
{
    if (!b)
        return false;
    size_t i = 0;
    for (; i < a.size() && b[i] != '\0'; ++i)
    {
        const unsigned char ca = static_cast<unsigned char>(a[i]);
        const unsigned char cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb))
            return false;
    }
    return i == a.size() && b[i] == '\0';
}

inline bool StartsWithIgnoreCaseAscii(const std::string& s, const char* prefix)
{
    if (!prefix)
        return false;
    size_t i = 0;
    for (; prefix[i] != '\0'; ++i)
    {
        if (i >= s.size())
            return false;
        const unsigned char cs = static_cast<unsigned char>(s[i]);
        const unsigned char cp = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(cs) != std::tolower(cp))
            return false;
    }
    return true;
}

inline bool EndsWithIgnoreCaseAscii(const std::string& s, const char* suffix)
{
    if (!suffix)
        return false;
    const size_t slen = std::strlen(suffix);
    if (s.size() < slen)
        return false;
    const size_t off = s.size() - slen;
    for (size_t i = 0; i < slen; ++i)
    {
        const unsigned char cs = static_cast<unsigned char>(s[off + i]);
        const unsigned char cp = static_cast<unsigned char>(suffix[i]);
        if (std::tolower(cs) != std::tolower(cp))
            return false;
    }
    return true;
}

std::string TrimAscii(const std::string& s)
{
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start])))
        ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1])))
        --end;
    return s.substr(start, end - start);
}

std::string StripComments(const std::string& line)
{
    bool inQuotes = false;
    for (size_t i = 0; i + 1 < line.size(); ++i)
    {
        if (line[i] == '"')
            inQuotes = !inQuotes;
        else if (!inQuotes && line[i] == '/' && line[i + 1] == '/')
            return line.substr(0, i);
    }
    return line;
}

std::string UnquoteToken(const std::string& tok)
{
    if (tok.size() >= 2 && tok.front() == '"' && tok.back() == '"')
        return tok.substr(1, tok.size() - 2);
    return tok;
}

// Splits a .tsc line into whitespace-separated tokens, respecting double-quoted strings.
void TokenizeTscLine(const std::string& line, std::vector<std::string>* outTokens)
{
    outTokens->clear();
    size_t i = 0;
    const size_t n = line.size();
    while (i < n)
    {
        while (i < n && std::isspace(static_cast<unsigned char>(line[i])))
            ++i;
        if (i >= n)
            break;

        std::string tok;
        if (line[i] == '"')
        {
            ++i;
            while (i < n && line[i] != '"')
                tok.push_back(line[i++]);
            if (i < n && line[i] == '"')
                ++i;
        }
        else
        {
            while (i < n && !std::isspace(static_cast<unsigned char>(line[i])))
                tok.push_back(line[i++]);
        }
        outTokens->push_back(tok);
    }
}

bool ParseFloatStrict(const std::string& s, float* out)
{
    if (s.empty())
        return false;
    char* endPtr = nullptr;
    const double val = std::strtod(s.c_str(), &endPtr);
    if (endPtr == s.c_str())
        return false;
    while (endPtr && *endPtr != '\0' && std::isspace(static_cast<unsigned char>(*endPtr)))
        ++endPtr;
    if (endPtr && *endPtr != '\0')
        return false;
    if (!std::isfinite(val))
        return false;
    if (out)
        *out = static_cast<float>(val);
    return true;
}

bool ParseInt32Strict(const std::string& s, int32_t* out)
{
    if (s.empty())
        return false;
    char* endPtr = nullptr;
    const long val = std::strtol(s.c_str(), &endPtr, 10);
    if (endPtr == s.c_str())
        return false;
    while (endPtr && *endPtr != '\0' && std::isspace(static_cast<unsigned char>(*endPtr)))
        ++endPtr;
    if (endPtr && *endPtr != '\0')
        return false;
    if (out)
        *out = static_cast<int32_t>(val);
    return true;
}

uint32_t ComputeShortNameCrc(const std::string& meshId, const std::string& skelName)
{
    if (!meshId.empty())
    {
        if (StartsWithIgnoreCaseAscii(meshId, "MESH_ID_") && meshId.size() > 8u)
            return DpcNameId(meshId.substr(8u).c_str());
    }
    if (!skelName.empty())
    {
        if (EndsWithIgnoreCaseAscii(skelName, "_SKEL") && skelName.size() > 5u)
            return DpcNameId(skelName.substr(0, skelName.size() - 5u).c_str());
        return DpcNameId(skelName.c_str());
    }
    return meshId.empty() ? 0u : DpcNameId(meshId.c_str());
}

// Finds or creates a VehicleSpecEntry in `db` keyed case-insensitively by `meshId` CRC.
VehicleSpecEntry& GetOrCreateEntry(VehicleSpecDatabase* db, const std::string& meshId)
{
    const uint32_t crc = DpcNameId(meshId.c_str());
    const int32_t existing = db->FindEntryByMeshIdCrc(crc);
    if (existing >= 0)
        return db->entries[static_cast<size_t>(existing)];

    VehicleSpecEntry entry;
    entry.meshId = meshId;
    entry.meshIdCrc = crc;
    entry.shortNameCrc = ComputeShortNameCrc(meshId, "");
    db->entries.push_back(entry);
    return db->entries.back();
}

bool ParseLiveryColorToken(const std::string& tok, VehicleLiveryColor* out)
{
    // Format: R<int>G<int>B<int> (e.g. R3G35B120)
    if (tok.size() < 6u)
        return false;
    if (tok[0] != 'R' && tok[0] != 'r')
        return false;

    const char* p = tok.c_str() + 1;
    char* end = nullptr;
    const long rVal = std::strtol(p, &end, 10);
    if (end == p || (*end != 'G' && *end != 'g'))
        return false;
    p = end + 1;
    const long gVal = std::strtol(p, &end, 10);
    if (end == p || (*end != 'B' && *end != 'b'))
        return false;
    p = end + 1;
    const long bVal = std::strtol(p, &end, 10);
    if (end == p || *end != '\0')
        return false;

    const uint8_t r = static_cast<uint8_t>(ClampI32(static_cast<int32_t>(rVal), 0, 255));
    const uint8_t g = static_cast<uint8_t>(ClampI32(static_cast<int32_t>(gVal), 0, 255));
    const uint8_t b = static_cast<uint8_t>(ClampI32(static_cast<int32_t>(bVal), 0, 255));


    out->r = r;
    out->g = g;
    out->b = b;
    return true;
}

float ValOrDefault(const float* vals, const uint8_t* hasVal, uint32_t idx, float fallback)
{
    if (idx <= kMaxParamIndex && hasVal[idx] && std::isfinite(vals[idx]))
        return vals[idx];
    return fallback;
}

void FinalizePhysicsBlock(const float* vals, const uint8_t* hasVal, VehiclePhysicsProfile* p)
{
    const auto positive = [&](uint32_t idx, float fallback) {
        const float v = ValOrDefault(vals, hasVal, idx, fallback);
        return (v > 0.0f) ? v : fallback;
    };
    const VehiclePhysicsProfile defaults;
    p->massKg           = positive(2u, defaults.massKg);
    p->frontWheelRadius = positive(49u, defaults.frontWheelRadius);
    p->rearWheelRadius  = positive(50u, p->frontWheelRadius);
    p->redlineRpm       = positive(324u, defaults.redlineRpm);
    p->idleRpm          = positive(325u, defaults.idleRpm);
    p->enginePowerWatts = positive(327u, defaults.enginePowerWatts);
    p->gearCount        = static_cast<uint32_t>(ClampI32(static_cast<int32_t>(std::lround(positive(349u, 5.0f))), 1,
                                                         static_cast<int32_t>(kMaxVehicleGears)));
    p->finalDriveRatio  = positive(350u, defaults.finalDriveRatio);
    for (uint32_t g = 0u; g < kMaxVehicleGears; ++g)
        p->gearRatios[g] = ValOrDefault(vals, hasVal, 352u + g, 0.0f);
    p->topSpeedKmh = positive(619u, defaults.topSpeedKmh);
}

void CommitPhysicsBlock(const float* vals, const uint8_t* hasVal, VehicleSpecEntry* entry)
{
    FinalizePhysicsBlock(vals, hasVal, &entry->physics);
    entry->retailParams.assign(vals, vals + kRetailVehicleParamCount);
    entry->hasPhysics = true;
}

enum class ArchetypeGroup : uint8_t
{
    Bike,
    QuadBuggy,
    Muscle,
    SuvTruck,
};

ArchetypeGroup ClassifyModelArchetype(const VehicleModel& m)
{
    if (m.isTwoWheeler)
        return ArchetypeGroup::Bike;
    const float w = m.dimensions.x;
    const float h = m.dimensions.y;
    const float l = m.dimensions.z;
    if (m.wheelRadius >= 0.48f || h >= 1.85f || l >= 4.90f)
        return ArchetypeGroup::SuvTruck;
    if ((l > 0.1f && l < 3.15f) || (l > 0.1f && (w / l) > 0.62f && h < 1.65f))
        return ArchetypeGroup::QuadBuggy;
    return ArchetypeGroup::Muscle;
}

float ArchetypeClassPenalty(ArchetypeGroup arch, const std::string& vehClass)
{
    if (arch == ArchetypeGroup::Bike)
    {
        if (EqualsIgnoreCaseAscii(vehClass, "BIKE"))
            return 0.0f;
        return 10.0f;
    }
    if (arch == ArchetypeGroup::QuadBuggy)
    {
        if (EqualsIgnoreCaseAscii(vehClass, "QUAD") || EqualsIgnoreCaseAscii(vehClass, "BUGGY"))
            return 0.0f;
        if (EqualsIgnoreCaseAscii(vehClass, "MUSCLE"))
            return 3.0f;
        return 8.0f;
    }
    if (arch == ArchetypeGroup::SuvTruck)
    {
        if (EqualsIgnoreCaseAscii(vehClass, "TRUCK") || EqualsIgnoreCaseAscii(vehClass, "SUV"))
            return 0.0f;
        if (EqualsIgnoreCaseAscii(vehClass, "BUGGY"))
            return 4.0f;
        return 8.0f;
    }
    // Muscle
    if (EqualsIgnoreCaseAscii(vehClass, "MUSCLE"))
        return 0.0f;
    if (EqualsIgnoreCaseAscii(vehClass, "BUGGY") || EqualsIgnoreCaseAscii(vehClass, "DRAGSTER"))
        return 2.5f;
    if (EqualsIgnoreCaseAscii(vehClass, "SUV"))
        return 4.0f;
    return 7.0f;
}

bool ForEachLine(const char* text, size_t len, bool (*cb)(const std::string& line, void* user), void* user)
{
    if (!text)
        return false;
    size_t pos = 0;
    while (pos < len)
    {
        size_t nl = pos;
        while (nl < len && text[nl] != '\n' && text[nl] != '\r')
            ++nl;
        std::string line(text + pos, nl - pos);
        if (!cb(line, user))
            return false;
        pos = nl;
        while (pos < len && (text[pos] == '\r' || text[pos] == '\n'))
            ++pos;
    }
    return true;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// VehicleSpecDatabase lookup methods
// ---------------------------------------------------------------------------------------------------------

int32_t VehicleSpecDatabase::FindEntryByMeshIdCrc(uint32_t crc) const
{
    if (crc == 0u)
        return -1;
    for (size_t i = 0; i < entries.size(); ++i)
    {
        if (entries[i].meshIdCrc == crc)
            return static_cast<int32_t>(i);
    }
    return -1;
}

int32_t VehicleSpecDatabase::FindEntryByMeshId(const char* meshId) const
{
    if (!meshId || meshId[0] == '\0')
        return -1;
    return FindEntryByMeshIdCrc(DpcNameId(meshId));
}

int32_t VehicleSpecDatabase::FindEntryByAnyCrc(uint32_t crc) const
{
    if (crc == 0u)
        return -1;
    for (size_t i = 0; i < entries.size(); ++i)
    {
        const VehicleSpecEntry& e = entries[i];
        if (e.meshIdCrc == crc || e.dynNameCrc == crc || e.skelNameCrc == crc || e.shortNameCrc == crc)
            return static_cast<int32_t>(i);
    }
    return -1;
}

int32_t VehicleSpecDatabase::FindEntryByInfoIndex(int32_t infoIndex) const
{
    for (size_t i = 0u; infoIndex >= 0 && i < entries.size(); ++i)
    {
        if (entries[i].infoIndex == infoIndex)
            return static_cast<int32_t>(i);
    }
    return -1;
}

const VehicleSpecEntry* VehicleSpecDatabase::GetEntry(int32_t index) const
{
    if (index < 0 || static_cast<size_t>(index) >= entries.size())
        return nullptr;
    return &entries[static_cast<size_t>(index)];
}

// ---------------------------------------------------------------------------------------------------------
// Retail .tsc Parsers
// ---------------------------------------------------------------------------------------------------------

bool ParseVehiclesParamFromTscText(const char* text, size_t len, VehicleSpecDatabase* outDb)
{
    if (!text || !outDb)
        return false;

    struct Ctx
    {
        VehicleSpecDatabase* db = nullptr;
        bool inBlock = false;
        std::string currentName;
        float vals[kMaxParamIndex + 1u] = {};
        uint8_t hasVal[kMaxParamIndex + 1u] = {};
        std::vector<std::string> tokens;
        uint32_t blocksAdded = 0u;
    } ctx;
    ctx.db = outDb;

    auto commitBlock = [&](Ctx& c) {
        if (!c.inBlock || c.currentName.empty())
        {
            c.inBlock = false;
            return;
        }
        VehicleSpecEntry& entry = GetOrCreateEntry(c.db, c.currentName);
        CommitPhysicsBlock(c.vals, c.hasVal, &entry);
        ++c.db->paramBlockCount;
        ++c.blocksAdded;
        c.inBlock = false;
        c.currentName.clear();
    };

    auto lineFn = [](const std::string& rawLine, void* user) -> bool {
        Ctx& c = *static_cast<Ctx*>(user);
        const std::string clean = TrimAscii(StripComments(rawLine));
        if (clean.empty())
            return true;

        TokenizeTscLine(clean, &c.tokens);
        if (c.tokens.empty())
            return true;

        const std::string& cmd = c.tokens[0];
        if (EqualsIgnoreCaseAscii(cmd, "DisableConsole"))
            return true;

        if (EqualsIgnoreCaseAscii(cmd, "EndOfVehiclePP"))
        {
            if (c.inBlock && !c.currentName.empty())
            {
                VehicleSpecEntry& entry = GetOrCreateEntry(c.db, c.currentName);
                CommitPhysicsBlock(c.vals, c.hasVal, &entry);
                ++c.db->paramBlockCount;
                ++c.blocksAdded;
                c.inBlock = false;
                c.currentName.clear();
            }
            return true;
        }

        if (!EqualsIgnoreCaseAscii(cmd, "VehiclePP") || c.tokens.size() < 2u)
            return true;

        int32_t idx = -1;
        if (!ParseInt32Strict(c.tokens[1], &idx) || idx < 0 || static_cast<uint32_t>(idx) > kMaxParamIndex)
            return true;

        if (idx == 0)
        {
            // Flush prior block if EndOfVehiclePP was omitted.
            if (c.inBlock && !c.currentName.empty())
            {
                VehicleSpecEntry& prev = GetOrCreateEntry(c.db, c.currentName);
                CommitPhysicsBlock(c.vals, c.hasVal, &prev);
                ++c.db->paramBlockCount;
                ++c.blocksAdded;
            }
            c.inBlock = true;
            c.currentName = (c.tokens.size() >= 3u) ? UnquoteToken(c.tokens[2]) : std::string();
            std::memset(c.vals, 0, sizeof(c.vals));
            std::memset(c.hasVal, 0, sizeof(c.hasVal));
            return true;
        }

        if (!c.inBlock)
            return true;

        float v = 0.0f;
        if (c.tokens.size() >= 3u && ParseFloatStrict(c.tokens[2], &v))
        {
            c.vals[idx] = v;
            c.hasVal[idx] = 1u;
        }
        else
        {
            // Empty/missing value -> 0.0f per spec.
            c.vals[idx] = 0.0f;
            c.hasVal[idx] = 1u;
        }
        return true;
    };

    ForEachLine(text, len, lineFn, &ctx);
    if (ctx.inBlock)
        commitBlock(ctx);

    return ctx.blocksAdded > 0u;
}

bool ParseVehiclesParamFromTscText(const std::string& text, VehicleSpecDatabase* outDb)
{
    return ParseVehiclesParamFromTscText(text.data(), text.size(), outDb);
}

bool ParseVehiclesDefFromTscText(const char* text, size_t len, VehicleSpecDatabase* outDb)
{
    if (!text || !outDb)
        return false;

    struct Ctx
    {
        VehicleSpecDatabase* db = nullptr;
        std::vector<std::string> tokens;
        uint32_t infosAdded = 0u;
    } ctx;
    ctx.db = outDb;

    auto lineFn = [](const std::string& rawLine, void* user) -> bool {
        Ctx& c = *static_cast<Ctx*>(user);
        const std::string clean = TrimAscii(StripComments(rawLine));
        if (clean.empty())
            return true;

        TokenizeTscLine(clean, &c.tokens);
        if (c.tokens.size() < 2u)
            return true;

        const std::string& cmd = c.tokens[0];
        if (EqualsIgnoreCaseAscii(cmd, "DisableConsole"))
            return true;

        const std::string meshId = UnquoteToken(c.tokens[1]);
        if (meshId.empty())
            return true;

        if (EqualsIgnoreCaseAscii(cmd, "AddVehicleInfo") && c.tokens.size() >= 9u)
        {
            VehicleSpecEntry& e = GetOrCreateEntry(c.db, meshId);
            e.vehClass    = c.tokens[2];
            e.terrainType = c.tokens[3];
            ParseInt32Strict(c.tokens[4], &e.variantNum);
            e.locKey      = c.tokens[5];
            ParseInt32Strict(c.tokens[6], &e.price);
            ParseInt32Strict(c.tokens[7], &e.tier);
            e.category    = c.tokens[8];
            if (e.infoIndex < 0)
                e.infoIndex = static_cast<int32_t>(c.infosAdded);
            if (!e.hasDef)
            {
                e.hasDef = true;
                ++c.db->defEntryCount;
            }
            ++c.infosAdded;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddVehicleParams") && c.tokens.size() >= 4u)
        {
            VehicleSpecEntry& e = GetOrCreateEntry(c.db, meshId);
            e.dynName     = c.tokens[2];
            e.dynNameCrc  = DpcNameId(e.dynName.c_str());
            e.skelName    = c.tokens[3];
            e.skelNameCrc = DpcNameId(e.skelName.c_str());
            e.shortNameCrc = ComputeShortNameCrc(e.meshId, e.skelName);
            if (c.tokens.size() >= 5u)
                e.pilotSkin = c.tokens[4];
            if (c.tokens.size() >= 6u)
                e.wheelFrontName = c.tokens[5];
            if (c.tokens.size() >= 7u)
                e.wheelRearName = c.tokens[6];
            if (c.tokens.size() >= 8u)
                e.hullName = c.tokens[7];
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddVehicleColor") && c.tokens.size() >= 3u)
        {
            VehicleLiveryColor color;
            if (ParseLiveryColorToken(c.tokens[2], &color))
            {
                VehicleSpecEntry& e = GetOrCreateEntry(c.db, meshId);
                e.liveries.push_back(color);
                ++c.db->totalColorCount;
            }
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddVehicleGPS") && c.tokens.size() >= 3u)
        {
            VehicleSpecEntry& e = GetOrCreateEntry(c.db, meshId);
            e.gpsIcon = c.tokens[2];
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddVehicleInterfaceParams") && c.tokens.size() >= 3u)
        {
            VehicleSpecEntry& e = GetOrCreateEntry(c.db, meshId);
            for (uint32_t i = 0; i < kVehicleUiParamCount && (2u + i) < c.tokens.size(); ++i)
            {
                float v = 0.0f;
                if (ParseFloatStrict(c.tokens[2u + i], &v))
                    e.interfaceParams[i] = ClampF(v, 0.0f, 1.0f);
            }
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddVehicleUnlock") && c.tokens.size() >= 3u)
        {
            VehicleSpecEntry& e = GetOrCreateEntry(c.db, meshId);
            ParseInt32Strict(c.tokens[2], &e.unlockFuelCost);
            if (c.tokens.size() >= 4u)
                e.unlockReq1 = c.tokens[3];
            if (c.tokens.size() >= 5u)
                e.unlockReq2 = c.tokens[4];
        }
        return true;
    };

    ForEachLine(text, len, lineFn, &ctx);
    return ctx.infosAdded > 0u;
}

bool ParseVehiclesDefFromTscText(const std::string& text, VehicleSpecDatabase* outDb)
{
    return ParseVehiclesDefFromTscText(text.data(), text.size(), outDb);
}

bool ParseVehiclesUnlockFromTscText(const char* text, size_t len, VehicleSpecDatabase* outDb)
{
    if (!text || !outDb)
        return false;

    struct Ctx
    {
        VehicleSpecDatabase* db = nullptr;
        std::vector<std::string> tokens;
        uint32_t rulesAdded = 0u;
    } ctx;
    ctx.db = outDb;

    auto lineFn = [](const std::string& rawLine, void* user) -> bool {
        Ctx& c = *static_cast<Ctx*>(user);
        const std::string clean = TrimAscii(StripComments(rawLine));
        if (clean.empty())
            return true;

        TokenizeTscLine(clean, &c.tokens);
        if (c.tokens.size() < 4u)
            return true;

        if (!EqualsIgnoreCaseAscii(c.tokens[0], "UnlockNeed"))
            return true;
        if (!EqualsIgnoreCaseAscii(c.tokens[1], "VEHICLE"))
            return true;

        const std::string meshId = UnquoteToken(c.tokens[2]);
        const std::string mode   = c.tokens[3];
        if (meshId.empty())
            return true;

        if (EqualsIgnoreCaseAscii(mode, "ALWAYS"))
        {
            VehicleSpecEntry& e = GetOrCreateEntry(c.db, meshId);
            e.unlockAlways = true;
            e.hasUnlockRule = true;
            ++c.db->unlockRuleCount;
            ++c.rulesAdded;
        }
        else if (EqualsIgnoreCaseAscii(mode, "HUB") && c.tokens.size() >= 5u)
        {
            VehicleSpecEntry& e = GetOrCreateEntry(c.db, meshId);
            e.unlockHubName = c.tokens[4];
            e.unlockHubCrc  = DpcNameId(e.unlockHubName.c_str());
            e.hasUnlockRule = true;
            ++c.db->unlockRuleCount;
            ++c.rulesAdded;
        }
        return true;
    };

    ForEachLine(text, len, lineFn, &ctx);
    return ctx.rulesAdded > 0u;
}

bool ParseVehiclesUnlockFromTscText(const std::string& text, VehicleSpecDatabase* outDb)
{
    return ParseVehiclesUnlockFromTscText(text.data(), text.size(), outDb);
}

bool LoadVehicleSpecDatabaseFromVfs(platform::Vfs* vfs, VehicleSpecDatabase* outDb)
{
    if (!vfs || !outDb)
        return false;

    *outDb = VehicleSpecDatabase();

    std::string paramText;
    std::string defText;
    std::string unlockText;

    const bool okParam = vfs->ReadFileText("Param/VehiclesParam.tsc", &paramText) &&
                         ParseVehiclesParamFromTscText(paramText, outDb);
    const bool okDef   = vfs->ReadFileText("GameTsc/Story/VehiclesDef.tsc", &defText) &&
                         ParseVehiclesDefFromTscText(defText, outDb);
    if (vfs->ReadFileText("GameTsc/Story/VehiclesUnlock.tsc", &unlockText))
        ParseVehiclesUnlockFromTscText(unlockText, outDb);

    return okParam && okDef;
}

bool LoadVehicleSpecDatabaseFromDir(const char* gameRootDir, VehicleSpecDatabase* outDb)
{
    if (!gameRootDir || !outDb)
        return false;
    platform::Vfs vfs(gameRootDir);
    return LoadVehicleSpecDatabaseFromVfs(&vfs, outDb);
}

// ---------------------------------------------------------------------------------------------------------
// Surface Grip & Unlock Progression
// ---------------------------------------------------------------------------------------------------------

RetailSurfaceSource UniformRetailSurface(const RetailSurfaceBlend* blend)
{
    RetailSurfaceSource source;
    source.user = const_cast<RetailSurfaceBlend*>(blend);
    source.sample = [](void* user, const Vec3f&, RetailSurfaceBlend* out) { *out = *static_cast<const RetailSurfaceBlend*>(user); };
    return source;
}

bool IsVehicleUnlocked(const VehicleSpecEntry& spec, uint32_t playerStars, uint32_t playerFuel,
                       uint32_t completedRaces)
{
    (void)completedRaces;
    if (spec.unlockAlways || spec.tier <= 1 || spec.unlockFuelCost <= 0)
        return true;

    const uint32_t fuelReq = static_cast<uint32_t>(spec.unlockFuelCost);
    const uint32_t starReq = (spec.tier > 1) ? static_cast<uint32_t>((spec.tier - 1) * 2) : 0u;
    return (playerFuel >= fuelReq) || (playerStars >= starReq);
}

// ---------------------------------------------------------------------------------------------------------
// .DPC VehicleCatalog Matcher & Livery Tint Helper
// ---------------------------------------------------------------------------------------------------------

uint32_t MatchVehicleCatalogToSpecs(const DpcScene& vehScene, const VehicleCatalog& cat,
                                    const VehicleSpecDatabase& db, std::vector<int32_t>* outSpecIndices)
{
    if (!outSpecIndices)
        return 0u;

    const size_t modelCount = cat.vehicles.size();
    outSpecIndices->assign(modelCount, -1);
    if (modelCount == 0u || db.entries.empty())
        return 0u;

    std::vector<uint8_t> used(db.entries.size(), 0u);
    uint32_t matched = 0u;

    // Pass 1: Exact CRC matching against skeleton, LOD, skin, and mesh name CRCs.
    for (size_t mi = 0; mi < modelCount; ++mi)
    {
        const VehicleModel& model = cat.vehicles[mi];
        std::vector<uint32_t> candCrcs;
        if (model.skelIndex >= 0 && static_cast<size_t>(model.skelIndex) < vehScene.skels.size())
            candCrcs.push_back(vehScene.skels[static_cast<size_t>(model.skelIndex)].nameCrc);
        if (model.lodIndex >= 0 && static_cast<size_t>(model.lodIndex) < vehScene.lods.size())
            candCrcs.push_back(vehScene.lods[static_cast<size_t>(model.lodIndex)].header.nameCrc);
        if (model.skinIndex >= 0 && static_cast<size_t>(model.skinIndex) < vehScene.skins.size())
            candCrcs.push_back(vehScene.skins[static_cast<size_t>(model.skinIndex)].header.nameCrc);
        for (size_t k = 0; k < model.meshIndices.size(); ++k)
        {
            const uint32_t idx = model.meshIndices[k];
            if (idx < vehScene.meshes.size())
                candCrcs.push_back(vehScene.meshes[idx].header.nameCrc);
        }

        int32_t bestIdx = -1;
        for (size_t c = 0; c < candCrcs.size() && bestIdx < 0; ++c)
        {
            const uint32_t crc = candCrcs[c];
            if (crc == 0u)
                continue;
            const int32_t found = db.FindEntryByAnyCrc(crc);
            if (found >= 0 && !used[static_cast<size_t>(found)])
                bestIdx = found;
        }

        if (bestIdx >= 0)
        {
            (*outSpecIndices)[mi] = bestIdx;
            used[static_cast<size_t>(bestIdx)] = 1u;
            ++matched;
        }
    }

    // Pass 2: Deterministic duplicate-free fallback by physical archetype & closest frontWheelRadius.
    for (size_t mi = 0; mi < modelCount; ++mi)
    {
        if ((*outSpecIndices)[mi] >= 0)
            continue;

        const VehicleModel& model = cat.vehicles[mi];
        const ArchetypeGroup arch = ClassifyModelArchetype(model);

        auto pickBest = [&](bool allowReuse) -> int32_t {
            int32_t bestIdx = -1;
            float bestScore = 1.0e30f;
            for (size_t e = 0; e < db.entries.size(); ++e)
            {
                if (!allowReuse && used[e])
                    continue;
                const VehicleSpecEntry& spec = db.entries[e];
                const float classPen = ArchetypeClassPenalty(arch, spec.vehClass);
                const float wheelDiff = std::fabs(spec.physics.frontWheelRadius - model.wheelRadius) * 4.0f;
                const float completenessPen = (spec.hasDef ? 0.0f : 0.25f) + (spec.hasPhysics ? 0.0f : 0.50f);
                const float score = classPen + wheelDiff + completenessPen;
                if (score < bestScore)
                {
                    bestScore = score;
                    bestIdx = static_cast<int32_t>(e);
                }
            }
            return bestIdx;
        };

        int32_t chosen = pickBest(false);
        if (chosen < 0)
            chosen = pickBest(true);
        if (chosen >= 0)
        {
            (*outSpecIndices)[mi] = chosen;
            used[static_cast<size_t>(chosen)] = 1u;
            ++matched;
        }
    }

    return matched;
}

// ---------------------------------------------------------------------------------------------------------
// Spec-Driven IT_Dyn_VehicleMove_G (0x009AE2AC) Off-Road Driving Physics
// ---------------------------------------------------------------------------------------------------------

namespace
{

constexpr float kGroundCellMeters = 4.0f; // Cell size of the retail collision terrain
constexpr float kMaxFrameSeconds = 0.10f;

// VehiclePP numbers the adapter needs beside the simulation itself
enum : uint32_t
{
    kPpBodyDrop         = 10u, // The drawn body sits this much below the simulated one
    kPpWheelRadiusFront = 49u,
    kPpWheelRadiusRear  = 50u,
    kPpHubOffsetFront   = 57u, // x, y, z
    kPpHubOffsetRear    = 60u,
    kPpWheelRestRear    = 63u, // Drawn wheel height at zero compression; the rear comes first here (0x005CAF40)
    kPpWheelRestFront   = 64u,
    kPpWheelRestAll     = 65u,
    kPpWadingDepth      = 581u,
};

// Bikes have only front and rear
uint32_t CornerOfRetailWheel(int wheel, int wheelCount)
{
    if (wheelCount <= 2)
        return (wheel == 0) ? kWheelFrontLeft : kWheelRearLeft;
    constexpr uint32_t kCorners[kRetailMaxWheels] = {kWheelFrontLeft, kWheelRearLeft, kWheelFrontRight, kWheelRearRight,
                                                     kWheelSecondRearLeft, kWheelSecondRearRight};
    return kCorners[wheel];
}

struct TerrainGround
{
    TerrainSampleFn fn = nullptr;
    void* user = nullptr;
    const RetailSurfaceSource* surfaces = nullptr;
    const VehicleState* self = nullptr;

    float Height(float x, float z) const
    {
        float y = 0.0f;
        if (fn)
            fn(x, z, &y, nullptr, nullptr, user);
        return std::isfinite(y) ? y : 0.0f;
    }
};

// One cell of the collision terrain (0x0077F510): two triangles, or a fan around its middle where an edge is bent
struct GroundCell
{
    // Rows of three along x, half a cell apart
    float at[9][3];
    int count = 0;
    uint8_t corner[8][3];

    void Build(const TerrainGround& ground, int cellX, int cellZ)
    {
        count = 0;
        for (int i = 0; i < 9; ++i)
        {
            at[i][0] = (static_cast<float>(cellX) + 0.5f * static_cast<float>(i % 3)) * kGroundCellMeters;
            at[i][2] = (static_cast<float>(cellZ) + 0.5f * static_cast<float>(i / 3)) * kGroundCellMeters;
            at[i][1] = ground.Height(at[i][0], at[i][2]);
        }
        constexpr uint8_t kEdges[4][3] = {{0, 1, 2}, {6, 3, 0}, {2, 5, 8}, {8, 7, 6}};
        bool straight[4];
        for (int e = 0; e < 4; ++e)
            straight[e] = IsStraight(std::min(kEdges[e][0], kEdges[e][2]), kEdges[e][1], std::max(kEdges[e][0], kEdges[e][2]));
        if (straight[0] && straight[1] && straight[2] && straight[3])
        {
            Add(0, 6, 8);
            Add(0, 8, 2);
            return;
        }
        for (int e = 0; e < 4; ++e)
        {
            const uint8_t* edge = kEdges[e];
            if (straight[e])
            {
                Add(edge[0], 4, edge[2]);
                continue;
            }
            Add(edge[0], 4, edge[1]);
            Add(edge[1], 4, edge[2]);
        }
    }

    void Add(uint8_t a, uint8_t b, uint8_t c)
    {
        corner[count][0] = a;
        corner[count][1] = b;
        corner[count][2] = c;
        ++count;
    }

    bool IsStraight(int from, int middle, int to) const
    {
        const auto along = [&](int point) {
            return Normalize3({at[point][0] - at[from][0], at[point][1] - at[from][1], at[point][2] - at[from][2]});
        };
        const Vec3f half = along(middle), whole = along(to);
        return half.x * whole.x + half.y * whole.y + half.z * whole.z > 0.9997f;
    }
};

// The cells around the vehicles, kept while the ground stays the same (RetailSurfaceSource::groundId), else for one step.
// Four places for each of 16 x 16: the opponents are strung along the course, and with one place those a multiple of 64 m
// apart threw each other's cells out in every step.
class GroundCells
{
public:
    void NextStep() { ++m_step; }
    const GroundCell& At(const TerrainGround& ground, int x, int z)
    {
        const uint32_t kept = ground.surfaces ? ground.surfaces->groundId : 0u;
        Slot* const set = m_slots[(z & 15) * 16 + (x & 15)];
        Slot* oldest = set;
        ++m_asked;
        for (int way = 0; way < kWays; ++way)
        {
            Slot& slot = set[way];
            if (slot.x == x && slot.z == z && slot.user == ground.user && slot.kept == kept && (kept != 0u || slot.step == m_step))
            {
                slot.asked = m_asked;
                return slot.cell;
            }
            if (m_asked - slot.asked > m_asked - oldest->asked)
                oldest = &slot;
        }
        oldest->cell.Build(ground, x, z);
        oldest->step = m_step;
        oldest->asked = m_asked;
        oldest->x = x;
        oldest->z = z;
        oldest->user = ground.user;
        oldest->kept = kept;
        return oldest->cell;
    }

private:
    static constexpr int kWays = 4;
    struct Slot
    {
        uint32_t step = 0u, asked = 0u;
        int x = INT32_MIN, z = 0;
        const void* user = nullptr;
        uint32_t kept = 0u;
        GroundCell cell;
    };
    Slot m_slots[256][kWays];
    uint32_t m_step = 1u, m_asked = 0u;
};
GroundCells s_groundCells;

int CollectGroundTriangles(void* user, const float centre[3], float radius, RetailTriangle* out, int maxTriangles)
{
    const TerrainGround& ground = *static_cast<const TerrainGround*>(user);
    const auto cellOf = [](float v) { return static_cast<int>(std::floor(v / kGroundCellMeters)); };
    const float lowX = centre[0] - radius, highX = centre[0] + radius, lowZ = centre[2] - radius, highZ = centre[2] + radius;
    int count = 0;
    for (int x = cellOf(centre[0] - radius); x <= cellOf(centre[0] + radius); ++x)
    {
        for (int z = cellOf(centre[2] - radius); z <= cellOf(centre[2] + radius); ++z)
        {
            const GroundCell& cell = s_groundCells.At(ground, x, z);
            for (int t = 0; t < cell.count && count < maxTriangles; ++t)
            {
                const float *a = cell.at[cell.corner[t][0]], *b = cell.at[cell.corner[t][1]], *c = cell.at[cell.corner[t][2]];
                if ((a[0] > highX && b[0] > highX && c[0] > highX) || (a[0] < lowX && b[0] < lowX && c[0] < lowX) ||
                    (a[2] > highZ && b[2] > highZ && c[2] > highZ) || (a[2] < lowZ && b[2] < lowZ && c[2] < lowZ))
                    continue;
                RetailTriangle& triangle = out[count++];
                std::copy(a, a + 3, triangle.a);
                std::copy(b, b + 3, triangle.b);
                std::copy(c, c + 3, triangle.c);
            }
        }
    }
    return count;
}

// The plane of the triangle under `position` (0x0077EBD0)
bool FindGroundBelow(void* user, const float position[3], float* height, float normal[3])
{
    const TerrainGround& ground = *static_cast<const TerrainGround*>(user);
    const GroundCell& cell = s_groundCells.At(ground, static_cast<int>(std::floor(position[0] / kGroundCellMeters)),
                                              static_cast<int>(std::floor(position[2] / kGroundCellMeters)));
    float most = -1.0e30f;
    for (int t = 0; t < cell.count; ++t)
    {
        const float *a = cell.at[cell.corner[t][0]], *b = cell.at[cell.corner[t][1]], *c = cell.at[cell.corner[t][2]];
        // Shares of the corners; the triangle that holds the point has none below 0
        const float bx = b[0] - a[0], bz = b[2] - a[2], cx = c[0] - a[0], cz = c[2] - a[2];
        const float px = position[0] - a[0], pz = position[2] - a[2], area = bx * cz - bz * cx;
        const float u = (px * cz - pz * cx) / area, v = (bx * pz - bz * px) / area;
        const float least = std::min({u, v, 1.0f - u - v});
        if (least <= most)
            continue;
        most = least;
        *height = a[1] + (b[1] - a[1]) * u + (c[1] - a[1]) * v;
        const Vec3f n = Normalize3(Cross3({bx, b[1] - a[1], bz}, {cx, c[1] - a[1], cz}));
        normal[0] = n.x;
        normal[1] = n.y;
        normal[2] = n.z;
    }
    return true;
}

int FindObstacles(void* user, const float centre[3], float radius, RetailObstacle* out, int maxObstacles)
{
    const TerrainGround& ground = *static_cast<const TerrainGround*>(user);
    const RetailSurfaceSource& source = *ground.surfaces;
    return source.obstacles(source.user, ground.self, {centre[0], centre[1], centre[2]}, radius, out, maxObstacles);
}

bool HasRetailParams(const VehicleSpecEntry* spec)
{
    return spec && spec->retailParams.size() >= static_cast<size_t>(kRetailVehicleParamCount);
}

float GroundNoise(void* user, float x, float z)
{
    const RetailSurfaceSource& source = *static_cast<const TerrainGround*>(user)->surfaces;
    return source.noise(source.user, x, z);
}

float WaterAboveGround(void* user, const float position[3], float* groundHeight)
{
    const TerrainGround& ground = *static_cast<const TerrainGround*>(user);
    float normal[3];
    FindGroundBelow(user, position, groundHeight, normal);
    RetailSurfaceBlend blend;
    ground.surfaces->sample(ground.surfaces->user, {position[0], *groundHeight, position[2]}, &blend);
    return std::isfinite(blend.waterDepthMeters) ? blend.waterDepthMeters : 0.0f;
}

RetailGround MakeRetailGround(TerrainGround* terrain, bool withObstacles)
{
    RetailGround ground;
    ground.user = terrain;
    ground.triangles = CollectGroundTriangles;
    ground.below = FindGroundBelow;
    if (terrain->surfaces && terrain->surfaces->noise)
        ground.noise = GroundNoise;
    if (terrain->surfaces && terrain->surfaces->sample)
        ground.water = WaterAboveGround;
    if (withObstacles && terrain->surfaces && terrain->surfaces->obstacles)
        ground.obstacles = FindObstacles;
    return ground;
}

// What each wheel stands on, taken at the bottom of the tyre as last drawn (0x005C9E80).
void SampleWheelSurfaces(const VehicleState& state, const RetailVehicleSetup& setup, const TerrainGround& terrain,
                         bool started, RetailWheelSurface* out, float* waterDepth)
{
    const float sh = std::sin(state.headingRad), ch = std::cos(state.headingRad);
    for (int w = 0; w < setup.geometry.wheelCount; ++w)
    {
        const RetailWheelState& wheel = state.retail.wheels[w];
        const float* hub = setup.geometry.wheelHub[w];
        // The drawn wheel moves with the spring, the simulated one does not
        const float shift = wheel.shownCompression + setup.params[!IsRetailRearWheel(w) ? kPpWheelRestFront : kPpWheelRestRear] +
                            setup.params[kPpWheelRestAll] - setup.params[kPpBodyDrop];
        const Vec3f at = started
            ? Vec3f{wheel.centre[0] + state.up.x * shift,
                    wheel.centre[1] + state.up.y * shift - wheel.radius + wheel.shownCompression,
                    wheel.centre[2] + state.up.z * shift}
            : Vec3f{state.position.x + hub[0] * ch + hub[2] * sh, state.position.y,
                    state.position.z - hub[0] * sh + hub[2] * ch};
        RetailSurfaceBlend blend;
        if (terrain.surfaces && terrain.surfaces->sample)
        {
            terrain.surfaces->sample(terrain.surfaces->user, at, &blend);
        }
        else
        {
            bool onRoad = true;
            float y = 0.0f;
            if (terrain.fn)
                terrain.fn(at.x, at.z, &y, nullptr, &onRoad, terrain.user);
            blend.weights[onRoad ? SP_TARMAC : SP_FLATEARTH] = 1.0f;
        }
        const float rain = std::isfinite(blend.wetness) ? ClampF(blend.wetness, 0.0f, 1.0f) : 0.0f;
        waterDepth[w] = std::isfinite(blend.waterDepthMeters) ? std::max(0.0f, blend.waterDepthMeters) : 0.0f;
        out[w] = MixRetailSurface(blend.weights, ClampF(waterDepth[w] * 100.0f + rain, 0.0f, 1.0f));
    }
}

RetailVehicleSetup MakeRetailSetup(const VehicleSpecEntry& spec, const VehicleModel* model)
{
    RetailVehicleSetup setup;
    const float* p = spec.retailParams.data();
    setup.params = p;
    setup.riddenAstride = spec.vehClass == "BIKE" || spec.vehClass == "QUAD";
    setup.geometry = spec.retailShape;
    RetailVehicleGeometry& g = setup.geometry;
    if (g.wheelCount == 0)
    {
        // Without the `_DYN` object: wheels from the visual model, hull from its bounds above the axles
        const bool bike = model && model->isTwoWheeler;
        g.wheelCount = bike ? 2 : 4;
        const bool bounded = model && model->bboxMax.y > model->bboxMin.y + 0.3f;
        const Vec3f lo = bounded ? model->bboxMin : Vec3f{-0.9f, 0.0f, -1.9f};
        const Vec3f hi = bounded ? model->bboxMax : Vec3f{0.9f, 1.4f, 1.9f};
        const float radius = model ? model->wheelRadius : p[kPpWheelRadiusFront];
        const float halfBase = 0.5f * (model ? model->wheelbase : 2.6f);
        const float halfTrack = bike ? 0.0f : 0.5f * (model ? model->trackWidth : 1.6f);
        for (int w = 0; w < g.wheelCount; ++w)
        {
            const uint32_t corner = CornerOfRetailWheel(w, g.wheelCount);
            const bool left = (corner == kWheelFrontLeft || corner == kWheelRearLeft);
            g.wheelHub[w][0] = left ? halfTrack : -halfTrack;
            g.wheelHub[w][1] = lo.y + radius;
            g.wheelHub[w][2] = !IsRetailRearWheel(w) ? halfBase : -halfBase;
            g.wheelMeshRadius[w] = radius;
        }
        const float bottom = std::min(lo.y + 0.8f * radius, hi.y - 0.2f);
        const float width = bike ? 0.5f : 0.7f;
        g.hullCentre[1] = 0.5f * (bottom + hi.y);
        g.hullHalfExtents[0] = std::max(0.1f, 0.5f * width * (hi.x - lo.x));
        g.hullHalfExtents[1] = 0.5f * (hi.y - bottom);
        g.hullHalfExtents[2] = std::max(0.3f, 0.45f * (hi.z - lo.z));
        std::copy(g.hullCentre, g.hullCentre + 3, g.outerCentre);
        std::copy(g.hullHalfExtents, g.hullHalfExtents + 3, g.outerHalfExtents);
    }
    for (int w = 0; w < g.wheelCount; ++w)
        for (uint32_t k = 0; k < 3u; ++k)
            g.wheelHub[w][k] += p[(!IsRetailRearWheel(w) ? kPpHubOffsetFront : kPpHubOffsetRear) + k];
    return setup;
}

float WheelMean(const float v[kVehicleMaxWheels])
{
    return 0.25f * (v[0] + v[1] + v[2] + v[3]);
}

// Writes the simulated pose and drivetrain into the fields rendering, audio and HUD read.
void MirrorRetailState(VehicleState* state, const VehicleModel* model, const float* p)
{
    const RetailVehicleDynamics& d = state->retail;
    state->left    = {d.left[0], d.left[1], d.left[2]};
    state->up      = {d.up[0], d.up[1], d.up[2]};
    state->forward = {d.forward[0], d.forward[1], d.forward[2]};
    state->velocity = {d.velocity[0], d.velocity[1], d.velocity[2]};
    state->yawRateRad = d.angularVelocity[1];
    state->headingRad = std::atan2(state->forward.x, state->forward.z);
    state->pitchRad = std::asin(ClampF(state->forward.y, -1.0f, 1.0f));

    // Roll about the forward axis, > 0 lowers the left side
    const Vec3f level = Normalize3({state->forward.z, 0.0f, -state->forward.x}, state->left);
    const Vec3f levelUp = Cross3(state->forward, level);
    const float roll = std::atan2(-(state->left.x * levelUp.x + state->left.y * levelUp.y + state->left.z * levelUp.z),
                                  state->left.x * level.x + state->left.y * level.y + state->left.z * level.z);
    const bool bike = d.wheelCount <= 2;
    state->rollRad = bike ? 0.0f : roll;
    state->bikeLeanRad = bike ? roll : 0.0f;
    state->steerAngleRad = std::atan2(d.wheels[0].drawnAxis[0], d.wheels[0].drawnAxis[2]);

    for (int w = 0; w < d.wheelCount; ++w)
    {
        const RetailWheelState& wheel = d.wheels[w];
        const bool front = !IsRetailRearWheel(w);
        const uint32_t corner = CornerOfRetailWheel(w, d.wheelCount);
        const float travel = p[(front ? kPpHubOffsetFront : kPpHubOffsetRear) + 1u] + wheel.compression + wheel.bumpRough +
                             p[front ? kPpWheelRestFront : kPpWheelRestRear] + p[kPpWheelRestAll];
        state->suspTravel[corner] = travel;
        state->wheelGrounded[corner] = wheel.compression > 0.0f;
        if (bike)
        {
            state->suspTravel[corner + 1u] = state->suspTravel[corner];
            state->wheelGrounded[corner + 1u] = state->wheelGrounded[corner];
        }
    }

    // `position` is the point between the tyre bottoms; BuildVehicleChassisWorldMatrix undoes this offset.
    float origin[3];
    RetailVehicleOrigin(d, origin);
    const float lift = -p[kPpBodyDrop] - (model ? model->groundClearanceOffsetY : 0.0f) + WheelMean(state->suspTravel);
    state->position = {origin[0] + state->up.x * lift, origin[1] + state->up.y * lift, origin[2] + state->up.z * lift};

    state->gear = (d.gear < 0) ? -1 : std::max(1, d.gear); // The retail neutral only lasts while standing still
    state->reversing = d.gear < 0;
    state->rpm = d.displayRpm;
    state->speedMps = d.forwardSpeed;
    state->speedKmh = d.forwardSpeed * 3.6f;

    state->retailSeen.position = state->position;
    state->retailSeen.velocity = state->velocity;
    state->retailSeen.headingRad = state->headingRad;
    state->retailSeen.yawRateRad = state->yawRateRad;
}

// Applies what other systems (collisions, rescue, scripted launches) changed since the last step.
void ApplyExternalChanges(VehicleState* state)
{
    RetailVehicleDynamics& d = state->retail;
    const Vec3f moved = Sub3(state->position, state->retailSeen.position);
    const Vec3f pushed = Sub3(state->velocity, state->retailSeen.velocity);
    const float move[3] = {moved.x, moved.y, moved.z};
    const float push[3] = {pushed.x, pushed.y, pushed.z};
    for (int k = 0; k < 3; ++k)
    {
        d.position[k] += move[k];
        d.velocity[k] += push[k];
        d.lastVelocity[k] += push[k]; // Not an acceleration the driver assists should react to
    }
    d.angularVelocity[1] += state->yawRateRad - state->retailSeen.yawRateRad;

    const float turn = WrapAnglePi(state->headingRad - state->retailSeen.headingRad);
    if (turn != 0.0f)
    {
        const float s = std::sin(0.5f * turn), c = std::cos(0.5f * turn);
        const float x = d.orientation[0], y = d.orientation[1], z = d.orientation[2], w = d.orientation[3];
        d.orientation[0] = c * x + s * z;
        d.orientation[1] = c * y + s * w;
        d.orientation[2] = c * z - s * x;
        d.orientation[3] = c * w - s * y;
    }
}

// Places the vehicle at `state->position`. Within 1 m of the ground it stands along it (0x00529480).
void StartRetailVehicle(VehicleState* state, const RetailVehicleSetup& setup, TerrainGround terrain)
{
    const RetailVehicleDynamics before = state->retail;
    RetailVehicleDynamics& d = state->retail;
    float ground[3] = {state->position.x, 0.0f, state->position.z}, normal[3] = {0.0f, 1.0f, 0.0f};
    FindGroundBelow(&terrain, ground, &ground[1], normal);
    if (state->position.y >= ground[1] + 1.0f)
    {
        ground[1] = state->position.y;
        normal[0] = normal[2] = 0.0f;
        normal[1] = 1.0f;
    }
    PlaceRetailVehicle(&d, setup, ground, normal, state->headingRad);
    state->drawn.ready = false;
    std::copy(std::begin(before.damage), std::end(before.damage), d.damage);
    std::copy(std::begin(before.dirt), std::end(before.dirt), d.dirt);
    const float velocity[3] = {state->velocity.x, state->velocity.y, state->velocity.z};
    for (int k = 0; k < 3; ++k)
    {
        d.velocity[k] = d.lastVelocity[k] = velocity[k];
        d.angularVelocity[k] = d.frameAccel[k] = 0.0f;
    }
}

void TurnWheel(VehicleState* state, uint32_t corner, float angle, bool wholeAxle)
{
    float& spin = state->wheelSpinRad[corner];
    spin += angle;
    if (std::fabs(spin) > 1.0e5f)
        spin = std::fmod(spin, kTwoPi);
    if (wholeAxle)
        state->wheelSpinRad[corner + 1u] = spin;
}

// What the original draws instead of the simulated pose (vehicle_drawn.h). Reads the simulation, never writes it.
void StepDrawnState(VehicleState* state, const float* p, float dt)
{
    const RetailVehicleDynamics& d = state->retail;
    if (state->drawn.ready)
        StepDrawnVehicle(&state->drawn, d, p, state->controls.steer, dt);
    else
        PlaceDrawnVehicle(&state->drawn, d, p);
    for (int w = 0; w < d.wheelCount; ++w)
    {
        const bool front = !IsRetailRearWheel(w);
        const uint32_t corner = CornerOfRetailWheel(w, d.wheelCount);
        state->drawnTravel[corner] = p[(front ? kPpHubOffsetFront : kPpHubOffsetRear) + 1u] + state->drawn.compression[w] +
                                     p[front ? kPpWheelRestFront : kPpWheelRestRear] + p[kPpWheelRestAll];
        if (d.wheelCount <= 2)
            state->drawnTravel[corner + 1u] = state->drawnTravel[corner];
    }
}

// Everything other systems read from `state`, after its simulation has moved on
void FinishRetailStep(VehicleState* state, const VehicleModel* model, const RetailVehicleSetup& setup,
                      const RetailWheelSurface* wheelSurfaces, const float* waterDepth, float dt)
{
    MirrorRetailState(state, model, setup.params);
    StepDrawnState(state, setup.params, dt);

    const RetailVehicleDynamics& d = state->retail;
    float depth = 0.0f;
    state->surfaceBump = 0.0f;
    for (int w = 0; w < d.wheelCount; ++w)
    {
        depth += waterDepth[w] / static_cast<float>(d.wheelCount);
        state->surfaceBump = std::max(state->surfaceBump, wheelSurfaces[w].bumpHeight);
    }
    state->waterDepthMeters = depth;
    state->inDeepWater = d.wheelCount > 0;
    for (int w = 0; w < d.wheelCount; ++w)
        state->inDeepWater = state->inDeepWater && waterDepth[w] >= setup.params[kPpWadingDepth];
    state->damageNormalized = *std::max_element(std::begin(d.damage), std::end(d.damage));
    // What vehicle and rider are drawn with: ten parts at 0.1 each, taken over once it moved by more than 0.025
    // (0x005C9090)
    float dirt = 0.0f;
    for (float part : d.dirt)
        dirt += part;
    dirt *= 0.1f;
    if (std::fabs(dirt - state->dirtiness) > 0.025f)
        state->dirtiness = dirt;
    state->isWrecked = d.wrecked;
    state->groundY = d.groundHeight;
    state->groundNormal = {d.groundNormal[0], d.groundNormal[1], d.groundNormal[2]};
    for (int w = 0; w < d.wheelCount; ++w)
    {
        const bool front = !IsRetailRearWheel(w);
        const uint32_t corner = CornerOfRetailWheel(w, d.wheelCount);
        const float radius = std::max(0.05f, setup.params[front ? kPpWheelRadiusFront : kPpWheelRadiusRear]);
        TurnWheel(state, corner, d.wheels[w].jointSpeed / radius * dt, d.wheelCount <= 2);
    }
}

// Whether a vehicle can be put back at `place`, near where it is now (0x005281C0)
bool FreeForTrail(const VehicleState& state, const RetailSurfaceSource* surfaces, const Vec3f& place,
                  TerrainSampleFn terrainFn, void* terrainUser)
{
    if (surfaces && surfaces->propNear &&
        surfaces->propNear(surfaces->user, &state, place, state.retail.boundingRadius + 2.0f))
        return false;
    if (surfaces && surfaces->sample)
    {
        RetailSurfaceBlend ground;
        surfaces->sample(surfaces->user, place, &ground);
        if (ground.waterDepthMeters > 0.1f)
            return false;
    }
    float y = place.y;
    if (std::hypot(place.x - state.position.x, place.z - state.position.z) > 1.0f && terrainFn)
        terrainFn(place.x, place.z, &y, nullptr, nullptr, terrainUser);
    return place.y - y <= 50.0f;
}

// Remembers where the vehicle has been, to put it back there (0x00528830, 0x00528780, 0x005283B0)
void ExtendTrail(VehicleState* state, const RetailSurfaceSource* surfaces, float dt, TerrainSampleFn terrainFn,
                 void* terrainUser)
{
    Vec3f place = state->position;
    VehicleTrail& trail = state->trail;
    const RetailVehicleDynamics& d = state->retail;
    if (trail.count > 0u)
    {
        trail.timer -= dt;
        if (trail.timer > 0.0f)
            return;
        trail.timer = 1.0f;
        const VehicleTrail::Point& last = trail.points[trail.count - 1u];
        if (!d.ready)
            return;
        // Only while it drives normally (0x005281C0)
        for (int w = 0; w < d.wheelCount; ++w)
            if (d.wheels[w].compression <= 0.0f || d.waterDepth[w] > 0.0f)
                return;
        if (WorldEdgeTint(state->position) > 0.0f || d.up[1] < 0.0f || d.velocity[1] < -30.0f || d.groundNormal[1] < 0.819f || d.forward[1] > 0.5f ||
            d.forward[1] < -0.707f)
            return;
        // Here, else 5 m to the left or right
        float away = 0.0f;
        bool found = false;
        for (const float side : {0.0f, 5.0f, -5.0f})
        {
            place = {state->position.x + side * d.left[0], state->position.y + side * d.left[1],
                     state->position.z + side * d.left[2]};
            away = std::hypot(place.x - last.position.x, place.z - last.position.z);
            found = away >= 10.0f && FreeForTrail(*state, surfaces, place, terrainFn, terrainUser);
            if (found)
                break;
        }
        if (!found)
            return;
        if (away > 1000.0f)
            trail.count = 0u;
    }
    if (trail.count == VehicleTrail::kMaxPoints)
    {
        std::copy(trail.points + 1, trail.points + trail.count, trail.points);
        --trail.count;
    }
    VehicleTrail::Point& p = trail.points[trail.count++];
    p.position = place;
    p.headingRad = state->headingRad;
    p.onRoad = false;
    if (surfaces && surfaces->way)
        surfaces->way(surfaces->user, place, state->forward, &p.headingRad, &p.onRoad);
}

void StepRecovery(VehicleState* state, const VehicleModel* model, bool button, bool raceEnding, float dt, TerrainSampleFn terrainFn,
                  void* terrainUser)
{
    VehicleRecovery& r = state->recovery;
    if (state->retail.position[1] < state->retail.groundHeight - 50.0f) // 0x00527B40
    {
        PutVehicleBackOnTrail(state, model, 0.0f, false, terrainFn, terrainUser);
        return;
    }
    const bool wrecked = state->retail.wrecked;
    const bool stuck = state->retail.resetWanted || WorldEdgeTint(state->position) >= 1.0f;
    const VehicleTrail& trail = state->trail;
    const bool nowhereToGo = trail.count == 0u ||
        (trail.count == 1u && std::hypot(state->position.x - trail.points[0].position.x,
                                         state->position.z - trail.points[0].position.z) < 10.0f);
    const bool pressed = button && !wrecked;
    if (pressed)
        r.buttonTime += dt;
    if (r.active)
    {
        r.time += dt;
        if (r.time >= VehicleRecovery::kDuration)
            r.active = false;
    }
    else if (!raceEnding && (wrecked || stuck || (pressed && !nowhereToGo))) // 0x0052F370
    {
        r.active = true;
        r.time = 0.0f;
        ++r.count;
    }
    const bool released = r.buttonTime > 0.0f && !pressed;
    if (r.active && r.time < VehicleRecovery::kMoveTime)
        return;
    if (r.active && (wrecked || stuck))
    {
        PutVehicleBackOnTrail(state, model, 10.0f, wrecked, terrainFn, terrainUser);
    }
    else if (r.active && released)
    {
        PutVehicleBackOnTrail(state, model, 100.0f, true, terrainFn, terrainUser);
    }
    if (!pressed)
        state->recovery.buttonTime = 0.0f;
}

} // namespace

float WorldEdgeTint(const Vec3f& position)
{
    const float beyond = std::max(std::fabs(position.x), std::fabs(position.z)) - 66000.0f;
    return std::min(std::max(1.0f + beyond / 500.0f, 0.0f), 1.0f);
}

bool VehicleObstacle(const VehicleState& vehicle, const VehicleSpecEntry* spec, const VehicleModel* model, RetailObstacle* out,
                     bool outer)
{
    if (!HasRetailParams(spec))
        return false;
    // The inverse of MirrorRetailState
    const RetailVehicleSetup setup = MakeRetailSetup(*spec, model);
    const float lift = setup.params[kPpBodyDrop] + (model ? model->groundClearanceOffsetY : 0.0f) - WheelMean(vehicle.suspTravel);
    const Vec3f origin = AddScaled3(vehicle.position, vehicle.up, lift);
    RetailVehicleBox(setup, outer, &origin.x, &vehicle.left.x, &vehicle.up.x, &vehicle.forward.x, out);
    out->mass = spec->physics.massKg;
    out->velocity[0] = vehicle.velocity.x;
    out->velocity[1] = vehicle.velocity.y;
    out->velocity[2] = vehicle.velocity.z;
    return true;
}

void VehicleStepBatch::AddDriven(int id, VehicleState* state, const VehicleModel* model, const VehicleSpecEntry* spec,
                                 const VehicleInput& input, TerrainSampleFn terrainFn, void* terrainUser,
                                 const RetailSurfaceSource* surfaces)
{
    if (!state || !HasRetailParams(spec))
        return;
    m_entries.emplace_back();
    Entry& e = m_entries.back();
    e.id = id;
    e.state = state;
    e.model = model;
    e.setup = MakeRetailSetup(*spec, model);
    e.terrainFn = terrainFn;
    e.terrainUser = terrainUser;
    e.surfaces = surfaces;
    e.driven = true;
    e.resetToTrack = input.resetToTrack;

    TerrainGround terrain = {terrainFn, terrainUser, surfaces, state};
    const bool started = state->retail.ready && state->retail.wheelCount == e.setup.geometry.wheelCount;
    if (started)
        ApplyExternalChanges(state);
    SampleWheelSurfaces(*state, e.setup, terrain, started, e.wheelSurfaces, e.waterDepth);
    if (!started)
        StartRetailVehicle(state, e.setup, terrain);

    e.input.throttle = ClampF(input.throttle, 0.0f, 1.0f);
    e.input.brake = ClampF(input.brake, 0.0f, 1.0f);
    e.input.steer = -ClampF(input.steer, -1.0f, 1.0f);
    e.input.lean = std::isfinite(input.pitchInput) ? -ClampF(input.pitchInput, -1.0f, 1.0f) : 0.0f;
    e.input.handbrake = input.handbrake;
    e.input.raceEnding = input.raceEnding;
    state->retail.following = input.pulled;
    e.input.rain = surfaces ? surfaces->rain : 0.0f;
    e.input.storm = surfaces ? surfaces->storm : nullptr;
}

void VehicleStepBatch::AddLoose(int id, RetailVehicleDynamics* state, const RetailVehicleSetup* setup,
                                TerrainSampleFn terrainFn, void* terrainUser, const RetailSurfaceSource* surfaces)
{
    if (m_loose.capacity() == 0u)
        m_loose.reserve(32u); // As many as LooseObjects moves in a frame
    m_loose.push_back({id, state, setup, terrainFn, terrainUser, surfaces});
}

void VehicleStepBatch::Vehicles(std::vector<const RetailVehicleDynamics*>* out) const
{
    out->clear();
    for (const Entry& e : m_entries)
        out->push_back(&e.state->retail);
}

void VehicleStepBatch::Run(float dt)
{
    if (!(dt > 0.0f) || !std::isfinite(dt))
    {
        m_entries.clear();
        m_loose.clear();
    }
    dt = std::min(dt, kMaxFrameSeconds);
    const size_t vehicles = m_entries.size(), count = vehicles + m_loose.size();
    // Kept from step to step: nothing here may take memory while playing
    static std::vector<TerrainGround> terrains;
    static std::vector<RetailGround> grounds;
    static std::vector<RetailVehicleStep> steps;
    if (steps.capacity() == 0u)
    {
        terrains.reserve(64u);
        grounds.reserve(64u);
        steps.reserve(64u);
    }
    terrains.resize(count);
    grounds.resize(count);
    steps.resize(count);
    for (size_t i = 0u; i < vehicles; ++i)
    {
        Entry& e = m_entries[i];
        memcpy(e.state->retail.waterDepth, e.waterDepth, sizeof(e.waterDepth));
        terrains[i] = {e.terrainFn, e.terrainUser, e.surfaces, e.state};
        grounds[i] = MakeRetailGround(&terrains[i], true);
        steps[i] = {&e.state->retail, &e.setup, e.input, e.wheelSurfaces, &grounds[i], e.id};
    }
    for (size_t i = vehicles; i < count; ++i)
    {
        const LooseEntry& e = m_loose[i - vehicles];
        terrains[i] = {e.terrainFn, e.terrainUser, e.surfaces, nullptr};
        grounds[i] = MakeRetailGround(&terrains[i], true);
        RetailVehicleInput idle;
        idle.storm = e.surfaces ? e.surfaces->storm : nullptr;
        steps[i] = {e.state, e.setup, idle, nullptr, &grounds[i], e.id};
    }
    s_groundCells.NextStep();
    StepRetailVehicles(steps.data(), static_cast<int>(count), dt);
    m_loose.clear();
    for (Entry& e : m_entries)
    {
        e.state->controls = e.input;
        FinishRetailStep(e.state, e.model, e.setup, e.wheelSurfaces, e.waterDepth, dt);
        if (e.driven)
            StepRecovery(e.state, e.model, e.resetToTrack, e.input.raceEnding, dt, e.terrainFn, e.terrainUser);
        ExtendTrail(e.state, e.surfaces, dt, e.terrainFn, e.terrainUser);
    }
    m_entries.clear();
}

void StepVehiclePhysicsWithSpec(VehicleState* state, const VehicleModel* model, const VehicleSpecEntry* spec,
                                const VehicleInput& input, float dt, TerrainSampleFn terrainFn, void* terrainUser,
                                const RetailSurfaceSource* surfaces)
{
    if (!(dt > 0.0f) || !std::isfinite(dt))
        return;
    VehicleStepBatch alone;
    alone.AddDriven(0, state, model, spec, input, terrainFn, terrainUser, surfaces);
    alone.Run(dt);
}

Vec3f ComputerVehiclePosition(const VehicleState& state)
{
    if (!state.retail.ready)
        return state.position;
    const RetailVehicleDynamics& d = state.retail;
    return {d.position[0] - d.up[0] * state.restHeight, d.position[1] - d.up[1] * state.restHeight,
            d.position[2] - d.up[2] * state.restHeight};
}

VehicleInput ChaseTargetInput(VehicleState* state, const VehicleTarget& target)
{
    VehicleInput input;
    RetailVehicleDynamics& d = state->retail;
    if (!d.ready)
        return input;
    const float *q = target.orientation, x = q[0], y = q[1], z = q[2], w = q[3];
    const float up[3] = {2.0f * (x * y - w * z), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z + w * x)};
    d.followPosition[0] = target.position.x + up[0] * state->restHeight;
    d.followPosition[1] = target.position.y + up[1] * state->restHeight;
    d.followPosition[2] = target.position.z + up[2] * state->restHeight;
    memcpy(d.followOrientation, target.orientation, sizeof(d.followOrientation));
    memcpy(d.followVelocity, &target.velocity.x, sizeof(d.followVelocity));
    d.following = true;
    const RetailVehicleInput chase = FollowRetailTarget(&d);
    input.pulled = true;
    input.throttle = chase.throttle;
    input.brake = chase.brake;
    input.steer = -chase.steer; // As AddDriven reads it
    return input;
}

void StepComputerVehicle(VehicleState* state, const VehicleModel* model, const VehicleSpecEntry* spec,
                         const VehicleTarget& target, bool simulated, float dt, TerrainSampleFn terrainFn,
                         void* terrainUser, const RetailSurfaceSource* surfaces)
{
    VehicleStepBatch alone;
    alone.AddComputer(0, state, model, spec, target, simulated, dt, terrainFn, terrainUser, surfaces);
    alone.Run(dt);
}

void VehicleStepBatch::AddComputer(int id, VehicleState* state, const VehicleModel* model, const VehicleSpecEntry* spec,
                                   const VehicleTarget& target, bool simulated, float dt, TerrainSampleFn terrainFn,
                                   void* terrainUser, const RetailSurfaceSource* surfaces)
{
    if (!state || !(dt > 0.0f) || !std::isfinite(dt))
        return;
    dt = std::min(dt, kMaxFrameSeconds);

    const float *q = target.orientation, x = q[0], y = q[1], z = q[2], w = q[3];
    const Vec3f left = {1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y + w * z), 2.0f * (x * z - w * y)};
    const Vec3f up = {2.0f * (x * y - w * z), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z + w * x)};
    const Vec3f forward = {2.0f * (x * z + w * y), 2.0f * (y * z - w * x), 1.0f - 2.0f * (x * x + y * y)};
    const float speed = forward.x * target.velocity.x + forward.y * target.velocity.y + forward.z * target.velocity.z;

    state->groundY = target.position.y;
    state->groundNormal = up;
    if (!HasRetailParams(spec))
    {
        state->position = target.position;
        state->velocity = target.velocity;
        state->left = left;
        state->up = up;
        state->forward = forward;
        state->headingRad = std::atan2(forward.x, forward.z);
        state->pitchRad = std::asin(ClampF(forward.y, -1.0f, 1.0f));
        state->speedMps = speed;
        state->speedKmh = speed * 3.6f;
        for (uint32_t corner = 0; corner < kVehicleMaxWheels; ++corner)
            TurnWheel(state, corner, speed / (model ? std::max(0.05f, model->wheelRadius) : 0.38f) * dt, false);
        return;
    }

    const RetailVehicleSetup setup = MakeRetailSetup(*spec, model);
    RetailVehicleDynamics& d = state->retail;
    bool place = !simulated;
    if (!d.ready || d.wheelCount != setup.geometry.wheelCount)
    {
        const float origin[3] = {0.0f, 0.0f, 0.0f}, level[3] = {0.0f, 1.0f, 0.0f};
        PlaceRetailVehicle(&d, setup, origin, level, 0.0f);
        state->restHeight = RetailPlacementHeight(setup); // 0x005CADC0
        place = true;
    }
    else if (simulated)
    {
        ApplyExternalChanges(state);
    }
    d.playerControlled = false;

    const float centre[3] = {target.position.x + up.x * state->restHeight, target.position.y + up.y * state->restHeight,
                             target.position.z + up.z * state->restHeight};
    if (simulated && !place)
    {
        const float dx = centre[0] - d.position[0], dy = centre[1] - d.position[1], dz = centre[2] - d.position[2];
        place = dx * dx + dy * dy + dz * dz > 50.0f * 50.0f; // Lost it (0x005C9C20)
    }
    const float velocity[3] = {target.velocity.x, target.velocity.y, target.velocity.z};
    if (place)
    {
        state->drawn.ready = false; // 0x005273B0
        // Nobody steps the pedals of a vehicle that is only moved along its path: its brake lamps go by how it slows down
        const float slowing = simulated ? 0.0f : (d.forwardSpeed - speed) / dt;
        d.brakePedal = slowing > 2.0f ? 1.0f : slowing < 0.5f ? 0.0f : d.brakePedal;
        memcpy(d.position, centre, sizeof(centre));
        memcpy(d.orientation, target.orientation, sizeof(d.orientation));
        const Vec3f axes[3] = {left, up, forward};
        float* const out[3] = {d.left, d.up, d.forward};
        for (int k = 0; k < 3; ++k)
        {
            out[k][0] = axes[k].x;
            out[k][1] = axes[k].y;
            out[k][2] = axes[k].z;
            d.velocity[k] = d.lastVelocity[k] = velocity[k];
            d.angularVelocity[k] = d.positionError[k] = d.frameAccel[k] = 0.0f;
        }
        d.wrecked = d.carried = d.resetWanted = false;
        d.stormTime = 0.0f;
        d.upsideDownTime = d.drownTime = d.airTime = 0.0f;
        std::fill(std::begin(d.damage), std::end(d.damage), 0.0f);
        d.speed = std::fabs(speed);
        d.forwardSpeed = d.drivenWheelSpeed = speed;
        for (int i = 0; i < d.wheelCount; ++i)
        {
            RetailWheelState& wheel = d.wheels[i];
            wheel.jointSpeed = speed;
            for (int k = 0; k < 3; ++k)
                wheel.centre[k] = centre[k] + d.left[k] * wheel.hub[0] + d.up[k] * wheel.hub[1] + d.forward[k] * wheel.hub[2];
        }
    }
    d.following = simulated;
    if (!simulated)
    {
        MirrorRetailState(state, model, setup.params);
        for (int i = 0; i < d.wheelCount; ++i)
            TurnWheel(state, CornerOfRetailWheel(i, d.wheelCount),
                      speed / std::max(0.05f, setup.params[!IsRetailRearWheel(i) ? kPpWheelRadiusFront : kPpWheelRadiusRear]) * dt,
                      d.wheelCount <= 2);
        return;
    }

    memcpy(d.followPosition, centre, sizeof(centre));
    memcpy(d.followOrientation, target.orientation, sizeof(d.followOrientation));
    memcpy(d.followVelocity, velocity, sizeof(velocity));

    // Everything but the player's vehicle has one surface for all wheels, looked up every 5 m. `state` still shows
    // where a vehicle was before it was placed
    const Vec3f at = place ? target.position : state->position;
    const Vec3f moved = Sub3(at, state->drivenSurfaceAt);
    if (moved.x * moved.x + moved.z * moved.z > 25.0f)
    {
        RetailSurfaceBlend blend;
        if (surfaces && surfaces->sample)
            surfaces->sample(surfaces->user, at, &blend);
        else
            blend.weights[SP_TARMAC] = 1.0f;
        state->drivenSurface = MixRetailSurface(blend.weights, ClampF(blend.waterDepthMeters * 100.0f + blend.wetness, 0.0f, 1.0f));
        state->drivenSurfaceAt = at;
        for (float& depth : d.waterDepth)
            depth = std::max(0.0f, blend.waterDepthMeters);
    }
    if (m_entries.size() == 1u && m_entries.capacity() < 8u)
        m_entries.reserve(8u); // One alone is not kept, the batch of the game is
    m_entries.emplace_back();
    Entry& e = m_entries.back();
    e.id = id;
    e.state = state;
    e.model = model;
    e.setup = setup;
    e.input = FollowRetailTarget(&d);
    e.input.rain = surfaces ? surfaces->rain : 0.0f;
    e.input.storm = surfaces ? surfaces->storm : nullptr;
    std::fill(std::begin(e.wheelSurfaces), std::end(e.wheelSurfaces), state->drivenSurface);
    memcpy(e.waterDepth, d.waterDepth, sizeof(e.waterDepth));
    e.terrainFn = terrainFn;
    e.terrainUser = terrainUser;
    e.surfaces = surfaces;
    e.driven = e.resetToTrack = false;
}

} // namespace fuelgx
