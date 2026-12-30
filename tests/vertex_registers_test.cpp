// tests/vertex_registers_test.cpp
#include "vertex_registers.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

using namespace fuelgx::uniform;

static int g_checks = 0, g_failures = 0;
#define CHECK(x)                                                     \
    do                                                               \
    {                                                                \
        ++g_checks;                                                  \
        if (!(x))                                                    \
        {                                                            \
            ++g_failures;                                            \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x);       \
        }                                                            \
    } while (0)

static std::string Text(const std::string& path)
{
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

int main(int argc, char** argv)
{
    const std::string root = argc > 1 ? argv[1] : ".";
    CHECK(RegisterBlocks(0, 3) == 1u);
    CHECK(RegisterBlocks(3, 4) == 3u);
    CHECK(RegisterBlocks(252, 252) == 1ull << 63);
    CHECK(RegisterBlocks(0, 252) == kAllRegisterBlocks);

    // The table is sorted without doubles, and every row is found again.
    const std::string table = Text(root + "/src/vertex_registers.inc");
    const std::regex row("\\{0x([0-9a-f]{16})ull, 0x([0-9a-f]{16})ull\\}");
    uint64_t before = 0u;
    uint32_t rows = 0u;
    for (std::sregex_iterator i(table.begin(), table.end(), row), end; i != end; ++i, ++rows)
    {
        const uint64_t key = strtoull((*i)[1].str().c_str(), nullptr, 16), blocks = strtoull((*i)[2].str().c_str(), nullptr, 16);
        CHECK(rows == 0u || key > before);
        before = key;
        uint8_t sha[20] = {};
        for (int k = 0; k < 8; ++k)
            sha[k] = static_cast<uint8_t>(key >> (56 - 8 * k));
        CHECK(RegisterBlocksRead(sha) == (blocks | kFastRegisterBlocks));
        sha[7] ^= 1u; // no program has a neighbour
        CHECK(RegisterBlocksRead(sha) == kAllRegisterBlocks);
    }
    CHECK(rows > 400u);
    uint8_t last[20];
    memset(last, 0xFF, sizeof(last));
    CHECK(RegisterBlocksRead(last) == kAllRegisterBlocks);

    // The fast programs read no register besides kFastRegisterBlocks (c[125 + ...] only where the program they replace has bones too).
    const std::regex use("[^A-Za-z0-9_.]c\\[([^\\]]*)\\]");
    uint32_t uses = 0u;
    for (const char* name : {"mesh", "ground", "plants", "parts", "tracks", "head", "shade"})
    {
        const std::string text = std::regex_replace(Text(root + "/src/fast_shaders/" + name + "_vp.inc"), std::regex("//[^\n]*"), "");
        CHECK(text.size() > 100u);
        for (std::sregex_iterator i(text.begin(), text.end(), use), end; i != end; ++i, ++uses)
        {
            const std::string index = (*i)[1].str();
            const bool number = !index.empty() && index.find_first_not_of("0123456789") == std::string::npos;
            CHECK(number);
            if (number)
            {
                const int r = atoi(index.c_str());
                CHECK((RegisterBlocks(r, r) & kFastRegisterBlocks) != 0u);
            }
        }
    }
    CHECK(uses > 20u);
    const std::string build = Text(root + "/src/gxm_shader_build.cpp");
    uint32_t bones = 0u;
    for (std::sregex_iterator i(build.begin(), build.end(), use), end; i != end; ++i, ++bones)
        CHECK(std::regex_match((*i)[1].str(), std::regex("12[567] \\+ (m[0-3]|matid)")));
    CHECK(bones >= 12u);

    // The copy: exactly the asked blocks, cut at the end of the array.
    std::vector<float> from(1012), to;
    for (size_t i = 0; i < from.size(); ++i)
        from[i] = static_cast<float>(i + 1u);
    uint64_t random = 88172645463325252ull;
    for (int turn = 0; turn < 2000; ++turn)
    {
        random ^= random << 13, random ^= random >> 7, random ^= random << 17;
        const uint64_t blocks = turn == 0 ? kAllRegisterBlocks : turn == 1 ? 0u : turn % 3 == 0 ? random & (random << 1) : random;
        const uint32_t floats = turn % 5 == 0 ? static_cast<uint32_t>(random % 1013u) : 1012u;
        to.assign(1024, 0.0f);
        const uint32_t copied = CopyRegisterBlocks(to.data(), from.data(), floats, blocks);
        uint32_t wanted = 0u;
        bool right = true;
        for (uint32_t i = 0; i < 1024u; ++i)
        {
            const bool in = i < floats && ((blocks >> (i / 16u)) & 1u);
            wanted += in ? 1u : 0u;
            right = right && to[i] == (in ? from[i] : 0.0f);
        }
        CHECK(right && copied == wanted);
    }
    printf("vertex_registers_test: %d checks, %d failures, %u programs\n", g_checks, g_failures, rows);
    return g_failures ? 1 : 0;
}
