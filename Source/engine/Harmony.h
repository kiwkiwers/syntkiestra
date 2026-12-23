// syntkiestra: keys, scales, one-finger harmonize and counter-lines.
// harmonize() is mirrored in ui/index.html, so the preview shows the same chords.
#pragma once
#include "Params.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sk::harmony
{
struct Key { int tonic = 0; int scale = MAJOR; };

inline int pcOf (int midi) { return ((midi % 12) + 12) % 12; }

// Krumhansl-Kessler key profiles: correlate what has been played against every major and minor key
inline Key detectKey (const float* w, Key fallback)
{
    static const float major[12] = { 6.35f, 2.23f, 3.48f, 2.33f, 4.38f, 4.09f, 2.52f, 5.19f, 2.39f, 3.66f, 2.29f, 2.88f };
    static const float minor[12] = { 6.33f, 2.68f, 3.52f, 5.38f, 2.60f, 3.53f, 2.54f, 4.75f, 3.98f, 2.69f, 3.34f, 3.17f };
    float total = 0.0f; for (int i = 0; i < 12; ++i) total += w[i];
    if (total < 2.5f) return fallback;   // not enough played yet
    auto corr = [&] (const float* prof, int t)
    {
        float mx = 0, my = 0;
        for (int i = 0; i < 12; ++i) { mx += w[i]; my += prof[i]; }
        mx /= 12; my /= 12;
        float sxy = 0, sxx = 0, syy = 0;
        for (int i = 0; i < 12; ++i)
        {
            const float x = w[(i + t) % 12] - mx, y = prof[i] - my;
            sxy += x * y; sxx += x * x; syy += y * y;
        }
        return sxy / std::sqrt (std::max (1.0e-9f, sxx * syy));
    };
    Key best = fallback; float bestR = -2.0f;
    for (int t = 0; t < 12; ++t)
    {
        const float rM = corr (major, t), rm = corr (minor, t);
        if (rM > bestR) { bestR = rM; best = { t, MAJOR }; }
        if (rm > bestR) { bestR = rm; best = { t, MINOR }; }
    }
    return best;
}

inline int degreeOf (int pc, Key k)
{
    for (int d = 0; d < 7; ++d) if ((k.tonic + kScale[k.scale][d]) % 12 == pc) return d;
    return -1;
}
inline int scalePc (Key k, int degree) { degree = ((degree % 7) + 7) % 7; return (k.tonic + kScale[k.scale][degree]) % 12; }
inline bool inScale (int pc, Key k) { return degreeOf (pc, k) >= 0; }

// diatonic triad on a degree: root, third, fifth
inline void triad (Key k, int deg, int* pcs) { pcs[0] = scalePc (k, deg); pcs[1] = scalePc (k, deg + 2); pcs[2] = scalePc (k, deg + 4); }

// Which chord a melody note belongs to: tonic, dominant and subdominant first; the chord already
// sounding wins when the melody stays on one of its notes, so the harmony doesn't churn.
inline int chooseChord (int melodyPc, Key k, int prevDeg)
{
    static const float pref[7] = { 3.0f, 1.6f, 1.0f, 2.5f, 2.6f, 2.0f, 0.2f };
    int best = -1; float bestS = -1.0e9f;
    for (int d = 0; d < 7; ++d)
    {
        int t[3]; triad (k, d, t);
        int role = -1; for (int i = 0; i < 3; ++i) if (t[i] == melodyPc) role = i;
        if (role < 0) continue;
        float s = pref[d] + (d == prevDeg ? 1.2f : 0.0f) + (role == 0 ? 0.3f : role == 1 ? 0.2f : 0.0f);
        if ((t[2] - t[0] + 12) % 12 == 6) s -= 2.0f;   // diminished
        if (s > bestS) { bestS = s; best = d; }
    }
    return best;
}

// One finger -> a chord under it. Returns how many notes it wrote below the melody (ascending).
// harm: H_THIRDS one note under the melody, H_TRIADS two, H_FULL two plus the root in the bass.
inline int harmonize (int melody, int harm, Key k, int& prevDeg, int* out, unsigned turn = 0)
{
    if (harm == H_OFF) return 0;
    if (harm == H_TINTINNABULI)
    {   // Paert's second voice: it only ever sounds the notes of the home chord. Under one note of the
        // melody the nearest of them, under the next one the second nearest
        const int third = kScale[k.scale][2], fifth = kScale[k.scale][4];
        int skip = (int) (turn & 1u);
        for (int m = melody - 1; m > melody - 14; --m)
        {
            const int d = pcOf (m - k.tonic);
            if ((d == 0 || d == third || d == fifth) && skip-- == 0) { out[0] = m; return 1; }
        }
        return 0;
    }
    const int pc = pcOf (melody);
    int deg = inScale (pc, k) ? chooseChord (pc, k, prevDeg) : prevDeg;
    if (deg < 0) return 0;
    prevDeg = deg;
    int t[3]; triad (k, deg, t);
    auto isChordTone = [&] (int m) { const int p = pcOf (m); return p == t[0] || p == t[1] || p == t[2]; };
    int below[2], nb = 0;
    for (int m = melody - 1; m > melody - 13 && nb < 2; --m)
        if (isChordTone (m) && melody - m >= 3) below[nb++] = m;   // a third or more below
    const int inner = harm == H_THIRDS ? 1 : 2;
    int n = 0;
    if (harm == H_FULL)
    {
        int bass = melody - 12; while (pcOf (bass) != t[0]) --bass;
        const int lowest = nb > 0 ? below[std::min (nb, inner) - 1] : melody;
        while (bass > lowest - 7) bass -= 12;
        while (bass < 31) bass += 12;
        if (bass < lowest) out[n++] = bass;
    }
    for (int i = std::min (nb, inner) - 1; i >= 0; --i) out[n++] = below[i];
    return n;
}

// Counter-line: one section walks through the scale between the chord's notes, and lands on a
// chord tone when the harmony changes.
struct CounterLine
{
    int note = -1, goal = -1, lastChordKey = -1;
    int64_t lastStep = INT64_MIN;
    uint32_t seed = 0x5EEDu;

    static uint32_t hash (uint32_t x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }

    void reset() { note = goal = -1; lastChordKey = -1; lastStep = INT64_MIN; }

    // chord: pitch classes sounding now (bitmask). lo, hi: the section's range.
    // Returns true when the note changed.
    bool step (int64_t stepIndex, unsigned chord, Key k, int lo, int hi, float motion)
    {
        if (chord == 0) { reset(); return false; }
        auto isChord = [&] (int m) { return (chord >> pcOf (m)) & 1u; };
        auto nearestChordTone = [&] (int from)
        {
            for (int d = 0; d < 12; ++d)
            {
                if (from - d >= lo && isChord (from - d)) return from - d;
                if (from + d <= hi && isChord (from + d)) return from + d;
            }
            return from;
        };
        auto stepScale = [&] (int from, int dir)
        {
            for (int m = from + dir; m >= lo && m <= hi; m += dir) if (inScale (pcOf (m), k) || isChord (m)) return m;
            return from;
        };
        const int centre = (lo + hi) / 2 - 3;
        const bool chordChanged = (int) chord != lastChordKey;
        lastChordKey = (int) chord;
        if (note < 0) { note = nearestChordTone (centre); goal = -1; lastStep = stepIndex; return true; }
        if (stepIndex == lastStep && ! chordChanged) return false;
        lastStep = stepIndex;
        const int before = note;
        if (chordChanged && ! isChord (note))
        {   // resolve to the closest note of the new chord, by step when one is there
            const int up = stepScale (note, 1), dn = stepScale (note, -1);
            if (isChord (dn)) note = dn; else if (isChord (up)) note = up; else note = nearestChordTone (note);
            goal = -1;
            return note != before;
        }
        // move on some steps only: how many depends on Motion; strong beats (every 4th step) prefer to hold a chord tone
        const uint32_t h = hash ((uint32_t) stepIndex * 2654435761u ^ seed);
        const float roll = (h & 0xFFFF) / 65535.0f;
        const bool strong = (stepIndex & 3) == 0;
        if (roll > motion * (strong && isChord (note) ? 0.6f : 1.0f)) return false;
        if (goal < 0 || goal == note)
        {   // a new goal: a chord tone two to five scale steps away, heading back towards the middle
            const int dir = note > centre + 4 ? -1 : note < centre - 4 ? 1 : ((h >> 17) & 1 ? 1 : -1);
            int g = note; const int steps = 2 + (int) ((h >> 18) % 4);
            for (int i = 0; i < steps; ++i) g = stepScale (g, dir);
            goal = nearestChordTone (g);
            if (goal == note) goal = nearestChordTone (stepScale (stepScale (note, -dir), -dir));
        }
        note = stepScale (note, goal > note ? 1 : -1);
        return note != before;
    }
};
} // namespace sk::harmony
