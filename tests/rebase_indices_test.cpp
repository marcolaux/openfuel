#include "rebase_indices.h"

#include <stdio.h>
#include <string.h>

int main()
{
    uint16_t src[100], dst[104];
    for (uint32_t i = 0; i < 100; ++i)
        src[i] = static_cast<uint16_t>(65000u + i * 7u); // wraps around
    for (uint32_t count = 0; count <= 100; ++count)
        for (uint32_t shift = 0; shift < 3 && count + shift <= 100; ++shift)
        {
            memset(dst, 0xAB, sizeof(dst));
            const uint16_t* end = fuelgx::RebaseIndices(dst + 1, src + shift, count, 70001u);
            bool ok = end == dst + 1 + count && dst[0] == 0xABAB && dst[1 + count] == 0xABAB;
            for (uint32_t i = 0; i < count; ++i)
                ok &= dst[1 + i] == static_cast<uint16_t>(src[shift + i] + 70001u);
            if (!ok)
            {
                printf("rebase_indices_test: FAIL at count %u shift %u\n", count, shift);
                return 1;
            }
        }
    printf("rebase_indices_test: PASS\n");
    return 0;
}
