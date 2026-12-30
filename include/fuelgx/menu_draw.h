#pragma once
// Draws the quads of the menus (menu_script.h) with GXM. The materials of the current screen are loaded from SHARED.DPC
// when it opens and freed when it is left; nothing is allocated while a screen stands still.

#ifdef __vita__

#include "fuelgx/dpc_loader.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/menu_script.h"
#include "fuelgx/quad_batch.h"
#include "fuelgx/renderer.h"
#include "fuelgx/world_streaming.h"

#include <cstdint>
#include <vector>

namespace fuelgx
{

class MenuDraw
{
public:
    static constexpr uint32_t kCapacity = 96u; // materials; the largest screen has about 40
    static constexpr uint32_t kHandleBase = 0x39000000u;

    struct Stats
    {
        uint32_t materials = 0;
        uint32_t textureBytes = 0; // resident
        uint32_t peakTextureBytes = 0;
        uint32_t loads = 0;
        uint32_t missing = 0;
        uint32_t quads = 0;
        uint32_t lost = 0; // of the last picture: quads whose material nobody loaded, or somebody freed
        uint32_t loadMicros = 0; // of the last Sync that loaded something
    };

    // `solid`: white material without texture. The fonts belong to the caller.
    bool Init(Renderer* r, const SharedArchiveCatalog* catalog, const dpc::LoadedFont* small, const dpc::LoadedFont* big,
              const EngineMaterial* solid, uint32_t handleBase = kHandleBase);
    // Frees all materials (menu closed).
    void Release();
    // Loads what `needed` names and is not there yet; frees what is no longer needed when `flush` is set.
    void Sync(const std::vector<uint32_t>& needed, const std::vector<MenuQuad>& quads, bool flush);
    // Makes the textures of what is loaded now instead of at the first draw, and frees the pixels.
    void Upload();
    // A picture that is not in the catalog, under a name of the caller's. It stays until Release or a Sync without it.
    bool Add(uint32_t nameId, DpcBitmap&& bitmap);
    void Draw(const std::vector<MenuQuad>& quads);
    // For quads that are kept from picture to picture: the four corners as DrawRun takes them.
    bool Finish(const MenuQuad& quad, QuadCorner out[4]) const;
    // Quads of one source and id (one texture) in one draw.
    void DrawRun(MenuQuadSource source, uint32_t id, const QuadCorner* corners, uint32_t quads, bool blend);

    const MenuFont& smallFont() const { return font_[0]; }
    const MenuFont& bigFont() const { return font_[1]; }
    const Stats& stats() const { return stats_; }
    bool ready() const { return r_ != nullptr; }

private:
    struct Entry
    {
        uint32_t nameId = 0u; // 0: free
        uint32_t bytes = 0u;
        bool usable = false;
    };
    const EngineMaterial* Record(uint32_t i) const;
    const EngineMaterial* MaterialOf(MenuQuadSource source, uint32_t id) const;
    void Store(uint32_t i, const DpcMaterial& mat, DpcBitmap&& bitmap);
    void Free(uint32_t i);
    void MakeVita(uint32_t without);
    uint32_t vitaWithout_ = 0u;
    int32_t Find(uint32_t nameId) const;
    bool Lost(MenuQuadSource source, uint32_t id) const;
    void NoteLost(uint32_t lost, uint32_t id, uint32_t quads);

    Renderer* r_ = nullptr;
    const SharedArchiveCatalog* catalog_ = nullptr;
    const dpc::LoadedFont* loaded_[2] = {nullptr, nullptr};
    const EngineMaterial* solid_ = nullptr;
    MenuFont font_[2];
    GxmUploadedScene pool_; // records only, for the handle table
    Entry entries_[kCapacity];
    Stats stats_;
    uint32_t handleBase_ = kHandleBase;
};

} // namespace fuelgx

#endif // __vita__
