/* preview BANK N PHRASE: sound N of a bank playing "seconds key velocity" triples (velocity 0: up) from stdin, raw f32 stereo; tools/site.py */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "msynth.c"
#include "msfx.c"
#include "msbank.c"
#include TABLES_H
#define N_TABLES (sizeof TABLES / sizeof *TABLES)

int main(int n, char **arg)
{
    static uint32_t room[1 << 20];
    static msynth s;
    static ms_room room_of_s;
    static msfx fx;
    static ms_loaded l;
    static float buf[512];
    FILE *f = n > 2 ? fopen(arg[1], "rb") : 0;
    uint32_t bytes = f ? (uint32_t)fread(room, 1, sizeof room, f) : 0, which = n > 2 ? (uint32_t)atoi(arg[2]) : 0;
    double at, now = 0;
    unsigned key;
    float velocity;
    if (which >= ms_bank_sounds((uint8_t *)room, bytes, TABLES, N_TABLES))
        return 1;
    ms_bank_load((uint8_t *)room, which, TABLES, N_TABLES, &l);
    ms_open(&room_of_s, &s, 1);
    ms_init(&s, &l.p);
    msfx_init(&fx, l.p.fx, l.p.n_fx);
    while (scanf("%lf %u %f", &at, &key, &velocity) == 3) {
        for (; now < at; now += 64 / 44100.0) {
            ms_render(&room_of_s, buf, 64);
            msfx_render(&fx, buf, 64);
            fwrite(buf, 8, 64, stdout);
        }
        if (velocity > 0)
            ms_note_on(&s, (uint8_t)key, velocity);
        else
            ms_note_off(&s, (uint8_t)key);
    }
    return 0;
}
