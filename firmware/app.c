/* muser on the FM-1: the keys and MIDI play the sounds of the bank in the data area (bank.sh makes it, a computer sends it); PRESET picks one, K1..K4 turn its macros,
 * ALGO its delay, SELECT its reverb, OCT-/OCT+ move the keys. ENV, EDIT, LFO, FX, ARP, GLO and SEQ give K1..K4 other jobs until they are pressed again.
 * REC and PLAY: the loop (engine/msloop.c); SEQ held, and the white keys keep and open eight of them. */
#include "msplay.h"
#include "mstweak.h"
#include "mssong.h"
#include "msart.h"
#include "tables.h"                          /* TABLES[]: the wavetables in the firmware */

#define SOUNDS ((uint32_t)SONG_SOUNDS)                            /* at once: the one the keys play and those of the loop */
static msynth synths[SOUNDS];
static ms_room voices;
static msfx fx PLAT_POOL;
static const plat_file_t BANK = {0x97000u, 0x97000u, APP_BANK_BYTES};      /* one copy: two would halve the room */
#define N_TABLES (sizeof TABLES / sizeof TABLES[0])
static const ms_patch NONE = {.name = "NO SOUNDS", .macro_name = {"", "", "", ""}};
static const uint8_t *bank;
static ms_loaded all_loaded[SOUNDS];
static volatile int32_t nsounds;             /* 0: no bank, or a new one on its way; the audio interrupt then touches neither synth nor flash */
static volatile int32_t sound, next;        /* the one playing, the one asked for: the audio interrupt changes over */
static uint32_t fx_at[2];                    /* where the delay and the reverb are in the chain (the converter sees to both) */
static volatile uint8_t fx_of;               /* whose effects they are: all sounds go through them, and while there is a loop they stay */

/* what the buttons change: the screen's side writes the clicks and the settings, the audio interrupt takes them over */
static ms_play player;
static ms_tweak all_tweaks[SOUNDS];
static int32_t sound_of[SOUNDS];             /* in the bank */
static volatile uint8_t retune, reload, instead;      /* instead: another sound takes the place of this one, in the loop too */
#define synth synths[player.loop.hand]
#define loaded all_loaded[player.loop.hand]
#define tweak all_tweaks[player.loop.hand]

/* what SAVE keeps, in the store of the platform: for each sound what was turned, and what is the same for all sounds */
#define KEPT 120u
static struct { uint32_t magic, n, favourite[16]; play_set play; kept_sound kept[KEPT]; } user;
#define USER_MAGIC 0x3155534Du
_Static_assert(sizeof user <= PLAT_STORE_MAX, "one object of the store");

static uint32_t id_of(const char *s)         /* FNV-1a; never 0 */
{
    uint32_t h = 2166136261u;
    while (*s)
        h = (h ^ (uint8_t)*s++) * 16777619u;
    return h ? h : 1u;
}
static kept_sound *kept(uint32_t id)
{
    uint32_t i;
    for (i = 0; i < user.n; i++)
        if (user.kept[i].id == id)
            return &user.kept[i];
    return 0;
}

/* the songs: in the flash above the update's staging, which neither an update nor a bank touches. Bytes 0xF00..0xF07 of a sector there stay empty (plat.h) */
#include "demo.h"
#define SONGS 8u
static plat_file_t song_file(uint32_t i)
{
    plat_file_t f = {PLAT_XDATA1_LO + 0x2000u * i, PLAT_XDATA1_LO + 0x2000u * i + 0x1000u, 0x1000u};
    return f;
}
#define SONG_ROOM (0xF00u - PLAT_FILE_HEAD)
_Static_assert(SONG_BYTES <= SONG_ROOM && PLAT_XDATA1_LO + 0x2000u * SONGS <= PLAT_XDATA1_HI, "songs fit");
static const song_head *song_at(uint32_t i)  /* 0: none there */
{
    plat_file_t f = song_file(i);
    int n = plat_file_size(&f);
    const void *p = plat_file_data(&f);
    if (n > 0 && song_ok(p, (uint32_t)n))
        return p;
    return !i && song_ok(DEMO, sizeof DEMO) ? (const void *)DEMO : 0;      /* the first place is never empty */
}

/* notes from the keys go to the audio interrupt through a ring: it alone touches the voices */
static volatile uint16_t ring[32];           /* key << 8 | velocity, 0 = released */
static volatile uint32_t ring_in, ring_out;
static volatile uint8_t song_asked;          /* 11..18: keep the loop, 21..28: open one (CC 102); by the main loop */
static volatile uint8_t quiet, asked;        /* asked: a computer wants the load (CC 119) */
static volatile float peak;                  /* the loudest since the picture last asked */
static volatile uint8_t last_note, fresh;    /* fresh: a note the screen has not shown */

static void play(uint32_t key, uint32_t velocity)
{
    if (ring_in - ring_out < 32u) {
        ring[ring_in % 32u] = (uint16_t)(key << 8 | velocity);
        ring_in++;
    }
}
static void note(uint32_t key, uint32_t velocity)
{
    if (velocity)
        play_on(&player, synths, (uint8_t)key, (uint8_t)velocity);
    else
        play_off(&player, synths, (uint8_t)key);
}
static void silence(void)
{
    uint32_t i;
    for (i = 0; i < MS_VOICES; i++) {
        voices.v[i].env[0].stage = 0;
        voices.v[i].held = 0;
    }
    msfx_clear(&fx);
    loop_stop(&player, synths);
    play_clear(&player);
}
static void load(int32_t n, int32_t of, const kept_sound *was)       /* to where the keys play; was: as it is to be set, 0: as SAVE kept it */
{
    ms_patch *p = &loaded.p;
    uint32_t i, hand = player.loop.hand, others = 0;
    *p = NONE;
    if (n < of) {
        ms_bank_load(bank, (uint32_t)n, TABLES, N_TABLES, &loaded);
        was = was ? was : kept(id_of(p->id));
    }
    for (i = 0; i < TW_N; i++)
        tweak.by[i] = was ? was->by[i] : 0;
    tw_open(&tweak, &loaded);
    ms_init(&synth, p);
    for (i = 0; i < SOUNDS; i++)
        others |= i != hand && loop_has(&player.loop, i);
    was = n < of ? was : 0;
    if (!others || fx_of == hand) {
        fx_of = (uint8_t)hand;
        msfx_init(&fx, p->fx, p->n_fx);
        for (i = p->n_fx; i--;)
            if (p->fx[i].type != MS_X_CHORUS)
                fx_at[p->fx[i].type == MS_X_REVERB] = i;
        for (i = 0; was && i < 2u; i++)
            if (was->percent[MS_MACRO + i] <= 100u)
                fx.mix[fx_at[i]] = (float)was->percent[MS_MACRO + i] * 0.01f;
    }
    tw_apply(&tweak, &loaded, &synth, fx_of == hand ? &fx : 0);
    for (i = 0; was && i < MS_MACRO; i++)
        if (was->percent[i] <= 100u)
            synth.macro[i] = (float)was->percent[i] * 0.01f;
    sound_of[hand] = sound = n;
    fresh = 1;
}
/* another sound for the keys. One that is in the loop is there already; the one they leave stays when the loop has notes of it, as long as there is room for one more */
static void change(int32_t n)
{
    uint32_t i, to = player.loop.hand, there = 0;
    for (i = 0; i < SOUNDS && !instead && !there; i++)
        if (sound_of[i] == n && loop_has(&player.loop, i))
            to = i, there = 1;
    for (i = 0; i < SOUNDS && !instead && !there && loop_has(&player.loop, to); i++)
        if (!loop_has(&player.loop, i))
            to = i;
    play_hand(&player, synths, to);
    if (!there) {
        load(n, nsounds, 0);
        return;
    }
    sound = n;
    fresh = 1;
}
static void midi_in(void)
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xF0u, a = (pkt >> 16) & 0x7Fu, b = (pkt >> 24) & 0x7Fu;
        if (st == 0x90u || st == 0x80u)
            note(a, st == 0x90u ? b : 0);
        else if (st == 0xC0u && (int32_t)a < nsounds)
            change(next = (int32_t)a);
        else if (st == 0xE0u)
            synth.bend = ((float)(int32_t)(b << 7 | a) - 8192.0f) * (2.0f / 8192.0f);
        else if (st == 0xD0u)
            synth.pressure = (float)a / 127.0f;
        else if (st == 0xB0u && a == 1u)
            synth.wheel = (float)b / 127.0f;
        else if (st == 0xB0u && (a == 94u || a == 91u))
            fx.mix[fx_at[a == 91u]] = (float)b / 127.0f;
        else if (st == 0xB0u && a == 102u && b <= LOOP_CLEAR)
            player.loop.ask = (uint8_t)b;
        else if (st == 0xB0u && a == 102u)
            song_asked = (uint8_t)b;
        else if (st == 0xB0u && a == 119u)
            asked = 1;
        else if (st == 0xB0u && (a == 120u || a == 123u))
            silence();
    }
}

static void second(uint32_t n) { ms_voices(&voices, 1, n); }     /* the second core's voices */
static void render(float *lr, uint32_t n)
{
    uint32_t i, more = 0;
    int on2;
    ms_begin(&voices);
    for (i = 0; i < SOUNDS; i++)
        more |= synths[i].part_of[1];
    on2 = more && plat_cpu2_on() && plat_cpu2_run(second, n);
    ms_voices(&voices, 0, n);
    if (!on2 || plat_cpu2_wait() != 0)
        second(n);                           /* one core, or the other one gave up: all of it here */
    ms_end(&voices, lr, n);
}

/* everything turned up can be more than the chip manages: then there is a note less at once until a sound is chosen again, rather than gaps */
static void shed(void)
{
    static uint32_t wait, late;
    uint32_t cpu = plat_cpu_pct(), x = plat_xruns();
    int missed = x != late && cpu > 70u;     /* below that it was not the notes */
    late = x;
    if (wait) {
        wait--;
    } else if (missed || cpu > (player.loop.state ? 84u : 92u)) {    /* a loop's sounds strike together: single blocks go further over the average */
        ms_shed(&voices);
        wait = 12;                           /* the load is an average over 16 blocks */
    }
}

static void click(float *lr, uint32_t n)      /* the beats, until the loop is there to play to: a struck resonance, 1000 Hz, the first of a bar 1600 */
{
    static float a, b, turn;
    uint32_t i;
    if (player.loop.beep) {
        turn = player.loop.beep > 1 ? 1.9444f : 1.9758f;
        a = player.loop.beep > 1 ? 0.14f : 0.06f;
        b = 0.0f;
        player.loop.beep = 0;
    }
    for (i = 0; i < n && (a > 1e-5f || a < -1e-5f || b > 1e-5f || b < -1e-5f); i++) {
        float x = turn * a - 0.996f * b;
        b = a;
        a = x;
        lr[2u * i] += x;
        lr[2u * i + 1u] += x;
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static float gain;
    float *const buf = voices.out1[0];       /* free once ms_end has read it, and it may write there */
    float loud = (float)master_q12 * (8388607.0f / 4096.0f);
    float top;
    uint32_t i;
    if (!nsounds) {
        uint32_t pkt;
        int port;
        while (plat_midi_in(&pkt, &port))
            ;
        ring_out = ring_in;
        memset(lr, 0, 2u * n * sizeof *lr);
        return;
    }
    if (quiet) {
        quiet = 0;
        silence();
    }
    if (next != sound)
        change(next);
    if (reload) {
        reload = retune = 0;
        load(sound, nsounds, 0);
    }
    if (retune) {
        retune = 0;
        for (i = 0; i < SOUNDS; i++)
            if (i == fx_of || i == player.loop.hand)
                tw_apply(&all_tweaks[i], &all_loaded[i], &synths[i], i == fx_of ? &fx : 0);
    }
    for (; ring_out != ring_in; ring_out++)
        note(ring[ring_out % 32u] >> 8, ring[ring_out % 32u] & 0x7Fu);
    midi_in();
    shed();
    play_tick(&player, synths, n);           /* shortcut: an arpeggio's notes start on a block, up to 6 ms off; split the block if it is ever heard */
    if (player.last != 255) {
        last_note = player.last;
        player.last = 255;
        fresh = 1;
    }
    render(buf, n);
    msfx_render(&fx, buf, n);
    click(buf, n);
    top = peak;
    for (i = 0; i < 2u * n; i++) {
        float x = buf[i], a = x < 0.0f ? -x : x;
        top = a > top ? a : top;
        if (!(i & 1u))
            gain += (loud - gain) * 0.004f;  /* turning MASTER does not click */
        if (a > 0.7f) {                      /* chords can pass full scale: bend towards it, never beyond */
            a = (a - 0.7f) / 0.3f;
            a = 0.7f + 0.3f * a / (1.0f + a);
            x = x < 0.0f ? -a : a;
        }
        lr[i] = (int32_t)(x * gain);
    }
    peak = top;
}
void app_panic(void) { quiet = 1; }

/* ---- screen and controls ---- */
static struct {
    uint32_t keys, btn;
    uint8_t note[NKEYS];
    int8_t octave;
    uint8_t redraw;
    uint32_t shown, peak;
    int32_t sound;                           /* whose range the octave was set for */
    const char *tell;                        /* over the picture for a while: what was turned (0: nothing), its value */
    int32_t value;
    uint32_t told;
    uint32_t touched;                        /* when something was last played or turned */
    uint8_t dark;
    uint8_t page, painted;                   /* PAGE_..: the one asked for, the one on the screen */
    uint8_t loop;                            /* its state, as last told */
    uint8_t arp;                             /* the mode ARP held turns on again */
    uint8_t songs;                           /* the keys pick a song, not a sound */
    uint8_t held;                            /* the button that is down has done its work already */
    uint32_t since, mute, key_since;         /* when it went down; keys that pick a favourite, and when the last one did */
} ui;
enum { PAGE_NONE, PAGE_ENV, PAGE_EDIT, PAGE_LFO, PAGE_FX, PAGE_ARP, PAGE_GLO, PAGE_INFO, PAGE_SEL, PAGE_LOOP, PAGE_SONGS };
#define NO_VALUE INT32_MIN

/* the picture of the sound (msart.h), for those that have one */
#define STRIP 24u                            /* rows of the screen sent at once */
static ms_scene scene PLAT_POOL;
static uint32_t picture[ART_SIZE * ART_SIZE / 4] PLAT_POOL;
static const ms_art *shown_art;              /* 0: the screen has the bars */
static uint32_t strip_sum[240u / STRIP], lower, drawn;

static void tell(const char *what, int32_t value)
{
    ui.tell = what;
    ui.value = value;
    ui.told = ui.touched = plat_ms();
    ui.redraw = 1;
}

static void to_range(void)                   /* the keys start in the middle of the sound's range */
{
    int32_t off;
    ui.sound = sound;
    off = (synth.p->low + synth.p->high) / 2 - 66;
    ui.octave = (int8_t)clamp((off + (off < 0 ? -6 : 6)) / 12, -3, 2);
    ui.peak = 0;
    tell("", 0);                             /* its name */
}
static void bank_open(void)
{
    int bytes = plat_file_size(&BANK);
    uint32_t n;
    bank = plat_file_data(&BANK);
    n = bytes > 0 ? ms_bank_sounds(bank, (uint32_t)bytes, TABLES, N_TABLES) : 0;
    next = 0;
    load(0, (int32_t)n, 0);                    /* the first sound in place before the interrupt may play it */
    nsounds = (int32_t)n;
    to_range();
}
static void none(void)                       /* no sound anywhere, and no loop: it is made of sounds of the bank */
{
    uint32_t i;
    player.loop.n = 0;
    player.loop.state = LOOP_EMPTY;
    play_clear(&player);
    ms_open(&voices, synths, SOUNDS);
    for (i = SOUNDS; i--;) {
        player.loop.hand = (uint8_t)i;
        load(0, 0, 0);
    }
}
static void bank_close(void)                 /* nothing may read the bank while the flash changes */
{
    nsounds = 0;
    none();
    shown_art = 0;
    last_note = 0;
}
/* the bytes of a play_set */
static const uint8_t LEAST[8] = {0, 0, 1, 0, 0, 0, 40, 0}, MOST[8] = {ARP_MODES - 1, PLAY_RATES - 1, 4, 1, 11, PLAY_SCALES - 1, 240, CHORDS - 1};
static void user_open(void)
{
    uint32_t i, ok;
    play_init(&player);
    ok = plat_store_load(OBJ_USER, &user, sizeof user) == (int)sizeof user && user.magic == USER_MAGIC && user.n <= KEPT;
    for (i = 0; i < 8u; i++)
        ok &= ((const uint8_t *)&user.play)[i] >= LEAST[i] && ((const uint8_t *)&user.play)[i] <= MOST[i];
    if (!ok) {
        memset(&user, 0, sizeof user);
        user.magic = USER_MAGIC;
        user.play = player.was;
    }
    player.set = user.play;
    ui.arp = user.play.mode ? user.play.mode : ARP_UP;
}
void app_init(void)
{
    user_open();
    none();
    bank_open();
    plat_cpu2_set(1);                        /* render() asks whether it runs */
}

static char *put(char *d, const char *s)
{
    while (*s)
        *d++ = *s++;
    *d = 0;
    return d;
}
static char *put_int(char *d, int32_t v)
{
    char t[12];
    int n = 0;
    if (v < 0) {
        *d++ = '-';
        v = -v;
    }
    do
        t[n++] = (char)('0' + v % 10);
    while ((v /= 10));
    while (n)
        *d++ = t[--n];
    *d = 0;
    return d;
}

static uint32_t percent(float x) { return (uint32_t)(x * 100.0f + 0.5f); }
static void keep(const char *done) { tell(plat_store_save(OBJ_USER, &user, sizeof user) ? "NOT SAVED" : done, NO_VALUE); }
static void forget(uint32_t i)
{
    for (user.n--; i < user.n; i++)
        user.kept[i] = user.kept[i + 1];
}
static void as_it_is(kept_sound *k, uint32_t i, uint32_t added)      /* sound i as it is turned now */
{
    uint32_t j;
    k->id = id_of(all_loaded[i].p.id);
    for (j = 0; j < TW_N; j++)
        k->by[j] = all_tweaks[i].by[j];
    for (j = 0; j < MS_MACRO + 2u; j++)
        if (j < MS_MACRO || fx_of == i || added)     /* else its own, kept before */
            k->percent[j] = (uint8_t)percent(j < MS_MACRO ? synths[i].macro[j] : fx.mix[fx_at[j - MS_MACRO]]);
}
static void save(void)
{
    uint32_t id = id_of(loaded.p.id), added = 0;
    kept_sound *k = kept(id);
    if (!k) {
        added = 1;
        if (user.n == KEPT)                  /* full: the one not saved for longest goes */
            forget(0);
        k = &user.kept[user.n++];
    }
    as_it_is(k, player.loop.hand, added);
    user.play = player.set;
    keep("SAVED");
}
static void as_made(void)                    /* the sound as it came */
{
    kept_sound *k = kept(id_of(loaded.p.id));
    if (k) {
        forget((uint32_t)(k - user.kept));
        keep("AS MADE");
    } else {
        tell("AS MADE", NO_VALUE);
    }
    reload = 1;
}
static int32_t find_sound(uint32_t id)       /* in the bank; -1: not there */
{
    int32_t n;
    for (n = 0; n < nsounds; n++)
        if (id_of(ms_bank_id(bank, (uint32_t)n)) == id)
            return n;
    return -1;
}
static uint32_t crc(uint32_t c, const void *from, uint32_t n)        /* zlib's */
{
    const uint8_t *b = from;
    uint32_t k;
    for (c = ~c; n--; )
        for (c ^= *b++, k = 0; k < 8u; k++)
            c = c >> 1 ^ (c & 1u ? 0xEDB88320u : 0u);
    return ~c;
}
static void song_keep(uint32_t at)
{
    const ms_loop *l = &player.loop;
    const plat_file_t f = song_file(at);
    song_head h = {.magic = SONG_MAGIC, .tempo = player.set.tempo, .grid = (uint8_t)(l->grid | l->down << 3), .effects = fx_of, .hand = l->hand};
    song_note e[16];
    uint32_t i, sum, to = sizeof h, bad;
    if (l->state == LOOP_FIRST || l->state == LOOP_ARMED || !l->n) {
        tell("NO LOOP", NO_VALUE);
        return;
    }
    h.length = (uint16_t)l->length;
    h.notes = (uint16_t)l->n;
    for (i = 0; i < SOUNDS; i++)
        if (i == fx_of || loop_has(l, i))
            as_it_is(&h.sound[i], i, 1);
    sum = crc(0, &h, sizeof h);
    bad = plat_file_begin(&f, sizeof h + h.notes * sizeof *e) || plat_file_write(&f, 0, &h, sizeof h);
    for (i = 0; i < h.notes && !bad; i++) {
        const loop_note *q = &l->note[i];
        song_note *x = &e[i % 16u];
        x->at = (uint16_t)(q->at < h.length ? q->at : h.length - 1u);
        x->length = q->length ? q->length : 1u;      /* its key is still down */
        x->note = q->note;
        x->velocity = q->velocity;
        x->layer = q->layer;
        x->sound = q->sound;
        if (i % 16u == 15u || i + 1u == h.notes) {
            uint32_t n = (i % 16u + 1u) * sizeof *e;
            sum = crc(sum, e, n);
            bad = (uint32_t)(plat_file_write(&f, to, e, n) != 0);
            to += n;
        }
    }
    tell(bad || plat_file_commit(&f, to, sum) ? "NOT KEPT" : "LOOP KEPT", NO_VALUE);
}
static void song_open(uint32_t at)
{
    const song_head *h = song_at(at);
    const song_note *e = (const void *)(h + 1);
    ms_loop *l = &player.loop;
    int32_t all = nsounds, in[SONG_SOUNDS], first = -1;
    uint32_t i, lost = 0;
    if (!h) {
        tell("EMPTY", NO_VALUE);
        return;
    }
    for (i = 0; i < SOUNDS; i++) {
        in[i] = h->sound[i].id ? find_sound(h->sound[i].id) : -1;
        lost |= h->sound[i].id && in[i] < 0;
    }
    nsounds = 0;                             /* the audio interrupt keeps away meanwhile */
    none();
    for (i = 0; i < h->notes; i++)
        if (in[e[i].sound] >= 0) {
            const loop_note x = {.at = e[i].at, .length = e[i].length, .note = e[i].note, .velocity = e[i].velocity, .layer = e[i].layer, .sound = e[i].sound & 15u};
            l->note[l->n++] = x;
        }
    l->length = h->length;
    l->grid = h->grid & 7;
    l->down = h->grid >> 3;
    player.set.tempo = h->tempo;
    fx_of = h->effects;
    for (i = 1; i <= SOUNDS; i++) {          /* the one at the keys last */
        uint32_t k = (h->hand + i) % SOUNDS;
        if (in[k] >= 0) {
            l->hand = (uint8_t)k;
            load(first = in[k], all, &h->sound[k]);
        }
    }
    if (first < 0)
        load(first = 0, all, 0);
    next = first;
    if (l->n) {
        l->state = LOOP_STOPPED;
        l->ask = LOOP_PLAY;
    }
    ui.loop = LOOP_PLAYING;                  /* not told: */
    to_range();
    nsounds = all;
    tell(lost ? "SOUNDS MISSING" : "LOOP", lost ? NO_VALUE : (int32_t)at + 1);
}
static int32_t favourite(uint32_t i)         /* the sound on a white key: the one kept there, or as many sounds into the bank; -1: none */
{
    if (!user.favourite[i])
        return (int32_t)i < nsounds ? (int32_t)i : -1;
    return find_sound(user.favourite[i]);
}
static int32_t white(uint32_t k)             /* which white key it is, from the left; -1: a black one */
{
    uint32_t i;
    int32_t n = 0;
    for (i = 0; i < k; i++)
        n += !(0x252A52Au >> i & 1u);
    return 0x252A52Au >> k & 1u ? -1 : n;
}
/* a button that does one thing tapped and another held: 1 when it was tapped, 2 once it is held long enough */
static int pressed(uint32_t b, uint32_t btn, uint32_t now, uint32_t ms)
{
    uint32_t bit = 1u << b;
    if (btn & ~ui.btn & bit) {
        ui.since = now;
        ui.held = 0;
    } else if (btn & bit && !ui.held && now - ui.since >= ms) {
        ui.held = 1;
        return 2;
    }
    return ui.btn & ~btn & bit && !ui.held;
}
static void buttons(uint32_t btn, uint32_t now)
{
    static const uint8_t PAGE[5] = {B_ENV, B_EDIT, B_LFO, B_FX, B_GLO}, OPENS[5] = {PAGE_ENV, PAGE_EDIT, PAGE_LFO, PAGE_FX, PAGE_GLO};
    uint32_t i, page = ui.page;
    int how;
    for (i = 0; i < 5u; i++)
        if (btn & ~ui.btn & 1u << PAGE[i])
            page = page == OPENS[i] ? PAGE_NONE : OPENS[i];
    if ((how = pressed(B_ARP, btn, now, 500)) == 1) {
        page = page == PAGE_ARP ? PAGE_NONE : PAGE_ARP;
    } else if (how) {
        player.set.mode = player.set.mode ? ARP_OFF : ui.arp;
        tell(player.set.mode ? "ARP ON" : "ARP OFF", NO_VALUE);
    }
    if ((how = pressed(B_HOME, btn, now, 800)) == 1) {
        page = page ? PAGE_NONE : PAGE_INFO;
    } else if (how) {
        quiet = 1;
        tell("SILENCE", NO_VALUE);
    }
    if (nsounds && (how = pressed(B_SAVE, btn, now, 1000))) {
        if (how == 1)
            save();
        else
            as_made();
    }
    if ((how = pressed(B_SEQ, btn, now, 350)) == 1)
        page = page == PAGE_LOOP ? PAGE_NONE : PAGE_LOOP;
    else if (how)
        ui.redraw = 1;                       /* the songs, as long as it is down */
    if (nsounds && (how = pressed(B_REC, btn, now, 800)))
        player.loop.ask = how == 1 ? LOOP_REC : LOOP_UNDO;
    if (nsounds && btn & ~ui.btn & 1u << B_PLAY) {       /* at once: it is played to */
        player.loop.ask = LOOP_PLAY;
        if (!player.loop.state)
            tell("NO LOOP", NO_VALUE);
    }
    if (nsounds && pressed(B_PLAY, btn, now, 1000) == 2)
        player.loop.ask = LOOP_CLEAR;
    if (page != ui.page) {
        ui.page = (uint8_t)page;
        ui.redraw = 1;
    }
}
static ms_tweak *turned(uint32_t i) { return i >= TW_TIME ? &all_tweaks[fx_of] : &tweak; }      /* the effects are one sound's for all */
static void knob(uint32_t k, int32_t e)
{
    ui.touched = plat_ms();
    if (ui.page >= PAGE_ENV && ui.page <= PAGE_FX) {
        k += (ui.page - PAGE_ENV) * 4u;
        ms_tweak *t = turned(k);
        t->by[k] = tw_turned(t, k, e);
        retune = 1;
    } else if (ui.page == PAGE_ARP || ui.page == PAGE_GLO) {
        volatile uint8_t *set = (volatile uint8_t *)&player.set;
        k += (ui.page - PAGE_ARP) * 4u;
        set[k] = (uint8_t)clamp((int32_t)set[k] + e, LEAST[k], MOST[k]);
        if (!k && set[k])
            ui.arp = set[k];
    } else if (ui.page == PAGE_LOOP) {
        if (k == 0)
            player.set.tempo = (uint8_t)clamp(player.set.tempo + e, LEAST[6], MOST[6]);
        else if (k == 1)
            player.loop.grid = (uint8_t)clamp(player.loop.grid + e, 0, LOOP_GRIDS - 1);
        else if (k == 2)
            player.loop.click = e > 0;
        else
            player.loop.down = (uint8_t)clamp(player.loop.down - e, 0, LOOP_DOWN);
    } else if (k < synth.p->n_macro) {
        int32_t at = clamp((int32_t)percent(synth.macro[k]) + 2 * e, 0, 100);
        synth.macro[k] = (float)at * 0.01f;
        tell(synth.p->macro_name[k], at);
        return;
    }
    ui.redraw = 1;
}
static void loop_told(void)                  /* what the loop has come to, and while it is first recorded the bar */
{
    static const char *const SAYS[6] = {"LOOP GONE", "STOPPED", "REC: PLAY", "", "LOOP", "OVERDUB"};
    const ms_loop *l = &player.loop;
    uint32_t state = l->state;
    static int32_t n;
    int32_t m = state == LOOP_FIRST ? l->at / LOOP_BAR + 1 : state == LOOP_ARMED ? 0 : (int32_t)l->n;
    if (l->full) {
        player.loop.full = 0;
        tell("LOOP FULL", NO_VALUE);
    } else if (state == LOOP_FIRST && (m != n || state != ui.loop)) {
        tell("REC BAR", m);
    } else if (state != ui.loop) {
        tell(SAYS[state], NO_VALUE);
    } else if (m < n) {
        tell("UNDONE", NO_VALUE);
    }
    n = m;
    ui.loop = (uint8_t)state;
}
static void lights(uint32_t btn, uint32_t keys)
{
    static const uint8_t PAGE[PAGE_LOOP + 1] = {B_HOME, B_ENV, B_EDIT, B_LFO, B_FX, B_ARP, B_GLO, B_HOME, B_SEL, B_SEQ};
    uint32_t dim = 0, k, loop = player.loop.state;
    if (ui.page)
        btn |= 1u << PAGE[ui.page];
    if (player.set.mode)
        btn |= 1u << B_ARP;
    if (ui.octave)
        btn |= 1u << (ui.octave > 0 ? B_OCTUP : B_OCTDN);
    for (k = 0; k < NKEYS; k++)
        if (btn >> B_SEQ & 1u ? white(k) >= 0 && white(k) < (int32_t)SONGS && song_at((uint32_t)white(k))
            : btn >> B_SEL & 1u ? white(k) >= 0 && favourite((uint32_t)white(k)) >= 0
                              : player.set.scale && PLAY_SCALE[player.set.scale] >> ((uint32_t)(65 + (int32_t)k + 12 * ui.octave - player.set.key) % 12u) & 1u)
            dim |= 1u << k;
    btn &= ~(1u << B_PLAY);                  /* its red one; the green one glows when there is a loop */
    if (loop >= LOOP_PLAYING)
        btn |= LED_PLAY_GREEN;
    if (loop == LOOP_FIRST || loop == LOOP_OVER || (loop == LOOP_ARMED && player.loop.at % LOOP_BEAT < LOOP_BEAT / 2))
        btn |= 1u << B_REC;
    plat_lights(btn, keys, ~btn & ~(1u << B_PLAY | (loop ? 0u : LED_PLAY_GREEN)), dim & ~keys, 2);
}
static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k, now = plat_ms();
    int32_t e;
    touch_poll();
    keys = touch_keys();
    buttons(btn, now);
    instead = ui.page == PAGE_LOOP;
    if ((btn ^ ui.btn) & (1u << B_SEL | 1u << B_SEQ))
        ui.redraw = 1;
    for (k = 0; k < NKEYS; k++) {            /* key 0 is F3, MIDI 53 */
        uint32_t bit = 1u << k, v;
        if (ui.mute & keys & bit && nsounds && white(k) >= 0 && ui.key_since && now - ui.key_since >= 800u) {      /* with SEL or SEQ, and held: this sound, or the loop, goes there */
            ui.key_since = 0;
            if (!ui.songs) {
                user.favourite[white(k)] = id_of(loaded.p.id);
                keep("KEPT");
            } else if (white(k) < (int32_t)SONGS) {
                song_keep((uint32_t)white(k));
            }
        }
        if (!((keys ^ ui.keys) & bit))
            continue;
        ui.redraw = 1;
        if (keys & bit && btn & (1u << B_SEL | 1u << B_SEQ)) {
            ui.songs = btn >> B_SEQ & 1u;
            ui.held |= ui.songs;             /* SEQ has done its work */
            ui.mute |= bit;
            ui.key_since = now ? now : 1u;
        } else if (keys & bit) {
            v = touch_vel(k);
            ui.note[k] = (uint8_t)(53 + (int32_t)k + 12 * ui.octave);
            play(ui.note[k], v ? v : 1u);
            plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)ui.note[k] << 16 | (v ? v : 1u) << 24, TO_USB);
        } else if (ui.mute & bit) {
            ui.mute &= ~bit;
            if (!ui.key_since || !nsounds || white(k) < 0)
                continue;
            if (ui.songs && white(k) < (int32_t)SONGS)
                song_open((uint32_t)white(k));
            else if (!ui.songs && (e = favourite((uint32_t)white(k))) >= 0)
                next = e;
        } else {
            play(ui.note[k], 0);
            plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)ui.note[k] << 16, TO_USB);
        }
    }
    e = (int32_t)((btn & ~ui.btn) >> B_OCTUP & 1u) - (int32_t)((btn & ~ui.btn) >> B_OCTDN & 1u);
    if (e) {
        ui.octave = (int8_t)clamp(ui.octave + e, -3, 2);
        tell("OCTAVE", ui.octave);
    }
    if (ui.sound != sound)
        to_range();
    if ((e = plat_enc(EN_PRESET)) && nsounds)
        next = ((next + e) % nsounds + nsounds) % nsounds;
    for (k = 0; k < 4u; k++)
        if ((e = plat_enc(EN_K1 + (int)k)))
            knob(k, e);
    for (k = 0; k < 2u; k++)
        if ((e = plat_enc(k ? EN_SELECT : EN_ALGO))) {
            int32_t at = clamp((int32_t)percent(fx.mix[fx_at[k]]) + 2 * e, 0, 100);
            fx.mix[fx_at[k]] = (float)at * 0.01f;
            tell(k ? "REVERB" : "DELAY", at);
        }
    if (keys | btn | ui.keys | ui.btn)
        ui.touched = now;
    ui.keys = keys;
    ui.btn = btn;
    loop_told();
    lights(btn, keys);
}
void app_input_only(void) { input(); }
void app_say(const char *a, const char *b) { ann_say(a, b, ANN_NOW); }

static const char *const KEY_NAME[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static char *put_tenths(char *d, float x)
{
    int32_t v = (int32_t)(x * 10.0f + 0.5f);
    return put_int(put(put_int(d, v / 10), "."), v % 10);
}
static void put_value(char *d, uint32_t i)   /* of a setting of the sound, as it is now */
{
    float x = tw_value(turned(i), i);
    switch (tw_unit(i)) {
    case TW_SECONDS:
        if (x < 1.0f)
            put(put_int(d, (int32_t)(x * 1000.0f + 0.5f)), " ms");
        else
            put(put_tenths(d, x), " s");
        break;
    case TW_HERTZ:
        if (x >= 1000.0f)
            put(put_tenths(d, x * 0.001f), " k");
        else if (x >= 40.0f)
            put_int(d, (int32_t)(x + 0.5f));
        else
            put_tenths(d, x);
        break;
    case TW_TIMES: put_tenths(put(d, "X "), x); break;
    case TW_CENTS: put(put_int(d, (int32_t)percent(x)), " C"); break;
    default: put_int(d, (int32_t)percent(x));
    }
}
static void draw_sel(void)                   /* the favourites, as the white keys lie: 1..8 left, 9..16 right */
{
    char t[24];
    uint32_t i;
    for (i = 0; i < 16u; i += 2u) {          /* a row at a time */
        uint32_t k, row = i / 2u;
        cv_begin(240, 30, C_BLACK);
        for (k = 0; k < 2u; k++) {
            uint32_t key = row + 8u * k;
            int32_t n = favourite(key), x = 8 + 118 * (int32_t)k;
            put_int(t, (int32_t)key + 1);
            cv_text(x, 9, &FONT_XS, t, n == sound ? C_HI : C_GRAY);
            if (n >= 0) {                    /* what fits in half the screen */
                const char *name = ms_bank_name(bank, (uint32_t)n);
                uint32_t c;
                for (c = 0; c < sizeof t - 1u && name[c]; c++) {
                    t[c] = name[c];
                    t[c + 1u] = 0;
                    if (text_w(&FONT_XS, t) > 94) {
                        t[c] = 0;
                        break;
                    }
                }
                cv_text(x + 18, 9, &FONT_XS, t, n == sound ? C_HI : user.favourite[key] ? C_WHITE : C_GRAY);
            }
        }
        cv_blit(0, (int)(row * 30u));
        input();
    }
}
static void draw_songs(void)
{
    char t[40], *d;
    uint32_t i, k, n;
    for (i = 0; i < SONGS; i++) {
        const song_head *h = song_at(i);
        cv_begin(240, 30, C_BLACK);
        put_int(t, (int32_t)i + 1);
        cv_text(8, 9, &FONT_XS, t, h ? C_HI : C_GRAY);
        if (h) {
            put(put_int(put(put_int(t, h->length / LOOP_BAR), " X "), h->tempo), "");
            cv_text(26, 9, &FONT_XS, t, C_GRAY);
            for (*(d = t) = 0, k = 0; k < SOUNDS; k++) {             /* the names, as many as there is room for */
                int32_t at = h->sound[k].id ? find_sound(h->sound[k].id) : -1;
                const char *name = at < 0 ? h->sound[k].id ? "?" : "" : ms_bank_name(bank, (uint32_t)at);
                if (*name && d > t)
                    *d++ = ' ', *d = 0;
                for (n = 0; name[n] && d < t + sizeof t - 2; n++) {
                    d[0] = name[n];
                    d[1] = 0;
                    if (text_w(&FONT_XS, t) > 160) {
                        *d = 0;
                        break;
                    }
                    d++;
                }
            }
            cv_text(74, 9, &FONT_XS, t, C_WHITE);
        }
        cv_blit(0, (int)(i * 30u));
        input();
    }
}
static void draw(uint32_t now)               /* four bars, in the order of the knobs: the macros, or those of a page */
{
    static const char *const TITLE[7] = {"ENVELOPE", "EDIT", "LFO", "EFFECTS", "ARPEGGIO", "GLOBAL", "LOOP"};
    static const char *const KNOB[28] = {"ATTACK", "DECAY", "SUSTAIN", "RELEASE", "CUTOFF", "RESO", "DRIVE", "LEVEL", "VIBRATO", "SPEED", "WOBBLE", "SPEED",
                                         "TIME", "REPEAT", "REVERB", "CHORUS", "MODE", "RATE", "OCTAVES", "HOLD", "KEY", "SCALE", "TEMPO", "CHORD", "TEMPO", "GRID", "CLICK", "VOLUME"};
    static const char *const MODE[ARP_MODES] = {"OFF", "UP", "DOWN", "UP-DN", "RANDOM", "PLAYED"}, *const RATE[PLAY_RATES] = {"1/4", "1/8", "1/8 T", "1/16", "1/16 T", "1/32"},
                      *const SCALE[PLAY_SCALES] = {"ALL", "MAJOR", "MINOR", "PENTA", "PENTA-", "BLUES", "DORIAN", "MIXO", "HARMON", "PHRYG"},
                      *const GRID[LOOP_GRIDS] = {"OFF", "1/8", "1/8 T", "1/16", "1/16 T", "1/32"}, *const CHORD[CHORDS] = {"OFF", "FIFTH", "TRIAD", "SUS4", "7TH", "9TH"};
    uint32_t i, page = ui.page >= PAGE_ENV && ui.page <= PAGE_GLO ? ui.page : ui.page == PAGE_LOOP ? 7u : 0u, first = (page - 1u) * 4u;
    const play_set set = player.set;
    char t[40], *d;
    cv_begin(240, 60, C_BLACK);
    if (!nsounds)
        put(t, "GET SOUNDS: FM-1.ABIG.FUN");
    else if (ui.tell && ui.value == NO_VALUE && now - ui.told < 1500u)
        put(t, ui.tell);
    else if (page)
        put(t, TITLE[page - 1u]);
    else
        put_int(put(put_int(t, sound + 1), " / "), nsounds);
    cv_text(10, 6, &FONT_XS, t, C_HI);
    cv_text(10, 26, &FONT_B, synth.p->name, C_WHITE);
    if (last_note) {
        put_int(put(t, KEY_NAME[last_note % 12]), last_note / 12 - 1);
        cv_text(230 - text_w(&FONT_B, t), 2, &FONT_B, t, ui.keys ? C_HI : C_GRAY);
    }
    cv_blit(0, 0);
    input();
    cv_begin(240, 130, C_BLACK);
    for (i = 0; i < (page ? 4u : synth.p->n_macro); i++) {
        int32_t x = 10 + (int32_t)i * 57, v = 0;
        const char *name = page ? KNOB[first + i] : synth.p->macro_name[i];
        if (!page) {
            v = (int32_t)percent(synth.macro[i]);
            put_int(t, v);
        } else if (page <= PAGE_FX) {
            v = (int32_t)percent(tw_place(turned(first + i), first + i));
            put_value(t, first + i);
        } else {
            switch (first + i - 16u) {
            case 0: v = set.mode * 100 / (ARP_MODES - 1); put(t, MODE[set.mode]); break;
            case 1: v = set.rate * 100 / (PLAY_RATES - 1); put(t, RATE[set.rate]); break;
            case 2: v = (set.octaves - 1) * 100 / 3; put_int(t, set.octaves); break;
            case 3: v = set.hold * 100; put(t, set.hold ? "ON" : "OFF"); break;
            case 4: v = set.key * 100 / 11; put(t, KEY_NAME[set.key]); break;
            case 5: v = set.scale * 100 / (PLAY_SCALES - 1); put(t, SCALE[set.scale]); break;
            case 9: v = player.loop.grid * 100 / (LOOP_GRIDS - 1); put(t, GRID[player.loop.grid]); break;
            case 10: v = player.loop.click * 100; put(t, player.loop.click ? "ON" : "OFF"); break;
            case 11: v = 100 - player.loop.down * 100 / LOOP_DOWN; put_int(t, v); break;
            case 8:
            case 6: v = (set.tempo - 40) / 2; put_int(t, set.tempo); break;
            default: v = set.chord * 100 / (CHORDS - 1); put(t, CHORD[set.chord]);
            }
        }
        cv_rect(x, 4, 48, 90, C_LINE);
        cv_rect(x, 94 - v * 90 / 100, 48, v * 90 / 100, C_HI);
        cv_text(x, 98, &FONT_XS, name, C_WHITE);
        cv_text(x, 112, &FONT_XS, t, C_GRAY);
    }
    cv_blit(0, 62);
    input();
    cv_begin(240, 17, C_BLACK);
    d = put_int(put(t, "DELAY "), (int32_t)percent(fx.mix[fx_at[0]]));
    put_int(put(d, "   REVERB "), (int32_t)percent(fx.mix[fx_at[1]]));
    cv_text(10, 1, &FONT_XS, t, C_WHITE);
    cv_blit(0, 192);
    cv_begin(240, 24, C_BLACK);
    d = put_int(put(t, "OCT "), ui.octave);
    d = put_int(put(d, "   CPU "), (int32_t)plat_cpu_pct());
    d = put_int(put(d, "% MAX "), (int32_t)ui.peak);
    put_int(put(d, "%  XRUN "), (int32_t)plat_xruns());
    cv_text(10, 4, &FONT_XS, t, C_GRAY);
    cv_blit(0, 210);
}
static void shadowed(int32_t x, int32_t y, const felucca_font_t *f, const char *s)
{
    cv_text(x + 2, y + 2, f, s, C_BLACK);
    cv_text(x, y, f, s, C_WHITE);
}
/* half of the screen at a time, so 30 pictures a second; the keys are read between the strips */
static void draw_art(const ms_art *a, uint32_t now)
{
    uint32_t i, k, telling = ui.tell && now - ui.told < 1500u;
    char t[24];
    if (a != shown_art) {
        art_open(&scene, a);
        for (i = 0; i < 240u / STRIP; i++)
            strip_sum[i] = 0;
        shown_art = a;
        drawn = now;
        lower = 0;
    }
    if (!lower) {
        art_in in;
        in.loud = peak;
        peak = 0.0f;
        for (i = 0; i < MS_MACRO; i++)
            in.knob[i] = synth.macro[i];
        in.knob[ART_BY_DELAY] = fx.mix[fx_at[0]];
        in.knob[ART_BY_REVERB] = fx.mix[fx_at[1]];
        in.knob[ART_BY_WHEEL] = synth.wheel;
        for (i = 0; i < ART_VOICES; i++) {
            const ms_voice *v = ms_note(&synth, i);
            in.v[i].key = v ? v->key : 0;
            in.v[i].held = v ? v->held : 0;
            in.v[i].order = v ? v->order : 0;
        }
        art_frame(&scene, (uint8_t *)picture, (float)(now - drawn) * 0.001f, &in);
        drawn = now;
        input();
    }
    for (k = lower * (120u / STRIP); k < (lower + 1u) * (120u / STRIP); k++) {
        int32_t y = -(int32_t)(k * STRIP);
        uint32_t sum;
        cv_begin(240, STRIP, C_BLACK);
        sum = art_strip(a, (uint8_t *)picture, k * (STRIP / 2u), STRIP / 2u, cv_px);
        if (telling && k >= 192u / STRIP) {
            if (*ui.tell) {
                *t = 0;
                if (ui.value != NO_VALUE)
                    put_int(t, ui.value);
                shadowed(10, y + 204, &FONT_B, ui.tell);
                shadowed(230 - text_w(&FONT_B, t), y + 204, &FONT_B, t);
                sum += (uint32_t)(ui.value + 9) * 16777619u;
            } else {
                put_int(put(put_int(t, sound + 1), " / "), nsounds);
                shadowed(10, y + 194, &FONT_XS, t);
                shadowed(10, y + 208, &FONT_B, synth.p->name);
            }
            sum ^= (uint32_t)(uintptr_t)ui.tell + 1u;
        }
        if (sum != strip_sum[k]) {
            strip_sum[k] = sum;
            cv_blit(0, k * STRIP);
        }
        input();
    }
    lower ^= 1u;
}
void app_ui_init(void)
{
    touch_on(1);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    shown_art = 0;
    ui.redraw = 1;
    ui.touched = plat_ms();
}
/* a minute with nothing touched and nothing heard: black. The light behind it stays: with plat_backlight at its least the FM-1 reads no key and no button, only the knobs */
#define DARK_AFTER 60000u
static void rest(void)
{
    uint32_t i, dark;
    for (i = 0; i < MS_VOICES; i++)
        if (voices.v[i].env[0].stage)
            ui.touched = plat_ms();
    dark = plat_ms() - ui.touched > DARK_AFTER;
    if (dark == ui.dark)
        return;
    ui.dark = (uint8_t)dark;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    shown_art = 0;
    ui.redraw = 1;
}
void app_frame(void)
{
    uint32_t now = plat_ms(), cpu = plat_cpu_pct(), page;
    input();
    rest();
    ann_tick(now);
    if (cpu > ui.peak)
        ui.peak = cpu;
    if (song_asked && nsounds) {
        uint32_t what = song_asked / 10u, at = song_asked % 10u - 1u;
        song_asked = 0;
        if (at < SONGS && what == 1u)
            song_keep(at);
        else if (at < SONGS && what == 2u)
            song_open(at);
    }
    if (asked) {                             /* answered as CC 117, the second core's stack used in 64 bytes (0: that core is off), CC 119, the load in %, and CC 118, the xruns (to 127) */
        uint32_t deep = plat_cpu2_on() ? plat_cpu2_stack() / 64u : 0;
        asked = 0;
        plat_midi_send(0x0Bu | 0xB0u << 8 | 117u << 16 | (deep < 127u ? deep : 127u) << 24, TO_USB);
        plat_midi_send(0x0Bu | 0xB0u << 8 | 119u << 16 | (cpu < 127u ? cpu : 127u) << 24, TO_USB);
        cpu = plat_xruns();
        plat_midi_send(0x0Bu | 0xB0u << 8 | 118u << 16 | (cpu < 127u ? cpu : 127u) << 24, TO_USB);
    }
    if (ui.dark)
        return;
    page = nsounds && ui.btn >> B_SEL & 1u ? PAGE_SEL : nsounds && ui.btn >> B_SEQ & 1u && ui.held ? PAGE_SONGS : ui.page;
    if (!page && synth.p->art && nsounds) {
        ui.painted = PAGE_NONE;
        draw_art(synth.p->art, now);
        return;
    }
    if (shown_art || (page != ui.painted && (page == PAGE_SEL || page == PAGE_SONGS || ui.painted == PAGE_SEL || ui.painted == PAGE_SONGS))) {
        lcd_fill(0, 0, 240, 240, C_BLACK);
        shown_art = 0;
        ui.redraw = 1;
    }
    ui.painted = (uint8_t)page;
    if (fresh || ui.redraw || now - ui.shown > 500u) {
        fresh = ui.redraw = 0;
        ui.shown = now;
        if (page == PAGE_SEL)
            draw_sel();
        else if (page == PAGE_SONGS)
            draw_songs();
        else
            draw(now);
    }
}

/* ---- the bank as a file for the computer (third_party/fm1-base/tools/fm1_companion.py put sounds.bank), and after it the songs ---- */
static plat_file_t file_at(uint32_t i) { return i ? song_file(i - 1u) : BANK; }
int app_file(uint32_t i, plat_file_info_t *f)
{
    static const char NAME[SONGS + 1u][12] = {"sounds.bank", "loop-1.song", "loop-2.song", "loop-3.song", "loop-4.song", "loop-5.song", "loop-6.song", "loop-7.song", "loop-8.song"};
    const plat_file_t at = file_at(i);
    int n;
    if (i > SONGS)
        return -1;
    n = plat_file_size(&at);
    f->name = NAME[i];
    f->kind = i ? PLAT_FK_PATTERN : PLAT_FK_BANK;
    f->flags = PLAT_FF_READ | PLAT_FF_WRITE | (i ? PLAT_FF_DELETE : 0u);
    f->size = n < 0 ? 0u : (uint32_t)n;
    f->room = i ? SONG_ROOM : APP_BANK_BYTES - PLAT_FILE_HEAD;
    return 0;
}
int app_file_read(uint32_t i, uint32_t off, uint8_t *dst, uint32_t n)
{
    const plat_file_t f = file_at(i);
    return i > SONGS ? -1 : plat_file_read(&f, off, dst, n);
}
int app_file_begin(uint32_t i, uint32_t size)
{
    const plat_file_t f = file_at(i);
    if (i > SONGS || (i && size > SONG_ROOM))
        return -1;
    if (!i)
        bank_close();
    return plat_file_begin(&f, size);
}
int app_file_write(uint32_t i, uint32_t off, const uint8_t *src, uint32_t n)
{
    const plat_file_t f = file_at(i);
    return i > SONGS || (i && off + n > SONG_ROOM) ? -1 : plat_file_write(&f, off, src, n);
}
int app_file_commit(uint32_t i, uint32_t size, uint32_t crc)
{
    const plat_file_t f = file_at(i);
    int rc = i > SONGS ? -1 : plat_file_commit(&f, size, crc);
    if (!rc && !i)
        bank_open();
    return rc;
}
int app_file_delete(uint32_t i)
{
    const plat_file_t f = file_at(i);
    return !i || i > SONGS ? -1 : plat_file_delete(&f);
}
int app_file_busy(void) { return 0; }        /* a new bank stops the sound itself */

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    uint32_t i;
    if (!strcmp(what, "sounding"))
        for (*got = 0, i = 0; i < MS_VOICES; i++)
            *got |= voices.v[i].env[0].stage != 0;
    else if (!strcmp(what, "last"))
        *got = last_note;
    else if (!strcmp(what, "octave"))
        *got = ui.octave;
    else if (!strcmp(what, "macro1"))
        *got = (int)(synth.macro[0] * 100.0f + 0.5f);
    else if (!strcmp(what, "art"))
        *got = shown_art != 0;
    else if (!strcmp(what, "sounds"))
        *got = nsounds;
    else if (!strcmp(what, "sound"))
        *got = sound;
    else if (!strcmp(what, "delay"))
        *got = (int)(fx.mix[fx_at[0]] * 100.0f + 0.5f);
    else if (!strcmp(what, "reverb"))
        *got = (int)(fx.mix[fx_at[1]] * 100.0f + 0.5f);
    else if (!strcmp(what, "page"))
        *got = ui.painted;
    else if (!strcmp(what, "arp"))
        *got = player.set.mode;
    else if (!strcmp(what, "loop"))
        *got = player.loop.state;
    else if (!strcmp(what, "songs"))
        for (*got = 0, i = 0; i < SONGS; i++)
            *got += song_at(i) && song_at(i) != (const void *)DEMO;
    else if (!strcmp(what, "loop_notes"))
        *got = (int)player.loop.n;
    else if (!strcmp(what, "loop_bars"))
        *got = (int)player.loop.length / LOOP_BAR;
    else if (!strcmp(what, "volume"))        /* of the loop, % */
        *got = 100 - player.loop.down * 100 / LOOP_DOWN;
    else if (!strcmp(what, "tempo"))
        *got = player.set.tempo;
    else if (!strcmp(what, "dark"))
        *got = ui.dark;
    else if (!strcmp(what, "down"))          /* keys that are down or held */
        *got = (int)player.n_down;
    else if (!strcmp(what, "attack"))        /* ms */
        *got = (int)(loaded.p.env[0].attack * 1000.0f + 0.5f);
    else if (!strcmp(what, "turned")) {      /* settings that are not the sound's own */
        for (*got = 0, i = 0; i < TW_N; i++)
            *got += tweak.by[i] != 0;
    } else if (!strcmp(what, "voices")) {
        for (*got = 0, i = 0; i < MS_VOICES; i++)
            *got += voices.v[i].held && !voices.v[i].layer;
    } else if (!strcmp(what, "loop_sounds")) {
        for (*got = 0, i = 0; i < SOUNDS; i++)
            *got += loop_has(&player.loop, i);
    } else if (!strcmp(what, "effects")) {   /* whose: a sound of the bank */
        *got = sound_of[fx_of];
    } else
        return 0;
    return 1;
}
#endif
