#include "msynth.h"

#define RATE2 (2.0f * MS_RATE)
#define DT (MS_CHUNK / MS_RATE)
#define TOUCH 0.01f              /* seconds a knob or wheel takes to arrive */
enum { IDLE, ATTACK, HOLD, DECAY, RELEASE };

/* ---- maths: no libm on the device ---- */
typedef union { float f; uint32_t u; } bits_t;
static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline float absf(float x) { return x < 0.0f ? -x : x; }

static float exp2_(float x)
{
    bits_t b;
    int32_t i;
    x = clampf(x, -126.0f, 126.0f);
    i = (int32_t)x - (x < 0.0f);
    x -= (float)i;
    b.u = (uint32_t)(i + 127) << 23;
    return b.f * (1.0f + x * (0.69314718f + x * (0.24022651f + x * (0.05550411f + x * (0.00961813f + x * (0.00133336f
           + x * 0.00015469f))))));
}
static float log2_(float x)      /* x > 0 */
{
    bits_t b;
    int32_t e;
    float t, q;
    b.f = x;
    e = (int32_t)(b.u >> 23) - 127;
    b.u = (b.u & 0x7FFFFFu) | 0x3F800000u;
    if (b.f > 1.41421356f) {
        b.f *= 0.5f;
        e++;
    }
    t = (b.f - 1.0f) / (b.f + 1.0f);
    q = t * t;
    return (float)e + 2.88539008f * t * (1.0f + q * (0.33333333f + q * (0.2f + q * 0.14285714f)));
}
static float sin_(float x)       /* turns, 0..1 */
{
    float q;
    x = x > 0.75f ? x - 1.0f : x > 0.25f ? 0.5f - x : x;
    x *= 6.28318531f;
    q = x * x;
    return x * (1.0f + q * (-0.16666667f + q * (0.00833333f + q * (-0.00019841f + q * 0.0000027557f))));
}
static inline float tanh_(float x)
{
    float q = x * x;
    if (q > 24.0f)
        return x > 0.0f ? 1.0f : -1.0f;
    return x * (135135.0f + q * (17325.0f + q * (378.0f + q))) / (135135.0f + q * (62370.0f + q * (3150.0f + q * 28.0f)));
}
static float tan_(float x) { return sin_(x) / sin_(x + 0.25f); }   /* half turns / 2: 0 <= x < 0.25 */
static float random_(uint32_t *rng)
{
    *rng ^= *rng << 13;
    *rng ^= *rng >> 17;
    *rng ^= *rng << 5;
    return (float)(*rng >> 8) * (1.0f / 16777216.0f);
}
static inline uint32_t turns(float x) { return (uint32_t)(x * 16777216.0f) << 8; }          /* 0 <= x < 1 */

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
static float env_step(ms_env_state *s, const ms_env *e)
{
    float x;
    s->t += DT;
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
static float lfo_value(const ms_patch *patch, const ms_now *now, int i, float phase)
{
    float p = phase + patch->lfo[i].phase;
    p -= (float)(int32_t)p;
    switch (patch->lfo[i].shape) {
    case MS_L_TRIANGLE: return 1.0f - absf(2.0f * p - 1.0f);
    case MS_L_SAW_UP: return p;
    case MS_L_SAW_DOWN: return 1.0f - p;
    case MS_L_SQUARE: return p < 0.5f ? 1.0f : 0.0f;
    case MS_L_CHAOS: return now->chaos_a[i] + (now->chaos_b[i] - now->chaos_a[i]) * now->chaos_at[i];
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

static void svf_coef(const ms_patch *p, float cutoff, float res, float *g, float *k)
{
    float d;
    *g = tan_(clampf(cutoff, 20.0f, RATE2 * 0.45f) * (0.5f / RATE2));
    res = clampf(res, 0.0f, 0.98f);
    d = exp2_(1.6f * log2_(1.0f - res));
    *k = 2.0f * (d > 0.02f ? d : 0.02f);
    (void)p;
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

static void voice_render(const msynth *s, ms_now *now, ms_voice *v, float *out[2], uint32_t n)
{
    const ms_patch *p = s->p;
    float src[MS_S_END], add[MS_T_END] = {0}, x[2][2 * MS_CHUNK], base, level, amp, step, g, k;
    int32_t w[2][2 * MS_CHUNK] = {{0}};
    int i, c, channels = p->stereo ? 2 : 1;
    uint32_t j, u;

    src[MS_S_ONE] = 1.0f;
    for (i = 0; i < p->n_env; i++)
        src[MS_S_ENV + i] = env_step(&v->env[i], &p->env[i]);
    if (p->glide > 1e-4f && absf(v->pitch - v->target) > 1e-4f)
        v->pitch += (v->target - v->pitch) * (1.0f - exp2_(-1.44269504f * DT / (p->glide * 0.35f)));
    else
        v->pitch = v->target;
    for (i = 0; i < p->n_lfo; i++) {
        const ms_lfo *l = &p->lfo[i];
        float y = lfo_value(p, now, i, l->retrigger ? v->lfo[i] : now->free_lfo[i]);
        if (l->bipolar)
            y = 2.0f * y - 1.0f;
        src[MS_S_LFO + i] = v->age < l->delay ? 0.0f : y * along(v->age - l->delay, l->rise);
        v->lfo[i] += l->rate * DT;
        v->lfo[i] -= (float)(int32_t)v->lfo[i];
    }
    v->age += DT;
    v->since_off += DT;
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
    for (i = 0; i < p->n_osc; i++) {
        const ms_osc *o = &p->osc[i];
        const ms_table *t = o->table;
        const ms_level *l = t->level;
        float top = 0.0f, pos, det = o->detune + add[MS_T_DETUNE + i];
        const float *inc = v->inc[i];
        int32_t frame, pos15;
        level = (o->level + add[MS_T_LEVEL + i]) * t->scale;
        if (det < 0.0f)
            det = 0.0f;
        for (u = 0; u < o->unison; u++) {
            float at = base + o->semis + add[MS_T_PITCH + i] + o->seat[u].offset * det;
            if (at != v->inc_at[i][u]) {         /* most notes stand still */
                float y = 440.0f / RATE2 * exp2_((at - 69.0f) / 12.0f);
                v->inc_at[i][u] = at;
                v->inc[i][u] = y > 0.45f ? 0.45f : y;
            }
            if (inc[u] > top)
                top = inc[u];
        }
        for (c = 1; c < t->levels && (float)l->harmonics * top >= 0.25f; c++)   /* nothing above half the output rate */
            l++;
        pos = clampf(o->position + add[MS_T_POS + i], 0.0f, 1.0f) * (float)(t->frames - 1);
        frame = (int32_t)pos;
        pos15 = (int32_t)((pos - (float)frame) * 32767.0f);
        for (u = 0; u < o->unison; u++) {
            const int16_t *a = l->data + frame * ((1 << l->bits) + 1), *b = pos15 ? a + (1 << l->bits) + 1 : 0;
            uint32_t ph = v->phase[i][u], d = turns(inc[u]), down = 32u - l->bits;
            int32_t left = (int32_t)(o->seat[u].left * level * MIX + 0.5f), right = (int32_t)(o->seat[u].right * level * MIX + 0.5f);
            if (level <= 0.0f)
                ph += d * n;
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
            x[c][j] = (float)w[c][j] * (1.0f / MIX);
    level = p->sub_level + add[MS_T_SUB];
    if (level > 0.0f) {
        uint32_t d = turns(clampf(440.0f / RATE2 * exp2_((base + p->sub_semis - 69.0f) / 12.0f), 0.0f, 0.45f));
        for (j = 0; j < n; j++) {
            float y = sin_((float)(v->sub_phase >> 8) * (1.0f / 16777216.0f)) * level;
            x[0][j] += y;
            if (channels == 2)
                x[1][j] += y;
            v->sub_phase += d;
        }
    }
    level = p->noise_level + add[MS_T_NOISE];
    if (level > 0.0f)
        for (j = 0; j < n; j++) {
            float y = (2.0f * random_(&now->rng) - 1.0f) * level;
            x[0][j] += y;
            if (channels == 2)
                x[1][j] += y;
        }
    if (p->filter) {
        svf_coef(p, p->cutoff * exp2_(add[MS_T_CUTOFF] + p->keytrack * (v->pitch + s->bend * p->pitch_bend - 60.0f) / 12.0f),
                 p->resonance + add[MS_T_RES], &g, &k);
        for (c = 0; c < channels; c++)
            filter(p, v->svf[c], x[c], n, g, k);
    }
    level = 1.0f - p->velocity + p->velocity * v->velocity * v->velocity * 1.6f;
    amp = src[MS_S_ENV] * level * (add[MS_T_AMP] > -1.0f ? 1.0f + add[MS_T_AMP] : 0.0f);
    step = (amp - v->amp) / (float)n;
    for (c = 0; c < channels; c++)
        for (j = 0; j < n; j++)
            out[c][j] += x[c][j] * (v->amp + step * (float)(j + 1));
    v->amp = amp;
}

/* ---- the synth ---- */
void ms_init(msynth *s, const ms_patch *p)
{
    uint32_t i;
    for (i = 0; i < sizeof *s; i++)
        ((volatile uint8_t *)s)[i] = 0;
    s->p = p;
    s->now.rng = 0x9E3779B9u;
    for (i = 0; i < MS_VOICES * MS_OSC * MS_UNISON; i++)
        s->v[i / (MS_OSC * MS_UNISON)].inc_at[i / MS_UNISON % MS_OSC][i % MS_UNISON] = -1e9f;     /* no pitch yet */
    for (i = 0; i < MS_MACRO; i++)
        s->macro[i] = s->now.macro[i] = p->macro[i];
    for (i = 0; i < p->n_lfo; i++) {
        s->now.chaos[i][0] = p->lfo[i].chaos[0];
        s->now.chaos[i][1] = p->lfo[i].chaos[1];
        s->now.chaos[i][2] = p->lfo[i].chaos[2];
        s->now.chaos_at[i] = p->lfo[i].chaos[3];
        s->now.chaos_a[i] = clampf(s->now.chaos[i][0] / 36.0f + 0.5f, 0.0f, 1.0f);
        s->now.chaos_b[i] = whirl(s->now.chaos[i]);
    }
}

void ms_note_on(msynth *s, uint8_t key, float velocity)
{
    const ms_patch *p = s->p;
    ms_voice *v = s->v;
    uint32_t i, u;
    int running;
    if (!p->mono) {              /* the same key again, else a free voice, else the one released (or begun) first */
        ms_voice *same = 0, *idle = 0, *old = s->v;
        for (i = 0; i < p->voices; i++) {
            ms_voice *w = &s->v[i];
            if (w->env[0].stage == IDLE)
                idle = idle ? idle : w;
            else if (w->key == key)
                same = w;
            if (w->held < old->held || (w->held == old->held && w->order < old->order))
                old = w;
        }
        v = same ? same : idle ? idle : old;
    }
    running = v->env[0].stage != IDLE;
    i = p->mono && p->legato && running && (v->held || v->since_off < 0.012f);
    v->key = key;
    v->held = 1;
    v->order = ++s->order;
    v->velocity = clampf(velocity, 0.0f, 1.0f);
    v->target = key;
    if (i) {                     /* legato: the envelopes carry on */
        for (i = 0; i < p->n_env; i++)
            if (v->env[i].stage == RELEASE) {
                v->env[i].stage = v->env[i].before;
                v->env[i].t = v->env[i].before_t;
            }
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
    if (running)                 /* a voice still sounding keeps its waves going: no click */
        return;
    for (i = 0; i < p->n_osc; i++)
        for (u = 0; u < p->osc[i].unison; u++) {
            float ph = p->osc[i].phase + p->osc[i].random_phase * random_(&s->now.rng);
            v->phase[i][u] = turns(ph - (float)(int32_t)ph);
        }
    v->sub_phase = 0;
    v->amp = 0.0f;
    for (i = 0; i < 4; i++)
        v->svf[0][i] = v->svf[1][i] = 0.0f;
}

void ms_note_off(msynth *s, uint8_t key)
{
    uint32_t i, e;
    for (i = 0; i < (s->p->mono ? 1u : s->p->voices); i++) {
        ms_voice *v = &s->v[i];
        if (!v->held || v->key != key)
            continue;
        v->held = 0;
        v->since_off = 0.0f;
        for (e = 0; e < s->p->n_env; e++)
            if (v->env[e].stage != IDLE)
                gate(&v->env[e], 0);
    }
}

/* muser's 63-tap half-band low-pass: every other tap is zero but the middle one, and it is symmetric */
static const float HALF_MID = 0.500000294f;
static const float HALF[16] = {
#include "halfband.inc"
};

void ms_begin(msynth *s)
{
    uint32_t i, part = 1;        /* an odd voice goes to part 1: part 0's core also has ms_end to do */
    s->part_of[0] = s->part_of[1] = 0;
    for (i = 0; i < (s->p->mono ? 1u : s->p->voices); i++)
        if (s->v[i].env[0].stage != IDLE) {
            s->part_of[part] |= 1u << i;
            part ^= 1u;
        }
}

static void move(const msynth *s, ms_now *now, uint32_t n)
{
    const ms_patch *p = s->p;
    float dt = (float)n / MS_RATE, near = dt / TOUCH;
    uint32_t i;
    for (i = 0; i < MS_MACRO; i++)
        now->macro[i] += (s->macro[i] - now->macro[i]) * near;
    now->wheel += (s->wheel - now->wheel) * near;
    now->pressure += (s->pressure - now->pressure) * near;
    for (i = 0; i < p->n_lfo; i++) {
        float go = p->lfo[i].rate * dt;
        now->free_lfo[i] += go;
        now->free_lfo[i] -= (float)(int32_t)now->free_lfo[i];
        if (p->lfo[i].shape == MS_L_CHAOS)
            for (now->chaos_at[i] += 64.0f * go; now->chaos_at[i] >= 1.0f; now->chaos_at[i] -= 1.0f) {
                now->chaos_a[i] = now->chaos_b[i];
                now->chaos_b[i] = whirl(now->chaos[i]);
            }
    }
}

void ms_voices(msynth *s, uint32_t part, uint32_t frames)
{
    ms_now mine = s->now;        /* ms_end moves s->now itself, when both parts are done */
    uint32_t at, i, c;
    for (c = 0; c < (s->p->stereo ? 2u : 1u); c++)
        for (i = 0; i < 2 * frames; i++)
            s->over[part][c][i] = 0.0f;
    if (!s->part_of[part])
        return;
    mine.rng ^= part * 0x5A5A5A5Au;                  /* not the same noise on both cores */
    for (at = 0; at < frames; at += MS_CHUNK) {
        uint32_t n = frames - at < MS_CHUNK ? frames - at : MS_CHUNK;
        float *out[2] = {s->over[part][0] + 2 * at, s->over[part][1] + 2 * at};
        for (i = 0; i < MS_VOICES; i++)
            if (s->part_of[part] >> i & 1u && s->v[i].env[0].stage != IDLE)
                voice_render(s, &mine, &s->v[i], out, 2 * n);
        move(s, &mine, n);
    }
}

void ms_end(msynth *s, float *lr, uint32_t frames)
{
    uint32_t i, j, f, c, channels = s->p->stereo ? 2 : 1;
    for (i = 0; i < frames; i += MS_CHUNK)
        move(s, &s->now, frames - i < MS_CHUNK ? frames - i : MS_CHUNK);
    random_(&s->now.rng);
    for (c = 0; c < channels; c++) {
        float *h = s->hist[c], gain = s->p->gain;
        for (j = 0; j < 2 * frames; j++)
            h[62 + j] = s->over[0][c][j] + s->over[1][c][j];
        for (f = 0; f < frames; f++) {
            const float *a = h + 2 * f + 1, *b = a + 62;
            float y = a[31] * HALF_MID;
            for (i = 0; i < 16; i++)
                y += HALF[i] * (a[2 * i] + b[-2 * (int32_t)i]);
            lr[2 * f + c] = y * gain;
        }
        for (j = 0; j < 62; j++)
            h[j] = h[j + 2 * frames];
    }
    if (channels == 1)
        for (f = 0; f < frames; f++)
            lr[2 * f + 1] = lr[2 * f];
}

void ms_render(msynth *s, float *lr, uint32_t frames)
{
    while (frames) {
        uint32_t n = frames < MS_BLOCK ? frames : MS_BLOCK;
        ms_begin(s);
        ms_voices(s, 0, n);
        ms_voices(s, 1, n);
        ms_end(s, lr, n);
        lr += 2 * n;
        frames -= n;
    }
}
