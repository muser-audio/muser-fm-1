/* loop SONG (BANK N)x4: a kept loop (engine/mssong.h) as the FM-1 plays it, the second time round, raw f32 stereo; BANK N: the sound of each of its places, - 0 for none. tools/loops.py */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "msynth.c"
#include "msfx.c"
#include "msbank.c"
#include "mstweak.c"
#include "msplay.c"
#include "msloop.c"
#include "mssong.h"
#include TABLES_H
#define N_TABLES (sizeof TABLES / sizeof *TABLES)
#define BLOCK 64

static uint32_t room[SONG_SOUNDS][1 << 19], song[(SONG_BYTES + 3) / 4 + 1];
static ms_room voices;
static msynth s[SONG_SOUNDS];
static msfx fx;
static ms_loaded l[SONG_SOUNDS];
static ms_tweak t[SONG_SOUNDS];
static ms_play p;

static uint32_t file(const char *name, void *to, size_t size)
{
    FILE *f = fopen(name, "rb");
    return f ? (uint32_t)fread(to, 1, size, f) : 0;
}
int main(int n, char **arg)
{
    const song_head *h = (const void *)song;
    const song_note *e = (const void *)(h + 1);
    static float buf[2 * BLOCK];
    uint32_t i, k, j, at, once;
    if (n != 2 + 2 * SONG_SOUNDS || !song_ok(song, file(arg[1], song, sizeof song)))
        return 1;
    ms_open(&voices, s, SONG_SOUNDS);
    for (i = 0; i < SONG_SOUNDS; i++) {
        uint32_t bytes = file(arg[2 + 2 * i], room[i], sizeof room[i]), which = (uint32_t)atoi(arg[3 + 2 * i]);
        if (!h->sound[i].id)
            continue;
        if (which >= ms_bank_sounds((uint8_t *)room[i], bytes, TABLES, N_TABLES))
            return 2;
        ms_bank_load((uint8_t *)room[i], which, TABLES, N_TABLES, &l[i]);
        memcpy(t[i].by, h->sound[i].by, sizeof t[i].by);
        tw_open(&t[i], &l[i]);
        ms_init(&s[i], &l[i].p);
        if (i == h->effects) {
            msfx_init(&fx, l[i].p.fx, l[i].p.n_fx);
            for (k = 0; k < 2u; k++)
                for (j = 0; j < l[i].p.n_fx; j++)
                    if (h->sound[i].percent[MS_MACRO + k] <= 100u && l[i].p.fx[j].type != MS_X_CHORUS && (l[i].p.fx[j].type == MS_X_REVERB) == k)
                        fx.mix[j] = (float)h->sound[i].percent[MS_MACRO + k] * 0.01f;
        }
        tw_apply(&t[i], &l[i], &s[i], i == h->effects ? &fx : 0);
        for (k = 0; k < MS_MACRO; k++)
            if (h->sound[i].percent[k] <= 100u)
                s[i].macro[k] = (float)h->sound[i].percent[k] * 0.01f;
    }
    play_init(&p);
    p.set.tempo = h->tempo;
    for (i = 0; i < h->notes; i++)
        p.loop.note[i] = (loop_note){.at = e[i].at, .length = e[i].length, .note = e[i].note, .velocity = e[i].velocity, .layer = e[i].layer, .sound = e[i].sound & 15u};
    p.loop.n = h->notes;
    p.loop.length = h->length;
    p.loop.grid = h->grid & 7;
    p.loop.down = h->grid >> 3;
    p.loop.hand = h->hand;
    p.loop.state = LOOP_STOPPED;
    p.loop.ask = LOOP_PLAY;
    once = (uint32_t)((double)h->length / LOOP_BEAT * 60.0 / h->tempo * 44100.0 / BLOCK + 0.5);
    for (at = 0; at < 2u * once; at++) {
        play_tick(&p, s, BLOCK);
        ms_render(&voices, buf, BLOCK);
        msfx_render(&fx, buf, BLOCK);
        if (at >= once)
            fwrite(buf, 8, BLOCK, stdout);
    }
    return 0;
}
