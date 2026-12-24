// syntkiestra: what the players of a held chord do with it, and how much they listen to each other.
//
// Left to themselves, thirty players who all swell and fade add up to a chord that stands still: while one rises, another
// falls. So their slow movements are coupled the way fireflies or pendulum clocks are (Kuramoto's model): everybody keeps
// a time of their own and is drawn towards the time of the orchestra. A little of it and the movement travels across the
// stage, from one desk to the next; all of it and they breathe as one. Single gestures spread the same way: a cue starts
// somewhere on the stage and reaches the others a little later.
#pragma once
#include "Dsp.h"
#include "Params.h"

namespace sk::longnote
{
constexpr int kTouchMax = 64;
// one turn of a slow movement at middle pace, ms
inline float period (int kind) { return kind == SINKING ? 12000.0f : kind == FOG ? 13000.0f : kind == FEATHERED ? 7600.0f : 8600.0f; }
inline bool slow (int kind) { return kind == WAVES || kind == SINKING || kind == FOG || kind == FEATHERED; }
constexpr float kBars[6] = { 0.0f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f };   // one turn, when it follows the tempo

// How far behind the first of them a player is, in turns. x: place on the stage, 0..1
inline float travel (float together, float x) { return 0.70f * (1.0f - smoothstep ((together - 0.5f) / 0.45f)) * x; }

// One swell out of silence and back, 0..1; skew moves the crest
inline float swell (float u, float skew = 1.0f)
{
    u = (u - 0.02f) / 0.93f; if (u <= 0.0f || u >= 1.0f) return 0.0f;
    const float s = fastSinCycles (0.5f * std::pow (u, skew)); return s * std::sqrt (s);
}

struct Player   // one of these for each of the two things a player can be doing
{
    int kind = STILL; float gate = 0.0f, ms = 0.0f, amt = 0.0f;
    double ph = -1.0e9;                                                    // the slow movement, in turns
    int tech = -1, prev = -1; float x = 1.0f, fade = 2000.0f, pos = -1.0f, posT = 0.5f, a = 1.0f, vib = 0.0f, dyn = 0.0f, left = -1.0f; uint32_t n = 0;   // changes of colour
    uint32_t heard = 0; double at = -1.0e9, own = -1.0; float dur = 0.0f, rise = 80.0f, strong = 1.0f; int what = 0; uint32_t id = 0;                    // single gestures
    float on = 1.0f, off = 0.0f;                                           // feathered: sounding or resting; fog: how far from the note
    float prsWas = 0.0f;
};
struct Section { double turn[2] { 0.0, 0.0 }; };
struct Cue { double at = -1.0e9; float from = 0.5f, left = 2200.0f; uint32_t id = 1; };   // somebody begins something

// Moves a player's slow movement on by dt. turn: where the orchestra is; sync: bars, not milliseconds
inline float advance (Player& L, double turn, float dtTurns, float together, float x, uint32_t seed, bool sync)
{
    const float r = hashUnit (seed + 5101u), r2 = hashUnit (seed + 5102u);
    if (sync)
    {
        const float lag = lerpf (0.25f * std::floor (4.0f * r), travel (together, x), smoothstep (together / 0.35f));
        const double want = turn - (double) lag; if (L.ph < -1.0e8) L.ph = want; const double d = want - L.ph;
        L.ph += std::fabs (d) > 0.5 ? d : d * 0.05; return (float) (L.ph - std::floor (L.ph));
    }
    const double want = turn - (double) travel (together, x);
    if (L.ph < -1.0e8) L.ph = r >= 2.4f * together ? std::floor (turn) + 0.70 * r2 : turn < 64.3 ? turn - 0.08 * x + 0.03 * r2 : want + 0.05 * (r2 - 0.5f);   // a phrase begins at one side; the way across the stage grows from there
    const float pace = 1.0f / (1.0f + 0.32f * (2.0f * hashUnit (seed + 5103u) - 1.0f) * (1.0f - 0.7f * together)), pull = 9.0f * together * std::sqrt (together);
    const double d = want - L.ph; const float s = fastSinCycles ((float) (d - std::floor (d)));
    L.ph += dtTurns * (pace + pull * 0.159f * s);
    return (float) (L.ph - std::floor (L.ph));
}

// Has the cue reached this player, and do they follow it?
inline bool cued (Player& L, const Cue& c, double now, float together, float x, uint32_t seed)
{
    if (c.id == L.heard) return false;
    const float far = std::fabs (x - c.from) * 1300.0f * (1.0f - smoothstep ((together - 0.45f) / 0.5f)) + 40.0f * hashUnit (seed + c.id * 31u);
    if (now < c.at + (double) far) return false;
    L.heard = c.id; return hashUnit (seed + c.id * 7919u) < 1.05f * smoothstep (together / 0.55f);
}

// A finger laid lightly on a sounding string at 1/n of its length leaves only every nth harmonic: spectrum to weights.
// A, B: the tone of the two harmonics it moves between, dB
inline void touch (float* a, int K, int from, int to, float x, float amount, uint32_t grain, const float* A, const float* B)
{
    float was = 0.0f, sum = 0.0f; for (int k = 0; k < K; ++k) was += a[k] * a[k];
    auto w = [&] (int k, int n, const float* H) { if (n < 2) return -1.0f; if (k % n != 0) return 0.0f; const int j = k / n - 1; return j >= 16 ? 0.0f : fastExp2 (0.1660964f * (H[j] + (j > 0 ? 5.0f * (2.0f * hashUnit (grain + (uint32_t) (j * 97 + n * 13)) - 1.0f) : 0.0f))); };
    const float g = std::sqrt (was); float m[kTouchMax];
    for (int k = 1; k <= K; ++k) { const float o = a[k - 1] / std::max (g, 1.0e-9f), p = w (k, from, A), q = w (k, to, B); m[k - 1] = lerpf (o, lerpf (p < 0.0f ? o : p, q < 0.0f ? o : q, x), amount); sum += m[k - 1] * m[k - 1]; }
    const float n = g / std::sqrt (std::max (sum, 1.0e-12f)); for (int k = 0; k < K; ++k) a[k] = m[k] * n;
}
} // namespace sk::longnote
