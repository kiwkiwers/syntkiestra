// syntkiestra: what playing techniques do to the tone.
//
// Measured (TechData.h): the same notes played in the ordinary way and with the technique, by the same people, on violin,
// viola, cello and double bass, on the woodwinds and the brass. The change is split into what belongs to the number of a
// harmonic (where the bow touches the string, how it is set going) and what belongs to its frequency (what a mute does to
// the bridge, what a hand does to the bell), so it can be carried over to instruments of another size. A string that is
// plucked, struck or only touched has a tone of its own. Where nobody recorded a technique (flautando, whisper) it is
// worked out from its neighbours.
#pragma once
#include "Timbre.h"
#include "TechData.h"

namespace sk::technique
{
using namespace data;
struct Curves
{
    static constexpr int kFine = 12;   // points per octave, from 25 Hz
    static constexpr int kLen = 10 * kFine;
    float by[kCurves][kMaxPartials] {}, hz[kCurves][kLen + 2] {};
    Curves()
    {
        float lk[kKnots]; for (int i = 0; i < kKnots; ++i) lk[i] = std::log2 (players::data::kKnot[i]);
        for (int c = 0; c < kCurves; ++c)
        {
            for (int k = 0; k < kMaxPartials; ++k) by[c][k] = players::Tables::along (kBy[c], lk, kKnots, std::log2 ((float) (k + 1)));
            float at[kBands]; for (int b = 0; b < kBands; ++b) at[b] = (float) b;
            for (int i = 0; i < kLen + 2; ++i) hz[c][i] = players::Tables::along (kHz[c], at, kBands, 3.0f * ((float) i / kFine - 1.0f));
        }
    }
};
inline const Curves& curves() { static const Curves c; return c; }

// What a curve says about the harmonics of a note, dB. size: how high the instrument speaks beside the one that was measured (a
// bigger one: below 1)
inline void read (int c, float f0, float size, int K, float* out)
{
    const auto& C = curves(); const auto& L = logTable();
    const float base = std::log2 (std::max (f0, 1.0f) / (25.0f * size)) * Curves::kFine;
    for (int k = 0; k < K; ++k)
    {
        const float x = clampf (base + L.log2k[k + 1] * Curves::kFine, 0.0f, (float) Curves::kLen); const int i = (int) x;
        out[k] = C.by[c][k] + C.hz[c][i] + (x - (float) i) * (C.hz[c][i + 1] - C.hz[c][i]);
    }
}
// Adds a technique to the harmonics of a note. lift: how much of what it raises to keep
inline void add (int c, float amount, float f0, float size, int K, float* db, float lift = 1.0f)
{
    alignas (32) float d[kMaxPartials]; read (c, f0, size, K, d);
    for (int k = 0; k < K; ++k) db[k] += amount * (d[k] > 0.0f ? lift * d[k] : d[k]);
}
// Puts a tone of its own in place of the bowed one. No two notes on a string sound alike: scatter, dB
inline void become (int c, float amount, float f0, float size, int K, float* db, uint32_t grain, float scatter)
{
    alignas (32) float d[kMaxPartials]; read (c, f0, size, K, d);
    for (int k = 0; k < K; ++k) db[k] = lerpf (db[k], d[k] + (k == 0 ? 0.3f : k < 16 ? 1.0f : 0.5f) * scatter * (hashUnit (grain + (uint32_t) k * 97u) * 2.0f - 1.0f), amount);
}
// The tone of a harmonic as a finger finds it on a sounding string, its own partials 1 to 16 against the first
inline void touched (int kin, float hz, float size, float* out)
{
    alignas (32) float d[16]; read (HARMONIC_VN + kin, hz, size, 16, d); for (int k = 0; k < 16; ++k) out[k] = d[k] - d[0];
}

// Behind the bridge a string is only a few centimetres long: four thin, fixed notes, whatever the left hand does. Measured on a
// violin, a viola, a cello and a double bass, lowest string first: the pitch, and the first six harmonics, dB
struct Short { float hz, db[6]; };
inline const Short& behind (int kin, int string)
{
    static const Short t[4][4] = {
        { { 1130, { -12, 0, -11, -17, -28, -34 } }, { 1652, { 0, -13, -13, -22, -28, -32 } }, { 2492, { 0, -14, -22, -25, -32, -38 } }, { 3376, { 0, -7, -18, -25, -30, -38 } } },
        { { 697, { 0, -9, -18, -19, -27, -32 } }, { 987, { 0, -2, -3, -6, -25, -30 } }, { 1431, { 0, 0, -5, -16, -26, -22 } }, { 1629, { -5, 0, -5, -18, -26, -32 } } },
        { { 285, { -16, 0, -16, -2, -15, -14 } }, { 420, { 0, -12, -20, -15, -20, -28 } }, { 601, { 0, -11, -9, -24, -29, -33 } }, { 836, { -1, 0, -9, -12, -19, -26 } } },
        { { 573, { 0, -20, -22, -28, -32, -36 } }, { 825, { 0, -11, -15, -21, -18, -20 } }, { 973, { 0, -12, -24, -23, -30, -34 } }, { 1184, { 0, -18, -26, -30, -34, -38 } } } };
    return t[std::clamp (kin, 0, 3)][std::clamp (string, 0, 3)];
}
// Which of the four a player is on for a key, and what it sounds: the real, fixed note, or (tuned) that note moved to the nearest octave of the key
inline float behindHz (int kin, float size, float note, uint32_t who, float real)
{
    static const float low[4] = { 55, 48, 36, 28 };
    const float at = (note - low[std::clamp (kin, 0, 3)] - 12.0f * std::log2 (std::max (0.1f, size))) / 8.5f + 1.5f * (hashUnit (who + 1u) - 0.5f);
    const float own = std::log2 (behind (kin, (int) std::floor (std::max (0.0f, at))).hz * size) + 0.07f * (hashUnit (who + 2u) - 0.5f), key = std::log2 (440.0f) + (note - 69.0f) / 12.0f;
    return std::exp2 (lerpf (key + std::round (own - key), own, real));
}

// Everything a bow, a finger or a mute can do. db: the note as it is played ordinarily. kin: violin, viola, cello or bass,
// whichever it is or resembles; size: 1, or less if it is bigger than that one
inline void bowed (const SpecIn& in, int kin, float size, int K, float* db, SpecOut& o)
{
    const float A = in.techAmt; const auto& L = logTable();
    float tasto = clamp01 ((0.5f - in.pos) * 2.0f), light = 0.0f, tilt = 0.0f; const float pont = clamp01 ((in.pos - 0.5f) * 2.0f);
    int own = -1; float ownA = 0.0f, scatter = 6.0f;   // a tone of its own
    o.noise *= 1.0f + 1.6f * pont; o.airTop = 0.45f * pont - 0.25f * tasto;
    switch (in.tech)
    {
        // flautando: a light, fast bow over the fingerboard. Flute-like: few harmonics, a breath of air
        case tech::S_FLAUTANDO: tasto = std::max (tasto, 0.9f * A); light = 0.75f * A; tilt = -2.2f * A; o.noise *= 1.0f + 0.9f * A; o.airTop += 0.35f * A; o.levelDb -= 5.0f * A; o.vibScale = 1.0f - 0.45f * A; break;
        case tech::S_COLLEGNO:  own = LEGNO_VN; ownA = A; o.noise *= 1.0f - 0.7f * A; o.levelDb -= 3.0f * A; o.vibScale = 1.0f - 0.9f * A; break;
        case tech::S_TREMOLO:   add (TREMOLO_VN + kin, 0.8f * A, in.f0, size, K, db); o.levelDb += 4.0f * A; o.noise *= 1.0f + 0.3f * A; break;
        case tech::S_HARMONICS: own = HARMONIC_VN; ownA = A; scatter = 7.0f; o.noise *= 1.0f + 0.5f * A; o.levelDb -= 4.0f * A; o.vibScale = 1.0f - 0.75f * A; break;
        case tech::S_PIZZ:      own = PIZZ_VN; ownA = A; o.noise *= 1.0f - 0.9f * A; o.vibScale = 1.0f - 0.6f * A; break;
        case tech::S_REBOW:     o.noise *= 1.0f + 0.2f * A; break;
        // whisper: the bow barely touches the string, high over the fingerboard
        case tech::S_WHISPER:   tasto = std::max (tasto, A); light = A; tilt = -5.0f * A; o.noise *= 1.0f + 2.0f * A; o.airMin = 0.35f * A; o.airTop -= 0.3f * A; o.airRing = 0.2f * A; o.levelDb -= 8.0f * A; o.vibScale = 1.0f - 0.75f * A; break;
        case tech::S_AIR:       o.onlyAir (A, 27.0f, 10.0f, 0.35f); break;
        case tech::S_ICE:       own = HARMONIC_VN; ownA = A; scatter = 7.0f; o.noise *= 1.0f + 0.3f * A; o.levelDb -= 4.0f * A; o.vibScale = 1.0f - 0.9f * A; break;
        case tech::S_RICOCHET:  own = LEGNO_VN; ownA = 0.16f * A; o.noise *= 1.0f + 0.5f * A; break;
        case tech::S_PATTER:    tasto = std::max (tasto, 0.45f * A); light = 0.35f * A; tilt = -1.0f * A; o.noise *= 1.0f + 0.5f * A; o.levelDb -= 3.0f * A; o.vibScale = 1.0f - 0.8f * A; break;
        // a fingertip on the node, and a bow that shivers at the tip
        case tech::S_FROST:     own = HARMONIC_VN; ownA = A; scatter = 7.0f; tilt = -2.2f * A; o.noise *= 1.0f + (3.2f + 0.4f * (float) kin) * A; o.airTop -= 0.2f * A; o.airMin = 0.12f * A; o.levelDb -= 2.0f * A; o.vibScale = 1.0f - 0.8f * A; break;
        // the wood instead of the hair: it hardly grips, so there is little tone, and much of a low, rubbing noise
        case tech::S_DRAGGED: { static const float rub[4] = { 5.0f, 4.0f, 7.0f, 6.0f }, dull[4] = { 0.5f, 0.7f, 1.1f, 1.2f };
                                add (DRAG_VN + kin, A, in.f0, size, K, db); o.noise *= 1.0f + (rub[kin] - 1.0f) * A; o.airTop -= dull[kin] * A; o.airMin = 0.30f * A; o.airRing = 0.2f * A; o.levelDb -= 7.0f * A; o.vibScale = 1.0f - 0.6f * A; break; }
        case tech::S_BEHIND:  { static const float hiss[4] = { 5.5f, 5.5f, 3.6f, 3.2f }, quiet[4] = { 3.0f, 4.0f, 5.0f, 7.0f };
                                int s = 0; float best = 1.0e9f; for (int i = 0; i < 4; ++i) { const float d = std::fabs (std::log2 (in.f0 / (behind (kin, i).hz * size))); if (d < best) { best = d; s = i; } }
                                const float x = clamp01 (3.0f * A); const Short& b = behind (kin, s);
                                for (int k = 0; k < K; ++k) db[k] = lerpf (db[k], (k < 6 ? b.db[k] : -38.0f - 5.0f * (float) (k - 5)) + (k > 0 ? 4.0f * (hashUnit (in.grain + (uint32_t) k * 97u) * 2.0f - 1.0f) : 0.0f), x);
                                o.noise *= 1.0f + (hiss[kin] - 1.0f) * x; o.airTop += 0.5f * x; o.airMin = 0.35f * x; o.airRing = 0.35f * x; o.airOpen = 0.5f * x; o.levelDb -= quiet[kin] * x; o.vibScale = 1.0f - x; break; }
        default: break;
    }
    if (own >= 0) become (own + kin, ownA, in.f0, size, K, db, in.grain, scatter);
    if (pont > 0.0f)
    {   // two players: one goes towards the bridge, the other right up to it
        const float far = smoothstep ((pont - 0.40f) / 0.60f);
        add (PONT_VN + kin, std::min (1.5f, 2.2f * pont) * (1.0f - 0.45f * far), in.f0, size, K, db);
        if (far > 0.0f) { static const float big[4] = { 1.0f, 0.8f, 0.52f, 0.36f }; add (PONT_FAR, 0.80f * far, in.f0, big[kin] * size, K, db); }
    }
    if (in.sordino > 0.0f) { add (SORDINO_VN + kin, 1.15f * in.sordino, in.f0, size, K, db); tilt -= 0.5f * in.sordino; o.levelDb -= 3.5f * in.sordino; o.noise *= 1.0f - 0.3f * in.sordino; }
    if (in.practice > 0.0f) { add (LEAD_VN + std::min (kin, 2), in.practice, in.f0, kin == 3 ? 0.69f * size : size, K, db); o.levelDb -= 8.0f * in.practice; o.noise *= 1.0f - 0.2f * in.practice; }
    if (tasto > 0.0f) add (TASTO_VN + kin, std::min (1.0f, 2.0f * tasto), in.f0, size, K, db);
    // further up the fingerboard than anyone was recorded, and with less and less weight on the string
    const float far = std::max (light, 0.55f * clamp01 ((tasto - 0.3f) / 0.7f));
    if (far > 0.0f || tilt != 0.0f)
    {
        const float lp = lerpf (40.0f, in.tech == tech::S_WHISPER ? 1.7f : 3.0f, std::pow (far, 0.6f)), inv = 1.0f / (lp * lp);
        for (int k = 0; k < K; ++k) { const float x = (float) ((k + 1) * (k + 1)) * inv; db[k] += tilt * L.log2k[k + 1] - (far > 0.0f ? 6.0206f * fastLog2 (1.0f + x) : 0.0f); }
    }
}

// Mutes in a horn, a trumpet, a trombone or a tuba, players::HORN to TUBA. -1: nobody recorded that one
inline int muteOf (int ins, int mute)
{
    static const int of[4][4] = { { -1, STRAIGHT_HN, -1, STOPPED_HN }, { -1, STRAIGHT_TP, CUP_TP, HARMON_TP }, { -1, STRAIGHT_TB, CUP_TB, HARMON_TB }, { -1, STRAIGHT_BT, CUP_TB, HARMON_TB } };
    return of[std::clamp (ins - (int) players::HORN, 0, 3)][mute & 3];
}
inline void blown (const SpecIn& in, int ins, int K, float* db, SpecOut& o)
{
    const float A = in.techAmt;
    if (ins >= players::FLUTE && ins <= players::BASSOON)
    {
        if (in.tech == tech::W_FLUTTER) { o.levelDb += 1.5f * A; o.vibScale = 1.0f - 0.6f * A; }   // (the tongue takes over)
        if (in.tech == tech::W_FLUTTER) add (FLUTTER_FL + ins - (int) players::FLUTE, 0.8f * A, in.f0, 1.0f, K, db);
        if (in.finger > 0.0f) add (ins == players::FLUTE ? COLOUR_FL : COLOUR_OB, in.finger, in.f0, ins == players::BASSOON ? 0.42f : ins == players::CLARINET ? 0.75f : 1.0f, K, db);
        return;
    }
    if (in.tech == tech::B_CUIVRE) add (ins == players::HORN ? BRASSY_HN : ins == players::TRUMPET ? BRASSY_TP : BRASSY_TB, A * (ins == players::HORN ? 0.85f : 1.0f), in.f0, ins == players::TUBA ? 0.7f : 1.0f, K, db);
    // measured at mezzo forte: a loud note is bright already, so a mute raises its top by less
    static const float quieter[4] = { 0.0f, 5.0f, 7.0f, 8.0f }; const float lift = 1.0f - 0.5f * smoothstep ((in.dyn - 0.6f) / 0.4f);
    for (int q = 0; q < 2; ++q)
        if (const float x = in.mute[q]; x > 0.0f)
            if (const int m = in.muteKind[q], c = muteOf (ins, m); c >= 0)
            {   // the stem of a harmon mute moves its whistle up and down
                add (c, x, in.f0, m == tech::M_HARMON && ins != players::HORN ? std::exp2 (0.7f * (in.pos - 0.5f)) * (ins == players::TUBA ? 0.7f : 1.0f) : ins == players::TUBA && m != tech::M_STRAIGHT ? 0.7f : 1.0f, K, db, lift);
                o.levelDb -= quieter[m & 3] * x;
            }
}
} // namespace sk::technique
