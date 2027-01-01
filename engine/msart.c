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
static void disc(uint8_t *fb, float cx, float cy, float r, uint32_t c, int32_t level, int32_t below)     /* level: 16 solid; not from row `below` on */
{
    int32_t y, x;
    for (y = down(cy - r); y <= down(cy + r); y++) {
        float d = ((float)y + 0.5f - cy), wide = r * r - d * d;
        if (wide <= 0.0f || y < 0 || y >= below || y >= W)
            continue;
        {   /* a root by three steps of Newton: enough for a pixel */
            float q = r * 0.7f;
            q = 0.5f * (q + wide / q), q = 0.5f * (q + wide / q), q = 0.5f * (q + wide / q);
            wide = q;
        }
        if (level >= 16)
            row(fb, down(cx - wide + 0.5f), down(cx + wide + 0.5f), y, c);
        else
            for (x = down(cx - wide + 0.5f); x < down(cx + wide + 0.5f); x++)
                if ((uint32_t)x < W && BAYER[y & 3][x & 3] < level)
                    fb[y * W + x] = (uint8_t)c;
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
    from = (const uint8_t *)a + s->at + frame * wide * s->h;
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
static void spark_hero(ms_scene *s, uint8_t *fb, float bottom)
{
    const art_sprite *h = &s->art->sprite[s->art->n_sprites - 1u];
    int32_t frame = s->p[S_FLOOR] > 0.0f ? (int32_t)s->turn % h->frames : (int32_t)s->mouth;
    sprite(fb, s->art, s->art->n_sprites - 1u, frame, 60.0f,
           s->p[S_FLOOR] > 0.0f ? bottom - (float)h->h * 0.5f + 2.0f : 60.0f + 2.0f * wave(s->t * 0.25f), 16, 0);
}
static void spark(ms_scene *s, uint8_t *fb, float dt, const art_in *in)
{
    const float *p = s->p, pull = (p[S_GRAVITY] - 128.0f) * 1.2f, drag = clampf(1.0f - p[S_DRAG] * (4.0f / 255.0f) * dt, 0.0f, 1.0f), bottom = p[S_FLOOR] > 0.0f ? p[S_FLOOR] * (W / 256.0f) : 200.0f;
    uint32_t i, hero = s->art->n_sprites > 1;
    int32_t y;
    if (hero) {                                              /* on the floor it turns; in the air its frames open with the sound, first to last */
        float n = (float)s->art->sprite[s->art->n_sprites - 1u].frames, open;
        s->turn += dt * (2.0f + 6.0f * s->loud);
        if (s->turn > 5040.0f)
            s->turn -= 5040.0f;
        s->now += (in->loud - s->now) * clampf((in->loud > s->now ? 45.0f : 14.0f) * dt, 0.0f, 1.0f);
        s->most = s->now > s->most ? s->now : s->most + (0.05f - s->most) * 0.15f * dt;
        open = (0.35f * s->now / (s->most > 0.05f ? s->most : 0.05f) + 0.75f * s->bite) * n;       /* wide with a note, then nearly to, for as long as it sounds */
        s->bite *= clampf(1.0f - 8.0f * dt, 0.0f, 1.0f);
        if (open > s->mouth + 1.25f || open < s->mouth - 0.25f)          /* not to and fro at an edge */
            s->mouth = (float)(int32_t)clampf(open, s->mouth > 1.0f ? s->mouth - 1.0f : 0.0f, s->mouth + 1.0f < n - 1.0f ? s->mouth + 1.0f : n - 1.0f);
    }
    ramp(fb, 0, W, 0, 5);
    stars(fb, s, p[S_STARS], W);
    if (p[S_GLOW] > 0.0f) {
        float r = p[S_GLOW] * (50.0f / 255.0f) * (0.55f + 0.75f * s->loud), cy = hero ? 62.0f : 60.0f;
        disc(fb, 60.0f, cy, r * 1.5f, 8, 4, W);
        disc(fb, 60.0f, cy, r, 8, 9, W);
        disc(fb, 60.0f, cy, r * 0.55f, 9, 7, W);
    }
    if (p[S_FLOOR] > 0.0f)
        for (y = (int32_t)bottom; y < W; y++)
            row(fb, 0, W, y, y - (int32_t)bottom < 2 ? 5 : y - (int32_t)bottom < 8 ? 6 : 7);
    if (hero && p[S_FLOOR] > 0.0f)                           /* on the floor: what flies is in front of it; in the air: behind */
        spark_hero(s, fb, bottom);
    for (i = 0; i < ART_VOICES; i++) {
        s->owed[i] = in->v[i].held ? s->owed[i] + dt * p[S_RATE] * (30.0f / 255.0f) : 0.0f;
        for (; s->owed[i] >= 1.0f; s->owed[i] -= 1.0f)
            spark_note(s, in->v[i].key, 1);
    }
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
        turn = wave(d->age * (0.3f + 0.002f * (float)d->seed) + (float)d->seed * 0.004f) * p[S_SWIRL] * (60.0f / 255.0f);
        d->x += (d->vx + turn) * dt, d->y += d->vy * dt;
        if (d->y > bottom - 2.0f && d->vy > 0.0f)
            d->y = bottom - 2.0f, d->vy *= -0.55f, d->vx *= 0.7f;
        if (p[S_TRAIL] > 0.0f) {
            float k;
            for (k = 1.0f; k < 2.0f + p[S_TRAIL] * (6.0f / 255.0f); k += 1.0f)
                dot(fb, down(d->x - (d->vx + turn) * 0.022f * k), down(d->y - d->vy * 0.022f * k), k < 3.0f ? 11 : 10);
        }
        if (s->art->n_sprites)
            sprite(fb, s->art, d->kind, (int32_t)((1.0f - left) * (float)s->art->sprite[d->kind].frames), d->x, d->y, left < 0.25f ? (int32_t)(left * 64.0f) : 16, d->seed & 2u);
        else
            dot(fb, down(d->x), down(d->y), left > 0.6f ? 15 : left > 0.3f ? 12 : 11);
    }
    if (hero && p[S_FLOOR] <= 0.0f)
        spark_hero(s, fb, bottom);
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
        s->middle += ((float)in->v[i].key - s->middle) * (s->middle > 0.0f ? 0.12f : 1.0f);
        if (a->scene == ART_WATER)
            water_note(s, in->v[i].key, unit(order * 11u));
        else if (a->scene == ART_GROW)
            grow_note(s, in->v[i].key);
        else
            s->bite = 1.0f,                                  /* each note opens the mouth anew */
            spark_note(s, in->v[i].key, 3u + (uint32_t)(s->p[S_RATE] * (9.0f / 255.0f)));
    }
    s->seen = last;
    if (a->scene == ART_WATER)
        water(s, fb, dt, in);
    else if (a->scene == ART_GROW)
        grow(s, fb, dt, in);
    else
        spark(s, fb, dt, in);
}
