// The parts of a jump add up to the whole, whatever is marked.
#include "fuelgx/jump_parts.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using fuelgx::JumpParts;

static int g_failures = 0;
#define CHECK(c) ((c) ? (void)0 : (void)(std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c), ++g_failures))

int main()
{
    char line[200];
    JumpParts p;
    p.Mark("early", 5000u, 9u); // no jump
    p.Write(line, sizeof(line));
    CHECK(!p.Runs() && line[0] == '\0' && p.HeapKiB() == 0u);

    p.Begin(1000000u);
    p.Mark("fade", 1600000u, 100u);
    p.Mark("sectors", 4600000u, 300u);
    p.Mark("nothing", 4600500u, 200u); // under a millisecond
    p.Mark("props", 4700500u, 250u);
    p.Mark("sectors", 4800500u, 250u); // once more: adds up
    p.Write(line, sizeof(line));
    CHECK(std::string(line) == " fade=600 sectors=3100 props=100");
    CHECK(p.HeapKiB() == 300u && std::string(p.HeapAt()) == "sectors");
    p.Write(line, 15u);
    CHECK(std::string(line) == " fade=600"); // no half entry
    p.End();
    p.Mark("later", 9000000u, 999u);
    CHECK(p.HeapKiB() == 300u);

    // More names than there is room: the last one takes the rest
    static const std::string names = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOP";
    std::string own[42];
    p.Begin(0u);
    for (uint32_t i = 0u; i < 42u; ++i)
    {
        own[i] = names.substr(i, 1u);
        p.Mark(own[i].c_str(), (i + 1u) * 1000u, 0u);
    }
    char all[600];
    p.Write(all, sizeof(all));
    unsigned sum = 0u;
    for (const char* at = all; (at = std::strchr(at, '=')); ++at)
        sum += static_cast<unsigned>(std::atoi(at + 1));
    CHECK(sum == 42u);
    std::printf("jump_parts_test: %s\n", g_failures ? "FAIL" : "PASS");
    return g_failures ? 1 : 0;
}
