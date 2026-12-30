// Frame, submission and GPU times, clocks, thread placement and memory on the console (perf_probe.h).
//
// GPU time: every sceGxmEndScene carries a fragment notification. A thread of its own waits for each one and notes when
// it arrived. A scene is charged from the later of its sceGxmEndScene and the end of the scene before it, up to its own
// notification; the sum over the frame's scenes is the time the GPU had work of this program. The part of it before the
// scene's vertex notification is time without pixels (csv columns only:<scene>): vertices that nothing ran beside.
#include "fuelgx/perf_probe.h"
#include "fuelgx/perf_config.h"
#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_gameshader.h"

#include "fuelgx/submit_ahead.h"
#include "fuelgx/tunable.h"

#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

#include <algorithm>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <vector>

namespace fuelgx
{
namespace perf
{
namespace
{

#define PERF_LOG(...) sceClibPrintf("[fuelgx] " __VA_ARGS__)

constexpr const char* kConfigPath = "ux0:data/fuelgx/perf.cfg";
constexpr uint32_t kMaxNotes = 32u;
constexpr uint32_t kMaxFrames = 9000u; // a race of 200 s, and some
constexpr uint32_t kMaxSceneKinds = 12u;
constexpr uint32_t kSlots = 256u;
constexpr uint32_t kMaxThreads = 16u;
constexpr uint32_t kShownMax = 7u;
constexpr int kCores = 4;
const int kCoreMask[kCores] = {SCE_KERNEL_CPU_MASK_USER_0, SCE_KERNEL_CPU_MASK_USER_1, SCE_KERNEL_CPU_MASK_USER_2,
                               SCE_KERNEL_CPU_MASK_SYSTEM};

// A microsecond up to 32767, in steps of 16 from there to 524271 = that or more.
uint16_t PackPartTime(uint64_t micros)
{
    return static_cast<uint16_t>(micros < 0x8000u ? micros : 0x8000u | std::min<uint64_t>(micros / 16u, 0x7FFFu));
}
uint32_t PartTime(uint16_t part) { return part < 0x8000u ? part : (part & 0x7FFFu) * 16u; }

struct Frame
{
    uint32_t wall, present, submit, run, gpu, draws;
    uint32_t col[kColCount];
    uint16_t part[kSecScene]; // microseconds, see PartTime
    uint32_t scene[kMaxSceneKinds];
    uint32_t vertexOnly[kMaxSceneKinds];
    uint32_t geometry[3][kGeometryKinds]; // draws, triangles, vertices
    Picture picture;
    uint32_t res;
    uint32_t detail;
    uint32_t flip;  // NoteFlip
    uint32_t clock; // what the game's own GPU clock said for the picture (autores); 0 while it is off
};

struct Pending
{
    SceGxmNotification note, vertexNote;
    bool vertices;
    uint64_t kick;
    int32_t frame; // index in s.frames, -1 = not recorded
    uint32_t kind;
    uint32_t picture;    // of the GPU clock, 0: none
    const void* display; // the screen buffer the scene waits for
};
constexpr uint32_t kClockPictures = 16u, kClockBuffers = 4u;

struct ThreadEntry
{
    int id = -1;
    char name[32] = {};
    uint64_t runStart = 0;
};

struct State
{
    char flipColumn[1024] = {};
    uint32_t flipBits = 0;
    bool enabled = false, core4 = false, noVsync = false, idle = false, laps = false, counter = false;
    uint64_t lap[2][kSecCount] = {}; // [1]: draws into the shadow atlas
    uint64_t run[kSecCount] = {};    // parts up to kSecPresent
    uint64_t lapBefore[kSecCount] = {}; // sum of both at the end of the frame before
    char longFrames[24][160] = {};
    uint32_t longFrameCount = 0;
    struct Number
    {
        uint32_t rows[15]; // the pixels of both digits, the first one in the high half
        uint32_t pictures;
    };
    Number numbers[32] = {};
    uint32_t numberCount = 0;
    struct
    {
        uint32_t picture;
        char text[96];
    } notes[kMaxNotes]; // Note
    uint32_t noteCount = 0;
    uint64_t mark = 0, markRun = 0, markCount = 0;
    uint64_t count[kCntCount] = {};
    bool shadowPass = false;
    int arm = 0, bus = 0, gpu = 0, xbar = 0, pbMiB = 0;
    uint32_t off = 0, configOff = 0;

    std::vector<Frame> frames;
    bool recording = false;
    // Pictures by the blanks they stayed on the screen ([kShownMax]: that many or more), and the longest row of 3 or more.
    uint32_t shown[kShownMax + 1u] = {}, shownLongest = 0, shownRow = 0, shownLongestRow = 0;
    // Input read to picture on the screen; the display queue keeps the order. In blanks of 1/60 s, rounded up.
    uint64_t inputAt = 0, queuedInput[8] = {}, delaySum = 0;
    uint32_t queuedCount = 0, shownCount = 0, delays[kShownMax + 1u] = {};
    bool shownFirst = false; // the picture from before the segment does not count
    char name[112] = {};
    Frame current = {};
    uint64_t lastFrameEnd = 0, lastRun = 0;
    uint32_t drawsNext = 0, geometryNext[3][kGeometryKinds] = {};
    uint64_t sceneStart = 0; // SceneStartsNow

    char kinds[kMaxSceneKinds][32] = {};
    uint32_t kindCount = 0;
    Pending pending[kSlots] = {};
    volatile uint32_t head = 0, tail = 0; // head: written by the render thread, tail: by the waiter
    uint32_t serial = 0;
    int32_t sceneFrame = -1; // of the scenes that are being given to the GPU
    SceUID sema = -1, waiter = -1;
    SceGxmNotification note = {}, vertexNote = {};
    int mainThread = -1;
    // the GPU clock
    bool clock = false;
    uint32_t clockPicture = 0, openPicture = 0, openMicros = 0; // open: the waiter's
    int32_t openFrame = -1;
    struct { volatile uint32_t id; volatile uint32_t micros; } through[kClockPictures] = {};
    struct { const void* volatile buffer; volatile uint64_t at; } released[kClockBuffers] = {};

    ThreadEntry threads[kMaxThreads];
    uint32_t threadCount = 0;
    SceUID idleThread[kCores] = {-1, -1, -1, -1};
    uint64_t idleRun[kCores] = {};
    uint64_t segmentStart = 0;
    volatile bool idleSpin = false;
} s;

uint64_t RunClocks(SceUID id, int* lastCpu = nullptr)
{
    SceKernelThreadInfo info;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if (sceKernelGetThreadInfo(id, &info) < 0)
        return 0;
    if (lastCpu)
        *lastCpu = info.lastExecutedCpuId;
    return static_cast<uint64_t>(info.runClocks);
}

int IdleMain(SceSize, void*)
{
    while (s.idleSpin)
    {
        for (volatile int i = 0; i < 20000; ++i)
        {
        }
    }
    return 0;
}

// One lowest-priority thread per core: its run time is the time nobody else wanted the core.
void StartIdleProbes()
{
    s.idleSpin = true;
    for (int c = 0; c < kCores; ++c)
    {
        char name[32];
        snprintf(name, sizeof(name), "perf_idle%d", c);
        const SceUID id = sceKernelCreateThread(name, IdleMain, 191, 0x1000, 0, 0, nullptr);
        if (id < 0)
            continue;
        const int r = sceKernelChangeThreadCpuAffinityMask(id, kCoreMask[c]);
        if (r < 0)
        {
            PERF_LOG("PERF core %d: no probe thread (affinity -> 0x%08X)\n", c, static_cast<unsigned>(r));
            sceKernelDeleteThread(id);
            continue;
        }
        sceKernelStartThread(id, 0, nullptr);
        s.idleThread[c] = id;
    }
}

void StopIdleProbes()
{
    s.idleSpin = false;
    for (int c = 0; c < kCores; ++c)
        if (s.idleThread[c] >= 0)
        {
            sceKernelWaitThreadEnd(s.idleThread[c], nullptr, nullptr);
            sceKernelDeleteThread(s.idleThread[c]);
            s.idleThread[c] = -1;
        }
}

int WaiterMain(SceSize, void*)
{
    uint64_t prevDone = 0;
    for (;;)
    {
        if (sceKernelWaitSema(s.sema, 1, nullptr) < 0)
            return 0;
        const Pending p = s.pending[s.tail % kSlots];
        const uint64_t start = std::max(p.kick, prevDone);
        uint32_t vertexOnly = 0;
        if (p.vertices)
        {
            sceGxmNotificationWait(&p.vertexNote);
            const uint64_t at = sceKernelGetProcessTimeWide();
            vertexOnly = at > start ? static_cast<uint32_t>(at - start) : 0u;
        }
        sceGxmNotificationWait(&p.note);
        const uint64_t done = sceKernelGetProcessTimeWide();
        prevDone = done;
        if (p.picture)
        {
            if (p.picture != s.openPicture)
            {
                if (s.openPicture)
                {
                    auto& slot = s.through[s.openPicture % kClockPictures];
                    slot.id = 0u;
                    __sync_synchronize();
                    slot.micros = s.openMicros;
                    __sync_synchronize();
                    slot.id = s.openPicture;
                    if (s.openFrame >= 0 && s.openFrame < static_cast<int32_t>(s.frames.size()))
                        s.frames[s.openFrame].clock = s.openMicros;
                }
                s.openPicture = p.picture;
                s.openMicros = 0u;
                s.openFrame = p.frame;
            }
            uint64_t from = start;
            for (const auto& r : s.released)
                if (p.display && r.buffer == p.display && r.at > from && r.at < done)
                    from = r.at;
            s.openMicros += static_cast<uint32_t>(done - from);
        }
        if (p.frame >= 0 && p.frame < static_cast<int32_t>(s.frames.size()))
        {
            const uint32_t us = done > start ? static_cast<uint32_t>(done - start) : 0u;
            s.frames[p.frame].gpu += us;
            s.frames[p.frame].scene[p.kind] += us;
            s.frames[p.frame].vertexOnly[p.kind] += vertexOnly;
        }
        __sync_synchronize();
        s.tail = s.tail + 1u;
    }
}

void StartWaiter()
{
    if (s.sema >= 0)
        return;
    s.sema = sceKernelCreateSema("perf_gpu", 0, 0, kSlots, nullptr);
    s.waiter = sceKernelCreateThread("perf_gpu", WaiterMain, 64, 0x4000, 0, 0, nullptr);
    sceKernelStartThread(s.waiter, 0, nullptr);
}

struct Summary
{
    double mean, median, p95, p99, worst;
};

Summary Summarise(std::vector<uint32_t>& v)
{
    Summary r = {};
    if (v.empty())
        return r;
    uint64_t sum = 0;
    for (uint32_t x : v)
        sum += x;
    std::sort(v.begin(), v.end());
    const auto at = [&](double q) { return v[std::min(v.size() - 1, static_cast<size_t>(q * v.size()))] / 1000.0; };
    r.mean = sum / 1000.0 / v.size();
    r.median = at(0.5);
    r.p95 = at(0.95);
    r.p99 = at(0.99);
    r.worst = v.back() / 1000.0;
    return r;
}

template <typename F>
void LogSeries(const char* what, F&& get)
{
    std::vector<uint32_t> v;
    v.reserve(s.frames.size());
    for (const Frame& f : s.frames)
        v.push_back(get(f));
    const Summary m = Summarise(v);
    PERF_LOG("PERF %s %s mean=%.2f median=%.2f p95=%.2f p99=%.2f worst=%.2f\n", s.name, what, m.mean, m.median, m.p95,
             m.p99, m.worst);
}

void LogThreads(uint64_t wall)
{
    char line[512];
    int len = snprintf(line, sizeof(line), "PERFTHREADS %s", s.name);
    for (uint32_t i = 0; i <= s.threadCount && len < static_cast<int>(sizeof(line)) - 64; ++i)
    {
        const bool main = i == s.threadCount;
        const int id = main ? s.mainThread : s.threads[i].id;
        int cpu = -1;
        const uint64_t run = RunClocks(id, &cpu) - (main ? 0u : s.threads[i].runStart);
        if (!main)
            len += snprintf(line + len, sizeof(line) - len, " %s=%.1f%%/core%d", s.threads[i].name,
                            wall ? 100.0 * run / wall : 0.0, cpu);
        else
            len += snprintf(line + len, sizeof(line) - len, " main=core%d", cpu);
    }
    PERF_LOG("%s\n", line);
    if (s.idle)
    {
        len = snprintf(line, sizeof(line), "PERFIDLE %s", s.name);
        for (int c = 0; c < kCores; ++c)
            if (s.idleThread[c] >= 0)
            {
                int cpu = -1;
                const uint64_t run = RunClocks(s.idleThread[c], &cpu) - s.idleRun[c];
                len += snprintf(line + len, sizeof(line) - len, " core%d_free=%.1f%% (ran on %d)", c,
                                wall ? 100.0 * run / wall : 0.0, cpu);
            }
        PERF_LOG("%s\n", line);
    }
}

static const char* const kSecNames[kSecCount] = {
    "update", "sim", "camera", "fx", "riderstep", "rules", "stream", "sound", "join", "weather", "setup", "signs", "vegupdate",
    "groundupdate", "castworld", "castground", "castplants", "castvehicle", "cube", "sky", "groundqueue", "plantqueue", "water",
    "worldqueue", "particles", "poi", "vehiclequeue", "othersqueue", "ridersqueue", "tracks", "dust", "navigator", "effects", "hud",
    "jobwait", "sort", "loop", "present", "scene", "post", "queue", "lib", "apply", "technique", "item", "geometry",
    "programs", "state", "uniforms", "draw", "picktexture", "pickpixel", "bindprogram", "bindtexture", "flushblocks", "vertexreserve",
    "vertexwrite", "pixelreserve", "pixelgather", "pixelwrite"};

// The draw loop runs on the submit thread, which has no parts; without that thread its time is in kSecPresent.
bool AlwaysMeasured(Section section) { return section < kSecScene && section != kSecSort && section != kSecLoop; }

// The sections of 2 ms and more of a long frame, for the log after the recording
void NoteLongFrame(uint32_t frame, uint32_t wall)
{
    char* line = s.longFrames[s.longFrameCount++];
    constexpr int kSize = static_cast<int>(sizeof(s.longFrames[0]));
    int len = snprintf(line, kSize, "frame %u: %.1f ms:", static_cast<unsigned>(frame), wall / 1000.0);
    for (uint32_t c = 0; c < kSecCount && len < kSize - 32; ++c)
        if (const uint64_t us = s.lap[0][c] + s.lap[1][c] - s.lapBefore[c]; us >= 2000u)
            len += snprintf(line + len, static_cast<size_t>(kSize - len), " %s=%.1f", kSecNames[c], us / 1000.0);
}

// ms per frame: "name=wall/run" for the parts with a run time, "name=wall" for those per draw, "+x" the shadow atlas.
void LogLaps(double frames)
{
    char line[512];
    const int head = snprintf(line, sizeof(line), "%s %s", s.laps ? "PERFLAPS" : "PERFPARTS", s.name);
    int len = head;
    double total = 0.0;
    for (uint32_t c = 0; c < kSecCount; ++c)
    {
        if (!s.laps && !AlwaysMeasured(static_cast<Section>(c)))
            continue;
        const double main = s.lap[0][c] / 1000.0 / frames, shadow = s.lap[1][c] / 1000.0 / frames;
        total += main + shadow;
        len += snprintf(line + len, sizeof(line) - len, " %s=%.2f", kSecNames[c], main);
        if (c < kSecScene && s.laps)
            len += snprintf(line + len, sizeof(line) - len, "/%.2f", s.run[c] / 1000.0 / frames);
        else if (s.lap[1][c])
            len += snprintf(line + len, sizeof(line) - len, "+%.2f", shadow);
        if (len > 200) // the log takes short lines
        {
            PERF_LOG("%s\n", line);
            len = head;
        }
    }
    PERF_LOG("%s total=%.2f marks=%.0f\n", line, total, s.markCount / frames);
    for (uint32_t i = 0; i < s.longFrameCount; ++i)
        PERF_LOG("PERFLONG %s %s\n", s.name, s.longFrames[i]);
}

void WriteCsv()
{
    char path[160];
    snprintf(path, sizeof(path), "ux0:data/fuelgx/perf_%s.csv", s.name);
    const SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0)
        return;
    std::vector<char> out;
    out.reserve(s.frames.size() * 640 + 2048);
    char line[2048];
    auto put = [&](int len) { out.insert(out.end(), line, line + std::min(len, static_cast<int>(sizeof(line)) - 1)); };
    int len = snprintf(line, sizeof(line), "frame,wall,cpu,run,submit,present,gpu,draws,sim,sound,stream,terrain,sector,physic,ground,veg,racers,traffic,move,effects,shaderload,shadermake,join,proplist,proptake,near,placed,archives,upload,trunks,walls,groundjob,roadjob,plantjob,riderjob");
    for (uint32_t k = 0; k < s.kindCount; ++k)
        len += snprintf(line + len, sizeof(line) - len, ",gpu:%s", s.kinds[k]);
    for (uint32_t k = 0; k < s.kindCount; ++k)
        len += snprintf(line + len, sizeof(line) - len, ",only:%s", s.kinds[k]);
    for (const char what : {'n', 't', 'v'})
        for (uint32_t k = 0; k < kGeometryKinds; ++k)
            len += snprintf(line + len, sizeof(line) - len, ",%c:%s", what, GeometryCategoryName(static_cast<GeometryCategory>(k)));
    len += snprintf(line + len, sizeof(line) - len, ",x,z,gates,cars,dust,tracks,screen,bodies,loose,behind,res,detail,clock,y,eyex,eyey,eyez,fwdx,fwdy,fwdz,fov,steps,awake,contacts,impulses");
    for (uint32_t c = 0; c < kSecScene; ++c)
        if (AlwaysMeasured(static_cast<Section>(c)))
            len += snprintf(line + len, sizeof(line) - len, ",p:%s", kSecNames[c]);
    put(len);
    put(snprintf(line, sizeof(line), "%s%s\n", s.flipColumn[0] ? "," : "", s.flipColumn));
    for (size_t i = 0; i < s.frames.size(); ++i)
    {
        const Frame& f = s.frames[i];
        len = snprintf(line, sizeof(line), "%u,%u,%u,%u,%u,%u,%u,%u", static_cast<unsigned>(i), (unsigned)f.wall,
                       (unsigned)(f.wall - std::min(f.wall, f.present)), (unsigned)f.run, (unsigned)f.submit,
                       (unsigned)f.present, (unsigned)f.gpu, (unsigned)f.draws);
        for (uint32_t c = 0; c < kColCount; ++c)
            len += snprintf(line + len, sizeof(line) - len, ",%u", (unsigned)f.col[c]);
        for (uint32_t k = 0; k < s.kindCount; ++k)
            len += snprintf(line + len, sizeof(line) - len, ",%u", (unsigned)f.scene[k]);
        for (uint32_t k = 0; k < s.kindCount; ++k)
            len += snprintf(line + len, sizeof(line) - len, ",%u", (unsigned)f.vertexOnly[k]);
        for (const auto& kinds : f.geometry)
            for (const uint32_t n : kinds)
                len += snprintf(line + len, sizeof(line) - len, ",%u", (unsigned)n);
        const Picture& p = f.picture;
        len += snprintf(line + len, sizeof(line) - len, ",%d,%d,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%.1f,%.1f,%.1f,%.1f,%.3f,%.3f,%.3f,%.1f,%u,%u,%u,%u",
                        (int)p.x, (int)p.z, (unsigned)p.gates,
                        (unsigned)p.cars, (unsigned)p.dust, (unsigned)p.tracks, (unsigned)p.screen, (unsigned)p.bodies,
                        (unsigned)p.loose, (unsigned)p.behind, (unsigned)f.res, (unsigned)f.detail, (unsigned)f.clock, (double)p.y,
                        (double)p.eye[0], (double)p.eye[1], (double)p.eye[2], (double)p.forward[0], (double)p.forward[1],
                        (double)p.forward[2], (double)p.fov, (unsigned)p.steps, (unsigned)p.awake, (unsigned)p.contacts,
                        (unsigned)p.impulses);
        for (uint32_t c = 0; c < kSecScene; ++c)
            if (AlwaysMeasured(static_cast<Section>(c)))
                len += snprintf(line + len, sizeof(line) - len, ",%u", (unsigned)PartTime(f.part[c]));
        if (s.flipColumn[0])
            len += snprintf(line + len, sizeof(line) - len, ",%u", (unsigned)f.flip);
        len += snprintf(line + len, sizeof(line) - len, "\n");
        put(len);
    }
    sceIoWrite(fd, out.data(), out.size());
    sceIoClose(fd);
}

} // namespace

uint32_t PartByName(const char* name)
{
    static const char* const kNames[] = {"shadows", "cube", "veg", "water", "fx", "postfx", "sound", "physics", "ground", "world"};
    for (uint32_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i)
        if (strcmp(name, kNames[i]) == 0)
            return 1u << i;
    return 0;
}

bool Enabled() { return s.enabled; }
bool NoVsync() { return s.enabled && s.noVsync; }
bool Laps() { return s.laps && s.recording; }
uint32_t ParameterBufferBytes(uint32_t standard)
{
    return s.pbMiB > 0 ? static_cast<uint32_t>(s.pbMiB) << 20 : standard;
}
bool Off(Part part) { return (s.off & part) != 0u; }
void SetOff(uint32_t mask) { s.off = mask; }
uint32_t ConfigOff() { return s.configOff; }

void Init()
{
    // Production PS Vita clocks (444 / 222 / 222 / 166 MHz, 3 user cores, no plugins required).
    // Any arm/bus/gpu/xbar line in perf.cfg overrides the corresponding clock.
    constexpr int kProdArm = 444;
    constexpr int kProdBus = 222;
    constexpr int kProdGpu = 222;
    constexpr int kProdXbar = 166;

    char text[1024] = {};
    const SceUID fd = sceIoOpen(kConfigPath, SCE_O_RDONLY, 0);
    if (fd < 0)
    {
        scePowerSetArmClockFrequency(kProdArm);
        scePowerSetBusClockFrequency(kProdBus);
        scePowerSetGpuClockFrequency(kProdGpu);
        scePowerSetGpuXbarClockFrequency(kProdXbar);
        return;
    }
    sceIoRead(fd, text, sizeof(text) - 1);
    sceIoClose(fd);
    s.enabled = true;
    for (char* line = strtok(text, "\r\n"); line; line = strtok(nullptr, "\r\n"))
    {
        char key[16] = {};
        int value = 0;
        if (sscanf(line, "%15s %d", key, &value) < 1)
            continue;
        if (strcmp(key, "arm") == 0)
            s.arm = value;
        else if (strcmp(key, "bus") == 0)
            s.bus = value;
        else if (strcmp(key, "gpu") == 0)
            s.gpu = value;
        else if (strcmp(key, "xbar") == 0)
            s.xbar = value;
        else if (strcmp(key, "core4") == 0)
            s.core4 = value != 0;
        else if (strcmp(key, "novsync") == 0)
            s.noVsync = value != 0;
        else if (strcmp(key, "pb") == 0)
            s.pbMiB = value;
        else if (strcmp(key, "laps") == 0)
        {
            s.laps = value != 0;
            g_fineLaps = value >= 2;
        }
        else if (strcmp(key, "counter") == 0)
            s.counter = value != 0;
        else if (strcmp(key, "idle") == 0)
            s.idle = value != 0;
        else if (strcmp(key, "set") == 0)
        {
            char name[24] = {};
            const bool ok = sscanf(line + 3, "%23s %d", name, &value) == 2 && !IsConfigKey(name) && tune::Set(name, value, false);
            if (IsConfigKey(name))
                PERF_LOG("FAIL perf.cfg: \"%s\" does nothing, write \"%s\" without \"set\"\n", line, line + 3 + strspn(line + 3, " \t"));
            PERF_LOG("PERF set %s = %d%s\n", name, value, ok ? "" : ": REFUSED");
        }
        else if (strcmp(key, "off") == 0)
        {
            const char* p = line + 3;
            int used = 0;
            char part[16];
            while (sscanf(p, "%15s%n", part, &used) == 1)
            {
                s.configOff |= PartByName(part);
                p += used;
            }
        }
    }
    s.off = s.configOff;
    // Default to 444 / 222 / 222 / 166 MHz unless perf.cfg specifies explicit clocks; never above those caps.
    const int reqArm = s.arm > 0 ? std::min(s.arm, kProdArm) : kProdArm;
    const int reqBus = s.bus > 0 ? std::min(s.bus, kProdBus) : kProdBus;
    const int reqGpu = s.gpu > 0 ? std::min(s.gpu, kProdGpu) : kProdGpu;
    const int reqXbar = s.xbar > 0 ? std::min(s.xbar, kProdXbar) : kProdXbar;
    const int rArm = scePowerSetArmClockFrequency(reqArm);
    const int rBus = scePowerSetBusClockFrequency(reqBus);
    const int rGpu = scePowerSetGpuClockFrequency(reqGpu);
    const int rXbar = scePowerSetGpuXbarClockFrequency(reqXbar);
    PERF_LOG("PERF config arm=%d bus=%d gpu=%d xbar=%d core4=%d novsync=%d idle=%d off=0x%X (set -> %d %d %d %d)\n", reqArm,
             reqBus, reqGpu, reqXbar, s.core4 ? 1 : 0, s.noVsync ? 1 : 0, s.idle ? 1 : 0, static_cast<unsigned>(s.off), rArm,
             rBus, rGpu, rXbar);
    s.mainThread = sceKernelGetThreadId();
    s.frames.reserve(kMaxFrames + 2u);
    StartWaiter();
    if (s.idle)
    {
        // How much of each core the system leaves to the program while the program itself only sleeps.
        StartIdleProbes();
        sceKernelDelayThread(200000);
        uint64_t before[kCores] = {};
        for (int c = 0; c < kCores; ++c)
            before[c] = s.idleThread[c] >= 0 ? RunClocks(s.idleThread[c]) : 0u;
        const uint64_t t0 = sceKernelGetProcessTimeWide();
        sceKernelDelayThread(2000000);
        const uint64_t wall = sceKernelGetProcessTimeWide() - t0;
        for (int c = 0; c < kCores; ++c)
            if (s.idleThread[c] >= 0)
            {
                int cpu = -1;
                const uint64_t run = RunClocks(s.idleThread[c], &cpu) - before[c];
                PERF_LOG("PERF core %d at start: %.1f%% free to the program (probe ran on core %d)\n", c,
                         100.0 * run / wall, cpu);
            }
        StopIdleProbes();
    }
    LogState("start");
}

void LogState(const char* when)
{
    if (!s.enabled)
        return;
    PERF_LOG("PERF clocks %s: arm=%d bus=%d gpu=%d xbar=%d MHz; battery %d%% charging=%d mains=%d temp=%.1f C\n", when,
             scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(),
             scePowerGetGpuXbarClockFrequency(), scePowerGetBatteryLifePercent(), scePowerIsBatteryCharging() ? 1 : 0,
             scePowerIsPowerOnline() ? 1 : 0, scePowerGetBatteryTemp() / 100.0);
    SceKernelFreeMemorySizeInfo mem;
    memset(&mem, 0, sizeof(mem));
    mem.size = sizeof(mem);
    sceKernelGetFreeMemorySize(&mem);
    const struct mallinfo mi = mallinfo();
    PERF_LOG("PERF memory %s: heap used=%u arena=%u KiB; free user=%d cdram=%d phycont=%d KiB\n", when,
             static_cast<unsigned>(mi.uordblks) / 1024u, static_cast<unsigned>(mi.arena) / 1024u, mem.size_user / 1024,
             mem.size_cdram / 1024, mem.size_phycont / 1024);
    FuelgxMemoryStats gpu = {};
    fuelgx_get_memory_stats(&gpu);
    // slices: the small pieces, live in the slabs that hold them (gxm_memory.cpp); the difference to the blocks is unused room
    PERF_LOG("PERF gpumem %s: user %u KiB live in %u KiB of blocks (%u slices), video %u in %u KiB (%u slices)\n", when,
             gpu.lpddrLiveBytes / 1024u, gpu.lpddrLiveBlockBytes / 1024u, gpu.lpddrLiveSlices, gpu.cdramLiveBytes / 1024u,
             gpu.cdramLiveBlockBytes / 1024u, gpu.cdramLiveSlices);
    const HeapWatch heap = Heap();
    PERF_LOG("PERF heap %s: arena=%u KiB, highest so far=%u KiB, refused enlargements=%u (last %u bytes)\n", when,
             heap.bytes / 1024u, heap.peak / 1024u, heap.failed, heap.failedBytes);
#ifdef FUELGX_HEAP_SITES
    DumpHeapSites(when);
#endif
}

void LogUnknownTunables()
{
    const tune::Registry& r = tune::Reg();
    for (uint32_t i = 0; i < r.count; ++i)
        if (!tune::Known(r.overrides[i].name))
            PERF_LOG("PERF WARNING: no code uses the setting '%s'\n", r.overrides[i].name);
}

void PlaceWorker(int threadId, const char* name)
{
    if (!s.enabled || threadId < 0)
        return;
    int r = 0;
    if (s.core4)
        r = sceKernelChangeThreadCpuAffinityMask(threadId, SCE_KERNEL_CPU_MASK_SYSTEM);
    PERF_LOG("PERF thread %s: core4=%d affinity -> 0x%08X, mask now 0x%08X\n", name, s.core4 ? 1 : 0,
             static_cast<unsigned>(r), static_cast<unsigned>(sceKernelGetThreadCpuAffinityMask(threadId)));
    uint32_t slot = 0; // a thread that is made again takes the place of the one that ended
    for (SceKernelThreadInfo info; slot < s.threadCount; ++slot)
    {
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        if (s.threads[slot].id == threadId || sceKernelGetThreadInfo(s.threads[slot].id, &info) < 0)
            break;
    }
    if (slot < kMaxThreads)
    {
        s.threadCount = std::max(s.threadCount, slot + 1u);
        ThreadEntry& t = s.threads[slot];
        t.id = threadId;
        snprintf(t.name, sizeof(t.name), "%s", name);
    }
}

void GpuClock(bool on)
{
    if (on)
        StartWaiter();
    s.clock = on;
}

void GpuPicture(uint32_t id) { s.clockPicture = id; }

bool GpuPictureMs(uint32_t id, float* ms)
{
    const auto& slot = s.through[id % kClockPictures];
    if (!id || slot.id != id)
        return false;
    __sync_synchronize();
    *ms = slot.micros / 1000.0f;
    return true;
}

void DisplayReleased(const void* buffer)
{
    static uint32_t next = 0u;
    uint32_t i = 0u;
    while (i < kClockBuffers && s.released[i].buffer != buffer)
        ++i;
    if (i == kClockBuffers)
        i = next++ % kClockBuffers;
    s.released[i].at = sceKernelGetProcessTimeWide();
    s.released[i].buffer = buffer;
}

void NoteResolution(uint32_t percent)
{
    if (s.sceneFrame >= 0 && s.sceneFrame < static_cast<int32_t>(s.frames.size()))
        s.frames[s.sceneFrame].res = percent;
}

void NoteDetail(uint32_t percent)
{
    if (s.sceneFrame >= 0 && s.sceneFrame < static_cast<int32_t>(s.frames.size()))
        s.frames[s.sceneFrame].detail = percent;
}

const SceGxmNotification* SceneNotification(const char* scene, const void* display)
{
    if ((!s.enabled && !s.clock) || s.sema < 0)
        return nullptr;
    uint32_t kind = 0;
    while (kind < s.kindCount && strcmp(s.kinds[kind], scene) != 0)
        ++kind;
    if (kind == s.kindCount)
    {
        if (kind == kMaxSceneKinds)
            kind = kMaxSceneKinds - 1;
        else
            snprintf(s.kinds[s.kindCount++], sizeof(s.kinds[0]), "%s", scene);
    }
    while (s.head - s.tail >= kSlots - 1u) // the GPU is that far behind only when it hangs
        sceKernelDelayThread(1000);
    Pending& p = s.pending[s.head % kSlots];
    p.note.address = sceGxmGetNotificationRegion() + (s.head % kSlots);
    p.note.value = ++s.serial;
    p.kick = s.sceneStart ? s.sceneStart : sceKernelGetProcessTimeWide(); // just before sceGxmEndScene
    s.sceneStart = 0;
    p.vertices = s.enabled;
    p.vertexNote.address = sceGxmGetNotificationRegion() + kSlots + (s.head % kSlots);
    p.vertexNote.value = p.note.value;
    s.vertexNote = p.vertexNote;
    p.frame = s.sceneFrame;
    p.kind = kind;
    p.picture = s.clock ? s.clockPicture : 0u;
    p.display = display;
    s.note = p.note;
    __sync_synchronize();
    s.head = s.head + 1u;
    sceKernelSignalSema(s.sema, 1);
    return &s.note;
}

const SceGxmNotification* SceneVertexNotification() { return s.enabled && s.sema >= 0 ? &s.vertexNote : nullptr; }

void SceneStartsNow()
{
    if (!s.sceneStart)
        s.sceneStart = sceKernelGetProcessTimeWide();
}

void AddColumn(Column column, uint32_t micros)
{
    if (s.enabled)
        s.current.col[column] += micros;
}

void SetFrameDraws(uint32_t draws) { s.drawsNext = draws; }

void SetFrameGeometry(const uint32_t (&draws)[kGeometryKinds], const uint32_t (&triangles)[kGeometryKinds],
                      const uint32_t (&vertices)[kGeometryKinds])
{
    memcpy(s.geometryNext[0], draws, sizeof(draws));
    memcpy(s.geometryNext[1], triangles, sizeof(triangles));
    memcpy(s.geometryNext[2], vertices, sizeof(vertices));
}

void SetFlipColumn(const char* name) { snprintf(s.flipColumn, sizeof(s.flipColumn), "%s", name); }
void NoteFlip(uint32_t bits) { s.flipBits = bits; }

void NotePicture(const Picture& picture) { s.current.picture = picture; }

void Mark(Section section)
{
    if (!s.recording || (!s.laps && !AlwaysMeasured(section)))
        return;
    const uint64_t now = sceKernelGetProcessTimeWide();
    s.lap[s.laps && s.shadowPass ? 1 : 0][section] += now - s.mark;
    s.mark = now;
    ++s.markCount;
    if (section < kSecScene && s.laps)
    {
        const uint64_t run = RunClocks(s.mainThread);
        s.run[section] += run - s.markRun;
        s.markRun = run;
    }
}

void SetShadowPass(bool shadow) { s.shadowPass = shadow; }

void Note(const char* text)
{
    if (!s.recording || s.noteCount >= kMaxNotes)
        return;
    s.notes[s.noteCount].picture = static_cast<uint32_t>(s.frames.size()) - 1u; // the row of the csv
    snprintf(s.notes[s.noteCount].text, sizeof(s.notes[0].text), "%s", text);
    ++s.noteCount;
}

void Count(Counter counter, uint32_t n)
{
    if (s.recording)
        s.count[counter] += n;
}

void FrameEnd(uint32_t presentMicros, uint32_t submitMicros)
{
    if (!s.enabled)
        return;
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
    const uint64_t now = sceKernelGetProcessTimeWide();
    const uint64_t run = RunClocks(s.mainThread);
    if (s.recording && s.frames.size() <= kMaxFrames)
    {
        s.current.wall = static_cast<uint32_t>(now - s.lastFrameEnd);
        s.current.run = static_cast<uint32_t>(run - s.lastRun);
        s.current.present = presentMicros;
        s.current.submit = submitMicros;
        s.current.draws = s.drawsNext;
        // The waiter has been adding the GPU times of this frame into the entry made by Begin or by the frame before.
        Frame& f = s.frames.back();
        f.wall = s.current.wall;
        f.run = s.current.run;
        f.present = s.current.present;
        f.submit = s.current.submit;
        f.draws = s.current.draws;
        memcpy(f.geometry, s.geometryNext, sizeof(f.geometry));
        memcpy(f.col, s.current.col, sizeof(f.col));
        f.picture = s.current.picture;
        f.flip = s.flipBits;
        {
            for (uint32_t c = 0; c < kSecScene; ++c)
                f.part[c] = PackPartTime(s.lap[0][c] + s.lap[1][c] - s.lapBefore[c]);
            if (f.wall > 45000u && s.longFrameCount < sizeof(s.longFrames) / sizeof(s.longFrames[0]))
                NoteLongFrame(static_cast<uint32_t>(s.frames.size() - 1u), f.wall);
            for (uint32_t c = 0; c < kSecCount; ++c)
                s.lapBefore[c] = s.lap[0][c] + s.lap[1][c];
        }
        s.frames.push_back(Frame{});
    }
    s.current = Frame{};
    s.lastFrameEnd = now;
    s.lastRun = run;
}

void SubmitBegins() { s.sceneFrame = s.recording && !s.frames.empty() ? static_cast<int32_t>(s.frames.size()) - 1 : -1; }

void InputRead() { s.inputAt = sceKernelGetProcessTimeWide(); }

void Queued() { s.queuedInput[s.queuedCount++ % 8u] = s.inputAt; }

void Shown(uint32_t blanks)
{
    const uint64_t delay = sceKernelGetProcessTimeWide() - s.queuedInput[s.shownCount++ % 8u];
    if (!s.recording)
        return;
    if (s.shownFirst)
    {
        s.shownFirst = false;
        return;
    }
    ++s.shown[std::min(blanks, kShownMax)];
    ++s.delays[std::min(static_cast<uint32_t>((delay + 16666u) / 16667u), kShownMax)];
    s.delaySum += delay;
    s.shownLongest = std::max(s.shownLongest, blanks);
    s.shownRow = blanks >= 3u ? s.shownRow + 1u : 0u;
    s.shownLongestRow = std::max(s.shownLongestRow, s.shownRow);
}

void ReadCounter(const void* picture, uint32_t pitch)
{
    if (!s.counter || !s.recording)
        return;
    constexpr uint32_t kGreen = 0xFF00FF00u, kTop = 14u, kLeft[2] = {11u, 23u};
    State::Number now = {};
    for (uint32_t y = 0; y < 15u; ++y)
        for (uint32_t digit = 0; digit < 2u; ++digit)
        {
            uint32_t row[10];
            memcpy(row, static_cast<const uint32_t*>(picture) + (kTop + y) * pitch + kLeft[digit], sizeof(row));
            for (const uint32_t pixel : row)
                now.rows[y] = now.rows[y] << 1 | (pixel == kGreen ? 1u : 0u);
        }
    uint32_t i = 0;
    while (i < s.numberCount && memcmp(s.numbers[i].rows, now.rows, sizeof(now.rows)) != 0)
        ++i;
    if (i == s.numberCount)
    {
        if (i == sizeof(s.numbers) / sizeof(s.numbers[0]))
            return;
        s.numbers[i] = now;
        ++s.numberCount;
    }
    ++s.numbers[i].pictures;
}

void Begin(const char* name)
{
    if (!s.enabled)
        return;
    snprintf(s.name, sizeof(s.name), "%s", name);
    FinishSubmit();
    sceGxmDisplayQueueFinish();
    while (s.tail != s.head)
        sceKernelDelayThread(1000);
    s.frames.clear();
    s.frames.push_back(Frame{});
    if (s.idle)
    {
        StartIdleProbes();
        for (int c = 0; c < kCores; ++c)
            s.idleRun[c] = s.idleThread[c] >= 0 ? RunClocks(s.idleThread[c]) : 0u;
    }
    for (uint32_t i = 0; i < s.threadCount; ++i)
        s.threads[i].runStart = RunClocks(s.threads[i].id);
    s.current = Frame{};
    memset(s.lap, 0, sizeof(s.lap));
    memset(s.run, 0, sizeof(s.run));
    memset(s.lapBefore, 0, sizeof(s.lapBefore));
    s.longFrameCount = 0;
    s.numberCount = 0;
    s.noteCount = 0;
    memset(s.count, 0, sizeof(s.count));
    s.markCount = 0;
    s.shadowPass = false;
    memset(s.shown, 0, sizeof(s.shown));
    memset(s.delays, 0, sizeof(s.delays));
    s.delaySum = 0;
    s.shownLongest = s.shownRow = s.shownLongestRow = 0;
    s.shownFirst = true;
    s.segmentStart = s.lastFrameEnd = s.mark = sceKernelGetProcessTimeWide();
    s.lastRun = s.markRun = RunClocks(s.mainThread);
    s.recording = true;
}

void End()
{
    if (!s.enabled || !s.recording)
        return;
    FinishSubmit();
    const uint64_t wall = sceKernelGetProcessTimeWide() - s.segmentStart;
    sceGxmDisplayQueueFinish(); // the last pictures count too
    s.recording = false;
    LogThreads(wall);
    StopIdleProbes();
    while (s.tail != s.head)
        sceKernelDelayThread(1000);
    s.frames.pop_back(); // the frame that was begun and not presented
    PERF_LOG("PERF %s frames=%u draws=%u fps=%.1f\n", s.name, static_cast<unsigned>(s.frames.size()),
             s.frames.empty() ? 0u : static_cast<unsigned>(s.frames.back().draws),
             wall ? 1.0e6 * s.frames.size() / wall : 0.0);
    LogSeries("cpu", [](const Frame& f) { return f.wall - std::min(f.wall, f.present); });
    LogSeries("run", [](const Frame& f) { return f.run; });
    LogSeries("submit", [](const Frame& f) { return f.submit; });
    LogSeries("gpu", [](const Frame& f) { return f.gpu; });
    LogSeries("wall", [](const Frame& f) { return f.wall; });
    if (!s.noVsync)
        PERF_LOG("PERFSHOWN %s pictures by 1/60 s on the screen: 1:%u 2:%u 3:%u 4:%u 5:%u 6:%u 7+:%u longest %u, longest row of 3 and more %u\n",
                 s.name, static_cast<unsigned>(s.shown[1]), static_cast<unsigned>(s.shown[2]), static_cast<unsigned>(s.shown[3]),
                 static_cast<unsigned>(s.shown[4]), static_cast<unsigned>(s.shown[5]), static_cast<unsigned>(s.shown[6]),
                 static_cast<unsigned>(s.shown[7]), static_cast<unsigned>(s.shownLongest), static_cast<unsigned>(s.shownLongestRow));
    uint32_t pictures = 0;
    for (const uint32_t n : s.delays)
        pictures += n;
    if (!s.noVsync && pictures)
        PERF_LOG("PERFDELAY %s input read to screen: mean %.1f ms; up to 1/60 s x 1:%u 2:%u 3:%u 4:%u 5:%u 6:%u 7+:%u\n", s.name,
                 s.delaySum / 1000.0 / pictures, static_cast<unsigned>(s.delays[1]), static_cast<unsigned>(s.delays[2]),
                 static_cast<unsigned>(s.delays[3]), static_cast<unsigned>(s.delays[4]), static_cast<unsigned>(s.delays[5]),
                 static_cast<unsigned>(s.delays[6]), static_cast<unsigned>(s.delays[7]));
    for (uint32_t i = 0; i < s.noteCount; ++i)
        PERF_LOG("PERFNOTE %s picture %u: %s\n", s.name, static_cast<unsigned>(s.notes[i].picture), s.notes[i].text);
    char line[768];
    for (uint32_t i = 0; i < s.numberCount; ++i)
    {
        int at = snprintf(line, sizeof(line), "PERFCOUNTER %s %u ", s.name, static_cast<unsigned>(s.numbers[i].pictures));
        for (const uint32_t row : s.numbers[i].rows)
            at += snprintf(line + at, sizeof(line) - static_cast<size_t>(at), "%05x", static_cast<unsigned>(row));
        PERF_LOG("%s\n", line);
    }
    int len = snprintf(line, sizeof(line), "PERFSCENES %s", s.name);
    for (uint32_t k = 0; k < s.kindCount && len < static_cast<int>(sizeof(line)) - 48; ++k)
    {
        uint64_t sum = 0;
        for (const Frame& f : s.frames)
            sum += f.scene[k];
        len += snprintf(line + len, sizeof(line) - len, " [%s]=%.2f", s.kinds[k],
                        s.frames.empty() ? 0.0 : sum / 1000.0 / s.frames.size());
    }
    PERF_LOG("%s\n", line);
    len = snprintf(line, sizeof(line), "PERFCOLS %s", s.name);
    static const char* const kColNames[kColCount] = {"sim", "sound", "stream", "terrain", "sector", "physic", "ground", "veg", "racers", "traffic", "move", "effects", "shaderload", "shadermake", "join",
                                                     "proplist", "proptake", "near", "placed", "archives", "upload", "trunks",
                                                     "walls", "groundjob", "roadjob", "plantjob", "riderjob"};
    for (uint32_t c = 0; c < kColCount; ++c)
    {
        uint64_t sum = 0;
        uint32_t top = 0;
        for (const Frame& f : s.frames)
        {
            sum += f.col[c];
            top = std::max(top, f.col[c]);
        }
        len += snprintf(line + len, sizeof(line) - len, " %s=%.2f/%.1f", kColNames[c],
                        s.frames.empty() ? 0.0 : sum / 1000.0 / s.frames.size(), top / 1000.0);
    }
    PERF_LOG("%s\n", line);
    if (!s.frames.empty())
    {
        const double n = static_cast<double>(s.frames.size());
        static const char* const kCntNames[kCntCount] = {"vbuffers", "vreused", "fbuffers", "freused", "ubytes", "bitmaps",
                                                     "smokes", "smokesteps", "smokeparticles", "smoketoned", "vehicles",
                                                     "shadowsolid", "shadowtested", "renames", "gpublocks"};
        len = snprintf(line, sizeof(line), "PERFCOUNT %s", s.name);
        for (uint32_t c = 0; c < kCntCount; ++c)
            len += snprintf(line + len, sizeof(line) - len, c >= kCntRenames ? " %s=%.3f" : " %s=%.0f", kCntNames[c], s.count[c] / n);
        PERF_LOG("%s\n", line);
        LogLaps(n);
        // What the wait at the end of the picture waits for: the longer of the two workers, each with its jobs in their order
        const auto mean = [&](Column c) {
            uint64_t sum = 0;
            for (const Frame& f : s.frames)
                sum += f.col[c];
            return sum / 1000.0 / n;
        };
        PERF_LOG("PERFJOBS %s jobwait=%.2f waits for worker 1: walls=%.2f ground=%.2f roads=%.2f, worker 2: plants=%.2f riders=%.2f\n", s.name,
                 s.lap[0][kSecJobWait] / 1000.0 / n, mean(kColWalls), mean(kColGroundJob), mean(kColRoadJob), mean(kColPlantJob),
                 mean(kColRiderJob));
    }
    WriteCsv();
}

} // namespace perf
} // namespace fuelgx
