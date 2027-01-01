/* Sounds made of partials that fade, and of noise in octave bands: a recorded instrument, measured (muser's modal.rs). The data, little-endian,
 * 2-byte boundaries, takes the place of a wavetable: tools/yinse2c.py makes it. For each pitch measured one list of partials, with levels for
 * each velocity; a key plays the nearest pitch. */
#pragma once
#include <stdint.h>

#define MS_PARTIALS 40           /* 64 are 0.03 dB nearer to a piano, and too much for six low notes */
#define MS_BANDS 10
#define MS_LAYERS 3
#define MODAL_STAYS 255          /* a time to fade: never */

typedef struct { uint16_t notes, layers; uint8_t velocity[MS_LAYERS], held; } modal_head;      /* velocity: of each layer, 1..127, rising; held: blown or bowed (tools/held.py) */
typedef struct {
    uint8_t pitch, partials, bands;
    int8_t drop;                 /* a drum's pitch begins this much higher, / 4 semitones, */
    uint16_t at;                 /* from the start, in 2 bytes; the notes follow the head, pitch rising */
    uint8_t drop_t60, group;     /* and falls this fast, as below; group: of those that stop each other, 0 none */
} modal_note;
typedef struct {
    int16_t cents;               /* half cents above the note */
    uint8_t slow[MS_LAYERS], fast[MS_LAYERS];        /* levels: 0 none, else (x - 255) / 2 dB */
    uint8_t slow_t60, fast_t60;                      /* 0.02 s * 2^(x / 24), 255 never */
    uint8_t beat, beat_cents;    /* how much of it is another string, / 510; how far off that one is, / 10 */
    int8_t pan;                  /* left 1 + x / 127, right 1 - x / 127 */
    uint8_t start;               /* phase, / 256 of a turn */
} modal_partial;
typedef struct { uint8_t band, fast[MS_LAYERS], tail[MS_LAYERS], fast_t60, tail_t60, pad; } modal_band;

typedef struct {
    float x, y, turn;            /* the sine; turn: 2 sin(half its step) */
    float gain, step, left, right;
    float slow, fast, slow_fade, fast_fade;          /* the fades: over MODAL_STEP samples */
    float beat, bx, by, bturn;
    float octaves;
} ms_partial;
typedef struct {
    uint32_t n, chunk;
    float pitch, drop, drop_fade;                    /* pitch: what the partials are tuned to */
    float shown[2], off[2];                          /* shown: the last sample; off: what a stolen voice leaves behind, fading */
    float band[MS_BANDS][4];     /* fast, tail, and their fades */
    uint32_t bands;              /* a bit for each that is heard */
    ms_partial partial[MS_PARTIALS];
} ms_modal;

int modal_ok(const void *data, uint32_t bytes);
