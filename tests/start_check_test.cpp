// What a player is told at the start, and where the shader programs are looked up (start_check.h, shader_places.h).
#include "fuelgx/start_check.h"
#include "shader_places.h"

#include <cstdio>
#include <set>

using namespace fuelgx;

static int g_checks = 0, g_failed = 0;
#define CHECK(x) (++g_checks, (x) ? (void)0 : (void)(++g_failed, std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x)))

// Lines in the system's dialog, which breaks at about 37 letters. More than seven run under its button.
static int Lines(const std::string& text)
{
    int lines = 1, at = 0;
    for (size_t i = 0u; i < text.size();)
    {
        if (text[i] == '\n')
        {
            ++lines;
            at = 0;
            ++i;
            continue;
        }
        size_t end = i;
        int letters = 0;
        for (; end < text.size() && text[end] != ' ' && text[end] != '\n'; ++end)
            letters += (static_cast<unsigned char>(text[end]) & 0xC0u) != 0x80u;
        if (at > 0 && at + letters > 37)
        {
            ++lines;
            at = 0;
        }
        at += letters + 1;
        i = end + (end < text.size() && text[end] == ' ');
    }
    return lines;
}

int main()
{
    // Every text fits the dialog with the longest path it can hold, and is there in five languages
    std::set<std::string> all;
    for (int n = 0; n < static_cast<int>(StartNotice::Count); ++n)
        for (int file = 1; file <= 5; ++file)
        {
            const std::string text = StartNoticeText(static_cast<StartNotice>(n), file, std::string(60u, 'x'));
            CHECK(!text.empty());
            if (text.size() >= kNoticeBytes - 1u)
                std::printf("notice %d, language %d: too long\n", n, file);
            CHECK(text.size() < kNoticeBytes - 1u); // snprintf would have cut it there
            CHECK(text.find('%') == std::string::npos);
            CHECK(all.insert(text).second);
            const int lines = Lines(StartNoticeText(static_cast<StartNotice>(n), file, n == 0 ? "WORLD/USA1.DPC" : "FUEL"));
            const StartNotice notice = static_cast<StartNotice>(n);
            const int most = notice == StartNotice::ChecksPrograms ? 3 : notice == StartNotice::MakesPrograms ? 8 : 7; // over a bar, in pages
            if (lines > most)
                std::printf("notice %d, language %d: %d lines\n", n, file, lines);
            CHECK(lines <= most);
        }
    CHECK(StartNoticeText(StartNotice::NoGame, 10, "a") == StartNoticeText(StartNotice::NoGame, 1, "a"));
    CHECK(StartNoticeText(StartNotice::NoGame, 4, "WORLD/USA1.DPC").find("ux0:data/fuel/WORLD/USA1.DPC") != std::string::npos);

    // While the console makes the programs
    CHECK(StartWorkText(1, 0u, 1u, 250u, 2960u) == "The console makes the shader programs for your edition of FUEL.\nStep 1 of 2: 250 of 2960");
    CHECK(StartWorkText(1, 12u, 2u, 7u, 8027u) == "After a stop the next start goes on.\nStep 2 of 2: 7 of 8027");
    for (int file = 1; file <= 5; ++file)
    {
        std::set<std::string> pages;
        for (uint32_t second = 0u; second < kPagesOfWork * kSecondsOfPage; ++second)
        {
            const std::string page = StartWorkText(file, second, 2u, 8027u, 8027u);
            if (pages.insert(page).second && Lines(page) > 3)
                std::printf("language %d: %s\n", file, page.c_str());
            CHECK(Lines(page) <= 3);
        }
        CHECK(pages.size() == kPagesOfWork);
        CHECK(StartWorkText(file, kPagesOfWork * kSecondsOfPage, 2u, 8027u, 8027u) == StartWorkText(file, 0u, 2u, 8027u, 8027u));
    }

    // The game folder
    std::set<std::string> there;
    const auto exists = [&](const std::string& p) { return there.count(p) != 0u; };
    const auto folders = [] { return std::vector<std::string>{"saves", "FUEL"}; };
    CHECK(CheckGameFolder(exists, folders).missing == "WORLD/USA1.DPC");
    CHECK(CheckGameFolder(exists, folders).tooDeep.empty());
    there.insert("FUEL/WORLD/USA1.DPC");
    CHECK(CheckGameFolder(exists, folders).tooDeep == "FUEL");
    int guard = 0;
    for (GameFolder f; !(f = CheckGameFolder(exists, folders)).missing.empty() && guard < 50; ++guard)
        there.insert(f.missing);
    CHECK(guard > 5 && guard < 50);
    CHECK(CheckGameFolder(exists, folders).tooDeep.empty());
    there.erase("trtext");
    CHECK(CheckGameFolder(exists, folders).missing == "trtext");

    // The package before the card
    using namespace shaderplaces;
    CHECK(ShaderFilePlace(0u, "ux0:data/fuelgx/shadercache/", "index.txt") == "app0:shaders/index.txt");
    CHECK(ShaderFilePlace(1u, "ux0:data/fuelgx/shadercache/", "index.txt") == "ux0:data/fuelgx/shadercache/index.txt");
    CHECK(ShaderTablePlace(0u, "ux0:/data/fuel/", "requests.tsv") == "app0:shaderlib/requests.tsv");
    CHECK(ShaderTablePlace(1u, "ux0:/data/fuel/", "requests.tsv") == "ux0:/data/fuel/shaderlib/requests.tsv");
    for (const char* stray : {"._base.vhl", ".DS_Store", "Thumbs.db", "desktop.ini", ""})
        CHECK(IsStrayFile(stray));
    for (const char* own : {"base.vhl", "Common.h", "sky.phl"})
        CHECK(!IsStrayFile(own));

    std::printf("start_check_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
