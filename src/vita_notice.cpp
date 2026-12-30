#include "fuelgx/vita_notice.h"

#ifdef __vita__

#include <string.h>

#include <atomic>

#include <psp2/common_dialog.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/message_dialog.h>

#include "fuelgx/side_thread.h"
#include "gxm_internal.h"
#include "gxm_targets_internal.h"

namespace fuelgx
{
namespace
{
constexpr int kW = 960, kH = 544, kStride = FUELGX_SCREEN_STRIDE;
void Flip(const void*) {}

// The next picture of the dialog, drawn at `base`.
void DialogPicture(void* base, SceGxmSyncObject* sync)
{
    memset(base, 0, kStride * kH * 4);
    SceCommonDialogUpdateParam update;
    memset(&update, 0, sizeof(update));
    update.renderTarget.colorFormat = SCE_GXM_COLOR_FORMAT_A8B8G8R8;
    update.renderTarget.surfaceType = SCE_GXM_COLOR_SURFACE_LINEAR;
    update.renderTarget.width = kW;
    update.renderTarget.height = kH;
    update.renderTarget.strideInPixels = kStride;
    update.renderTarget.colorSurfaceData = base;
    update.displaySyncObject = sync;
    sceCommonDialogUpdate(&update);

    SceDisplayFrameBuf frame;
    memset(&frame, 0, sizeof(frame));
    frame.size = sizeof(frame);
    frame.base = base;
    frame.pitch = kStride;
    frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    frame.width = kW;
    frame.height = kH;
    sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
}

bool Begin(const SceMsgDialogParam& param)
{
    const int started = sceMsgDialogInit(&param);
    if (started < 0)
        FUELGX_LOG("FAIL sceMsgDialogInit -> 0x%08X\n", static_cast<unsigned>(started));
    return started >= 0;
}
bool Stands() { return sceMsgDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED; }
} // namespace

void ShowNotice(const char* text)
{
    FUELGX_LOG("notice: %s\n", text);
    SceGxmInitializeParams gxm;
    memset(&gxm, 0, sizeof(gxm));
    gxm.displayQueueMaxPendingCount = 1;
    gxm.displayQueueCallback = Flip;
    gxm.displayQueueCallbackDataSize = sizeof(void*);
    gxm.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
    const int up = sceGxmInitialize(&gxm);
    if (up < 0 && up != static_cast<int>(SCE_GXM_ERROR_ALREADY_INITIALIZED))
        FUELGX_LOG("FAIL notice: sceGxmInitialize -> 0x%08X\n", static_cast<unsigned>(up));

    const uint32_t bytes = 0x240000u; // kStride * kH * 4, in whole 256 KiB as CDRAM blocks are
    const SceUID block = sceKernelAllocMemBlock("fuelgx_notice", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes, nullptr);
    void* base = nullptr;
    SceGxmSyncObject* sync = nullptr;
    int rc = block < 0 ? block : sceKernelGetMemBlockBase(block, &base);
    if (rc >= 0)
        rc = sceGxmMapMemory(base, bytes, SCE_GXM_MEMORY_ATTRIB_RW);
    if (rc >= 0)
        rc = sceGxmSyncObjectCreate(&sync);
    if (rc < 0)
    {
        FUELGX_LOG("FAIL notice: no screen (0x%08X, block 0x%08X)\n", static_cast<unsigned>(rc), static_cast<unsigned>(block));
        if (block >= 0)
            sceKernelFreeMemBlock(block);
        if (up >= 0)
            sceGxmTerminate();
        return;
    }

    SceMsgDialogUserMessageParam message;
    memset(&message, 0, sizeof(message));
    message.buttonType = SCE_MSG_DIALOG_BUTTON_TYPE_OK;
    message.msg = reinterpret_cast<const SceChar8*>(text);
    SceMsgDialogParam param;
    sceMsgDialogParamInit(&param);
    param.mode = SCE_MSG_DIALOG_MODE_USER_MSG;
    param.userMsgParam = &message;
    if (Begin(param))
    {
        while (Stands())
            DialogPicture(base, sync);
        sceMsgDialogTerm();
    }
    sceDisplaySetFrameBuf(nullptr, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart(); // until then the display still reads the picture that is freed below
    sceDisplayWaitVblankStart();
    sceGxmSyncObjectDestroy(sync);
    sceGxmUnmapMemory(base);
    sceKernelFreeMemBlock(block);
    if (up >= 0)
        sceGxmTerminate();
}

void ShowWhile(uint32_t patienceMs, const std::function<void()>& work, const std::function<NoticeBar()>& bar)
{
    std::atomic<bool> done{false};
    SideThread worker("fuelgx_startwork", [&] { work(); done.store(true); }, 1024); // the translator recurses
    for (uint32_t waited = 0u; waited < patienceMs && !done.load(); waited += 10u)
        sceKernelDelayThread(10000u);
    // The renderer's own display buffer, which stays when the start goes on. A block that is freed after the message will
    // not do: the emulator reads the last picture until the next one comes, even after "no picture".
    const FuelgxDevice* d = gxm::g_tt.dev;
    if (done.load() || !d)
        return;
    NoticeBar now = bar();
    FUELGX_LOG("notice with a bar: %s\n", now.text.c_str());
    SceMsgDialogProgressBarParam progress;
    memset(&progress, 0, sizeof(progress));
    progress.barType = SCE_MSG_DIALOG_PROGRESSBAR_TYPE_PERCENTAGE;
    progress.msg = reinterpret_cast<const SceChar8*>(now.text.c_str());
    SceMsgDialogParam param;
    sceMsgDialogParamInit(&param);
    param.mode = SCE_MSG_DIALOG_MODE_PROGRESS_BAR;
    param.progBarParam = &progress;
    if (!Begin(param))
        return; // the work goes on without a picture
    bool closing = false;
    std::string shown = now.text;
    for (uint32_t n = 0u; Stands(); ++n)
    {
        if (n % 30u == 0u && !closing && sceMsgDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_RUNNING)
        {
            now = bar();
            sceMsgDialogProgressBarSetValue(SCE_MSG_DIALOG_PROGRESSBAR_TARGET_BAR_DEFAULT, now.percent);
            if (now.text != shown)
                sceMsgDialogProgressBarSetMsg(SCE_MSG_DIALOG_PROGRESSBAR_TARGET_BAR_DEFAULT,
                                              reinterpret_cast<const SceChar8*>(now.text.c_str()));
            shown = now.text;
        }
        if (done.load() && !closing)
            closing = sceMsgDialogClose() >= 0; // not while it still opens
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        DialogPicture(d->fb[d->front], d->sync[d->front]);
    }
    sceMsgDialogTerm();
}

} // namespace fuelgx

#endif // __vita__
