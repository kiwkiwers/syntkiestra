// syntkiestra: the orchestrator. Mirrors arrange() in ui/index.html exactly, so the stage
// always shows what the engine plays.
#pragma once
#include "Params.h"
#include <algorithm>
#include <cmath>

namespace sk
{
enum Family { STRINGS = 0, WINDS = 1, BRASS = 2 };

struct SectionInfo { const char* id; const char* name; int lo, hi, chairs; float rank; int family; };
// Brass is three sections: horns (id "br", as in 1.0 and 1.1), trumpets, and trombones with tuba.
constexpr SectionInfo kSections[kNumSections] = {
    { "v1", "Violins I", 55, 100, 10, 4.0f, STRINGS },
    { "v2", "Violins II", 55, 93, 8, 3.2f, STRINGS },
    { "va", "Violas", 48, 84, 7, 2.2f, STRINGS },
    { "vc", "Celli", 36, 76, 6, 1.0f, STRINGS },
    { "cb", "Basses", 28, 60, 5, 0.0f, STRINGS },
    { "ww", "Woodwinds", 50, 96, 6, 2.8f, WINDS },
    { "br", "Horns", 41, 77, 4, 1.8f, BRASS },
    { "tp", "Trumpets", 55, 84, 3, 2.6f, BRASS },
    { "lb", "Low brass", 28, 70, 4, 0.6f, BRASS },
    { "so", "Soloist", 28, 100, 3, 4.0f, STRINGS },   // one player (three when it takes that many to work a set of pipes)
};
constexpr int kTotalPlayers = 56;
constexpr int kMaxChairs = 64;
constexpr int kPlayerBase[kNumSections] = { 0, 10, 18, 25, 31, 36, 42, 46, 49, 53 };
enum SecId { V1, V2, VA, VC, CB, WW, HN, TP, LB, SO };
constexpr int kSeatedSections = 9;   // the orchestra without the soloist

inline bool familyOn (int family, float size, int style)
{
    if (family == STRINGS) return true;
    if (family == WINDS) return size > (style == 0 ? 0.38f : style == 2 ? 0.75f : style == 3 ? 0.85f : 0.48f);
    return size > (style == 1 ? 0.55f : style == 2 ? 0.92f : style == 3 ? 0.95f : 0.7f);
}
// Brass joins section by section as the orchestra grows: horns, then low brass, then trumpets.
// early > 0: the seat is taken by an instrument that joins at this size at the latest (plucked ones, singers)
inline bool sectionOn (int s, float size, int style, float early = 0.0f)
{
    if (early > 0.0f && size > early) return true;
    if (s == SO) return false;   // the soloist has a switch of their own
    if (! familyOn (kSections[s].family, size, style)) return false;
    if (s == LB) return size > (style == 1 ? 0.59f : style == 2 ? 0.95f : style == 3 ? 0.97f : 0.74f);
    if (s == TP) return size > (style == 1 ? 0.63f : style == 2 ? 0.97f : style == 3 ? 0.99f : 0.79f);
    return true;
}

inline int playersFor (int s, float size)
{
    const float x = std::min (1.0f, std::max (0.0f, (size - 0.1f) / 0.8f));
    return 1 + (int) std::lround ((kSections[s].chairs - 1) * std::pow (x, 0.9f));
}

// Divisi: a section splits into at most this many lines, and never into more lines than it has
// seated players (so every note always has someone playing it).
constexpr int kMaxVoices = 8;                 // (more than four only for an instrument one player can hold whole chords on)
constexpr int kDivisiCap[kNumSections] = { 4, 4, 3, 3, 2, 3, 4, 3, 4, 1 };

struct ArrNote { int midi = 0; int src = 0; float g = 1.0f; int role = 0; };   // g: level in this section (zone crossfades); role: world::Role
struct Arrangement
{
    ArrNote n[kNumSections][kMaxVoices];
    int count[kNumSections] {};
    void clear() { for (int& c : count) c = 0; }
};

struct ArrangeSettings
{
    int mode = 0, style = 0, voicing = 1; float dbl = 0.4f, size = 0.6f;
    int seated[kNumSections] { 10, 8, 7, 6, 5, 6, 4, 3, 4, 1 };   // players seated per section
    float early[kNumSections] {};
    // an orchestra put together by hand: who sits there, whatever the size, and how far each one reaches
    bool byHand = false, here[kNumSections] {}, chordal[kNumSections] {}; int lo[kNumSections] {}, hi[kNumSections] {};
    int most[kNumSections] {};      // how many notes at once, where it isn't the usual number
    int cap (int s) const { return std::max (1, std::min (most[s] > 0 ? most[s] : kDivisiCap[s], seated[s])); }
};

inline int fitRange (int n, int lo, int hi)
{
    while (n < lo) n += 12;
    while (n > hi) n -= 12;
    return n >= lo ? n : -1;
}
inline int fitRange (int s, int n) { return fitRange (n, kSections[s].lo, kSections[s].hi); }

// notes: sorted ascending (octave shift already applied); src: index of the played note
inline void arrangeSeats (const ArrNote* notes, int k, const ArrangeSettings& a, Arrangement& out)
{
    out.clear();
    if (k <= 0) return;
    const int hi = notes[k - 1].midi;
    const int hiSrc = notes[k - 1].src;
    auto add = [&] (int s, int n, int src)
    {
        if (a.byHand ? ! a.here[s] : ! sectionOn (s, a.size, a.style, a.early[s])) return;
        const int m = a.byHand ? fitRange (n, a.lo[s], a.hi[s]) : fitRange (s, n);
        if (m < 0) return;
        for (int i = 0; i < out.count[s]; ++i) if (out.n[s][i].midi == m) return;
        if (out.count[s] < a.cap (s)) out.n[s][out.count[s]++] = { m, src };
    };
    const bool octUp = a.style != 2 && a.style != 3 && a.dbl > 0.55f && a.size > 0.45f;

    if (a.mode == 1)   // tutti
    {
        for (int s = 0; s < kSeatedSections; ++s)
            for (int i = 0; i < k; ++i)
                if (notes[i].midi >= (a.byHand ? a.lo[s] : kSections[s].lo) && notes[i].midi <= (a.byHand ? a.hi[s] : kSections[s].hi)) add (s, notes[i].midi, notes[i].src);
        return;
    }
    if (a.style == 3)  // minimal: one section per note
    {
        const int order[5] = { V1, V2, VA, VC, CB };
        for (int i = 0; i < k && i < 5; ++i) add (order[i], notes[k - 1 - i].midi, notes[k - 1 - i].src);
        if (k < 5) add (CB, notes[0].midi, notes[0].src);
        return;
    }
    if (a.mode == 3)   // split at middle C
    {
        ArrNote lows[16], highs[16]; int nl = 0, nh = 0;
        for (int i = 0; i < k && i < 16; ++i) { if (notes[i].midi < 60) lows[nl++] = notes[i]; else highs[nh++] = notes[i]; }
        if (nl == 0) lows[nl++] = notes[0];
        if (nh == 0) highs[nh++] = notes[k - 1];
        add (CB, lows[0].midi - (a.voicing == 2 ? 12 : 0), lows[0].src);
        add (CB, lows[0].midi, lows[0].src);
        for (int i = 0; i < nl; ++i) add (VC, lows[i].midi, lows[i].src);
        const int up[3] = { VA, V2, V1 };
        for (int i = 0; i < 3; ++i) { const auto& h = highs[(int) std::lround (i * (nh - 1) / 2.0)]; add (up[i], h.midi, h.src); }
        if (nh > 3) for (int i = 1; i < nh - 1; ++i) add (V2, highs[i].midi, highs[i].src);
        add (WW, highs[nh - 1].midi + (octUp ? 12 : 0), highs[nh - 1].src);
        add (LB, lows[0].midi, lows[0].src);
        add (LB, lows[nl - 1].midi, lows[nl - 1].src);
        add (HN, lows[nl - 1].midi, lows[nl - 1].src);
        add (HN, highs[0].midi, highs[0].src);
        add (TP, highs[nh - 1].midi, highs[nh - 1].src);
        return;
    }
    // auto and melody
    const bool melody = a.mode == 2 && k > 1;
    const int bk = melody ? k - 1 : k;
    const ArrNote* body = notes;
    const int b0 = body[0].midi, b0s = body[0].src;
    if (a.size > 0.12f || b0 < 48)
    {
        add (CB, b0 - ((a.voicing == 2 || (octUp && a.dbl > 0.75f)) ? 12 : 0), b0s);
        if (out.count[CB] == 0) add (CB, b0, b0s);
    }
    if (bk >= 4) add (VC, body[1].midi, body[1].src);
    else if (a.voicing != 0 && bk >= 2) add (VC, b0 + 12, b0s);
    else add (VC, b0, b0s);

    const ArrNote* upper = bk > 1 ? body + 1 : body;
    const int nu = bk > 1 ? bk - 1 : 1;
    const int U[3] = { VA, V2, V1 };
    const int nU = melody ? 2 : 3;
    for (int i = 0; i < nU; ++i)
    {
        const int idx = nu == 1 ? 0 : (int) std::lround (i * (nu - 1) / (double) (nU - 1));
        int n = upper[idx].midi;
        if (U[i] == V1 && a.voicing != 0 && octUp) n += 12;
        add (U[i], n, upper[idx].src);
    }
    if (nu > nU) for (int i = 1; i < nu - 1; ++i) add (U[(i - 1) % nU], upper[i].midi, upper[i].src);
    if (melody) { add (V1, hi, hiSrc); if (octUp) add (V1, hi + 12, hiSrc); }
    add (WW, hi + (octUp ? 12 : 0), hiSrc);
    if (k >= 3) add (WW, notes[k - 2].midi, notes[k - 2].src);
    // brass: horns fill the middle of the chord, trumpets take the top, trombones and tuba the bass
    if (a.style == 1) add (HN, b0, b0s);
    add (HN, notes[std::min (1, k - 1)].midi, notes[std::min (1, k - 1)].src);
    if (k >= 3) add (HN, notes[2].midi, notes[2].src);
    if (k >= 4) add (HN, notes[std::min (3, k - 2)].midi, notes[std::min (3, k - 2)].src);
    add (TP, hi, hiSrc);
    if (k >= 3 && a.dbl > 0.3f) add (TP, notes[k - 2].midi, notes[k - 2].src);
    add (LB, b0, b0s);
    if (k >= 2) add (LB, notes[1].midi, notes[1].src);
    if (k >= 3 && a.size > 0.85f) add (LB, notes[std::min (2, k - 1)].midi, notes[std::min (2, k - 1)].src);
}

inline void arrange (const ArrNote* notes, int k, const ArrangeSettings& a, Arrangement& out)
{
    arrangeSeats (notes, k, a, out);
    if (! a.byHand || k <= 0) return;
    // with only some of the seats taken, nobody sits idle and no note of the chord is lost
    auto middle = [&] (int s) { return a.lo[s] + a.hi[s]; };
    auto give = [&] (int s, int m, int src) { for (int i = 0; i < out.count[s]; ++i) if (out.n[s][i].midi == m) return; if (m >= 0 && out.count[s] < a.cap (s)) out.n[s][out.count[s]++] = { m, src }; };
    for (int s = 0; s < kSeatedSections; ++s)
    {
        if (! a.here[s] || out.count[s] > 0) continue;
        if (a.chordal[s]) { for (int i = 0; i < k; ++i) give (s, fitRange (notes[i].midi, a.lo[s], a.hi[s]), notes[i].src); continue; }
        int best = -1, bd = 1 << 20; for (int i = 0; i < k; ++i) { const int m = fitRange (notes[i].midi, a.lo[s], a.hi[s]); if (m >= 0 && std::abs (2 * m - middle (s)) < bd) { bd = std::abs (2 * m - middle (s)); best = i; } }
        if (best >= 0) give (s, fitRange (notes[best].midi, a.lo[s], a.hi[s]), notes[best].src);
    }
    for (int i = 0; i < k; ++i)
    {
        bool heard = false; for (int s = 0; s < kSeatedSections; ++s) for (int j = 0; j < out.count[s]; ++j) heard = heard || (out.n[s][j].midi - notes[i].midi) % 12 == 0;
        if (heard) continue;
        int bs = -1, bc = 99, bd = 1 << 20;
        for (int s = 0; s < kSeatedSections; ++s)
        {
            const int m = a.here[s] ? fitRange (notes[i].midi, a.lo[s], a.hi[s]) : -1; if (m < 0 || out.count[s] >= a.cap (s)) continue;
            const int d = std::abs (m - notes[i].midi) * 4 + std::abs (2 * m - middle (s));
            if (out.count[s] < bc || (out.count[s] == bc && d < bd)) { bs = s; bc = out.count[s]; bd = d; }
        }
        if (bs >= 0) give (bs, fitRange (notes[i].midi, a.lo[bs], a.hi[bs]), notes[i].src);
    }
}

// ---------------------------------------------------------------- playing directly (arranger off)
// Like a tutti patch: each note is played by the sections whose zone covers it. Zones overlap, and
// a section fades out over a few semitones past the edge of its zone, so a scale up the keyboard
// passes from basses to celli to violas to violins without a jump.
constexpr int kZone[kNumSections][2] = { { 67, 100 }, { 60, 93 }, { 48, 66 }, { 36, 59 }, { 28, 47 }, { 57, 96 }, { 43, 70 }, { 60, 84 }, { 28, 55 }, { 28, 100 } };
constexpr float kZoneFade = 4.0f;
constexpr bool kSplitLow[kNumSections] = { false, false, false, true, true, false, true, false, true, false };   // left hand in Split

inline bool inOrchestra (int s, int orch)
{
    if (s == SO) return false;
    const int f = kSections[s].family;
    switch (orch)
    {
        case direct::STRINGS_ONLY: return f == STRINGS;
        case direct::WINDS_ONLY: return f == WINDS;
        case direct::BRASS_ONLY: return f == BRASS;
        case direct::STRINGS_WINDS: return f != BRASS;
        case direct::STRINGS_HORNS: return f == STRINGS || s == HN;
        case direct::STRINGS_BRASS: return f != WINDS;
        default: return true;
    }
}

inline float zoneWeight (int n, int from, int to, const int (&zone)[2])
{
    if (n < from || n > to) return 0.0f;
    const float lo = (float) zone[0], hi = (float) zone[1], x = (float) n;
    auto ss = [] (float t) { t = std::min (1.0f, std::max (0.0f, t)); return t * t * (3.0f - 2.0f * t); };
    if (x < lo) return ss ((x - (lo - kZoneFade)) / kZoneFade);
    if (x > hi) return 1.0f - ss ((x - hi) / kZoneFade);
    return 1.0f;
}

struct DirectSettings
{
    int zones = 0, orch = 0, split = 60; int seated[kNumSections] {}, most[kNumSections] {};
    bool byHand = false; int lo[kNumSections] {}, hi[kNumSections] {}, zone[kNumSections][2] {};   // where each seat plays (by hand: the instrument's own reach)
    DirectSettings() { for (int s = 0; s < kNumSections; ++s) { lo[s] = kSections[s].lo; hi[s] = kSections[s].hi; zone[s][0] = kZone[s][0]; zone[s][1] = kZone[s][1]; } }
};

inline void directArrange (const ArrNote* notes, int k, const DirectSettings& d, Arrangement& out)
{
    out.clear();
    ArrNote cand[kNumSections][32]; int nc[kNumSections] {};
    for (int i = 0; i < k; ++i)
    {
        const int n = notes[i].midi;
        float w[kNumSections] {}; float best = 0.0f;
        for (int s = 0; s < kNumSections; ++s)
        {
            if (! inOrchestra (s, d.orch) || d.seated[s] <= 0 || n < d.lo[s] || n > d.hi[s]) continue;
            if (d.zones == direct::UNISON) w[s] = 1.0f;
            else
            {
                if (d.zones == direct::SPLIT && kSplitLow[s] != (n < d.split)) continue;
                w[s] = zoneWeight (n, d.lo[s], d.hi[s], d.zone[s]);
            }
            best = std::max (best, w[s]);
        }
        if (best < 0.3f)
        {   // outside every zone (or every section on the other side of the split): the nearest section that can play it does
            int bs = -1; float bd = 1.0e9f;
            for (int s = 0; s < kNumSections; ++s)
            {
                if (! inOrchestra (s, d.orch) || d.seated[s] <= 0 || n < d.lo[s] || n > d.hi[s]) continue;
                const float dist = n < d.zone[s][0] ? (float) (d.zone[s][0] - n) : n > d.zone[s][1] ? (float) (n - d.zone[s][1]) : 0.0f;
                if (dist < bd) { bd = dist; bs = s; }
            }
            if (bs >= 0) w[bs] = 1.0f;
            else if (d.byHand)
            {   // nobody here goes that far: the nearest one takes it in its own octave
                int bm = -1; bd = 1.0e9f;
                for (int s = 0; s < kNumSections; ++s)
                {
                    const int m = inOrchestra (s, d.orch) && d.seated[s] > 0 ? fitRange (n, d.lo[s], d.hi[s]) : -1;
                    if (m >= 0 && (float) std::abs (m - n) < bd) { bd = (float) std::abs (m - n); bs = s; bm = m; }
                }
                bool there = bs < 0; for (int j = 0; bs >= 0 && j < nc[bs]; ++j) there = there || cand[bs][j].midi == bm;
                for (int j = 0; j < k; ++j) there = there || notes[j].midi == bm;
                if (! there && nc[bs] < 32) cand[bs][nc[bs]++] = { bm, notes[i].src, 1.0f };
            }
        }
        for (int s = 0; s < kNumSections; ++s)
            if (w[s] > 0.02f && nc[s] < 32) cand[s][nc[s]++] = { n, notes[i].src, w[s] };
    }
    // a section plays at most as many notes as it can divide into: the ones most inside its zone
    for (int s = 0; s < kNumSections; ++s)
    {
        const int cap = std::max (1, std::min (d.most[s] > 0 ? d.most[s] : kDivisiCap[s], d.seated[s]));
        const float mid = 0.5f * (d.zone[s][0] + d.zone[s][1]);
        ArrNote* c = cand[s];
        for (int a = 1; a < nc[s]; ++a)
        {   // insertion sort: strongest first, then closest to the middle of the zone
            ArrNote x = c[a]; int b = a - 1;
            auto before = [&] (const ArrNote& p, const ArrNote& q) { return p.g != q.g ? p.g > q.g : std::abs (p.midi - mid) < std::abs (q.midi - mid); };
            while (b >= 0 && before (x, c[b])) { c[b + 1] = c[b]; --b; }
            c[b + 1] = x;
        }
        for (int i = 0; i < nc[s] && out.count[s] < cap; ++i) out.n[s][out.count[s]++] = c[i];
    }
}

// Exact minimum-movement assignment of new section notes to existing voices.
// Sections hold at most four voices, so all 24 permutations are tested: optimal, and cheap. A harp or a piano may hold
// eight: there the closest pairs find each other first.
inline void assignVoices (const float* current, int nc, const int* targets, int nt, int* mapping /* mapping[target] = voice or -1 */)
{
    for (int t = 0; t < nt; ++t) mapping[t] = -1;
    if (nc == 0 || nt == 0) return;
    const int n = std::max (nc, nt);
    if (n > 4)
    {
        bool taken[kMaxVoices] {};
        for (int r = 0; r < std::min (nc, nt); ++r)
        {
            int bt = -1, bv = -1; float bd = 1.0e9f;
            for (int t = 0; t < nt; ++t) for (int v = 0; v < nc; ++v) if (mapping[t] < 0 && ! taken[v] && std::fabs (current[v] - (float) targets[t]) < bd) { bd = std::fabs (current[v] - (float) targets[t]); bt = t; bv = v; }
            if (bt < 0) break;
            mapping[bt] = bv; taken[bv] = true;
        }
        return;
    }
    float best = 1.0e9f; int bestMap[4] = { -1, -1, -1, -1 };
    int idx[4] = { 0, 1, 2, 3 };
    do
    {
        float cost = 0; int map[4] = { -1, -1, -1, -1 };
        for (int t = 0; t < nt; ++t)
        {
            const int v = idx[t];
            if (v < nc) { cost += std::fabs (current[v] - (float) targets[t]); map[t] = v; }
            else cost += 6.0f;  // a new voice costs about half an octave of movement
        }
        if (cost < best) { best = cost; for (int t = 0; t < 4; ++t) bestMap[t] = map[t]; }
    } while (std::next_permutation (idx, idx + n));
    for (int t = 0; t < nt; ++t) mapping[t] = bestMap[t];
}
} // namespace sk
