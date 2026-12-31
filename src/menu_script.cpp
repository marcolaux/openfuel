#include "fuelgx/menu_script.h"

#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fuelgx
{

namespace
{

char LowerAscii(char c)
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 0x20) : c;
}

bool SameWord(const std::string& a, const char* b)
{
    size_t i = 0u;
    for (; i < a.size() && b[i]; ++i)
        if (LowerAscii(a[i]) != LowerAscii(b[i]))
            return false;
    return i == a.size() && !b[i];
}

// Words of one line. Quotes keep spaces together, // starts a comment.
void SplitLine(const char* p, const char* end, std::vector<std::string>* out)
{
    out->clear();
    while (p < end)
    {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r'))
            ++p;
        if (p >= end || (p + 1 < end && p[0] == '/' && p[1] == '/'))
            return;
        if (*p == '"')
        {
            const char* s = ++p;
            while (p < end && *p != '"')
                ++p;
            out->emplace_back(s, static_cast<size_t>(p - s));
            if (p < end)
                ++p;
            continue;
        }
        const char* s = p;
        while (p < end && *p != ' ' && *p != '\t' && *p != '\r')
            ++p;
        out->emplace_back(s, static_cast<size_t>(p - s));
    }
}

const char* LineEnd(const char* p, const char* end)
{
    const void* nl = std::memchr(p, '\n', static_cast<size_t>(end - p));
    return nl ? static_cast<const char*>(nl) : end;
}

struct Args
{
    const std::vector<std::string>& w;
    bool Has(size_t i) const { return i < w.size(); }
    float F(size_t i) const { return Has(i) ? static_cast<float>(std::atof(w[i].c_str())) : 0.0f; }
    int32_t I(size_t i) const { return Has(i) ? static_cast<int32_t>(std::atoi(w[i].c_str())) : 0; }
    bool B(size_t i) const { return F(i) != 0.0f; }
    const char* S(size_t i) const { return Has(i) ? w[i].c_str() : ""; }
    // A:R:G:B (0x0049BBA0)
    MenuColor C(size_t i) const
    {
        MenuColor c;
        float v[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        const char* p = S(i);
        for (int k = 0; k < 4 && *p; ++k)
        {
            char* next = nullptr;
            v[k] = std::strtof(p, &next);
            if (next == p)
                break;
            p = (*next == ':') ? next + 1 : next;
        }
        c.a = v[0] / 255.0f;
        c.r = v[1] / 255.0f;
        c.g = v[2] / 255.0f;
        c.b = v[3] / 255.0f;
        return c;
    }
};

void ReadBox(const Args& a, size_t first, MenuItem* it)
{
    it->x = a.F(first);
    it->y = a.F(first + 1u);
    it->w = a.F(first + 2u);
    it->h = a.F(first + 3u);
}

void ReadAnchors(const Args& a, size_t i, MenuItem* it)
{
    it->anchorH = static_cast<uint8_t>(a.I(i));
    it->anchorV = static_cast<uint8_t>(a.I(i + 1u));
}

// Columns of the text items from the text number on.
void ReadTextTail(const Args& a, size_t i, MenuItem* it)
{
    it->selectable = a.B(i);
    it->visible = a.B(i + 1u);
    it->wrap = a.B(i + 2u);
    it->style = a.I(i + 3u);
    it->clip = a.B(i + 4u);
    it->upper = a.B(i + 5u);
    it->effect = a.F(i + 6u);
    ReadAnchors(a, i + 7u, it);
}

} // namespace

uint32_t MenuNameId(const char* name)
{
    return MenuNameIdAppend(0u, name);
}

uint32_t MenuNameIdAppend(uint32_t crc, const char* name)
{
    static uint32_t table[256];
    static bool ready = false;
    if (!ready)
    {
        for (uint32_t i = 0u; i < 256u; ++i)
        {
            uint32_t c = i << 24;
            for (int b = 0; b < 8; ++b)
                c = (c & 0x80000000u) ? ((c << 1) ^ 0x04C11DB7u) : (c << 1);
            table[i] = c;
        }
        ready = true;
    }
    for (; name && *name; ++name)
        crc = (crc >> 8) ^ table[(static_cast<uint8_t>(LowerAscii(*name)) ^ crc) & 0xFFu];
    return crc;
}

MenuItem* MenuPage::Find(uint32_t itemId)
{
    for (MenuItem& it : items)
        if (it.nameId == itemId)
            return &it;
    return nullptr;
}

MenuItem* MenuPage::Find(const char* itemName)
{
    return Find(MenuNameId(itemName));
}

const MenuItem* MenuPage::Find(const char* itemName) const
{
    return const_cast<MenuPage*>(this)->Find(itemName);
}

MenuItem* MenuPage::Find(const char* itemName, int32_t number)
{
    char full[96];
    std::snprintf(full, sizeof(full), "%s%d", itemName, static_cast<int>(number));
    return Find(full);
}

void MenuPage::ShowGroup(const char* groupName, bool visible)
{
    const uint32_t id = MenuNameId(groupName);
    for (MenuItem& it : items)
        if (it.groupId == id)
            it.visible = visible;
}

void MenuPage::Show(const char* itemName, bool visible)
{
    if (MenuItem* it = Find(itemName))
        it->visible = visible;
}

bool MenuPage::SelectText(const char* itemName, const char* textName)
{
    MenuItem* it = Find(itemName);
    if (!it)
        return false;
    const uint32_t id = MenuNameId(textName);
    for (size_t i = 0u; i < it->texts.size(); ++i)
    {
        if (it->texts[i].nameId == id)
        {
            it->textIndex = static_cast<int32_t>(i);
            it->visible = true;
            return true;
        }
    }
    it->visible = false;
    return false;
}

bool ParseMenuPage(const char* text, size_t size, MenuPage* out, uint32_t* unknownLines)
{
    if (!text || !out)
        return false;
    *out = MenuPage();
    std::vector<std::string> words;
    const char* p = text;
    const char* end = text + size;
    while (p < end)
    {
        const char* e = LineEnd(p, end);
        SplitLine(p, e, &words);
        p = e + 1;
        if (words.empty())
            continue;
        const Args a{words};
        const std::string& cmd = words[0];
        if (SameWord(cmd, "CreatePage"))
        {
            out->name = a.S(1);
            out->nameId = MenuNameId(a.S(1));
            continue;
        }
        if (SameWord(cmd, "SetStartPageMenuItem") || SameWord(cmd, "DisableConsole") ||
            SameWord(cmd, "EnableConsole") || SameWord(cmd, "EndOfParsingTSC"))
            continue;
        if (SameWord(cmd, "AddTTInfos"))
        {
            if (MenuItem* it = out->Find(a.S(2)))
                it->texts.push_back({MenuNameId(a.S(3)), a.I(4)});
            continue;
        }
        if (SameWord(cmd, "SetStartTTInfosIndex"))
        {
            if (MenuItem* it = out->Find(a.S(2)))
                it->textIndex = a.I(3);
            continue;
        }

        MenuItem it;
        it.nameId = MenuNameId(a.S(2));
        it.groupId = MenuNameId(a.S(3));
        if (SameWord(cmd, "AddMenuItemFillRect")) // 0x0049C800
        {
            it.kind = MenuItemKind::FillRect;
            ReadBox(a, 4u, &it);
            it.alignH = a.F(8);
            it.alignV = a.F(9);
            it.fill[0] = a.C(10);
            it.fill[1] = a.C(11);
            it.fill[2] = a.C(12);
            it.selectable = a.B(13);
            it.visible = a.B(14);
            ReadAnchors(a, 15u, &it);
        }
        else if (SameWord(cmd, "AddMenuItemImage")) // 0x0049CA30
        {
            it.kind = MenuItemKind::Image;
            it.material[1] = MenuNameId(a.S(4));
            it.material[0] = MenuNameId(a.S(5));
            ReadBox(a, 6u, &it);
            it.alignH = a.F(10);
            it.alignV = a.F(11);
            it.fill[0] = a.C(12);
            it.fill[1] = a.C(13);
            it.fill[2] = a.C(14);
            it.selectable = a.B(15);
            it.visible = a.B(16);
            ReadAnchors(a, 17u, &it);
            it.material[2] = a.Has(19) ? MenuNameId(a.S(19)) : it.material[1];
        }
        else if (SameWord(cmd, "AddMenuItemLabelTT") || SameWord(cmd, "AddMenuItemLabelDyn")) // 0x0049CD60, 0x0049D170
        {
            it.kind = MenuItemKind::Label;
            ReadBox(a, 4u, &it);
            it.alignH = a.F(8);
            it.alignV = a.F(9);
            it.rotation = a.F(10);
            it.fill[0] = a.C(11);
            it.fill[1] = it.fill[2] = a.C(12);
            it.ink[0] = a.C(13);
            it.ink[1] = it.ink[2] = a.C(14);
            it.ttId = a.I(15);
            ReadTextTail(a, 16u, &it);
        }
        else if (SameWord(cmd, "AddMenuItemButtonTT") || SameWord(cmd, "AddMenuItemButtonDyn") || // 0x0049D540, 0x0049D970
                 SameWord(cmd, "AddMenuItemListBoxTT"))                                           // 0x0049DDA0
        {
            const bool list = SameWord(cmd, "AddMenuItemListBoxTT");
            it.kind = list ? MenuItemKind::ListBox : MenuItemKind::Button;
            ReadBox(a, 4u, &it);
            it.alignH = a.F(8);
            it.alignV = a.F(9);
            it.rotation = a.F(10);
            for (size_t k = 0u; k < 3u; ++k)
            {
                it.fill[k] = a.C(11u + k);
                it.ink[k] = a.C(14u + k);
            }
            if (!list)
                it.ttId = a.I(17);
            ReadTextTail(a, list ? 17u : 18u, &it);
        }
        else
        {
            if (unknownLines)
                ++*unknownLines;
            continue;
        }
        it.sizeOff[0] = it.w;
        it.sizeOff[1] = it.h;
        it.sizeFocus[0] = it.w * 1.3f; // 0x0049CC0B
        it.sizeFocus[1] = it.h * 1.3f;
        out->items.push_back(std::move(it));
    }
    return out->nameId != 0u;
}

void MenuScript::Index(const char* text, size_t size, size_t base)
{
    pages_.clear();
    const char* p = text;
    const char* end = text + size;
    std::vector<std::string> words;
    while (p < end)
    {
        const char* e = LineEnd(p, end);
        const char* s = p;
        while (s < e && (*s == ' ' || *s == '\t'))
            ++s;
        if (e - s > 10 && LowerAscii(s[0]) == 'c' && LowerAscii(s[6]) == 'p')
        {
            SplitLine(s, e, &words);
            if (words.size() >= 2u && SameWord(words[0], "CreatePage"))
            {
                const size_t at = base + static_cast<size_t>(p - text);
                if (!pages_.empty())
                    pages_.back().size = at - pages_.back().offset;
                pages_.push_back({words[1], at, 0u});
            }
        }
        p = e + 1;
    }
    if (!pages_.empty())
        pages_.back().size = base + size - pages_.back().offset;
}

bool MenuScript::OpenMemory(const char* text, size_t size)
{
    path_.clear();
    memory_.assign(text ? text : "", text ? size : 0u);
    unknown_ = 0u;
    Index(memory_.data(), memory_.size(), 0u);
    return valid();
}

bool MenuScript::Open(const char* path)
{
    pages_.clear();
    memory_.clear();
    unknown_ = 0u;
    path_ = path ? path : "";
    std::FILE* f = std::fopen(path_.c_str(), "rb");
    if (!f)
        return false;
    std::string all;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n > 0)
    {
        all.resize(static_cast<size_t>(n));
        all.resize(std::fread(&all[0], 1u, all.size(), f));
    }
    std::fclose(f);
    Index(all.data(), all.size(), 0u);
    return valid();
}

bool MenuScript::Load(const char* pageName, MenuPage* out)
{
    for (const Entry& e : pages_)
    {
        if (!SameWord(e.name, pageName))
            continue;
        if (path_.empty())
            return ParseMenuPage(memory_.data() + e.offset, e.size, out, &unknown_);
        std::FILE* f = std::fopen(path_.c_str(), "rb");
        if (!f)
            return false;
        std::string part(e.size, '\0');
        std::fseek(f, static_cast<long>(e.offset), SEEK_SET);
        part.resize(std::fread(&part[0], 1u, part.size(), f));
        std::fclose(f);
        return ParseMenuPage(part.data(), part.size(), out, &unknown_);
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------------------------------------------------

namespace
{

constexpr uint32_t kKeySquare = 0xC2B2u;  // U+00B2: drawn as a space
constexpr uint32_t kKeySection = 0xC2A7u; // U+00A7 + three digits: size factor
constexpr uint32_t kKeyCapE = 0xC389u;    // U+00C9

constexpr uint32_t kKeyPad = 0xF0000000u; // | MenuPadSymbol

struct PadName
{
    const char* name;
    MenuPadSymbol symbol;
};
// Order of the pad buttons as on the consoles of the original: accept, back, third, fourth button.
constexpr PadName kPadNames[] = {
    {"MENU_VALID", MenuPadSymbol::Cross},     {"MENU_VALI2", MenuPadSymbol::Triangle},
    {"MENU_BACK", MenuPadSymbol::Circle},     {"MENU_CANCEL", MenuPadSymbol::Square},
    {"MENU_L1", MenuPadSymbol::L},            {"MENU_R1", MenuPadSymbol::R},
    {"MENU_L2", MenuPadSymbol::StickDown},    {"MENU_R2", MenuPadSymbol::StickUp},
    {"MENU_START", MenuPadSymbol::Start},     {"MENU_SELECT", MenuPadSymbol::Select},
    {"RESPAWN", MenuPadSymbol::Triangle}, // the tutorial text; the button that puts the vehicle back
};

MenuGlyph PadGlyph(const MenuFont& f, uint32_t key)
{
    MenuGlyph g;
    g.key = key;
    g.page = key & 0xFFu;
    const float size = f.capHeight * 0.9f;
    g.descent = f.capHeight * 0.1f;
    g.x1 = size;
    g.y1 = size;
    return g;
}

// Colour mark `^rgb` (0x0043D3C0): digits are ninths, letters twenty-sixths; ^000 goes back to the text's own colour.
struct ColorMarks
{
    MenuColor own, now;
    void Set(const char* rgb)
    {
        now = own;
        if (std::memcmp(rgb, "000", 3) == 0)
            return;
        const auto part = [](char c) {
            return c >= '0' && c <= '9' ? static_cast<float>(c - '0') / 9.0f
                                        : (c >= 'A' && c <= 'Z' ? static_cast<float>(c - 'A') / 26.0f : 1.0f);
        };
        now.r = part(rgb[0]), now.g = part(rgb[1]), now.b = part(rgb[2]);
    }
};

// Next character as in 0x00696ED0: UTF-8 bytes packed big-endian. Tags are skipped; 0 = end of text.
uint32_t NextKey(const char** p, const char* end, ColorMarks* marks = nullptr)
{
    while (*p < end)
    {
        const uint8_t c = static_cast<uint8_t>(**p);
        if (c == 'S' && end - *p > 8 && std::memcmp(*p, "STR_", 4) == 0)
        {
            for (const PadName& name : kPadNames)
            {
                const size_t len = std::strlen(name.name);
                if (static_cast<size_t>(end - *p) >= 4u + len && std::memcmp(*p + 4, name.name, len) == 0)
                {
                    *p += 4u + len;
                    return kKeyPad | static_cast<uint32_t>(name.symbol);
                }
            }
        }
        size_t n = 1u;
        if ((c & 0xE0u) == 0xC0u)
            n = 2u;
        else if ((c & 0xF0u) == 0xE0u)
            n = 3u;
        else if ((c & 0xF8u) == 0xF0u)
            n = 4u;
        n = std::min(n, static_cast<size_t>(end - *p));
        uint32_t key = 0u;
        for (size_t i = 0u; i < n; ++i)
            key = (key << 8) | static_cast<uint8_t>((*p)[i]);
        *p += n;
        size_t tag = 0u;
        if (key == '^' || key == kKeySection)
        {
            tag = 3u;
            if (marks && key == '^' && end - *p >= 3)
                marks->Set(*p);
        }
        else if (key != '~' && key != '|')
            return key;
        *p += std::min(tag, static_cast<size_t>(end - *p));
    }
    return 0u;
}

float SpaceWidth(const MenuFont& f)
{
    const MenuGlyph* g = f.Find(' ');
    return g ? g->x1 - g->x0 : f.capHeight * 0.3f;
}

float Advance(const MenuFont& f, uint32_t key)
{
    if (key == ' ' || key == kKeySquare)
        return SpaceWidth(f);
    if ((key & 0xFF000000u) == kKeyPad)
        return PadGlyph(f, key).x1;
    const MenuGlyph* g = f.Find(key);
    return g ? g->x1 - g->x0 : 0.0f;
}

float Width(const MenuFont& f, const char* p, const char* end)
{
    float w = 0.0f;
    while (const uint32_t key = NextKey(&p, end))
        w += Advance(f, key);
    return w;
}

// Highest and lowest texel row of a line (0x00697730).
void Rows(const MenuFont& f, const char* p, const char* end, float* top, float* bottom)
{
    *top = 1024.0f;
    *bottom = 0.0f;
    while (const uint32_t key = NextKey(&p, end))
    {
        const MenuGlyph* g = (key == ' ' || key == kKeySquare) ? nullptr : f.Find(key);
        if (!g)
            continue;
        *top = std::min(*top, g->descent);
        *bottom = std::max(*bottom, g->descent + g->y1 - g->y0);
    }
    if (*bottom <= *top)
    {
        *top = 0.0f;
        *bottom = f.capHeight;
    }
}

struct TextRun
{
    const MenuFont* font;
    MenuQuadSource source;
    float scale;
    float skew;
    float sinR, cosR;
    float pivotX, pivotY;
    bool clip;
    float cx0, cy0, cx1, cy1;
    float narrow = 1.0f; // of the width of every letter
    bool marks = false;
    bool ownColors = false; // button symbols untinted
};

// `outline`: one of the four copies behind the letters. Button symbols are left out of those.
void EmitLine(const TextRun& run, const char* p, const char* end, float x, float y, float midY, const MenuColor& color,
              std::vector<MenuQuad>* out, bool outline = false)
{
    ColorMarks marks = {color, color};
    while (const uint32_t key = NextKey(&p, end, run.marks ? &marks : nullptr))
    {
        const float adv = Advance(*run.font, key) * run.scale * run.narrow;
        MenuGlyph padGlyph;
        const MenuGlyph* g = (key == ' ' || key == kKeySquare) ? nullptr : run.font->Find(key);
        const bool pad = (key & 0xFF000000u) == kKeyPad;
        if (pad)
        {
            padGlyph = PadGlyph(*run.font, key);
            g = &padGlyph;
        }
        if (g && !(pad && outline))
        {
            float x0 = x, x1 = x + adv;
            float y0 = y + g->descent * run.scale, y1 = y0 + (g->y1 - g->y0) * run.scale;
            float u0 = g->x0, u1 = g->x1, v0 = g->y0, v1 = g->y1;
            bool draw = true;
            if (run.clip)
            {
                const float nx0 = std::max(x0, run.cx0), nx1 = std::min(x1, run.cx1);
                const float ny0 = std::max(y0, run.cy0), ny1 = std::min(y1, run.cy1);
                draw = nx1 > nx0 && ny1 > ny0;
                if (draw)
                {
                    const float su = (u1 - u0) / (x1 - x0), sv = (v1 - v0) / (y1 - y0);
                    u1 = u0 + (nx1 - x0) * su;
                    u0 += (nx0 - x0) * su;
                    v1 = v0 + (ny1 - y0) * sv;
                    v0 += (ny0 - y0) * sv;
                    x0 = nx0, x1 = nx1, y0 = ny0, y1 = ny1;
                }
            }
            if (draw)
            {
                MenuQuad q;
                q.source = run.source;
                q.id = g->page;
                q.u0 = u0, q.v0 = v0, q.u1 = u1, q.v1 = v1;
                if (pad)
                {
                    q.source = MenuQuadSource::PadSymbol;
                    q.u0 /= g->x1, q.u1 /= g->x1, q.v0 /= g->y1, q.v1 /= g->y1;
                }
                q.color = marks.now;
                // A button keeps its colours under any text colour (dark letters made it a black disc).
                if (pad && run.ownColors)
                    q.color.r = q.color.g = q.color.b = 1.0f;
                q.left = x0, q.right = x1;
                q.dirX = run.cosR, q.dirY = run.sinR;
                const float px[4] = {x0, x1, x1, x0}, py[4] = {y0, y0, y1, y1};
                for (int k = 0; k < 4; ++k)
                {
                    const float sx = px[k] + run.skew * (py[k] - midY) - run.pivotX;
                    const float sy = py[k] - run.pivotY;
                    q.x[k] = run.pivotX + sx * run.cosR - sy * run.sinR;
                    q.y[k] = run.pivotY + sx * run.sinR + sy * run.cosR;
                }
                out->push_back(q);
                if (!pad && !run.clip && g->ay1 > g->ay0) // the composed accent, a second quad over the letter
                {
                    const float w = (g->ax1 - g->ax0) * run.scale * run.narrow;
                    const float ax = x + 0.5f * (adv - w), ay = y + g->accentDescent * run.scale;
                    const float ah = (g->ay1 - g->ay0) * run.scale;
                    q.id = g->page2;
                    q.u0 = g->ax0, q.v0 = g->ay0, q.u1 = g->ax1, q.v1 = g->ay1;
                    q.left = ax, q.right = ax + w;
                    const float qx[4] = {ax, ax + w, ax + w, ax}, qy[4] = {ay, ay, ay + ah, ay + ah};
                    for (int k = 0; k < 4; ++k)
                    {
                        const float sx = qx[k] + run.skew * (qy[k] - midY) - run.pivotX;
                        const float sy = qy[k] - run.pivotY;
                        q.x[k] = run.pivotX + sx * run.cosR - sy * run.sinR;
                        q.y[k] = run.pivotY + sx * run.sinR + sy * run.cosR;
                    }
                    out->push_back(q);
                }
            }
        }
        x += adv;
    }
}

float AnchorX(const MenuLayout& l, const MenuItem& it)
{
    return it.anchorH == 1u ? l.MarginX() : (it.anchorH == 2u ? -l.MarginX() : 0.0f);
}

float AnchorY(const MenuLayout& l, const MenuItem& it)
{
    // 1 top, 2 bottom of the 16:9 area; 3 and 4 the same edges of the whole screen (0x0049C0A0).
    const float bar = l.OffsetY() / l.Scale();
    switch (it.anchorV)
    {
    case 1u: return l.MarginY();
    case 2u: return -l.MarginY();
    case 3u: return l.MarginY() - bar;
    case 4u: return bar - l.MarginY();
    default: return 0.0f;
    }
}

// End of the line that starts at `p`: word wrap at `maxW` font units (0x006153E0). `next` = start of the next line.
const char* WrapLine(const MenuFont& f, const char* p, const char* end, float maxW, const char** next)
{
    const char* lastBreak = nullptr;
    float w = 0.0f;
    const char* c = p;
    while (c < end)
    {
        const char at = *c;
        const char* before = c;
        if (at == '|')
        {
            *next = c + 1;
            return c;
        }
        if (at == '~')
        {
            lastBreak = c;
            ++c;
            continue;
        }
        const uint32_t key = NextKey(&c, end);
        if (!key)
            break;
        if (key == ' ')
            lastBreak = before;
        w += Advance(f, key);
        if (w > maxW && before > p)
        {
            if (!lastBreak || lastBreak == p)
                lastBreak = before;
            const char* n = lastBreak;
            while (n < end && (*n == ' ' || *n == '~'))
                ++n;
            *next = n;
            return lastBreak;
        }
    }
    *next = end;
    return end;
}

const char* ItemText(const MenuLayout& l, const MenuItem& it)
{
    if (it.hasText)
        return it.text.c_str();
    int32_t tt = it.ttId;
    if (it.kind == MenuItemKind::ListBox)
        tt = (it.textIndex >= 0 && static_cast<size_t>(it.textIndex) < it.texts.size())
                 ? it.texts[static_cast<size_t>(it.textIndex)].ttId
                 : -1;
    return (tt >= 0 && l.text) ? l.text(l.user, tt) : nullptr;
}

void BuildText(const MenuLayout& l, const MenuPage& page, const MenuItem& it, std::vector<MenuQuad>* out)
{
    const char* text = ItemText(l, it);
    const bool big = (it.style & 1) != 0;
    const MenuFont* font = big ? l.big : l.small;
    if (!text || !*text || !font || font->glyphs.empty())
        return;
    const int set = it.focused ? 2 : (it.selectable ? 1 : 0);
    MenuColor ink = it.ink[set], back = it.fill[set];
    const float alpha = page.alpha * it.alpha;
    ink.a *= alpha;
    back.a *= alpha;

    const float s = l.Scale();
    // A focused button is drawn 1.2 times as large (original +0x11C/+0x120).
    const float grow = (it.focused && it.kind != MenuItemKind::Label) ? 1.2f : 1.0f;
    const float boxW = it.w * s, boxH = it.h * s * grow;
    const float boxX = (it.x + it.offX + page.offX + AnchorX(l, it)) * s;
    // The box grows about its anchor line: the bottom edge for alignV 2.
    const float boxY = (it.y + it.offY + page.offY + AnchorY(l, it)) * s + l.OffsetY() - (grow - 1.0f) * it.h * s * it.alignV * 0.5f;

    TextRun run;
    run.font = font;
    run.source = big ? MenuQuadSource::BigFont : MenuQuadSource::SmallFont;
    run.scale = boxH / font->capHeight;
    const int effect = it.style >> 1; // 1 shadow, 2 outline, 3 plain italic, 4 shadow italic, 5 outline italic
    run.skew = effect >= 3 ? -0.2f : 0.0f;
    const bool shadow = effect == 1 || effect == 4;
    const bool outline = effect == 2 || effect == 5;
    const float rad = it.rotation * 0.0174533f;
    run.sinR = std::sin(rad);
    run.cosR = std::cos(rad);
    run.clip = it.clip;
    const bool base = l.scrollBase && it.clip;
    run.cx0 = base ? -1e9f : boxX, run.cx1 = base ? 1e9f : boxX + boxW;
    run.cy0 = boxY - boxH * 0.25f, run.cy1 = boxY + boxH * 1.25f;
    const float width = it.effect * s;

    struct Line
    {
        const char *p, *e;
    };
    const char* end = text + std::strlen(text);
    const char* p = text;
    const float lineH = boxH;
    int count = 0;
    while (p < end && count < 64)
    {
        const char* next = end;
        const char* e = it.wrap ? WrapLine(*font, p, end, boxW / run.scale, &next) : end;
        float tw = Width(*font, p, e) * run.scale;
        run.narrow = it.squeeze && tw > boxW && tw > 0.0f ? boxW / tw : 1.0f;
        tw *= run.narrow;
        float top = 0.0f, bottom = 0.0f;
        Rows(*font, p, e, &top, &bottom);
        const float x = it.clip ? boxX + (base ? 0.0f : it.scroll * s) : boxX + (boxW - tw) * it.alignH * 0.5f;
        const float y = boxY + static_cast<float>(count) * lineH;
        const float midY = y + (top + bottom) * 0.5f * run.scale;
        run.pivotX = boxX + boxW * it.alignH * 0.5f; // turned about the anchor, not about the middle of the text
        run.pivotY = midY;
        run.ownColors = false;
        if (outline && back.a > 1e-6f)
        {
            for (int k = 0; k < 4; ++k)
            {
                const float dx = (k & 1) ? width : -width, dy = (k & 2) ? width : -width;
                TextRun shifted = run;
                shifted.pivotX += dx;
                shifted.pivotY += dy;
                EmitLine(shifted, p, e, x + dx, y + dy, midY + dy, back, out, true);
            }
        }
        else if (shadow && back.a > 1e-6f)
        {
            TextRun shifted = run;
            shifted.pivotX += width;
            shifted.pivotY += width;
            EmitLine(shifted, p, e, x + width, y + width, midY + width, back, out);
        }
        run.marks = it.colorMarks;
        run.ownColors = true; // the shadow before it stays tinted
        if (ink.a > 1e-6f)
            EmitLine(run, p, e, x, y, midY, ink, out);
        p = next;
        ++count;
    }
}

} // namespace

void MenuFont::Set(std::vector<MenuGlyph>&& list)
{
    glyphs = std::move(list);
    const auto order = [](const MenuGlyph& a, const MenuGlyph& b) { return a.key < b.key; };
    std::sort(glyphs.begin(), glyphs.end(), order);
    // The languages need letters some fonts of the game lack (Italian i and o with grave in the big one, a few capitals).
    // Such a letter is the bare one with the accent cut from a letter of the same font that has it: the part of that
    // letter which stands above its own bare one. The lower i loses its dot first.
    static const char kBare[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";
    // The accent of U+00C0 + i: g grave, a acute, c circumflex, d diaeresis, t tilde, . none
    static const char kMark[] = "gacdtd..gacdgacd.tgacdt..gacda..gacdtd..gacdgacd.tgacdt..gacda.d";
    std::vector<MenuGlyph> more;
    const auto latin = [](uint32_t cp) { return cp < 0x80u ? cp : 0xC380u + (cp - 0xC0u); };
    const auto accent = [this, &latin](MenuGlyph* g, char mark, bool capital) {
        const uint32_t donors[5][2][2] = {// {accented, bare}, the preferred first
                                          {{0xC8u, 'E'}, {0xC0u, 'A'}}, {{0xC9u, 'E'}, {0xC1u, 'A'}},
                                          {{0xCAu, 'E'}, {0xC2u, 'A'}}, {{0xCBu, 'E'}, {0xDCu, 'U'}},
                                          {{0xD1u, 'N'}, {0xC3u, 'A'}}};
        const char* marks = "gacdt";
        for (int m = 0; m < 5; ++m)
        {
            if (marks[m] != mark)
                continue;
            for (const auto& donor : donors[m])
            {
                const uint32_t lower = capital ? 0u : 32u;
                const MenuGlyph* with = Find(latin(donor[0] + lower));
                const MenuGlyph* bare = Find(latin(donor[1] + lower));
                if (!with || !bare)
                    continue;
                const float above = (with->y1 - with->y0) - (bare->y1 - bare->y0);
                if (above <= 0.0f)
                    continue;
                g->ax0 = with->x0, g->ax1 = with->x1, g->ay0 = with->y0, g->ay1 = with->y0 + above;
                g->accentDescent = with->descent;
                g->page2 = with->page;
                return;
            }
        }
    };
    const auto borrow = [this, &more, &accent](uint32_t key, uint32_t from, char mark, bool capital) {
        if (Find(key))
            return;
        const MenuGlyph* g = Find(from);
        if (!g)
            return;
        MenuGlyph copy = *g;
        copy.key = key;
        if (from == 'i' && mark != '.')
            if (const MenuGlyph* x = Find('u')) // without the dot: as tall as a letter without one
            {
                const float dot = (copy.y1 - copy.y0) - (x->y1 - x->y0);
                if (dot > 0.0f)
                    copy.y0 += dot, copy.descent += dot;
            }
        accent(&copy, mark, capital);
        more.push_back(copy);
    };
    for (uint32_t i = 0u; i < 64u; ++i)
        borrow(0xC380u + i, static_cast<uint8_t>(kBare[i]), kMark[i], i < 32u);
    borrow(0xC2B0u, 'o', '.', false);
    glyphs.insert(glyphs.end(), more.begin(), more.end());
    std::sort(glyphs.begin(), glyphs.end(), order);
    const MenuGlyph* e = Find(kKeyCapE);
    if (!e)
        e = Find('E');
    capHeight = (e && e->y1 > e->y0) ? e->y1 - e->y0 : 1.0f;
}

const MenuGlyph* MenuFont::Find(uint32_t key) const
{
    const auto it = std::lower_bound(glyphs.begin(), glyphs.end(), key,
                                     [](const MenuGlyph& g, uint32_t k) { return g.key < k; });
    return (it != glyphs.end() && it->key == key) ? &*it : nullptr;
}

// Round dark buttons with the four symbols, light keys for L and R, in the manner of the original's pad glyphs.
void DrawMenuPadSymbols(uint8_t* rgba, int32_t strideTexels)
{
    struct P
    {
        float x, y;
    };
    const auto seg = [](P p, P a, P b) {
        const float vx = b.x - a.x, vy = b.y - a.y, wx = p.x - a.x, wy = p.y - a.y;
        const float len = vx * vx + vy * vy;
        const float t = len > 0.0f ? std::min(1.0f, std::max(0.0f, (wx * vx + wy * vy) / len)) : 0.0f;
        const float dx = wx - vx * t, dy = wy - vy * t;
        return std::sqrt(dx * dx + dy * dy);
    };
    const auto cover = [](float d) { return std::min(1.0f, std::max(0.0f, 0.5f - d)); };
    for (int32_t s = 0; s < static_cast<int32_t>(MenuPadSymbol::Count); ++s)
    {
        const MenuPadSymbol sym = static_cast<MenuPadSymbol>(s);
        for (int32_t y = 0; y < kMenuPadCell; ++y)
        {
            for (int32_t x = 0; x < kMenuPadCell; ++x)
            {
                const P p = {static_cast<float>(x) - 15.5f, static_cast<float>(y) - 15.5f};
                const float r = std::sqrt(p.x * p.x + p.y * p.y);
                float body = 0.0f, ink = 0.0f;
                float base = 0.16f + 0.10f * (-p.y / 16.0f);
                float c[3] = {0.95f, 0.95f, 0.95f};
                switch (sym)
                {
                case MenuPadSymbol::Cross:
                    ink = cover(std::min(seg(p, {-5.0f, -5.0f}, {5.0f, 5.0f}), seg(p, {-5.0f, 5.0f}, {5.0f, -5.0f})) - 1.5f);
                    c[0] = 0.55f, c[1] = 0.70f, c[2] = 0.95f;
                    break;
                case MenuPadSymbol::Circle:
                    ink = cover(std::fabs(r - 6.2f) - 1.4f);
                    c[0] = 0.95f, c[1] = 0.42f, c[2] = 0.40f;
                    break;
                case MenuPadSymbol::Square:
                    ink = cover(std::fabs(std::max(std::fabs(p.x), std::fabs(p.y)) - 5.6f) - 1.3f);
                    c[0] = 0.92f, c[1] = 0.58f, c[2] = 0.80f;
                    break;
                case MenuPadSymbol::Triangle:
                    ink = cover(std::min({seg(p, {0.0f, -7.2f}, {6.6f, 4.4f}), seg(p, {6.6f, 4.4f}, {-6.6f, 4.4f}),
                                          seg(p, {-6.6f, 4.4f}, {0.0f, -7.2f})}) - 1.4f);
                    c[0] = 0.42f, c[1] = 0.85f, c[2] = 0.70f;
                    break;
                case MenuPadSymbol::StickUp:
                case MenuPadSymbol::StickDown:
                {
                    const float dir = sym == MenuPadSymbol::StickUp ? 1.0f : -1.0f;
                    const P q = {p.x, p.y * dir};
                    ink = cover(std::min(seg(q, {-4.5f, 0.0f}, {0.0f, -5.0f}), seg(q, {0.0f, -5.0f}, {4.5f, 0.0f})) - 1.5f);
                    ink = std::max(ink, cover(seg(q, {0.0f, -4.0f}, {0.0f, 6.5f}) - 1.3f));
                    break;
                }
                case MenuPadSymbol::Start:
                case MenuPadSymbol::Select:
                {
                    const float dir = sym == MenuPadSymbol::Start ? 1.0f : -1.0f;
                    const P q = {p.x * dir, p.y};
                    ink = cover(std::max(std::fabs(q.y) - (5.5f - (q.x + 4.0f) * 0.55f), -4.5f - q.x));
                    break;
                }
                default:
                {
                    base = 0.82f + 0.12f * (-p.y / 10.0f);
                    c[0] = c[1] = c[2] = 0.08f;
                    float d = seg(p, {-3.6f, -6.0f}, {-3.6f, 6.0f});
                    if (sym == MenuPadSymbol::L)
                        d = std::min(d, seg(p, {-3.6f, 6.0f}, {4.2f, 6.0f}));
                    else
                    {
                        d = std::min({d, seg(p, {-3.6f, -6.0f}, {1.6f, -6.0f}), seg(p, {-3.6f, 0.2f}, {1.6f, 0.2f}),
                                      seg(p, {0.0f, 0.2f}, {4.4f, 6.0f})});
                        if (p.x > 1.0f)
                            d = std::min(d, std::fabs(std::sqrt((p.x - 1.4f) * (p.x - 1.4f) + (p.y + 2.9f) * (p.y + 2.9f)) - 3.1f));
                    }
                    ink = cover(d - 1.5f);
                    const float bx = std::max(0.0f, std::fabs(p.x) - 10.5f), by = std::max(0.0f, std::fabs(p.y) - 7.0f);
                    body = cover(std::sqrt(bx * bx + by * by) - 4.0f);
                    break;
                }
                }
                if (sym != MenuPadSymbol::L && sym != MenuPadSymbol::R)
                    body = cover(r - 14.8f);
                uint8_t* o = rgba + (static_cast<size_t>(y) * static_cast<size_t>(strideTexels) +
                                     static_cast<size_t>(s * kMenuPadCell + x)) * 4u;
                for (int k = 0; k < 3; ++k)
                    o[k] = static_cast<uint8_t>(255.0f * std::min(1.0f, base + (c[k] - base) * ink) + 0.5f);
                o[3] = static_cast<uint8_t>(255.0f * body + 0.5f);
            }
        }
    }
}

const MenuVitaLine kMenuVitaLines[11] = {
    {"ITEM_ID_LEFT_FRONT", true, {442, 442, 330, 330}, {263, 235, 235, 235}},
    {"ITEM_ID_PAD", true, {396, 330, 330, 330}, {347, 347, 347, 347}},
    {"ITEM_ID_LEFT_ANALOGIC_STICK", true, {408, 330, 330, 330}, {431, 431, 431, 431}},
    {"ITEM_ID_RIGHT_FRONT", false, {838, 838, 950, 950}, {263, 235, 235, 235}},
    {"ITEM_ID_TRIANGLE", false, {872, 900, 924, 950}, {321, 321, 298, 298}},
    {"ITEM_ID_ROUND", false, {898, 908, 920, 950}, {347, 347, 335, 335}},
    {"ITEM_ID_CROSS", false, {872, 950, 950, 950}, {372, 372, 372, 372}},
    {"ITEM_ID_SQUARE", false, {833, 833, 950, 950}, {359, 401, 401, 401}}, // between Cross and the right stick
    {"ITEM_ID_RIGHT_ANALOGIC_STICK", false, {872, 904, 920, 950}, {431, 431, 446, 446}},
    {"ITEM_ID_PRESS_START", false, {880, 906, 916, 950}, {482, 482, 486, 486}},
    {"ITEM_ID_SELECT", false, {834, 834, 848, 950}, {490, 520, 533, 533}},
};

// Own line drawing from signed distances, in design units: a white body with rounded ends, the screen, d-pad and sticks,
// START and SELECT under the right stick, L and R on the top corners. The four symbols are drawn over it. Made when the
// page opens, on the console: each shape only where its box is.
void DrawMenuVita(uint8_t* rgba, int32_t strideTexels, uint32_t without)
{
    constexpr float kUnit = kMenuVitaW / static_cast<float>(kMenuVitaTexelsW); // design units a texel
    constexpr float kLine = 1.5f, kDot = 3.5f;                                 // half a line's width, the dot at its start
    const auto box = [](float px, float py, float cx, float cy, float hw, float hh, float r) {
        const float qx = std::fabs(px - cx) - hw + r, qy = std::fabs(py - cy) - hh + r;
        const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
        const float out = ox > 0.0f && oy > 0.0f ? std::sqrt(ox * ox + oy * oy) : ox + oy;
        return out + std::min(std::max(qx, qy), 0.0f) - r;
    };
    const auto disc = [](float px, float py, float cx, float cy, float r) {
        return std::sqrt((px - cx) * (px - cx) + (py - cy) * (py - cy)) - r;
    };
    const auto near = [](float px, float py, float cx, float cy, float hw, float hh) {
        return std::fabs(px - cx) <= hw && std::fabs(py - cy) <= hh;
    };

    // The distance to the nearest line or dot, found first and only along each of them
    std::vector<float> lines(static_cast<size_t>(kMenuVitaTexelsW) * kMenuVitaTexelsH, 1e9f);
    const auto stroke = [&](float ax, float ay, float bx, float by, float radius) {
        const float reach = radius + kUnit;
        const auto first = [](float v, float origin) { return static_cast<int32_t>((v - origin) / kUnit - 1.0f); };
        const int32_t x0 = std::max(0, first(std::min(ax, bx) - reach, kMenuVitaX));
        const int32_t x1 = std::min(kMenuVitaTexelsW - 1, first(std::max(ax, bx) + reach, kMenuVitaX) + 2);
        const int32_t y0 = std::max(0, first(std::min(ay, by) - reach, kMenuVitaY));
        const int32_t y1 = std::min(kMenuVitaTexelsH - 1, first(std::max(ay, by) + reach, kMenuVitaY) + 2);
        const float vx = bx - ax, vy = by - ay, len = vx * vx + vy * vy;
        for (int32_t ty = y0; ty <= y1; ++ty)
            for (int32_t tx = x0; tx <= x1; ++tx)
            {
                const float wx = kMenuVitaX + (static_cast<float>(tx) + 0.5f) * kUnit - ax;
                const float wy = kMenuVitaY + (static_cast<float>(ty) + 0.5f) * kUnit - ay;
                const float t = len > 0.0f ? std::min(1.0f, std::max(0.0f, (wx * vx + wy * vy) / len)) : 0.0f;
                const float dx = wx - vx * t, dy = wy - vy * t, square = dx * dx + dy * dy;
                if (square >= reach * reach)
                    continue;
                float& d = lines[static_cast<size_t>(ty * kMenuVitaTexelsW + tx)];
                d = std::min(d, std::sqrt(square) - radius);
            }
    };
    for (const MenuVitaLine& l : kMenuVitaLines)
    {
        if ((without >> (&l - kMenuVitaLines)) & 1u)
            continue;
        for (int i = 0; i < 3; ++i)
            if (l.x[i] != l.x[i + 1] || l.y[i] != l.y[i + 1])
                stroke(l.x[i], l.y[i], l.x[i + 1], l.y[i + 1], kLine);
        stroke(l.x[0], l.y[0], l.x[0], l.y[0], kDot);
    }
    if (!((without >> kMenuVitaPairBit) & 1u))
    {
        // From START between the right stick and SELECT, round SELECT and under the screen to the label; from L down between
        // the d-pad and the screen. So neither crosses another line.
        constexpr float kStart[7][2] = {{861.0f, 482.0f}, {861.0f, 464.0f}, {814.0f, 464.0f}, {814.0f, 505.0f},
                                        {432.0f, 505.0f}, {404.0f, kMenuVitaPair[1]}, {kMenuVitaPair[0], kMenuVitaPair[1]}};
        constexpr float kL[2][2] = {{462.0f, 263.0f}, {462.0f, 505.0f}};
        for (int i = 0; i < 6; ++i)
            stroke(kStart[i][0], kStart[i][1], kStart[i + 1][0], kStart[i + 1][1], kLine);
        stroke(kL[0][0], kL[0][1], kL[1][0], kL[1][1], kLine);
        stroke(kStart[0][0], kStart[0][1], kStart[0][0], kStart[0][1], kDot);
        stroke(kL[0][0], kL[0][1], kL[0][0], kL[0][1], kDot);
    }

    for (int32_t ty = 0; ty < kMenuVitaTexelsH; ++ty)
        for (int32_t tx = 0; tx < kMenuVitaTexelsW; ++tx)
        {
            const float x = kMenuVitaX + (static_cast<float>(tx) + 0.5f) * kUnit;
            const float y = kMenuVitaY + (static_cast<float>(ty) + 0.5f) * kUnit;
            float grey = 0.0f, alpha = 0.0f;
            const auto paint = [&](float d, float value, float opacity = 1.0f) {
                const float a = std::min(1.0f, std::max(0.0f, 0.5f - d / kUnit)) * opacity;
                if (a <= 0.0f)
                    return;
                const float out = a + alpha * (1.0f - a);
                grey = (value * a + grey * alpha * (1.0f - a)) / out;
                alpha = out;
            };
            const auto outlined = [&](float d, float fill, float line, float width) {
                paint(d, line);
                paint(d + width, fill);
            };
            bool onDevice = false;
            // 183 x 84 mm, 3 units a millimetre; 18 more around it for the shade and the lips of L and R
            if (near(x, y, 640.0f, 395.0f, 292.5f, 144.0f))
            {
                const float body = box(x, y, 640.0f, 395.0f, 274.5f, 126.0f, 115.0f);
                if (body > 0.0f && body < 10.0f) // shade behind it
                    paint(body - 9.0f, 0.0f, 0.35f * std::min(1.0f, std::max(0.0f, (9.0f - body) / 9.0f)));
                else if (body <= 0.0f)
                    paint(body - 9.0f, 0.0f, 0.35f);
                // L and R: a lip that follows the outline over each top corner
                const float lip = std::max(std::max(body - 17.0f, 1.0f - body), std::max(y - 318.0f, std::fabs(std::fabs(x - 640.0f) - 197.0f) - 42.0f));
                outlined(lip, 0.82f, 0.40f, 3.0f);
                outlined(body, 0.96f, 0.36f, 3.0f);
                onDevice = body < 0.0f || lip < 0.0f;
                if (near(x, y, 640.0f, 395.0f, 168.0f, 96.0f))
                {
                    const float screen = box(x, y, 640.0f, 395.0f, 166.0f, 94.0f, 8.0f);
                    const float sheen = std::min(1.0f, std::max(0.0f, ((x - 640.0f) * 0.5f + (y - 395.0f) + 30.0f) * -0.5f));
                    outlined(screen, 0.27f, 0.14f, 4.0f);
                    paint(screen + 8.0f, 1.0f, 0.07f * sheen);
                }
                if (near(x, y, 421.0f, 347.0f, 30.0f, 30.0f)) // d-pad
                {
                    const float cross = std::min(box(x, y, 421.0f, 347.0f, 25.0f, 9.5f, 3.0f), box(x, y, 421.0f, 347.0f, 9.5f, 25.0f, 3.0f));
                    paint(cross - 3.0f, 0.36f);
                    paint(cross, 0.74f);
                }
                for (const float sx : {430.0f, 850.0f}) // sticks
                    if (near(x, y, sx, 431.0f, 24.0f, 24.0f))
                    {
                        outlined(disc(x, y, sx, 431.0f, 22.0f), 0.86f, 0.36f, 2.5f);
                        outlined(disc(x, y, sx, 431.0f, 15.0f), 0.68f, 0.42f, 2.5f);
                    }
                if (near(x, y, 421.0f, 480.0f, 10.0f, 10.0f))
                    outlined(disc(x, y, 421.0f, 480.0f, 8.0f), 0.80f, 0.36f, 2.5f); // the lower left button, blank
                if (near(x, y, 850.0f, 482.0f, 31.0f, 9.0f))
                {
                    outlined(box(x, y, 834.0f, 482.0f, 13.0f, 6.5f, 6.5f), 0.74f, 0.36f, 2.5f); // SELECT
                    outlined(box(x, y, 866.0f, 482.0f, 13.0f, 6.5f, 6.5f), 0.74f, 0.36f, 2.5f); // START
                }
            }
            // The lines: white beside the device, dark over its white body
            paint(lines[static_cast<size_t>(ty * kMenuVitaTexelsW + tx)], onDevice ? 0.20f : 1.0f);

            uint8_t* o = rgba + (static_cast<size_t>(ty) * static_cast<size_t>(strideTexels) + static_cast<size_t>(tx)) * 4u;
            o[0] = o[1] = o[2] = static_cast<uint8_t>(255.0f * grey + 0.5f);
            o[3] = static_cast<uint8_t>(255.0f * alpha + 0.5f);
        }
}

float MeasureMenuText(const MenuFont& font, const char* utf8)
{
    return utf8 ? Width(font, utf8, utf8 + std::strlen(utf8)) : 0.0f;
}

void StepMenuPage(const MenuLayout& l, MenuPage* page, float dt)
{
    for (MenuItem& it : page->items)
    {
        if (!it.clip || !it.visible)
            continue;
        const char* text = ItemText(l, it);
        const MenuFont* font = (it.style & 1) ? l.big : l.small;
        if (!text || !*text || !font || font->glyphs.empty())
            continue;
        if (it.scrollText != text)
        {
            it.scrollText = text;
            it.scroll = it.w;
        }
        it.scroll -= 32.0f * dt;
        if (it.scroll < -MeasureMenuText(*font, text) * it.h / font->capHeight)
            it.scroll = it.w;
    }
}

void ScrollMenuQuads(const MenuLayout& l, const MenuPage& page, const MenuItem& it, const std::vector<MenuQuad>& base,
                     std::vector<MenuQuad>* out)
{
    const float s = l.Scale();
    const float boxX = (it.x + it.offX + page.offX + AnchorX(l, it)) * s, boxEnd = boxX + it.w * s;
    const float shift = it.scroll * s;
    for (const MenuQuad& b : base)
    {
        const float x0 = b.left + shift, x1 = b.right + shift;
        const float nx0 = std::max(x0, boxX), nx1 = std::min(x1, boxEnd);
        if (!(nx1 > nx0) || !(x1 > x0))
            continue;
        MenuQuad q = b;
        const float su = (b.u1 - b.u0) / (x1 - x0);
        q.u0 = b.u0 + (nx0 - x0) * su;
        q.u1 = b.u0 + (nx1 - x0) * su;
        q.left = nx0, q.right = nx1;
        for (int k = 0; k < 4; ++k) // 0 and 3 are the left corners
        {
            const float move = (k == 0 || k == 3) ? nx0 - b.left : nx1 - b.right;
            q.x[k] = b.x[k] + move * b.dirX;
            q.y[k] = b.y[k] + move * b.dirY;
        }
        out->push_back(q);
    }
}

void BuildMenuItem(const MenuLayout& l, const MenuPage& page, const MenuItem& it, std::vector<MenuQuad>* out)
{
    if (!it.visible || page.alpha * it.alpha <= 1e-6f)
        return;
    if (it.kind != MenuItemKind::FillRect && it.kind != MenuItemKind::Image)
    {
        BuildText(l, page, it, out);
        return;
    }
    // 0x00611AB0 and 0x00612020
    const int set = it.focused ? 2 : (it.selectable ? 1 : 0);
    MenuQuad q;
    q.color = it.fill[set];
    q.color.a *= page.alpha * it.alpha;
    if (q.color.a <= 1e-6f)
        return;
    float w = it.w, h = it.h;
    if (it.kind == MenuItemKind::Image)
    {
        q.source = MenuQuadSource::Material;
        q.id = it.material[set];
        const float* size = set == 2 ? it.sizeFocus : (set == 0 ? it.sizeOff : nullptr);
        if (size)
            w = size[0], h = size[1];
    }
    const float s = l.Scale();
    const float x = (it.x + it.offX + page.offX + AnchorX(l, it) - w * it.alignH * 0.5f) * s;
    const float y = (it.y + it.offY + page.offY + AnchorY(l, it) - h * it.alignV * 0.5f) * s + l.OffsetY();
    q.x[0] = q.x[3] = x;
    q.x[1] = q.x[2] = x + w * s;
    q.y[0] = q.y[1] = y;
    q.y[2] = q.y[3] = y + h * s;
    out->push_back(q);
}

void BuildMenuPage(const MenuLayout& layout, const MenuPage& page, std::vector<MenuQuad>* out)
{
    for (const MenuItem& it : page.items)
        BuildMenuItem(layout, page, it, out);
}

} // namespace fuelgx
