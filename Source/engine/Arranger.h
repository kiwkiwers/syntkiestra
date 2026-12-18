// syntkiestra: the orchestrator. Mirrors arrange() in ui/index.html exactly, so the stage
// always shows what the engine plays.
#pragma once
#include <algorithm>
#include <cmath>

namespace sk
{
enum Family { STRINGS = 0, WINDS = 1, BRASS = 2 };

struct SectionInfo { const char* id; const char* name; int lo, hi, chairs; float rank; int family; };
constexpr SectionInfo kSections[7] = {
    { "v1", "Violins I", 55, 100, 10, 4.0f, STRINGS },
    { "v2", "Violins II", 55, 93, 8, 3.2f, STRINGS },
    { "va", "Violas", 48, 84, 7, 2.2f, STRINGS },
    { "vc", "Celli", 36, 76, 6, 1.0f, STRINGS },
    { "cb", "Basses", 28, 60, 5, 0.0f, STRINGS },
    { "ww", "Woodwinds", 50, 96, 6, 2.8f, WINDS },
    { "br", "Brass", 40, 79, 6, 1.6f, BRASS },
};
constexpr int kTotalPlayers = 48;
constexpr int kPlayerBase[7] = { 0, 10, 18, 25, 31, 36, 42 };
enum SecId { V1, V2, VA, VC, CB, WW, BR };

inline bool familyOn (int family, float size, int style)
{
    if (family == STRINGS) return true;
    if (family == WINDS) return size > (style == 0 ? 0.38f : style == 2 ? 0.75f : style == 3 ? 0.85f : 0.48f);
    return size > (style == 1 ? 0.55f : style == 2 ? 0.92f : style == 3 ? 0.95f : 0.7f);
}

inline int playersFor (int s, float size)
{
    const float x = std::min (1.0f, std::max (0.0f, (size - 0.1f) / 0.8f));
    return 1 + (int) std::lround ((kSections[s].chairs - 1) * std::pow (x, 0.9f));
}

// Divisi: a section splits into at most this many lines, and never into more lines than it has
// seated players (so every note always has someone playing it).
constexpr int kMaxVoices = 4;
constexpr int kDivisiCap[7] = { 4, 4, 3, 3, 2, 3, 3 };

struct ArrNote { int midi = 0; int src = 0; };
struct Arrangement
{
    ArrNote n[7][kMaxVoices];
    int count[7] {};
    void clear() { for (int& c : count) c = 0; }
};

struct ArrangeSettings
{
    int mode = 0, style = 0, voicing = 1; float dbl = 0.4f, size = 0.6f;
    int seated[7] { 10, 8, 7, 6, 5, 6, 6 };   // players seated per section
    int cap (int s) const { return std::max (1, std::min (kDivisiCap[s], seated[s])); }
};

inline int fitRange (int s, int n)
{
    while (n < kSections[s].lo) n += 12;
    while (n > kSections[s].hi) n -= 12;
    return n >= kSections[s].lo ? n : -1;
}

// notes: sorted ascending (octave shift already applied); src: index of the played note
inline void arrange (const ArrNote* notes, int k, const ArrangeSettings& a, Arrangement& out)
{
    out.clear();
    if (k <= 0) return;
    const int hi = notes[k - 1].midi;
    const int hiSrc = notes[k - 1].src;
    auto add = [&] (int s, int n, int src)
    {
        if (! familyOn (kSections[s].family, a.size, a.style)) return;
        const int m = fitRange (s, n);
        if (m < 0) return;
        for (int i = 0; i < out.count[s]; ++i) if (out.n[s][i].midi == m) return;
        if (out.count[s] < a.cap (s)) out.n[s][out.count[s]++] = { m, src };
    };
    const bool octUp = a.style != 2 && a.style != 3 && a.dbl > 0.55f && a.size > 0.45f;

    if (a.mode == 1)   // tutti
    {
        for (int s = 0; s < 7; ++s)
            for (int i = 0; i < k; ++i)
                if (notes[i].midi >= kSections[s].lo && notes[i].midi <= kSections[s].hi) add (s, notes[i].midi, notes[i].src);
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
        add (BR, lows[nl - 1].midi, lows[nl - 1].src);
        add (BR, highs[0].midi, highs[0].src);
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
    if (a.style == 1) add (BR, b0, b0s);
    add (BR, notes[std::min (1, k - 1)].midi, notes[std::min (1, k - 1)].src);
    if (k >= 3) add (BR, notes[2].midi, notes[2].src);
}

// Exact minimum-movement assignment of new section notes to existing voices.
// Sections hold at most four voices, so all 24 permutations are tested: optimal, and cheap.
inline void assignVoices (const float* current, int nc, const int* targets, int nt, int* mapping /* mapping[target] = voice or -1 */)
{
    for (int t = 0; t < nt; ++t) mapping[t] = -1;
    if (nc == 0 || nt == 0) return;
    float best = 1.0e9f; int bestMap[kMaxVoices] = { -1, -1, -1, -1 };
    const int n = std::max (nc, nt);
    int idx[kMaxVoices] = { 0, 1, 2, 3 };
    do
    {
        float cost = 0; int map[kMaxVoices] = { -1, -1, -1, -1 };
        for (int t = 0; t < nt; ++t)
        {
            const int v = idx[t];
            if (v < nc) { cost += std::fabs (current[v] - (float) targets[t]); map[t] = v; }
            else cost += 6.0f;  // a new voice costs about half an octave of movement
        }
        if (cost < best) { best = cost; for (int t = 0; t < kMaxVoices; ++t) bestMap[t] = map[t]; }
    } while (std::next_permutation (idx, idx + n));
    for (int t = 0; t < nt; ++t) mapping[t] = bestMap[t];
}
} // namespace sk
