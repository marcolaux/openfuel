#include "fuelgx/race_display.h"
#include "fuelgx/ingame_hud_menu.h"

#ifdef __vita__
#include "fuelgx/vita_platform.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace fuelgx
{

RaceInfoPage RaceInfoPageFor(uint32_t raceScenario)
{
    switch (raceScenario)
    {
    case 1u:
    case 7u: return RaceInfoPage::AtoB;
    case 3u: return RaceInfoPage::KnockOut;
    case 4u: return RaceInfoPage::TimeTrial;
    case 5u: return RaceInfoPage::TimeTrialCheckpoint;
    case 6u:
    case 8u: return RaceInfoPage::Circuit;
    case 11u: return RaceInfoPage::Helico;
    case 13u: return RaceInfoPage::CatchIA;
    default: return RaceInfoPage::Checkpoint;
    }
}

const char* RaceInfoPageName(RaceInfoPage page)
{
    static const char* const names[] = {"MissionInfoAtoBRace",       "MissionInfoCheckpointRace",
                                        "MissionInfoCircuitRace",    "MissionInfoKnockOutRace",
                                        "MissionInfoTimeTrialRace",  "MissionInfoTimeTrialCheckpointRace",
                                        "MissionInfoCatchIARace",    "MissionInfoHelicoRace"};
    return names[static_cast<size_t>(page) % static_cast<size_t>(RaceInfoPage::Count)];
}

void SelectRaceRankingRows(uint32_t playerRank, const float* metres, uint32_t count, RaceRankingRow out[4])
{
    for (int i = 0; i < 4; ++i)
        out[i] = RaceRankingRow();
    if (playerRank < 1u || playerRank > count || !metres)
        return;
    const int32_t own = static_cast<int32_t>(metres[playerRank - 1u]);
    const auto row = [&](uint32_t slot, uint32_t rank) {
        out[slot].rank = rank;
        out[slot].player = rank == playerRank;
        out[slot].metres = out[slot].player ? own : std::abs(static_cast<int32_t>(metres[rank - 1u]) - own);
    };
    row(0u, 1u);
    if (playerRank > 2u)
    {
        row(1u, playerRank - 1u);
        row(2u, playerRank);
    }
    else if (playerRank == 2u)
        row(1u, 2u);
    if (playerRank < count)
        row(playerRank == 1u ? 1u : (playerRank == 2u ? 2u : 3u), playerRank + 1u);
}

void FormatRaceDistance(float metres, bool miles, char* out, size_t cap)
{
    metres = std::max(0.0f, std::isfinite(metres) ? metres : 0.0f);
    if (miles) // 0x004B4D80
    {
        const float v = metres * 0.000621371204f;
        const unsigned whole = static_cast<unsigned>(std::floor(v));
        std::snprintf(out, cap, "%u.%03u mi", whole, static_cast<unsigned>((v - static_cast<float>(whole)) * 1000.0f));
    }
    else // 0x004B4D00
    {
        const unsigned m = static_cast<unsigned>(metres);
        std::snprintf(out, cap, "%u.%03u km", m / 1000u, m % 1000u);
    }
}

void FormatRaceTime(float seconds, char* out, size_t cap)
{
    const unsigned cs = static_cast<unsigned>(std::max(0.0f, std::isfinite(seconds) ? seconds : 0.0f) * 100.0f);
    std::snprintf(out, cap, "%02u:%02u:%02u:%02u", cs / 360000u, cs / 6000u % 60u, cs / 100u % 60u, cs % 100u);
}

namespace
{

void Put(MenuPage* page, const char* item, const char* text)
{
    if (MenuItem* it = page->Find(item))
        if (!it->hasText || it->text != text)
            it->text = text, it->hasText = true;
}

} // namespace

void SetRaceDisplayPages(const RaceDisplayValues& v, MenuPage* info, MenuPage* ranking)
{
    char top[32] = {}, bottom[32] = {};
    const bool distance = v.page == RaceInfoPage::AtoB || v.page == RaceInfoPage::TimeTrial || v.page == RaceInfoPage::Helico;
    if (distance)
        FormatRaceDistance(v.metres, v.miles, top, sizeof(top));
    else
        std::snprintf(top, sizeof(top), "%02u/%02u", static_cast<unsigned>(v.top), static_cast<unsigned>(v.topTotal));
    if (v.page == RaceInfoPage::KnockOut)
        std::snprintf(bottom, sizeof(bottom), "%02u/%02u", static_cast<unsigned>(v.bottom), static_cast<unsigned>(v.bottomTotal));
    else
        FormatRaceTime(v.seconds, bottom, sizeof(bottom));
    if (info)
    {
        Put(info, "ITEM_ID_TOP_INFO", top);
        Put(info, "ITEM_ID_BOTTOM_INFO", bottom);
        if (MenuItem* it = info->Find("ITEM_ID_BOTTOM_INFO"))
            it->selectable = v.lowTime; // the second ink of the item is red
    }
    if (!ranking)
        return;
    for (int i = 0; i < 4; ++i)
    {
        const RaceRankingRow& row = v.rows[i];
        const bool shown = row.rank != 0u;
        static const char* const items[4] = {"ITEM_ID_CLASSEMENT_BARRE", "ITEM_ID_CLASSEMENT_NUMBER",
                                             "ITEM_ID_CLASSEMENT_NAME", "ITEM_ID_CLASSEMENT_DIST"};
        MenuItem* it[4];
        for (int k = 0; k < 4; ++k)
            if ((it[k] = ranking->Find(items[k], i + 1)) != nullptr)
                it[k]->visible = shown;
        if (!shown)
            continue;
        if (it[0])
            it[0]->selectable = row.player; // the second material is the player's orange one
        char text[24] = {};
        std::snprintf(text, sizeof(text), "%02u", static_cast<unsigned>(row.rank));
        if (it[1] && (!it[1]->hasText || it[1]->text != text))
            it[1]->text = text, it[1]->hasText = true;
        const char* name = v.names[i] ? v.names[i] : "";
        if (it[2] && (!it[2]->hasText || it[2]->text != name))
            it[2]->text = name, it[2]->hasText = true;
        if (row.player) // "%d m", "- %d m" in front, "+ %d m" behind
            std::snprintf(text, sizeof(text), "%d M", static_cast<int>(row.metres));
        else
        {
            const RaceRankingRow* own = nullptr;
            for (const RaceRankingRow& o : v.rows)
                own = o.player ? &o : own;
            std::snprintf(text, sizeof(text), "%c %d M", own && row.rank > own->rank ? '+' : '-', static_cast<int>(row.metres));
        }
        if (it[3] && (!it[3]->hasText || it[3]->text != text))
            it[3]->text = text, it[3]->hasText = true;
    }
}

#ifdef __vita__

bool RaceDisplay::Open(const char* name, Page* out)
{
    if (!script_->Load(name, &out->page))
        return false;
    out->items.assign(out->page.items.size(), Cache());
    for (const MenuItem& it : out->page.items)
        if (it.kind == MenuItemKind::Image)
            for (const uint32_t id : it.material)
                if (id != 0u && std::find(materials_.begin(), materials_.end(), id) == materials_.end())
                    materials_.push_back(id);
    return true;
}

bool RaceDisplay::Load(MenuScript* script, const char* (*text)(void*, int32_t), void* user, Renderer* r,
                       const SharedArchiveCatalog* catalog, const dpc::LoadedFont* small, const dpc::LoadedFont* big,
                       const EngineMaterial* solid)
{
    script_ = script;
    if (!script_ || !draw_.Init(r, catalog, small, big, solid, 0x3E000000u))
        return false;
    layout_.screenW = 960.0f;
    layout_.screenH = 544.0f;
    layout_.small = &draw_.smallFont();
    layout_.big = &draw_.bigFont();
    layout_.text = text;
    layout_.user = user;
    bool ok = Open("classement", &ranking_);
    for (size_t i = 0u; i < static_cast<size_t>(RaceInfoPage::Count); ++i)
        ok = Open(RaceInfoPageName(static_cast<RaceInfoPage>(i)), &info_[i]) && ok;
    // All of them stay loaded: a handful of small textures, and no archive read in the middle of a race.
    std::vector<MenuQuad> quads;
    for (Page& p : info_)
        BuildMenuPage(layout_, p.page, &quads);
    BuildMenuPage(layout_, ranking_.page, &quads);
    draw_.Sync(materials_, quads, false);
    ready_ = ok;
    return ok;
}

void RaceDisplay::Keep(const std::vector<MenuQuad>& quads, std::vector<Quad>* out) const
{
    out->clear();
    for (const MenuQuad& m : quads)
    {
        Quad q;
        if (!draw_.Finish(m, q.corner))
            continue;
        q.key = static_cast<uint32_t>(m.source) << 28 ^ m.id;
        q.source = m.source;
        q.id = m.id;
        q.translucent = m.color.a < 1.0f;
        out->push_back(q);
    }
}

uint32_t RaceDisplay::BuildPage(Page* p, uint32_t budget)
{
    for (size_t i = 0u; i < p->page.items.size() && budget > 0u; ++i)
    {
        const MenuItem& it = p->page.items[i];
        Cache& c = p->items[i];
        const uint32_t state = (it.visible ? 1u : 0u) | (it.selectable ? 2u : 0u);
        if (state == c.state && c.text == it.text)
            continue;
        c.state = state;
        c.text = it.text;
        std::vector<MenuQuad>& built = it.clip ? c.base : scratch_;
        built.clear();
        BuildMenuItem(layout_, p->page, it, &built);
        if (!it.clip)
            Keep(built, &c.quads);
        ++cost_.rebuilt;
        --budget;
    }
    return budget;
}

void RaceDisplay::UpdatePage(Page* p, float dt)
{
    StepMenuPage(layout_, &p->page, dt); // long and short names alike run through their box, as on the PC
    BuildPage(p, UINT32_MAX);
    for (size_t i = 0u; i < p->page.items.size(); ++i)
    {
        const MenuItem& it = p->page.items[i];
        if (!it.clip)
            continue;
        scratch_.clear();
        ScrollMenuQuads(layout_, p->page, it, p->items[i].base, &scratch_);
        Keep(scratch_, &p->items[i].quads);
    }
}

void RaceDisplay::Prepare(const RaceDisplayValues& v)
{
    cost_ = Cost();
    if (!ready_)
        return;
    const uint64_t start = platform::GetProcessTimeMicros();
    layout_.scrollBase = true;
    Page& info = info_[static_cast<size_t>(v.page) % static_cast<size_t>(RaceInfoPage::Count)];
    SetRaceDisplayPages(v, v.info ? &info.page : nullptr, v.ranking ? &ranking_.page : nullptr);
    shown_ = -1;
    uint32_t budget = 2u;
    if (v.info)
        budget = BuildPage(&info, budget);
    if (v.ranking)
        BuildPage(&ranking_, budget);
    cost_.micros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
}

void RaceDisplay::Submit(const Page* const* pages, size_t count)
{
    // Boxes and symbols first, then the letters: no box of these pages lies on a text.
    for (int layer = 0; layer < 2; ++layer)
    {
        if (HudPartsLeftOut() & (layer == 0 ? kHudPartRaceBoxes : kHudPartTexts))
            continue;
        uint32_t done[16] = {};
        size_t keys = 0u;
        for (;;)
        {
            const Quad* first = nullptr;
            bool translucent = false;
            corners_.clear();
            for (size_t p = 0u; p < count; ++p)
                for (const Cache& c : pages[p]->items)
                    for (const Quad& q : c.quads)
                    {
                        const bool letter = q.source == MenuQuadSource::SmallFont || q.source == MenuQuadSource::BigFont;
                        if (letter != (layer == 1))
                            continue;
                        if (!first && std::find(done, done + keys, q.key) == done + keys)
                            first = &q;
                        if (first && q.key == first->key)
                        {
                            corners_.insert(corners_.end(), q.corner, q.corner + 4);
                            translucent = translucent || q.translucent;
                        }
                    }
            if (!first || keys >= 16u)
                break;
            done[keys++] = first->key;
            const uint32_t quads = static_cast<uint32_t>(corners_.size() / 4u);
            draw_.DrawRun(first->source, first->id, corners_.data(), quads, translucent);
            cost_.quads += quads;
            ++cost_.draws;
        }
    }
}

void RaceDisplay::Draw(const RaceDisplayValues& v, float dt)
{
    cost_ = Cost();
    if (!ready_)
        return;
    const uint64_t start = platform::GetProcessTimeMicros();
    layout_.scrollBase = true;
    Page& info = info_[static_cast<size_t>(v.page) % static_cast<size_t>(RaceInfoPage::Count)];
    const int32_t shown = static_cast<int32_t>(v.page) * 4 + (v.info ? 1 : 0) + (v.ranking ? 2 : 0);
    // The running time is the only text that changes all the time: every second picture is enough.
    if ((frame_++ & 1u) == 0u || shown != shown_)
        SetRaceDisplayPages(v, v.info ? &info.page : nullptr, v.ranking ? &ranking_.page : nullptr);
    shown_ = shown;
    const Page* pages[2] = {};
    size_t count = 0u;
    if (v.info)
    {
        UpdatePage(&info, dt);
        pages[count++] = &info;
    }
    if (v.ranking)
    {
        UpdatePage(&ranking_, dt);
        pages[count++] = &ranking_;
    }
    Submit(pages, count);
    cost_.micros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
}

#endif // __vita__

} // namespace fuelgx
