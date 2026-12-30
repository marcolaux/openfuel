#include "fuelgx/game_menu.h"

#ifdef __vita__

#include <string>

namespace fuelgx
{

namespace
{

// Repetition of a held direction. The original's times were not found: own choice.
constexpr float kRepeatDelay = 0.4f, kRepeatEvery = 0.12f;

constexpr uint32_t kResultsHandleBase = 0x3F000000u;

bool ReadWhole(const std::string& path, std::string* out)
{
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out->resize(size > 0 ? static_cast<size_t>(size) : 0u);
    const size_t got = std::fread(&(*out)[0], 1u, out->size(), f);
    std::fclose(f);
    return got == out->size() && got != 0u;
}

PilotOutfitDescriptor OutfitOf(const MenuDriver& d)
{
    PilotOutfitDescriptor o;
    o.helmetVariant = static_cast<uint32_t>(d.type[0] - 1);
    o.torsoVariant = static_cast<uint32_t>(d.type[1] - 1);
    o.legsVariant = static_cast<uint32_t>(d.type[2] - 1);
    for (int i = 0; i < 3; ++i)
        o.livery[i] = static_cast<uint32_t>(d.livery[i]);
    o.skin = static_cast<uint32_t>(d.skin);
    o.lodTier = PilotLodTier::HighLod0;
    return o;
}

MenuStageDriver PartOf(MenuView v)
{
    switch (v)
    {
    case MenuView::DriverHead:
    case MenuView::HeadType:
    case MenuView::HeadLivery:
        return MenuStageDriver::Head;
    case MenuView::DriverChest:
    case MenuView::ChestType:
    case MenuView::ChestLivery:
        return MenuStageDriver::Chest;
    case MenuView::DriverLegs:
    case MenuView::LegsType:
    case MenuView::LegsLivery:
        return MenuStageDriver::Legs;
    case MenuView::Skin:
        return MenuStageDriver::Skin;
    default:
        return MenuStageDriver::Whole;
    }
}

} // namespace

bool GameMenu::Load(const char* dataRoot, Renderer* r, const SharedArchiveCatalog* catalog, const dpc::LoadedFont* small,
                    const dpc::LoadedFont* big, const EngineMaterial* solid)
{
    const std::string root = dataRoot;
    std::string text;
    if (!script_.Open((root + "/GameTsc/Interface/InterfacesInfosPacked.tsc").c_str()) ||
        !ReadWhole(textFile_.empty() ? root + "/trtext/tt01.pc" : textFile_, &text) || texts_.Load(std::move(text)) == 0u ||
        !draw_.Init(r, catalog, small, big, solid) || !resultsDraw_.Init(r, catalog, small, big, solid, kResultsHandleBase))
        return false;
    std::string param;
    if (ReadWhole(root + "/Param/pp001.tsc", &param))
        stage_.values.Parse(param.data(), param.size());
    layout_.screenW = 960.0f;
    layout_.screenH = 544.0f;
    layout_.small = &draw_.smallFont();
    layout_.big = &draw_.bigFont();
    layout_.text = &TextOf;
    layout_.user = &texts_;
    quads_.reserve(640u);
    materials_.reserve(MenuDraw::kCapacity);
    ready_ = true;
    return true;
}

bool GameMenu::SetTexts(const std::string& path)
{
    std::string text;
    MenuTexts other;
    if (!ReadWhole(path, &text) || other.Load(std::move(text)) == 0u)
        return false;
    texts_ = std::move(other);
    textFile_ = path;
    return true;
}

void GameMenu::Open(MenuGameData&& data)
{
    screens_.Open(std::move(data));
    heldKeys_ = 0xFFFFFFFFu; // what is held while it opens does not count
    repeat_ = 0.0f;
    revision_ = screens_.materialRevision() - 1u;
}

void GameMenu::Close(Renderer* r)
{
    screens_.Close();
    draw_.Release();
    stage_.Release(r);
}

void GameMenu::Update(MenuGameData&& data)
{
    screens_.Update(std::move(data));
}

uint32_t GameMenu::Keys(const platform::PadState& pad, float dt)
{
    // On the map the left stick moves the cursor, so only the D-pad counts as directions there.
    const bool onMap = screens_.showsMap();
    const struct { bool down; uint32_t key; } map[] = {
        {onMap ? pad.IsHeld(platform::kPadUp) : pad.NavUp(), kMenuUp},
        {onMap ? pad.IsHeld(platform::kPadDown) : pad.NavDown(), kMenuDown},
        {onMap ? pad.IsHeld(platform::kPadLeft) : pad.NavLeft(), kMenuLeft},
        {onMap ? pad.IsHeld(platform::kPadRight) : pad.NavRight(), kMenuRight},
        {pad.IsHeld(platform::kPadSquare), kMenuTarget},
        {pad.IsHeld(platform::kPadConfirm), kMenuAccept}, {pad.IsHeld(platform::kPadBack), kMenuBack},
        {pad.IsHeld(platform::kPadL1), kMenuPrevTab}, {pad.IsHeld(platform::kPadR1), kMenuNextTab},
        {pad.IsHeld(platform::kPadStart), kMenuStart}, {pad.IsHeld(platform::kPadTriangle), kMenuErase}};
    uint32_t held = 0u;
    for (const auto& m : map)
        held |= m.down ? m.key : 0u;
    uint32_t keys = held & ~heldKeys_;
    const uint32_t directions = held & (kMenuUp | kMenuDown | kMenuLeft | kMenuRight);
    if (keys != 0u || directions == 0u)
        repeat_ = kRepeatDelay;
    else if ((repeat_ -= dt) <= 0.0f)
    {
        keys |= directions & heldKeys_;
        repeat_ = kRepeatEvery;
    }
    heldKeys_ = heldKeys_ == 0xFFFFFFFFu && held != 0u ? 0xFFFFFFFFu : held;
    return keys;
}

MenuEvent GameMenu::Step(const platform::PadState& pad, float dt)
{
    const uint64_t start = platform::GetProcessTimeMicros();
    // The right stick comes without a dead zone.
    const float zoom = pad.ry > 0.25f ? (pad.ry - 0.25f) / 0.75f : (pad.ry < -0.25f ? (pad.ry + 0.25f) / 0.75f : 0.0f);
    screens_.SetMapSticks(pad.lx, pad.ly, zoom);
    screens_.SetPadPressed(pad.pressed);
    const MenuEvent ev = screens_.Step(layout_, Keys(pad, dt), dt);
    cost_.stepMicros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
    return ev;
}

void GameMenu::StepStage(const MenuStage::Context& c, float dt, bool loadNow)
{
    MenuStageView view;
    const MenuGameData& d = screens_.data();
    const int32_t row = screens_.previewVehicle();
    if (screens_.showsVehicle() && row >= 0 && static_cast<size_t>(row) < d.vehicles.size() && d.vehicles[static_cast<size_t>(row)].id >= 0)
    {
        view.kind = MenuStageView::Kind::Vehicle;
        view.vehicle = static_cast<uint32_t>(d.vehicles[static_cast<size_t>(row)].id);
        view.livery = static_cast<uint32_t>(screens_.previewLivery());
        view.paint = static_cast<uint32_t>(screens_.previewPaint());
    }
    else if (screens_.showsDriver())
    {
        view.kind = MenuStageView::Kind::Driver;
        view.outfit = OutfitOf(screens_.previewDriver());
        view.part = PartOf(screens_.screen());
    }
    stage_.Step(c, view, dt, loadNow);
}

void GameMenu::Draw(const MenuStage::Context& c)
{
    const uint64_t t0 = platform::GetProcessTimeMicros();
    quads_.clear();
    screens_.Build(layout_, &quads_);
    const uint64_t t1 = platform::GetProcessTimeMicros();
    if (revision_ != screens_.materialRevision())
    {
        revision_ = screens_.materialRevision();
        materials_.clear();
        screens_.CollectMaterials(&materials_);
        draw_.Sync(materials_, quads_, true);
    }
    const uint64_t t2 = platform::GetProcessTimeMicros();
    stage_.Draw(c, &cost_.stageDraws);
    Submit(&draw_);
    cost_.buildMicros = static_cast<uint32_t>(t1 - t0);
    cost_.drawMicros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t2);
}

void GameMenu::PrepareResults(const std::vector<RaceResultData>& results)
{
    if (!ready_)
        return;
    results_.Prepare(results, layout_, &materials_, &quads_);
    resultsDraw_.Sync(materials_, quads_, true);
    resultsDraw_.Upload();
}

void GameMenu::OpenResults(RaceResultData&& data)
{
    results_.Open(std::move(data));
    heldKeys_ = 0xFFFFFFFFu; // the button held while driving does not turn the first page
    repeat_ = 0.0f;
    revision_ = results_.materialRevision() - 1u;
}

RaceResultAction GameMenu::StepResults(const platform::PadState& pad, float dt, bool filmRuns)
{
    const RaceResultAction action = results_.Step(Keys(pad, dt), filmRuns);
    results_.Animate(dt);
    if (action != RaceResultAction::None && action != RaceResultAction::Retry)
        resultsDraw_.Release();
    return action;
}

// Every arrival at a place calls this, also the one of the start with the menu open.
void GameMenu::CloseResults(bool keepPictures)
{
    results_.Close();
    results_.Forget();
    if (!keepPictures)
        resultsDraw_.Release();
}

void GameMenu::DrawResults(float alpha)
{
    const uint64_t start = platform::GetProcessTimeMicros();
    quads_.clear();
    results_.Build(layout_, &quads_);
    for (MenuQuad& q : quads_)
        q.color.a *= alpha;
    if (revision_ != results_.materialRevision())
    {
        revision_ = results_.materialRevision();
        results_.CollectMaterials(&materials_);
        resultsDraw_.Sync(materials_, quads_, false); // nothing is left to load after PrepareResults
    }
    Submit(&resultsDraw_);
    cost_.resultsMicros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
}

void GameMenu::Submit(MenuDraw* draw)
{
    // The game's picture ends where the 16:9 area of the menu ends.
    for (int i = 0; i < 2 && layout_.OffsetY() > 0.0f; ++i)
    {
        MenuQuad q;
        const float y0 = i ? layout_.screenH - layout_.OffsetY() : 0.0f, y1 = y0 + layout_.OffsetY();
        q.x[1] = q.x[2] = layout_.screenW;
        q.y[0] = q.y[1] = y0;
        q.y[2] = q.y[3] = y1;
        q.color = {0.0f, 0.0f, 0.0f, 1.0f};
        quads_.push_back(q);
    }
    draw->Draw(quads_);
}

} // namespace fuelgx

#endif // __vita__
