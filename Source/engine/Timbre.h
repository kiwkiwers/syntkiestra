// syntkiestra: spectral model of a player, body resonances and mutes.
//
// Every player is an additive harmonic series plus shaped noise (deterministic + stochastic, after Serra & Smith's
// Spectral Modeling Synthesis). What the series is made of is in World.h and Players.h, what techniques do to it in
// Technique.h; here are the pieces they share, the resonances of a section and the mutes of the brass.
#pragma once
#include "Dsp.h"
#include "Players.h"
#include "Arranger.h"
#include "Params.h"

namespace sk
{
struct SpecIn
{
    int family = STRINGS;
    int section = 0;
    int tech = 0;
    float techAmt = 1.0f;
    float pos = 0.5f;        // bow position / embouchure, 0..1
    float sordino = 0.0f;    // strings mute, 0..1 (blends while the mute goes on or off)
    float practice = 0.0f;   // the same for the heavy practice mute
    float f0 = 440.0f;
    float sr = 48000.0f;
    int kCap = 40;
    float dyn = 0.5f;        // effective dynamics 0..1
    float colour = 0.0f;     // -1..1
    float bite = 0.0f;       // transient brightness 0..1
    uint32_t grain = 0;      // this player on this note: no two harmonics on a string sound alike
    float mute[2] { 0.0f, 0.0f }; int muteKind[2] { 0, 0 };   // mutes in the brass: the one going in and the one coming out
    float finger = 0.0f;     // how far into the other fingering of a colour trill, 0..1
};

struct SpecOut
{
    alignas (32) float a[kMaxPartials] {};
    int K = 1;
    float levelDb = 0.0f;    // technique level offset
    float noise = 1.0f;      // noise multiplier
    float vibScale = 1.0f;
    float airTop = 0.0f;     // how far the noise opens up at the top, octaves
    float toneDb = 0.0f;     // the tone alone, without its noise
    float airMin = 0.0f, airRing = 0.0f, airOpen = 0.0f;   // techniques made of air: the least of it, how long it rings in string or pipe, how little it pulses
    void plain() { levelDb = 0.0f; noise = 1.0f; vibScale = 1.0f; airTop = toneDb = airMin = airRing = airOpen = 0.0f; }
    // techniques that are more air than tone, the same on every instrument
    void onlyAir (float A, float toneDown, float airUp, float ring) { toneDb = -toneDown * A; noise = 1.0f + (airUp - 1.0f) * A; airMin = 0.9f * A; airRing = ring * A; airOpen = 0.65f * A; vibScale = 1.0f - 0.7f * A; }
};

struct LogTable
{
    float log2k[kMaxPartials + 1], pontRise[kMaxPartials + 1];
    LogTable()
    {
        log2k[0] = 0; pontRise[0] = 0;
        for (int k = 1; k <= kMaxPartials; ++k) { log2k[k] = std::log2 ((float) k); pontRise[k] = 1.0f - std::exp (-(k - 1) / 6.0f); }
    }
};
inline const LogTable& logTable() { static const LogTable t; return t; }

// ---------------------------------------------------------------- body resonances
struct Mode { float hz, db, q; };
constexpr int kBodyModes = 10;
struct BodyBank
{
    Bell bL[kBodyModes], bR[kBodyModes];
    float key = -1;
    void set (const Mode* m, float sr)
    {
        for (int i = 0; i < kBodyModes; ++i) { bL[i].set (m[i].hz, m[i].q, m[i].db, sr); bR[i].set (m[i].hz, m[i].q, m[i].db, sr); }
    }
    inline void process (float& l, float& r)
    {
        for (int i = 0; i < kBodyModes; ++i) { l = bL[i].process (l); r = bR[i].process (r); }
    }
    void reset() { for (int i = 0; i < kBodyModes; ++i) { bL[i].reset(); bR[i].reset(); } }
};

// All nine sections' body resonances, left and right, run side by side: 18 chains in 20 lanes.
// Each chain is a cascade of bell filters (TPT state variable), so the modes of one chain are
// serial, but the chains are independent and vectorise four at a time.
struct BodySimd
{
    static constexpr int kChains = (2 * kNumSections + 3) & ~3;   // padded to a multiple of four
    alignas (16) float a1[kBodyModes][kChains] {}, a2[kBodyModes][kChains] {}, a3[kBodyModes][kChains] {}, km[kBodyModes][kChains] {};
    alignas (16) float ic1[kBodyModes][kChains] {}, ic2[kBodyModes][kChains] {};

    void load (int sec, const BodyBank& b)
    {
        for (int i = 0; i < kBodyModes; ++i)
            for (int c = 0; c < 2; ++c)
            {
                const Bell& bl = c == 0 ? b.bL[i] : b.bR[i];
                const int l = 2 * sec + c;
                a1[i][l] = bl.f.a1; a2[i][l] = bl.f.a2; a3[i][l] = bl.f.a3; km[i][l] = bl.m * bl.f.k;
            }
    }
    void reset()
    {
        for (int i = 0; i < kBodyModes; ++i) for (int l = 0; l < kChains; ++l) ic1[i][l] = ic2[i][l] = 0.0f;
    }
    // x: 16 lanes, processed in place (lanes 2s and 2s+1 are section s left and right)
    inline void process (float* x)
    {
#if SK_SIMD_SSE
        for (int v = 0; v < kChains; v += 4)
        {
            __m128 X = _mm_load_ps (x + v);
            const __m128 two = _mm_set1_ps (2.0f);
            for (int i = 0; i < kBodyModes; ++i)
            {
                const __m128 c1 = _mm_load_ps (&ic1[i][v]), c2 = _mm_load_ps (&ic2[i][v]);
                const __m128 A1 = _mm_load_ps (&a1[i][v]), A2 = _mm_load_ps (&a2[i][v]), A3 = _mm_load_ps (&a3[i][v]);
                const __m128 v3 = _mm_sub_ps (X, c2);
                const __m128 v1 = _mm_add_ps (_mm_mul_ps (A1, c1), _mm_mul_ps (A2, v3));
                const __m128 v2 = _mm_add_ps (c2, _mm_add_ps (_mm_mul_ps (A2, c1), _mm_mul_ps (A3, v3)));
                _mm_store_ps (&ic1[i][v], _mm_sub_ps (_mm_mul_ps (two, v1), c1));
                _mm_store_ps (&ic2[i][v], _mm_sub_ps (_mm_mul_ps (two, v2), c2));
                X = _mm_add_ps (X, _mm_mul_ps (_mm_load_ps (&km[i][v]), v1));
            }
            _mm_store_ps (x + v, X);
        }
#else
        for (int l = 0; l < kChains; ++l)
        {
            float X = x[l];
            for (int i = 0; i < kBodyModes; ++i)
            {
                const float v3 = X - ic2[i][l];
                const float v1 = a1[i][l] * ic1[i][l] + a2[i][l] * v3;
                const float v2 = ic2[i][l] + a2[i][l] * ic1[i][l] + a3[i][l] * v3;
                ic1[i][l] = 2.0f * v1 - ic1[i][l]; ic2[i][l] = 2.0f * v2 - ic2[i][l];
                X += km[i][l] * v1;
            }
            x[l] = X;
        }
#endif
    }
};

// Brass mutes and cuivre colouring, applied to the brass section bus.
struct MuteFilter
{
    SVF hpL, hpR, lpL, lpR;
    Bell p1L, p1R, p2L, p2R;
    int mute = 0; float gain = 1.0f; float key = -1;
    void configure (int m, float harmonPos, float cuivre, float sr)
    {
        const float k = m * 10.0f + harmonPos + cuivre * 100.0f;
        if (k == key) return;
        key = k; mute = m;
        switch (m)
        {
            case tech::M_STRAIGHT:
                hpL.set (350, 0.7f, sr); hpR.set (350, 0.7f, sr);
                p1L.set (1800, 2.0f, 9, sr); p1R.set (1800, 2.0f, 9, sr);
                p2L.set (900, 2.0f, -6, sr); p2R.set (900, 2.0f, -6, sr);
                gain = dbToGain (-5); break;
            case tech::M_CUP:
                lpL.set (1900, 0.7f, sr); lpR.set (1900, 0.7f, sr);
                p1L.set (800, 1.5f, 5, sr); p1R.set (800, 1.5f, 5, sr);
                p2L.set (3000, 1.0f, -6, sr); p2R.set (3000, 1.0f, -6, sr);
                gain = dbToGain (-8); break;
            case tech::M_HARMON:
            {
                const float hz = 1600.0f + 1000.0f * harmonPos;
                hpL.set (650, 0.7f, sr); hpR.set (650, 0.7f, sr);
                p1L.set (hz, 5.0f, 14, sr); p1R.set (hz, 5.0f, 14, sr);
                p2L.set (hz * 2.1f, 3.0f, 5, sr); p2R.set (hz * 2.1f, 3.0f, 5, sr);
                gain = dbToGain (-9); break;
            }
            default:
                p1L.set (2600, 2.0f, 6.0f * cuivre, sr); p1R.set (2600, 2.0f, 6.0f * cuivre, sr);
                gain = 1.0f; break;
        }
    }
    inline void process (float& l, float& r)
    {
        switch (mute)
        {
            case tech::M_STRAIGHT: hpL.tick (l); hpR.tick (r); l = p2L.process (p1L.process (hpL.hp)); r = p2R.process (p1R.process (hpR.hp)); break;
            case tech::M_CUP:      lpL.tick (l); lpR.tick (r); l = p2L.process (p1L.process (lpL.lp)); r = p2R.process (p1R.process (lpR.lp)); break;
            case tech::M_HARMON:   hpL.tick (l); hpR.tick (r); l = p2L.process (p1L.process (hpL.hp)); r = p2R.process (p1R.process (hpR.hp)); break;
            default:               l = p1L.process (l); r = p1R.process (r); break;
        }
        l *= gain; r *= gain;
    }
    void reset() { hpL.reset(); hpR.reset(); lpL.reset(); lpR.reset(); p1L.reset(); p1R.reset(); p2L.reset(); p2R.reset(); }
};
} // namespace sk
