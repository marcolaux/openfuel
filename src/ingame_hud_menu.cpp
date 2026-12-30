// src/ingame_hud_menu.cpp
//
// Stage E5c implementation: Career/Hub catalog parsers, PlayableEventList builder, binary profile save
// persistence, interactive Main/Pause menu input handling, player-up clipped MapHUD radar projector,
// and PS Vita 2D menu/HUD renderers preserving all tools/check_fuel_ingame.py probe pixels.

#include "fuelgx/language.h"
#include "bitmap_adapt.h"
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/io_probe.h"
#include "fuelgx/log_seldom.h"
#include "fuelgx/tunable.h"
#include "fuelgx/vita_platform.h"
#include "fuelgx/world_axes.h"
#include "hud_minimap_strip.h"

#include <algorithm>
#include <memory>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "fuelgx/world_scene.h"
#include "retail_ground.h"

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/world_streaming.h"
#else
#include <mutex> // LateSave on the computer only
#include <thread>
#endif

namespace fuelgx
{

namespace
{

constexpr uint32_t kProfileHeaderBytes = 32u;
constexpr uint32_t kProfileFixedPayloadBytes = 28u;
constexpr uint32_t kProfileV2ExtBytes = 40u; // purchasedMask(8) + outfit(4) + options(8) + livery(4) + color(4) + stunts(4) + jump(4) + air(4)
// v3 appends: ownedHi(8) + visitedHubs(4) + heli(24) + vista(16) + livery(32) + radar(8) + mav(4) + trophies(8) = 104 bytes
constexpr uint32_t kProfileV3ExtBytes = 104u;
// A race slot: 8 bytes, the points as pairs of floats, 24 bytes of name. Versions 4 to 6 hold 16 points, 7 holds 32.
constexpr uint32_t kOldSlotPoints = 16u;
constexpr uint32_t kOldSlotBytes = 8u + kOldSlotPoints * 8u + 24u;
constexpr uint32_t kCustomRaceSlotBytes = static_cast<uint32_t>(sizeof(CustomRaceSlotSave));
static_assert(kCustomRaceSlotBytes == 8u + kMaxCustomRaceWaypoints * 8u + 24u, "CustomRaceSlotSave wire size mismatch");
// v4 appends: fuel drums(32) + 10 slots. Until 27 December 2026 the 32 bytes were a bit for each place with a drum; now they are this
// mark and the count. Without the mark the bits are counted.
constexpr uint64_t kDrumCountMark = 0x4D5552444C455546u; // "FUELDRUM"
constexpr uint32_t kProfileV4ExtBytes = 32u + kMaxSavedCustomRaces * kOldSlotBytes;
// By this much the longer slots of version 7 move everything behind them.
constexpr uint32_t kProfileV7SlotGrowth = kMaxSavedCustomRaces * (kCustomRaceSlotBytes - kOldSlotBytes);
constexpr uint32_t kProfileFixedPayloadBytesV2 = kProfileFixedPayloadBytes + kProfileV2ExtBytes;
constexpr uint32_t kProfileFixedPayloadBytesV3 = kProfileFixedPayloadBytesV2 + kProfileV3ExtBytes;
constexpr uint32_t kProfileFixedPayloadBytesV4 = kProfileFixedPayloadBytesV3 + kProfileV4ExtBytes;
constexpr uint32_t kProfileFixedPayloadBytesV5 = kProfileFixedPayloadBytesV4 + 32u + 128u + 128u + 4u;
constexpr uint32_t kProfileFixedPayloadBytesV6 = kProfileFixedPayloadBytesV5 + static_cast<uint32_t>(kProfileStatsBytes);
constexpr uint32_t kProfileFixedPayloadBytesV7 = kProfileFixedPayloadBytesV6 + kProfileV7SlotGrowth + 4u + kProfileReserveBytes;
constexpr uint32_t kProfileRecordBytes = 12u;
constexpr uint32_t kProfileMaxRecords = 4096u;

// Default Hub 0 ("YellowStone" / "Offshore Shack") START1 Camp coordinates on USA1.
constexpr float kDefaultYellowStoneCampX = -51231.97f;
constexpr float kDefaultYellowStoneCampZ = -30271.92f;

uint32_t PopCount64(uint64_t v)
{
    uint32_t c = 0u;
    while (v != 0u)
    {
        v &= (v - 1u);
        ++c;
    }
    return c;
}

uint32_t PopCount32(uint32_t v)
{
    uint32_t c = 0u;
    while (v != 0u)
    {
        v &= (v - 1u);
        ++c;
    }
    return c;
}

// ---- String / TSC Tokenizing Helpers --------------------------------------------------------------------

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

bool IsNoneToken(const std::string& s)
{
    return s.empty() || EqualsIgnoreCaseAscii(s, "NONE");
}

bool ParseFloatStrict(const std::string& s, float* out)
{
    if (!out || IsNoneToken(s))
        return false;
    char* endPtr = nullptr;
    const float v = std::strtof(s.c_str(), &endPtr);
    if (endPtr == s.c_str())
        return false;
    while (*endPtr == ' ' || *endPtr == '\t' || *endPtr == '\r')
        ++endPtr;
    if (*endPtr != '\0')
        return false;
    *out = v;
    return true;
}

bool ParseU32Token(const std::string& s, uint32_t* out)
{
    if (!out)
        return false;
    if (IsNoneToken(s))
    {
        *out = 0u;
        return false;
    }
    char* endPtr = nullptr;
    const unsigned long v = std::strtoul(s.c_str(), &endPtr, 10);
    if (endPtr == s.c_str())
        return false;
    *out = static_cast<uint32_t>(v);
    return true;
}

// ALL is a kind of its own, the vehicles for road and country, not "any" (0x00576570, 0x0056A6A0)
bool SplitTokenMatches(const std::string& filterStr, const char* candidate)
{
    if (filterStr.empty() || EqualsIgnoreCaseAscii(filterStr, "NONE"))
        return true;
    if (!candidate || !candidate[0])
        return false;
    size_t start = 0u;
    while (start <= filterStr.size())
    {
        const size_t sep = filterStr.find('_', start);
        const std::string tok = (sep == std::string::npos)
            ? filterStr.substr(start)
            : filterStr.substr(start, sep - start);
        if (EqualsIgnoreCaseAscii(tok, candidate))
            return true;
        if (sep == std::string::npos)
            break;
        start = sep + 1u;
    }
    return false;
}

void ParseUnderscoreU32List(const std::string& s, std::vector<uint32_t>* out)
{
    if (!out)
        return;
    out->clear();
    if (IsNoneToken(s))
        return;
    size_t start = 0u;
    while (start <= s.size())
    {
        const size_t sep = s.find('_', start);
        const std::string tok = (sep == std::string::npos) ? s.substr(start) : s.substr(start, sep - start);
        uint32_t v = 0u;
        if (ParseU32Token(tok, &v))
            out->push_back(v);
        if (sep == std::string::npos)
            break;
        start = sep + 1u;
    }
}

struct TscToken
{
    std::string text;
    bool quoted = false;
};

void TokenizeTscLine(const char* line, size_t len, std::vector<TscToken>* out)
{
    out->clear();
    size_t i = 0;
    while (i < len)
    {
        while (i < len && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r'))
            ++i;
        if (i >= len)
            break;
        if (line[i] == '/' && i + 1 < len && line[i + 1] == '/')
            break;
        if (line[i] == ';')
            break;

        TscToken tok;
        if (line[i] == '"')
        {
            tok.quoted = true;
            ++i;
            while (i < len && line[i] != '"')
                tok.text.push_back(line[i++]);
            if (i < len && line[i] == '"')
                ++i;
        }
        else
        {
            while (i < len && line[i] != ' ' && line[i] != '\t' && line[i] != '\r')
            {
                if (line[i] == '/' && i + 1 < len && line[i + 1] == '/')
                    break;
                tok.text.push_back(line[i++]);
            }
        }
        if (!tok.text.empty() || tok.quoted)
            out->push_back(tok);
    }
}

uint32_t ComputeNameCrc(const std::string& name)
{
    return ConstZounaNameId(name.c_str());
}

// Standard IEEE 802.3 CRC32 (reflected polynomial 0xEDB88320u) over raw binary bytes.
uint32_t ComputeRawCrc32(const uint8_t* data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i)
    {
        crc ^= static_cast<uint32_t>(data[i]);
        for (int b = 0; b < 8; ++b)
        {
            const uint32_t mask = (crc & 1u) ? 0xEDB88320u : 0u;
            crc = (crc >> 1) ^ mask;
        }
    }
    return ~crc;
}

void WriteU32LE(uint8_t* dst, uint32_t v)
{
    std::memcpy(dst, &v, 4);
}

void WriteU64LE(uint8_t* dst, uint64_t v)
{
    std::memcpy(dst, &v, 8);
}

void WriteF32LE(uint8_t* dst, float v)
{
    std::memcpy(dst, &v, 4);
}

uint32_t ReadU32LE(const uint8_t* src)
{
    uint32_t v = 0u;
    std::memcpy(&v, src, 4);
    return v;
}

uint64_t ReadU64LE(const uint8_t* src)
{
    uint64_t v = 0u;
    std::memcpy(&v, src, 8);
    return v;
}

float ReadF32LE(const uint8_t* src)
{
    float v = 0.0f;
    std::memcpy(&v, src, 4);
    return v;
}

#ifndef __vita__
int g_saveSteps = -1; // CutSaveAfterForTest
bool SaveStep()
{
    if (g_saveSteps == 0)
        return false;
    g_saveSteps -= g_saveSteps > 0 ? 1 : 0;
    return true;
}
#endif

// What a player's console log has to show (a plain printf goes nowhere there).
#ifdef __vita__
#define SaveLog sceClibPrintf
#else
#define SaveLog std::printf
#endif

// True: the bytes are written, flushed to the card and the file is closed.
bool WriteAllBytesToFile(const char* filePath, const uint8_t* data, size_t size, uint32_t* flushMicros)
{
    if (!filePath || !filePath[0])
        return false;
#ifdef __vita__
    namespace iop = fuelgx::ioprobe;
    const SceUID fd = iop::Timed(iop::kFile, iop::kOpen, filePath,
                                 [&] { return sceIoOpen(filePath, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666); });
    if (fd < 0)
        return false;
    size_t written = 0u;
    while (written < size)
    {
        const SceSSize n = iop::Timed(iop::kFile, iop::kWrite, filePath, [&] {
            return sceIoWrite(fd, data + written, static_cast<SceSize>(size - written));
        });
        if (n <= 0)
        {
            sceIoClose(fd);
            return false;
        }
        written += static_cast<size_t>(n);
    }
    // Before any rename: a battery that runs out must not leave a renamed file with nothing in it. A card that cannot do
    // it still gets the save.
    const uint64_t flush = platform::GetProcessTimeMicros();
    const int res = iop::Timed(iop::kFile, iop::kWrite, filePath, [&] { return sceIoSyncByFd(fd, 0); });
    *flushMicros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - flush);
    if (res < 0)
        SaveLog("[fuelgx] PROFILE sync of %s: 0x%08X\n", filePath, static_cast<unsigned>(res));
    return iop::Timed(iop::kFile, iop::kClose, filePath, [&] { return sceIoClose(fd); }) >= 0;
#else
    *flushMicros = 0u;
    if (!SaveStep())
        return false;
    FILE* f = std::fopen(filePath, "wb");
    if (!f)
        return false;
    const bool whole = SaveStep(); // cut in the middle of the writing: half of it is there
    const size_t wanted = whole ? size : size / 2u;
    const size_t n = (wanted > 0u) ? std::fwrite(data, 1u, wanted, f) : 0u;
    const int closeRes = std::fclose(f);
    return whole && (n == size) && (closeRes == 0);
#endif
}

bool FileExists(const std::string& path)
{
#ifdef __vita__
    SceIoStat st;
    return sceIoGetstat(path.c_str(), &st) >= 0;
#else
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f)
        std::fclose(f);
    return f != nullptr;
#endif
}

bool RemoveFile(const std::string& path)
{
#ifdef __vita__
    return sceIoRemove(path.c_str()) >= 0;
#else
    return SaveStep() && std::remove(path.c_str()) == 0;
#endif
}

// Takes the place of `to`. The console's rename does not replace a file, so there is a moment with no file of that name.
bool MoveFile(const std::string& from, const std::string& to)
{
#ifdef __vita__
    RemoveFile(to);
    return sceIoRename(from.c_str(), to.c_str()) >= 0;
#else
    RemoveFile(to);
    return SaveStep() && std::rename(from.c_str(), to.c_str()) == 0;
#endif
}

bool ReadAllBytesFromFile(const char* filePath, std::vector<uint8_t>* outBytes)
{
    if (!filePath || !filePath[0] || !outBytes)
        return false;
    outBytes->clear();
#ifdef __vita__
    const SceUID fd = sceIoOpen(filePath, SCE_O_RDONLY, 0);
    if (fd < 0)
        return false;
    const SceOff len = sceIoLseek(fd, 0, SCE_SEEK_END);
    if (len < 0 || len > (16 * 1024 * 1024))
    {
        sceIoClose(fd);
        return false;
    }
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    outBytes->resize(static_cast<size_t>(len));
    size_t total = 0u;
    while (total < outBytes->size())
    {
        const SceSSize n = sceIoRead(fd, outBytes->data() + total, static_cast<SceSize>(outBytes->size() - total));
        if (n <= 0)
        {
            sceIoClose(fd);
            outBytes->clear();
            return false;
        }
        total += static_cast<size_t>(n);
    }
    sceIoClose(fd);
    return true;
#else
    FILE* f = std::fopen(filePath, "rb");
    if (!f)
        return false;
    if (std::fseek(f, 0, SEEK_END) != 0)
    {
        std::fclose(f);
        return false;
    }
    const long len = std::ftell(f);
    if (len < 0 || len > (16L * 1024L * 1024L))
    {
        std::fclose(f);
        return false;
    }
    std::fseek(f, 0, SEEK_SET);
    outBytes->resize(static_cast<size_t>(len));
    const size_t n = (len > 0) ? std::fread(outBytes->data(), 1u, static_cast<size_t>(len), f) : 0u;
    std::fclose(f);
    if (n != static_cast<size_t>(len))
    {
        outBytes->clear();
        return false;
    }
    return true;
#endif
}

uint32_t WrapCycle(uint32_t cur, int32_t delta, uint32_t count)
{
    if (count == 0u)
        return 0u;
    const int64_t mod = static_cast<int64_t>(count);
    int64_t next = (static_cast<int64_t>(cur) + static_cast<int64_t>(delta)) % mod;
    if (next < 0)
        next += mod;
    return static_cast<uint32_t>(next);
}

float EstimateCourseDistanceMeters(const RaceCourse& course)
{
    float total = 0.0f;
    Vec3f prev = course.startPos;
    for (const RaceCheckpointGate& g : course.checkpoints)
    {
        const float dx = g.center.x - prev.x;
        const float dz = g.center.z - prev.z;
        total += std::sqrt(dx * dx + dz * dz);
        prev = g.center;
    }
    if (course.hasFinishGate)
    {
        const float dx = course.finishGate.center.x - prev.x;
        const float dz = course.finishGate.center.z - prev.z;
        total += std::sqrt(dx * dx + dz * dz);
    }
    const uint32_t laps = (course.lapCount > 0u) ? course.lapCount : 1u;
    total *= static_cast<float>(laps);
    return (total < 150.0f) ? 150.0f : total;
}

void PopulateEventFromCareerAndCourse(PlayableEvent* ev, const CareerCatalog& career, const RaceCourse& course)
{
    ev->idName = course.name;
    ev->nameCrc = (course.nameCrc != 0u) ? course.nameCrc : ComputeNameCrc(course.name);
    ev->spawnPos = course.startPos;
    ev->spawnYawRad = course.startYawRad;
    ev->ruleMode = ClassifyCourseRuleMode(course);

    const CareerRaceInfo* raceInfo = career.FindRaceByCrc(ev->nameCrc);
    const MissionTimeInfo* timeInfo = career.FindMissionTimeByCrc(ev->nameCrc);
    const MissionFuelInfo* fuelInfo = career.FindMissionFuelByCrc(ev->nameCrc);
    const MissionNeededVehicleInfo* neededInfo = career.FindMissionNeededVehicleByCrc(ev->nameCrc);

    if (raceInfo)
    {
        ev->hubName = raceInfo->hubName;
        ev->isChallenge = raceInfo->isChallenge;
        ev->titleTtId = raceInfo->titleTtId;
        ev->ruleDescTtId = raceInfo->ruleDescTtId;
        if (raceInfo->fuelReward > 0u)
            ev->fuelReward = raceInfo->fuelReward;
    }
    else
    {
        ev->hubName = "USA1";
    }

    if (neededInfo)
    {
        ev->requiredExactMeshId = neededInfo->exactMeshId;
        ev->requiredTerrainType = neededInfo->terrainFilter;
        ev->requiredVehicleClass = neededInfo->classFilter;
    }

    if (fuelInfo && fuelInfo->goldFuel > 0u)
        ev->fuelReward = fuelInfo->goldFuel;
    else if (ev->fuelReward == 0u && course.firstPlaceFuelReward > 0u)
        ev->fuelReward = course.firstPlaceFuelReward;

    if (timeInfo && timeInfo->goldSec > 0.0f)
    {
        ev->goldSec = timeInfo->goldSec;
        ev->silverSec = (timeInfo->silverSec > 0.0f) ? timeInfo->silverSec : (timeInfo->goldSec * 1.25f);
        ev->bronzeSec = (timeInfo->bronzeSec > 0.0f) ? timeInfo->bronzeSec : (ev->silverSec * 1.28f);
    }
    else if (timeInfo && timeInfo->extraSec > 0.0f)
    {
        // Blitz (6014) and Checkpoint Run (6015) store target time in extraSec when goldSec <= 0.
        const float baseGold = std::max(25.0f, timeInfo->extraSec * 0.72f);
        ev->goldSec = baseGold;
        ev->silverSec = baseGold * 1.25f;
        ev->bronzeSec = baseGold * 1.60f;
    }
    else
    {
        // Distance-based par times (~100 km/h Gold pace).
        const float distM = EstimateCourseDistanceMeters(course);
        const float baseGold = std::max(25.0f, distM / 28.0f);
        ev->goldSec = baseGold;
        ev->silverSec = baseGold * 1.25f;
        ev->bronzeSec = baseGold * 1.60f;
    }
}

// Liang-Barsky 2D segment clipper against axis-aligned rectangle [minX, maxX] x [minY, maxY].
} // namespace

// ---------------------------------------------------------------------------------------------------------
// 1. CareerCatalog Lookups & TSC Parsers
// ---------------------------------------------------------------------------------------------------------

const HubInfo* CareerCatalog::FindHubByCrc(uint32_t crc) const
{
    for (const HubInfo& h : hubs)
    {
        if (h.nameCrc == crc)
            return &h;
    }
    return nullptr;
}

const HubInfo* CareerCatalog::FindHubByName(const char* name) const
{
    if (!name || !name[0])
        return nullptr;
    const uint32_t crc = ConstZounaNameId(name);
    if (const HubInfo* byCrc = FindHubByCrc(crc))
        return byCrc;
    for (const HubInfo& h : hubs)
    {
        if (EqualsIgnoreCaseAscii(h.name, name))
            return &h;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------
// 1b. Retail trtext/tt01.pc Localization Catalog & Vehicle TT IDs (Stage E9c)
// ---------------------------------------------------------------------------------------------------------

namespace
{

const char* LocalRuleModeFallback(ChallengeRuleMode mode)
{
    switch (mode)
    {
        case ChallengeRuleMode::SeekAndDestroy:  return "SEEK'N'DESTROY";
        case ChallengeRuleMode::HelicoChase:     return "CHOPPER CHASE";
        case ChallengeRuleMode::KnockOut:        return "KNOCK-OUT";
        case ChallengeRuleMode::CheckpointTimer: return "CHECKPOINT RUN";
        case ChallengeRuleMode::TimeTrial:       return "BLITZ";
        case ChallengeRuleMode::Raid:            return "RAID";
        case ChallengeRuleMode::CircuitRace:     return "CIRCUIT";
        case ChallengeRuleMode::CareerCheckpoint:
        default:                                 return "CHECKPOINT";
    }
}

uint32_t RuleModeToTtId(ChallengeRuleMode mode)
{
    switch (mode)
    {
        case ChallengeRuleMode::SeekAndDestroy:  return 3602u;
        case ChallengeRuleMode::HelicoChase:     return 3601u;
        case ChallengeRuleMode::KnockOut:        return 3606u;
        case ChallengeRuleMode::CheckpointTimer: return 3605u;
        case ChallengeRuleMode::TimeTrial:       return 3604u;
        case ChallengeRuleMode::Raid:            return 3603u;
        case ChallengeRuleMode::CircuitRace:     return 179u;
        case ChallengeRuleMode::CareerCheckpoint:
        default:                                 return 3608u;
    }
}

void AppendAsciiSafe(std::string* out, char ch)
{
    if (!out)
        return;
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c >= 32u && c < 127u)
        out->push_back(ch);
}

} // namespace

std::string Latin1ToUtf8(const char* text)
{
    std::string out;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(text); p && *p; ++p)
    {
        if (*p < 0x80u)
            out.push_back(static_cast<char>(*p));
        else
        {
            out.push_back(static_cast<char>(0xC0u | (*p >> 6)));
            out.push_back(static_cast<char>(0x80u | (*p & 0x3Fu)));
        }
    }
    return out;
}

std::string SanitizeTrTextString(const std::string& utf8)
{
    std::string out;
    out.reserve(utf8.size());
    const size_t n = utf8.size();
    size_t i = 0u;
    bool pendingSep = false;

    while (i < n)
    {
        const unsigned char b0 = static_cast<unsigned char>(utf8[i]);

        // Strip Zouna inline color tags (^ddd) so Fonts_Z doesn't misinterpret retail text colors.
        if (b0 == '^' && i + 3u < n &&
            std::isdigit(static_cast<unsigned char>(utf8[i + 1u])) &&
            std::isdigit(static_cast<unsigned char>(utf8[i + 2u])) &&
            std::isdigit(static_cast<unsigned char>(utf8[i + 3u])))
        {
            i += 4u;
            continue;
        }

        // Collapse '~' soft line breaks into clean single space
        if (b0 == '~')
        {
            if (!out.empty() && out.back() != ' ')
                out.push_back(' ');
            ++i;
            continue;
        }

        // Decode UTF-8 sequences
        if (b0 < 0x80u)
        {
            if (b0 == '\r' || b0 == '\n' || b0 == '\t')
            {
                if (!out.empty() && out.back() != ' ')
                    out.push_back(' ');
            }
            else if (b0 == 0xB2u) // Raw Latin-1 superscript '2' separator used in tt01.pc
            {
                pendingSep = true;
            }
            else if (b0 == 0x99u) // Windows-1252 TM
            {
                // strip
            }
            else if (b0 == 0xA9u) // Latin-1 (C)
            {
                out += "(C)";
            }
            else if (b0 == 0xAEu) // Latin-1 (R)
            {
                out += "(R)";
            }
            else if (b0 == 0xA0u) // Latin-1 NBSP
            {
                out.push_back(' ');
            }
            else if (b0 >= 32u)
            {
                if (pendingSep)
                {
                    if (!out.empty() && out.back() != ' ')
                        out += " | ";
                    pendingSep = false;
                }
                out.push_back(static_cast<char>(b0));
            }
            ++i;
            continue;
        }

        // 2-byte UTF-8
        if ((b0 & 0xE0u) == 0xC0u && i + 1u < n)
        {
            const unsigned char b1 = static_cast<unsigned char>(utf8[i + 1u]);
            const uint32_t cp = (static_cast<uint32_t>(b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
            if (cp == 0x00B2u) // '²' button separator
            {
                pendingSep = true;
            }
            else if (cp == 0x00A0u) // NBSP
            {
                out.push_back(' ');
            }
            else if (cp == 0x00A9u)
            {
                out += "(C)";
            }
            else if (cp == 0x00AEu)
            {
                out += "(R)";
            }
            else if (cp == 0x00ABu || cp == 0x00BBu)
            {
                out.push_back('"');
            }
            else
            {
                if (cp >= 0xC0u && cp <= 0xFFu)
                    out.push_back(static_cast<char>(cp)); // the fonts of the ride are indexed by Latin-1
            }
            i += 2u;
            continue;
        }

        // 3-byte UTF-8 (punctuation, TM, quotes, dashes, ellipsis)
        if ((b0 & 0xF0u) == 0xE0u && i + 2u < n)
        {
            const unsigned char b1 = static_cast<unsigned char>(utf8[i + 1u]);
            const unsigned char b2 = static_cast<unsigned char>(utf8[i + 2u]);
            const uint32_t cp = (static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                                (static_cast<uint32_t>(b1 & 0x3Fu) << 6) |
                                (b2 & 0x3Fu);
            switch (cp)
            {
                case 0x2018u: // ‘
                case 0x2019u: // ’
                case 0x201Au: // ‚
                    AppendAsciiSafe(&out, '\'');
                    break;
                case 0x201Cu: // “
                case 0x201Du: // ”
                    AppendAsciiSafe(&out, '"');
                    break;
                case 0x2013u: // –
                case 0x2014u: // —
                case 0x2212u: // −
                    AppendAsciiSafe(&out, '-');
                    break;
                case 0x2026u: // …
                    out += "...";
                    break;
                case 0x2122u: // ™ — strip cleanly so FUEL™ displays as clean FUEL
                    break;
                default:
                    break;
            }
            i += 3u;
            continue;
        }

        // 4-byte UTF-8 (skip gracefully)
        if ((b0 & 0xF8u) == 0xF0u && i + 3u < n)
        {
            i += 4u;
            continue;
        }

        // Fallback: raw Latin-1 / Windows-1252 single byte inside retail .pc files
        if (b0 == 0xB2u)
            pendingSep = true;
        else if (b0 == 0xA9u)
            out += "(C)";
        else if (b0 == 0xAEu)
            out += "(R)";
        else if (b0 == 0xA0u)
            out.push_back(' ');
        else if (b0 == 0x91u || b0 == 0x92u)
            out.push_back('\'');
        else if (b0 == 0x93u || b0 == 0x94u)
            out.push_back('"');
        else if (b0 == 0x96u || b0 == 0x97u)
            out.push_back('-');
        else if (b0 >= 0xC0u)
            out.push_back(static_cast<char>(b0));
        ++i;
    }

    // Trim trailing whitespace
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

const char* TrTextCatalog::GetText(uint32_t ttId, const char* fallback) const
{
    const auto it = entries.find(ttId);
    if (it != entries.end() && !it->second.empty())
        return it->second.c_str();
    return fallback ? fallback : "";
}

const char* TrTextCatalog::GetHubDisplayName(const HubInfo& hub) const
{
    if (hub.uid >= 1071u && hub.uid <= 1089u)
    {
        const auto it = entries.find(hub.uid);
        if (it != entries.end() && !it->second.empty())
            return it->second.c_str();
    }
    return hub.name.c_str();
}

const char* TrTextCatalog::GetHubDisplayNameByIndex(const CareerCatalog& career, uint32_t hubIdx) const
{
    if (hubIdx < career.hubs.size())
        return GetHubDisplayName(career.hubs[hubIdx]);
    return "USA1";
}

const char* TrTextCatalog::GetRuleModeDisplayName(ChallengeRuleMode mode) const
{
    return GetText(RuleModeToTtId(mode), LocalRuleModeFallback(mode));
}

const char* TrTextCatalog::GetVehicleDisplayName(const char* meshIdOrKey, const char* fallback) const
{
    if (!meshIdOrKey || !meshIdOrKey[0])
        return fallback ? fallback : "";
    const uint32_t crc = ConstZounaNameId(meshIdOrKey);
    const auto it = vehicleNameTtIds.find(crc);
    if (it != vehicleNameTtIds.end())
        return GetText(it->second, fallback ? fallback : meshIdOrKey);
    return fallback ? fallback : meshIdOrKey;
}

uint32_t LoadTrTextCatalogFromMemory(const char* text, size_t textLen, TrTextCatalog* outCatalog)
{
    if (!text || textLen == 0u || !outCatalog)
        return 0u;
    outCatalog->entries.clear();

    uint32_t count = 0u;
    size_t pos = 0u;

    // Skip optional UTF-8 BOM
    if (textLen >= 3u &&
        static_cast<unsigned char>(text[0]) == 0xEFu &&
        static_cast<unsigned char>(text[1]) == 0xBBu &&
        static_cast<unsigned char>(text[2]) == 0xBFu)
    {
        pos = 3u;
    }

    while (pos < textLen)
    {
        size_t end = pos;
        while (end < textLen && text[end] != '\n')
            ++end;

        size_t lineStart = pos;
        size_t lineEnd = end;
        while (lineStart < lineEnd && (text[lineStart] == ' ' || text[lineStart] == '\t' || text[lineStart] == '\r'))
            ++lineStart;
        while (lineEnd > lineStart && (text[lineEnd - 1u] == ' ' || text[lineEnd - 1u] == '\t' || text[lineEnd - 1u] == '\r'))
            --lineEnd;

        pos = (end < textLen) ? (end + 1u) : textLen;
        if (lineEnd - lineStart < 6u)
            continue;

        // Match `TT <int_id> "<text>"`
        if (text[lineStart] != 'T' || text[lineStart + 1u] != 'T' ||
            (text[lineStart + 2u] != ' ' && text[lineStart + 2u] != '\t'))
        {
            continue;
        }

        size_t p = lineStart + 3u;
        while (p < lineEnd && (text[p] == ' ' || text[p] == '\t'))
            ++p;
        if (p >= lineEnd || !std::isdigit(static_cast<unsigned char>(text[p])))
            continue;

        uint32_t ttId = 0u;
        while (p < lineEnd && std::isdigit(static_cast<unsigned char>(text[p])))
        {
            ttId = ttId * 10u + static_cast<uint32_t>(text[p] - '0');
            ++p;
        }
        while (p < lineEnd && (text[p] == ' ' || text[p] == '\t'))
            ++p;
        if (p >= lineEnd || text[p] != '"')
            continue;
        ++p; // opening quote

        size_t qEnd = lineEnd;
        while (qEnd > p && text[qEnd - 1u] != '"')
            --qEnd;
        if (qEnd > p && text[qEnd - 1u] == '"')
            --qEnd;

        std::string raw(text + p, qEnd - p);
        std::string clean = SanitizeTrTextString(raw);
        outCatalog->entries[ttId] = std::move(clean);
        ++count;
    }

    return count;
}

bool LoadTrTextCatalogFromFile(const char* filePath, TrTextCatalog* outCatalog)
{
    if (!filePath || !filePath[0] || !outCatalog)
        return false;
    std::vector<uint8_t> bytes;
    if (!ReadAllBytesFromFile(filePath, &bytes) || bytes.empty())
        return false;
    const uint32_t n = LoadTrTextCatalogFromMemory(reinterpret_cast<const char*>(bytes.data()),
                                                   bytes.size(), outCatalog);
    return n > 0u;
}

uint32_t ParseVehicleDefTtIdsFromTscText(const char* text, size_t textLen, TrTextCatalog* outCatalog)
{
    if (!text || textLen == 0u || !outCatalog)
        return 0u;

    uint32_t bound = 0u;
    std::vector<TscToken> toks;
    toks.reserve(12u);

    size_t pos = 0u;
    while (pos < textLen)
    {
        size_t end = pos;
        while (end < textLen && text[end] != '\n')
            ++end;
        TokenizeTscLine(text + pos, end - pos, &toks);
        pos = (end < textLen) ? (end + 1u) : textLen;
        if (toks.size() < 4u || !EqualsIgnoreCaseAscii(toks[0].text, "AddVehicleInfo"))
            continue;

        // Retail VehiclesDef.tsc:
        //   AddVehicleInfo MESH_ID_MUSCLE_ROAD_6 MUSCLE ROAD 6 VEH_MUSCLE_ROAD_6 15000 1 MUSCLE
        uint32_t ttId = 0u;
        for (size_t k = 2u; k < toks.size(); ++k)
        {
            uint32_t candidate = 0u;
            if (ParseU32Token(toks[k].text, &candidate) && candidate >= 15000u && candidate < 16000u)
            {
                ttId = candidate;
                break;
            }
        }
        if (ttId != 0u)
        {
            outCatalog->vehicleNameTtIds[ComputeNameCrc(toks[1].text)] = ttId;
            // Also index without leading "MESH_ID_" prefix for convenient lookup
            if (toks[1].text.size() > 8u && toks[1].text.compare(0u, 8u, "MESH_ID_") == 0)
                outCatalog->vehicleNameTtIds[ComputeNameCrc(toks[1].text.substr(8u))] = ttId;
            ++bound;
        }
    }
    return bound;
}

bool ParseVehicleDefTtIdsFromFile(const char* filePath, TrTextCatalog* outCatalog)
{
    if (!filePath || !filePath[0] || !outCatalog)
        return false;
    std::vector<uint8_t> bytes;
    if (!ReadAllBytesFromFile(filePath, &bytes) || bytes.empty())
        return false;
    return ParseVehicleDefTtIdsFromTscText(reinterpret_cast<const char*>(bytes.data()),
                                           bytes.size(), outCatalog) > 0u;
}

const CareerRaceInfo* CareerCatalog::FindRaceByCrc(uint32_t crc) const
{
    for (const CareerRaceInfo& r : careerRaces)
    {
        if (r.raceNameCrc == crc)
            return &r;
    }
    for (const CareerRaceInfo& r : challengeRaces)
    {
        if (r.raceNameCrc == crc)
            return &r;
    }
    return nullptr;
}

const MissionTimeInfo* CareerCatalog::FindMissionTimeByCrc(uint32_t crc) const
{
    for (const MissionTimeInfo& t : missionTimes)
    {
        if (t.raceNameCrc == crc)
            return &t;
    }
    return nullptr;
}

const MissionFuelInfo* CareerCatalog::FindMissionFuelByCrc(uint32_t crc) const
{
    for (const MissionFuelInfo& f : missionFuels)
    {
        if (f.raceNameCrc == crc)
            return &f;
    }
    return nullptr;
}

const MissionParamInfo* CareerCatalog::FindMissionParamByCrc(uint32_t crc) const
{
    for (const MissionParamInfo& p : missionParams)
    {
        if (p.raceNameCrc == crc)
            return &p;
    }
    return nullptr;
}

const MissionNeededVehicleInfo* CareerCatalog::FindMissionNeededVehicleByCrc(uint32_t crc) const
{
    for (const MissionNeededVehicleInfo& n : missionNeededVehicles)
    {
        if (n.raceNameCrc == crc)
            return &n;
    }
    return nullptr;
}

uint32_t CareerCatalog::CountOfflineTrophies() const
{
    uint32_t c = 0u;
    for (const TrophyInfo& t : trophies)
    {
        if (t.isOffline)
            ++c;
    }
    return c;
}

uint32_t CareerCatalog::CountRadarTrucks() const
{
    uint32_t c = 0u;
    for (const HubTrafficVehicleInfo& tv : hubTrafficVehicles)
    {
        if (tv.kind.compare(0u, 6u, "Radar_") == 0)
            ++c;
    }
    return c;
}

uint32_t CareerCatalog::CountMavericks() const
{
    uint32_t c = 0u;
    for (const HubTrafficVehicleInfo& tv : hubTrafficVehicles)
    {
        if (EqualsIgnoreCaseAscii(tv.kind, "Vehicle"))
            ++c;
    }
    return c;
}

bool DoesVehicleMatchMissionRequirement(const MissionNeededVehicleInfo& needed,
                                        const char* vehClass,
                                        const char* terrainType,
                                        const char* meshId)
{
    if (!needed.exactMeshId.empty())
    {
        if (!meshId || !meshId[0])
            return false;
        return EqualsIgnoreCaseAscii(needed.exactMeshId, meshId);
    }
    if (!SplitTokenMatches(needed.terrainFilter, terrainType))
        return false;
    if (!SplitTokenMatches(needed.classFilter, vehClass))
        return false;
    return true;
}

void SetHubCampRing(CareerCatalog* catalog, const char* hubName, const std::vector<Vec3f>& ring)
{
    if (!catalog || !hubName)
        return;
    const uint32_t crc = ConstZounaNameId(hubName);
    for (HubInfo& h : catalog->hubs)
        if (h.nameCrc == crc || EqualsIgnoreCaseAscii(h.name, hubName))
            h.campRing = ring;
}

void SetHubCampPosition(CareerCatalog* catalog, const char* hubName, const Vec3f& campPos)
{
    if (!catalog || !hubName || !hubName[0])
        return;
    const uint32_t crc = ConstZounaNameId(hubName);
    for (HubInfo& h : catalog->hubs)
    {
        if (h.nameCrc == crc || EqualsIgnoreCaseAscii(h.name, hubName))
        {
            h.campPos = campPos;
            h.hasCampPos = true;
            return;
        }
    }
}

uint32_t ParseHubInfosFromTscText(const char* text, size_t textLen, CareerCatalog* outCatalog)
{
    if (!text || textLen == 0u || !outCatalog)
        return 0u;

    uint32_t parsedCount = 0u;
    struct SurfaceType
    {
        uint32_t raceCrc, surface, vehicle;
    };
    std::vector<SurfaceType> surfaceTypes;
    std::vector<TscToken> toks;
    toks.reserve(16u);

    size_t pos = 0u;
    while (pos < textLen)
    {
        size_t end = pos;
        while (end < textLen && text[end] != '\n')
            ++end;

        TokenizeTscLine(text + pos, end - pos, &toks);
        pos = (end < textLen) ? (end + 1u) : textLen;
        if (toks.empty())
            continue;

        const std::string& cmd = toks[0].text;
        if (EqualsIgnoreCaseAscii(cmd, "SetHubTargetInfos") && toks.size() >= 6u)
        {
            HubInfo h;
            h.name = toks[1].text;
            h.nameCrc = ComputeNameCrc(h.name);
            ParseU32Token(toks[2].text, &h.index);
            ParseU32Token(toks[3].text, &h.uid);
            ParseU32Token(toks[4].text, &h.tier);
            ParseU32Token(toks[5].text, &h.starsOrFlag);
            if (toks.size() >= 7u)
                h.unlockRef = toks[6].text;
            if (h.index == 0u && EqualsIgnoreCaseAscii(h.name, "YellowStone"))
            {
                h.campPos = {kDefaultYellowStoneCampX, 0.0f, kDefaultYellowStoneCampZ};
                h.hasCampPos = true;
            }
            outCatalog->hubs.push_back(h);
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddHubCareerRaces") && toks.size() >= 4u)
        {
            CareerRaceInfo ri;
            ri.hubName = toks[1].text;
            ri.hubNameCrc = ComputeNameCrc(ri.hubName);
            ri.raceName = toks[2].text;
            ri.raceNameCrc = ComputeNameCrc(ri.raceName);
            // Retail schema: token 3 is localized titleTtId (15100..15171), NOT fuelReward!
            ParseU32Token(toks[3].text, &ri.titleTtId);
            if (toks.size() >= 5u)
                ri.unlockTag = toks[4].text;
            ri.isChallenge = false;
            outCatalog->careerRaces.push_back(ri);
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddHubCHallengeRaces") && toks.size() >= 4u)
        {
            CareerRaceInfo ri;
            ri.hubName = toks[1].text;
            ri.hubNameCrc = ComputeNameCrc(ri.hubName);
            ri.raceName = toks[2].text;
            ri.raceNameCrc = ComputeNameCrc(ri.raceName);
            // Retail schema: token 3 is titleTtId (3600+), token 4 is ruleDescTtId (6014..6022).
            ParseU32Token(toks[3].text, &ri.titleTtId);
            if (toks.size() >= 5u)
            {
                ParseU32Token(toks[4].text, &ri.ruleDescTtId);
                ri.param = ri.ruleDescTtId;
                ri.unlockTag = toks[4].text;
            }
            ri.isChallenge = true;
            outCatalog->challengeRaces.push_back(ri);
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddMissionSurfaceType") && toks.size() >= 4u)
        {
            const uint32_t crc = ComputeNameCrc(toks[1].text);
            uint32_t surface = 0u, vehicle = 0u;
            ParseU32Token(toks[2].text, &surface);
            ParseU32Token(toks[3].text, &vehicle);
            surfaceTypes.push_back({crc, surface, vehicle});
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddMissionTime") && toks.size() >= 5u)
        {
            MissionTimeInfo mt;
            mt.raceName = toks[1].text;
            mt.raceNameCrc = ComputeNameCrc(mt.raceName);
            ParseFloatStrict(toks[2].text, &mt.goldSec);
            ParseFloatStrict(toks[3].text, &mt.silverSec);
            ParseFloatStrict(toks[4].text, &mt.bronzeSec);
            if (toks.size() >= 6u)
                ParseFloatStrict(toks[5].text, &mt.extraSec);
            outCatalog->missionTimes.push_back(mt);
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddMissionFuel") && toks.size() >= 5u)
        {
            MissionFuelInfo mf;
            mf.raceName = toks[1].text;
            mf.raceNameCrc = ComputeNameCrc(mf.raceName);
            ParseU32Token(toks[2].text, &mf.goldFuel);
            ParseU32Token(toks[3].text, &mf.silverFuel);
            ParseU32Token(toks[4].text, &mf.bronzeFuel);
            outCatalog->missionFuels.push_back(mf);
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddMissionParam") && toks.size() >= 9u)
        {
            MissionParamInfo mp;
            mp.raceName = toks[1].text;
            mp.raceNameCrc = ComputeNameCrc(mp.raceName);
            ParseUnderscoreU32List(toks[2].text, &mp.aiVehicleIds);
            ParseFloatStrict(toks[3].text, &mp.startHour);
            ParseFloatStrict(toks[4].text, &mp.endHour);
            mp.weatherStr1 = toks[5].text;
            ParseFloatStrict(toks[6].text, &mp.weatherVal1);
            mp.weatherStr2 = toks[7].text;
            ParseFloatStrict(toks[8].text, &mp.weatherVal2);
            outCatalog->missionParams.push_back(mp);
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddMissionNeededVehicle") && toks.size() >= 5u)
        {
            MissionNeededVehicleInfo nv;
            nv.raceName = toks[1].text;
            nv.raceNameCrc = ComputeNameCrc(nv.raceName);
            if (!IsNoneToken(toks[2].text))
                nv.exactMeshId = toks[2].text;
            if (!IsNoneToken(toks[3].text))
                nv.terrainFilter = toks[3].text;
            if (!IsNoneToken(toks[4].text))
                nv.classFilter = toks[4].text;
            outCatalog->missionNeededVehicles.push_back(nv);
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddVehicleLivery") && toks.size() >= 6u)
        {
            // Retail: AddVehicleLivery <meshId> <slot> "<hub>" <text id> <ALWAYS|POI|CHEAT> <NONE|...> [<x> <z>]
            VehicleLiveryInfo vl;
            vl.meshId = toks[1].text;
            vl.meshIdCrc = ComputeNameCrc(vl.meshId);
            ParseU32Token(toks[2].text, &vl.slot);
            vl.hubName = toks[3].text;
            vl.hubNameCrc = ComputeNameCrc(vl.hubName);
            ParseU32Token(toks[4].text, &vl.titleTtId);
            vl.unlockTag = toks[5].text;
            vl.isPoi = EqualsIgnoreCaseAscii(vl.unlockTag, "POI");
            if (toks.size() >= 7u && EqualsIgnoreCaseAscii(vl.unlockTag, "CHEAT") && !IsNoneToken(toks[6].text))
                vl.code = toks[6].text;
            if (vl.isPoi && toks.size() >= 9u)
            {
                float px = 0.0f, pz = 0.0f;
                if (ParseFloatStrict(toks[7].text, &px) && ParseFloatStrict(toks[8].text, &pz))
                    vl.worldPos = {px, 0.0f, pz};
            }
            outCatalog->vehicleLiveries.push_back(vl);
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddPilotLivery") && toks.size() >= 5u)
        {
            PilotLiveryInfo pl;
            pl.partName = toks[1].text;
            ParseU32Token(toks[2].text, &pl.slot);
            ParseU32Token(toks[3].text, &pl.titleTtId);
            pl.unlockTag = toks[4].text;
            if (toks.size() >= 6u && !IsNoneToken(toks[5].text))
                pl.code = toks[5].text;
            outCatalog->pilotLiveries.push_back(pl);
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(cmd, "AddHubTrafficVehicle") && toks.size() >= 8u)
        {
            HubTrafficVehicleInfo tv;
            tv.hubName = toks[1].text;
            tv.hubNameCrc = ComputeNameCrc(tv.hubName);
            tv.kind = toks[2].text;
            tv.meshId = toks[3].text;
            ParseFloatStrict(toks[4].text, &tv.minX);
            ParseFloatStrict(toks[5].text, &tv.maxX);
            ParseFloatStrict(toks[6].text, &tv.minZ);
            ParseFloatStrict(toks[7].text, &tv.maxZ);
            if (toks.size() >= 9u)
                tv.triggerRaceName = toks[8].text;
            outCatalog->hubTrafficVehicles.push_back(tv);
            ++parsedCount;
        }
    }

    for (std::vector<CareerRaceInfo>* list : {&outCatalog->careerRaces, &outCatalog->challengeRaces})
        for (CareerRaceInfo& ri : *list)
            for (const SurfaceType& st : surfaceTypes)
                if (st.raceCrc == ri.raceNameCrc)
                {
                    ri.surfaceTtId = st.surface;
                    ri.vehicleTtId = st.vehicle;
                }

    // Backfill CareerRaceInfo::fuelReward from AddMissionFuel goldFuel now that both tables are parsed.
    for (CareerRaceInfo& ri : outCatalog->careerRaces)
    {
        if (const MissionFuelInfo* mf = outCatalog->FindMissionFuelByCrc(ri.raceNameCrc))
            ri.fuelReward = mf->goldFuel;
    }
    for (CareerRaceInfo& ri : outCatalog->challengeRaces)
    {
        if (const MissionFuelInfo* mf = outCatalog->FindMissionFuelByCrc(ri.raceNameCrc))
            ri.fuelReward = mf->goldFuel;
    }
    return parsedCount;
}

void ApplyMissionTimes(const CareerCatalog& catalog, std::vector<RaceCourse>* courses)
{
    for (RaceCourse& course : *courses)
        if (const MissionTimeInfo* times = catalog.FindMissionTimeByCrc(course.nameCrc))
        {
            course.missionTimeSec = times->goldSec;
            if (times->extraSec > 0.0f) // Not "NONE": the limit, whatever EMD_SetTimer said
                course.timeLimitSec = times->extraSec;
        }
}

bool ParseHubInfosFromVfs(platform::Vfs* vfs, CareerCatalog* outCatalog, const char* virtualPath)
{
    if (!vfs || !outCatalog || !virtualPath)
        return false;
    std::string text;
    if (!vfs->ReadFileText(virtualPath, &text))
        return false;
    return ParseHubInfosFromTscText(text.data(), text.size(), outCatalog) > 0u;
}

uint32_t ParsePoiFromTscText(const char* text, size_t textLen, CareerCatalog* outCatalog)
{
    if (!text || textLen == 0u || !outCatalog)
        return 0u;

    uint32_t parsedCount = 0u;
    std::vector<TscToken> toks;
    toks.reserve(12u);

    size_t pos = 0u;
    while (pos < textLen)
    {
        size_t end = pos;
        while (end < textLen && text[end] != '\n')
            ++end;

        TokenizeTscLine(text + pos, end - pos, &toks);
        pos = (end < textLen) ? (end + 1u) : textLen;
        if (toks.size() < 7u)
            continue;
        if (!EqualsIgnoreCaseAscii(toks[0].text, "AddTypePointOfInterest"))
            continue;

        PoiInfo poi;
        poi.type = toks[1].text;

        float f2 = 0.0f, f3 = 0.0f, f4 = 0.0f;
        const bool ok2 = ParseFloatStrict(toks[2].text, &f2);
        const bool ok3 = ParseFloatStrict(toks[3].text, &f3);
        const bool ok4 = ParseFloatStrict(toks[4].text, &f4);

        if (toks.size() >= 7u && !ok2 && ok3 && ok4)
        {
            // Fallback tolerant layout if id is non-numeric
            poi.pos = {f3, 0.0f, f4};
            poi.name = toks[5].text;
            poi.hubName = toks[6].text;
        }
        else if (toks.size() >= 7u && ok2 && ok3 && ok4)
        {
            // Distinguish retail 6-arg ("<type>" <id> <x> <z> "<name>" "<hub>") from 3D (x, y, z)
            if (!toks[5].quoted && toks.size() >= 8u)
            {
                // Possible 7-arg variant: "<type>" <x> <y> <z> "<hub>" "<name>"
                poi.pos = {f2, f3, f4};
                poi.hubName = toks[5].text;
                poi.name = toks[6].text;
            }
            else if (toks.size() >= 7u && toks[5].quoted && toks[6].quoted)
            {
                // Retail format in GameTsc/Story/poi.tsc:
                // AddTypePointOfInterest "Teleport" 127 -58433 -35988 "YellowStone_Teleport_1" "YellowStone"
                poi.id = static_cast<uint32_t>(std::max(0.0f, f2));
                poi.pos = {f3, 0.0f, f4};
                poi.name = toks[5].text;
                poi.hubName = toks[6].text;
            }
            else
            {
                poi.id = static_cast<uint32_t>(std::max(0.0f, f2));
                poi.pos = {f3, 0.0f, f4};
                poi.name = toks[5].text;
                poi.hubName = toks[6].text;
            }
        }
        else
        {
            continue;
        }

        poi.hubNameCrc = ComputeNameCrc(poi.hubName);
        outCatalog->pois.push_back(poi);
        ++parsedCount;
    }
    return parsedCount;
}

bool ParsePoiFromVfs(platform::Vfs* vfs, CareerCatalog* outCatalog, const char* virtualPath)
{
    if (!vfs || !outCatalog || !virtualPath)
        return false;
    std::string text;
    if (!vfs->ReadFileText(virtualPath, &text))
        return false;
    return ParsePoiFromTscText(text.data(), text.size(), outCatalog) > 0u;
}

uint32_t ParseTrophiesFromTscText(const char* text, size_t textLen, CareerCatalog* outCatalog)
{
    if (!text || textLen == 0u || !outCatalog)
        return 0u;

    uint32_t parsedCount = 0u;
    std::vector<TscToken> toks;
    toks.reserve(10u);

    size_t pos = 0u;
    while (pos < textLen)
    {
        size_t end = pos;
        while (end < textLen && text[end] != '\n')
            ++end;

        TokenizeTscLine(text + pos, end - pos, &toks);
        pos = (end < textLen) ? (end + 1u) : textLen;
        if (toks.empty())
            continue;

        if (EqualsIgnoreCaseAscii(toks[0].text, "AddNewTROPHY") && toks.size() >= 6u)
        {
            // Retail: AddNewTROPHY <id> <Bronze|Silver|Gold> <score> <Show|Hide> <isOffline> <enabled>
            TrophyInfo t;
            ParseU32Token(toks[1].text, &t.id);
            t.grade = toks[2].text;
            ParseU32Token(toks[3].text, &t.gamerScore);
            t.hidden = EqualsIgnoreCaseAscii(toks[4].text, "Hide");
            t.isOffline = EqualsIgnoreCaseAscii(toks[5].text, "TRUE");
            outCatalog->trophies.push_back(t);
            ++parsedCount;
        }
        else if (EqualsIgnoreCaseAscii(toks[0].text, "AddConditionTROPHY") && toks.size() >= 5u)
        {
            // Retail: AddConditionTROPHY <id> <action> <target> "<arg1>" "<arg2>"
            uint32_t id = 0u;
            ParseU32Token(toks[1].text, &id);
            for (TrophyInfo& t : outCatalog->trophies)
            {
                if (t.id == id)
                {
                    t.action = toks[2].text;
                    t.target = toks[3].text;
                    t.arg1 = toks[4].text;
                    if (toks.size() >= 6u)
                        t.arg2 = toks[5].text;
                    break;
                }
            }
        }
    }
    return parsedCount;
}

bool ParseTrophiesFromVfs(platform::Vfs* vfs, CareerCatalog* outCatalog, const char* virtualPath)
{
    if (!vfs || !outCatalog || !virtualPath)
        return false;
    std::string text;
    if (!vfs->ReadFileText(virtualPath, &text))
        return false;
    return ParseTrophiesFromTscText(text.data(), text.size(), outCatalog) > 0u;
}

// ---------------------------------------------------------------------------------------------------------
// 2. Unified PlayableEventList Builder
// ---------------------------------------------------------------------------------------------------------

const char* GetEventDisplayTitle(const PlayableEvent& ev, const TrTextCatalog* trText)
{
    if (trText && ev.titleTtId != 0u)
    {
        const char* loc = trText->GetText(ev.titleTtId, nullptr);
        if (loc && loc[0] != '\0')
            return loc;
    }
    return ev.idName.c_str();
}

void BuildPlayableEventList(const CareerCatalog& career,
                            const std::vector<RaceCourse>& usa1Courses,
                            const std::vector<RaceCourse>& emdCourses,
                            std::vector<PlayableEvent>* outEvents)
{
    if (!outEvents)
        return;
    outEvents->clear();

    // Entry 0: Default showcase CHALGE1 Highway road race
    {
        PlayableEvent ev;
        ev.idName = "CHALGE1 HIGHWAY";
        ev.hubName = "CHALGE1";
        ev.nameCrc = ComputeNameCrc(ev.idName);
        ev.worldKind = PlayableWorldKind::Chalge1;
        ev.mode = PlayableEventMode::RoadRace;
        ev.sourceCourseIndex = -1;
        ev.goldSec = 45.0f;
        ev.silverSec = 60.0f;
        ev.bronzeSec = 80.0f;
        ev.fuelReward = 1500u;
        outEvents->push_back(ev);
    }

    // Free-ride continent hubs: emit ALL 19 hub Camp entries when career.hubs is populated,
    // or keep the 3 legacy presets when called with an empty hub catalog.
    if (!career.hubs.empty())
    {
        for (size_t hi = 0u; hi < career.hubs.size(); ++hi)
        {
            const HubInfo& h = career.hubs[hi];
            PlayableEvent ev;
            ev.idName = "CAMP " + h.name;
            ev.hubName = h.name;
            ev.nameCrc = ComputeNameCrc(ev.idName);
            ev.titleTtId = (h.uid >= 1071u && h.uid <= 1089u) ? h.uid : 0u;
            ev.worldKind = PlayableWorldKind::Usa1Continent;
            ev.mode = PlayableEventMode::FreeRideHub;
            if (h.hasCampPos)
            {
                ev.spawnPos = h.campPos;
            }
            else
            {
                double sx = 0.0, sz = 0.0;
                uint32_t np = 0u;
                for (const PoiInfo& poi : career.pois)
                {
                    if ((poi.hubNameCrc == h.nameCrc || EqualsIgnoreCaseAscii(poi.hubName, h.name.c_str())) &&
                        EqualsIgnoreCaseAscii(poi.type, "Teleport"))
                    {
                        sx += static_cast<double>(poi.pos.x);
                        sz += static_cast<double>(poi.pos.z);
                        ++np;
                    }
                }
                if (np > 0u)
                    ev.spawnPos = {static_cast<float>(sx / np), 0.0f, static_cast<float>(sz / np)};
                else if (hi == 0u)
                    ev.spawnPos = {kDefaultYellowStoneCampX, 0.0f, kDefaultYellowStoneCampZ};
            }
            ev.sourceCourseIndex = -1;
            ev.fuelReward = 1000u;
            outEvents->push_back(ev);
        }
    }
    else
    {
        struct HubPreset { const char* id; const char* hub; float x; float z; };
        const HubPreset kPresets[3] = {
            {"USA1 SALT LAKE",     "Salt Lake",     50824.1f, -55384.3f},
            {"USA1 BOYSEN CANYON", "Boysen Canyon", 46038.2f,  -6096.6f},
            {"USA1 YELLOWSTONE",   "YellowStone",  kDefaultYellowStoneCampX, kDefaultYellowStoneCampZ},
        };
        for (const HubPreset& p : kPresets)
        {
            PlayableEvent ev;
            ev.idName = p.id;
            ev.hubName = p.hub;
            ev.nameCrc = ComputeNameCrc(ev.idName);
            ev.worldKind = PlayableWorldKind::Usa1Continent;
            ev.mode = PlayableEventMode::FreeRideHub;
            ev.spawnPos = {p.x, 0.0f, p.z};
            ev.sourceCourseIndex = -1;
            ev.fuelReward = 1000u;
            outEvents->push_back(ev);
        }
    }

    // All USA1 MISSION_COURSE entries
    for (size_t i = 0; i < usa1Courses.size(); ++i)
    {
        PlayableEvent ev;
        ev.worldKind = PlayableWorldKind::Usa1Continent;
        ev.mode = PlayableEventMode::Usa1MissionCourse;
        ev.sourceCourseIndex = static_cast<int32_t>(i);
        PopulateEventFromCareerAndCourse(&ev, career, usa1Courses[i]);
        outEvents->push_back(ev);
    }

    // ALL EMD career courses (uncapped — all 72 retail Career Races!)
    outEvents->reserve(outEvents->size() + emdCourses.size());
    for (size_t i = 0; i < emdCourses.size(); ++i)
    {
        PlayableEvent ev;
        ev.worldKind = PlayableWorldKind::Usa1Continent;
        ev.mode = PlayableEventMode::EmdCareerRace;
        ev.sourceCourseIndex = static_cast<int32_t>(i);
        PopulateEventFromCareerAndCourse(&ev, career, emdCourses[i]);
        outEvents->push_back(ev);
    }
}

void BuildPlayableEventListWithChallenges(const CareerCatalog& career,
                                          const std::vector<RaceCourse>& usa1Courses,
                                          const std::vector<RaceCourse>& emdCareerCourses,
                                          const std::vector<RaceCourse>& emdChallengeCourses,
                                          std::vector<PlayableEvent>* outEvents)
{
    if (!outEvents)
        return;
    BuildPlayableEventList(career, usa1Courses, emdCareerCourses, outEvents);

    outEvents->reserve(outEvents->size() + emdChallengeCourses.size());
    for (size_t i = 0; i < emdChallengeCourses.size(); ++i)
    {
        PlayableEvent ev;
        ev.worldKind = PlayableWorldKind::Usa1Continent;
        ev.mode = PlayableEventMode::EmdChallengeRace;
        ev.isChallenge = true;
        ev.sourceCourseIndex = static_cast<int32_t>(i);
        PopulateEventFromCareerAndCourse(&ev, career, emdChallengeCourses[i]);
        ev.isChallenge = true;
        ev.ruleMode = ClassifyCourseRuleMode(emdChallengeCourses[i]);
        outEvents->push_back(ev);
    }
}

// ---------------------------------------------------------------------------------------------------------
// 2b. StuntHUD (0x009AC16C) — Live Jump, Wheelie, Drift & High-Speed Stunt Tracker
// ---------------------------------------------------------------------------------------------------------

void InitStuntTracker(StuntTracker* st)
{
    if (!st)
        return;
    *st = StuntTracker();
}

void StepStuntTracker(StuntTracker* st, const VehicleState& veh, float dt)
{
    if (!st)
        return;
    const float safeDt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;

    if (st->highSpeedCooldownSec > 0.0f)
        st->highSpeedCooldownSec = std::max(0.0f, st->highSpeedCooldownSec - safeDt);

    if (safeDt <= 0.0f)
        return;

    const float horizSpeed = std::sqrt(veh.velocity.x * veh.velocity.x + veh.velocity.z * veh.velocity.z);
    const float clearance = veh.position.y - veh.groundY;
    const bool anyWheelGrounded =
        veh.wheelGrounded[0] || veh.wheelGrounded[1] || veh.wheelGrounded[2] || veh.wheelGrounded[3];
    const bool airborne = (!anyWheelGrounded) || (clearance > 0.30f);
    auto emitStunt = [&](float boostBonus) {
        ++st->totalStuntsCompleted;
        st->boostRechargeBonusSec += boostBonus;
    };

    // No stunt pays fuel: nothing in FUEL.exe writes the profile's fuel for one.

    // 1. Airborne / Jump (0x004C8450)
    if (airborne)
    {
        if (!st->isAirborne)
        {
            st->isAirborne = true;
            st->currentAirTimeSec = 0.0f;
            st->currentJumpDistMeters = 0.0f;
            st->currentJumpClimbMeters = 0.0f;
            st->currentMaxClearanceMeters = std::max(0.0f, clearance);
            st->jumpStartY = veh.position.y;
        }
        st->currentAirTimeSec += safeDt;
        st->currentJumpDistMeters += horizSpeed * safeDt;
        st->currentJumpClimbMeters = std::max(st->currentJumpClimbMeters, veh.position.y - st->jumpStartY);
        st->currentMaxClearanceMeters = std::max(st->currentMaxClearanceMeters, clearance);
    }
    else if (st->isAirborne)
    {
        const float air = st->currentAirTimeSec;
        const float dist = st->currentJumpDistMeters;
        const bool upright = (veh.up.y >= 0.45f);
        if (upright && (air >= 0.32f || dist >= 6.0f))
        {
            ++st->totalJumpsCompleted;
            if (dist > st->longestJumpMeters)
                st->longestJumpMeters = dist;
            if (air > st->maxAirTimeSec)
                st->maxAirTimeSec = air;

            emitStunt(dist >= 45.0f || air >= 1.50f ? 1.5f : (dist >= 18.0f || air >= 0.80f ? 1.0f : 0.5f));
        }
        st->isAirborne = false;
        st->currentAirTimeSec = 0.0f;
        st->currentJumpDistMeters = 0.0f;
        st->currentJumpClimbMeters = 0.0f;
        st->currentMaxClearanceMeters = 0.0f;
    }

    // 2. Wheelie (0x004C8590)
    const bool wheelieNow = (!airborne) &&
                            (!veh.wheelGrounded[0] && !veh.wheelGrounded[1]) &&
                            (veh.wheelGrounded[2] || veh.wheelGrounded[3]) &&
                            (veh.speedKmh >= 25.0f);
    if (wheelieNow)
    {
        st->isWheelie = true;
        st->currentWheelieSec += safeDt;
        st->currentWheelieMeters += horizSpeed * safeDt;
    }
    else if (st->isWheelie)
    {
        if (st->currentWheelieSec >= 0.70f && st->currentWheelieMeters >= 10.0f)
        {
            emitStunt(0.6f);
        }
        st->isWheelie = false;
        st->currentWheelieSec = 0.0f;
        st->currentWheelieMeters = 0.0f;
    }

    // 3. Drift (0x004C8650)
    bool driftNow = false;
    if (!airborne && veh.speedKmh >= 42.0f && horizSpeed > 1.0f)
    {
        const float ux = veh.velocity.x / horizSpeed;
        const float uz = veh.velocity.z / horizSpeed;
        const float latSlip = std::fabs(ux * veh.left.x + uz * veh.left.z);
        driftNow = (latSlip >= 0.30f);
    }
    if (driftNow)
    {
        st->isDrifting = true;
        st->currentDriftSec += safeDt;
        st->currentDriftMeters += horizSpeed * safeDt;
    }
    else if (st->isDrifting)
    {
        if (st->currentDriftSec >= 0.65f && st->currentDriftMeters >= 12.0f)
        {
            emitStunt(0.7f);
        }
        st->isDrifting = false;
        st->currentDriftSec = 0.0f;
        st->currentDriftMeters = 0.0f;
    }

    // 4. High Speed (0x004C7560)
    if (!airborne && veh.speedKmh >= 135.0f && st->highSpeedCooldownSec <= 0.0f)
    {
        st->highSpeedHoldSec += safeDt;
        if (st->highSpeedHoldSec >= 1.0f)
        {
            emitStunt(0.8f);
            st->highSpeedHoldSec = 0.0f;
            st->highSpeedCooldownSec = 12.0f;
        }
    }
    else if (airborne || veh.speedKmh < 135.0f)
    {
        st->highSpeedHoldSec = 0.0f;
    }
}

// ---------------------------------------------------------------------------------------------------------
// 3. Binary Save-Game Persistence ('FSV1' v3 with v1/v2 migration) & 216-Star Campaign Progression
// ---------------------------------------------------------------------------------------------------------

uint32_t PlayerProfileSave::CountDiscoveredVistas() const
{
    return PopCount64(discoveredVistasMask[0]) + PopCount64(discoveredVistasMask[1]);
}

uint32_t PlayerProfileSave::CountDiscoveredRadars() const
{
    return PopCount64(discoveredRadarsMask);
}

uint32_t PlayerProfileSave::CountDiscoveredMavericks() const
{
    return PopCount32(discoveredMavericksMask);
}

uint32_t PlayerProfileSave::CountSavedCustomRaces() const
{
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < kMaxSavedCustomRaces; ++i)
    {
        if (customRaces[i].used != 0u)
            ++count;
    }
    return count;
}

int32_t PlayerProfileSave::FindFirstFreeCustomRaceSlot() const
{
    for (uint32_t i = 0u; i < kMaxSavedCustomRaces; ++i)
    {
        if (customRaces[i].used == 0u)
            return static_cast<int32_t>(i);
    }
    return -1;
}

bool PlayerProfileSave::SaveCustomRaceSlot(uint32_t slotIdx, const CustomRaceSlotSave& slot)
{
    if (slotIdx >= kMaxSavedCustomRaces)
        return false;
    CustomRaceSlotSave sanitized = slot;
    sanitized.used = 1u;
    if (sanitized.aiCount > 7u)
        sanitized.aiCount = 7u;
    if (sanitized.hourOfDay > 23u)
        sanitized.hourOfDay = static_cast<uint8_t>(sanitized.hourOfDay % 24u);
    if (sanitized.checkpointCount > kMaxCustomRaceWaypoints)
        sanitized.checkpointCount = static_cast<uint8_t>(kMaxCustomRaceWaypoints);
    if (sanitized.lapCount < 1u)
        sanitized.lapCount = 1u;
    else if (sanitized.lapCount > 5u)
        sanitized.lapCount = 5u;
    sanitized.name[sizeof(sanitized.name) - 1u] = '\0';
    if (sanitized.name[0] == '\0')
        std::snprintf(sanitized.name, sizeof(sanitized.name), "EDITED RACE %02u", static_cast<unsigned>(slotIdx + 1u));
    customRaces[slotIdx] = sanitized;
    return true;
}

bool PlayerProfileSave::DeleteCustomRaceSlot(uint32_t slotIdx)
{
    if (slotIdx >= kMaxSavedCustomRaces)
        return false;
    customRaces[slotIdx] = CustomRaceSlotSave();
    return true;
}

namespace
{
std::atomic<bool> g_savesHeld{false}, g_saveWaits{false};
}

void HoldProfileSaves(bool hold) { g_savesHeld = hold; }
bool ProfileSavesHeld() { return g_savesHeld; }
bool ProfileSaveWaits() { return g_saveWaits; }

// The file of a profile. False: nothing may be written now.
static bool MakeProfileFile(const char* filePath, const PlayerProfileSave& profile, std::vector<uint8_t>* out)
{
    if (g_savesHeld)
    {
        g_saveWaits = true;
        return false;
    }
    g_saveWaits = false;
    if (!filePath || !filePath[0])
        return false;
    if (profile.records.size() > kProfileMaxRecords)
        return false;

    const uint32_t recCount = static_cast<uint32_t>(profile.records.size());
    const uint32_t payloadSize = kProfileFixedPayloadBytesV7 + recCount * kProfileRecordBytes;
    std::vector<uint8_t>& buf = *out;
    buf.assign(kProfileHeaderBytes + payloadSize, 0u);

    uint8_t* p = buf.data() + kProfileHeaderBytes;
    WriteU32LE(p + 0,  profile.totalFuel);
    WriteU32LE(p + 4,  profile.totalStars);
    WriteF32LE(p + 8,  profile.totalDistanceMeters);
    WriteU32LE(p + 12, profile.selectedVehicleIdx);
    WriteU32LE(p + 16, profile.selectedEventIdx);
    p[20] = profile.selectedWeatherIdx;
    p[21] = 0u;
    p[22] = 0u;
    p[23] = 0u;
    WriteF32LE(p + 24, profile.preferredHour);

    // Stage E9c v2 extension block (40 bytes)
    uint8_t* ext = p + kProfileFixedPayloadBytes;
    WriteU64LE(ext + 0, profile.purchasedVehiclesMask);
    ext[8]  = profile.driverOutfit.helmetVariant;
    ext[9]  = profile.driverOutfit.torsoVariant;
    ext[10] = profile.driverOutfit.legsVariant;
    ext[11] = profile.driverOutfit.suitColorIdx;
    uint8_t optFlags = 0u;
    if (profile.options.useMph)              optFlags |= 0x01u;
    if (profile.options.hdrBloomEnabled)     optFlags |= 0x02u;
    if (profile.options.navigator3dEnabled)  optFlags |= 0x04u;
    if (profile.options.showControlsCard)    optFlags |= 0x08u;
    // 0x10 is reserved and written as 0: older saves may have it set (a removed option), so do not give it a new meaning.
    // Bits 5-6: 1 Quality, 3 Performance. 0 and 2 are of older saves: Performance as nobody chose it, and Original.
    optFlags |= profile.options.performance ? 0x60u : 0x20u;
    // Two bits: this one alone is Procedural (once "on"), with the one in ext[17] All, that one alone the files of the player.
    if (profile.options.musicChoice == MusicChoice::Procedural || profile.options.musicChoice == MusicChoice::All) optFlags |= 0x80u;
    ext[12] = optFlags;
    ext[13] = profile.options.musicVolumePct;
    ext[14] = profile.options.sfxVolumePct;
    ext[15] = profile.options.voiceVolumePct;
    ext[16] = static_cast<uint8_t>(profile.options.cameraDistance);
    // 0 in older saves, so the bits stand for what differs from the start values.
    const GameOptionsState& o = profile.options;
    ext[17] = static_cast<uint8_t>((o.raceInfo ? 0u : 0x01u) | (o.rankingInfo ? 0u : 0x02u) | (o.speedMeter ? 0u : 0x04u) |
                                   (o.invertCameraX ? 0x08u : 0u) | (o.invertCameraY ? 0x10u : 0u) | (o.vibration ? 0u : 0x20u) | (o.navigatorShown ? 0u : 0x40u) |
                                   (o.musicChoice == MusicChoice::All || o.musicChoice == MusicChoice::Mine ? 0x80u : 0u)); // Older builds do not look at it
    ext[18] = o.brightness == 1.0f ? 0u : static_cast<uint8_t>(1.5f + std::min(std::max((o.brightness - 0.5f) / 1.5f, 0.0f), 1.0f) * 250.0f);
    ext[19] = profile.bonusCodes;
    WriteU32LE(ext + 20, profile.selectedLiveryIdx);
    WriteU32LE(ext + 24, profile.selectedColorIdx);
    WriteU32LE(ext + 28, profile.totalStuntsCompleted);
    WriteF32LE(ext + 32, profile.longestJumpMeters);
    WriteF32LE(ext + 36, profile.maxAirTimeSec);

    // Stage R1c v3 extension block (104 bytes)
    uint8_t* ext3 = p + kProfileFixedPayloadBytesV2;
    WriteU64LE(ext3 + 0, profile.ownedVehiclesMaskHi);
    WriteU32LE(ext3 + 8, profile.visitedHubsMask);
    WriteU64LE(ext3 + 12, profile.discoveredHeliportsMask[0]);
    WriteU64LE(ext3 + 20, profile.discoveredHeliportsMask[1]);
    WriteU64LE(ext3 + 28, profile.discoveredHeliportsMask[2]);
    WriteU64LE(ext3 + 36, profile.discoveredVistasMask[0]);
    WriteU64LE(ext3 + 44, profile.discoveredVistasMask[1]);
    WriteU64LE(ext3 + 52, profile.discoveredLiveriesMask[0]);
    WriteU64LE(ext3 + 60, profile.discoveredLiveriesMask[1]);
    WriteU64LE(ext3 + 68, profile.discoveredLiveriesMask[2]);
    WriteU64LE(ext3 + 76, profile.discoveredLiveriesMask[3]);
    WriteU64LE(ext3 + 84, profile.discoveredRadarsMask);
    WriteU32LE(ext3 + 92, profile.discoveredMavericksMask);
    WriteU64LE(ext3 + 96, profile.unlockedTrophiesMask);

    // Stage R2b v4 extension block (32 + 10 slots; 288 bytes each since v7)
    uint8_t* ext4 = p + kProfileFixedPayloadBytesV3;
    WriteU64LE(ext4 + 0,  kDrumCountMark);
    WriteU64LE(ext4 + 8,  profile.fuelDrumsCollected);
    WriteU64LE(ext4 + 16, 0u);
    WriteU64LE(ext4 + 24, 0u);
    uint8_t* sp = ext4 + 32u;
    for (uint32_t i = 0u; i < kMaxSavedCustomRaces; ++i)
    {
        const CustomRaceSlotSave& sl = profile.customRaces[i];
        sp[0] = sl.used ? 1u : 0u;
        sp[1] = sl.zoneIdx;
        sp[2] = sl.ruleMode;
        sp[3] = std::min<uint8_t>(7u, sl.aiCount);
        sp[4] = sl.weatherIdx;
        sp[5] = static_cast<uint8_t>(sl.hourOfDay % 24u);
        sp[6] = std::min<uint8_t>(static_cast<uint8_t>(kMaxCustomRaceWaypoints), sl.checkpointCount);
        sp[7] = std::max<uint8_t>(1u, std::min<uint8_t>(5u, sl.lapCount));
        uint8_t* wp = sp + 8u;
        for (uint32_t w = 0u; w < kMaxCustomRaceWaypoints; ++w)
        {
            WriteF32LE(wp + w * 8u + 0u, sl.waypointsXZ[w][0]);
            WriteF32LE(wp + w * 8u + 4u, sl.waypointsXZ[w][1]);
        }
        std::memcpy(sp + kCustomRaceSlotBytes - sizeof(sl.name), sl.name, sizeof(sl.name));
        sp[kCustomRaceSlotBytes - 1u] = '\0';
        sp += kCustomRaceSlotBytes;
    }

    uint8_t* ext5 = p + kProfileFixedPayloadBytesV4 + kProfileV7SlotGrowth;
    for (uint32_t i = 0u; i < 4u; ++i)
        WriteU64LE(ext5 + i * 8u, profile.knownChallengesMask[i]);
    std::memcpy(ext5 + 32u, profile.vehicleLivery, 128u);
    std::memcpy(ext5 + 160u, profile.vehiclePaint, 128u);
    std::memcpy(ext5 + 288u, profile.driverLivery, 3u);
    ext5[291] = profile.driverSkin;
    WriteProfileStats(profile.stats, p + kProfileFixedPayloadBytesV5 + kProfileV7SlotGrowth);
    uint8_t* ext7 = p + kProfileFixedPayloadBytesV6 + kProfileV7SlotGrowth;
    WriteU32LE(ext7, profile.tutorialsSeen);
    for (uint32_t i = 0u; i < 2u; ++i)
        WriteU64LE(ext7 + 4u + i * 8u, profile.spottedVistasMask[i]);
    for (uint32_t i = 0u; i < 4u; ++i)
        WriteU64LE(ext7 + 20u + i * 8u, profile.spottedLiveriesMask[i]);
    ext7[4u + kProfileSpottedBytes] = profile.options.mineVolume;
    std::memcpy(ext7 + 4u + kProfileSpottedBytes + kProfileMusicBytes, profile.reserve, sizeof(profile.reserve));

    uint8_t* rp = p + kProfileFixedPayloadBytesV7;
    for (uint32_t i = 0; i < recCount; ++i)
    {
        const CourseRecordSave& rec = profile.records[i];
        WriteU32LE(rp + 0, rec.courseCrc);
        WriteF32LE(rp + 4, rec.bestTimeSec);
        rp[8] = rec.medal;
        rp[9] = rec.completions;
        rp[10] = rec.careerStarsEarned;
        rp[11] = rec.pad0;
        rp += kProfileRecordBytes;
    }

    const uint32_t payloadCrc = ComputeRawCrc32(buf.data() + kProfileHeaderBytes, payloadSize);

    uint8_t* h = buf.data();
    WriteU32LE(h + 0,  kProfileSaveMagic);
    WriteU32LE(h + 4,  kProfileSaveVersionV7);
    WriteU32LE(h + 8,  recCount);
    WriteU32LE(h + 12, payloadCrc);
    WriteU32LE(h + 16, payloadSize);
    WriteU32LE(h + 20, 0u);
    WriteU32LE(h + 24, 0u);
    WriteU32LE(h + 28, 0u);

    return true;
}

static bool LoadProfileFile(const char* filePath, PlayerProfileSave* outProfile);

static bool IsWholeProfile(const std::string& path)
{
    const auto read = std::make_unique<PlayerProfileSave>(); // not on the save thread's small stack
    return LoadProfileFile(path.c_str(), read.get());
}

// A save is written to ".new" and flushed, the one before is renamed to ".bak", then ".new" to the save's name. Cut off at
// any point (the game closed, the battery empty), the newest whole save is the file of that name or, without a whole one
// there, ".new": the next reading or writing puts that in its place.
static bool WriteProfileFile(const std::string& path, const std::vector<uint8_t>& buf, uint32_t* flushMicros)
{
    const std::string fresh = path + ".new";
    bool there = FileExists(path);
    bool whole = there && IsWholeProfile(path);
    if (!whole && IsWholeProfile(fresh)) // before ".new" is written over
    {
        if (!MoveFile(fresh, path))
            return false;
        there = whole = true;
    }
    if (!WriteAllBytesToFile(fresh.c_str(), buf.data(), buf.size(), flushMicros))
        return false;
    // A broken one never takes the place of a whole ".bak" (MoveFile below removes it).
    if (whole && !MoveFile(path, path + ".bak"))
        return false;
    return MoveFile(fresh, path);
}

namespace
{
// Writes the file and says on the console what it cost. `thread`: "save" or "game".
bool WriteTimed(const std::string& path, const std::vector<uint8_t>& bytes, const char* thread)
{
    const uint64_t start = platform::GetProcessTimeMicros();
    uint32_t flush = 0u;
    const bool ok = WriteProfileFile(path, bytes, &flush);
    if (!ok)
        SaveLog("[fuelgx] FAIL the profile was not saved\n");
#ifdef __vita__
    sceClibPrintf("[fuelgx] SAVE %s thread=%s bytes=%u ms=%u flush=%u ok=%d\n", path.c_str() + path.find_last_of('/') + 1u,
                  thread, static_cast<unsigned>(bytes.size()),
                  static_cast<unsigned>((platform::GetProcessTimeMicros() - start + 500u) / 1000u),
                  static_cast<unsigned>((flush + 500u) / 1000u), ok ? 1 : 0);
#else
    (void)thread, (void)start;
#endif
    return ok;
}

// The save that is written while the game goes on, and at most one waiting behind it: a newer one takes the place of the
// one waiting, so the game never waits for the card and the newest is always the one on it in the end.
struct LateSave
{
    std::atomic<bool> busy{false}; // set and cleared under the lock
    bool queued = false;           // under the lock, as are path and bytes
    std::string path;
    std::vector<uint8_t> bytes;
    std::atomic<uint32_t> micros{0u};
#ifdef __vita__
    SceUID thread = -1, wake = -1, lock = -1; // made once
    void Lock() { sceKernelWaitSema(lock, 1, nullptr); }
    void Unlock() { sceKernelSignalSema(lock, 1); }
#else
    std::thread thread;
    std::mutex lock; // the tests on the computer only
    void Lock() { lock.lock(); }
    void Unlock() { lock.unlock(); }
#endif

    void Drain(const char* on)
    {
        for (;;)
        {
            std::string to;
            std::vector<uint8_t> file;
            Lock();
            if (!queued)
            {
                busy = false;
                Unlock();
                return;
            }
            to.swap(path);
            file.swap(bytes);
            queued = false;
            Unlock();
            const uint64_t start = platform::GetProcessTimeMicros();
            WriteTimed(to, file, on);
            micros = std::max<uint32_t>(1u, static_cast<uint32_t>(platform::GetProcessTimeMicros() - start));
        }
    }
};
LateSave g_late;

#ifdef __vita__
int LateSaveMain(SceSize, void*)
{
    while (sceKernelWaitSema(g_late.wake, 1, nullptr) >= 0)
        g_late.Drain("save");
    return 0;
}
#endif
} // namespace

void PrepareLateSave()
{
#ifdef __vita__
    if (g_late.thread >= 0)
        return;
    if (g_late.lock < 0)
        g_late.lock = sceKernelCreateSema("fuelgx_save_lock", 0, 1, 1, nullptr);
    if (g_late.wake < 0)
        g_late.wake = sceKernelCreateSema("fuelgx_save_wake", 0, 0, 1, nullptr);
    if (g_late.wake < 0 || g_late.lock < 0)
        return;
    // Below the game's thread: it runs while that one waits for the display.
    g_late.thread = sceKernelCreateThread("fuelgx_save", LateSaveMain, sceKernelGetThreadCurrentPriority() + 6, 32 * 1024, 0,
                                          SCE_KERNEL_CPU_MASK_USER_ALL, nullptr);
    if (g_late.thread >= 0 && sceKernelStartThread(g_late.thread, 0, nullptr) < 0)
    {
        sceKernelDeleteThread(g_late.thread);
        g_late.thread = -1;
    }
#endif
}

void FinishProfileSave()
{
#ifdef __vita__
    while (g_late.busy)
        sceKernelDelayThread(500u); // lets the lower thread run
#else
    if (g_late.thread.joinable())
        g_late.thread.join();
#endif
}

uint32_t LateProfileSaveMicros() { return g_late.micros; }

#ifndef __vita__
void CutSaveAfterForTest(int steps)
{
    FinishProfileSave();
    g_saveSteps = steps;
}
#endif

bool SavePlayerProfileToFile(const char* filePath, const PlayerProfileSave& profile)
{
    std::vector<uint8_t> file;
    if (!MakeProfileFile(filePath, profile, &file))
        return false;
    FinishProfileSave();
    return WriteTimed(filePath, file, "game");
}

bool SavePlayerProfileLater(const char* filePath, const PlayerProfileSave& profile)
{
    std::vector<uint8_t> file;
    if (!MakeProfileFile(filePath, profile, &file))
        return false;
    PrepareLateSave();
#ifdef __vita__
    if (g_late.thread < 0) // no thread: at once
        return WriteTimed(filePath, file, "game");
#endif
    g_late.Lock();
    if (g_late.queued && g_late.path != filePath) // another file waits: that one first
    {
        g_late.Unlock();
        FinishProfileSave();
        g_late.Lock();
    }
    g_late.path = filePath;
    g_late.bytes.swap(file);
    g_late.queued = true;
    g_late.micros = 0u;
    const bool idle = !g_late.busy;
    g_late.busy = true;
    g_late.Unlock();
    if (idle)
    {
#ifdef __vita__
        sceKernelSignalSema(g_late.wake, 1);
#else
        FinishProfileSave();
        g_late.thread = std::thread([] { g_late.Drain("save"); });
#endif
    }
    return true;
}

static bool LoadProfileFile(const char* filePath, PlayerProfileSave* outProfile)
{
    if (!filePath || !filePath[0] || !outProfile)
        return false;

    std::vector<uint8_t> buf;
    if (!ReadAllBytesFromFile(filePath, &buf))
        return false;
    if (buf.size() < kProfileHeaderBytes + kProfileFixedPayloadBytes)
        return false;

    const uint8_t* h = buf.data();
    const uint32_t magic       = ReadU32LE(h + 0);
    const uint32_t version     = ReadU32LE(h + 4);
    const uint32_t recCount    = ReadU32LE(h + 8);
    const uint32_t expectedCrc = ReadU32LE(h + 12);
    const uint32_t payloadSize = ReadU32LE(h + 16);

    if (magic != kProfileSaveMagic)
        return false;
    if (version != kProfileSaveVersion && version != kProfileSaveVersionV2 &&
        version != kProfileSaveVersionV3 && version != kProfileSaveVersionV4 &&
        version != kProfileSaveVersionV5 && version != kProfileSaveVersionV6 &&
        version != kProfileSaveVersionV7)
        return false;
    if (recCount > kProfileMaxRecords)
        return false;

    uint32_t fixedBytes = kProfileFixedPayloadBytes;
    if (version == kProfileSaveVersionV7)
        fixedBytes = kProfileFixedPayloadBytesV7;
    else if (version == kProfileSaveVersionV6)
        fixedBytes = kProfileFixedPayloadBytesV6;
    else if (version == kProfileSaveVersionV5)
        fixedBytes = kProfileFixedPayloadBytesV5;
    else if (version == kProfileSaveVersionV4)
        fixedBytes = kProfileFixedPayloadBytesV4;
    else if (version == kProfileSaveVersionV3)
        fixedBytes = kProfileFixedPayloadBytesV3;
    else if (version == kProfileSaveVersionV2)
        fixedBytes = kProfileFixedPayloadBytesV2;

    const uint32_t expectedPayload = fixedBytes + recCount * kProfileRecordBytes;
    if (payloadSize != expectedPayload)
        return false;
    if (buf.size() != static_cast<size_t>(kProfileHeaderBytes + payloadSize))
        return false;

    const uint32_t actualCrc = ComputeRawCrc32(buf.data() + kProfileHeaderBytes, payloadSize);
    if (actualCrc != expectedCrc)
        return false;

    PlayerProfileSave loaded;
    const uint8_t* p = buf.data() + kProfileHeaderBytes;
    loaded.totalFuel           = ReadU32LE(p + 0);
    loaded.totalStars          = ReadU32LE(p + 4);
    loaded.totalDistanceMeters = ReadF32LE(p + 8);
    loaded.selectedVehicleIdx  = ReadU32LE(p + 12);
    loaded.selectedEventIdx    = ReadU32LE(p + 16);
    loaded.selectedWeatherIdx  = p[20];
    loaded.preferredHour       = ReadF32LE(p + 24);

    if (version >= kProfileSaveVersionV2)
    {
        const uint8_t* ext = p + kProfileFixedPayloadBytes;
        loaded.purchasedVehiclesMask = ReadU64LE(ext + 0);
        loaded.driverOutfit.helmetVariant = static_cast<uint8_t>(ext[8] % kPilotHelmetCount);
        loaded.driverOutfit.torsoVariant  = static_cast<uint8_t>(ext[9] % kPilotTorsoCount);
        loaded.driverOutfit.legsVariant   = static_cast<uint8_t>(ext[10] % kPilotLegsCount);
        loaded.driverOutfit.suitColorIdx  = static_cast<uint8_t>(ext[11] % kPilotSuitColorCount);
        const uint8_t optFlags = ext[12];
        loaded.options.useMph             = (optFlags & 0x01u) != 0u;
        loaded.options.hdrBloomEnabled    = (optFlags & 0x02u) != 0u;
        loaded.options.navigator3dEnabled = (optFlags & 0x04u) != 0u;
        loaded.options.showControlsCard   = (optFlags & 0x08u) != 0u;
        loaded.options.performance        = (optFlags & 0x60u) == 0x60u; // all else is Quality, the default
        loaded.options.musicChoice        = (ext[17] & 0x80u) != 0u ? ((optFlags & 0x80u) != 0u ? MusicChoice::All : MusicChoice::Mine)
                                            : (optFlags & 0x80u) != 0u ? MusicChoice::Procedural : MusicChoice::Original; // 0 in saves from before
        loaded.options.musicVolumePct     = std::min<uint8_t>(100u, ext[13]);
        loaded.options.sfxVolumePct       = std::min<uint8_t>(100u, ext[14]);
        loaded.options.voiceVolumePct     = std::min<uint8_t>(100u, ext[15]);
        loaded.options.cameraDistance     = (ext[16] < static_cast<uint8_t>(CameraDistancePreset::Count))
            ? static_cast<CameraDistancePreset>(ext[16])
            : CameraDistancePreset::Default;
        loaded.options.raceInfo      = (ext[17] & 0x01u) == 0u;
        loaded.options.rankingInfo   = (ext[17] & 0x02u) == 0u;
        loaded.options.speedMeter    = (ext[17] & 0x04u) == 0u;
        loaded.options.invertCameraX = (ext[17] & 0x08u) != 0u;
        loaded.options.invertCameraY = (ext[17] & 0x10u) != 0u;
        loaded.options.vibration     = (ext[17] & 0x20u) == 0u;
        loaded.options.navigatorShown = (ext[17] & 0x40u) == 0u;
        loaded.options.brightness    = ext[18] == 0u ? 1.0f : 0.5f + 1.5f * std::min(static_cast<float>(ext[18] - 1u) / 250.0f, 1.0f);
        loaded.bonusCodes            = ext[19];
        loaded.selectedLiveryIdx    = ReadU32LE(ext + 20);
        loaded.selectedColorIdx     = ReadU32LE(ext + 24);
        loaded.totalStuntsCompleted = ReadU32LE(ext + 28);
        loaded.longestJumpMeters    = ReadF32LE(ext + 32);
        loaded.maxAirTimeSec        = ReadF32LE(ext + 36);
    }

    if (version >= kProfileSaveVersionV3)
    {
        const uint8_t* ext3 = p + kProfileFixedPayloadBytesV2;
        loaded.ownedVehiclesMaskHi        = ReadU64LE(ext3 + 0);
        loaded.visitedHubsMask            = ReadU32LE(ext3 + 8);
        loaded.discoveredHeliportsMask[0] = ReadU64LE(ext3 + 12);
        loaded.discoveredHeliportsMask[1] = ReadU64LE(ext3 + 20);
        loaded.discoveredHeliportsMask[2] = ReadU64LE(ext3 + 28);
        loaded.discoveredVistasMask[0]    = ReadU64LE(ext3 + 36);
        loaded.discoveredVistasMask[1]    = ReadU64LE(ext3 + 44);
        loaded.discoveredLiveriesMask[0]  = ReadU64LE(ext3 + 52);
        loaded.discoveredLiveriesMask[1]  = ReadU64LE(ext3 + 60);
        loaded.discoveredLiveriesMask[2]  = ReadU64LE(ext3 + 68);
        loaded.discoveredLiveriesMask[3]  = ReadU64LE(ext3 + 76);
        loaded.discoveredRadarsMask       = ReadU64LE(ext3 + 84);
        loaded.discoveredMavericksMask    = ReadU32LE(ext3 + 92);
        loaded.unlockedTrophiesMask       = ReadU64LE(ext3 + 96);
    }

    if (version >= kProfileSaveVersionV4)
    {
        const uint8_t* ext4 = p + kProfileFixedPayloadBytesV3;
        if (ReadU64LE(ext4) == kDrumCountMark)
            loaded.fuelDrumsCollected = static_cast<uint32_t>(ReadU64LE(ext4 + 8));
        else
            for (uint32_t i = 0u; i < 4u; ++i)
                loaded.fuelDrumsCollected += PopCount64(ReadU64LE(ext4 + i * 8u));
        const uint8_t* sp = ext4 + 32u;
        const uint32_t points = version >= kProfileSaveVersionV7 ? kMaxCustomRaceWaypoints : kOldSlotPoints;
        const uint32_t slotBytes = version >= kProfileSaveVersionV7 ? kCustomRaceSlotBytes : kOldSlotBytes;
        for (uint32_t i = 0u; i < kMaxSavedCustomRaces; ++i)
        {
            CustomRaceSlotSave sl;
            sl.used            = (sp[0] != 0u) ? 1u : 0u;
            sl.zoneIdx         = sp[1];
            sl.ruleMode        = sp[2];
            sl.aiCount         = std::min<uint8_t>(7u, sp[3]);
            sl.weatherIdx      = sp[4];
            sl.hourOfDay       = static_cast<uint8_t>(sp[5] % 24u);
            sl.checkpointCount = std::min<uint8_t>(static_cast<uint8_t>(points), sp[6]);
            sl.lapCount        = std::max<uint8_t>(1u, std::min<uint8_t>(5u, sp[7]));
            const uint8_t* wp  = sp + 8u;
            for (uint32_t w = 0u; w < points; ++w)
            {
                sl.waypointsXZ[w][0] = ReadF32LE(wp + w * 8u + 0u);
                sl.waypointsXZ[w][1] = ReadF32LE(wp + w * 8u + 4u);
            }
            std::memcpy(sl.name, sp + slotBytes - sizeof(sl.name), sizeof(sl.name));
            sl.name[sizeof(sl.name) - 1u] = '\0';
            loaded.customRaces[i] = sl;
            sp += slotBytes;
        }
    }

    const uint32_t growth = version >= kProfileSaveVersionV7 ? kProfileV7SlotGrowth : 0u;
    if (version >= kProfileSaveVersionV5)
    {
        const uint8_t* ext5 = p + kProfileFixedPayloadBytesV4 + growth;
        for (uint32_t i = 0u; i < 4u; ++i)
            loaded.knownChallengesMask[i] = ReadU64LE(ext5 + i * 8u);
        std::memcpy(loaded.vehicleLivery, ext5 + 32u, 128u);
        std::memcpy(loaded.vehiclePaint, ext5 + 160u, 128u);
        for (uint32_t i = 0u; i < 3u; ++i)
            loaded.driverLivery[i] = std::max<uint8_t>(1u, ext5[288u + i]);
        loaded.driverSkin = std::min<uint8_t>(3u, std::max<uint8_t>(1u, ext5[291]));
    }

    if (version >= kProfileSaveVersionV6)
        ReadProfileStats(p + kProfileFixedPayloadBytesV5 + growth, &loaded.stats);
    if (version >= kProfileSaveVersionV7)
    {
        const uint8_t* ext7 = p + kProfileFixedPayloadBytesV6 + growth;
        loaded.tutorialsSeen = ReadU32LE(ext7);
        for (uint32_t i = 0u; i < 2u; ++i)
            loaded.spottedVistasMask[i] = ReadU64LE(ext7 + 4u + i * 8u);
        for (uint32_t i = 0u; i < 4u; ++i)
            loaded.spottedLiveriesMask[i] = ReadU64LE(ext7 + 20u + i * 8u);
        loaded.options.mineVolume = static_cast<uint8_t>(MineVolumeIn(ext7[4u + kProfileSpottedBytes]));
        std::memcpy(loaded.reserve, ext7 + 4u + kProfileSpottedBytes + kProfileMusicBytes, sizeof(loaded.reserve));
    }

    loaded.records.resize(recCount);
    const uint8_t* rp = p + fixedBytes;
    for (uint32_t i = 0; i < recCount; ++i)
    {
        CourseRecordSave rec;
        rec.courseCrc         = ReadU32LE(rp + 0);
        rec.bestTimeSec       = ReadF32LE(rp + 4);
        rec.medal             = rp[8];
        rec.completions       = rp[9];
        rec.careerStarsEarned = (version >= kProfileSaveVersionV3) ? std::min<uint8_t>(3u, rp[10]) : std::min<uint8_t>(3u, rp[8]);
        rec.pad0              = (version >= kProfileSaveVersionV3) ? rp[11] : 0u;
        loaded.records[i] = rec;
        rp += kProfileRecordBytes;
    }

    *outProfile = loaded;
    return true;
}

bool LoadPlayerProfileFromFile(const char* filePath, PlayerProfileSave* outProfile)
{
    FinishProfileSave();
    if (LoadProfileFile(filePath, outProfile))
        return true;
    if (!filePath || !filePath[0])
        return false;
    // A save that is there but cannot be read (damaged, or of a newer version) is put aside, so the next save does not take
    // its place. The first one put aside stays.
    const std::string path = filePath, aside = path + ".unreadable";
    if (FileExists(path) && !FileExists(aside))
        MoveFile(path, aside);
    // A save cut off before its last rename: the newest one is ".new", if all of it is there.
    const std::string fresh = path + ".new";
    if (LoadProfileFile(fresh.c_str(), outProfile))
    {
        SaveLog("[fuelgx] PROFILE taken from %s\n", fresh.c_str());
        MoveFile(fresh, path);
        return true;
    }
    return LoadProfileFile((path + ".bak").c_str(), outProfile);
}

bool IsVehiclePurchased(const PlayerProfileSave& profile, uint32_t vehicleIdx)
{
    return profile.IsVehicleOwned(vehicleIdx);
}

bool PurchaseVehicleWithFuel(PlayerProfileSave* profile, uint32_t vehicleIdx, uint32_t fuelCost)
{
    if (!profile || vehicleIdx >= 128u)
        return false;
    if (profile->IsVehicleOwned(vehicleIdx))
        return true;
    if (profile->totalFuel < fuelCost)
        return false;
    profile->totalFuel -= fuelCost;
    profile->SetVehicleOwned(vehicleIdx, true);
    return true;
}

uint32_t RecomputeTotalStars(PlayerProfileSave* profile)
{
    if (!profile)
        return 0u;
    uint32_t sum = 0u;
    for (const CourseRecordSave& rec : profile->records)
        sum += std::min<uint32_t>(3u, static_cast<uint32_t>(rec.careerStarsEarned));
    if (sum > kMaxCareerStars)
        sum = kMaxCareerStars;
    profile->totalStars = sum;
    return sum;
}

RaceRewardKind RewardKindOfEvent(const PlayableEvent& ev)
{
    if (ev.isChallenge) // an edited race is a challenge without a course in the data
        return ev.sourceCourseIndex >= 0 ? RaceRewardKind::Challenge : RaceRewardKind::None;
    return ev.mode == PlayableEventMode::EmdCareerRace || ev.mode == PlayableEventMode::Usa1MissionCourse
               ? RaceRewardKind::Career
               : RaceRewardKind::None;
}

void RaceFuelOfEvent(const CareerCatalog& career, const PlayableEvent& ev, uint32_t outFuel[3])
{
    const MissionFuelInfo* f = career.FindMissionFuelByCrc(ev.nameCrc);
    outFuel[0] = f ? f->goldFuel : ev.fuelReward;
    outFuel[1] = f ? f->silverFuel : ev.fuelReward;
    outFuel[2] = f ? f->bronzeFuel : ev.fuelReward;
}

RaceReward RecordRaceResult(PlayerProfileSave* profile, const PlayableEvent& ev, bool won, float finishTimeSec,
                            CareerDifficulty difficulty, const uint32_t fuel[3])
{
    constexpr uint64_t kMaxProfileFuel = 99999999u;
    RaceReward out;
    if (!profile || finishTimeSec <= 0.0f)
        return out;

    const uint32_t crc = (ev.nameCrc != 0u) ? ev.nameCrc : ComputeNameCrc(ev.idName);
    CourseRecordSave* rec = nullptr;
    for (CourseRecordSave& r : profile->records)
        if (r.courseCrc == crc)
            rec = &r;
    if (!rec)
    {
        CourseRecordSave fresh;
        fresh.courseCrc = crc;
        profile->records.push_back(fresh);
        rec = &profile->records.back();
    }

    out.newBest = rec->completions == 0u || rec->bestTimeSec <= 0.0f || finishTimeSec < rec->bestTimeSec;
    if (out.newBest)
        rec->bestTimeSec = finishTimeSec;
    if (rec->completions < 255u)
        ++rec->completions;

    const RaceRewardKind kind = RewardKindOfEvent(ev);
    uint64_t gained = 0u;
    if (kind == RaceRewardKind::Career)
    {
        out.tierBefore = std::min<int32_t>(3, rec->careerStarsEarned);
        out.tierAfter = won ? std::max(out.tierBefore, static_cast<int32_t>(CareerDifficultyStars(difficulty))) : out.tierBefore;
        for (int32_t tier = out.tierBefore + 1; tier <= out.tierAfter; ++tier)
            gained += fuel[3 - tier];
        out.stars = static_cast<uint32_t>(out.tierAfter - out.tierBefore);
        rec->careerStarsEarned = static_cast<uint8_t>(out.tierAfter);
        rec->medal = std::max<uint8_t>(rec->medal, static_cast<uint8_t>(out.tierAfter));
        if (out.stars != 0u)
            RecomputeTotalStars(profile);
    }
    else if (kind == RaceRewardKind::Challenge)
    {
        out.tierBefore = rec->medal != 0u ? 3 : 0;
        out.tierAfter = won ? 3 : out.tierBefore;
        if (out.tierAfter > out.tierBefore)
        {
            gained = fuel[0];
            rec->medal = static_cast<uint8_t>(RaceMedal::Gold);
        }
    }

    const uint64_t total = std::min<uint64_t>(kMaxProfileFuel, static_cast<uint64_t>(profile->totalFuel) + gained);
    if (total > profile->totalFuel)
    {
        out.fuel = static_cast<uint32_t>(total - profile->totalFuel);
        profile->totalFuel = static_cast<uint32_t>(total);
    }
    return out;
}

uint32_t EvaluateOfflineTrophies(const CareerCatalog& career,
                                 PlayerProfileSave* profile,
                                 const TrophyFacts& facts,
                                 std::vector<uint32_t>* won)
{
    if (!profile)
        return 0u;

    const auto record = [profile](uint32_t crc) -> const CourseRecordSave* {
        for (const CourseRecordSave& rec : profile->records)
            if (rec.courseCrc == crc)
                return &rec;
        return nullptr;
    };
    uint32_t challengesWon = 0u;
    for (const CareerRaceInfo& ch : career.challengeRaces)
        if (const CourseRecordSave* r = record(ch.raceNameCrc))
            challengesWon += r->medal > 0u ? 1u : 0u; // as the profile page counts them

    uint32_t newlyUnlocked = 0u;
    for (const TrophyInfo& t : career.trophies)
    {
        if (!t.isOffline || t.id == 0u || t.id > 64u || profile->IsTrophyUnlocked(t.id))
            continue;
        uint32_t need = 0u;
        ParseU32Token(t.arg1, &need);
        const auto is = [&t](const char* action, const char* target) {
            return EqualsIgnoreCaseAscii(t.action, action) && (!target || EqualsIgnoreCaseAscii(t.target, target));
        };
        bool met = false;

        if (is("WON", "Stars"))
            met = profile->totalStars >= need;
        else if (is("WON", "Challenge"))
            met = challengesWon >= need;
        else if (is("WON", "racegold")) // all three stars of one career race
        {
            for (const CareerRaceInfo& race : career.careerRaces)
                if (EqualsIgnoreCaseAscii(race.raceName, t.arg1.c_str()))
                    if (const CourseRecordSave* r = record(race.raceNameCrc))
                        met = met || r->careerStarsEarned >= 3u;
        }
        else if (is("WON", "CAREER_NO_CRASH"))
            met = facts.wonWithoutCrash;
        else if (is("WON", "CAREER_NO_GPS"))
            met = facts.wonWithoutGps;
        else if (is("CREATE", "Race"))
            met = need > 0u && profile->CountSavedCustomRaces() >= need;
        else if (is("FIND", "Vistapoint"))
            met = profile->CountDiscoveredVistas() >= need;
        else if (is("FIND", "fuel"))
            met = need > 0u && profile->fuelDrumsCollected >= need;
        else if (is("OWN", "Vehicle"))
            met = need > 0u && facts.vehicles >= need;
        else if (is("OWN", "ALL_TYPE_VEHICLE"))
            met = facts.vehicleTypesAll != 0u && (facts.vehicleTypes & facts.vehicleTypesAll) == facts.vehicleTypesAll;
        else if (is("OWN", "Vehiclelivery"))
            met = need > 0u && facts.liveries >= need;
        else if (is("OWN", "Pilotlivery"))
            met = need > 0u && facts.gear >= need;
        else if (is("RIDE", "freeride"))
            met = need > 0u && profile->stats.freeRideMeters >= need;
        else if (is("JUMP", nullptr))
            met = need > 0u && profile->longestJumpMeters >= static_cast<float>(need);
        else if (is("FALL", nullptr))
            met = need > 0u && facts.fallMeters >= static_cast<float>(need);
        else if (is("TRICK", nullptr))
            met = need > 0u && profile->totalStuntsCompleted >= need;
        else if (is("OPEN", "Hub"))
        {
            if (const HubInfo* h = career.FindHubByName(t.arg1.c_str()))
                met = IsHubUnlocked(*h, profile->totalStars);
        }
        else if (is("GOTO", "Hub"))
        {
            const HubInfo* from = career.FindHubByName(t.arg1.c_str());
            const HubInfo* to = career.FindHubByName(t.arg2.c_str());
            met = from && to && facts.tripFromHub == static_cast<int32_t>(from->index) &&
                  facts.tripToHub == static_cast<int32_t>(to->index);
        }
        else if (is("USE", "HELIPORT"))
            met = need > 0u && profile->stats.heliportUses >= need;

        if (met)
        {
            profile->UnlockTrophy(t.id);
            ++newlyUnlocked;
            if (won)
                won->push_back(t.id);
        }
    }
    return newlyUnlocked;
}

OpponentPlan OpponentPlanOf(const CareerCatalog& catalog, const PlayableEvent& ev, CareerDifficulty selected)
{
    OpponentPlan plan;
    if (RewardKindOfEvent(ev) != RaceRewardKind::Challenge)
        plan.difficulty = static_cast<uint8_t>(selected);
    if (const MissionTimeInfo* times = catalog.FindMissionTimeByCrc(ev.nameCrc))
        plan.seconds = plan.difficulty == 2u ? times->goldSec : plan.difficulty == 1u ? times->silverSec : times->bronzeSec;
    return plan;
}

int32_t CampEntered(const CareerCatalog& career, const Vec3f& position, int32_t* inside)
{
    int32_t here = -1;
    for (size_t n = 0u; n < career.hubs.size(); ++n)
    {
        const std::vector<Vec3f>& ring = career.hubs[n].campRing;
        if (ring.size() < 3u || std::fabs(position.y - ring.front().y) > kCampRingHeight)
            continue;
        bool in = false;
        for (size_t i = 0u, j = ring.size() - 1u; i < ring.size(); j = i++)
            if ((ring[i].z > position.z) != (ring[j].z > position.z) &&
                position.x < (ring[j].x - ring[i].x) * (position.z - ring[i].z) / (ring[j].z - ring[i].z) + ring[i].x)
                in = !in;
        if (in)
        {
            here = static_cast<int32_t>(n); // the place in the list, not the script's index
            break;
        }
    }
    const bool entered = here >= 0 && *inside != here && *inside != kCampUnknown;
    *inside = here;
    return entered ? here : -1;
}

bool TrophyWatch::Step(const CareerCatalog& career, const Vec3f& position, bool airborne, uint32_t recoveryCount,
                       bool freeRide, uint32_t freeRideMeters, TrophyFacts* facts)
{
    bool news = false;
    const float dx = position.x - last.x, dy = position.y - last.y, dz = position.z - last.z;
    const bool jumped = !seen || dx * dx + dy * dy + dz * dz > kTrophyJumpMeters * kTrophyJumpMeters;
    const bool recovered = recoveryCount != recoveries;
    last = position;
    seen = true;
    recoveries = recoveryCount;

    facts->fallMeters = 0.0f;
    if (jumped || recovered)
        falling = false;
    else if (airborne)
    {
        peakY = falling ? std::max(peakY, position.y) : position.y;
        falling = true;
    }
    else if (falling)
    {
        falling = false;
        facts->fallMeters = std::max(0.0f, peakY - position.y);
        news = facts->fallMeters >= kTrophyFallWorthLooking;
    }

    facts->tripFromHub = facts->tripToHub = -1;
    if (jumped || !freeRide)
        leftCamp = -1;
    if (freeRide)
        for (const HubInfo& h : career.hubs)
        {
            const float x = position.x - h.campPos.x, z = position.z - h.campPos.z;
            if (!h.hasCampPos || x * x + z * z > kTrophyCampMeters * kTrophyCampMeters)
                continue;
            const int32_t here = static_cast<int32_t>(h.index);
            if (leftCamp >= 0 && leftCamp != here)
            {
                facts->tripFromHub = leftCamp;
                facts->tripToHub = here;
                news = true;
            }
            leftCamp = here;
            break;
        }

    const uint32_t hundreds = freeRideMeters / 100000u;
    if (hundreds != hundredKm)
        news = true;
    hundredKm = hundreds;
    return news;
}

RaceMedal EvaluateCourseMedal(const PlayableEvent& ev, float finishTimeSec)
{
    if (finishTimeSec <= 0.0f)
        return RaceMedal::None;
    if (ev.goldSec > 0.0f && finishTimeSec <= ev.goldSec)
        return RaceMedal::Gold;
    if (ev.silverSec > 0.0f && finishTimeSec <= ev.silverSec)
        return RaceMedal::Silver;
    if (ev.bronzeSec > 0.0f && finishTimeSec <= ev.bronzeSec)
        return RaceMedal::Bronze;
    // Any completed event without par times still earns Bronze completion medal.
    if (ev.goldSec <= 0.0f && ev.silverSec <= 0.0f && ev.bronzeSec <= 0.0f)
        return RaceMedal::Bronze;
    return RaceMedal::None;
}

// ---------------------------------------------------------------------------------------------------------
// 4. Interactive Full Retail Menu Suite, Pause & Post-Race Results Controller (Stage E9c)
// ---------------------------------------------------------------------------------------------------------

const char* TopMenuTabLabel(TopMenuTab tab, const TrTextCatalog* trText)
{
    switch (tab)
    {
        case TopMenuTab::QuickPlay:    return trText ? trText->GetText(762u, "QUICK PLAY") : "QUICK PLAY";
        case TopMenuTab::GarageDriver: return trText ? trText->GetGarageLabel() : "GARAGE";
        case TopMenuTab::WorldMap:     return trText ? trText->GetMapLabel() : "MAP";
        case TopMenuTab::Profile:      return trText ? trText->GetProfileLabel() : "PROFILE";
        case TopMenuTab::Options:      return trText ? trText->GetOptionsLabel() : "OPTIONS";
        case TopMenuTab::RaceEditor:   return trText ? trText->GetRaceEditorLabel() : "RACE EDITOR";
        default:                       return "MENU";
    }
}

const char* VehicleCategoryFilterLabel(VehicleCategoryFilter filter)
{
    switch (filter)
    {
        case VehicleCategoryFilter::Bike:   return "BIKE";
        case VehicleCategoryFilter::Quad:   return "QUAD";
        case VehicleCategoryFilter::Buggy:  return "BUGGY";
        case VehicleCategoryFilter::Truck:  return "TRUCK";
        case VehicleCategoryFilter::Muscle: return "MUSCLE";
        case VehicleCategoryFilter::Suv:    return "SUV";
        case VehicleCategoryFilter::All:
        default:                            return "ALL";
    }
}

const char* MapEventFilterLabel(MapEventFilter filter, const TrTextCatalog* trText)
{
    switch (filter)
    {
        case MapEventFilter::Career:     return trText ? trText->GetCareerLabel() : "CAREER";
        case MapEventFilter::Challenges: return trText ? trText->GetChallengesLabel() : "CHALLENGES";
        case MapEventFilter::FreeRide:   return "FREE RIDE";
        case MapEventFilter::All:
        default:                         return trText ? trText->GetText(121u, "ALL") : "ALL";
    }
}

const char* CameraDistanceLabel(CameraDistancePreset preset)
{
    switch (preset)
    {
        case CameraDistancePreset::Near:    return "NEAR";
        case CameraDistancePreset::Far:     return "FAR";
        case CameraDistancePreset::Default:
        default:                            return "DEFAULT";
    }
}

void FormatSpeedDisplay(float speedKmh, bool useMph, char* outBuf, size_t outSize)
{
    if (!outBuf || outSize == 0u)
        return;
    const float absKmh = std::fabs(speedKmh);
    if (useMph)
    {
        const int mph = static_cast<int>(absKmh * 0.621371f + 0.5f);
        std::snprintf(outBuf, outSize, "%d MPH", mph);
    }
    else
    {
        const int kmh = static_cast<int>(absKmh + 0.5f);
        std::snprintf(outBuf, outSize, "%d KMH", kmh);
    }
}

void ComputeHubMapNodes(const CareerCatalog& career, const PlayerProfileSave& profile,
                        std::vector<WorldMapHubNode>* outNodes)
{
    if (!outNodes)
        return;
    outNodes->clear();
    if (career.hubs.empty())
        return;

    outNodes->reserve(career.hubs.size());
    float minX = 1e9f, maxX = -1e9f;
    float minZ = 1e9f, maxZ = -1e9f;

    for (size_t i = 0u; i < career.hubs.size(); ++i)
    {
        const HubInfo& h = career.hubs[i];
        WorldMapHubNode node;
        node.hubIdx = static_cast<uint32_t>(i);
        node.uid = h.uid;
        node.tier = (h.tier > 0u) ? h.tier : 1u;
        node.requiredStars = h.starsOrFlag;
        node.unlocked = (profile.totalStars >= node.requiredStars);
        node.rawName = h.name;

        // Average all Teleport POIs belonging to this hub for authentic continental USA1 placement.
        double sx = 0.0, sz = 0.0;
        uint32_t nPts = 0u;
        for (const PoiInfo& poi : career.pois)
        {
            if (poi.hubNameCrc != h.nameCrc && !EqualsIgnoreCaseAscii(poi.hubName, h.name.c_str()))
                continue;
            if (EqualsIgnoreCaseAscii(poi.type, "Teleport"))
            {
                sx += static_cast<double>(poi.pos.x);
                sz += static_cast<double>(poi.pos.z);
                ++nPts;
            }
        }
        if (nPts == 0u)
        {
            for (const PoiInfo& poi : career.pois)
            {
                if (poi.hubNameCrc != h.nameCrc && !EqualsIgnoreCaseAscii(poi.hubName, h.name.c_str()))
                    continue;
                sx += static_cast<double>(poi.pos.x);
                sz += static_cast<double>(poi.pos.z);
                ++nPts;
            }
        }

        // Track hub POI totals & discoveries + Radar reveal status.
        uint32_t hIdx = 0u, vIdx = 0u;
        for (const PoiInfo& poi : career.pois)
        {
            const bool isTp = EqualsIgnoreCaseAscii(poi.type, "Teleport");
            const bool isVp = EqualsIgnoreCaseAscii(poi.type, "VP");
            const bool inHub = (poi.hubNameCrc == h.nameCrc || EqualsIgnoreCaseAscii(poi.hubName, h.name.c_str()));
            if (isTp)
            {
                if (inHub)
                {
                    ++node.heliportsTotal;
                    if (profile.IsHeliportDiscovered(hIdx))
                        ++node.heliportsDiscovered;
                }
                ++hIdx;
            }
            else if (isVp)
            {
                if (inHub)
                {
                    ++node.vistasTotal;
                    if (profile.IsVistaDiscovered(vIdx))
                        ++node.vistasDiscovered;
                }
                ++vIdx;
            }
        }
        uint32_t rIdx = 0u;
        for (const HubTrafficVehicleInfo& tv : career.hubTrafficVehicles)
        {
            if (tv.kind.compare(0u, 6u, "Radar_") == 0)
            {
                if ((tv.hubNameCrc == h.nameCrc || EqualsIgnoreCaseAscii(tv.hubName, h.name.c_str())) &&
                    profile.IsRadarDiscovered(rIdx))
                {
                    node.radarRevealed = true;
                }
                ++rIdx;
            }
        }

        if (h.hasCampPos)
        {
            node.worldPos = h.campPos;
        }
        else if (nPts > 0u)
        {
            node.worldPos = {static_cast<float>(sx / nPts), 0.0f, static_cast<float>(sz / nPts)};
        }
        else
        {
            // Deterministic grid fallback when poi.tsc is absent
            const float col = static_cast<float>(i % 5u) - 2.0f;
            const float row = static_cast<float>(i / 5u) - 1.5f;
            node.worldPos = {col * 24000.0f, 0.0f, row * 24000.0f};
        }

        minX = std::min(minX, node.worldPos.x);
        maxX = std::max(maxX, node.worldPos.x);
        minZ = std::min(minZ, node.worldPos.z);
        maxZ = std::max(maxZ, node.worldPos.z);

        for (const CareerRaceInfo& r : career.careerRaces)
        {
            if (r.hubNameCrc == h.nameCrc || EqualsIgnoreCaseAscii(r.hubName, h.name.c_str()))
            {
                ++node.careerCount;
                node.careerStarsMax += 3u;
                for (const CourseRecordSave& rec : profile.records)
                {
                    if (rec.courseCrc == r.raceNameCrc)
                    {
                        node.careerStarsEarned += std::min<uint32_t>(3u, rec.careerStarsEarned);
                        if (rec.completions > 0u)
                            ++node.completedCount;
                        break;
                    }
                }
            }
        }
        for (const CareerRaceInfo& r : career.challengeRaces)
        {
            if (r.hubNameCrc == h.nameCrc || EqualsIgnoreCaseAscii(r.hubName, h.name.c_str()))
            {
                ++node.challengeCount;
                for (const CourseRecordSave& rec : profile.records)
                {
                    if (rec.courseCrc == r.raceNameCrc && rec.completions > 0u)
                    {
                        ++node.completedCount;
                        ++node.challengesCompleted;
                        break;
                    }
                }
            }
        }

        outNodes->push_back(node);
    }

    const float spanX = std::max(1.0f, maxX - minX);
    const float spanZ = std::max(1.0f, maxZ - minZ);
    for (WorldMapHubNode& node : *outNodes)
    {
        node.normX = 0.08f + 0.84f * ((node.worldPos.x - minX) / spanX);
        node.normY = 0.10f + 0.80f * ((node.worldPos.z - minZ) / spanZ);
    }
}

void FilterEventsForWorldMap(const std::vector<PlayableEvent>& events,
                             const char* hubName,
                             MapEventFilter filter,
                             std::vector<uint32_t>* outEventIndices)
{
    if (!outEventIndices)
        return;
    outEventIndices->clear();

    auto matchesFilter = [&](const PlayableEvent& ev) -> bool {
        switch (filter)
        {
            case MapEventFilter::Career:
                return ev.mode == PlayableEventMode::Usa1MissionCourse ||
                       ev.mode == PlayableEventMode::EmdCareerRace ||
                       ev.mode == PlayableEventMode::RoadRace;
            case MapEventFilter::Challenges:
                return ev.mode == PlayableEventMode::EmdChallengeRace || ev.isChallenge;
            case MapEventFilter::FreeRide:
                return ev.mode == PlayableEventMode::FreeRideHub;
            case MapEventFilter::All:
            default:
                return true;
        }
    };

    const bool filterByHub = (hubName && hubName[0] != '\0');
    for (size_t i = 0u; i < events.size(); ++i)
    {
        const PlayableEvent& ev = events[i];
        if (!matchesFilter(ev))
            continue;
        if (filterByHub && !EqualsIgnoreCaseAscii(ev.hubName, hubName))
            continue;
        outEventIndices->push_back(static_cast<uint32_t>(i));
    }

    // If the selected hub has no matching events under the current filter, fall back to all matching events.
    if (outEventIndices->empty() && filterByHub)
    {
        for (size_t i = 0u; i < events.size(); ++i)
        {
            if (matchesFilter(events[i]))
                outEventIndices->push_back(static_cast<uint32_t>(i));
        }
    }
}

void ComputeProfileStats(const CareerCatalog& career, const PlayerProfileSave& profile,
                         ProfileCompletionStats* outStats)
{
    if (!outStats)
        return;
    *outStats = ProfileCompletionStats();

    outStats->careerTotal = static_cast<uint32_t>(career.careerRaces.size());
    outStats->challengeTotal = static_cast<uint32_t>(career.challengeRaces.size());
    outStats->totalStars = profile.totalStars;
    outStats->totalFuel = profile.totalFuel;
    outStats->totalDistanceKm = profile.totalDistanceMeters * 0.001f;

    for (const CourseRecordSave& rec : profile.records)
    {
        if (rec.medal == static_cast<uint8_t>(RaceMedal::Gold))
            ++outStats->goldCount;
        else if (rec.medal == static_cast<uint8_t>(RaceMedal::Silver))
            ++outStats->silverCount;
        else if (rec.medal == static_cast<uint8_t>(RaceMedal::Bronze))
            ++outStats->bronzeCount;

        if (rec.completions == 0u)
            continue;

        bool matched = false;
        for (const CareerRaceInfo& cr : career.careerRaces)
        {
            if (cr.raceNameCrc == rec.courseCrc)
            {
                ++outStats->careerCompleted;
                matched = true;
                break;
            }
        }
        if (!matched)
        {
            for (const CareerRaceInfo& ch : career.challengeRaces)
            {
                if (ch.raceNameCrc == rec.courseCrc)
                {
                    ++outStats->challengeCompleted;
                    break;
                }
            }
        }
    }

    const uint32_t totalEvents = outStats->careerTotal + outStats->challengeTotal;
    const uint32_t totalDone = outStats->careerCompleted + outStats->challengeCompleted;
    if (totalEvents > 0u)
        outStats->completionPct = (100.0f * static_cast<float>(totalDone)) / static_cast<float>(totalEvents);
}

float ComputeCustomRaceLengthMeters(const float waypointsXZ[][2], uint8_t checkpointCount,
                                    bool closedLoop, uint8_t lapCount)
{
    if (!waypointsXZ || checkpointCount < 2u)
        return 0.0f;
    const uint32_t n = std::min<uint32_t>(checkpointCount, kMaxCustomRaceWaypoints);
    float total = 0.0f;
    for (uint32_t i = 1u; i < n; ++i)
    {
        const float dx = waypointsXZ[i][0] - waypointsXZ[i - 1u][0];
        const float dz = waypointsXZ[i][1] - waypointsXZ[i - 1u][1];
        total += std::sqrt(dx * dx + dz * dz);
    }
    if (closedLoop && n >= 2u)
    {
        const float dx = waypointsXZ[0][0] - waypointsXZ[n - 1u][0];
        const float dz = waypointsXZ[0][1] - waypointsXZ[n - 1u][1];
        total += std::sqrt(dx * dx + dz * dz);
        const uint32_t laps = (lapCount >= 1u) ? static_cast<uint32_t>(lapCount) : 1u;
        total *= static_cast<float>(laps);
    }
    return total;
}

float ComputeEditorEstimatedLengthMeters(const CustomRaceEditorState& editor)
{
    const bool closedLoop = (editor.ruleMode == ChallengeRuleMode::CircuitRace) ||
                            (editor.ruleMode == ChallengeRuleMode::KnockOut);
    return ComputeCustomRaceLengthMeters(editor.waypointsXZ, editor.checkpointCount, closedLoop, editor.lapCount);
}

void LoadEditorFromProfileSlot(CustomRaceEditorState* editor, const PlayerProfileSave& profile,
                               uint32_t slotIdx, const TrTextCatalog* trText)
{
    if (!editor || slotIdx >= kMaxSavedCustomRaces)
        return;
    editor->activeSlot = slotIdx;
    const CustomRaceSlotSave& sl = profile.customRaces[slotIdx];
    if (sl.used != 0u)
    {
        editor->zoneIdx = sl.zoneIdx;
        editor->ruleMode = static_cast<ChallengeRuleMode>(sl.ruleMode % 8u);
        editor->aiCount = std::min<uint8_t>(7u, sl.aiCount);
        editor->weatherIdx = sl.weatherIdx;
        editor->hourOfDay = static_cast<uint8_t>(sl.hourOfDay % 24u);
        editor->lapCount = std::max<uint8_t>(1u, std::min<uint8_t>(5u, sl.lapCount));
        editor->checkpointCount = std::min<uint8_t>(static_cast<uint8_t>(kMaxCustomRaceWaypoints), sl.checkpointCount);
        std::memcpy(editor->waypointsXZ, sl.waypointsXZ, sizeof(editor->waypointsXZ));
        std::snprintf(editor->raceName, sizeof(editor->raceName), "%s", sl.name);
    }
    else
    {
        editor->checkpointCount = 0u;
        std::memset(editor->waypointsXZ, 0, sizeof(editor->waypointsXZ));
        const std::string utf8 = trText ? Latin1ToUtf8(trText->GetText(182u, "EDITED RACE %02u")) : "EDITED RACE %02u";
        const char* fmt = utf8.c_str();
        // Safe fallback formatting if retail TT 182 has no %u format specifier
        if (std::strstr(fmt, "%") != nullptr)
            std::snprintf(editor->raceName, sizeof(editor->raceName), "EDITED RACE %02u", static_cast<unsigned>(slotIdx + 1u));
        else
            std::snprintf(editor->raceName, sizeof(editor->raceName), "%.18s %02u", fmt, static_cast<unsigned>(slotIdx + 1u));
    }
}

bool SaveEditorToProfileSlot(const CustomRaceEditorState& editor, PlayerProfileSave* profile,
                             uint32_t slotIdx)
{
    if (!profile || slotIdx >= kMaxSavedCustomRaces)
        return false;
    CustomRaceSlotSave sl;
    sl.used = 1u;
    sl.zoneIdx = static_cast<uint8_t>(editor.zoneIdx & 0xFFu);
    sl.ruleMode = static_cast<uint8_t>(editor.ruleMode);
    sl.aiCount = std::min<uint8_t>(7u, editor.aiCount);
    sl.weatherIdx = editor.weatherIdx;
    sl.hourOfDay = static_cast<uint8_t>(editor.hourOfDay % 24u);
    sl.checkpointCount = std::min<uint8_t>(static_cast<uint8_t>(kMaxCustomRaceWaypoints), editor.checkpointCount);
    sl.lapCount = std::max<uint8_t>(1u, std::min<uint8_t>(5u, editor.lapCount));
    std::memcpy(sl.waypointsXZ, editor.waypointsXZ, sizeof(sl.waypointsXZ));
    if (editor.raceName[0] != '\0')
        std::snprintf(sl.name, sizeof(sl.name), "%s", editor.raceName);
    else
        std::snprintf(sl.name, sizeof(sl.name), "EDITED RACE %02u", static_cast<unsigned>(slotIdx + 1u));
    return profile->SaveCustomRaceSlot(slotIdx, sl);
}

bool CreateNewEditorRaceSlot(CustomRaceEditorState* editor, PlayerProfileSave* profile,
                             const TrTextCatalog* trText)
{
    if (!editor || !profile)
        return false;
    const int32_t freeSlot = profile->FindFirstFreeCustomRaceSlot();
    if (freeSlot < 0)
    {
        editor->maxSlotsReachedNoticeTimer = 3.5f;
        return false;
    }
    editor->activeSlot = static_cast<uint32_t>(freeSlot);
    editor->checkpointCount = 0u;
    std::memset(editor->waypointsXZ, 0, sizeof(editor->waypointsXZ));
    const std::string utf8 = trText ? Latin1ToUtf8(trText->GetText(182u, "EDITED RACE")) : "EDITED RACE";
    const char* fmt = utf8.c_str();
    if (std::strstr(fmt, "%") != nullptr)
        std::snprintf(editor->raceName, sizeof(editor->raceName), "EDITED RACE %02u", static_cast<unsigned>(freeSlot + 1));
    else
        std::snprintf(editor->raceName, sizeof(editor->raceName), "%.18s %02u", fmt, static_cast<unsigned>(freeSlot + 1));
    editor->maxSlotsReachedNoticeTimer = 0.0f;
    return SaveEditorToProfileSlot(*editor, profile, editor->activeSlot);
}

bool DeleteEditorRaceSlot(CustomRaceEditorState* editor, PlayerProfileSave* profile)
{
    if (!editor || !profile || editor->activeSlot >= kMaxSavedCustomRaces)
        return false;
    const bool deleted = profile->DeleteCustomRaceSlot(editor->activeSlot);
    editor->checkpointCount = 0u;
    std::memset(editor->waypointsXZ, 0, sizeof(editor->waypointsXZ));
    editor->editorMapPlacementActive = false;
    editor->maxSlotsReachedNoticeTimer = 0.0f;
    return deleted;
}

bool AddEditorWaypointXZ(CustomRaceEditorState* editor, float x, float z, float minSpacingMeters)
{
    if (!editor || !std::isfinite(x) || !std::isfinite(z))
        return false;
    if (editor->checkpointCount >= kMaxCustomRaceWaypoints)
        return false;
    if (editor->checkpointCount > 0u && minSpacingMeters > 0.0f)
    {
        const uint8_t prevIdx = static_cast<uint8_t>(editor->checkpointCount - 1u);
        const float dx = x - editor->waypointsXZ[prevIdx][0];
        const float dz = z - editor->waypointsXZ[prevIdx][1];
        if (dx * dx + dz * dz < minSpacingMeters * minSpacingMeters)
            return false;
    }
    const uint8_t idx = editor->checkpointCount;
    editor->waypointsXZ[idx][0] = x;
    editor->waypointsXZ[idx][1] = z;
    editor->checkpointCount = static_cast<uint8_t>(idx + 1u);
    return true;
}

bool UndoEditorWaypoint(CustomRaceEditorState* editor)
{
    if (!editor || editor->checkpointCount == 0u)
        return false;
    const uint8_t newCount = static_cast<uint8_t>(editor->checkpointCount - 1u);
    editor->waypointsXZ[newCount][0] = 0.0f;
    editor->waypointsXZ[newCount][1] = 0.0f;
    editor->checkpointCount = newCount;
    return true;
}

bool BeginFreeRoamEditorPlacement(CustomRaceEditorState& editor, int slotIdx, const Vec3f& startPos)
{
    if (slotIdx < 0 || slotIdx >= static_cast<int>(kMaxSavedCustomRaces))
        return false;
    editor.activeSlot = static_cast<uint32_t>(slotIdx);
    editor.checkpointCount = 0u;
    std::memset(editor.waypointsXZ, 0, sizeof(editor.waypointsXZ));
    std::snprintf(editor.raceName, sizeof(editor.raceName), "EDITED RACE %02d", slotIdx + 1);
    editor.freeRoamPlacement = FreeRoamWaypointPlacementState();
    editor.freeRoamPlacement.active = true;
    editor.freeRoamPlacement.slotIdx = slotIdx;
    editor.freeRoamPlacement.startPos = startPos;
    editor.freeRoamPlacement.minSpacingMeters = 18.0f;
    editor.freeRoamPlacement.noticeTimer = 2.5f;
    std::snprintf(editor.freeRoamPlacement.noticeText, sizeof(editor.freeRoamPlacement.noticeText),
                  "EDITOR ACTIVE - DROP CHECKPOINTS");
    return true;
}

bool DropFreeRoamEditorCheckpoint(CustomRaceEditorState& editor, const Vec3f& vehiclePos)
{
    if (!editor.freeRoamPlacement.active)
        return false;
    if (editor.checkpointCount >= kMaxCustomRaceWaypoints)
    {
        editor.freeRoamPlacement.noticeTimer = 2.0f;
        std::snprintf(editor.freeRoamPlacement.noticeText, sizeof(editor.freeRoamPlacement.noticeText),
                      "MAX %u CHECKPOINTS", static_cast<unsigned>(kMaxCustomRaceWaypoints));
        return false;
    }
    const float minSp = (editor.freeRoamPlacement.minSpacingMeters > 0.0f)
        ? editor.freeRoamPlacement.minSpacingMeters
        : 18.0f;
    if (editor.checkpointCount > 0u && !AddEditorWaypointXZ(&editor, vehiclePos.x, vehiclePos.z, minSp))
    {
        editor.freeRoamPlacement.noticeTimer = 1.8f;
        std::snprintf(editor.freeRoamPlacement.noticeText, sizeof(editor.freeRoamPlacement.noticeText),
                      "MOVE >= %.0fM FROM LAST CHECKPOINT", static_cast<double>(minSp));
        return false;
    }
    if (editor.checkpointCount == 0u && !AddEditorWaypointXZ(&editor, vehiclePos.x, vehiclePos.z, 0.0f))
        return false;
    editor.freeRoamPlacement.lastDroppedPos = vehiclePos;
    editor.freeRoamPlacement.hasLastDropped = true;
    editor.freeRoamPlacement.noticeTimer = 1.6f;
    std::snprintf(editor.freeRoamPlacement.noticeText, sizeof(editor.freeRoamPlacement.noticeText),
                  "CHECKPOINT %u / %u DROPPED",
                  static_cast<unsigned>(editor.checkpointCount),
                  static_cast<unsigned>(kMaxCustomRaceWaypoints));
    return true;
}

bool UndoFreeRoamEditorCheckpoint(CustomRaceEditorState& editor)
{
    if (!editor.freeRoamPlacement.active || editor.checkpointCount == 0u)
        return false;
    UndoEditorWaypoint(&editor);
    if (editor.checkpointCount > 0u)
    {
        const uint8_t last = static_cast<uint8_t>(editor.checkpointCount - 1u);
        editor.freeRoamPlacement.lastDroppedPos = {
            editor.waypointsXZ[last][0],
            editor.freeRoamPlacement.startPos.y,
            editor.waypointsXZ[last][1],
        };
        editor.freeRoamPlacement.hasLastDropped = true;
    }
    else
    {
        editor.freeRoamPlacement.hasLastDropped = false;
    }
    editor.freeRoamPlacement.noticeTimer = 1.5f;
    std::snprintf(editor.freeRoamPlacement.noticeText, sizeof(editor.freeRoamPlacement.noticeText),
                  "UNDO - %u / %u CHECKPOINTS",
                  static_cast<unsigned>(editor.checkpointCount),
                  static_cast<unsigned>(kMaxCustomRaceWaypoints));
    return true;
}

bool FinalizeFreeRoamEditorToProfile(const CustomRaceEditorState& editor, PlayerProfileSave& profile)
{
    if (editor.checkpointCount < 2u)
        return false;
    const uint32_t slotIdx = (editor.freeRoamPlacement.slotIdx >= 0 &&
                              editor.freeRoamPlacement.slotIdx < static_cast<int32_t>(kMaxSavedCustomRaces))
        ? static_cast<uint32_t>(editor.freeRoamPlacement.slotIdx)
        : (editor.activeSlot % kMaxSavedCustomRaces);
    return SaveEditorToProfileSlot(editor, &profile, slotIdx);
}

bool BuildCustomRaceCourseFromEditor(const CustomRaceEditorState& editor,
                                     const CareerCatalog& career,
                                     const PlayerProfileSave& profile,
                                     RaceCourse* outCourse,
                                     PlayableEvent* outEvent,
                                     float (*sampleHeightFn)(float x, float z, void* user),
                                     void* heightUser)
{
    if (!outCourse || !outEvent)
        return false;

    std::vector<WorldMapHubNode> nodes;
    ComputeHubMapNodes(career, profile, &nodes);

    Vec3f origin = {0.0f, 0.0f, 0.0f};
    std::string hubName = "USA1";
    if (!nodes.empty())
    {
        const uint32_t idx = editor.zoneIdx % static_cast<uint32_t>(nodes.size());
        origin = nodes[idx].worldPos;
        hubName = nodes[idx].rawName;
    }

    RaceCourse course;
    course.source = RaceCourseSource::SynthesizedRoad;
    if (editor.raceName[0] != '\0' && editor.checkpointCount >= 2u)
        course.name = editor.raceName;
    else
        course.name = "CUSTOM_" + hubName;
    for (char& ch : course.name)
    {
        if (ch == ' ')
            ch = '_';
    }
    course.nameCrc = ComputeNameCrc(course.name);
    course.nbAiHint = static_cast<int32_t>(std::min<uint8_t>(7u, editor.aiCount));
    course.firstPlaceFuelReward = 2500u + static_cast<uint32_t>(editor.aiCount) * 500u;

    const uint32_t desiredLaps = std::max<uint32_t>(1u, std::min<uint32_t>(5u, static_cast<uint32_t>(editor.lapCount)));
    switch (editor.ruleMode)
    {
        case ChallengeRuleMode::CircuitRace:
            course.raceScenario = 6u;
            course.raceMode = 4u;
            course.isCircuit = true;
            course.lapCount = (editor.checkpointCount >= 2u) ? desiredLaps : 2u;
            course.rawNbLoop = course.lapCount;
            break;
        case ChallengeRuleMode::TimeTrial:
            course.raceScenario = 4u;
            course.raceMode = 3u;
            course.timeLimitSec = 110.0f;
            course.nbAiHint = 0;
            break;
        case ChallengeRuleMode::CheckpointTimer:
            course.raceScenario = 5u;
            course.raceMode = 5u;
            course.timeLimitSec = 45.0f;
            course.checkpointBonusSec = 12.0f;
            course.nbAiHint = 0;
            break;
        case ChallengeRuleMode::KnockOut:
            course.raceScenario = 3u;
            course.raceMode = 2u;
            course.lapCount = 1u;
            break;
        case ChallengeRuleMode::Raid:
            course.raceScenario = 7u;
            course.raceMode = 6u;
            course.lapCount = 1u;
            break;
        case ChallengeRuleMode::SeekAndDestroy:
            course.raceScenario = 13u;
            course.raceMode = 5u;
            course.timeLimitSec = 120.0f;
            break;
        case ChallengeRuleMode::HelicoChase:
            course.raceScenario = 11u;
            course.raceMode = 5u;
            course.nbAiHint = 0;
            break;
        case ChallengeRuleMode::CareerCheckpoint:
        default:
            course.raceScenario = 1u;
            course.raceMode = 0u;
            course.lapCount = 1u;
            break;
    }

    auto makeGate = [&](const Vec3f& center, const Vec3f& fwd, bool finishLine) -> RaceCheckpointGate {
        const float len = std::sqrt(fwd.x * fwd.x + fwd.z * fwd.z);
        const Vec3f fn = (len > 1e-4f) ? Vec3f{fwd.x / len, 0.0f, fwd.z / len} : Vec3f{0.0f, 0.0f, 1.0f};
        const Vec3f rn = axes::RightOfForwardXZ(fn);
        const float yaw = std::atan2(fn.x, fn.z);
        RaceCheckpointGate g;
        g.center = center;
        g.halfWidth = finishLine ? 18.0f : 16.0f;
        g.forwardNormal = fn;
        g.rightAxis = rn;
        g.headingYawRad = yaw;
        g.rotationQuat = {0.0f, std::sin(0.5f * yaw), 0.0f, std::cos(0.5f * yaw)};
        g.leftPost = {center.x - rn.x * g.halfWidth, center.y, center.z - rn.z * g.halfWidth};
        g.rightPost = {center.x + rn.x * g.halfWidth, center.y, center.z + rn.z * g.halfWidth};
        g.isFinishLine = finishLine;
        return g;
    };

    const bool loopShape = course.isCircuit || (editor.ruleMode == ChallengeRuleMode::KnockOut);

    if (editor.checkpointCount >= 2u)
    {
        const uint32_t wpCount = std::min<uint32_t>(editor.checkpointCount, kMaxCustomRaceWaypoints);
        std::vector<Vec3f> pts;
        pts.reserve(wpCount);
        for (uint32_t i = 0u; i < wpCount; ++i)
        {
            const float x = editor.waypointsXZ[i][0];
            const float z = editor.waypointsXZ[i][1];
            float y = origin.y;
            if (sampleHeightFn)
            {
                const float sy = sampleHeightFn(x, z, heightUser);
                if (std::isfinite(sy))
                    y = sy;
            }
            pts.push_back({x, y, z});
        }

        const Vec3f startDir = {pts[1].x - pts[0].x, 0.0f, pts[1].z - pts[0].z};
        const float startLen = std::sqrt(startDir.x * startDir.x + startDir.z * startDir.z);
        const Vec3f sFwd = (startLen > 1e-4f) ? Vec3f{startDir.x / startLen, 0.0f, startDir.z / startLen}
                                              : Vec3f{0.0f, 0.0f, 1.0f};
        course.startPos = pts[0];
        course.startYawRad = std::atan2(sFwd.x, sFwd.z);
        course.startRotQuat = {0.0f, std::sin(0.5f * course.startYawRad), 0.0f, std::cos(0.5f * course.startYawRad)};

        course.checkpoints.clear();
        if (loopShape)
        {
            course.checkpoints.reserve(wpCount - 1u);
            for (uint32_t i = 1u; i < wpCount; ++i)
            {
                const Vec3f& nextPt = (i + 1u < wpCount) ? pts[i + 1u] : pts[0];
                Vec3f tan = {nextPt.x - pts[i].x, 0.0f, nextPt.z - pts[i].z};
                if (tan.x * tan.x + tan.z * tan.z < 1e-4f)
                    tan = {pts[i].x - pts[i - 1u].x, 0.0f, pts[i].z - pts[i - 1u].z};
                course.checkpoints.push_back(makeGate(pts[i], tan, false));
            }
            Vec3f finTan = {pts[0].x - pts[wpCount - 1u].x, 0.0f, pts[0].z - pts[wpCount - 1u].z};
            if (finTan.x * finTan.x + finTan.z * finTan.z < 1e-4f)
                finTan = sFwd;
            course.finishGate = makeGate(pts[0], finTan, true);
            course.hasFinishGate = true;
        }
        else
        {
            if (wpCount > 2u)
            {
                course.checkpoints.reserve(wpCount - 2u);
                for (uint32_t i = 1u; i + 1u < wpCount; ++i)
                {
                    Vec3f tan = {pts[i + 1u].x - pts[i].x, 0.0f, pts[i + 1u].z - pts[i].z};
                    if (tan.x * tan.x + tan.z * tan.z < 1e-4f)
                        tan = {pts[i].x - pts[i - 1u].x, 0.0f, pts[i].z - pts[i - 1u].z};
                    course.checkpoints.push_back(makeGate(pts[i], tan, false));
                }
            }
            const Vec3f finTan = {pts[wpCount - 1u].x - pts[wpCount - 2u].x, 0.0f,
                                  pts[wpCount - 1u].z - pts[wpCount - 2u].z};
            course.finishGate = makeGate(pts[wpCount - 1u], finTan, true);
            course.hasFinishGate = true;
        }
    }
    else
    {
        // Legacy procedural 6-gate fallback when fewer than 2 waypoints are placed.
        course.startPos = origin;
        course.startYawRad = 0.0f;
        course.startRotQuat = {0.0f, 0.0f, 0.0f, 1.0f};

        constexpr uint32_t kNumGates = 6u;
        constexpr float kTwoPiLocal = 6.28318530717958647692f;
        course.checkpoints.clear();
        course.checkpoints.reserve(kNumGates - 1u);

        if (loopShape)
        {
            const float radius = 280.0f;
            for (uint32_t i = 1u; i < kNumGates; ++i)
            {
                const float a = (kTwoPiLocal * static_cast<float>(i)) / static_cast<float>(kNumGates);
                const Vec3f c = {origin.x + radius * std::sin(a), origin.y, origin.z + radius * (1.0f - std::cos(a))};
                const Vec3f f = {std::cos(a), 0.0f, std::sin(a)};
                course.checkpoints.push_back(makeGate(c, f, false));
            }
            course.finishGate = makeGate({origin.x, origin.y, origin.z + 25.0f}, {1.0f, 0.0f, 0.0f}, true);
            course.hasFinishGate = true;
        }
        else
        {
            const float segM = 220.0f;
            for (uint32_t i = 1u; i < kNumGates; ++i)
            {
                const float z = origin.z + segM * static_cast<float>(i);
                const float sway = std::sin(static_cast<float>(i) * 0.85f) * 65.0f;
                course.checkpoints.push_back(makeGate({origin.x + sway, origin.y, z}, {0.0f, 0.0f, 1.0f}, false));
            }
            course.finishGate = makeGate({origin.x, origin.y, origin.z + segM * static_cast<float>(kNumGates)},
                                         {0.0f, 0.0f, 1.0f}, true);
            course.hasFinishGate = true;
        }
    }

    const float trueDistM = (editor.checkpointCount >= 2u)
        ? std::max(100.0f, ComputeCustomRaceLengthMeters(editor.waypointsXZ, editor.checkpointCount,
                                                         loopShape, static_cast<uint8_t>(course.lapCount)))
        : EstimateCourseDistanceMeters(course);

    if (editor.ruleMode == ChallengeRuleMode::TimeTrial)
        course.timeLimitSec = std::max(35.0f, trueDistM / 20.0f);

    *outCourse = course;

    PlayableEvent ev;
    ev.idName = course.name;
    ev.hubName = hubName;
    ev.nameCrc = course.nameCrc;
    ev.worldKind = PlayableWorldKind::Usa1Continent;
    ev.mode = PlayableEventMode::EmdChallengeRace;
    ev.ruleMode = editor.ruleMode;
    ev.isChallenge = true;
    ev.spawnPos = course.startPos;
    ev.spawnYawRad = course.startYawRad;
    ev.sourceCourseIndex = -1;
    ev.goldSec = std::max(25.0f, trueDistM / 28.0f);
    ev.silverSec = ev.goldSec * 1.25f;
    ev.bronzeSec = ev.goldSec * 1.60f;
    ev.fuelReward = course.firstPlaceFuelReward;
    *outEvent = ev;
    return true;
}

bool BuildCustomRaceCourseFromProfileSlot(const PlayerProfileSave& profile,
                                          uint32_t slotIdx,
                                          const CareerCatalog& career,
                                          RaceCourse* outCourse,
                                          PlayableEvent* outEvent,
                                          float (*sampleHeightFn)(float x, float z, void* user),
                                          void* heightUser)
{
    if (slotIdx >= kMaxSavedCustomRaces || !outCourse || !outEvent)
        return false;
    const CustomRaceSlotSave& sl = profile.customRaces[slotIdx];
    if (sl.used == 0u)
        return false;
    CustomRaceEditorState temp;
    LoadEditorFromProfileSlot(&temp, profile, slotIdx, nullptr);
    return BuildCustomRaceCourseFromEditor(temp, career, profile, outCourse, outEvent, sampleHeightFn, heightUser);
}

MenuAction StepMainMenuInput(IngameMenuState* menu, const platform::PadState& pad,
                             uint32_t vehicleCount, uint32_t eventCount, uint32_t weatherCount)
{
    if (!menu)
        return MenuAction::None;

    if (pad.WasPressed(platform::kPadConfirm) || pad.WasPressed(platform::kPadStart))
        return MenuAction::LaunchEvent;

    if (pad.WasPressed(platform::kPadUp))
        menu->cursorRow = WrapCycle(menu->cursorRow, -1, kMainMenuRowCount);
    else if (pad.WasPressed(platform::kPadDown))
        menu->cursorRow = WrapCycle(menu->cursorRow, +1, kMainMenuRowCount);

    if (pad.WasPressed(platform::kPadSquare))
    {
        ++menu->selectedLiveryIdx;
        return MenuAction::SelectionChanged;
    }

    int32_t horiz = 0;
    bool usedShoulder = false;
    if (pad.WasPressed(platform::kPadLeft))
        horiz = -1;
    else if (pad.WasPressed(platform::kPadRight))
        horiz = +1;
    else if (pad.WasPressed(platform::kPadL1))
    {
        horiz = -1;
        usedShoulder = true;
    }
    else if (pad.WasPressed(platform::kPadR1))
    {
        horiz = +1;
        usedShoulder = true;
    }

    if (horiz != 0)
    {
        switch (menu->cursorRow)
        {
            case 0u:
            case 1u:
                if (vehicleCount > 0u)
                {
                    menu->selectedVehicleIdx = WrapCycle(menu->selectedVehicleIdx, horiz, vehicleCount);
                    return MenuAction::SelectionChanged;
                }
                break;
            case 2u:
                if (eventCount > 0u)
                {
                    const int32_t step = (usedShoulder && eventCount > 20u) ? (horiz * 10) : horiz;
                    menu->selectedEventIdx = WrapCycle(menu->selectedEventIdx, step, eventCount);
                    return MenuAction::SelectionChanged;
                }
                break;
            case 3u:
                if (weatherCount > 0u)
                {
                    menu->selectedWeatherIdx = WrapCycle(menu->selectedWeatherIdx, horiz, weatherCount);
                    return MenuAction::SelectionChanged;
                }
                break;
            default:
                break;
        }
    }
    return MenuAction::None;
}

MenuAction StepFullMenuInput(IngameMenuState* menu, const platform::PadState& pad,
                             uint32_t vehicleCount,
                             const std::vector<PlayableEvent>& events,
                             const CareerCatalog& career,
                             uint32_t weatherCount,
                             PlayerProfileSave* profile,
                             const HudVehicleMenuInfo* activeVehInfo,
                             float dt)
{
    if (!menu)
        return MenuAction::None;

    if (dt > 0.0f && std::isfinite(dt))
    {
        menu->animTimeSec += dt;
        if (menu->statusBannerTimer > 0.0f)
        {
            menu->statusBannerTimer = std::max(0.0f, menu->statusBannerTimer - dt);
            if (menu->statusBannerTimer <= 0.0f)
                menu->statusBanner[0] = '\0';
        }
        if (menu->editor.maxSlotsReachedNoticeTimer > 0.0f)
            menu->editor.maxSlotsReachedNoticeTimer = std::max(0.0f, menu->editor.maxSlotsReachedNoticeTimer - dt);
        if (menu->editor.freeRoamPlacement.noticeTimer > 0.0f)
            menu->editor.freeRoamPlacement.noticeTimer = std::max(0.0f, menu->editor.freeRoamPlacement.noticeTimer - dt);
    }

    auto setStatus = [&](const char* msg) {
        std::snprintf(menu->statusBanner, sizeof(menu->statusBanner), "%s", msg ? msg : "");
        menu->statusBannerTimer = 2.5f;
    };

    // 1. TitlePressStart screen -> TopMenu
    if (menu->screen == MenuScreen::TitlePressStart)
    {
        if (pad.WasPressed(platform::kPadConfirm) || pad.WasPressed(platform::kPadStart))
        {
            menu->screen = MenuScreen::TopMenu;
            menu->activeTab = TopMenuTab::QuickPlay;
            return MenuAction::TabChanged;
        }
        return MenuAction::None;
    }

    // 1b. Stage R2b: 2D Map Waypoint Placement Mode intercepts D-Pad/Stick/L1/R1/Cross/Triangle/Circle
    if (menu->activeTab == TopMenuTab::RaceEditor && menu->editor.editorMapPlacementActive)
    {
        CustomRaceEditorState& ed = menu->editor;
        if (pad.WasPressed(platform::kPadL1))
        {
            ed.mapZoom = std::max(0.4f, ed.mapZoom / 1.25f);
            return MenuAction::SelectionChanged;
        }
        if (pad.WasPressed(platform::kPadR1))
        {
            ed.mapZoom = std::min(4.0f, ed.mapZoom * 1.25f);
            return MenuAction::SelectionChanged;
        }

        const float halfSpan = 900.0f / std::max(0.4f, ed.mapZoom);
        const float tapStep = halfSpan * 0.08f;
        const float holdSpeed = halfSpan * 0.75f;
        float dx = 0.0f;
        float dz = 0.0f;
        if (pad.WasPressed(platform::kPadLeft))  dx -= tapStep;
        else if (pad.IsHeld(platform::kPadLeft)) dx -= holdSpeed * dt;
        if (pad.WasPressed(platform::kPadRight)) dx += tapStep;
        else if (pad.IsHeld(platform::kPadRight)) dx += holdSpeed * dt;
        // North-up map: up = -Z (north), right = +X (east).
        if (pad.WasPressed(platform::kPadUp))    dz -= tapStep;
        else if (pad.IsHeld(platform::kPadUp))   dz -= holdSpeed * dt;
        if (pad.WasPressed(platform::kPadDown))  dz += tapStep;
        else if (pad.IsHeld(platform::kPadDown)) dz += holdSpeed * dt;

        if (std::fabs(pad.lx) > 0.01f) dx += pad.lx * holdSpeed * dt;
        if (std::fabs(pad.ly) > 0.01f) dz += pad.ly * holdSpeed * dt;
        ed.mapCursorX += dx;
        ed.mapCursorZ += dz;

        if (pad.WasPressed(platform::kPadConfirm))
        {
            if (AddEditorWaypointXZ(&ed, ed.mapCursorX, ed.mapCursorZ, 0.0f))
            {
                char msg[64] = {};
                std::snprintf(msg, sizeof(msg), "POINT %u / %u ADDED",
                              static_cast<unsigned>(ed.checkpointCount),
                              static_cast<unsigned>(kMaxCustomRaceWaypoints));
                setStatus(msg);
                return MenuAction::SelectionChanged;
            }
            char msg[64] = {};
            std::snprintf(msg, sizeof(msg), "MAX %u POINTS REACHED", static_cast<unsigned>(kMaxCustomRaceWaypoints));
            setStatus(msg);
            return MenuAction::None;
        }
        if (pad.WasPressed(platform::kPadTriangle))
        {
            if (UndoEditorWaypoint(&ed))
            {
                setStatus("LAST POINT REMOVED");
                return MenuAction::SelectionChanged;
            }
            return MenuAction::None;
        }
        if (pad.WasPressed(platform::kPadBack))
        {
            ed.editorMapPlacementActive = false;
            if (profile)
                SaveEditorToProfileSlot(ed, profile, ed.activeSlot);
            menu->requestSaveProfile = true;
            setStatus("CUSTOM RACE SAVED");
            return MenuAction::SaveProfile;
        }
        if (pad.WasPressed(platform::kPadStart))
        {
            ed.editorMapPlacementActive = false;
            if (profile)
                SaveEditorToProfileSlot(ed, profile, ed.activeSlot);
            menu->requestLaunchCustomRace = true;
            return MenuAction::LaunchCustomRace;
        }
        return MenuAction::None;
    }

    // 2. Global L1 / R1 TopMenu Tab Switching (6 tabs)
    if (pad.WasPressed(platform::kPadL1))
    {
        menu->activeTab = static_cast<TopMenuTab>(
            WrapCycle(static_cast<uint32_t>(menu->activeTab), -1, static_cast<uint32_t>(TopMenuTab::Count)));
        return MenuAction::TabChanged;
    }
    if (pad.WasPressed(platform::kPadR1))
    {
        menu->activeTab = static_cast<TopMenuTab>(
            WrapCycle(static_cast<uint32_t>(menu->activeTab), +1, static_cast<uint32_t>(TopMenuTab::Count)));
        return MenuAction::TabChanged;
    }

    const uint32_t eventCount = static_cast<uint32_t>(events.size());
    int32_t horiz = 0;
    if (pad.WasPressed(platform::kPadLeft))
        horiz = -1;
    else if (pad.WasPressed(platform::kPadRight))
        horiz = +1;

    switch (menu->activeTab)
    {
        case TopMenuTab::QuickPlay:
        {
            // Keep QuickPlay navigation consistent with legacy menu rows (without L1/R1 stealing tab switch)
            if (pad.WasPressed(platform::kPadConfirm) || pad.WasPressed(platform::kPadStart))
                return MenuAction::LaunchEvent;
            if (pad.WasPressed(platform::kPadUp))
                menu->cursorRow = WrapCycle(menu->cursorRow, -1, kMainMenuRowCount);
            else if (pad.WasPressed(platform::kPadDown))
                menu->cursorRow = WrapCycle(menu->cursorRow, +1, kMainMenuRowCount);
            if (pad.WasPressed(platform::kPadSquare))
            {
                ++menu->selectedLiveryIdx;
                if (profile) profile->selectedLiveryIdx = menu->selectedLiveryIdx;
                return MenuAction::SelectionChanged;
            }
            if (horiz != 0)
            {
                switch (menu->cursorRow)
                {
                    case 0u:
                    case 1u:
                        if (vehicleCount > 0u)
                        {
                            menu->selectedVehicleIdx = WrapCycle(menu->selectedVehicleIdx, horiz, vehicleCount);
                            if (profile) profile->selectedVehicleIdx = menu->selectedVehicleIdx;
                            return MenuAction::SelectionChanged;
                        }
                        break;
                    case 2u:
                        if (eventCount > 0u)
                        {
                            menu->selectedEventIdx = WrapCycle(menu->selectedEventIdx, horiz, eventCount);
                            if (profile) profile->selectedEventIdx = menu->selectedEventIdx;
                            return MenuAction::SelectionChanged;
                        }
                        break;
                    case 3u:
                        if (weatherCount > 0u)
                        {
                            menu->selectedWeatherIdx = WrapCycle(menu->selectedWeatherIdx, horiz, weatherCount);
                            if (profile) profile->selectedWeatherIdx = menu->selectedWeatherIdx;
                            return MenuAction::SelectionChanged;
                        }
                        break;
                    default:
                        break;
                }
            }
            break;
        }

        case TopMenuTab::GarageDriver:
        {
            // Triangle cycles sub-mode: Vehicles & Shop -> Livery & Color -> Driver Outfit
            if (pad.WasPressed(platform::kPadTriangle))
            {
                menu->garageSubMode = static_cast<GarageSubMode>(
                    WrapCycle(static_cast<uint32_t>(menu->garageSubMode), +1,
                              static_cast<uint32_t>(GarageSubMode::Count)));
                menu->garageCursorRow = 0u;
                return MenuAction::SelectionChanged;
            }
            if (pad.WasPressed(platform::kPadSquare))
            {
                if (menu->garageSubMode == GarageSubMode::DriverOutfit)
                {
                    menu->pilotSuitColorIdx = static_cast<uint8_t>(
                        (menu->pilotSuitColorIdx + 1u) % kPilotSuitColorCount);
                    if (profile) profile->driverOutfit.suitColorIdx = menu->pilotSuitColorIdx;
                    return MenuAction::OutfitChanged;
                }
                ++menu->selectedLiveryIdx;
                if (profile) profile->selectedLiveryIdx = menu->selectedLiveryIdx;
                return MenuAction::SelectionChanged;
            }

            if (menu->garageSubMode == GarageSubMode::VehiclesShop)
            {
                // 3 rows: 0=Category Filter, 1=Vehicle Selector, 2=Buy/Unlock or Launch
                if (pad.WasPressed(platform::kPadUp))
                    menu->garageCursorRow = WrapCycle(menu->garageCursorRow, -1, 3u);
                else if (pad.WasPressed(platform::kPadDown))
                    menu->garageCursorRow = WrapCycle(menu->garageCursorRow, +1, 3u);

                if (horiz != 0)
                {
                    if (menu->garageCursorRow == 0u)
                    {
                        menu->vehicleFilter = static_cast<VehicleCategoryFilter>(
                            WrapCycle(static_cast<uint32_t>(menu->vehicleFilter), horiz,
                                      static_cast<uint32_t>(VehicleCategoryFilter::Count)));
                        return MenuAction::SelectionChanged;
                    }
                    if (vehicleCount > 0u)
                    {
                        menu->selectedVehicleIdx = WrapCycle(menu->selectedVehicleIdx, horiz, vehicleCount);
                        if (profile) profile->selectedVehicleIdx = menu->selectedVehicleIdx;
                        return MenuAction::SelectionChanged;
                    }
                }
                if (pad.WasPressed(platform::kPadConfirm))
                {
                    const bool isLocked = (activeVehInfo && !activeVehInfo->unlocked) ||
                        (profile && !IsVehiclePurchased(*profile, menu->selectedVehicleIdx));
                    if (isLocked && profile)
                    {
                        const uint32_t needStars = activeVehInfo ? activeVehInfo->requiredStars : 0u;
                        const uint32_t cost = activeVehInfo ? activeVehInfo->unlockFuelCost : 0u;
                        if (profile->totalStars < needStars)
                        {
                            char buf[96] = {};
                            std::snprintf(buf, sizeof(buf), "NEED %u STARS TO UNLOCK", static_cast<unsigned>(needStars));
                            setStatus(buf);
                            return MenuAction::None;
                        }
                        if (PurchaseVehicleWithFuel(profile, menu->selectedVehicleIdx, cost))
                        {
                            menu->requestPurchaseVehicle = true;
                            char buf[96] = {};
                            std::snprintf(buf, sizeof(buf), "VEHICLE PURCHASED (-%u FUEL)", static_cast<unsigned>(cost));
                            setStatus(buf);
                            return MenuAction::PurchaseVehicle;
                        }
                        setStatus("NOT ENOUGH FUEL");
                        return MenuAction::None;
                    }
                    return MenuAction::LaunchEvent;
                }
            }
            else if (menu->garageSubMode == GarageSubMode::LiveryColor)
            {
                // 2 rows: 0=Livery, 1=Paintwork Color
                if (pad.WasPressed(platform::kPadUp))
                    menu->garageCursorRow = WrapCycle(menu->garageCursorRow, -1, 2u);
                else if (pad.WasPressed(platform::kPadDown))
                    menu->garageCursorRow = WrapCycle(menu->garageCursorRow, +1, 2u);
                if (horiz != 0)
                {
                    if (menu->garageCursorRow == 0u)
                    {
                        const uint32_t lCount = (activeVehInfo && activeVehInfo->liveryCount > 0u)
                            ? activeVehInfo->liveryCount : 8u;
                        menu->selectedLiveryIdx = WrapCycle(menu->selectedLiveryIdx, horiz, lCount);
                        if (profile) profile->selectedLiveryIdx = menu->selectedLiveryIdx;
                    }
                    else
                    {
                        const uint32_t cCount = (activeVehInfo && activeVehInfo->colorCount > 0u)
                            ? activeVehInfo->colorCount : 10u;
                        menu->selectedColorIdx = WrapCycle(menu->selectedColorIdx, horiz, cCount);
                        if (profile) profile->selectedColorIdx = menu->selectedColorIdx;
                    }
                    return MenuAction::SelectionChanged;
                }
                if (pad.WasPressed(platform::kPadConfirm))
                    return MenuAction::LaunchEvent;
            }
            else // GarageSubMode::DriverOutfit (Helmet 1..9, Torso 1..5, Legs 1..3, Suit Color 1..8)
            {
                if (pad.WasPressed(platform::kPadUp))
                    menu->garageCursorRow = WrapCycle(menu->garageCursorRow, -1, 4u);
                else if (pad.WasPressed(platform::kPadDown))
                    menu->garageCursorRow = WrapCycle(menu->garageCursorRow, +1, 4u);
                if (horiz != 0)
                {
                    switch (menu->garageCursorRow)
                    {
                        case 0u:
                            menu->pilotHelmetVariant = static_cast<uint8_t>(
                                WrapCycle(menu->pilotHelmetVariant, horiz, kPilotHelmetCount));
                            break;
                        case 1u:
                            menu->pilotTorsoVariant = static_cast<uint8_t>(
                                WrapCycle(menu->pilotTorsoVariant, horiz, kPilotTorsoCount));
                            break;
                        case 2u:
                            menu->pilotLegsVariant = static_cast<uint8_t>(
                                WrapCycle(menu->pilotLegsVariant, horiz, kPilotLegsCount));
                            break;
                        case 3u:
                        default:
                            menu->pilotSuitColorIdx = static_cast<uint8_t>(
                                WrapCycle(menu->pilotSuitColorIdx, horiz, kPilotSuitColorCount));
                            break;
                    }
                    if (profile)
                    {
                        profile->driverOutfit.helmetVariant = menu->pilotHelmetVariant;
                        profile->driverOutfit.torsoVariant  = menu->pilotTorsoVariant;
                        profile->driverOutfit.legsVariant   = menu->pilotLegsVariant;
                        profile->driverOutfit.suitColorIdx  = menu->pilotSuitColorIdx;
                    }
                    return MenuAction::OutfitChanged;
                }
                if (pad.WasPressed(platform::kPadConfirm))
                    return MenuAction::OutfitChanged;
            }
            break;
        }

        case TopMenuTab::WorldMap:
        {
            const uint32_t hubCount = static_cast<uint32_t>(career.hubs.size());
            if (pad.WasPressed(platform::kPadTriangle))
            {
                menu->mapFilter = static_cast<MapEventFilter>(
                    WrapCycle(static_cast<uint32_t>(menu->mapFilter), +1,
                              static_cast<uint32_t>(MapEventFilter::Count)));
                menu->mapEventCursor = 0u;
                return MenuAction::SelectionChanged;
            }
            if (horiz != 0 && hubCount > 0u)
            {
                menu->mapSelectedHubIdx = WrapCycle(menu->mapSelectedHubIdx, horiz, hubCount);
                menu->mapEventCursor = 0u;
                return MenuAction::SelectionChanged;
            }

            const char* hubName = (hubCount > 0u)
                ? career.hubs[menu->mapSelectedHubIdx % hubCount].name.c_str()
                : "";
            std::vector<uint32_t> filtered;
            FilterEventsForWorldMap(events, hubName, menu->mapFilter, &filtered);

            if (!filtered.empty())
            {
                if (pad.WasPressed(platform::kPadUp))
                {
                    menu->mapEventCursor = WrapCycle(menu->mapEventCursor, -1, static_cast<uint32_t>(filtered.size()));
                    menu->selectedEventIdx = filtered[menu->mapEventCursor];
                    if (profile) profile->selectedEventIdx = menu->selectedEventIdx;
                    return MenuAction::SelectionChanged;
                }
                if (pad.WasPressed(platform::kPadDown))
                {
                    menu->mapEventCursor = WrapCycle(menu->mapEventCursor, +1, static_cast<uint32_t>(filtered.size()));
                    menu->selectedEventIdx = filtered[menu->mapEventCursor];
                    if (profile) profile->selectedEventIdx = menu->selectedEventIdx;
                    return MenuAction::SelectionChanged;
                }
            }

            if (pad.WasPressed(platform::kPadSelect))
            {
                menu->selectedDifficulty = static_cast<CareerDifficulty>(
                    (static_cast<uint32_t>(menu->selectedDifficulty) + 1u) %
                    static_cast<uint32_t>(CareerDifficulty::Count));
                char buf[96] = {};
                std::snprintf(buf, sizeof(buf), "DIFFICULTY: %s (%u STAR)",
                              CareerDifficultyLabel(menu->selectedDifficulty),
                              static_cast<unsigned>(CareerDifficultyStars(menu->selectedDifficulty)));
                setStatus(buf);
                return MenuAction::SelectionChanged;
            }
            if (pad.WasPressed(platform::kPadSquare))
            {
                if (!filtered.empty())
                {
                    const PlayableEvent& ev = events[filtered[menu->mapEventCursor % static_cast<uint32_t>(filtered.size())]];
                    menu->gpsPinActive = true;
                    menu->gpsPinPos = ev.spawnPos;
                    std::snprintf(menu->gpsPinLabel, sizeof(menu->gpsPinLabel), "%s", ev.idName.c_str());
                    setStatus("GPS PIN SET");
                    return MenuAction::SetGpsPin;
                }
                if (hubCount > 0u)
                {
                    const HubInfo& h = career.hubs[menu->mapSelectedHubIdx % hubCount];
                    menu->gpsPinActive = true;
                    menu->gpsPinPos = h.hasCampPos ? h.campPos : Vec3f{kDefaultYellowStoneCampX, 0.0f, kDefaultYellowStoneCampZ};
                    std::snprintf(menu->gpsPinLabel, sizeof(menu->gpsPinLabel), "%s", h.name.c_str());
                    setStatus("GPS PIN SET");
                    return MenuAction::SetGpsPin;
                }
            }
            if (pad.WasPressed(platform::kPadConfirm) || pad.WasPressed(platform::kPadStart))
            {
                if (hubCount > 0u && profile)
                {
                    const HubInfo& h = career.hubs[menu->mapSelectedHubIdx % hubCount];
                    if (profile->totalStars < h.starsOrFlag)
                    {
                        char buf[96] = {};
                        std::snprintf(buf, sizeof(buf), "ZONE LOCKED - NEED %u STARS",
                                      static_cast<unsigned>(h.starsOrFlag));
                        setStatus(buf);
                        return MenuAction::None;
                    }
                }
                if (!filtered.empty())
                {
                    menu->selectedEventIdx = filtered[menu->mapEventCursor % static_cast<uint32_t>(filtered.size())];
                    if (profile) profile->selectedEventIdx = menu->selectedEventIdx;
                    return MenuAction::LaunchEvent;
                }
                menu->requestTeleportToCamp = true;
                return MenuAction::TeleportToHub;
            }
            break;
        }

        case TopMenuTab::Profile:
        {
            if (pad.WasPressed(platform::kPadConfirm) || pad.WasPressed(platform::kPadSquare))
            {
                menu->requestSaveProfile = true;
                setStatus("PROFILE SAVED");
                return MenuAction::SaveProfile;
            }
            break;
        }

        case TopMenuTab::Options:
        {
            // Rows: 0=Units, 1=MusicVol, 2=SfxVol, 3=VoiceVol, 4=HDR Bloom, 5=Nav3dHUD, 6=CameraDist, 7=Vita Controls Card
            if (pad.WasPressed(platform::kPadUp))
                menu->optionsCursorRow = WrapCycle(menu->optionsCursorRow, -1, kOptionsRowCount);
            else if (pad.WasPressed(platform::kPadDown))
                menu->optionsCursorRow = WrapCycle(menu->optionsCursorRow, +1, kOptionsRowCount);

            const bool togglePress = pad.WasPressed(platform::kPadConfirm) || (horiz != 0);
            if (togglePress)
            {
                auto stepPct = [](uint8_t cur, int32_t dir) -> uint8_t {
                    int32_t v = static_cast<int32_t>(cur) + dir * 10;
                    if (v < 0) v = 0;
                    if (v > 100) v = 100;
                    return static_cast<uint8_t>(v);
                };
                switch (menu->optionsCursorRow)
                {
                    case 0u:
                        menu->options.useMph = !menu->options.useMph;
                        break;
                    case 1u:
                        menu->options.musicVolumePct = stepPct(menu->options.musicVolumePct, horiz != 0 ? horiz : +1);
                        break;
                    case 2u:
                        menu->options.sfxVolumePct = stepPct(menu->options.sfxVolumePct, horiz != 0 ? horiz : +1);
                        break;
                    case 3u:
                        menu->options.voiceVolumePct = stepPct(menu->options.voiceVolumePct, horiz != 0 ? horiz : +1);
                        break;
                    case 4u:
                        menu->options.hdrBloomEnabled = !menu->options.hdrBloomEnabled;
                        break;
                    case 5u:
                        menu->options.navigator3dEnabled = !menu->options.navigator3dEnabled;
                        break;
                    case 6u:
                        menu->options.cameraDistance = static_cast<CameraDistancePreset>(
                            WrapCycle(static_cast<uint32_t>(menu->options.cameraDistance),
                                      horiz != 0 ? horiz : +1,
                                      static_cast<uint32_t>(CameraDistancePreset::Count)));
                        break;
                    case 7u:
                    default:
                        menu->options.showControlsCard = !menu->options.showControlsCard;
                        break;
                }
                if (profile)
                    profile->options = menu->options;
                return MenuAction::OptionsChanged;
            }
            break;
        }

        case TopMenuTab::RaceEditor:
        {
            // Rows: 0=Zone, 1=RuleMode, 2=AI Opponents, 3=Weather, 4=TimeOfDay, 5=TRY RACE,
            //       6=Slot (1..10), 7=CREATE RACE (TT 151), 8=EDIT ON MAP (TT 152), 9=DELETE RACE (TT 153)
            auto enterMapPlacement = [&]() {
                std::vector<WorldMapHubNode> nodes;
                ComputeHubMapNodes(career, profile ? *profile : PlayerProfileSave(), &nodes);
                float ox = 0.0f, oz = 0.0f;
                if (menu->editor.checkpointCount > 0u)
                {
                    ox = menu->editor.waypointsXZ[0][0];
                    oz = menu->editor.waypointsXZ[0][1];
                }
                else if (!nodes.empty())
                {
                    const uint32_t zi = menu->editor.zoneIdx % static_cast<uint32_t>(nodes.size());
                    ox = nodes[zi].worldPos.x;
                    oz = nodes[zi].worldPos.z;
                }
                menu->editor.mapOriginX = ox;
                menu->editor.mapOriginZ = oz;
                if (menu->editor.checkpointCount > 0u)
                {
                    const uint8_t last = static_cast<uint8_t>(menu->editor.checkpointCount - 1u);
                    menu->editor.mapCursorX = menu->editor.waypointsXZ[last][0];
                    menu->editor.mapCursorZ = menu->editor.waypointsXZ[last][1];
                }
                else
                {
                    menu->editor.mapCursorX = ox;
                    menu->editor.mapCursorZ = oz;
                }
                if (menu->editor.mapZoom < 0.4f || menu->editor.mapZoom > 4.0f)
                    menu->editor.mapZoom = 1.0f;
                menu->editor.editorMapPlacementActive = true;
            };

            if (pad.WasPressed(platform::kPadSquare))
            {
                enterMapPlacement();
                return MenuAction::SelectionChanged;
            }
            if (pad.WasPressed(platform::kPadTriangle))
            {
                if (profile && !CreateNewEditorRaceSlot(&menu->editor, profile, nullptr))
                {
                    setStatus("MAX 10 CUSTOM RACES REACHED");
                    return MenuAction::None;
                }
                setStatus("NEW RACE SLOT CREATED");
                return MenuAction::SelectionChanged;
            }

            if (pad.WasPressed(platform::kPadUp))
                menu->editorCursorRow = WrapCycle(menu->editorCursorRow, -1, kEditorRowCount);
            else if (pad.WasPressed(platform::kPadDown))
                menu->editorCursorRow = WrapCycle(menu->editorCursorRow, +1, kEditorRowCount);

            if (horiz != 0)
            {
                const uint32_t zoneCount = career.hubs.empty() ? 19u : static_cast<uint32_t>(career.hubs.size());
                switch (menu->editorCursorRow)
                {
                    case 0u:
                        menu->editor.zoneIdx = WrapCycle(menu->editor.zoneIdx, horiz, zoneCount);
                        break;
                    case 1u:
                        menu->editor.ruleMode = static_cast<ChallengeRuleMode>(
                            WrapCycle(static_cast<uint32_t>(menu->editor.ruleMode), horiz, 8u));
                        break;
                    case 2u:
                        menu->editor.aiCount = static_cast<uint8_t>(
                            WrapCycle(menu->editor.aiCount, horiz, 8u)); // 0..7
                        break;
                    case 3u:
                        if (weatherCount > 0u)
                            menu->editor.weatherIdx = static_cast<uint8_t>(
                                WrapCycle(menu->editor.weatherIdx, horiz, weatherCount));
                        break;
                    case 4u:
                        menu->editor.hourOfDay = static_cast<uint8_t>(
                            WrapCycle(menu->editor.hourOfDay, horiz, 24u));
                        break;
                    case 6u:
                        menu->editor.activeSlot = WrapCycle(menu->editor.activeSlot, horiz, kMaxSavedCustomRaces);
                        if (profile)
                            LoadEditorFromProfileSlot(&menu->editor, *profile, menu->editor.activeSlot, nullptr);
                        break;
                    default:
                        break;
                }
                return MenuAction::SelectionChanged;
            }

            if (pad.WasPressed(platform::kPadConfirm) || pad.WasPressed(platform::kPadStart))
            {
                if (menu->editorCursorRow == 7u) // CREATE RACE (TT 151 / TT 5955 cap)
                {
                    if (profile && !CreateNewEditorRaceSlot(&menu->editor, profile, nullptr))
                    {
                        setStatus("MAX 10 CUSTOM RACES REACHED");
                        return MenuAction::None;
                    }
                    setStatus("NEW RACE SLOT CREATED");
                    return MenuAction::SaveProfile;
                }
                if (menu->editorCursorRow == 8u) // EDIT CHECKPOINTS ON MAP (TT 152)
                {
                    enterMapPlacement();
                    return MenuAction::SelectionChanged;
                }
                if (menu->editorCursorRow == 9u) // DELETE RACE (TT 153)
                {
                    if (profile && DeleteEditorRaceSlot(&menu->editor, profile))
                    {
                        setStatus("CUSTOM RACE DELETED");
                        return MenuAction::SaveProfile;
                    }
                    return MenuAction::None;
                }
                if (menu->editorCursorRow == 6u && !pad.WasPressed(platform::kPadStart))
                {
                    enterMapPlacement();
                    return MenuAction::SelectionChanged;
                }
                menu->requestLaunchCustomRace = true;
                return MenuAction::LaunchCustomRace;
            }
            break;
        }

        default:
            break;
    }

    if (pad.WasPressed(platform::kPadBack) && menu->activeTab != TopMenuTab::QuickPlay)
    {
        menu->activeTab = TopMenuTab::QuickPlay;
        return MenuAction::TabChanged;
    }
    return MenuAction::None;
}

PauseAction StepPauseMenuInput(IngameMenuState* menu, const platform::PadState& pad,
                               uint32_t vehicleCount, uint32_t eventCount, uint32_t weatherCount)
{
    if (!menu)
        return PauseAction::None;

    if (!menu->pauseOpen)
    {
        if (pad.WasPressed(platform::kPadStart))
        {
            menu->pauseOpen = true;
            menu->pauseCursorRow = 0u;
        }
        return PauseAction::None;
    }

    if (pad.WasPressed(platform::kPadBack) || pad.WasPressed(platform::kPadStart))
    {
        menu->pauseOpen = false;
        return PauseAction::Resume;
    }

    if (pad.WasPressed(platform::kPadUp))
        menu->pauseCursorRow = WrapCycle(menu->pauseCursorRow, -1, kPauseMenuRowCount);
    else if (pad.WasPressed(platform::kPadDown))
        menu->pauseCursorRow = WrapCycle(menu->pauseCursorRow, +1, kPauseMenuRowCount);

    if (pad.WasPressed(platform::kPadSquare))
    {
        ++menu->selectedLiveryIdx;
        return PauseAction::SwitchVehicle;
    }

    int32_t horiz = 0;
    bool usedShoulder = false;
    if (pad.WasPressed(platform::kPadLeft))
        horiz = -1;
    else if (pad.WasPressed(platform::kPadRight))
        horiz = +1;
    else if (pad.WasPressed(platform::kPadL1))
    {
        horiz = -1;
        usedShoulder = true;
    }
    else if (pad.WasPressed(platform::kPadR1))
    {
        horiz = +1;
        usedShoulder = true;
    }

    if (horiz != 0)
    {
        switch (menu->pauseCursorRow)
        {
            case 2u:
                if (eventCount > 0u)
                {
                    const int32_t step = (usedShoulder && eventCount > 20u) ? (horiz * 10) : horiz;
                    menu->selectedEventIdx = WrapCycle(menu->selectedEventIdx, step, eventCount);
                    return PauseAction::SwitchEvent;
                }
                break;
            case 3u:
                if (vehicleCount > 0u)
                {
                    menu->selectedVehicleIdx = WrapCycle(menu->selectedVehicleIdx, horiz, vehicleCount);
                    return PauseAction::SwitchVehicle;
                }
                break;
            case 4u:
                if (weatherCount > 0u)
                {
                    menu->selectedWeatherIdx = WrapCycle(menu->selectedWeatherIdx, horiz, weatherCount);
                    return PauseAction::WeatherChanged;
                }
                break;
            default:
                break;
        }
    }

    if (pad.WasPressed(platform::kPadConfirm))
    {
        switch (menu->pauseCursorRow)
        {
            case 0u:
                menu->pauseOpen = false;
                return PauseAction::Resume;
            case 1u:
                menu->pauseOpen = false;
                return PauseAction::RestartEvent;
            case 2u:
                menu->pauseOpen = false;
                return PauseAction::SwitchEvent;
            case 3u:
                menu->pauseOpen = false;
                return PauseAction::SwitchVehicle;
            case 4u:
                return PauseAction::WeatherChanged;
            case 5u:
                menu->pauseOpen = false;
                return PauseAction::ReturnToMainMenu;
            default:
                break;
        }
    }
    return PauseAction::None;
}

PauseAction StepPauseMenuInputExtended(IngameMenuState* menu, const platform::PadState& pad)
{
    if (!menu)
        return PauseAction::None;

    menu->extendedPauseMode = true;
    if (!menu->pauseOpen)
    {
        if (pad.WasPressed(platform::kPadStart))
        {
            menu->pauseOpen = true;
            menu->pauseCursorRow = 0u;
        }
        return PauseAction::None;
    }

    if (pad.WasPressed(platform::kPadBack) || pad.WasPressed(platform::kPadStart))
    {
        menu->pauseOpen = false;
        return PauseAction::Resume;
    }

    if (pad.WasPressed(platform::kPadUp))
        menu->pauseCursorRow = WrapCycle(menu->pauseCursorRow, -1, kExtendedPauseMenuRowCount);
    else if (pad.WasPressed(platform::kPadDown))
        menu->pauseCursorRow = WrapCycle(menu->pauseCursorRow, +1, kExtendedPauseMenuRowCount);

    if (pad.WasPressed(platform::kPadConfirm))
    {
        menu->pauseOpen = false;
        switch (menu->pauseCursorRow)
        {
            case 0u: return PauseAction::Resume;
            case 1u: return PauseAction::RestartEvent;
            case 2u:
                menu->screen = MenuScreen::TopMenu;
                menu->activeTab = TopMenuTab::WorldMap;
                return PauseAction::OpenWorldMap;
            case 3u:
                menu->screen = MenuScreen::TopMenu;
                menu->activeTab = TopMenuTab::GarageDriver;
                return PauseAction::OpenGarage;
            case 4u:
                menu->requestTeleportToCamp = true;
                return PauseAction::TeleportToCamp;
            case 5u:
                menu->screen = MenuScreen::TopMenu;
                menu->activeTab = TopMenuTab::Options;
                return PauseAction::OpenOptions;
            case 6u:
            default:
                menu->screen = MenuScreen::TopMenu;
                menu->activeTab = TopMenuTab::QuickPlay;
                return PauseAction::ReturnToMainMenu;
        }
    }
    return PauseAction::None;
}

// ---------------------------------------------------------------------------------------------------------
// 5. Retail Shared UI Atlas (DATAS/SHARED.DPC "interface" group 0xE876C7F5)
// ---------------------------------------------------------------------------------------------------------

bool ComputeUiBitmapColorStats(const uint8_t* pixels, size_t pixelBytes,
                               int32_t width, int32_t height, uint8_t formatCode,
                               SharedUiBitmapInfo* out)
{
    if (!pixels || !out || width < 4 || height < 4)
        return false;
    const bool isDxt1 = (formatCode == 14u);
    const bool isDxt3 = (formatCode == 15u);
    const bool isDxt5 = (formatCode == 16u);
    if (!isDxt1 && !isDxt3 && !isDxt5)
        return false;

    const size_t bw = static_cast<size_t>((width + 3) / 4);
    const size_t bh = static_cast<size_t>((height + 3) / 4);
    const size_t blkBytes = isDxt1 ? 8u : 16u;
    const size_t totalBlocks = bw * bh;
    if (totalBlocks == 0u || pixelBytes < totalBlocks * blkBytes)
        return false;

    double sumR = 0.0;
    double sumG = 0.0;
    double sumB = 0.0;
    double sumA = 0.0;
    size_t opaqueCount = 0u;
    size_t sampled = 0u;

    const size_t stride = (totalBlocks > 4096u) ? (totalBlocks / 4096u) : 1u;
    for (size_t i = 0u; i < totalBlocks; i += stride)
    {
        const uint8_t* p = pixels + i * blkBytes;
        double a = 255.0;
        if (isDxt5)
        {
            a = 0.5 * (static_cast<double>(p[0]) + static_cast<double>(p[1]));
            p += 8;
        }
        else if (isDxt3)
        {
            double acc = 0.0;
            for (int b = 0; b < 8; ++b)
                acc += static_cast<double>((p[b] & 0x0Fu) + (p[b] >> 4));
            a = (acc / 16.0) * (255.0 / 15.0);
            p += 8;
        }

        const uint16_t c0 = static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
        const uint16_t c1 = static_cast<uint16_t>(p[2] | (static_cast<uint16_t>(p[3]) << 8));
        auto unpack565 = [](uint16_t c, double* r, double* g, double* b) {
            *r = static_cast<double>((c >> 11) & 31u) * (255.0 / 31.0);
            *g = static_cast<double>((c >> 5) & 63u) * (255.0 / 63.0);
            *b = static_cast<double>(c & 31u) * (255.0 / 31.0);
        };
        double r0 = 0.0, g0 = 0.0, b0 = 0.0;
        double r1 = 0.0, g1 = 0.0, b1 = 0.0;
        unpack565(c0, &r0, &g0, &b0);
        unpack565(c1, &r1, &g1, &b1);

        if (isDxt1 && c0 <= c1)
        {
            const uint32_t bits = static_cast<uint32_t>(p[4]) |
                                  (static_cast<uint32_t>(p[5]) << 8) |
                                  (static_cast<uint32_t>(p[6]) << 16) |
                                  (static_cast<uint32_t>(p[7]) << 24);
            uint32_t transparent = 0u;
            for (int px = 0; px < 16; ++px)
            {
                if (((bits >> (px * 2)) & 3u) == 3u)
                    ++transparent;
            }
            a = static_cast<double>(16u - transparent) * (255.0 / 16.0);
        }

        sumR += 0.5 * (r0 + r1);
        sumG += 0.5 * (g0 + g1);
        sumB += 0.5 * (b0 + b1);
        sumA += a;
        if (a > 20.0)
            ++opaqueCount;
        ++sampled;
    }

    if (sampled == 0u)
        return false;

    out->meanR = static_cast<float>(sumR / static_cast<double>(sampled));
    out->meanG = static_cast<float>(sumG / static_cast<double>(sampled));
    out->meanB = static_cast<float>(sumB / static_cast<double>(sampled));
    out->meanA = static_cast<float>(sumA / static_cast<double>(sampled));
    out->opaqueFrac = static_cast<float>(opaqueCount) / static_cast<float>(sampled);
    out->hasPixels = true;
    return true;
}

namespace
{

float EntryLuma(const SharedUiBitmapInfo& e)
{
    return 0.299f * e.meanR + 0.587f * e.meanG + 0.114f * e.meanB;
}

int32_t FindEntryByBmLink(const std::vector<SharedUiBitmapInfo>& entries, uint32_t bmLinkId)
{
    if (bmLinkId == 0u)
        return -1;
    for (size_t i = 0u; i < entries.size(); ++i)
    {
        if (entries[i].bmLinkId == bmLinkId)
            return static_cast<int32_t>(i);
    }
    return -1;
}

int32_t FindBestFallbackForSlot(const std::vector<SharedUiBitmapInfo>& entries,
                                SharedUiSlot slot,
                                int32_t avoidIdx)
{
    int32_t bestIdx = -1;
    float bestScore = -1.0e9f;

    for (size_t i = 0u; i < entries.size(); ++i)
    {
        const SharedUiBitmapInfo& e = entries[i];
        if (e.width <= 0 || e.height <= 0)
            continue;
        const float luma = EntryLuma(e);
        const float op = e.hasPixels ? e.opaqueFrac : 0.7f;
        const float aspect = static_cast<float>(e.width) / static_cast<float>(e.height);
        const float warmth = e.meanR - e.meanB;
        float score = -1.0e9f;

        switch (slot)
        {
            case SharedUiSlot::MenuTopBanner:
                if (e.width == 1024 && e.height == 128 && op >= 0.65f && luma < 50.0f)
                    score = 100.0f + op * 30.0f - luma * 0.6f;
                else if (aspect >= 6.0f && aspect <= 12.0f && e.width >= 512 && op >= 0.6f && luma < 55.0f)
                    score = 20.0f + op * 20.0f - luma * 0.5f;
                break;

            case SharedUiSlot::MenuBottomBanner:
                if (e.width == 1024 && e.height == 64 && op >= 0.55f && luma < 55.0f)
                    score = 100.0f + op * 25.0f - luma * 0.4f;
                else if (aspect >= 10.0f && e.width >= 512 && op >= 0.5f && luma < 55.0f)
                    score = 20.0f + op * 15.0f;
                break;

            case SharedUiSlot::MenuRowStrip:
                if (e.width == 1024 && e.height == 128 && op >= 0.45f && luma < 65.0f)
                    score = 90.0f + op * 15.0f + warmth * 0.8f - std::fabs(luma - 22.0f) * 0.6f;
                else if (aspect >= 5.0f && e.width >= 512 && op >= 0.45f && luma < 65.0f)
                    score = 20.0f + op * 10.0f + warmth * 0.4f;
                break;

            case SharedUiSlot::MenuSelectBar:
                if (e.width == 512 && e.height == 64 && op >= 0.4f && e.meanR > e.meanG + 8.0f && e.meanG > e.meanB + 8.0f)
                    score = 100.0f + op * 20.0f + warmth * 0.8f;
                else if (aspect >= 4.0f && aspect <= 12.0f && e.meanR > e.meanG + 10.0f && warmth > 25.0f && op >= 0.4f)
                    score = 25.0f + op * 15.0f + warmth * 0.5f;
                break;

            case SharedUiSlot::MenuSelectHalo:
                if (e.width == 128 && e.height == 128 && op >= 0.45f && e.meanR > 150.0f && e.meanR > e.meanG + 35.0f)
                    score = 100.0f + op * 20.0f + (e.meanR - e.meanB) * 0.4f;
                else if (std::fabs(aspect - 1.0f) < 0.25f && e.meanR > 120.0f && warmth > 40.0f && op >= 0.35f)
                    score = 20.0f + warmth * 0.4f;
                break;

            case SharedUiSlot::InfoBox:
                if (e.width == 1024 && e.height == 128 && op >= 0.45f && luma < 65.0f)
                    score = 95.0f + op * 20.0f + warmth * 0.5f;
                else if (aspect >= 5.0f && aspect <= 10.0f && e.width >= 512 && op >= 0.45f && luma < 65.0f)
                    score = 20.0f + op * 12.0f;
                break;

            case SharedUiSlot::HudRankBanner:
                if (e.width == 256 && e.height == 32 && op >= 0.55f && e.meanR > e.meanG + 15.0f && warmth > 20.0f)
                    score = 100.0f + op * 20.0f + warmth * 0.9f;
                else if (aspect >= 5.0f && aspect <= 10.0f && e.width <= 512 && e.meanR > e.meanG + 15.0f && op >= 0.5f)
                    score = 25.0f + warmth * 0.6f;
                break;

            case SharedUiSlot::HudTimerBar:
                if (e.width == 256 && e.height == 32 && op >= 0.55f && luma < 50.0f && std::fabs(warmth) < 20.0f)
                    score = 100.0f + op * 25.0f - luma * 0.4f;
                else if (aspect >= 5.0f && aspect <= 10.0f && e.width <= 512 && luma < 55.0f && op >= 0.5f)
                    score = 20.0f + op * 15.0f;
                break;

            case SharedUiSlot::HudWideBar:
                if (e.width == 512 && e.height == 32 && op >= 0.65f && luma < 60.0f && std::fabs(warmth) < 20.0f)
                    score = 100.0f + op * 30.0f - std::fabs(luma - 28.0f) * 0.5f;
                else if (aspect >= 10.0f && e.width >= 256 && luma < 65.0f && op >= 0.55f)
                    score = 20.0f + op * 15.0f;
                break;

            case SharedUiSlot::RadarVignette:
                if (e.width == 128 && e.height == 256 && op >= 0.3f && luma < 35.0f)
                    score = 100.0f + op * 20.0f - luma * 0.6f;
                else if (aspect <= 0.65f && e.height >= 128 && luma < 40.0f && op >= 0.25f)
                    score = 20.0f + op * 15.0f;
                break;

            case SharedUiSlot::FuelIcon:
                if (e.width == 64 && e.height == 128 && op >= 0.65f && luma > 120.0f)
                    score = 100.0f + op * 30.0f + luma * 0.1f;
                else if (aspect <= 0.65f && e.width <= 128 && op >= 0.5f && luma > 100.0f)
                    score = 20.0f + op * 20.0f;
                break;

            default:
                break;
        }

        if (score > -1.0e8f)
        {
            if (static_cast<int32_t>(i) == avoidIdx)
                score -= 25.0f;
            if (score > bestScore)
            {
                bestScore = score;
                bestIdx = static_cast<int32_t>(i);
            }
        }
    }
    return bestIdx;
}

} // namespace

uint32_t ResolveSharedUiSlots(SharedUiCatalogReport* report)
{
    if (!report)
        return 0u;

    static const uint32_t kKnownBmIds[kSharedUiSlotCount] = {
        kUiBmMenuTopBanner,
        kUiBmMenuBottomBanner,
        kUiBmMenuRowStrip,
        kUiBmMenuSelectBar,
        kUiBmMenuSelectHalo,
        kUiBmInfoBox,
        kUiBmHudRankBanner,
        kUiBmHudTimerBar,
        kUiBmHudWideBar,
        kUiBmRadarVignette,
        kUiBmFuelIcon,
    };

    uint32_t resolved = 0u;
    for (size_t s = 0u; s < kSharedUiSlotCount; ++s)
    {
        report->slotEntryIndex[s] = -1;
        report->slotMatLinkId[s] = 0u;
        report->slotBmLinkId[s] = 0u;

        int32_t idx = FindEntryByBmLink(report->entries, kKnownBmIds[s]);
        if (idx < 0)
        {
            const int32_t avoid = (s == static_cast<size_t>(SharedUiSlot::InfoBox))
                ? report->slotEntryIndex[static_cast<size_t>(SharedUiSlot::MenuTopBanner)]
                : -1;
            idx = FindBestFallbackForSlot(report->entries, static_cast<SharedUiSlot>(s), avoid);
        }

        if (idx >= 0 && static_cast<size_t>(idx) < report->entries.size())
        {
            report->slotEntryIndex[s] = idx;
            report->slotMatLinkId[s] = report->entries[static_cast<size_t>(idx)].matLinkId;
            report->slotBmLinkId[s] = report->entries[static_cast<size_t>(idx)].bmLinkId;
            ++resolved;
        }
    }
    report->resolvedSlotCount = resolved;

    static const uint32_t kKnownIconBmIds[kSharedUiIconSlotCount] = {
        kUiBmTopMenuLastIcon,
        kUiBmTopMenuGarageIcon,
        kUiBmTopMenuMapIcon,
        kUiBmTopMenuProfileIcon,
        kUiBmTopMenuOptionsIcon,
        kUiBmTopMenuEditorIcon,
        kUiBmHaloIconeHaut,
        kUiBmMapFuelIcon,
        kUiBmGaragePerfGrey,
        kUiBmGaragePerfYellow,
    };

    uint32_t resolvedIcons = 0u;
    for (size_t i = 0u; i < kSharedUiIconSlotCount; ++i)
    {
        report->iconEntryIndex[i] = -1;
        report->iconMatLinkId[i] = 0u;
        report->iconBmLinkId[i] = 0u;
        const int32_t idx = FindEntryByBmLink(report->entries, kKnownIconBmIds[i]);
        if (idx >= 0 && static_cast<size_t>(idx) < report->entries.size())
        {
            report->iconEntryIndex[i] = idx;
            report->iconMatLinkId[i] = report->entries[static_cast<size_t>(idx)].matLinkId;
            report->iconBmLinkId[i] = report->entries[static_cast<size_t>(idx)].bmLinkId;
            ++resolvedIcons;
        }
    }
    report->resolvedIconCount = resolvedIcons;

    return resolved;
}

#ifdef __vita__

void NormalizeUiMaterialParams(DpcMaterial* mat)
{
    if (!mat)
        return;
    // base.phl ph_2d applies MODULATE2X (tex * vertexColor * 2.0): keep diffuse = (1,1,1),
    // opacity = 1.0, emissive = (0,0,0), and enable kMatFlagBlend (0x20) so DXT5 alpha blends cleanly.
    // rawParams is the record from +0x0C on (EngineMaterial: diffuse +0x0C, opacity +0x18, emissive +0x1C, flags +0x48).
    constexpr uint32_t kRaw = 0x0Cu;
    mat->diffuse = {1.0f, 1.0f, 1.0f};
    mat->opacity = 1.0f;
    mat->emissive = {0.0f, 0.0f, 0.0f};
    mat->flags |= bitmap::kMatFlagBlend;
    std::memcpy(mat->rawParams + 0x0Cu - kRaw, &mat->diffuse, sizeof(mat->diffuse));
    std::memcpy(mat->rawParams + bitmap::kMatOffFade - kRaw, &mat->opacity, sizeof(mat->opacity));
    std::memcpy(mat->rawParams + 0x1Cu - kRaw, &mat->emissive, sizeof(mat->emissive));
    std::memcpy(mat->rawParams + bitmap::kMatOffFlags - kRaw, &mat->flags, sizeof(mat->flags));
}

// Trims 512x512+ UI bitmaps down to maxDim (256x256) by dropping top DXT mip levels so UI CDRAM/LPDDR stays < 2.5 MiB.
void TrimUiBitmapToMaxDim(DpcBitmap* bm, int32_t maxDim)
{
    if (!bm || !bm->bodyLoaded || bm->pixels.empty() || bm->kind != 0u || maxDim < 64)
        return;
    const uint8_t fmt = bm->formatCode;
    if (fmt != 14u && fmt != 15u && fmt != 16u && fmt != 17u)
        return;
    const size_t blockBytes = (fmt == 14u) ? 8u : 16u;

    int32_t w = bm->width;
    int32_t h = bm->height;
    uint32_t mips = static_cast<uint32_t>(bm->mipsMinusOne) + 1u;
    if ((w <= maxDim && h <= maxDim) || mips <= 1u)
        return;

    auto mipBytesFor = [&](int32_t mw, int32_t mh) -> size_t {
        const size_t bx = static_cast<size_t>((mw > 1 ? mw + 3 : 4) / 4);
        const size_t by = static_cast<size_t>((mh > 1 ? mh + 3 : 4) / 4);
        return (bx > 0u ? bx : 1u) * (by > 0u ? by : 1u) * blockBytes;
    };

    size_t skipBytes = 0u;
    while ((w > maxDim || h > maxDim) && mips > 1u)
    {
        const size_t curBytes = mipBytesFor(w, h);
        const int32_t nextW = (w > 1) ? (w >> 1) : 1;
        const int32_t nextH = (h > 1) ? (h >> 1) : 1;
        const size_t nextBytes = mipBytesFor(nextW, nextH);
        if (skipBytes + curBytes + nextBytes > bm->pixels.size())
            break;
        skipBytes += curBytes;
        w = nextW;
        h = nextH;
        --mips;
    }
    if (skipBytes == 0u)
        return;

    size_t chainBytes = 0u;
    uint32_t validMips = 0u;
    for (uint32_t l = 0u; l < mips; ++l)
    {
        const int32_t lw = (w >> l) > 0 ? (w >> l) : 1;
        const int32_t lh = (h >> l) > 0 ? (h >> l) : 1;
        const size_t lb = mipBytesFor(lw, lh);
        if (skipBytes + chainBytes + lb > bm->pixels.size())
            break;
        chainBytes += lb;
        ++validMips;
    }
    if (validMips == 0u || chainBytes == 0u)
        return;

    std::vector<uint8_t> trimmed(bm->pixels.begin() + static_cast<ptrdiff_t>(skipBytes),
                                 bm->pixels.begin() + static_cast<ptrdiff_t>(skipBytes + chainBytes));
    bm->pixels.swap(trimmed);
    bm->width = w;
    bm->height = h;
    bm->mipsMinusOne = static_cast<uint8_t>(validMips - 1u);
    bm->declaredDataSize = static_cast<int32_t>(bm->pixels.size());

    const uint16_t kind2D = 0u;
    std::memcpy(bm->rawHeader28 + 0x00u, &kind2D, 2u);
    std::memcpy(bm->rawHeader28 + 0x02u, &bm->width, 4u);
    std::memcpy(bm->rawHeader28 + 0x06u, &bm->height, 4u);
    std::memcpy(bm->rawHeader28 + 0x0Au, &bm->declaredDataSize, 4u);
    bm->rawHeader28[0x0Eu] = bm->filterFlags ? bm->filterFlags : 4u;
    bm->rawHeader28[0x17u] = bm->mipsMinusOne;
    bm->rawHeader28[0x1Au] = bm->formatCode;
}

namespace
{

const EngineMaterial* FindUploadedUiMaterialByLinkId(const GxmUploadedScene& gpu, uint32_t matLinkId)
{
    if (matLinkId == 0u)
        return nullptr;
    constexpr size_t kMatStride = 0xC4u;
    for (size_t i = 0u; i < gpu.materialLinkIds.size(); ++i)
    {
        if (gpu.materialLinkIds[i] == matLinkId)
            return reinterpret_cast<const EngineMaterial*>(gpu.materialStorage.data() + i * kMatStride);
    }
    return nullptr;
}

} // namespace

namespace
{
// Bits. 1: the upright large pictures (map disc, dial face, name banner) draw only where they are not fully transparent;
// same picture, pixel for pixel. 2: the two needles too (a few pixels at their edges differ, as they are turned).
// 4: the dial face from its filtered 256 x 256 copy (a different picture, less aliasing). The copies cost 1 MiB and are
// only made when bit 4 is set as the atlas loads (perf.cfg).
tune::Tunable gHudCheap("hudcheap", 0);
} // namespace

bool LoadSharedUiAtlas(Renderer* r, const SharedArchiveCatalog& catalog,
                       uint32_t handleBase, SharedUiAtlas* out)
{
    if (!r || !out)
        return false;
    ReleaseSharedUiAtlas(r, out);

    SharedUiCatalogReport report;
    if (!InspectSharedUiCatalog(catalog, &report))
        return false;

    // Fetch only the unique resolved semantic UI materials & bitmaps to minimize Vita VRAM footprint.
    std::vector<uint32_t> addedMats;
    std::vector<uint32_t> addedBms;
    addedMats.reserve(kSharedUiSlotCount);
    addedBms.reserve(kSharedUiSlotCount);

    for (size_t s = 0u; s < kSharedUiSlotCount; ++s)
    {
        const uint32_t matLink = report.slotMatLinkId[s];
        const uint32_t bmLink = report.slotBmLinkId[s];
        if (matLink == 0u || bmLink == 0u)
            continue;
        if (std::find(addedMats.begin(), addedMats.end(), matLink) != addedMats.end())
            continue;

        DpcMaterial mat;
        if (!catalog.FindMaterialByLinkId(matLink, &mat))
            continue;
        NormalizeUiMaterialParams(&mat);
        out->scene.materials.push_back(mat);
        addedMats.push_back(matLink);

        if (std::find(addedBms.begin(), addedBms.end(), bmLink) == addedBms.end())
        {
            DpcBitmap bm;
            if (catalog.FetchBitmapByLinkId(bmLink, &bm) && !bm.pixels.empty())
            {
                out->scene.bitmaps.push_back(std::move(bm));
                addedBms.push_back(bmLink);
            }
        }
    }

    // Also fetch Stage E9c TopMenu / Garage icon slots
    for (size_t i = 0u; i < kSharedUiIconSlotCount; ++i)
    {
        const uint32_t matLink = report.iconMatLinkId[i];
        const uint32_t bmLink = report.iconBmLinkId[i];
        if (matLink == 0u || bmLink == 0u)
            continue;
        if (std::find(addedMats.begin(), addedMats.end(), matLink) != addedMats.end())
            continue;

        DpcMaterial mat;
        if (!catalog.FindMaterialByLinkId(matLink, &mat))
            continue;
        NormalizeUiMaterialParams(&mat);
        out->scene.materials.push_back(mat);
        addedMats.push_back(matLink);

        if (std::find(addedBms.begin(), addedBms.end(), bmLink) == addedBms.end())
        {
            DpcBitmap bm;
            if (catalog.FetchBitmapByLinkId(bmLink, &bm) && !bm.pixels.empty())
            {
                TrimUiBitmapToMaxDim(&bm, 256);
                out->scene.bitmaps.push_back(std::move(bm));
                addedBms.push_back(bmLink);
            }
        }
    }

    // Retail in-game HUD textures.
    uint32_t smallMatLink[kSharedUiHudSlotCount] = {};
    for (size_t i = 0u; i < kSharedUiHudSlotCount; ++i)
    {
        const uint32_t matLink = report.hudMatLinkId[i];
        const uint32_t bmLink = report.hudBmLinkId[i];
        if (matLink == 0u || std::find(addedMats.begin(), addedMats.end(), matLink) != addedMats.end())
            continue;
        DpcMaterial mat;
        DpcBitmap bm;
        if (!catalog.FindMaterialByLinkId(matLink, &mat) || !catalog.FetchBitmapByLinkId(bmLink, &bm) ||
            bm.pixels.empty())
            continue;
        NormalizeUiMaterialParams(&mat);
        // The 512x512 dial and overlays need no more than 256 texels on a 544-line screen.
        TrimUiBitmapToMaxDim(&bm, 256);
        const SharedUiHudSlot slot = static_cast<SharedUiHudSlot>(i);
        if (slot == SharedUiHudSlot::DialFace || slot == SharedUiHudSlot::DialFace5000 ||
            slot == SharedUiHudSlot::DialFace8000 || slot == SharedUiHudSlot::DialFaceOver ||
            slot == SharedUiHudSlot::RpmNeedle || slot == SharedUiHudSlot::DamageNeedle ||
            slot == SharedUiHudSlot::RadarFond || slot == SharedUiHudSlot::NameBanner)
            BuildHudAlphaShape(bm.pixels.data(), bm.pixels.size(), bm.width, bm.height, bm.formatCode,
                               &out->hudShapes[i]);
        out->scene.materials.push_back(mat);
        addedMats.push_back(matLink);
        const bool face = slot == SharedUiHudSlot::DialFace || slot == SharedUiHudSlot::DialFace5000 ||
                          slot == SharedUiHudSlot::DialFace8000 || slot == SharedUiHudSlot::DialFaceOver;
        // The faces have one level of 512 x 512, read at 2.6 times reduction: a second, filtered copy for hudcheap 4.
        std::vector<uint8_t> half;
        if (face && (gHudCheap.get() & 4) != 0 && bm.formatCode == 16u && bm.width > 256 &&
            HalveDxt5Picture(bm.pixels.data(), bm.pixels.size(), bm.width, bm.height, &half))
        {
            constexpr uint32_t kSmall = 0x5A11B256u; // links of the copies: the face's, mixed with this
            DpcBitmap small;
            small.linkId = bmLink ^ kSmall;
            small.nameCrc = bm.nameCrc ^ kSmall;
            small.width = bm.width / 2;
            small.height = bm.height / 2;
            small.declaredDataSize = static_cast<int32_t>(half.size());
            small.formatCode = 12u; // A8R8G8B8
            small.filterFlags = 4u;
            small.pixels = std::move(half);
            std::memcpy(small.rawHeader28 + 0x02u, &small.width, 4u);
            std::memcpy(small.rawHeader28 + 0x06u, &small.height, 4u);
            std::memcpy(small.rawHeader28 + 0x0Au, &small.declaredDataSize, 4u);
            small.rawHeader28[0x0Eu] = 4u;
            small.rawHeader28[0x1Au] = 12u;
            small.headerLoaded = small.bodyLoaded = true;
            BuildHudAlphaShape(small.pixels.data(), small.pixels.size(), small.width, small.height, small.formatCode,
                               &out->hudSmallShapes[i]);
            DpcMaterial copy = mat;
            copy.linkId = matLink ^ kSmall;
            copy.nameCrc = mat.nameCrc ^ kSmall;
            for (uint32_t& link : copy.textureLinkIds)
                if (link == bm.linkId || link == bmLink)
                    link = small.linkId;
            smallMatLink[i] = copy.linkId;
            out->scene.materials.push_back(copy);
            out->scene.bitmaps.push_back(std::move(small));
        }
        if (std::find(addedBms.begin(), addedBms.end(), bmLink) == addedBms.end())
        {
            out->scene.bitmaps.push_back(std::move(bm));
            addedBms.push_back(bmLink);
        }
    }

    if (out->scene.materials.empty() || out->scene.bitmaps.empty())
    {
        ReleaseSharedUiAtlas(r, out);
        return false;
    }

    if (!UploadSceneToGxm(r, out->scene, &out->gpu, handleBase, false, &out->scene))
    {
        ReleaseSharedUiAtlas(r, out);
        return false;
    }
    RegisterChaseCameraSceneHandles(&out->gpu);

    uint32_t boundCount = 0u;
    for (size_t s = 0u; s < kSharedUiSlotCount; ++s)
    {
        const EngineMaterial* matPtr = FindUploadedUiMaterialByLinkId(out->gpu, report.slotMatLinkId[s]);
        out->slots[s] = matPtr;
        if (matPtr)
            ++boundCount;
    }

    out->menuTopBanner    = out->Slot(SharedUiSlot::MenuTopBanner);
    out->menuBottomBanner = out->Slot(SharedUiSlot::MenuBottomBanner);
    out->menuRowStrip     = out->Slot(SharedUiSlot::MenuRowStrip);
    out->menuSelectBar    = out->Slot(SharedUiSlot::MenuSelectBar);
    out->menuSelectHalo   = out->Slot(SharedUiSlot::MenuSelectHalo);
    out->infoBox          = out->Slot(SharedUiSlot::InfoBox);
    out->hudRankBanner    = out->Slot(SharedUiSlot::HudRankBanner);
    out->hudTimerBar      = out->Slot(SharedUiSlot::HudTimerBar);
    out->hudWideBar       = out->Slot(SharedUiSlot::HudWideBar);
    out->radarVignette    = out->Slot(SharedUiSlot::RadarVignette);
    out->fuelIcon         = out->Slot(SharedUiSlot::FuelIcon);

    for (size_t i = 0u; i < kSharedUiIconSlotCount; ++i)
        out->icons[i] = FindUploadedUiMaterialByLinkId(out->gpu, report.iconMatLinkId[i]);
    for (size_t i = 0u; i < 6u; ++i)
        out->topMenuIcons[i] = out->icons[i];
    out->topMenuHalo      = out->icons[static_cast<size_t>(SharedUiIconSlot::HaloIconeHaut)];
    out->mapFuelIcon      = out->icons[static_cast<size_t>(SharedUiIconSlot::MapFuelIcon)];
    out->garagePerfGrey   = out->icons[static_cast<size_t>(SharedUiIconSlot::GaragePerfGrey)];
    out->garagePerfYellow = out->icons[static_cast<size_t>(SharedUiIconSlot::GaragePerfYellow)];

    uint32_t boundHud = 0u;
    for (size_t i = 0u; i < kSharedUiHudSlotCount; ++i)
    {
        out->hudSlots[i] = FindUploadedUiMaterialByLinkId(out->gpu, report.hudMatLinkId[i]);
        out->hudSmall[i] = FindUploadedUiMaterialByLinkId(out->gpu, smallMatLink[i]);
        if (out->hudSlots[i])
            ++boundHud;
    }
    out->resolvedHudCount = boundHud;

    out->resolvedSlotCount = boundCount;
    out->loaded = (boundCount > 0u);
    return out->loaded;
}

void ReleaseSharedUiAtlas(Renderer* r, SharedUiAtlas* atlas)
{
    if (!atlas)
        return;
    UnregisterChaseCameraSceneHandles(&atlas->gpu);
    if (r)
        ReleaseUploadedScene(r, &atlas->gpu);
    *atlas = SharedUiAtlas();
}

#endif // __vita__

// ---------------------------------------------------------------------------------------------------------
// 6. Portable retail HUD projections (compass marks, heading-up minimap, dial needles)
// ---------------------------------------------------------------------------------------------------------

float HudWrapPi(float a)
{
    constexpr float kPi = 3.14159265358979323846f;
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

float HudCompassAzimuth(float dx, float dz) { return std::atan2(dx, -dz); }

namespace
{
tune::Tunable gHudParts("hudparts", 0);
}
uint32_t HudPartsLeftOut() { return static_cast<uint32_t>(std::max(0, gHudParts.get())); }

bool BuildHudAlphaShape(const uint8_t* pixels, size_t bytes, int32_t width, int32_t height, uint8_t formatCode,
                        HudAlphaShape* out)
{
    *out = HudAlphaShape();
    if (!pixels || (formatCode != 16u && formatCode != 12u) || width < 4 || height < 4 || width > 4096 || height > 4096)
        return false;
    const int32_t across = (width + 3) / 4, down = (height + 3) / 4;
    const size_t need = formatCode == 12u ? static_cast<size_t>(width) * static_cast<size_t>(height) * 4u
                                          : static_cast<size_t>(across) * static_cast<size_t>(down) * 16u;
    if (bytes < need)
        return false;
    out->width = width;
    out->height = height;
    out->first.assign(static_cast<size_t>(height), static_cast<int16_t>(width));
    out->last.assign(static_cast<size_t>(height), static_cast<int16_t>(-1));
    if (formatCode == 12u)
    {
        for (int32_t y = 0; y < height; ++y)
            for (int32_t x = 0; x < width; ++x)
                if (pixels[(static_cast<size_t>(y) * width + x) * 4u + 3u] != 0u)
                {
                    out->first[y] = std::min(out->first[y], static_cast<int16_t>(x));
                    out->last[y] = std::max(out->last[y], static_cast<int16_t>(x));
                }
        return true;
    }
    for (int32_t by = 0; by < down; ++by)
        for (int32_t bx = 0; bx < across; ++bx)
        {
            const uint8_t* b = pixels + (static_cast<size_t>(by) * across + bx) * 16u;
            const uint32_t a0 = b[0], a1 = b[1];
            // The palette entries that are not exactly zero.
            uint32_t used = (a0 > 0u ? 1u : 0u) | (a1 > 0u ? 2u : 0u);
            for (uint32_t i = 2u; i < 8u; ++i)
                if (a0 > a1 ? (a0 | a1) > 0u : (i == 7u || (i < 6u && (a0 | a1) > 0u)))
                    used |= 1u << i;
            uint64_t bits = 0u;
            for (int i = 0; i < 6; ++i)
                bits |= static_cast<uint64_t>(b[2 + i]) << (8 * i);
            for (int32_t t = 0; t < 16; ++t)
            {
                const int32_t x = bx * 4 + t % 4, y = by * 4 + t / 4;
                if (x >= width || y >= height || !(used & (1u << ((bits >> (3 * t)) & 7u))))
                    continue;
                out->first[y] = std::min(out->first[y], static_cast<int16_t>(x));
                out->last[y] = std::max(out->last[y], static_cast<int16_t>(x));
            }
        }
    return true;
}

bool HalveDxt5Picture(const uint8_t* pixels, size_t bytes, int32_t width, int32_t height, std::vector<uint8_t>* out)
{
    if (!pixels || width < 8 || height < 8 || width % 4 != 0 || height % 4 != 0 ||
        bytes < static_cast<size_t>(width / 4) * static_cast<size_t>(height / 4) * 16u)
        return false;
    const int32_t w = width / 2, h = height / 2;
    // Sums per texel of the half picture: colour x alpha (and plain colour, for where all four are clear), alpha.
    std::vector<uint32_t> sum(static_cast<size_t>(w) * h * 7u, 0u);
    for (int32_t by = 0; by < height / 4; ++by)
        for (int32_t bx = 0; bx < width / 4; ++bx)
        {
            const uint8_t* b = pixels + (static_cast<size_t>(by) * (width / 4) + bx) * 16u;
            uint32_t alpha[8] = {b[0], b[1]};
            for (uint32_t i = 2u; i < 8u; ++i)
                alpha[i] = b[0] > b[1] ? ((8u - i) * b[0] + (i - 1u) * b[1] + 3u) / 7u
                           : i < 6u    ? ((6u - i) * b[0] + (i - 1u) * b[1] + 2u) / 5u
                                       : (i == 6u ? 0u : 255u);
            uint32_t colour[4][3];
            for (int c = 0; c < 2; ++c)
            {
                const uint32_t v = b[8 + 2 * c] | (static_cast<uint32_t>(b[9 + 2 * c]) << 8);
                colour[c][0] = (((v >> 11) & 31u) * 255u + 15u) / 31u;
                colour[c][1] = (((v >> 5) & 63u) * 255u + 31u) / 63u;
                colour[c][2] = ((v & 31u) * 255u + 15u) / 31u;
            }
            for (int k = 0; k < 3; ++k)
            {
                colour[2][k] = (2u * colour[0][k] + colour[1][k] + 1u) / 3u;
                colour[3][k] = (colour[0][k] + 2u * colour[1][k] + 1u) / 3u;
            }
            uint64_t alphaBits = 0u;
            for (int i = 0; i < 6; ++i)
                alphaBits |= static_cast<uint64_t>(b[2 + i]) << (8 * i);
            const uint32_t colourBits = b[12] | (static_cast<uint32_t>(b[13]) << 8) | (static_cast<uint32_t>(b[14]) << 16) |
                                        (static_cast<uint32_t>(b[15]) << 24);
            for (int32_t t = 0; t < 16; ++t)
            {
                const uint32_t a = alpha[(alphaBits >> (3 * t)) & 7u];
                const uint32_t* c = colour[(colourBits >> (2 * t)) & 3u];
                uint32_t* s = &sum[(static_cast<size_t>((by * 4 + t / 4) / 2) * w + (bx * 4 + t % 4) / 2) * 7u];
                for (int k = 0; k < 3; ++k)
                {
                    s[k] += c[k] * a;
                    s[3 + k] += c[k];
                }
                s[6] += a;
            }
        }
    out->resize(static_cast<size_t>(w) * h * 4u);
    for (size_t p = 0u; p < static_cast<size_t>(w) * h; ++p)
    {
        const uint32_t* s = &sum[p * 7u];
        uint8_t* d = out->data() + p * 4u; // stored B, G, R, A
        for (int k = 0; k < 3; ++k)
            d[2 - k] = static_cast<uint8_t>(s[6] ? (s[k] + s[6] / 2u) / s[6] : (s[3 + k] + 2u) / 4u);
        d[3] = static_cast<uint8_t>((s[6] + 2u) / 4u);
    }
    return true;
}

bool HudAlphaSpan(const HudAlphaShape& shape, float v0, float v1, float* u0, float* u1)
{
    const int32_t w = shape.width, h = shape.height;
    if (w <= 0 || h <= 0)
        return false;
    // The rows a linear read between v0 and v1 touches, and one more on each side; past an edge they wrap around.
    const int32_t from = static_cast<int32_t>(std::floor(v0 * static_cast<float>(h) - 0.5f)) - 1;
    const int32_t to = static_cast<int32_t>(std::floor(v1 * static_cast<float>(h) - 0.5f)) + 2;
    int32_t first = w, last = -1;
    for (int32_t y = from; y <= to; ++y)
    {
        const int32_t row = ((y % h) + h) % h;
        first = std::min<int32_t>(first, shape.first[row]);
        last = std::max<int32_t>(last, shape.last[row]);
    }
    if (last < first)
        return false;
    // A column at an edge can also be read from the other one (repeating textures): take the whole width then.
    const bool edge = first == 0 || last == w - 1;
    *u0 = edge ? 0.0f : std::max(0.0f, (static_cast<float>(first) - 1.0f) / static_cast<float>(w));
    *u1 = edge ? 1.0f : std::min(1.0f, (static_cast<float>(last) + 2.0f) / static_cast<float>(w));
    return true;
}

float HudCompassX(float relRad, float screenCentreX, float focalPx)
{
    return screenCentreX + focalPx * std::tan(relRad);
}

Vec2f HudRadarOffset(float dx, float dz, float headingAzimuth, float pxPerMeter)
{
    const float c = std::cos(headingAzimuth);
    const float s = std::sin(headingAzimuth);
    // forward = (s, -c), right = (c, s) on the (x, z) plane.
    const float right = dx * c + dz * s;
    const float fwd = dx * s - dz * c;
    return {right * pxPerMeter, -fwd * pxPerMeter};
}

float HudRadarScale(float speedMps)
{
    // 0.161 virtual px / m standing, 0.104 at 21 m/s: the covered radius grows linearly with speed.
    const float radius = std::min(1200.0f, 633.0f + 16.3f * std::fabs(speedMps));
    return 101.8f / radius;
}

float HudRadarStrokeScale(float speedMps)
{
    // Quad widths of the trace, standing and at 47 mph (21 m/s on the speedometer): 8.16 -> 4.84, 13.6 -> 8.04, 19.07 -> 11.28 px.
    const float radius = std::min(1200.0f, 633.0f + 20.9f * std::fabs(speedMps));
    return 101.8f / radius;
}

float HudRoadMetres(uint32_t roadType)
{
    // 0x0049EFE0 has 10, 15, 25, 35 and 50 for them; 2.4 m each by the quads of the trace.
    if (roadType <= 3u)
        return 24.0f; // hidden trails
    if (roadType <= 5u || roadType == 14u)
        return 36.0f; // trails, gulches
    if (roadType == 18u)
        return 120.0f; // highway
    return HudRoadLayerOfType(roadType) == HudRoadLayer::White ? 84.0f : 60.0f;
}

float HudRadarMaskAlpha(float radiusVirtual)
{
    static const float kR[7] = {51.0f, 57.0f, 64.0f, 70.0f, 76.0f, 83.0f, 1e9f};
    static const float kA[7] = {1.0f, 0.94f, 0.77f, 0.48f, 0.19f, 0.0f, 0.0f};
    if (radiusVirtual <= kR[0])
        return 1.0f;
    int i = 1;
    while (radiusVirtual > kR[i])
        ++i;
    if (i >= 6)
        return 0.0f;
    return kA[i - 1] + (kA[i] - kA[i - 1]) * (radiusVirtual - kR[i - 1]) / (kR[i] - kR[i - 1]);
}

float HudIconAlpha(float distanceMeters, float relRad)
{
    const float deg = std::fabs(relRad) * (180.0f / 3.14159265358979323846f);
    float g = 1.0f;
    if (deg > 29.0f)
        g = std::max(0.35f, 0.55f - (deg - 29.0f) * (0.20f / 11.0f));
    else if (deg > 10.0f)
        g = 1.0f - (deg - 10.0f) * (0.45f / 19.0f);
    float h = 1.0f;
    if (distanceMeters > 800.0f)
        h = std::max(0.0f, 1.0f - (distanceMeters - 800.0f) * (0.84f / 3750.0f));
    return 0.84f * g * h;
}

uint32_t HudNavArrows(int side, float seconds, HudNavArrow out[3])
{
    // The HUD element's rectangle: 90 % of the screen; the compass line 3.5 % of its height at the top of it.
    constexpr float kSafe = 0.9f;
    constexpr float kLeft = 1280.0f * (1.0f - kSafe) * 0.5f, kRight = 1280.0f - kLeft;
    constexpr float kLineY = 720.0f * ((1.0f - kSafe) * 0.5f + 0.5f * 0.035f);
    constexpr float kSize = 24.0f * kSafe, kStep = 1.1f * kSize;
    const int last = static_cast<int>(std::max(0.0f, seconds) * 10.0f) % 3;
    const float anchor = side < 0 ? kLeft + 1.1f * kSize - 0.5f * kSize : kRight - 3.3f * kSize - 0.5f * kSize;
    for (int i = 0; i <= last; ++i)
    {
        out[i].x = anchor + kStep * static_cast<float>(side < 0 ? i - last + 2 : last - i);
        out[i].y = kLineY - 0.5f * kSize;
        out[i].size = kSize;
        out[i].alpha = 1.0f - 0.3f * static_cast<float>(i);
    }
    return static_cast<uint32_t>(last + 1);
}

int HudNavSide(float right, float forward, float focalPx, float screenWidthPx)
{
    if (forward <= 0.0f)
        return right < 0.0f ? -1 : 1;
    const float x = 0.5f * screenWidthPx + focalPx * (right / forward);
    const float slack = 10.0f * 0.9f * screenWidthPx / 1280.0f;
    if (x < -slack)
        return -1;
    return x > screenWidthPx + slack ? 1 : 0;
}


float HudRpmNeedleDeg(float rpm, float maxRpm)
{
    if (!(maxRpm > 1.0f))
        return -100.0f;
    return rpm <= maxRpm ? -100.0f + 180.0f * (rpm / maxRpm) : 80.0f;
}

float HudDamageNeedleDeg(float damage01)
{
    return -130.0f + 230.0f * std::max(0.0f, std::min(1.0f, damage01));
}

int HudDialSkin(float maxRpm)
{
    if (maxRpm <= 5000.0f)
        return 2;
    if (maxRpm <= 7000.0f)
        return 3;
    return maxRpm <= 8000.0f ? 4 : 5;
}

SharedUiHudSlot HudMarkIcon(HudMark mark, bool minimap)
{
    switch (mark)
    {
    case HudMark::CareerBronze: return SharedUiHudSlot::IconCareerBronze;
    case HudMark::CareerSilver: return SharedUiHudSlot::IconCareerSilver;
    case HudMark::CareerGold: return SharedUiHudSlot::IconCareerGold;
    case HudMark::Challenge: return SharedUiHudSlot::IconChallenge;
    case HudMark::ChallengeWon: return SharedUiHudSlot::IconChallengeWon;
    case HudMark::Livery: return minimap ? SharedUiHudSlot::IconOrb : SharedUiHudSlot::IconLivery;
    case HudMark::Vista: return SharedUiHudSlot::IconVista;
    case HudMark::TruckVista: return SharedUiHudSlot::IconTruckVista;
    case HudMark::TruckLivery: return SharedUiHudSlot::IconTruckLivery;
    case HudMark::TruckChallenge: return SharedUiHudSlot::IconTruckChallenge;
    case HudMark::Maverick: return SharedUiHudSlot::IconMaverick;
    default: return SharedUiHudSlot::IconRaceStar;
    }
}

Vec3f HudMarkBeam(HudMark mark)
{
    switch (mark)
    {
    case HudMark::Livery:
    case HudMark::TruckLivery: return {0.016f, 1.0f, 1.0f};
    case HudMark::Vista:
    case HudMark::TruckVista: return {0.719f, 1.0f, 0.422f};
    case HudMark::Maverick: return {1.0f, 0.0f, 1.0f};
    default: return {1.0f, 0.298f, 0.047f};
    }
}

SharedUiHudSlot HudDialFaceSlot(float maxRpm)
{
    switch (HudDialSkin(maxRpm))
    {
    case 2: return SharedUiHudSlot::DialFace5000;
    case 4: return SharedUiHudSlot::DialFace8000;
    case 5: return SharedUiHudSlot::DialFaceOver;
    default: return SharedUiHudSlot::DialFace;
    }
}

uint32_t HudSpeedValue(const Vec3f& velocityMps, bool mph)
{
    const float length = std::sqrt(velocityMps.x * velocityMps.x + velocityMps.y * velocityMps.y +
                                   velocityMps.z * velocityMps.z);
    float v = length * 1.15f * 3.6f;
    if (mph)
        v *= 0.621371f;
    return static_cast<uint32_t>(v);
}

void HudOdometerDigits(float meters, bool mph, uint32_t* whole, uint32_t* tenth)
{
    const float d = std::max(0.0f, meters);
    uint32_t w, t;
    if (mph)
    {
        const float miles = d * 0.000621371f;
        w = static_cast<uint32_t>(miles);
        t = static_cast<uint32_t>((miles - static_cast<float>(w)) * 10.0f);
    }
    else
    {
        w = static_cast<uint32_t>(d * 0.001f);
        t = static_cast<uint32_t>((d - static_cast<float>(w) * 1000.0f) * 0.01f);
    }
    if (whole)
        *whole = w;
    if (tenth)
        *tenth = std::min(9u, t);
}

float HudOdometerStep(const Vec3f& velocityMps, float dt)
{
    return std::sqrt(velocityMps.x * velocityMps.x + velocityMps.y * velocityMps.y +
                     velocityMps.z * velocityMps.z) * dt;
}

float HudBannerAlpha(float secondsSinceStart)
{
    if (secondsSinceStart < 3.0f)
        return 1.0f;
    return std::max(0.0f, 4.0f - secondsSinceStart);
}

// 0x004A3750 draws in three passes: class 14 blue, then the classes with a value above 0 at +0xB4 of the table of
// 0x006F24A0 (earth; 0 to 3 at a tenth of the colour), last those with 0 (made roads: simple, double, race track, bridge,
// highway, runway) in white.
HudRoadLayer HudRoadLayerOfType(uint32_t roadType)
{
    if (roadType <= 3u)
        return HudRoadLayer::Dim;
    if (roadType == 14u)
        return HudRoadLayer::Blue;
    if ((roadType >= 10u && roadType <= 12u) || roadType == 15u || (roadType >= 17u && roadType <= 19u))
        return HudRoadLayer::White;
    return HudRoadLayer::Orange;
}


// ---------------------------------------------------------------------------------------------------------
// 6. Portable Text Measurement, MapHUD Radar Projector & PS Vita 2D Menu / HUD Drawers
// ---------------------------------------------------------------------------------------------------------

float MeasureTextWidthPx(const dpc::LoadedFont* font, const char* text)
{
    if (!text || !text[0])
        return 0.0f;
    if (!font || font->pageCount == 0u)
    {
        float w = 0.0f;
        const uint8_t* p = reinterpret_cast<const uint8_t*>(text);
        while (*p)
        {
            const uint8_t c = *p++;
            if (c == 0xB5u)
                continue;
            if (c == '^')
            {
                if (!p[0] || !p[1] || !p[2])
                    break;
                p += 3;
                continue;
            }
            w += 8.0f;
        }
        return w;
    }

    float width = 0.0f;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(text);
    while (*p)
    {
        const uint8_t c = *p++;
        if (c == 0xB5u)
            continue;
        if (c == '^')
        {
            if (!p[0] || !p[1] || !p[2])
                break;
            p += 3;
            continue;
        }
        if (c == ' ')
        {
            width += font->pages[0].glyphs[static_cast<uint8_t>(' ')].advance;
            continue;
        }
        int32_t pageIdx = -1;
        for (uint32_t pg = 0u; pg < font->pageCount; ++pg)
        {
            if (font->pages[pg].glyphs[c].visible != 0)
            {
                pageIdx = static_cast<int32_t>(pg);
                break;
            }
        }
        if (pageIdx < 0)
            pageIdx = 0;
        width += font->pages[pageIdx].glyphs[c].advance;
    }
    return width;
}

#ifdef __vita__

void DrawFittedText(Renderer* r, const dpc::LoadedFont* font,
                    float x, float y, float maxWidthPx,
                    const char* text, const Vec4f& baseColor, float z,
                    bool centerAlign, float maxScale)
{
    if (!r || !text || !text[0] || maxWidthPx <= 1.0f)
        return;

    const float capScale = std::max(0.35f, std::min(1.5f, maxScale));
    const float naturalW = MeasureTextWidthPx(font, text);
    const float fitScale = (naturalW > 1.0f) ? (maxWidthPx / naturalW) : capScale;
    const float scale = std::max(0.35f, std::min(capScale, fitScale));
    const float drawW = naturalW * scale;
    const float startX = centerAlign ? (x + (maxWidthPx - drawW) * 0.5f) : x;

    // Fast unscaled path delegates straight to DrawString / DrawStyledText.
    if (!font || font->pageCount == 0u)
    {
        r->Virtual77();
        const Vec2f pos = {std::floor(startX), std::floor(y)};
        r->DrawString(&pos, text, &baseColor, z, 0, 0);
        return;
    }

    float cursorX = std::floor(startX);
    const float cursorY = std::floor(y);
    Vec4f color = baseColor;
    bool outline = false;
    static const Vec4f kBlack = {0.0f, 0.0f, 0.0f, 1.0f};
    const uint8_t* p = reinterpret_cast<const uint8_t*>(text);

    while (*p)
    {
        const uint8_t c = *p++;
        if (c == 0xB5u)
        {
            outline = !outline;
            continue;
        }
        if (c == '^')
        {
            if (!p[0] || !p[1] || !p[2])
                break;
            color.x = static_cast<float>(p[0] - '0') * 0.1f * baseColor.x;
            color.y = static_cast<float>(p[1] - '0') * 0.1f * baseColor.y;
            color.z = static_cast<float>(p[2] - '0') * 0.1f * baseColor.z;
            p += 3;
            continue;
        }
        if (c == ' ')
        {
            cursorX += font->pages[0].glyphs[static_cast<uint8_t>(' ')].advance * scale;
            continue;
        }
        int32_t pageIdx = font->FindPageForChar(c);
        if (pageIdx < 0)
            pageIdx = 0;
        const dpc::LoadedFont::Page& page = font->pages[pageIdx];
        const FontGlyph& g = page.glyphs[c];
        if (!g.visible || !page.material)
        {
            cursorX += g.advance * scale;
            continue;
        }
        r->SetMaterial(page.material);
        const float gx0 = cursorX;
        const float gy0 = cursorY + static_cast<float>(g.yOffset) * scale;
        const float gx1 = gx0 + g.advance * scale;
        const float gy1 = gy0 + g.height * scale;
        const float uv0[2] = {g.u0, g.v0};
        const float uv1[2] = {g.u1, g.v1};
        if (outline)
        {
            const float off[4][2] = {{0.0f, -1.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}, {1.0f, 0.0f}};
            for (const auto& o : off)
            {
                const Vec2f s = {gx0 + o[0], gy0 + o[1]};
                const Vec2f e = {gx1 + o[0], gy1 + o[1]};
                r->DrawQuadRect(&s, &e, uv0, uv1, &kBlack, &kBlack, z, 0);
            }
        }
        const Vec2f s = {gx0, gy0};
        const Vec2f e = {gx1, gy1};
        r->DrawQuadRect(&s, &e, uv0, uv1, &color, &color, z, 0);
        cursorX = gx1;
    }
}

namespace
{

void DrawSolidRect(Renderer* r, const EngineMaterial* solidUiMat,
                   float x0, float y0, float x1, float y1, const Vec4f& col, float z)
{
    if (!r || !solidUiMat)
        return;
    r->SetMaterial(solidUiMat);
    const Vec2f p = {x0, y0};
    const Vec2f q = {x1, y1};
    r->DrawQuadRect(&p, &q, nullptr, nullptr, &col, &col, z, 0);
}

void DrawTexturedRect(Renderer* r, const EngineMaterial* mat, const EngineMaterial* fallbackMat,
                      float x0, float y0, float x1, float y1, const Vec4f& col, float z)
{
    if (!r)
        return;
    const EngineMaterial* useMat = mat ? mat : fallbackMat;
    if (!useMat)
        return;
    r->SetMaterial(useMat);
    const Vec2f p = {x0, y0};
    const Vec2f q = {x1, y1};
    const float uv0[2] = {0.0f, 0.0f};
    const float uv1[2] = {1.0f, 1.0f};
    r->DrawQuadRect(&p, &q, uv0, uv1, &col, &col, z, 0);
}

void DrawStyledText(Renderer* r, const dpc::LoadedFont* font, float x, float y,
                    const char* text, const Vec4f& baseColor, float z)
{
    if (!r || !text || !text[0])
        return;
    if (!font || font->pageCount == 0u)
    {
        r->Virtual77();
        const Vec2f pos = {std::floor(x), std::floor(y)};
        r->DrawString(&pos, text, &baseColor, z, 0, 0);
        return;
    }

    const float cursorY = std::floor(y);
    float cursorX = std::floor(x);
    float runStartX = cursorX;
    int32_t curPage = -1;
    bool curOutline = false;
    bool runInitOutline = false;
    bool curHasColor = false;
    char curColor[3] = {'9', '9', '9'};
    bool runInitHasColor = false;
    char runInitColor[3] = {'9', '9', '9'};

    char runBuf[256] = {};
    uint32_t runLen = 0u;

    auto flushRun = [&]() {
        if (runLen == 0u || curPage < 0)
            return;
        char fullBuf[272] = {};
        uint32_t fp = 0u;
        if (runInitOutline)
            fullBuf[fp++] = static_cast<char>(0xB5u);
        if (runInitHasColor)
        {
            fullBuf[fp++] = '^';
            fullBuf[fp++] = runInitColor[0];
            fullBuf[fp++] = runInitColor[1];
            fullBuf[fp++] = runInitColor[2];
        }
        std::memcpy(fullBuf + fp, runBuf, runLen);
        fullBuf[fp + runLen] = '\0';

        const dpc::LoadedFont::Page& page = font->pages[curPage];
        SetFont(page.material, page.glyphs);
        const Vec2f runPos = {runStartX, cursorY};
        r->DrawString(&runPos, fullBuf, &baseColor, z, 0, 0);
        runLen = 0u;
    };

    auto startRun = [&](int32_t pageIdx) {
        curPage = pageIdx;
        runStartX = cursorX;
        runInitOutline = curOutline;
        runInitHasColor = curHasColor;
        std::memcpy(runInitColor, curColor, 3);
        runLen = 0u;
    };

    const uint8_t* p = reinterpret_cast<const uint8_t*>(text);
    while (*p)
    {
        const uint8_t c = *p++;
        if (c == 0xB5u)
        {
            curOutline = !curOutline;
            if (curPage >= 0 && runLen > 0u && runLen + 2u < sizeof(runBuf))
                runBuf[runLen++] = static_cast<char>(c);
            else if (curPage >= 0 && runLen == 0u)
                runInitOutline = curOutline;
            continue;
        }
        if (c == '^')
        {
            if (!p[0] || !p[1] || !p[2])
                break;
            curHasColor = true;
            curColor[0] = static_cast<char>(p[0]);
            curColor[1] = static_cast<char>(p[1]);
            curColor[2] = static_cast<char>(p[2]);
            p += 3;
            if (curPage >= 0 && runLen > 0u && runLen + 5u < sizeof(runBuf))
            {
                runBuf[runLen++] = '^';
                runBuf[runLen++] = curColor[0];
                runBuf[runLen++] = curColor[1];
                runBuf[runLen++] = curColor[2];
            }
            else if (curPage >= 0 && runLen == 0u)
            {
                runInitHasColor = true;
                std::memcpy(runInitColor, curColor, 3);
            }
            continue;
        }
        if (c == ' ')
        {
            const int32_t spPage = (curPage >= 0) ? curPage : 0;
            if (curPage < 0)
                startRun(0);
            if (runLen + 2u < sizeof(runBuf))
                runBuf[runLen++] = ' ';
            cursorX += font->pages[spPage].glyphs[static_cast<uint8_t>(' ')].advance;
            continue;
        }
        int32_t wantPage = font->FindPageForChar(c);
        if (wantPage < 0)
            wantPage = 0;
        if (curPage != wantPage)
        {
            flushRun();
            startRun(wantPage);
        }
        if (runLen + 2u < sizeof(runBuf))
            runBuf[runLen++] = static_cast<char>(c);
        cursorX += font->pages[wantPage].glyphs[c].advance;
    }
    flushRun();
}

const char* MedalLabel(RaceMedal m)
{
    switch (m)
    {
        case RaceMedal::Gold:   return "GOLD";
        case RaceMedal::Silver: return "SILVER";
        case RaceMedal::Bronze: return "BRONZE";
        default:                return "FINISH";
    }
}

void FormatClockMMSS(float sec, char* out, size_t outSize)
{
    if (sec < 0.0f)
        sec = 0.0f;
    const uint32_t totalTenths = static_cast<uint32_t>(sec * 10.0f + 0.5f);
    const uint32_t mins = totalTenths / 600u;
    const uint32_t secs = (totalTenths / 10u) % 60u;
    const uint32_t tenths = totalTenths % 10u;
    std::snprintf(out, outSize, "%02u:%02u.%u",
                  static_cast<unsigned>(mins), static_cast<unsigned>(secs), static_cast<unsigned>(tenths));
}

} // namespace

namespace
{

void DrawOutlineBox(Renderer* r, float x0, float y0, float x1, float y1, const Vec4f& col, float z)
{
    const Vec2f tl = {x0, y0}, tr = {x1, y0}, br = {x1, y1}, bl = {x0, y1};
    r->DrawLine2D(&tl, &tr, &col, z);
    r->DrawLine2D(&tr, &br, &col, z);
    r->DrawLine2D(&br, &bl, &col, z);
    r->DrawLine2D(&bl, &tl, &col, z);
}

void DrawProgressBar(Renderer* r, const EngineMaterial* solidUiMat,
                     float x0, float y0, float x1, float y1, float frac,
                     const Vec4f& fillCol, float z)
{
    const float f = std::max(0.0f, std::min(1.0f, frac));
    DrawSolidRect(r, solidUiMat, x0, y0, x1, y1, {0.06f, 0.06f, 0.07f, 0.90f}, z + 0.01f);
    if (f > 0.005f)
        DrawSolidRect(r, solidUiMat, x0 + 1.0f, y0 + 1.0f, x0 + 1.0f + (x1 - x0 - 2.0f) * f, y1 - 1.0f, fillCol, z);
    DrawOutlineBox(r, x0, y0, x1, y1, {0.46f, 0.28f, 0.10f, 0.78f}, z - 0.01f);
}

void DrawMenuHeaderAndFooter(Renderer* r, const dpc::LoadedFont* uiFont,
                             const EngineMaterial* solidUiMat,
                             const SharedUiAtlas* uiAtlas,
                             const char* titleText,
                             const PlayerProfileSave& profile,
                             const char* hintText)
{
    const EngineMaterial* topBannerMat = (uiAtlas && uiAtlas->menuTopBanner) ? uiAtlas->menuTopBanner : nullptr;
    const EngineMaterial* botBannerMat = (uiAtlas && uiAtlas->menuBottomBanner) ? uiAtlas->menuBottomBanner : nullptr;
    const EngineMaterial* fuelIconMat  = (uiAtlas && uiAtlas->fuelIcon) ? uiAtlas->fuelIcon : nullptr;

    DrawSolidRect(r, solidUiMat, 0.0f, 10.0f, 960.0f, 46.0f, {0.05f, 0.05f, 0.06f, 0.88f}, 0.23f);
    if (topBannerMat)
        DrawTexturedRect(r, topBannerMat, solidUiMat, 0.0f, 8.0f, 960.0f, 48.0f, {0.50f, 0.48f, 0.45f, 0.94f}, 0.21f);
    DrawSolidRect(r, solidUiMat, 0.0f, 45.0f, 960.0f, 47.0f, {0.36f, 0.18f, 0.04f, 0.92f}, 0.19f);

    char tBuf[128] = {};
    std::snprintf(tBuf, sizeof(tBuf), "\xB5" "%s", titleText ? titleText : "FUEL");
    DrawStyledText(r, uiFont, 24.0f, 18.0f, tBuf, {0.52f, 0.49f, 0.42f, 1.0f}, 0.14f);

    if (fuelIconMat)
        DrawTexturedRect(r, fuelIconMat, solidUiMat, 650.0f, 13.0f, 668.0f, 42.0f, {0.50f, 0.36f, 0.14f, 0.95f}, 0.16f);
    char profLine[96] = {};
    std::snprintf(profLine, sizeof(profLine), "\xB5" "FUEL %u  STARS %u",
                  static_cast<unsigned>(profile.totalFuel), static_cast<unsigned>(profile.totalStars));
    DrawStyledText(r, uiFont, 676.0f, 18.0f, profLine, {0.50f, 0.41f, 0.20f, 1.0f}, 0.14f);

    DrawSolidRect(r, solidUiMat, 0.0f, 496.0f, 960.0f, 534.0f, {0.05f, 0.05f, 0.06f, 0.90f}, 0.23f);
    if (botBannerMat)
        DrawTexturedRect(r, botBannerMat, solidUiMat, 0.0f, 494.0f, 960.0f, 536.0f, {0.50f, 0.48f, 0.46f, 0.94f}, 0.21f);
    DrawSolidRect(r, solidUiMat, 0.0f, 495.0f, 960.0f, 496.5f, {0.34f, 0.17f, 0.04f, 0.90f}, 0.19f);

    char hBuf[160] = {};
    std::snprintf(hBuf, sizeof(hBuf), "\xB5" "%s", hintText ? hintText : "");
    DrawStyledText(r, uiFont, 24.0f, 507.0f, hBuf, {0.48f, 0.45f, 0.40f, 1.0f}, 0.14f);
}

void DrawTopMenuTabBar(Renderer* r, const dpc::LoadedFont* uiFont,
                       const EngineMaterial* solidUiMat,
                       const SharedUiAtlas* uiAtlas,
                       TopMenuTab activeTab,
                       const TrTextCatalog* trText)
{
    DrawSolidRect(r, solidUiMat, 16.0f, 50.0f, 944.0f, 94.0f, {0.04f, 0.04f, 0.05f, 0.80f}, 0.225f);
    DrawStyledText(r, uiFont, 22.0f, 64.0f, "\xB5" "[L1]", {0.50f, 0.38f, 0.16f, 1.0f}, 0.14f);
    DrawStyledText(r, uiFont, 898.0f, 64.0f, "\xB5" "[R1]", {0.50f, 0.38f, 0.16f, 1.0f}, 0.14f);

    const float barX0 = 76.0f;
    const float tabW = 135.0f;
    for (uint32_t i = 0u; i < static_cast<uint32_t>(TopMenuTab::Count); ++i)
    {
        const TopMenuTab t = static_cast<TopMenuTab>(i);
        const bool selected = (t == activeTab);
        const float x0 = barX0 + static_cast<float>(i) * tabW;
        const float x1 = x0 + tabW - 7.0f;
        const float y0 = 54.0f;
        const float y1 = 90.0f;

        if (selected)
        {
            if (uiAtlas && uiAtlas->topMenuHalo)
                DrawTexturedRect(r, uiAtlas->topMenuHalo, solidUiMat, x0 - 6.0f, y0 - 6.0f, x1 + 6.0f, y1 + 6.0f,
                                 {0.52f, 0.40f, 0.22f, 0.78f}, 0.205f);
            DrawSolidRect(r, solidUiMat, x0, y0, x1, y1, {0.30f, 0.14f, 0.03f, 0.92f}, 0.20f);
            DrawSolidRect(r, solidUiMat, x0, y1 - 3.0f, x1, y1, {0.50f, 0.30f, 0.05f, 1.0f}, 0.18f);
        }
        else
        {
            DrawSolidRect(r, solidUiMat, x0, y0, x1, y1, {0.07f, 0.07f, 0.08f, 0.80f}, 0.20f);
        }

        const EngineMaterial* iconMat = (uiAtlas && i < 6u) ? uiAtlas->topMenuIcons[i] : nullptr;
        if (iconMat)
        {
            DrawTexturedRect(r, iconMat, solidUiMat, x0 + 4.0f, y0 + 5.0f, x0 + 28.0f, y1 - 5.0f,
                             selected ? Vec4f{0.52f, 0.48f, 0.38f, 1.0f} : Vec4f{0.34f, 0.32f, 0.30f, 0.85f},
                             0.17f);
        }

        const char* rawLabel = TopMenuTabLabel(t, trText);
        if (t == TopMenuTab::QuickPlay)
            rawLabel = "GO NOW!";
        else if (t == TopMenuTab::RaceEditor)
            rawLabel = "EDITOR";
        char lbl[40] = {};
        std::snprintf(lbl, sizeof(lbl), "\xB5" "%s", rawLabel ? rawLabel : "TAB");
        const float textX = iconMat ? (x0 + 30.0f) : (x0 + 8.0f);
        const float availW = std::max(24.0f, (x1 - 5.0f) - textX);
        DrawFittedText(r, uiFont, textX, y0 + 10.0f, availW, lbl,
                       selected ? Vec4f{0.54f, 0.50f, 0.40f, 1.0f} : Vec4f{0.38f, 0.36f, 0.34f, 0.92f},
                       0.14f, !iconMat);
    }
}

} // namespace

void DrawFullMenuOverlay2D(Renderer* r,
                           const dpc::LoadedFont* fontSmall, const dpc::LoadedFont* fontLarge,
                           const EngineMaterial* solidUiMat, const EngineMaterial* splashMat,
                           const IngameMenuState& menu,
                           const CareerCatalog& career,
                           const std::vector<PlayableEvent>& events,
                           const PlayerProfileSave& profile,
                           uint32_t vehicleCount,
                           const char* vehArchiveName,
                           const char* weatherLabel,
                           const char* clockStr,
                           const HudVehicleMenuInfo* vehInfo,
                           const SharedUiAtlas* uiAtlas,
                           const TrTextCatalog* trText)
{
    if (!r || !solidUiMat)
        return;

    const dpc::LoadedFont* uiFont = fontSmall ? fontSmall : fontLarge;
    const dpc::LoadedFont* bigFont = fontLarge ? fontLarge : uiFont;
    const char* safeWeather = weatherLabel ? weatherLabel : "CLEAR";
    const char* safeClock = clockStr ? clockStr : "13:30";
    const char* safeVehArch = vehArchiveName ? vehArchiveName : "VEH.DPC";
    const uint32_t safeVehCount = (vehicleCount > 0u) ? vehicleCount : 1u;

    // 1. TitlePressStart screen (PressStart.tsc)
    if (menu.screen == MenuScreen::TitlePressStart)
    {
        DrawSolidRect(r, solidUiMat, 0.0f, 0.0f, 960.0f, 544.0f, {0.02f, 0.02f, 0.03f, 0.38f}, 0.24f);
        if (splashMat)
            DrawTexturedRect(r, splashMat, solidUiMat, 250.0f, 110.0f, 710.0f, 310.0f, {0.52f, 0.50f, 0.48f, 0.98f}, 0.20f);
        else
        {
            DrawSolidRect(r, solidUiMat, 260.0f, 140.0f, 700.0f, 260.0f, {0.05f, 0.05f, 0.06f, 0.86f}, 0.22f);
            DrawOutlineBox(r, 260.0f, 140.0f, 700.0f, 260.0f, {0.66f, 0.34f, 0.08f, 0.92f}, 0.20f);
            DrawStyledText(r, bigFont, 410.0f, 184.0f, "\xB5" "FUEL", {0.54f, 0.44f, 0.16f, 1.0f}, 0.14f);
        }

        const float pulse = 0.5f + 0.5f * std::sin(menu.animTimeSec * 4.2f);
        const float bAlpha = 0.55f + 0.40f * pulse;
        DrawSolidRect(r, solidUiMat, 280.0f, 388.0f, 680.0f, 434.0f, {0.14f, 0.07f, 0.02f, bAlpha}, 0.20f);
        DrawOutlineBox(r, 280.0f, 388.0f, 680.0f, 434.0f, {0.82f, 0.44f, 0.10f, bAlpha}, 0.18f);
        const char* pressStr = trText ? trText->GetText(230u, "PRESS START / CROSS") : "PRESS START / CROSS";
        char pBuf[96] = {};
        std::snprintf(pBuf, sizeof(pBuf), "\xB5" "%s", pressStr);
        DrawStyledText(r, uiFont, 344.0f, 403.0f, pBuf, {0.54f, 0.50f, 0.38f, bAlpha}, 0.14f);
        return;
    }

    const EngineMaterial* rowStripMat = (uiAtlas && uiAtlas->menuRowStrip) ? uiAtlas->menuRowStrip : nullptr;
    const EngineMaterial* selBarMat   = (uiAtlas && uiAtlas->menuSelectBar) ? uiAtlas->menuSelectBar : nullptr;
    const EngineMaterial* selHaloMat  = (uiAtlas && uiAtlas->menuSelectHalo) ? uiAtlas->menuSelectHalo : nullptr;
    const EngineMaterial* infoBoxMat  = (uiAtlas && uiAtlas->infoBox) ? uiAtlas->infoBox : nullptr;

    const char* tabHint = "L1/R1: TAB  D-PAD: NAV  CROSS: SELECT";
    if (menu.activeTab == TopMenuTab::GarageDriver)
        tabHint = "L1/R1: TAB  TRI: SUB-MODE  SQ: COLOR  CROSS: BUY/GO";
    else if (menu.activeTab == TopMenuTab::WorldMap)
        tabHint = "L1/R1: TAB  L/R: ZONE  U/D: EVT  TRI: FLT  SQ: GPS  SEL: DIFF  X: GO";
    else if (menu.activeTab == TopMenuTab::Profile)
        tabHint = "L1/R1: TAB  CROSS/SQ: SAVE PROFILE";
    else if (menu.activeTab == TopMenuTab::Options)
        tabHint = "L1/R1: TAB  U/D: ROW  L/R/CROSS: ADJUST";
    else if (menu.activeTab == TopMenuTab::RaceEditor)
        tabHint = menu.editor.editorMapPlacementActive
            ? "D-PAD/L-STK: MOVE  X: ADD PT  TRI: UNDO  L1/R1: ZOOM  O: SAVE"
            : "L1/R1: TAB  U/D: ROW  L/R: VALUE  SQ: MAP  TRI: NEW  X: OK";

    DrawMenuHeaderAndFooter(r, uiFont, solidUiMat, uiAtlas,
                            TopMenuTabLabel(menu.activeTab, trText), profile, tabHint);
    DrawTopMenuTabBar(r, uiFont, solidUiMat, uiAtlas, menu.activeTab, trText);

    // Optional transient status toast
    if (menu.statusBannerTimer > 0.0f && menu.statusBanner[0] != '\0')
    {
        DrawSolidRect(r, solidUiMat, 270.0f, 456.0f, 690.0f, 488.0f, {0.26f, 0.12f, 0.02f, 0.94f}, 0.12f);
        DrawOutlineBox(r, 270.0f, 456.0f, 690.0f, 488.0f, {0.86f, 0.50f, 0.12f, 0.96f}, 0.11f);
        char sb[112] = {};
        std::snprintf(sb, sizeof(sb), "\xB5" "%s", menu.statusBanner);
        DrawStyledText(r, uiFont, 294.0f, 464.0f, sb, {0.54f, 0.50f, 0.36f, 1.0f}, 0.10f);
    }

    auto drawRow = [&](float x0, float y0, float x1, float h, bool selected, const char* txt) {
        const float y1 = y0 + h;
        if (selected)
        {
            DrawSolidRect(r, solidUiMat, x0, y0, x1, y1, {0.24f, 0.11f, 0.02f, 0.90f}, 0.21f);
            if (selBarMat)
                DrawTexturedRect(r, selBarMat, solidUiMat, x0 - 2.0f, y0 - 2.0f, x1 + 2.0f, y1 + 2.0f,
                                 {0.52f, 0.44f, 0.34f, 0.96f}, 0.195f);
            if (selHaloMat)
                DrawTexturedRect(r, selHaloMat, solidUiMat, x0 - 18.0f, y0 - 8.0f, x0 + 42.0f, y1 + 8.0f,
                                 {0.50f, 0.42f, 0.30f, 0.72f}, 0.19f);
            DrawSolidRect(r, solidUiMat, x0, y0, x0 + 5.0f, y1, {0.52f, 0.30f, 0.06f, 1.0f}, 0.18f);
        }
        else
        {
            DrawSolidRect(r, solidUiMat, x0, y0, x1, y1, {0.06f, 0.06f, 0.07f, 0.84f}, 0.21f);
            if (rowStripMat)
                DrawTexturedRect(r, rowStripMat, solidUiMat, x0, y0, x1, y1, {0.48f, 0.46f, 0.44f, 0.86f}, 0.195f);
            DrawSolidRect(r, solidUiMat, x0, y0, x0 + 3.0f, y1, {0.20f, 0.14f, 0.10f, 0.80f}, 0.18f);
        }
        char buf[160] = {};
        std::snprintf(buf, sizeof(buf), "\xB5" "%s", txt ? txt : "");
        DrawFittedText(r, uiFont, x0 + 14.0f, y0 + (h - 18.0f) * 0.5f,
                       std::max(40.0f, (x1 - x0) - 24.0f), buf,
                       selected ? Vec4f{0.54f, 0.50f, 0.42f, 1.0f} : Vec4f{0.44f, 0.42f, 0.38f, 0.96f},
                       0.14f);
    };

    switch (menu.activeTab)
    {
        case TopMenuTab::QuickPlay:
        {
            // Keep right half [450..920, 140..480] completely clear for 3D vehicle turntable!
            const uint32_t evCount = static_cast<uint32_t>(events.size());
            const uint32_t evIdx = (evCount > 0u) ? (menu.selectedEventIdx % evCount) : 0u;
            const char* evName = (evCount > 0u) ? events[evIdx].idName.c_str() : "CHALGE1 HIGHWAY";

            DrawSolidRect(r, solidUiMat, 36.0f, 108.0f, 434.0f, 240.0f, {0.04f, 0.04f, 0.05f, 0.86f}, 0.22f);
            if (splashMat)
                DrawTexturedRect(r, splashMat, solidUiMat, 40.0f, 112.0f, 430.0f, 236.0f, {0.50f, 0.50f, 0.50f, 1.0f}, 0.20f);
            DrawOutlineBox(r, 36.0f, 108.0f, 434.0f, 240.0f, {0.72f, 0.38f, 0.10f, 0.85f}, 0.18f);

            const char* vName = (vehInfo && vehInfo->displayName && vehInfo->displayName[0])
                ? vehInfo->displayName
                : ((vehInfo && vehInfo->className && vehInfo->className[0]) ? vehInfo->className : safeVehArch);
            char spdBuf[32] = {};
            FormatSpeedDisplay(vehInfo ? vehInfo->topSpeedKmh : 140.0f, menu.options.useMph, spdBuf, sizeof(spdBuf));

            char r0[96] = {}, r1[96] = {}, r2[96] = {}, r3[96] = {};
            std::snprintf(r0, sizeof(r0), "LAUNCH EVENT");
            std::snprintf(r1, sizeof(r1), "VEH %u/%u %s %s",
                          static_cast<unsigned>((menu.selectedVehicleIdx % safeVehCount) + 1u),
                          static_cast<unsigned>(safeVehCount), vName, spdBuf);
            std::snprintf(r2, sizeof(r2), "< %u/%u %s >",
                          static_cast<unsigned>(evIdx + 1u),
                          static_cast<unsigned>(evCount > 0u ? evCount : 1u), evName);
            std::snprintf(r3, sizeof(r3), "< %s %s >", safeWeather, safeClock);

            drawRow(44.0f, 260.0f, 434.0f, 40.0f, menu.cursorRow == 0u, r0);
            drawRow(44.0f, 308.0f, 434.0f, 40.0f, menu.cursorRow == 1u, r1);
            drawRow(44.0f, 356.0f, 434.0f, 40.0f, menu.cursorRow == 2u, r2);
            drawRow(44.0f, 404.0f, 434.0f, 40.0f, menu.cursorRow == 3u, r3);
            break;
        }

        case TopMenuTab::GarageDriver:
        {
            // Keep right half [450..920, 140..480] completely clear for 3D turntable vehicle + PILOT.DPC rider!
            const char* subLabels[3] = {"VEHICLES & SHOP", "LIVERY & COLOR", "DRIVER OUTFIT"};
            for (uint32_t s = 0u; s < 3u; ++s)
            {
                const float sx0 = 36.0f + static_cast<float>(s) * 134.0f;
                const bool act = (static_cast<uint32_t>(menu.garageSubMode) == s);
                DrawSolidRect(r, solidUiMat, sx0, 108.0f, sx0 + 128.0f, 134.0f,
                              act ? Vec4f{0.34f, 0.16f, 0.03f, 0.94f} : Vec4f{0.07f, 0.07f, 0.08f, 0.84f}, 0.21f);
                char sl[32] = {};
                std::snprintf(sl, sizeof(sl), "\xB5" "%.12s", subLabels[s]);
                DrawStyledText(r, uiFont, sx0 + 8.0f, 114.0f, sl,
                               act ? Vec4f{0.54f, 0.50f, 0.38f, 1.0f} : Vec4f{0.38f, 0.36f, 0.34f, 0.90f}, 0.14f);
            }

            if (menu.garageSubMode == GarageSubMode::VehiclesShop)
            {
                const bool unlocked = (vehInfo ? vehInfo->unlocked : true) &&
                                      IsVehiclePurchased(profile, menu.selectedVehicleIdx);
                const uint32_t cost = vehInfo ? vehInfo->unlockFuelCost : 0u;
                const uint32_t reqStars = vehInfo ? vehInfo->requiredStars : 0u;
                const char* vName = (vehInfo && vehInfo->displayName && vehInfo->displayName[0])
                    ? vehInfo->displayName
                    : ((vehInfo && vehInfo->className) ? vehInfo->className : safeVehArch);

                char fRow[80] = {}, vRow[80] = {}, aRow[80] = {};
                std::snprintf(fRow, sizeof(fRow), "CATEGORY: < %s >", VehicleCategoryFilterLabel(menu.vehicleFilter));
                std::snprintf(vRow, sizeof(vRow), "VEH %u/%u: < %s >",
                              static_cast<unsigned>((menu.selectedVehicleIdx % safeVehCount) + 1u),
                              static_cast<unsigned>(safeVehCount), vName);
                if (unlocked)
                    std::snprintf(aRow, sizeof(aRow), "%s - CROSS TO RACE", trText ? trText->GetOwnedLabel() : "OWNED");
                else
                    std::snprintf(aRow, sizeof(aRow), "BUY: %u FUEL / %u STARS",
                                  static_cast<unsigned>(cost), static_cast<unsigned>(reqStars));

                drawRow(36.0f, 148.0f, 434.0f, 38.0f, menu.garageCursorRow == 0u, fRow);
                drawRow(36.0f, 194.0f, 434.0f, 38.0f, menu.garageCursorRow == 1u, vRow);
                drawRow(36.0f, 240.0f, 434.0f, 38.0f, menu.garageCursorRow == 2u, aRow);

                // GarageVehiclePerformanceInfos stat bars
                DrawSolidRect(r, solidUiMat, 36.0f, 292.0f, 434.0f, 452.0f, {0.05f, 0.05f, 0.06f, 0.86f}, 0.22f);
                DrawOutlineBox(r, 36.0f, 292.0f, 434.0f, 452.0f, {0.62f, 0.34f, 0.08f, 0.82f}, 0.20f);
                const char* statNames[4] = {"SPEED", "ACCEL", "GRIP", "HANDLING"};
                const float statVals[4] = {
                    vehInfo ? vehInfo->speedStat : 0.65f,
                    vehInfo ? vehInfo->accelStat : 0.55f,
                    vehInfo ? vehInfo->gripStat : 0.60f,
                    vehInfo ? vehInfo->handlingStat : 0.58f,
                };
                for (int si = 0; si < 4; ++si)
                {
                    const float sy = 310.0f + static_cast<float>(si) * 32.0f;
                    char sn[32] = {};
                    std::snprintf(sn, sizeof(sn), "\xB5" "%s", statNames[si]);
                    DrawStyledText(r, uiFont, 52.0f, sy + 2.0f, sn, {0.50f, 0.46f, 0.38f, 1.0f}, 0.14f);
                    DrawProgressBar(r, solidUiMat, 168.0f, sy, 412.0f, sy + 18.0f, statVals[si],
                                    {0.50f, 0.34f, 0.06f, 0.96f}, 0.18f);
                }
            }
            else if (menu.garageSubMode == GarageSubMode::LiveryColor)
            {
                const uint32_t lCount = (vehInfo && vehInfo->liveryCount > 0u) ? vehInfo->liveryCount : 8u;
                const uint32_t cCount = (vehInfo && vehInfo->colorCount > 0u) ? vehInfo->colorCount : 10u;
                char lRow[64] = {}, cRow[64] = {};
                std::snprintf(lRow, sizeof(lRow), "LIVERY: < %u / %u >",
                              static_cast<unsigned>((menu.selectedLiveryIdx % lCount) + 1u), static_cast<unsigned>(lCount));
                std::snprintf(cRow, sizeof(cRow), "PAINTWORK: < %u / %u >",
                              static_cast<unsigned>((menu.selectedColorIdx % cCount) + 1u), static_cast<unsigned>(cCount));
                drawRow(36.0f, 158.0f, 434.0f, 44.0f, menu.garageCursorRow == 0u, lRow);
                drawRow(36.0f, 212.0f, 434.0f, 44.0f, menu.garageCursorRow == 1u, cRow);

                // Swatch strip
                static const Vec4f kSwatches[8] = {
                    {0.15f, 0.15f, 0.16f, 1.0f}, {0.48f, 0.48f, 0.48f, 1.0f},
                    {0.46f, 0.06f, 0.03f, 1.0f}, {0.50f, 0.22f, 0.04f, 1.0f},
                    {0.50f, 0.40f, 0.05f, 1.0f}, {0.06f, 0.16f, 0.40f, 1.0f},
                    {0.08f, 0.26f, 0.08f, 1.0f}, {0.28f, 0.22f, 0.08f, 1.0f},
                };
                for (uint32_t k = 0u; k < 8u; ++k)
                {
                    const float sx = 44.0f + static_cast<float>(k) * 48.0f;
                    DrawSolidRect(r, solidUiMat, sx, 286.0f, sx + 40.0f, 326.0f, kSwatches[k], 0.19f);
                    if ((menu.selectedColorIdx % 8u) == k)
                        DrawOutlineBox(r, sx - 2.0f, 284.0f, sx + 42.0f, 328.0f, {0.95f, 0.72f, 0.20f, 1.0f}, 0.17f);
                }
            }
            else // DriverOutfit
            {
                char hRow[64] = {}, tRow[64] = {}, lRow[64] = {}, sRow[64] = {};
                std::snprintf(hRow, sizeof(hRow), "HELMET: < %u / %u >",
                              static_cast<unsigned>(menu.pilotHelmetVariant + 1u), static_cast<unsigned>(kPilotHelmetCount));
                std::snprintf(tRow, sizeof(tRow), "CHEST / TORSO: < %u / %u >",
                              static_cast<unsigned>(menu.pilotTorsoVariant + 1u), static_cast<unsigned>(kPilotTorsoCount));
                std::snprintf(lRow, sizeof(lRow), "LEGS: < %u / %u >",
                              static_cast<unsigned>(menu.pilotLegsVariant + 1u), static_cast<unsigned>(kPilotLegsCount));
                std::snprintf(sRow, sizeof(sRow), "SUIT COLOR: < %u / %u >",
                              static_cast<unsigned>(menu.pilotSuitColorIdx + 1u), static_cast<unsigned>(kPilotSuitColorCount));

                drawRow(36.0f, 158.0f, 434.0f, 44.0f, menu.garageCursorRow == 0u, hRow);
                drawRow(36.0f, 212.0f, 434.0f, 44.0f, menu.garageCursorRow == 1u, tRow);
                drawRow(36.0f, 266.0f, 434.0f, 44.0f, menu.garageCursorRow == 2u, lRow);
                drawRow(36.0f, 320.0f, 434.0f, 44.0f, menu.garageCursorRow == 3u, sRow);
            }
            break;
        }

        case TopMenuTab::WorldMap:
        {
            std::vector<WorldMapHubNode> nodes;
            ComputeHubMapNodes(career, profile, &nodes);

            // Continental USA1 map panel [24..544, 108..468]
            const float mx0 = 24.0f, my0 = 108.0f, mx1 = 544.0f, my1 = 468.0f;
            DrawSolidRect(r, solidUiMat, mx0, my0, mx1, my1, {0.06f, 0.05f, 0.04f, 0.90f}, 0.22f);
            if (infoBoxMat)
                DrawTexturedRect(r, infoBoxMat, solidUiMat, mx0, my0, mx1, my1, {0.36f, 0.30f, 0.22f, 0.45f}, 0.21f);
            DrawOutlineBox(r, mx0, my0, mx1, my1, {0.68f, 0.38f, 0.10f, 0.88f}, 0.19f);

            // Subtle lat/long grid
            const Vec4f gridCol = {0.22f, 0.16f, 0.10f, 0.35f};
            for (int g = 1; g < 6; ++g)
            {
                const float gx = mx0 + (mx1 - mx0) * (static_cast<float>(g) / 6.0f);
                const float gy = my0 + (my1 - my0) * (static_cast<float>(g) / 6.0f);
                const Vec2f v0 = {gx, my0}, v1 = {gx, my1}, h0 = {mx0, gy}, h1 = {mx1, gy};
                r->DrawLine2D(&v0, &v1, &gridCol, 0.205f);
                r->DrawLine2D(&h0, &h1, &gridCol, 0.205f);
            }

            // Plot 19 hub nodes
            const uint32_t selHub = nodes.empty() ? 0u : (menu.mapSelectedHubIdx % static_cast<uint32_t>(nodes.size()));
            for (size_t i = 0u; i < nodes.size(); ++i)
            {
                const WorldMapHubNode& nd = nodes[i];
                const float px = mx0 + nd.normX * (mx1 - mx0);
                const float py = my0 + nd.normY * (my1 - my0);
                const bool isSel = (static_cast<uint32_t>(i) == selHub);
                const float sz = isSel ? 9.0f : 6.0f;
                const Vec4f col = isSel ? Vec4f{0.52f, 0.42f, 0.08f, 1.0f}
                    : nd.unlocked ? Vec4f{0.18f, 0.44f, 0.20f, 1.0f}
                                  : Vec4f{0.34f, 0.16f, 0.12f, 0.90f};
                DrawSolidRect(r, solidUiMat, px - sz, py - sz, px + sz, py + sz, col, 0.17f);
                if (isSel)
                    DrawOutlineBox(r, px - 13.0f, py - 13.0f, px + 13.0f, py + 13.0f, {0.95f, 0.72f, 0.18f, 1.0f}, 0.16f);
            }

            char filtBar[80] = {};
            std::snprintf(filtBar, sizeof(filtBar), "\xB5" "FILTER [TRI]: %s", MapEventFilterLabel(menu.mapFilter, trText));
            DrawStyledText(r, uiFont, mx0 + 12.0f, my1 - 24.0f, filtBar, {0.52f, 0.44f, 0.20f, 1.0f}, 0.14f);

            // Right-side Mission Info Briefing Card [560..936, 108..468]
            DrawSolidRect(r, solidUiMat, 560.0f, 108.0f, 936.0f, 468.0f, {0.05f, 0.05f, 0.06f, 0.90f}, 0.22f);
            DrawOutlineBox(r, 560.0f, 108.0f, 936.0f, 468.0f, {0.72f, 0.40f, 0.10f, 0.88f}, 0.19f);

            if (!nodes.empty())
            {
                const WorldMapHubNode& nd = nodes[selHub];
                const char* hubTitle = trText ? trText->GetHubDisplayNameByIndex(career, selHub) : nd.rawName.c_str();
                char hz[96] = {};
                std::snprintf(hz, sizeof(hz), "\xB5" "%s", hubTitle);
                DrawStyledText(r, uiFont, 578.0f, 122.0f, hz, {0.54f, 0.46f, 0.18f, 1.0f}, 0.14f);

                char gate[112] = {};
                std::snprintf(gate, sizeof(gate), "\xB5" "TIER %u %s (*%u)  %s",
                              static_cast<unsigned>(nd.tier),
                              nd.unlocked ? "OPEN" : "LOCK",
                              static_cast<unsigned>(nd.requiredStars),
                              CareerDifficultyLabel(menu.selectedDifficulty));
                DrawFittedText(r, uiFont, 578.0f, 144.0f, 344.0f, gate,
                               nd.unlocked ? Vec4f{0.18f, 0.46f, 0.22f, 1.0f} : Vec4f{0.50f, 0.18f, 0.10f, 1.0f},
                               0.14f);

                char progLine[112] = {};
                std::snprintf(progLine, sizeof(progLine), "\xB5" "*%u/%u  CH %u/%u  VP %u/%u  TP %u/%u",
                              static_cast<unsigned>(nd.careerStarsEarned),
                              static_cast<unsigned>(nd.careerStarsMax),
                              static_cast<unsigned>(nd.challengesCompleted),
                              static_cast<unsigned>(nd.challengeCount),
                              static_cast<unsigned>(nd.vistasDiscovered),
                              static_cast<unsigned>(nd.vistasTotal),
                              static_cast<unsigned>(nd.heliportsDiscovered),
                              static_cast<unsigned>(nd.heliportsTotal));
                DrawFittedText(r, uiFont, 578.0f, 165.0f, 344.0f, progLine, {0.48f, 0.42f, 0.24f, 1.0f}, 0.14f);

                std::vector<uint32_t> filtered;
                FilterEventsForWorldMap(events, nd.rawName.c_str(), menu.mapFilter, &filtered);
                if (!filtered.empty())
                {
                    const uint32_t ePos = menu.mapEventCursor % static_cast<uint32_t>(filtered.size());
                    const PlayableEvent& ev = events[filtered[ePos]];
                    char eTitle[112] = {};
                    std::snprintf(eTitle, sizeof(eTitle), "\xB5" "%s", GetEventDisplayTitle(ev, trText));
                    DrawFittedText(r, uiFont, 578.0f, 190.0f, 344.0f, eTitle, {0.54f, 0.50f, 0.42f, 1.0f}, 0.14f);

                    const char* modeLbl = trText ? trText->GetRuleModeDisplayName(ev.ruleMode) : "CHECKPOINT";
                    char mLine[112] = {};
                    if (!ev.requiredVehicleClass.empty() || !ev.requiredTerrainType.empty())
                        std::snprintf(mLine, sizeof(mLine), "\xB5" "%s  [%s %s]", modeLbl,
                                      ev.requiredVehicleClass.c_str(), ev.requiredTerrainType.c_str());
                    else
                        std::snprintf(mLine, sizeof(mLine), "\xB5" "MODE: %s", modeLbl);
                    DrawFittedText(r, uiFont, 578.0f, 214.0f, 344.0f, mLine, {0.50f, 0.42f, 0.24f, 1.0f}, 0.14f);

                    char gStr[24] = {}, sStr[24] = {}, bStr[24] = {};
                    FormatClockMMSS(ev.goldSec, gStr, sizeof(gStr));
                    FormatClockMMSS(ev.silverSec, sStr, sizeof(sStr));
                    FormatClockMMSS(ev.bronzeSec, bStr, sizeof(bStr));
                    char pLine[96] = {};
                    std::snprintf(pLine, sizeof(pLine), "\xB5" "G %s  S %s", gStr, sStr);
                    DrawStyledText(r, uiFont, 578.0f, 240.0f, pLine, {0.48f, 0.46f, 0.40f, 1.0f}, 0.14f);
                    std::snprintf(pLine, sizeof(pLine), "\xB5" "B %s  REWARD %uF", bStr, static_cast<unsigned>(ev.fuelReward));
                    DrawStyledText(r, uiFont, 578.0f, 264.0f, pLine, {0.50f, 0.42f, 0.20f, 1.0f}, 0.14f);

                    // Best record
                    for (const CourseRecordSave& rec : profile.records)
                    {
                        if (rec.courseCrc == ev.nameCrc)
                        {
                            char bt[24] = {};
                            FormatClockMMSS(rec.bestTimeSec, bt, sizeof(bt));
                            char bestLine[96] = {};
                            std::snprintf(bestLine, sizeof(bestLine), "\xB5" "BEST: %s (%s)",
                                          bt, MedalLabel(static_cast<RaceMedal>(rec.medal)));
                            DrawStyledText(r, uiFont, 578.0f, 294.0f, bestLine, {0.20f, 0.48f, 0.24f, 1.0f}, 0.14f);
                            break;
                        }
                    }

                    // Scrollable nearby event list preview
                    const uint32_t showStart = (ePos > 2u) ? (ePos - 2u) : 0u;
                    for (uint32_t li = 0u; li < 4u && (showStart + li) < filtered.size(); ++li)
                    {
                        const uint32_t idx = showStart + li;
                        drawRow(574.0f, 332.0f + static_cast<float>(li) * 30.0f, 922.0f, 26.0f,
                                idx == ePos, events[filtered[idx]].idName.c_str());
                    }
                }
            }
            break;
        }

        case TopMenuTab::Profile:
        {
            ProfileCompletionStats st;
            ComputeProfileStats(career, profile, &st);

            DrawSolidRect(r, solidUiMat, 48.0f, 114.0f, 912.0f, 456.0f, {0.05f, 0.05f, 0.06f, 0.88f}, 0.22f);
            DrawOutlineBox(r, 48.0f, 114.0f, 912.0f, 456.0f, {0.72f, 0.38f, 0.10f, 0.86f}, 0.20f);

            char p1[96] = {}, p2[96] = {}, p3[96] = {}, p4[96] = {};
            std::snprintf(p1, sizeof(p1), "\xB5" "COMPLETION: %.1f%%    STARS: %u    FUEL: %u",
                          static_cast<double>(st.completionPct),
                          static_cast<unsigned>(st.totalStars),
                          static_cast<unsigned>(st.totalFuel));
            std::snprintf(p2, sizeof(p2), "\xB5" "DISTANCE: %.2f KM    MEDALS: G %u  S %u  B %u",
                          static_cast<double>(st.totalDistanceKm),
                          static_cast<unsigned>(st.goldCount),
                          static_cast<unsigned>(st.silverCount),
                          static_cast<unsigned>(st.bronzeCount));
            std::snprintf(p3, sizeof(p3), "\xB5" "CAREER RACES: %u / %u",
                          static_cast<unsigned>(st.careerCompleted), static_cast<unsigned>(st.careerTotal));
            std::snprintf(p4, sizeof(p4), "\xB5" "CHALLENGES: %u / %u",
                          static_cast<unsigned>(st.challengeCompleted), static_cast<unsigned>(st.challengeTotal));

            DrawStyledText(r, uiFont, 80.0f, 140.0f, p1, {0.54f, 0.46f, 0.18f, 1.0f}, 0.14f);
            DrawStyledText(r, uiFont, 80.0f, 174.0f, p2, {0.50f, 0.48f, 0.42f, 1.0f}, 0.14f);

            DrawStyledText(r, uiFont, 80.0f, 224.0f, p3, {0.50f, 0.46f, 0.38f, 1.0f}, 0.14f);
            DrawProgressBar(r, solidUiMat, 80.0f, 248.0f, 880.0f, 272.0f,
                            (st.careerTotal > 0u) ? static_cast<float>(st.careerCompleted) / st.careerTotal : 0.0f,
                            {0.50f, 0.34f, 0.06f, 0.96f}, 0.18f);

            DrawStyledText(r, uiFont, 80.0f, 290.0f, p4, {0.50f, 0.46f, 0.38f, 1.0f}, 0.14f);
            DrawProgressBar(r, solidUiMat, 80.0f, 314.0f, 880.0f, 338.0f,
                            (st.challengeTotal > 0u) ? static_cast<float>(st.challengeCompleted) / st.challengeTotal : 0.0f,
                            {0.18f, 0.44f, 0.20f, 0.96f}, 0.18f);

            char p5[96] = {};
            std::snprintf(p5, sizeof(p5), "\xB5" "STUNTS: %u   LONGEST JUMP: %.1fM   MAX AIR: %.1fS",
                          static_cast<unsigned>(profile.totalStuntsCompleted),
                          static_cast<double>(profile.longestJumpMeters),
                          static_cast<double>(profile.maxAirTimeSec));
            DrawStyledText(r, uiFont, 80.0f, 358.0f, p5, {0.48f, 0.44f, 0.36f, 1.0f}, 0.14f);

            drawRow(300.0f, 398.0f, 660.0f, 40.0f, true, "SAVE PROFILE NOW");
            break;
        }

        case TopMenuTab::Options:
        {
            char optLines[kOptionsRowCount][80];
            std::snprintf(optLines[0], sizeof(optLines[0]), "SPEED UNITS: < %s >", menu.options.useMph ? "MPH" : "KM/H");
            std::snprintf(optLines[1], sizeof(optLines[1]), "MUSIC VOLUME: < %u%% >", static_cast<unsigned>(menu.options.musicVolumePct));
            std::snprintf(optLines[2], sizeof(optLines[2]), "SFX / ENGINE VOLUME: < %u%% >", static_cast<unsigned>(menu.options.sfxVolumePct));
            std::snprintf(optLines[3], sizeof(optLines[3]), "DIALOG VOLUME: < %u%% >", static_cast<unsigned>(menu.options.voiceVolumePct));
            std::snprintf(optLines[4], sizeof(optLines[4]), "POST-FX HDR BLOOM: < %s >", menu.options.hdrBloomEnabled ? "ON" : "OFF");
            std::snprintf(optLines[5], sizeof(optLines[5]), "3D GPS NAVIGATOR: < %s >", menu.options.navigator3dEnabled ? "ON" : "OFF");
            std::snprintf(optLines[6], sizeof(optLines[6]), "CAMERA DISTANCE: < %s >", CameraDistanceLabel(menu.options.cameraDistance));
            std::snprintf(optLines[7], sizeof(optLines[7]), "PS VITA CONTROLS LAYOUT: %s", menu.options.showControlsCard ? "HIDE" : "SHOW");

            for (uint32_t i = 0u; i < kOptionsRowCount; ++i)
                drawRow(48.0f, 114.0f + static_cast<float>(i) * 44.0f, 520.0f, 36.0f, menu.optionsCursorRow == i, optLines[i]);

            if (menu.options.showControlsCard)
            {
                DrawSolidRect(r, solidUiMat, 592.0f, 114.0f, 924.0f, 412.0f, {0.05f, 0.05f, 0.06f, 0.90f}, 0.22f);
                DrawOutlineBox(r, 592.0f, 114.0f, 924.0f, 412.0f, {0.72f, 0.40f, 0.10f, 0.88f}, 0.20f);
                DrawStyledText(r, uiFont, 614.0f, 132.0f, "\xB5" "PS VITA CONTROLS", {0.54f, 0.46f, 0.18f, 1.0f}, 0.14f);
                static const char* kCtrl[8] = {
                    "R1 / CROSS   : THROTTLE",
                    "L1           : BRAKE / REV",
                    "SQUARE       : HANDBRAKE",
                    "TRIANGLE     : RESET VEH",
                    "CIRCLE       : 3D GPS",
                    "LEFT STICK   : STEER",
                    "SELECT       : RESET VEH",
                    "START        : PAUSE MENU",
                };
                for (int ci = 0; ci < 8; ++ci)
                {
                    char cb[64] = {};
                    std::snprintf(cb, sizeof(cb), "\xB5" "%s", kCtrl[ci]);
                    DrawStyledText(r, uiFont, 614.0f, 174.0f + static_cast<float>(ci) * 32.0f,
                                   cb, {0.50f, 0.48f, 0.42f, 1.0f}, 0.14f);
                }
            }
            break;
        }

        case TopMenuTab::RaceEditor:
        {
            const CustomRaceEditorState& ed = menu.editor;
            const uint32_t slotIdx = ed.activeSlot % kMaxSavedCustomRaces;
            const float estKm = ComputeEditorEstimatedLengthMeters(ed) * 0.001f;

            if (ed.editorMapPlacementActive)
            {
                // Interactive 2D Topographic Map Waypoint Placement Mode
                const float mx0 = 28.0f, my0 = 108.0f, mx1 = 628.0f, my1 = 468.0f;
                const float mcx = 0.5f * (mx0 + mx1);
                const float mcy = 0.5f * (my0 + my1);
                const float halfW = 0.5f * (mx1 - mx0);
                const float halfH = 0.5f * (my1 - my0);
                const float worldHalfSpan = 900.0f / std::max(0.4f, ed.mapZoom);

                DrawSolidRect(r, solidUiMat, mx0, my0, mx1, my1, {0.05f, 0.06f, 0.04f, 0.94f}, 0.22f);
                DrawOutlineBox(r, mx0, my0, mx1, my1, {0.82f, 0.46f, 0.10f, 0.92f}, 0.19f);

                // Topographic grid lines
                const Vec4f gridCol = {0.20f, 0.22f, 0.14f, 0.40f};
                for (int g = 1; g < 6; ++g)
                {
                    const float gx = mx0 + (mx1 - mx0) * (static_cast<float>(g) / 6.0f);
                    const float gy = my0 + (my1 - my0) * (static_cast<float>(g) / 6.0f);
                    const Vec2f v0 = {gx, my0}, v1 = {gx, my1}, h0 = {mx0, gy}, h1 = {mx1, gy};
                    r->DrawLine2D(&v0, &v1, &gridCol, 0.205f);
                    r->DrawLine2D(&h0, &h1, &gridCol, 0.205f);
                }

                auto projPt = [&](float wx, float wz) -> Vec2f {
                    const float nx = (wx - ed.mapOriginX) / worldHalfSpan;
                    const float nz = (wz - ed.mapOriginZ) / worldHalfSpan;
                    return {
                        std::max(mx0 + 4.0f, std::min(mx1 - 4.0f, mcx + nx * (halfW - 12.0f))),
                        std::max(my0 + 4.0f, std::min(my1 - 4.0f, mcy + nz * (halfH - 12.0f))),
                    };
                };

                // Road / waypoint polyline preview
                const bool closedLoop = (ed.ruleMode == ChallengeRuleMode::CircuitRace) ||
                                        (ed.ruleMode == ChallengeRuleMode::KnockOut);
                const Vec4f lineCol = {0.95f, 0.56f, 0.10f, 0.96f};
                for (uint32_t i = 1u; i < ed.checkpointCount; ++i)
                {
                    const Vec2f p0 = projPt(ed.waypointsXZ[i - 1u][0], ed.waypointsXZ[i - 1u][1]);
                    const Vec2f p1 = projPt(ed.waypointsXZ[i][0], ed.waypointsXZ[i][1]);
                    r->DrawLine2D(&p0, &p1, &lineCol, 0.18f);
                }
                if (closedLoop && ed.checkpointCount >= 2u)
                {
                    const Vec2f pLast = projPt(ed.waypointsXZ[ed.checkpointCount - 1u][0],
                                               ed.waypointsXZ[ed.checkpointCount - 1u][1]);
                    const Vec2f pFirst = projPt(ed.waypointsXZ[0][0], ed.waypointsXZ[0][1]);
                    const Vec4f loopCol = {0.30f, 0.88f, 0.34f, 0.85f};
                    r->DrawLine2D(&pLast, &pFirst, &loopCol, 0.18f);
                }

                // Waypoint markers
                for (uint32_t i = 0u; i < ed.checkpointCount; ++i)
                {
                    const Vec2f pm = projPt(ed.waypointsXZ[i][0], ed.waypointsXZ[i][1]);
                    const bool isStart = (i == 0u);
                    const bool isEnd = (!closedLoop && i + 1u == ed.checkpointCount);
                    const Vec4f mCol = isStart ? Vec4f{0.18f, 0.48f, 0.18f, 1.0f}
                        : (isEnd ? Vec4f{0.52f, 0.14f, 0.10f, 1.0f}
                                 : Vec4f{0.52f, 0.36f, 0.08f, 1.0f});
                    DrawSolidRect(r, solidUiMat, pm.x - 6.0f, pm.y - 6.0f, pm.x + 6.0f, pm.y + 6.0f, mCol, 0.16f);
                    char num[8] = {};
                    std::snprintf(num, sizeof(num), "%u", static_cast<unsigned>(i + 1u));
                    DrawFittedText(r, uiFont, pm.x - 7.0f, pm.y - 18.0f, 18.0f, num,
                                   {0.54f, 0.52f, 0.44f, 1.0f}, 0.14f, true);
                }

                // Movable crosshair cursor
                const Vec2f cur = projPt(ed.mapCursorX, ed.mapCursorZ);
                const Vec4f curCol = {0.96f, 0.84f, 0.24f, 1.0f};
                const Vec2f ch0 = {cur.x - 11.0f, cur.y}, ch1 = {cur.x + 11.0f, cur.y};
                const Vec2f cv0 = {cur.x, cur.y - 11.0f}, cv1 = {cur.x, cur.y + 11.0f};
                r->DrawLine2D(&ch0, &ch1, &curCol, 0.14f);
                r->DrawLine2D(&cv0, &cv1, &curCol, 0.14f);
                DrawOutlineBox(r, cur.x - 5.0f, cur.y - 5.0f, cur.x + 5.0f, cur.y + 5.0f, curCol, 0.14f);

                // Side info card (EditorMapInfos.tsc)
                DrawSolidRect(r, solidUiMat, 644.0f, 108.0f, 932.0f, 468.0f, {0.05f, 0.05f, 0.06f, 0.92f}, 0.22f);
                DrawOutlineBox(r, 644.0f, 108.0f, 932.0f, 468.0f, {0.72f, 0.40f, 0.10f, 0.88f}, 0.19f);

                char hdr[64] = {};
                std::snprintf(hdr, sizeof(hdr), "\xB5" "SLOT %02u: %s",
                              static_cast<unsigned>(slotIdx + 1u), ed.raceName);
                DrawFittedText(r, uiFont, 660.0f, 126.0f, 256.0f, hdr, {0.54f, 0.46f, 0.16f, 1.0f}, 0.14f);

                const char* ptsLabel = trText ? trText->GetText(180u, "POINTS") : "POINTS";
                const char* lenLabel = trText ? trText->GetText(181u, "LENGTH") : "LENGTH";
                char s1[64] = {}, s2[64] = {}, s3[64] = {}, s4[64] = {};
                std::snprintf(s1, sizeof(s1), "\xB5" "%s: %u / %u", ptsLabel,
                              static_cast<unsigned>(ed.checkpointCount),
                              static_cast<unsigned>(kMaxCustomRaceWaypoints));
                std::snprintf(s2, sizeof(s2), "\xB5" "%s: %.2f KM", lenLabel, static_cast<double>(estKm));
                std::snprintf(s3, sizeof(s3), "\xB5" "ZOOM: %.1fX", static_cast<double>(ed.mapZoom));
                std::snprintf(s4, sizeof(s4), "\xB5" "CUR: %.0f, %.0f",
                              static_cast<double>(ed.mapCursorX), static_cast<double>(ed.mapCursorZ));
                DrawFittedText(r, uiFont, 660.0f, 166.0f, 256.0f, s1, {0.52f, 0.50f, 0.42f, 1.0f}, 0.14f);
                DrawFittedText(r, uiFont, 660.0f, 198.0f, 256.0f, s2, {0.52f, 0.50f, 0.42f, 1.0f}, 0.14f);
                DrawFittedText(r, uiFont, 660.0f, 230.0f, 256.0f, s3, {0.48f, 0.44f, 0.34f, 1.0f}, 0.14f);
                DrawFittedText(r, uiFont, 660.0f, 262.0f, 256.0f, s4, {0.46f, 0.42f, 0.32f, 1.0f}, 0.14f);

                DrawStyledText(r, uiFont, 660.0f, 326.0f, "\xB5" "[X] ADD CHECKPOINT", {0.54f, 0.48f, 0.24f, 1.0f}, 0.14f);
                DrawStyledText(r, uiFont, 660.0f, 356.0f, "\xB5" "[TRI] UNDO LAST", {0.50f, 0.44f, 0.34f, 1.0f}, 0.14f);
                DrawStyledText(r, uiFont, 660.0f, 386.0f, "\xB5" "[L1/R1] ZOOM MAP", {0.50f, 0.44f, 0.34f, 1.0f}, 0.14f);
                DrawStyledText(r, uiFont, 660.0f, 416.0f, "\xB5" "[O] SAVE & BACK", {0.20f, 0.50f, 0.22f, 1.0f}, 0.14f);
                break;
            }

            const uint32_t zoneCount = career.hubs.empty() ? 19u : static_cast<uint32_t>(career.hubs.size());
            const char* zName = (!career.hubs.empty() && trText)
                ? trText->GetHubDisplayNameByIndex(career, ed.zoneIdx % zoneCount)
                : (!career.hubs.empty() ? career.hubs[ed.zoneIdx % zoneCount].name.c_str() : "USA1 ZONE");
            const char* modeLbl = trText ? trText->GetRuleModeDisplayName(ed.ruleMode) : "CIRCUIT";
            const char* createLbl = trText ? trText->GetText(151u, "CREATE RACE") : "CREATE RACE";
            const char* editLbl   = trText ? trText->GetText(152u, "EDIT CHECKPOINTS ON MAP") : "EDIT CHECKPOINTS ON MAP";
            const char* delLbl    = trText ? trText->GetText(153u, "DELETE RACE") : "DELETE RACE";
            const char* tryLbl    = trText ? trText->GetText(154u, "TRY RACE") : "TRY RACE";

            const CustomRaceSlotSave& curSlot = profile.customRaces[slotIdx];
            char edLines[kEditorRowCount][96];
            std::snprintf(edLines[0], sizeof(edLines[0]), "ZONE (%u/%u): < %s >",
                          static_cast<unsigned>((ed.zoneIdx % zoneCount) + 1u),
                          static_cast<unsigned>(zoneCount), zName);
            std::snprintf(edLines[1], sizeof(edLines[1]), "RULE MODE: < %s >", modeLbl);
            std::snprintf(edLines[2], sizeof(edLines[2]), "AI OPPONENTS: < %u >", static_cast<unsigned>(ed.aiCount));
            std::snprintf(edLines[3], sizeof(edLines[3]), "WEATHER PRESET: < %u (%s) >",
                          static_cast<unsigned>(ed.weatherIdx + 1u), safeWeather);
            std::snprintf(edLines[4], sizeof(edLines[4]), "TIME OF DAY: < %02u:00 >", static_cast<unsigned>(ed.hourOfDay));
            std::snprintf(edLines[5], sizeof(edLines[5]), "%s", tryLbl);
            if (curSlot.used != 0u)
                std::snprintf(edLines[6], sizeof(edLines[6]), "SLOT %u/%u: < %s (%u PT) >",
                              static_cast<unsigned>(slotIdx + 1u), static_cast<unsigned>(kMaxSavedCustomRaces),
                              curSlot.name, static_cast<unsigned>(curSlot.checkpointCount));
            else
                std::snprintf(edLines[6], sizeof(edLines[6]), "SLOT %u/%u: < [EMPTY] >",
                              static_cast<unsigned>(slotIdx + 1u), static_cast<unsigned>(kMaxSavedCustomRaces));
            std::snprintf(edLines[7], sizeof(edLines[7]), "%s (%u/%u USED)",
                          createLbl, static_cast<unsigned>(profile.CountSavedCustomRaces()),
                          static_cast<unsigned>(kMaxSavedCustomRaces));
            std::snprintf(edLines[8], sizeof(edLines[8]), "%s (%u/%u)",
                          editLbl, static_cast<unsigned>(ed.checkpointCount),
                          static_cast<unsigned>(kMaxCustomRaceWaypoints));
            std::snprintf(edLines[9], sizeof(edLines[9]), "%s", delLbl);

            for (uint32_t i = 0u; i < kEditorRowCount; ++i)
                drawRow(36.0f, 108.0f + static_cast<float>(i) * 35.0f, 560.0f, 31.0f, menu.editorCursorRow == i, edLines[i]);

            // Right-side 10-slot overview card (EditorRacesList.tsc)
            DrawSolidRect(r, solidUiMat, 576.0f, 108.0f, 932.0f, 456.0f, {0.05f, 0.05f, 0.06f, 0.90f}, 0.22f);
            DrawOutlineBox(r, 576.0f, 108.0f, 932.0f, 456.0f, {0.72f, 0.40f, 0.10f, 0.88f}, 0.19f);
            DrawStyledText(r, uiFont, 592.0f, 118.0f, "\xB5" "CUSTOM RACES (1-10)", {0.54f, 0.46f, 0.18f, 1.0f}, 0.14f);
            for (uint32_t s = 0u; s < kMaxSavedCustomRaces; ++s)
            {
                const float sy = 144.0f + static_cast<float>(s) * 29.0f;
                const bool isActive = (s == slotIdx);
                if (isActive)
                    DrawSolidRect(r, solidUiMat, 586.0f, sy - 2.0f, 922.0f, sy + 24.0f, {0.30f, 0.14f, 0.03f, 0.90f}, 0.20f);
                const CustomRaceSlotSave& sl = profile.customRaces[s];
                char sLine[80] = {};
                if (sl.used != 0u)
                {
                    const bool loopSl = (static_cast<ChallengeRuleMode>(sl.ruleMode) == ChallengeRuleMode::CircuitRace) ||
                                        (static_cast<ChallengeRuleMode>(sl.ruleMode) == ChallengeRuleMode::KnockOut);
                    const float slKm = ComputeCustomRaceLengthMeters(sl.waypointsXZ, sl.checkpointCount, loopSl, sl.lapCount) * 0.001f;
                    std::snprintf(sLine, sizeof(sLine), "\xB5" "%02u. %-14s %2uPT %.1fKM",
                                  static_cast<unsigned>(s + 1u), sl.name,
                                  static_cast<unsigned>(sl.checkpointCount), static_cast<double>(slKm));
                }
                else
                {
                    std::snprintf(sLine, sizeof(sLine), "\xB5" "%02u. [EMPTY]", static_cast<unsigned>(s + 1u));
                }
                DrawFittedText(r, uiFont, 594.0f, sy + 3.0f, 320.0f, sLine,
                               isActive ? Vec4f{0.54f, 0.50f, 0.38f, 1.0f} : Vec4f{0.42f, 0.40f, 0.36f, 0.90f},
                               0.14f);
            }

            // TT 5955 10-race cap notice
            if (ed.maxSlotsReachedNoticeTimer > 0.0f)
            {
                const char* capMsg = trText ? trText->GetText(5955u, "MAX 10 CUSTOM RACES - DELETE ONE FIRST")
                                            : "MAX 10 CUSTOM RACES - DELETE ONE FIRST";
                DrawSolidRect(r, solidUiMat, 190.0f, 224.0f, 770.0f, 286.0f, {0.26f, 0.06f, 0.03f, 0.95f}, 0.11f);
                DrawOutlineBox(r, 190.0f, 224.0f, 770.0f, 286.0f, {0.95f, 0.40f, 0.14f, 0.98f}, 0.10f);
                char cm[96] = {};
                std::snprintf(cm, sizeof(cm), "\xB5" "%s", capMsg);
                DrawFittedText(r, uiFont, 210.0f, 246.0f, 540.0f, cm, {0.54f, 0.48f, 0.38f, 1.0f}, 0.095f, true);
            }
            break;
        }

        default:
            break;
    }
}

void DrawPauseMenuOverlay2D(Renderer* r,
                            const dpc::LoadedFont* fontSmall, const dpc::LoadedFont* fontLarge,
                            const EngineMaterial* solidUiMat,
                            const IngameMenuState& menu,
                            const SharedUiAtlas* uiAtlas,
                            const TrTextCatalog* trText)
{
    if (!r || !solidUiMat || !menu.pauseOpen)
        return;

    const dpc::LoadedFont* uiFont = fontSmall ? fontSmall : fontLarge;
    const dpc::LoadedFont* bigFont = fontLarge ? fontLarge : uiFont;
    const EngineMaterial* infoBoxMat = uiAtlas ? uiAtlas->infoBox : nullptr;

    DrawSolidRect(r, solidUiMat, 270.0f, 110.0f, 690.0f, 444.0f, {0.04f, 0.04f, 0.05f, 0.93f}, 0.11f);
    if (infoBoxMat)
        DrawTexturedRect(r, infoBoxMat, solidUiMat, 270.0f, 110.0f, 690.0f, 444.0f, {0.46f, 0.44f, 0.42f, 0.78f}, 0.105f);
    DrawOutlineBox(r, 270.0f, 110.0f, 690.0f, 444.0f, {0.72f, 0.38f, 0.08f, 0.95f}, 0.10f);

    char pTitle[48] = {};
    std::snprintf(pTitle, sizeof(pTitle), "\xB5" "%s", trText ? trText->GetPauseLabel() : "PAUSED");
    DrawStyledText(r, bigFont, 412.0f, 128.0f, pTitle, {0.54f, 0.49f, 0.40f, 1.0f}, 0.095f);

    static const char* kExtPauseLabels[kExtendedPauseMenuRowCount] = {
        "RESUME",
        "RESTART EVENT",
        "OPEN WORLD MAP",
        "OPEN GARAGE & DRIVER",
        "HELICOPTER TO CAMP",
        "OPTIONS",
        "QUIT TO MAIN MENU",
    };
    const uint32_t pCur = menu.pauseCursorRow % kExtendedPauseMenuRowCount;
    for (uint32_t i = 0u; i < kExtendedPauseMenuRowCount; ++i)
    {
        const float ry = 172.0f + static_cast<float>(i) * 36.0f;
        if (i == pCur)
            DrawSolidRect(r, solidUiMat, 300.0f, ry - 4.0f, 660.0f, ry + 26.0f, {0.34f, 0.17f, 0.04f, 0.94f}, 0.098f);
        char rowText[64] = {};
        std::snprintf(rowText, sizeof(rowText), "\xB5" "%s%s", (i == pCur) ? "> " : "  ", kExtPauseLabels[i]);
        DrawStyledText(r, uiFont, 320.0f, ry + 2.0f, rowText, {0.54f, 0.50f, 0.42f, 1.0f}, 0.09f);
    }
}

void DrawFreeRoamEditorHudOverlay2D(Renderer* r,
                                    const dpc::LoadedFont* fontSmall,
                                    const EngineMaterial* solidUiMat,
                                    const CustomRaceEditorState& editor,
                                    const TrTextCatalog* trText)
{
    if (!r || !solidUiMat || !editor.freeRoamPlacement.active)
        return;

    const float estKm = ComputeEditorEstimatedLengthMeters(editor) * 0.001f;
    const char* ptsLabel = trText ? trText->GetText(180u, "POINTS") : "POINTS";

    // Top-center strip [260, 62 .. 700, 118], clear of all 4 CI HUD probe corners.
    DrawSolidRect(r, solidUiMat, 260.0f, 62.0f, 700.0f, 118.0f, {0.06f, 0.05f, 0.04f, 0.90f}, 0.16f);
    DrawSolidRect(r, solidUiMat, 260.0f, 62.0f, 700.0f, 65.0f, {0.52f, 0.34f, 0.06f, 0.96f}, 0.15f);
    DrawOutlineBox(r, 260.0f, 62.0f, 700.0f, 118.0f, {0.82f, 0.48f, 0.10f, 0.92f}, 0.15f);

    char l1[96] = {}, l2[96] = {};
    std::snprintf(l1, sizeof(l1), "\xB5" "RACE EDITOR [SLOT %02u]  %s %u/%u  %.2fKM",
                  static_cast<unsigned>(editor.activeSlot + 1u),
                  ptsLabel,
                  static_cast<unsigned>(editor.checkpointCount),
                  static_cast<unsigned>(kMaxCustomRaceWaypoints),
                  static_cast<double>(estKm));
    std::snprintf(l2, sizeof(l2), "\xB5" "[X] DROP CP  [TRI] UNDO  [START] MENU: SAVE RACE");
    DrawFittedText(r, fontSmall, 272.0f, 70.0f, 416.0f, l1, {0.54f, 0.46f, 0.16f, 1.0f}, 0.13f, true);
    DrawFittedText(r, fontSmall, 272.0f, 92.0f, 416.0f, l2, {0.52f, 0.50f, 0.42f, 1.0f}, 0.13f, true);

    if (editor.freeRoamPlacement.noticeTimer > 0.0f && editor.freeRoamPlacement.noticeText[0] != '\0')
    {
        DrawSolidRect(r, solidUiMat, 270.0f, 396.0f, 690.0f, 430.0f, {0.22f, 0.10f, 0.02f, 0.92f}, 0.15f);
        char nb[80] = {};
        std::snprintf(nb, sizeof(nb), "\xB5" "%s", editor.freeRoamPlacement.noticeText);
        DrawFittedText(r, fontSmall, 282.0f, 405.0f, 400.0f, nb, {0.54f, 0.50f, 0.36f, 1.0f}, 0.13f, true);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Retail in-game HUD. Positions, sizes, colours and textures come from the D3D9 trace of the first camp;
// all coordinates are on the retail 1280-wide virtual screen and anchored to the screen edges.
// ---------------------------------------------------------------------------------------------------------
namespace gxm
{
void DrawSolidStrip2D(Renderer* renderer, Vertex2D* vertices, uint32_t count);
bool DrawPlacedStrip2D(Renderer* renderer, const Vertex2D* placed, uint32_t count, const Vec2f (*boxes)[2], uint32_t boxCount);
Vertex2D* SetStripAside(uint32_t count);
int HudWrite();
float HudWriteDepth(float z);
}

namespace
{

constexpr float kHudScreenW = 960.0f;
constexpr float kHudScreenH = 544.0f;
constexpr float kHudS = kHudScreenW / kHudVirtualWidth;
constexpr float kHudPi = 3.14159265358979323846f;
constexpr float kHudZ = 0.1f;

// Vertex colour 0.5 is 1x (MODULATE2X).
constexpr Vec3f kHudWhite = {0.5f, 0.5f, 0.5f};
constexpr Vec3f kHudBlack = {0.0f, 0.0f, 0.0f};
constexpr Vec3f kHudNavArrowTint = {189.0f / 510.0f, 19.0f / 510.0f, 3.0f / 510.0f}; // PP 2 to 4 of Param/pp001.tsc

Vec3f HudRgb(uint32_t rgb)
{
    return {static_cast<float>((rgb >> 16) & 0xFFu) / 510.0f, static_cast<float>((rgb >> 8) & 0xFFu) / 510.0f,
            static_cast<float>(rgb & 0xFFu) / 510.0f};
}

float HudFromLeft(float vx) { return vx * kHudS; }
float HudFromRight(float dist) { return kHudScreenW - dist * kHudS; }
float HudFromTop(float vy) { return vy * kHudS; }
float HudFromBottom(float dy) { return kHudScreenH - dy * kHudS; }

void HudQuad(Renderer* r, const EngineMaterial* mat, const Vec2f (&pos)[4], const Vec3f& col, float alpha)
{
    if (!mat || alpha <= 0.004f)
        return;
    r->SetMaterial(mat);
    const Vec3f cols[4] = {col, col, col, col};
    const Vec2f uvs[4] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}};
    r->DrawQuad2D(pos, cols, uvs, kHudZ, std::min(1.0f, alpha), 0);
}

void HudRect(Renderer* r, const EngineMaterial* mat, float x0, float y0, float x1, float y1,
             const Vec3f& col = kHudWhite, float alpha = 1.0f)
{
    const Vec2f pos[4] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
    HudQuad(r, mat, pos, col, alpha);
}

constexpr int kHudBands = 16;

const HudAlphaShape* HudCheapShape(const SharedUiAtlas& atlas, SharedUiHudSlot slot, int bit = 1)
{
    const HudAlphaShape& shape = atlas.hudShapes[static_cast<size_t>(slot)];
    return (gHudCheap.get() & bit) != 0 && shape.width > 0 ? &shape : nullptr;
}

// HudRect in bands, each as wide as the picture is not empty there. The cuts lie on whole pixels, so every pixel reads
// the same place of the texture as with the one quad.
void HudPicture(Renderer* r, const SharedUiAtlas& atlas, SharedUiHudSlot slot, float x0, float y0, float x1, float y1,
                float alpha = 1.0f)
{
    const EngineMaterial* mat = atlas.HudSlot(slot);
    const HudAlphaShape* shape = HudCheapShape(atlas, slot);
    const size_t index = static_cast<size_t>(slot);
    if ((gHudCheap.get() & 4) != 0 && atlas.hudSmall[index])
    {
        mat = atlas.hudSmall[index];
        shape = shape ? &atlas.hudSmallShapes[index] : nullptr;
    }
    if (!shape)
    {
        HudRect(r, mat, x0, y0, x1, y1, kHudWhite, alpha);
        return;
    }
    if (!mat || alpha <= 0.004f)
        return;
    r->SetMaterial(mat);
    const Vec3f cols[4] = {kHudWhite, kHudWhite, kHudWhite, kHudWhite};
    const float w = x1 - x0, h = y1 - y0;
    float ya = y0;
    for (int k = 1; k <= kHudBands; ++k)
    {
        const float yb = k == kHudBands ? y1 : std::floor(y0 + h * static_cast<float>(k) / kHudBands);
        if (yb <= ya)
            continue;
        const float va = (ya - y0) / h, vb = (yb - y0) / h;
        float u0 = 0.0f, u1 = 1.0f;
        if (HudAlphaSpan(*shape, va, vb, &u0, &u1))
        {
            const float xa = std::max(x0, std::floor(x0 + w * u0)), xb = std::min(x1, std::ceil(x0 + w * u1));
            const float ua = (xa - x0) / w, ub = (xb - x0) / w;
            const Vec2f pos[4] = {{xa, ya}, {xb, ya}, {xa, yb}, {xb, yb}};
            const Vec2f uvs[4] = {{ua, va}, {ub, va}, {ua, vb}, {ub, vb}};
            r->DrawQuad2D(pos, cols, uvs, kHudZ, std::min(1.0f, alpha), 0);
        }
        ya = yb;
    }
}

void HudIcon(Renderer* r, const EngineMaterial* mat, float cx, float cy, float sizeVirtual, float alpha = 1.0f)
{
    const float h = 0.5f * sizeVirtual * kHudS;
    HudRect(r, mat, cx - h, cy - h, cx + h, cy + h, kHudWhite, alpha);
}

// Square needle quad standing on its pivot (bottom middle), turned `deg` clockwise from up.
void HudNeedle(Renderer* r, const SharedUiAtlas& atlas, SharedUiHudSlot slot, float px, float py, float sideVirtual,
               float deg)
{
    const EngineMaterial* mat = atlas.HudSlot(slot);
    const float side = sideVirtual * kHudS;
    const float c = std::cos(deg * (kHudPi / 180.0f));
    const float s = std::sin(deg * (kHudPi / 180.0f));
    auto at = [&](float x, float y) -> Vec2f { return {px + x * c - y * s, py + x * s + y * c}; };
    const HudAlphaShape* shape = HudCheapShape(atlas, slot, 2);
    if (!shape)
    {
        const Vec2f pos[4] = {at(-0.5f * side, -side), at(0.5f * side, -side), at(-0.5f * side, 0.0f),
                              at(0.5f * side, 0.0f)};
        HudQuad(r, mat, pos, kHudWhite, 1.0f);
        return;
    }
    if (!mat)
        return;
    r->SetMaterial(mat);
    const Vec3f cols[4] = {kHudWhite, kHudWhite, kHudWhite, kHudWhite};
    for (int k = 0; k < kHudBands; ++k)
    {
        const float va = static_cast<float>(k) / kHudBands, vb = static_cast<float>(k + 1) / kHudBands;
        float u0 = 0.0f, u1 = 1.0f;
        if (!HudAlphaSpan(*shape, va, vb, &u0, &u1))
            continue;
        const float xa = (u0 - 0.5f) * side, xb = (u1 - 0.5f) * side;
        const float ya = -side * (1.0f - va), yb = -side * (1.0f - vb);
        const Vec2f pos[4] = {at(xa, ya), at(xb, ya), at(xa, yb), at(xb, yb)};
        const Vec2f uvs[4] = {{u0, va}, {u1, va}, {u0, vb}, {u1, vb}};
        r->DrawQuad2D(pos, cols, uvs, kHudZ, 1.0f, 0);
    }
}

enum class HudAlign : uint8_t { Left, Centre, Right };

struct HudTextStyle
{
    float scaleX = 1.0f;   // of the virtual glyph size
    float scaleY = 1.0f;
    float shadow = 2.13f;  // black copy offset, virtual px (0: none)
    float shear = 0.0f;    // italic: top edge shifted right by shear * height
    float alpha = 1.0f;
    Vec3f colour = kHudWhite;
    HudAlign align = HudAlign::Left;
};

float HudTextWidth(const dpc::LoadedFont* font, const char* text, float scaleX)
{
    float w = 0.0f;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(text); *p; ++p)
    {
        const int32_t page = font->FindPageForChar(*p);
        w += font->pages[page < 0 ? 0 : page].glyphs[*p].advance;
    }
    return w * scaleX * kHudS;
}

// `y` is the top of the glyph `refChar`; other glyphs keep their offset to it. Returns nothing without a font.
void HudText(Renderer* r, const dpc::LoadedFont* font, float x, float y, const char* text,
             const HudTextStyle& st, char refChar = '0')
{
    if (!font || font->pageCount == 0u || !text || !text[0] || st.alpha <= 0.004f || (HudPartsLeftOut() & kHudPartTexts))
        return;
    if (st.align != HudAlign::Left)
        x -= HudTextWidth(font, text, st.scaleX) * (st.align == HudAlign::Centre ? 0.5f : 1.0f);
    const int32_t refPage = font->FindPageForChar(static_cast<uint8_t>(refChar));
    const float refOfs = static_cast<float>(font->pages[refPage < 0 ? 0 : refPage]
                                                .glyphs[static_cast<uint8_t>(refChar)].yOffset);
    const float sx = st.scaleX * kHudS;
    const float sy = st.scaleY * kHudS;
    const EngineMaterial* lastPageMat = nullptr;
    for (int pass = (st.shadow > 0.0f) ? 0 : 1; pass < 2; ++pass)
    {
        const float ofs = (pass == 0) ? st.shadow * kHudS : 0.0f;
        float cx = x + ofs;
        for (const uint8_t* p = reinterpret_cast<const uint8_t*>(text); *p; ++p)
        {
            const int32_t pageIdx = font->FindPageForChar(*p);
            const dpc::LoadedFont::Page& page = font->pages[pageIdx < 0 ? 0 : pageIdx];
            const FontGlyph& g = page.glyphs[*p];
            const float w = g.advance * sx;
            if (*p != ' ' && g.visible && page.material)
            {
                const float y0 = y + ofs + (static_cast<float>(g.yOffset) - refOfs) * sy;
                const float y1 = y0 + g.height * sy;
                const float lean = st.shear * (y1 - y0);
                const Vec2f pos[4] = {{cx + lean, y0}, {cx + w + lean, y0}, {cx, y1}, {cx + w, y1}};
                const Vec3f col = (pass == 0) ? kHudBlack : st.colour;
                const Vec3f cols[4] = {col, col, col, col};
                const Vec2f uvs[4] = {{g.u0, g.v0}, {g.u1, g.v0}, {g.u0, g.v1}, {g.u1, g.v1}};
                if (page.material != lastPageMat)
                {
                    r->SetMaterial(page.material);
                    lastPageMat = page.material;
                }
                r->DrawQuad2D(pos, cols, uvs, kHudZ, std::min(1.0f, st.alpha), 0);
            }
            cx += w;
        }
    }
}

struct HudView
{
    float heading = 0.0f;       // compass azimuth of the camera
    float focalPx = 832.0f;     // projection P00 * half width
    const float* view = nullptr;
    const float* proj = nullptr;
};

// Screen y and view depth of a world point; false when it is behind the camera.
bool HudProjectY(const HudView& v, const Vec3f& p, float* outY, float* outDepth)
{
    if (!v.view || !v.proj)
        return false;
    const float* m = v.view;
    const float vx = p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12];
    const float vy = p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13];
    const float vz = p.x * m[2] + p.y * m[6] + p.z * m[10] + m[14];
    const float* q = v.proj;
    const float cy = vx * q[1] + vy * q[5] + vz * q[9] + q[13];
    const float cw = vx * q[3] + vy * q[7] + vz * q[11] + q[15];
    if (cw <= 0.1f)
        return false;
    *outY = (0.5f - 0.5f * cy / cw) * kHudScreenH;
    *outDepth = cw;
    return true;
}

bool HudProject(const HudView& v, const Vec3f& p, Vec2f* out)
{
    float y = 0.0f, depth = 0.0f;
    if (!HudProjectY(v, p, &y, &depth))
        return false;
    const float* m = v.view;
    const float vx = p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12];
    const float vy = p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13];
    const float vz = p.x * m[2] + p.y * m[6] + p.z * m[10] + m[14];
    const float* q = v.proj;
    const float cx = vx * q[0] + vy * q[4] + vz * q[8] + q[12];
    *out = {(0.5f + 0.5f * cx / depth) * kHudScreenW, y};
    return true;
}

// The route's chevrons stand over the road, tipped up towards the driver: flat ones would be seen edge-on.
void DrawHudRouteArrows(Renderer* r, const SharedUiAtlas& atlas, const HudView& view, const HudExtraTelemetry& extra)
{
    const EngineMaterial* arrow = atlas.HudSlot(SharedUiHudSlot::GpsArrow);
    if (!arrow)
        return;
    // The picture is an atlas: its left quarter is the route's chevron, tip to the left (the rest belongs to other
    // effects). Fitted to the PC capture: the nearest one about 5.5 % of the
    // width, a thick V that points down (tip 30 degrees down), the further ones thin lines and fainter.
    constexpr float kHalfLength = 1.25f, kHalfWidth = 2.5f, kCell = 0.25f;
    const Vec2f uvs[4] = {{0.0f, 0.0f}, {kCell, 0.0f}, {0.0f, 1.0f}, {kCell, 1.0f}};
    const Vec3f cols[4] = {kHudWhite, kHudWhite, kHudWhite, kHudWhite};
    r->SetMaterial(arrow);
    for (uint32_t i = extra.routeArrowCount; i-- > 0u;) // far ones first
    {
        const Vec3f at = extra.routeArrowAt[i], dir = extra.routeArrowDir[i];
        const float down = i == 0u ? 0.5f : i == 1u ? 0.17f : 0.0f, along = std::sqrt(1.0f - down * down);
        const Vec3f a = {dir.x * along * kHalfLength, -down * kHalfLength, dir.z * along * kHalfLength};
        const Vec3f b = {-dir.z * kHalfWidth, 0.0f, dir.x * kHalfWidth};
        Vec2f pos[4];
        if (!HudProject(view, {at.x + a.x - b.x, at.y + a.y, at.z + a.z - b.z}, &pos[0]) ||
            !HudProject(view, {at.x - a.x - b.x, at.y - a.y, at.z - a.z - b.z}, &pos[1]) ||
            !HudProject(view, {at.x + a.x + b.x, at.y + a.y, at.z + a.z + b.z}, &pos[2]) ||
            !HudProject(view, {at.x - a.x + b.x, at.y - a.y, at.z - a.z + b.z}, &pos[3]))
            continue;
        r->DrawQuad2D(pos, cols, uvs, kHudZ, 0.9f - 0.11f * static_cast<float>(i), 0);
    }
}

enum class HudPoiKind : uint8_t { Mark, Pin, Gate, Finish };

struct HudPoi
{
    Vec3f pos;
    HudPoiKind kind;
    HudMark mark = HudMark::Career; // of HudPoiKind::Mark
};

// Everything the compass and the minimap mark, nearest information first in no particular order.
void CollectHudPois(const HudExtraTelemetry* extra, const RaceCourse* course,
                    const RaceSession* session, const IngameMenuState* pauseMenu, std::vector<HudPoi>* out)
{
    if (course && session)
    {
        if (session->helicoActive)
            out->push_back({session->helicoPos, HudPoiKind::Gate});
        if (session->phase != RacePhase::Finished)
        {
            if (session->nextGateIndex < course->checkpoints.size())
                out->push_back({course->checkpoints[session->nextGateIndex].center, HudPoiKind::Gate});
            else if (course->hasFinishGate)
                out->push_back({course->finishGate.center, HudPoiKind::Finish});
        }
    }
    else if (extra)
    {
        for (uint32_t i = 0u; i < extra->markCount; ++i)
            out->push_back({extra->marks[i].pos, HudPoiKind::Mark, extra->marks[i].mark});
    }
    if (pauseMenu && pauseMenu->gpsPinActive)
        out->push_back({pauseMenu->gpsPinPos, HudPoiKind::Pin});
}

const EngineMaterial* HudPoiIcon(const SharedUiAtlas& atlas, const HudPoi& poi, bool minimap)
{
    switch (poi.kind)
    {
        case HudPoiKind::Mark:   return atlas.HudSlot(HudMarkIcon(poi.mark, minimap));
        case HudPoiKind::Gate:   return atlas.HudSlot(SharedUiHudSlot::IconCheckpoint);
        case HudPoiKind::Finish: return atlas.HudSlot(SharedUiHudSlot::IconFinish);
        default:                 return atlas.HudSlot(SharedUiHudSlot::IconTarget);
    }
}

void DrawHudCompass(Renderer* r, const dpc::LoadedFont* font, const SharedUiAtlas& atlas, const HudView& view,
                    const Vec3f& playerPos, const WorldTerrain* terrain, const std::vector<HudPoi>& pois,
                    const HudExtraTelemetry* extra)
{
    const float cx = 0.5f * kHudScreenW;
    const float halfFov = std::atan(cx / view.focalPx);

    // A tick every 3 degrees; every 45 degrees a long one with its letters. Ticks first, letters second so each merges
    // into one 2D batch.
    const EngineMaterial* tick = atlas.HudSlot(SharedUiHudSlot::CompassTick);
    static const char* const kLetters[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    float majorX[8];
    int majorIdx[8];
    int majorCount = 0;
    if (tick)
    {
        r->SetMaterial(tick);
        const Vec3f cols[4] = {kHudWhite, kHudWhite, kHudWhite, kHudWhite};
        const Vec2f uvs[4] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}};
        const float yMajor0 = HudFromTop(44.44f), yMajor1 = HudFromTop(67.77f);
        const float yMinor0 = HudFromTop(50.27f), yMinor1 = HudFromTop(61.93f);
        const float tw = 2.0f * kHudS;
        const float radToDeg = 180.0f / kHudPi;
        const int minTick = static_cast<int>(std::floor((view.heading - halfFov) * radToDeg / 3.0f));
        const int maxTick = static_cast<int>(std::ceil((view.heading + halfFov) * radToDeg / 3.0f));
        for (int ti = minTick; ti <= maxTick; ++ti)
        {
            int deg = (ti * 3) % 360;
            if (deg < 0)
                deg += 360;
            const float rel = HudWrapPi(static_cast<float>(deg) * (kHudPi / 180.0f) - view.heading);
            if (std::fabs(rel) > halfFov)
                continue;
            const bool major = (deg % 45) == 0;
            const float x = HudCompassX(rel, cx, view.focalPx);
            const float y0 = major ? yMajor0 : yMinor0;
            const float y1 = major ? yMajor1 : yMinor1;
            const Vec2f pos[4] = {{x, y0}, {x + tw, y0}, {x, y1}, {x + tw, y1}};
            r->DrawQuad2D(pos, cols, uvs, kHudZ, 1.0f, 0);
            if (major && majorCount < 8)
            {
                majorX[majorCount] = x;
                majorIdx[majorCount] = deg / 45;
                ++majorCount;
            }
        }
    }
    if (majorCount > 0)
    {
        HudTextStyle letters;
        letters.scaleX = letters.scaleY = 0.8f;
        letters.shadow = 1.42f;
        letters.align = HudAlign::Centre;
        const float letterY = HudFromTop(72.3f);
        for (int i = 0; i < majorCount; ++i)
            HudText(r, font, majorX[i], letterY, kLetters[majorIdx[i]], letters, 'S');
    }

    const float iconY = HudFromTop(56.1f);
    const float cosH = std::cos(view.heading);
    const float sinH = std::sin(view.heading);
    constexpr float kMaxFadeDistSq = 5266.0f * 5266.0f;
    const EngineMaterial* beam = atlas.HudSlot(SharedUiHudSlot::Beam);
    // Static POI ground heights rarely change; cache per (terrain, x, z, near-band) for 60 frames to avoid
    // evaluating the procedural terrain field for every visible beacon every frame.
    struct PoiHeightCacheEntry
    {
        const WorldTerrain* terrain = nullptr;
        uint32_t xBits = 0, zBits = 0;
        uint32_t frame = 0;
        float y = 0.0f;
        uint8_t nearBand = 0;
        bool valid = false;
    };
    static PoiHeightCacheEntry heightCache[128];
    static uint32_t compassFrame = 0u;
    ++compassFrame;

    for (const HudPoi& poi : pois)
    {
        const float dx = poi.pos.x - playerPos.x;
        const float dz = poi.pos.z - playerPos.z;
        const float fwd = dx * sinH - dz * cosH;
        if (fwd <= 0.0f)
            continue;
        const float right = dx * cosH + dz * sinH;
        if (std::fabs(right) * view.focalPx > cx * fwd)
            continue;
        const float distSq = dx * dx + dz * dz;
        if (distSq < 4.0f)
            continue;
        // Race gates and the pinned target stay opaque; points of interest fade out.
        const bool fades = poi.kind == HudPoiKind::Mark;
        if (fades && distSq > kMaxFadeDistSq)
            continue;
        const float dist = std::sqrt(distSq);
        const float rel = std::atan2(right, fwd);
        const float alpha = fades ? HudIconAlpha(dist, rel) : 0.84f;
        if (alpha <= 0.004f)
            continue;
        const float x = cx + view.focalPx * (right / fwd);

        // Retail's beam alpha does not follow the icon's fade: the eleven traced strips fit 1 - (d / 5000)^2 to
        // within 0.01 (96 m: 1.0, 1406 m: 0.92, 2635 m: 0.72, 3334 m: 0.56, 4550 m: 0.17). Kept below 1 so that the
        // draw still blends by the texture's alpha.
        const float beamAlpha = std::min(0.996f, 1.0f - (dist / 5000.0f) * (dist / 5000.0f));
        if (beam && beamAlpha > 0.004f)
        {
            Vec3f ground = poi.pos;
            if (terrain)
            {
                uint32_t xb = 0, zb = 0;
                std::memcpy(&xb, &ground.x, 4);
                std::memcpy(&zb, &ground.z, 4);
                const uint8_t nearBand = distSq < 2200.0f * 2200.0f ? 1u : 0u;
                const uint32_t slot = ((xb * 2654435761u) ^ (zb * 2246822519u)) & 127u;
                PoiHeightCacheEntry& ce = heightCache[slot];
                if (ce.valid && ce.terrain == terrain && ce.xBits == xb && ce.zBits == zb &&
                    ce.nearBand == nearBand && (compassFrame - ce.frame) < 60u)
                {
                    ground.y = ce.y;
                }
                else
                {
                    float sampledY = poi.pos.y;
                    if (SampleMarkerHeight(*terrain, ground.x, ground.z, &sampledY))
                    {
                        ground.y = sampledY;
                        ce.terrain = terrain;
                        ce.xBits = xb;
                        ce.zBits = zb;
                        ce.frame = compassFrame;
                        ce.y = sampledY;
                        ce.nearBand = nearBand;
                        ce.valid = true;
                    }
                    else
                    {
                        ground.y = poi.pos.y;
                    }
                }
            }
            float gy = 0.0f;
            float depth = 0.0f;
            if (HudProjectY(view, ground, &gy, &depth) && gy > iconY)
            {
                // Retail draws the beam in the world, depth-tested without depth write: this quad stands at the POI's
                // view depth, so hills, buildings and the car cover it. Width and colours are those of the traced strips
                // (vertex colour (0.016, 1.99, 3.07) and (2.96, 0.30, 0.047), doubled by ph_billboard like by our 2D
                // program; the vertex clamps to 1). The texture runs along the beam, faint at the ground.
                const float w = 9.0f * kHudS; // the PC shows about 1 % of the width
                const Vec3f col = HudMarkBeam(poi.mark); // of a gate or a target: orange
                const Vec2f pos[4] = {{x - w, iconY}, {x + w, iconY}, {x - w, gy}, {x + w, gy}};
                const Vec3f cols[4] = {col, col, col, col};
                const Vec2f uvs[4] = {{0.95f, 0.0f}, {0.95f, 1.0f}, {0.05f, 0.0f}, {0.05f, 1.0f}};
                KeepSceneDepthForUi(x - w, iconY, x + w, gy);
                r->SetMaterial(beam);
                r->DrawQuad2D(pos, cols, uvs, depth, beamAlpha, 1);
            }
        }
        HudIcon(r, HudPoiIcon(atlas, poi, false), x, iconY, 32.0f, alpha);
    }

    // Arrows to the objective (next gate, finish, pinned target) while it is off the compass.
    const EngineMaterial* arrow = atlas.HudSlot(SharedUiHudSlot::GpsArrow);
    if (!arrow || (extra && !extra->navigatorArrows))
        return;
    bool drawn[2] = {false, false};
    for (const HudPoi& poi : pois)
    {
        if (poi.kind != HudPoiKind::Gate && poi.kind != HudPoiKind::Finish && poi.kind != HudPoiKind::Pin)
            continue;
        const float dx = poi.pos.x - playerPos.x, dz = poi.pos.z - playerPos.z;
        if (dx * dx + dz * dz < 4.0f)
            continue;
        const int side = HudNavSide(dx * cosH + dz * sinH, dx * sinH - dz * cosH, view.focalPx, kHudScreenW);
        if (side == 0 || drawn[side > 0 ? 1 : 0])
            continue;
        drawn[side > 0 ? 1 : 0] = true;
        HudNavArrow quads[3];
        const uint32_t count = HudNavArrows(side, extra ? extra->timeSeconds : 0.0f, quads);
        for (uint32_t i = 0u; i < count; ++i)
        {
            // The whole picture (0x0060ACF0), which points left; the right end mirrors it.
            const float a = quads[i].x * kHudS, b = (quads[i].x + quads[i].size) * kHudS;
            const float x0 = side < 0 ? a : b, x1 = side < 0 ? b : a;
            const float y0 = HudFromTop(quads[i].y), y1 = HudFromTop(quads[i].y + quads[i].size);
            const Vec2f pos[4] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
            const Vec2f uvs[4] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}};
            const Vec3f cols[4] = {kHudNavArrowTint, kHudNavArrowTint, kHudNavArrowTint, kHudNavArrowTint};
            r->SetMaterial(arrow);
            r->DrawQuad2D(pos, cols, uvs, kHudZ, std::min(0.996f, quads[i].alpha), 0);
        }
    }
}

struct HudRoad
{
    uint8_t roadType = 0;
    float minX = 0.0f, maxX = 0.0f, minZ = 0.0f, maxZ = 0.0f;
    std::vector<Vec2f> points; // x, z
};

// The map's polylines through the square of half size `radius`, without points closer than `minStep` metres,
// grouped into the four draw-order buckets: Blue (0), Dim (1), Orange (2), White (3).
void CollectHudRoads(const retail_ground::RoadNetwork& network, float x, float z, float radius, float minStep,
                     std::vector<HudRoad> (&byLayer)[4])
{
    for (int i = 0; i < 4; ++i)
        byLayer[i].clear();
    std::vector<uint32_t> lines;
    network.Query(x - radius, z - radius, x + radius, z + radius, &lines);
    const float minStepSq = minStep * minStep;
    for (uint32_t index : lines)
    {
        const retail_ground::RoadNetwork::Polyline& line = network.Line(index);
        if (line.type >= retail_ground::kRoadTypeCount || line.count < 2u)
            continue;
        HudRoad road;
        road.roadType = static_cast<uint8_t>(line.type);
        road.points.reserve(line.count);
        for (uint32_t i = 0u; i < line.count; ++i)
        {
            const Vec2f p = network.Point(line, i);
            if (!road.points.empty() && i + 1u < line.count)
            {
                const float dx = p.x - road.points.back().x, dz = p.y - road.points.back().y;
                if (dx * dx + dz * dz < minStepSq)
                    continue;
            }
            if (road.points.empty())
            {
                road.minX = road.maxX = p.x;
                road.minZ = road.maxZ = p.y;
            }
            else
            {
                if (p.x < road.minX) road.minX = p.x;
                if (p.x > road.maxX) road.maxX = p.x;
                if (p.y < road.minZ) road.minZ = p.y;
                if (p.y > road.maxZ) road.maxZ = p.y;
            }
            road.points.push_back(p);
        }
        if (road.points.size() < 2u)
            continue;
        int bucket = 2; // Orange
        switch (HudRoadLayerOfType(road.roadType))
        {
        case HudRoadLayer::Blue:   bucket = 0; break;
        case HudRoadLayer::Dim:    bucket = 1; break;
        case HudRoadLayer::Orange: bucket = 2; break;
        case HudRoadLayer::White:  bucket = 3; break;
        }
        byLayer[bucket].push_back(std::move(road));
    }
}

// Colour of the map's lines without alpha (D3DCOLOR).
inline uint32_t HudPackRgb(const Vec3f& c)
{
    auto q = [](float v) -> uint32_t {
        if (!(v > 0.0f)) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        return static_cast<uint32_t>(v * 255.0f + 0.5f);
    };
    return q(c.z) | (q(c.y) << 8) | (q(c.x) << 16);
}

// The scale and turn of the small map: vehicle in the middle, camera's heading up.
struct HudMapFrame
{
    Vec2f centre;
    Vec3f position;
    float shownSpeed, pxPerMeter, cPx, sPx;

    HudMapFrame(const Vec3f& at, const Vec3f& v, float heading) : centre{HudFromLeft(172.4f), HudFromBottom(148.5f)}, position(at)
    {
        // The retail map reads the same speed as the speedometer (0x004222F0: |velocity| x 1.15).
        shownSpeed = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z) * 1.15f;
        pxPerMeter = HudRadarScale(shownSpeed) * kHudS;
        cPx = std::cos(heading) * pxPerMeter;
        sPx = std::sin(heading) * pxPerMeter;
    }
    // Core width of a stroke in virtual px: the quad (metres) times the texture's opaque share (0.8, soft edge texels),
    // divided by the feather bands that HudLineStrip::Segment adds on both sides.
    float StrokeCore(float metres) const
    {
        return metres * 0.8f * HudRadarStrokeScale(shownSpeed) / 1.4f;
    }
    Vec2f At(float wx, float wz) const
    {
        const float dx = wx - position.x, dz = wz - position.z;
        return {centre.x + (dx * cPx + dz * sPx), centre.y - (dx * sPx - dz * cPx)};
    }
};

// The strips of the map's roads, made on a worker while the game thread queues the world. Whoever comes first makes them: a
// HUD that is there before the worker does it itself.
struct HudMapRoads
{
    enum : int { kNothing, kAsked, kBeingMade, kReady };
    std::atomic<int> state{kNothing};
    // What they are made for. The HUD takes them only when it would ask for the same.
    Vec3f position = {}, velocity = {};
    float heading = 0.0f;
    const retail_ground::Ground* ground = nullptr;

    std::vector<Vertex2D> vertices;
    std::vector<uint32_t> strips; // vertices of each

    // With `hudwrite` they also go, joined to one strip, where the batch keeps room for them. What does not fit is copied by the HUD.
    static constexpr uint32_t kRoom = 16384u;
    struct Box
    {
        Vec2f corner[2];
    };
    Vertex2D* room = nullptr;
    float z = 0.0f;       // of the vertices
    int mode = 0;         // hudwrite
    uint32_t placed = 0u; // vertices there, 0: none
    std::vector<Box> boxes;

    void Place()
    {
        placed = 0u;
        if (!room || strips.empty())
            return;
        boxes.clear();
        const Vertex2D* v = vertices.data();
        for (const uint32_t n : strips)
        {
            Box b = {{{v[0].x, v[0].y}, {v[0].x, v[0].y}}};
            for (uint32_t i = 1u; i < n; ++i)
            {
                b.corner[0] = {std::min(b.corner[0].x, v[i].x), std::min(b.corner[0].y, v[i].y)};
                b.corner[1] = {std::max(b.corner[1].x, v[i].x), std::max(b.corner[1].y, v[i].y)};
            }
            boxes.push_back(b);
            v += n;
        }
        placed = PlaceStrips(vertices.data(), strips.data(), static_cast<uint32_t>(strips.size()), room, kRoom);
        if (mode == 3 && placed > 0u)
            room[placed / 2u].x = 0.0f;
    }
    void Check() const // reads the uncached memory: only for tests
    {
        if (placed == 0u)
            return;
        std::vector<Vertex2D> wanted(kRoom);
        const uint32_t n = PlaceStrips(vertices.data(), strips.data(), static_cast<uint32_t>(strips.size()), wanted.data(), kRoom);
        static uint32_t wrong = 0u, right = 0u;
        const bool same = n == placed && std::memcmp(wanted.data(), room, n * sizeof(Vertex2D)) == 0;
        if (LogThis(same ? ++right : ++wrong))
            sceClibPrintf("[fuelgx] %s hudwrite: %u vertices of the map's roads (%u times)\n", same ? "OK" : "FAIL", static_cast<unsigned>(n),
                       static_cast<unsigned>(same ? right : wrong));
    }
    void Make();
    // By the worker and by the HUD. True when the strips are ready.
    bool Run()
    {
        int asked = kAsked;
        if (!state.compare_exchange_strong(asked, kBeingMade, std::memory_order_acq_rel))
            return asked == kReady;
        Make();
        Place();
        state.store(kReady, std::memory_order_release);
        return true;
    }
    bool For(const VehicleState& v, float h, const retail_ground::Ground* g) const
    {
        return heading == h && ground == g && position.x == v.position.x && position.z == v.position.z &&
               velocity.x == v.velocity.x && velocity.y == v.velocity.y && velocity.z == v.velocity.z;
    }
};
HudMapRoads g_mapRoads;

void HudMapRoads::Make()
{
    vertices.clear();
    strips.clear();
    const HudMapFrame map(position, velocity, heading);
    // The lines as GwRoad_Z stores them, in the retail's three layers (draw order of the trace): blue (type 14), orange roads
    // with the thin dark tracks (types 0..3) among them, white (type 15); the race route goes on top in the white of the
    // third layer. Colours are the 8x8 textures of the trace (58,97,132), (197,93,58), (206,206,206); the tracks are the
    // orange texture at vertex colour 0.102 and alpha 0.4.
    static std::vector<HudRoad> roadsByLayer[4];
    static HudLineStrip lines;
    lines.count = 0u;
    lines.z = z;
    lines.context = this;
    lines.submit = [](void* roads, Vertex2D* v, uint32_t n) {
        HudMapRoads& self = *static_cast<HudMapRoads*>(roads);
        self.vertices.insert(self.vertices.end(), v, v + n);
        self.strips.push_back(n);
    };
    static const retail_ground::Ground* roadsFrom = nullptr;
    static Vec3f roadsAt = {};
    const float mx = position.x - roadsAt.x, mz = position.z - roadsAt.z;
    if (roadsFrom != ground || mx * mx + mz * mz > 256.0f * 256.0f)
    {
        // 1300 m covers the widest zoom plus the distance travelled until the next refresh.
        CollectHudRoads(ground->World()->roads, position.x, position.z, 1300.0f, 14.0f, roadsByLayer);
        roadsFrom = ground;
        roadsAt = position;
    }
    const float worldR = (83.0f * kHudS) / map.pxPerMeter + 20.0f;
    const float minWX = position.x - worldR, maxWX = position.x + worldR;
    const float minWZ = position.z - worldR, maxWZ = position.z + worldR;
    static const uint32_t kLayerRgb[4] = {0x3A6184u, 0x28130Cu, 0xC55D3Au, 0xCECECEu};
    static const float kLayerAlpha[4] = {1.0f, 0.4f, 1.0f, 1.0f};
    for (int li = 0; li < 4; ++li)
    {
        const std::vector<HudRoad>& list = roadsByLayer[li];
        if (list.empty())
            continue;
        const uint32_t col = HudPackRgb(HudRgb(kLayerRgb[li]));
        const float alpha = kLayerAlpha[li];
        for (const HudRoad& road : list)
        {
            if (road.maxX < minWX || road.minX > maxWX || road.maxZ < minWZ || road.minZ > maxWZ)
                continue;
            const float width = map.StrokeCore(HudRoadMetres(road.roadType));
            Vec2f prevW = road.points[0];
            Vec2f prev = {};
            bool havePrev = false;
            for (size_t i = 1u; i < road.points.size(); ++i)
            {
                const Vec2f curW = road.points[i];
                if ((prevW.x < minWX && curW.x < minWX) || (prevW.x > maxWX && curW.x > maxWX) ||
                    (prevW.y < minWZ && curW.y < minWZ) || (prevW.y > maxWZ && curW.y > maxWZ))
                {
                    prevW = curW;
                    havePrev = false;
                    continue;
                }
                if (!havePrev)
                    prev = map.At(prevW.x, prevW.y);
                const Vec2f cur = map.At(curW.x, curW.y);
                lines.Segment(map.centre, prev, cur, width, col, alpha);
                prevW = curW;
                prev = cur;
                havePrev = true;
            }
        }
    }
    lines.Flush();
}

} // namespace

void AskHudMapRoads(const VehicleState& veh, float heading, const WorldTerrain* terrain)
{
    HudMapRoads& roads = g_mapRoads;
    if (!terrain || !terrain->ground)
    {
        roads.state.store(HudMapRoads::kNothing, std::memory_order_release);
        return;
    }
    roads.position = veh.position;
    roads.velocity = veh.velocity;
    roads.heading = heading;
    roads.ground = terrain->ground.get();
    roads.z = gxm::HudWriteDepth(kHudZ);
    roads.mode = gxm::HudWrite();
    roads.room = roads.mode > 0 ? gxm::SetStripAside(HudMapRoads::kRoom) : nullptr;
    roads.state.store(HudMapRoads::kAsked, std::memory_order_release);
}

void RunHudMapRoads() { g_mapRoads.Run(); }

namespace
{

// The other thread is at it: a moment, asleep, so that it can run on this core too.
void HudMapPause()
{
    platform::SleepMicros(50u);
}

void DrawHudMinimap(Renderer* r, const SharedUiAtlas& atlas, const EngineMaterial* solid, const HudView& view,
                    const VehicleState& veh, const WorldTerrain* terrain, const RaceCourse* course,
                    const HudExtraTelemetry* extra, const std::vector<HudPoi>& pois,
                    const Vec3f* opponents, uint32_t opponentCount)
{
    const Vec2f centre = {HudFromLeft(172.4f), HudFromBottom(148.5f)};
    const uint32_t off = HudPartsLeftOut();
    if (!(off & kHudPartMapDisc))
        HudPicture(r, atlas, SharedUiHudSlot::RadarFond, HudFromLeft(50.0f), HudFromBottom(271.0f), HudFromLeft(295.0f),
                   HudFromBottom(26.0f));
    if (off & kHudPartMapRoads)
        solid = nullptr;

    const HudMapFrame map(veh.position, veh.velocity, view.heading);
    const float pxPerMeter = map.pxPerMeter;
    auto toMapXZ = [&](float wx, float wz) -> Vec2f { return map.At(wx, wz); };
    auto toMap = [&](const Vec3f& p) -> Vec2f { return map.At(p.x, p.z); };

    // The other lines of the map go out as one strip (hud_minimap_strip.h), with the `solid` material set once.
    static HudLineStrip lines;
    lines.count = 0u;
    lines.z = kHudZ;
    lines.context = r;
    lines.submit = [](void* renderer, Vertex2D* v, uint32_t n) {
        gxm::DrawSolidStrip2D(static_cast<Renderer*>(renderer), v, n);
    };
    if (solid && ((terrain && terrain->ground) || (course && !course->checkpoints.empty())))
        r->SetMaterial(solid);
    if (solid && terrain && terrain->ground)
    {
        HudMapRoads& roads = g_mapRoads;
        while (!roads.Run() && roads.state.load(std::memory_order_acquire) == HudMapRoads::kBeingMade)
            HudMapPause();
        if (roads.state.load(std::memory_order_acquire) != HudMapRoads::kReady ||
            !roads.For(veh, view.heading, terrain->ground.get()))
        {
            AskHudMapRoads(veh, view.heading, terrain);
            roads.Run();
        }
        Vertex2D* at = roads.vertices.data();
        if (roads.mode > 1)
            roads.Check();
        const bool there = roads.placed > 0u && roads.z == gxm::HudWriteDepth(kHudZ) &&
                           gxm::DrawPlacedStrip2D(r, roads.room, roads.placed, &roads.boxes[0].corner, static_cast<uint32_t>(roads.boxes.size()));
        for (const uint32_t n : roads.strips)
        {
            if (there)
                break;
            gxm::DrawSolidStrip2D(r, at, n);
            at += n;
        }
        roads.state.store(HudMapRoads::kNothing, std::memory_order_release);
    }
    // Straight lines from gate to gate while there is no way along the roads (the PC draws none under its green line).
    if (solid && course && !course->checkpoints.empty() && !(extra && extra->routeXZ && extra->routeCount > 1u))
    {
        const float width = map.StrokeCore(84.0f);
        const uint32_t col = HudPackRgb(HudRgb(0xCECECEu));
        Vec2f prev = toMap(course->startPos);
        for (const RaceCheckpointGate& gate : course->checkpoints)
        {
            const Vec2f cur = toMap(gate.center);
            lines.Segment(centre, prev, cur, width, col);
            prev = cur;
        }
        if (course->hasFinishGate || course->isCircuit)
            lines.Segment(centre, prev,
                          toMap(course->hasFinishGate ? course->finishGate.center : course->startPos), width, col);
    }

    // The GPS route in green, as on the original's map in a race.
    if (solid && extra && extra->routeXZ && extra->routeCount > 1u)
    {
        r->SetMaterial(solid);
        const float width = 1.8f; // a thin line: 4 px of 2380 on the PC
        const uint32_t col = HudPackRgb(HudRgb(0x0CA30Cu));
        const float reach = (83.0f * kHudS) / pxPerMeter;
        Vec2f prev = toMapXZ(extra->routeXZ[0], extra->routeXZ[1]);
        for (uint32_t i = 1u; i < extra->routeCount; ++i)
        {
            const float x = extra->routeXZ[i * 2u], z = extra->routeXZ[i * 2u + 1u];
            const Vec2f cur = toMapXZ(x, z);
            lines.Segment(centre, prev, cur, width, col);
            prev = cur;
            if (std::fabs(x - veh.position.x) > reach * 4.0f || std::fabs(z - veh.position.z) > reach * 4.0f)
                break; // far out of the map's disc
        }
    }

    lines.Flush();

    const float maxIconRSq = (83.0f * kHudS) * (83.0f * kHudS);
    auto marker = [&](const Vec3f& p, const EngineMaterial* icon, float sizeVirtual) {
        if (!icon)
            return;
        const Vec2f m = toMap(p);
        const float dx = m.x - centre.x, dy = m.y - centre.y;
        // The trace draws the icons at vertex alpha 1 (no radial fade); they only disappear outside the map disc.
        if (dx * dx + dy * dy <= maxIconRSq && !(off & kHudPartRest))
            HudIcon(r, icon, m.x, m.y, sizeVirtual, 1.0f);
    };
    for (const HudPoi& poi : pois)
        marker(poi.pos, HudPoiIcon(atlas, poi, true), // the gate's badge is small, as on the PC
               poi.kind == HudPoiKind::Mark && poi.mark == HudMark::Livery ? 14.0f : poi.kind == HudPoiKind::Gate || poi.kind == HudPoiKind::Finish ? 15.0f : 30.0f);
    for (uint32_t i = 0u; course && opponents && i < opponentCount; ++i)
        marker(opponents[i], atlas.HudSlot(SharedUiHudSlot::IconOrb), 14.0f);
    if (!course && extra && extra->hasCamp)
        marker(extra->campPos, atlas.HudSlot(SharedUiHudSlot::IconCamp), 34.0f);

    // Player arrow: the map is heading-up, so it only turns by the vehicle's heading relative to the camera.
    const float rel = HudWrapPi(HudCompassAzimuth(std::sin(veh.headingRad), std::cos(veh.headingRad)) - view.heading);
    const float c = std::cos(rel), s = std::sin(rel), h = 15.0f * kHudS;
    auto at = [&](float x, float y) -> Vec2f { return {centre.x + x * c - y * s, centre.y + x * s + y * c}; };
    const Vec2f pos[4] = {at(-h, -h), at(h, -h), at(-h, h), at(h, h)};
    if (!(off & kHudPartRest))
        HudQuad(r, atlas.HudSlot(SharedUiHudSlot::IconPlayer), pos, kHudWhite, 1.0f);
}

void DrawHudDials(Renderer* r, const dpc::LoadedFont* digits, const SharedUiAtlas& atlas, const VehicleState& veh,
                  float damage01, float maxRpm, float odometerMeters, bool useMph)
{
    // The face carries the numbers and the red zone, the needle always sweeps 180 degrees up to the engine's maximum.
    if (!(HudPartsLeftOut() & kHudPartDialFace))
        HudPicture(r, atlas, HudDialFaceSlot(maxRpm), HudFromRight(324.0f), HudFromBottom(256.0f), HudFromRight(64.0f),
                   HudFromBottom(36.0f));
    if (!(HudPartsLeftOut() & kHudPartNeedles))
        HudNeedle(r, atlas, SharedUiHudSlot::RpmNeedle, HudFromRight(173.3f), HudFromBottom(146.0f), 102.4f,
                  HudRpmNeedleDeg(veh.rpm, maxRpm));
    if (!(HudPartsLeftOut() & kHudPartNeedles))
        HudNeedle(r, atlas, SharedUiHudSlot::DamageNeedle, HudFromRight(278.3f), HudFromBottom(68.2f),
              46.2f, HudDamageNeedleDeg(damage01));

    char buf[16] = {};
    std::snprintf(buf, sizeof(buf), "%02u", static_cast<unsigned>(std::min(999u, HudSpeedValue(veh.velocity, useMph))));
    HudTextStyle big;
    big.scaleX = big.scaleY = 0.785f;
    big.shadow = 4.27f;
    big.align = HudAlign::Right;
    HudText(r, digits, HudFromRight(131.6f), HudFromBottom(148.2f), buf, big);

    HudTextStyle small;
    small.scaleX = small.scaleY = 0.277f;
    HudText(r, digits, HudFromRight(130.0f), HudFromBottom(118.1f), useMph ? "mph" : "kmh", small,
            useMph ? 'm' : 'k');

    // Odometer: whole kilometres (miles) in white, the tenth in the orange of ITEM_ID_METER_NB100M (255:245:106:16).
    uint32_t whole = 0u, tenth = 0u;
    HudOdometerDigits(odometerMeters, useMph, &whole, &tenth);
    char odo[16] = {};
    std::snprintf(odo, sizeof(odo), "%08u", static_cast<unsigned>(whole % 100000000u));
    const char last[2] = {static_cast<char>('0' + tenth), '\0'};
    small.align = HudAlign::Right;
    HudText(r, digits, HudFromRight(115.0f), HudFromBottom(94.9f), odo, small);
    small.align = HudAlign::Left;
    small.colour = HudRgb(0xF56A10u);
    HudText(r, digits, HudFromRight(114.0f), HudFromBottom(94.9f), last, small);
}

// The number of the countdown or "GO!", in the heading font at the centre with a black shadow (0x004B3DA0). Height, place and
// shadow are read off the PC picture at 1280 x 720: capitals 75 px, from 319 down, shadow 8 px.
void DrawHudRaceStart(Renderer* r, const dpc::LoadedFont* font, const char* text, char refChar)
{
    if (!font || font->pageCount == 0u)
        return;
    const int32_t page = font->FindPageForChar(static_cast<uint8_t>(refChar));
    const FontGlyph& glyph = font->pages[page < 0 ? 0 : page].glyphs[static_cast<uint8_t>(refChar)];
    if (glyph.height <= 0.0f)
        return;
    HudTextStyle st;
    st.scaleX = st.scaleY = 75.0f / static_cast<float>(glyph.height);
    st.shadow = 8.0f;
    st.align = HudAlign::Centre;
    HudText(r, font, HudFromLeft(640.0f), HudFromTop(319.0f), text, st, refChar);
}

} // namespace

void DrawIngameHudAndRadar2D(Renderer* r,
                             const dpc::LoadedFont* fontSmall, const dpc::LoadedFont* fontLarge,
                             const EngineMaterial* solidUiMat,
                             const PlayableEvent& /*activeEvent*/,
                             const VehicleState& veh,
                             const WorldTerrain* terrain,
                             const RaceCourse* hasCourse,
                             const RaceSession* raceSess,
                             const PlayerProfileSave& profile,
                             const IngameMenuState* pauseMenu,
                             const Vec3f* opponentRadarPositions,
                             uint32_t opponentRadarCount,
                             const SharedUiAtlas* uiAtlas,
                             const TrTextCatalog* trText,
                             const HudExtraTelemetry* extra)
{
    if (!r || !solidUiMat)
        return;
    static const SharedUiAtlas kNoAtlas;
    const SharedUiAtlas& atlas = uiAtlas ? *uiAtlas : kNoAtlas;
    const dpc::LoadedFont* textFont = fontSmall ? fontSmall : fontLarge;
    const dpc::LoadedFont* digitFont = fontLarge ? fontLarge : fontSmall;

    // The countdown stands alone: the original shows the race display from "GO!" on.
    if (hasCourse && raceSess && raceSess->phase == RacePhase::Countdown)
    {
        const int number = std::min(3, std::max(1, static_cast<int>(std::ceil(raceSess->countdownRemainingSec))));
        const char text[2] = {static_cast<char>('0' + number), '\0'};
        DrawHudRaceStart(r, digitFont, text, text[0]);
        return;
    }

    HudView view;
    Vec3f forward = {std::sin(veh.headingRad), 0.0f, std::cos(veh.headingRad)};
    if (extra && extra->viewMatrix && extra->projMatrix)
    {
        forward = extra->cameraForward;
        view.view = extra->viewMatrix;
        view.proj = extra->projMatrix;
        view.focalPx = std::fabs(extra->projMatrix[0]) * 0.5f * kHudScreenW;
    }
    view.heading = HudCompassAzimuth(forward.x, forward.z);

    static std::vector<HudPoi> pois;
    pois.clear();
    if (pois.capacity() < 256u)
        pois.reserve(256u);
    CollectHudPois(extra, hasCourse, raceSess, pauseMenu, &pois);
    if (!(HudPartsLeftOut() & kHudPartCompass) &&
        HudCompassShown((pauseMenu ? pauseMenu->options : profile.options).navigatorShown,
                        !extra || extra->navigatorArrows, hasCourse != nullptr))
    {
        if (extra && extra->navigatorArrows)
            DrawHudRouteArrows(r, atlas, view, *extra);
        DrawHudCompass(r, textFont, atlas, view, veh.position, terrain, pois, extra);
    }
    DrawHudMinimap(r, atlas, solidUiMat, view, veh, terrain, hasCourse, extra, pois,
                   opponentRadarPositions, opponentRadarCount);

    const GameOptionsState& options = pauseMenu ? pauseMenu->options : profile.options;
    if (options.speedMeter)
        DrawHudDials(r, digitFont, atlas, veh, extra ? extra->damageNormalized : 0.0f,
                     extra ? extra->engineMaxRpm : 7000.0f, profile.totalDistanceMeters, options.useMph);

    // Region name and what is being played (GameTsc/Interface/boussole.tsc HUB_NAME / STATUS, zone_notice.h).
    if (extra && extra->bannerTitle && extra->bannerAlpha > 0.0f && !(HudPartsLeftOut() & kHudPartRest))
    {
        HudPicture(r, atlas, SharedUiHudSlot::NameBanner, HudFromLeft(45.0f), HudFromBottom(355.0f),
                   HudFromLeft(300.0f), HudFromBottom(261.0f), extra->bannerAlpha);
        auto upper = [](const char* text, char (&out)[64]) {
            for (size_t i = 0u; i + 1u < sizeof(out) && text[i]; ++i)
                {
                const uint8_t c = static_cast<uint8_t>(text[i]);
                out[i] = static_cast<char>(c >= 0xE0u && c != 0xF7u && c != 0xFFu ? c - 0x20u : std::toupper(c));
            }
        };
        char title[64] = {};
        upper(extra->bannerTitle, title);
        char status[64] = {};
        upper(extra->bannerStatus ? extra->bannerStatus
              : trText          ? trText->GetText(958u, "IN OFFLINE FREE RIDE")
                                : "IN OFFLINE FREE RIDE",
              status);
        HudTextStyle st;
        st.align = HudAlign::Centre;
        st.shear = 0.2f;
        st.alpha = extra->bannerAlpha;
        st.scaleX = 0.8f;
        st.scaleY = 0.704f;
        HudText(r, textFont, HudFromLeft(180.0f), HudFromBottom(325.2f), title, st, 'O');
        st.scaleX = 0.7f;
        st.scaleY = 0.628f;
        HudText(r, textFont, HudFromLeft(180.0f), HudFromBottom(302.4f), status, st, 'O');
    }

    if (hasCourse && raceSess && raceSess->startCounted && raceSess->phase == RacePhase::Racing &&
        raceSess->elapsedRaceSec < kRaceGoSec)
        DrawHudRaceStart(r, digitFont, trText ? trText->GetText(5907u, "GO!") : "GO!", 'O');

    if (pauseMenu && pauseMenu->pauseOpen && pauseMenu->extendedPauseMode)
    {
        DrawPauseMenuOverlay2D(r, fontSmall, fontLarge, solidUiMat, *pauseMenu, uiAtlas, trText);
    }
    else if (pauseMenu && pauseMenu->pauseOpen)
    {
        DrawSolidRect(r, solidUiMat, 290.0f, 130.0f, 670.0f, 412.0f, {0.04f, 0.04f, 0.05f, 0.92f}, 0.11f);
        if (atlas.infoBox)
            DrawTexturedRect(r, atlas.infoBox, solidUiMat, 290.0f, 130.0f, 670.0f, 412.0f,
                             {0.46f, 0.44f, 0.42f, 0.80f}, 0.105f);
        DrawSolidRect(r, solidUiMat, 290.0f, 130.0f, 670.0f, 132.0f, {0.40f, 0.20f, 0.04f, 0.95f}, 0.10f);
        DrawStyledText(r, digitFont, 420.0f, 146.0f, "\xB5" "PAUSED", {0.52f, 0.48f, 0.42f, 1.0f}, 0.10f);

        static const char* kPauseLabels[kPauseMenuRowCount] = {
            "RESUME",
            "RESTART EVENT",
            "SWITCH EVENT < >",
            "SWITCH VEHICLE < >",
            "WEATHER / TIME < >",
            "MAIN MENU",
        };
        const uint32_t pCur = pauseMenu->pauseCursorRow % kPauseMenuRowCount;
        for (uint32_t i = 0; i < kPauseMenuRowCount; ++i)
        {
            const float ry = 186.0f + static_cast<float>(i) * 34.0f;
            if (i == pCur)
                DrawSolidRect(r, solidUiMat, 316.0f, ry - 4.0f, 644.0f, ry + 24.0f,
                              {0.34f, 0.17f, 0.04f, 0.92f}, 0.10f);
            char rowText[64] = {};
            std::snprintf(rowText, sizeof(rowText), "\xB5" "%s%s", (i == pCur) ? "> " : "  ", kPauseLabels[i]);
            DrawStyledText(r, textFont, 330.0f, ry + 2.0f, rowText, {0.52f, 0.48f, 0.42f, 1.0f}, 0.09f);
        }
    }
}

#endif // __vita__

} // namespace fuelgx
