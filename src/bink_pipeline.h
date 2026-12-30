#pragma once
// Decodes one Bink film (.bik of the PC game) with FFmpeg: a reader that takes the file apart and decodes the sound at once,
// and up to three workers that decode a picture each, one a few rows of blocks behind the other (tools/ffmpeg-bink-rows.patch).
// So the sound never waits for a picture. No SDK in here: the threads and the file are the caller's (src/film_player.cpp on
// the console, tools/check_bink.cpp on a computer).
#ifdef FUELGX_HAVE_FFMPEG

#include "fuelgx/short_lock.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

struct AVCodecContext;
struct AVFormatContext;
struct AVIOContext;
struct AVPacket;
struct AVFrame;

namespace fuelgx
{

class BinkPipeline
{
public:
    static constexpr int kMaxWorkers = 3;
    static constexpr int kMaxPictures = 8;
    static constexpr uint32_t kSoundFrames = 131072u;           // 2.7 s at 48 kHz, a power of two
    static constexpr uint32_t kPackets = 64u;                   // about two seconds
    static constexpr uint32_t kPacketBytes = 6u * 1024u * 1024u; // of the packets that wait

    struct Host
    {
        void* opaque = nullptr;
        int (*read)(void* opaque, uint8_t* to, int bytes) = nullptr; // bytes read, 0 at the end or after an error
        bool (*seek)(void* opaque, int64_t at) = nullptr;
        int64_t size = 0;
        uint64_t (*micros)() = nullptr;
        void (*sleep)(uint32_t micros) = nullptr;
    };
    struct WorkTimes // of the decoding of pictures, without the waiting
    {
        uint32_t pictures = 0u, damaged = 0u;
        uint64_t sumUs = 0u, longestUs = 0u;
        uint32_t halfMs[400] = {}; // how many took so many half milliseconds, the last: that or longer

        // Milliseconds that `part` of the pictures (0.5: the median) stayed within.
        float Within(float part) const
        {
            uint32_t seen = 0u, i = 0u;
            for (; i < 399u; ++i)
                if (static_cast<float>(seen += halfMs[i]) >= part * static_cast<float>(pictures))
                    break;
            return 0.5f * static_cast<float>(i + 1u);
        }
    };

    BinkPipeline() = default;
    ~BinkPipeline(); // the threads must have returned
    BinkPipeline(const BinkPipeline&) = delete;
    BinkPipeline& operator=(const BinkPipeline&) = delete;

    // Reads the head of the file. Returns null, or what is wrong.
    const char* Open(const Host& host, int soundTrack, int workers);
    bool NoMemory() const { return noMemory_; } // that was wrong, not the file; also with SoundRefused
    uint32_t Width() const { return width_; } // a multiple of 16, the height of 2
    uint32_t Height() const { return height_; }
    uint32_t PictureBytes() const { return width_ * height_ * 3u / 2u; } // planes Y, U, V without gaps
    double Period() const { return period_; }
    int64_t Total() const { return total_; }
    uint32_t SoundRate() const { return rate_; } // 0: no sound
    bool SoundRefused() const { return soundStream_ > 0 && rate_ == 0u; } // it has sound, but the decoder does not open
    // Memory for `count` pictures, at least workers + 2, that stays until the threads have returned.
    void SetPictures(uint8_t* const* memory, int count);

    // Threads. Both return at the end of the film or after Stop.
    void RunReader();
    void RunWorker(int worker);
    void Stop() { stop_.store(true, std::memory_order_release); }

    // Pictures are numbered from 0. The one shown last stays untouched, those before it are used again.
    int64_t Finished() const { return finished_.load(std::memory_order_acquire); }
    const uint8_t* Picture(int64_t number) const { return pictures_[number % count_].planes[0]; }
    void Shown(int64_t number) { shown_.store(number, std::memory_order_release); }
    bool PicturesOver() const { return over_.load(std::memory_order_acquire); }

    // Stereo. Returns how many were there.
    uint32_t TakeSound(int16_t* to, uint32_t frames);
    uint32_t SoundWaiting() const { return soundIn_.load(std::memory_order_acquire) - soundOut_.load(std::memory_order_acquire); }
    bool SoundOver() const { return readerDone_.load(std::memory_order_acquire) && SoundWaiting() == 0u; }
    void DropSound() { dropSound_.store(true, std::memory_order_release); } // nobody takes it

    WorkTimes Times() const;

private:
    struct Picture_
    {
        uint8_t* planes[3] = {};
        std::atomic<int> rows[3] = {}; // of 8x8 blocks that are final
    };
    struct Job // of one worker, for the callbacks of the decoder
    {
        BinkPipeline* self = nullptr;
        Picture_* to = nullptr;
        Picture_* from = nullptr;
        uint64_t waitedUs = 0u;
    };

    static void WaitRows(void* job, int plane, int rows);
    static void DoneRows(void* job, int plane, int rows);
    int Rows(int plane) const { return static_cast<int>(plane == 0 ? (height_ + 7u) / 8u : (height_ + 15u) / 16u); }
    void Decode(int worker, int64_t number, AVPacket* packet);
    void Fill(Job& job); // what the packet left open, from the picture before
    bool QueuePicture(AVPacket* packet);
    void QueueSound(const AVFrame* frame);
    bool Stopped() const { return stop_.load(std::memory_order_acquire); }

    Host host_;
    AVIOContext* io_ = nullptr;
    AVFormatContext* format_ = nullptr;
    AVCodecContext* video_[kMaxWorkers] = {};
    AVCodecContext* audio_ = nullptr;
    int soundStream_ = -1, workers_ = 0;
    int64_t position_ = 0;
    uint32_t width_ = 0u, height_ = 0u, rate_ = 0u;
    double period_ = 1.0 / 30.0;
    int64_t total_ = 0;
    bool noMemory_ = false;

    Picture_ pictures_[kMaxPictures];
    int count_ = 0;

    mutable ShortLock lock_; // of the packets, the number of the next picture and the times
    AVPacket* packets_[kPackets] = {};
    uint32_t first_ = 0u, waiting_ = 0u, bytes_ = 0u;
    int64_t next_ = 0;
    WorkTimes times_;

    std::atomic<int64_t> finished_{0}, shown_{-1};
    std::atomic<bool> stop_{false}, readerDone_{false}, over_{false}, dropSound_{false};

    std::unique_ptr<int16_t[]> sound_;
    std::atomic<uint32_t> soundIn_{0u}, soundOut_{0u};
};

} // namespace fuelgx

#endif
