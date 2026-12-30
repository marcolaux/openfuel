#include "fuelgx/menu_draw.h"

#ifdef __vita__

#include "bitmap_adapt.h"
#include "gxm_internal.h"
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/vita_platform.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fuelgx
{

namespace
{

constexpr size_t kBitmapStride = 0x30u;
constexpr size_t kMaterialStride = 0xC4u;
constexpr uint32_t kPadEntry = MenuDraw::kCapacity - 1u;
constexpr uint32_t kPadNameId = 0xFFFFFFFFu;
constexpr int32_t kPadTextureW = 512; // the symbols need 320
constexpr uint32_t kVitaEntry = MenuDraw::kCapacity - 2u; // only while the controls page is up
constexpr uint32_t kVitaNameId = 0xFFFFFFFEu;
constexpr int32_t kVitaTextureW = 512;

// An own picture, given as R, G, B, A.
void PictureBitmap(std::vector<uint8_t>&& rgba, int32_t w, int32_t h, DpcMaterial* mat, DpcBitmap* bm)
{
    for (size_t p = 0u; p < rgba.size(); p += 4u) // A8R8G8B8 is stored B, G, R, A
        std::swap(rgba[p], rgba[p + 2u]);
    const int32_t size = static_cast<int32_t>(rgba.size());
    bm->pixels = std::move(rgba);
    std::memset(bm->rawHeader28, 0, sizeof(bm->rawHeader28));
    std::memcpy(bm->rawHeader28 + 0x02u, &w, 4u);
    std::memcpy(bm->rawHeader28 + 0x06u, &h, 4u);
    std::memcpy(bm->rawHeader28 + 0x0Au, &size, 4u);
    bm->rawHeader28[0x0Eu] = 4u;
    bm->rawHeader28[0x1Au] = 12u; // A8R8G8B8
    std::memset(mat->rawParams, 0, sizeof(mat->rawParams));
    NormalizeUiMaterialParams(mat);
}
constexpr float kZ = 0.1f;

} // namespace

const EngineMaterial* MenuDraw::Record(uint32_t i) const
{
    return reinterpret_cast<const EngineMaterial*>(pool_.materialStorage.data() + i * kMaterialStride);
}

int32_t MenuDraw::Find(uint32_t nameId) const
{
    for (uint32_t i = 0u; i < kCapacity; ++i)
        if (entries_[i].nameId == nameId)
            return static_cast<int32_t>(i);
    return -1;
}

void MenuDraw::Store(uint32_t i, const DpcMaterial& mat, DpcBitmap&& bitmap)
{
    std::vector<uint8_t>& pixels = pool_.bitmapPixels[i];
    pixels = std::move(bitmap.pixels);
    uint8_t* rec = pool_.bitmapStorage.data() + i * kBitmapStride;
    std::memset(rec, 0, kBitmapStride);
    const uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pixels.data()));
    const int16_t noSlot = -1;
    std::memcpy(rec + bitmap::kOffNameHash, &bitmap.nameCrc, 4u);
    std::memcpy(rec + bitmap::kOffData, &address, 4u);
    std::memcpy(rec + bitmap::kOffSlot, &noSlot, 2u);
    std::memcpy(rec + 0x12u, bitmap.rawHeader28, 0x1Cu);

    uint8_t* m = pool_.materialStorage.data() + i * kMaterialStride;
    std::memset(m, 0, kMaterialStride);
    std::memcpy(m + 0x04u, &mat.nameCrc, 4u);
    std::memcpy(m + 0x0Cu, mat.rawParams, 0x88u);
    const uint32_t handle = handleBase_ + i;
    const uint16_t bits = 1u;
    std::memcpy(m + bitmap::kMatOffTextureHandle0, &handle, 4u);
    std::memcpy(m + 0x44u, &bits, 2u);

    entries_[i].bytes = static_cast<uint32_t>(pixels.size());
    entries_[i].usable = true;
    stats_.textureBytes += entries_[i].bytes;
    stats_.peakTextureBytes = std::max(stats_.peakTextureBytes, stats_.textureBytes);
    ++stats_.materials;
}

void MenuDraw::Free(uint32_t i)
{
    Entry& e = entries_[i];
    if (e.usable)
    {
        gxm::ReleaseBitmapTexture(r_, pool_.bitmapStorage.data() + i * kBitmapStride);
        std::vector<uint8_t>().swap(pool_.bitmapPixels[i]);
        std::memset(pool_.bitmapStorage.data() + i * kBitmapStride, 0, kBitmapStride);
        stats_.textureBytes -= e.bytes;
        --stats_.materials;
    }
    e = Entry();
}

bool MenuDraw::Init(Renderer* r, const SharedArchiveCatalog* catalog, const dpc::LoadedFont* small, const dpc::LoadedFont* big,
                    const EngineMaterial* solid, uint32_t handleBase)
{
    handleBase_ = handleBase;
    if (!r || !catalog || !small || !big || !solid)
        return false;
    r_ = r;
    catalog_ = catalog;
    solid_ = solid;
    loaded_[0] = small;
    loaded_[1] = big;
    for (int f = 0; f < 2; ++f)
    {
        std::vector<MenuGlyph> glyphs;
        glyphs.reserve(loaded_[f]->rawGlyphCount);
        for (uint32_t i = 0u; i < loaded_[f]->rawGlyphCount; ++i)
        {
            const dpc::LoadedFont::RawGlyph& g = loaded_[f]->rawGlyphs[i];
            glyphs.push_back({g.charKey, g.materialIndex, g.descentOffset, g.x0, g.y0, g.x1, g.y1});
        }
        font_[f].Set(std::move(glyphs));
    }
    pool_.handleBase = handleBase_;
    pool_.bitmapPixels.resize(kCapacity);
    pool_.bitmapStorage.assign(kCapacity * kBitmapStride, 0u);
    pool_.bitmapLinkIds.assign(kCapacity, 0u);
    pool_.materialStorage.assign(kCapacity * kMaterialStride, 0u);
    pool_.materialLinkIds.assign(kCapacity, 0u);
    RegisterChaseCameraSceneHandles(&pool_);
    return true;
}

void MenuDraw::Release()
{
    for (uint32_t i = 0u; i < kCapacity; ++i)
        Free(i);
}

void MenuDraw::Sync(const std::vector<uint32_t>& needed, const std::vector<MenuQuad>& quads, bool flush)
{
    if (!r_)
        return;
    const auto isNeeded = [&needed](uint32_t id) { return std::find(needed.begin(), needed.end(), id) != needed.end(); };
    if (flush)
        for (uint32_t i = 0u; i < kVitaEntry; ++i)
            if (entries_[i].nameId != 0u && !isNeeded(entries_[i].nameId))
                Free(i);

    const uint64_t start = platform::GetProcessTimeMicros();
    uint32_t loads = 0u;
    if (entries_[kPadEntry].nameId == 0u)
    {
        DpcMaterial mat;
        DpcBitmap bm;
        std::vector<uint8_t> rgba(static_cast<size_t>(kPadTextureW * kMenuPadCell * 4), 0u);
        DrawMenuPadSymbols(rgba.data(), kPadTextureW);
        PictureBitmap(std::move(rgba), kPadTextureW, kMenuPadCell, &mat, &bm);
        Store(kPadEntry, mat, std::move(bm));
        entries_[kPadEntry].nameId = kPadNameId;
        ++loads;
    }
    if (flush && std::none_of(quads.begin(), quads.end(), [](const MenuQuad& q) { return q.source == MenuQuadSource::Vita; }))
        Free(kVitaEntry);
    for (const uint32_t id : needed)
    {
        if (id == 0u || Find(id) >= 0)
            continue;
        int32_t slot = Find(0u);
        for (uint32_t i = 0u; slot < 0 && i < kVitaEntry; ++i)
            if (!isNeeded(entries_[i].nameId))
            {
                Free(i);
                slot = static_cast<int32_t>(i);
            }
        if (slot < 0)
            break;
        Entry& e = entries_[slot];
        e.nameId = id;
        DpcMaterial mat;
        DpcBitmap bm;
        if (!catalog_->FindMaterialByLinkId(catalog_->FindMaterialLinkByName(id), &mat) ||
            !catalog_->FetchBitmapByLinkId(mat.textureLinkIds[0], &bm) || bm.pixels.empty())
        {
            ++stats_.missing;
            continue;
        }
        // Half the size is enough for everything that is not drawn larger than that (the screen has 960 pixels, not 1280).
        float extent = 0.0f;
        for (const MenuQuad& q : quads)
            if (q.source == MenuQuadSource::Material && q.id == id)
                extent = std::max(extent, std::max(std::fabs(q.x[1] - q.x[0]), std::fabs(q.y[3] - q.y[0])));
        NormalizeUiMaterialParams(&mat);
        TrimUiBitmapToMaxDim(&bm, extent > 300.0f ? (extent > 600.0f ? 1024 : 512) : 256);
        Store(static_cast<uint32_t>(slot), mat, std::move(bm));
        ++loads;
    }
    if (loads)
    {
        stats_.loads += loads;
        stats_.loadMicros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
    }
}

void MenuDraw::Upload()
{
    for (uint32_t i = 0u; i < kCapacity; ++i)
        if (entries_[i].usable && !pool_.bitmapPixels[i].empty())
            UploadBitmapRecord(pool_.bitmapStorage.data() + i * kBitmapStride, &pool_.bitmapPixels[i]);
}

// The controls page opens without a change of the materials, so its picture is made when it is first drawn.
// Draw runs between FinishSubmit and RenderAndPresent, and a released texture's memory is kept until the GPU is done.
void MenuDraw::MakeVita(uint32_t without)
{
    if (entries_[kVitaEntry].nameId != 0u && vitaWithout_ != without)
        Free(kVitaEntry); // other buttons do something now
    if (entries_[kVitaEntry].nameId != 0u)
        return;
    DpcMaterial mat;
    DpcBitmap bm;
    std::vector<uint8_t> rgba(static_cast<size_t>(kVitaTextureW * kMenuVitaTexelsH * 4), 0u);
    DrawMenuVita(rgba.data(), kVitaTextureW, without);
    vitaWithout_ = without;
    PictureBitmap(std::move(rgba), kVitaTextureW, kMenuVitaTexelsH, &mat, &bm);
    Store(kVitaEntry, mat, std::move(bm));
    entries_[kVitaEntry].nameId = kVitaNameId;
    ++stats_.loads;
}

bool MenuDraw::Add(uint32_t nameId, DpcBitmap&& bitmap)
{
    const int32_t slot = nameId != 0u && Find(nameId) < 0 ? Find(0u) : -1;
    if (!r_ || slot < 0 || bitmap.pixels.empty())
        return false;
    DpcMaterial mat;
    std::memset(mat.rawParams, 0, sizeof(mat.rawParams));
    NormalizeUiMaterialParams(&mat);
    entries_[slot].nameId = nameId;
    Store(static_cast<uint32_t>(slot), mat, std::move(bitmap));
    return true;
}

const EngineMaterial* MenuDraw::MaterialOf(MenuQuadSource source, uint32_t id) const
{
    switch (source)
    {
    case MenuQuadSource::Flat: return solid_;
    case MenuQuadSource::Material:
    {
        const int32_t i = id ? Find(id) : -1;
        return i >= 0 && entries_[i].usable ? Record(static_cast<uint32_t>(i)) : nullptr;
    }
    case MenuQuadSource::SmallFont:
    case MenuQuadSource::BigFont:
    {
        const dpc::LoadedFont* f = loaded_[source == MenuQuadSource::BigFont ? 1 : 0];
        return id < f->pageCount && f->pages[id].bitmap ? f->pages[id].material : nullptr;
    }
    case MenuQuadSource::PadSymbol: return entries_[kPadEntry].usable ? Record(kPadEntry) : nullptr;
    case MenuQuadSource::Vita: return entries_[kVitaEntry].usable ? Record(kVitaEntry) : nullptr;
    }
    return nullptr;
}

bool MenuDraw::Finish(const MenuQuad& q, QuadCorner out[4]) const
{
    float u0 = q.u0, v0 = q.v0, u1 = q.u1, v1 = q.v1;
    if (q.source == MenuQuadSource::SmallFont || q.source == MenuQuadSource::BigFont)
    {
        const dpc::LoadedFont* f = loaded_[q.source == MenuQuadSource::BigFont ? 1 : 0];
        if (q.id >= f->pageCount || !f->pages[q.id].bitmap)
            return false;
        const float iw = 1.0f / static_cast<float>(f->pages[q.id].bitmap->width());
        const float ih = 1.0f / static_cast<float>(f->pages[q.id].bitmap->height());
        u0 *= iw, u1 *= iw, v0 *= ih, v1 *= ih;
    }
    else if (q.source == MenuQuadSource::PadSymbol)
    {
        constexpr float kCellU = static_cast<float>(kMenuPadCell) / static_cast<float>(kPadTextureW);
        u0 = (u0 + static_cast<float>(q.id)) * kCellU;
        u1 = (u1 + static_cast<float>(q.id)) * kCellU;
    }
    else if (q.source == MenuQuadSource::Vita)
    {
        constexpr float kUsedU = static_cast<float>(kMenuVitaTexelsW) / static_cast<float>(kVitaTextureW);
        u0 *= kUsedU, u1 *= kUsedU;
    }
    if (q.color.a <= 0.002f)
        return false;
    const auto byte = [](float v) { return static_cast<uint32_t>(std::max(0.0f, std::min(1.0f, v)) * 255.0f + 0.5f); };
    // The shader doubles the colour.
    const uint32_t color = byte(q.color.b * 0.5f) | (byte(q.color.g * 0.5f) << 8) | (byte(q.color.r * 0.5f) << 16) |
                           (byte(q.color.a) << 24);
    out[0] = {q.x[0], q.y[0], color, u0, v0};
    out[1] = {q.x[1], q.y[1], color, u1, v0};
    out[2] = {q.x[3], q.y[3], color, u0, v1};
    out[3] = {q.x[2], q.y[2], color, u1, v1};
    return true;
}

// A picture the archives do not have keeps its entry and is not lost (Stats::missing).
bool MenuDraw::Lost(MenuQuadSource source, uint32_t id) const
{
    return (source == MenuQuadSource::Material && id != 0u && Find(id) < 0) ||
           (source == MenuQuadSource::PadSymbol && entries_[kPadEntry].nameId == 0u);
}

// Once when it begins: the checks look for FAIL, and one line per picture would slow the console down.
void MenuDraw::NoteLost(uint32_t lost, uint32_t id, uint32_t quads)
{
    if (lost > 0u && stats_.lost == 0u)
        FUELGX_LOG("FAIL menu: %u of %u quads not drawn, their pictures are not loaded (first 0x%08X)\n",
                   static_cast<unsigned>(lost), static_cast<unsigned>(quads), static_cast<unsigned>(id));
    stats_.lost = lost;
}

void MenuDraw::DrawRun(MenuQuadSource source, uint32_t id, const QuadCorner* corners, uint32_t quads, bool blend)
{
    const EngineMaterial* mat = r_ ? MaterialOf(source, id) : nullptr;
    if (!mat && r_ && quads > 0u && Lost(source, id))
        NoteLost(quads, id, quads);
    if (!mat || quads == 0u)
        return;
    r_->SetMaterial(mat);
    gxm::DrawQuadBatch2D(r_, corners, quads, kZ, blend);
}

void MenuDraw::Draw(const std::vector<MenuQuad>& quads)
{
    if (!r_)
        return;
    uint32_t drawn = 0u, lost = 0u, lostId = 0u;
    for (const MenuQuad& q : quads)
    {
        if (q.source == MenuQuadSource::Vita)
            MakeVita(q.id);
        const EngineMaterial* mat = MaterialOf(q.source, q.id);
        if (!mat && Lost(q.source, q.id) && lost++ == 0u)
            lostId = q.id;
        QuadCorner c[4];
        if (!mat || !Finish(q, c))
            continue;
        const Vec2f pos[4] = {{c[0].x, c[0].y}, {c[1].x, c[1].y}, {c[2].x, c[2].y}, {c[3].x, c[3].y}};
        const Vec3f rgb = {q.color.r * 0.5f, q.color.g * 0.5f, q.color.b * 0.5f};
        const Vec3f colors[4] = {rgb, rgb, rgb, rgb};
        const Vec2f uvs[4] = {{c[0].u, c[0].v}, {c[1].u, c[1].v}, {c[2].u, c[2].v}, {c[3].u, c[3].v}};
        r_->SetMaterial(mat);
        r_->DrawQuad2D(pos, colors, uvs, kZ, std::min(1.0f, q.color.a), 0);
        ++drawn;
    }
    stats_.quads = drawn;
    NoteLost(lost, lostId, static_cast<uint32_t>(quads.size()));
}

} // namespace fuelgx

#endif // __vita__
