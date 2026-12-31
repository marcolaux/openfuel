#pragma once
// Interpreter for the interface description of the original game (GameTsc/Interface/InterfacesInfosPacked.tsc) and the
// layout of its items. Portable: builds a list of quads that the GXM side (menu_draw) and the host tool draw alike.
// Data format, addresses and how it was checked: docs/MENUS.md.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fuelgx
{

// Colour as the script gives it (A:R:G:B, 0..255), scaled to 0..1. The original halves RGB because its 2D shader doubles
// it again; whoever draws the quads has to do the same.
struct MenuColor
{
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
};

enum class MenuItemKind : uint8_t
{
    FillRect,
    Image,
    Label,     // fixed text (LabelTT) or text set at run time (LabelDyn)
    Button,    // ButtonTT, ButtonDyn: a label with a third colour set and a larger size while focused
    ListBox,   // ListBoxTT: one text out of a list
};

struct MenuTtInfo
{
    uint32_t nameId = 0; // name of the text ("TT_MENU_HUB")
    int32_t ttId = -1;   // number in the text table (trtext/tt*.pc)
};

struct MenuItem
{
    uint32_t nameId = 0;
    uint32_t groupId = 0;
    MenuItemKind kind = MenuItemKind::FillRect;
    bool visible = true;     // original +7
    bool focused = false;    // original +8
    bool selectable = false; // original +9
    bool wrap = false;       // several lines
    bool clip = false;       // cut at the box
    bool upper = false;      // text set at run time is turned into capitals
    bool hasText = false;    // `text` replaces the text of `ttId`
    bool squeeze = false;    // a line wider than the box is pressed together (the port's trophy list)
    bool colorMarks = false; // `^rgb` in the text changes the colour (0x0043D3C0), otherwise the marks are skipped
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    float offX = 0.0f, offY = 0.0f;
    float alpha = 1.0f;
    float alignH = 0.0f, alignV = 0.0f;
    float rotation = 0.0f;   // degrees
    float effect = 0.0f;     // outline or shadow width
    uint8_t anchorH = 0;     // 1 left, 2 right: moved in by the safe area margin
    uint8_t anchorV = 0;     // 1 top, 2 bottom of the 16:9 area; 3 top, 4 bottom of the screen
    int32_t style = 0;
    // Images: tint. Texts: outline or shadow colour. Order: not selectable, selectable, focused.
    MenuColor fill[3];
    MenuColor ink[3];
    uint32_t material[3] = {0u, 0u, 0u};
    float sizeOff[2] = {0.0f, 0.0f};   // images: size while not selectable
    float sizeFocus[2] = {0.0f, 0.0f}; // images: size while focused
    int32_t ttId = -1;
    std::vector<MenuTtInfo> texts;     // ListBox
    int32_t textIndex = 0;
    std::string text;
    float scroll = 0.0f;              // clipped texts: distance of the text from the left edge of its box
    const char* scrollText = nullptr; // text the scrolling started with
};

struct MenuPage
{
    uint32_t nameId = 0;
    std::string name;
    std::vector<MenuItem> items;
    float offX = 0.0f, offY = 0.0f;
    float alpha = 1.0f;

    MenuItem* Find(uint32_t itemId);
    MenuItem* Find(const char* itemName);
    const MenuItem* Find(const char* itemName) const;
    // Numbered items ("ITEM_ID_RACE_NAME", 3).
    MenuItem* Find(const char* itemName, int32_t number);
    void ShowGroup(const char* groupName, bool visible);
    void Show(const char* itemName, bool visible);
    // Picks the text of a ListBox by name (0x00613730). An unknown name hides the item (0x0046B620).
    bool SelectText(const char* itemName, const char* textName);
};

// Name of a page, item, group, material or text: the same CRC as every other name of the engine (0x00669160).
uint32_t MenuNameId(const char* name);
// Continues a name: MenuNameIdAppend(MenuNameId("HEAD"), "1") == MenuNameId("HEAD1").
uint32_t MenuNameIdAppend(uint32_t id, const char* text);

class MenuScript
{
public:
    // Notes where each page starts; the text itself is not kept.
    bool Open(const char* path);
    bool OpenMemory(const char* text, size_t size);
    bool valid() const { return !pages_.empty(); }
    size_t pageCount() const { return pages_.size(); }
    const char* pageName(size_t i) const { return i < pages_.size() ? pages_[i].name.c_str() : ""; }
    // Reads one page. Lines the interpreter does not know are counted in unknownLines().
    bool Load(const char* pageName, MenuPage* out);
    uint32_t unknownLines() const { return unknown_; }

private:
    struct Entry
    {
        std::string name;
        size_t offset = 0;
        size_t size = 0;
    };
    void Index(const char* text, size_t size, size_t base);
    std::string path_;
    std::string memory_;
    std::vector<Entry> pages_;
    uint32_t unknown_ = 0;
};

bool ParseMenuPage(const char* text, size_t size, MenuPage* out, uint32_t* unknownLines);

// ---------------------------------------------------------------------------------------------------------------------

// Capitals of UTF-8 text, the accented letters of Latin-1 too.
inline void MenuUpper(std::string& text)
{
    for (size_t i = 0u; i < text.size(); ++i)
    {
        const uint8_t c = static_cast<uint8_t>(text[i]);
        if (c >= 'a' && c <= 'z')
            text[i] = static_cast<char>(c - 0x20);
        else if (c == 0xC3u && i + 1u < text.size())
        {
            const uint8_t d = static_cast<uint8_t>(text[++i]);
            if (d >= 0xA0u && d <= 0xBEu && d != 0xB7u)
                text[i] = static_cast<char>(d - 0x20);
        }
    }
}

struct MenuGlyph
{
    uint32_t key = 0; // UTF-8 bytes packed big-endian
    uint32_t page = 0;
    float descent = 0.0f;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f; // texels
    // A letter the font lacks: its bare letter, and the accent cut from a letter that has it (texels, on page `page2`).
    float ax0 = 0.0f, ay0 = 0.0f, ax1 = 0.0f, ay1 = 0.0f, accentDescent = 0.0f;
    uint32_t page2 = 0u;
};

struct MenuFont
{
    std::vector<MenuGlyph> glyphs; // sorted by key
    float capHeight = 1.0f;        // height of the glyph U+00C9, the measure of every text size (0x00608CA0)
    void Set(std::vector<MenuGlyph>&& list);
    const MenuGlyph* Find(uint32_t key) const;
};

enum class MenuQuadSource : uint8_t
{
    Flat,
    Material,  // `id` = name of the material
    SmallFont, // `id` = page
    BigFont,
    PadSymbol, // `id` = MenuPadSymbol, uv 0..1 inside its cell
    Vita,      // the picture of the PS Vita on the controls page, uv 0..1 of it
};

// Buttons named in the texts (STR_MENU_VALID and so on). The original turns the names into glyphs of its small font: key
// caps in SMALL_FONT_PC, Xbox buttons in SMALL_FONT. The Vita's own buttons take their place.
enum class MenuPadSymbol : uint8_t
{
    Cross,
    Circle,
    Square,
    Triangle,
    L,
    R,
    Start,
    Select,
    StickUp,   // right stick up: L2 / R2 of the original (zoom)
    StickDown,
    Count,
};

struct MenuQuad
{
    MenuQuadSource source = MenuQuadSource::Flat;
    uint32_t id = 0;
    float x[4] = {}, y[4] = {}; // top left, top right, bottom right, bottom left
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f; // fonts: texels; materials: 0..1
    MenuColor color;
    // Texts: left and right edge before slant and turn, and the screen step of one pixel along the line (ScrollMenuQuads).
    float left = 0.0f, right = 0.0f, dirX = 1.0f, dirY = 0.0f;
};

struct MenuLayout
{
    // Clipped texts are built unscrolled and uncut at the sides, as the input of ScrollMenuQuads.
    bool scrollBase = false;
    // Screen in pixels. The 1280x720 design area is scaled to the width and centred in height (0x0049C0A0).
    float screenW = 1280.0f;
    float screenH = 720.0f;
    const MenuFont* small = nullptr;
    const MenuFont* big = nullptr;
    // Returns the UTF-8 text for a number of the text table, or nullptr.
    const char* (*text)(void* user, int32_t ttId) = nullptr;
    void* user = nullptr;
    // Part of the screen the original keeps free at each edge (0x0049BF90, setting 1 = 0.9).
    float safeArea = 0.9f;

    float MarginX() const { return 1280.0f * (1.0f - safeArea) * 0.5f; }
    float MarginY() const { return 720.0f * (1.0f - safeArea) * 0.5f; }
    float Scale() const { return screenW / 1280.0f; }
    float OffsetY() const { return (screenH - screenW * 0.5625f) * 0.5f; }
};

// Appends the quads of a page in drawing order.
void BuildMenuPage(const MenuLayout& layout, const MenuPage& page, std::vector<MenuQuad>* out);
void BuildMenuItem(const MenuLayout& layout, const MenuPage& page, const MenuItem& item, std::vector<MenuQuad>* out);

// The quads of a clipped text at its present scroll position, from quads built once with layout.scrollBase.
void ScrollMenuQuads(const MenuLayout& layout, const MenuPage& page, const MenuItem& item, const std::vector<MenuQuad>& base,
                     std::vector<MenuQuad>* out);
// Clipped texts run to the left with 32 design units a second and start again at the right edge (0x00614BB0).
void StepMenuPage(const MenuLayout& layout, MenuPage* page, float dt);

// Draws the pad symbols into `rgba` (kMenuPadCell x kMenuPadCell per symbol, side by side).
constexpr int32_t kMenuPadCell = 32;
void DrawMenuPadSymbols(uint8_t* rgba, int32_t strideTexels);

// The controls page: a PS Vita with a line from each control to its label. The picture covers kMenuVita* of the design
// space and is drawn at the screen's own resolution (0.75 texels a unit).
constexpr float kMenuVitaX = 320.0f, kMenuVitaY = 206.0f, kMenuVitaW = 640.0f, kMenuVitaH = 368.0f;
constexpr int32_t kMenuVitaTexelsW = 480, kMenuVitaTexelsH = 276;
struct MenuVitaLine
{
    const char* item; // the label of the original's page
    bool left;        // the label ends left of the picture, else it starts right of it
    float x[4], y[4]; // from the control to the label; a repeated last point ends the line
};
// The centres of Triangle, Square, Circle and Cross, and the size of the pad symbol drawn there.
constexpr float kMenuVitaFace[4][2] = {{859.0f, 321.0f}, {833.0f, 347.0f}, {885.0f, 347.0f}, {859.0f, 373.0f}};
constexpr float kMenuVitaFaceSize = 28.0f;
extern const MenuVitaLine kMenuVitaLines[11];
// L and START together: their two lines meet under the screen and end right of the label at this point.
constexpr float kMenuVitaPair[2] = {330.0f, 533.0f};
constexpr uint32_t kMenuVitaPairBit = 11u;
// `without`: bit per line of kMenuVitaLines that is left out (its button does nothing), and kMenuVitaPairBit
void DrawMenuVita(uint8_t* rgba, int32_t strideTexels, uint32_t without = 0u);

// Width of one line in font units (multiply by height / capHeight).
float MeasureMenuText(const MenuFont& font, const char* utf8);

} // namespace fuelgx
