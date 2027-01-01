/* the bank file, little-endian, all of it on 4-byte boundaries, offsets from its start. msbank.c reads it, tools/mkbank.c writes it.
 * bank_head, n_sounds offsets, n_tables offsets;
 * a sound: bank_text, ms_patch, n_mod ms_mod, n_fx ms_fx, the ms_osc (each: table id, ms_osc, its ms_seat), the ms_lfo (each: ms_lfo, its points);
 * a table: bank_table, its bank_level, the samples. The ms_ structs go in without the pointers at their ends. */
#pragma once
#include <stddef.h>
#include "msynth.h"

#define UPTO(type, last) (offsetof(type, last) + sizeof ((type *)0)->last)
#define PATCH_BYTES UPTO(ms_patch, pitch_bend)
#define OSC_BYTES UPTO(ms_osc, ratio)
#define LFO_BYTES UPTO(ms_lfo, chaos)
#define BANK_MAGIC 0x314B4E42u   /* BNK1: one more when a field changes its meaning; its size is in BANK_LAYOUT */
#define BANK_LAYOUT (PATCH_BYTES << 20 | OSC_BYTES << 12 | LFO_BYTES << 4 | MS_MACRO)

typedef struct { uint32_t magic, layout, bytes, n_sounds, n_tables; } bank_head;
typedef struct { char name[24], macro_name[MS_MACRO][16]; } bank_text;
typedef struct { uint32_t id, frames, levels; float scale; } bank_table;
typedef struct { uint32_t harmonics, bits, at; } bank_level;
