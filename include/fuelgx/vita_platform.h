// fuelgx/vita_platform.h
//
// LIBVITA_Common platform abstraction and middleware stubs (Stage E3.3).
// Portable across PS Vita (__vita__) and POSIX hosts (macOS/Linux) for host tests.
// Built with -std=c++17 -fno-exceptions -fno-rtti.

#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace fuelgx
{
namespace platform
{

// Default data root on PS Vita (staged from retail FUEL install by host scripts).
inline constexpr const char* kDefaultVitaDataRoot = "ux0:/data/fuel";
inline constexpr const char* kDefaultSaveSubdir = "saves";

// ---- Case-insensitive Virtual File System --------------------------------------------------------------------------
class Vfs
{
public:
    explicit Vfs(const char* rootPath = kDefaultVitaDataRoot);

    void SetRoot(const char* rootPath);
    const std::string& Root() const { return root_; }

    // Drops cached directory listings (call after creating files/directories externally).
    void ClearCache();

    // Normalizes '\' -> '/', collapses redundant '/' and '.', clamps '..' to root, strips leading '/'.
    static std::string NormalizeVirtualPath(const char* virtualPath);

    // Resolves a virtual path case-insensitively beneath Root().
    // Returns true if the target exists on disk (file or directory) and writes the real path to resolvedOut.
    bool ResolvePath(const char* virtualPath, std::string* resolvedOut);

    // Returns true if virtualPath resolves to an existing regular file.
    bool FileExists(const char* virtualPath);

    // Returns true if virtualPath resolves to an existing directory.
    bool DirExists(const char* virtualPath);

    // Reads an entire file into outBytes. Returns false if missing or unreadable.
    bool ReadFileBytes(const char* virtualPath, std::vector<uint8_t>* outBytes);

    // Reads an entire file into outText (raw bytes preserved, e.g. Latin-1 .tsc scripts).
    bool ReadFileText(const char* virtualPath, std::string* outText);

    // Ensures <Root>/<subDir> exists (creating intermediate directories as needed).
    bool EnsureSaveDir(const char* subDir = kDefaultSaveSubdir);

    // Returns the normalized path to <Root>/<subDir>.
    std::string GetSaveDir(const char* subDir = kDefaultSaveSubdir) const;

    // Statistics for diagnostics / boot probes.
    uint32_t CachedDirCount() const { return static_cast<uint32_t>(dirCache_.size()); }
    uint32_t ResolveHitCount() const { return resolveHits_; }
    uint32_t ResolveMissCount() const { return resolveMisses_; }

private:
    struct DirCacheEntry
    {
        bool valid = false;
        // lowercase entry name -> actual on-disk entry name
        std::unordered_map<std::string, std::string> entries;
    };

    const DirCacheEntry& GetOrLoadDir(const std::string& realDirPath);
    static bool PathIsRegularFile(const std::string& realPath);
    static bool PathIsDirectory(const std::string& realPath);
    static bool MakeDirSingle(const std::string& realPath);
    static std::string ToLowerAscii(const std::string& s);
    static std::string JoinPath(const std::string& base, const std::string& child);

    std::string root_;
    std::unordered_map<std::string, DirCacheEntry> dirCache_;
    uint32_t resolveHits_ = 0;
    uint32_t resolveMisses_ = 0;
};

// ---- High-resolution timing ----------------------------------------------------------------------------------------
// Monotonic process time in microseconds (sceKernelGetProcessTimeWide on Vita, CLOCK_MONOTONIC on POSIX).
uint64_t GetProcessTimeMicros();

// Microseconds that the calling thread has run: other threads and processes do not count. 0 where the system does not say.
uint64_t GetThreadTimeMicros();

// Monotonic elapsed seconds since first call (double precision, matching EngineMain 0x00830710 semantics).
double GetTimeSeconds();

// Cooperative sleep in microseconds.
void SleepMicros(uint32_t micros);

// ---- Controller input (mapped to Zouna / XInput actions) -----------------------------------------------------------
enum PadAction : uint32_t
{
    kPadNone     = 0,
    kPadUp       = 1u << 0,
    kPadDown     = 1u << 1,
    kPadLeft     = 1u << 2,
    kPadRight    = 1u << 3,
    kPadConfirm  = 1u << 4,  // Vita Cross  / XInput A
    kPadBack     = 1u << 5,  // Vita Circle / XInput B
    kPadSquare   = 1u << 6,  // Vita Square / XInput X
    kPadTriangle = 1u << 7,  // Vita Triangle / XInput Y
    kPadL1       = 1u << 8,
    kPadR1       = 1u << 9,
    kPadStart    = 1u << 10, // Pause / menu confirm
    kPadSelect   = 1u << 11,
};

struct PadState
{
    uint32_t rawButtons = 0;
    uint32_t held = 0;      // PadAction bitmask currently held
    uint32_t pressed = 0;   // PadAction bitmask newly pressed this poll
    uint32_t released = 0;  // PadAction bitmask newly released this poll
    float lx = 0.0f;        // Left stick X in [-1, 1] after deadzone
    float ly = 0.0f;        // Left stick Y in [-1, 1] after deadzone (-1 up, +1 down)
    float rx = 0.0f;        // Right stick X in [-1, 1], no deadzone: the camera has its own (RetailLookAxis)
    float ry = 0.0f;        // Right stick Y in [-1, 1], likewise
    bool connected = false;

    bool IsHeld(PadAction a) const { return (held & static_cast<uint32_t>(a)) != 0; }
    bool WasPressed(PadAction a) const { return (pressed & static_cast<uint32_t>(a)) != 0; }
    bool NavUp() const { return IsHeld(kPadUp) || ly < -0.5f; }
    bool NavDown() const { return IsHeld(kPadDown) || ly > 0.5f; }
    bool NavLeft() const { return IsHeld(kPadLeft) || lx < -0.5f; }
    bool NavRight() const { return IsHeld(kPadRight) || lx > 0.5f; }
};

inline constexpr float kDefaultStickDeadzone = 0.20f;

// Applies radial + axial deadzone to an 8-bit Vita analog stick pair (0..255, center 128).
void ApplyStickDeadzone(uint8_t rawX, uint8_t rawY, float deadzone, float* outX, float* outY);

// Initializes controller analog sampling mode. Returns true on success.
bool InitController();

// Polls current pad state, updating held/pressed/released relative to *state's previous held mask.
bool PollPadState(PadState* state, int port = 0);

// Host-only test helper: injects a synthetic button mask and analog stick values for the next PollPadState call.
void InjectHostPadInput(uint32_t actionMask, uint8_t lx = 128, uint8_t ly = 128, uint8_t rx = 128, uint8_t ry = 128);

// ---- Middleware stubs (SecuROM, XLive, Bink, DirectSound, ODBC32, AVIFIL32) ----------------------------------------
namespace stubs
{

struct XLiveState
{
    bool initialized = false;
    bool signedInOffline = false;
    uint32_t networkPeers = 0;
    std::string gamerTag;
};

struct BinkState
{
    bool initialized = false;
    uint32_t skippedCount = 0;
    std::vector<std::string> skippedMovies;
};

struct SoundStubState
{
    bool initialized = false;
    bool silentMode = true;
    uint32_t updateTicks = 0;
    double accumulatedSeconds = 0.0;
};

// SecuROM / single-instance checks (matching WinMain_Z.cpp: SecuROMCheck=true, RunningCheck=0).
bool SecuRomCheck();
uint32_t RunningCheck();

// XLive offline local-profile stub (replaces 81 xlive.dll symbols).
bool InitXLive(const char* localGamerTag = "FUEL_VITA");
bool IsXLiveSignedIn(uint32_t userIndex = 0);
uint32_t GetXLivePeerCount();
const XLiveState& GetXLiveState();

// Bink video playback stub (skips intro .bik movies cleanly and records skipped paths).
bool InitBink();
bool BinkPlayMovie(const char* moviePath);
const BinkState& GetBinkState();

// DirectSound silent audio device stub.
bool InitDirectSound();
void UpdateDirectSound(float dt);
const SoundStubState& GetSoundState();

// Dev-only Windows middleware compiled out / disabled cleanly.
bool IsOdbcEnabled();
bool IsAviCaptureEnabled();

// Convenience initializer & reset for all middleware stubs.
bool InitAllMiddlewareStubs(const char* localGamerTag = "FUEL_VITA");
void ResetAllMiddlewareStubs();

} // namespace stubs
} // namespace platform
} // namespace fuelgx
