// src/ai_traffic.cpp
//
// Stage E6b implementation:
//   1. Retail AI & Hub Traffic .tsc parsers (EMD_SetNbIA, EMD_SetAIElasticParam, EMD_SetFilterIA,
//      AddMissionIASpeed, AddHubTrafficVehicle)
//   2. Course corridor for the retail computer drivers (retail_ai_driver.h), staggered non-overlapping
//      starting grid, continuous race progress & standings
//   3. TrafficManipulator_G & IACarVisibleObject zero-heap-alloc free-ride hub traffic roamers & recycling
//   4. Portable radar blip collector & PS Vita GXM distance/frustum-culled multi-vehicle draw helper

#include "fuelgx/headlights.h"
#include "fuelgx/ai_traffic.h"
#include "fuelgx/occlusion.h"
#include "fuelgx/vehicle_specs.h"
#include "fuelgx/world_axes.h"
#include "retail_ground.h"
#include "retail_race_route.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#ifdef __vita__
#include <psp2/io/fcntl.h>
#endif

namespace fuelgx
{

namespace
{


// Progress metric constants ensuring strict monotonicity across all (finished, lap, cp, -distToGate).
constexpr float kMinSegmentSpanMeters    = 50.0f;
constexpr float kGateStepMarginMeters    = 24.0f;
constexpr float kGateReachMeters         = 1.0f;  // A gate is driven through straight from here to there (0x00628330)
constexpr float kTailCompressionBudgetM  = 20.0f; // Strictly < kGateStepMarginMeters (20 < 24)
constexpr float kLapStepMarginMeters     = 8.0f;
constexpr float kFinishBaseBonusMeters   = 500.0f;
constexpr float kFinishRankBonusMeters   = 5000.0f;

// Starting grid & traffic spacing constants from Stage E6b specification.


inline bool IsFiniteF(float v)
{
    return std::isfinite(v);
}

inline bool IsFiniteVec3(const Vec3f& v)
{
    return IsFiniteF(v.x) && IsFiniteF(v.y) && IsFiniteF(v.z);
}

inline float ClampF(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float LerpF(float a, float b, float t)
{
    return a + (b - a) * t;
}

inline Vec3f Add3(const Vec3f& a, const Vec3f& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

inline Vec3f Sub3(const Vec3f& a, const Vec3f& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec3f Scale3(const Vec3f& v, float s)
{
    return {v.x * s, v.y * s, v.z * s};
}

inline float LengthSq3(const Vec3f& v)
{
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

inline float DistXZSq(const Vec3f& a, const Vec3f& b)
{
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return dx * dx + dz * dz;
}

inline float Dist3D(const Vec3f& a, const Vec3f& b)
{
    return std::sqrt(LengthSq3(Sub3(a, b)));
}

inline Vec3f Normalize3Or(const Vec3f& v, const Vec3f& fallback)
{
    const float lsq = LengthSq3(v);
    if (!IsFiniteF(lsq) || lsq < 1.0e-10f)
        return fallback;
    const float inv = 1.0f / std::sqrt(lsq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline Vec3f NormalizeXZOr(const Vec3f& v, const Vec3f& fallback)
{
    const float lsq = v.x * v.x + v.z * v.z;
    if (!IsFiniteF(lsq) || lsq < 1.0e-10f)
        return fallback;
    const float inv = 1.0f / std::sqrt(lsq);
    return {v.x * inv, 0.0f, v.z * inv};
}

// ---- Terrain callback bridge when caller passes WorldTerrain* without an explicit TerrainSampleFn --------

void WorldTerrainSampleAdapter(float x, float z, float* outY, Vec3f* outNormal, bool* outOnRoad, void* user)
{
    const WorldTerrain* terrain = static_cast<const WorldTerrain*>(user);
    if (terrain && terrain->hasTerrain)
    {
        float y = 0.0f;
        Vec3f n = {0.0f, 1.0f, 0.0f};
        bool onRoad = true;
        if (SampleTerrainHeight(*terrain, x, z, &y, &n, &onRoad) && IsFiniteF(y))
        {
            if (outY)
                *outY = y;
            if (outNormal)
                *outNormal = n;
            if (outOnRoad)
                *outOnRoad = onRoad;
            return;
        }
    }
    if (outY)
        *outY = 0.0f;
    if (outNormal)
        *outNormal = {0.0f, 1.0f, 0.0f};
    if (outOnRoad)
        *outOnRoad = true;
}

void ResolveEffectiveTerrainSampler(const WorldTerrain* terrain,
                                    TerrainSampleFn inFn, void* inUser,
                                    TerrainSampleFn* outFn, void** outUser)
{
    if (inFn)
    {
        *outFn   = inFn;
        *outUser = inUser;
    }
    else if (terrain && terrain->hasTerrain)
    {
        *outFn   = &WorldTerrainSampleAdapter;
        *outUser = const_cast<WorldTerrain*>(terrain);
    }
    else
    {
        *outFn   = nullptr;
        *outUser = nullptr;
    }
}

// ---- .tsc Script Comment Stripper & Tokenizer -----------------------------------------------------------

bool EqualsIgnoreCaseAscii(const char* a, const char* b)
{
    if (!a || !b)
        return false;
    while (*a && *b)
    {
        const unsigned char ca = static_cast<unsigned char>(*a++);
        const unsigned char cb = static_cast<unsigned char>(*b++);
        if (std::tolower(ca) != std::tolower(cb))
            return false;
    }
    return *a == '\0' && *b == '\0';
}

bool EqualsIgnoreCaseAscii(const std::string& a, const char* b)
{
    return EqualsIgnoreCaseAscii(a.c_str(), b);
}

bool ParseInt32Token(const std::string& s, int32_t* out)
{
    if (!out || s.empty())
        return false;
    char* endPtr = nullptr;
    const long v = std::strtol(s.c_str(), &endPtr, 10);
    if (endPtr == s.c_str())
        return false;
    while (*endPtr == ' ' || *endPtr == '\t' || *endPtr == '\r')
        ++endPtr;
    if (*endPtr != '\0')
        return false;
    *out = static_cast<int32_t>(v);
    return true;
}

bool ParseFloatToken(const std::string& s, float* out)
{
    if (!out || s.empty())
        return false;
    char* endPtr = nullptr;
    const float v = std::strtof(s.c_str(), &endPtr);
    if (endPtr == s.c_str())
        return false;
    if (*endPtr == 'f' || *endPtr == 'F')
        ++endPtr;
    while (*endPtr == ' ' || *endPtr == '\t' || *endPtr == '\r')
        ++endPtr;
    if (*endPtr != '\0' || !IsFiniteF(v))
        return false;
    *out = v;
    return true;
}

struct TscToken
{
    std::string text;
    bool quoted = false;
};

// Strips /* ... */ block comments while preserving line breaks and quoted strings.
void StripBlockComments(const char* src, size_t len, std::string* out)
{
    out->clear();
    out->reserve(len);
    bool inQuote = false;
    for (size_t i = 0u; i < len;)
    {
        if (!inQuote && i + 1u < len && src[i] == '/' && src[i + 1u] == '*')
        {
            i += 2u;
            while (i + 1u < len && !(src[i] == '*' && src[i + 1u] == '/'))
            {
                if (src[i] == '\n')
                    out->push_back('\n');
                ++i;
            }
            if (i + 1u < len)
                i += 2u;
            else
                break;
        }
        else if (!inQuote && i + 1u < len && src[i] == '/' && src[i + 1u] == '/')
        {
            while (i < len && src[i] != '\n')
                ++i;
        }
        else
        {
            if (src[i] == '"')
                inQuote = !inQuote;
            else if (src[i] == '\n')
                inQuote = false;
            out->push_back(src[i++]);
        }
    }
}

// Reads the next semicolon- or newline-delimited statement (respecting double quotes) and tokenizes it.
bool NextTscStatement(const std::string& cleaned, size_t* ioPos, std::vector<TscToken>* outTokens)
{
    outTokens->clear();
    const size_t n = cleaned.size();
    while (*ioPos < n)
    {
        const size_t start = *ioPos;
        bool inQuote = false;
        size_t end = start;
        while (end < n)
        {
            const char c = cleaned[end];
            if (c == '"')
                inQuote = !inQuote;
            else if (c == '\n' || (!inQuote && c == ';'))
                break;
            ++end;
        }
        *ioPos = (end < n) ? (end + 1u) : n;

        size_t i = start;
        while (i < end)
        {
            while (i < end && (cleaned[i] == ' ' || cleaned[i] == '\t' || cleaned[i] == '\r'))
                ++i;
            if (i >= end)
                break;
            if (cleaned[i] == '/' && i + 1u < end && cleaned[i + 1u] == '/')
                break;

            TscToken tok;
            if (cleaned[i] == '"')
            {
                tok.quoted = true;
                ++i;
                while (i < end && cleaned[i] != '"')
                    tok.text.push_back(cleaned[i++]);
                if (i < end && cleaned[i] == '"')
                    ++i;
            }
            else
            {
                while (i < end && cleaned[i] != ' ' && cleaned[i] != '\t' && cleaned[i] != '\r')
                {
                    if (cleaned[i] == '/' && i + 1u < end && cleaned[i + 1u] == '/')
                        break;
                    tok.text.push_back(cleaned[i++]);
                }
            }
            if (!tok.text.empty() || tok.quoted)
                outTokens->push_back(static_cast<TscToken&&>(tok));
        }

        if (!outTokens->empty())
            return true;
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// 1. Retail AI & Hub Traffic .tsc Parsers
// ---------------------------------------------------------------------------------------------------------

HubSpecialVehicleKind ClassifyHubSpecialVehicleKind(const char* radarType)
{
    if (!radarType || !radarType[0])
        return HubSpecialVehicleKind::NormalTraffic;
    if (EqualsIgnoreCaseAscii(radarType, "Radar_VistaPoint"))
        return HubSpecialVehicleKind::DopplerVista;
    if (EqualsIgnoreCaseAscii(radarType, "Radar_VehicleLivery"))
        return HubSpecialVehicleKind::DopplerLivery;
    if (EqualsIgnoreCaseAscii(radarType, "Radar_Challenge"))
        return HubSpecialVehicleKind::DopplerChallenge;
    if (EqualsIgnoreCaseAscii(radarType, "Vehicle"))
        return HubSpecialVehicleKind::Maverick;
    return HubSpecialVehicleKind::NormalTraffic;
}

uint32_t SpecialVehicleNumber(const std::vector<HubTrafficZoneDef>& zones, uint32_t zone)
{
    uint32_t number = 0u;
    for (uint32_t i = 0u; i < zone && i < zones.size(); ++i)
        number += (zones[i].kind == HubSpecialVehicleKind::Maverick) == (zones[zone].kind == HubSpecialVehicleKind::Maverick);
    return number;
}

const EmdAiMissionConfig* AiTrafficCatalog::FindEmdConfigByCrc(uint32_t missionCrc) const
{
    return FindEmdAiMissionConfig(emdConfigs, missionCrc);
}

uint32_t ParseEmdAiConfigsFromTscText(const char* text, size_t textLen,
                                      std::vector<EmdAiMissionConfig>* outConfigs)
{
    if (!text || textLen == 0u || !outConfigs)
        return 0u;

    std::string cleaned;
    StripBlockComments(text, textLen, &cleaned);

    bool inBlock = false;
    EmdAiMissionConfig cur;
    uint32_t parsedBlocks = 0u;

    std::vector<TscToken> toks;
    toks.reserve(24u);
    size_t pos = 0u;

    while (NextTscStatement(cleaned, &pos, &toks))
    {
        const std::string& cmd = toks[0].text;
        if (EqualsIgnoreCaseAscii(cmd, "EMD_Begin"))
        {
            inBlock = true;
            cur = EmdAiMissionConfig();
            if (toks.size() >= 2u && !toks[1].text.empty())
            {
                cur.missionName = toks[1].text;
                for (size_t k = 2u; k < toks.size(); ++k)
                {
                    cur.missionName.push_back(' ');
                    cur.missionName += toks[k].text;
                }
                cur.missionCrc = DpcNameId(cur.missionName.c_str());
            }
            continue;
        }

        if (!inBlock)
            continue;

        if (EqualsIgnoreCaseAscii(cmd, "EMD_End"))
        {
            inBlock = false;
            if (!cur.missionName.empty() && cur.missionCrc == 0u)
                cur.missionCrc = DpcNameId(cur.missionName.c_str());
            outConfigs->push_back(static_cast<EmdAiMissionConfig&&>(cur));
            ++parsedBlocks;
            continue;
        }

        if (EqualsIgnoreCaseAscii(cmd, "EMD_SetName") && toks.size() >= 2u)
        {
            cur.missionName = toks[1].text;
            for (size_t k = 2u; k < toks.size(); ++k)
            {
                cur.missionName.push_back(' ');
                cur.missionName += toks[k].text;
            }
            cur.missionCrc = cur.missionName.empty() ? 0u : DpcNameId(cur.missionName.c_str());
        }
        else if (EqualsIgnoreCaseAscii(cmd, "EMD_SetNbIA"))
        {
            if (toks.size() < 2u)
            {
                cur.nbAi = 0u;
            }
            else
            {
                int32_t rawCount = 0;
                if (ParseInt32Token(toks[1].text, &rawCount))
                {
                    if (rawCount < 0)
                        rawCount = 0;
                    if (rawCount > static_cast<int32_t>(kMaxAiOpponents))
                        rawCount = static_cast<int32_t>(kMaxAiOpponents);
                    cur.nbAi = static_cast<uint32_t>(rawCount);
                }
                else
                {
                    cur.nbAi = 0u;
                }
            }
        }
        else if (EqualsIgnoreCaseAscii(cmd, "EMD_SetAIElasticParam") && toks.size() >= 4u)
        {
            float gain = cur.elasticGain;
            float minF = cur.elasticMinFactor;
            float refD = cur.elasticRefDistMeters;
            if (ParseFloatToken(toks[1].text, &gain) &&
                ParseFloatToken(toks[2].text, &minF) &&
                ParseFloatToken(toks[3].text, &refD))
            {
                cur.elasticGain          = std::max(0.0f, gain);
                cur.elasticMinFactor     = ClampF(minF, 0.0f, 2.0f);
                cur.elasticRefDistMeters = (refD > 1.0f) ? refD : 1.0f;
            }
        }
        else if (EqualsIgnoreCaseAscii(cmd, "EMD_ForceStartPosition") && toks.size() >= 3u)
        {
            float fx = 0.0f, fz = 0.0f;
            if (ParseFloatToken(toks[1].text, &fx) && ParseFloatToken(toks[2].text, &fz))
                cur.forcedStartPositionsXZ.push_back({fx, fz});
        }
        else if (EqualsIgnoreCaseAscii(cmd, "EMD_SetFilterIA"))
        {
            std::memset(cur.filterFlags, 0, sizeof(cur.filterFlags));
            uint8_t count = 0u;
            for (size_t k = 1u; k < toks.size() && count < 16u; ++k)
            {
                int32_t flagVal = 0;
                if (ParseInt32Token(toks[k].text, &flagVal))
                {
                    if (flagVal < 0)
                        flagVal = 0;
                    if (flagVal > 255)
                        flagVal = 255;
                    cur.filterFlags[count++] = static_cast<uint8_t>(flagVal);
                }
            }
            cur.filterCount = count;
        }
    }

    return parsedBlocks;
}

bool ParseEmdAiConfigsFromVfs(platform::Vfs* vfs,
                              std::vector<EmdAiMissionConfig>* outConfigs,
                              const char* virtualPath)
{
    if (!vfs || !outConfigs || !virtualPath || !virtualPath[0])
        return false;
    std::string text;
    if (!vfs->ReadFileText(virtualPath, &text))
        return false;
    ParseEmdAiConfigsFromTscText(text.data(), text.size(), outConfigs);
    return true;
}

uint32_t ParseHubAiAndTrafficFromTscText(const char* text, size_t textLen,
                                         std::vector<MissionIaSpeedEntry>* outSpeeds,
                                         std::vector<HubTrafficZoneDef>* outTrafficZones)
{
    if (!text || textLen == 0u || (!outSpeeds && !outTrafficZones))
        return 0u;

    std::string cleaned;
    StripBlockComments(text, textLen, &cleaned);

    uint32_t parsedCount = 0u;
    std::vector<TscToken> toks;
    toks.reserve(16u);
    size_t pos = 0u;

    while (NextTscStatement(cleaned, &pos, &toks))
    {
        const std::string& cmd = toks[0].text;
        if (EqualsIgnoreCaseAscii(cmd, "AddMissionIASpeed") && toks.size() >= 2u)
        {
            if (outSpeeds)
            {
                MissionIaSpeedEntry entry;
                entry.missionName     = toks[1].text;
                entry.missionCrc      = entry.missionName.empty() ? 0u : DpcNameId(entry.missionName.c_str());
                entry.speedPresetTag1 = (toks.size() >= 3u) ? toks[2].text : std::string("NONE");
                entry.speedPresetTag2 = (toks.size() >= 4u) ? toks[3].text : std::string("NONE");
                outSpeeds->push_back(static_cast<MissionIaSpeedEntry&&>(entry));
            }
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddHubTrafficVehicle") && toks.size() >= 9u)
        {
            int32_t x1 = 0, x2 = 0, z1 = 0, z2 = 0;
            if (ParseInt32Token(toks[4].text, &x1) &&
                ParseInt32Token(toks[5].text, &x2) &&
                ParseInt32Token(toks[6].text, &z1) &&
                ParseInt32Token(toks[7].text, &z2))
            {
                if (outTrafficZones)
                {
                    HubTrafficZoneDef zone;
                    zone.hubName          = toks[1].text;
                    zone.hubCrc           = zone.hubName.empty() ? 0u : DpcNameId(zone.hubName.c_str());
                    zone.radarType        = toks[2].text;
                    zone.radarTypeCrc     = zone.radarType.empty() ? 0u : DpcNameId(zone.radarType.c_str());
                    zone.kind             = ClassifyHubSpecialVehicleKind(zone.radarType.c_str());
                    zone.meshId           = toks[3].text;
                    zone.meshIdCrc        = zone.meshId.empty() ? 0u : DpcNameId(zone.meshId.c_str());
                    zone.minX             = std::min(x1, x2);
                    zone.maxX             = std::max(x1, x2);
                    zone.minZ             = std::min(z1, z2);
                    zone.maxZ             = std::max(z1, z2);
                    zone.missionId        = toks[8].text;
                    zone.missionCrc       = zone.missionId.empty() ? 0u : DpcNameId(zone.missionId.c_str());
                    zone.missionUnlockRef = zone.missionId;
                    outTrafficZones->push_back(static_cast<HubTrafficZoneDef&&>(zone));
                }
                ++parsedCount;
            }
        }
    }

    return parsedCount;
}

bool ParseHubAiAndTrafficFromVfs(platform::Vfs* vfs,
                                 std::vector<MissionIaSpeedEntry>* outSpeeds,
                                 std::vector<HubTrafficZoneDef>* outTrafficZones,
                                 const char* virtualPath)
{
    if (!vfs || (!outSpeeds && !outTrafficZones) || !virtualPath || !virtualPath[0])
        return false;
    std::string text;
    if (!vfs->ReadFileText(virtualPath, &text))
        return false;
    ParseHubAiAndTrafficFromTscText(text.data(), text.size(), outSpeeds, outTrafficZones);
    return true;
}

bool ParseEmdAiConfigsFromVfs(platform::Vfs* vfs, AiTrafficCatalog* outCatalog, const char* virtualPath)
{
    if (!outCatalog)
        return false;
    return ParseEmdAiConfigsFromVfs(vfs, &outCatalog->emdConfigs, virtualPath);
}

bool ParseHubAiAndTrafficFromVfs(platform::Vfs* vfs, AiTrafficCatalog* outCatalog, const char* virtualPath)
{
    if (!outCatalog)
        return false;
    return ParseHubAiAndTrafficFromVfs(vfs, &outCatalog->missionSpeeds, &outCatalog->trafficZones, virtualPath);
}

const EmdAiMissionConfig* FindEmdAiMissionConfig(const std::vector<EmdAiMissionConfig>& configs,
                                                 uint32_t missionCrc)
{
    if (missionCrc == 0u)
        return nullptr;
    for (size_t i = 0u; i < configs.size(); ++i)
    {
        if (configs[i].missionCrc == missionCrc)
            return &configs[i];
    }
    return nullptr;
}

const EmdAiMissionConfig* FindEmdAiMissionConfigByName(const std::vector<EmdAiMissionConfig>& configs,
                                                       const char* missionName)
{
    if (!missionName || !missionName[0])
        return nullptr;
    const uint32_t crc = DpcNameId(missionName);
    return FindEmdAiMissionConfig(configs, crc);
}

// ---------------------------------------------------------------------------------------------------------
// 2. IAPathBlockManager / IAOnroadFollower_G / IAOffroadFollower_G Corridor & Multi-Car AI Racing
// ---------------------------------------------------------------------------------------------------------

namespace
{

// Vehicles of the catalog that take part in races; those of the traffic come behind them.
uint32_t RaceModelCount(const VehicleCatalog& cat)
{
    return cat.raceVehicleCount > 0u ? cat.raceVehicleCount : static_cast<uint32_t>(cat.vehicles.size());
}

void SampleCorridorAtArc(const AiCorridorPath& path, float sMeters,
                         Vec3f* outPos, Vec3f* outTangent, Vec3f* outRight, float* outHalfWidth)
{
    if (path.points.empty())
    {
        if (outPos)       *outPos       = {0.0f, 0.0f, 0.0f};
        if (outTangent)   *outTangent   = {0.0f, 0.0f, 1.0f};
        if (outRight)     *outRight     = {-1.0f, 0.0f, 0.0f};
        if (outHalfWidth) *outHalfWidth = 10.0f;
        return;
    }

    if (path.points.size() == 1u || path.totalLengthMeters <= 1.0e-4f)
    {
        if (outPos)       *outPos       = path.points[0];
        if (outTangent)   *outTangent   = path.tangents.empty()     ? Vec3f{0.0f, 0.0f, 1.0f} : path.tangents[0];
        if (outRight)     *outRight     = path.rightNormals.empty() ? Vec3f{-1.0f, 0.0f, 0.0f} : path.rightNormals[0];
        if (outHalfWidth) *outHalfWidth = path.halfWidths.empty()   ? 10.0f                   : path.halfWidths[0];
        return;
    }

    float s = sMeters;
    if (path.isClosedLoop && !path.gateArcLengths.empty())
    {
        const float loopStart = path.gateArcLengths[0];
        const float loopSpan  = path.totalLengthMeters - loopStart;
        if (loopSpan > 1.0f && s > path.totalLengthMeters)
        {
            s = loopStart + std::fmod(s - loopStart, loopSpan);
        }
    }

    if (s <= 0.0f)
    {
        // Linearly extrapolate behind startPos along initial tangent for grid rows behind start.
        const Vec3f& p0 = path.points[0];
        const Vec3f& t0 = path.tangents[0];
        if (outPos)       *outPos       = Add3(p0, Scale3(t0, s));
        if (outTangent)   *outTangent   = t0;
        if (outRight)     *outRight     = path.rightNormals[0];
        if (outHalfWidth) *outHalfWidth = path.halfWidths[0];
        return;
    }

    if (s >= path.totalLengthMeters)
    {
        const size_t last = path.points.size() - 1u;
        const float extra = s - path.totalLengthMeters;
        if (outPos)       *outPos       = Add3(path.points[last], Scale3(path.tangents[last], extra));
        if (outTangent)   *outTangent   = path.tangents[last];
        if (outRight)     *outRight     = path.rightNormals[last];
        if (outHalfWidth) *outHalfWidth = path.halfWidths[last];
        return;
    }

    // Binary search cumulativeLengths for segment containing `s`.
    size_t lo = 0u;
    size_t hi = path.cumulativeLengths.size() - 1u;
    while (lo + 1u < hi)
    {
        const size_t mid = lo + (hi - lo) / 2u;
        if (path.cumulativeLengths[mid] <= s)
            lo = mid;
        else
            hi = mid;
    }

    const float s0 = path.cumulativeLengths[lo];
    const float s1 = path.cumulativeLengths[lo + 1u];
    const float span = s1 - s0;
    const float alpha = (span > 1.0e-6f) ? ClampF((s - s0) / span, 0.0f, 1.0f) : 0.0f;

    if (outPos)
    {
        *outPos = {
            LerpF(path.points[lo].x, path.points[lo + 1u].x, alpha),
            LerpF(path.points[lo].y, path.points[lo + 1u].y, alpha),
            LerpF(path.points[lo].z, path.points[lo + 1u].z, alpha),
        };
    }
    const Vec3f tanInterp = Normalize3Or({
        LerpF(path.tangents[lo].x, path.tangents[lo + 1u].x, alpha),
        LerpF(path.tangents[lo].y, path.tangents[lo + 1u].y, alpha),
        LerpF(path.tangents[lo].z, path.tangents[lo + 1u].z, alpha),
    }, path.tangents[lo]);

    if (outTangent)
        *outTangent = tanInterp;
    if (outRight)
    {
        const Vec3f fwdXZ = NormalizeXZOr(tanInterp, {0.0f, 0.0f, 1.0f});
        *outRight = axes::RightOfForwardXZ(fwdXZ);
    }
    if (outHalfWidth)
        *outHalfWidth = LerpF(path.halfWidths[lo], path.halfWidths[lo + 1u], alpha);
}

float ProjectVehicleOntoCorridorWindow(const AiCorridorPath& path,
                                       size_t idxStart, size_t idxEnd,
                                       const Vec3f& vehPos,
                                       float* outLateralOffset)
{
    if (path.points.size() < 2u)
    {
        if (outLateralOffset)
            *outLateralOffset = 0.0f;
        return 0.0f;
    }

    const size_t maxSeg = path.points.size() - 1u;
    size_t sIdx = std::min(idxStart, maxSeg - 1u);
    size_t eIdx = std::min(std::max(idxEnd, sIdx + 1u), maxSeg);

    float bestDistSq = 1.0e18f;
    float bestArc    = path.cumulativeLengths[sIdx];
    float bestLat    = 0.0f;

    for (size_t i = sIdx; i < eIdx; ++i)
    {
        const Vec3f& a = path.points[i];
        const Vec3f& b = path.points[i + 1u];
        const float abX = b.x - a.x;
        const float abZ = b.z - a.z;
        const float lenSq = abX * abX + abZ * abZ;

        float t = 0.0f;
        if (lenSq > 1.0e-6f)
        {
            t = ((vehPos.x - a.x) * abX + (vehPos.z - a.z) * abZ) / lenSq;
            if (i == sIdx && idxStart == 0u && t < 0.0f)
            {
                // Allow negative projection behind startPos on starting grid.
                t = std::max(t, -4.0f);
            }
            else
            {
                t = ClampF(t, 0.0f, 1.0f);
            }
        }

        const Vec3f proj = {
            a.x + abX * ClampF(t, 0.0f, 1.0f),
            LerpF(a.y, b.y, ClampF(t, 0.0f, 1.0f)),
            a.z + abZ * ClampF(t, 0.0f, 1.0f),
        };
        const float dSq = DistXZSq(vehPos, proj);
        if (dSq < bestDistSq)
        {
            bestDistSq = dSq;
            const float segArc = path.cumulativeLengths[i + 1u] - path.cumulativeLengths[i];
            bestArc = path.cumulativeLengths[i] + t * segArc;
            const Vec3f r = path.rightNormals[i];
            bestLat = (vehPos.x - a.x) * r.x + (vehPos.z - a.z) * r.z;
        }
    }

    if (outLateralOffset)
        *outLateralOffset = bestLat;
    return bestArc;
}

// Segment span for gate index `gateIdx` on lap `lap` (1-indexed), floored at kMinSegmentSpanMeters.
float GetCourseGateSegmentSpanMeters(const RaceCourse& course, uint32_t gateIdx, uint32_t lap)
{
    const uint32_t totalGates = course.GatesPerLap();
    if (totalGates == 0u)
        return 100.0f;

    const uint32_t clampedIdx = gateIdx % totalGates;
    const RaceCheckpointGate* gate = GetCourseGateByIndex(course, clampedIdx);
    if (!gate)
        return 100.0f;

    Vec3f prevAnchor = course.startPos;
    if (clampedIdx > 0u)
    {
        const RaceCheckpointGate* prevGate = GetCourseGateByIndex(course, clampedIdx - 1u);
        if (prevGate)
            prevAnchor = prevGate->center;
    }
    else if (lap > 1u && totalGates >= 2u)
    {
        const RaceCheckpointGate* lastGate = GetCourseGateByIndex(course, totalGates - 1u);
        if (lastGate)
            prevAnchor = lastGate->center;
    }

    const float chord = Dist3D(prevAnchor, gate->center);
    return (IsFiniteF(chord) && chord > kMinSegmentSpanMeters) ? chord : kMinSegmentSpanMeters;
}

// The spans of all gates, in the first lap and in the later ones, for one look at all racers
struct GateSpans
{
    std::vector<float> first, later;
    float firstLap = 0.0f, laterLap = 0.0f;

    void Measure(const RaceCourse& course, uint32_t gates)
    {
        first.resize(gates);
        later.resize(gates);
        firstLap = laterLap = 0.0f;
        for (uint32_t g = 0u; g < gates; ++g)
        {
            first[g] = GetCourseGateSegmentSpanMeters(course, g, 1u);
            later[g] = g == 0u ? GetCourseGateSegmentSpanMeters(course, g, 2u) : first[g];
            firstLap += first[g] + kGateStepMarginMeters;
            laterLap += later[g] + kGateStepMarginMeters;
        }
    }
};

// Evaluates continuous progress along the course in physical meters (without the post-finish rank bonus),
// plus optional full progressScore (including post-finish rank bonus for finished racers).
float EvaluateCourseProgressInternal(const RaceCourse& course, const RaceSession& sess,
                                     const Vec3f& pos, bool includeFinishBonus, const GateSpans& spans)
{
    const uint32_t totalGates = static_cast<uint32_t>(spans.first.size());
    const uint32_t totalLaps = (course.lapCount >= 1u)
        ? course.lapCount
        : ((sess.totalLaps >= 1u) ? sess.totalLaps : 1u);

    const float lap1Span = spans.firstLap, repeatLapSpan = spans.laterLap;
    const float fullRaceBase = lap1Span +
                               ((totalLaps > 1u) ? (static_cast<float>(totalLaps - 1u) * repeatLapSpan) : 0.0f) +
                               static_cast<float>(totalLaps) * kLapStepMarginMeters;

    if (sess.phase == RacePhase::Finished)
    {
        if (!includeFinishBonus)
            return fullRaceBase;
        const float safeFinishT = (IsFiniteF(sess.finishTimeSec) && sess.finishTimeSec > 0.0f)
            ? sess.finishTimeSec
            : 0.0f;
        return fullRaceBase + kFinishBaseBonusMeters + (kFinishRankBonusMeters / (1.0f + safeFinishT * 0.01f));
    }

    const uint32_t effLap = (sess.currentLap >= 1u) ? sess.currentLap : 1u;
    const uint32_t cpCleared = sess.checkpointsCleared;

    // Accumulate exact milestone distance for all `cpCleared` checkpoints cleared so far.
    const uint32_t fullLapsInCp = cpCleared / totalGates;
    const uint32_t remGatesInCp = cpCleared % totalGates;

    float baseMeters = 0.0f;
    if (fullLapsInCp >= 1u)
    {
        baseMeters += lap1Span;
        if (fullLapsInCp > 1u)
            baseMeters += static_cast<float>(fullLapsInCp - 1u) * repeatLapSpan;
    }
    const uint32_t activeCycleLap = fullLapsInCp + 1u;
    const std::vector<float>& passed = activeCycleLap > 1u ? spans.later : spans.first;
    for (uint32_t g = 0u; g < remGatesInCp; ++g)
        baseMeters += passed[g] + kGateStepMarginMeters;

    // Explicit monotonic lap term for `(currentLap - 1)`.
    baseMeters += static_cast<float>(effLap - 1u) * kLapStepMarginMeters;

    // Active target gate distance term (strictly decreasing with distToActiveGate across [0, +infty)).
    const uint32_t activeGateIdx = (sess.nextGateIndex < totalGates) ? sess.nextGateIndex : remGatesInCp;
    const RaceCheckpointGate* activeGate = GetCourseGateByIndex(course, activeGateIdx);
    const float segSpan = (effLap > 1u ? spans.later : spans.first)[activeGateIdx];

    float distToGate = sess.distanceToNextGateMeters;
    if (activeGate && IsFiniteVec3(pos))
        distToGate = Dist3D(pos, activeGate->center);
    if (!IsFiniteF(distToGate) || distToGate < 0.0f)
        distToGate = 0.0f;

    float segContribution = 0.0f;
    if (distToGate <= segSpan)
    {
        segContribution = segSpan - distToGate;
    }
    else
    {
        const float excess = distToGate - segSpan;
        segContribution = -kTailCompressionBudgetM * (excess / (excess + kTailCompressionBudgetM));
    }

    return baseMeters + segContribution;
}

// ---- Computer drivers on the corridor ------------------------------------------------------------------

// The course as one stretch over all laps.
struct CourseMeasure
{
    float total = 0.0f;    // Start to finish
    float loopSpan = 0.0f; // Of every lap after the first
};

CourseMeasure MeasureCourse(const RaceCourse& course, const AiCorridorPath& path)
{
    CourseMeasure m;
    m.total = path.totalLengthMeters;
    if (path.gateArcLengths.empty())
        return m;
    m.total = path.gateArcLengths.back();
    if (path.isClosedLoop && course.lapCount > 1u)
    {
        m.loopSpan = path.totalLengthMeters - path.gateArcLengths[0];
        m.total += static_cast<float>(course.lapCount - 1u) * m.loopSpan;
    }
    return m;
}

// Distance along the course, all laps, of a racer who steers freely: looked for between the last and the next gate
// so that loops and crossings are never mixed up.
float MeasureRacer(const RaceCourse& course, const AiCorridorPath& path, const CourseMeasure& measure,
                   const RaceSession& session, const Vec3f& position)
{
    if (session.phase == RacePhase::Finished)
        return measure.total;
    const size_t gates = path.gateWaypointIndices.size();
    const size_t lastPoint = path.points.empty() ? 0u : path.points.size() - 1u;
    const uint32_t lap = std::max(1u, session.currentLap);
    size_t from = 0u, to = lastPoint;
    float lapStart = static_cast<float>(lap - 1u) * measure.loopSpan;
    if (gates > 0u && course.GatesPerLap() > 0u)
    {
        const size_t next = std::min<size_t>(session.nextGateIndex, gates - 1u);
        if (next > 0u)
        {
            from = path.gateWaypointIndices[next - 1u];
            to = path.gateWaypointIndices[next];
        }
        else if (lap > 1u && path.isClosedLoop)
        {
            from = path.gateWaypointIndices[gates - 1u];
            lapStart -= measure.loopSpan;
        }
        else
        {
            to = path.gateWaypointIndices[0];
        }
        from = (from > 2u) ? from - 2u : 0u;
    }
    return ProjectVehicleOntoCorridorWindow(path, from, std::max(to, from + 1u), position, nullptr) + lapStart;
}

// Metres to the finish: along the way, but not less than straight from gate to gate and at most 20 times that
// (0x005C21A0).
float RemainingMetres(const RaceCourse& course, const RaceSession& session, const Vec3f& position, float alongWay)
{
    if (session.phase == RacePhase::Finished)
        return 0.0f;
    float straight = 0.0f;
    Vec3f from = position;
    const uint32_t gates = course.GatesPerLap();
    for (uint32_t lap = std::max(1u, session.currentLap), g = session.nextGateIndex; lap <= std::max(1u, course.lapCount);
         ++lap, g = 0u)
        for (; g < gates; ++g)
            if (const RaceCheckpointGate* gate = GetCourseGateByIndex(course, g))
            {
                straight += std::sqrt(DistXZSq(from, gate->center));
                from = gate->center;
            }
    return straight > 0.0f ? ClampF(alongWay, straight, straight * 20.0f) : std::max(0.0f, alongWay);
}

// The two ways through a race. That with the short cuts is only kept if it is another one.
void BuildRaceWays(const RaceCourse& course, const WorldTerrain* terrain, AiRacePack* pack)
{
    BuildAiCorridorPath(course, terrain, false, &pack->corridor);
    BuildAiCorridorPath(course, terrain, true, &pack->shortCuts);
    const std::vector<Vec3f>&a = pack->corridor.points, &b = pack->shortCuts.points;
    if (a.size() == b.size() &&
        std::equal(a.begin(), a.end(), b.begin(), [](const Vec3f& p, const Vec3f& q) { return p.x == q.x && p.z == q.z; }))
        pack->shortCuts = AiCorridorPath();
}

// Moves `arc` to the point of the corridor beside `position`.
void TrackCorridor(const AiCorridorPath& path, float* arc, const float position[3])
{
    for (int i = 0; i < 4; ++i)
    {
        Vec3f point, tangent;
        SampleCorridorAtArc(path, *arc, &point, &tangent, nullptr, nullptr);
        const Vec3f along = NormalizeXZOr(tangent, {0.0f, 0.0f, 1.0f});
        const float step = (position[0] - point.x) * along.x + (position[2] - point.z) * along.z;
        if (std::fabs(step) < 0.05f)
            break;
        *arc += ClampF(step, -20.0f, 20.0f);
    }
}

// The point of the corridor after `arc`, which moves into the first lap.
size_t PointAfter(const AiCorridorPath& path, const CourseMeasure& measure, float* arc)
{
    if (measure.loopSpan > 1.0f && *arc > path.totalLengthMeters)
        *arc = path.gateArcLengths[0] + std::fmod(*arc - path.gateArcLengths[0], measure.loopSpan);
    const std::vector<float>& lengths = path.cumulativeLengths;
    const size_t next = static_cast<size_t>(std::upper_bound(lengths.begin(), lengths.end(), *arc) - lengths.begin());
    return std::min(next, lengths.size() - 1u);
}

// Room to either side at `arc`: a road keeps its own up to its end.
float RoomAtArc(const AiCorridorPath& path, const CourseMeasure& measure, float arc)
{
    const size_t next = PointAfter(path, measure, &arc);
    if (arc <= 0.0f || next == 0u)
        return path.halfWidths[0];
    if (path.onRoadFlags[next] == 2u)
    {
        const float from = path.cumulativeLengths[next - 1u], to = path.cumulativeLengths[next];
        return LerpF(path.halfWidths[next - 1u], path.halfWidths[next], ClampF((arc - from) / (to - from), 0.0f, 1.0f));
    }
    const std::vector<uint32_t>& gates = path.gateWaypointIndices;
    const bool atGate = std::find(gates.begin(), gates.end(), static_cast<uint32_t>(next)) != gates.end();
    return path.halfWidths[atGate ? next - 1u : next];
}

// Where the leg `arc` is on starts.
float LegStart(const AiCorridorPath& path, const CourseMeasure& measure, float arc)
{
    float start = arc >= 0.0f ? 0.0f : -1.0e9f;
    for (float gate : path.gateArcLengths)
        if (arc >= gate)
            start = std::max(start, measure.loopSpan > 1.0f ? gate + std::floor((arc - gate) / measure.loopSpan) * measure.loopSpan : gate);
    return start;
}

// The stretch of the corridor a driver sees from `corridorArcMeters` on (0x006291F0). It narrows towards the gates,
// which have to be driven through; the room changes by no more than 0.2 m per metre in either direction.
void CollectDriverPath(const AiCorridorPath& path, const CourseMeasure& measure, AiOpponentState* ai)
{
    constexpr float kStep = kRetailAiPathSpacing * 0.5f;
    constexpr int kCount = static_cast<int>(kRetailAiPathAhead / kStep) + 1;
    Vec3f points[kCount];
    float widths[kCount], arcs[kCount];
    const size_t gates = path.gateArcLengths.size();
    for (int i = 0; i < kCount; ++i)
    {
        arcs[i] = ai->corridorArcMeters + static_cast<float>(i) * kStep;
        SampleCorridorAtArc(path, arcs[i], &points[i], nullptr, nullptr, nullptr);
        // On roads the driver's leg has the room of the road the driver is on, a further one that of its first road
        // (0x00624A20)
        float room = arcs[i], lapArc = arcs[i];
        if (path.onRoadFlags[PointAfter(path, measure, &lapArc)] != 2u)
            room = std::max(arcs[0], LegStart(path, measure, arcs[i]) + 1.5f * kGateReachMeters);
        widths[i] = RoomAtArc(path, measure, room);
        for (size_t g = 0u; g < gates; ++g)
        {
            float away = arcs[i] - path.gateArcLengths[g];
            if (measure.loopSpan > 1.0f && away > 0.0f)
                away -= std::floor(away / measure.loopSpan + 0.5f) * measure.loopSpan;
            away = std::max(0.0f, std::fabs(away) - kGateReachMeters);
            widths[i] = std::min(widths[i], path.halfWidths[path.gateWaypointIndices[g]] + 0.2f * away);
        }
    }
    for (int i = 1; i < kCount; ++i)
        widths[i] = std::min(widths[i], widths[i - 1] + 0.2f * kStep);
    for (int i = kCount - 2; i >= 0; --i)
        widths[i] = std::min(widths[i], widths[i + 1] + 0.2f * kStep);

    int count = 1;
    for (int i = 1; i < kCount && count < kRetailAiMaxPathPoints; ++i)
    {
        // The last one may be closer
        const float apart = (i + 1 < kCount) ? kRetailAiPathSpacing - 1.0f : 1.0f;
        if (DistXZSq(points[i], points[count - 1]) < apart * apart)
            continue;
        points[count] = points[i];
        widths[count] = widths[i];
        arcs[count++] = arcs[i];
    }
    // A point where the way turns back on itself gives way to the middle of its neighbours
    for (int i = 1; i + 1 < count; ++i)
    {
        const Vec3f in = Sub3(points[i], points[i - 1]), on = Sub3(points[i + 1], points[i]);
        if (in.x * on.x + in.z * on.z < 0.0f)
            points[i] = Scale3(Add3(points[i - 1], points[i + 1]), 0.5f);
    }
    ai->path = RetailAiPath();
    ai->blocksKnown = false;
    ai->driver.reached = 0.0f;
    for (int i = 0; i < count; ++i)
    {
        AppendRetailAiPath(&ai->path, points[i].x, points[i].z, widths[i]);
        ai->pathArcs[i] = arcs[i];
    }
}

// The objects on a new path (0x0061A080).
void FindBlocks(const ComputerVehicleContext* context, const WorldTerrain* terrain, float halfWidth, uint32_t* random,
                AiOpponentState* ai)
{
    ai->blocks.count = 0;
    ai->blocksKnown = true;
    const RetailAiPath& path = ai->path;
    if (!context || !context->driverBoxes || path.pieces == 0)
        return;
    float low[2] = {1.0e9f, 1.0e9f}, high[2] = {-1.0e9f, -1.0e9f};
    for (int i = 0; i < path.pieces; ++i)
    {
        const RetailAiPathPoint& p = path.points[i];
        const float room = std::max(-p.left, p.right);
        const RetailAiPathPoint& q = path.points[i + 1];
        low[0] = std::min(low[0], std::min(p.x, q.x) - room);
        low[1] = std::min(low[1], std::min(p.z, q.z) - room);
        high[0] = std::max(high[0], std::max(p.x, q.x) + room);
        high[1] = std::max(high[1], std::max(p.z, q.z) + room);
    }
    static std::vector<RetailAiBox> boxes;
    boxes.clear();
    const float dx = 0.5f * (high[0] - low[0]), dz = 0.5f * (high[1] - low[1]);
    context->driverBoxes(context->driverBoxesUser, {low[0] + dx, ai->driver.position[1], low[1] + dz},
                         std::sqrt(dx * dx + dz * dz), &boxes);
    const retail_ground::RoadNetwork* roads =
        terrain && HasRetainedRoadNetwork(*terrain) ? &terrain->ground->World()->roads : nullptr;
    for (const RetailAiBox& box : boxes)
    {
        bool passage = false;
        if ((box.flags & kRetailAiBoxPassage) != 0u && roads)
        {
            // Certain on the trails of the off-road races, otherwise one in two (0x006176F0)
            const int type = RoadTypeAt(*roads, box.x, box.z);
            *random = *random * 1103515245u + 12345u;
            passage = (type >= 0 && type <= 3) || (*random >> 16 & 1u) != 0u;
        }
        BlockRetailAiPath(path, box, RetailAiBlockKind::Object, kRetailAiObjectMargin, halfWidth, passage, &ai->blocks);
    }
}

// Follows the driver along its path, which starts anew at the piece it has got to (0x006182B0).
void FollowDriver(const AiCorridorPath& path, const CourseMeasure& measure, AiOpponentState* ai)
{
    float lateral, along;
    const RetailAiPath& seen = ai->path;
    const int piece = LocateOnRetailAiPath(seen, ai->driver.position[0], ai->driver.position[2], &ai->driver.reached,
                                           &lateral, &along);
    if (piece < 0)
    {
        TrackCorridor(path, &ai->corridorArcMeters, ai->driver.position);
        CollectDriverPath(path, measure, ai);
        return;
    }
    if (piece > 1)
    {
        ai->corridorArcMeters = ai->pathArcs[piece];
        CollectDriverPath(path, measure, ai);
    }
    const float from = ai->pathArcs[piece > 1 ? 0 : piece], to = ai->pathArcs[piece > 1 ? 1 : piece + 1];
    const RetailAiPathPoint& p = seen.points[piece > 1 ? 0 : piece];
    const float share = ((ai->driver.position[0] - p.x) * p.dirX + (ai->driver.position[2] - p.z) * p.dirZ) /
                        std::max(p.length, 1.0f);
    ai->corridorArcMeters = from + (to - from) * ClampF(share, 0.0f, 1.0f);
}

bool HasRetailData(const VehicleSpecEntry* spec)
{
    return spec && spec->retailParams.size() >= static_cast<size_t>(kRetailVehicleParamCount);
}

const VehicleSpecEntry* SpecOfModel(const ComputerVehicleContext* context, uint32_t model)
{
    if (!context || !context->specs || !context->specIndices || model >= context->specIndices->size())
        return nullptr;
    return context->specs->GetEntry((*context->specIndices)[model]);
}

RetailAiVehicleData DriverData(const VehicleModel* model, const VehicleSpecEntry* spec)
{
    RetailAiVehicleData data;
    if (HasRetailData(spec))
    {
        const std::vector<float>& p = spec->retailParams;
        data.topSpeedRoadKmh = p[619];
        data.topSpeedOffRoadKmh = p[620];
        data.timeTo100Road = p[623];
        data.timeTo100OffRoad = p[624];
        data.climbAngleDeg = p[626];
        data.drivesOnWater = p[631] > 0.5f;
        const RetailVehicleGeometry& shape = spec->retailShape;
        if (shape.width > 0.0f)
        {
            data.radius = 0.5f * std::sqrt(shape.width * shape.width + shape.length * shape.length);
            data.halfWidth = 0.5f * shape.width;
        }
    }
    if (model)
        data.bike = model->isTwoWheeler;
    return data;
}

bool InView(const ComputerVehicleContext& context, const Vec3f& position)
{
    if (!context.hasView)
        return true;
    const Vec3f to = Sub3(position, context.eye);
    const float distance = std::sqrt(LengthSq3(to));
    return distance < 10.0f ||
           to.x * context.view.x + to.y * context.view.y + to.z * context.view.z > 0.7f * distance;
}

// Lets the few vehicles nearest to the camera run the full simulation (0x005D3300, 0x005CB6F0).
struct ComputerVehicleRef
{
    const VehicleState* state;
    const VehicleSpecEntry* spec;
    bool* simulated;
};

void ChooseSimulated(const ComputerVehicleContext* context, const Vec3f& player, const ComputerVehicleRef* vehicles,
                     uint32_t count)
{
    float distance[std::max(kMaxAiOpponents, kMaxHubTrafficVehicles)];
    const Vec3f eye = (context && context->hasView) ? context->eye : player;
    for (uint32_t i = 0u; i < count; ++i)
    {
        distance[i] = Dist3D(vehicles[i].state->position, eye);
        if (context && !InView(*context, vehicles[i].state->position))
            distance[i] *= 5.0f;
    }
    for (uint32_t i = 0u; i < count; ++i)
    {
        int rank = 0;
        for (uint32_t j = 0u; j < count; ++j)
            rank += (distance[j] < distance[i] || (distance[j] == distance[i] && j < i)) ? 1 : 0;
        *vehicles[i].simulated =
            context && HasRetailData(vehicles[i].spec) && RetailVehicleSimulated(*vehicles[i].simulated, rank, distance[i]);
    }
}

struct DriverGround
{
    TerrainSampleFn sample;
    void* user;
    float level; // Without terrain
    const ComputerVehicleContext* objects = nullptr; // Whose solidBelow counts as ground too
    const RetailSurfaceSource* water = nullptr;      // Whose water carries the vehicle, the hovercraft only
};

void SampleDriverGround(void* user, float x, float at, float z, float* height, float normal[3]) // 0x0061B810
{
    const DriverGround& ground = *static_cast<const DriverGround*>(user);
    float y = ground.level;
    Vec3f n = {0.0f, 1.0f, 0.0f};
    bool road = false;
    if (ground.sample)
        ground.sample(x, z, &y, &n, &road, ground.user);
    *height = IsFiniteF(y) ? y : ground.level;
    if (ground.water && ground.water->sample)
    {
        RetailSurfaceBlend blend;
        ground.water->sample(ground.water->user, {x, *height, z}, &blend);
        *height += IsFiniteF(blend.waterDepthMeters) ? std::max(0.0f, blend.waterDepthMeters) : 0.0f;
    }
    // Or what stands on it, a bridge for example
    float top = 0.0f;
    Vec3f facing;
    if (ground.objects && ground.objects->solidBelow &&
        ground.objects->solidBelow(ground.objects->solidBelowUser, {x, at + 2.0f, z}, 100.0f, &top, &facing) && top >= *height)
    {
        *height = top;
        n = facing;
    }
    normal[0] = n.x;
    normal[1] = n.y;
    normal[2] = n.z;
}

// 0 on tarmac .. 1 beside it
void StepOrAdd(const ComputerVehicleContext* context, int id, VehicleState* state, const VehicleModel* model,
               const VehicleSpecEntry* spec, const VehicleTarget& target, bool simulated, float dt, const DriverGround& ground)
{
    const RetailSurfaceSource* surfaces = context ? context->surfaces : nullptr;
    if (context && context->batch)
        context->batch->AddComputer(id, state, model, spec, target, simulated, dt, ground.sample, ground.user, surfaces);
    else
        StepComputerVehicle(state, model, spec, target, simulated, dt, ground.sample, ground.user, surfaces);
}

float SampleUnpaved(const ComputerVehicleContext* context, const DriverGround& ground, const Vec3f& position)
{
    if (context && context->surfaces && context->surfaces->sample)
    {
        RetailSurfaceBlend blend;
        context->surfaces->sample(context->surfaces->user, position, &blend);
        return ClampF(1.0f - blend.weights[SP_TARMAC], 0.0f, 1.0f);
    }
    float y = 0.0f;
    Vec3f n = {0.0f, 1.0f, 0.0f};
    bool road = true;
    if (ground.sample)
        ground.sample(position.x, position.z, &y, &n, &road, ground.user);
    return road ? 0.0f : 1.0f;
}

// Where a driver that is stuck may start again, the best place first: the last trail point of its vehicle if that lies
// on the path, then the points of the path (0x0061C970). False: not this one.
int PutBackPlaces(const AiOpponentState& ai)
{
    return ai.path.pieces + 2;
}

bool PutBackPlaceAt(const AiOpponentState& ai, const VehicleState& vehicle, int index, Vec3f* place, float* yaw)
{
    const VehicleTrail::Point* last = vehicle.trail.count > 0u ? &vehicle.trail.points[vehicle.trail.count - 1u] : nullptr;
    if (index == 0)
    {
        float reached = 0.0f, lateral = 0.0f, along = 0.0f;
        if (!last || LocateOnRetailAiPath(ai.path, last->position.x, last->position.z, &reached, &lateral, &along) < 0)
            return false;
        *place = last->position;
        *yaw = last->headingRad;
        return true;
    }
    const RetailAiPathPoint& point = ai.path.points[index - 1];
    // The next move of the driver lifts it onto the ground or lets it fall there
    *place = {point.x, last ? std::max(vehicle.position.y, last->position.y) : vehicle.position.y, point.z};
    *yaw = std::atan2(point.dirX, point.dirZ);
    return true;
}

// Sets a driver that is stuck back on the course: on the first free place, once nobody sees it vanish or after 15 s
// (0x00619650).
bool PutBackOnCourse(AiOpponentState* ai, const ComputerVehicleContext* context, const Vec3f& player,
                     const RetailAiObstacle* others, int otherCount, float dt)
{
    if (!ai->driver.resetWanted)
    {
        ai->resetTime = 0.0f;
        return false;
    }
    ai->resetTime += dt;
    const Vec3f& at = ai->vehState.position;
    const bool seen = !context || InView(*context, at);
    const Vec3f eye = (context && context->hasView) ? context->eye : player;
    if (ai->resetTime <= 15.0f && Dist3D(at, eye) < (seen ? 500.0f : 250.0f))
        return false;
    for (int i = 0; i < PutBackPlaces(*ai); ++i)
    {
        Vec3f place;
        float yaw = 0.0f;
        bool isFree = PutBackPlaceAt(*ai, ai->vehState, i, &place, &yaw);
        for (int o = 0; o < otherCount && isFree; ++o)
        {
            const float dx = others[o].position[0] - place.x, dz = others[o].position[2] - place.z;
            isFree = dx * dx + dz * dz >= 100.0f;
        }
        if (!isFree)
            continue;
        const float position[3] = {place.x, place.y, place.z};
        PlaceRetailAiDriver(&ai->driver, position, yaw);
        ai->resetTime = 0.0f;
        return true;
    }
    return false;
}

} // namespace

void MeasureRaceDistances(const AiRacePack& pack, const RaceCourse& course, const Vec3f& playerPosition,
                          const RaceSession& playerSession, float* playerMetres, float aiMetres[kMaxAiOpponents])
{
    const bool along = pack.corridor.valid && !pack.corridor.points.empty();
    const CourseMeasure measure = along ? MeasureCourse(course, pack.corridor) : CourseMeasure();
    if (playerMetres)
    {
        const float driven = along ? MeasureRacer(course, pack.corridor, measure, playerSession, playerPosition) : 0.0f;
        *playerMetres = RemainingMetres(course, playerSession, playerPosition, measure.total - driven);
    }
    for (uint32_t i = 0u; aiMetres && i < std::min(pack.activeCount, kMaxAiOpponents); ++i)
    {
        const AiOpponentState& ai = pack.opponents[i];
        const float driven = along && ai.onShortCuts
            ? MeasureRacer(course, pack.corridor, measure, ai.raceSession, ai.vehState.position) : ai.corridorArcMeters;
        aiMetres[i] = RemainingMetres(course, ai.raceSession, ai.vehState.position, measure.total - driven);
    }
}

bool BuildAiCorridorPath(const RaceCourse& course, const WorldTerrain* terrain, bool shortCuts, AiCorridorPath* out)
{
    if (!out)
        return false;
    *out = AiCorridorPath();

    const uint32_t totalGates = course.GatesPerLap();
    const bool closedLoop = (course.isCircuit || course.lapCount > 1u) && (totalGates >= 2u);
    out->isClosedLoop = closedLoop;

    // Without the road network every leg is a straight line
    const retail_ground::RoadNetwork noRoads;
    std::shared_ptr<const retail_ground::GroundWorld> world;
    std::unique_ptr<retail_ground::GroundField> field;
    if (terrain && terrain->ground)
    {
        world = terrain->ground->World();
        field = std::make_unique<retail_ground::GroundField>(world.get());
    }
    const retail_ground::RoadNetwork& roads = world ? world->roads : noRoads;

    std::vector<Vec3f> rawPoints;
    std::vector<float> rawHalfWidths;
    std::vector<uint8_t> rawOnRoad;
    std::vector<uint32_t> rawGateIndices;
    const auto add = [&](float x, float z, float halfWidth, bool onRoad, bool onTrack = false)
    {
        Vec3f p = {x, rawPoints.empty() ? course.startPos.y : rawPoints.back().y, z};
        float y = p.y;
        if (terrain && terrain->hasTerrain && SampleMarkerHeight(*terrain, x, z, &y) && IsFiniteF(y))
            p.y = y;
        rawPoints.push_back(p);
        rawHalfWidths.push_back(halfWidth);
        rawOnRoad.push_back(onTrack ? 2u : onRoad ? 1u : 0u);
    };
    const std::vector<uint32_t> blocked = BlockedRoadLines(roads, course.roadBlocksXZ);
    std::vector<RaceRoutePoint> leg;
    const auto findLeg = [&](const Vec2f& from, const Vec2f& to, Vec2f* arrival)
    {
        leg.clear();
        return AppendRaceRouteLeg(roads, field.get(), from, to, &leg, nullptr, blocked, shortCuts, arrival);
    };
    const auto addLeg = [&](bool onRoads)
    {
        if (onRoads)
            ++out->onroadSegmentCount;
        else
            ++out->offroadSegmentCount;
        for (size_t i = 0u; i < leg.size(); ++i)
        {
            const RaceRoutePoint& p = leg[i];
            if (i > 0u)
            {
                // Pieces of at most 10 m keep the height on the ground
                const RaceRoutePoint& q = leg[i - 1u];
                const float length = std::hypot(p.x - q.x, p.z - q.z);
                const uint32_t pieces = static_cast<uint32_t>(std::ceil(length / kRetailAiPathSpacing));
                for (uint32_t k = 1u; k < pieces; ++k)
                {
                    const float t = static_cast<float>(k) / static_cast<float>(pieces);
                    add(LerpF(q.x, p.x, t), LerpF(q.z, p.z, t), p.onTrack ? LerpF(q.halfWidth, p.halfWidth, t) : p.halfWidth, p.onRoad, p.onTrack);
                }
            }
            add(p.x, p.z, p.halfWidth, p.onRoad, p.onTrack);
        }
    };
    // Circuits have their track as curves
    RaceTrack track;
    RaceRouteGate lastGate = {course.startPos.x, course.startPos.z, std::sin(course.startYawRad), std::cos(course.startYawRad)};
    const float startHalfW = (course.startHalfWidth > 0.0f) ? course.startHalfWidth
                                                                   : RaceGateHalfWidth(roads, course.startPos.x, course.startPos.z);
    float lastHalfW = startHalfW;
    if (!course.trackCurves.empty())
    {
        std::vector<RaceTrackPiece> pieces(course.trackCurves.size());
        for (size_t i = 0u; i < pieces.size(); ++i)
            std::copy(std::begin(course.trackCurves[i].samples), std::end(course.trackCurves[i].samples), pieces[i].samples);
        RaceRouteGate before = lastGate;
        before.x -= before.dirX * kGateReachMeters;
        before.z -= before.dirZ * kGateReachMeters;
        track.Build(pieces, before, lastHalfW);
    }
    // Adds the leg to a gate and returns the point beyond the gate. A gate the road leads through the other way is
    // driven through the other way
    const auto toGate = [&](const Vec2f& from, const Vec3f& at, const Vec3f& dir, float halfW)
    {
        Vec2f before = {at.x - dir.x, at.z - dir.z}, beyond = {at.x + dir.x, at.z + dir.z}, arrival;
        const Vec3f unit = NormalizeXZOr(dir, {lastGate.dirX, 0.0f, lastGate.dirZ});
        RaceRouteGate start = lastGate;
        start.x = from.x;
        start.z = from.y;
        leg.clear();
        const bool onTrack = track.AppendLeg(start, {before.x, before.y, unit.x, unit.z}, std::max(lastHalfW, halfW),
                                             kRetailAiPathSpacing, &leg);
        lastGate = {at.x, at.z, unit.x, unit.z};
        lastHalfW = halfW;
        if (onTrack)
        {
            addLeg(true);
            return beyond;
        }
        bool onRoads = findLeg(from, before, &arrival);
        if (arrival.x * dir.x + arrival.y * dir.z < 0.0f)
        {
            std::swap(before, beyond);
            onRoads = findLeg(from, before, nullptr);
        }
        addLeg(onRoads);
        return beyond;
    };

    const Vec3f startDir = {std::sin(course.startYawRad), 0.0f, std::cos(course.startYawRad)};
    add(course.startPos.x, course.startPos.z, startHalfW, false);
    Vec2f after = {course.startPos.x + startDir.x * kGateReachMeters, course.startPos.z + startDir.z * kGateReachMeters};

    for (uint32_t g = 0u; g < totalGates; ++g)
    {
        const RaceCheckpointGate* gate = GetCourseGateByIndex(course, g);
        if (!gate)
            continue;
        const Vec3f& at = gate->center;
        const Vec3f dir = Scale3(gate->forwardNormal, kGateReachMeters);
        const float halfW = gate->hasOwnWidth ? gate->halfWidth : RaceGateHalfWidth(roads, at.x, at.z);
        after = toGate(after, at, dir, halfW);
        rawGateIndices.push_back(static_cast<uint32_t>(rawPoints.size()));
        add(at.x, at.z, halfW, rawOnRoad.back() != 0u);
    }

    // If course has zero gates, synthesize a short straight corridor ahead of startYawRad so path stays valid.
    if (totalGates == 0u)
    {
        addLeg(findLeg(after, {course.startPos.x + startDir.x * 120.0f, course.startPos.z + startDir.z * 120.0f}, nullptr));
    }
    else if (closedLoop && !rawGateIndices.empty())
    {
        // Every further lap starts with the way from the last gate to the first
        const RaceCheckpointGate* gate = GetCourseGateByIndex(course, 0u);
        const Vec3f first = rawPoints[rawGateIndices[0]];
        const Vec3f dir = Scale3(gate->forwardNormal, kGateReachMeters);
        if (DistXZSq(rawPoints.back(), first) > 0.25f)
        {
            toGate(after, first, dir, rawHalfWidths[rawGateIndices[0]]);
            add(first.x, first.z, rawHalfWidths[rawGateIndices[0]], rawOnRoad.back() != 0u);
        }
        else
        {
            rawPoints.back() = first;
        }
    }

    // Deduplicate near-coincident consecutive points while remapping gateWaypointIndices cleanly.
    out->points.reserve(rawPoints.size());
    out->halfWidths.reserve(rawPoints.size());
    out->onRoadFlags.reserve(rawPoints.size());
    std::vector<uint32_t> rawToClean(rawPoints.size(), 0u);

    for (size_t i = 0u; i < rawPoints.size(); ++i)
    {
        if (out->points.empty() || LengthSq3(Sub3(rawPoints[i], out->points.back())) >= 0.04f)
        {
            out->points.push_back(rawPoints[i]);
            out->halfWidths.push_back(rawHalfWidths[i]);
            out->onRoadFlags.push_back(rawOnRoad[i]);
        }
        rawToClean[i] = static_cast<uint32_t>(out->points.size() - 1u);
    }

    if (out->points.size() < 2u)
    {
        const Vec3f fwd = {std::sin(course.startYawRad), 0.0f, std::cos(course.startYawRad)};
        out->points.push_back(Add3(rawPoints[0], Scale3(fwd, 25.0f)));
        out->halfWidths.push_back(startHalfW);
        out->onRoadFlags.push_back(0u);
    }

    const size_t n = out->points.size();
    out->cumulativeLengths.resize(n, 0.0f);
    out->tangents.resize(n, {0.0f, 0.0f, 1.0f});
    out->rightNormals.resize(n, {-1.0f, 0.0f, 0.0f});

    float accum = 0.0f;
    for (size_t i = 1u; i < n; ++i)
    {
        // As the original measures it, on the map
        const float segLen = std::max(1.0e-3f, std::sqrt(DistXZSq(out->points[i - 1u], out->points[i])));
        accum += segLen;
        out->cumulativeLengths[i] = accum;
    }
    out->totalLengthMeters = accum;

    const Vec3f defaultFwd = {std::sin(course.startYawRad), 0.0f, std::cos(course.startYawRad)};
    for (size_t i = 0u; i < n; ++i)
    {
        Vec3f dir = defaultFwd;
        if (i == 0u)
        {
            dir = Sub3(out->points[1u], out->points[0u]);
        }
        else if (i + 1u == n)
        {
            dir = (closedLoop && !rawGateIndices.empty() && rawToClean[rawGateIndices[0]] + 1u < n)
                ? Add3(Sub3(out->points[n - 1u], out->points[n - 2u]),
                       Sub3(out->points[rawToClean[rawGateIndices[0]] + 1u], out->points[rawToClean[rawGateIndices[0]]]))
                : Sub3(out->points[n - 1u], out->points[n - 2u]);
        }
        else
        {
            dir = Sub3(out->points[i + 1u], out->points[i - 1u]);
        }

        const Vec3f unitTan = Normalize3Or(dir, (i > 0u) ? out->tangents[i - 1u] : defaultFwd);
        const Vec3f fwdXZ   = NormalizeXZOr(unitTan, NormalizeXZOr(defaultFwd, {0.0f, 0.0f, 1.0f}));
        out->tangents[i]     = unitTan;
        out->rightNormals[i] = axes::RightOfForwardXZ(fwdXZ);
    }

    out->gateWaypointIndices.resize(rawGateIndices.size());
    out->gateArcLengths.resize(rawGateIndices.size());
    for (size_t g = 0u; g < rawGateIndices.size(); ++g)
    {
        const uint32_t cleanIdx = rawToClean[rawGateIndices[g]];
        out->gateWaypointIndices[g] = cleanIdx;
        out->gateArcLengths[g]      = out->cumulativeLengths[cleanIdx];
    }

    out->valid = (out->points.size() >= 2u && out->totalLengthMeters > 0.5f);
    return out->valid;
}

float ComputeRaceProgressMeters(const RaceCourse& course, const RaceSession& sess, const Vec3f& pos)
{
    static GateSpans spans;
    spans.Measure(course, course.GatesPerLap() > 0u ? course.GatesPerLap() : (sess.totalGates > 0u) ? sess.totalGates : 1u);
    return EvaluateCourseProgressInternal(course, sess, pos, true, spans);
}

namespace
{

// `metres` on from `at` in direction `dir`, along the road if there is one (0x006D2110). `at` starts on the road then.
void StepAlongRoad(const WorldTerrain* terrain, Vec2f* at, Vec2f* dir, float metres)
{
    constexpr float kReach = 20.0f, kStep = 2.0f, kLeast = 0.01f, kBack = -0.707f;
    const auto road = [&](const Vec2f& from, Vec2f* point)
    {
        Vec2f along;
        return terrain && NearestRoadPoint(*terrain, from.x, from.y, kReach, point, &along);
    };
    float left = metres;
    Vec2f point;
    if (road(*at, &point))
    {
        Vec2f to = {point.x - at->x, point.y - at->y};
        const float distance = std::hypot(to.x, to.y);
        if (distance > 1.0e-3f)
            to = {to.x / distance, to.y / distance};
        if (to.x * dir->x + to.y * dir->y > kBack)
        {
            *at = point;
            float step = kStep;
            while (left > 0.0f && road({at->x + dir->x * step, at->y + dir->y * step}, &point))
            {
                to = {point.x - at->x, point.y - at->y};
                const float moved = std::hypot(to.x, to.y);
                if (moved < kLeast)
                    break;
                left -= moved;
                if (left < kLeast)
                    break;
                step = std::min(step, left);
                *dir = {to.x / moved, to.y / moved};
                *at = point;
            }
        }
    }
    if (left > 0.0f)
        *at = {at->x + dir->x * left, at->y + dir->y * left};
}

} // namespace

void BuildRaceGrid(const RaceCourse& course, const WorldTerrain* terrain, const std::vector<Vec2f>& forced,
                   uint32_t count, std::vector<RaceGridPlace>* out)
{
    constexpr float kRowMetres = 10.0f, kAbreastMetres = 7.0f;
    out->clear();
    Vec2f at = {course.startPos.x, course.startPos.z};
    Vec2f back = {-std::sin(course.startYawRad), -std::cos(course.startYawRad)};
    for (int row = 0; out->size() < count; ++row)
    {
        StepAlongRoad(terrain, &at, &back, kRowMetres);
        for (int column = 0; column < 2 && out->size() < count; ++column)
        {
            const float aside = static_cast<float>(column) * kAbreastMetres - 0.5f * kAbreastMetres;
            RaceGridPlace place;
            place.row = row;
            place.position = {at.x + back.y * aside, course.startPos.y, at.y - back.x * aside};
            if (out->size() < forced.size())
            {
                place.position.x = forced[out->size()].x;
                place.position.z = forced[out->size()].y;
            }
            out->push_back(place);
        }
    }
}

namespace
{

// The number of opponents and the places of all, the player's last.
struct StartGrid
{
    uint32_t opponents = 0u;
    const std::vector<Vec2f>* forced = nullptr;
    std::vector<RaceGridPlace> places;
};

StartGrid MakeStartGrid(const RaceCourse& course, const WorldTerrain* terrain, const EmdAiMissionConfig* cfg, uint32_t defaultNbAi,
                        uint32_t listed)
{
    const ChallengeRuleMode ruleMode = ClassifyCourseRuleMode(course);
    const std::vector<Vec2f>* forcedList = nullptr;
    if (!course.forcedStartPositionsXZ.empty())
        forcedList = &course.forcedStartPositionsXZ;
    else if (cfg && !cfg->forcedStartPositionsXZ.empty())
        forcedList = &cfg->forcedStartPositionsXZ;

    uint32_t requestedAi = cfg ? cfg->nbAi : defaultNbAi;
    if (ruleMode == ChallengeRuleMode::HelicoChase)
    {
        // In retail missChallenge.tsc, EMD_SetNbIA 1 represents the single helicopter, not a ground car.
        requestedAi = 0u;
    }
    else if (ruleMode == ChallengeRuleMode::SeekAndDestroy)
    {
        if (cfg && cfg->nbAi > 0u)
            requestedAi = cfg->nbAi;
        else if (course.nbAiHint > 0)
            requestedAi = static_cast<uint32_t>(course.nbAiHint);
        else if (forcedList && !forcedList->empty())
            requestedAi = static_cast<uint32_t>(forcedList->size());
        else
            requestedAi = std::max(1u, defaultNbAi);
    }
    if (listed > 0u && ruleMode != ChallengeRuleMode::HelicoChase)
        requestedAi = listed;
    StartGrid start;
    start.forced = forcedList;
    start.opponents = std::min(requestedAi, kMaxAiOpponents);
    const uint32_t helicopters = ruleMode == ChallengeRuleMode::HelicoChase ? 1u : 0u; // has the first place (0x006211A0)
    BuildRaceGrid(course, terrain, forcedList ? *forcedList : std::vector<Vec2f>(), start.opponents + helicopters + 1u, &start.places);
    return start;
}

} // namespace

Vec3f PlayerGridPlace(const RaceCourse& course, const WorldTerrain* terrain, const EmdAiMissionConfig* cfg, uint32_t defaultNbAi,
                      uint32_t listed)
{
    const StartGrid start = MakeStartGrid(course, terrain, cfg, defaultNbAi, listed);
    return start.places.size() > 1u ? start.places.back().position : course.startPos;
}

void InitAiRacePack(AiRacePack* pack,
                    const RaceCourse& course,
                    const WorldTerrain* terrain,
                    const VehicleCatalog& cat,
                    const EmdAiMissionConfig* cfg,
                    uint32_t defaultNbAi,
                    TerrainSampleFn terrainFn,
                    void* terrainUser,
                    uint32_t listed,
                    uint32_t firstPaint)
{
    if (!pack)
        return;

    *pack = AiRacePack();
    pack->initialized = true;
    pack->missionCrc  = (cfg && cfg->missionCrc != 0u) ? cfg->missionCrc : course.nameCrc;

    const StartGrid start = MakeStartGrid(course, terrain, cfg, defaultNbAi, listed);
    const std::vector<Vec2f>* const forcedList = start.forced;
    const std::vector<RaceGridPlace>& grid = start.places;
    pack->activeCount = start.opponents;

    BuildRaceWays(course, terrain, pack);

    TerrainSampleFn effTerrainFn = nullptr;
    void* effTerrainUser = nullptr;
    ResolveEffectiveTerrainSampler(terrain, terrainFn, terrainUser, &effTerrainFn, &effTerrainUser);

    const Vec3f startFwd   = {std::sin(course.startYawRad), 0.0f, std::cos(course.startYawRad)};
    const auto grounded = [&](Vec3f at)
    {
        float y = at.y;
        Vec3f normal = {0.0f, 1.0f, 0.0f};
        bool onRoad = false;
        if (effTerrainFn)
            effTerrainFn(at.x, at.z, &y, &normal, &onRoad, effTerrainUser);
        if (IsFiniteF(y))
            at.y = y;
        return at;
    };
    pack->playerStart = grid.size() > 1u ? grounded(grid.back().position) : course.startPos;

    const uint32_t vehCount = static_cast<uint32_t>(cat.vehicles.size());

    for (uint32_t i = 0u; i < pack->activeCount; ++i)
    {
        AiOpponentState& ai = pack->opponents[i];
        ai = AiOpponentState();
        ai.active              = true;
        ai.slotIndex           = i;
        ai.vehicleModelIdx     = (vehCount > 0u) ? (i % RaceModelCount(cat)) : 0u;
        ai.liveryColorIdx      = static_cast<uint8_t>((firstPaint + i) % 10u);

        ai.gridRow = grid[pack->activeCount - 1u - i].row;
        const Vec3f spawnPos = grounded(grid[pack->activeCount - 1u - i].position);
        const float spawnYaw = course.startYawRad;

        const VehicleModel* model = (vehCount > 0u) ? &cat.vehicles[ai.vehicleModelIdx] : nullptr;
        InitVehicleState(&ai.vehState, model, spawnPos, spawnYaw, effTerrainFn, effTerrainUser);

        InitRaceSession(&ai.raceSession, course, 0.0f);
        StepRaceSession(&ai.raceSession, course,
                        ai.vehState.position, ai.vehState.position,
                        ai.vehState.headingRad, 0.0f);
        ai.corridorArcMeters = (spawnPos.x - course.startPos.x) * startFwd.x + (spawnPos.z - course.startPos.z) * startFwd.z;
        if (forcedList && pack->activeCount - 1u - i < forcedList->size())
            ai.corridorArcMeters = ProjectVehicleOntoCorridorWindow(pack->corridor, 0u, pack->corridor.points.size(),
                                                                    ai.vehState.position, nullptr);
        ai.progressScore     = ComputeRaceProgressMeters(course, ai.raceSession, ai.vehState.position);
    }

    SetAiRacePackSchedule(pack, course, 1u, 0.0f);

    // Populate initial baseline standings assuming player at course.startPos.
    VehicleState playerInit;
    InitVehicleState(&playerInit, nullptr, course.startPos, course.startYawRad, effTerrainFn, effTerrainUser);
    RaceSession playerSessInit;
    InitRaceSession(&playerSessInit, course, 0.0f);
    StepRaceSession(&playerSessInit, course, playerInit.position, playerInit.position, playerInit.headingRad, 0.0f);
    EvaluateRaceStandings(*pack, course, playerInit, playerSessInit, &pack->standings);
}

void SetAiRacePackSchedule(AiRacePack* pack, const RaceCourse& course, uint8_t careerDifficulty, float targetSeconds)
{
    if (!pack)
        return;
    const uint32_t count = std::min(pack->activeCount, kMaxAiOpponents);
    const ChallengeRuleMode ruleMode = ClassifyCourseRuleMode(course);
    if (!(targetSeconds > 1.0f) || !IsFiniteF(targetSeconds))
        targetSeconds = std::max(10.0f, MeasureCourse(course, pack->corridor).total / (100.0f / 3.6f));

    for (uint32_t i = 0u; i < count; ++i)
    {
        AiOpponentState& ai = pack->opponents[i];
        float share = 0.0f;
        RetailAiRole role = RetailAiRoleFor(static_cast<int>(i), static_cast<int>(count), &share);
        if (ruleMode == ChallengeRuleMode::KnockOut)
            role = RetailAiRole::Steady;
        else if (ruleMode == ChallengeRuleMode::SeekAndDestroy)
            role = RetailAiRole::Scripted;
        const float position[3] = {ai.vehState.position.x, ai.vehState.position.y, ai.vehState.position.z};
        InitRetailAiDriver(&ai.driver, position, ai.vehState.headingRad, role, share, ai.gridRow, targetSeconds,
                           2 - static_cast<int>(std::min<uint8_t>(careerDifficulty, 2u)));
    }
}

void StartPlayerDriver(const AiRacePack& pack, const RaceCourse& course, const VehicleState& player, float targetSeconds,
                       AiOpponentState* out)
{
    AiOpponentState& ai = *out;
    ai = AiOpponentState();
    ai.active = true;
    InitRaceSession(&ai.raceSession, course, 0.0f);
    const Vec3f at = ComputerVehiclePosition(player);
    StepRaceSession(&ai.raceSession, course, at, at, player.headingRad, 0.0f);
    ai.corridorArcMeters = (at.x - course.startPos.x) * std::sin(course.startYawRad) +
                           (at.z - course.startPos.z) * std::cos(course.startYawRad);
    if (!(targetSeconds > 1.0f) || !IsFiniteF(targetSeconds))
        targetSeconds = std::max(10.0f, MeasureCourse(course, pack.corridor).total / (100.0f / 3.6f));
    const float position[3] = {at.x, at.y, at.z};
    InitRetailAiDriver(&ai.driver, position, player.headingRad, RetailAiRole::Steady, 0.0f,
                       static_cast<int>(pack.activeCount / 2u), targetSeconds, 0);
}

VehicleInput DrivePlayer(const AiOpponentState& ai, VehicleState* player)
{
    VehicleTarget target;
    target.position = {ai.driver.position[0], ai.driver.position[1], ai.driver.position[2]};
    target.velocity = {ai.driver.velocity[0], ai.driver.velocity[1], ai.driver.velocity[2]};
    RetailAiBodyOrientation(ai.driver, target.orientation);
    return ChaseTargetInput(player, target);
}

void PlayerPutBackPlace(const AiOpponentState& ai, const VehicleState& player, Vec3f* place, float* headingRad)
{
    if (!PutBackPlaceAt(ai, player, 0, place, headingRad))
        PutBackPlaceAt(ai, player, 1, place, headingRad);
}

void ResumePlayerDriver(AiOpponentState* ai, const VehicleState& player)
{
    const Vec3f at = ComputerVehiclePosition(player);
    const float position[3] = {at.x, at.y, at.z};
    PlaceRetailAiDriver(&ai->driver, position, player.headingRad);
    ai->path = RetailAiPath();
}

uint32_t AssignRaceVehicles(AiRacePack* pack, const std::vector<uint32_t>& infoIds, const VehicleSpecDatabase& specs,
                            const std::vector<int32_t>& specIndices)
{
    uint32_t assigned = 0u;
    for (uint32_t i = 0u; pack && !infoIds.empty() && i < std::min(pack->activeCount, kMaxAiOpponents); ++i)
    {
        const int32_t spec = specs.FindEntryByInfoIndex(static_cast<int32_t>(infoIds[i % infoIds.size()]));
        const auto found = std::find(specIndices.begin(), specIndices.end(), spec);
        if (spec < 0 || found == specIndices.end())
            continue;
        pack->opponents[i].vehicleModelIdx = static_cast<uint32_t>(found - specIndices.begin());
        ++assigned;
    }
    return assigned;
}

void StepAiRacePack(AiRacePack* pack,
                    const RaceCourse& course,
                    const WorldTerrain* terrain,
                    const VehicleCatalog& cat,
                    const VehicleState& playerVeh,
                    const RaceSession& playerSession,
                    float dt,
                    TerrainSampleFn terrainFn,
                    void* terrainUser,
                    const ComputerVehicleContext* context)
{
    if (!pack)
        return;

    if (!pack->corridor.valid)
        BuildRaceWays(course, terrain, pack);

    const float safeDt = (IsFiniteF(dt) && dt > 0.0f) ? std::min(dt, 0.10f) : 0.0f;
    if (safeDt <= 0.0f || !pack->corridor.valid)
    {
        EvaluateRaceStandings(*pack, course, playerVeh, playerSession, &pack->standings);
        return;
    }

    DriverGround ground = {nullptr, nullptr, 0.0f};
    ResolveEffectiveTerrainSampler(terrain, terrainFn, terrainUser, &ground.sample, &ground.user);
    ground.objects = context;

    const uint32_t count = std::min(pack->activeCount, kMaxAiOpponents);
    const uint32_t vehCount = static_cast<uint32_t>(cat.vehicles.size());
    const VehicleModel* models[kMaxAiOpponents] = {};
    const VehicleSpecEntry* specs[kMaxAiOpponents] = {};
    RetailAiVehicleData data[kMaxAiOpponents + 1u]; // The last entry is for `playerDriver`
    int ranks[kMaxAiOpponents + 1u] = {};

    // Everybody reacts to where the others were before this step
    RetailAiObstacle racers[kMaxAiOpponents + 1u] = {};
    int racerCount = 0;
    int racerOf[kMaxAiOpponents + 1u] = {};
    ComputerVehicleRef refs[kMaxAiOpponents] = {};
    uint32_t refCount = 0u;
    const RetailAiVehicleData playerData = DriverData(nullptr, context ? context->playerSpec : nullptr);
    const auto addRacer = [&](const VehicleState& state, const VehicleModel* model, const VehicleSpecEntry* spec, float radius,
                              bool isPlayer) {
        const Vec3f at = ComputerVehiclePosition(state);
        RetailAiObstacle& racer = racers[racerCount++];
        racer = {{at.x, at.y, at.z}, {state.velocity.x, state.velocity.y, state.velocity.z}, radius, isPlayer, 0, {}};
        for (const bool outer : {false, true})
        {
            RetailObstacle box;
            if (!VehicleObstacle(state, spec, model, &box, outer))
                return;
            RetailAiBox& to = racer.boxes[racer.boxCount++];
            to.x = box.centre[0];
            to.z = box.centre[2];
            for (int k = 0; k < 3; ++k)
            {
                to.axis[k][0] = box.axis[k][0];
                to.axis[k][1] = box.axis[k][2];
                to.half[k] = box.half[k];
            }
            to.radius = std::sqrt(to.half[0] * to.half[0] + to.half[1] * to.half[1] + to.half[2] * to.half[2]);
            to.flags = 7u;
        }
    };
    addRacer(playerVeh, nullptr, context ? context->playerSpec : nullptr, playerData.radius, true);
    for (uint32_t i = 0u; i < count; ++i)
    {
        AiOpponentState& ai = pack->opponents[i];
        if (!ai.active)
            continue;
        const uint32_t model = (vehCount > 0u) ? ai.vehicleModelIdx % vehCount : 0u;
        models[i] = (vehCount > 0u) ? &cat.vehicles[model] : nullptr;
        specs[i] = SpecOfModel(context, model);
        data[i] = DriverData(models[i], specs[i]);
        racerOf[i] = racerCount;
        addRacer(ai.vehState, models[i], specs[i], data[i].radius, false);
        refs[refCount++] = {&ai.vehState, specs[i], &ai.simulated};
    }
    for (uint32_t e = 0u; e < pack->standings.totalRacers; ++e)
        if (pack->standings.entries[e].aiIndex >= 0)
            ranks[pack->standings.entries[e].aiIndex] = static_cast<int>(e);
        else if (pack->standings.entries[e].isPlayer)
            ranks[kMaxAiOpponents] = static_cast<int>(e);
    data[kMaxAiOpponents] = playerData;
    ChooseSimulated(context, playerVeh.position, refs, refCount);

    ++pack->stepCount;
    const CourseMeasure mainMeasure = MeasureCourse(course, pack->corridor);
    const CourseMeasure cutMeasure = MeasureCourse(course, pack->shortCuts);
    const bool waiting = playerSession.phase == RacePhase::Countdown && playerSession.countdownRemainingSec > safeDt;
    RetailAiRace race;
    memcpy(race.playerPosition, racers[0].position, sizeof(race.playerPosition));
    race.playerSpeed = std::sqrt(LengthSq3(playerVeh.velocity));
    race.playerRemaining = RemainingMetres(course, playerSession, playerVeh.position,
                                           mainMeasure.total - MeasureRacer(course, pack->corridor, mainMeasure,
                                                                            playerSession, playerVeh.position));
    race.player = &playerData;

    for (uint32_t n = 0u; n <= count; ++n)
    {
        const bool isPlayer = n == count;
        if (isPlayer && !(context && context->playerDriver))
            break;
        const uint32_t i = isPlayer ? kMaxAiOpponents : n;
        AiOpponentState& ai = isPlayer ? *context->playerDriver : pack->opponents[i];
        const VehicleState& vehicle = isPlayer ? playerVeh : ai.vehState;
        if (!ai.active)
            continue;
        RetailAiDriver& driver = ai.driver;
        const Vec3f driverAt = {driver.position[0], driver.position[1], driver.position[2]};
        if (!waiting && pack->shortCuts.valid && driver.wantsShortCuts != ai.onShortCuts)
        {
            // Changes over where the two ways are close (0x0061DAE0)
            const AiCorridorPath& other = ai.onShortCuts ? pack->corridor : pack->shortCuts;
            const float arc = MeasureRacer(course, other, ai.onShortCuts ? mainMeasure : cutMeasure, ai.raceSession, driverAt);
            Vec3f here, there;
            SampleCorridorAtArc(ai.onShortCuts ? pack->shortCuts : pack->corridor, ai.corridorArcMeters, &here, nullptr, nullptr, nullptr);
            SampleCorridorAtArc(other, arc, &there, nullptr, nullptr, nullptr);
            if (DistXZSq(here, there) < 100.0f)
            {
                ai.onShortCuts = !ai.onShortCuts;
                ai.corridorArcMeters = arc;
                ai.path = RetailAiPath();
            }
        }
        const AiCorridorPath& way = ai.onShortCuts ? pack->shortCuts : pack->corridor;
        const CourseMeasure& measure = ai.onShortCuts ? cutMeasure : mainMeasure;
        if (ai.path.pieces == 0)
            SampleCorridorAtArc(way, ai.corridorArcMeters, &ai.corridorPoint, nullptr, nullptr, nullptr);
        ground.level = ai.corridorPoint.y;
        ground.water = data[i].drivesOnWater && context ? context->surfaces : nullptr;

        VehicleTarget target;
        bool simulated = ai.simulated || isPlayer;
        if (waiting)
        {
            float normal[3];
            SampleDriverGround(&ground, driver.position[0], driver.position[1], driver.position[2], &driver.position[1], normal);
            RetailPoseOnGround(normal, driver.direction, target.orientation);
        }
        else
        {
            if (DistXZSq(driverAt, ai.unpavedAt) > 25.0f)
            {
                ai.unpaved = SampleUnpaved(context, ground, driverAt);
                ai.unpavedAt = driverAt;
            }
            if (ai.path.pieces == 0)
                CollectDriverPath(way, measure, &ai);

            if (!ai.blocksKnown)
                FindBlocks(context, terrain, data[i].halfWidth, &pack->randomState, &ai);

            RetailAiObstacle others[kMaxAiOpponents + 1u];
            int otherCount = 0;
            for (int r = 0; r < racerCount; ++r)
                if (r != racerOf[i])
                    others[otherCount++] = racers[r];

            RetailAiStep step;
            step.vehicle = &data[i];
            step.path = &ai.path;
            step.blocks = &ai.blocks;
            step.obstacles = others;
            step.obstacleCount = otherCount;
            const float driven = ai.onShortCuts
                ? MeasureRacer(course, pack->corridor, mainMeasure, ai.raceSession, driverAt) : ai.corridorArcMeters;
            step.remaining = RemainingMetres(course, ai.raceSession, driverAt, mainMeasure.total - driven);
            step.rank = ranks[i];
            step.unpaved = ai.unpaved;
            step.simulated = simulated && vehicle.retail.ready;
            memcpy(step.vehiclePosition, racers[racerOf[i]].position, sizeof(step.vehiclePosition));
            memcpy(step.vehicleVelocity, racers[racerOf[i]].velocity, sizeof(step.vehicleVelocity));
            step.finished = ai.raceSession.phase == RacePhase::Finished || step.remaining <= 0.0f;
            if (const RetailStorm* storm = !isPlayer && context && context->surfaces ? context->surfaces->storm : nullptr)
            {
                memcpy(step.storm, storm->at, sizeof(step.storm));
                step.stormRadius = storm->radius;
            }
            step.planLine = (pack->stepCount + i) % (simulated ? 2u : 4u) == 0u;
            race.clock = ai.raceSession.elapsedRaceSec;
            const RetailAiGround driverGround = {&ground, &SampleDriverGround};
            driver.resetWanted |= simulated && (vehicle.retail.resetWanted || vehicle.damageNormalized >= 1.0f);
            if (isPlayer)
                driver.resetWanted |= DistXZSq(driverAt, vehicle.position) > 50.0f * 50.0f; // Lost it, as in AddComputer
            if (!isPlayer && PutBackOnCourse(&ai, context, playerVeh.position, others, otherCount, safeDt))
                simulated = false; // Moves the vehicle there
            else
                StepRetailAiDriver(&driver, race, step, driverGround, safeDt);
            if (driver.inStorm && simulated) // 0x0061E080
            {
                for (float& part : ai.vehState.retail.damage)
                    part = std::min(part + safeDt, 1.0f);
                for (float& part : ai.vehState.retail.dirt)
                    part = std::min(part + 0.5f * safeDt, 1.0f);
            }
            RetailAiBodyOrientation(driver, target.orientation);
            target.velocity = {driver.velocity[0], driver.velocity[1], driver.velocity[2]};
        }
        target.position = {driver.position[0], driver.position[1], driver.position[2]};
        if (!isPlayer)
            StepOrAdd(context, kObstacleRacer + static_cast<int>(i), &ai.vehState, models[i], specs[i], target, simulated, safeDt,
                      ground);
        if (!waiting)
        {
            // Along the middle of the course, so a driver that avoids somebody at a gate has still passed it
            FollowDriver(way, measure, &ai);
            SampleCorridorAtArc(way, ai.corridorArcMeters, &ai.corridorPoint, nullptr, nullptr, nullptr);
            const uint32_t next = ai.raceSession.nextGateIndex;
            Vec3f from = ai.corridorPoint, to = ai.corridorPoint;
            if (next < way.gateArcLengths.size() && ai.raceSession.phase == RacePhase::Racing)
            {
                const uint32_t laps = std::max(1u, ai.raceSession.currentLap) - 1u;
                if (ai.corridorArcMeters >= way.gateArcLengths[next] + static_cast<float>(laps) * measure.loopSpan)
                {
                    const RaceCheckpointGate& gate = *GetCourseGateByIndex(course, next);
                    from = Sub3(gate.center, gate.forwardNormal);
                    to = Add3(gate.center, gate.forwardNormal);
                }
            }
            StepRaceSession(&ai.raceSession, course, from, to, vehicle.headingRad, safeDt);
        }
    }

    EvaluateRaceStandings(*pack, course, playerVeh, playerSession, &pack->standings);
    for (uint32_t e = 0u; e < pack->standings.totalRacers; ++e)
        if (pack->standings.entries[e].aiIndex >= 0)
            pack->opponents[pack->standings.entries[e].aiIndex].progressScore = pack->standings.entries[e].progressScore;
}

void StepChallengeAiRules(RaceSession* playerSession,
                          const RaceCourse& course,
                          AiRacePack* pack,
                          const VehicleState& playerVeh,
                          const WorldTerrain* terrain,
                          float dt)
{
    if (!playerSession || !pack)
        return;
    if (terrain)
        StepHelicopterHeight(playerSession, course, *terrain, dt);
    if (playerSession->phase == RacePhase::Finished || playerSession->phase == RacePhase::Failed)
        return;

    const uint32_t aiCount = std::min(pack->activeCount, kMaxAiOpponents);

    if (playerSession->ruleMode == ChallengeRuleMode::SeekAndDestroy)
    {
        if (playerSession->dopplerTargetTotal == 0u)
        {
            uint32_t total = 0u;
            for (uint32_t i = 0u; i < aiCount; ++i)
            {
                if (pack->opponents[i].active || (playerSession->dopplerCaughtMask & (1u << i)) != 0u)
                    ++total;
            }
            playerSession->dopplerTargetTotal = total;
        }

        bool foundNearest = false;
        float bestDistSq  = 1.0e30f;
        Vec3f bestPos     = {0.0f, 0.0f, 0.0f};
        float bestDx      = 0.0f;
        float bestDz      = 0.0f;

        for (uint32_t i = 0u; i < aiCount; ++i)
        {
            AiOpponentState& ai = pack->opponents[i];
            const bool touched = ai.touched && playerSession->phase == RacePhase::Racing;
            ai.touched = false;
            if ((playerSession->dopplerCaughtMask & (1u << i)) != 0u || !ai.active)
                continue;

            const float dx = ai.vehState.position.x - playerVeh.position.x;
            const float dz = ai.vehState.position.z - playerVeh.position.z;
            const float dSq = dx * dx + dz * dz;

            if (touched)
            {
                playerSession->dopplerCaughtMask |= static_cast<uint8_t>(1u << i);
                ai.active = false;
                ++playerSession->dopplerTargetsCaught;
                playerSession->dopplerCaptureFlashSec = 1.6f;
                continue;
            }

            if (dSq < bestDistSq)
            {
                foundNearest = true;
                bestDistSq   = dSq;
                bestPos      = ai.vehState.position;
                bestDx       = dx;
                bestDz       = dz;
            }
        }

        playerSession->hasActiveDopplerTarget = foundNearest;
        if (foundNearest)
        {
            playerSession->nearestDopplerPos = bestPos;
            playerSession->nearestDopplerDistMeters = std::sqrt(bestDistSq);
            const float worldYaw = std::atan2(bestDx, bestDz);
            float rel = worldYaw - playerVeh.headingRad;
            while (rel > 3.14159265358979323846f)  rel -= 6.28318530717958647692f;
            while (rel < -3.14159265358979323846f) rel += 6.28318530717958647692f;
            playerSession->nearestDopplerBearingRad = rel;
        }
        else
        {
            playerSession->nearestDopplerDistMeters = 0.0f;
            playerSession->nearestDopplerBearingRad = 0.0f;
        }

        if (playerSession->dopplerTargetTotal > 0u &&
            playerSession->dopplerTargetsCaught >= playerSession->dopplerTargetTotal)
        {
            playerSession->phase = RacePhase::Finished;
            playerSession->finishTimeSec = playerSession->elapsedRaceSec;
            playerSession->hasActiveDopplerTarget = false;
            playerSession->distanceToNextGateMeters = 0.0f;
            playerSession->bearingToNextGateRad = 0.0f;
        }

        EvaluateRaceStandings(*pack, course, playerVeh, *playerSession, &pack->standings);
        return;
    }

    if (playerSession->ruleMode == ChallengeRuleMode::KnockOut)
    {
        auto countAlive = [&]() -> uint32_t {
            uint32_t alive = 1u;
            for (uint32_t i = 0u; i < aiCount; ++i)
            {
                if (pack->opponents[i].active && (playerSession->aiEliminatedMask & (1u << i)) == 0u)
                    ++alive;
            }
            return alive;
        };

        uint32_t alive = countAlive();
        playerSession->knockOutAliveCount = alive;

        const uint32_t gatesPerLap = course.GatesPerLap();
        const uint32_t maxMilestones = (gatesPerLap > 1u) ? (gatesPerLap - 1u) : 0u;

        while (alive > 1u && playerSession->knockOutMilestonesProcessed < maxMilestones)
        {
            const uint32_t nextM = playerSession->knockOutMilestonesProcessed + 1u;
            uint32_t clearedCount  = 0u;
            uint32_t trailingCount = 0u;
            int32_t trailingAiIdx  = -1;
            bool trailingIsPlayer  = false;

            if (playerSession->checkpointsCleared >= nextM)
            {
                ++clearedCount;
            }
            else
            {
                ++trailingCount;
                trailingIsPlayer = true;
            }

            for (uint32_t i = 0u; i < aiCount; ++i)
            {
                if (!pack->opponents[i].active || (playerSession->aiEliminatedMask & (1u << i)) != 0u)
                    continue;
                if (pack->opponents[i].raceSession.checkpointsCleared >= nextM)
                {
                    ++clearedCount;
                }
                else
                {
                    ++trailingCount;
                    trailingAiIdx    = static_cast<int32_t>(i);
                    trailingIsPlayer = false;
                }
            }

            // Wait until at least (alive - 1) racers have cleared milestone nextM.
            if (clearedCount < (alive - 1u))
                break;

            int32_t elimAiIdx = -1;
            bool elimPlayer   = false;
            if (trailingCount == 1u)
            {
                elimAiIdx  = trailingAiIdx;
                elimPlayer = trailingIsPlayer;
            }
            else
            {
                EvaluateRaceStandings(*pack, course, playerVeh, *playerSession, &pack->standings);
                if (pack->standings.totalRacers > 0u)
                {
                    const RacerStandingEntry& last =
                        pack->standings.entries[pack->standings.totalRacers - 1u];
                    elimPlayer = last.isPlayer;
                    elimAiIdx  = last.aiIndex;
                }
            }

            playerSession->knockOutMilestonesProcessed = nextM;
            if (elimPlayer)
            {
                playerSession->phase = RacePhase::Failed;
                playerSession->failReason = RaceFailReason::KnockedOut;
                ++playerSession->knockOutEliminatedCount;
                playerSession->knockOutFlashSec = 1.6f;
                break;
            }
            else if (elimAiIdx >= 0 && static_cast<uint32_t>(elimAiIdx) < aiCount)
            {
                pack->opponents[elimAiIdx].active = false;
                playerSession->aiEliminatedMask |= static_cast<uint8_t>(1u << static_cast<uint32_t>(elimAiIdx));
                ++playerSession->knockOutEliminatedCount;
                playerSession->knockOutFlashSec = 1.6f;
                --alive;
                playerSession->knockOutAliveCount = alive;
            }
            else
            {
                break;
            }
        }

        EvaluateRaceStandings(*pack, course, playerVeh, *playerSession, &pack->standings);
    }
}

void EvaluateRaceStandings(const AiRacePack& pack,
                           const RaceCourse& course,
                           const VehicleState& playerVeh,
                           const RaceSession& playerSession,
                           RaceStandings* outStandings)
{
    if (!outStandings)
        return;

    *outStandings = RaceStandings();
    const uint32_t aiCount = std::min(pack.activeCount, kMaxAiOpponents);

    static GateSpans spans; // Kept for its memory
    const auto metres = [&](const RaceSession& session, const Vec3f& at) {
        if (course.GatesPerLap() == 0u) // Then every session has a number of its own
            spans.Measure(course, session.totalGates > 0u ? session.totalGates : 1u);
        return EvaluateCourseProgressInternal(course, session, at, false, spans);
    };
    spans.Measure(course, course.GatesPerLap());
    float physMetersByEntry[kMaxAiOpponents + 1u] = {};
    uint32_t count = 0u;

    // Entry 0: Player
    {
        RacerStandingEntry& e = outStandings->entries[count];
        e.isPlayer           = true;
        e.aiIndex            = -1;
        e.rank               = 1u;
        e.checkpointsCleared = playerSession.checkpointsCleared;
        e.currentLap         = (playerSession.currentLap >= 1u) ? playerSession.currentLap : 1u;
        e.finished           = (playerSession.phase == RacePhase::Finished);
        e.finishTimeSec      = e.finished ? playerSession.finishTimeSec : 0.0f;
        physMetersByEntry[count] = metres(playerSession, playerVeh.position);
        e.progressScore      = e.finished ? ComputeRaceProgressMeters(course, playerSession, playerVeh.position)
                                          : physMetersByEntry[count];
        ++count;
    }

    // Entries 1..N: Active AI opponents
    for (uint32_t i = 0u; i < aiCount; ++i)
    {
        const AiOpponentState& ai = pack.opponents[i];
        if (!ai.active)
            continue;
        RacerStandingEntry& e = outStandings->entries[count];
        e.isPlayer           = false;
        e.aiIndex            = static_cast<int32_t>(i);
        e.rank               = 1u;
        e.checkpointsCleared = ai.raceSession.checkpointsCleared;
        e.currentLap         = (ai.raceSession.currentLap >= 1u) ? ai.raceSession.currentLap : 1u;
        e.finished           = (ai.raceSession.phase == RacePhase::Finished);
        e.finishTimeSec      = e.finished ? ai.raceSession.finishTimeSec : 0.0f;
        physMetersByEntry[count] = metres(ai.raceSession, ai.vehState.position);
        e.progressScore      = e.finished ? ComputeRaceProgressMeters(course, ai.raceSession, ai.vehState.position)
                                          : physMetersByEntry[count];
        ++count;
    }

    outStandings->totalRacers = count;

    // Insertion sort on fixed 8-entry stack array (0 heap allocations) keeping physMetersByEntry aligned.
    for (uint32_t i = 1u; i < count; ++i)
    {
        const RacerStandingEntry key = outStandings->entries[i];
        const float keyPhys          = physMetersByEntry[i];
        uint32_t j = i;
        while (j > 0u)
        {
            const RacerStandingEntry& prev = outStandings->entries[j - 1u];
            bool keyBeatsPrev = false;
            if (key.finished != prev.finished)
            {
                keyBeatsPrev = key.finished;
            }
            else if (key.finished)
            {
                if (std::fabs(key.finishTimeSec - prev.finishTimeSec) > 1.0e-5f)
                    keyBeatsPrev = (key.finishTimeSec < prev.finishTimeSec);
                else
                    keyBeatsPrev = key.isPlayer && !prev.isPlayer;
            }
            else
            {
                if (std::fabs(key.progressScore - prev.progressScore) > 1.0e-4f)
                    keyBeatsPrev = (key.progressScore > prev.progressScore);
                else
                    keyBeatsPrev = key.isPlayer && !prev.isPlayer;
            }

            if (!keyBeatsPrev)
                break;
            outStandings->entries[j] = prev;
            physMetersByEntry[j]     = physMetersByEntry[j - 1u];
            --j;
        }
        outStandings->entries[j] = key;
        physMetersByEntry[j]     = keyPhys;
    }

    uint32_t playerSortedIdx = 0u;
    uint32_t finishedTotal   = 0u;
    for (uint32_t r = 0u; r < count; ++r)
    {
        outStandings->entries[r].rank = r + 1u;
        if (outStandings->entries[r].finished)
            ++finishedTotal;
        if (outStandings->entries[r].isPlayer)
            playerSortedIdx = r;
    }

    outStandings->finishedCount = finishedTotal;
    outStandings->playerRank    = playerSortedIdx + 1u;

    const float playerPhys = physMetersByEntry[playerSortedIdx];
    if (playerSortedIdx == 0u)
    {
        outStandings->gapToLeaderMeters = 0.0f;
    }
    else
    {
        outStandings->gapToLeaderMeters = std::max(0.0f, physMetersByEntry[0] - playerPhys);
    }

    if (count <= 1u)
    {
        outStandings->gapToNearestMeters = 0.0f;
    }
    else
    {
        float bestGap = 1.0e9f;
        if (playerSortedIdx > 0u)
            bestGap = std::min(bestGap, std::fabs(physMetersByEntry[playerSortedIdx - 1u] - playerPhys));
        if (playerSortedIdx + 1u < count)
            bestGap = std::min(bestGap, std::fabs(playerPhys - physMetersByEntry[playerSortedIdx + 1u]));
        outStandings->gapToNearestMeters = (bestGap < 1.0e8f) ? bestGap : 0.0f;
    }
}

// ---------------------------------------------------------------------------------------------------------
// 3. TrafficManipulator_G: free-ride traffic and special vehicles
// ---------------------------------------------------------------------------------------------------------

namespace
{

// The vehicle of the catalog with this mesh; else one of its class, else any, and `*standIn` is set.
uint32_t FindTrafficModel(const ComputerVehicleContext* context, uint32_t vehicleCount, uint32_t meshIdCrc, bool* standIn)
{
    *standIn = false;
    const VehicleSpecEntry* wanted = nullptr;
    if (context && context->specs)
        wanted = context->specs->GetEntry(context->specs->FindEntryByMeshIdCrc(meshIdCrc));
    uint32_t sameClass = 0u;
    for (uint32_t i = vehicleCount; i-- > 0u;)
    {
        const VehicleSpecEntry* spec = SpecOfModel(context, i);
        if (spec && spec == wanted)
            return i;
        if (spec && wanted && spec->vehClass == wanted->vehClass)
            sameClass = i;
    }
    *standIn = wanted != nullptr;
    return sameClass;
}

// How far a point is outside of the zone, along the axis where it is farther
float DistanceToZone(const HubTrafficZoneDef& zone, const Vec3f& at)
{
    return std::max({static_cast<float>(zone.minX) - at.x, at.x - static_cast<float>(zone.maxX),
                     static_cast<float>(zone.minZ) - at.z, at.z - static_cast<float>(zone.maxZ)});
}

} // namespace

uint32_t PaintOfSpecialVehicle(HubSpecialVehicleKind kind)
{
    switch (kind)
    {
    case HubSpecialVehicleKind::DopplerVista:     return kPaintIsColour | 0x008000u;
    case HubSpecialVehicleKind::DopplerLivery:    return kPaintIsColour | 0x000080u;
    case HubSpecialVehicleKind::DopplerChallenge: return kPaintIsColour | 0x800000u;
    default:                                      return kPaintIsColour | 0x808000u; // Mavericks: olive
    }
}

uint32_t MaverickToLoad(const HubTrafficZoneDef* zones, uint32_t zoneCount, const Vec3f& at, uint32_t loaded)
{
    uint32_t mesh = 0u;
    float nearest = 2000.0f;
    for (uint32_t i = 0u; i < zoneCount; ++i)
    {
        if (zones[i].kind != HubSpecialVehicleKind::Maverick)
            continue;
        const float distance = DistanceToZone(zones[i], at);
        if (distance < nearest && (distance < 1500.0f || zones[i].meshIdCrc == loaded))
        {
            nearest = distance;
            mesh = zones[i].meshIdCrc;
        }
    }
    return mesh;
}

void StepHubTrafficPack(HubTrafficPack* pack,
                        const WorldTerrain* terrain,
                        const VehicleCatalog& cat,
                        const Vec3f& playerPos,
                        float playerHeadingRad,
                        float dt,
                        const HubTrafficZoneDef* zones,
                        uint32_t zoneCount,
                        TerrainSampleFn terrainFn,
                        void* terrainUser,
                        const ComputerVehicleContext* context)
{
    if (!pack || !terrain || cat.vehicles.empty())
        return;
    const retail_ground::RoadNetwork* roads = pack->roads;
    if (!roads && HasRetainedRoadNetwork(*terrain))
        roads = &terrain->ground->World()->roads;
    const float safeDt = (IsFiniteF(dt) && dt > 0.0f) ? std::min(dt, 0.10f) : 0.0f;
    if (!roads || safeDt <= 0.0f)
        return;

    if (pack->zones.size() != zoneCount)
    {
        pack->zones.clear();
        for (uint32_t i = 0u; i < zoneCount; ++i)
            pack->zones.push_back({static_cast<float>(zones[i].minX), static_cast<float>(zones[i].minZ),
                                   static_cast<float>(zones[i].maxX), static_cast<float>(zones[i].maxZ)});
    }
    const bool hasView = context && context->hasView;
    const Vec3f eye = hasView ? context->eye : playerPos;
    const Vec3f view = hasView ? context->view : Vec3f{std::sin(playerHeadingRad), 0.0f, std::cos(playerHeadingRad)};
    pack->traffic.Step(*roads, eye, view, pack->zones.data(), zoneCount, safeDt, !pack->started);
    pack->started = true;

    DriverGround ground = {nullptr, nullptr, 0.0f};
    ResolveEffectiveTerrainSampler(terrain, terrainFn, terrainUser, &ground.sample, &ground.user);
    const uint32_t vehCount = static_cast<uint32_t>(cat.vehicles.size());

    // Vehicles whose car went out of reach disappear, new ones take their slots (0x005C3D70)
    const retail_traffic::Place* placeOf[kMaxHubTrafficVehicles] = {};
    bool taken[retail_traffic::kMaxPlaces] = {};
    const uint32_t placeCount = pack->traffic.PlaceCount();
    pack->activeCount = placeCount;
    for (uint32_t i = 0u; i < kMaxHubTrafficVehicles; ++i)
    {
        HubTrafficVehicle& tv = pack->vehicles[i];
        for (uint32_t k = 0u; tv.active && k < placeCount; ++k)
        {
            if (pack->traffic.Places()[k].key == tv.key)
            {
                placeOf[i] = &pack->traffic.Places()[k];
                taken[k] = true;
            }
        }
        if (!placeOf[i])
            tv = HubTrafficVehicle();
    }
    for (uint32_t k = 0u, i = 0u; k < placeCount; ++k)
    {
        if (taken[k])
            continue;
        const retail_traffic::Place& place = pack->traffic.Places()[k];
        const HubTrafficZoneDef* zone = place.zone >= 0 ? &zones[place.zone] : nullptr;
        const uint32_t meshIdCrc = zone ? zone->meshIdCrc
                                        : DpcNameId(retail_traffic::IsTruck(place.noise) ? "MESH_ID_FLOTTE_BIGTRUCK_1"
                                                                                         : "MESH_ID_FLOTTE_JEEP_1");
        bool standIn = false;
        const uint32_t model = FindTrafficModel(context, vehCount, meshIdCrc, &standIn);
        if (standIn && zone && zone->kind == HubSpecialVehicleKind::Maverick && pack->standInFor != meshIdCrc)
        {
            --pack->activeCount; // still being read
            continue;
        }
        while (placeOf[i])
            ++i;
        placeOf[i] = &place;
        HubTrafficVehicle& tv = pack->vehicles[i];
        tv.active = true;
        tv.key = place.key;
        // Type and paint of a car of a road loop belong to its place
        tv.paint = retail_traffic::PaintOfNoise(place.noise);
        tv.meshIdCrc = meshIdCrc;
        if (zone)
        {
            tv.paint            = PaintOfSpecialVehicle(zone->kind);
            tv.specialKind      = zone->kind;
            tv.sourceZoneIndex  = place.zone;
            tv.missionUnlockCrc = zone->missionCrc;
            tv.captured = place.zone < 128 && (pack->capturedZoneBits[place.zone / 32] >> (place.zone % 32) & 1u) != 0u;
        }
        tv.vehicleModelIdx = model;
        const Vec3f forward = NormalizeXZOr({place.ahead.x - place.at.x, 0.0f, place.ahead.y - place.at.y}, {0.0f, 0.0f, 1.0f});
        tv.target = {place.at.x, 0.0f, place.at.y};
        InitVehicleState(&tv.vehState, &cat.vehicles[tv.vehicleModelIdx], tv.target, std::atan2(forward.x, forward.z),
                         ground.sample, ground.user);
        tv.vehState.velocity = Scale3(forward, retail_traffic::kSpeedMps);
        tv.vehState.speedMps = retail_traffic::kSpeedMps;
        tv.vehState.speedKmh = retail_traffic::kSpeedMps * 3.6f;
    }

    ComputerVehicleRef refs[kMaxHubTrafficVehicles] = {};
    uint32_t refCount = 0u;
    for (HubTrafficVehicle& tv : pack->vehicles)
        if (tv.active)
            refs[refCount++] = {&tv.vehState, SpecOfModel(context, tv.vehicleModelIdx), &tv.simulated};
    ChooseSimulated(context, playerPos, refs, refCount);

    for (uint32_t i = 0u; i < kMaxHubTrafficVehicles; ++i)
    {
        HubTrafficVehicle& tv = pack->vehicles[i];
        if (!tv.active)
            continue;
        // 0x005C4980
        const Vec3f here = {placeOf[i]->at.x, 0.0f, placeOf[i]->at.y}, ahead = {placeOf[i]->ahead.x, 0.0f, placeOf[i]->ahead.y};
        pack->traffic.ReportVehicle(tv.key, DistXZSq(tv.vehState.position, tv.target) > 25.0f);
        const Vec3f last = {tv.target.x, 0.0f, tv.target.z};
        const bool jumped = DistXZSq(last, here) >= 400.0f;
        tv.target = jumped ? Scale3(Add3(here, ahead), 0.5f) : Add3(Scale3(here, 0.5f), Scale3(Add3(ahead, last), 0.25f));
        const Vec3f direction = NormalizeXZOr(Sub3(ahead, tv.target), {0.0f, 0.0f, 1.0f});
        const float forward[3] = {direction.x, direction.y, direction.z};
        float normal[3];
        ground.level = tv.vehState.position.y;
        VehicleTarget target;
        target.velocity = jumped ? Scale3(direction, retail_traffic::kSpeedMps) : Scale3(Sub3(tv.target, last), 1.0f / safeDt);
        SampleDriverGround(&ground, tv.target.x, 0.0f, tv.target.z, &tv.target.y, normal);
        target.position = tv.target;
        RetailPoseOnGround(normal, forward, target.orientation);
        StepOrAdd(context, kObstacleTraffic + static_cast<int>(i), &tv.vehState, &cat.vehicles[tv.vehicleModelIdx],
                  SpecOfModel(context, tv.vehicleModelIdx), target, tv.simulated, safeDt, ground);
    }
}

// ---------------------------------------------------------------------------------------------------------
// 4. Minimap Radar Blip Helper & PS Vita GXM Multi-Vehicle Draw Helper
// ---------------------------------------------------------------------------------------------------------

uint32_t CollectOpponentRadarPositions(const AiRacePack* racePack,
                                       const HubTrafficPack* trafficPack,
                                       Vec3f* outPositions,
                                       uint32_t maxPositions)
{
    if (!outPositions || maxPositions == 0u)
        return 0u;

    uint32_t written = 0u;
    if (racePack)
    {
        const uint32_t aiLimit = std::min(racePack->activeCount, kMaxAiOpponents);
        for (uint32_t i = 0u; i < aiLimit && written < maxPositions; ++i)
        {
            if (racePack->opponents[i].active)
                outPositions[written++] = racePack->opponents[i].vehState.position;
        }
    }

    if (trafficPack)
    {
        for (uint32_t i = 0u; i < kMaxHubTrafficVehicles && written < maxPositions; ++i)
        {
            if (trafficPack->vehicles[i].active)
                outPositions[written++] = trafficPack->vehicles[i].vehState.position;
        }
    }

    return written;
}

bool CheckFreeRoamSpecialVehicleCapture(HubTrafficPack* pack, HubSpecialCaptureEvent* outEvent)
{
    *outEvent = HubSpecialCaptureEvent();
    for (uint32_t i = 0u; i < kMaxHubTrafficVehicles; ++i)
    {
        HubTrafficVehicle& tv = pack->vehicles[i];
        const bool touched = tv.touched;
        tv.touched = false;
        if (!touched || !tv.active || tv.captured || tv.sourceZoneIndex < 0)
            continue;
        tv.captured = true;
        ++pack->specialCapturedCount;
        if (tv.sourceZoneIndex < 128)
            pack->capturedZoneBits[tv.sourceZoneIndex / 32] |= 1u << static_cast<uint32_t>(tv.sourceZoneIndex % 32);
        outEvent->captured         = true;
        outEvent->kind             = tv.specialKind;
        outEvent->slotIndex        = static_cast<int32_t>(i);
        outEvent->sourceZoneIndex  = tv.sourceZoneIndex;
        outEvent->meshIdCrc        = tv.meshIdCrc;
        outEvent->missionUnlockCrc = tv.missionUnlockCrc;
        outEvent->worldPos         = tv.vehState.position;
        return true;
    }
    return false;
}

uint32_t CollectHubSpecialMarkers(const HubTrafficPack* trafficPack,
                                  HubSpecialMarker* outMarkers,
                                  uint32_t maxMarkers)
{
    if (!trafficPack || !outMarkers || maxMarkers == 0u)
        return 0u;

    uint32_t written = 0u;
    for (uint32_t i = 0u; i < kMaxHubTrafficVehicles && written < maxMarkers; ++i)
    {
        const HubTrafficVehicle& tv = trafficPack->vehicles[i];
        if (!tv.active || tv.captured || tv.specialKind == HubSpecialVehicleKind::NormalTraffic)
            continue;
        HubSpecialMarker& m = outMarkers[written++];
        m.position        = tv.vehState.position;
        m.kind            = tv.specialKind;
        m.sourceZoneIndex = tv.sourceZoneIndex;
    }
    return written;
}

#ifdef __vita__

namespace
{

inline float Dot3(const Vec3f& a, const Vec3f& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

const EngineMaterial* GetLiveryFallbackMaterial(uint8_t liveryIdx)
{
    alignas(16) static uint8_t s_mats[8][0xC4] = {};
    static bool s_initialized = false;
    if (!s_initialized)
    {
        static constexpr float kPalette[8][3] = {
            {0.82f, 0.82f, 0.84f}, // 0: metallic silver
            {0.90f, 0.20f, 0.16f}, // 1: racing crimson
            {0.18f, 0.48f, 0.92f}, // 2: cobalt blue
            {0.95f, 0.74f, 0.14f}, // 3: baja gold
            {0.18f, 0.78f, 0.34f}, // 4: emerald green
            {0.94f, 0.44f, 0.12f}, // 5: burnt orange
            {0.64f, 0.26f, 0.86f}, // 6: Competition violet
            {0.16f, 0.80f, 0.86f}, // 7: desert turquoise
        };
        const float one = 1.0f;
        const uint16_t bits = 1u;
        for (uint32_t k = 0u; k < 8u; ++k)
        {
            std::memset(s_mats[k], 0, sizeof(s_mats[k]));
            std::memcpy(s_mats[k] + 0x0Cu, kPalette[k], sizeof(kPalette[k]));
            std::memcpy(s_mats[k] + 0x18u, &one, sizeof(float));
            std::memcpy(s_mats[k] + 0x2Cu, &one, sizeof(float));
            std::memcpy(s_mats[k] + 0x40u, &one, sizeof(float));
            std::memcpy(s_mats[k] + 0x44u, &bits, sizeof(uint16_t));
        }
        s_initialized = true;
    }
    return reinterpret_cast<const EngineMaterial*>(s_mats[liveryIdx & 7u]);
}

float SeenRadius(const VehicleModel& model)
{
    return 0.5f * std::max(model.dimensions.y, model.dimensions.z);
}

bool IsVehicleVisibleInCameraCone(const Vec3f& vehPos, const Vec3f& camPos,
                                  const Vec3f& unitCamFwd, float maxDistSq)
{
    const Vec3f toVeh = Sub3(vehPos, camPos);
    const float distSq = LengthSq3(toVeh);
    if (!IsFiniteF(distSq) || distSq > maxDistSq)
        return false;

    // Always draw vehicles within 18 m of the camera (e.g. side-by-side overtaking / bumper proximity).
    constexpr float kNearAlwaysVisibleSq = 18.0f * 18.0f;
    if (distSq <= kNearAlwaysVisibleSq)
        return true;

    const float invDist = 1.0f / std::sqrt(distSq);
    const Vec3f dirToVeh = Scale3(toVeh, invDist);
    return Dot3(dirToVeh, unitCamFwd) > -0.35f;
}

} // namespace

uint32_t EnqueueAiAndTrafficDraws(Renderer* r,
                                  const AiRacePack* racePack,
                                  const HubTrafficPack* trafficPack,
                                  const VehicleCatalog& cat,
                                  const DpcScene& vehScene,
                                  const GxmUploadedScene& vehGpu,
                                  const Vec3f& camPos,
                                  const Vec3f& camForward,
                                  float maxDrawDist,
                                  uint32_t* outVehiclesDrawn,
                                  uint32_t* outSubmeshesDrawn,
                                  const WorldCullView* view,
                                  const ExtraVehicleModel& extra)
{
    if (outVehiclesDrawn)
        *outVehiclesDrawn = 0u;
    if (outSubmeshesDrawn)
        *outSubmeshesDrawn = 0u;
    if (!r || cat.vehicles.empty())
        return 0u;

    const Vec3f unitFwd = Normalize3Or(camForward, {0.0f, 0.0f, 1.0f});
    const float effMaxDist = (IsFiniteF(maxDrawDist) && maxDrawDist > 1.0f) ? maxDrawDist : 650.0f;
    const float maxDistSq  = effMaxDist * effMaxDist;
    const uint32_t modelCount = static_cast<uint32_t>(cat.vehicles.size());

    uint32_t vehiclesDrawn  = 0u;
    uint32_t submeshesDrawn = 0u;

    if (racePack)
    {
        const uint32_t aiLimit = std::min(racePack->activeCount, kMaxAiOpponents);
        for (uint32_t i = 0u; i < aiLimit; ++i)
        {
            const AiOpponentState& ai = racePack->opponents[i];
            if (!ai.active)
                continue;
            if (!IsVehicleVisibleInCameraCone(ai.vehState.position, camPos, unitFwd, maxDistSq) ||
                (view && !VehicleInView(*view, ai.vehState.position)))
                continue;

            uint32_t subCount = 0u;
            const uint32_t modelIdx = ai.vehicleModelIdx % modelCount;
            if (view && VehicleTooSmall(*view, ai.vehState.position, SeenRadius(cat.vehicles[modelIdx]), &ai.small))
                continue;
            const EngineMaterial* fallbackMat = GetLiveryFallbackMaterial(ai.liveryColorIdx);
            const HeadlightCullScope beam(ai.vehState.position, 4.0f);
            if (EnqueueVehicleDraws(r, cat, modelIdx, ai.vehState, vehScene, vehGpu, fallbackMat, &subCount,
                                    ai.liveryColorIdx))
            {
                ++vehiclesDrawn;
                submeshesDrawn += subCount;
            }
        }
    }

    if (trafficPack)
    {
        for (uint32_t i = 0u; i < kMaxHubTrafficVehicles; ++i) // `activeCount` of them, anywhere
        {
            const HubTrafficVehicle& tv = trafficPack->vehicles[i];
            if (!tv.active)
                continue;
            if (!IsVehicleVisibleInCameraCone(tv.vehState.position, camPos, unitFwd, maxDistSq) ||
                (view && !VehicleInView(*view, tv.vehState.position)))
                continue;

            uint32_t subCount = 0u;
            const uint32_t modelIdx = tv.vehicleModelIdx % modelCount;
            if (view && VehicleTooSmall(*view, tv.vehState.position, SeenRadius(cat.vehicles[modelIdx]), &tv.small))
                continue;
            const EngineMaterial* fallbackMat = GetLiveryFallbackMaterial(static_cast<uint8_t>(tv.paint));
            const HeadlightCullScope beam(tv.vehState.position, 4.0f);
            const bool own = modelIdx == extra.index;
            if (EnqueueVehicleDraws(r, cat, modelIdx, tv.vehState, own ? *extra.scene : vehScene, own ? *extra.gpu : vehGpu, fallbackMat,
                                    &subCount, tv.paint))
            {
                ++vehiclesDrawn;
                submeshesDrawn += subCount;
            }
        }
    }

    if (outVehiclesDrawn)
        *outVehiclesDrawn = vehiclesDrawn;
    if (outSubmeshesDrawn)
        *outSubmeshesDrawn = submeshesDrawn;
    return submeshesDrawn;
}

#endif // __vita__

} // namespace fuelgx
