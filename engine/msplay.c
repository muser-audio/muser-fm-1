#include "msplay.h"

const uint16_t PLAY_SCALE[PLAY_SCALES] = {0xFFF, 0xAB5, 0x5AD, 0x295, 0x4A9, 0x4E9, 0x6AD, 0x6B5, 0x9AD, 0x5AB};
/* all, major, minor, major and minor pentatonic, blues, dorian, mixolydian, harmonic minor, phrygian */
static const uint8_t RATE[PLAY_RATES] = {1, 2, 3, 4, 6, 8}, CHORD[CHORDS][PLAY_NOTES + 1] = {{1, 0}, {2, 0, 4}, {3, 0, 2, 4}, {3, 0, 3, 4}, {4, 0, 2, 4, 6}, {5, 0, 2, 4, 6, 8}};

static int in_scale(const play_set *t, uint32_t key) { return PLAY_SCALE[t->scale] >> ((key + 12u - t->key) % 12u) & 1u; }
/* the notes of one key: itself, or the scale's nearest below; for a chord every other note of the scale from there on. Without a scale: of the major one on that key */
static uint32_t notes_of(const play_set *t, uint32_t key, uint8_t *to)
{
    play_set use = *t;
    uint32_t n, i, k;
    while (!in_scale(t, key) && key)
        key--;
    if (!use.scale || use.scale == 3 || use.scale == 4 || use.scale == 5) {        /* five notes do not stack into thirds: take them from the seven */
        use.key = use.scale ? use.key : (uint8_t)(key % 12u);
        use.scale = use.scale == 4 || use.scale == 5 ? 2 : 1;
    }
    for (n = 0; n < CHORD[t->chord][0]; n++) {
        for (i = CHORD[t->chord][1 + n], k = key; i && k < 128u;)
            i -= (uint32_t)in_scale(&use, ++k);
        if (k > 127u)
            break;
        to[n] = (uint8_t)k;
    }
    return n;
}
static int wanted(const ms_play *p, uint32_t note, uint32_t but)     /* by another key that is down */
{
    uint32_t i, k;
    for (i = 0; i < p->n_down; i++)
        for (k = 0; i != but && k < p->down[i].n; k++)
            if (p->down[i].note[k] == note)
                return 1;
    return 0;
}
int play_holds(const ms_play *p, uint32_t note) { return p->was.mode ? p->sounding == note : wanted(p, note, PLAY_DOWN); }
static void end(ms_play *p, msynth *s, uint32_t note)
{
    if (!loop_off(&p->loop, (uint8_t)note))
        ms_note_off(s + p->loop.hand, (uint8_t)note);
}
static void begin(ms_play *p, msynth *s, uint32_t note, uint32_t velocity)
{
    loop_on(&p->loop, (uint8_t)note, (uint8_t)velocity);
    ms_note_on(s + p->loop.hand, (uint8_t)note, (float)velocity / 127.0f);
    p->last = (uint8_t)note;
}
static void begin_all(ms_play *p, msynth *s, uint32_t i)
{
    uint32_t k;
    for (k = s[p->loop.hand].p->mono ? 1u : p->down[i].n; k--;)       /* the lowest last: it is the one on the screen, and the one a mono sound plays */
        begin(p, s, p->down[i].note[k], p->down[i].velocity);
}
static void drop(ms_play *p, msynth *s, uint32_t i)
{
    uint32_t k;
    for (k = 0; k < p->down[i].n; k++)
        if (!p->was.mode && !wanted(p, p->down[i].note[k], i))
            end(p, s, p->down[i].note[k]);
    p->n_down--;
    for (; i < p->n_down; i++)
        p->down[i] = p->down[i + 1];
}
static void drop_up(ms_play *p, msynth *s)           /* those let go of */
{
    uint32_t i;
    for (i = p->n_down; i--;)
        if (p->down[i].up)
            drop(p, s, i);
}
static void arp_off(ms_play *p, msynth *s)
{
    if (p->sounding < 128u)
        end(p, s, p->sounding);
    p->sounding = 255;
}

void play_init(ms_play *p)
{
    const play_set start = {ARP_OFF, 3, 1, 0, 0, 0, 120, CHORD_OFF};
    p->set = p->was = start;
    p->rng = 0x2545F491u;
    p->loop.grid = 3;
    p->loop.click = 1;
    play_clear(p);
}
void play_clear(ms_play *p)
{
    p->n_down = p->step = 0;
    p->to_next = p->to_off = 0.0f;
    p->sounding = p->last = 255;
}
void play_hand(ms_play *p, msynth *s, uint32_t hand)
{
    uint32_t i, k;
    if (p->was.mode) {
        arp_off(p, s);
    } else {
        for (i = 0; i < p->n_down; i++)
            for (k = 0; k < p->down[i].n; k++)
                end(p, s, p->down[i].note[k]);
        play_clear(p);
    }
    p->loop.hand = (uint8_t)hand;
}
void play_on(ms_play *p, msynth *s, uint8_t key, uint8_t velocity)
{
    uint32_t i, all_up = 1;
    for (i = 0; i < p->n_down; i++)
        all_up &= p->down[i].up;
    if (all_up)                  /* a new hand: what was held goes */
        drop_up(p, s);
    for (i = 0; i < p->n_down; i++)
        if (p->down[i].key == key) {
            drop(p, s, i);
            break;
        }
    if (p->n_down == PLAY_DOWN)
        drop(p, s, 0);
    if (!p->n_down)              /* the first one sounds at once */
        p->step = 0, p->to_next = 0.0f;
    i = p->n_down++;
    p->down[i].key = key;
    p->down[i].velocity = velocity;
    p->down[i].up = 0;
    p->down[i].n = (uint8_t)notes_of(&p->was, key, p->down[i].note);
    if (!p->was.mode)
        begin_all(p, s, i);
}
void play_off(ms_play *p, msynth *s, uint8_t key)
{
    uint32_t i;
    for (i = 0; i < p->n_down; i++)
        if (p->down[i].key == key && !p->down[i].up) {
            if (p->was.hold)
                p->down[i].up = 1;
            else
                drop(p, s, i);
            return;
        }
}

static void arp_step(ms_play *p, msynth *s)
{
    uint8_t note[PLAY_DOWN * PLAY_NOTES], velocity[PLAY_DOWN * PLAY_NOTES];
    uint32_t n = 0, all, i, k, j, at = p->step++;
    for (i = 0; i < p->n_down; i++)
        for (k = 0; k < p->down[i].n; k++) {
            uint8_t x = p->down[i].note[k];
            for (j = 0; j < n && note[j] != x; j++)
                ;
            if (j < n)
                continue;
            for (j = n++; p->was.mode != ARP_PLAYED && j && note[j - 1] > x; j--)
                note[j] = note[j - 1], velocity[j] = velocity[j - 1];
            note[j] = x, velocity[j] = p->down[i].velocity;
        }
    all = n * p->was.octaves;
    if (p->was.mode == ARP_RANDOM) {
        p->rng = p->rng * 1664525u + 1013904223u;
        at = (p->rng >> 16) % all;
    } else if (p->was.mode == ARP_UP_DOWN && all > 2) {
        at %= 2u * all - 2u;
        at = at < all ? at : 2u * all - 2u - at;
    } else {
        at %= all;
    }
    if (p->was.mode == ARP_DOWN)
        at = all - 1u - at;
    i = note[at % n] + 12u * (at / n);
    while (i > 127u)
        i -= 12u;
    begin(p, s, i, velocity[at % n]);
    p->sounding = (uint8_t)i;
}
void play_tick(ms_play *p, msynth *s, uint32_t frames)
{
    play_set now = p->set;
    uint32_t i;
    float beats, length;
    if (!now.mode != !p->was.mode) {         /* the same keys go on, the other way */
        if (now.mode) {
            uint32_t k;
            for (i = 0; i < p->n_down; i++)
                for (k = 0; k < p->down[i].n; k++)
                    end(p, s, p->down[i].note[k]);
            p->step = 0, p->to_next = 0.0f;
        } else {
            arp_off(p, s);
            for (i = 0; i < p->n_down; i++)
                begin_all(p, s, i);
        }
    }
    i = p->was.hold && !now.hold;
    p->was = now;
    if (i)
        drop_up(p, s);
    loop_tick(p, s, frames);
    if (!now.mode)
        return;
    beats = (float)frames * (float)now.tempo * (1.0f / (60.0f * MS_RATE));
    length = 1.0f / (float)RATE[now.rate];
    if (p->sounding < 128u && ((p->to_off -= beats) <= 0.0f || !p->n_down))
        arp_off(p, s);
    if (!p->n_down)
        return;
    if (p->to_next > length)                 /* the rate went up */
        p->to_next = length;
    if (p->to_next <= 0.0f) {
        arp_off(p, s);
        arp_step(p, s);
        p->to_next += length;
        p->to_off = length * 0.55f;
    }
    p->to_next -= beats;
}
