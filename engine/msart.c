#include "msmath.h"
#include "msart.h"

#define W ART_SIZE
#define LEN(a) (sizeof(a) / sizeof *(a))

static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

static uint32_t hash(uint32_t x)
{
    x = (x ^ x >> 16) * 0x45D9F3Bu;
    x = (x ^ x >> 16) * 0x45D9F3Bu;
    return x ^ x >> 16;
}
static float unit(uint32_t x) { return (float)(hash(x) & 0xFFFFu) * (1.0f / 65536.0f); }     /* always the same for an x */
static float dice(ms_scene *s)
{
    s->rng ^= s->rng << 13;
    s->rng ^= s->rng >> 17;
    s->rng ^= s->rng << 5;
    return (float)(s->rng >> 16) * (1.0f / 65536.0f);
}
static float wave(float turns) { return sin_(turns - (float)((int32_t)turns - (turns < 0.0f))); }
static int32_t down(float x) { return (int32_t)x - (x < 0.0f && (float)(int32_t)x != x); }

/* ---- drawing ---- */
static void dot(uint8_t *fb, int32_t x, int32_t y, uint32_t c)
{
    if ((uint32_t)x < W && (uint32_t)y < W)
        fb[y * W + x] = (uint8_t)c;
}
static void row(uint8_t *fb, int32_t x0, int32_t x1, int32_t y, uint32_t c)          /* x0 .. x1 - 1 */
{
    if ((uint32_t)y >= W)
        return;
    for (x0 = x0 < 0 ? 0 : x0, x1 = x1 > W ? W : x1; x0 < x1; x0++)
        fb[y * W + x0] = (uint8_t)c;
}
/* rows y0 .. y1 - 1 from colour c to c + n - 1, one melting into the next */
static void ramp(uint8_t *fb, int32_t y0, int32_t y1, uint32_t c, int32_t n)
{
    int32_t y, x, all = y1 - y0 > 1 ? y1 - y0 - 1 : 1;
    for (y = y0 < 0 ? 0 : y0; y < y1 && y < W; y++) {
        uint32_t at = (uint32_t)((y - y0) * (n - 1) * 16 / all), four = 0, *to = (uint32_t *)(void *)(fb + y * W);
        for (x = 0; x < 4; x++)
            four |= (c + (at >> 4) + ((at & 15u) > BAYER[y & 3][x])) << (8 * x);
        for (x = 0; x < W / 4; x++)
            to[x] = four;
    }
}
static float half_width(float r, float d)         /* of a circle, d from its middle; 0: not there. A root by three steps of Newton: enough for a pixel */
{
    float wide = r * r - d * d, q = r * 0.7f;
    if (wide <= 0.0f || r <= 0.0f)
        return 0.0f;
    q = 0.5f * (q + wide / q), q = 0.5f * (q + wide / q);
    return 0.5f * (q + wide / q);
}
static void dither(uint8_t *fb, int32_t x0, int32_t x1, int32_t y, uint32_t c, int32_t level)          /* as row(); level: 16 solid */
{
    if (level >= 16) {
        row(fb, x0, x1, y, c);
        return;
    }
    if ((uint32_t)y >= W)
        return;
    for (x0 = x0 < 0 ? 0 : x0, x1 = x1 > W ? W : x1; x0 < x1; x0++)
        if (BAYER[y & 3][x0 & 3] < level)
            fb[y * W + x0] = (uint8_t)c;
}
static void disc(uint8_t *fb, float cx, float cy, float r, uint32_t c, int32_t level, int32_t below)     /* level: 16 solid; not from row `below` on */
{
    int32_t y;
    for (y = down(cy - r); y <= down(cy + r) && y < below; y++) {
        float wide = half_width(r, (float)y + 0.5f - cy);
        if (wide > 0.0f)
            dither(fb, down(cx - wide + 0.5f), down(cx + wide + 0.5f), y, c, level);
    }
}
static void ring(uint8_t *fb, float cx, float cy, float rx, float ry, uint32_t c, int32_t from)           /* only rows from `from` on */
{
    int32_t i, n = 8 + (int32_t)(rx * 4.0f);
    for (i = 0; i < n; i++) {
        float a = (float)i / (float)n;
        int32_t y = down(cy + ry * sin_(a));
        if (y >= from)
            dot(fb, down(cx + rx * wave(a + 0.25f)), y, c);
    }
}
/* frame `frame` of sprite i with its middle at cx, cy; level: 16 solid, less lets through what is behind; flip 1: upside down, 2: mirrored */
static void sprite(uint8_t *fb, const ms_art *a, uint32_t i, int32_t frame, float cx, float cy, int32_t level, uint32_t flip)
{
    const art_sprite *s = &a->sprite[i];
    int32_t x, y, x0, y0, wide = (s->w + 1) / 2;
    const uint8_t *from;
    if (i >= a->n_sprites || level <= 0)
        return;
    frame = frame < 0 ? 0 : frame >= s->frames ? s->frames - 1 : frame;
    from = (const uint8_t *)a + s->at;
    if (s->runs) {                           /* past the frames before this one, then run by run */
        int32_t skip = frame * s->w * s->h, left;
        while (skip >= (*from >> 4) + 1)
            skip -= (*from++ >> 4) + 1;
        left = (*from >> 4) + 1 - skip;
        x0 = down(cx + 0.5f) - s->w / 2;
        y0 = down(cy + 0.5f) - s->h / 2;
        for (y = 0; y < s->h; y++) {
            int32_t ty = y0 + (flip & 1u ? s->h - 1 - y : y);
            for (x = 0; x < s->w; x++) {
                uint32_t c = *from & 15u;
                int32_t tx = x0 + (flip & 2u ? s->w - 1 - x : x);
                if (c && (uint32_t)tx < W && (uint32_t)ty < W && BAYER[ty & 3][tx & 3] < level)
                    fb[ty * W + tx] = (uint8_t)c;
                if (!--left && (y < s->h - 1 || x < s->w - 1))
                    left = (*++from >> 4) + 1;
            }
        }
        return;
    }
    from += frame * wide * s->h;
    x0 = down(cx + 0.5f) - s->w / 2;
    y0 = down(cy + 0.5f) - s->h / 2;
    for (y = 0; y < s->h; y++) {
        int32_t ty = y0 + (flip & 1u ? s->h - 1 - y : y);
        if ((uint32_t)ty >= W)
            continue;
        for (x = 0; x < s->w; x++) {
            uint32_t c = from[y * wide + x / 2] >> (x & 1 ? 4 : 0) & 15u;
            int32_t tx = x0 + (flip & 2u ? s->w - 1 - x : x);
            if (c && (uint32_t)tx < W && BAYER[ty & 3][tx & 3] < level)
                fb[ty * W + tx] = (uint8_t)c;
        }
    }
}
static void stars(uint8_t *fb, const ms_scene *s, float many, int32_t below)
{
    uint32_t i, n = (uint32_t)(many * (60.0f / 255.0f));
    for (i = 0; i < n; i++) {
        int32_t x = (int32_t)(unit(i * 3u + 1u) * W), y = (int32_t)(unit(i * 3u + 2u) * (float)below);
        float shine = wave(s->t * (0.1f + 0.25f * unit(i)) + unit(i * 7u));
        if (shine < -0.55f)
            continue;
        dot(fb, x, y, shine > 0.3f ? 15 : 4);
        if (shine > 0.9f && !(i & 3u)) {
            dot(fb, x - 1, y, 4), dot(fb, x + 1, y, 4);
            dot(fb, x, y - 1, 4), dot(fb, x, y + 1, 4);
        }
    }
}
static float hill(float x, float seed) { return 0.5f + 0.25f * wave(x * 0.011f + seed) + 0.15f * wave(x * 0.027f + seed * 3.1f) + 0.1f * wave(x * 0.061f + seed * 5.3f); }

/* ---- what happens ---- */
static float place(const ms_scene *s, uint32_t key)      /* where a note is: low left, high right, what is played now about the middle */
{
    return clampf(60.0f + ((float)key - s->middle) * 2.8f, 10.0f, 110.0f);
}
static art_dot *throw_dot(ms_scene *s, float x, float y, float vx, float vy, float life)
{
    art_dot *d = &s->dot[s->next_dot++ % LEN(s->dot)];
    d->x = x, d->y = y, d->vx = vx, d->vy = vy, d->life = life;
    d->age = 0.0f, d->kind = 0, d->on = 1;
    d->seed = (uint8_t)(dice(s) * 255.0f);
    return d;
}
static void throw_ring(ms_scene *s, float x, float y, float size)
{
    art_thing *r = &s->ring[s->next_ring++ % LEN(s->ring)];
    r->x = x, r->y = y, r->size = size;
    r->age = 0.0f, r->on = 1;
}
static art_thing *new_thing(ms_scene *s, uint32_t key)       /* a free one, or the oldest */
{
    art_thing *t = s->thing, *k;
    for (k = s->thing; k < s->thing + LEN(s->thing); k++) {
        if (!k->on) {
            t = k;
            break;
        }
        if (k->age > t->age)
            t = k;
    }
    t->key = (uint8_t)key, t->seed = (uint8_t)(dice(s) * 255.0f);
    t->age = t->level = 0.0f;
    t->on = 1;
    return t;
}
static int is_held(const art_in *in, uint32_t key)
{
    uint32_t i;
    for (i = 0; i < ART_VOICES; i++)
        if (in->v[i].held && in->v[i].key == key)
            return 1;
    return 0;
}

/* ---- water: a low sun over the sea; a note floats on it, or falls in ---- */
static void water_note(ms_scene *s, uint32_t key, float far)
{
    float h = s->p[W_HORIZON] * (W / 256.0f), x = place(s, key) + 10.0f * (dice(s) - 0.5f), y = h + (0.16f + 0.72f * far) * (W - h);
    art_thing *t = new_thing(s, key);
    t->x = x, t->y = y, t->size = far;
    t->kind = s->p[W_FALL] >= 128.0f;
    t->held = t->kind ? -12.0f - 20.0f * dice(s) : 0.0f;     /* falling: how high it is */
    if (!t->kind)
        throw_ring(s, x, y + 2.0f, 0.5f + far);
}
static void water(ms_scene *s, uint8_t *fb, float dt, const art_in *in)
{
    const float *p = s->p, h = p[W_HORIZON] * (W / 256.0f), deep = W - h;
    float sx = p[W_SUN_X] * (W / 256.0f), sy = h + 20.0f - p[W_SUN_Y] * (W / 256.0f), r = p[W_SUN_SIZE] * (40.0f / 255.0f) * (1.0f + 0.08f * s->loud);
    float swell = p[W_SWELL] * (1.0f / 255.0f) * (0.6f + 1.6f * s->loud);
    int32_t top = (int32_t)h, x, y;
    uint32_t i;
    ramp(fb, 0, top, 0, 5);
    stars(fb, s, p[W_STARS], top - 8);
    if (r > 1.0f) {
        disc(fb, sx, sy, r + 5.0f + 3.0f * s->loud, 10, 5, top);
        disc(fb, sx, sy, r, 11, 16, top);
        disc(fb, sx - r * 0.12f, sy - r * 0.15f, r * 0.72f, 12, 9, top);
    }
    if (p[W_HILLS] > 0.0f)
        for (x = 0; x < W; x++)
            for (y = top - (int32_t)(p[W_HILLS] * (30.0f / 255.0f) * hill((float)x, 0.37f)); y < top; y++)
                dot(fb, x, y, 8);
    ramp(fb, top, W, 5, 3);
    for (y = top + 1; y < W && r > 1.0f; y++) {              /* the sun's way over the water */
        float d = ((float)y - h) / deep, jag = unit((uint32_t)y * 31u + (uint32_t)(int32_t)(s->t * 5.0f + (float)(y & 3)));
        float half = r * (0.3f + 0.75f * d) * (0.45f + 0.75f * jag), mid = sx + wave((float)y * 0.045f - s->t * 0.35f) * (1.0f + 7.0f * d) * (0.3f + swell);
        if (jag > 0.2f + 0.35f * d)
            row(fb, down(mid - half), down(mid + half), y, (y & 1) ? 11 : 10);
    }
    for (i = 0; i < (uint32_t)(p[W_GLINTS] * (70.0f / 255.0f)); i++) {
        float d = unit(i * 5u), at = unit(i * 5u + 1u) * 150.0f + s->t * (p[W_DRIFT] * 0.06f) * (0.3f + d), shine = wave(s->t * (0.12f + 0.2f * unit(i * 5u + 2u)) + unit(i * 5u + 3u));
        int32_t gx = (int32_t)at % 150 - 15, gy = top + 2 + (int32_t)(d * d * (deep - 3.0f) + wave(s->t * 0.3f + d * 2.0f) * 2.0f * swell);
        if (shine > 0.1f)
            row(fb, gx, gx + 1 + (int32_t)((2.0f + 7.0f * d) * shine), gy, 9);
    }
    for (i = 0; i < LEN(s->ring); i++) {
        art_thing *q = &s->ring[i];
        float k, grow;
        if (!q->on)
            continue;
        q->age += dt;
        if (q->age > 2.2f)
            q->on = 0;
        for (k = 0.0f; k < 2.5f; k += 1.0f)
            if ((grow = q->age - k * 0.28f) > 0.0f && grow < 1.5f)
                ring(fb, q->x, q->y, 1.0f + grow * 24.0f * q->size, (0.5f + grow * 8.0f * q->size), grow < 0.35f ? 15 : grow < 0.9f ? 12 : 9, top + 1);
    }
    for (i = 0; i < LEN(s->thing); i++) {
        art_thing *q = &s->thing[i];
        int on = q->on && is_held(in, q->key);
        float bob = wave(s->t * 0.4f + (float)q->seed * 0.01f) * (0.8f + 2.0f * swell);
        if (!q->on)
            continue;
        q->age += dt;
        if (q->kind) {                                       /* falling */
            q->held += dt * (110.0f + 130.0f * q->age);
            if (q->held < q->y) {
                sprite(fb, s->art, 0, 0, q->x, q->held, 16, 0);
                continue;
            }
            q->on = 0;
            throw_ring(s, q->x, q->y, 0.45f + 0.7f * q->size);
            for (x = 0; x < 5; x++)
                throw_dot(s, q->x, q->y, 30.0f * (dice(s) - 0.5f), -22.0f - 30.0f * dice(s), 0.55f);
            continue;
        }
        q->level = clampf(q->level + (on ? 3.0f : -0.7f) * dt, 0.0f, 1.0f);
        if (!on && q->level <= 0.0f)
            q->on = 0;
        q->held += dt;
        if (on && q->held > 1.1f && p[W_RINGS] > 0.0f) {     /* while it sounds the water around it does not rest */
            q->held = 0.0f;
            throw_ring(s, q->x, q->y + 2.0f, 0.4f + 0.5f * q->size);
        }
        x = s->art->n_sprites ? s->art->sprite[0].h : 0;
        y = (int32_t)(q->level * 16.0f);
        sprite(fb, s->art, 0, (int32_t)(s->t * 4.0f), q->x, q->y - (float)x * 0.5f + bob + 2.0f, y, 0);
        sprite(fb, s->art, 0, (int32_t)(s->t * 4.0f), q->x + wave(s->t * 0.5f) * 1.2f, q->y + (float)x * 0.5f - bob + 2.0f, y * 5 / 16, 1);
    }
    for (i = 0; i < LEN(s->dot); i++) {
        art_dot *d = &s->dot[i];
        if (!d->on)
            continue;
        d->age += dt;
        d->vy += 110.0f * dt;
        d->x += d->vx * dt, d->y += d->vy * dt;
        if (d->age > d->life)
            d->on = 0;
        dot(fb, down(d->x), down(d->y), 15);
    }
}

/* ---- growth: a note is a plant; what was played stands there for a while ---- */
static float ground(const ms_scene *s, float x) { return s->p[G_GROUND] * (W / 256.0f) + 9.0f * (1.0f - hill(x * 1.3f, 0.81f)); }
static void petals(ms_scene *s, float x, float y, uint32_t n)
{
    while (n--) {
        art_dot *d = throw_dot(s, x + 8.0f * (dice(s) - 0.5f), y + 6.0f * (dice(s) - 0.5f), 14.0f * (dice(s) - 0.4f), -6.0f + 9.0f * dice(s), 3.0f + 3.0f * dice(s));
        d->kind = (uint8_t)(10 + (int32_t)(dice(s) * 2.99f));
    }
}
static void grow_note(ms_scene *s, uint32_t key)
{
    art_thing *t;
    uint32_t i;
    for (i = 0; i < LEN(s->thing); i++)
        if (s->thing[i].on && s->thing[i].key == key && s->thing[i].held < s->p[G_STAY] * 0.1f) {
            s->thing[i].size = 1.0f;                         /* there already: it shakes */
            s->thing[i].held = 0.0f;
            s->thing[i].kind = 1;
            return;
        }
    t = new_thing(s, key);
    t->x = clampf(place(s, key) + 12.0f * (dice(s) - 0.5f), 7.0f, 113.0f);
    t->y = s->p[G_HEIGHT] * (80.0f / 255.0f) * (0.55f + 0.3f * dice(s) + 0.25f * ((float)key - 36.0f) / 60.0f);
    t->held = t->size = 0.0f;                                /* held: how long it has not been */
    t->kind = 0;
}
static void grow(ms_scene *s, uint8_t *fb, float dt, const art_in *in)
{
    const float *p = s->p, wind = p[G_SWAY] * (1.0f / 255.0f) * (0.5f + 2.2f * s->loud);
    uint32_t i, blooms = s->art->n_sprites > 1 ? s->art->n_sprites - 1u - (p[G_FLIERS] > 0.0f && s->art->n_sprites > 2) : 1u;     /* leaf last, then what flies */
    uint32_t leaf = s->art->n_sprites - 1u - (p[G_FLIERS] > 0.0f && s->art->n_sprites > 2);
    float r = p[G_SUN_SIZE] * (40.0f / 255.0f);
    int32_t x, y;
    ramp(fb, 0, (int32_t)(p[G_GROUND] * (W / 256.0f)) + 10, 0, 5);
    stars(fb, s, p[G_STARS], 70);
    if (r > 1.0f) {
        disc(fb, p[G_SUN_X] * (W / 256.0f), p[G_SUN_Y] * (W / 256.0f), r + 4.0f + 4.0f * s->loud, 4, 7, W);
        disc(fb, p[G_SUN_X] * (W / 256.0f), p[G_SUN_Y] * (W / 256.0f), r, 15, 16, W);
    }
    for (x = 0; x < W; x++) {
        int32_t far = (int32_t)(p[G_GROUND] * (W / 256.0f) - 13.0f * hill((float)x, 0.2f)), near = (int32_t)ground(s, (float)x);
        for (y = far < 0 ? 0 : far; y < near; y++)
            dot(fb, x, y, y - far < 2 ? 5 : 8);
    }
    for (i = 0; i < LEN(s->thing); i++) {
        art_thing *q = &s->thing[i];
        float g, left, tall, lean, base, tx = 0.0f, ty = 0.0f;
        int32_t n, k, stage, level;
        if (!q->on)
            continue;
        q->age += dt;
        q->held = is_held(in, q->key) ? 0.0f : q->held + dt;
        g = clampf(q->age * (0.25f + p[G_RISE] * (3.0f / 255.0f)), 0.0f, 1.0f);
        g = 1.0f - (1.0f - g) * (1.0f - g) * (1.0f - g);
        q->size *= 1.0f - 3.0f * dt;
        left = 1.0f - (q->held - p[G_STAY] * 0.1f) * (1.0f / 1.6f);          /* its time over: the petals fall, it goes back into the ground */
        if (left <= 0.0f) {
            q->on = 0;
            continue;
        }
        left = clampf(left, 0.0f, 1.0f);
        level = left < 0.25f ? (int32_t)(left * 64.0f) : 16;
        g *= left * (2.0f - left);
        tall = q->y * g;
        base = ground(s, q->x) + 2.0f;
        lean = ((float)q->seed - 128.0f) * 0.07f + wave(s->t * 0.3f + (float)q->seed * 0.02f) * 9.0f * wind + wave(s->t * 3.0f) * 4.0f * q->size;
        n = (int32_t)tall;
        for (k = 0; k <= n; k++) {
            float u = (float)k / (q->y + 1.0f);
            tx = q->x + lean * u * u, ty = base - (float)k;
            if (level >= 16 || BAYER[k & 3][q->seed & 3] < level) {
                dot(fb, down(tx), down(ty), 9);
                if (k * 3 < n)
                    dot(fb, down(tx) + 1, down(ty), 9);
            }
            if (s->art->n_sprites > 1 && p[G_LEAVES] > 0.0f && k > 6 && k < n - 6 && !((k + q->seed) % (26 - (int32_t)(p[G_LEAVES] * 0.07f))))
                sprite(fb, s->art, leaf, 0, tx + (((k + q->seed) / 9) & 1 ? 4.0f : -3.0f), ty, level, ((k + q->seed) / 9) & 1 ? 0u : 2u);
        }
        stage = left < 0.9f || g < 0.55f ? 0 : g < 0.85f ? 1 : 2 + (int32_t)(s->t * 3.0f + (float)q->seed) % 2;
        sprite(fb, s->art, q->key % blooms, stage, tx, ty - 1.5f * q->size, level, q->seed & 2u);
        if (left < 1.0f && left + dt * (1.0f / 1.6f) >= 1.0f)
            petals(s, tx, ty, 6);
        if (q->kind || (g > 0.85f && dice(s) < p[G_PETALS] * dt * (q->held > 0.0f ? 0.002f : 0.012f))) {
            petals(s, tx, ty, q->kind ? 5u : 1u);
            q->kind = 0;
        }
    }
    for (x = 0; x < W; x++) {
        int32_t near = (int32_t)ground(s, (float)x), up = (int32_t)(unit((uint32_t)x) * 5.0f);
        for (y = near; y < W; y++)
            dot(fb, x, y, y - near < 2 ? 7 : BAYER[y & 3][x & 3] * 2 < y - near ? 6 : 7);
        if (unit((uint32_t)x + 500u) > 0.45f)                /* grass */
            for (y = 0; y < up; y++)
                dot(fb, x + down(wave(s->t * 0.4f + (float)x * 0.02f) * wind * (float)y * 0.6f + 0.5f), near - 1 - y, y > 2 ? 9 : 7);
    }
    for (i = 0; i < LEN(s->dot); i++) {
        art_dot *d = &s->dot[i];
        if (!d->on)
            continue;
        d->age += dt;
        d->vy += (9.0f - d->vy) * dt;
        d->x += (d->vx + 14.0f * wave(d->age * 0.5f + (float)d->seed * 0.004f) + 20.0f * wind) * dt, d->y += d->vy * dt;
        if (d->age > d->life || d->y > 116.0f)
            d->on = 0;
        dot(fb, down(d->x), down(d->y), d->kind);
        dot(fb, down(d->x) + (wave(d->age) > 0.0f), down(d->y) + 1, d->kind);
    }
    if (s->art->n_sprites > 2)
        for (i = 0; i < (uint32_t)(p[G_FLIERS] * (5.0f / 255.0f)); i++) {
            float a = s->t * (0.045f + 0.012f * (float)i) + (float)i * 0.37f;
            sprite(fb, s->art, s->art->n_sprites - 1u, (int32_t)(s->t * 9.0f + (float)i) & 1, 60.0f + 52.0f * wave(a) + 6.0f * wave(a * 5.1f),
                   42.0f + 9.0f * (float)i + 15.0f * wave(a * 2.3f + 0.2f) + 4.0f * wave(s->t * 0.9f + (float)i * 0.3f), 16, wave(a + 0.25f) > 0.0f ? 0u : 2u);
        }
}

/* ---- sparks: a note throws things into the air ---- */
static void spark_note(ms_scene *s, uint32_t key, uint32_t n)
{
    const float *p = s->p;
    while (n--) {
        float x = place(s, key) + 6.0f * (dice(s) - 0.5f), y = p[S_FROM_Y] * (W / 256.0f), v = p[S_SPEED] * (120.0f / 255.0f) * (0.5f + 0.7f * dice(s)), a = (dice(s) - 0.5f) * p[S_SPREAD] * (1.0f / 255.0f);
        art_dot *d = throw_dot(s, x, y, v * wave(a), (p[S_FROM_Y] < 64.0f ? v : -v) * wave(a + 0.25f), (0.3f + p[S_LIFE] * (6.0f / 255.0f)) * (0.6f + 0.6f * dice(s)));
        uint32_t sprites = s->art->n_sprites;
        d->kind = (uint8_t)(sprites ? key % (sprites > 1 ? sprites - 1u : 1u) : 0u);          /* the last of several is the one in the middle */
    }
}
/* the last sprite, in the middle. turns: its frames go round; else they open with the sound, first to last, like a mouth */
static void hero(ms_scene *s, uint8_t *fb, float dt, const art_in *in, float x, float y, int turns)
{
    const art_sprite *h = &s->art->sprite[s->art->n_sprites - 1u];
    float n = (float)h->frames, open;
    if (!s->art->n_sprites)
        return;
    s->turn += dt * (2.0f + 6.0f * s->loud);
    if (s->turn > 5040.0f)
        s->turn -= 5040.0f;
    s->now += (in->loud - s->now) * clampf((in->loud > s->now ? 45.0f : 14.0f) * dt, 0.0f, 1.0f);
    s->most = s->now > s->most ? s->now : s->most + (0.05f - s->most) * 0.15f * dt;
    open = (0.35f * s->now / (s->most > 0.05f ? s->most : 0.05f) + 0.75f * s->bite) * n;       /* wide with a note, then nearly to, for as long as it sounds */
    if (open > s->mouth + 1.25f || open < s->mouth - 0.25f)              /* not to and fro at an edge */
        s->mouth = (float)(int32_t)clampf(open, s->mouth > 1.0f ? s->mouth - 1.0f : 0.0f, s->mouth + 1.0f < n - 1.0f ? s->mouth + 1.0f : n - 1.0f);
    sprite(fb, s->art, s->art->n_sprites - 1u, turns ? (int32_t)s->turn % h->frames : (int32_t)s->mouth, x, y, 16, 0);
}
/* what was thrown: pull down, drag 0..1 kept, swirl to the sides, trail 0..255, bouncing at bottom */
static void fly(ms_scene *s, uint8_t *fb, float dt, float pull, float drag, float swirl, float trail, float bottom)
{
    uint32_t i;
    for (i = 0; i < LEN(s->dot); i++) {
        art_dot *d = &s->dot[i];
        float left, turn;
        if (!d->on)
            continue;
        d->age += dt;
        left = 1.0f - d->age / d->life;
        if (left <= 0.0f) {
            d->on = 0;
            continue;
        }
        d->vy += pull * dt;
        d->vx *= drag, d->vy *= drag;
        turn = wave(d->age * (0.3f + 0.002f * (float)d->seed) + (float)d->seed * 0.004f) * swirl;
        d->x += (d->vx + turn) * dt, d->y += d->vy * dt;
        if (d->y > bottom - 2.0f && d->vy > 0.0f)
            d->y = bottom - 2.0f, d->vy *= -0.55f, d->vx *= 0.7f;
        if (trail > 0.0f) {
            float k;
            for (k = 1.0f; k < 2.0f + trail * (6.0f / 255.0f); k += 1.0f)
                dot(fb, down(d->x - (d->vx + turn) * 0.022f * k), down(d->y - d->vy * 0.022f * k), k < 3.0f ? 11 : 10);
        }
        if (s->art->n_sprites)
            sprite(fb, s->art, d->kind, (int32_t)((1.0f - left) * (float)s->art->sprite[d->kind].frames), d->x, d->y, left < 0.25f ? (int32_t)(left * 64.0f) : 16, d->seed & 2u);
        else
            dot(fb, down(d->x), down(d->y), left > 0.6f ? 15 : left > 0.3f ? 12 : 11);
    }
}
static void spark(ms_scene *s, uint8_t *fb, float dt, const art_in *in)
{
    const float *p = s->p, pull = (p[S_GRAVITY] - 128.0f) * 1.2f, drag = clampf(1.0f - p[S_DRAG] * (4.0f / 255.0f) * dt, 0.0f, 1.0f), bottom = p[S_FLOOR] > 0.0f ? p[S_FLOOR] * (W / 256.0f) : 200.0f;
    uint32_t i, one = s->art->n_sprites > 1;
    int32_t y;
    ramp(fb, 0, W, 0, 5);
    stars(fb, s, p[S_STARS], W);
    if (p[S_GLOW] > 0.0f) {
        float r = p[S_GLOW] * (50.0f / 255.0f) * (0.55f + 0.75f * s->loud), cy = one ? 62.0f : 60.0f;
        disc(fb, 60.0f, cy, r * 1.5f, 8, 4, W);
        disc(fb, 60.0f, cy, r, 8, 9, W);
        disc(fb, 60.0f, cy, r * 0.55f, 9, 7, W);
    }
    if (p[S_FLOOR] > 0.0f)
        for (y = (int32_t)bottom; y < W; y++)
            row(fb, 0, W, y, y - (int32_t)bottom < 2 ? 5 : y - (int32_t)bottom < 8 ? 6 : 7);
    if (one && p[S_FLOOR] > 0.0f)                           /* on the floor: what flies is in front of it; in the air: behind */
        hero(s, fb, dt, in, 60.0f, bottom - (float)s->art->sprite[s->art->n_sprites - 1u].h * 0.5f + 2.0f, 1);
    for (i = 0; i < ART_VOICES; i++) {
        s->owed[i] = in->v[i].held ? s->owed[i] + dt * p[S_RATE] * (30.0f / 255.0f) : 0.0f;
        for (; s->owed[i] >= 1.0f; s->owed[i] -= 1.0f)
            spark_note(s, in->v[i].key, 1);
    }
    fly(s, fb, dt, pull, drag, p[S_SWIRL] * (60.0f / 255.0f), p[S_TRAIL], bottom);
    if (one && p[S_FLOOR] <= 0.0f)
        hero(s, fb, dt, in, 60.0f, 60.0f + 2.0f * wave(s->t * 0.25f), 0);
}

/* ---- the road: a grid runs towards us under a sliced sun; a note comes along it ---- */
static void road_note(ms_scene *s, uint32_t key)
{
    art_thing *t = new_thing(s, key);
    t->x = (place(s, key) - 60.0f) * 1.6f;
    t->x += t->x < 0.0f ? -22.0f : 22.0f;                    /* beside the one who drives */
    if (s->art->n_sprites && s->art->sprite[0].w > 24)       /* a wide one stands across it */
        t->x = 0.0f;
    t->level = 8.0f;                                         /* how far off */
}
static void road(ms_scene *s, uint8_t *fb, float dt, const art_in *in)
{
    const float *p = s->p, h = p[R_HORIZON] * (W / 256.0f), deep = W - h, r = p[R_SUN_SIZE] * (45.0f / 255.0f), go = dt * p[R_SPEED] * (9.0f / 255.0f) * (0.5f + 1.2f * s->loud), lines = 0.6f + p[R_LINES] * (3.0f / 255.0f);
    uint32_t i, k, one = s->art->n_sprites > 1;
    int32_t top = (int32_t)h, x, y, last = 0;
    s->way += go;
    if (s->way > 1000.0f)
        s->way -= 1000.0f;
    for (i = 0; i < ART_VOICES; i++) {                       /* a long note sends more */
        s->owed[i] = in->v[i].held ? s->owed[i] + dt : 0.0f;
        if (s->owed[i] > 0.9f) {
            s->owed[i] = 0.0f;
            road_note(s, in->v[i].key);
        }
    }
    ramp(fb, 0, top, 0, 5);
    stars(fb, s, p[R_STARS], top);
    if (r > 1.0f)
        disc(fb, 60.0f, h - r * 0.55f, r + 4.0f + 5.0f * s->loud, 10, 5, top);
    for (y = down(h - r * 1.55f); y < top && r > 1.0f; y++) {
        float at = ((float)y + 0.5f - (h - r * 1.55f)) / (1.55f * r), wide = half_width(r, (float)y + 0.5f - (h - r * 0.55f));
        if (at < 0.4f || p[R_SLICES] < 1.0f || (y * 4 + (int32_t)(s->t * 6.0f)) % 24 >= (int32_t)(at * p[R_SLICES] * (16.0f / 255.0f)))
            row(fb, down(60.5f - wide), down(60.5f + wide), y, at < 0.35f ? 12 : at < 0.5f ? ((y & 1) ? 12 : 11) : at < 0.75f ? 11 : 10);
    }
    for (x = 0; x < W && p[R_HILLS] > 0.0f; x++)
        for (y = top - (int32_t)(p[R_HILLS] * (34.0f / 255.0f) * hill((float)x * 1.7f, 0.61f) * (0.35f + (x < 60 ? 60.0f - (float)x : (float)x - 60.0f) * 0.016f)); y < top; y++)
            dot(fb, x, y, 8);
    ramp(fb, top, W, 6, 2);
    for (y = top; y < W; y++) {                              /* the lines across: where one lies between this row and the next */
        int32_t n = (int32_t)(lines * 8.0f / (((float)(y - top) + 0.7f) / deep * 4.0f) + s->way);
        if (y > top && n != last && (float)((y - top) * (y - top)) > lines * 4.0f * deep)          /* not where they would lie on one another */
            row(fb, 0, W, y, y - top < 24 ? 5 : 9);
        last = n;
        for (x = -12; x <= 12 && p[R_LANES] > 0.0f && y - top > 5; x++)
            dot(fb, down(60.5f + (float)x * (1.5f + (float)(y - top) / deep * p[R_LANES] * (60.0f / 255.0f)) - s->lean * 0.1f), y, y - top < 24 ? 5 : 9);
    }
    row(fb, 0, W, top, 15);
    for (k = 0; k < 2u; k++)                                 /* far ones first */
        for (i = 0; i < LEN(s->thing); i++) {
            art_thing *q = &s->thing[i];
            float d;
            if (!q->on || (q->level > 3.0f) == k)
                continue;
            if (!k || q->level <= 3.0f)
                q->level -= (go * 1.1f + dt * 2.5f) * (k ? 0.6f : 1.0f);
            if (q->level < 0.9f) {
                q->on = 0;
                continue;
            }
            d = 1.0f / q->level;
            if (s->art->n_sprites) {
                const art_sprite *o = &s->art->sprite[0];
                int32_t f = (int32_t)((float)o->frames * (d * 1.3f));
                sprite(fb, s->art, 0, f, 60.0f + q->x * d * 1.3f, h + deep * d * 0.9f - (float)o->h * 0.5f, 16, q->x < 0.0f ? 2u : 0u);
            }
        }
    s->lean += (s->side - s->lean) * clampf(3.0f * dt, 0.0f, 1.0f);
    if (one)
        sprite(fb, s->art, s->art->n_sprites - 1u, (int32_t)(s->t * 10.0f) % s->art->sprite[s->art->n_sprites - 1u].frames, 60.0f + s->lean + p[R_SWAY] * (12.0f / 255.0f) * wave(s->t * 0.17f),
               W - 6.0f - (float)s->art->sprite[s->art->n_sprites - 1u].h * 0.5f + 0.8f * wave(s->t * 3.0f) * s->loud, 16, 0);
}

/* ---- bars: a note is a column: of a meter, a house, a pipe, a key. ring[] holds the columns, level: how much it sounds ---- */
static float bar_wide(const ms_scene *s) { return 5.0f + s->p[B_WIDTH] * (15.0f / 255.0f); }
static uint32_t bar_of(const ms_scene *s, uint32_t key)
{
    uint32_t i = (uint32_t)(place(s, key) / (float)(int32_t)bar_wide(s));
    return i < LEN(s->ring) ? i : LEN(s->ring) - 1u;
}
static void throw_up(ms_scene *s, float x, float y, uint32_t n, uint32_t kinds)
{
    while (n--) {
        art_dot *d = throw_dot(s, x + 5.0f * (dice(s) - 0.5f), y, 26.0f * (dice(s) - 0.5f), -22.0f - 26.0f * dice(s), 1.2f + 1.3f * dice(s));
        d->kind = (uint8_t)(kinds ? (uint32_t)(dice(s) * (float)kinds) : 0u);
    }
}
static float bar_top(const ms_scene *s, uint32_t i, uint32_t style, int32_t n)
{
    float all = s->p[B_HEIGHT] * (100.0f / 255.0f), lit = s->ring[i].level, mid = ((float)i + 0.5f) * 2.0f / (float)n - 1.0f;
    mid = mid < 0.0f ? -mid : mid;
    if (style == BARS_METER)
        return 3.0f + all * clampf(lit * (0.75f + 0.25f * unit(i)) + 0.35f * s->loud * (0.6f + 0.5f * wave(s->t * (0.8f + unit(i * 3u)) + unit(i))), 0.0f, 1.0f);
    if (style == BARS_CITY)
        return all * (0.35f + 0.6f * unit(i * 7u + 3u)) + 5.0f * lit;
    return all * (1.0f - 0.55f * mid) + 3.0f * lit;
}
static void bars_note(ms_scene *s, uint32_t key)
{
    uint32_t i = bar_of(s, key), style = (uint32_t)s->p[B_STYLE] / 64u;
    int32_t wide = (int32_t)bar_wide(s), n = (W + wide - 1) / wide;
    s->ring[i].level = 1.0f;
    if (style == BARS_METER) {
        if (i && s->ring[i - 1u].level < 0.6f)
            s->ring[i - 1u].level = 0.6f;
        if (i + 1u < LEN(s->ring) && s->ring[i + 1u].level < 0.6f)
            s->ring[i + 1u].level = 0.6f;
    }
    throw_up(s, ((float)i + 0.5f) * (float)wide, s->p[B_FLOOR] * (W / 256.0f) - (style == BARS_KEYS ? 2.0f : bar_top(s, i, style, n)), (uint32_t)(s->p[B_THROW] * (6.0f / 255.0f)), s->art->n_sprites);
}
static void bars(ms_scene *s, uint8_t *fb, float dt, const art_in *in)
{
    const float *p = s->p, r = p[B_SUN_SIZE] * (40.0f / 255.0f);
    int32_t wide = (int32_t)bar_wide(s), n = (W + wide - 1) / wide, floor = (int32_t)(p[B_FLOOR] * (W / 256.0f)), joint = (int32_t)(p[B_JOINTS] * (30.0f / 255.0f)), x, y, k;
    uint32_t i, style = (uint32_t)p[B_STYLE] / 64u;
    ramp(fb, 0, floor, 0, 5);
    stars(fb, s, p[B_STARS], floor);
    if (r > 1.0f) {
        disc(fb, p[B_SUN_X] * (W / 256.0f), p[B_SUN_Y] * (W / 256.0f), r + 4.0f + 4.0f * s->loud, 4, 7, floor);
        disc(fb, p[B_SUN_X] * (W / 256.0f), p[B_SUN_Y] * (W / 256.0f), r, 15, 16, floor);
    }
    for (y = floor; y < W; y++)
        row(fb, 0, W, y, y - floor < 2 ? 5 : y - floor < 8 ? 6 : 7);
    for (i = 0; i < LEN(s->ring); i++)
        s->ring[i].level *= clampf(1.0f - dt * (0.5f + p[B_FALL] * (8.0f / 255.0f)), 0.0f, 1.0f);
    for (i = 0; i < ART_VOICES; i++)
        if (in->v[i].held && s->ring[bar_of(s, in->v[i].key)].level < 0.6f)
            s->ring[bar_of(s, in->v[i].key)].level = 0.6f;
    for (i = 0; i < (uint32_t)n && i < LEN(s->ring); i++) {
        float lit = s->ring[i].level;
        int32_t x0 = (int32_t)i * wide, x1 = x0 + wide - 1, top = floor - (int32_t)bar_top(s, i, style, n);
        if (style == BARS_METER) {
            for (y = floor - 1; y >= top; y--)
                if ((floor - y) & 3)
                    row(fb, x0, x1, y, y == top || (floor - y) * 255 > (int32_t)(p[B_HEIGHT] * 75.0f) ? 12 : (floor - y) * 255 > (int32_t)(p[B_HEIGHT] * 38.0f) ? 11 : 10);
        } else if (style == BARS_CITY) {
            for (y = top; y < floor; y++)
                row(fb, x0, x1 + 1, y, y == top || (i & 1u) ? 8 : 7);
            for (y = top + 3; y < floor - 3; y += 5)
                for (x = x0 + 2, k = 0; x + 1 < x1; x += 4, k++) {
                    uint32_t c = unit(i * 131u + (uint32_t)(floor - y) / 5u * 17u + (uint32_t)k) < 0.2f + 0.8f * lit ? (lit > 0.3f ? 12 : 11) : 6;
                    row(fb, x, x + 2, y, c), row(fb, x, x + 2, y + 1, c), row(fb, x, x + 2, y + 2, c);
                }
        } else if (style == BARS_PIPES) {
            for (y = top; y < floor; y++) {
                int edge = y == top || (joint && (floor - y) % joint == 0);
                row(fb, x0, x1, y, edge ? 14 : lit > 0.3f ? 11 : 10);
                dot(fb, x0 + 1, y, edge ? 10 : lit > 0.3f ? 15 : 12);
                if (wide > 6)
                    dot(fb, x0 + 2, y, edge ? 10 : lit > 0.3f ? 12 : 11);
                dot(fb, x1 - 1, y, 14);
            }
            for (y = floor - 12; !joint && y < floor - 8; y++)          /* the mouth */
                row(fb, x0 + 2, x1 - 2, y, lit > 0.3f ? 15 : 14);
        } else {
            int32_t down_by = lit > 0.25f ? 3 : 0, end = joint ? floor + 46 - (int32_t)i * 36 / n : W;
            y = joint ? floor + (int32_t)i * 13 / n : floor;
            for (k = y + down_by; k < end + (joint ? down_by : 0); k++)
                row(fb, x0, x1, k, k - y - down_by < 2 ? 15 : lit > 0.25f ? 12 : joint && (k == y + down_by + 5 || k == end + down_by - 5) ? 14 : 11);
            row(fb, x0, x1, y - 1 + down_by, joint ? 7 : 14);
        }
    }
    if (style == BARS_KEYS && !joint)                        /* the black ones */
        for (i = 0; i < (uint32_t)n; i++)
            if ((1u << i % 7u) & 0x3Bu)
                for (y = floor; y < floor + 22; y++)
                    row(fb, ((int32_t)i + 1) * wide - wide / 3 - 1, ((int32_t)i + 1) * wide + wide / 3, y, y == floor + 19 ? 10 : 14);
    fly(s, fb, dt, -6.0f, clampf(1.0f - 0.8f * dt, 0.0f, 1.0f), 14.0f, 0.0f, 200.0f);
}

/* ---- a pulse: waves go out from the one in the middle ---- */
static void pulse_note(ms_scene *s)
{
    throw_ring(s, 0.0f, 0.0f, 1.0f);
    s->ring[(s->next_ring - 1u) % LEN(s->ring)].kind = (uint8_t)(5u + s->next_ring % 3u);
    throw_up(s, 60.0f, s->p[P_Y] * (W / 256.0f), (uint32_t)(s->p[P_THROW] * (8.0f / 255.0f)), s->art->n_sprites > 1 ? s->art->n_sprites - 1u : 0u);
}
static void pulse(ms_scene *s, uint8_t *fb, float dt, const art_in *in)
{
    const float *p = s->p, cy = p[P_Y] * (W / 256.0f), shake = s->bite * p[P_SHAKE] * (7.0f / 255.0f);
    uint32_t i, sounds = 0;
    ramp(fb, 0, W, 0, 5);
    stars(fb, s, p[P_STARS], W);
    for (i = 0; i < ART_VOICES; i++)
        sounds |= in->v[i].held;
    s->owed[1] += dt;
    if (p[P_RATE] < 1.0f && in->loud - s->loud > 0.1f * s->most && s->owed[1] > 0.25f) {          /* rate 0: with what is heard, not with the keys */
        s->owed[1] = 0.0f;
        s->bite = 1.0f;
        pulse_note(s);
    }
    s->owed[0] = sounds ? s->owed[0] + dt * p[P_RATE] * (5.0f / 255.0f) : 0.0f;
    if (s->owed[0] >= 1.0f) {
        s->owed[0] = 0.0f;
        throw_ring(s, 0.0f, 0.0f, 0.5f);
        s->ring[(s->next_ring - 1u) % LEN(s->ring)].kind = (uint8_t)(5u + s->next_ring % 3u);
    }
    for (i = 0; i < LEN(s->ring); i++) {                     /* the oldest first */
        art_thing *q = &s->ring[(s->next_ring + i) % LEN(s->ring)];
        float r, in_r;
        int32_t y, level;
        if (!q->on)
            continue;
        q->age += dt;
        r = 6.0f + q->age * (20.0f + p[P_SPEED] * (130.0f / 255.0f));
        if (r > 100.0f) {
            q->on = 0;
            continue;
        }
        in_r = r - (2.0f + p[P_WIDTH] * (30.0f / 255.0f)) * q->size;
        level = 19 - (int32_t)(r * 0.17f);
        for (y = down(cy - r) < 0 ? 0 : down(cy - r); y <= down(cy + r) && y < W; y++) {
            float d = (float)y + 0.5f - cy, a = half_width(r, d), b = half_width(in_r, d);
            dither(fb, down(60.5f - a), down(60.5f - b), y, q->kind, level);
            dither(fb, down(60.5f + b), down(60.5f + a), y, q->kind, level);
        }
    }
    fly(s, fb, dt, 30.0f, 1.0f, 8.0f, 0.0f, 200.0f);
    hero(s, fb, dt, in, 60.0f + shake * wave(s->t * 11.0f), cy + shake * wave(s->t * 7.3f + 0.2f) + 1.5f * wave(s->t * 0.25f), 0);
}

/* ---- */
void art_open(ms_scene *s, const ms_art *a)
{
    uint32_t i, *w = (uint32_t *)(void *)s;
    for (i = 0; i < sizeof *s / 4u; i++)
        w[i] = 0;
    s->art = a;
    s->rng = 0x2545F491u;
    for (i = 0; i < ART_PARAMS; i++)
        s->p[i] = (float)a->param[i];
}
uint32_t art_strip(const ms_art *a, const uint8_t *fb, uint32_t y, uint32_t rows, uint16_t *to)
{
    uint32_t two[16], *at = (uint32_t *)(void *)to, sum = 2166136261u, i, x;
    for (i = 0; i < 16; i++) {
        uint32_t c = a->colour[i];
        two[i] = (c >> 8 | (c & 255u) << 8) * 0x10001u;
    }
    for (fb += y * W; rows--; fb += W, at += 2 * W)
        for (x = 0; x < W; x++) {
            uint32_t c = fb[x] & 15u;
            sum = (sum ^ c) * 16777619u;
            at[x] = at[x + W] = two[c];
        }
    return sum;
}
void art_frame(ms_scene *s, uint8_t *fb, float dt, const art_in *in)
{
    const ms_art *a = s->art;
    uint32_t i, last = s->seen;
    dt = clampf(dt, 0.0f, 0.1f);
    s->bite *= clampf(1.0f - 8.0f * dt, 0.0f, 1.0f);
    s->t += dt;
    if (s->t > 4000.0f)
        s->t -= 4000.0f;
    s->loud += (clampf(in->loud, 0.0f, 1.0f) - s->loud) * clampf((in->loud > s->loud ? 18.0f : 4.0f) * dt, 0.0f, 1.0f);
    for (i = 0; i < ART_PARAMS; i++) {                       /* a knob's work glides in */
        float to = (float)a->param[i];
        uint32_t k;
        for (k = 0; k < a->n_knobs; k++)
            if (a->knob[k].param == i)
                to += (float)a->knob[k].amount * in->knob[a->knob[k].source];
        s->p[i] += (clampf(to, 0.0f, 255.0f) - s->p[i]) * clampf(6.0f * dt, 0.0f, 1.0f);
    }
    for (i = 0; i < ART_VOICES; i++) {
        uint32_t order = in->v[i].order;
        if ((int32_t)(order - s->seen) <= 0 || !order)
            continue;
        if ((int32_t)(order - last) > 0)
            last = order;
        s->bite = 1.0f;                                      /* each note opens the mouth anew */
        s->side = (place(s, in->v[i].key) - 60.0f) * 0.5f;
        s->middle += ((float)in->v[i].key - s->middle) * (s->middle > 0.0f ? 0.12f : 1.0f);
        if (a->scene == ART_WATER)
            water_note(s, in->v[i].key, unit(order * 11u));
        else if (a->scene == ART_GROW)
            grow_note(s, in->v[i].key);
        else if (a->scene == ART_ROAD)
            road_note(s, in->v[i].key);
        else if (a->scene == ART_BARS)
            bars_note(s, in->v[i].key);
        else if (a->scene == ART_PULSE) {
            if (s->p[P_RATE] >= 1.0f)
                pulse_note(s);
        } else
            spark_note(s, in->v[i].key, 3u + (uint32_t)(s->p[S_RATE] * (9.0f / 255.0f)));
    }
    s->seen = last;
    if (a->scene == ART_WATER)
        water(s, fb, dt, in);
    else if (a->scene == ART_GROW)
        grow(s, fb, dt, in);
    else if (a->scene == ART_ROAD)
        road(s, fb, dt, in);
    else if (a->scene == ART_BARS)
        bars(s, fb, dt, in);
    else if (a->scene == ART_PULSE)
        pulse(s, fb, dt, in);
    else
        spark(s, fb, dt, in);
}
