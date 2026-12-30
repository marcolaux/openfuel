// Which text file is read, the row that chooses it, its settings file, and the letters a font lacks.
#include "test_tmp.h"
#include "fuelgx/language.h"
#include "fuelgx/menu_script.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace fuelgx;

namespace
{
int g_failed = 0;
void Check(bool ok, const char* what)
{
    if (!ok)
        std::printf("FAIL %s\n", what), ++g_failed;
}
uint32_t Bits(std::initializer_list<int32_t> files)
{
    uint32_t mask = 0u;
    for (const int32_t f : files)
        for (uint32_t i = 0u; i < kLanguageCount; ++i)
            if (kLanguages[i].file == f)
                mask |= 1u << i;
    return mask;
}
} // namespace

int main()
{
    Check(LanguageOfSystem(4) == 4 && LanguageOfSystem(2) == 2 && LanguageOfSystem(18) == 10 && LanguageOfSystem(1) == 1,
          "the console's language");
    Check(LanguageOfSystem(0) == 1 && LanguageOfSystem(8) == 1, "one the game does not have: English");

    const uint32_t all = Bits({1, 2, 3, 4, 5, 10}), onlyEnglish = Bits({1});
    Check(ChooseLanguage(kLanguageAuto, 4, all) == 4, "automatic takes the console's");
    Check(ChooseLanguage(5, 4, all) == 5, "a choice wins");
    Check(ChooseLanguage(kLanguageAuto, 4, onlyEnglish) == 1 && ChooseLanguage(3, 4, onlyEnglish) == 1,
          "only English copied: English");
    Check(ChooseLanguage(3, 4, Bits({1, 4})) == 4, "a chosen file that is gone: the console's");
    Check(ChooseLanguage(kLanguageAuto, 4, Bits({2})) == 2, "whatever is there");
    Check(ChooseLanguage(kLanguageAuto, 4, 0u) == 1, "nothing: tt01");
    Check(TrTextPath("d", 4) == "d/trtext/tt04.pc" && TrTextPath("d", 10) == "d/trtext/tt10.pc", "file names");

    int32_t choice = kLanguageAuto;
    std::string order;
    for (int i = 0; i < 4; ++i)
        choice = NextLanguageChoice(choice, Bits({1, 4, 5})), order += std::to_string(choice) + " ";
    Check(order == "1 4 5 0 ", "the row goes through what is there and back to automatic");

    const char* path = fuelgx::test::TmpFile("fuelgx_language_test.cfg");
    Check(SaveLanguageChoice(path, 4) && LoadLanguageChoice(path) == 4, "kept in its file");
    Check(SaveLanguageChoice(path, 77) && LoadLanguageChoice(path) == kLanguageAuto, "an unknown number: automatic");
    Check(LoadLanguageChoice("/nonexistent/language.cfg") == kLanguageAuto, "no file: automatic");
    { // Cut off while written: a whole ".new" is taken without the file, half of one is not.
        const std::string fresh = std::string(path) + ".new";
        const auto put = [&](const char* text) {
            std::FILE* out = std::fopen(fresh.c_str(), "wb");
            std::fputs(text, out);
            std::fclose(out);
        };
        std::remove(path);
        put("1");
        Check(LoadLanguageChoice(path) == kLanguageAuto, "half a .new: automatic");
        put("4\n");
        Check(LoadLanguageChoice(path) == 4 && std::remove(fresh.c_str()) != 0 && LoadLanguageChoice(path) == 4,
              "a whole .new is put in place");
        std::remove(path);
    }

    MenuFont font;
    std::vector<MenuGlyph> glyphs(3);
    glyphs[0].key = 'i', glyphs[0].x1 = 3.0f;
    glyphs[1].key = 'o', glyphs[1].x1 = 5.0f;
    glyphs[2].key = 0xC3A9u, glyphs[2].x1 = 7.0f; // é, which this font has
    font.Set(std::move(glyphs));
    const MenuGlyph* i = font.Find(0xC3ACu);
    const MenuGlyph* e = font.Find(0xC3A9u);
    Check(i && i->x1 == 3.0f && font.Find(0xC3B2u) && font.Find(0xC2B0u), "a missing accented letter is the bare one");
    Check(e && e->x1 == 7.0f, "one the font has stays");

    // A font with E, e, E grave and e grave: E and e with grave are there, i and o with grave get the accent cut from them.
    std::vector<MenuGlyph> donor(5);
    const uint32_t keys[5] = {'E', 0xC388u, 'i', 'u', 'e'};
    for (int k = 0; k < 5; ++k)
        donor[k].key = keys[k], donor[k].x1 = 6.0f, donor[k].y1 = k == 1 ? 24.0f : (k == 2 ? 19.0f : (k == 0 ? 20.0f : 14.0f));
    donor.push_back(MenuGlyph());
    donor.back().key = 0xC3A8u, donor.back().y0 = 40.0f, donor.back().y1 = 59.0f, donor.back().x1 = 6.0f; // e grave
    font.Set(std::move(donor));
    const MenuGlyph* grave = font.Find(0xC3ACu);
    Check(grave && grave->y0 == 5.0f && grave->ay0 == 40.0f && grave->ay1 == 45.0f,
          "a composed i: without its dot, with the accent of e grave");

    std::string caps = "M\xC3\xA9t\xC3\xA9o \xC3\xB7 a\xC3\xA7";
    MenuUpper(caps);
    Check(caps == "M\xC3\x89T\xC3\x89O \xC3\xB7 A\xC3\x87", "capitals of accented letters");
    SetPortLanguage(4);
    Check(std::string(PortText(PortWord::Trophies)) == "TROPH\xC3\x84" "EN", "the port's words in German");
    Check(std::string(PortText(PortWord::GraphicsPerformance)) == "Leistung", "the last words of the table");
    for (const int file : {1, 2, 3, 4, 5})
    {
        SetPortLanguage(file);
        for (int w = 0; w < static_cast<int>(PortWord::Count); ++w)
            Check(PortText(static_cast<PortWord>(w)) && *PortText(static_cast<PortWord>(w)), "every word in every language");
    }
    SetPortLanguage(10);
    Check(std::string(PortText(PortWord::Trophies)) == "TROPHIES", "British: the English words");

    std::printf("language_test: %d failures\n", g_failed);
    return g_failed ? 1 : 0;
}
