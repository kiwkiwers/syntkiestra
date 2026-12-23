// syntkiestra: how real players sound, start, connect and never quite hold still.
//
// Everything here is measured (PlayersData.h; the tools are in tools/measure). A player is described by
//  - its harmonics at every height and loudness, on top of the resonances of its body. A low horn note, a high one
//    and a loud one are three different sounds, not one sound moved about;
//  - how a note begins: which part of the tone arrives when. On a horn the fundamental speaks at once and the brass
//    follows a tenth of a second later; on a string everything comes with the bow, the scratch a little ahead;
//  - how one note becomes the next: the tone dips, the pitch jumps at the bottom of the dip in about a hundredth of a
//    second, and the tone recovers more slowly than it fell. Up is not the same as down, a step not the same as a leap;
//  - how much each harmonic wanders while a note is held.
// Instruments nobody measured borrow the nearest relative's beginnings and connections, not its tone.
#pragma once
#include "Dsp.h"
#include "PlayersData.h"

namespace sk
{
constexpr int kMaxPartials = 64;

namespace players
{
enum Ins { VIOLIN, VIOLA, CELLO, DBASS, FLUTE, OBOE, CLARINET, BASSOON, HORN, TRUMPET, TROMBONE, TUBA, kIns };
using data::kReg; using data::kDyn; using data::kParts; using data::kTimes; using data::kPlaces;

constexpr int kBinsPerOct = 48, kBins = 10 * kBinsPerOct;   // response curves, from 20 Hz

struct Grid { float lo = 48.0f, hi = 84.0f; int regs = 0; float db[kReg][kDyn][kMaxPartials] {}; };   // regs 0: not measured
struct Start { float ms[kDyn][2]; float part[kDyn][2][kParts][kTimes]; };
struct Slur
{
    float dip[2][2];                 // dB: [step, leap][up, down]
    float high;                      // how much further the high harmonics dip, dB
    float fall, rise, highRise;      // ms
    float glide[2];                  // how long the pitch takes: step, leap, ms
};
struct Life { float slow, fast; float at[kParts]; };   // dB: slower than 3 Hz and quicker, and the share of it in each part of the tone
struct Model { Grid grid; Start start; Slur slur; Life life; };

// Where harmonic k lies among the six parts of kStart
inline float partOf (int k)
{
    static const float edge[kParts] = { 1.0f, 2.0f, 3.5f, 6.0f, 10.0f, 16.0f };
    if (k <= 1) return 0.0f;
    for (int i = 1; i < kParts; ++i) if ((float) k <= edge[i]) return (float) (i - 1) + (std::log2 ((float) k) - std::log2 (edge[i - 1])) / (std::log2 (edge[i]) - std::log2 (edge[i - 1]));
    return (float) (kParts - 1);
}

struct Tables
{
    Model of[kIns];
    float body[kIns][kBins + 2] {};             // the resonances, dB
    float section[kIns][kBins + 2] {};          // how a section in a hall differs from the soloist, dB
    float height[3][kPlaces][kMaxPartials] {};  // bowed, flute, reed: what height does to instruments that weren't measured
    int partLo[kMaxPartials] {}; float partX[kMaxPartials] {};

    static float along (const int16_t* v, const float* at, int n, float x)
    {
        if (x <= at[0]) return 0.1f * (float) v[0];
        for (int i = 1; i < n; ++i) if (x <= at[i]) return 0.1f * lerpf ((float) v[i - 1], (float) v[i], (x - at[i - 1]) / (at[i] - at[i - 1]));
        return 0.1f * (float) v[n - 1];
    }
    Tables()
    {
        using namespace data;
        float lk[kKnots]; for (int i = 0; i < kKnots; ++i) lk[i] = std::log2 (kKnot[i]);
        for (int k = 0; k < kMaxPartials; ++k) { const float p = partOf (k + 1); partLo[k] = std::min (kParts - 2, (int) p); partX[k] = p - (float) partLo[k]; }
        for (int c = 0; c < 3; ++c) for (int p = 0; p < kPlaces; ++p) for (int k = 0; k < kMaxPartials; ++k) height[c][p][k] = along (kHeight[c][p], lk, kKnots, std::log2 ((float) (k + 1)));
        static const Slur slurs[kIns] = {
            { { { 7.0f, 6.0f }, { 6.8f, 3.6f } }, 1.0f, 28, 32, 45, { 24, 12 } },     // violin
            { { { 7.6f, 6.4f }, { 5.2f, 4.6f } }, 1.5f, 30, 34, 50, { 28, 13 } },     // viola
            { { { 7.0f, 6.4f }, { 6.6f, 8.0f } }, 1.8f, 34, 40, 50, { 30, 24 } },     // cello
            { { { 5.6f, 4.6f }, { 2.6f, 3.2f } }, 1.2f, 38, 44, 55, { 34, 28 } },     // double bass
            { { { 5.4f, 6.8f }, { 9.0f, 11.8f } }, 1.5f, 18, 18, 40, { 15, 8 } },     // flute
            { { { 6.2f, 7.4f }, { 7.8f, 9.6f } }, 2.5f, 18, 16, 30, { 11, 8 } },      // oboe
            { { { 3.4f, 2.6f }, { 6.6f, 8.4f } }, 5.0f, 14, 16, 30, { 12, 7 } },      // clarinet
            { { { 7.6f, 5.0f }, { 5.4f, 7.2f } }, 3.0f, 18, 15, 25, { 16, 14 } },     // bassoon
            { { { 11.0f, 7.6f }, { 8.0f, 8.0f } }, 6.0f, 28, 40, 62, { 34, 34 } },    // horn
            { { { 9.0f, 8.4f }, { 10.0f, 10.4f } }, 5.0f, 24, 26, 48, { 16, 14 } },   // trumpet
            { { { 11.0f, 9.4f }, { 11.0f, 11.6f } }, 9.0f, 30, 32, 48, { 24, 26 } },  // trombone
            { { { 9.6f, 7.8f }, { 8.0f, 10.6f } }, 3.0f, 34, 36, 55, { 28, 28 } },    // tuba
        };
        static const Life lives[kIns] = {   // what is left to add once vibrato and resonances have done their part
            { 1.2f, 2.6f, { 0.32f, 0.40f, 0.62f, 0.95f, 1.15f, 1.15f } }, { 1.2f, 2.5f, { 0.34f, 0.44f, 0.72f, 0.95f, 1.10f, 1.15f } },
            { 1.6f, 1.6f, { 0.30f, 0.36f, 0.50f, 1.00f, 1.25f, 1.25f } }, { 1.5f, 1.2f, { 0.32f, 0.36f, 0.48f, 1.00f, 1.30f, 1.45f } },
            { 1.4f, 1.7f, { 0.20f, 0.42f, 0.70f, 1.00f, 1.20f, 1.20f } }, { 1.1f, 1.0f, { 0.25f, 0.32f, 0.70f, 1.00f, 1.45f, 1.70f } },
            { 2.0f, 0.8f, { 0.14f, 0.42f, 0.62f, 1.00f, 1.35f, 1.60f } }, { 0.6f, 0.7f, { 0.32f, 0.32f, 0.55f, 1.00f, 1.30f, 1.40f } },
            { 0.8f, 0.4f, { 0.18f, 0.28f, 0.65f, 1.00f, 1.50f, 1.80f } }, { 1.4f, 1.1f, { 0.20f, 0.36f, 0.58f, 1.00f, 1.45f, 1.75f } },
            { 0.9f, 0.5f, { 0.20f, 0.24f, 0.62f, 1.00f, 1.70f, 2.10f } }, { 1.3f, 0.7f, { 0.15f, 0.42f, 0.55f, 1.00f, 1.60f, 2.10f } },
        };
        for (int i = 0; i < kIns; ++i)
        {
            auto& M = of[i]; M.grid.lo = (float) kRange[i][0]; M.grid.hi = (float) kRange[i][1]; M.grid.regs = kReg; M.slur = slurs[i]; M.life = lives[i];
            for (int r = 0; r < kReg; ++r) for (int d = 0; d < kDyn; ++d) for (int k = 0; k < kMaxPartials; ++k) M.grid.db[r][d][k] = along (kGrid[i][r][d], lk, kKnots, std::log2 ((float) (k + 1)));
            for (int d = 0; d < kDyn; ++d) for (int g = 0; g < 2; ++g) { M.start.ms[d][g] = kStartMs[i][d][g]; for (int p = 0; p < kParts; ++p) for (int t = 0; t < kTimes; ++t) M.start.part[d][g][p][t] = 0.01f * (float) kStart[i][d][g][p][t]; }
            float ta[kTone]; for (int b = 0; b < kTone; ++b) ta[b] = (float) b;
            for (int b = 0; b < kBins + 2; ++b)
            {
                const float hz = 20.0f * std::exp2 ((float) b / kBinsPerOct), h = 2.0f * std::log2 (hz / 63.0f), solo = along (kToneDb[i][0], ta, kTone, h);
                const float x = 12.0f * std::log2 (hz / 50.0f); const int j = std::clamp ((int) std::floor (x), 0, kBody - 2); const float u = clampf (x - (float) j, 0.0f, 1.0f);
                body[i][b] = 0.1f * lerpf ((float) kBodyDb[i][j], (float) kBodyDb[i][j + 1], u) + solo;
                section[i][b] = along (kToneDb[i][1], ta, kTone, h) - solo;
            }
        }
    }
};
inline const Tables& tables() { static const Tables t; return t; }
inline const Model& model (int ins) { return tables().of[ins]; }

// The harmonics of one player at this height and loudness, dB (without the body)
inline void source (const Grid& G, float f0, float dyn, int K, float* db)
{
    const float note = 69.0f + 12.0f * std::log2 (std::max (f0, 8.0f) / 440.0f);
    const float r = G.regs > 1 ? clampf ((note - G.lo) / std::max (1.0f, G.hi - G.lo), 0.0f, 1.0f) * (float) (G.regs - 1) : 0.0f; const int r0 = std::min (std::max (0, G.regs - 2), (int) r); const float rx = r - (float) r0; const int r1 = std::min (r0 + 1, G.regs - 1);
    const int d0 = dyn < data::kDynAt[1] ? 0 : 1; const float dx = clampf ((dyn - data::kDynAt[d0]) / (data::kDynAt[d0 + 1] - data::kDynAt[d0]), -0.28f, 1.125f);
    const float w00 = (1.0f - rx) * (1.0f - dx), w01 = (1.0f - rx) * dx, w10 = rx * (1.0f - dx), w11 = rx * dx;
    const float *a = G.db[r0][d0], *b = G.db[r0][d0 + 1], *c = G.db[r1][d0], *e = G.db[r1][d0 + 1];
    for (int k = 0; k < K; ++k) db[k] = w00 * a[k] + w01 * b[k] + w10 * c[k] + w11 * e[k];
}

// A grid from its values at the sixteen measured harmonics ([height][loudness][harmonic], dB), and back
inline void spread (const float* v, int regs, float lo, float hi, Grid& G)
{
    using namespace data; float lk[kKnots]; for (int i = 0; i < kKnots; ++i) lk[i] = std::log2 (kKnot[i]);
    G.lo = lo; G.hi = std::max (hi, lo + 1.0f); G.regs = std::clamp (regs, 1, kReg);
    for (int r = 0; r < G.regs; ++r) for (int d = 0; d < kDyn; ++d) for (int k = 0; k < kMaxPartials; ++k)
    {
        const float* q = v + (r * kDyn + d) * kKnots; const float x = std::log2 ((float) (k + 1)); int i = 1; while (i < kKnots - 1 && x > lk[i]) ++i;
        G.db[r][d][k] = lerpf (q[i - 1], q[i], clamp01 ((x - lk[i - 1]) / (lk[i] - lk[i - 1])));
    }
}
inline void gather (const Grid& G, float* v) { using namespace data; for (int r = 0; r < G.regs; ++r) for (int d = 0; d < kDyn; ++d) for (int i = 0; i < kKnots; ++i) v[(r * kDyn + d) * kKnots + i] = G.db[r][d][std::min (kMaxPartials, (int) kKnot[i]) - 1]; }

// How long a note takes to arrive, ms (the time until it is all there, not until it is heard)
inline float startMs (const Start& S, float place, float dyn)
{
    const int d0 = dyn < data::kDynAt[1] ? 0 : 1; const float dx = clampf ((dyn - data::kDynAt[d0]) / (data::kDynAt[d0 + 1] - data::kDynAt[d0]), 0.0f, 1.0f), g = clamp01 (place);
    return lerpf (lerpf (S.ms[d0][0], S.ms[d0][1], g), lerpf (S.ms[d0 + 1][0], S.ms[d0 + 1][1], g), dx);
}
// How far each harmonic has come at time u (in units of startMs): 1 is where it settles
inline void startGains (const Start& S, float place, float dyn, float u, int K, float* w)
{
    using namespace data;
    int t = 0; while (t < kTimes - 2 && u > kTime[t + 1]) ++t; const float tx = clamp01 ((u - kTime[t]) / (kTime[t + 1] - kTime[t]));
    const int d0 = dyn < kDynAt[1] ? 0 : 1; const float dx = clampf ((dyn - kDynAt[d0]) / (kDynAt[d0 + 1] - kDynAt[d0]), 0.0f, 1.0f), g = clamp01 (place);
    float p[kParts];
    for (int i = 0; i < kParts; ++i)
    {
        auto at = [&] (int d, int q) { const float* v = S.part[d][q][i]; return lerpf (v[t], v[t + 1], tx); };
        p[i] = lerpf (lerpf (at (d0, 0), at (d0, 1), g), lerpf (at (d0 + 1, 0), at (d0 + 1, 1), g), dx);
    }
    const auto& T = tables();
    for (int k = 0; k < K; ++k) w[k] = lerpf (p[T.partLo[k]], p[T.partLo[k] + 1], T.partX[k]);
}

// Slow noise to look up instead of working it out: two octaves of smoothed random values, unit variance
struct Drift
{
    static constexpr int kLen = 8192, kKnot = 32;   // one new value every 32 steps
    float v[kLen];
    Drift()
    {
        const int n = kLen / kKnot; std::vector<float> a ((size_t) n); for (int i = 0; i < n; ++i) a[(size_t) i] = 2.0f * hashUnit (hash32 ((uint32_t) i * 7919u + 17u)) - 1.0f;
        double s = 0.0; for (int i = 0; i < kLen; ++i)
        {   // through the values without corners (Catmull-Rom)
            const int k = i / kKnot; const float x = (float) (i % kKnot) / kKnot, p0 = a[(size_t) ((k + n - 1) % n)], p1 = a[(size_t) k], p2 = a[(size_t) ((k + 1) % n)], p3 = a[(size_t) ((k + 2) % n)];
            v[i] = p1 + 0.5f * x * (p2 - p0 + x * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + x * (3.0f * (p1 - p2) + p3 - p0))); s += (double) v[i] * v[i];
        }
        const float g = 1.0f / (float) std::sqrt (s / kLen); for (float& x : v) x *= g;
    }
};
inline const Drift& drift() { static const Drift d; return d; }
// ms: time; seed: this player. Adds the wandering of every harmonic, dB
inline void wander (const Life& L, double ms, uint32_t seed, float amount, int K, float* db)
{
    if (amount < 0.001f) return;
    const auto& D = drift(); const auto& T = tables();
    const float as = L.slow * amount, af = L.fast * amount; const int ps = (int) std::fmod (ms * 0.001 * 1.9 * Drift::kKnot, (double) Drift::kLen), pf = (int) std::fmod (ms * 0.001 * 13.0 * Drift::kKnot, (double) Drift::kLen);
    uint32_t h = seed;
    for (int k = 0; k < K; ++k)
    {
        h = h * 1664525u + 1013904223u;   // every harmonic reads its own stretch
        const float w = lerpf (L.at[T.partLo[k]], L.at[T.partLo[k] + 1], T.partX[k]);
        db[k] += w * (as * D.v[(ps + (int) (h >> 19)) & (Drift::kLen - 1)] + af * D.v[(pf + (int) (h >> 7)) & (Drift::kLen - 1)]);
    }
}
} // namespace players
} // namespace sk
