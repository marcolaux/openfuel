#include "bink_pipeline.h"

#ifdef FUELGX_HAVE_FFMPEG

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/binkrows.h>
#include <libavformat/avformat.h>
}

#include <algorithm>
#include <cstring>
#include <new>

namespace fuelgx
{
namespace
{
constexpr int kIoBytes = 128 * 1024;
constexpr uint32_t kRowWaitUs = 100u, kIdleUs = 1000u;

int16_t ToPcm(float v) { return static_cast<int16_t>(std::clamp(v, -1.0f, 1.0f) * 32767.0f); }

AVCodecContext* OpenDecoder(const AVCodecParameters* of, bool* noMemory)
{
    const AVCodec* codec = avcodec_find_decoder(of->codec_id);
    AVCodecContext* c = codec ? avcodec_alloc_context3(codec) : nullptr;
    int wrong = codec && !c ? AVERROR(ENOMEM) : 0;
    if (c && ((wrong = avcodec_parameters_to_context(c, of)) < 0 || (wrong = avcodec_open2(c, codec, nullptr)) < 0))
        avcodec_free_context(&c);
    *noMemory = wrong == AVERROR(ENOMEM);
    return c;
}
} // namespace

BinkPipeline::~BinkPipeline()
{
    for (uint32_t i = 0u; i < waiting_; ++i)
        av_packet_free(&packets_[(first_ + i) % kPackets]);
    for (AVCodecContext*& c : video_)
        avcodec_free_context(&c);
    avcodec_free_context(&audio_);
    avformat_close_input(&format_);
    if (io_)
        av_freep(&io_->buffer);
    avio_context_free(&io_);
}

const char* BinkPipeline::Open(const Host& host, int soundTrack, int workers)
{
    host_ = host;
    workers_ = std::clamp(workers, 1, kMaxWorkers);
    av_log_set_level(AV_LOG_QUIET); // a damaged film would write a line per block

    const auto read = [](void* opaque, uint8_t* to, int bytes) -> int {
        BinkPipeline& p = *static_cast<BinkPipeline*>(opaque);
        const int got = p.Stopped() ? 0 : p.host_.read(p.host_.opaque, to, bytes);
        if (got <= 0)
            return AVERROR_EOF;
        p.position_ += got;
        return got;
    };
    const auto seek = [](void* opaque, int64_t offset, int whence) -> int64_t {
        BinkPipeline& p = *static_cast<BinkPipeline*>(opaque);
        if (whence & AVSEEK_SIZE)
            return p.host_.size;
        const int from = whence & ~AVSEEK_FORCE;
        const int64_t at = offset + (from == SEEK_CUR ? p.position_ : from == SEEK_END ? p.host_.size : 0);
        if (at < 0 || !p.host_.seek(p.host_.opaque, at))
            return AVERROR(EIO);
        return p.position_ = at;
    };
    uint8_t* buffer = static_cast<uint8_t*>(av_malloc(kIoBytes));
    io_ = buffer ? avio_alloc_context(buffer, kIoBytes, 0, this, read, nullptr, seek) : nullptr;
    if (!io_)
        av_free(buffer);
    format_ = io_ ? avformat_alloc_context() : nullptr;
    noMemory_ = !format_;
    if (noMemory_)
        return "no memory for the reader";
    format_->pb = io_;
    format_->flags |= AVFMT_FLAG_CUSTOM_IO;
    const int opened = avformat_open_input(&format_, nullptr, av_find_input_format("bink"), nullptr);
    noMemory_ = opened == AVERROR(ENOMEM);
    if (opened < 0)
        return "not a whole Bink film";

    // The head says all there is to know: the picture is stream 0, one stream per sound track follows
    const AVStream* video = format_->nb_streams ? format_->streams[0] : nullptr;
    if (!video || video->codecpar->codec_id != AV_CODEC_ID_BINKVIDEO)
        return "no picture in it";
    width_ = static_cast<uint32_t>(video->codecpar->width);
    height_ = static_cast<uint32_t>(video->codecpar->height);
    if (width_ < 16u || height_ < 16u || width_ > 1280u || height_ > 720u || width_ % 16u != 0u || height_ % 16u != 0u)
        return "a size this player does not take";
    period_ = std::clamp(av_q2d(video->time_base), 1.0 / 120.0, 1.0);
    total_ = video->duration;
    for (int i = 0; i < workers_; ++i)
        if (!(video_[i] = OpenDecoder(video->codecpar, &noMemory_)))
            return noMemory_ ? "no memory for the decoder" : "no decoder for its picture";

    const int tracks = static_cast<int>(format_->nb_streams) - 1;
    if (tracks > 0)
    {
        soundStream_ = 1 + (soundTrack >= 0 && soundTrack < tracks ? soundTrack : 0);
        audio_ = OpenDecoder(format_->streams[soundStream_]->codecpar, &noMemory_);
        sound_.reset(audio_ ? new (std::nothrow) int16_t[kSoundFrames * 2u] : nullptr);
        noMemory_ = noMemory_ || (audio_ && !sound_);
        rate_ = sound_ ? static_cast<uint32_t>(audio_->sample_rate) : 0u;
    }
    return nullptr;
}

void BinkPipeline::SetPictures(uint8_t* const* memory, int count)
{
    count_ = std::clamp(count, 0, kMaxPictures);
    for (int i = 0; i < count_; ++i)
    {
        pictures_[i].planes[0] = memory[i];
        pictures_[i].planes[1] = memory[i] + width_ * height_;
        pictures_[i].planes[2] = pictures_[i].planes[1] + width_ * height_ / 4u;
    }
}

// ---------------------------------------------------------------------------------------------------------
// Reader
// ---------------------------------------------------------------------------------------------------------
void BinkPipeline::RunReader()
{
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    while (packet && frame && !Stopped() && av_read_frame(format_, packet) >= 0)
    {
        if (packet->stream_index == 0)
        {
            if (!QueuePicture(packet))
                break;
        }
        else if (packet->stream_index == soundStream_ && rate_ > 0u && avcodec_send_packet(audio_, packet) >= 0)
            while (avcodec_receive_frame(audio_, frame) >= 0)
                QueueSound(frame);
        av_packet_unref(packet);
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    readerDone_.store(true, std::memory_order_release);
}

bool BinkPipeline::QueuePicture(AVPacket* packet)
{
    AVPacket* own = av_packet_alloc();
    if (!own)
        return false;
    av_packet_move_ref(own, packet);
    const uint32_t bytes = static_cast<uint32_t>(own->size);
    while (!Stopped())
    {
        {
            const std::lock_guard<ShortLock> hold(lock_);
            if (waiting_ == 0u || (waiting_ < kPackets && bytes_ + bytes <= kPacketBytes))
            {
                packets_[(first_ + waiting_++) % kPackets] = own;
                bytes_ += bytes;
                return true;
            }
        }
        host_.sleep(kIdleUs);
    }
    av_packet_free(&own);
    return false;
}

void BinkPipeline::QueueSound(const AVFrame* frame)
{
    const int channels = std::max(frame->ch_layout.nb_channels, 1);
    const bool planar = frame->format == AV_SAMPLE_FMT_FLTP;
    if (!planar && frame->format != AV_SAMPLE_FMT_FLT)
        return;
    const float* left = reinterpret_cast<const float*>(frame->extended_data[0]);
    const float* right = channels < 2 ? left : planar ? reinterpret_cast<const float*>(frame->extended_data[1]) : left + 1;
    const int step = planar ? 1 : channels;
    for (int done = 0; done < frame->nb_samples && !Stopped() && !dropSound_.load(std::memory_order_acquire);)
    {
        const int room = static_cast<int>(kSoundFrames - SoundWaiting());
        const int n = std::min(frame->nb_samples - done, room);
        if (n == 0)
        {
            host_.sleep(kIdleUs);
            continue;
        }
        uint32_t at = soundIn_.load(std::memory_order_relaxed);
        for (int i = done; i < done + n; ++i, ++at)
        {
            int16_t* to = &sound_[(at % kSoundFrames) * 2u];
            to[0] = ToPcm(left[i * step]);
            to[1] = ToPcm(right[i * step]);
        }
        soundIn_.store(at, std::memory_order_release);
        done += n;
    }
}

uint32_t BinkPipeline::TakeSound(int16_t* to, uint32_t frames)
{
    const uint32_t n = std::min(frames, SoundWaiting());
    uint32_t at = soundOut_.load(std::memory_order_relaxed);
    for (uint32_t i = 0u; i < n; ++i, ++at)
        std::memcpy(to + i * 2u, &sound_[(at % kSoundFrames) * 2u], 4u);
    soundOut_.store(at, std::memory_order_release);
    return n;
}

// ---------------------------------------------------------------------------------------------------------
// Workers
// ---------------------------------------------------------------------------------------------------------
void BinkPipeline::RunWorker(int worker)
{
    while (!Stopped())
    {
        AVPacket* packet = nullptr;
        int64_t number = -1;
        const bool last = readerDone_.load(std::memory_order_acquire); // before the look at the queue
        {
            const std::lock_guard<ShortLock> hold(lock_);
            // A picture's memory is free when it has left the screen and the one after it no longer builds on it
            const int64_t old = next_ - count_;
            const bool room = old < 0 || (old < shown_.load(std::memory_order_acquire) && old + 1 < Finished());
            if (waiting_ > 0u && room)
            {
                packet = packets_[first_];
                first_ = (first_ + 1u) % kPackets;
                --waiting_;
                bytes_ -= static_cast<uint32_t>(packet->size);
                number = next_++;
                for (std::atomic<int>& rows : pictures_[number % count_].rows)
                    rows.store(0, std::memory_order_release);
            }
            else if (last && waiting_ == 0u)
                break;
        }
        if (!packet)
        {
            host_.sleep(kIdleUs);
            continue;
        }
        Decode(worker, number, packet);
        av_packet_free(&packet);
    }
    if (!Stopped() && readerDone_.load(std::memory_order_acquire))
    {
        int64_t all;
        {
            const std::lock_guard<ShortLock> hold(lock_);
            all = next_;
        }
        while (!Stopped() && Finished() < all) // another worker is still at the last one
            host_.sleep(kIdleUs);
        over_.store(true, std::memory_order_release);
    }
}

void BinkPipeline::WaitRows(void* opaque, int plane, int rows)
{
    Job& job = *static_cast<Job*>(opaque);
    const std::atomic<int>& have = job.from->rows[plane];
    if (have.load(std::memory_order_acquire) >= rows)
        return;
    const BinkPipeline& self = *job.self;
    const uint64_t from = self.host_.micros();
    while (have.load(std::memory_order_acquire) < rows && !self.Stopped())
        self.host_.sleep(kRowWaitUs);
    job.waitedUs += self.host_.micros() - from;
}

void BinkPipeline::DoneRows(void* opaque, int plane, int rows)
{
    static_cast<Job*>(opaque)->to->rows[plane].store(rows, std::memory_order_release);
}

void BinkPipeline::Fill(Job& job)
{
    for (int plane = 0; plane < 3; ++plane)
    {
        const int have = job.to->rows[plane].load(std::memory_order_relaxed), all = Rows(plane);
        if (have >= all)
            continue;
        const size_t row = static_cast<size_t>(plane == 0 ? width_ : width_ / 2u) * 8u;
        uint8_t* to = job.to->planes[plane] + row * static_cast<size_t>(have);
        const size_t bytes = row * static_cast<size_t>(all - have);
        if (job.from)
        {
            WaitRows(&job, plane, all);
            std::memcpy(to, job.from->planes[plane] + row * static_cast<size_t>(have), bytes);
        }
        else
            std::memset(to, plane == 0 ? 16 : 128, bytes); // black
        DoneRows(&job, plane, all);
    }
}

void BinkPipeline::Decode(int worker, int64_t number, AVPacket* packet)
{
    Job job;
    job.self = this;
    job.to = &pictures_[number % count_];
    job.from = number > 0 ? &pictures_[(number - 1) % count_] : nullptr;
    BinkRows rows = {};
    for (int i = 0; i < 3; ++i)
    {
        rows.dst[i] = job.to->planes[i];
        rows.ref[i] = job.from ? job.from->planes[i] : nullptr;
        rows.linesize[i] = static_cast<int>(i == 0 ? width_ : width_ / 2u);
    }
    rows.opaque = &job;
    rows.wait = WaitRows;
    rows.done = DoneRows;

    const uint64_t from = host_.micros();
    const bool good = packet->size > 0 && (packet->flags & AV_PKT_FLAG_CORRUPT) == 0 &&
                      avcodec_bink_decode_rows(video_[worker], packet->data, packet->size, &rows) >= 0;
    Fill(job);
    const uint64_t us = host_.micros() - from, work = us - std::min(us, job.waitedUs);
    while (Finished() < number && !Stopped()) // in their order
        host_.sleep(kRowWaitUs);
    {
        const std::lock_guard<ShortLock> hold(lock_);
        ++times_.pictures;
        times_.damaged += good ? 0u : 1u;
        times_.sumUs += work;
        times_.longestUs = std::max(times_.longestUs, work);
        ++times_.halfMs[std::min<uint64_t>(work / 500u, 399u)];
    }
    if (!Stopped())
        finished_.store(number + 1, std::memory_order_release);
}

BinkPipeline::WorkTimes BinkPipeline::Times() const
{
    const std::lock_guard<ShortLock> hold(lock_);
    return times_;
}

} // namespace fuelgx

#endif
