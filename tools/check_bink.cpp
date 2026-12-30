// Plays Bink films through the port's own pipeline as fast as it goes and prints a checksum of every picture (tools/check_bink.sh):
//   check_bink FILM WORKERS PICTURES [SOUND_TRACK [CUT_BYTES]]
// Line per picture as ffmpeg's framecrc writes it: number, bytes, Adler-32. Last line, to stderr: times and sound.
#include "bink_pipeline.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

extern "C" {
#include <libavutil/adler32.h>
}

using fuelgx::BinkPipeline;

static uint64_t Micros()
{
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

int main(int argc, char** argv)
{
    if (argc < 4)
        return 2;
    const int workers = std::atoi(argv[2]), count = std::atoi(argv[3]);
    FILE* file = std::fopen(argv[1], "rb");
    if (!file)
        return 2;
    std::fseek(file, 0, SEEK_END);
    static long limit;
    limit = argc > 5 ? std::atol(argv[5]) : std::ftell(file);
    BinkPipeline::Host host;
    host.opaque = file;
    host.size = std::ftell(file);
    std::rewind(file);
    host.read = [](void* f, uint8_t* to, int bytes) {
        const long left = limit - std::ftell(static_cast<FILE*>(f));
        return left <= 0 ? 0 : static_cast<int>(std::fread(to, 1, static_cast<size_t>(std::min<long>(bytes, left)), static_cast<FILE*>(f)));
    };
    host.seek = [](void* f, int64_t at) { return std::fseek(static_cast<FILE*>(f), static_cast<long>(at), SEEK_SET) == 0; };
    host.micros = Micros;
    host.sleep = [](uint32_t us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); };

    BinkPipeline film;
    if (const char* wrong = film.Open(host, argc > 4 ? std::atoi(argv[4]) : 0, workers))
    {
        std::fprintf(stderr, "%s: %s\n", argv[1], wrong);
        return 1;
    }
    std::vector<std::vector<uint8_t>> memory(static_cast<size_t>(count), std::vector<uint8_t>(film.PictureBytes(), 0xAA));
    std::vector<uint8_t*> at;
    for (auto& m : memory)
        at.push_back(m.data());
    film.SetPictures(at.data(), count);
    const uint64_t from = Micros();
    std::vector<std::thread> threads;
    threads.emplace_back([&] { film.RunReader(); });
    for (int i = 0; i < workers; ++i)
        threads.emplace_back([&film, i] { film.RunWorker(i); });
    uint64_t heard = 0u, energy = 0u;
    uint32_t sum = 1u;
    int16_t pcm[2048];
    int64_t shown = -1;
    while (!(film.PicturesOver() && shown + 1 == film.Finished() && film.SoundOver()))
    {
        const uint32_t n = film.TakeSound(pcm, 1024u);
        heard += n;
        sum = av_adler32_update(sum, reinterpret_cast<const uint8_t*>(pcm), n * 4u);
        for (uint32_t i = 0u; i < n * 2u; ++i)
            energy += static_cast<uint64_t>(std::abs(pcm[i]));
        if (shown + 1 < film.Finished())
        {
            ++shown;
            std::printf("%lld %u 0x%08x\n", static_cast<long long>(shown), film.PictureBytes(),
                        static_cast<unsigned>(av_adler32_update(0, film.Picture(shown), film.PictureBytes())));
            film.Shown(shown);
        }
        else if (n == 0u)
            std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    for (std::thread& t : threads)
        t.join();
    const BinkPipeline::WorkTimes t = film.Times();
    std::fprintf(stderr, "%ux%u, %.2f pictures/s, %lld of %lld, damaged %u, work %.2f ms a picture (longest %.2f), %.2f ms with %d workers, sound %u Hz %.2f s, mean %llu, sum 0x%08x%s\n",
                 film.Width(), film.Height(), 1.0 / film.Period(), static_cast<long long>(film.Finished()), static_cast<long long>(film.Total()),
                 t.damaged, t.pictures ? 1e-3 * static_cast<double>(t.sumUs) / t.pictures : 0.0, 1e-3 * static_cast<double>(t.longestUs),
                 1e-3 * static_cast<double>(Micros() - from) / static_cast<double>(std::max<int64_t>(film.Finished(), 1)), workers, film.SoundRate(),
                 film.SoundRate() ? static_cast<double>(heard) / film.SoundRate() : 0.0, static_cast<unsigned long long>(heard ? energy / (2u * heard) : 0u),
                 static_cast<unsigned>(sum), film.SoundRefused() ? ", SOUND REFUSED" : "");
    std::fclose(file);
    return 0;
}
