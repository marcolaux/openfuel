#pragma once
// The pages after a race: won or lost, ranking, reward, what next. Portable, no drawing API: the pages of the original are
// filled and built into quads. Which page follows which and what it shows: docs/MENUS.md "Result pages".

#include "fuelgx/menu_script.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fuelgx
{

enum class RaceResultKind : uint8_t
{
    Career,
    Challenge,
    Custom, // edited race: no ranking, no reward
};

enum class RaceRewardState : uint8_t
{
    NotWon,
    Earlier, // won before: the grey medal only
    New,     // won by this race: lit row, fuel and a star
};

struct RaceResultRow
{
    std::string name;
    float timeSec = 0.0f; // 0: not at the finish
    bool player = false;
    uint32_t picture = 0; // material of the vehicle, 0: none
};

// What a win opens, one page each, in the order of the original (0x004BA590, phases 0x1B and 0x13..0x19).
enum class RaceUnlockKind : uint8_t
{
    Vehicles, // the new stars put more vehicles on sale
    Camps,
    Gear,         // a piece of driver gear
    LiveryTruck,  // the race's Doppler truck shows up on the map: liveries, vista points, challenges
    VistaTruck,
    ChallengeTruck,
    Maverick,
    BonusVehicle, // given for winning this race
};

struct RaceUnlock
{
    RaceUnlockKind kind = RaceUnlockKind::Vehicles;
    std::string name; // Gear, BonusVehicle
};

struct RaceResultData
{
    RaceResultKind kind = RaceResultKind::Career;
    bool won = false;
    float timeSec = 0.0f;
    // Career: legend, expert, rookie. Challenge: the first one only.
    RaceRewardState reward[3] = {RaceRewardState::NotWon, RaceRewardState::NotWon, RaceRewardState::NotWon};
    int32_t fuel[3] = {0, 0, 0};
    int32_t fuelTotal = 0; // of the player after the race
    std::vector<RaceResultRow> ranking;
    // The panel on the left.
    std::string raceName, location;
    int32_t typeTt = -1, vehicleTt = -1;
    int32_t entrants = 1;
    bool gps = true;
    std::string campName; // where "back to camp" leads
    std::vector<RaceUnlock> unlocks;
    std::vector<std::string> newCamps; // Camps
    int32_t campLevel = 0;             // 1..9: the map of the Camps page, before ("<n>A") and after ("<n>B")

    int32_t FuelWon() const;
    int32_t StarsWon() const; // career only
};

enum class RaceResultPhase : uint8_t
{
    Closed,
    Summary, // "you won the race" / "try harder"
    Ranking,
    Reward,
    Unlock, // one page for each of `unlocks`
    WhatNext,
};

enum class RaceResultAction : uint8_t
{
    None,
    FreeRide, // accept
    Camp,     // Square, as the text of the page names it; Circle too
    Retry,    // Triangle
};

class RaceResults
{
public:
    static constexpr int32_t kRankingRows = 5;
    using TextSource = const char* (*)(void* user, int32_t ttId);
    RaceResults(MenuScript* script, TextSource text, void* user) : script_(script), text_(text), textUser_(user) {}

    void Open(RaceResultData&& data);
    void Close();
    bool isOpen() const { return phase_ != RaceResultPhase::Closed; }
    RaceResultPhase phase() const { return phase_; }
    // `keys`: MenuKey bits that went down. Returns what the player chose on the last page, which also closes.
    // `filmRuns`: the film of a wreck plays over the page, and accept waits for its end (0x004BB710).
    RaceResultAction Step(uint32_t keys, bool filmRuns = false);
    void Animate(float dt); // the newly opened part of the map pulses
    void Build(const MenuLayout& layout, std::vector<MenuQuad>* out) const;
    void CollectMaterials(std::vector<uint32_t>* out) const;
    uint32_t materialRevision() const { return revision_; }
    const RaceResultData& data() const { return data_; }
    MenuPage* Page(const char* name); // loaded on first use
    // Goes through every page of these results as the player would: reads their scripts, which are kept until Forget, and
    // lists the materials with the quads that show them (their size on the screen). Closed afterwards.
    void Prepare(const std::vector<RaceResultData>& results, const MenuLayout& layout, std::vector<uint32_t>* materials,
                 std::vector<MenuQuad>* quads);
    void Forget() { std::vector<MenuPage>().swap(kept_); }

private:
    void Enter(RaceResultPhase phase);
    void Use(const char* name);
    void FillPanel();
    void FillSummary();
    void FillRanking();
    void FillReward();
    void FillUnlock();
    void FillWhatNext();
    void NextUnlock(size_t at);
    const char* Tt(int32_t tt, const char* fallback = "") const;

    MenuScript* script_ = nullptr;
    TextSource text_ = nullptr;
    void* textUser_ = nullptr;
    RaceResultData data_;
    std::vector<MenuPage> pages_;
    std::vector<MenuPage> kept_; // as the script has them, from Prepare
    bool keep_ = false;
    std::vector<uint8_t> order_;
    RaceResultPhase phase_ = RaceResultPhase::Closed;
    int32_t first_ = 0; // first row of the ranking
    size_t unlock_ = 0u;
    float seconds_ = 0.0f;
    uint32_t revision_ = 0;
};

} // namespace fuelgx
