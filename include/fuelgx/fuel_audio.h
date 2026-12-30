// fuelgx/fuel_audio.h
//
// Stage E4b: Portable C++17 & PS Vita sceAudioOut sound subsystem for FUEL:
//   1. RIFF .wav parser & < 64 KiB disk-streamed WavStream (MUSIC/*.wav: 8/16-bit PCM 0x0001 & Xbox IMA ADPCM 0x0069)
//   2. Xbox IMA ADPCM (0x0069) block decoder and encoder
//   3. .DPC Sound_Z (classCrc == 0x329ECCE8) inline + +0x720 RS-streamed loader (0x00883680 / 0x008836B0) + procedural 4-stroke engine loop
//   4. 64-voice + 1 BGM-stream 48 kHz stereo linear-interpolated AudioMixer, UpdateVehicleEngineAudio, and PS Vita sceAudioOut VitaAudioDriver
//
// Compiles cleanly with 0 warnings on both 64-bit host and 32-bit PS Vita (-fno-exceptions -fno-rtti -Wall -Wextra).
// Zero retail game bytes, strings, or extracted assets are embedded in this file.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#ifdef __vita__
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#endif

namespace fuelgx
{

namespace platform
{
class Vfs;
} // namespace platform

// ---------------------------------------------------------------------------------------------------------
// 1. Constants & Audio Format Tags
// ---------------------------------------------------------------------------------------------------------

#ifndef FUELGX_SOUND_Z_CLASS_CRC_DEFINED
#define FUELGX_SOUND_Z_CLASS_CRC_DEFINED
constexpr uint32_t kClassCrcSoundZ = 0x329ECCE8u; // DpcNameId("Sound_Z")
#endif

constexpr uint16_t kWavFormatPcm       = 0x0001u; // Uncompressed 8-bit unsigned / 16-bit signed PCM
constexpr uint16_t kWavFormatXboxAdpcm = 0x0069u; // Xbox IMA ADPCM (36 bytes/ch block -> 64 samples/ch)


constexpr uint32_t kXboxAdpcmMonoBlockBytes  = 36u;
constexpr uint32_t kXboxAdpcmSamplesPerBlock = 64u;

constexpr uint32_t kAudioMixerSampleRate        = 48000u;
constexpr uint32_t kVitaAudioBlockFrames        = 512u;   // Multiple of SCE_AUDIO_MIN_LEN (64)
constexpr uint32_t kMaxAudioMixerVoices         = 64u;
constexpr uint32_t kWavStreamDefaultBufferBytes = 16384u; // 16 KiB read window (< 64 KiB total stream RAM)

constexpr size_t kVitaDpcSoundPcmBudgetBytes = 6u * 1024u * 1024u;
#ifdef __vita__
constexpr size_t kDefaultDpcSoundPcmBudgetBytes = kVitaDpcSoundPcmBudgetBytes;
#else
constexpr size_t kDefaultDpcSoundPcmBudgetBytes = 0u; // 0 = unlimited on host unless capped explicitly
#endif

// ---------------------------------------------------------------------------------------------------------
// 2. RIFF .wav Header Parser, cue/LIST(adtl/labl) Markers & Disk-Streamed WavStream (MUSIC/*.wav)
// ---------------------------------------------------------------------------------------------------------

struct WavCueMarker
{
    uint32_t nameCrc = 0;     // DpcNameId of the label
    uint32_t sampleFrame = 0; // Within the 'data' chunk
};

constexpr uint32_t kMaxWavCues = 640u;

struct WavCueTable
{
    std::vector<WavCueMarker> markers; // Labelled ones, by time

    int Find(uint32_t nameCrc, int from = 0) const;
    size_t HeapBytesUsed() const { return markers.capacity() * sizeof(WavCueMarker); }
};

struct WavHeaderInfo
{
    uint16_t formatTag = 0;       // 0x0001 (PCM) or 0x0069 (Xbox IMA ADPCM)
    uint16_t channels = 0;        // 1 (mono) or 2 (stereo)
    uint32_t sampleRate = 0;      // Hz (e.g. 32000 in retail MUSIC/*.wav)
    uint32_t avgBytesPerSec = 0;
    uint16_t blockAlign = 0;      // PCM: channels * (bitsPerSample / 8); Xbox ADPCM: 36 * channels
    uint16_t bitsPerSample = 0;   // PCM: 8 or 16; Xbox ADPCM: 4
    uint16_t samplesPerBlock = 0; // PCM: 1; Xbox ADPCM: 64
    uint32_t dataOffset = 0;      // Byte offset of 'data' chunk payload within file
    uint32_t dataBytes = 0;       // Payload byte length of 'data' chunk (ignores trailing cue/LIST/acid/bmpi/bmpm)
    uint32_t totalFrames = 0;     // Total decoded PCM frames in 'data' chunk
    bool valid = false;
};

// Parses RIFF/WAVE 'fmt ' and 'data' chunks from an in-memory WAV buffer, skipping unknown/trailing chunks.
// Optionally parses RIFF 'cue ' and 'LIST'/'adtl' ('labl') markers into `outCues` (< 8 KiB).
bool ParseWavHeader(const uint8_t* data, size_t size, WavHeaderInfo* out, WavCueTable* outCues = nullptr);

// Parses RIFF/WAVE 'fmt ' and 'data' chunks directly from disk without loading the audio payload into RAM.
// Optionally parses RIFF 'cue ' and 'LIST'/'adtl' ('labl') markers into `outCues` (< 8 KiB).
bool ParseWavHeaderFromFile(const char* path, WavHeaderInfo* out, WavCueTable* outCues = nullptr);

class WavStream
{
public:
    WavStream() = default;
    ~WavStream();

    WavStream(const WavStream&) = delete;
    WavStream& operator=(const WavStream&) = delete;

    // Opens a .wav file on disk (`FILE*` on host, `sceIoOpen`/`sceIoRead`/`sceIoLseek` on `__vita__`)
    // using a small aligned read buffer (clamped to [1024..32768] bytes, < 64 KiB total heap).
    bool Open(const char* path, bool loop = true, uint32_t readBufferBytes = kWavStreamDefaultBufferBytes);

    // Opens a .wav image from an external memory slice (for unit tests) using the same chunked block decoder.
    bool OpenMemory(const uint8_t* wavBytes, size_t wavSize, bool loop = true,
                    uint32_t readBufferBytes = kWavStreamDefaultBufferBytes);

    void Close();

    // The sound comes from here instead of the file, until Close: writes at least `least` and at most `most` bytes from
    // `offset` of the sound on to `to` and returns how many; 0 = failed. For music read ahead (music_store.h).
    using Source = uint32_t (*)(void* user, uint32_t offset, uint8_t* to, uint32_t least, uint32_t most);
    void SetSource(Source source, void* user) { source_ = source, sourceUser_ = user; }

    bool IsOpen() const { return isOpen_; }
    bool IsFinished() const { return !isOpen_ || finished_; }
    bool IsLooping() const { return looping_; }
    void SetLooping(bool loop) { looping_ = loop; if (loop && isOpen_) finished_ = false; }

    bool SeekToSampleFrame(uint32_t frame);

    const WavHeaderInfo& Info() const { return info_; }
    const WavCueTable& Cues() const { return cues_; }
    uint32_t CurrentSampleFrame() const { return currentSampleFrame_; }

    // Reads up to `maxFrames` native-rate frames (`info_.channels` int16_t samples per frame).
    // Wraps seamlessly across loop boundaries when `IsLooping() == true`.
    uint32_t ReadFrames(int16_t* dstSamples, uint32_t maxFrames);

    // Reads up to `maxFrames` native-rate interleaved stereo `[L, R]` int16_t frames (duplicating mono to L & R).
    uint32_t ReadStereoFrames(int16_t* dstLR, uint32_t maxFrames);

    // Total heap bytes owned by internal streaming buffers (guaranteed < 64 KiB).
    size_t HeapBytesUsed() const;
    size_t CueHeapBytesUsed() const { return cues_.HeapBytesUsed(); }
    uint32_t LoopCount() const { return loopCount_; }
    uint64_t TotalFramesRead() const { return totalFramesRead_; }

private:
    bool InitBuffers(uint32_t requestedReadBytes);
    bool SeekDataOffset(uint32_t relByteOffset);
    uint32_t ReadRawDataBytes(uint8_t* dst, uint32_t byteCount);
    bool RefillDecodedStage();

    WavHeaderInfo info_ = {};
    WavCueTable cues_;
#ifdef __vita__
    int vitaFd_ = -1;
#else
    void* hostFile_ = nullptr;
#endif
    const uint8_t* memData_ = nullptr;
    size_t memSize_ = 0;
    Source source_ = nullptr;
    void* sourceUser_ = nullptr;

    bool isOpen_ = false;
    bool looping_ = true;
    bool finished_ = false;

    uint32_t alignedDataBytes_ = 0; // Block-aligned playable byte length inside 'data' chunk
    uint32_t dataCursorBytes_ = 0;  // Current read offset within [0, alignedDataBytes_)
    uint32_t currentSampleFrame_ = 0;

    std::vector<uint8_t> rawBuf_;
    uint32_t rawBufValid_ = 0;
    uint32_t rawBufPos_ = 0;

    std::vector<int16_t> stageSamples_; // Decoded native-channel frame staging buffer
    uint32_t stageFrameCount_ = 0;
    uint32_t stageFramePos_ = 0;

    uint32_t loopCount_ = 0;
    uint64_t totalFramesRead_ = 0;
};

// ---------------------------------------------------------------------------------------------------------
// 3. Xbox IMA ADPCM (0x0069) Codec
// ---------------------------------------------------------------------------------------------------------

// Decodes 36-byte mono Xbox IMA ADPCM blocks (int16_t predictor, uint8_t stepIndex [0..88], uint8_t reserved,
// 32 nibble bytes low-nibble-first -> 64 signed int16_t mono samples per block). Returns samples written.
size_t DecodeXboxImaAdpcmMono(const uint8_t* src, size_t srcBytes, int16_t* dstSamples, size_t maxDstSamples);

// Decodes 72-byte stereo Xbox IMA ADPCM blocks (2x 4-byte headers + 8x (4B L + 4B R) -> 64 stereo frames/block).
// Returns stereo frames written to `dstLR` (`2 * frames` int16_t values).
size_t DecodeXboxImaAdpcmStereo(const uint8_t* src, size_t srcBytes, int16_t* dstLR, size_t maxDstFrames);

// Encodes 64 signed 16-bit mono PCM samples into one 36-byte Xbox IMA ADPCM block.
void EncodeXboxImaAdpcmMonoBlock(const int16_t samples64[kXboxAdpcmSamplesPerBlock],
                                 uint8_t outBlock36[kXboxAdpcmMonoBlockBytes],
                                 int* ioStepIndex = nullptr);

// ---------------------------------------------------------------------------------------------------------
// 4. .DPC Sound_Z (classCrc == 0x329ECCE8) Loader & Procedural Engine Generator
// ---------------------------------------------------------------------------------------------------------

enum SoundZFlags : uint16_t
{
    kSoundZFlag16Bit   = 0x0001u, // 16-bit signed PCM (else 8-bit unsigned PCM)
    kSoundZFlagLooping = 0x0002u, // DSBPLAY_LOOPING
    kSoundZFlagStereo  = 0x0004u, // Stereo 2ch (else mono 1ch)
};

struct DpcSoundClip
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    uint32_t sampleRate = 0;
    uint32_t rawDataSize = 0;     // Declared PCM payload size in archive bytes
    uint16_t flags = 0;           // SoundZFlags bitmask
    uint16_t channels = 1;        // 1 or 2
    uint16_t bitsPerSample = 16;  // Source bit depth in archive (8 or 16)
    bool looping = false;         // (flags & kSoundZFlagLooping) != 0
    bool headerLoaded = false;
    bool pcmLoaded = false;
    bool wasStreamed = false;
    bool wasRsCompressed = false;
    uint32_t frameCount = 0;      // Decoded PCM frames in `samples` (`samples.size() / channels`)
    std::vector<int16_t> samples; // Signed 16-bit PCM (interleaved [L, R] when channels == 2)
};

struct DpcSoundBank
{
    char versionString[256] = {};
    bool isLegacy07 = false;
    uint32_t blockCount = 0;
    uint32_t totalObjects = 0;
    uint32_t streamedObjects = 0;
    uint32_t loadedClipCount = 0;
    uint32_t budgetSkippedClips = 0;
    size_t totalPcmBytes = 0;
    uint32_t framingErrors = 0;
    uint32_t decompressionErrors = 0;
    uint32_t payloadParseErrors = 0;

    std::vector<DpcSoundClip> clips;

    const DpcSoundClip* FindByLinkId(uint32_t linkId) const;
    const DpcSoundClip* FindByNameCrc(uint32_t nameCrc) const;
};

// Direct slice parsers for Sound_Z::LoadHeader (0x00883680) and Sound_Z::Load PCM body (0x008836B0).
bool ParseSoundZHeaderPayload(const uint8_t* hdr, size_t hdrSize, DpcSoundClip* out, bool legacy07 = false,
                              bool* outNeedsBodyMeta = nullptr);
bool DecodeSoundZPcmPayload(const uint8_t* pcmBytes, size_t pcmByteCount, DpcSoundClip* ioClip);

// Loads Sound_Z records from a .DPC BigFile (both inline bodies and +0x720 RS/raw streaming bank records).
// When `maxTotalPcmBytes > 0`, caps decoded PCM RAM usage while prioritizing looping engine clips & compact one-shots.
bool LoadDpcSoundsFromMemory(const uint8_t* data, size_t size, DpcSoundBank* out,
                             size_t maxTotalPcmBytes = kDefaultDpcSoundPcmBudgetBytes);
bool LoadDpcSoundsFromFile(const char* path, DpcSoundBank* out,
                           size_t maxTotalPcmBytes = kDefaultDpcSoundPcmBudgetBytes);

// Selects a loaded looping vehicle engine clip (or fallback clip) for `vehicleIndex`.
const DpcSoundClip* SelectVehicleEngineClip(const DpcSoundBank& bank, uint32_t vehicleIndex = 0);

// Selects a loaded non-looping one-shot vehicle/world SFX clip for `sfxIndex`.
const DpcSoundClip* SelectVehicleSfxClip(const DpcSoundBank& bank, uint32_t sfxIndex = 0);

// Generates a seamless, click-free multi-harmonic 4-stroke off-road engine loop calibrated for `referenceRpm` (2600 RPM).
bool BuildProceduralEngineClip(DpcSoundClip* out, uint32_t sampleRate = 44100u, float referenceRpm = 2600.0f);

// ---------------------------------------------------------------------------------------------------------
// 5. Software Mixer (AudioMixer), Vehicle Engine Controller, & Vita sceAudioOut Driver
// ---------------------------------------------------------------------------------------------------------

using VoiceId = int32_t;
constexpr VoiceId kInvalidVoiceId = -1;

enum class AudioBus : uint8_t
{
    Music  = 0,
    Sfx    = 1,
    Dialog = 2,
};

struct AudioTelemetry
{
    uint64_t totalFramesMixed = 0;
    uint64_t nonSilentFrames = 0;
    int32_t peakAbsSample = 0;
    uint32_t activeVoiceCount = 0;
    bool portOpen = false;
    uint32_t musicUnderruns = 0;  // Blocks in which the music was not there in time
    uint64_t mixMicros = 0;       // Spent in MixStereoFrames; Vita only
    uint32_t mixMicrosMax = 0;    // Longest call
    uint32_t lockWaits = 0;       // Times another thread than the audio's found the mixer busy; Vita only
    uint32_t lockWaitMicrosMax = 0;
};

// Decoded music on its way from the thread that reads it to the mixer: one writer, one reader, stereo at the file's rate.
class MusicRing
{
public:
    static constexpr uint32_t kFrames = 16384u; // Half a second at 32 kHz

    // Writer
    uint32_t Free() const { return kFrames - (head_ - tail_.load(std::memory_order_acquire)); }
    void Write(const int16_t* lr, uint32_t frames); // At most Free()
    // Everything written so far is not to be heard any more. What follows has this rate; 0 = silence.
    void Restart(uint32_t sampleRate);
    // Before it is attached. The mixer begins only with this many frames there. Should they run out nevertheless, it fades
    // out before the last one and in again once as many are there: one gap instead of many. 0 = play whatever there is.
    void SetReserve(uint32_t frames) { reserve_ = frames < kFrames ? frames : kFrames; }
    // Frames ever written: the place of the next one
    uint32_t Head() const { return written_.load(std::memory_order_acquire); }
    // The music ends at this place, at most Head(): up to it it is played without a fade, nothing behind it is heard, and it
    // is no gap. Without effect when the mixer is past it already. Not by two threads at once.
    void EndAt(uint32_t place)
    {
        end_.store(place, std::memory_order_relaxed);
        ends_.store(true, std::memory_order_release);
    }
    void NoEnd() { ends_.store(false, std::memory_order_release); }
    bool Before(uint32_t place) const { return static_cast<int32_t>(place - tail_.load(std::memory_order_acquire)) >= 0; }
    bool Ending() const { return ends_.load(std::memory_order_acquire) && Before(end_.load(std::memory_order_relaxed)); }
    bool Ended() const { return Ending() && end_.load(std::memory_order_relaxed) == tail_.load(std::memory_order_acquire); }

    // Reader; Peek gives up to `frames` frames in one piece
    uint32_t Rate(bool* fresh); // `fresh`: a restart since the last call
    uint32_t Peek(const int16_t** lr, uint32_t frames) const;
    uint32_t Filled() const
    {
        const uint32_t to = Ending() ? end_.load(std::memory_order_relaxed) : written_.load(std::memory_order_acquire);
        return to - tail_.load(std::memory_order_relaxed);
    }
    uint32_t Reserve() const { return reserve_; }
    void Drop(uint32_t frames) { tail_.store(tail_.load(std::memory_order_relaxed) + frames, std::memory_order_release); }

private:
    int16_t frames_[kFrames * 2u] = {};
    uint32_t head_ = 0u;                 // The writer's own
    std::atomic<uint32_t> written_{0u};  // head_ for the reader
    std::atomic<uint32_t> tail_{0u};
    std::atomic<uint32_t> restarts_{0u}, start_{0u}, rate_{0u};
    std::atomic<uint32_t> end_{0u};
    std::atomic<bool> ends_{false};
    uint32_t reserve_ = 0u;
    uint32_t seen_ = 0u, seenRate_ = 0u; // The reader's own
};

// A time in which the music was to be heard and was not there. What it says before its first frame, and silence that is
// meant (no file, a restart), is none.
struct MusicGap
{
    uint64_t begin = 0u;  // In mixed frames (AudioTelemetry::totalFramesMixed); its first piece fades out
    uint32_t frames = 0u;
    bool heard = false;   // The volume was up. Otherwise nobody can have missed it
    bool closed = false;  // It ended with the music, which did not come back
    uint32_t reserve = 0u; // Of its ring, which tells whose music it was: only the generated one has any
};

class AudioMixer
{
public:
    AudioMixer();
    ~AudioMixer();

    AudioMixer(const AudioMixer&) = delete;
    AudioMixer& operator=(const AudioMixer&) = delete;

    void Reset();

    // Starts playback of an in-memory DpcSoundClip or raw signed 16-bit PCM buffer (`samples` must outlive playback).
    VoiceId PlayClip(const DpcSoundClip& clip, AudioBus bus = AudioBus::Sfx,
                     float gain = 1.0f, float pitch = 1.0f, float pan = 0.0f);
    VoiceId PlayClip(const DpcSoundClip* clip, AudioBus bus = AudioBus::Sfx,
                     float gain = 1.0f, float pitch = 1.0f, float pan = 0.0f);
    VoiceId PlayPcm(const int16_t* samples, uint32_t frameCount, uint16_t channels, uint32_t sampleRate,
                    bool loop, AudioBus bus = AudioBus::Sfx,
                    float gain = 1.0f, float pitch = 1.0f, float pan = 0.0f);

    bool StopVoice(VoiceId id);
    void StopAllVoices();
    bool IsVoiceActive(VoiceId id) const;

    bool SetVoicePitch(VoiceId id, float pitch);
    bool SetVoiceGain(VoiceId id, float gain);
    bool SetVoicePan(VoiceId id, float pan); // [-1.0 = full left, 0.0 = center, +1.0 = full right]
    bool SetVoiceLooping(VoiceId id, bool loop);

    float GetVoicePitch(VoiceId id) const;

    // The ring belongs to the caller. `gain` is glided to.
    void AttachMusic(MusicRing* ring);
    MusicRing* AttachedMusic() const;
    void SetMusicStreamGain(float gain);
    // Gaps that are over, since the program began. Without the lock: to be asked every frame.
    uint32_t MusicGaps() const { return musicGaps_.load(std::memory_order_acquire); }
    // Number `n` of them, from 0; false when it is not among the last kMusicGapsKept.
    static constexpr uint32_t kMusicGapsKept = 8u;
    bool GetMusicGap(uint32_t n, MusicGap* out) const;

    // Master & per-bus gain controls (clamped to [0.0..4.0]).
    void SetMasterGain(float gain);
    void SetBusGain(AudioBus bus, float gain);
    void SetMusicGain(float gain) { SetBusGain(AudioBus::Music, gain); }
    void SetSfxGain(float gain) { SetBusGain(AudioBus::Sfx, gain); }
    void SetDialogGain(float gain) { SetBusGain(AudioBus::Dialog, gain); }

    // Mixes `frames` 48000 Hz stereo interleaved int16_t frames (`2 * frames` samples) into `dstLR`.
    void MixStereoFrames(int16_t* dstLR, uint32_t frames);

    void SetPortOpen(bool open);
    AudioTelemetry GetTelemetry() const;
    void ResetTelemetry();

    // Many voice changes under one lock, so that a frame waits for the audio thread at most once.
    class Batch
    {
    public:
        explicit Batch(AudioMixer* mixer) : mixer_(mixer) { mixer_->Lock(); }
        ~Batch() { mixer_->Unlock(); }
        Batch(const Batch&) = delete;
        Batch& operator=(const Batch&) = delete;

        bool Playing(VoiceId id) const { return mixer_->ResolveVoiceUnlocked(id) != nullptr; }
        // Exactly one of `pcm` and `adpcm` is set.
        VoiceId Play(const int16_t* pcm, const uint8_t* adpcm, uint32_t frameCount, uint32_t sampleRate, bool loop,
                     float gain, float pitch, float pan)
        {
            return mixer_->PlayUnlocked(pcm, adpcm, frameCount, 1u, sampleRate, loop, AudioBus::Sfx, gain, pitch, pan);
        }
        void Stop(VoiceId id) { mixer_->StopUnlocked(id); }
        void Set(VoiceId id, float gain, float pitch, float pan);

    private:
        AudioMixer* mixer_;
    };

    void Lock() const;
    void Unlock() const;

private:
    struct VoiceSlot
    {
        bool active = false;
        bool looping = false;
        AudioBus bus = AudioBus::Sfx;
        uint16_t channels = 1;
        uint32_t sampleRate = 44100;
        uint32_t frameCount = 0;
        const int16_t* samples = nullptr; // PCM16, or
        const uint8_t* adpcm = nullptr;   // ADPCM blocks, mono
        uint64_t cursor = 0;              // Source frame in 32.32
        uint32_t decodedBlock = UINT32_MAX;
        int16_t decoded[kXboxAdpcmSamplesPerBlock + 1u] = {}; // That block and the first sample behind it
        float currentGain = 1.0f;
        float targetGain = 1.0f;
        float currentPitch = 1.0f;
        float targetPitch = 1.0f;
        float pan = 0.0f;
        uint16_t generation = 1;
        uint64_t spawnSerial = 0;
    };

    VoiceSlot* ResolveVoiceUnlocked(VoiceId id);
    const VoiceSlot* ResolveVoiceUnlocked(VoiceId id) const;
    VoiceId PlayUnlocked(const int16_t* pcm, const uint8_t* adpcm, uint32_t frameCount, uint16_t channels,
                         uint32_t sampleRate, bool loop, AudioBus bus, float gain, float pitch, float pan);
    bool StopUnlocked(VoiceId id);
    static void MixVoice(VoiceSlot* voice, float* accumLR, uint32_t frames, float busGain);
    static bool MixVoiceSpan(VoiceSlot* voice, float* accumLR, uint32_t frames, float pitch, float gainL, float gainR,
                             float stepL, float stepR);
    static void EndVoice(VoiceSlot* voice);
    uint32_t CountActiveVoicesUnlocked() const;
    static constexpr uint32_t kMixPieceFrames = 256u;
    void MixPieceUnlocked(int16_t* dstLR, uint32_t frames); // At most kMixPieceFrames

    void LockForMixing() const;

#ifdef __vita__
    mutable SceKernelLwMutexWork lwMutex_ = {};
    bool lwMutexValid_ = false;
#else
    mutable std::atomic_flag spinLock_ = ATOMIC_FLAG_INIT;
#endif

    VoiceSlot voices_[kMaxAudioMixerVoices] = {};
    uint64_t nextSpawnSerial_ = 1;

    void MixMusic(float* accumLR, uint32_t frames);

    MusicRing* music_ = nullptr;
    float musicGain_ = 1.0f, musicTarget_ = 1.0f;
    uint32_t musicPhase_ = 2u << 16; // 16.16, from the first to the second frame of the pair
    int16_t musicPair_[4] = {};
    bool musicRunning_ = false;
    bool musicDry_ = false; // It ran out and waits for the reserve of its ring

    void BeginMusicGap();
    void EndMusicGap(bool closed);
    MusicGap gap_, lastGaps_[kMusicGapsKept];
    bool inGap_ = false;
    std::atomic<uint32_t> musicGaps_{0u};

    float limiterGain_ = 1.0f;
    float masterGain_ = 1.0f;
    float busGains_[3] = {1.0f, 1.0f, 1.0f}; // Music, Sfx, Dialog

    mutable AudioTelemetry telemetry_ = {}; // Lock counts its waits
};

// Modulates vehicle engine voice pitch (`rpm / 2600.0f` clamped `[0.45f..2.35f]`) and load-dependent gain smoothly.
void UpdateVehicleEngineAudio(AudioMixer* mixer, VoiceId engineVoice, float rpm, float throttle,
                              float speedKmh, bool onRoad);

class VitaAudioDriver
{
public:
    VitaAudioDriver() = default;
    ~VitaAudioDriver();

    VitaAudioDriver(const VitaAudioDriver&) = delete;
    VitaAudioDriver& operator=(const VitaAudioDriver&) = delete;

    // On PS Vita (__vita__): opens SCE_AUDIO_OUT_PORT_TYPE_MAIN (512 frames, 48000 Hz, stereo), sets 0 dB L/R volume,
    // and starts the double-buffered background pump thread. Degrades gracefully without crashing if headless.
    // On host: binds `mixer` in headless mode so PumpHostFrames / GetTelemetry work identically in tests.
    bool Init(AudioMixer* mixer);
    void Shutdown();

    bool IsInitialized() const { return initialized_; }
    bool IsPortOpen() const { return portOpen_.load(std::memory_order_relaxed); }
    int GetLastSceError() const { return lastSceError_.load(std::memory_order_relaxed); }

    AudioTelemetry GetTelemetry() const;

    // Mixes one block on host or degraded headless mode (no-op if background hardware thread is actively pumping).
    void PumpHostFrames(int16_t* optionalCopyLR = nullptr, uint32_t frames = kVitaAudioBlockFrames);

private:
#ifdef __vita__
    static int AudioThreadEntry(SceSize args, void* argp);
    void AudioThreadLoop();

    int port_ = -1;
    SceUID threadId_ = -1;
#endif
    AudioMixer* mixer_ = nullptr;
    alignas(64) int16_t doubleBuffer_[2][kVitaAudioBlockFrames * 2] = {};
    uint32_t activeBufferIdx_ = 0;
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> portOpen_{false};
    std::atomic<int> lastSceError_{0};
    bool initialized_ = false;
};

} // namespace fuelgx
