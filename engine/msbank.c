#include "msbank.h"
#include "msbank_format.h"

static const uint32_t *offsets(const uint8_t *bank) { return (const uint32_t *)(const void *)(bank + sizeof(bank_head)); }

static const ms_table *find_own(uint32_t id, const ms_named *own, uint32_t n_own)
{
    while (n_own--)
        if (own[n_own].id == id)
            return own[n_own].table;
    return 0;
}
static const bank_table *find(const uint8_t *bank, uint32_t id)
{
    const bank_head *h = (const void *)bank;
    uint32_t i;
    for (i = 0; i < h->n_tables; i++) {
        const bank_table *t = (const void *)(bank + offsets(bank)[h->n_sounds + i]);
        if (t->id == id)
            return t;
    }
    return 0;
}

void ms_bank_load(const uint8_t *bank, uint32_t sound, const ms_named *own, uint32_t n_own, ms_loaded *to)
{
    const uint8_t *at = bank + offsets(bank)[sound];
    const bank_text *text = (const void *)at;
    ms_patch *p = &to->p;
    uint32_t i, k;
    __builtin_memcpy(p, at += sizeof *text, PATCH_BYTES);
    at += PATCH_BYTES;
    p->name = text->name;
    for (i = 0; i < MS_MACRO; i++)
        p->macro_name[i] = text->macro_name[i];
    p->osc = to->osc;
    p->lfo = to->lfo;
    p->mod = (const void *)at;
    at += p->n_mod * sizeof(ms_mod);
    p->fx = (const void *)at;
    at += p->n_fx * sizeof(ms_fx);
    for (i = 0; i < p->n_osc; i++) {
        ms_osc *o = &to->osc[i];
        uint32_t id = *(const uint32_t *)(const void *)at;
        __builtin_memcpy(o, at + 4, OSC_BYTES);
        at += 4 + OSC_BYTES;
        o->seat = (const void *)at;
        at += o->unison * sizeof(ms_seat);
        if (!(o->table = find_own(id, own, n_own))) {
            const bank_table *t = find(bank, id);
            const bank_level *l = (const void *)(t + 1);
            for (k = 0; k < t->levels; k++) {
                to->level[i][k].harmonics = (uint16_t)l[k].harmonics;
                to->level[i][k].bits = (uint8_t)l[k].bits;
                to->level[i][k].data = (const void *)(bank + l[k].at);
            }
            to->table[i].frames = (uint8_t)t->frames;
            to->table[i].levels = (uint8_t)t->levels;
            to->table[i].scale = t->scale;
            to->table[i].level = to->level[i];
            o->table = &to->table[i];
        }
    }
    for (i = 0; i < p->n_lfo; i++) {
        __builtin_memcpy(&to->lfo[i], at, LFO_BYTES);
        at += LFO_BYTES;
        to->lfo[i].point = (const void *)at;
        at += to->lfo[i].points * 8u;
    }
}

/* the file's own CRC was checked when it was written to the flash: here only whether it is one for this engine */
uint32_t ms_bank_sounds(const uint8_t *bank, uint32_t bytes, const ms_named *own, uint32_t n_own)
{
    const bank_head *h = (const void *)bank;
    uint32_t i, k;
    if (!bank || bytes < sizeof *h || h->magic != BANK_MAGIC || h->layout != BANK_LAYOUT || h->bytes != bytes ||
        h->n_tables > MS_BANK_TABLES || h->n_sounds > 128u)
        return 0;
    for (i = 0; i < h->n_tables; i++)
        if (((const bank_table *)(const void *)(bank + offsets(bank)[h->n_sounds + i]))->levels > MS_LEVELS)
            return 0;
    for (i = 0; i < h->n_sounds; i++) {
        const uint8_t *at = bank + offsets(bank)[i] + sizeof(bank_text);
        uint8_t n_osc = at[offsetof(ms_patch, n_osc)];
        if (n_osc > MS_OSC || at[offsetof(ms_patch, n_lfo)] > MS_LFO || at[offsetof(ms_patch, n_fx)] > MS_FX)
            return 0;
        at += PATCH_BYTES + at[offsetof(ms_patch, n_mod)] * sizeof(ms_mod) + at[offsetof(ms_patch, n_fx)] * sizeof(ms_fx);
        for (k = 0; k < n_osc; k++) {
            uint32_t id = *(const uint32_t *)(const void *)at;
            if (!find_own(id, own, n_own) && !find(bank, id))
                return 0;
            at += 4 + OSC_BYTES + at[4 + offsetof(ms_osc, unison)] * sizeof(ms_seat);
        }
    }
    return h->n_sounds;
}
