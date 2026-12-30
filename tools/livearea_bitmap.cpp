// Host helper of tools/make_livearea.py: writes one bitmap of a retail .DPC archive to stdout, as "width height
// format\n" and the compressed pixels, read with the port's own reader. The output is retail data: keep it out of the
// repository.
//   livearea_bitmap ARCHIVE.DPC BITMAP_LINK_ID

#include "fuelgx/world_streaming.h"

#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv)
{
    fuelgx::SharedArchiveCatalog archive;
    fuelgx::DpcBitmap b;
    if (argc != 3 || !archive.AddArchive(argv[1]) ||
        !archive.FetchBitmapByLinkId(static_cast<uint32_t>(std::strtoul(argv[2], nullptr, 0)), &b))
        return 1;
    std::printf("%d %d %d\n", b.width, b.height, b.formatCode);
    return std::fwrite(b.pixels.data(), 1u, b.pixels.size(), stdout) == b.pixels.size() ? 0 : 1;
}
