/* Between the keys and the synth: a scale the keys keep to, chords from one key, notes that stay, the arpeggiator. */
#pragma once
#include "msynth.h"

enum { ARP_OFF, ARP_UP, ARP_DOWN, ARP_UP_DOWN, ARP_RANDOM, ARP_PLAYED, ARP_MODES };
enum { CHORD_OFF, CHORD_FIFTH, CHORD_TRIAD, CHORD_SUS4, CHORD_SEVENTH, CHORD_NINTH, CHORDS };
#define PLAY_RATES 6             /* notes a beat: 1 2 3 4 6 8 */
#define PLAY_SCALES 10
#define PLAY_DOWN 12
#define PLAY_NOTES 5

typedef struct { uint8_t mode, rate, octaves, hold, key, scale, tempo, chord; } play_set;       /* octaves 1..4, key 0..11 (C..B), scale 0: every note, tempo in BPM */
typedef struct {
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
void play_clear(ms_play *p);     /* nothing is down any more; the voices are someone else's */
