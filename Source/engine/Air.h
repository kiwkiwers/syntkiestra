// syntkiestra: bow and breath noise.
// The noise of a bow or a breath isn't a hiss behind the note. It is let through once per vibration, when the
// string slips, the reed or the lips open or the jet crosses the edge, so the ear hears it as part of the tone
// (Chafe, "Pulsed noise in self-sustained oscillations of musical instruments", ICASSP 1990). It also rings
// in the string or the pipe, which gathers it around the harmonics. So every player makes their own noise here,
// in step with their own oscillator, and each instrument has its own colour.
// Level and colour of the orchestral instruments are fitted to the recordings of OrchideaSOL (Ircam) and of the VSCO 2
// Community Edition (Versilian Studios, CC0), measured halfway between the harmonics. The noise of a bow is not only hiss:
// it reaches down to the lowest note and has as much body as the string has. Erhu, viola da gamba, recorder, organ and
// daegeum are fitted to recordings of their own; the others take the colour of their nearest relative.
#pragma once
#include "Dsp.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#if defined(_M_X64) || defined(__SSE2__)
 #include <emmintrin.h>
#endif

namespace sk::air
{
enum Class { VIOLIN, VIOLA, CELLO, BASS, HUQIN, GAMBA, FLUTE, PIPE, WOODS, REED, TRUMPET, HORN, TROMBONE, VOICE, FREEREED, OBOE, CLARINET, BASSOON, TUBA, kClasses };

struct Colour
{
    float soft, loud;                               // all of the noise, dB under the tone, at pp and ff
    float hp, lp, b1, d1, q1, b2, d2, q2;           // its colour: high-pass, steep low-pass, two resonances
    float pulseSoft, pulseLoud, ring, shift;        // how much it pulses; how long it rings in string or pipe; octaves the top moves from pp to ff
    float drift, driftHz;                           // slow unevenness, dB
};
inline const Colour& colour (int c)
{
    static const Colour t[kClasses] = {
        { -24.5f, -28.5f, 310, 5200, 1646, -12.0f, 0.57f, 540, -1.0f, 0.96f, 0.55f, 0.65f, 0.40f, 0.0f, 2.6f, 5.0f },   // violin
        { -27.5f, -29.7f, 265, 4571, 1408, -14.0f, 0.42f, 5175, -6.0f, 1.83f, 0.55f, 0.65f, 0.45f, 0.05f, 2.6f, 4.5f },   // viola
        { -30.0f, -30.8f, 60, 7475, 559, -4.2f, 2.46f, 5437, -7.2f, 0.88f, 0.50f, 0.65f, 0.50f, 0.1f, 2.6f, 4.0f },   // cello
        { -36.0f, -34.8f, 136, 5956, 522, -13.5f, 2.46f, 4098, -14.0f, 0.55f, 0.55f, 0.75f, 0.42f, 0.1f, 2.6f, 3.5f },   // double bass
        { -30.5f, -30.5f, 374, 8442, 821, 5.4f, 1.52f, 2730, 5.4f, 1.37f, 0.45f, 0.55f, 0.45f, 0.0f, 3.2f, 5.5f },      // erhu
        { -37.7f, -37.7f, 198, 3618, 1403, -8.0f, 0.82f, 4091, -5.3f, 0.86f, 0.65f, 0.75f, 0.45f, 0.0f, 2.4f, 4.0f },   // viola da gamba
        { -38.4f, -35.0f, 573, 6946, 713, -12.9f, 1.29f, 4893, -13.0f, 1.22f, 0.20f, 0.32f, 0.35f, 0.4f, 1.6f, 3.0f },   // flute
        { -36.5f, -37.0f, 229, 5963, 1252, 4.5f, 0.81f, 2025, 5.4f, 1.45f, 0.15f, 0.25f, 0.62f, 0.15f, 1.2f, 2.5f },    // recorder, whistle, organ pipe
        { -41.8f, -40.2f, 266, 7528, 450, -8.8f, 0.51f, 5352, -11.4f, 0.73f, 0.30f, 0.60f, 0.22f, 0.2f, 1.6f, 3.0f },   // flutes, oboes, clarinets and bassoons together
        { -37.0f, -41.9f, 337, 5047, 662, -6.5f, 1.07f, 2644, -4.2f, 1.71f, 0.35f, 0.50f, 0.30f, -0.1f, 1.4f, 3.0f },   // double reeds
        { -34.8f, -29.0f, 86, 6200, 490, -4.8f, 1.22f, 1504, 9.3f, 0.41f, 0.45f, 1.00f, 0.20f, 1.3f, 1.4f, 3.0f },   // trumpet
        { -36.0f, -35.0f, 397, 3258, 1657, -14.0f, 0.62f, 3783, -14.0f, 0.41f, 0.20f, 0.45f, 0.20f, 0.8f, 1.4f, 2.5f },   // horn
        { -40.5f, -33.0f, 60, 6500, 720, 14.0f, 0.56f, 4781, -13.9f, 0.64f, 0.20f, 1.00f, 0.18f, 1.4f, 1.4f, 2.5f },   // trombone
        { -38.9f, -39.1f, 181, 8545, 2658, 3.9f, 0.88f, 1129, 2.7f, 0.95f, 0.50f, 0.70f, 0.10f, 0.1f, 1.8f, 3.0f },     // voices
        { -44.3f, -43.6f, 80, 5889, 493, 2.4f, 0.92f, 4305, -6.1f, 0.82f, 0.20f, 0.30f, 0.20f, 0.05f, 0.8f, 2.0f },     // free reeds
        { -41.8f, -41.8f, 437, 7767, 284, -10.7f, 0.57f, 1807, 6.9f, 1.37f, 0.35f, 0.50f, 0.20f, 0.0f, 1.2f, 3.0f },    // oboe
        { -46.0f, -38.8f, 60, 11000, 199, 12.8f, 1.06f, 1647, 14.0f, 0.42f, 0.30f, 0.60f, 0.15f, 0.3f, 1.4f, 3.0f },    // clarinet
        { -38.5f, -39.8f, 60, 11000, 477, 14.0f, 1.57f, 829, 14.0f, 0.45f, 0.35f, 0.50f, 0.20f, 0.3f, 1.4f, 3.0f },     // bassoon
        { -37.0f, -23.5f, 179, 2673, 2446, -14.0f, 0.44f, 2446, -14.0f, 0.44f, 0.20f, 1.00f, 0.18f, 1.2f, 1.4f, 2.5f }, // tuba
    };
    return t[c];
}

// The Air control. A quarter of the way up is what the microphones heard; above it, much more than real
inline float amount (float a) { return a <= 0.0f ? 0.0f : std::pow (a * 4.0f, 1.6f); }

// One player's noise. Four samples at a time where the processor can.
struct Player
{
    static constexpr int kLen = 4096;
    uint32_t rng[4] { 1, 2, 3, 4 }; int pos = 0; SmoothNoise slow;
    float buf[kLen + 8] {};   // the first samples again at the end, so a read never has to wrap
    void start (uint32_t seed) { for (uint32_t i = 0; i < 4; ++i) rng[i] = hash32 (seed + i * 0x9E3779B9u) | 1u; pos = 0; std::memset (buf, 0, sizeof buf); slow.seed (seed * 31u + 7u); }

    // g: the sounding noise, t: noises that don't pulse (tongue, scrape, lift). c, s, rc, rs: the player's oscillator.
    void add (float* L, float* R, int n, float g0, float g1, float t0, float t1, float l, float r, float c, float s, float rc, float rs, float depth, float ring, float period)
    {
        const float a = 1.0f - depth, b = 2.26f * depth, norm = 1.0f / std::sqrt (a * a + 2.0f * a * b * 0.2734f + b * b * 0.1964f);
        while (period > (float) (kLen - 12)) period *= 0.5f;
        if (period < 8.0f) { period = 8.0f; ring = 0.0f; }
        // it comes back after one period, a little duller each time (three taps: the first sounds between two samples)
        const int di = (int) period; const float df = period - (float) di;
        const float w0 = 0.25f * (1.0f - df) * ring, w1 = (0.5f - 0.25f * df) * ring, w2 = (0.25f + 0.25f * df) * ring, w3 = 0.25f * df * ring;
        const float out = std::sqrt (1.0f - 0.4f * ring * ring) * norm, inv = 1.0f / (float) n, dg = (g1 - g0) * inv, dt = (t1 - t0) * inv;
        float c4[4], s4[4];
        for (int i = 0; i < 4; ++i) { const float nc = c * rc - s * rs; s = s * rc + c * rs; c = nc; c4[i] = c; s4[i] = s; }
        float r4c = rc * rc - rs * rs, r4s = 2.0f * rc * rs; { const float q = r4c * r4c - r4s * r4s; r4s = 2.0f * r4c * r4s; r4c = q; }
        constexpr float kScale = 1.7320508f / 2147483648.0f;   // unit power
       #if defined(_M_X64) || defined(__SSE2__)
        __m128 vc = _mm_loadu_ps (c4), vs = _mm_loadu_ps (s4); __m128i x = _mm_loadu_si128 ((const __m128i*) rng);
        const __m128 vrc = _mm_set1_ps (r4c), vrs = _mm_set1_ps (r4s), half = _mm_set1_ps (0.5f), va = _mm_set1_ps (a), vb = _mm_set1_ps (b), step = _mm_setr_ps (1, 2, 3, 4);
        const __m128 vw0 = _mm_set1_ps (w0), vw1 = _mm_set1_ps (w1), vw2 = _mm_set1_ps (w2), vw3 = _mm_set1_ps (w3), vl = _mm_set1_ps (l), vr = _mm_set1_ps (r);
        for (int i = 0; i < n; i += 4)
        {
            const int m = std::min (4, n - i);
            __m128 w = _mm_add_ps (half, _mm_mul_ps (half, vc)); w = _mm_mul_ps (w, w); w = _mm_mul_ps (w, w);
            const __m128 nc = _mm_sub_ps (_mm_mul_ps (vc, vrc), _mm_mul_ps (vs, vrs)); vs = _mm_add_ps (_mm_mul_ps (vs, vrc), _mm_mul_ps (vc, vrs)); vc = nc;
            x = _mm_xor_si128 (x, _mm_slli_epi32 (x, 13)); x = _mm_xor_si128 (x, _mm_srli_epi32 (x, 17)); x = _mm_xor_si128 (x, _mm_slli_epi32 (x, 5));
            const __m128 wh = _mm_mul_ps (_mm_cvtepi32_ps (x), _mm_set1_ps (kScale));
            const int q = (pos - di - 2) & (kLen - 1);   // oldest of the four taps
            const __m128 back = _mm_add_ps (_mm_add_ps (_mm_mul_ps (_mm_loadu_ps (buf + q), vw3), _mm_mul_ps (_mm_loadu_ps (buf + q + 1), vw2)), _mm_add_ps (_mm_mul_ps (_mm_loadu_ps (buf + q + 2), vw1), _mm_mul_ps (_mm_loadu_ps (buf + q + 3), vw0)));
            const __m128 y = _mm_add_ps (_mm_mul_ps (wh, _mm_add_ps (va, _mm_mul_ps (vb, w))), back);
            float ys[4]; _mm_storeu_ps (ys, y);
            for (int k = 0; k < m; ++k) { const int p = (pos + k) & (kLen - 1); buf[p] = ys[k]; if (p < 8) buf[kLen + p] = ys[k]; }
            pos = (pos + m) & (kLen - 1);
            const __m128 g = _mm_mul_ps (_mm_set1_ps (out), _mm_add_ps (_mm_set1_ps (g0), _mm_mul_ps (step, _mm_set1_ps (dg)))), t = _mm_add_ps (_mm_set1_ps (t0), _mm_mul_ps (step, _mm_set1_ps (dt)));
            const __m128 v = _mm_add_ps (_mm_mul_ps (y, g), _mm_mul_ps (wh, t));
            g0 += 4.0f * dg; t0 += 4.0f * dt;
            if (m == 4) { _mm_storeu_ps (L + i, _mm_add_ps (_mm_loadu_ps (L + i), _mm_mul_ps (v, vl))); _mm_storeu_ps (R + i, _mm_add_ps (_mm_loadu_ps (R + i), _mm_mul_ps (v, vr))); }
            else { float vsv[4]; _mm_storeu_ps (vsv, v); for (int k = 0; k < m; ++k) { L[i + k] += vsv[k] * l; R[i + k] += vsv[k] * r; } }
        }
        _mm_storeu_si128 ((__m128i*) rng, x);
       #else
        for (int i = 0; i < n; i += 4)
        {
            const int m = std::min (4, n - i), q = (pos - di - 2) & (kLen - 1);
            float ys[4];
            for (int k = 0; k < 4; ++k)
            {
                float w = 0.5f + 0.5f * c4[k]; w *= w; w *= w;
                const float nc = c4[k] * r4c - s4[k] * r4s; s4[k] = s4[k] * r4c + c4[k] * r4s; c4[k] = nc;
                rng[k] ^= rng[k] << 13; rng[k] ^= rng[k] >> 17; rng[k] ^= rng[k] << 5;
                const float wh = (float) (int32_t) rng[k] * kScale;
                ys[k] = wh * (a + b * w) + buf[q + k] * w3 + buf[q + k + 1] * w2 + buf[q + k + 2] * w1 + buf[q + k + 3] * w0;
                if (k < m) { const float v = ys[k] * out * (g0 + dg * (float) (k + 1)) + wh * (t0 + dt * (float) (k + 1)); L[i + k] += v * l; R[i + k] += v * r; }
            }
            for (int k = 0; k < m; ++k) { const int p = (pos + k) & (kLen - 1); buf[p] = ys[k]; if (p < 8) buf[kLen + p] = ys[k]; }
            pos = (pos + m) & (kLen - 1); g0 += 4.0f * dg; t0 += 4.0f * dt;
        }
       #endif
    }
};

// The colour, for a whole section: every player in it plays the same instrument.
struct Tone
{
    SVF hp[2], l1[2], l2[2]; Bell b1[2], b2[2]; float norm = 1.0f, key[9] {}; bool fresh = true;
    const Colour* was = nullptr; float wasScale = 0.0f, wasTop = 0.0f, wasRate = 0.0f; bool still = false;   // nothing to do while nothing moves
    // cls: colour; scale: a bigger or smaller instrument; top: octaves the upper end moves
    void set (const Colour& c, float scale, float top, float sr)
    {
        if (still && ! fresh && was == &c && wasScale == scale && wasRate == sr && std::fabs (top - wasTop) < 0.01f) return;
        const float want[9] = { std::log2 (c.hp * scale), std::log2 (c.lp * scale) + top, std::log2 (c.b1 * scale), c.d1, c.q1, std::log2 (c.b2 * scale) + 0.5f * top, c.d2, c.q2, sr };
        bool moved = fresh;
        for (int i = 0; i < 9; ++i)
        {   // glide between instruments
            const float d = want[i] - key[i];
            if (std::fabs (d) > (i == 3 || i == 6 ? 0.05f : 0.012f)) moved = true;
            key[i] = fresh ? want[i] : key[i] + 0.12f * d;
        }
        still = ! moved; was = &c; wasScale = scale; wasTop = top; wasRate = sr;
        if (! moved) return;
        fresh = false; key[8] = sr;
        const float fh = std::exp2 (key[0]), fl = std::min (std::exp2 (key[1]), 0.45f * sr), f1 = std::exp2 (key[2]), f2 = std::min (std::exp2 (key[5]), 0.45f * sr);
        for (int ch = 0; ch < 2; ++ch)
        {
            hp[ch].set (fh, 0.7f, sr); l1[ch].set (fl, 0.6f, sr); l2[ch].set (fl, 0.6f, sr);
            b1[ch].set (f1, key[4], key[3], sr); b2[ch].set (f2, key[7], key[6], sr);
        }
        // level: whatever the colour, the same power comes out
        float sum = 0.0f, prev = 0.0f;
        for (int i = 0; i <= 40; ++i)
        {
            const float f = 50.0f * std::exp2 (0.215f * (float) i); if (f > 0.48f * sr) break;
            auto sec = [&] (float fc, float q, int kind, float db)
            {   // squared magnitude of a second-order section
                const float x = f / fc, x2 = x * x, re = 1.0f - x2;
                if (kind == 0) { const float im = x / q; return x2 * x2 / (re * re + im * im); }
                if (kind == 1) { const float im = x / q; return 1.0f / (re * re + im * im); }
                const float A = std::pow (10.0f, db / 40.0f), n = x * A / q, d = x / (A * q); return (re * re + n * n) / (re * re + d * d);
            };
            const float lo = sec (fl, 0.6f, 1, 0), h = sec (fh, 0.7f, 0, 0) * lo * lo * sec (f1, key[4], 2, key[3]) * sec (f2, key[7], 2, key[6]);
            sum += h * (f - prev); prev = f;
        }
        norm = 1.0f / std::sqrt (std::max (1.0e-6f, sum / (0.5f * sr)));
    }
    inline float process (int ch, float x)
    {
        hp[ch].tick (x); l1[ch].tick (hp[ch].hp); l2[ch].tick (l1[ch].lp);
        return norm * b2[ch].process (b1[ch].process (l2[ch].lp));
    }
    void reset() { for (int ch = 0; ch < 2; ++ch) { hp[ch].reset(); l1[ch].reset(); l2[ch].reset(); b1[ch].reset(); b2[ch].reset(); } fresh = true; }
};
} // namespace sk::air
