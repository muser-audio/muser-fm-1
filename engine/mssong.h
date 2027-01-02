/* A saved loop, little-endian: a song_head and its notes. web/song.js reads it too; it may come from a computer, so song_ok before use. */
#pragma once
#include "msplay.h"
#include "mstweak.h"

#define SONG_SOUNDS 4
#define SONG_MAGIC 0x31474E53u   /* SNG1 */
typedef struct { uint32_t id; int8_t by[TW_N]; uint8_t percent[MS_MACRO + 2]; } kept_sound;      /* id: FNV-1a of owner/name, 0 none; its settings in clicks; macros, delay, reverb, over 100: the sound's own */
typedef struct {
    uint32_t magic;
    uint16_t length, notes;      /* ticks, LOOP_BEAT to a beat */
    uint8_t tempo, grid, effects, hand;              /* grid: and from bit 3 on how much quieter (ms_loop.down); of the sounds: whose effects, and the one at the keys (it may have no notes: then not in here) */
    kept_sound sound[SONG_SOUNDS];
} song_head;
typedef struct { uint16_t at, length; uint8_t note, velocity, layer, sound; } song_note;
#define SONG_BYTES (sizeof(song_head) + LOOP_NOTES * sizeof(song_note))

int song_ok(const void *data, uint32_t bytes);
