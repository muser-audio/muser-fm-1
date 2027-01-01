#include "msmath.h"
#include "mstweak.h"

static const struct { float lo, hi, step; uint8_t log, unit; } T[TW_N] = {      /* log: step is a factor in octaves */
    {0.001f, 8.0f, 0.16f, 1, TW_SECONDS}, {0.01f, 12.0f, 0.14f, 1, TW_SECONDS}, {0.0f, 1.0f, 0.02f, 0, TW_PERCENT}, {0.01f, 12.0f, 0.14f, 1, TW_SECONDS},
    {40.0f, 20000.0f, 0.12f, 1, TW_HERTZ}, {0.0f, 0.96f, 0.02f, 0, TW_PERCENT}, {1.0f, 12.0f, 0.08f, 1, TW_TIMES}, {0.0f, 2.0f, 0.04f, 0, TW_PERCENT},
    {0.0f, 1.0f, 0.02f, 0, TW_CENTS}, {0.2f, 12.0f, 0.12f, 1, TW_HERTZ}, {0.0f, 1.0f, 0.02f, 0, TW_PERCENT}, {0.1f, 16.0f, 0.14f, 1, TW_HERTZ},
    {0.03f, 1.0f, 0.06f, 1, TW_SECONDS}, {0.0f, 0.94f, 0.02f, 0, TW_PERCENT}, {0.2f, 12.0f, 0.12f, 1, TW_SECONDS}, {0.0f, 1.0f, 0.02f, 0, TW_PERCENT},
};
static const ms_fx CHORUS = {.type = MS_X_CHORUS, .voices = 3, .rate = 0.5f, .depth = 176.4f, .centre = 661.5f, .spread = 0.25f};

static float at(const ms_tweak *t, uint32_t i, int32_t by)
{
    return by == 0 ? t->own[i] : T[i].log ? t->own[i] * exp2_(T[i].step * (float)by) : t->own[i] + T[i].step * (float)by;
}
static float most(const ms_tweak *t, uint32_t i) { return i == TW_TIME && t->longest < T[i].hi ? t->longest : T[i].hi; }
float tw_value(const ms_tweak *t, uint32_t i)
{
    float x = at(t, i, t->by[i]);
    return t->by[i] ? clampf(x, T[i].lo, most(t, i)) : x;
}
float tw_place(const ms_tweak *t, uint32_t i)
{
    float x = clampf(tw_value(t, i), T[i].lo, T[i].hi);
    return T[i].log ? log2_(x / T[i].lo) / log2_(T[i].hi / T[i].lo) : (x - T[i].lo) / (T[i].hi - T[i].lo);
}
int tw_unit(uint32_t i) { return T[i].unit; }
int8_t tw_turned(const ms_tweak *t, uint32_t i, int32_t clicks)
{
    int32_t by = t->by[i], go = clicks < 0 ? -1 : 1;
    for (; clicks; clicks -= go) {
        float x = at(t, i, by);
        if (by == 127 * go || (go > 0 ? x >= most(t, i) * 0.9999f : x <= T[i].lo * 1.0001f))
            break;
        by += go;
    }
    return (int8_t)by;
}

static ms_fx *effect(ms_tweak *t, const ms_patch *p, uint32_t type)
{
    uint32_t i;
    for (i = 0; i < p->n_fx; i++)
        if (t->fx[i].type == type)
            return &t->fx[i];
    return 0;
}
void tw_open(ms_tweak *t, ms_loaded *l)
{
    ms_patch *p = &l->p;
    const ms_fx *f;
    uint32_t i, add = p->n_fx < MS_FX;
    for (i = 0; i < p->n_fx; i++)
        add &= p->fx[i].type != MS_X_CHORUS;
    if (add)
        t->fx[0] = CHORUS;
    for (i = 0; i < p->n_fx; i++)
        t->fx[i + add] = p->fx[i];
    p->fx = t->fx;
    p->n_fx = (uint8_t)(p->n_fx + add);
    for (i = 0; i < MS_ENV; i++)
        t->env[i] = p->env[i];
    t->gain = p->gain;
    t->longest = T[TW_TIME].hi;
    t->filter = p->filter;
    for (i = 0; i < TW_N; i++)
        t->own[i] = 0.0f;
    t->own[TW_ATTACK] = p->env[0].attack > 0.001f ? p->env[0].attack : 0.001f;
    t->own[TW_DECAY] = p->env[0].decay;
    t->own[TW_SUSTAIN] = p->env[0].sustain;
    t->own[TW_RELEASE] = p->env[0].release;
    t->own[TW_CUTOFF] = p->cutoff;
    t->own[TW_RESONANCE] = p->resonance;
    t->own[TW_DRIVE] = p->drive;
    t->own[TW_LEVEL] = 1.0f;
    t->own[TW_VIBRATO_RATE] = 5.5f;
    t->own[TW_WOBBLE_RATE] = 2.0f;
    t->own[TW_TIME] = (f = effect(t, p, MS_X_DELAY)) ? f->time : 0.375f;
    t->own[TW_FEEDBACK] = f ? f->feedback : 0.0f;
    t->own[TW_REVERB] = (f = effect(t, p, MS_X_REVERB)) ? f->decay : 1.0f;
    t->own[TW_CHORUS] = (f = effect(t, p, MS_X_CHORUS)) ? f->mix : 0.0f;
}
void tw_apply(ms_tweak *t, ms_loaded *l, msynth *s, msfx *fx)
{
    ms_patch *p = &l->p;
    ms_fx *f;
    uint32_t i;
    if (fx->room > 1u)
        t->longest = (float)(fx->room - 1u) * (1.0f / MS_RATE);
    for (i = 0; i < MS_ENV; i++) {           /* the other envelopes get longer and shorter with the one that is heard */
        p->env[i].decay = t->by[TW_DECAY] ? t->env[i].decay * tw_value(t, TW_DECAY) / (t->own[TW_DECAY] > 1e-4f ? t->own[TW_DECAY] : 1e-4f) : t->env[i].decay;
        p->env[i].release = t->by[TW_RELEASE] ? t->env[i].release * tw_value(t, TW_RELEASE) / (t->own[TW_RELEASE] > 1e-4f ? t->own[TW_RELEASE] : 1e-4f) : t->env[i].release;
    }
    p->env[0].attack = t->by[TW_ATTACK] ? tw_value(t, TW_ATTACK) : t->env[0].attack;
    p->env[0].sustain = tw_value(t, TW_SUSTAIN);
    p->cutoff = tw_value(t, TW_CUTOFF);
    p->resonance = tw_value(t, TW_RESONANCE);
    p->drive = tw_value(t, TW_DRIVE);
    p->filter = t->filter ? t->filter : t->by[TW_CUTOFF] || t->by[TW_RESONANCE] || t->by[TW_DRIVE] ? MS_F_LP12 : MS_F_OFF;      /* a sound without one gets one when it is asked for */
    p->gain = t->gain * tw_value(t, TW_LEVEL);
    s->vibrato = tw_value(t, TW_VIBRATO);
    s->vibrato_rate = tw_value(t, TW_VIBRATO_RATE);
    s->wobble = tw_value(t, TW_WOBBLE);
    s->wobble_rate = tw_value(t, TW_WOBBLE_RATE);
    if ((f = effect(t, p, MS_X_DELAY))) {
        f->time = tw_value(t, TW_TIME);
        f->feedback = tw_value(t, TW_FEEDBACK);
    }
    if ((f = effect(t, p, MS_X_REVERB)))
        f->decay = tw_value(t, TW_REVERB);
    if ((f = effect(t, p, MS_X_CHORUS)))
        fx->mix[f - t->fx] = tw_value(t, TW_CHORUS);
    msfx_retune(fx);
}
