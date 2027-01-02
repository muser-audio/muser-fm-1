/* muser's wavetable synth (muser-engine/src/yinse_synth.rs), cut down for the FM-1: C99, single precision, no heap.
 * Patches come from tools/yinse2c.py, which refuses whatever this engine cannot play. */
#pragma once
#include <stdint.h>
#include "msfx.h"
#include "msmodal.h"

#define MS_RATE 44100.0f
#define MS_VOICES 16              /* notes times singers (ms_throat) */
#define MS_NOTES 6
#define MS_LAYER 4
#define MS_EQ 8
#define MS_ENVS 5                /* with the two of an ms_throat */
#define MS_OSC 4
#define MS_UNISON 7
#define MS_ENV 3
#define MS_LFO 6
#define MS_MACRO 4
#define MS_BLOCK 256             /* output samples rendered at once, at most */
#define MS_CHUNK 8               /* output samples per control step (16 oversampled, as in muser) */

enum { MS_F_OFF, MS_F_LP12, MS_F_LP24, MS_F_HP12, MS_F_HP24, MS_F_BP12, MS_F_NOTCH };
enum { MS_L_SINE, MS_L_TRIANGLE, MS_L_SAW_UP, MS_L_SAW_DOWN, MS_L_SQUARE, MS_L_CHAOS, MS_L_DRAWN, MS_L_WANDER };         /* in a bank: new ones come last */
enum { MS_W_OFF, MS_W_SYNC, MS_W_SQUEEZE };
enum { MS_S_ONE, MS_S_ENV, MS_S_LFO = MS_S_ENV + MS_ENV, MS_S_MACRO = MS_S_LFO + MS_LFO,
       MS_S_VELOCITY = MS_S_MACRO + MS_MACRO, MS_S_KEY, MS_S_WHEEL, MS_S_BEND, MS_S_PRESSURE, MS_S_RANDOM, MS_S_ENV4, MS_S_ENV5, MS_S_END };
enum { MS_T_POS, MS_T_LEVEL = MS_T_POS + MS_OSC, MS_T_PITCH = MS_T_LEVEL + MS_OSC, MS_T_DETUNE = MS_T_PITCH + MS_OSC,
       MS_T_FM = MS_T_DETUNE + MS_OSC, MS_T_WARP = MS_T_FM + MS_OSC, MS_T_RING = MS_T_WARP + MS_OSC,
       MS_T_ALL = MS_T_RING + MS_OSC, MS_T_CUTOFF, MS_T_RES, MS_T_SUB, MS_T_NOISE, MS_T_AMP, MS_T_END };

typedef struct {                 /* one rung of the mip-map: frames of 1 << bits samples, with the first one again after them */
    uint16_t harmonics;
    uint8_t bits;
    const int16_t *data;
} ms_level;
typedef struct { uint8_t frames, levels; float scale; const ms_level *level; const void *modal; } ms_table;        /* modal: partials instead (msmodal.h), in the only oscillator of a sound */
typedef struct { uint32_t id; const ms_table *table; } ms_named;       /* id: a CRC of what is in it */
typedef struct { float offset, left, right; } ms_seat;
typedef struct {                 /* here, in ms_lfo and in ms_patch: pointers last, the rest goes into a bank as it is (msbank.c) */
    float position, level, semis, detune, phase, random_phase;
    uint8_t unison;
    uint8_t cross;               /* warped, or has to do with another oscillator: rendered by cross(), not wave() */
    uint8_t wired, from, needed, sync, warp;         /* wired: modulated by another or modulating one; from: the one that modulates it; needed: it modulates one itself */
    float fm, ring, am, warp_amount, ratio;          /* fm in turns; ratio: the pitch of `from` over its own */
    const ms_table *table;
    const ms_seat *seat;         /* one for each unison voice */
} ms_osc;
typedef struct { float attack, hold, decay, sustain, release, curve; } ms_env;
typedef struct {
    uint8_t shape, retrigger, bipolar, once, points;
    float rate, delay, rise, phase;
    float chaos[4];              /* where the chaotic path starts: x, y, z, and how far to the next point */
    const float (*point)[2];     /* drawn: x, y from 0 to 1, straight lines between */
} ms_lfo;
typedef struct { uint8_t source, via, target; float amount; } ms_mod;
/* What a sung sound has more (n_env is MS_ENVS then): filters after all its notes, which only the macros move (a mouth), two more envelopes,
 * and other singers, each an ms_patch with a throat of its own, who sing every note too. */
typedef struct {
    uint8_t type, pad[3];        /* MS_Q_.. */
    float hz, q, db, hz_by[MS_MACRO], q_by[MS_MACRO], db_by[MS_MACRO];
} ms_eq;
enum { MS_Q_LOW, MS_Q_HIGH, MS_Q_PEAK };
typedef struct {
    uint8_t layers, n_eq, pad[2];                    /* layers: with this one */
    float left, right;           /* where the singer stands, and how loud */
    ms_env env[MS_ENVS - MS_ENV];
    ms_eq eq[MS_EQ];
} ms_throat;
typedef struct ms_patch {
    float macro[MS_MACRO];
    uint8_t n_osc, n_env, n_lfo, n_mod, n_macro, n_fx, voices, mono, legato, stereo, low, high, filter;
    uint8_t order[MS_OSC];       /* which oscillator first: one that modulates before the one it does that to */
    float sub_level, sub_semis, noise_level;
    uint8_t pink;
    float cutoff, resonance, drive, keytrack;
    ms_env env[MS_ENV];
    float glide, gain, velocity, pitch_bend;
    const char *name, *id;       /* id: owner/name */
    const char *macro_name[MS_MACRO];
    const ms_osc *osc;
    const ms_lfo *lfo;
    const ms_mod *mod;
    const ms_fx *fx;
    const void *art;             /* ms_art (msart.h), or 0 */
    uint32_t art_bytes;
    const ms_throat *throat;     /* or 0 */
    const struct ms_patch *more; /* the other singers, throat->layers - 1 of them */
} ms_patch;

typedef struct { uint8_t stage, before; float level, t, from, before_t; } ms_env_state;
typedef struct {
    uint8_t key, held, layer, of, by_loop;           /* of: the msynth in the room it sounds for; by_loop: the loop struck it, not a hand */
    uint32_t order;
    float pitch, target, velocity, random, pressure, age, since_off, amp;
    ms_env_state env[MS_ENVS];
    float lfo[MS_LFO];
    float inc_at[MS_OSC][MS_UNISON], inc[MS_OSC][MS_UNISON];       /* the step for a pitch, kept while it holds */
    uint32_t phase[MS_OSC][MS_UNISON], sub_phase;
    float svf[2][4];
    float last[MS_OSC], turned[MS_OSC];              /* cross(): the last sample; how far into a turn it was, -1 no new turn */
    float pink[3], shown[2];     /* shown: the last it gave */
} ms_voice;
typedef struct {                 /* what moves with time for all voices alike; each core walks its own copy through a block */
    uint32_t rng;
    float macro[MS_MACRO], wheel, pressure;
    float vibrato, vibrato_at, wobble, wobble_at;      /* now: semitones, 0..1; where in their turn */
    uint32_t chunk;
    struct { float at, chaos[3], a, b, chaos_at; uint32_t round; } free[MS_LAYER][MS_LFO];        /* the LFOs that do not begin with a note */
} ms_now;
typedef struct ms_room ms_room;
typedef struct {                 /* a sound that is played: several can share the voices of a room */
    ms_room *room;
    const ms_patch *p;
    uint32_t of, layers, stereo, ring;               /* ring: blocks the throats still sound after the last voice */
    struct { float c[MS_EQ][5], z[MS_EQ][2]; uint32_t next; } throat[MS_LAYER];
    float macro[MS_MACRO], wheel, pressure;          /* set these; the sound follows within some milliseconds */
    float bend;                                      /* semitones */
    float vibrato, vibrato_rate, wobble, wobble_rate;                /* over the sound's own: semitones, Hz; how far the filter (or, without one, the level) goes down, 0..1, Hz */
    ms_now now;
    uint32_t part_of[2];                             /* the voices each part renders, a bit for each */
    float band[2][MS_BANDS][4];                      /* part: the filters of the noise for partials */
} msynth;
struct ms_room {
    msynth *synth;
    float loop_gain;             /* how loud the notes of the loop are; set it */
    uint32_t by_loop;            /* the notes that begin now are its */
    uint32_t n, most, order, stereo;                 /* most: notes at once, of all sounds together */
    ms_voice v[MS_VOICES];       /* note i's singers from i * layers on */
    ms_modal modal[MS_NOTES];
    float off[2];                /* what voices taken for another sound leave behind, fading */
    float out[2][62 + 2 * MS_BLOCK], out1[2][2 * MS_BLOCK];          /* channel: part 0's at twice the output rate, after the last 62 of the block before; part 1's (ms_end is done with out1[0] before it writes: lr may be there) */
};

static inline const ms_patch *ms_layer(const ms_patch *p, uint32_t i) { return i ? &p->more[i - 1u] : p; }
static inline const ms_voice *ms_note(const msynth *s, uint32_t i) { return i < MS_NOTES && i * s->layers < MS_VOICES && s->room->v[i * s->layers].of == s->of ? &s->room->v[i * s->layers] : 0; }      /* its first singer */

void ms_open(ms_room *r, msynth *s, uint32_t n);         /* before the ms_init of each */
void ms_init(msynth *s, const ms_patch *p);
void ms_note_on(msynth *s, uint8_t key, float velocity);
void ms_note_off(msynth *s, uint8_t key);
void ms_shed(ms_room *r);        /* a note less at once, until the next ms_init */
void ms_render(ms_room *r, float *lr, uint32_t frames);   /* interleaved stereo, around -1..1, not limited */

/* or a block (up to MS_BLOCK) on two cores: ms_begin; ms_voices for part 0 and part 1 at the same time; then ms_end */
void ms_begin(ms_room *r);
void ms_voices(ms_room *r, uint32_t part, uint32_t frames);
void ms_end(ms_room *r, float *lr, uint32_t frames);
