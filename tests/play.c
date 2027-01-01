/* The player's side of the engine: settings left alone change nothing, turned to their ends nothing breaks; scales, chords, held notes, the arpeggiator.
 * ./bank.sh && cc -std=c99 -fsanitize=address,undefined -Iengine tests/play.c engine/msart.c -o bank/play && bank/play bank/sounds.bank */
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "msynth.c"
#include "msfx.c"
#include "msbank.c"
#include "mstweak.c"
#include "msplay.c"
#include "../bank/patch.h"
#define TABLES OWN
#include "../bank/tables.h"
#undef TABLES
#define N_OWN (sizeof OWN / sizeof *OWN)
#define BLOCKS 40

static uint32_t room[1 << 17];
static msynth s;
static msfx fx;
static ms_loaded l;
static ms_tweak t;
static ms_play p;

/* as the firmware does; the settings move by `step` clicks every block */
static void render(uint32_t sound, int layer, int step, float *to)
{
    ms_bank_load((uint8_t *)room, sound, OWN, N_OWN, &l);
    memset(&s, 0, sizeof s);
    memset(&t, 0, sizeof t);
    if (layer)
        tw_open(&t, &l);
    ms_init(&s, &l.p);
    msfx_init(&fx, l.p.fx, l.p.n_fx);
    for (int i = 0; i < BLOCKS; i++, to += 512) {
        for (uint32_t k = 0; layer && k < TW_N; k++)
            t.by[k] = tw_turned(&t, k, k & 1u ? step : i < BLOCKS / 2 ? step : -step);
        if (layer)
            tw_apply(&t, &l, &s, &fx);
        if (i == 0 || i == 5)
            ms_note_on(&s, (uint8_t)(40 + 2 * i), 0.8f);
        if (i == 25)
            ms_note_off(&s, 40);
        ms_render(&s, to, 256);
        msfx_render(&fx, to, 256);
    }
}
static uint32_t held(void)                   /* the keys of the voices that are held, as bits above 48 */
{
    uint32_t i, k = 0;
    for (i = 0; i < MS_VOICES; i++)
        if (s.v[i].held)
            k |= 1u << (s.v[i].key - 48);
    return k;
}
#define K(n) (1u << ((n) - 48))
static void restart(play_set set)
{
    ms_init(&s, &l.p);
    play_init(&p);
    p.set = set;
    play_tick(&p, &s, 256);
}
/* the next notes of the arpeggiator, as played */
static void arp(const char *what, const uint8_t *want, uint32_t n)
{
    uint32_t blocks = 0, got = 0;
    for (; got < n && blocks < 4000; blocks++) {
        p.last = 255;
        play_tick(&p, &s, 64);
        if (p.last == 255)
            continue;
        if (p.last != want[got])
            printf("%s: note %u is %u, not %u\n", what, (unsigned)got, p.last, want[got]);
        assert(p.last == want[got]);
        got++;
    }
    assert(got == n);
    assert(fabsf((float)blocks * 64.0f - ((float)(n - 1) * 44100.0f / 8.0f + 64.0f)) <= 64.0f);      /* 120 BPM, sixteenths: 8 a second, no drift */
}

int main(int n, char **arg)
{
    static float a[BLOCKS * 512], b[BLOCKS * 512];
    FILE *f = n > 1 ? fopen(arg[1], "rb") : 0;
    uint32_t i, k, sounds, poly = 0, bytes;
    int step;
    assert(f);
    bytes = (uint32_t)fread(room, 1, sizeof room, f);
    sounds = ms_bank_sounds((uint8_t *)room, bytes, OWN, N_OWN);
    assert(sounds);
    for (i = 0; i < sounds; i++) {
        render(i, 0, 0, a);
        render(i, 1, 0, b);
        if (memcmp(a, b, sizeof a))
            return printf("%s: not the same with nothing turned\n", l.p.name), 1;
        for (step = -7; step <= 7; step += 14) {
            float top = 0.0f;
            render(i, 1, step, b);
            for (k = 0; k < BLOCKS * 512; k++) {
                assert(isfinite(b[k]));
                top = fmaxf(top, fabsf(b[k]));
            }
            if (top > 40.0f)
                printf("%s: %+d clicks a block, up to %.1f\n", l.p.name, step, (double)top);
        }
        if (!l.p.mono && l.p.voices >= 5)
            poly = i;
    }
    ms_bank_load((uint8_t *)room, poly, OWN, N_OWN, &l);

    restart((play_set){.octaves = 1, .tempo = 120});
    play_on(&p, &s, 61, 100);
    assert(held() == K(61));
    play_off(&p, &s, 61);
    assert(!held() && !p.n_down);
    restart((play_set){.octaves = 1, .tempo = 120, .key = 0, .scale = 1, .chord = CHORD_TRIAD});        /* C major: every triad in the scale, C# goes to C */
    play_on(&p, &s, 62, 100);
    assert(held() == (K(62) | K(65) | K(69)));
    play_off(&p, &s, 62);
    play_on(&p, &s, 61, 100);
    assert(held() == (K(60) | K(64) | K(67)));
    play_on(&p, &s, 64, 100);                /* E G B over C E G: what both want stays until the last one goes */
    play_off(&p, &s, 61);
    assert(held() == (K(64) | K(67) | K(71)));
    play_off(&p, &s, 64);
    assert(!held());
    restart((play_set){.octaves = 1, .tempo = 120, .chord = CHORD_SEVENTH});
    play_on(&p, &s, 62, 100);                /* no scale: a major seventh on the key */
    assert(held() == (K(62) | K(66) | K(69) | K(73)));
    restart((play_set){.octaves = 1, .tempo = 120, .hold = 1});
    play_on(&p, &s, 60, 100);
    play_on(&p, &s, 64, 100);
    play_off(&p, &s, 60);
    play_off(&p, &s, 64);
    assert(held() == (K(60) | K(64)));
    play_on(&p, &s, 67, 100);                /* a new hand */
    assert(held() == K(67));
    play_off(&p, &s, 67);
    p.set.hold = 0;
    play_tick(&p, &s, 256);
    assert(!held() && !p.n_down);
    for (i = 0; i < 128; i++) {              /* no note out of range, and more keys than there is room for */
        restart((play_set){.octaves = 4, .tempo = 240, .scale = (uint8_t)(i % PLAY_SCALES), .key = (uint8_t)(i % 12), .chord = (uint8_t)(i % CHORDS), .mode = (uint8_t)(i % ARP_MODES), .rate = 5});
        for (k = 0; k < 20; k++) {
            play_on(&p, &s, (uint8_t)((i + 7 * k) % 128), 1);
            play_tick(&p, &s, 2000);
            assert(p.n_down <= PLAY_DOWN && (p.last == 255 || p.last < 128));
        }
    }

    play_set set = {.octaves = 1, .tempo = 120, .rate = 3, .mode = ARP_UP};
#define ARP(what, ...) do { static const uint8_t want[] = {__VA_ARGS__}; restart(set); play_on(&p, &s, 64, 90); play_on(&p, &s, 60, 90); play_on(&p, &s, 67, 90); arp(what, want, sizeof want); } while (0)
    ARP("up", 60, 64, 67, 60, 64, 67, 60);
    set.octaves = 2;
    ARP("up, two octaves", 60, 64, 67, 72, 76, 79, 60);
    set.octaves = 1, set.mode = ARP_DOWN;
    ARP("down", 67, 64, 60, 67);
    set.mode = ARP_UP_DOWN;
    ARP("up and down", 60, 64, 67, 64, 60, 64, 67);
    set.mode = ARP_PLAYED;
    ARP("as played", 64, 60, 67, 64);
    for (k = 64; k; k = k == 64 ? 60 : k == 60 ? 67 : 0)
        play_off(&p, &s, (uint8_t)k);
    play_tick(&p, &s, 64);
    assert(!held());
    printf("%u sounds the same with nothing turned, whole at the ends; scales, chords, hold, arpeggio\n", (unsigned)sounds);
    return 0;
}
