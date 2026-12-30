// The list of used shader variants: what is written is read back, and a damaged file does no harm.
#include "fuelgx/used_shaders.h"

#include <cstdio>

using namespace fuelgx::shaders;

static int g_failures = 0;
#define CHECK(c) ((c) ? (void)0 : (void)(std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c), ++g_failures))

int main()
{
    const UsedVariantLine a{0, 0x90u, "f_000addd3a9a96ede_3ce27556.gxp"}, b{2, 0x10a081u, "v_1.gxp"};
    std::string text = FormatUsedVariant(a) + FormatUsedVariant(b);
    std::vector<UsedVariantLine> l = ParseUsedVariants(text);
    CHECK(l.size() == 2u);
    CHECK(l[0].quality == 0 && l[0].key == 0x90u && l[0].blob == a.blob);
    CHECK(l[1].quality == 2 && l[1].key == 0x10a081u && l[1].blob == b.blob);

    CHECK(ParseUsedVariants("").empty());
    CHECK(ParseUsedVariants(text.substr(0, text.size() - 3u)).size() == 1u);       // cut off
    CHECK(ParseUsedVariants("nonsense\n0 0 f.gxp\n-1 5 f.gxp\n0 5\n0 5 f.gxp g.gxp\n0 5 f.gx\n").empty()); // no key, no quality, too much
    CHECK(ParseUsedVariants("0 5 " + std::string(300u, 'x') + "\n" + text).size() == 2u);
    CHECK(FormatUsedVariant({0, 1u, std::string(200u, 'x')}).empty());

    // The list: nothing twice, also what was used before the file was read, and with an end
    UsedVariantList list;
    list.Used(a);
    list.Used(b);
    CHECK(list.Added() == text);
    list.Known(ParseUsedVariants(FormatUsedVariant(a)));
    CHECK(list.Added() == FormatUsedVariant(b));
    list.Used(a);
    list.Used(b);
    CHECK(list.Added() == FormatUsedVariant(b));
    list.Written();
    list.Used(b);
    CHECK(list.Added().empty());
    list.Used({7, 1u, "f"}); // no such setting
    CHECK(list.Added().empty());
    for (uint32_t i = 0u; i < 5000u; ++i)
        list.Used({1, i + 1u, "f.gxp"});
    CHECK(ParseUsedVariants(list.Added()).size() == UsedVariantList::kMostOf);
    list.Used({0, 0x77u, "f.gxp"}); // the other settings still have room
    CHECK(ParseUsedVariants(list.Added()).size() == UsedVariantList::kMostOf + 1u);
    // A program that is gone leaves the list and the file, and comes back when it is used again
    {
        const UsedVariantLine c{1, 0x5u, "f_3.gxp"};
        const std::string file = FormatUsedVariant(a) + "\n" + FormatUsedVariant(b) + "2 10a0"; // with a line that was cut off
        UsedVariantList mine;
        mine.Known(ParseUsedVariants(file));
        CHECK(!mine.HasForgotten());
        mine.Forget(c); // not on it
        CHECK(!mine.HasForgotten());
        mine.Forget(a);
        mine.Used(c);
        CHECK(mine.HasForgotten() && mine.Rewritten(file) == FormatUsedVariant(b) + FormatUsedVariant(c));
        mine.Used(a);
        CHECK(mine.Rewritten(file) == FormatUsedVariant(b) + FormatUsedVariant(c) + FormatUsedVariant(a)); // once
        mine.Written();
        CHECK(!mine.HasForgotten() && mine.Added().empty());
        mine.Used(a);
        CHECK(mine.Added().empty());
    }
    // A line that was cut off, and what is added after it (AppendUsedVariants begins with an empty line)
    CHECK(ParseUsedVariants(text.substr(0, text.size() - 3u) + "\n" + text).size() == 3u);

    std::printf(g_failures ? "used_shaders_test: %d FAILED\n" : "used_shaders_test: ok\n", g_failures);
    return g_failures ? 1 : 0;
}
