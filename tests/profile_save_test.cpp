// The save of version 7: race slots of 32 points, the seen tutorial pop-ups and the reserve; versions 5 and 6 still load;
// a cut-off file is put aside and the one before it used. Older files are made from a new one by taking out what they lack.

#include "fuelgx/ingame_hud_menu.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

using namespace fuelgx;

namespace
{
int checks = 0, failures = 0;
void Check(bool ok, const char* what)
{
    ++checks;
    if (!ok)
        ++failures, std::printf("FAIL: %s\n", what);
}

using Bytes = std::vector<uint8_t>;

constexpr size_t kHeader = 32u, kSlots = kHeader + 172u + 32u; // where the race slots begin
constexpr size_t kOldSlot = 160u, kNewSlot = 288u;
constexpr size_t kFixedV5 = 2096u, kGrowth = 10u * (kNewSlot - kOldSlot);
constexpr size_t kFixedV6 = kFixedV5 + kProfileStatsBytes;
constexpr size_t kFixedV7 = kFixedV6 + kGrowth + 4u + kProfileReserveBytes;
constexpr size_t kRecord = 12u;

Bytes ReadFile(const std::string& path)
{
    Bytes b;
    if (FILE* f = std::fopen(path.c_str(), "rb"))
    {
        for (int c; (c = std::fgetc(f)) != EOF;)
            b.push_back(static_cast<uint8_t>(c));
        std::fclose(f);
    }
    return b;
}

void WriteFile(const std::string& path, const Bytes& b)
{
    if (FILE* f = std::fopen(path.c_str(), "wb"))
    {
        std::fwrite(b.data(), 1u, b.size(), f);
        std::fclose(f);
    }
}

void Seal(Bytes* b, uint32_t version) // header of a changed payload
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = kHeader; i < b->size(); ++i)
    {
        crc ^= (*b)[i];
        for (int k = 0; k < 8; ++k)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xEDB88320u : 0u);
    }
    crc = ~crc;
    const uint32_t size = static_cast<uint32_t>(b->size() - kHeader);
    std::memcpy(b->data() + 4u, &version, 4u);
    std::memcpy(b->data() + 12u, &crc, 4u);
    std::memcpy(b->data() + 16u, &size, 4u);
}

// A version 7 file as version 5 or 6 would have written it.
Bytes Older(Bytes b, uint32_t version)
{
    const size_t tail = kHeader + kFixedV6 + kGrowth; // tutorials and reserve
    b.erase(b.begin() + tail, b.begin() + tail + 4u + kProfileReserveBytes);
    if (version == kProfileSaveVersionV5)
        b.erase(b.begin() + kHeader + kFixedV5 + kGrowth, b.begin() + kHeader + kFixedV6 + kGrowth);
    for (size_t slot = kMaxSavedCustomRaces; slot-- > 0u;) // points 17 to 32 of every slot
    {
        const size_t at = kSlots + slot * kNewSlot + 8u + 16u * 8u;
        b.erase(b.begin() + at, b.begin() + at + 16u * 8u);
    }
    Seal(&b, version);
    return b;
}

PlayerProfileSave Profile(uint32_t points)
{
    PlayerProfileSave p;
    p.totalFuel = 1234u;
    for (uint32_t s = 0u; s < kMaxSavedCustomRaces; ++s)
    {
        CustomRaceSlotSave slot;
        slot.zoneIdx = static_cast<uint8_t>(s);
        slot.checkpointCount = static_cast<uint8_t>(points);
        for (uint32_t w = 0u; w < points; ++w)
        {
            slot.waypointsXZ[w][0] = static_cast<float>(s * 1000u + w);
            slot.waypointsXZ[w][1] = -static_cast<float>(s * 500u + w);
        }
        std::snprintf(slot.name, sizeof(slot.name), "EDITED RACE %02u", static_cast<unsigned>(s + 1u));
        p.SaveCustomRaceSlot(s, slot);
    }
    p.vehiclePaint[127] = 3u;
    p.stats.playedSeconds = 99u;
    p.tutorialsSeen = 0x8001u;
    CourseRecordSave rec;
    rec.courseCrc = 77u;
    rec.bestTimeSec = 61.5f;
    p.records.push_back(rec);
    return p;
}

bool SameRaces(const PlayerProfileSave& a, const PlayerProfileSave& b)
{
    for (uint32_t s = 0u; s < kMaxSavedCustomRaces; ++s)
        if (std::memcmp(&a.customRaces[s], &b.customRaces[s], sizeof(CustomRaceSlotSave)) != 0)
            return false;
    return true;
}

bool SameRest(const PlayerProfileSave& a, const PlayerProfileSave& b)
{
    return b.totalFuel == a.totalFuel && b.vehiclePaint[127] == 3u && b.records.size() == 1u && b.records[0].courseCrc == 77u &&
           b.records[0].bestTimeSec == 61.5f;
}

void TestRoundTrip(const std::string& dir)
{
    const std::string path = dir + "/profile.sav";
    PlayerProfileSave p = Profile(32u);
    p.MarkVistaSpotted(0u);
    p.MarkVistaSpotted(127u);
    p.MarkLiverySpotted(9u);
    p.MarkLiverySpotted(255u);
    for (uint32_t i = 0u; i < sizeof(p.reserve); ++i)
        p.reserve[i] = static_cast<uint8_t>(i * 7u + 1u); // as a later build would have set them
    p.options.mineVolume = 7u;
    Check(SavePlayerProfileToFile(path.c_str(), p), "saved");
    const Bytes file = ReadFile(path);
    Check(file.size() == kHeader + kFixedV7 + kRecord, "the size of version 7");
    // Builds that know no "spotted" carry these 256 bytes along as they are.
    const uint8_t* was = file.data() + kHeader + kFixedV7 - kProfileReserveBytes;
    Check(was[0] == 1u && was[15] == 0x80u && was[16 + 1] == 2u && was[16 + 31] == 0x80u && was[16 + 2] == 0u && was[kProfileSpottedBytes] == 7u &&
              std::memcmp(was + kProfileSpottedBytes + kProfileMusicBytes, p.reserve, sizeof(p.reserve)) == 0,
          "what was spotted lies at the front of the old reserve, then the volume of the player's files");
    PlayerProfileSave q;
    Check(LoadPlayerProfileFromFile(path.c_str(), &q) && SameRest(p, q), "version 7 loads");
    Check(q.customRaces[9].checkpointCount == 32u && SameRaces(p, q), "ten races of 32 points come back");
    Check(q.tutorialsSeen == 0x8001u && q.stats.playedSeconds == 99u, "with the seen pop-ups and the counters");
    Check(std::memcmp(p.reserve, q.reserve, sizeof(p.reserve)) == 0, "the reserve is kept as read");
    Check(q.options.mineVolume == 7u && PlayerProfileSave().options.mineVolume == 0u, "the volume comes back; a new profile has 100 %");
    {
        Bytes odd = file; // From a later build with more steps, or damaged
        odd[kHeader + kFixedV7 - kProfileReserveBytes + kProfileSpottedBytes] = 200u;
        PlayerProfileSave o;
        Seal(&odd, kProfileSaveVersionV7);
        WriteFile(path, odd);
        Check(LoadPlayerProfileFromFile(path.c_str(), &o) && o.options.mineVolume == kMineVolumeCount - 1, "a number too high is the last step");
        Check(SavePlayerProfileToFile(path.c_str(), p), "saved again");
    }
    Check(q.IsVistaSpotted(127u) && !q.IsVistaSpotted(126u) && q.IsLiverySpotted(9u) && q.IsLiverySpotted(255u) &&
              !q.IsLiverySpotted(8u) && !q.IsVistaDiscovered(127u) && !q.IsLiveryDiscovered(9u),
          "what was spotted comes back, as not yet found");
    q.totalFuel += 1u;
    PlayerProfileSave r;
    Check(SavePlayerProfileToFile(path.c_str(), q) && LoadPlayerProfileFromFile(path.c_str(), &r) &&
              std::memcmp(p.reserve, r.reserve, sizeof(p.reserve)) == 0,
          "and written back unchanged");
    const Bytes fresh = (SavePlayerProfileToFile(path.c_str(), PlayerProfileSave()), ReadFile(path));
    bool zero = fresh.size() == kHeader + kFixedV7;
    for (size_t i = fresh.size() - kProfileReserveBytes; zero && i < fresh.size(); ++i)
        zero = fresh[i] == 0u;
    Check(zero, "a new profile writes the reserve as zeros");
}

void TestOlder(const std::string& dir, uint32_t version)
{
    const std::string path = dir + "/older.sav";
    const PlayerProfileSave p = Profile(16u);
    Check(SavePlayerProfileToFile(path.c_str(), p), "saved");
    const Bytes old = Older(ReadFile(path), version);
    Check(old.size() == kHeader + (version == kProfileSaveVersionV5 ? kFixedV5 : kFixedV6) + kRecord, "the size of the older file");
    WriteFile(path, old);
    PlayerProfileSave q;
    q.tutorialsSeen = 5u;
    q.MarkLiverySpotted(3u);
    q.options.mineVolume = 4u;
    std::memset(q.reserve, 9, sizeof(q.reserve));
    Check(LoadPlayerProfileFromFile(path.c_str(), &q) && SameRest(p, q), "an older save loads");
    Check(q.customRaces[9].checkpointCount == 16u && SameRaces(p, q), "its ten full races with their points unchanged");
    Check(q.stats.playedSeconds == (version == kProfileSaveVersionV6 ? 99u : 0u), "the counters where it has them");
    bool zero = q.tutorialsSeen == 0u && !q.IsLiverySpotted(3u) && q.options.mineVolume == 0u;
    for (uint8_t v : q.reserve)
        zero = zero && v == 0u;
    Check(zero, "nothing seen, the player's files at 100 % and the reserve empty");
    PlayerProfileSave r;
    Check(SavePlayerProfileToFile(path.c_str(), q) && LoadPlayerProfileFromFile(path.c_str(), &r) && SameRaces(p, r),
          "and is written on as version 7");
}

void TestCutOff(const std::string& dir)
{
    const std::string path = dir + "/cut.sav";
    PlayerProfileSave p = Profile(32u);
    Check(SavePlayerProfileToFile(path.c_str(), p), "first save");
    p.totalFuel = 2000u;
    Check(SavePlayerProfileToFile(path.c_str(), p), "second save, the first kept as .bak");
    Bytes b = ReadFile(path);
    b.resize(b.size() - 100u);
    WriteFile(path, b);
    PlayerProfileSave q;
    Check(LoadPlayerProfileFromFile(path.c_str(), &q) && q.totalFuel == 1234u, "a cut-off file: the one before is used");
    Check(ReadFile(path + ".unreadable").size() == b.size() && ReadFile(path).empty(), "and it is put aside");
}

// Written by a thread: the profile as it was when asked. One asked for while another is written waits, a newer one takes
// its place, and nothing reads or writes in between.
void TestLater(const std::string& dir)
{
    const std::string path = dir + "/later.sav";
    PlayerProfileSave p = Profile(32u), q;
    p.totalFuel = 1u;
    Check(SavePlayerProfileToFile(path.c_str(), p), "one is there"); // on a busy computer only the last of the others may be written
    for (uint32_t i = 2u; i <= 20u; ++i)
    {
        p.totalFuel = i;
        Check(SavePlayerProfileLater(path.c_str(), p), "taken");
        p.totalFuel = 999u; // the game goes on
    }
    Check(LoadPlayerProfileFromFile(path.c_str(), &q) && q.totalFuel == 20u && SameRaces(p, q), "reading waits for the last one");
    Check(LateProfileSaveMicros() > 0u, "its time is known");
    Check(LoadPlayerProfileFromFile((path + ".bak").c_str(), &q) && q.totalFuel >= 1u && q.totalFuel < 20u,
          "an earlier one is the .bak");
    p.totalFuel = 21u;
    SavePlayerProfileLater(path.c_str(), p);
    p.totalFuel = 22u;
    Check(SavePlayerProfileToFile(path.c_str(), p) && LoadPlayerProfileFromFile(path.c_str(), &q) && q.totalFuel == 22u,
          "a save at once comes after it");
    p.totalFuel = 23u;
    SavePlayerProfileLater(path.c_str(), p);
    FinishProfileSave();
    FinishProfileSave();
    Check(!ReadFile(path).empty() && ReadFile(path + ".new").empty(), "finished before the program ends");
    for (uint32_t round = 0u; round < 200u; ++round) // pairs close together: the second is the one that stays
    {
        p.totalFuel = 100u + round * 2u;
        SavePlayerProfileLater(path.c_str(), p);
        p.totalFuel += 1u;
        SavePlayerProfileLater(path.c_str(), p);
        if (round % 3u == 0u)
            SavePlayerProfileLater((dir + "/other.sav").c_str(), p);
        if (!LoadPlayerProfileFromFile(path.c_str(), &q) || q.totalFuel != p.totalFuel)
        {
            Check(false, "the newest of two close saves wins");
            break;
        }
    }
    HoldProfileSaves(true);
    Check(!SavePlayerProfileLater(path.c_str(), p) && ProfileSaveWaits(), "held like the others");
    HoldProfileSaves(false);
}
} // namespace

int main()
{
    const char* tmp = std::getenv("TMPDIR");
    const std::string templ = std::string(tmp ? tmp : "/tmp") + "/fuelgx_save_XXXXXX";
    std::vector<char> name(templ.begin(), templ.end());
    name.push_back('\0');
    const char* dir = mkdtemp(name.data());
    Check(dir != nullptr, "a folder for the saves");
    if (dir)
    {
        TestRoundTrip(dir);
        TestOlder(dir, kProfileSaveVersionV5);
        TestOlder(dir, kProfileSaveVersionV6);
        TestCutOff(dir);
        TestLater(dir);
    }
    std::printf("profile_save_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
