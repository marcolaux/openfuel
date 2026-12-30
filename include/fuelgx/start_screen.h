#pragma once
// What is on the screen while the game loads: the title, the loading picture of the start and the screen of the jumps in
// the game, as the original has them, drawn by a thread of their own while the main thread loads (load_turn.h). Data and order: docs/MENUS.md, "Start".

#ifdef __vita__

#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/menu_draw.h"

#include <atomic>
#include <functional>

namespace fuelgx
{

class StartScreen
{
public:
    // The title comes from `menuArchive` (WORLD/MENU.DPC). `loading`: material of the loading picture, from LWYOMING.DPC.
    bool Load(Renderer* r, const char* menuArchive, const dpc::LoadedFont* small, const dpc::LoadedFont* big,
              const EngineMaterial* solid, const EngineMaterial* loading, const TrTextCatalog* texts);
    void Release();
    // The title is over: it goes, and the logo of the jump screen comes from `shared` (DATAS/SHARED.DPC).
    void DropTitle(const SharedArchiveCatalog& shared);
    bool loaded() const { return loaded_; }

    // Whole pictures. `seconds`: since the start, for what moves.
    void DrawTitle(float seconds, float light); // light below 1: over what comes after it
    void DrawLoading(float seconds);
    // Behind the menu, in the colour the menu gives the world.
    void DrawBackdrop(float alpha);
    // Jumps in the game: the logo on black, one line of the player's statistics, GENERATING.
    void DrawGenerating(float seconds, const char* statistic);

    // Calls `picture` about 30 times a second from a new thread, with the turn, until Stop. The calling thread is the one
    // that loads from here on: it goes below the game, the submit thread and the sound in priority.
    bool Run(std::function<void(float dt)> picture);
    void Stop(); // the caller has its priority again and owns the renderer
    bool running() const { return thread_ >= 0; }

private:
    static int ThreadMain(unsigned size, void* arg);
    void Loop();
    void Art(const Vec4f& color);
    void Loading(int32_t ttId, float seconds, float y, float h, const MenuColor& ink);
    void Label(int32_t ttId, const char* more, float x, float y, float w, float h, float alignH, float alignV, const MenuColor& ink,
               bool wrap);

    MenuDraw draw_;
    MenuLayout layout_;
    std::vector<MenuQuad> quads_;
    SharedArchiveCatalog archive_;
    const EngineMaterial* loading_ = nullptr;
    Renderer* r_ = nullptr;
    int32_t tip_ = 0;
    bool loaded_ = false;

    std::function<void(float)> picture_;
    std::atomic<bool> stop_{false};
    int thread_ = -1;
    int priority_ = 0;
};

} // namespace fuelgx

#endif // __vita__
