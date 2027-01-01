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

/* one singer (most sounds have no other): its ms_patch at `at`, and what comes after it; its oscillators are the ones from `first` on */
static const uint8_t *load(const uint8_t *bank, const bank_sound *s, const uint8_t *at, const ms_named *own, uint32_t n_own, ms_loaded *to,
                           ms_patch *p, uint32_t first, ms_lfo *lfo)
{
    uint32_t i, k;
    __builtin_memcpy(p, at, PATCH_BYTES);
    at += PATCH_BYTES;
    p->name = s->name;
    p->id = s->id;
    for (i = 0; i < MS_MACRO; i++)
        p->macro_name[i] = s->macro_name[i];
    p->art = 0;
    p->art_bytes = 0;
    p->osc = &to->osc[first];
    p->lfo = lfo;
    p->mod = (const void *)at;
    at += p->n_mod * sizeof(ms_mod);
    p->fx = (const void *)at;
    at += p->n_fx * sizeof(ms_fx);
    for (i = first; i < first + p->n_osc; i++) {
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
        __builtin_memcpy(&lfo[i], at, LFO_BYTES);
        at += LFO_BYTES;
        lfo[i].point = (const void *)at;
        at += lfo[i].points * 8u;
    }
    p->throat = p->n_env == MS_ENVS ? (const void *)at : 0;
    p->more = to->more;
    return p->throat ? at + sizeof(ms_throat) : at;
}
void ms_bank_load(const uint8_t *bank, uint32_t sound, const ms_named *own, uint32_t n_own, ms_loaded *to)
{
    const bank_sound *s = (const void *)(bank + offsets(bank)[sound]);
    ms_patch *p = &to->p;
    const uint8_t *at = load(bank, s, (const void *)(s + 1), own, n_own, to, p, 0, to->lfo[0]);
    uint32_t i, first = p->n_osc;
    for (i = 1; p->throat && i < p->throat->layers; i++) {
        at = load(bank, s, at, own, n_own, to, &to->more[i - 1u], first, to->lfo[i]);
        first += to->more[i - 1u].n_osc;
    }
    /* no picture, or one this engine cannot draw: the sound plays all the same */
    if (s->art && !(s->art & 3u) && s->art < s->bytes && art_ok((const void *)((const uint8_t *)s + s->art), s->bytes - s->art)) {
        p->art = (const uint8_t *)s + s->art;
        p->art_bytes = s->bytes - s->art;
    }
}

/* whether the parts of a sound are as many as there is room for, and inside it; -> how many oscillators, or -1 */
static int parts_ok(const bank_sound *s)
{
    const uint8_t *at = (const void *)(s + 1), *end = (const uint8_t *)s + s->bytes;
    uint32_t layer, layers = 1, n_osc = 0, voices = 0, i;
    for (layer = 0; layer < layers; layer++) {
        const uint8_t *p = at;
        uint32_t osc, lfo, env;
        if (at + PATCH_BYTES > end)
            return -1;
        osc = p[offsetof(ms_patch, n_osc)], lfo = p[offsetof(ms_patch, n_lfo)], env = p[offsetof(ms_patch, n_env)];
        if (!layer)
            voices = p[offsetof(ms_patch, voices)];
        n_osc += osc;
        if (n_osc > MS_OSC || lfo > MS_LFO || p[offsetof(ms_patch, n_fx)] > MS_FX || (env != MS_ENV && env != MS_ENVS) || (layer && env != MS_ENVS))
            return -1;
        at += PATCH_BYTES + p[offsetof(ms_patch, n_mod)] * sizeof(ms_mod) + p[offsetof(ms_patch, n_fx)] * sizeof(ms_fx);
        for (i = 0; i < osc; i++) {
            if (at + OSC_BYTES > end || at[offsetof(ms_osc, unison)] > MS_UNISON)
                return -1;
            at += OSC_BYTES + at[offsetof(ms_osc, unison)] * sizeof(ms_seat);
        }
        for (i = 0; i < lfo; i++) {
            if (at + LFO_BYTES > end)
                return -1;
            at += LFO_BYTES + at[offsetof(ms_lfo, points)] * 8u;
        }
        if (env == MS_ENVS) {
            const ms_throat *t = (const void *)at;
            if (at + sizeof *t > end || t->n_eq > MS_EQ)
                return -1;
            if (!layer)
                layers = t->layers;
            at += sizeof *t;
        }
    }
    return at <= end && layers && layers <= MS_LAYER && voices && voices <= MS_NOTES && voices * layers <= MS_VOICES ? (int)n_osc : -1;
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
    if (!bank || bytes < sizeof *h || (h->magic != BANK_MAGIC && h->magic != BANK_BEFORE && h->magic != BANK_BEFORE + 0x1000000u) || h->layout != BANK_LAYOUT || h->bytes != bytes ||
        h->n_tables > MS_BANK_TABLES || h->n_sounds > 128u)
        return 0;
    for (i = 0; i < h->n_tables; i++) {
        const bank_table *t = (const void *)(bank + offsets(bank)[h->n_sounds + i]);
        if (t->levels > MS_LEVELS || (!t->levels && (t->bytes < sizeof *t || !modal_ok(t + 1, t->bytes - (uint32_t)sizeof *t))))
            return 0;
    }
    for (i = 0; i < h->n_sounds; i++) {
        const bank_sound *s = (const void *)(bank + offsets(bank)[i]);
        int n_osc = parts_ok(s);
        if (n_osc < 0)
            return 0;
        for (k = 0; k < (uint32_t)n_osc; k++)
            if (!find_own(s->table[k], own, n_own) && !find(bank, s->table[k]))
                return 0;
    }
    return h->n_sounds;
}
