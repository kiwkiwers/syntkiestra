// syntkiestra: the synth side of every player.
//
// Each player is a sum of harmonics, whether they play an instrument or a waveform. So a waveform here is a list of harmonics,
// a filter is a curve over them, and an instrument and a synth can share one note: the start from one and the rest from the
// other, or the lower half and the upper half.
#pragma once
#include "World.h"

namespace sk::synth
{
// ---------------------------------------------------------------- waves
struct Waves
{
    float root[kWaves][kMaxPartials] {};   // square roots of the amplitudes: that is where two waves are blended
    Waves()
    {
        auto prime = [] (int k) { if (k < 2) return false; for (int i = 2; i * i <= k; ++i) if (k % i == 0) return false; return true; };
        auto smooth3 = [] (int k) { while (k % 2 == 0) k /= 2; while (k % 3 == 0) k /= 3; return k == 1; };   // only octaves and fifths
        auto bump = [] (float k, float at, float w) { const float x = (k - at) / w; return std::exp (-0.5f * x * x); };
        for (int i = 0; i < kMaxPartials; ++i)
        {
            const int k = i + 1; const float f = (float) k;
            auto set = [&] (int w, float a) { root[w][i] = std::sqrt (std::max (0.0f, a)); };
            set (SAW, 1.0f / f);
            set (SQUARE, (k & 1) ? 1.0f / f : 0.0f);
            set (PULSE, std::fabs (std::sin (kPi * f * 0.25f)) * 1.41f / f);
            set (TRIANGLE, (k & 1) ? 1.0f / (f * f) : 0.0f);
            static const float bars[17] = { 0, 1.0f, 0.75f, 0.55f, 0.5f, 0, 0.3f, 0, 0.25f, 0, 0.12f, 0, 0.1f, 0, 0, 0, 0.06f };
            set (ORGAN, k < 17 ? bars[k] : 0.0f);
            set (GLASS, k == 1 ? 1.0f : k == 2 ? 0.18f : k == 3 ? 0.42f : k == 5 ? 0.28f : k == 7 ? 0.18f : k >= 9 && k <= 14 ? 0.09f / (float) (k - 8) : 0.0f);
            set (SOFT, std::pow (f, -1.7f));
            set (HOLLOW, ((k & 1) ? 1.0f : 0.14f) / std::pow (f, 1.15f));
            set (THIN, std::fabs (std::sin (kPi * f * 0.055f)) / (f * 0.17f));
            set (VOX, std::pow (f, -0.8f) * (0.12f + bump (f, 3.0f, 0.9f) + 0.9f * bump (f, 5.0f, 1.0f) + 0.55f * bump (f, 12.0f, 1.6f) + 0.35f * bump (f, 16.0f, 2.0f)));
            static const int at[11] = { 1, 2, 3, 5, 7, 9, 12, 16, 21, 27, 34 }; static const float strong[11] = { 0.7f, 1.0f, 0.55f, 0.62f, 0.36f, 0.4f, 0.27f, 0.2f, 0.13f, 0.09f, 0.06f };
            float bell = 0.0f; for (int j = 0; j < 11; ++j) if (at[j] == k) bell = strong[j];
            set (BELL, bell);
            set (FIFTHS, smooth3 (k) ? std::pow (f, -0.65f) : 0.0f);
            set (OCTAVES, (k & (k - 1)) == 0 ? std::pow (f, -0.4f) : 0.0f);
            set (PRIMES, k == 1 || prime (k) ? std::pow (f, -0.8f) : 0.0f);
            set (CLUSTER, k == 1 ? 0.45f : k >= 8 && k <= 15 ? 0.42f - 0.02f * (f - 8.0f) : 0.02f / f);
            set (DUST, k == 1 ? 0.8f : hashUnit (hash32 ((uint32_t) k * 7919u + 3u)) < 0.45f ? std::pow (f, -0.6f) * (0.3f + 0.7f * hashUnit (hash32 ((uint32_t) k * 104729u + 5u))) : 0.0f);
        }
        // tones caught from the measured players, in the middle of their range at a medium loudness: just the harmonics, no body
        static const int who[TRUMPET_TONE - VIOLIN_TONE + 1] = { 0, 2, 4, 5, 6, 7, 8, 9 }; static const float hz[TRUMPET_TONE - VIOLIN_TONE + 1] = { 440, 147, 523, 440, 294, 175, 233, 392 };
        for (int w = VIOLIN_TONE; w <= TRUMPET_TONE; ++w)
        {
            float db[kMaxPartials]; players::source (players::model (who[w - VIOLIN_TONE]).grid, hz[w - VIOLIN_TONE], 0.6f, kMaxPartials, db);
            float top = -200.0f; for (float d : db) top = std::max (top, d);
            for (int k = 0; k < kMaxPartials; ++k) root[w][k] = std::pow (10.0f, std::max (-90.0f, db[k] - top) / 40.0f);
        }
    }
};
inline const Waves& waves() { static const Waves w; return w; }

// the harmonics drawn by hand: 32 heights over 48 dB, falling away above the last
inline void drawn (const float* heights, float* root)
{
    float last = 0.0f;
    for (int k = 0; k < kMaxPartials; ++k)
    {
        const float v = k < kDrawn ? heights[k] : 0.0f;
        const float a = k < kDrawn ? (v <= 0.005f ? 0.0f : std::pow (10.0f, (v - 1.0f) * 48.0f / 20.0f)) : last * std::pow ((float) kDrawn / (float) (k + 1), 1.4f);
        if (k >= kDrawn - 4 && k < kDrawn) last += 0.25f * a;
        root[k] = std::sqrt (a);
    }
}

// The point between two waves. Halfway, a harmonic that only one of them has is already quieter than half, so the way there
// sounds like one wave changing and not like two at once. Returns the power
inline float between (const float* a, const float* b, float x, int K, float* w)
{
    float p = 0.0f;
    for (int k = 0; k < K; ++k) { const float r = a[k] + (b[k] - a[k]) * x, y = r * r; w[k] = y; p += y * y; }
    return p;
}

// ---------------------------------------------------------------- harmonics that misbehave
// stretch: where the k-th harmonic really is. 0 leaves them alone, up goes over bells to the bars of a metallophone (1, 2.8, 5.4,
// 8.9), down squeezes them together
inline float stretchPower (float v) { const float x = (v - 0.5f) * 2.0f, a = std::fabs (x); return a < 0.004f ? 0.0f : x > 0.0f ? 0.55f * std::pow (a, 1.7f) : -0.34f * std::pow (a, 1.5f); }
inline void ratios (float power, int K, float* r)
{
    const auto& L = logTable();
    if (power == 0.0f) { for (int k = 0; k < K; ++k) r[k] = (float) (k + 1); return; }
    const float e = 1.0f + power; for (int k = 0; k < K; ++k) r[k] = fastExp2 (e * L.log2k[k + 1]);
}
// each harmonic wanders off on its own, the high ones further
inline void scatter (float v, double ms, uint32_t who, int K, float* r)
{
    const auto& D = players::drift(); const float cents = 90.0f * std::pow (v, 1.6f), rate = 5.0f + 9.0f * v;
    for (int k = 0; k < K; ++k)
    {
        const double x = ms * 0.001 * (double) (rate * (0.7f + 0.6f * hashUnit (who + (uint32_t) k * 13u))) + (double) (hash32 (who + (uint32_t) k * 7919u) & (players::Drift::kLen - 1));
        const double fl = std::floor (x); const int i = (int) ((int64_t) fl & (players::Drift::kLen - 1));
        const float n = lerpf (D.v[i], D.v[(i + 1) & (players::Drift::kLen - 1)], (float) (x - fl));
        r[k] *= 1.0f + 5.7762e-4f * cents * n * (0.25f + 0.75f * std::min (1.0f, (float) k / 6.0f));
    }
}
// they arrive one after another. T: seconds until the last is there; t: seconds since the note began
inline float unfoldS (float v) { return v < 0.005f ? 0.0f : 0.4f * std::pow (40.0f, v); }   // 0.4 .. 16 s
inline void unfold (int way, float t, float T, uint32_t who, int K, float* a)
{
    if (K < 2) return;
    const auto& L = logTable(); const float top = L.log2k[K], rise = 0.10f * T + 0.06f; float before = 1.0e-20f, after = 1.0e-20f;
    if (way == ROLLING)
    {   // a window goes up through them, over and over
        const float c = t / T + 0.45f * hashUnit (who + 5u), round = top + 1.2f, at = (c - std::floor (c)) * round;   // (what leaves at the top comes in at the bottom)
        for (int k = 0; k < K; ++k) { const float d = std::fabs (L.log2k[k + 1] - at), x = std::min (d, round - d) / 0.62f; before += a[k] * a[k]; a[k] *= 0.05f + fastExp (-0.5f * std::min (x * x, 60.0f)); after += a[k] * a[k]; }
        const float g = std::min (3.5f, std::pow (before / after, 0.3f)); for (int k = 0; k < K; ++k) a[k] *= g;
        return;
    }
    if (t > T + rise) return;
    for (int k = 0; k < K; ++k)
    {
        const float u = L.log2k[k + 1] / top, d = way == UPWARDS ? u : way == DOWNWARDS ? 1.0f - u : hashUnit (who + (uint32_t) k * 31u);
        before += a[k] * a[k]; a[k] *= smoothstep ((t - d * T) / rise + 0.02f); after += a[k] * a[k];
    }
    const float g = std::min (3.0f, std::pow (before / after, 0.25f)); for (int k = 0; k < K; ++k) a[k] *= g;
}

// ---------------------------------------------------------------- filter
inline float attackMs (float v) { return 3.0f * std::pow (2.0f, v * 10.0f); }       // 3 ms .. 3 s
inline float releaseMs (float v) { return 15.0f * std::pow (2.0f, v * 8.0f); }      // 15 ms .. 3.8 s

// attack, decay, sustain, release; t since the stroke, tr since the key went up (below zero: still held)
inline float envelope (float t, float tr, float atk, float dec, float sus, float rel)
{
    auto held = [&] (float x) { return x < atk ? x / atk : sus + (1.0f - sus) * fastExp (-(x - atk) / dec); };
    if (tr < 0.0f || sus < 0.001f) return held (std::max (0.0f, t));
    return held (std::max (0.0f, t - tr)) * fastExp (-tr / rel);
}

// five sung vowels, dark to bright: where their resonances are and how strong
inline void vowelAt (float x, float* hz, float* g)
{
    static const float F[6][4] = { { 260, 620, 2100, 3000 }, { 320, 780, 2300, 3100 }, { 470, 900, 2500, 3200 }, { 760, 1220, 2600, 3300 }, { 520, 1850, 2600, 3400 }, { 290, 2250, 2950, 3600 } };
    static const float G[6][4] = { { 1.0f, 0.12f, 0.03f, 0.02f }, { 1.0f, 0.35f, 0.06f, 0.03f }, { 1.0f, 0.55f, 0.10f, 0.05f }, { 1.0f, 0.75f, 0.28f, 0.14f }, { 1.0f, 0.55f, 0.40f, 0.18f }, { 1.0f, 0.45f, 0.45f, 0.25f } };
    x = clampf (x, 0.0f, 4.999f); const int i = (int) x; const float u = x - (float) i;
    for (int j = 0; j < 4; ++j) { hz[j] = F[i][j] * std::pow (F[i + 1][j] / F[i][j], u); g[j] = lerpf (G[i][j], G[i + 1][j], u); }
}

// type, corner frequency, resonance 0..1, how many octaves the envelope has moved it (vowels are moved by it as well)
inline void filter (int type, float fc, float reso, float vowel, const float* ratio, float f0, int K, float* a)
{
    const float q = 0.707f + 9.0f * reso * reso, iq = 1.0f / (q * q);
    switch (type)
    {
        case LP24: for (int k = 0; k < K; ++k)
            {   // two cascaded 2-pole lowpasses, the second one resonant
                const float r = ratio[k] * f0 / fc, r2 = r * r;
                a[k] *= 1.0f / std::sqrt ((1.0f - r2) * (1.0f - r2) + 2.0f * r2) * (1.0f / std::sqrt ((1.0f - r2) * (1.0f - r2) + r2 * iq));
            } break;
        case LP12: for (int k = 0; k < K; ++k) { const float r = ratio[k] * f0 / fc, r2 = r * r; a[k] *= 1.0f / std::sqrt ((1.0f - r2) * (1.0f - r2) + r2 * iq); } break;
        case HP24: for (int k = 0; k < K; ++k)
            {
                const float r = ratio[k] * f0 / fc, r2 = r * r;
                a[k] *= r2 / std::sqrt ((1.0f - r2) * (1.0f - r2) + 2.0f * r2) * (r2 / std::sqrt ((1.0f - r2) * (1.0f - r2) + r2 * iq));
            } break;
        case BP: { const float w = 1.0f / (0.9f + 9.0f * reso * reso); for (int k = 0; k < K; ++k) { const float r = ratio[k] * f0 / fc, x = r * w, d = 1.0f - r * r; a[k] *= (1.0f + 1.2f * reso) * x / std::sqrt (d * d + x * x); } break; }
        case NOTCH: { const float w = 1.6f - 1.2f * reso; for (int k = 0; k < K; ++k) { const float r = ratio[k] * f0 / fc, x = r * w, d = 1.0f - r * r; a[k] *= std::fabs (d) / std::sqrt (d * d + x * x); } break; }
        case COMB: { const float g = 0.45f + 0.5f * reso, n = 1.0f - 0.72f * g; for (int k = 0; k < K; ++k) { const float c = fastSinCycles (std::fmod (ratio[k] * f0 / fc + 0.25f, 1.0f)); a[k] *= n / std::sqrt (std::max (1.0e-3f, 1.0f - 2.0f * g * c + g * g)); } break; }
        case VOWEL:
        {
            float F[4], G[4]; vowelAt (vowel, F, G); const float bw = lerpf (0.42f, 0.11f, reso), up = 1.15f + 0.5f * reso;
            for (int k = 0; k < K; ++k)
            {
                const float f = ratio[k] * f0; float h = 0.03f * std::min (1.0f, 900.0f / f);
                for (int j = 0; j < 4; ++j) { const float x = (f / F[j] - F[j] / f) / (j == 0 ? bw * 1.4f : bw); h += G[j] / std::sqrt (1.0f + x * x * (1.0f + 0.15f * x * x)); }
                a[k] *= up * h;
            } break;
        }
        default: break;
    }
}

// ---------------------------------------------------------------- unstable circuits
// Every chair has its own old machine: tuned by ear years ago, with a filter and envelopes that were never quite the same as
// the neighbour's. It is the same machine every time that chair plays. Now and then something in it fails for a moment, and
// when everybody plays loudly the mains voltage drops for all of them
struct Circuit { float cents = 0, cut = 0, reso = 0, time = 1, path = 0, db = 0, attack = 1; };
inline float seatValue (uint32_t seat, uint32_t what) { return 2.0f * hashUnit (hash32 (seat * 2654435761u + what * 40503u)) - 1.0f; }
inline Circuit circuit (uint32_t seat, float note, float age, float faults, float sag, float load, double ms)
{
    Circuit c;
    if (age > 0.001f)
    {
        const auto& D = players::drift(); auto slow = [&] (uint32_t w, double rate) { const double x = ms * 0.001 * rate * players::Drift::kKnot + (double) (hash32 (seat * 31u + w) & (players::Drift::kLen - 1)); const double fl = std::floor (x); const int i = (int) ((int64_t) fl & (players::Drift::kLen - 1)); return lerpf (D.v[i], D.v[(i + 1) & (players::Drift::kLen - 1)], (float) (x - fl)); };
        c.cents = age * (11.0f * seatValue (seat, 1) + 7.0f * seatValue (seat, 2) * (note - 60.0f) / 24.0f + 6.0f * slow (11u, 0.13));
        c.cut = age * (0.8f * seatValue (seat, 3) + 0.28f * slow (12u, 0.2));
        c.reso = age * 0.22f * seatValue (seat, 4);
        c.time = std::exp2 (age * 0.9f * seatValue (seat, 5)); c.attack = std::exp2 (age * 0.7f * seatValue (seat, 8));
        c.path = age * (0.14f * seatValue (seat, 6) + 0.05f * slow (13u, 0.17));
        c.db = age * (1.6f * seatValue (seat, 7) + 0.5f * slow (14u, 0.3));
    }
    if (faults > 0.001f)
    {
        const double x = ms / 2300.0 + (double) hashUnit (hash32 (seat + 77u)), fl = std::floor (x); const uint32_t h = hash32 (seat * 131u + (uint32_t) (int64_t) fl * 2654435761u);
        if (hashUnit (h + 1u) < 0.42f * faults)
        {
            const float u = ((float) (x - fl) - 0.1f - 0.35f * hashUnit (h + 2u)) * 2300.0f, k = hashUnit (h + 3u), big = 0.5f + 0.5f * faults;
            if (u > 0.0f)
            {
                const float in = smoothstep (u / 25.0f), out = fastExp (-u / 260.0f), end = 1.0f - smoothstep ((u - 950.0f) / 250.0f);
                if (k < 0.40f) c.cents += big * (hashUnit (h + 4u) < 0.7f ? -65.0f : 35.0f) * in * out * end;                       // the oscillator slips
                else if (k < 0.68f) c.cut -= big * 2.2f * in * fastExp (-u / 340.0f) * end;                                          // the filter falls shut
                else if (k < 0.86f) c.db -= big * 15.0f * in * (1.0f - smoothstep ((u - 70.0f - 90.0f * hashUnit (h + 5u)) / 45.0f));   // a bad contact
                else c.cents += big * 14.0f * in * end * fastSinCycles ((float) std::fmod ((double) u * 0.0063, 1.0));                 // it hunts for its pitch
            }
        }
    }
    if (sag > 0.001f) { c.cents -= sag * 30.0f * load; c.cut -= sag * 1.1f * load; c.db -= sag * 2.5f * load; }
    return c;
}
} // namespace sk::synth
