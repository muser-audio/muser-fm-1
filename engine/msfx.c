#include "msmath.h"
#include "msfx.h"

#define SR 44100.0f
#define RUN 64u                  /* samples at a time: fewer than the shortest line, so a run never reads what it writes */

/* the reverb: two all-pass diffusers a side, then eight lines feeding each other (Householder) */
static const uint16_t LINE[8] = {1009, 1193, 1381, 1543, 1777, 1951, 2203, 2411}, DIFFUSER[4] = {241, 83, 263, 97};
#define DIFFUSE 0.6f

static void clear(msfx *s, uint32_t i)
{
    uint32_t k, j;
    for (k = 0; k < 12; k++)
        for (j = 0; j < s->st[i].line[k].len; j++)
            s->st[i].line[k].at0[j] = 0.0f;
    for (k = 0; k < 8; k++)
        s->st[i].low[k] = 0.0f;
}
void msfx_clear(msfx *s)
{
    uint32_t i;
    for (i = 0; i < s->n; i++)
        clear(s, i);
}

static void delay_length(msfx *s, uint32_t i)
{
    uint32_t k, j, len = (uint32_t)(s->fx[i].time * SR) + 1u;
    len = len < s->room ? len : s->room;
    for (k = 0; k < 2; k++) {
        ms_line *l = &s->st[i].line[k];
        for (j = l->len; j < len; j++)
            l->at0[j] = 0.0f;
        l->len = len;
        l->at = l->at < len ? l->at : 0u;
    }
}
static void reverb_gain(msfx *s, uint32_t i)         /* down by 60 dB in the decay time */
{
    uint32_t k;
    for (k = 0; k < 8; k++)
        s->st[i].gain[k] = exp2_(-9.96578428f * (float)s->st[i].line[k].len / (SR * s->fx[i].decay));
}
void msfx_retune(msfx *s)
{
    uint32_t i;
    for (i = 0; i < s->n; i++)
        if (s->fx[i].type == MS_X_DELAY)
            delay_length(s, i);
        else if (s->fx[i].type == MS_X_REVERB)
            reverb_gain(s, i);
}

void msfx_init(msfx *s, const ms_fx *fx, uint32_t n)
{
    float *ram = s->ram;
    uint32_t i, k, delays = 0;
    s->fx = fx;
    s->n = n;
    for (i = 0; i < n; i++) {
        const ms_fx *f = &fx[i];
        s->mix[i] = s->st[i].now = f->mix;
        s->st[i].phase = s->st[i].stale = 0.0f;
        delays += f->type == MS_X_DELAY;
        for (k = 0; k < 12; k++) {
            ms_line *l = &s->st[i].line[k];
            l->at = l->len = 0;
            if (f->type == MS_X_REVERB)
                l->len = (uint32_t)(k < 8 ? (float)LINE[k] * (SR / 48000.0f) * (0.4f + 1.2f * f->size) + 0.5f
                                          : (float)DIFFUSER[k - 8] * (SR / 48000.0f) + 0.5f);
            else if (k < 2 && f->type == MS_X_CHORUS)
                l->len = MS_CHORUS_LEN;
            if (l->len > (uint32_t)(s->ram + MS_FX_RAM - ram)) {       /* (the converter has checked) */
                s->n = i;
                return;
            }
            l->at0 = ram;
            ram += l->len;
        }
        if (f->type == MS_X_REVERB)
            reverb_gain(s, i);
        clear(s, i);
    }
    s->room = delays ? (uint32_t)(s->ram + MS_FX_RAM - ram) / (2u * delays) : 0u;          /* the delays share what is left */
    for (i = 0; i < n; i++)
        if (fx[i].type == MS_X_DELAY) {
            for (k = 0; k < 2; k++, ram += s->room)
                s->st[i].line[k].at0 = ram;
            delay_length(s, i);
        }
}

static void delay(const ms_fx *f, ms_line *line, float *low, float *lr, uint32_t n, float mix, float step)
{
    float *l0 = line[0].at0, *l1 = line[1].at0, d = f->time * SR, frac = d - (float)(uint32_t)d, p = f->ping_pong, q = 1.0f - p,
          a = f->tone >= 19000.0f ? 1.0f : 1.0f - exp2_(-9.06472028f * f->tone / SR), low0 = low[0], low1 = low[1], fb = f->feedback;
    uint32_t j, at = line[0].at, len = line[0].len;
    if (d > (float)(len - 1u))   /* longer than there is room for */
        frac = 0.0f;
    for (j = 0; j < n; j++) {    /* a line is one longer than the whole delay: the next slot holds it, this one a sample older */
        uint32_t next = at + 1u < len ? at + 1u : 0u;
        float l = lr[2 * j], r = lr[2 * j + 1], dl = l0[next] + (l0[at] - l0[next]) * frac, dr = l1[next] + (l1[at] - l1[next]) * frac;
        low0 += a * (q * l + p * 0.5f * (l + r) + fb * (q * dl + p * dr) - low0);
        low1 += a * (q * r + fb * (q * dr + p * dl) - low1);
        l0[at] = low0;
        l1[at] = low1;
        at = next;
        mix += step;
        lr[2 * j] = l + (dl - l) * mix;
        lr[2 * j + 1] = r + (dr - r) * mix;
    }
    line[0].at = at;
    low[0] = low0;
    low[1] = low1;
}

static void reverb(const ms_fx *f, ms_line *line, float *low, const float *gain, float *lr, uint32_t n, float mix, float step)
{
    float in[2][RUN], back[8][RUN], total[RUN], wet[2][RUN], pole = 0.75f * f->damping;
    uint32_t j, k;
    for (k = 0; k < 2; k++)
        for (j = 0; j < n; j++)
            in[k][j] = lr[2 * j + k];
    for (k = 0; k < 4; k++) {
        float *d = line[8 + k].at0 + line[8 + k].at, *x = in[k / 2];
        for (j = 0; j < n; j++) {
            float y = d[j] - DIFFUSE * x[j];
            d[j] = x[j] + DIFFUSE * y;
            x[j] = y;
        }
    }
    for (j = 0; j < n; j++)
        total[j] = wet[0][j] = wet[1][j] = 0.0f;
    for (k = 0; k < 8; k++) {
        const float *d = line[k].at0 + line[k].at;
        float z = low[k], g = gain[k], left = k & 2u ? -1.0f : 1.0f, right = k & 1u ? -1.0f : 1.0f;
        for (j = 0; j < n; j++) {
            float x = d[j];
            z = x + pole * (z - x);
            back[k][j] = z * g;
            total[j] += z * g;
            wet[0][j] += left * x;
            wet[1][j] += right * x;
        }
        low[k] = z;
    }
    for (k = 0; k < 8; k++) {
        float *d = line[k].at0 + line[k].at;
        const float *x = in[k & 1u], *b = back[k];
        for (j = 0; j < n; j++)
            d[j] = x[j] + b[j] - 0.25f * total[j];
    }
    for (j = 0; j < n; j++) {
        float dry = f->send ? 1.0f : 1.0f - (mix + step);
        mix += step;
        lr[2 * j] = lr[2 * j] * dry + wet[0][j] * mix * 0.35f;
        lr[2 * j + 1] = lr[2 * j + 1] * dry + wet[1][j] * mix * 0.35f;
    }
    for (k = 0; k < 12; k++)
        if ((line[k].at += n) == line[k].len)
            line[k].at = 0;
}

static float turn(float x) { return sin_(x - (float)(int32_t)x); }
static void chorus(const ms_fx *f, ms_line *line, float *phase, float *lr, uint32_t n, float mix, float step)
{
    static const float PLACE[8] = {0.0f, 0.5f, 0.25f, 0.75f, 0.125f, 0.625f, 0.375f, 0.875f};
    const uint32_t mask = MS_CHORUS_LEN - 1u;
    float wet[2][RUN], go = f->rate / SR * (float)n, each = 1.0f / (float)f->voices;
    uint32_t c, j, v, at = line[0].at;
    for (c = 0; c < 2; c++) {
        float *d = line[c].at0;
        for (j = 0; j < n; j++) {                    /* written first: a voice never reads closer than 2 samples back */
            d[(at + j) & mask] = lr[2 * j + c];
            wet[c][j] = 0.0f;
        }
        for (v = 0; v < f->voices; v++) {            /* the sweep is a straight line within a run */
            float from = *phase + PLACE[v] + f->spread * 0.5f * (float)c, y = f->centre + f->depth * turn(from),
                  slope = (f->centre + f->depth * turn(from + go) - y) / (float)n;
            for (j = 0; j < n; j++, y += slope) {
                float back = y > 2.0f ? y : 2.0f, t, w, x0, x1, x2, x3;
                uint32_t whole = (uint32_t)back, i = at + j - whole;
                t = back - (float)whole;             /* between x1, whole samples back, and x2, one more */
                x0 = d[(i + 1u) & mask];
                x1 = d[i & mask];
                x2 = d[(i - 1u) & mask];
                x3 = d[(i - 2u) & mask];
                w = x1 + t * (x2 - x0 * (1.0f / 3.0f) - x1 * 0.5f - x3 * (1.0f / 6.0f)
                              + t * (0.5f * (x0 + x2) - x1 + t * ((x3 - x0) * (1.0f / 6.0f) + 0.5f * (x1 - x2))));
                wet[c][j] += w;
            }
        }
    }
    for (j = 0; j < n; j++) {
        mix += step;
        for (c = 0; c < 2; c++)
            lr[2 * j + c] += (wet[c][j] * each - lr[2 * j + c]) * mix;
    }
    *phase += go;
    *phase -= (float)(int32_t)*phase;
    line[0].at = (at + n) & mask;
}

void msfx_render(msfx *s, float *lr, uint32_t frames)
{
    uint32_t i, k, at, n;
    for (i = 0; i < s->n; i++) {
        const ms_fx *f = &s->fx[i];
        float want = s->mix[i], mix = s->st[i].now, step = (want - mix) / (float)frames;
        ms_line *line = s->st[i].line;
        if (want <= 0.0f && mix <= 0.0f) {           /* off: costs nothing; its old tail must not come back later */
            s->st[i].stale = 1.0f;
            continue;
        }
        if (s->st[i].stale > 0.0f) {
            s->st[i].stale = 0.0f;
            clear(s, i);
        }
        for (at = 0; at < frames; at += n, mix += step * (float)n) {
            n = frames - at < RUN ? frames - at : RUN;
            if (f->type == MS_X_REVERB)              /* up to where the first line wraps */
                for (k = 0; k < 12; k++)
                    if (n > line[k].len - line[k].at)
                        n = line[k].len - line[k].at;
            if (f->type == MS_X_DELAY)
                delay(f, line, s->st[i].low, lr + 2 * at, n, mix, step);
            else if (f->type == MS_X_REVERB)
                reverb(f, line, s->st[i].low, s->st[i].gain, lr + 2 * at, n, mix, step);
            else
                chorus(f, line, &s->st[i].phase, lr + 2 * at, n, mix, step);
        }
        s->st[i].now = want;
    }
}
