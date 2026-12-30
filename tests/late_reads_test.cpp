// The queue of the programs a race reads beside the pictures: include/fuelgx/late_reads.h
#include "fuelgx/late_reads.h"

#include <cstdio>
#include <string>
#include <thread>

using namespace fuelgx;

static int g_failed = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_failed; } } while (0)

struct Job
{
    std::string name;
    uint32_t result = 0u;
};
using Reads = LateReads<Job, 4u>;

int main()
{
    {
        Reads r;
        CHECK(r.Look(7u) == Reads::Answer::Unknown && r.Idle() && !r.Next());
        CHECK(r.Ask(7u, {"a"}) && r.Ask(3u, {"b"}) && r.Ask(9u, {"c"}) && r.Ask(1u, {"d"}));
        uint64_t left = 0u;
        CHECK(!r.Ask(2u, {"e"}) && !r.AnyReady(&left)); // full: the next picture asks again
        CHECK(r.Look(7u) == Reads::Answer::Reading && !r.Idle());
        Job* j = r.Next();
        CHECK(j && j->name == "a"); // in the order of asking
        j->result = 5u;
        CHECK(r.Look(7u) == Reads::Answer::Reading);
        r.Done();
        CHECK(r.Look(7u) == Reads::Answer::Ready && r.AnyReady(&left) && left == 7u);
        const Job taken = r.Take(7u);
        CHECK(taken.name == "a" && taken.result == 5u && r.Look(7u) == Reads::Answer::Unknown);
        CHECK(r.Ask(2u, {"e"})); // into the free place, but last in turn
        CHECK((j = r.Next()) && j->name == "b");
        r.Done();
        CHECK((j = r.Next()) && j->name == "c");
        r.Done();
        CHECK((j = r.Next()) && j->name == "d");
        r.Done();
        CHECK((j = r.Next()) && j->name == "e" && !r.Idle());
        r.Done();
        CHECK(!r.Next() && r.Idle() && r.Look(1u) == Reads::Answer::Ready);
    }
    {
        // Two threads: every job comes back once, with its own result
        Reads r;
        std::atomic<bool> stop{false};
        std::thread reader([&] {
            while (!stop.load())
                if (Job* j = r.Next())
                {
                    j->result = static_cast<uint32_t>(j->name.size()) * 3u;
                    r.Done();
                }
                else
                    std::this_thread::yield();
        });
        uint32_t taken = 0u, wrong = 0u, next = 0u;
        bool open[16] = {};
        while (taken < 20000u)
            for (uint32_t k = 0u; k < 16u; ++k)
            {
                const Reads::Answer a = r.Look(k);
                if (a == Reads::Answer::Unknown)
                {
                    wrong += open[k];
                    if (next < 20000u && r.Ask(k, {std::string(k + 1u, 'x')}))
                        open[k] = true, ++next;
                }
                else if (a == Reads::Answer::Ready)
                {
                    const Job j = r.Take(k);
                    wrong += j.name.size() != k + 1u || j.result != 3u * (k + 1u);
                    open[k] = false;
                    ++taken;
                }
            }
        stop = true;
        reader.join();
        CHECK(wrong == 0u && next == 20000u);
    }
    std::printf(g_failed ? "late_reads_test: %d FAILED\n" : "late_reads_test: ok\n", g_failed);
    return g_failed ? 1 : 0;
}
