/* The border between the game and the decoders of the player's own music. On the Vita they are a module of their own
 * (user_music.suprx: FFmpeg, LGPL), which is in memory only while such music plays; on the host they are linked in.
 * No C library of the game is used on the other side: its memory comes from one arena, its messages go nowhere. */
#ifndef FUELGX_USER_MUSIC_MODULE_H
#define FUELGX_USER_MUSIC_MODULE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UM_VERSION 2u
#define UM_PADDING 64 /* Zeros that have to follow a packet, and the extra bytes of Open (FFmpeg reads ahead) */
#define UM_MAX_CHANNELS 8
#define UM_MAX_FRAMES 65536 /* of one packet */

enum { UM_MP3 = 1, UM_AAC, UM_ALAC, UM_VORBIS, UM_OPUS, UM_FLAC };
enum { UM_FLOAT = 1, UM_S16, UM_S32 };

enum
{
    UM_OK = 0,
    UM_BAD = -1,       /* The file is damaged or of a kind that it does not know */
    UM_NO_MEMORY = -2  /* The arena is too small for it, and there was no more */
};

typedef struct UmPcm
{
    const void* plane[UM_MAX_CHANNELS]; /* Until the next call; only the first when interleaved */
    int32_t format, planar, frames, channels, rate;
} UmPcm;

typedef struct UmModule
{
    uint32_t size, version; /* Set by the game and checked by the module */
    void* arena;            /* Set by the game, 64 bytes aligned; NULL: malloc with this limit (host, for the sanitizers) */
    uint32_t arenaBytes;
    /* Set by the game: a second piece of memory for a file that needs more than the arena (HE-AAC, more than two channels), 64
     * bytes aligned, or NULL. Asked for at most once a file, inside Open or Packet; Less gives it back, inside Close or Open. */
    void* (*More)(void* user, uint32_t* bytes);
    void (*Less)(void* user, void* piece);
    void* user;
    /* Set by the module */
    int (*Open)(int codec, const uint8_t* extra, int extraBytes, int rate, int channels, int bits);
    /* A packet may give nothing yet, or several pieces: call Packet, then Pcm until it returns 0 (1: there is one). */
    int (*Packet)(const uint8_t* bytes, int count);
    int (*Pcm)(UmPcm* out);
    void (*Close)(void);
    uint32_t (*Used)(uint32_t* most); /* Bytes in use, and the most since Open */
} UmModule;

int UmConnect(UmModule* table); /* UM_OK. The host calls it itself, the Vita's module_start does */

#ifdef __cplusplus
}
#endif
#endif
