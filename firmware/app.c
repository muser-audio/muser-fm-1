/* muser on the FM-1: the keys and MIDI play the sounds of the bank in the data area (bank.sh makes it, a computer sends it); PRESET picks one, K1..K4 turn its macros,
 * ALGO its delay, SELECT its reverb, OCT-/OCT+ move the keys */
#include "msbank.h"
#include "msart.h"
#include "tables.h"                          /* TABLES[]: the wavetables in the firmware */

static msynth synth;
static msfx fx PLAT_POOL;
static const plat_file_t BANK = {0x97000u, 0x97000u, APP_BANK_BYTES};      /* one copy: two would halve the room */
#define N_TABLES (sizeof TABLES / sizeof TABLES[0])
static const ms_patch NONE = {.name = "NO SOUNDS", .macro_name = {"", "", "", ""}};
static const uint8_t *bank;
static ms_loaded loaded;
static volatile int32_t nsounds;             /* 0: no bank, or a new one on its way; the audio interrupt then touches neither synth nor flash */
static volatile int32_t sound, next;        /* the one playing, the one asked for: the audio interrupt changes over */
static uint32_t fx_at[2];                    /* where the delay and the reverb are in the chain (the converter sees to both) */

/* notes from the keys go to the audio interrupt through a ring: it alone touches the voices */
static volatile uint16_t ring[32];           /* key << 8 | velocity, 0 = released */
static volatile uint32_t ring_in, ring_out;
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
    if (velocity) {
        ms_note_on(&synth, (uint8_t)key, (float)velocity / 127.0f);
        last_note = (uint8_t)key;
        fresh = 1;
    } else {
        ms_note_off(&synth, (uint8_t)key);
    }
}
static void silence(void)
{
    uint32_t i;
    for (i = 0; i < MS_VOICES; i++) {
        synth.v[i].env[0].stage = 0;
        synth.v[i].held = 0;
    }
    msfx_clear(&fx);
}
static void load(int32_t n)
{
    const ms_patch *p = &NONE;
    uint32_t i;
    if (n < nsounds)
        ms_bank_load(bank, (uint32_t)n, TABLES, N_TABLES, &loaded), p = &loaded.p;
    ms_init(&synth, p);
    msfx_init(&fx, p->fx, p->n_fx);
    for (i = p->n_fx; i--;)
        if (p->fx[i].type != MS_X_CHORUS)
            fx_at[p->fx[i].type == MS_X_REVERB] = i;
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
            load(next = (int32_t)a);
        else if (st == 0xE0u)
            synth.bend = ((float)(int32_t)(b << 7 | a) - 8192.0f) * (2.0f / 8192.0f);
        else if (st == 0xD0u)
            synth.pressure = (float)a / 127.0f;
        else if (st == 0xB0u && a == 1u)
            synth.wheel = (float)b / 127.0f;
        else if (st == 0xB0u && (a == 94u || a == 91u))
            fx.mix[fx_at[a == 91u]] = (float)b / 127.0f;
        else if (st == 0xB0u && a == 119u)
            asked = 1;
        else if (st == 0xB0u && (a == 120u || a == 123u))
            silence();
    }
}

static void second(uint32_t n) { ms_voices(&synth, 1, n); }      /* the second core's voices */
static void render(float *lr, uint32_t n)
{
    int on2;
    ms_begin(&synth);
    on2 = synth.part_of[1] && plat_cpu2_on() && plat_cpu2_run(second, n);
    ms_voices(&synth, 0, n);
    if (!on2 || plat_cpu2_wait() != 0)
        second(n);                           /* one core, or the other one gave up: all of it here */
    ms_end(&synth, lr, n);
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    static float buf[2 * APP_BLOCK], gain;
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
        load(next);
    for (; ring_out != ring_in; ring_out++)
        note(ring[ring_out % 32u] >> 8, ring[ring_out % 32u] & 0x7Fu);
    midi_in();
    render(buf, n);
    msfx_render(&fx, buf, n);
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
} ui;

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
    ui.told = plat_ms();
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
    if (n) {                                 /* the first sound in place before the interrupt may play it */
        ms_bank_load(bank, 0, TABLES, N_TABLES, &loaded);
        ms_init(&synth, &loaded.p);
        msfx_init(&fx, loaded.p.fx, loaded.p.n_fx);
        nsounds = (int32_t)n;
    }
    load(0);
    to_range();
}
static void bank_close(void)                 /* nothing may read the bank while the flash changes */
{
    nsounds = 0;
    load(0);
    shown_art = 0;
    last_note = 0;
}
void app_init(void)
{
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

static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k;
    int32_t e;
    touch_poll();
    keys = touch_keys();
    for (k = 0; k < NKEYS; k++) {            /* key 0 is F3, MIDI 53 */
        uint32_t bit = 1u << k, v;
        if (!((keys ^ ui.keys) & bit))
            continue;
        ui.redraw = 1;
        if (keys & bit) {
            v = touch_vel(k);
            ui.note[k] = (uint8_t)(53 + (int32_t)k + 12 * ui.octave);
            play(ui.note[k], v ? v : 1u);
            plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)ui.note[k] << 16 | (v ? v : 1u) << 24, TO_USB);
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
    for (k = 0; k < synth.p->n_macro; k++)
        if ((e = plat_enc(EN_K1 + (int)k))) {
            int32_t at = (int32_t)(synth.macro[k] * 100.0f + 0.5f) + 2 * e;
            synth.macro[k] = (float)clamp(at, 0, 100) * 0.01f;
            tell(synth.p->macro_name[k], clamp(at, 0, 100));
        }
    for (k = 0; k < 2u; k++)
        if ((e = plat_enc(k ? EN_SELECT : EN_ALGO))) {
            int32_t at = (int32_t)(fx.mix[fx_at[k]] * 100.0f + 0.5f) + 2 * e;
            fx.mix[fx_at[k]] = (float)clamp(at, 0, 100) * 0.01f;
            tell(k ? "REVERB" : "DELAY", clamp(at, 0, 100));
        }
    ui.keys = keys;
    ui.btn = btn;
    plat_glow(1);
    plat_leds(btn, keys);
}
void app_input_only(void) { input(); }
void app_say(const char *a, const char *b) { ann_say(a, b, ANN_NOW); }

static void draw(void)
{
    static const char *const N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    char t[40], *d;
    uint32_t i;
    cv_begin(240, 60, C_BLACK);
    if (nsounds)
        put_int(put(put_int(t, sound + 1), " / "), nsounds);
    else
        put(t, "SEND A BANK (BANK.SH)");
    cv_text(10, 6, &FONT_XS, t, C_HI);
    cv_text(10, 26, &FONT_B, synth.p->name, C_WHITE);
    if (last_note) {
        put_int(put(t, N[last_note % 12]), last_note / 12 - 1);
        cv_text(230 - text_w(&FONT_B, t), 2, &FONT_B, t, ui.keys ? C_HI : C_GRAY);
    }
    cv_blit(0, 0);
    cv_begin(240, 130, C_BLACK);
    for (i = 0; i < synth.p->n_macro; i++) {    /* a bar for each macro, in the order of the knobs */
        int32_t x = 10 + (int32_t)i * 57, v = (int32_t)(synth.macro[i] * 100.0f + 0.5f);
        cv_rect(x, 4, 48, 90, C_LINE);
        cv_rect(x, 94 - v * 90 / 100, 48, v * 90 / 100, C_HI);
        cv_text(x, 98, &FONT_XS, synth.p->macro_name[i], C_WHITE);
        put_int(t, v);
        cv_text(x, 112, &FONT_XS, t, C_GRAY);
    }
    cv_blit(0, 62);
    cv_begin(240, 17, C_BLACK);
    d = put_int(put(t, "DELAY "), (int32_t)(fx.mix[fx_at[0]] * 100.0f + 0.5f));
    put_int(put(d, "   REVERB "), (int32_t)(fx.mix[fx_at[1]] * 100.0f + 0.5f));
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
            in.v[i].key = i < MS_VOICES ? synth.v[i].key : 0;
            in.v[i].held = i < MS_VOICES ? synth.v[i].held : 0;
            in.v[i].order = i < MS_VOICES ? synth.v[i].order : 0;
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
}
void app_frame(void)
{
    uint32_t now = plat_ms(), cpu = plat_cpu_pct();
    input();
    ann_tick(now);
    if (cpu > ui.peak)
        ui.peak = cpu;
    if (asked) {                             /* answered as CC 119, the load in %, and CC 118, the xruns (to 127) */
        asked = 0;
        plat_midi_send(0x0Bu | 0xB0u << 8 | 119u << 16 | (cpu < 127u ? cpu : 127u) << 24, TO_USB);
        cpu = plat_xruns();
        plat_midi_send(0x0Bu | 0xB0u << 8 | 118u << 16 | (cpu < 127u ? cpu : 127u) << 24, TO_USB);
    }
    if (synth.p->art && nsounds) {
        draw_art(synth.p->art, now);
        return;
    }
    if (shown_art) {
        lcd_fill(0, 0, 240, 240, C_BLACK);
        shown_art = 0;
        ui.redraw = 1;
    }
    if (fresh || ui.redraw || now - ui.shown > 500u) {
        fresh = ui.redraw = 0;
        ui.shown = now;
        draw();
    }
}

/* ---- the bank as a file for the computer (third_party/fm1-base/tools/fm1_companion.py put sounds.bank) ---- */
int app_file(uint32_t i, plat_file_info_t *f)
{
    int n = plat_file_size(&BANK);
    if (i)
        return -1;
    f->name = "sounds.bank";
    f->kind = PLAT_FK_BANK;
    f->flags = PLAT_FF_READ | PLAT_FF_WRITE;
    f->size = n < 0 ? 0u : (uint32_t)n;
    f->room = APP_BANK_BYTES - PLAT_FILE_HEAD;
    return 0;
}
int app_file_read(uint32_t i, uint32_t off, uint8_t *dst, uint32_t n) { return i ? -1 : plat_file_read(&BANK, off, dst, n); }
int app_file_begin(uint32_t i, uint32_t size)
{
    if (i)
        return -1;
    bank_close();
    return plat_file_begin(&BANK, size);
}
int app_file_write(uint32_t i, uint32_t off, const uint8_t *src, uint32_t n) { return i ? -1 : plat_file_write(&BANK, off, src, n); }
int app_file_commit(uint32_t i, uint32_t size, uint32_t crc)
{
    int rc = i ? -1 : plat_file_commit(&BANK, size, crc);
    if (!rc)
        bank_open();
    return rc;
}
int app_file_delete(uint32_t i) { (void)i; return -1; }
int app_file_busy(void) { return 0; }        /* a new bank stops the sound itself */

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "sounding"))
        *got = synth.v[0].env[0].stage != 0;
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
    else
        return 0;
    return 1;
}
#endif
