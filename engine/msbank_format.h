/* the bank file, little-endian, all of it on 4-byte boundaries, offsets from its start. msbank.c reads it, tools/mkbank.c writes it.
 * bank_head, n_sounds offsets, n_tables offsets, the sounds, the tables. Nothing in a sound or a table depends on where it is:
 * web/bank.js takes banks apart and puts others together from the pieces.
 * a sound: bank_sound, ms_patch, n_mod ms_mod, n_fx ms_fx, the ms_osc (each with its ms_seat after it), the ms_lfo (each with its points),
 * and with n_env == MS_ENVS an ms_throat; then, for each other singer, all of that from the ms_patch on;
 * a table: bank_table, its bank_level, the samples; or, with no levels, partials (msmodal.h) straight after the bank_table. The ms_ structs go in without the pointers at their ends. */
#pragma once
#include <stddef.h>
#include "msynth.h"

#define UPTO(type, last) (offsetof(type, last) + sizeof ((type *)0)->last)
#define PATCH_BYTES UPTO(ms_patch, pitch_bend)
#define OSC_BYTES UPTO(ms_osc, ratio)
#define LFO_BYTES UPTO(ms_lfo, chaos)
#define BANK_MAGIC 0x344B4E42u   /* BNK4: one more when a field changes its meaning; its size is in BANK_LAYOUT */
#define BANK_BEFORE 0x324B4E42u  /* BNK2, the same without partials, and BNK3, without singers: still read */
#define BANK_LAYOUT (PATCH_BYTES << 20 | OSC_BYTES << 12 | LFO_BYTES << 4 | MS_MACRO)

typedef struct { uint32_t magic, layout, bytes, n_sounds, n_tables; } bank_head;
typedef struct {
    uint32_t bytes, art;         /* all of it; where its picture (ms_art) starts, the last thing in it; 0: none */
    uint32_t table[MS_OSC];      /* ids, 0 after the last oscillator; all singers' together */
    char id[40], name[24], macro_name[MS_MACRO][16];
} bank_sound;
typedef struct { uint32_t bytes, id, frames, levels; float scale; } bank_table;
typedef struct { uint32_t harmonics, bits, at; } bank_level;       /* at: from the table's start */
