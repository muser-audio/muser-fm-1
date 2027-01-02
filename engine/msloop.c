#include "msplay.h"
#include "mssong.h"

enum { OPEN = 1, SKIP = 2 };     /* of a loop_note: its key is still down; it has just been played by hand, so not at the next pass over its place */
static const uint8_t GRID[LOOP_GRIDS] = {1, 48, 32, 24, 16, 12};

static uint32_t place(const ms_loop *l, const loop_note *e)          /* where the grid puts it; the loop's length is its start again */
{
    uint32_t g = GRID[l->grid];
    return (e->at + g / 2u) / g * g;
}
static int sounds(const ms_loop *l, uint32_t sound, uint32_t note)
{
    uint32_t i;
    for (i = 0; i < l->n; i++)
        if (l->note[i].left && l->note[i].note == note && l->note[i].sound == sound)
            return 1;
    return 0;
}
static void hush(ms_play *p, msynth *s, loop_note *e)
{
    e->left = 0;
    if (!(e->sound == p->loop.hand && play_holds(p, e->note)) && !sounds(&p->loop, e->sound, e->note))
        ms_note_off(s + e->sound, e->note);
}
static void let_go(loop_note *e)
{
    e->flags &= 15u & ~OPEN;
    e->length += !e->length;
}

void loop_let_go(ms_loop *l)
{
    uint32_t i;
    for (i = 0; i < l->n; i++)
        let_go(&l->note[i]);
}
int loop_has(const ms_loop *l, uint32_t sound)
{
    uint32_t i;
    for (i = 0; i < l->n; i++)
        if (l->note[i].sound == sound)
            return 1;
    return 0;
}
int loop_off(ms_loop *l, uint8_t note)
{
    uint32_t i;
    for (i = 0; i < l->n; i++)
        if (l->note[i].note == note && l->note[i].sound == l->hand)
            let_go(&l->note[i]);
    return sounds(l, l->hand, note);
}
void loop_on(ms_loop *l, uint8_t note, uint8_t velocity)
{
    loop_note *e;
    if (l->state == LOOP_ARMED) {            /* the loop begins on the beat of the click next to it */
        l->at = l->click ? (l->at + LOOP_BEAT / 2) % LOOP_BEAT - LOOP_BEAT / 2 : 0;
        l->state = LOOP_FIRST;
    }
    if (l->state != LOOP_FIRST && l->state != LOOP_OVER)
        return;
    loop_off(l, note);
    if (l->n == LOOP_NOTES) {
        l->full = 1;
        return;
    }
    e = &l->note[l->n++];
    e->at = (uint16_t)(l->at > 0 ? l->at : 0);
    e->length = e->left = 0;
    e->note = note;
    e->velocity = velocity;
    e->layer = l->layer;
    e->sound = l->hand & 15u;
    e->flags = OPEN;
    if (l->state == LOOP_OVER && (int32_t)place(l, e) >= l->at)
        e->flags |= SKIP;
}

static void close_first(ms_loop *l)          /* whole bars, the nearest; what came after them was the next time round */
{
    uint32_t i, n = 0, bars = ((uint32_t)(l->at > 0 ? l->at : 0) + LOOP_BAR / 2) / LOOP_BAR;
    l->length = (bars ? bars : 1u) * LOOP_BAR;
    for (i = 0; i < l->n; i++) {
        loop_note e = l->note[i];
        if (e.at >= l->length)
            continue;
        if ((int32_t)place(l, &e) >= l->at)
            e.flags |= SKIP;
        l->note[n++] = e;
    }
    l->n = n;
    if (l->at >= (int32_t)l->length)
        l->at -= (int32_t)l->length;
    l->state = LOOP_PLAYING;
}
static void from_start(ms_loop *l)
{
    uint32_t i;
    for (i = 0; i < l->n; i++)
        l->note[i].flags = 0;
    l->at = 0;
    l->part = 1.0f;                          /* its first tick is now */
}
static void record(ms_loop *l)               /* a layer of its own */
{
    uint32_t i;
    l->layer = 0;
    for (i = 0; i < l->n; i++)
        if (l->note[i].layer >= l->layer)
            l->layer = (uint8_t)(l->note[i].layer + 1u);
}
static void take_back(ms_play *p, msynth *s, int all)
{
    ms_loop *l = &p->loop;
    uint32_t i, n = 0, top = 0;
    for (i = 0; i < l->n; i++)
        top = l->note[i].layer > top ? l->note[i].layer : top;
    for (i = 0; i < l->n; i++)
        if ((all || l->note[i].layer == top) && l->note[i].left)
            hush(p, s, &l->note[i]);
    for (i = 0; i < l->n; i++)
        if (!all && l->note[i].layer != top)
            l->note[n++] = l->note[i];
    l->n = n;
    if (!n)
        l->state = LOOP_EMPTY;
}
void loop_stop(ms_play *p, msynth *s)
{
    ms_loop *l = &p->loop;
    uint32_t i;
    if (l->state == LOOP_ARMED)
        l->state = LOOP_EMPTY;
    if (l->state == LOOP_FIRST)
        close_first(l);
    if (l->state < LOOP_PLAYING)
        return;
    l->state = LOOP_STOPPED;
    loop_let_go(l);
    for (i = 0; i < l->n; i++)
        if (l->note[i].left)
            hush(p, s, &l->note[i]);
}
static void obey(ms_play *p, msynth *s, uint32_t ask)
{
    ms_loop *l = &p->loop;
    if (ask >= LOOP_UNDO) {
        take_back(p, s, ask == LOOP_CLEAR || l->state == LOOP_ARMED);
        return;
    }
    switch (l->state) {
    case LOOP_EMPTY:
        if (ask == LOOP_REC) {
            from_start(l);
            l->length = l->layer = l->down = 0;      /* a new one sounds as it is played */
            l->state = LOOP_ARMED;
        }
        break;
    case LOOP_STOPPED:
        from_start(l);
        record(l);
        l->state = ask == LOOP_REC ? LOOP_OVER : LOOP_PLAYING;
        break;
    case LOOP_FIRST:
        if (ask == LOOP_REC) {
            close_first(l);
            break;
        }                                    /* fall through */
    case LOOP_ARMED:
        loop_stop(p, s);
        break;
    default:
        if (ask == LOOP_PLAY) {
            loop_stop(p, s);
        } else if (l->state == LOOP_PLAYING) {
            record(l);
            l->state = LOOP_OVER;
        } else {
            loop_let_go(l);
            l->state = LOOP_PLAYING;
        }
    }
}

static void tick(ms_play *p, msynth *s)
{
    ms_loop *l = &p->loop;
    uint32_t i, most = (l->length ? l->length : LOOP_BARS * LOOP_BAR) - 1u;
    if (l->state < LOOP_PLAYING && l->click && l->at % LOOP_BEAT == 0)
        l->beep = l->at % LOOP_BAR ? 1 : 2;
    for (i = 0; i < l->n; i++) {             /* what ends, before what begins: it may be the same note */
        loop_note *e = &l->note[i];
        e->length = (uint16_t)(e->length + (e->flags & OPEN && e->length < most));
        if (e->left && !--e->left)
            hush(p, s, e);
    }
    for (i = 0; i < l->n && l->state >= LOOP_PLAYING; i++) {
        loop_note *e = &l->note[i];
        if (place(l, e) % l->length != (uint32_t)l->at)
            continue;
        if (!(e->flags & (SKIP | OPEN))) {
            s->room->by_loop = 1;
            ms_note_on(s + e->sound, e->note, (float)e->velocity / 127.0f);
            s->room->by_loop = 0;
            e->left = e->length;
        }
        e->flags &= 15u & ~SKIP;
    }
    l->at++;
    if (l->state >= LOOP_PLAYING && l->at >= (int32_t)l->length)
        l->at = 0;
    if (l->state == LOOP_FIRST && l->at >= LOOP_BARS * LOOP_BAR)
        close_first(l);
}
/* shortcut: its notes begin on a block, up to 6 ms off, like the arpeggiator's */
void loop_tick(ms_play *p, msynth *s, uint32_t frames)
{
    ms_loop *l = &p->loop;
    uint32_t ask = l->ask;
    float loud = 1.0f - (float)l->down / LOOP_DOWN;
    s->room->loop_gain = loud * loud;
    if (ask) {
        l->ask = LOOP_NOTHING;
        obey(p, s, ask);
    }
    if (l->state < LOOP_ARMED)
        return;
    for (l->part += (float)frames * (float)p->was.tempo * ((float)LOOP_BEAT / (60.0f * MS_RATE)); l->part >= 1.0f; l->part -= 1.0f)
        tick(p, s);
}

int song_ok(const void *data, uint32_t bytes)
{
    const song_head *h = data;
    const song_note *e = (const void *)(h + 1);
    uint32_t i;
    if (!data || bytes < sizeof *h || h->magic != SONG_MAGIC || !h->notes || h->notes > LOOP_NOTES || bytes != sizeof *h + h->notes * sizeof *e ||
        !h->length || h->length % LOOP_BAR || h->length > LOOP_BARS * LOOP_BAR || h->tempo < 40 || h->tempo > 240 || (h->grid & 7) >= LOOP_GRIDS || h->grid >> 3 > LOOP_DOWN || h->effects >= SONG_SOUNDS || h->hand >= SONG_SOUNDS)
        return 0;
    for (i = 0; i < h->notes; i++)
        if (e[i].at >= h->length || !e[i].length || e[i].length > h->length || e[i].note > 127 || !e[i].velocity || e[i].velocity > 127 || e[i].sound >= SONG_SOUNDS || !h->sound[e[i].sound].id)
            return 0;
    return 1;
}
