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
    NUM_SRC
};

inline const char* srcId (int s)
{
    static const char* ids[NUM_SRC] = { "none", "lfo1", "lfo2", "lfo3", "env1", "env2", "random", "steps",
                                        "velocity", "lift", "key", "modwheel", "pressure", "bend", "slide",
                                        "expression", "breath" };
    return s >= 0 && s < NUM_SRC ? ids[s] : "none";
}
inline int srcFromId (const char* id)
{
    for (int s = 0; s < NUM_SRC; ++s) if (std::strcmp (srcId (s), id) == 0) return s;
    return SRC_NONE;
}

struct Route { int src = SRC_NONE; int dest = -1; float depth = 0.0f; };
constexpr int kMaxRoutes = 16;
struct Routes { Route r[kMaxRoutes]; int n = 0; };

// Routes grouped by destination, rebuilt when the matrix changes.
struct RouteTable
{
    int first[NUM_PARAMS];
    int next[kMaxRoutes];
    Route r[kMaxRoutes];
    int n = 0;
    bool any = false;
    RouteTable() { clear(); }
    void clear() { for (int& f : first) f = -1; n = 0; any = false; }
    void build (const Routes& rs)
    {
        clear();
        for (int i = 0; i < rs.n && i < kMaxRoutes; ++i)
        {
            const Route& x = rs.r[i];
            if (x.src <= SRC_NONE || x.src >= NUM_SRC || x.dest < 0 || x.dest >= NUM_PARAMS || std::fabs (x.depth) < 1.0e-6f) continue;
            if (paramDefs()[(size_t) x.dest].isChoice) continue;
            r[n] = x; next[n] = first[x.dest]; first[x.dest] = n; ++n;
        }
        any = n > 0;
    }
    // modulated, normalised value of a continuous parameter
    inline float value (int dest, float base, const float* src) const
    {
        int i = first[dest];
        if (i < 0) return base;
        float v = base;
        for (; i >= 0; i = next[i]) v += r[i].depth * src[r[i].src];
        return clamp01 (v);
    }
    bool targets (int dest) const { return first[dest] >= 0; }
};

// ---------------------------------------------------------------- LFO
// shape: 0 sine, 1 triangle, 2 saw, 3 square, 4 sample & hold, 5 drift; output -1..1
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

inline double syncBeats (int sync) // beats per cycle for 1/16, 1/8, 1/4, 1/2, 1 bar
{
    switch (sync) { case 1: return 0.25; case 2: return 0.5; case 3: return 1.0; case 4: return 2.0; case 5: return 4.0; default: return 0.0; }
}

// ---------------------------------------------------------------- envelope (control rate)
struct ModEnv
{
    enum { IDLE, ATTACK, DECAY, SUSTAIN, RELEASE };
    int stage = IDLE; float level = 0.0f;
    void trigger() { stage = ATTACK; }
    void release() { if (stage != IDLE) stage = RELEASE; }
    void resume() { if (stage == RELEASE) stage = DECAY; }   // a legato note caught during its release
    void reset() { stage = IDLE; level = 0.0f; }
    // a, d, r in ms; s 0..1; dt in ms
    float tick (float a, float d, float s, float r, float dt)
    {
        switch (stage)
        {
            case ATTACK:
                level += dt / std::max (a, 0.5f);
                if (level >= 1.0f) { level = 1.0f; stage = DECAY; }
                break;
            case DECAY:
                level = s + (level - s) * std::exp (-dt / std::max (d * 0.25f, 0.25f));
                if (std::fabs (level - s) < 1.0e-3f) { level = s; stage = SUSTAIN; }
                break;
            case SUSTAIN: level = s; break;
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
