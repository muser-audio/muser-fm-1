/* A sound's picture: one of six scenes that live from the notes played, drawn in 120 x 120 pixels of 16 colours. What makes
 * it that sound's own is data (ms_art, from art/OWNER/NAME.json by tools/art.py): colours, little pictures, settings and
 * what the knobs do to them. */
#pragma once
#include <stdint.h>

#define ART_SIZE 120
#define ART_PARAMS 12
#define ART_KNOBS 6
#define ART_SPRITES 6
#define ART_VOICES 6

enum { ART_WATER, ART_GROW, ART_SPARK, ART_ROAD, ART_BARS, ART_PULSE, ART_SCENES };
enum { ART_BY_MACRO, ART_BY_DELAY = 4, ART_BY_REVERB, ART_BY_WHEEL, ART_SOURCES };
/* what the settings are, 0..255; tools/art.py has the same names in the same order */
enum { W_HORIZON, W_SUN_X, W_SUN_Y, W_SUN_SIZE, W_STARS, W_SWELL, W_GLINTS, W_HILLS, W_FALL, W_RINGS, W_DRIFT };
enum { G_GROUND, G_RISE, G_SWAY, G_LEAVES, G_HEIGHT, G_STARS, G_PETALS, G_STAY, G_SUN_X, G_SUN_Y, G_SUN_SIZE, G_FLIERS };
enum { S_RATE, S_SPEED, S_GRAVITY, S_SPREAD, S_DRAG, S_LIFE, S_SWIRL, S_FROM_Y, S_STARS, S_GLOW, S_TRAIL, S_FLOOR };
enum { R_HORIZON, R_SPEED, R_SUN_SIZE, R_SLICES, R_STARS, R_HILLS, R_LINES, R_LANES, R_SWAY };
enum { B_STYLE, B_FLOOR, B_WIDTH, B_HEIGHT, B_FALL, B_JOINTS, B_THROW, B_STARS, B_SUN_X, B_SUN_Y, B_SUN_SIZE };
enum { P_SPEED, P_WIDTH, P_RATE, P_Y, P_STARS, P_SHAKE, P_THROW };
enum { BARS_METER, BARS_CITY, BARS_PIPES, BARS_KEYS };         /* B_STYLE / 64 */

/* colours, RGB565: 0..4 the sky from the top, 5..7 water or ground from far to near, 8 hills, 9 stems and glints, 10..14 the
 * sound's own, 15 the lightest. In a sprite 0 is see-through */
typedef struct { uint8_t source, param; int16_t amount; } art_knob;             /* amount: added with the knob all the way up */
/* at: from the art's start. runs 0: rows of 4 bits a pixel, each on whole bytes, low half first. 1: all frames as one line of runs, a byte each: colour, and the length - 1 in the high half */
typedef struct { uint8_t w, h, frames, runs; uint32_t at; } art_sprite;
typedef struct {
    uint8_t scene, n_sprites, n_knobs, pad;
    uint8_t param[ART_PARAMS];
    uint16_t colour[16];
    art_knob knob[ART_KNOBS];
    art_sprite sprite[ART_SPRITES];
} ms_art;

typedef struct {
    float loud;                  /* 0..1 */
    float knob[ART_SOURCES];     /* 0..1 */
    struct { uint8_t key, held; uint32_t order; } v[ART_VOICES];      /* order: another one for each note, rising */
} art_in;

typedef struct { float x, y, vx, vy, age, life; uint8_t kind, seed, on; } art_dot;
typedef struct { float x, y, age, size, level, held; uint8_t key, seed, on, kind; } art_thing;
typedef struct {
    const ms_art *art;
    float p[ART_PARAMS], t, loud, middle, turn, now, most, bite, mouth, way, side, lean, owed[ART_VOICES];      /* middle: about which key is played; turn, mouth: the frame of the one in the middle (spark_hero); now, most: the loudness, quick, and its top; way, side, lean: on the road: how far, where the last note was, where we are */
    uint32_t seen, rng, next_dot, next_ring;
    art_dot dot[120];
    art_thing ring[24], thing[14];
} ms_scene;

/* whether this engine can draw it; here so that msbank.c needs nothing of msart.c */
static inline int art_ok(const ms_art *a, uint32_t bytes)
{
    uint32_t i;
    if (bytes < sizeof *a || a->scene >= ART_SCENES || a->n_sprites > ART_SPRITES || a->n_knobs > ART_KNOBS)
        return 0;
    for (i = 0; i < a->n_knobs; i++)
        if (a->knob[i].source >= ART_SOURCES || a->knob[i].param >= ART_PARAMS)
            return 0;
    for (i = 0; i < a->n_sprites; i++) {
        const art_sprite *s = &a->sprite[i];
        if (!s->w || !s->h || !s->frames || s->at > bytes)
            return 0;
        if (s->runs) {
            uint32_t at = s->at, left = (uint32_t)s->w * s->h * s->frames, n;
            for (; left; left -= n < left ? n : left, at++) {
                if (at >= bytes)
                    return 0;
                n = (((const uint8_t *)a)[at] >> 4) + 1u;
            }
        } else if ((uint32_t)((s->w + 1) / 2) * s->h * s->frames > bytes - s->at)
            return 0;
    }
    return 1;
}
void art_open(ms_scene *s, const ms_art *a);
uint32_t art_strip(const ms_art *a, const uint8_t *fb, uint32_t y, uint32_t rows, uint16_t *to);     /* rows of fb from y on, twice as large, as an ST7789 takes them (RGB565, high byte first); returns a sum of what they hold */
void art_frame(ms_scene *s, uint8_t *fb, float dt, const art_in *in);           /* fb: ART_SIZE * ART_SIZE bytes, on a 4-byte boundary */
