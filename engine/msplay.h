/* Between the keys and the synth: a scale the keys keep to, chords from one key, notes that stay, the arpeggiator, and a loop of what was played (msloop.c). */
#pragma once
#include "msynth.h"

enum { ARP_OFF, ARP_UP, ARP_DOWN, ARP_UP_DOWN, ARP_RANDOM, ARP_PLAYED, ARP_MODES };
enum { CHORD_OFF, CHORD_FIFTH, CHORD_TRIAD, CHORD_SUS4, CHORD_SEVENTH, CHORD_NINTH, CHORDS };
#define PLAY_RATES 6             /* notes a beat: 1 2 3 4 6 8 */
#define PLAY_SCALES 10
#define PLAY_DOWN 12
#define PLAY_NOTES 5

typedef struct { uint8_t mode, rate, octaves, hold, key, scale, tempo, chord; } play_set;       /* octaves 1..4, key 0..11 (C..B), scale 0: every note, tempo in BPM */
/* the loop: notes as they sounded (chords and arpeggios as their notes), over whole bars of four beats; a layer for each time it was recorded over,
 * and each note with the sound it was played with: `s` below is the first of the sounds of a room, loop.hand which of them the keys play */
#define LOOP_BEAT 96             /* ticks */
#define LOOP_BAR (4 * LOOP_BEAT)
#define LOOP_BARS 16
#define LOOP_NOTES 256
#define LOOP_DOWN 20             /* steps of 5 % */
#define LOOP_GRIDS 6             /* the notes begin on: as played, 1/8, 1/8 T, 1/16, 1/16 T, 1/32 */
enum { LOOP_EMPTY, LOOP_STOPPED, LOOP_ARMED, LOOP_FIRST, LOOP_PLAYING, LOOP_OVER };      /* armed: the first note begins it; first: its length is still open; over: playing and recording */
enum { LOOP_NOTHING, LOOP_REC, LOOP_PLAY, LOOP_UNDO, LOOP_CLEAR };
typedef struct { uint16_t at, length, left; uint8_t note, velocity, layer, flags : 4, sound : 4; } loop_note;        /* ticks; left: until it ends, 0: silent */
typedef struct {
    volatile uint8_t state, ask, grid, click, down, full;      /* ask, grid, click and down may be changed from elsewhere; down: how much quieter than played, LOOP_DOWN silent; full: a note found no room */
    uint8_t hand, layer, beep;         /* beep: a beat to be heard, 2 the first of a bar; who sounds it clears it */
    int32_t at;                  /* the next tick; below 0 when the first note came before its beat */
    uint32_t length, n;
    float part;
    loop_note note[LOOP_NOTES];
} ms_loop;

typedef struct {
    ms_loop loop;
    volatile play_set set;       /* may be changed from elsewhere; taken over at the next play_tick */
    play_set was;
    struct { uint8_t key, velocity, n, up, note[PLAY_NOTES]; } down[PLAY_DOWN];      /* up: let go of, and held */
    uint32_t n_down, step, rng;
    float to_next, to_off;       /* beats */
    uint8_t sounding, last;      /* the arpeggiator's note, 255 none; the last note begun, for the screen */
} ms_play;

extern const uint16_t PLAY_SCALE[PLAY_SCALES];       /* a bit for each semitone above the key */
void play_init(ms_play *p);
void play_on(ms_play *p, msynth *s, uint8_t key, uint8_t velocity);      /* 1..127 */
void play_off(ms_play *p, msynth *s, uint8_t key);
void play_tick(ms_play *p, msynth *s, uint32_t frames);                  /* before these are rendered */
int play_holds(const ms_play *p, uint32_t note);     /* a key that is down, or the arpeggiator, sounds it */
void loop_on(ms_loop *l, uint8_t note, uint8_t velocity);      /* a note began */
int loop_off(ms_loop *l, uint8_t note);      /* and ended; 1: the loop plays the same one, let it sound */
void loop_let_go(ms_loop *l);    /* all of them ended */
int loop_has(const ms_loop *l, uint32_t sound);      /* notes of this sound */
void loop_stop(ms_play *p, msynth *s);
void loop_tick(ms_play *p, msynth *s, uint32_t frames);
void play_hand(ms_play *p, msynth *s, uint32_t hand);                    /* the keys play another sound; what they held ends, an arpeggio goes on */
void play_clear(ms_play *p);     /* nothing is down any more; the voices are someone else's */
