#include "msmath.h"
#include "msynth.h"

#define RATE2 (2.0f * MS_RATE)
#define DT (MS_CHUNK / MS_RATE)
#define TOUCH 0.01f              /* seconds a knob or wheel takes to arrive */
enum { IDLE, ATTACK, HOLD, DECAY, RELEASE };

static float random_(uint32_t *rng)
{
    *rng ^= *rng << 13;
    *rng ^= *rng >> 17;
    *rng ^= *rng << 5;
    return (float)(*rng >> 8) * (1.0f / 16777216.0f);
}
static inline uint32_t turns(float x) { return (uint32_t)(x * 16777216.0f) << 8; }          /* 0 <= x < 1 */
static inline uint32_t pace(float x) { return (uint32_t)(int32_t)(x * 4294967296.0f); }         /* the same for a step, below 0.5: all 24 bits of it count */

/* ---- envelopes, LFOs ---- */
static void gate(ms_env_state *e, int on)
{
    if (!on) {
        e->before = e->stage;
        e->before_t = e->t;
    }
    e->stage = on ? ATTACK : RELEASE;
    e->t = 0.0f;
    e->from = e->level;
}
static float along(float t, float length) { return length <= 1e-5f || t >= length ? 1.0f : t / length; }
static float bow(float x, float curve)
{
    return absf(curve) < 1e-3f ? x : (1.0f - exp2_(-1.44269504f * curve * x)) / (1.0f - exp2_(-1.44269504f * curve));
}
static float env_step(ms_env_state *s, const ms_env *e, float dt)
{
    float x;
    s->t += dt;
    switch (s->stage) {
    case ATTACK:
        x = along(s->t, e->attack);
        s->level = s->from + (1.0f - s->from) * x;
        if (x >= 1.0f) {
            s->stage = e->hold > 0.0f ? HOLD : DECAY;
            s->t = 0.0f;
        }
        break;
    case HOLD:
        s->level = 1.0f;
        if (s->t >= e->hold) {
            s->stage = DECAY;
            s->t = 0.0f;
        }
        break;
    case DECAY:
        x = along(s->t, e->decay);
        s->level = x >= 1.0f ? e->sustain : 1.0f + (e->sustain - 1.0f) * bow(x, e->curve);
        break;
    case RELEASE:
        x = along(s->t, e->release);
        s->level = s->from * (1.0f - bow(x, e->curve));
        if (x >= 1.0f) {
            s->stage = IDLE;
            s->level = 0.0f;
        }
        break;
    default:
        s->level = 0.0f;
    }
    return s->level;
}

static float whirl(float *q)     /* one step along the Lorenz path muser's "chaos" LFO follows */
{
    const float h = 0.75f / 64.0f;
    float x = q[0] + h * 10.0f * (q[1] - q[0]), y = q[1] + h * (q[0] * (28.0f - q[2]) - q[1]);
    q[2] += h * (x * y - 8.0f / 3.0f * q[2]);
    q[0] = x;
    q[1] = y;
    return clampf(x / 36.0f + 0.5f, 0.0f, 1.0f);
}
static float dice(uint32_t x)        /* 0..1, always the same for the same x */
{
    x = (x ^ x >> 16) * 0x45D9F3Bu;
    x = (x ^ x >> 16) * 0x45D9F3Bu;
    return (float)((x ^ x >> 16) >> 8) * (1.0f / 16777216.0f);
}
static float lfo_value(const ms_patch *patch, const ms_now *now, uint32_t layer, int i, float phase)
{
    const ms_lfo *l = &patch->lfo[i];
    const float (*q)[2] = l->point;
    float p = (l->once && phase > 0.999999f ? 0.999999f : phase) + l->phase;
    int k = 0;
    p -= (float)(int32_t)p;
    switch (patch->lfo[i].shape) {
    case MS_L_TRIANGLE: return 1.0f - absf(2.0f * p - 1.0f);
    case MS_L_SAW_UP: return p;
    case MS_L_SAW_DOWN: return 1.0f - p;
    case MS_L_SQUARE: return p < 0.5f ? 1.0f : 0.0f;
    case MS_L_CHAOS: return now->free[layer][i].a + (now->free[layer][i].b - now->free[layer][i].a) * now->free[layer][i].chaos_at;
    case MS_L_WANDER: {
        uint32_t who = now->free[layer][i].round + (layer * MS_LFO + (uint32_t)i + 1u) * 0x1000193u;
        float a = dice(who);
        return a + (dice(who + 1u) - a) * p * p * (3.0f - 2.0f * p);
    }
    case MS_L_DRAWN:
        while (k < l->points && q[k][0] <= p)
            k++;
        if (k == 0)
            return q[0][1];
        if (k == l->points)
            return q[k - 1][1];
        return q[k - 1][1] + (q[k][1] - q[k - 1][1]) * (p - q[k - 1][0]) / (q[k][0] - q[k - 1][0]);
    default: return 0.5f - 0.5f * sin_(p >= 0.75f ? p - 0.75f : p + 0.25f);
    }
}

/* ---- voices ---- */
#define MIX 134217728.0f         /* oscillators add up as integers: 1.0 = 2^27, so 16.0 fits */
static inline int32_t between(const int16_t *d, int32_t t)      /* t 0..32767: from d[0] to d[1] */
{
    return d[0] + (((d[1] - d[0]) * t) >> 15);
}
/* One wave, n samples, added to l (and r, if there is one). pos 0..32767: from the frame at a to the next, at b.
 * Products stay in 32 bits: this chip has trouble with 64-bit ones next to 16-bit loads (felucca-bsp, docs/CPU.md). */
static inline uint32_t wave(const int16_t *a, const int16_t *b, int32_t pos, uint32_t down, uint32_t ph, uint32_t d,
                            int32_t left, int32_t right, int32_t *restrict l, int32_t *restrict r, uint32_t n)
{
    uint32_t j;
    for (j = 0; j < n; j++) {
        uint32_t at = ph >> down;
        int32_t t = (int32_t)(ph >> (down - 15u) & 32767u), y = between(a + at, t);
        if (b)
            y += ((between(b + at, t) - y) * pos) >> 15;
        l[j] += y * left;
        if (r)
            r[j] += y * right;
        ph += d;
    }
    return ph;
}

/* The same with the whole wave squeezed into the first 1 / ratio of the turn, silence after it */
static inline uint32_t squeezed(const int16_t *a, const int16_t *b, int32_t pos, uint32_t down, uint32_t ph, uint32_t d, float ratio,
                                int32_t left, int32_t right, int32_t *restrict l, int32_t *restrict r, uint32_t n)
{
    uint32_t j, end = (uint32_t)(16777215.0f / ratio);
    for (j = 0; j < n; j++, ph += d) {
        uint32_t at = ph >> 8;
        int32_t t, y;
        if (at >= end)
            continue;
        at = (uint32_t)(int32_t)((float)(int32_t)at * ratio);          /* 24 bits of a turn */
        t = (int32_t)(at << 8 >> (down - 15u) & 32767u);
        at >>= down - 8u;
        y = between(a + at, t);
        if (b)
            y += ((between(b + at, t) - y) * pos) >> 15;
        l[j] += y * left;
        if (r)
            r[j] += y * right;
    }
    return ph;
}

/* One oscillator that is warped or modulated by another, n samples added to x. out[1..n]: what it gives to others, out[0]
 * the sample before (muser lets them hear each other a sample late, so whole runs can be done one after the other);
 * turned[1..n]: how many samples ago it began a new turn, -1 if it did not. */
typedef struct { const float *other, *master; float *out, *turned, fm, ring, am, warp, scale, level; } ms_cross;
static inline void cross_as(int kind, int sync, int fm, const ms_osc *o, const ms_cross *m, const int16_t *a, const int16_t *b, int32_t pos,
                            uint32_t down, uint32_t *phase, const float *inc, float *const x[2], uint32_t n)
{
    float sum[2][2 * MS_CHUNK] = {{0}}, mono[2 * MS_CHUNK] = {0}, root = o->unison == 1 ? 1.0f : exp2_(-0.5f * log2_((float)o->unison)),
          ratio = kind == MS_W_SYNC ? 1.0f + 7.0f * m->warp : 1.0f / (1.0f - 0.9f * m->warp), whole, gap;
    uint32_t u, j;
    int own = m->other == m->out;                    /* modulates itself (one voice: the converter sees to that) */
    whole = ratio - (float)(int32_t)(ratio + 0.5f);
    gap = 20.0f * absf(whole);
    gap = gap > 1.0f ? 1.0f : gap;
    for (j = 0; j < n; j++)
        m->turned[j + 1] = -1.0f;
    for (u = 0; u < o->unison; u++) {
        uint32_t ph = phase[u], d = pace(inc[u]);
        float left = o->seat[u].left, right = o->seat[u].right;
        for (j = 0; j < n; j++) {
            float y = m->scale;
            uint32_t at;
            int32_t t, s;
            if (sync && m->master[j] >= 0.0f) {
                float p = m->master[j] * inc[u];
                ph = turns(p - (float)(int32_t)p);
            }
            at = ph;
            if (kind) {
                float p = (float)(ph >> 8) * (1.0f / 16777216.0f), q = p * ratio;
                if (kind == MS_W_SYNC) {
                    at = turns(q - (float)(int32_t)q);
                    if (p > 0.97f)
                        y *= 1.0f - gap * (1.0f - (1.0f - p) * (1.0f / 0.03f));
                } else if (q < 1.0f) {
                    at = turns(q);
                } else {
                    y = 0.0f;
                }
            }
            if (fm) {
                float p = m->fm * m->other[j];
                at += (uint32_t)((int32_t)((p - (float)(int32_t)p) * 8388608.0f)) << 9;
            }
            t = (int32_t)(at >> (down - 15u) & 32767u);
            s = between(a + (at >> down), t);
            if (b)
                s += ((between(b + (at >> down), t) - s) * pos) >> 15;
            y *= (float)s;
            sum[0][j] += y * left;
            sum[1][j] += y * right;
            mono[j] += y;
            if (own)
                m->out[j + 1] = y;
            ph += d;
            if (u == 0 && ph < d)
                m->turned[j + 1] = (float)ph / (float)d;
        }
        phase[u] = ph;
    }
    for (j = 0; j < n; j++) {
        float g = m->level;
        m->out[j + 1] = mono[j] * root;
        if (m->am > 0.0f)
            g *= 1.0f - m->am + m->am * (0.5f + 0.5f * m->other[j]);
        if (m->ring > 0.0f)
            g *= 1.0f - m->ring + m->ring * m->other[j] * 1.6f;
        x[0][j] += sum[0][j] * g;
        x[1][j] += sum[1][j] * g;
    }
}

static void cross(const ms_osc *o, const ms_cross *m, const int16_t *a, const int16_t *b, int32_t pos, uint32_t down, uint32_t *phase,
                  const float *inc, float *const x[2], uint32_t n)      /* a loop for each common kind */
{
    if (o->warp == MS_W_OFF && !o->sync && m->fm > 0.0f)
        cross_as(MS_W_OFF, 0, 1, o, m, a, b, pos, down, phase, inc, x, n);
    else if (o->warp == MS_W_OFF && !o->sync)
        cross_as(MS_W_OFF, 0, 0, o, m, a, b, pos, down, phase, inc, x, n);
    else
        cross_as(o->warp, o->sync, m->fm > 0.0f, o, m, a, b, pos, down, phase, inc, x, n);
}

static void svf_coef(float rate, float cutoff, float res, float *g, float *k)
{
    float d;
    *g = tan_(clampf(cutoff, 20.0f, rate * 0.45f) * (0.5f / rate));
    res = clampf(res, 0.0f, 0.98f);
    d = exp2_(1.6f * log2_(1.0f - res));
    *k = 2.0f * (d > 0.02f ? d : 0.02f);
}
static inline void filter_as(int type, float drive, float *restrict z, float *restrict x, uint32_t n, float g, float k)
{
    float k2 = k > 1.0f ? k : 1.0f, d1 = 1.0f / (1.0f + g * (g + k)), d2 = 1.0f / (1.0f + g * (g + k2)), kg = k + g, kg2 = k2 + g,
          kb = k > 0.5f ? k : 0.5f, z0 = z[0], z1 = z[1], z2 = z[2], z3 = z[3];
    uint32_t j;
    int two = type == MS_F_LP24 || type == MS_F_HP24, hot = drive > 1.001f;
    for (j = 0; j < n; j++) {
        float in = hot ? tanh_(x[j] * drive) : x[j] * drive;
        float gh = g * ((in - kg * z0 - z1) * d1), bp = gh + z0, gb = g * bp, lp = gb + z1, y;
        z0 = gh + bp;
        z1 = gb + lp;
        if (two) {
            float gh2 = g * (((type == MS_F_LP24 ? lp : in - k * bp - lp) - kg2 * z2 - z3) * d2), bp2 = gh2 + z2, gb2 = g * bp2,
                  lp2 = gb2 + z3;
            y = type == MS_F_LP24 ? lp2 : (in - k * bp - lp) - k2 * bp2 - lp2;
            z2 = gh2 + bp2;
            z3 = gb2 + lp2;
        } else {
            y = type == MS_F_LP12 ? lp : type == MS_F_BP12 ? bp * kb : type == MS_F_HP12 ? in - k * bp - lp : in - k * bp;
        }
        x[j] = y;
    }
    z[0] = z0;
    z[1] = z1;
    z[2] = z2;
    z[3] = z3;
}
static void filter(const ms_patch *p, float *z, float *x, uint32_t n, float g, float k)      /* a loop for each type */
{
    switch (p->filter) {
    case MS_F_LP12: filter_as(MS_F_LP12, p->drive, z, x, n, g, k); break;
    case MS_F_LP24: filter_as(MS_F_LP24, p->drive, z, x, n, g, k); break;
    case MS_F_HP12: filter_as(MS_F_HP12, p->drive, z, x, n, g, k); break;
    case MS_F_HP24: filter_as(MS_F_HP24, p->drive, z, x, n, g, k); break;
    case MS_F_BP12: filter_as(MS_F_BP12, p->drive, z, x, n, g, k); break;
    default: filter_as(MS_F_NOTCH, p->drive, z, x, n, g, k);
    }
}

/* ---- partials (msmodal.h) ---- */
static const void *modal_of(const ms_patch *p) { return p->n_osc ? p->osc[0].table->modal : 0; }
#define MODAL_STEP 64            /* samples from one look at a partial's envelope to the next; a straight line between */
static const float BAND[MS_BANDS][4] = {
#include "msbands.inc"
};
static float modal_level(float x) { return x >= 1.0f ? exp2_((x - 255.0f) * 0.0830482f) : 0.0f; }
static float modal_mix(const modal_head *h, const uint8_t *level, const float *w, float loud)      /* of the layers; a held one halfway in dB, as muser's */
{
    float sum = 0.0f;
    uint32_t k;
    for (k = 0; k < h->layers; k++)
        if (w[k] > 0.0f)
            sum += w[k] * (h->held ? (float)level[k] : modal_level(level[k]));
    return loud * (h->held ? modal_level(sum) : sum);
}
static float modal_fade(uint8_t x, float longer)     /* over MODAL_STEP samples, down 60 dB in the time it says */
{
    if (x == MODAL_STAYS)
        return 1.0f;
    return exp2_(-9.96578428f * MODAL_STEP / MS_RATE / (0.02f * exp2_((float)x * (1.0f / 24.0f)) * longer));
}
static void modal_tune(ms_modal *m, float pitch)
{
    uint32_t i;
    m->pitch = pitch;
    for (i = 0; i < m->n; i++) {
        float hz = 440.0f * exp2_((pitch - 69.0f) / 12.0f + m->partial[i].octaves);
        m->partial[i].turn = 2.0f * sin_(clampf(hz, 0.0f, 0.45f * MS_RATE) * (0.5f / MS_RATE));
    }
}
static inline float modal_turn(float e) { return e < 1.976f ? e : 1.976f; }        /* bent past 2 the sine blows up; 1.976: just over 0.45 of the rate, as high as they are tuned */
static inline void modal_even(ms_partial *q, float e, int times)     /* each change of pitch leaves the sine larger or smaller, near the top a lot: back to 1 */
{
    while (times--) {
        float c = clampf(0.5f + 0.5f * (1.0f - 0.25f * e * e) / (q->x * q->x + q->y * q->y - e * q->x * q->y), 0.5f, 2.0f);
        q->x *= c;
        q->y *= c;
    }
}
static void modal_retune(ms_modal *m, float pitch)   /* while it sounds */
{
    uint32_t i;
    modal_tune(m, pitch);
    for (i = 0; i < m->n; i++)
        modal_even(&m->partial[i], m->partial[i].turn, 6);
}
static const modal_note *modal_nearest(const modal_head *h, uint32_t key)
{
    const modal_note *note = (const void *)(h + 1), *best = note;
    uint32_t i;
    for (i = 1; i < h->notes; i++)
        if (absf((float)note[i].pitch - (float)key) < absf((float)best->pitch - (float)key))
            best = &note[i];
    return best;
}
static float modal_gain(const ms_partial *q) { return (q->slow + q->fast) * (1.0f + q->beat * q->bx); }

static void modal_start(msynth *s, ms_voice *v, const void *data, int running)
{
    const modal_head *h = data;
    const modal_note *best = modal_nearest(h, v->key);
    const modal_partial *from;
    const modal_band *band;
    ms_modal *m = &s->room->modal[v - s->room->v];
    float w[MS_LAYERS] = {0}, loud = 1.0f, hard = v->velocity * 127.0f, longer = exp2_(4.0f * s->macro[1] - 2.0f), knock = 4.0f * s->macro[2] * s->macro[2], bright = (s->macro[0] - 0.5f) * 1.6f;
    uint32_t i, k;
    if (h->held)                 /* the second macro is its vibrato */
        longer = 1.0f;
    /* between two layers a mix of both; softer than the softest and louder than the loudest: that one, in proportion */
    for (i = 0; i < h->layers && (float)h->velocity[i] < hard; i++)
        ;
    if (i == 0 || i == h->layers) {
        i -= i == h->layers;
        w[i] = 1.0f;
        loud = hard / (float)h->velocity[i];
    } else {
        float low = h->velocity[i - 1], high = h->velocity[i];
        w[i] = h->held ? log2_(hard / low) / log2_(high / low) : (hard - low) / (high - low);
        w[i - 1] = 1.0f - w[i];
    }
    for (k = 0; k < 2; k++)
        m->off[k] = running ? m->shown[k] + m->off[k] : 0.0f;
    from = (const void *)((const uint8_t *)data + 2u * best->at);
    band = (const void *)(from + best->partials);
    m->n = best->partials;
    m->chunk = 0;
    m->drop = 0.25f * (float)best->drop;
    m->drop_fade = exp2_(-9.96578428f * MS_CHUNK / MS_RATE / (0.02f * exp2_((float)best->drop_t60 * (1.0f / 24.0f))));
    for (i = 0; i < m->n; i++) {
        ms_partial *q = &m->partial[i];
        float tone, start = (float)from[i].start * (1.0f / 256.0f), hz;
        q->octaves = (float)from[i].cents * (1.0f / 2400.0f);
        hz = 440.0f * exp2_(((float)v->key - 69.0f) / 12.0f + q->octaves);
        tone = bright != 0.0f && q->octaves > 0.0f ? exp2_(bright * q->octaves) : 1.0f;
        q->slow = tone * modal_mix(h, from[i].slow, w, loud);
        q->fast = tone * modal_mix(h, from[i].fast, w, loud);
        q->slow_fade = q->slow > 0.0f ? modal_fade(from[i].slow_t60, longer) : 0.0f;
        q->fast_fade = q->fast > 0.0f ? modal_fade(from[i].fast_t60, longer) : 0.0f;
        q->beat = (float)from[i].beat / (510.0f - (float)from[i].beat);
        q->bx = 1.0f;
        q->by = 0.0f;
        q->bturn = clampf(hz * (float)from[i].beat_cents * 5.77623e-5f * 6.28318531f * MODAL_STEP / MS_RATE, 0.0f, 1.0f);      /* 2 would blow up */
        q->left = 1.0f + (float)from[i].pan * (1.0f / 127.0f);
        q->right = 1.0f - (float)from[i].pan * (1.0f / 127.0f);
        q->gain = modal_gain(q);
        q->step = 0.0f;
        q->y = sin_(start);
        start += 0.25f - clampf(hz * (0.5f / MS_RATE), 0.0f, 0.225f);
        q->x = sin_(start - (float)(int32_t)start);
    }
    modal_tune(m, (float)v->key);
    if (v->pitch != (float)v->key)                   /* it glides there */
        modal_retune(m, v->pitch);
    m->bands = 0;
    for (i = 0; i < best->bands; i++) {
        float *b = m->band[band[i].band], unit = BAND[band[i].band][3] * knock;
        b[0] = unit * modal_mix(h, band[i].fast, w, loud);
        b[1] = unit * modal_mix(h, band[i].tail, w, loud);
        b[2] = exp2_(-9.96578428f * MS_CHUNK / MS_RATE / (0.02f * exp2_((float)band[i].fast_t60 * (1.0f / 24.0f))));
        b[3] = band[i].tail_t60 == MODAL_STAYS ? 1.0f : exp2_(-9.96578428f * MS_CHUNK / MS_RATE / (0.02f * exp2_((float)band[i].tail_t60 * (1.0f / 24.0f))));
        m->bands |= 1u << band[i].band;
    }
}

/* n output samples; into every other one of x, twice as loud: the half-band filter makes the ones between */
static int modal_render(ms_modal *m, float pitch, const float noise[MS_BANDS][MS_CHUNK], float *restrict left, float *restrict right, uint32_t n)
{
    float l[MS_CHUNK] = {0}, r[MS_CHUNK] = {0}, hiss[MS_CHUNK] = {0}, gain[MS_BANDS + 1];
    const float *from[MS_BANDS + 1];
    float bend;
    uint32_t i, j, heard = 0, turn = m->chunk++ % (MODAL_STEP / MS_CHUNK);
    pitch += m->drop;
    m->drop *= m->drop_fade;
    if (absf(pitch - m->pitch) > 0.5f)
        modal_retune(m, pitch);
    bend = exp2_((pitch - m->pitch) * (1.0f / 12.0f));           /* a vibrato: near enough, and no sine for each partial */
    for (i = turn; i < m->n; i += MODAL_STEP / MS_CHUNK) {
        ms_partial *q = &m->partial[i];
        if (bend != 1.0f)
            modal_even(q, modal_turn(q->turn * bend), 1);
        q->slow *= q->slow_fade;
        q->fast *= q->fast_fade;
        q->bx -= q->bturn * q->by;
        q->by += q->bturn * q->bx;
        q->step = (modal_gain(q) - q->gain) * ((float)MS_CHUNK / MODAL_STEP);
        if (q->slow + q->fast < 3e-6f && q->gain < 6e-6f)            /* -110 dB: no more of it */
            *q = m->partial[--m->n];
    }
    for (i = 0; i + 1u < m->n; i += 2) {             /* two at a time: the chip's sums have to wait for each other less */
        ms_partial *q = &m->partial[i], *o = q + 1;
        float x = q->x, y = q->y, e = modal_turn(q->turn * bend), gl = (q->gain += q->step) * q->left, gr = q->gain * q->right;
        float x2 = o->x, y2 = o->y, e2 = modal_turn(o->turn * bend), gl2 = (o->gain += o->step) * o->left, gr2 = o->gain * o->right;
        for (j = 0; j < n; j++) {
            l[j] += y * gl + y2 * gl2;
            r[j] += y * gr + y2 * gr2;
            x -= e * y;
            x2 -= e2 * y2;
            y += e * x;
            y2 += e2 * x2;
        }
        q->x = x, q->y = y;
        o->x = x2, o->y = y2;
    }
    if (i < m->n) {
        ms_partial *q = &m->partial[i];
        float x = q->x, y = q->y, e = modal_turn(q->turn * bend), gl = (q->gain += q->step) * q->left, gr = q->gain * q->right;
        for (j = 0; j < n; j++) {
            l[j] += y * gl;
            r[j] += y * gr;
            x -= e * y;
            y += e * x;
        }
        q->x = x, q->y = y;
    }
    for (i = 0; i < MS_BANDS; i++)
        if (m->bands >> i & 1u) {
            float *b = m->band[i], g = b[0] + b[1];
            b[0] *= b[2];
            b[1] *= b[3];
            if (g < 3e-5f * BAND[i][3])              /* -90 dB */
                m->bands &= ~(1u << i);
            gain[heard] = g;
            from[heard++] = noise[i];
        }
    if (heard & 1u) {
        gain[heard] = 0.0f;
        from[heard++] = from[0];
    }
    for (i = 0; i < heard; i += 2) {                 /* the noise is in the middle: one sum for both sides */
        const float *a = from[i], *b = from[i + 1];
        float ga = gain[i], gb = gain[i + 1];
        for (j = 0; j < n; j++)
            hiss[j] += a[j] * ga + b[j] * gb;
    }
    for (j = 0; j < n && heard; j++) {
        l[j] += hiss[j];
        r[j] += hiss[j];
    }
    m->shown[0] = l[n - 1];
    m->shown[1] = r[n - 1];
    for (j = 0; j < n; j++) {
        left[2 * j] += 2.0f * (l[j] + m->off[0]);
        right[2 * j] += 2.0f * (r[j] + m->off[1]);
        m->off[0] *= 0.98f;
        m->off[1] *= 0.98f;
    }
    return m->n || m->bands;
}
static void modal_noise(msynth *s, uint32_t part, ms_now *now, uint32_t wanted, float to[MS_BANDS][MS_CHUNK], uint32_t n)       /* one for all voices of a part */
{
    float white[MS_CHUNK];
    uint32_t i, j;
    for (j = 0; j < n; j++)
        white[j] = 2.0f * random_(&now->rng) - 1.0f;
    for (i = 0; i < MS_BANDS; i++) {
        float *z = s->band[part][i], b0 = BAND[i][0], a1 = BAND[i][1], a2 = BAND[i][2];
        if (!(wanted >> i & 1u))
            continue;
        for (j = 0; j < n; j++) {
            float x = white[j], y = b0 * x + z[0];
            z[0] = z[1] - a1 * y;
            z[1] = -b0 * x - a2 * y;
            x = b0 * y + z[2];
            z[2] = z[3] - a1 * x;
            z[3] = -b0 * y - a2 * x;
            to[i][j] = x;
        }
    }
}

static void voice_render(msynth *s, ms_now *now, ms_voice *v, const float noise[MS_BANDS][MS_CHUNK], float *out[2], uint32_t n)
{
    const ms_patch *p = ms_layer(s->p, v->layer);
    float src[MS_S_END], add[MS_T_END] = {0}, x[2][2 * MS_CHUNK] = {{0}}, mono[MS_OSC][2 * MS_CHUNK + 1], turned[MS_OSC][2 * MS_CHUNK + 1], base, level, amp, step, g, k;
    int32_t w[2][2 * MS_CHUNK] = {{0}};
    float *const both[2] = {x[0], x[1]};
    const float slow = p->throat ? 2.0f : 1.0f;      /* a sung sound runs at the output rate: nothing in it bends a wave, and it is many */
    const float dt = slow * DT;
    int i, c, which, channels = p->stereo ? 2 : 1;
    uint32_t j, u;

    src[MS_S_ONE] = 1.0f;
    for (i = 0; i < MS_ENV; i++)
        src[MS_S_ENV + i] = env_step(&v->env[i], &p->env[i], dt);
    for (i = MS_ENV; i < p->n_env; i++)
        src[MS_S_ENV4 + i - MS_ENV] = env_step(&v->env[i], &p->throat->env[i - MS_ENV], dt);
    if (modal_of(p) && v->env[0].stage == RELEASE)   /* the fourth macro: the dampers stay up */
        v->env[0].t -= dt * (1.0f - exp2_(-5.0f * now->macro[3]));
    if (p->glide > 1e-4f && absf(v->pitch - v->target) > 1e-4f)
        v->pitch += (v->target - v->pitch) * (1.0f - exp2_(-1.44269504f * dt / (p->glide * 0.35f)));
    else
        v->pitch = v->target;
    for (i = 0; i < p->n_lfo; i++) {
        const ms_lfo *l = &p->lfo[i];
        float y = lfo_value(p, now, v->layer, i, l->retrigger ? v->lfo[i] : now->free[v->layer][i].at);
        if (l->bipolar)
            y = 2.0f * y - 1.0f;
        src[MS_S_LFO + i] = v->age < l->delay ? 0.0f : y * along(v->age - l->delay, l->rise);
        v->lfo[i] += l->rate * dt;
        if (!l->once)
            v->lfo[i] -= (float)(int32_t)v->lfo[i];
    }
    v->age += dt;
    v->since_off += dt;
    for (i = 0; i < MS_MACRO; i++)
        src[MS_S_MACRO + i] = now->macro[i];
    src[MS_S_VELOCITY] = v->velocity;
    src[MS_S_KEY] = (v->pitch - 60.0f) / 12.0f;
    src[MS_S_WHEEL] = now->wheel;
    src[MS_S_BEND] = s->bend * 0.5f;
    src[MS_S_PRESSURE] = now->pressure;
    src[MS_S_RANDOM] = v->random;
    for (i = 0; i < p->n_mod; i++)
        add[p->mod[i].target] += src[p->mod[i].source] * src[p->mod[i].via] * p->mod[i].amount;

    base = v->pitch + s->bend * p->pitch_bend + add[MS_T_ALL];
    if (s->vibrato > 0.0f)
        base += now->vibrato;
    if (modal_of(p) && !modal_render(&s->room->modal[v - s->room->v], base, noise, x[0], x[1], n / 2u))
        v->env[0].stage = IDLE;
    for (which = 0; which < (modal_of(p) ? 0 : p->n_osc); which++) {
        const ms_osc *o = &p->osc[i = p->order[which]];
        const ms_table *t = o->table;
        const ms_level *l = t->level;
        float top = 0.0f, fm = 0.0f, ring = 0.0f, warp = 0.0f, pos, det = o->detune + add[MS_T_DETUNE + i];
        const float *inc = v->inc[i];
        int32_t frame, pos15;
        level = (o->level + add[MS_T_LEVEL + i]) * t->scale;
        if (det < 0.0f)
            det = 0.0f;
        for (u = 0; u < o->unison; u++) {
            float at = base + o->semis + add[MS_T_PITCH + i] + o->seat[u].offset * det;
            if (at != v->inc_at[i][u]) {         /* most notes stand still */
                float y = slow * 440.0f / RATE2 * exp2_((at - 69.0f) / 12.0f);
                v->inc_at[i][u] = at;
                v->inc[i][u] = y > 0.45f ? 0.45f : y;
            }
            if (inc[u] > top)
                top = inc[u];
        }
        if (o->cross) {                              /* what it does to the wave moves its harmonics up: leave them room */
            float with = o->fm + add[MS_T_FM + i];
            fm = with > 0.0f ? with : 0.0f;
            ring = clampf(o->ring + add[MS_T_RING + i], 0.0f, 1.0f);
            warp = clampf(o->warp_amount + add[MS_T_WARP + i], 0.0f, 1.0f);
            with = 1.0f - 4.0f * top * o->ratio;
            if (o->warp)
                top *= o->warp == MS_W_SYNC ? 1.0f + 7.0f * warp : 1.0f / (1.0f - 0.9f * warp);
            if (o->sync && o->ratio < 1.0f)
                top /= o->ratio;
            if (ring > 0.0f || o->am > 0.0f)
                top /= with > 0.2f ? with : 0.2f;
            top *= 1.0f + 6.28318531f * fm * o->ratio;
        }
        for (c = 1; c < t->levels && (float)l->harmonics * top >= 0.25f * slow; c++)   /* nothing above half the output rate */
            l++;
        pos = clampf(o->position + add[MS_T_POS + i], 0.0f, 1.0f) * (float)(t->frames - 1);
        frame = (int32_t)pos;
        pos15 = (int32_t)((pos - (float)frame) * 32767.0f);
        if (o->cross && !(o->warp == MS_W_SQUEEZE && !o->wired)) {
            const int16_t *a = l->data + frame * ((1 << l->bits) + 1);
            ms_cross m = {mono[o->from], turned[o->from] + (o->from < i), mono[i], turned[i], fm, ring, o->am, warp, t->scale, level / t->scale};
            mono[i][0] = v->last[i];
            turned[i][0] = v->turned[i];
            if (m.level < 0.0f)
                m.level = 0.0f;
            if (m.level > 0.0f || o->needed) {
                cross(o, &m, a, pos15 ? a + (1 << l->bits) + 1 : 0, pos15, 32u - l->bits, v->phase[i], inc, both, n);
                v->last[i] = mono[i][n];
                v->turned[i] = turned[i][n];
            } else {
                for (u = 0; u < o->unison; u++)
                    v->phase[i][u] += pace(inc[u]) * n;
            }
            continue;
        }
        for (u = 0; u < o->unison; u++) {
            const int16_t *a = l->data + frame * ((1 << l->bits) + 1), *b = pos15 ? a + (1 << l->bits) + 1 : 0;
            uint32_t ph = v->phase[i][u], d = pace(inc[u]), down = 32u - l->bits;
            int32_t left = (int32_t)(o->seat[u].left * level * MIX + 0.5f), right = (int32_t)(o->seat[u].right * level * MIX + 0.5f);
            if (level <= 0.0f)
                ph += d * n;
            else if (o->warp)                        /* squeezed, and that alone */
                ph = b && channels == 2 ? squeezed(a, b, pos15, down, ph, d, 1.0f / (1.0f - 0.9f * warp), left, right, w[0], w[1], n)
                   : b ? squeezed(a, b, pos15, down, ph, d, 1.0f / (1.0f - 0.9f * warp), left, 0, w[0], 0, n)
                   : squeezed(a, 0, 0, down, ph, d, 1.0f / (1.0f - 0.9f * warp), left, right, w[0], channels == 2 ? w[1] : 0, n);
            else if (b && channels == 2)
                ph = wave(a, b, pos15, down, ph, d, left, right, w[0], w[1], n);
            else if (b)
                ph = wave(a, b, pos15, down, ph, d, left, 0, w[0], 0, n);
            else if (channels == 2)
                ph = wave(a, 0, 0, down, ph, d, left, right, w[0], w[1], n);
            else
                ph = wave(a, 0, 0, down, ph, d, left, 0, w[0], 0, n);
            v->phase[i][u] = ph;
        }
    }
    for (c = 0; c < channels; c++)
        for (j = 0; j < n; j++)
            x[c][j] += (float)w[c][j] * (1.0f / MIX);
    level = p->sub_level + add[MS_T_SUB];
    if (level > 0.0f) {
        uint32_t d = pace(clampf(slow * 440.0f / RATE2 * exp2_((base + p->sub_semis - 69.0f) / 12.0f), 0.0f, 0.45f));
        for (j = 0; j < n; j++) {
            float y = sin_((float)(v->sub_phase >> 8) * (1.0f / 16777216.0f)) * level;
            x[0][j] += y;
            if (channels == 2)
                x[1][j] += y;
            v->sub_phase += d;
        }
    }
    level = p->noise_level + add[MS_T_NOISE];
    if (level > 0.0f && p->throat)                   /* pink, or white, as below: the same poles at half the rate, as loud for each Hz */
        for (j = 0; j < n; j++) {
            float y = (2.0f * random_(&now->rng) - 1.0f) * 0.70710678f;
            if (p->pink) {
                v->pink[0] = 0.994009f * v->pink[0] + 0.057913f * y;
                v->pink[1] = 0.970225f * v->pink[1] + 0.06352f * y;
                v->pink[2] = 0.9025f * v->pink[2] + 0.0936f * y;
                y = (v->pink[0] + v->pink[1] + v->pink[2] + 0.05f * y) * 3.0f;
            }
            x[0][j] += y * level;
        }
    else if (level > 0.0f)
        for (j = 0; j < n; j++) {
            float y = 2.0f * random_(&now->rng) - 1.0f;
            if (p->pink) {
                v->pink[0] = 0.997f * v->pink[0] + 0.029f * y;
                v->pink[1] = 0.985f * v->pink[1] + 0.032f * y;
                v->pink[2] = 0.950f * v->pink[2] + 0.048f * y;
                y = (v->pink[0] + v->pink[1] + v->pink[2] + 0.05f * y) * 3.0f;
            }
            y *= level;
            x[0][j] += y;
            if (channels == 2)
                x[1][j] += y;
        }
    if (p->filter) {
        if (s->wobble > 0.0f)
            add[MS_T_CUTOFF] -= 4.0f * now->wobble;
        svf_coef(RATE2 / slow, p->cutoff * exp2_(add[MS_T_CUTOFF] + p->keytrack * (v->pitch + s->bend * p->pitch_bend - 60.0f) / 12.0f),
                 p->resonance + add[MS_T_RES], &g, &k);
        for (c = 0; c < channels; c++)
            filter(p, v->svf[c], x[c], n, g, k);
    }
    level = (1.0f - p->velocity + p->velocity * v->velocity * v->velocity * 1.6f) * s->p->gain * (v->by_loop ? s->room->loop_gain : 1.0f);
    amp = src[MS_S_ENV] * level * (add[MS_T_AMP] > -1.0f ? 1.0f + add[MS_T_AMP] : 0.0f);
    if (!p->filter && s->wobble > 0.0f)
        amp *= 1.0f - now->wobble;
    step = (amp - v->amp) / (float)n;
    for (c = 0; c < channels; c++) {
        for (j = 0; j < n; j++)
            out[c][j] += x[c][j] *= v->amp + step * (float)(j + 1);
        v->shown[c] = 0.5f * (x[c][n - 2] + x[c][n - 1]);            /* partials are in every other one */
    }
    if (channels == 1)
        v->shown[1] = v->shown[0];
    v->amp = amp;
}

/* ---- throats: RBJ's filters, at the output rate ---- */
static void throat_tune(msynth *s, const ms_now *now, uint32_t layer, uint32_t i)
{
    const ms_eq *e = &ms_layer(s->p, layer)->throat->eq[i];
    float hz = e->hz, q = e->q, db = e->db, *c = s->throat[layer].c[i], half, full, alpha, a, b;
    uint32_t k;
    for (k = 0; k < MS_MACRO; k++) {
        hz += now->macro[k] * e->hz_by[k];
        q += now->macro[k] * e->q_by[k];
        db += now->macro[k] * e->db_by[k];
    }
    hz = clampf(hz, 10.0f, 20000.0f) / MS_RATE;
    half = sin_(0.5f * hz);
    half *= 2.0f * half;                             /* 1 - cos */
    full = sin_(hz);
    alpha = full / (2.0f * clampf(q, 0.05f, 40.0f));
    b = a = 1.0f;
    if (e->type == MS_Q_PEAK) {
        b = exp2_(clampf(db, -36.0f, 36.0f) * 0.0830482f);       /* 10^(dB / 40) */
        a = 1.0f / b;
    }
    a = 1.0f / (1.0f + alpha * a);
    c[3] = -2.0f * (1.0f - half) * a;
    c[4] = 2.0f * a - 1.0f;                          /* (1 - alpha) / (1 + alpha) */
    if (e->type == MS_Q_PEAK) {
        c[0] = (1.0f + alpha * b) * a;
        c[1] = c[3];
        c[2] = (1.0f - alpha * b) * a;
    } else {
        c[0] = c[2] = (e->type == MS_Q_LOW ? 0.5f * half : 1.0f - 0.5f * half) * a;
        c[1] = e->type == MS_Q_LOW ? 2.0f * c[0] : -2.0f * c[0];
    }
}
static void throat_render(msynth *s, const ms_now *now, uint32_t layer, float *restrict x, float *const out[2], uint32_t n)
{
    const ms_throat *t = ms_layer(s->p, layer)->throat;
    uint32_t i, j;
    if (t->n_eq) {                                   /* one filter follows the macros at a time: all of them within 3 ms */
        throat_tune(s, now, layer, s->throat[layer].next);
        s->throat[layer].next = (s->throat[layer].next + 1u) % t->n_eq;
    }
    for (i = 0; i < t->n_eq; i++) {
        const float *c = s->throat[layer].c[i];
        float *z = s->throat[layer].z[i], b0 = c[0], b1 = c[1], b2 = c[2], a1 = c[3], a2 = c[4], z0 = z[0], z1 = z[1];
        for (j = 0; j < n; j++) {
            float in = x[j], y = b0 * in + z0;
            z0 = b1 * in - a1 * y + z1;
            z1 = b2 * in - a2 * y;
            x[j] = y;
        }
        z[0] = z0;
        z[1] = z1;
    }
    for (j = 0; j < n; j++)
        out[0][j] += x[j] * t->left;
    for (j = 0; j < n && s->stereo; j++)
        out[1][j] += x[j] * t->right;
}

/* ---- the synth ---- */
static int sounding(const ms_voice *v) { return v->env[0].stage != IDLE; }
static void cut(ms_room *r, ms_voice *v)     /* its note ends here, for another sound; without a click */
{
    uint32_t i, c, layers = r->synth[v->of].layers;
    v -= v->layer;
    for (i = 0; i < layers; i++) {
        for (c = 0; c < 2 && layers == 1 && sounding(v); c++)
            r->off[c] += v->shown[c];
        v[i].env[0].stage = IDLE;
        v[i].held = 0;
    }
}
void ms_open(ms_room *r, msynth *s, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < sizeof *r; i++)
        ((volatile uint8_t *)r)[i] = 0;
    r->synth = s;
    r->n = n;
    for (i = 0; i < n; i++) {
        s[i].room = r;
        s[i].of = i;
        s[i].p = 0;
        s[i].layers = 1;
    }
}
void ms_init(msynth *s, const ms_patch *p)
{
    ms_room *r = s->room;
    uint32_t i, k, of = s->of;
    for (i = 0; i < MS_VOICES; i++)
        if (sounding(&r->v[i]) && r->v[i].of == of)
            cut(r, &r->v[i]);
    for (i = 0; i < sizeof *s; i++)
        ((volatile uint8_t *)s)[i] = 0;
    r->most = MS_NOTES;
    s->room = r;
    s->of = of;
    s->p = p;
    s->now.rng = 0x9E3779B9u + of * 0x6D2B79F5u;
    for (i = 0; i < MS_MACRO; i++)
        s->macro[i] = s->now.macro[i] = p->macro[i];
    s->layers = p->throat ? p->throat->layers : 1u;
    s->stereo = p->stereo || s->layers > 1u;
    for (k = 0; k < s->layers; k++) {
        const ms_patch *q = ms_layer(p, k);
        for (i = 0; i < q->n_lfo; i++) {
            s->now.free[k][i].chaos[0] = q->lfo[i].chaos[0];
            s->now.free[k][i].chaos[1] = q->lfo[i].chaos[1];
            s->now.free[k][i].chaos[2] = q->lfo[i].chaos[2];
            s->now.free[k][i].chaos_at = q->lfo[i].chaos[3];
            s->now.free[k][i].a = clampf(s->now.free[k][i].chaos[0] / 36.0f + 0.5f, 0.0f, 1.0f);
            s->now.free[k][i].b = whirl(s->now.free[k][i].chaos);
        }
        for (i = 0; p->throat && i < q->throat->n_eq; i++)
            throat_tune(s, &s->now, k, i);
    }
}

static void strike(msynth *s, ms_voice *v, const ms_patch *p, uint8_t key, float velocity)
{
    uint32_t i, u;
    int running = v->env[0].stage != IDLE, tied = p->mono && p->legato && running && (v->held || v->since_off < 0.012f);
    v->key = key;
    v->held = 1;
    v->order = s->room->order;
    v->velocity = clampf(velocity, 0.0f, 1.0f);
    v->target = key;
    if (tied) {                  /* the envelopes carry on */
        for (i = 0; i < p->n_env; i++)
            if (v->env[i].stage == RELEASE) {
                v->env[i].stage = v->env[i].before;
                v->env[i].t = v->env[i].before_t;
            }
        if (modal_of(p))         /* another key has other partials */
            modal_start(s, v, modal_of(p), 1);
        return;
    }
    if (!(p->mono && p->glide > 0.0f && running))
        v->pitch = key;
    v->random = random_(&s->now.rng);
    v->age = 0.0f;
    for (i = 0; i < p->n_env; i++)
        gate(&v->env[i], 1);
    for (i = 0; i < p->n_lfo; i++)
        v->lfo[i] = 0.0f;
    if (modal_of(p))
        modal_start(s, v, modal_of(p), running);
    if (running)                 /* a voice still sounding keeps its waves going: no click */
        return;
    for (i = 0; i < p->n_osc; i++)
        for (u = 0; u < p->osc[i].unison; u++) {
            float ph = p->osc[i].phase + p->osc[i].random_phase * random_(&s->now.rng);
            v->phase[i][u] = turns(ph - (float)(int32_t)ph);
        }
    for (i = 0; i < MS_OSC; i++) {
        v->last[i] = 0.0f;
        v->turned[i] = -1.0f;
    }
    v->sub_phase = 0;
    v->amp = 0.0f;
    for (i = 0; i < 4; i++)
        v->svf[0][i] = v->svf[1][i] = 0.0f;
}

/* which note goes first when there is no room: one of the sound with the most of them, released before held, the oldest; 0: it is silent */
static uint64_t worth(const ms_voice *v, const uint32_t *notes)
{
    return sounding(v) ? (uint64_t)(MS_NOTES + 1u - notes[v->of]) << 33 | (uint64_t)v->held << 32 | v->order : 0;
}
static uint32_t count(const ms_room *r, uint32_t *notes)     /* of each sound; -> all */
{
    uint32_t i, all = 0;
    for (i = 0; i < r->n; i++)
        notes[i] = 0;
    for (i = 0; i < MS_VOICES; i++)
        if (sounding(&r->v[i]) && !r->v[i].layer)
            notes[r->v[i].of]++, all++;
    return all;
}
static ms_voice *first_to_go(ms_room *r, const uint32_t *notes)
{
    ms_voice *v = 0;
    uint32_t i;
    for (i = 0; i < MS_VOICES; i++)
        if (sounding(&r->v[i]) && (!v || worth(&r->v[i], notes) < worth(v, notes)))
            v = &r->v[i];
    return v ? v - v->layer : 0;
}
/* the same key again, else a free voice, else the first to go; of this sound when it has all it may have */
static ms_voice *room_for(msynth *s, uint32_t key)
{
    const ms_patch *p = s->p;
    ms_room *r = s->room;
    uint32_t notes[MS_NOTES], i, k, all = count(r, notes), group = modal_of(p) ? modal_nearest(modal_of(p), key)->group : 0;
    ms_voice *same = 0, *best = 0, *old;
    uint64_t least = 0;
    for (; all > r->most; all = count(r, notes))     /* there may be fewer now: ms_shed */
        cut(r, first_to_go(r, notes));
    for (i = 0; i < MS_NOTES && (i + 1u) * s->layers <= MS_VOICES; i++) {
        ms_voice *w = &r->v[i * s->layers];
        int own = sounding(w) && w->of == s->of;
        uint64_t x = 0;
        if (own && (p->mono || w->key == key || (group && modal_nearest(modal_of(p), w->key)->group == group)))      /* or one it stops: a hat closes */
            same = w;
        if (notes[s->of] >= p->voices && !own)
            continue;
        for (k = 0; k < s->layers; k++)
            x = worth(&w[k], notes) > x ? worth(&w[k], notes) : x;
        if (!best || x < least)
            best = w, least = x;
    }
    if (same || (best && least) || all < r->most)
        return same ? same : best;
    old = first_to_go(r, notes);
    if (old->of == s->of)
        return old;
    cut(r, old);
    return best;
}
void ms_note_on(msynth *s, uint8_t key, float velocity)
{
    ms_voice *v = room_for(s, key);
    uint32_t i, k;
    if (!v)
        return;
    s->room->order++;
    for (i = 0; i < s->layers; i++) {
        if (sounding(&v[i]) && v[i].of != s->of)
            cut(s->room, &v[i]);
        if (!sounding(&v[i]))
            for (k = 0; k < MS_OSC * MS_UNISON; k++)
                v[i].inc_at[k / MS_UNISON][k % MS_UNISON] = -1e9f;   /* no pitch yet */
        v[i].layer = (uint8_t)i;
        v[i].of = (uint8_t)s->of;
        v[i].by_loop = (uint8_t)s->room->by_loop;
        strike(s, &v[i], ms_layer(s->p, i), key, velocity);
    }
}

static void release(const ms_patch *p, ms_voice *v)
{
    uint32_t e;
    v->held = 0;
    v->since_off = 0.0f;
    for (e = 0; e < p->n_env; e++)
        if (v->env[e].stage != IDLE)
            gate(&v->env[e], 0);
}
void ms_note_off(msynth *s, uint8_t key)
{
    uint32_t i;
    for (i = 0; i < MS_VOICES; i++) {
        ms_voice *v = &s->room->v[i];
        if (v->held && v->of == s->of && v->key == key)
            release(s->p, v);
    }
}
void ms_shed(ms_room *r)
{
    uint32_t notes[MS_NOTES], i, n = count(r, notes);
    ms_voice *v = first_to_go(r, notes);
    if (!v || n <= (r->synth[v->of].layers > 1u ? 2u : 3u))
        return;
    r->most = n - 1u;
    for (i = 0; i < r->synth[v->of].layers; i++)
        if (v[i].held)
            release(r->synth[v->of].p, &v[i]);
}

/* muser's 63-tap half-band low-pass: every other tap is zero but the middle one, and it is symmetric */
static const float HALF_MID = 0.500000294f;
static const float HALF[16] = {
#include "halfband.inc"
};

void ms_begin(ms_room *r)
{
    uint32_t i, part = 1;        /* an odd voice goes to part 1: part 0's core also has ms_end to do */
    r->stereo = 0;
    for (i = 0; i < r->n; i++) {
        r->synth[i].part_of[0] = r->synth[i].part_of[1] = 0;
        r->synth[i].ring -= r->synth[i].ring > 0;
    }
    for (i = 0; i < MS_VOICES; i++)
        if (sounding(&r->v[i])) {
            msynth *s = &r->synth[r->v[i].of];
            s->part_of[s->p->throat ? r->v[i].layer & 1u : part] |= 1u << i;         /* a singer stays on one core, with the throat */
            part ^= 1u;
            s->ring = 8;
        }
    for (i = 0; i < r->n; i++)
        r->stereo |= r->synth[i].ring && r->synth[i].stereo;
}

static void move(const msynth *s, ms_now *now, uint32_t n)
{
    const ms_patch *p;
    float dt = (float)n / MS_RATE, near = dt / TOUCH;
    uint32_t i, k;
    for (i = 0; i < MS_MACRO; i++)
        now->macro[i] += (s->macro[i] - now->macro[i]) * near;
    now->wheel += (s->wheel - now->wheel) * near;
    now->pressure += (s->pressure - now->pressure) * near;
    if (s->vibrato > 0.0f || s->wobble > 0.0f) {
        now->vibrato_at += s->vibrato_rate * dt;
        now->vibrato_at -= (float)(int32_t)now->vibrato_at;
        now->wobble_at += s->wobble_rate * dt;
        now->wobble_at -= (float)(int32_t)now->wobble_at;
        if (!(now->chunk++ & 7u))            /* every step would cost many oscillators a new pitch each time */
            now->vibrato += (s->vibrato * sin_(now->vibrato_at) - now->vibrato) * 0.5f;
        now->wobble += (s->wobble * (0.5f - 0.5f * sin_(now->wobble_at < 0.75f ? now->wobble_at + 0.25f : now->wobble_at - 0.75f)) - now->wobble) * 0.1f;
    }
    for (k = 0; k < s->layers; k++) {
        p = ms_layer(s->p, k);
        for (i = 0; i < p->n_lfo; i++) {
            float go = p->lfo[i].rate * dt;
            now->free[k][i].at += go;
            now->free[k][i].round += (uint32_t)(int32_t)now->free[k][i].at;
            now->free[k][i].at -= (float)(int32_t)now->free[k][i].at;
            if (p->lfo[i].shape == MS_L_CHAOS)
                for (now->free[k][i].chaos_at += 64.0f * go; now->free[k][i].chaos_at >= 1.0f; now->free[k][i].chaos_at -= 1.0f) {
                    now->free[k][i].a = now->free[k][i].b;
                    now->free[k][i].b = whirl(now->free[k][i].chaos);
                }
        }
    }
}

static void sound_render(msynth *s, uint32_t part, uint32_t frames, float *const to[2])
{
    ms_now mine = s->now;        /* ms_end moves s->now itself, when both parts are done */
    ms_room *r = s->room;
    uint32_t at, i, j, c, over = s->p->throat ? 1 : 2, chunk = 2 * MS_CHUNK / over;
    mine.rng ^= part * 0x5A5A5A5Au;                  /* not the same noise on both cores */
    mine.rng += !mine.rng;                           /* 0 would stay 0 */
    for (at = 0; at < frames; at += chunk) {
        uint32_t n = frames - at < chunk ? frames - at : chunk;
        float mix[2][2 * MS_CHUNK] = {{0}}, *out[2] = {mix[0], mix[1]};
        float noise[MS_BANDS][MS_CHUNK];
        uint32_t wanted = 0;
        for (i = 0; i < MS_NOTES && modal_of(s->p); i++)
            if (s->part_of[part] >> i & 1u && sounding(&r->v[i]))
                wanted |= r->modal[i].bands;
        if (wanted)
            modal_noise(s, part, &mine, wanted, noise, n);
        for (c = part; c < s->layers && s->p->throat; c += 2) {
            float sung[2 * MS_CHUNK] = {0}, *dry[2] = {sung, 0};
            for (i = 0; i < MS_VOICES; i++)
                if (s->part_of[part] >> i & 1u && r->v[i].layer == c && sounding(&r->v[i]))
                    voice_render(s, &mine, &r->v[i], noise, dry, n);
            throat_render(s, &mine, c, sung, out, n);
        }
        for (i = 0; i < MS_NOTES && !s->p->throat; i++)
            if (s->part_of[part] >> i & 1u && sounding(&r->v[i]))
                voice_render(s, &mine, &r->v[i], noise, out, 2 * n);
        for (c = 0; c < (r->stereo ? 2u : 1u); c++) {
            const float *from = mix[s->stereo ? c : 0];
            float *x = to[c] + 2 * at;
            if (over == 1)       /* only the middle tap of the half-band filter, 1/2, meets these: they go through as they are */
                for (j = 0; j < n; j++)
                    x[2 * j] += 2.0f * from[j];
            else
                for (j = 0; j < 2 * n; j++)
                    x[j] += from[j];
        }
        move(s, &mine, n);
    }
}
void ms_voices(ms_room *r, uint32_t part, uint32_t frames)
{
    float *const to[2] = {part ? r->out1[0] : r->out[0] + 62, part ? r->out1[1] : r->out[1] + 62};
    uint32_t i, c;
    for (c = 0; c < (r->stereo ? 2u : 1u); c++)
        for (i = 0; i < 2 * frames; i++)
            to[c][i] = 0.0f;
    for (i = 0; i < r->n; i++) {
        msynth *s = &r->synth[i];
        if (s->part_of[part] || (s->ring && s->p->throat && part < s->layers))
            sound_render(s, part, frames, to);
    }
}

void ms_end(ms_room *r, float *lr, uint32_t frames)
{
    uint32_t i, j, f, c;
    for (j = 0; j < r->n; j++) {
        msynth *s = &r->synth[j];
        for (i = 0; i < frames && s->p; i += MS_CHUNK)
            move(s, &s->now, frames - i < MS_CHUNK ? frames - i : MS_CHUNK);
        s->now.rng = s->now.rng * 1664525u + 1013904223u;        /* somewhere else: one step on, and the next block's noise is this one's again, a tone */
    }
    for (c = 0; c < (r->stereo ? 2u : 1u); c++) {
        float *h = r->out[c], off = r->off[c];
        for (j = 0; j < 2 * frames; j++) {
            h[62 + j] += r->out1[c][j] + off;
            off *= 0.99f;
        }
        r->off[c] = off > 1e-6f || off < -1e-6f ? off : 0.0f;
        for (f = 0; f < frames; f++) {
            const float *a = h + 2 * f + 1, *b = a + 62;
            float y = a[31] * HALF_MID;
            for (i = 0; i < 16; i++)
                y += HALF[i] * (a[2 * i] + b[-2 * (int32_t)i]);
            lr[2 * f + c] = y;
        }
        for (j = 0; j < 62; j++)
            h[j] = h[j + 2 * frames];
    }
    if (!r->stereo) {
        r->off[1] = r->off[0];
        for (j = 0; j < 62; j++)
            r->out[1][j] = r->out[0][j];
        for (f = 0; f < frames; f++)
            lr[2 * f + 1] = lr[2 * f];
    }
}

void ms_render(ms_room *r, float *lr, uint32_t frames)
{
    while (frames) {
        uint32_t n = frames < MS_BLOCK ? frames : MS_BLOCK;
        ms_begin(r);
        ms_voices(r, 0, n);
        ms_voices(r, 1, n);
        ms_end(r, lr, n);
        lr += 2 * n;
        frames -= n;
    }
}
