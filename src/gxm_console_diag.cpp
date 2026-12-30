// Console diagnostics & capture helpers, gated on ux0:/data/fuelgx/ existing.
// When the directory is absent (e.g. default Vita3K runs), __wrap_sceClibPrintf and
// fuelgx_console_on_swap perform zero file I/O and emit no extra log lines.
#include <psp2/gxm.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "fuelgx/gxm_backend.h"
#include "fuelgx/io_probe.h"
#include "fuelgx/perf_probe.h"

namespace
{

constexpr const char* kDiagDir = "ux0:/data/fuelgx";
constexpr const char* kDiagFlagPath = "ux0:/data/fuelgx/console_run.flag";
constexpr const char* kLogPath = "ux0:/data/fuelgx/log.txt";
constexpr int kShotQueueCap = 6;
constexpr int kShotDelayFrames = 5;
constexpr int kFlushLineThreshold = 400;

int s_diagState = -1; /* -1 unchecked, 0 absent, 1 active */
int s_inWrap = 0;
// Every thread logs: held for all of the state below, except the frame times of the render thread.
struct DiagLock
{
    SceKernelLwMutexWork mutex;
    DiagLock() { sceKernelCreateLwMutex(&mutex, "fuelgx_log", SCE_KERNEL_MUTEX_ATTR_RECURSIVE, 0, nullptr); }
};
class DiagGuard
{
public:
    DiagGuard() { sceKernelLockLwMutex(&Mutex(), 1, nullptr); }
    ~DiagGuard() { sceKernelUnlockLwMutex(&Mutex(), 1); }

private:
    static SceKernelLwMutexWork& Mutex()
    {
        static DiagLock lock;
        return lock.mutex;
    }
};
int s_logOpened = 0;
int s_totalLines = 0;
char s_logBuf[2048];
size_t s_logBufLen = 0;

struct PendingShot
{
    char filename[64];
    int framesLeft;
};

PendingShot s_shotQueue[kShotQueueCap];
int s_shotHead = 0;
int s_shotCount = 0;
char s_lastQueuedFilename[64];

SceUInt64 s_perfWindowStartUs = 0;
SceUInt64 s_perfPrevSwapUs = 0;
unsigned s_perfFrames = 0;
SceUInt64 s_perfSumUs = 0;
SceUInt64 s_perfMaxUs = 0;

uint8_t s_bmpChunk[16 * 960 * 3];
uint8_t s_bmpRowBuf[4096 * 3];

void WriteLe16(uint8_t* dst, uint16_t v)
{
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void WriteLe32(uint8_t* dst, uint32_t v)
{
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

bool HasFlushKeyword(const char* line)
{
    return strstr(line, "STEP ") != nullptr || strstr(line, "FAIL") != nullptr ||
           strstr(line, "PASS") != nullptr || strstr(line, "SHOW") != nullptr ||
           strstr(line, "HOLD") != nullptr || strstr(line, "done") != nullptr ||
           strstr(line, "captured ") != nullptr || strstr(line, "perf:") != nullptr ||
           strstr(line, "PERF") != nullptr || strstr(line, "REFVIEW ") != nullptr;
}

namespace iop = fuelgx::ioprobe;

SceUID LogOpen(int flags)
{
    return iop::Timed(iop::kLog, iop::kOpen, kLogPath, [&] { return sceIoOpen(kLogPath, flags, 0666); });
}

void LogClose(SceUID fd)
{
    iop::Timed(iop::kLog, iop::kClose, kLogPath, [&] { return sceIoClose(fd); });
}

void WriteAll(SceUID fd, const void* data, size_t len)
{
    if (len == 0)
        return;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    size_t written = 0;
    while (written < len)
    {
        const int w = iop::Timed(iop::kLog, iop::kWrite, kLogPath,
                                 [&] { return sceIoWrite(fd, p + written, static_cast<SceSize>(len - written)); });
        if (w <= 0)
            break;
        written += static_cast<size_t>(w);
    }
}

void MirrorLogLine(const char* line, size_t len)
{
    if (len == 0)
        return;

    if (!s_logOpened)
    {
        const SceUID fd = LogOpen(SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC);
        if (fd >= 0)
        {
            WriteAll(fd, line, len);
            LogClose(fd);
            s_logOpened = 1;
        }
        s_totalLines++;
        return;
    }

    const bool flushNow = (s_totalLines < kFlushLineThreshold) || HasFlushKeyword(line);
    s_totalLines++;

    if (flushNow || len >= sizeof(s_logBuf))
    {
        const SceUID fd = LogOpen(SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND);
        if (fd >= 0)
        {
            if (s_logBufLen > 0)
            {
                WriteAll(fd, s_logBuf, s_logBufLen);
                s_logBufLen = 0;
            }
            WriteAll(fd, line, len);
            LogClose(fd);
        }
        return;
    }

    if (s_logBufLen + len > sizeof(s_logBuf))
    {
        const SceUID fd = LogOpen(SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND);
        if (fd >= 0)
        {
            WriteAll(fd, s_logBuf, s_logBufLen);
            LogClose(fd);
        }
        s_logBufLen = 0;
    }

    memcpy(s_logBuf + s_logBufLen, line, len);
    s_logBufLen += len;

    if (s_logBufLen == sizeof(s_logBuf))
    {
        const SceUID fd = LogOpen(SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND);
        if (fd >= 0)
        {
            WriteAll(fd, s_logBuf, s_logBufLen);
            LogClose(fd);
        }
        s_logBufLen = 0;
    }
}

void EnqueueShot(const char* filename)
{
    if (!filename || filename[0] == '\0')
        return;
    if (strcmp(s_lastQueuedFilename, filename) == 0)
        return;
    if (s_shotCount >= kShotQueueCap)
        return;

    const int tail = (s_shotHead + s_shotCount) % kShotQueueCap;
    snprintf(s_shotQueue[tail].filename, sizeof(s_shotQueue[tail].filename), "%s", filename);
    s_shotQueue[tail].framesLeft = kShotDelayFrames;
    s_shotCount++;
    snprintf(s_lastQueuedFilename, sizeof(s_lastQueuedFilename), "%s", filename);
}

// One step per frame: true when the oldest shot is due.
bool TakeDueShot(char (&filename)[64])
{
    DiagGuard guard;
    if (s_shotCount == 0 || s_shotQueue[s_shotHead].framesLeft-- > 0)
        return false;
    memcpy(filename, s_shotQueue[s_shotHead].filename, sizeof(filename));
    s_shotHead = (s_shotHead + 1) % kShotQueueCap;
    s_shotCount--;
    return true;
}

void ExtractPhaseFilename(const char* afterPrefix, char* out, size_t outSize)
{
    char phase[48];
    size_t n = 0;
    while (afterPrefix[n] != '\0' && n + 1 < sizeof(phase))
    {
        const char c = afterPrefix[n];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            break;
        phase[n++] = c;
    }
    phase[n] = '\0';
    if (n > 0)
        snprintf(out, outSize, "screenshot_%s.bmp", phase);
    else
        snprintf(out, outSize, "screenshot.bmp");
}

void CheckShotTriggers(const char* line)
{
    char filename[64];
    const char* p = nullptr;

    if (strstr(line, "[backend_boot] phase 1 (green)") != nullptr)
    {
        EnqueueShot("screenshot_phase1.bmp");
    }
    else if (strstr(line, "HOLD start") != nullptr ||
             strstr(line, "SHOW start") != nullptr ||
             strstr(line, "UNIPROBE SHOW") != nullptr)
    {
        EnqueueShot("screenshot.bmp");
    }
    else if ((p = strstr(line, "SELFTEST3D SHOW ")) != nullptr)
    {
        ExtractPhaseFilename(p + strlen("SELFTEST3D SHOW "), filename, sizeof(filename));
        EnqueueShot(filename);
    }
    else if ((p = strstr(line, "GAMESHADER SHOW ")) != nullptr)
    {
        ExtractPhaseFilename(p + strlen("GAMESHADER SHOW "), filename, sizeof(filename));
        EnqueueShot(filename);
    }
    else if ((p = strstr(line, "REFVIEW SHOW ")) != nullptr)
    {
        ExtractPhaseFilename(p + strlen("REFVIEW SHOW "), filename, sizeof(filename));
        EnqueueShot(filename);
    }
    else if ((p = strstr(line, "INGAME SHOW ")) != nullptr)
    {
        ExtractPhaseFilename(p + strlen("INGAME SHOW "), filename, sizeof(filename));
        EnqueueShot(filename);
    }
}

void ConvertRowAbgrToBgr(uint8_t* dst, const uint32_t* src, int width, uint32_t rowBytes)
{
    for (int x = 0; x < width; ++x)
    {
        const uint32_t v = src[x];
        /* GXM A8B8G8R8 (0xAABBGGRR: byte0=R, byte1=G, byte2=B) -> BMP BGR (byte0=B, byte1=G, byte2=R). */
        dst[x * 3 + 0] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        dst[x * 3 + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        dst[x * 3 + 2] = static_cast<uint8_t>(v & 0xFFu);
    }
    for (uint32_t pad = static_cast<uint32_t>(width * 3); pad < rowBytes; ++pad)
        dst[pad] = 0;
}

} // namespace

extern "C" int __real_sceClibPrintf(const char* fmt, ...);

namespace fuelgx
{
namespace ioprobe
{
namespace
{
constexpr uint64_t kSlowMicros = 200000u;
constexpr int kSlowKept = 48;
struct Call
{
    uint32_t micros;
    uint32_t atMs; // when it began
    uint8_t site, op;
    char file[64];
    char thread[32];
};
Call s_longest[kSites][kOps];
Call s_slow[kSlowKept];
int s_slowCount;

// inSummary: through the log (and so to log.txt under the run flag); else over PrincessLog only, no card write
void Print(const char* head, const Call& c, bool inSummary)
{
    static const char* const kSite[] = {"log", "screenshot", "WriteAllBytesToFile", "music", "world streaming"};
    static const char* const kOp[] = {"open", "write", "close", "read"};
    (inSummary ? sceClibPrintf : __real_sceClibPrintf)("[fuelgx] %s %s %s: %u us, began at %u ms, thread %s, %s\n",
                                                       head, kSite[c.site], kOp[c.op], c.micros, c.atMs, c.thread, c.file);
}
} // namespace

// The calls of one site are not made by two threads at once, the sites have their own slots; the list of slow ones may
// lose an entry if two threads add at the same moment, which the line printed right away still shows.
void Note(Site site, Op op, const char* file, uint64_t startMicros)
{
    const uint64_t took = sceKernelGetProcessTimeWide() - startMicros;
    if (took <= s_longest[site][op].micros && took <= kSlowMicros)
        return;
    Call c = {};
    c.micros = static_cast<uint32_t>(took);
    c.atMs = static_cast<uint32_t>(startMicros / 1000u);
    c.site = static_cast<uint8_t>(site);
    c.op = static_cast<uint8_t>(op);
    snprintf(c.file, sizeof(c.file), "%s", file);
    SceKernelThreadInfo info;
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) >= 0)
        snprintf(c.thread, sizeof(c.thread), "%s", info.name);
    if (took > s_longest[site][op].micros)
        s_longest[site][op] = c;
    if (took > kSlowMicros)
    {
        if (s_slowCount < kSlowKept)
            s_slow[s_slowCount++] = c;
        Print("IOSLOW", c, false);
    }
}

void Report()
{
    for (int i = 0; i < s_slowCount; ++i)
    {
        const Call c = s_slow[i];
        Print("IOSUM slow", c, true);
    }
    for (int site = 0; site < kSites; ++site)
        for (int op = 0; op < kOps; ++op)
            if (s_longest[site][op].micros)
            {
                const Call c = s_longest[site][op];
                Print("IOSUM longest", c, true);
            }
    sceClibPrintf("[fuelgx] IOSUM end: %d calls over 200 ms\n", s_slowCount);
}
} // namespace ioprobe
} // namespace fuelgx

extern "C" int fuelgx_console_diag_active(void)
{
    if (s_diagState < 0)
    {
        SceIoStat st;
        memset(&st, 0, sizeof(st));
        if (sceIoGetstat(kDiagFlagPath, &st) >= 0)
            s_diagState = 1;
        else
            s_diagState = 0;
    }
    return s_diagState;
}

extern "C" int __wrap_sceClibPrintf(const char* fmt, ...)
{
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (len < 0)
        return len;
    if (static_cast<size_t>(len) >= sizeof(line))
        len = static_cast<int>(sizeof(line)) - 1;

    const int ret = __real_sceClibPrintf("%s", line);

    // Without the run flag nothing goes to the card while the drive is on. With ux0:data/fuelgx/gaps.flag the music and card
    // timing lines are kept here and written once, after the last line of the end summary.
    static int gaps = -1;
    if (gaps < 0 && len > 0 && !fuelgx_console_diag_active())
    {
        SceIoStat st;
        memset(&st, 0, sizeof(st));
        gaps = sceIoGetstat("ux0:/data/fuelgx/gaps.flag", &st) >= 0 ? 1 : 0;
    }
    if (len > 0 && !fuelgx_console_diag_active() && gaps == 1 &&
        (strstr(line, "MUSIC") || strstr(line, "IOSUM") || strstr(line, "IOSLOW") || strstr(line, "REFVIEW DONE") ||
         strstr(line, "SOUND COST: vehicles=8")))
    {
        DiagGuard guard;
        static char kept[16384];
        static size_t used = 0;
        const size_t n = static_cast<size_t>(len) < sizeof(kept) - used ? static_cast<size_t>(len) : sizeof(kept) - used;
        memcpy(kept + used, line, n);
        used += n;
        if (strstr(line, "SOUND COST: vehicles=8"))
        {
            const SceUID fd = sceIoOpen("ux0:/data/fuelgx/gaps.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
            if (fd >= 0)
            {
                sceIoWrite(fd, kept, static_cast<SceSize>(used));
                sceIoClose(fd);
            }
        }
    }

    if (len > 0 && fuelgx_console_diag_active())
    {
        DiagGuard guard;
        if (!s_inWrap) // a message of the code below
        {
            s_inWrap = 1;
            MirrorLogLine(line, static_cast<size_t>(len));
            CheckShotTriggers(line);
            s_inWrap = 0;
        }
    }
    return ret;
}

extern "C" int fuelgx_save_display_bmp(const char* path, const void* abgrPixels, int width, int height,
                                       int stridePixels)
{
    if (!path || !abgrPixels || width <= 0 || height <= 0 || stridePixels < width || width > 4096)
        return -1;

    const uint32_t rowBytes = static_cast<uint32_t>((width * 3 + 3) & ~3);
    const uint32_t imgBytes = rowBytes * static_cast<uint32_t>(height);
    const uint32_t fileBytes = 54u + imgBytes;

    uint8_t hdr[54];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B';
    hdr[1] = 'M';
    WriteLe32(hdr + 2, fileBytes);
    WriteLe32(hdr + 10, 54u);
    WriteLe32(hdr + 14, 40u);
    WriteLe32(hdr + 18, static_cast<uint32_t>(width));
    WriteLe32(hdr + 22, static_cast<uint32_t>(height)); /* positive = bottom-up rows */
    WriteLe16(hdr + 26, 1u);
    WriteLe16(hdr + 28, 24u);
    WriteLe32(hdr + 34, imgBytes);

    namespace iop = fuelgx::ioprobe;
    const auto put = [&](SceUID to, const void* data, SceSize n) {
        return iop::Timed(iop::kShot, iop::kWrite, path, [&] { return sceIoWrite(to, data, n); });
    };
    const SceUID fd = iop::Timed(iop::kShot, iop::kOpen, path,
                                 [&] { return sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666); });
    if (fd < 0)
        return fd;

    int rc = 0;
    if (put(fd, hdr, sizeof(hdr)) != static_cast<int>(sizeof(hdr)))
    {
        rc = -2;
    }
    else
    {
        const uint32_t* srcBase = static_cast<const uint32_t*>(abgrPixels);
        if (width == 960)
        {
            const int chunkRows = 16;
            for (int dstRowBase = 0; dstRowBase < height && rc == 0; dstRowBase += chunkRows)
            {
                const int rows = (dstRowBase + chunkRows <= height) ? chunkRows : (height - dstRowBase);
                for (int r = 0; r < rows; ++r)
                {
                    const int srcY = height - 1 - (dstRowBase + r);
                    ConvertRowAbgrToBgr(s_bmpChunk + static_cast<size_t>(r) * rowBytes,
                                        srcBase + static_cast<size_t>(srcY) * stridePixels, width, rowBytes);
                }
                const SceSize toWrite = static_cast<SceSize>(static_cast<size_t>(rows) * rowBytes);
                if (put(fd, s_bmpChunk, toWrite) != static_cast<int>(toWrite))
                    rc = -3;
            }
        }
        else
        {
            for (int dstRow = 0; dstRow < height && rc == 0; ++dstRow)
            {
                const int srcY = height - 1 - dstRow;
                ConvertRowAbgrToBgr(s_bmpRowBuf, srcBase + static_cast<size_t>(srcY) * stridePixels, width, rowBytes);
                if (put(fd, s_bmpRowBuf, rowBytes) != static_cast<int>(rowBytes))
                    rc = -3;
            }
        }
    }

    iop::Timed(iop::kShot, iop::kClose, path, [&] { return sceIoClose(fd); });
    return rc;
}

extern "C" void fuelgx_console_on_swap(FuelgxDevice* dev)
{
    if (!dev || !fuelgx_console_diag_active())
        return;

    const SceUInt64 nowUs = sceKernelGetProcessTimeWide();
    if (s_perfWindowStartUs == 0)
    {
        s_perfWindowStartUs = nowUs;
        s_perfPrevSwapUs = nowUs;
    }
    else
    {
        const SceUInt64 dtUs = (nowUs >= s_perfPrevSwapUs) ? (nowUs - s_perfPrevSwapUs) : 0;
        s_perfPrevSwapUs = nowUs;
        s_perfFrames++;
        s_perfSumUs += dtUs;
        if (dtUs > s_perfMaxUs)
            s_perfMaxUs = dtUs;

        const SceUInt64 elapsedUs = (nowUs >= s_perfWindowStartUs) ? (nowUs - s_perfWindowStartUs) : 0;
        if (elapsedUs >= 1000000ull && s_perfFrames > 0)
        {
            const unsigned meanUs = static_cast<unsigned>(s_perfSumUs / s_perfFrames);
            const unsigned worstUs = static_cast<unsigned>(s_perfMaxUs);
            if (!fuelgx::perf::Enabled()) // this line writes the log file, which a measured run must not do
                sceClibPrintf("[fuelgx] perf: %u frames, mean %u.%02u ms, worst %u.%02u ms\n", s_perfFrames,
                          meanUs / 1000u, (meanUs % 1000u) / 10u, worstUs / 1000u, (worstUs % 1000u) / 10u);
            s_perfWindowStartUs = nowUs;
            s_perfFrames = 0;
            s_perfSumUs = 0;
            s_perfMaxUs = 0;
        }
    }

    char filename[64];
    if (TakeDueShot(filename))
    {
        int rc = -1;
        if (dev->ctx && dev->fb[dev->front])
        {
            sceGxmDisplayQueueFinish();
            sceGxmFinish(dev->ctx);
            char fullPath[128];
            snprintf(fullPath, sizeof(fullPath), "%s/%s", kDiagDir, filename);
            rc = fuelgx_save_display_bmp(fullPath, dev->fb[dev->front], dev->cbd[dev->front].width,
                                         dev->cbd[dev->front].height,
                                         FUELGX_SCREEN_STRIDE);
        }
        sceClibPrintf("[fuelgx] captured %s/%s (%s)\n", kDiagDir, filename, rc == 0 ? "ok" : "err");
    }
}
