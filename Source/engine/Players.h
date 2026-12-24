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
#include "PlayersB.h"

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
struct Life { float slow, fast; float at[kParts]; float cents[3]; };   // dB: slower than 1 Hz and up to 18, and the share of it in each part of the tone; the pitch: slow, a few times a second, quicker, cents
struct End { float ms[2]; float part[kParts]; float lead[kParts]; };   // how a note stops: ms the fundamental takes to fall 20 dB (low, high notes), how long the others take beside it, how much sooner they start
struct Vibrato { float hz[2]; float cents[2][kDyn]; float am; };       // low and high notes; soft to loud, either side of the note; dB the loudness moves
// Sforzato: how far the start of a hard struck note stands above what is held after it, dB; when it is half way down again, ms, and
// how steeply it gets there; how much brighter it is, dB per octave; and how much of it only comes once the bow has dug in, and
// how soon, ms. Measured on some 900 notes of OrchideaSOL (Ircam), violin to tuba
struct Sforzato
{
    float db, half, steep, bright, late, dig;
    float at (float ms) const { const float x = ms / half; return (1.0f - late * fastExp (-ms / dig)) / (1.0f + std::pow (std::max (x, 1.0e-4f), steep)); }
};
inline const Sforzato& sforzato (int ins)
{
    static const Sforzato t[kIns] = {
        { 11.5f, 680, 4.0f, 0.0f, 0.45f, 110 }, { 12.5f, 680, 4.0f, 0.3f, 0.40f, 70 }, { 10.5f, 590, 2.6f, 0.9f, 0.30f, 50 }, { 14.0f, 440, 2.6f, 0.6f, 0.15f, 40 },
        { 10.5f, 240, 1.8f, -0.6f, 0, 50 }, { 5.0f, 520, 4.0f, 0.9f, 0, 50 }, { 8.8f, 520, 3.0f, 2.4f, 0.20f, 90 }, { 5.3f, 240, 2.0f, 1.8f, 0, 50 },
        { 8.0f, 320, 3.0f, 1.8f, 0.20f, 80 }, { 9.6f, 320, 2.6f, 5.0f, 0.20f, 60 }, { 10.0f, 320, 3.0f, 3.3f, 0.20f, 50 }, { 13.0f, 200, 2.6f, 5.0f, 0, 50 } };
    return t[std::clamp (ins, 0, kIns - 1)];
}
struct Model { Grid grid; Start start; Slur slur; Life life; End end; Vibrato vib; };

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
    Grid gridB[kIns]; float bodyB[kIns][kBins + 2] {};   // the second player of the desk: another person, another instrument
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
        static const Life lives[kIns] = {   // held notes without vibrato, a little of the bow or the breath in every harmonic
            { 1.89f, 0.85f, { 0.25f, 0.32f, 0.50f, 0.80f, 1.10f, 1.25f }, { 1.56f, 0.60f, 1.08f } }, { 2.16f, 0.95f, { 0.22f, 0.32f, 0.50f, 0.80f, 1.15f, 1.30f }, { 1.92f, 0.84f, 1.32f } },    // violin, viola
            { 1.76f, 1.04f, { 0.22f, 0.30f, 0.50f, 0.85f, 1.15f, 1.35f }, { 2.04f, 0.84f, 1.20f } }, { 1.49f, 0.62f, { 0.30f, 0.35f, 0.55f, 0.85f, 1.10f, 1.30f }, { 1.56f, 0.60f, 0.84f } },    // cello, double bass
            { 1.35f, 0.56f, { 0.15f, 0.40f, 0.70f, 1.00f, 1.15f, 1.20f }, { 0.84f, 0.54f, 0.42f } }, { 0.88f, 0.26f, { 0.25f, 0.32f, 0.70f, 1.00f, 1.20f, 1.30f }, { 0.66f, 0.54f, 0.36f } }, // flute, oboe
            { 2.97f, 0.36f, { 0.08f, 0.40f, 0.60f, 1.10f, 1.35f, 1.50f }, { 0.96f, 0.24f, 0.14f } }, { 0.54f, 0.18f, { 0.30f, 0.30f, 0.50f, 1.00f, 1.30f, 1.40f }, { 1.20f, 0.72f, 0.36f } },    // clarinet, bassoon
            { 0.68f, 0.22f, { 0.15f, 0.25f, 0.60f, 1.00f, 1.60f, 1.90f }, { 2.04f, 1.14f, 1.02f } }, { 0.81f, 0.24f, { 0.20f, 0.35f, 0.55f, 1.00f, 1.60f, 2.00f }, { 1.92f, 0.84f, 0.66f } },    // horn, trumpet
            { 0.54f, 0.16f, { 0.20f, 0.25f, 0.60f, 1.00f, 1.90f, 2.40f }, { 1.20f, 0.54f, 0.42f } }, { 0.68f, 0.28f, { 0.20f, 0.35f, 0.60f, 1.00f, 1.70f, 2.00f }, { 1.44f, 1.08f, 1.32f } },    // trombone, tuba
        };
        // the bow leaves and the string rings on, the high harmonics least; the breath stops and the tone closes from the top
        static const End ends[kIns] = {
            { { 226, 105 }, { 1.0f, 0.80f, 0.68f, 0.55f, 0.46f, 0.38f }, { 0, 10, 18, 26, 32, 36 } },    // violin
            { { 200, 60 }, { 1.0f, 0.72f, 0.60f, 0.48f, 0.40f, 0.34f }, { 0, 10, 20, 28, 33, 36 } },     // viola
            { { 154, 68 }, { 1.0f, 0.88f, 0.80f, 0.68f, 0.55f, 0.45f }, { 0, 14, 24, 34, 38, 40 } },     // cello
            { { 220, 150 }, { 1.0f, 0.90f, 0.84f, 0.76f, 0.62f, 0.50f }, { 0, 14, 20, 30, 32, 34 } },    // double bass
            { { 60, 28 }, { 1.0f, 0.82f, 0.74f, 0.70f, 0.68f, 0.66f }, { 0, 6, 10, 14, 17, 20 } },       // flute
            { { 74, 62 }, { 1.0f, 0.95f, 0.95f, 0.92f, 0.90f, 0.88f }, { 0, 8, 15, 27, 40, 46 } },       // oboe
            { { 92, 82 }, { 1.0f, 0.95f, 0.92f, 0.90f, 0.86f, 0.82f }, { 0, 26, 38, 46, 50, 52 } },      // clarinet
            { { 89, 56 }, { 1.0f, 0.82f, 0.74f, 0.68f, 0.64f, 0.60f }, { 0, 10, 14, 20, 30, 36 } },      // bassoon
            { { 98, 64 }, { 1.0f, 0.92f, 0.90f, 0.86f, 0.80f, 0.74f }, { 0, 16, 26, 44, 56, 62 } },      // horn
            { { 92, 72 }, { 1.0f, 0.82f, 0.76f, 0.70f, 0.66f, 0.62f }, { 0, 12, 16, 26, 36, 42 } },      // trumpet
            { { 112, 84 }, { 1.0f, 0.90f, 0.85f, 0.76f, 0.64f, 0.55f }, { 0, 12, 20, 34, 44, 50 } },     // trombone
            { { 122, 88 }, { 1.0f, 0.88f, 0.80f, 0.70f, 0.58f, 0.48f }, { 0, 16, 22, 30, 32, 34 } },     // tuba
        };
        // (the recorded cellist hardly used any; it is a little more here)
        static const Vibrato vibs[kIns] = {
            { { 5.6f, 5.7f }, { { 13, 17, 19 }, { 15, 20, 22 } }, 0.6f }, { { 5.9f, 6.1f }, { { 13, 18, 22 }, { 20, 26, 29 } }, 0.8f },   // violin, viola
            { { 5.2f, 5.7f }, { { 8, 10, 12 }, { 10, 15, 19 } }, 0.6f }, { { 5.0f, 5.6f }, { { 8, 8, 9 }, { 9, 10, 13 } }, 0.6f },         // cello, double bass
            { { 5.0f, 5.2f }, { { 5, 10, 10 }, { 5, 11, 12 } }, 1.9f }, { { 4.6f, 4.8f }, { { 6, 6, 8 }, { 10, 10, 12 } }, 1.1f },          // flute, oboe
            { { 4.8f, 5.0f }, { { 1, 1, 1 }, { 1, 1, 1 } }, 0.3f }, { { 4.4f, 4.8f }, { { 4, 4, 5 }, { 9, 8, 8 } }, 0.6f },                 // clarinet, bassoon
            { { 4.2f, 4.6f }, { { 1, 1, 2 }, { 1, 1, 2 } }, 0.3f }, { { 4.6f, 4.9f }, { { 3, 4, 5 }, { 4, 5, 6 } }, 0.7f },                 // horn, trumpet
            { { 4.4f, 4.8f }, { { 1, 2, 2 }, { 2, 2, 3 } }, 0.4f }, { { 4.0f, 4.4f }, { { 4, 5, 6 }, { 4, 5, 7 } }, 0.5f },                 // trombone, tuba
        };
        for (int i = 0; i < kIns; ++i)
        {
            auto& M = of[i]; M.end = ends[i]; M.vib = vibs[i]; M.grid.lo = (float) kRange[i][0]; M.grid.hi = (float) kRange[i][1]; M.grid.regs = kReg; M.slur = slurs[i]; M.life = lives[i];
            for (int r = 0; r < kReg; ++r) for (int d = 0; d < kDyn; ++d) for (int k = 0; k < kMaxPartials; ++k) { M.grid.db[r][d][k] = along (kGrid[i][r][d], lk, kKnots, std::log2 ((float) (k + 1))); gridB[i].db[r][d][k] = along (kGridB[i][r][d], lk, kKnots, std::log2 ((float) (k + 1))); }
            gridB[i].lo = M.grid.lo; gridB[i].hi = M.grid.hi; gridB[i].regs = kReg;
            for (int d = 0; d < kDyn; ++d) for (int g = 0; g < 2; ++g) { M.start.ms[d][g] = kStartMs[i][d][g]; for (int p = 0; p < kParts; ++p) for (int t = 0; t < kTimes; ++t) M.start.part[d][g][p][t] = 0.01f * (float) kStart[i][d][g][p][t]; }
            float ta[kTone]; for (int b = 0; b < kTone; ++b) ta[b] = (float) b;
            for (int b = 0; b < kBins + 2; ++b)
            {
                const float hz = 20.0f * std::exp2 ((float) b / kBinsPerOct), h = 2.0f * std::log2 (hz / 63.0f), solo = along (kToneDb[i][0], ta, kTone, h);
                const float x = 12.0f * std::log2 (hz / 50.0f); const int j = std::clamp ((int) std::floor (x), 0, kBody - 2); const float u = clampf (x - (float) j, 0.0f, 1.0f);
                body[i][b] = 0.1f * lerpf ((float) kBodyDb[i][j], (float) kBodyDb[i][j + 1], u) + solo;
                bodyB[i][b] = 0.1f * lerpf ((float) kBodyDbB[i][j], (float) kBodyDbB[i][j + 1], u);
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

// How much further than the fundamental each harmonic has fallen, ms after the note was let go. fall: ms the fundamental
// takes to fall by 20 dB here and now; part, lead: as in End (lead may be null). Multiplies w
inline void endGains (const float* part, const float* lead, float ms, float fall, float natural, int K, float* w)
{
    float p[kParts]; const float hurry = std::min (1.6f, fall / std::max (natural, 1.0f)) * std::min (1.0f, ms / 12.0f);
    for (int i = 0; i < kParts; ++i) p[i] = -0.1660964f * clampf (20.0f / fall * ((ms + (lead != nullptr ? lead[i] * hurry : 0.0f)) / part[i] - ms), 0.0f, 80.0f);
    const auto& T = tables(); for (int k = 0; k < K; ++k) w[k] *= fastExp2 (lerpf (p[T.partLo[k]], p[T.partLo[k] + 1], T.partX[k]));
}
// Strings that nobody bows any more: plucked, struck with the wood, or left by a bouncing bow. ms to fall 20 dB, and the parts
// kin: violin, viola, cello, bass
inline float pluckedMs (float f0, int kin = 0)
{
    static const float ms[4] = { 320.0f, 350.0f, 400.0f, 400.0f }, up[4] = { 0.9f, 0.9f, 0.75f, 0.65f }, lo[4] = { 0.4f, 0.45f, 0.42f, 0.6f }, hi[4] = { 1.7f, 2.2f, 2.9f, 3.0f };
    return ms[kin] * clampf (std::pow (311.0f / f0, up[kin]), lo[kin], hi[kin]);
}
inline float struckMs (float f0, int kin = 0) { static const float longer[4] = { 0.85f, 1.0f, 1.3f, 1.8f }; return 350.0f * longer[kin] * clampf (std::pow (311.0f / f0, 1.1f), 0.24f, 2.0f); }
inline float bouncedMs (float f0) { return 150.0f * clampf (std::pow (294.0f / f0, 0.55f), 0.42f, 1.7f); }
constexpr float kPluckedLow[kParts] = { 1.0f, 0.92f, 0.74f, 0.50f, 0.33f, 0.25f }, kPluckedParts[kParts] = { 1.0f, 0.74f, 0.62f, 0.37f, 0.25f, 0.20f }, kStruckParts[kParts] = { 1.0f, 0.62f, 0.46f, 0.23f, 0.16f, 0.13f }, kBouncedParts[kParts] = { 1.0f, 0.80f, 0.68f, 0.50f, 0.37f, 0.30f };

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
    const float as = L.slow * amount, af = L.fast * amount; const int ps = (int) std::fmod (ms * 0.001 * 1.6 * Drift::kKnot, (double) Drift::kLen), pf = (int) std::fmod (ms * 0.001 * 34.0 * Drift::kKnot, (double) Drift::kLen);
    uint32_t h = seed;
    for (int k = 0; k < K; ++k)
    {
        h = h * 1664525u + 1013904223u;   // every harmonic reads its own stretch
        const float w = lerpf (L.at[T.partLo[k]], L.at[T.partLo[k] + 1], T.partX[k]);
        db[k] += w * (as * D.v[(ps + (int) (h >> 19)) & (Drift::kLen - 1)] + af * D.v[(pf + (int) (h >> 7)) & (Drift::kLen - 1)]);
    }
}
// And of the pitch, cents: nobody holds a note perfectly still
inline float waver (const Life& L, double ms, uint32_t seed, float& loud)   // loud: and of the loudness, against one
{
    const auto& D = drift(); const uint32_t h = hash32 (seed + 0x9A7Fu); static const double rate[3] = { 1.5, 8.0, 36.0 }; float c = 0.0f;
    for (int i = 0; i < 3; ++i)
    {
        const double x = std::fmod (ms * 0.001 * rate[i] * Drift::kKnot + (double) ((h >> (i * 9)) & (Drift::kLen - 1)), (double) Drift::kLen); const int k = (int) x;
        c += L.cents[i] * lerpf (D.v[k], D.v[(k + 1) & (Drift::kLen - 1)], (float) (x - k));
        if (i < 2) loud += (i == 0 ? 1.0f : 0.5f) * D.v[(k + 2900) & (Drift::kLen - 1)];
    }
    return c;
}
} // namespace players
} // namespace sk
