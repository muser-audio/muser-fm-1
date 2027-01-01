/* PATCHES[] of PATCH_H (tools/yinse2c.py) as a bank file on stdout, without the wavetables the engine has (TABLES_H): bank.sh
 * with an argument: as large as it gets, for tools/library.py, which takes it apart */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "msbank.h"
#include "msbank_format.h"
#include PATCH_H
#define TABLES OWN
#include TABLES_H
#undef TABLES
#define LEN(a) (sizeof(a) / sizeof *(a))

static uint8_t out[1 << 22];
static uint32_t at = sizeof(bank_head);

static void put(const void *from, size_t n)
{
    if (at + n + 3 > sizeof out)
        exit((fprintf(stderr, "mkbank: more than %zu KB\n", sizeof out >> 10), 1));
    memcpy(out + at, from, n);
    at += (uint32_t)(n + 3) & ~3u;
}
static void text(char *to, size_t room, const char *from)
{
    if (from && strlen(from) >= room)
        exit((fprintf(stderr, "mkbank: %s: longer than %zu letters\n", from, room - 1), 1));
    strcpy(to, from ? from : "");
}

static int own(uint32_t id)
{
    for (uint32_t k = 0; k < LEN(OWN); k++)
        if (OWN[k].id == id)
            return 1;
    return 0;
}

static void singer(const ms_patch *p)
{
    put(p, PATCH_BYTES);
    put(p->mod, p->n_mod * sizeof *p->mod);
    put(p->fx, p->n_fx * sizeof *p->fx);
    for (uint32_t k = 0; k < p->n_osc; k++) {
        const ms_osc *o = &p->osc[k];
        put(o, OSC_BYTES);
        put(o->seat, o->unison * sizeof *o->seat);
    }
    for (uint32_t k = 0; k < p->n_lfo; k++) {
        put(&p->lfo[k], LFO_BYTES);
        if (p->lfo[k].points)
            put(p->lfo[k].point, p->lfo[k].points * 8u);
    }
    if (p->throat)
        put(p->throat, sizeof *p->throat);
}

int main(int n, char **arg)
{
    uint32_t offset[LEN(PATCHES) + LEN(TABLES)], n_tables = 0, i, k;
    (void)arg;
    for (i = 0; i < LEN(TABLES); i++)
        n_tables += !own(TABLES[i].id);
    at += (uint32_t)(LEN(PATCHES) + n_tables) * 4u;
    n_tables = 0;
    for (i = 0; i < LEN(PATCHES); i++) {
        const ms_patch *p = &PATCHES[i];
        bank_sound t = {0};
        text(t.id, sizeof t.id, p->id);
        text(t.name, sizeof t.name, p->name);
        for (k = 0; k < MS_MACRO; k++)
            text(t.macro_name[k], sizeof t.macro_name[k], p->macro_name[k]);
        for (uint32_t layer = 0, to = 0; layer < (p->throat ? p->throat->layers : 1u); layer++)
            for (k = 0; k < ms_layer(p, layer)->n_osc; k++) {
                uint32_t j = 0;
                while (TABLES[j].table != ms_layer(p, layer)->osc[k].table)
                    j++;
                t.table[to++] = TABLES[j].id;
            }
        offset[i] = at;
        put(&t, sizeof t);
        singer(p);
        for (k = 1; p->throat && k < p->throat->layers; k++)
            singer(ms_layer(p, k));
        if (p->art) {
            k = at - offset[i];
            memcpy(out + offset[i] + 4, &k, 4);
            put(p->art, p->art_bytes);
        }
        k = at - offset[i];
        memcpy(out + offset[i], &k, 4);
    }
    for (i = 0; i < LEN(TABLES); i++) {
        const ms_table *t = TABLES[i].table;
        bank_table head = {0, TABLES[i].id, t->frames, t->levels, t->scale};
        bank_level level[MS_LEVELS];
        uint32_t samples;
        if (own(TABLES[i].id))
            continue;
        if (t->levels > MS_LEVELS)
            exit((fprintf(stderr, "mkbank: %u levels\n", t->levels), 1));
        offset[LEN(PATCHES) + n_tables++] = at;
        put(&head, sizeof head);
        if (t->modal)
            put(t->modal, (size_t)t->scale);         /* (its size: tools/yinse2c.py) */
        samples = (uint32_t)sizeof head + t->levels * (uint32_t)sizeof *level;
        for (k = 0; k < t->levels; k++) {
            level[k] = (bank_level){t->level[k].harmonics, t->level[k].bits, samples};
            samples += (t->frames * ((1u << t->level[k].bits) + 1u) * 2u + 3u) & ~3u;
        }
        put(level, t->levels * sizeof *level);
        for (k = 0; k < t->levels; k++)
            put(t->level[k].data, t->frames * ((1u << t->level[k].bits) + 1u) * 2u);
        k = at - offset[LEN(PATCHES) + n_tables - 1];
        memcpy(out + offset[LEN(PATCHES) + n_tables - 1], &k, 4);
    }
    bank_head h = {BANK_MAGIC, BANK_LAYOUT, at, LEN(PATCHES), n_tables};
    memcpy(out, &h, sizeof h);
    memcpy(out + sizeof h, offset, (LEN(PATCHES) + n_tables) * sizeof *offset);
    fprintf(stderr, "%u sounds, %u wavetables of their own, %u KB of 276\n", (unsigned)LEN(PATCHES), n_tables, (at + 1023) >> 10);
    if (n < 2 && at > 0x45000 - 32)
        exit((fprintf(stderr, "mkbank: does not fit\n"), 1));
    return fwrite(out, 1, at, stdout) != at;
}
