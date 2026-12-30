#include "user_music_module.h"

#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/log.h>
#include <libavutil/mem.h>
#include <stdlib.h>
#include <string.h>

/* ---- Memory: FFmpeg is configured with --malloc-prefix=um_ ------------------------------------------------------------- */

#define ALIGN 64u /* The size of a header as well, so that all blocks stay aligned */

typedef struct Block
{
    uint32_t bytes;  /* With the header */
    uint32_t before; /* Bytes of the block before, 0 = the first */
    uint32_t used;
    uint32_t asked;
#ifndef __vita__
    struct Block *next, **self; /* Of those by malloc */
#endif
} Block;

typedef struct Piece /* The arena, and what came by More */
{
    uint8_t* base;
    uint32_t end;
} Piece;

static UmModule g_table;
static Piece g_pieces[2];
static uint32_t g_used, g_most, g_limit;
static int g_refused, g_asked;
static void* g_more;
#ifndef __vita__
static Block* g_all;
#endif

static Block* At(const Piece* p, uint32_t offset) { return (Block*)(void*)(p->base + offset); }

static void SetPiece(Piece* p, void* base, uint32_t bytes)
{
    p->base = (uint8_t*)base;
    p->end = base ? bytes / ALIGN * ALIGN : 0u;
    if (p->end)
    {
        memset(base, 0, sizeof(Block));
        At(p, 0u)->bytes = p->end;
    }
}

/* Whatever is still in use goes with it: after a lack of memory FFmpeg leaves something behind, and nothing else lives here */
static void Reset(void)
{
#ifndef __vita__
    while (g_all)
    {
        Block* b = g_all;
        g_all = b->next;
        free(b);
    }
#endif
    if (g_more)
        g_table.Less(g_table.user, g_more);
    g_more = NULL;
    g_asked = g_refused = 0;
    g_used = g_most = 0u;
    g_limit = g_table.arenaBytes;
    SetPiece(&g_pieces[0], g_table.arena, g_table.arenaBytes);
    SetPiece(&g_pieces[1], NULL, 0u);
}

static int More(void)
{
    uint32_t bytes = 0u;
    if (g_asked || !g_table.More)
        return 0;
    g_asked = 1;
    g_more = g_table.More(g_table.user, &bytes);
    if (!g_more)
        return 0;
    g_limit += bytes;
    if (g_table.arena)
        SetPiece(&g_pieces[1], g_more, bytes);
    return 1;
}

static void* Take(Piece* p, uint32_t bytes, uint32_t asked)
{
    /* The smallest one that is large enough; a decoder has a few hundred blocks and asks for them when it is opened */
    uint32_t best = p->end;
    for (uint32_t o = 0u; o < p->end; o += At(p, o)->bytes)
        if (!At(p, o)->used && At(p, o)->bytes >= bytes && (best == p->end || At(p, o)->bytes < At(p, best)->bytes))
            best = o;
    if (best == p->end)
        return NULL;
    Block* b = At(p, best);
    if (b->bytes - bytes >= 2u * ALIGN)
    {
        Block* rest = At(p, best + bytes);
        rest->bytes = b->bytes - bytes, rest->before = bytes, rest->used = 0u, rest->asked = 0u;
        if (best + b->bytes < p->end)
            At(p, best + b->bytes)->before = rest->bytes;
        b->bytes = bytes;
    }
    b->used = 1u, b->asked = asked;
    return b;
}

static Block* Find(uint32_t bytes, uint32_t asked)
{
#ifndef __vita__
    if (!g_table.arena)
    {
        Block* b = g_used + bytes <= g_limit ? (Block*)malloc(ALIGN + asked) : NULL;
        if (b)
        {
            b->bytes = bytes, b->asked = asked;
            b->next = g_all, b->self = &g_all;
            if (g_all)
                g_all->self = &b->next;
            g_all = b;
        }
        return b;
    }
#endif
    Block* b = (Block*)Take(&g_pieces[0], bytes, asked);
    return b ? b : (Block*)Take(&g_pieces[1], bytes, asked);
}

void* um_malloc(size_t size)
{
    if (size == 0u)
        size = 1u;
    if (size > 0x1000000u)
    {
        g_refused = 1;
        return NULL;
    }
    const uint32_t bytes = ((uint32_t)size + ALIGN - 1u) / ALIGN * ALIGN + ALIGN;
    Block* b = Find(bytes, (uint32_t)size);
    if (!b && More())
        b = Find(bytes, (uint32_t)size);
    if (!b)
    {
        g_refused = 1;
        return NULL;
    }
    g_used += b->bytes;
    g_most = g_used > g_most ? g_used : g_most;
    return (uint8_t*)b + ALIGN;
}

void um_free(void* at)
{
    if (!at)
        return;
    Block* b = (Block*)(void*)((uint8_t*)at - ALIGN);
    g_used -= b->bytes;
#ifndef __vita__
    if (!g_table.arena)
    {
        *b->self = b->next;
        if (b->next)
            b->next->self = b->self;
        free(b);
        return;
    }
#endif
    const uintptr_t a = (uintptr_t)b, second = (uintptr_t)g_pieces[1].base;
    const Piece* p = &g_pieces[g_pieces[1].end && a >= second && a - second < g_pieces[1].end];
    uint32_t o = (uint32_t)(a - (uintptr_t)p->base);
    b->used = 0u;
    if (o + b->bytes < p->end && !At(p, o + b->bytes)->used)
        b->bytes += At(p, o + b->bytes)->bytes;
    if (b->before && !At(p, o - b->before)->used)
    {
        o -= b->before;
        At(p, o)->bytes += b->bytes;
        b = At(p, o);
    }
    if (o + b->bytes < p->end)
        At(p, o + b->bytes)->before = b->bytes;
}

void* um_realloc(void* p, size_t size)
{
    if (!p)
        return um_malloc(size);
    const Block* b = (const Block*)(void*)((uint8_t*)p - ALIGN);
    if (g_table.arena && size <= b->bytes - ALIGN)
        return p;
    void* q = um_malloc(size);
    if (q)
    {
        memcpy(q, p, b->asked < size ? b->asked : size);
        um_free(p);
    }
    return q;
}

void* um_memalign(size_t align, size_t size) { return align <= ALIGN ? um_malloc(size) : NULL; }

int um_posix_memalign(void** p, size_t align, size_t size)
{
    *p = um_memalign(align, size);
    return *p ? 0 : 12; /* ENOMEM */
}

/* ---- Decoding ---------------------------------------------------------------------------------------------------------- */

static AVCodecContext* g_ctx;
static AVFrame* g_frame;
static AVPacket* g_packet;

static void Quiet(void* a, int b, const char* c, va_list d) { (void)a, (void)b, (void)c, (void)d; }

static void Close(void)
{
    avcodec_free_context(&g_ctx);
    av_frame_free(&g_frame);
    av_packet_free(&g_packet);
    ff_um_tables_free();
    if (g_more) /* The most stays to be asked for */
    {
        const uint32_t most = g_most;
        Reset();
        g_most = most;
    }
}

static int Open(int codec, const uint8_t* extra, int extraBytes, int rate, int channels, int bits)
{
    static const enum AVCodecID ids[] = {AV_CODEC_ID_NONE, AV_CODEC_ID_MP3,    AV_CODEC_ID_AAC, AV_CODEC_ID_ALAC,
                                         AV_CODEC_ID_VORBIS, AV_CODEC_ID_OPUS, AV_CODEC_ID_FLAC};
    Close();
    Reset();
    if (codec < UM_MP3 || codec > UM_FLAC || extraBytes < 0 || channels < 0 || channels > UM_MAX_CHANNELS)
        return UM_BAD;
    const AVCodec* c = avcodec_find_decoder(ids[codec]);
    if (!c)
        return UM_BAD;
    g_refused = 0;
    g_ctx = avcodec_alloc_context3(c);
    g_frame = av_frame_alloc();
    g_packet = av_packet_alloc();
    if (!g_ctx || !g_frame || !g_packet)
        goto no;
    if (extraBytes > 0)
    {
        g_ctx->extradata = av_mallocz((size_t)extraBytes + UM_PADDING);
        if (!g_ctx->extradata)
            goto no;
        memcpy(g_ctx->extradata, extra, (size_t)extraBytes);
        g_ctx->extradata_size = extraBytes;
    }
    g_ctx->sample_rate = rate;
    g_ctx->bits_per_coded_sample = bits;
    g_ctx->max_samples = UM_MAX_FRAMES;
    g_ctx->thread_count = 1;
    if (channels > 0)
        av_channel_layout_default(&g_ctx->ch_layout, channels);
    if (avcodec_open2(g_ctx, c, NULL) >= 0)
        return UM_OK;
no:;
    const int refused = g_refused;
    Close();
    return refused ? UM_NO_MEMORY : UM_BAD;
}

static int Packet(const uint8_t* bytes, int count)
{
    if (!g_ctx || count <= 0)
        return UM_BAD;
    g_refused = 0;
    /* Not counted by reference: FFmpeg would copy it, and the sender lets the bytes stand until Pcm has said 0. The decoders
     * here take a packet at once and give at most one frame for it, so the copy is made only when Pcm was not called. */
    av_packet_unref(g_packet);
    g_packet->data = (uint8_t*)(uintptr_t)bytes;
    g_packet->size = count;
    const int r = avcodec_send_packet(g_ctx, g_packet);
    av_packet_unref(g_packet);
    return g_refused ? UM_NO_MEMORY : r >= 0 ? UM_OK : UM_BAD;
}

static int Pcm(UmPcm* out)
{
    if (!g_ctx)
        return UM_BAD;
    const int r = avcodec_receive_frame(g_ctx, g_frame);
    if (g_refused)
        return UM_NO_MEMORY;
    if (r == AVERROR(EAGAIN) || r == AVERROR_EOF)
        return 0;
    if (r < 0)
        return UM_BAD;
    const int channels = g_frame->ch_layout.nb_channels;
    memset(out, 0, sizeof(*out));
    switch (av_get_packed_sample_fmt((enum AVSampleFormat)g_frame->format))
    {
        case AV_SAMPLE_FMT_FLT: out->format = UM_FLOAT; break;
        case AV_SAMPLE_FMT_S16: out->format = UM_S16; break;
        case AV_SAMPLE_FMT_S32: out->format = UM_S32; break;
        default: return UM_BAD;
    }
    if (channels < 1 || channels > UM_MAX_CHANNELS || g_frame->nb_samples < 1 || g_frame->nb_samples > UM_MAX_FRAMES)
        return UM_BAD;
    out->planar = av_sample_fmt_is_planar((enum AVSampleFormat)g_frame->format);
    for (int i = 0; i < (out->planar ? channels : 1); ++i)
        out->plane[i] = g_frame->extended_data[i];
    out->frames = g_frame->nb_samples;
    out->channels = channels;
    out->rate = g_frame->sample_rate;
    return 1;
}

static uint32_t Used(uint32_t* most)
{
    if (most)
        *most = g_most;
    return g_used;
}

int UmConnect(UmModule* table)
{
#ifdef __vita__
    if (table && !table->arena)
        return UM_BAD;
#endif
    if (!table || table->size != sizeof(UmModule) || table->version != UM_VERSION || table->arenaBytes < 4096u)
        return UM_BAD;
    if (!table->Less)
        table->More = NULL;
    g_table = *table;
    Reset();
    av_log_set_callback(Quiet);
    table->Open = Open;
    table->Packet = Packet;
    table->Pcm = Pcm;
    table->Close = Close;
    table->Used = Used;
    return UM_OK;
}

/* ---- The module on the Vita -------------------------------------------------------------------------------------------- */
#ifdef __vita__
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>

int module_start(SceSize count, void* args)
{
    if (count < sizeof(void*) || UmConnect(*(UmModule**)args) != UM_OK)
        return SCE_KERNEL_START_FAILED;
    return SCE_KERNEL_START_SUCCESS;
}
int module_stop(SceSize count, void* args)
{
    (void)count, (void)args;
    Close();
    return SCE_KERNEL_STOP_SUCCESS;
}
#endif
