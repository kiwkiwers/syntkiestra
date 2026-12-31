// syntkiestra: modulators and the modulation matrix.
// Sources are evaluated per player where it means something (LFO phase spread, envelopes,
// per-note MPE expression), so modulation spreads across the orchestra instead of moving
// every player in lockstep.
#pragma once
#include "Dsp.h"
#include "Params.h"

namespace sk
{
enum Src : int
{
    SRC_NONE, SRC_LFO1, SRC_LFO2, SRC_LFO3, SRC_ENV1, SRC_ENV2, SRC_RANDOM, SRC_STEPS,
    SRC_VELOCITY, SRC_LIFT, SRC_KEY, SRC_MODWHEEL, SRC_PRESSURE, SRC_BEND, SRC_SLIDE,
    SRC_EXPRESSION, SRC_BREATHCC,
    // 2.8
    SRC_LFO4, SRC_ENV3, SRC_MACRO1, SRC_MACRO2, SRC_MACRO3, SRC_MACRO4,
    SRC_DICE,      // a new value for every note
    SRC_TURNS,     // notes take turns: every second, third or fourth one
    SRC_MOVED,     // MPE slide, from where the finger landed
    SRC_LEAN,      // how far the finger leans off its key, up to a whole tone
    SRC_SHAKE,     // how much the finger shakes
    SRC_NOTES,     // how many notes are held
    SRC_PACE,      // how fast you play
    SRC_CHAIR,     // first desk to last desk
    SRC_PLACE,     // place in the chord: bass to top
    SRC_LOUD,      // how loud the orchestra is
    NUM_SRC
};
constexpr int kLfos = 4, kEnvs = 3, kMacros = 4;
constexpr int kLfoSrc[kLfos] = { SRC_LFO1, SRC_LFO2, SRC_LFO3, SRC_LFO4 }, kEnvSrc[kEnvs] = { SRC_ENV1, SRC_ENV2, SRC_ENV3 };
// does it swing around a middle (-1..1), or rise from nothing (0..1)?
inline bool swings (int s)
{
    switch (s)
    {
        case SRC_LFO1: case SRC_LFO2: case SRC_LFO3: case SRC_LFO4: case SRC_RANDOM: case SRC_STEPS: case SRC_KEY: case SRC_BEND:
        case SRC_DICE: case SRC_TURNS: case SRC_MOVED: case SRC_LEAN: case SRC_PLACE: return true;
        default: return false;
    }
}

inline const char* srcId (int s)
{
    static const char* ids[NUM_SRC] = { "none", "lfo1", "lfo2", "lfo3", "env1", "env2", "random", "steps",
                                        "velocity", "lift", "key", "modwheel", "pressure", "bend", "slide",
                                        "expression", "breath",
                                        "lfo4", "env3", "macro1", "macro2", "macro3", "macro4", "dice", "turns", "moved", "lean", "shake",
                                        "notes", "pace", "chair", "place", "loud" };
    return s >= 0 && s < NUM_SRC ? ids[s] : "none";
}
inline int srcFromId (const char* id)
{
    for (int s = 0; s < NUM_SRC; ++s) if (std::strcmp (srcId (s), id) == 0) return s;
    return SRC_NONE;
}

// way: 0 as the source is, 1 only one way (a swinging source rises from nothing), 2 both ways (a rising source swings around the middle)
// curve: -1..1, below zero it starts late, above zero it starts early; via: a second source that turns the link up and down
struct Route { int src = SRC_NONE; int dest = -1; float depth = 0.0f; int via = SRC_NONE; float curve = 0.0f; int way = 0; bool off = false; };
constexpr int kMaxRoutes = 48;
constexpr int kSrcRoom = NUM_SRC + kMaxRoutes;   // the sources of a player, followed by what each link makes of them
struct Routes { Route r[kMaxRoutes]; int n = 0; };

// Routes grouped by destination, rebuilt when the matrix changes.
struct RouteTable
{
    int first[NUM_PARAMS];
    int next[kMaxRoutes];
    Route r[kMaxRoutes];
    int n = 0;
    bool any = false; uint64_t used = 0;
    bool uses (int s) const { return ((used >> s) & 1u) != 0; }
    RouteTable() { clear(); }
    void clear() { for (int& f : first) f = -1; n = 0; any = false; used = 0; }
    void build (const Routes& rs)
    {
        clear();
        for (int i = 0; i < rs.n && i < kMaxRoutes; ++i)
        {
            const Route& x = rs.r[i];
            if (x.src <= SRC_NONE || x.src >= NUM_SRC || x.dest < 0 || x.dest >= NUM_PARAMS || std::fabs (x.depth) < 1.0e-6f) continue;
            if (x.off || paramDefs()[(size_t) x.dest].isChoice) continue;
            r[n] = x; next[n] = first[x.dest]; first[x.dest] = n; ++n; used |= (uint64_t) 1 << x.src; if (x.via > SRC_NONE && x.via < NUM_SRC) used |= (uint64_t) 1 << x.via; else r[n - 1].via = SRC_NONE;
        }
        any = n > 0;
    }
    // what every link adds, worked out once for each set of sources (kSrcRoom values)
    inline void prepare (float* src) const
    {
        for (int i = 0; i < n; ++i)
        {
            const Route& x = r[i];
            float v = src[x.src];
            if (x.way == 1 && swings (x.src)) v = 0.5f + 0.5f * v; else if (x.way == 2 && ! swings (x.src)) v = 2.0f * v - 1.0f;
            if (x.curve != 0.0f && v != 0.0f) { const float y = std::pow (std::min (1.0f, std::fabs (v)), std::exp2 (-2.2f * x.curve)); v = v < 0.0f ? -y : y; }
            v *= x.depth;
            if (x.via != SRC_NONE) v *= swings (x.via) ? 0.5f + 0.5f * src[x.via] : src[x.via];
            src[NUM_SRC + i] = v;
        }
    }
    // modulated, normalised value of a continuous parameter
    inline float value (int dest, float base, const float* src) const
    {
        int i = first[dest];
        if (i < 0) return base;
        float v = base;
        for (; i >= 0; i = next[i]) v += src[NUM_SRC + i];
        return clamp01 (v);
    }
    bool targets (int dest) const { return first[dest] >= 0; }
};

// ---------------------------------------------------------------- LFO
// a wave drawn by hand: points from left to right, and how the way to the next one bends
struct Curve { int n = 0; float x[32] {}, y[32] {}, bend[32] {}; };
constexpr int kCurveN = 1024;
struct CurveTable
{
    float t[kCurveN + 1];
    CurveTable() { build ({}); }
    void build (const Curve& c)
    {
        if (c.n < 2) { for (int i = 0; i <= kCurveN; ++i) { const float p = (float) i / kCurveN; t[i] = p < 0.5f ? 4.0f * p - 1.0f : 3.0f - 4.0f * p; } return; }   // a triangle from the bottom
        int k = 0;
        for (int i = 0; i <= kCurveN; ++i)
        {
            const float p = (float) i / kCurveN;
            while (k < c.n - 2 && p >= c.x[k + 1]) ++k;
            const float w = c.x[k + 1] - c.x[k];
            float u = w > 1.0e-6f ? clamp01 ((p - c.x[k]) / w) : 1.0f;
            if (std::fabs (c.bend[k]) > 0.002f) { const float q = 8.0f * c.bend[k]; u = (std::exp (q * u) - 1.0f) / (std::exp (q) - 1.0f); }
            t[i] = clampf (c.y[k] + (c.y[k + 1] - c.y[k]) * u, -1.0f, 1.0f);
        }
    }
    float at (float p) const { const float x = p * kCurveN; const int i = std::clamp ((int) x, 0, kCurveN - 1); const float a = t[i], b = t[i + 1]; return std::fabs (b - a) > 0.25f ? a : a + (b - a) * (x - (float) i); }   // (a jump stays a jump)
};
struct Curves { Curve c[kLfos]; };

// shape: 0 sine, 1 triangle, 2 saw, 3 square, 4 sample & hold, 5 drift; output -1..1 (6, drawn by hand, is read from its table)
inline float lfoShape (int shape, double phase, uint32_t seed)
{
    const double fl = std::floor (phase);
    const float p = (float) (phase - fl);
    const uint32_t cycle = (uint32_t) (int64_t) fl;
    switch (shape)
    {
        case 0: return fastSinCycles (p);
        case 1: return p < 0.25f ? 4.0f * p : (p < 0.75f ? 2.0f - 4.0f * p : 4.0f * p - 4.0f);
        case 2: return 1.0f - 2.0f * p;
        case 3: return p < 0.5f ? 1.0f : -1.0f;
        case 4: return hashUnit (cycle * 2654435761u + seed) * 2.0f - 1.0f;
        default:
        {   // drift: cubic interpolation through random points, one per cycle
            auto r = [&] (uint32_t c) { return hashUnit (c * 2654435761u + seed) * 2.0f - 1.0f; };
            const float p0 = r (cycle - 1), p1 = r (cycle), p2 = r (cycle + 1), p3 = r (cycle + 2);
            const float c1 = 0.5f * (p2 - p0), c2 = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3, c3 = 0.5f * (p3 - p0) + 1.5f * (p1 - p2);
            return clampf (((c3 * p + c2) * p + c1) * p + p1, -1.0f, 1.0f);
        }
    }
}

inline double syncBeats (int sync) // beats per cycle for 1/16, 1/8, 1/4, 1/2, 1 bar, then 2, 4 and 8 bars, triplets and dotted notes
{
    static const double b[15] = { 0.0, 0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0, 32.0, 1.0 / 3.0, 2.0 / 3.0, 4.0 / 3.0, 0.75, 1.5, 3.0 };
    return sync > 0 && sync < 15 ? b[sync] : 0.0;
}
inline double stepBeats (int rate) // 1/16, 1/8, 1/4, 1/2, then 1 bar, 2 bars, 1/8 and 1/4 triplets, 1/32
{
    static const double b[9] = { 0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 1.0 / 3.0, 2.0 / 3.0, 0.125 };
    return b[std::clamp (rate, 0, 8)];
}

// ---------------------------------------------------------------- envelope (control rate)
struct ModEnv
{
    enum { IDLE, ATTACK, DECAY, SUSTAIN, RELEASE, WAIT };
    int stage = IDLE; float level = 0.0f, waited = 0.0f, rise = 0.0f, from = 0.0f;   // rise: how far the attack is, from the level it began at
    void trigger() { stage = WAIT; waited = 0.0f; }
    void release() { if (stage != IDLE) stage = RELEASE; }
    void resume() { if (stage == RELEASE) stage = DECAY; }   // a legato note caught during its release
    void reset() { stage = IDLE; level = 0.0f; }
    // a, d, r in ms; s 0..1; dt in ms; wait in ms; bend: -1 the rise starts late, 1 it starts early; loop: over and over while the note is held
    float tick (float a, float d, float s, float r, float dt, float wait = 0.0f, float bend = 0.0f, bool loop = false)
    {
        if (stage == WAIT) { if (waited < wait) { waited += dt; return level; } stage = ATTACK; from = level; rise = 0.0f; }
        switch (stage)
        {
            case ATTACK:
                if (bend == 0.0f) { level += dt / std::max (a, 0.5f); if (level >= 1.0f) { level = 1.0f; stage = DECAY; } break; }
                rise += dt / std::max (a, 0.5f);
                level = from + (1.0f - from) * std::pow (std::min (1.0f, rise), std::exp2 (-2.2f * bend));
                if (rise >= 1.0f) { level = 1.0f; stage = DECAY; }
                break;
            case DECAY:
                level = s + (level - s) * std::exp (-dt / std::max (d * 0.25f, 0.25f));
                if (loop && s < 0.995f && level - s < 0.03f * (1.0f - s)) { stage = ATTACK; from = level; rise = 0.0f; break; }
                if (std::fabs (level - s) < 1.0e-3f) { level = s; stage = SUSTAIN; }
                break;
            case SUSTAIN: level = s; if (loop && s < 0.995f) { stage = ATTACK; from = level; rise = 0.0f; } break;
            case RELEASE:
                level *= std::exp (-dt / std::max (r * 0.25f, 0.25f));
                if (level < 1.0e-4f) { level = 0.0f; stage = IDLE; }
                break;
            default: level = 0.0f; break;
        }
        return level;
    }
};
} // namespace sk
