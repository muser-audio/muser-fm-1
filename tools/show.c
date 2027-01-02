/* show BANK N [SOUNDFILE]: as tools/preview.c, with the picture: 30 frames a second of 240 x 240 rgb24 on stdout, the sound in SOUNDFILE
 * (raw f32 stereo). In the notes a key above 200 is a knob: 200 + its number in msart.h, and how far up it is. Ends at the last line */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "msynth.c"
#include "msfx.c"
#include "msbank.c"
#include "msart.h"                           /* engine/msart.c on its own: it has names of msynth.c */
#include TABLES_H
#define N_TABLES (sizeof TABLES / sizeof *TABLES)

int main(int n, char **arg)
{
    static uint32_t room[1 << 20], fb[ART_SIZE * ART_SIZE / 4];
    static uint8_t rgb[240 * 240 * 3];
    static msynth s;
    static ms_room room_of_s;
    static msfx fx;
    static ms_loaded l;
    static ms_scene scene;
    static float buf[2 * 64];
    static art_in in;
    FILE *f = n > 2 ? fopen(arg[1], "rb") : 0, *to = n > 3 ? fopen(arg[3], "wb") : 0;
    uint32_t bytes = f ? (uint32_t)fread(room, 1, sizeof room, f) : 0, which = n > 2 ? (uint32_t)atoi(arg[2]) : 0, i, at_sample = 0, frames = 0;
    double at, now = 0;
    unsigned key;
    float velocity, loud = 0;
    if (which >= ms_bank_sounds((uint8_t *)room, bytes, TABLES, N_TABLES))
        return 1;
    ms_bank_load((uint8_t *)room, which, TABLES, N_TABLES, &l);
    if (!l.p.art || !art_ok(l.p.art, l.p.art_bytes))
        return fprintf(stderr, "show: %s has no picture\n", l.p.name), 2;
    ms_open(&room_of_s, &s, 1);
    ms_init(&s, &l.p);
    msfx_init(&fx, l.p.fx, l.p.n_fx);
    art_open(&scene, l.p.art);
    for (i = 0; i < l.p.n_macro; i++)
        in.knob[i] = l.p.macro[i];
    while (scanf("%lf %u %f", &at, &key, &velocity) == 3) {
        for (; now < at; now = (at_sample += 64) / 44100.0) {
            ms_render(&room_of_s, buf, 64);
            msfx_render(&fx, buf, 64);
            if (to)
                fwrite(buf, 8, 64, to);
            for (i = 0; i < 128; i++)
                loud = absf(buf[i]) > loud ? absf(buf[i]) : loud;
            if (at_sample + 64 < frames * 1470)
                continue;
            frames++;
            in.loud = loud;
            loud = 0;
            for (i = 0; i < ART_VOICES; i++) {
                const ms_voice *v = ms_note(&s, i);
                in.v[i].key = v ? v->key : 0;
                in.v[i].held = v ? v->held : 0;
                in.v[i].order = v ? v->order : 0;
            }
            art_frame(&scene, (uint8_t *)fb, 1.0f / 30.0f, &in);
            for (i = 0; i < 240 * 240; i++) {
                uint32_t c = ((const ms_art *)l.p.art)->colour[((uint8_t *)fb)[i / 480 * ART_SIZE + i % 240 / 2]];
                rgb[3 * i] = (uint8_t)((c >> 11) * 255 / 31), rgb[3 * i + 1] = (uint8_t)((c >> 5 & 63) * 255 / 63), rgb[3 * i + 2] = (uint8_t)((c & 31) * 255 / 31);
            }
            fwrite(rgb, 1, sizeof rgb, stdout);
        }
        if (key >= 200 && key < 200 + ART_SOURCES)
            in.knob[key - 200] = velocity;
        if (key >= 200 && key < 204)
            s.macro[key - 200] = velocity;
        if (key < 128 && velocity > 0)
            ms_note_on(&s, (uint8_t)key, velocity);
        else if (key < 128 && key)
            ms_note_off(&s, (uint8_t)key);
    }
    return to ? fclose(to) : 0;
}
