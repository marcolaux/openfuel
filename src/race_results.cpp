#include "fuelgx/race_results.h"

#include "fuelgx/menu_screens.h"
#include "fuelgx/race_display.h" // FormatRaceTime

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fuelgx
{

namespace
{

void SetText(MenuItem* it, const char* text, bool upper = false)
{
    if (!it)
        return;
    it->text = text ? text : "";
    it->hasText = true;
    if (upper)
        for (char& c : it->text)
            if (c >= 'a' && c <= 'z')
                c = static_cast<char>(c - 0x20);
}

void SetNumber(MenuItem* it, const char* format, int32_t value)
{
    char buf[48];
    std::snprintf(buf, sizeof(buf), format, static_cast<int>(value));
    SetText(it, buf);
}

void SetMaterial(MenuItem* it, uint32_t id)
{
    if (it)
        it->material[0] = it->material[1] = it->material[2] = id;
}

// The one `%s` or `%d` of a text of the game. The text itself is never used as a format.
std::string Fill(const char* text, const char* value)
{
    std::string out = text ? text : "";
    size_t at = out.find("%s");
    if (at == std::string::npos)
        at = out.find("%d");
    if (at != std::string::npos)
        out.replace(at, 2u, value);
    return out;
}

} // namespace

int32_t RaceResultData::FuelWon() const
{
    int32_t sum = 0;
    for (int i = 0; i < 3; ++i)
        sum += reward[i] == RaceRewardState::New ? fuel[i] : 0;
    return sum;
}

int32_t RaceResultData::StarsWon() const
{
    if (kind != RaceResultKind::Career)
        return 0;
    int32_t n = 0;
    for (RaceRewardState s : reward)
        n += s == RaceRewardState::New ? 1 : 0;
    return n;
}

const char* RaceResults::Tt(int32_t tt, const char* fallback) const
{
    const char* t = (tt >= 0 && text_) ? text_(textUser_, tt) : nullptr;
    return t ? t : fallback;
}

MenuPage* RaceResults::Page(const char* name)
{
    const uint32_t id = MenuNameId(name);
    for (MenuPage& p : pages_)
        if (p.nameId == id)
            return &p;
    MenuPage p;
    const auto kept = std::find_if(kept_.begin(), kept_.end(), [id](const MenuPage& k) { return k.nameId == id; });
    if (kept != kept_.end())
        p = *kept;
    else
    {
        if (!script_ || !script_->Load(name, &p))
        {
            p.name = name;
            p.nameId = id;
        }
        if (keep_)
            kept_.push_back(p);
    }
    pages_.push_back(std::move(p));
    return &pages_.back();
}

void RaceResults::Use(const char* name)
{
    const MenuPage* p = Page(name);
    order_.push_back(static_cast<uint8_t>(p - pages_.data()));
}

void RaceResults::Open(RaceResultData&& data)
{
    data_ = std::move(data);
    pages_.clear();
    pages_.reserve(16); // more than are used, pointers into it stay valid
    first_ = 0;
    for (size_t i = 0; i < data_.ranking.size(); ++i)
        if (data_.ranking[i].player)
            first_ = std::max(0, static_cast<int32_t>(i) - kRankingRows + 1);
    Enter(RaceResultPhase::Summary);
}

void RaceResults::Close()
{
    phase_ = RaceResultPhase::Closed;
    order_.clear();
    pages_.clear();
    data_ = RaceResultData();
}

void RaceResults::Prepare(const std::vector<RaceResultData>& results, const MenuLayout& layout, std::vector<uint32_t>* materials,
                          std::vector<MenuQuad>* quads)
{
    Forget();
    materials->clear();
    quads->clear();
    keep_ = true;
    std::vector<uint32_t> ids;
    std::vector<MenuQuad> built;
    const auto note = [&] {
        CollectMaterials(&ids);
        for (uint32_t id : ids)
            if (std::find(materials->begin(), materials->end(), id) == materials->end())
                materials->push_back(id);
        Build(layout, &built);
        for (const MenuQuad& q : built)
            if (q.source == MenuQuadSource::Material)
                quads->push_back(q);
    };
    for (const RaceResultData& r : results)
    {
        Open(RaceResultData(r));
        note();
        while (phase_ != RaceResultPhase::WhatNext)
        {
            // It opens at the player's row, who is last at the start of a race: up to the first row, then down to the last one.
            for (const uint32_t key : {static_cast<uint32_t>(kMenuUp), static_cast<uint32_t>(kMenuDown)})
                for (int32_t last = -1; phase_ == RaceResultPhase::Ranking && first_ != last;)
                {
                    last = first_;
                    Step(key);
                    note();
                }
            Step(kMenuAccept);
            note();
        }
    }
    Close();
    keep_ = false;
}

RaceResultAction RaceResults::Step(uint32_t keys, bool filmRuns)
{
    if (filmRuns)
        keys &= ~static_cast<uint32_t>(kMenuAccept);
    switch (phase_)
    {
    case RaceResultPhase::Closed:
        break;
    case RaceResultPhase::Summary:
        if (keys & kMenuAccept)
        {
            // 0x004BA590. Career race, won or lost: 6 or 7 -> 0x11 or 0x12. Challenge: 8 -> 0x1A when it pays now, else 0x1C,
            // and 9 -> 0x1C. Edited race: 0x1C.
            if (data_.kind == RaceResultKind::Career)
                Enter(RaceResultPhase::Ranking);
            else if (data_.kind == RaceResultKind::Challenge && data_.won && data_.reward[0] == RaceRewardState::New)
                Enter(RaceResultPhase::Reward);
            else
                Enter(RaceResultPhase::WhatNext);
        }
        break;
    case RaceResultPhase::Ranking:
    {
        const int32_t last = std::max(0, static_cast<int32_t>(data_.ranking.size()) - kRankingRows);
        const int32_t before = first_;
        if (keys & kMenuUp)
            first_ = std::max(0, first_ - 1);
        if (keys & kMenuDown)
            first_ = std::min(last, first_ + 1);
        if (keys & kMenuAccept)
            Enter(RaceResultPhase::Reward);
        else if (first_ != before)
            Enter(RaceResultPhase::Ranking);
        break;
    }
    case RaceResultPhase::Reward:
        if (keys & kMenuAccept)
        {
            if (data_.kind == RaceResultKind::Challenge)
                Enter(RaceResultPhase::WhatNext); // 0x1A -> 0x1C
            else
                NextUnlock(0u);
        }
        break;
    case RaceResultPhase::Unlock:
        if (keys & kMenuAccept)
            NextUnlock(unlock_ + 1u);
        break;
    case RaceResultPhase::WhatNext:
    {
        const RaceResultAction action = (keys & kMenuAccept) ? RaceResultAction::FreeRide
                                        : (keys & (kMenuAlt | kMenuBack)) ? RaceResultAction::Camp
                                        : (keys & kMenuErase) ? RaceResultAction::Retry
                                                              : RaceResultAction::None;
        if (action != RaceResultAction::None)
            Close();
        return action;
    }
    }
    return RaceResultAction::None;
}

void RaceResults::NextUnlock(size_t at)
{
    unlock_ = at;
    Enter(at < data_.unlocks.size() ? RaceResultPhase::Unlock : RaceResultPhase::WhatNext);
}

void RaceResults::Animate(float dt)
{
    if (phase_ != RaceResultPhase::Unlock || data_.unlocks[unlock_].kind != RaceUnlockKind::Camps)
        return;
    seconds_ += dt;
    if (MenuItem* map = Page("EndRace_Event_Unlocked2")->Find("ITEM_ID_MAP_2"))
        map->alpha = (std::cos(8.0f * seconds_) + 1.0f) * 0.5f; // 0x004B64E0
}

void RaceResults::Enter(RaceResultPhase phase)
{
    phase_ = phase;
    order_.clear();
    Use("endrace_tache_tribal");
    // Ranking and reward of a career race have the panel (0x004B7A70), the fuel of a challenge has not (0x004B68B0).
    if (data_.kind != RaceResultKind::Challenge && (phase == RaceResultPhase::Ranking || phase == RaceResultPhase::Reward))
        FillPanel();
    switch (phase)
    {
    case RaceResultPhase::Summary: FillSummary(); break;
    case RaceResultPhase::Ranking: FillRanking(); break;
    case RaceResultPhase::Reward: FillReward(); break;
    case RaceResultPhase::Unlock: FillUnlock(); break;
    case RaceResultPhase::WhatNext: FillWhatNext(); break;
    case RaceResultPhase::Closed: break;
    }
    if (phase != RaceResultPhase::WhatNext) // that page has its own bar
    {
        MenuPage* bar = Page("BandeauHelp");
        bar->SelectText("ITEM_ID_BUTTONS", "TT_OK");
        bar->Show("ITEM_ID_SCROLLING_HELPS", false);
        bar->Show("ITEM_ID_SCROLLING_HELPS_DYN", false);
        Use("BandeauHelp");
    }
    ++revision_;
}

void RaceResults::FillPanel()
{
    MenuPage* p = Page("end_race_infos");
    SetText(p->Find("ITEM_ID_RACE_NAME"), data_.raceName.c_str(), true);
    p->Show("ITEM_ID_RACE_TYPE_INFO", false);
    SetText(p->Find("ITEM_ID_RACE_TYPE_DYN"), Tt(data_.typeTt));
    SetNumber(p->Find("ITEM_ID_ENTRANTS_INFO"), "%d", data_.entrants);
    SetText(p->Find("ITEM_ID_VEHICLE_INFO"), Tt(data_.vehicleTt));
    p->SelectText("ITEM_ID_GPS_INFO", data_.gps ? "TT_YES" : "TT_NO");
    SetText(p->Find("ITEM_ID_LOCATION_INFO"), data_.location.c_str());
    Use("end_race_infos");
}

void RaceResults::FillSummary()
{
    static const char* const kPages[3][2] = {{"CareerRaceYouLose2", "CareerRaceYouWin2"},
                                             {"ChallengeYouLose2", "ChallengeYouWin2"},
                                             {"CareerRaceYouLose2", "EditedRaceYouWin"}};
    const char* name = kPages[static_cast<size_t>(data_.kind)][data_.won ? 1 : 0];
    MenuPage* p = Page(name);
    if (data_.won)
    {
        char time[24];
        FormatRaceTime(data_.timeSec, time, sizeof(time));
        SetText(p->Find("ITEM_ID_ADD_INFOS_SENTENCE"), (std::string(Tt(5905)) + " " + time).c_str());
    }
    else
        p->Show("ITEM_ID_ADD_INFOS_SENTENCE", false);
    Use(name);
}

void RaceResults::FillRanking()
{
    MenuPage* p = Page("race_ranking_win");
    const int32_t count = static_cast<int32_t>(data_.ranking.size());
    for (int32_t i = 1; i <= kRankingRows; ++i)
    {
        const int32_t n = first_ + i - 1;
        const bool used = n < count;
        char group[24];
        std::snprintf(group, sizeof(group), "GROUP_PLAYER%d", static_cast<int>(i));
        p->ShowGroup(group, used);
        const RaceResultRow* row = used ? &data_.ranking[static_cast<size_t>(n)] : nullptr;
        if (MenuItem* halo = p->Find("ITEM_ID_HALO", i))
            halo->visible = row && row->player;
        if (MenuItem* picture = p->Find("ITEM_ID_PLAYER_VEHICLE", i))
        {
            // A plain rectangle in the script: the game puts the picture of the vehicle there.
            picture->visible = row && row->picture != 0u;
            picture->kind = MenuItemKind::Image;
            SetMaterial(picture, row ? row->picture : 0u);
            for (MenuColor& c : picture->fill)
                c = {1.0f, 1.0f, 1.0f, 1.0f};
        }
        if (!row)
            continue;
        char time[24] = "--:--:--:--";
        if (row->timeSec > 0.0f)
            FormatRaceTime(row->timeSec, time, sizeof(time));
        for (const char* name : {"ITEM_ID_PLAYER_NAME", "ITEM_ID_PLAYER_TIME", "ITEM_ID_PLAYER_POS"})
            if (MenuItem* it = p->Find(name, i))
                it->focused = row->player;
        SetText(p->Find("ITEM_ID_PLAYER_NAME", i), row->name.c_str());
        SetText(p->Find("ITEM_ID_PLAYER_TIME", i), time);
        SetNumber(p->Find("ITEM_ID_PLAYER_POS", i), "%02d", n + 1);
    }
    p->Show("ITEM_ID_FLECHE_UP", first_ > 0);
    p->Show("ITEM_ID_FLECHE_DOWN", first_ + kRankingRows < count);
    Use("race_ranking_win");
}

void RaceResults::FillReward()
{
    if (data_.kind == RaceResultKind::Challenge)
    {
        MenuPage* p = Page("EndRaceFuelChallengeReward");
        char number[16];
        std::snprintf(number, sizeof(number), "+%d", static_cast<int>(data_.FuelWon())); // 0x004B7630
        SetText(p->Find("ITEM_ID_FUEL_WON"), number);
        std::snprintf(number, sizeof(number), "%d", static_cast<int>(data_.fuelTotal));
        SetText(p->Find("ITEM_ID_FUEL_TOTAL"), Fill(Tt(994), number).c_str());
        Use("EndRaceFuelChallengeReward");
        return;
    }
    MenuPage* p = Page("race_reward");
    static const char* const kNew[3] = {"MAP_CAREER_GOLD_ICON", "MAP_CAREER_SILVER_ICON", "MAP_CAREER_BRONZE_ICON"};
    static const char* const kEarlier[3] = {"MEDAL_GOLD_GRISE", "MEDAL_SILVER_GRISE", "MEDAL_BRONZE_GRISE"};
    for (int32_t i = 0; i < 3; ++i)
    {
        const bool fresh = data_.reward[i] == RaceRewardState::New;
        char group[24];
        std::snprintf(group, sizeof(group), "GROUP_BARRE%d", static_cast<int>(i + 1));
        p->ShowGroup(group, fresh); // 0x004B4220: the whole lit row only for what is won now
        SetNumber(p->Find("ITEM_ID_FUEL_REWARD", i + 1), "%d", data_.fuel[i]);
        if (MenuItem* medal = p->Find("ITEM_ID_MEDAL_SLOT", i + 1))
        {
            medal->visible = data_.reward[i] != RaceRewardState::NotWon;
            SetMaterial(medal, MenuNameId(fresh ? kNew[i] : kEarlier[i]));
        }
    }
    const int32_t stars = data_.StarsWon();
    p->ShowGroup("GROUP_BARRE4", stars > 0);
    SetNumber(p->Find("ITEM_ID_NBSTARS"), "x %d", stars);
    SetNumber(p->Find("ITEM_ID_FUEL_REWARD4"), "%d", data_.FuelWon());
    Use("race_reward");
}

void RaceResults::FillUnlock()
{
    static const char* const kPages[] = {"EndRaceNewVehiclesUnlocked",       "EndRace_Event_Unlocked2",
                                         "EndRace_PilotLivery_Unlocked2",    "EndRace_LiveryDoppler_Unlocked2",
                                         "EndRace_VistaDoppler_Unlocked2",   "EndRace_ChallengeDoppler_Unlocked2",
                                         "EndRace_Maverick_Unlocked2",       "EndRace_BonusCar_Unlocked2"};
    const RaceUnlock& unlock = data_.unlocks[unlock_];
    const char* name = kPages[static_cast<size_t>(unlock.kind)];
    MenuPage* p = Page(name);
    if (unlock.kind == RaceUnlockKind::Gear)
        SetText(p->Find("ITEM_ID_LIVERY_NAME"), unlock.name.c_str());
    else if (unlock.kind == RaceUnlockKind::BonusVehicle)
        SetText(p->Find("ITEM_ID_CAR_NAME"), unlock.name.c_str());
    else if (unlock.kind == RaceUnlockKind::Camps)
    {
        const size_t count = data_.newCamps.size();
        static const char* const kNames[4] = {"ITEM_ID_HUB_NAME1", "ITEM_ID_HUB_NAME2", "ITEM_ID_HUB_NAME3", "ITEM_ID_HUB_NAME4"};
        for (size_t i = 0u; i < 4u; ++i)
        {
            p->Show(kNames[i], i < count);
            if (i < count)
                SetText(p->Find(kNames[i]), data_.newCamps[i].c_str());
        }
        p->SelectText("ITEM_ID_SELECT_EVENT_CHOICE", count > 1u ? "TT_MULTI_EVENTS" : "TT_ONE_EVENT");
        char map[8];
        std::snprintf(map, sizeof(map), "%dA", static_cast<int>(data_.campLevel));
        SetMaterial(p->Find("ITEM_ID_MAP"), MenuNameId(map));
        std::snprintf(map, sizeof(map), "%dB", static_cast<int>(data_.campLevel));
        SetMaterial(p->Find("ITEM_ID_MAP_2"), MenuNameId(map));
        seconds_ = 0.0f;
    }
    Use(name);
}

void RaceResults::FillWhatNext()
{
    MenuPage* p = Page("EndRace_WhatNext2");
    SetText(p->Find("ITEM_ID_BACK_TO_HUB"), Fill(Tt(898), data_.campName.c_str()).c_str());
    Use("EndRace_WhatNext2");
}

void RaceResults::Build(const MenuLayout& layout, std::vector<MenuQuad>* out) const
{
    out->clear();
    for (uint8_t o : order_)
        BuildMenuPage(layout, pages_[o], out);
}

void RaceResults::CollectMaterials(std::vector<uint32_t>* out) const
{
    out->clear();
    for (uint8_t o : order_)
        for (const MenuItem& it : pages_[o].items)
            if (it.kind == MenuItemKind::Image && it.visible)
            {
                const uint32_t id = it.material[it.focused ? 2 : (it.selectable ? 1 : 0)];
                if (id && std::find(out->begin(), out->end(), id) == out->end())
                    out->push_back(id);
            }
}

} // namespace fuelgx
