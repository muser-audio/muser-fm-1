/* Every sound of a bank plays the same samples as the C tables it was made from; a bank that does not fit the engine is refused.
 * ./bank.sh && cc -std=c99 -fsanitize=address,undefined -Iengine tests/bank.c -o bank/test && bank/test bank/sounds.bank */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "msynth.c"
#include "msfx.c"
#include "msbank.c"
#include "../bank/patch.h"
#define TABLES OWN
#include "../bank/tables.h"
#undef TABLES
#define N_OWN (sizeof OWN / sizeof *OWN)

static uint32_t room[1 << 17];
static msynth s;
static ms_room room_of_s;
static msfx fx;

static void play(const ms_patch *p, float *to)
{
    memset(&s, 0, sizeof s);
    ms_open(&room_of_s, &s, 1);
    ms_init(&s, p);
    msfx_init(&fx, p->fx, p->n_fx);
    for (int i = 0; i < 40; i++, to += 512) {
        if (i == 0 || i == 5)
            ms_note_on(&s, (uint8_t)(40 + 2 * i), 0.8f);
        if (i == 25)
            ms_note_off(&s, 40);
        ms_render(&room_of_s, to, 256);
        msfx_render(&fx, to, 256);
    }
}

int main(int n, char **arg)
{
    static float a[40 * 512], b[40 * 512];
    static ms_loaded l;
    uint8_t *bank = (uint8_t *)room;
    FILE *f = n > 1 ? fopen(arg[1], "rb") : 0;
    assert(f);
    uint32_t bytes = (uint32_t)fread(bank, 1, sizeof room, f), i, k, heard = 0, pictures = 0, sung = 0;
    assert(ms_bank_sounds(bank, bytes, OWN, N_OWN) == sizeof PATCHES / sizeof *PATCHES);
    for (i = 0; i < sizeof PATCHES / sizeof *PATCHES; i++) {
        ms_bank_load(bank, i, OWN, N_OWN, &l);
        assert(!strcmp(l.p.name, PATCHES[i].name));
        assert(!strcmp(l.p.id, PATCHES[i].id));
        for (k = 0; k < l.p.n_macro; k++)
            assert(!strcmp(l.p.macro_name[k], PATCHES[i].macro_name[k]));
        play(&PATCHES[i], a);
        play(&l.p, b);
        if (memcmp(a, b, sizeof a))
            return printf("%s: not the same\n", l.p.name), 1;
        for (k = 0; k < sizeof a / sizeof *a && a[k] == 0.0f; k++)
            ;
        heard += k < sizeof a / sizeof *a;
    }
    assert(heard == i);
    for (i = 0; i < sizeof PATCHES / sizeof *PATCHES; i++) {        /* a picture that is not right is left out, the sound stays */
        ms_art *art;
        uint8_t n_sprites;
        ms_bank_load(bank, i, OWN, N_OWN, &l);
        assert(!l.p.art == !PATCHES[i].art);
        if (!l.p.art)
            continue;
        art = (ms_art *)((uint8_t *)room + ((const uint8_t *)l.p.art - (const uint8_t *)room));
        assert(l.p.art_bytes == PATCHES[i].art_bytes && !memcmp(art, PATCHES[i].art, l.p.art_bytes));
        n_sprites = art->n_sprites;
        art->n_sprites = 255;
        ms_bank_load(bank, i, OWN, N_OWN, &l);
        assert(!l.p.art && l.p.n_osc == PATCHES[i].n_osc);
        art->n_sprites = n_sprites;
        k = art->sprite[0].at;
        art->sprite[0].at = bytes;
        ms_bank_load(bank, i, OWN, N_OWN, &l);
        assert(!l.p.art);
        art->sprite[0].at = k;
        pictures++;
    }
    for (i = 0; i < ((uint32_t *)room)[4]; i++) {        /* partials that point past their end, or more than there is room for */
        uint8_t *t = bank + room[5 + sizeof PATCHES / sizeof *PATCHES + i];
        modal_note *note = (modal_note *)(t + sizeof(bank_table) + sizeof(modal_head));
        if (((bank_table *)t)->levels)
            continue;
        note->partials += 128;
        assert(!ms_bank_sounds(bank, bytes, OWN, N_OWN));
        note->partials -= 128;
        note->at += 40000;
        assert(!ms_bank_sounds(bank, bytes, OWN, N_OWN));
        note->at -= 40000;
        assert(ms_bank_sounds(bank, bytes, OWN, N_OWN));
    }
    for (i = 0; i < sizeof PATCHES / sizeof *PATCHES; i++) {        /* more singers, or more filters, than there are */
        ms_throat *t;
        ms_bank_load(bank, i, OWN, N_OWN, &l);
        if (!l.p.throat)
            continue;
        t = (ms_throat *)((uint8_t *)room + ((const uint8_t *)l.p.throat - (const uint8_t *)room));
        t->layers += MS_LAYER;
        assert(!ms_bank_sounds(bank, bytes, OWN, N_OWN));
        t->layers -= MS_LAYER;
        t->n_eq += MS_EQ + 1;
        assert(!ms_bank_sounds(bank, bytes, OWN, N_OWN));
        t->n_eq -= MS_EQ + 1;
        assert(ms_bank_sounds(bank, bytes, OWN, N_OWN));
        sung++;
    }
    assert(!ms_bank_sounds(0, 0, OWN, N_OWN));
    assert(!ms_bank_sounds(bank, bytes - 4, OWN, N_OWN));
    assert(!ms_bank_sounds(bank, bytes, OWN, 0));       /* an engine without the wavetables it counts on */
    room[1] ^= 16;
    assert(!ms_bank_sounds(bank, bytes, OWN, N_OWN));   /* an engine with other structs */
    printf("%u sounds the same, %u pictures, %u sung\n", (unsigned)(sizeof PATCHES / sizeof *PATCHES), pictures, sung);
    return 0;
}
