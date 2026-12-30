// KeyTable against std::unordered_map with keys like those of the ground tiles (src/retail_ground_pool.h).
#include <cstdio>
#include <iterator>
#include <random>
#include <unordered_map>

#include "key_table.h"

int main()
{
    uint32_t checks = 0u, failures = 0u;
    const auto check = [&](bool ok) { ++checks; failures += ok ? 0u : 1u; };
    std::mt19937 random(7u);
    int values[64];
    for (const uint32_t most : {3u, 60u, 700u, 3000u})
    {
        fuelgx::KeyTable<int> table;
        std::unordered_map<uint64_t, int*> map;
        check(table.Find(0u) == nullptr);
        const auto key = [&]
        {
            const int32_t x = static_cast<int32_t>(random() % 60u) - 30, z = static_cast<int32_t>(random() % 60u) - 30;
            return static_cast<uint64_t>(random() % 7u) << 56 | static_cast<uint64_t>(static_cast<uint32_t>(x) & 0xFFFFFFFu) << 28 |
                   (static_cast<uint32_t>(z) & 0xFFFFFFFu);
        };
        for (uint32_t n = 0u; n < 200000u; ++n)
        {
            const uint64_t k = key();
            if (map.size() < most && random() % 2u == 0u)
                table.Set(k, map[k] = &values[random() % 64u]);
            else if (!map.empty() && random() % 2u == 0u)
            {
                const auto it = map.find(k);
                const uint64_t gone = it != map.end() ? k : map.begin()->first;
                table.Erase(gone);
                map.erase(gone);
            }
            else
                table.Erase(map.count(k) != 0u ? key() | 1ull << 63 : k); // one that is not there
            const uint64_t q = key();
            const auto it = map.find(q);
            check(table.Find(q) == (it != map.end() ? it->second : nullptr));
            check(table.Size() == map.size());
            if (n % 5000u == 0u)
                for (const auto& e : map)
                    check(table.Find(e.first) == e.second);
        }
    }
    std::printf("key_table_test: %u checks, %u failures\n", checks, failures);
    return failures == 0u ? 0 : 1;
}
