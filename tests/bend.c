/* The noise does not come round again from block to block. And measured sounds while the pitch moves: runs, leaps, bends and vibrato, the macros at their own, up and down: finite, and about as loud as the same notes unbent.
 * uv run tools/site.py && cc -std=c99 -O2 -Iengine tests/bend.c -lm -o bank/bend && find bank/library -name '*.bank' | xargs -n 1 bank/bend */
#include <math.h>
#include <stdio.h>
#include "msynth.c"
#include "msbank.c"
#include "../bank/library/tables.h"
#define N_TABLES (sizeof TABLES / sizeof *TABLES)

static uint32_t room[1 << 20];
static msynth s;
static ms_room room_of_s;
static ms_loaded l;

static float loudest(float top)              /* of the next 0.1 s */
{
    float b[128];
    for (int n = 0; n < 69; n++) {
        ms_render(&room_of_s, b, 64);
        for (int i = 0; i < 128; i++)
            top = !isfinite(b[i]) ? INFINITY : fabsf(b[i]) > top ? fabsf(b[i]) : top;
    }
    return top;
}
static float play(int macros, int bent)
{
    static const uint8_t key[] = {60, 64, 67, 72, 69, 67, 48, 84, 55, 91, 43, 96, 36, 79, 80, 81};
    float top = 0.0f;
    ms_open(&room_of_s, &s, 1);
    ms_init(&s, &l.p);
    for (int i = 0; i < MS_MACRO && macros; i++)
        s.macro[i] = macros > 0;
    s.vibrato = bent ? 1.0f : 0.0f;
    s.vibrato_rate = 6.0f;
    for (int i = 0; i < 16; i++) {
        s.bend = bent ? (float)(2 - 2 * (i % 3)) : 0.0f;
        ms_note_on(&s, key[i], 0.9f);
        top = loudest(top);
        if (i)
            ms_note_off(&s, key[i - 1]);
        top = loudest(top);
    }
    return top;
}

static int comes_round(void)                 /* is a block's noise soon after the start of the one before? */
{
    float lr[128];
    ms_open(&room_of_s, &s, 1);
    ms_init(&s, &l.p);
    for (int b = 0; b < 200; b++) {
        uint32_t was = s.now.rng;
        ms_render(&room_of_s, lr, 64);
        for (int i = 0; i < 1000; i++) {
            random_(&was);
            if (was == s.now.rng)
                return 1;
        }
    }
    return 0;
}

int main(int n, char **arg)
{
    FILE *f = n > 1 ? fopen(arg[1], "rb") : 0;
    uint32_t sounds = f ? ms_bank_sounds((uint8_t *)room, (uint32_t)fread(room, 1, sizeof room, f), TABLES, N_TABLES) : 0, i;
    int bad = !sounds;
    for (i = 0; i < sounds; i++) {
        ms_bank_load((uint8_t *)room, i, TABLES, N_TABLES, &l);
        if (!i && comes_round())
            bad = printf("the noise comes round\n");
        for (int macros = -1; macros < 2 && l.p.osc[0].table->modal; macros++) {
            float plain = play(macros, 0), bent = play(macros, 1);
            if (!(isfinite(plain) && bent <= 2.0f * plain))
                bad = printf("%s, macros %+d: %g, bent %g\n", l.p.name, macros, (double)plain, (double)bent);
        }
    }
    printf("%s: %u sounds%s\n", n > 1 ? arg[1] : "?", (unsigned)sounds, bad ? ", BAD" : "");
    return bad != 0;
}
