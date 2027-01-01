#include "msbank.h"
#include "msart.h"
#include "msbank_format.h"

static const uint32_t *offsets(const uint8_t *bank) { return (const uint32_t *)(const void *)(bank + sizeof(bank_head)); }

const char *ms_bank_name(const uint8_t *bank, uint32_t sound) { return ((const bank_sound *)(const void *)(bank + offsets(bank)[sound]))->name; }
const char *ms_bank_id(const uint8_t *bank, uint32_t sound) { return ((const bank_sound *)(const void *)(bank + offsets(bank)[sound]))->id; }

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
    const bank_sound *s = (const void *)at;
    ms_patch *p = &to->p;
    uint32_t i, k;
    __builtin_memcpy(p, at += sizeof *s, PATCH_BYTES);
    at += PATCH_BYTES;
    p->name = s->name;
    p->id = s->id;
    for (i = 0; i < MS_MACRO; i++)
        p->macro_name[i] = s->macro_name[i];
    p->art = 0;                              /* no picture, or one this engine cannot draw: the sound plays all the same */
    p->art_bytes = 0;
    if (s->art && !(s->art & 3u) && s->art < s->bytes && art_ok((const void *)((const uint8_t *)s + s->art), s->bytes - s->art)) {
        p->art = (const uint8_t *)s + s->art;
        p->art_bytes = s->bytes - s->art;
    }
    p->osc = to->osc;
    p->lfo = to->lfo;
    p->mod = (const void *)at;
    at += p->n_mod * sizeof(ms_mod);
    p->fx = (const void *)at;
    at += p->n_fx * sizeof(ms_fx);
    for (i = 0; i < p->n_osc; i++) {
        ms_osc *o = &to->osc[i];
        __builtin_memcpy(o, at, OSC_BYTES);
        at += OSC_BYTES;
        o->seat = (const void *)at;
        at += o->unison * sizeof(ms_seat);
        if (!(o->table = find_own(s->table[i], own, n_own))) {
            const bank_table *t = find(bank, s->table[i]);
            const bank_level *l = (const void *)(t + 1);
            for (k = 0; k < t->levels; k++) {
                to->level[i][k].harmonics = (uint16_t)l[k].harmonics;
                to->level[i][k].bits = (uint8_t)l[k].bits;
                to->level[i][k].data = (const void *)((const uint8_t *)t + l[k].at);
            }
            to->table[i].frames = (uint8_t)t->frames;
            to->table[i].levels = (uint8_t)t->levels;
            to->table[i].scale = t->scale;
            to->table[i].level = to->level[i];
            to->table[i].modal = t->levels ? 0 : (const void *)(t + 1);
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

int modal_ok(const void *data, uint32_t bytes)
{
    const modal_head *h = data;
    const modal_note *note = (const void *)(h + 1);
    uint32_t i, k;
    if (bytes < sizeof *h || !h->notes || h->notes > 128u || !h->layers || h->layers > MS_LAYERS || bytes < sizeof *h + h->notes * sizeof *note)
        return 0;
    for (i = 0; i < h->layers; i++)
        if (!h->velocity[i] || (i && h->velocity[i] <= h->velocity[i - 1]))
            return 0;
    for (i = 0; i < h->notes; i++) {
        uint32_t at = 2u * note[i].at + note[i].partials * (uint32_t)sizeof(modal_partial), end = at + note[i].bands * (uint32_t)sizeof(modal_band);
        if (note[i].partials > MS_PARTIALS || note[i].bands > MS_BANDS || end > bytes)
            return 0;
        for (k = 0; k < note[i].bands; k++)
            if (((const modal_band *)(const void *)((const uint8_t *)data + at))[k].band >= MS_BANDS)
                return 0;
    }
    return 1;
}

/* the file's own CRC was checked when it was written to the flash: here only whether it is one for this engine */
uint32_t ms_bank_sounds(const uint8_t *bank, uint32_t bytes, const ms_named *own, uint32_t n_own)
{
    const bank_head *h = (const void *)bank;
    uint32_t i, k;
    if (!bank || bytes < sizeof *h || (h->magic != BANK_MAGIC && h->magic != BANK_BEFORE) || h->layout != BANK_LAYOUT || h->bytes != bytes ||
        h->n_tables > MS_BANK_TABLES || h->n_sounds > 128u)
        return 0;
    for (i = 0; i < h->n_tables; i++) {
        const bank_table *t = (const void *)(bank + offsets(bank)[h->n_sounds + i]);
        if (t->levels > MS_LEVELS || (!t->levels && (t->bytes < sizeof *t || !modal_ok(t + 1, t->bytes - (uint32_t)sizeof *t))))
            return 0;
    }
    for (i = 0; i < h->n_sounds; i++) {
        const bank_sound *s = (const void *)(bank + offsets(bank)[i]);
        const uint8_t *at = (const void *)(s + 1);
        uint8_t n_osc = at[offsetof(ms_patch, n_osc)];
        if (n_osc > MS_OSC || at[offsetof(ms_patch, n_lfo)] > MS_LFO || at[offsetof(ms_patch, n_fx)] > MS_FX)
            return 0;
        for (k = 0; k < n_osc; k++)
            if (!find_own(s->table[k], own, n_own) && !find(bank, s->table[k]))
                return 0;
    }
    return h->n_sounds;
}
