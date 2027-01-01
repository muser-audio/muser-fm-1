#pragma once
#include <stdint.h>

/* ---- maths: no libm on the device ---- */
typedef union { float f; uint32_t u; } bits_t;
static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline float absf(float x) { return x < 0.0f ? -x : x; }

static inline float exp2_(float x)
{
    bits_t b;
    int32_t i;
    x = clampf(x, -126.0f, 126.0f);
    i = (int32_t)x - (x < 0.0f);
    x -= (float)i;
    b.u = (uint32_t)(i + 127) << 23;
    return b.f * (1.0f + x * (0.69314718f + x * (0.24022651f + x * (0.05550411f + x * (0.00961813f + x * (0.00133336f
           + x * 0.00015469f))))));
}
static inline float log2_(float x)      /* x > 0 */
{
    bits_t b;
    int32_t e;
    float t, q;
    b.f = x;
    e = (int32_t)(b.u >> 23) - 127;
    b.u = (b.u & 0x7FFFFFu) | 0x3F800000u;
    if (b.f > 1.41421356f) {
        b.f *= 0.5f;
        e++;
    }
    t = (b.f - 1.0f) / (b.f + 1.0f);
    q = t * t;
    return (float)e + 2.88539008f * t * (1.0f + q * (0.33333333f + q * (0.2f + q * 0.14285714f)));
}
static inline float sin_(float x)       /* turns, 0..1 */
{
    float q;
    x = x > 0.75f ? x - 1.0f : x > 0.25f ? 0.5f - x : x;
    x *= 6.28318531f;
    q = x * x;
    return x * (1.0f + q * (-0.16666667f + q * (0.00833333f + q * (-0.00019841f + q * 0.0000027557f))));
}
static inline float tanh_(float x)
{
    float q = x * x;
    if (q > 24.0f)
        return x > 0.0f ? 1.0f : -1.0f;
    return x * (135135.0f + q * (17325.0f + q * (378.0f + q))) / (135135.0f + q * (62370.0f + q * (3150.0f + q * 28.0f)));
}
static inline float tan_(float x) { return sin_(x) / sin_(x + 0.25f); }   /* half turns / 2: 0 <= x < 0.25 */
