// src/vita_platform.cpp
//
// LIBVITA_Common platform layer and middleware stubs (Stage E3.3).
// Portable across PS Vita (__vita__) and POSIX hosts (macOS/Linux).

#include "fuelgx/vita_platform.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef __vita__
#include <psp2/ctrl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif

namespace fuelgx
{
namespace platform
{

namespace
{

uint64_t g_startTimeMicros = 0;
bool g_startTimeInit = false;

bool g_ctrlInitialized = false;
#ifndef __vita__
uint32_t g_hostActionMask = 0;
uint8_t g_hostLx = 128;
uint8_t g_hostLy = 128;
uint8_t g_hostRx = 128;
uint8_t g_hostRy = 128;
#endif

stubs::XLiveState g_xliveState;
stubs::BinkState g_binkState;
stubs::SoundStubState g_soundState;

bool IsTrailingSlashRemovable(const std::string& path)
{
    if (path.empty() || path.back() != '/')
        return false;
    if (path.size() == 1)
        return false; // POSIX root "/"
    // Preserve Vita device roots like "ux0:/"
    if (path.size() >= 2 && path[path.size() - 2] == ':')
        return false;
    return true;
}

std::string CleanRootPath(const char* rootPath)
{
    if (!rootPath || !rootPath[0])
        return ".";
    std::string out(rootPath);
    for (char& c : out)
    {
        if (c == '\\')
            c = '/';
    }
    while (IsTrailingSlashRemovable(out))
        out.pop_back();
    return out;
}

} // namespace

// ---- Vfs -----------------------------------------------------------------------------------------------------------
Vfs::Vfs(const char* rootPath)
{
    SetRoot(rootPath);
}

void Vfs::SetRoot(const char* rootPath)
{
    root_ = CleanRootPath(rootPath);
    ClearCache();
}

void Vfs::ClearCache()
{
    dirCache_.clear();
}

std::string Vfs::ToLowerAscii(const std::string& s)
{
    std::string out = s;
    for (char& c : out)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::string Vfs::JoinPath(const std::string& base, const std::string& child)
{
    if (base.empty())
        return child;
    if (child.empty())
        return base;
    if (base.back() == '/' || base.back() == ':')
        return base + child;
    return base + "/" + child;
}

std::string Vfs::NormalizeVirtualPath(const char* virtualPath)
{
    if (!virtualPath || !virtualPath[0])
        return std::string();

    // Strip optional Zouna logical drive prefix like "DB:>" or "DF:>" if passed directly.
    const char* p = virtualPath;
    if ((p[0] == 'D' || p[0] == 'd') && (p[1] == 'B' || p[1] == 'b' || p[1] == 'F' || p[1] == 'f') &&
        p[2] == ':' && p[3] == '>')
    {
        p += 4;
    }

    std::vector<std::string> parts;
    std::string cur;
    for (; *p; ++p)
    {
        const char c = (*p == '\\') ? '/' : *p;
        if (c == '/')
        {
            if (!cur.empty())
            {
                if (cur == ".")
                {
                    // skip
                }
                else if (cur == "..")
                {
                    if (!parts.empty())
                        parts.pop_back();
                }
                else
                {
                    parts.push_back(cur);
                }
                cur.clear();
            }
        }
        else
        {
            cur.push_back(c);
        }
    }
    if (!cur.empty())
    {
        if (cur == "..")
        {
            if (!parts.empty())
                parts.pop_back();
        }
        else if (cur != ".")
        {
            parts.push_back(cur);
        }
    }

    std::string out;
    for (size_t i = 0; i < parts.size(); ++i)
    {
        if (i > 0)
            out.push_back('/');
        out += parts[i];
    }
    return out;
}

bool Vfs::PathIsRegularFile(const std::string& realPath)
{
#ifdef __vita__
    SceIoStat st;
    if (sceIoGetstat(realPath.c_str(), &st) < 0)
        return false;
    return SCE_S_ISREG(st.st_mode) != 0;
#else
    struct stat st;
    if (stat(realPath.c_str(), &st) != 0)
        return false;
    return S_ISREG(st.st_mode) != 0;
#endif
}

bool Vfs::PathIsDirectory(const std::string& realPath)
{
#ifdef __vita__
    SceIoStat st;
    if (sceIoGetstat(realPath.c_str(), &st) < 0)
        return false;
    return SCE_S_ISDIR(st.st_mode) != 0;
#else
    struct stat st;
    if (stat(realPath.c_str(), &st) != 0)
        return false;
    return S_ISDIR(st.st_mode) != 0;
#endif
}

bool Vfs::MakeDirSingle(const std::string& realPath)
{
    if (PathIsDirectory(realPath))
        return true;
#ifdef __vita__
    const int rc = sceIoMkdir(realPath.c_str(), 0777);
    return rc >= 0 || PathIsDirectory(realPath);
#else
    const int rc = mkdir(realPath.c_str(), 0755);
    return rc == 0 || PathIsDirectory(realPath);
#endif
}

const Vfs::DirCacheEntry& Vfs::GetOrLoadDir(const std::string& realDirPath)
{
    auto it = dirCache_.find(realDirPath);
    if (it != dirCache_.end())
        return it->second;

    DirCacheEntry entry;
#ifdef __vita__
    const SceUID dfd = sceIoDopen(realDirPath.c_str());
    if (dfd >= 0)
    {
        entry.valid = true;
        SceIoDirent dent;
        for (;;)
        {
            std::memset(&dent, 0, sizeof(dent));
            const int res = sceIoDread(dfd, &dent);
            if (res <= 0)
                break;
            if (dent.d_name[0] == '\0')
                continue;
            const std::string name(dent.d_name);
            if (name == "." || name == "..")
                continue;
            entry.entries.emplace(ToLowerAscii(name), name);
        }
        sceIoDclose(dfd);
    }
#else
    DIR* dir = opendir(realDirPath.c_str());
    if (dir != nullptr)
    {
        entry.valid = true;
        while (struct dirent* dent = readdir(dir))
        {
            if (!dent->d_name[0])
                continue;
            const std::string name(dent->d_name);
            if (name == "." || name == "..")
                continue;
            entry.entries.emplace(ToLowerAscii(name), name);
        }
        closedir(dir);
    }
#endif

    auto inserted = dirCache_.emplace(realDirPath, std::move(entry));
    return inserted.first->second;
}

bool Vfs::ResolvePath(const char* virtualPath, std::string* resolvedOut)
{
    const std::string norm = NormalizeVirtualPath(virtualPath);
    if (norm.empty())
    {
        if (PathIsDirectory(root_))
        {
            if (resolvedOut)
                *resolvedOut = root_;
            ++resolveHits_;
            return true;
        }
        ++resolveMisses_;
        return false;
    }

    std::string cur = root_;
    size_t start = 0;
    while (start < norm.size())
    {
        const size_t slash = norm.find('/', start);
        const std::string comp =
            (slash == std::string::npos) ? norm.substr(start) : norm.substr(start, slash - start);
        start = (slash == std::string::npos) ? norm.size() : slash + 1;

        const DirCacheEntry& dir = GetOrLoadDir(cur);
        if (!dir.valid)
        {
            ++resolveMisses_;
            return false;
        }
        const std::string lowerComp = ToLowerAscii(comp);
        auto found = dir.entries.find(lowerComp);
        if (found == dir.entries.end())
        {
            ++resolveMisses_;
            return false;
        }
        cur = JoinPath(cur, found->second);
    }

    if (resolvedOut)
        *resolvedOut = cur;
    ++resolveHits_;
    return true;
}

bool Vfs::FileExists(const char* virtualPath)
{
    std::string realPath;
    if (!ResolvePath(virtualPath, &realPath))
        return false;
    return PathIsRegularFile(realPath);
}

bool Vfs::DirExists(const char* virtualPath)
{
    std::string realPath;
    if (!ResolvePath(virtualPath, &realPath))
        return false;
    return PathIsDirectory(realPath);
}

bool Vfs::ReadFileBytes(const char* virtualPath, std::vector<uint8_t>* outBytes)
{
    if (!outBytes)
        return false;
    outBytes->clear();

    std::string realPath;
    if (!ResolvePath(virtualPath, &realPath))
        return false;

#ifdef __vita__
    const SceUID fd = sceIoOpen(realPath.c_str(), SCE_O_RDONLY, 0);
    if (fd < 0)
        return false;
    const SceOff size = sceIoLseek(fd, 0, SCE_SEEK_END);
    if (size < 0)
    {
        sceIoClose(fd);
        return false;
    }
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    outBytes->resize(static_cast<size_t>(size));
    size_t total = 0;
    while (total < outBytes->size())
    {
        const int rd = sceIoRead(fd, outBytes->data() + total, static_cast<SceSize>(outBytes->size() - total));
        if (rd <= 0)
        {
            sceIoClose(fd);
            outBytes->clear();
            return false;
        }
        total += static_cast<size_t>(rd);
    }
    sceIoClose(fd);
    return true;
#else
    FILE* f = std::fopen(realPath.c_str(), "rb");
    if (!f)
        return false;
    if (std::fseek(f, 0, SEEK_END) != 0)
    {
        std::fclose(f);
        return false;
    }
    const long sz = std::ftell(f);
    if (sz < 0)
    {
        std::fclose(f);
        return false;
    }
    std::rewind(f);
    outBytes->resize(static_cast<size_t>(sz));
    if (sz > 0)
    {
        const size_t rd = std::fread(outBytes->data(), 1, static_cast<size_t>(sz), f);
        if (rd != static_cast<size_t>(sz))
        {
            std::fclose(f);
            outBytes->clear();
            return false;
        }
    }
    std::fclose(f);
    return true;
#endif
}

bool Vfs::ReadFileText(const char* virtualPath, std::string* outText)
{
    if (!outText)
        return false;
    outText->clear();
    std::vector<uint8_t> bytes;
    if (!ReadFileBytes(virtualPath, &bytes))
        return false;
    outText->assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

std::string Vfs::GetSaveDir(const char* subDir) const
{
    const std::string norm = NormalizeVirtualPath(subDir ? subDir : kDefaultSaveSubdir);
    return norm.empty() ? root_ : JoinPath(root_, norm);
}

bool Vfs::EnsureSaveDir(const char* subDir)
{
    const std::string target = GetSaveDir(subDir);
    if (PathIsDirectory(target))
        return true;

    // Create parent components starting after device prefix (e.g. "ux0:/") or leading '/'.
    size_t pos = 0;
    const size_t colon = target.find(':');
    if (colon != std::string::npos)
    {
        pos = colon + 1;
        while (pos < target.size() && target[pos] == '/')
            ++pos;
    }
    else if (!target.empty() && target[0] == '/')
    {
        pos = 1;
    }

    while (pos < target.size())
    {
        const size_t next = target.find('/', pos);
        const std::string prefix = (next == std::string::npos) ? target : target.substr(0, next);
        if (!prefix.empty() && !MakeDirSingle(prefix))
            return false;
        if (next == std::string::npos)
            break;
        pos = next + 1;
    }

    ClearCache();
    return PathIsDirectory(target);
}

// ---- High-resolution timing ----------------------------------------------------------------------------------------
uint64_t GetProcessTimeMicros()
{
#ifdef __vita__
    return static_cast<uint64_t>(sceKernelGetProcessTimeWide());
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000ull + static_cast<uint64_t>(ts.tv_nsec) / 1000ull;
#endif
}

uint64_t GetThreadTimeMicros()
{
#ifdef __vita__
    SceKernelThreadInfo info = {};
    info.size = sizeof(info);
    return sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) == 0 ? static_cast<uint64_t>(info.runClocks) : 0u;
#else
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000ull + static_cast<uint64_t>(ts.tv_nsec) / 1000ull;
#endif
}

double GetTimeSeconds()
{
    const uint64_t now = GetProcessTimeMicros();
    if (!g_startTimeInit)
    {
        g_startTimeMicros = now;
        g_startTimeInit = true;
    }
    return static_cast<double>(now - g_startTimeMicros) * 1e-6;
}

void SleepMicros(uint32_t micros)
{
#ifdef __vita__
    sceKernelDelayThread(micros);
#else
    usleep(micros);
#endif
}

// ---- Controller input ----------------------------------------------------------------------------------------------
void ApplyStickDeadzone(uint8_t rawX, uint8_t rawY, float deadzone, float* outX, float* outY)
{
    float nx = (static_cast<float>(rawX) - 128.0f) / 127.0f;
    float ny = (static_cast<float>(rawY) - 128.0f) / 127.0f;
    if (nx < -1.0f) nx = -1.0f;
    if (nx > 1.0f) nx = 1.0f;
    if (ny < -1.0f) ny = -1.0f;
    if (ny > 1.0f) ny = 1.0f;

    if (deadzone < 0.0f) deadzone = 0.0f;
    if (deadzone >= 0.95f) deadzone = 0.95f;

    const float mag = std::sqrt(nx * nx + ny * ny);
    if (mag <= deadzone)
    {
        if (outX) *outX = 0.0f;
        if (outY) *outY = 0.0f;
        return;
    }

    const float scaled = (mag - deadzone) / (1.0f - deadzone);
    const float clamped = (scaled > 1.0f) ? 1.0f : scaled;
    const float factor = clamped / mag;
    float fx = nx * factor;
    float fy = ny * factor;
    // Small axial snap near cardinal axes to avoid drift during menu navigation.
    if (std::fabs(fx) < 0.05f) fx = 0.0f;
    if (std::fabs(fy) < 0.05f) fy = 0.0f;

    if (outX) *outX = fx;
    if (outY) *outY = fy;
}

bool InitController()
{
#ifdef __vita__
    const int rc = sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    g_ctrlInitialized = (rc >= 0);
    return g_ctrlInitialized;
#else
    g_ctrlInitialized = true;
    return true;
#endif
}

void InjectHostPadInput(uint32_t actionMask, uint8_t lx, uint8_t ly, uint8_t rx, uint8_t ry)
{
#ifdef __vita__
    (void)actionMask;
    (void)lx;
    (void)ly;
    (void)rx;
    (void)ry;
#else
    g_hostActionMask = actionMask;
    g_hostLx = lx;
    g_hostLy = ly;
    g_hostRx = rx;
    g_hostRy = ry;
#endif
}

bool PollPadState(PadState* state, int port)
{
    if (!state)
        return false;
    if (!g_ctrlInitialized)
        InitController();

    const uint32_t prevHeld = state->held;
    uint32_t newHeld = 0;

#ifdef __vita__
    SceCtrlData ctrl;
    std::memset(&ctrl, 0, sizeof(ctrl));
    const int rc = sceCtrlPeekBufferPositive(port, &ctrl, 1);
    if (rc < 0)
    {
        state->connected = false;
        state->rawButtons = 0;
        state->held = 0;
        state->pressed = 0;
        state->released = prevHeld;
        state->lx = state->ly = state->rx = state->ry = 0.0f;
        return false;
    }
    state->connected = true;
    state->rawButtons = ctrl.buttons;
    if (ctrl.buttons & SCE_CTRL_UP)       newHeld |= kPadUp;
    if (ctrl.buttons & SCE_CTRL_DOWN)     newHeld |= kPadDown;
    if (ctrl.buttons & SCE_CTRL_LEFT)     newHeld |= kPadLeft;
    if (ctrl.buttons & SCE_CTRL_RIGHT)    newHeld |= kPadRight;
    if (ctrl.buttons & SCE_CTRL_CROSS)    newHeld |= kPadConfirm;
    if (ctrl.buttons & SCE_CTRL_CIRCLE)   newHeld |= kPadBack;
    if (ctrl.buttons & SCE_CTRL_SQUARE)   newHeld |= kPadSquare;
    if (ctrl.buttons & SCE_CTRL_TRIANGLE) newHeld |= kPadTriangle;
    if (ctrl.buttons & SCE_CTRL_LTRIGGER) newHeld |= kPadL1;
    if (ctrl.buttons & SCE_CTRL_RTRIGGER) newHeld |= kPadR1;
    if (ctrl.buttons & SCE_CTRL_START)    newHeld |= kPadStart;
    if (ctrl.buttons & SCE_CTRL_SELECT)   newHeld |= kPadSelect;
    ApplyStickDeadzone(ctrl.lx, ctrl.ly, kDefaultStickDeadzone, &state->lx, &state->ly);
    ApplyStickDeadzone(ctrl.rx, ctrl.ry, 0.0f, &state->rx, &state->ry);
#else
    (void)port;
    state->connected = true;
    state->rawButtons = g_hostActionMask;
    newHeld = g_hostActionMask;
    ApplyStickDeadzone(g_hostLx, g_hostLy, kDefaultStickDeadzone, &state->lx, &state->ly);
    ApplyStickDeadzone(g_hostRx, g_hostRy, 0.0f, &state->rx, &state->ry);
#endif

    state->held = newHeld;
    state->pressed = newHeld & ~prevHeld;
    state->released = prevHeld & ~newHeld;
    return true;
}

// ---- Middleware stubs ----------------------------------------------------------------------------------------------
namespace stubs
{

bool SecuRomCheck()
{
    return true;
}

uint32_t RunningCheck()
{
    return 0u;
}

bool InitXLive(const char* localGamerTag)
{
    g_xliveState.initialized = true;
    g_xliveState.signedInOffline = true;
    g_xliveState.networkPeers = 0;
    g_xliveState.gamerTag = (localGamerTag && localGamerTag[0]) ? localGamerTag : "FUEL_VITA";
    return true;
}

bool IsXLiveSignedIn(uint32_t userIndex)
{
    return g_xliveState.initialized && g_xliveState.signedInOffline && (userIndex == 0);
}

uint32_t GetXLivePeerCount()
{
    return g_xliveState.networkPeers;
}

const XLiveState& GetXLiveState()
{
    return g_xliveState;
}

bool InitBink()
{
    g_binkState.initialized = true;
    return true;
}

bool BinkPlayMovie(const char* moviePath)
{
    if (!g_binkState.initialized)
        InitBink();
    ++g_binkState.skippedCount;
    g_binkState.skippedMovies.emplace_back(moviePath ? moviePath : "<null>");
    return true;
}

const BinkState& GetBinkState()
{
    return g_binkState;
}

bool InitDirectSound()
{
    g_soundState.initialized = true;
    g_soundState.silentMode = true;
    return true;
}

void UpdateDirectSound(float dt)
{
    if (!g_soundState.initialized)
        return;
    ++g_soundState.updateTicks;
    if (dt > 0.0f)
        g_soundState.accumulatedSeconds += static_cast<double>(dt);
}

const SoundStubState& GetSoundState()
{
    return g_soundState;
}

bool IsOdbcEnabled()
{
    return false;
}

bool IsAviCaptureEnabled()
{
    return false;
}

bool InitAllMiddlewareStubs(const char* localGamerTag)
{
    const bool okSecu = SecuRomCheck() && (RunningCheck() == 0u);
    const bool okLive = InitXLive(localGamerTag);
    const bool okBink = InitBink();
    const bool okSound = InitDirectSound();
    return okSecu && okLive && okBink && okSound;
}

void ResetAllMiddlewareStubs()
{
    g_xliveState = XLiveState{};
    g_binkState = BinkState{};
    g_soundState = SoundStubState{};
}

} // namespace stubs
} // namespace platform
} // namespace fuelgx
