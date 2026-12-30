#include "fuelgx/find_notices.h"

#ifdef __vita__
#include "fuelgx/vita_platform.h"
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace fuelgx
{

namespace
{

void Copy(char (&out)[64], const char* text)
{
    std::snprintf(out, sizeof(out), "%s", text ? text : "");
    // Cut inside a letter of several bytes: drop what is left of it.
    size_t n = std::strlen(out);
    if (n + 1u == sizeof(out))
    {
        while (n > 0u && (static_cast<uint8_t>(out[n - 1u]) & 0xC0u) == 0x80u)
            --n;
        if (n > 0u && static_cast<uint8_t>(out[n - 1u]) >= 0xC0u)
            --n;
        out[n] = '\0';
    }
}

void Put(MenuPage* page, const char* item, const char* text)
{
    if (MenuItem* it = page->Find(item))
        it->text = text, it->hasText = true;
}

// Text `id` with `name` in the place of its "%s".
void PutName(MenuPage* page, const char* pattern, const char* name)
{
    MenuItem* it = page->Find("ITEM_ID_POI_TT");
    if (!it || !pattern)
        return;
    it->text = pattern;
    it->hasText = true;
    if (const size_t at = it->text.find("%s"); at != std::string::npos)
        it->text.replace(at, 2u, name);
}

} // namespace

FindNoticeEntry MakeFindNotice(FindNotice kind, const char* text, const char* second)
{
    FindNoticeEntry n;
    n.kind = kind;
    Copy(n.text, text);
    Copy(n.second, second);
    return n;
}

FindNoticeEntry MakeFuelNotice(uint32_t won, uint32_t total)
{
    FindNoticeEntry n;
    n.kind = FindNotice::Fuel;
    n.won = won;
    n.total = total;
    return n;
}

FindNoticeEntry MakeCaughtNotice(HubSpecialVehicleKind kind, const char* vehicleName)
{
    switch (kind)
    {
    case HubSpecialVehicleKind::DopplerVista: return MakeFindNotice(FindNotice::VistaTruck);
    case HubSpecialVehicleKind::DopplerLivery: return MakeFindNotice(FindNotice::LiveryTruck);
    case HubSpecialVehicleKind::DopplerChallenge: return MakeFindNotice(FindNotice::ChallengeTruck);
    default: return MakeFindNotice(FindNotice::MaverickCaught, vehicleName);
    }
}

void FindNotices::Queue(const FindNoticeEntry& notice)
{
    if (count_ > kWaiting)
        return;
    entries_[count_] = notice;
    if (count_++ == 0u)
    {
        left_ = kSeconds;
        ++serial_;
    }
}

void FindNotices::ShowNow(const FindNoticeEntry& notice)
{
    count_ = std::max(count_, 1u);
    entries_[0] = notice;
    left_ = kSeconds;
    ++serial_;
}

void FindNotices::Step(float dt)
{
    if (count_ == 0u || (left_ -= dt) > 0.0f)
        return;
    for (uint32_t i = 1u; i < count_; ++i)
        entries_[i - 1u] = entries_[i];
    if (--count_ == 0u)
        return;
    left_ = kSeconds;
    ++serial_;
}

float FindNotices::alpha() const
{
    if (count_ == 0u)
        return 0.0f;
    const float f = left_ / kSeconds;
    return std::max(0.0f, f > 0.9f ? (1.0f - f) * 10.0f : f < 0.1f ? f * 10.0f : 1.0f);
}

const char* FindNoticePage(FindNotice kind)
{
    switch (kind)
    {
    case FindNotice::ChallengeSpotted: return "NewChallengeDetected";
    case FindNotice::LiverySpotted: return "NewLiveryDetected";
    case FindNotice::VistaSpotted: return "NewVistaPointDetected";
    case FindNotice::LiveryFound: return "NewLiveryDiscovered";
    case FindNotice::VistaFound: return "NewVistaPointDiscovered";
    case FindNotice::MaverickCaught: return "BANDEAU_DOPPLER_BONUS_CAR";
    case FindNotice::LiveryTruck: return "BANDEAU_DOPPLER_LIVERY";
    case FindNotice::VistaTruck: return "BANDEAU_DOPPLER_VISTAPT";
    case FindNotice::ChallengeTruck: return "BANDEAU_DOPPLER_CHALLENGE";
    default: return "infofuel";
    }
}

void PrepareFindNoticePage(FindNotice kind, MenuPage* page)
{
    std::vector<MenuItem>& items = page->items;
    items.erase(std::remove_if(items.begin(), items.end(), [](const MenuItem& it) { return !it.visible; }), items.end());
    if (kind == FindNotice::Trophy)
    {
        for (MenuItem& it : items)
            for (uint32_t& m : it.material)
                if (m == MenuNameId("MAP_FUEL_ICON"))
                    m = MenuNameId("MAP_CAREER_GOLD_ICON");
        // The two numbers become two lines of words, from where the labels FUEL and TOTAL began.
        const uint32_t lines[2] = {MenuNameId("ITEM_ID_FUEL_WON"), MenuNameId("ITEM_ID_FUEL_TOTAL")};
        items.erase(std::remove_if(items.begin(), items.end(), [&lines](const MenuItem& it) {
            return it.kind == MenuItemKind::Label && it.nameId != lines[0] && it.nameId != lines[1];
        }), items.end());
        for (MenuItem& it : items)
            if (it.kind == MenuItemKind::Label)
                it.x = 179.0f, it.w = 320.0f, it.alignH = 0.0f;
    }
}

void SetFindNoticePage(const FindNoticeEntry& n, const char* (*text)(void*, int32_t), void* user, MenuPage* page)
{
    char number[16];
    switch (n.kind)
    {
    case FindNotice::LiveryFound: PutName(page, text(user, 5924), n.text); break;
    case FindNotice::MaverickCaught: PutName(page, text(user, 5953), n.text); break;
    case FindNotice::Fuel:
        std::snprintf(number, sizeof(number), "+%u", static_cast<unsigned>(n.won));
        Put(page, "ITEM_ID_FUEL_WON", number);
        std::snprintf(number, sizeof(number), "%u", static_cast<unsigned>(n.total));
        Put(page, "ITEM_ID_FUEL_TOTAL", number);
        break;
    case FindNotice::Trophy:
        Put(page, "ITEM_ID_FUEL_WON", n.text);
        Put(page, "ITEM_ID_FUEL_TOTAL", n.second);
        break;
    default: break; // the words are in the page
    }
}

#ifdef __vita__

bool FindNoticePanel::Load(MenuScript* script, const char* (*text)(void*, int32_t), void* user, Renderer* r,
                           const SharedArchiveCatalog* catalog, const dpc::LoadedFont* small, const dpc::LoadedFont* big,
                           const EngineMaterial* solid)
{
    if (!script || !draw_.Init(r, catalog, small, big, solid, 0x3E800000u))
        return false;
    layout_.screenW = 960.0f;
    layout_.screenH = 544.0f;
    layout_.small = &draw_.smallFont();
    layout_.big = &draw_.bigFont();
    layout_.text = text;
    layout_.user = user;
    ready_ = true;
    built_.clear();
    std::vector<uint32_t> materials;
    for (size_t i = 0u; i < static_cast<size_t>(FindNotice::Count); ++i)
    {
        const FindNotice kind = static_cast<FindNotice>(i);
        ready_ = script->Load(FindNoticePage(kind), &pages_[i]) && ready_;
        PrepareFindNoticePage(kind, &pages_[i]);
        for (MenuItem& it : pages_[i].items)
        {
            it.text.reserve(192u);
            if (it.kind == MenuItemKind::Image)
                for (const uint32_t id : it.material)
                    if (id != 0u && std::find(materials.begin(), materials.end(), id) == materials.end())
                        materials.push_back(id);
        }
        BuildMenuPage(layout_, pages_[i], &built_);
    }
    draw_.Sync(materials, built_, false);
    draw_.Upload();
    built_.reserve(256u);
    quads_.reserve(256u);
    run_.reserve(1024u);
    return ready_;
}

void FindNoticePanel::Draw(const FindNotices& notices)
{
    const FindNoticeEntry* n = notices.current();
    const float alpha = notices.alpha();
    if (!ready_ || !n || n->kind >= FindNotice::Count || alpha <= 0.004f)
        return;
    const uint64_t start = platform::GetProcessTimeMicros();
    if (shown_ != notices.serial())
    {
        shown_ = notices.serial();
        MenuPage& page = pages_[static_cast<size_t>(n->kind)];
        SetFindNoticePage(*n, layout_.text, layout_.user, &page);
        built_.clear();
        BuildMenuPage(layout_, page, &built_);
        quads_.clear();
        for (const MenuQuad& m : built_)
        {
            Quad q;
            q.source = m.source;
            q.id = m.id;
            if (draw_.Finish(m, q.corner))
                quads_.push_back(q);
        }
    }
    const uint32_t fade = static_cast<uint32_t>(alpha * 256.0f);
    for (size_t i = 0u; i < quads_.size();)
    {
        const Quad& first = quads_[i];
        run_.clear();
        for (; i < quads_.size() && quads_[i].source == first.source && quads_[i].id == first.id; ++i)
            for (QuadCorner c : quads_[i].corner)
            {
                c.color = (c.color & 0xFFFFFFu) | (std::min((c.color >> 24) * fade >> 8, 255u) << 24);
                run_.push_back(c);
            }
        draw_.DrawRun(first.source, first.id, run_.data(), static_cast<uint32_t>(run_.size() / 4u), true);
    }
    micros_ = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
    peakMicros_ = std::max(peakMicros_, micros_);
}

#endif // __vita__

} // namespace fuelgx
