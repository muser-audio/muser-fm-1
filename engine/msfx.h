/* The effects after the synth: delay, reverb and chorus, as muser plays them (pedals.rs Echo; manguebyte's Reverb and Chorus,
 * MIT OR Apache-2.0), on interleaved stereo. */
#pragma once
#include <stdint.h>

#define MS_FX 4
#define MS_FX_RAM 57344          /* floats for all the delay lines of a chain; tools/yinse2c.py checks that it is enough */
#define MS_CHORUS_LEN 2048       /* per side, a power of two */

enum { MS_X_DELAY, MS_X_REVERB, MS_X_CHORUS };
typedef struct {
    uint8_t type, voices, send;  /* send: the sound stays as it is, mix is how much of it goes into the effect on the side */
    float mix;
    float time, feedback, tone, ping_pong;           /* delay: seconds, 0..1, Hz (19000 and up: open), 0..1 */
    float decay, damping, size;                      /* reverb: seconds, 0..1, 0..1 */
    float rate, depth, centre, spread;               /* chorus: Hz, samples, samples, cycles between the sides */
} ms_fx;

typedef struct { float *at0; uint32_t len, at; } ms_line;
typedef struct {
    const ms_fx *fx;
    uint32_t n;
    float mix[MS_FX];            /* set these, 0..1 */
    struct { ms_line line[12]; float now, gain[8], low[8], phase, stale; } st[MS_FX];
    float ram[MS_FX_RAM];
} msfx;

void msfx_init(msfx *s, const ms_fx *fx, uint32_t n);
void msfx_clear(msfx *s);                            /* no more tails */
void msfx_render(msfx *s, float *lr, uint32_t frames);
