/* A bank: sounds and the wavetables the engine does not have itself, in one file apart from the firmware, read where it
 * lies in the flash. tools/mkbank.c writes it. */
#pragma once
#include "msynth.h"

#define MS_LEVELS 20             /* rungs of a wavetable's mip-map, at most */
#define MS_BANK_TABLES 128

typedef struct {                 /* the sound being played: what points somewhere has to be in RAM */
    ms_patch p, more[MS_LAYER - 1];
    ms_osc osc[MS_OSC];          /* of all singers together */
    ms_lfo lfo[MS_LAYER][MS_LFO];
    ms_table table[MS_OSC];
    ms_level level[MS_OSC][MS_LEVELS];
} ms_loaded;

/* how many sounds are in it; 0: no bank, one for another engine, or one with a wavetable neither side has */
uint32_t ms_bank_sounds(const uint8_t *bank, uint32_t bytes, const ms_named *own, uint32_t n_own);
const char *ms_bank_name(const uint8_t *bank, uint32_t sound);
const char *ms_bank_id(const uint8_t *bank, uint32_t sound);             /* owner/name */
void ms_bank_load(const uint8_t *bank, uint32_t sound, const ms_named *own, uint32_t n_own, ms_loaded *to);   /* sound: below ms_bank_sounds */
