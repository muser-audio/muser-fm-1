/* What a player changes of a sound: for each setting, how many clicks away from the sound's own value. None: the sound as it is. */
#pragma once
#include "msbank.h"

enum { TW_ATTACK, TW_DECAY, TW_SUSTAIN, TW_RELEASE, TW_CUTOFF, TW_RESONANCE, TW_DRIVE, TW_LEVEL, TW_VIBRATO, TW_VIBRATO_RATE, TW_WOBBLE, TW_WOBBLE_RATE,
       TW_TIME, TW_FEEDBACK, TW_REVERB, TW_CHORUS, TW_N };
enum { TW_SECONDS, TW_PERCENT, TW_HERTZ, TW_TIMES, TW_CENTS };

typedef struct {
    int8_t by[TW_N];
    float own[TW_N];             /* the sound's */
    ms_env env[MS_ENV];
    struct { ms_env env[MS_ENV]; float cutoff, resonance, drive; } more[MS_LAYER - 1];          /* the other singers' */
    float gain, longest;         /* longest: the delay there is room for, seconds */
    uint8_t filter;
    ms_fx fx[MS_FX];             /* the sound's effects, and a chorus that is off when it has none */
} ms_tweak;

void tw_open(ms_tweak *t, ms_loaded *l);             /* after ms_bank_load, before ms_init and msfx_init: takes by[] as it is */
void tw_apply(ms_tweak *t, ms_loaded *l, msynth *s, msfx *fx);          /* after by[] has changed; where the sound is rendered. fx: 0 when the effects are another sound's */
float tw_value(const ms_tweak *t, uint32_t i);
float tw_place(const ms_tweak *t, uint32_t i);       /* 0..1, from the least to the most */
int tw_unit(uint32_t i);
int8_t tw_turned(const ms_tweak *t, uint32_t i, int32_t clicks);         /* by[i] after so many more, not past the end */
