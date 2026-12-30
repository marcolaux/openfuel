#include "fuelgx/start_screen.h"

#ifdef __vita__

#include "fuelgx/gxm_targets.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/submit_ahead.h"
#include "fuelgx/vita_platform.h"
#include "gxm_internal.h"

#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>

#include <algorithm>

namespace fuelgx
{

namespace
{

constexpr uint32_t kTitleBitmap = 0xFB2DDC70u; // 1024x512, DXT5
constexpr uint32_t kTitleName = 1u;
constexpr uint32_t kHandleBase = 0x39800000u; // above the menus' (menu_draw.h)
constexpr int32_t kLoading = 300, kGenerating = 665;
// FUEL_POCHOIR_LOAD (0x88E71431) is material 0x786077E6 of SHARED.DPC; this is its bitmap, 1024x512 DXT1
constexpr uint32_t kLogoBitmap = 0x9D261105u;
constexpr uint32_t kLogoName = 2u;
constexpr int32_t kFirstTip = 4150, kTips = 21;
constexpr uint32_t kPictureMicros = 33333u;
constexpr int kBelowGame = 4; // priority of the thread that loads; the game's own workers are 6 and more below it

const char* TextOf(void* user, int32_t ttId)
{
    const char* text = static_cast<const TrTextCatalog*>(user)->GetText(static_cast<uint32_t>(ttId));
    return text && *text ? text : nullptr;
}

} // namespace

bool StartScreen::Load(Renderer* r, const char* menuArchive, const dpc::LoadedFont* small, const dpc::LoadedFont* big,
                       const EngineMaterial* solid, const EngineMaterial* loading, const TrTextCatalog* texts)
{
    DpcBitmap title;
    if (!loading || !texts || !archive_.AddArchive(menuArchive) || !archive_.FetchBitmapByLinkId(kTitleBitmap, &title) ||
        !draw_.Init(r, &archive_, small, big, solid, kHandleBase))
        return false;
    TrimUiBitmapToMaxDim(&title, 1024);
    if (!draw_.Add(kTitleName, std::move(title)))
        return false;
    archive_.Clear();
    r_ = r;
    loading_ = loading;
    layout_.screenW = 960.0f;
    layout_.screenH = 544.0f;
    layout_.small = &draw_.smallFont();
    layout_.big = &draw_.bigFont();
    layout_.text = &TextOf;
    layout_.user = const_cast<TrTextCatalog*>(texts);
    tip_ = kFirstTip + static_cast<int32_t>(platform::GetProcessTimeMicros() / 1000u % kTips);
    if (!TextOf(layout_.user, tip_))
        tip_ = kFirstTip;
    draw_.Sync({kTitleName}, quads_, false); // the button symbols
    loaded_ = true;
    return true;
}

void StartScreen::DropTitle(const SharedArchiveCatalog& shared)
{
    if (!loaded_)
        return;
    draw_.Sync({}, quads_, true);
    DpcBitmap logo;
    if (!shared.FetchBitmapByLinkId(kLogoBitmap, &logo) || !draw_.Add(kLogoName, std::move(logo)))
        FUELGX_LOG("start: no logo for the jump screen\n");
}

void StartScreen::Release()
{
    if (loaded_)
        draw_.Release();
    loaded_ = false;
}

void StartScreen::Label(int32_t ttId, const char* more, float x, float y, float w, float h, float alignH, float alignV,
                        const MenuColor& ink, bool wrap)
{
    const char* text = TextOf(layout_.user, ttId);
    if (!text)
        return;
    MenuItem it;
    it.kind = MenuItemKind::Label;
    it.hasText = true;
    it.text = std::string(text) + more;
    it.x = x, it.y = y, it.w = w, it.h = h;
    it.alignH = alignH, it.alignV = alignV;
    it.wrap = wrap;
    if (ink.r < 0.5f) // dark letters on the title: a light edge where they cross the picture
    {
        it.style = 2 << 1;
        it.effect = 2.0f;
        for (MenuColor& c : it.fill)
            c = {1.0f, 1.0f, 1.0f, ink.a};
    }
    for (MenuColor& c : it.ink)
        c = ink;
    BuildMenuItem(layout_, MenuPage(), it, &quads_);
}

void StartScreen::DrawTitle(float seconds, float light)
{
    if (!loaded_)
        return;
    quads_.clear();
    MenuQuad art;
    art.source = MenuQuadSource::Material;
    art.id = kTitleName;
    art.x[1] = art.x[2] = layout_.screenW;
    art.y[2] = art.y[3] = layout_.screenH;
    art.color = {1.0f, 1.0f, 1.0f, light};
    quads_.push_back(art);
    // Where the loading picture has it. This one is white there, so the letters are dark.
    Loading(kLoading, seconds, 640.0f, 17.0f, {0.08f, 0.07f, 0.06f, light});
    draw_.Draw(quads_);
}

void StartScreen::Art(const Vec4f& color)
{
    const Vec2f p = {0.0f, 0.0f}, q = {layout_.screenW, layout_.screenH};
    const float uv0[2] = {0.0f, 0.0f}, uv1[2] = {1.0f, 1.0f};
    r_->SetMaterial(loading_);
    r_->DrawQuadRect(&p, &q, uv0, uv1, &color, &color, 0.1f, 0u); // the shader doubles the colour
}

void StartScreen::DrawBackdrop(float alpha)
{
    if (loaded_)
        DrawOverlayBackdrop(r_, [&] { Art({0.36f, 0.20f, 0.05f, alpha}); });
}

void StartScreen::DrawLoading(float seconds)
{
    if (!loaded_)
        return;
    Art({0.5f, 0.5f, 0.5f, 1.0f});
    quads_.clear();
    const MenuColor white = {1.0f, 1.0f, 1.0f, 1.0f};
    Label(tip_, "", 116.0f, 612.0f, 860.0f, 17.0f, 0.0f, 0.0f, white, true);
    Loading(kLoading, seconds, 640.0f, 17.0f, white);
    draw_.Draw(quads_);
}

void StartScreen::Loading(int32_t ttId, float seconds, float y, float h, const MenuColor& ink)
{
    static const char* const kDots[] = {"", ".", "..", "..."};
    Label(ttId, kDots[static_cast<uint32_t>(seconds * 3.0f) % 4u], 1090.0f, y, 150.0f, h, 0.0f, 0.0f, ink, false);
}

void StartScreen::DrawGenerating(float seconds, const char* statistic)
{
    if (!loaded_)
        return;
    quads_.clear();
    MenuQuad q;
    q.x[1] = q.x[2] = layout_.screenW;
    q.y[2] = q.y[3] = layout_.screenH;
    q.color = {0.0f, 0.0f, 0.0f, 1.0f};
    quads_.push_back(q);
    q.source = MenuQuadSource::Material; // left out while the logo is not there
    q.id = kLogoName;
    q.color = {1.0f, 1.0f, 1.0f, 1.0f};
    quads_.push_back(q);
    if (statistic && *statistic)
    {
        MenuItem it;
        it.kind = MenuItemKind::Label;
        it.hasText = true;
        it.text = statistic;
        it.x = 96.0f, it.y = 644.0f, it.w = 900.0f, it.h = 21.0f;
        for (MenuColor& c : it.ink)
            c = {1.0f, 1.0f, 1.0f, 1.0f};
        BuildMenuItem(layout_, MenuPage(), it, &quads_);
    }
    Loading(kGenerating, seconds, 646.0f, 16.0f, {1.0f, 1.0f, 1.0f, 1.0f});
    draw_.Draw(quads_);
}

int StartScreen::ThreadMain(unsigned, void* arg)
{
    (*static_cast<StartScreen**>(arg))->Loop();
    return 0;
}

void StartScreen::Loop()
{
    FUELGX_LOG("start screen: core %d\n", sceKernelGetCpuId());
    uint64_t last = platform::GetProcessTimeMicros();
    while (!stop_)
    {
        const uint64_t now = platform::GetProcessTimeMicros();
        const float dt = std::min(static_cast<float>(now - last) * 1e-6f, 0.1f);
        last = now;
        {
            const load_turn::Hold turn("picture");
            picture_(dt);
        }
        // The loader has the rest of the time, and some of it even behind a slow picture
        const uint64_t used = platform::GetProcessTimeMicros() - now;
        platform::SleepMicros(used + 5000u < kPictureMicros ? static_cast<uint32_t>(kPictureMicros - used) : 5000u);
    }
}

bool StartScreen::Run(std::function<void(float)> picture)
{
    if (running())
    {
        FUELGX_LOG("FAIL start: a second loading picture while one is drawn\n");
        return false;
    }
    FinishSubmit();
    picture_ = std::move(picture);
    stop_ = false;
    priority_ = sceKernelGetThreadCurrentPriority();
    thread_ = sceKernelCreateThread("fuelgx_start", ThreadMain, priority_, 512 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_ALL, nullptr);
    if (thread_ < 0)
        return false;
    load_turn::Begin(priority_);
    StartScreen* self = this;
    if (sceKernelStartThread(thread_, sizeof(self), &self) < 0)
    {
        sceKernelDeleteThread(thread_);
        thread_ = -1;
        load_turn::End();
        return false;
    }
    const int r = sceKernelChangeThreadPriority(sceKernelGetThreadId(), priority_ + kBelowGame);
    FUELGX_LOG("start: loading at priority %d (game %d, change 0x%08X), core %d\n", sceKernelGetThreadCurrentPriority(), priority_,
               static_cast<unsigned>(r), sceKernelGetCpuId());
    return true;
}

void StartScreen::Stop()
{
    if (thread_ < 0)
        return;
    stop_ = true;
    sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
    sceKernelDeleteThread(thread_);
    thread_ = -1;
    sceKernelChangeThreadPriority(sceKernelGetThreadId(), priority_);
    load_turn::End();
    picture_ = nullptr;
    const load_turn::Stats st = load_turn::GetStats();
    FUELGX_LOG("start: %u pictures, longest %u us, longest wait %u us; loader: %u turns, longest %u us (%s), %u calls without a turn, core %d\n",
               static_cast<unsigned>(st.pictures), static_cast<unsigned>(st.pictureLongestMicros),
               static_cast<unsigned>(st.pictureLongestWaitMicros), static_cast<unsigned>(st.loaderHolds),
               static_cast<unsigned>(st.loaderLongestMicros), st.loaderLongestWhat, static_cast<unsigned>(st.missing),
               sceKernelGetCpuId());
}

} // namespace fuelgx

#endif // __vita__
