// syntkiestra: spectral model of a player, body resonances and mutes.
//
// Every player is an additive harmonic series plus shaped noise (deterministic + stochastic,
// after Serra & Smith's Spectral Modeling Synthesis). Extended techniques are expressed as
// transformations of that model:
//  - bow position (sul tasto <-> sul ponticello): a low-pass on the harmonic series towards the
//    fingerboard; towards the bridge a weaker fundamental, stronger upper partials and a comb
//    pattern from the bow point (harmonics with a node at the bow point vanish), plus noise.
//  - con sordino: the mute's mass lowers and damps the bridge resonances ("bridge hill").
//  - flautando, harmonics, pizzicato, col legno (struck): spectral and envelope changes, with
//    noise used sparingly (it is the bow and the breath, not the technique).
//  - flutter, growl, tremolo: amplitude and roughness modulation handled per player in Engine.cpp.
//  - brass: a bell-and-bore model. Below the bell's cutoff the bore holds the harmonics and the
//    bell radiates them weakly; above it partials fall away, and how steeply depends on how hard
//    the player blows: loud brass sends its energy far up the series (the nonlinear steepening
//    in the bore that makes brass "brassy"). Horns, trumpets and low brass have their own bells.
//  - brass mutes: resonant filter sets (straight, cup, harmon).
#pragma once
#if defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64)
 #include <xmmintrin.h>
 #define SK_SIMD_SSE 1
#else
 #define SK_SIMD_SSE 0
#endif
#include "Dsp.h"
#include "Arranger.h"
#include "Params.h"

namespace sk
{
constexpr int kMaxPartials = 64;

struct SpecIn
{
    int family = STRINGS;
    int section = 0;
    int tech = 0;
    float techAmt = 1.0f;
    float pos = 0.5f;        // bow position / embouchure, 0..1
    float sordino = 0.0f;    // strings mute, 0..1 (blends while the mute goes on or off)
    float f0 = 440.0f;
    float sr = 48000.0f;
    int kCap = 40;
    float dyn = 0.5f;        // effective dynamics 0..1
    float colour = 0.0f;     // -1..1
    float bite = 0.0f;       // transient brightness 0..1
    float pizzT = 0.0f;      // seconds since pluck
};

struct SpecOut
{
    float a[kMaxPartials] {};
    int K = 1;
    float levelDb = 0.0f;    // technique level offset
    float noise = 1.0f;      // noise multiplier
    float vibScale = 1.0f;
    float airTop = 0.0f;     // how far the noise opens up at the top, octaves
    float toneDb = 0.0f;     // the tone alone, without its noise
    float airMin = 0.0f, airRing = 0.0f, airOpen = 0.0f;   // techniques made of air: the least of it, how long it rings in string or pipe, how little it pulses
    void plain() { levelDb = 0.0f; noise = 1.0f; vibScale = 1.0f; airTop = toneDb = airMin = airRing = airOpen = 0.0f; }
    // techniques that are more air than tone, the same on every instrument
    void onlyAir (float A, float toneDown, float airUp, float ring) { toneDb = -toneDown * A; noise = 1.0f + (airUp - 1.0f) * A; airMin = 0.9f * A; airRing = ring * A; airOpen = 0.65f * A; vibScale = 1.0f - 0.7f * A; }
};

struct LogTable
{
    float log2k[kMaxPartials + 1], pontRise[kMaxPartials + 1];
    LogTable()
    {
        log2k[0] = 0; pontRise[0] = 0;
        for (int k = 1; k <= kMaxPartials; ++k) { log2k[k] = std::log2 ((float) k); pontRise[k] = 1.0f - std::exp (-(k - 1) / 6.0f); }
    }
};
inline const LogTable& logTable() { static const LogTable t; return t; }

inline void computeSpectrum (const SpecIn& in, SpecOut& o)
{
    const auto& L = logTable();
    const float nyq = 0.45f * in.sr;
    int K = (int) std::floor (nyq / std::max (in.f0, 1.0f));
    K = std::max (1, std::min (K, std::min (in.kCap, kMaxPartials)));
    o.plain(); o.K = K;
    const float A = in.techAmt;
    const float c = in.colour;
    float tilt = 1.0f;
    float tasto = 0, pont = 0, oddEven = 0, lp = 1000.0f;

    if (in.family == STRINGS)
    {
        tilt = 1.0f + 0.5f * (1.0f - in.dyn);
        tasto = clamp01 ((0.5f - in.pos) / 0.5f);
        pont = clamp01 ((in.pos - 0.5f) / 0.5f);
        o.noise = 1.0f + 1.6f * pont; o.airTop = 0.45f * pont - 0.25f * tasto;
        switch (in.tech)
        {
            // flautando: a light, fast bow over the fingerboard. Flute-like: few harmonics, a breath of air.
            case tech::S_FLAUTANDO: tasto = std::max (tasto, 0.9f * A); tilt += 0.7f * A; o.noise *= 1.0f + 0.9f * A; o.levelDb -= 5.0f * A; o.vibScale = 1.0f - 0.45f * A; o.airTop += 0.35f * A; break;
            // col legno battuto: the wood of the bow strikes the string. A dry, pitched tick that dies fast.
            case tech::S_COLLEGNO:  o.noise *= 1.0f - 0.7f * A; o.levelDb -= 3.0f * A; o.vibScale = 1.0f - 0.9f * A; break;
            case tech::S_TREMOLO:   o.noise *= 1.0f + 0.25f * A; break;
            // harmonics: glassy, almost a sine with a little of the octave
            case tech::S_HARMONICS: o.noise *= 1.0f - 0.7f * A; o.levelDb -= 4.0f * A; o.vibScale = 1.0f - 0.75f * A; break;
            case tech::S_PIZZ:      o.noise *= 1.0f - 0.9f * A; o.vibScale = 1.0f - 0.6f * A; break;
            case tech::S_REBOW:     o.noise *= 1.0f + 0.2f * A; break;
            // whisper: the bow barely touches the string, high over the fingerboard
            case tech::S_WHISPER:   tasto = std::max (tasto, A); tilt += 1.5f * A; o.noise *= 1.0f + 2.0f * A; o.airMin = 0.35f * A; o.airTop -= 0.3f * A; o.airRing = 0.2f * A; o.levelDb -= 8.0f * A; o.vibScale = 1.0f - 0.75f * A; break;
            case tech::S_AIR:       o.onlyAir (A, 27.0f, 10.0f, 0.35f); break;
            case tech::S_ICE:       o.noise *= 1.0f - 0.5f * A; o.levelDb -= 4.0f * A; o.vibScale = 1.0f - 0.9f * A; break;
            case tech::S_RICOCHET:  tilt += 0.15f * A; o.noise *= 1.0f + 0.8f * A; break;
            case tech::S_PATTER:    tasto = std::max (tasto, 0.45f * A); tilt += 0.35f * A; o.noise *= 1.0f + 0.7f * A; o.levelDb -= 3.0f * A; o.vibScale = 1.0f - 0.8f * A; break;
            default: break;
        }
        if (in.sordino > 0.0f) { o.levelDb -= 3.5f * in.sordino; o.noise *= 1.0f - 0.3f * in.sordino; }
        if (tasto > 0) lp = lerpf (60.0f, in.tech == tech::S_WHISPER ? lerpf (2.8f, 1.5f, A) : 2.8f, std::pow (tasto, 0.7f));
    }
    else if (in.family == WINDS)
    {
        tilt = 1.25f + 0.6f * (1.0f - in.dyn) - (in.pos - 0.5f) * 0.8f;
        oddEven = 0.55f;
        o.airTop = 0.0f;
        o.noise = 1.0f + std::max (0.0f, in.pos - 0.5f) * 1.5f;
        switch (in.tech)
        {
            case tech::W_FLUTTER: o.noise *= 1.0f + 0.35f * A; break;
            case tech::W_BREATHY: tilt += 0.8f * A; o.noise *= 1.0f + 3.0f * A; o.levelDb -= 4.0f * A; o.vibScale = 1.0f - 0.4f * A; o.airTop = 0.25f * A; break;
            case tech::W_GROWL:   tilt -= 0.25f * A; o.noise *= 1.0f + 0.3f * A; break;
            case tech::W_AIR:     o.onlyAir (A, 24.0f, 20.0f, 0.24f); break;
            case tech::W_WHISTLE: o.noise *= 1.0f + 1.6f * A; o.airMin = 0.25f * A; o.levelDb -= 5.0f * A; o.vibScale = 1.0f - 0.8f * A; break;
            default: break;
        }
    }
    else
    {
        // brass: bell cutoff and bore per section (horn, trumpet, trombones and tuba)
        const int kind = in.section == TP ? 1 : (in.section == LB ? 2 : 0);
        float d = in.dyn;
        if (in.tech == tech::B_CUIVRE) d = std::max (d, 0.7f + 0.3f * A);   // forced: brassy at any dynamic
        const float brassy = smoothstep ((d - 0.3f) / 0.65f);
        const float fcBase[3] = { 640.0f, 1350.0f, 760.0f };
        float fc = fcBase[kind];
        if (kind == 2) fc *= clampf (std::sqrt (in.f0 / 147.0f), 0.55f, 1.15f);   // the tuba's bell is lower
        fc *= 1.0f + 0.25f * (in.pos - 0.5f);
        static const float slopeSoft[3] = { 21.0f, 17.0f, 18.0f }, slopeLoud[3] = { 9.0f, 3.5f, 5.0f }, rise[3] = { 0.55f, 0.85f, 0.45f };
        float slope = lerpf (slopeSoft[kind], slopeLoud[kind], brassy);
        slope -= 5.0f * c + 9.0f * in.bite + 6.0f * (in.pos - 0.5f);
        switch (in.tech)
        {
            case tech::B_GROWL: slope -= 2.5f * A; break;
            case tech::B_CUIVRE: slope -= 3.0f * A; o.levelDb += 2.0f * A; break;
            default: break;
        }
        slope = clampf (slope, 1.5f, 30.0f);
        o.noise = 1.0f; o.airTop = 0.0f;
        if (in.tech == tech::B_FLUTTER) o.noise *= 1.0f + 0.4f * A;
        if (in.tech == tech::B_AIR) o.onlyAir (A, 27.0f, 12.0f, 0.3f);
        const float al = rise[kind] * 0.5f, sl = slope / 12.04f;
        const float nyqB = 0.45f * in.sr;
        float sumsqB = 0.0f;
        for (int k = 1; k <= K; ++k)
        {
            const float x = k * in.f0 / fc, x2 = x * x;
            const float l2 = fastLog2 (1.0f + x2);
            float a = fastExp2 (al * (fastLog2 (x2 + 1.0e-9f) - l2) - sl * l2);
            const float edge = (nyqB - k * in.f0) / (0.06f * in.sr);
            if (edge < 1.0f) a *= clamp01 (edge);
            o.a[k - 1] = a; sumsqB += a * a;
        }
        const float nB = 1.0f / std::sqrt (std::max (sumsqB, 1.0e-12f));
        for (int k = 0; k < K; ++k) o.a[k] *= nB;
        for (int k = K; k < kMaxPartials; ++k) o.a[k] = 0.0f;
        return;
    }
    tilt -= 0.45f * c + 0.7f * in.bite;
    tilt = clampf (tilt, 0.15f, 3.2f);

    // bow-point comb (strings): beta from about 0.11 (normale) to 0.04 (at the bridge)
    const float beta = lerpf (0.11f, 0.04f, pont);
    const float combDepth = in.family == STRINGS ? 0.35f + 0.4f * pont : 0.0f;
    const bool harmonics = in.family == STRINGS && (in.tech == tech::S_HARMONICS || in.tech == tech::S_ICE);
    const bool pizz = in.family == STRINGS && in.tech == tech::S_PIZZ;
    const float tau0 = clampf (0.9f * std::pow (220.0f / in.f0, 0.4f), 0.15f, 2.0f);

    // sin(pi k beta) by Chebyshev recurrence, geometric factors by running products
    const float cb = 2.0f * std::cos (kPi * beta);
    float sm2 = 0.0f, sm1 = std::sin (kPi * beta);
    const float pizzStep = pizz ? fastExp (-in.pizzT * 0.25f / tau0 * A) : 1.0f;
    const float sordStep = in.sordino > 0.0f ? fastExp (-0.03f * in.sordino) : 1.0f;
    float pizzF = 1.0f, sordF = 1.0f;
    const float lpInv = tasto > 0 ? 1.0f / lp : 0.0f;
    const bool legno = in.family == STRINGS && in.tech == tech::S_COLLEGNO;
    float sumsq = 0;
    for (int k = 1; k <= K; ++k)
    {
        float a = fastExp2 (-tilt * L.log2k[k]);
        if (tasto > 0) { const float r = k * lpInv; a /= 1.0f + r * r; }
        if (pont > 0)
        {
            a *= 1.0f + 2.5f * pont * L.pontRise[k];
            if (k == 1) a *= 1.0f - 0.75f * pont;
            else if (k == 2) a *= 1.0f - 0.35f * pont;
        }
        if (combDepth > 0)
        {
            const float sv = k == 1 ? sm1 : cb * sm1 - sm2;
            if (k > 1) { sm2 = sm1; sm1 = sv; }
            a *= (1.0f - combDepth) + combDepth * std::sqrt (std::fabs (sv));
        }
        if (oddEven > 0 && (k % 2) == 0 && k <= 8) a *= 1.0f - oddEven * (1.0f - k / 10.0f);
        if (legno) a *= (1.0f - 0.55f * A) + 0.55f * A * (k == 1 ? 0.5f : k <= 6 ? 1.3f : 0.7f);   // wood: a hollow, knocking colour
        if (harmonics && k > 1) a *= (1.0f - 0.97f * A) + A * (k == 2 ? 0.12f : k == 3 ? 0.05f : 0.01f);
        a *= pizzF * sordF; pizzF *= pizzStep; sordF *= sordStep;
        // taper partials approaching the Nyquist guard so the partial count can change silently
        const float edge = (nyq - k * in.f0) / (0.06f * in.sr);
        if (edge < 1.0f) a *= clamp01 (edge);
        o.a[k - 1] = a;
        sumsq += a * a;
    }
    const float norm = 1.0f / std::sqrt (std::max (sumsq, 1.0e-12f));
    for (int k = 0; k < K; ++k) o.a[k] *= norm;
    for (int k = K; k < kMaxPartials; ++k) o.a[k] = 0.0f;
}

// ---------------------------------------------------------------- body resonances
struct Mode { float hz, db, q; };
constexpr int kBodyModes = 10;
constexpr Mode kViolinBody[kBodyModes] = {
    { 275, 5, 12 }, { 405, 3, 10 }, { 470, 7, 14 }, { 550, 7, 14 }, { 700, 2, 8 },
    { 1050, 2, 6 }, { 1600, 1, 5 }, { 2400, 6, 2.2f }, { 3100, 4, 3 }, { 4600, -4, 1.5f } };
constexpr Mode kWindBody[kBodyModes] = {
    { 450, 3, 2 }, { 800, 1, 3 }, { 1100, 6, 2.5f }, { 1500, 3, 4 }, { 2000, 1, 3 },
    { 2700, 4, 3 }, { 3500, 2, 4 }, { 4200, 1, 3 }, { 5000, -3, 1 }, { 7000, -4, 1 } };
constexpr Mode kBrassBody[kBodyModes] = {
    { 350, 2, 2 }, { 700, 2, 3 }, { 1000, 2, 3 }, { 1250, 6, 2.2f }, { 1700, 2, 3 },
    { 2400, 4, 3 }, { 3000, 1, 3 }, { 3800, 1, 3 }, { 5000, -2, 1.5f }, { 6500, -5, 1 } };

struct BodyBank
{
    Bell bL[kBodyModes], bR[kBodyModes];
    float key = -1;
    // the resonances of a section of the symphony orchestra
    static void sectionModes (int sec, float amount, float sordino, Mode* out)
    {
        const int fam = kSections[sec].family;
        const Mode* m = fam == STRINGS ? kViolinBody : (fam == WINDS ? kWindBody : kBrassBody);
        float low = 1.0f, high = 1.0f;
        switch (sec)
        {
            case VA: low = 0.82f; high = 0.9f; break;
            case VC: low = 0.42f; high = 0.7f; break;
            case CB: low = 0.3f; high = 0.55f; break;
            case HN: low = 0.62f; high = 0.72f; break;
            case TP: low = 1.1f; high = 1.08f; break;
            case LB: low = 0.5f; high = 0.62f; break;
            default: break;
        }
        const float scale = 0.4f + amount * 1.1f;
        for (int i = 0; i < kBodyModes; ++i)
        {
            float hz = m[i].hz * (m[i].hz > 1500.0f ? high : low);
            float db = m[i].db * scale;
            if (sordino > 0.0f && fam == STRINGS && m[i].hz > 1500.0f) { hz *= 1.0f - 0.28f * sordino; db -= 9.0f * sordino; }
            out[i] = { hz, db, m[i].q };
        }
    }
    void set (const Mode* m, float sr)
    {
        for (int i = 0; i < kBodyModes; ++i) { bL[i].set (m[i].hz, m[i].q, m[i].db, sr); bR[i].set (m[i].hz, m[i].q, m[i].db, sr); }
    }
    inline void process (float& l, float& r)
    {
        for (int i = 0; i < kBodyModes; ++i) { l = bL[i].process (l); r = bR[i].process (r); }
    }
    void reset() { for (int i = 0; i < kBodyModes; ++i) { bL[i].reset(); bR[i].reset(); } }
};

// All nine sections' body resonances, left and right, run side by side: 18 chains in 20 lanes.
// Each chain is a cascade of bell filters (TPT state variable), so the modes of one chain are
// serial, but the chains are independent and vectorise four at a time.
struct BodySimd
{
    static constexpr int kChains = (2 * kNumSections + 3) & ~3;   // padded to a multiple of four
    alignas (16) float a1[kBodyModes][kChains] {}, a2[kBodyModes][kChains] {}, a3[kBodyModes][kChains] {}, km[kBodyModes][kChains] {};
    alignas (16) float ic1[kBodyModes][kChains] {}, ic2[kBodyModes][kChains] {};

    void load (int sec, const BodyBank& b)
    {
        for (int i = 0; i < kBodyModes; ++i)
            for (int c = 0; c < 2; ++c)
            {
                const Bell& bl = c == 0 ? b.bL[i] : b.bR[i];
                const int l = 2 * sec + c;
                a1[i][l] = bl.f.a1; a2[i][l] = bl.f.a2; a3[i][l] = bl.f.a3; km[i][l] = bl.m * bl.f.k;
            }
    }
    void reset()
    {
        for (int i = 0; i < kBodyModes; ++i) for (int l = 0; l < kChains; ++l) ic1[i][l] = ic2[i][l] = 0.0f;
    }
    // x: 16 lanes, processed in place (lanes 2s and 2s+1 are section s left and right)
    inline void process (float* x)
    {
#if SK_SIMD_SSE
        for (int v = 0; v < kChains; v += 4)
        {
            __m128 X = _mm_load_ps (x + v);
            const __m128 two = _mm_set1_ps (2.0f);
            for (int i = 0; i < kBodyModes; ++i)
            {
                const __m128 c1 = _mm_load_ps (&ic1[i][v]), c2 = _mm_load_ps (&ic2[i][v]);
                const __m128 A1 = _mm_load_ps (&a1[i][v]), A2 = _mm_load_ps (&a2[i][v]), A3 = _mm_load_ps (&a3[i][v]);
                const __m128 v3 = _mm_sub_ps (X, c2);
                const __m128 v1 = _mm_add_ps (_mm_mul_ps (A1, c1), _mm_mul_ps (A2, v3));
                const __m128 v2 = _mm_add_ps (c2, _mm_add_ps (_mm_mul_ps (A2, c1), _mm_mul_ps (A3, v3)));
                _mm_store_ps (&ic1[i][v], _mm_sub_ps (_mm_mul_ps (two, v1), c1));
                _mm_store_ps (&ic2[i][v], _mm_sub_ps (_mm_mul_ps (two, v2), c2));
                X = _mm_add_ps (X, _mm_mul_ps (_mm_load_ps (&km[i][v]), v1));
            }
            _mm_store_ps (x + v, X);
        }
#else
        for (int l = 0; l < kChains; ++l)
        {
            float X = x[l];
            for (int i = 0; i < kBodyModes; ++i)
            {
                const float v3 = X - ic2[i][l];
                const float v1 = a1[i][l] * ic1[i][l] + a2[i][l] * v3;
                const float v2 = ic2[i][l] + a2[i][l] * ic1[i][l] + a3[i][l] * v3;
                ic1[i][l] = 2.0f * v1 - ic1[i][l]; ic2[i][l] = 2.0f * v2 - ic2[i][l];
                X += km[i][l] * v1;
            }
            x[l] = X;
        }
#endif
    }
};

// Brass mutes and cuivre colouring, applied to the brass section bus.
struct MuteFilter
{
    SVF hpL, hpR, lpL, lpR;
    Bell p1L, p1R, p2L, p2R;
    int mute = 0; float gain = 1.0f; float key = -1;
    void configure (int m, float harmonPos, float cuivre, float sr)
    {
        const float k = m * 10.0f + harmonPos + cuivre * 100.0f;
        if (k == key) return;
        key = k; mute = m;
        switch (m)
        {
            case tech::M_STRAIGHT:
                hpL.set (350, 0.7f, sr); hpR.set (350, 0.7f, sr);
                p1L.set (1800, 2.0f, 9, sr); p1R.set (1800, 2.0f, 9, sr);
                p2L.set (900, 2.0f, -6, sr); p2R.set (900, 2.0f, -6, sr);
                gain = dbToGain (-5); break;
            case tech::M_CUP:
                lpL.set (1900, 0.7f, sr); lpR.set (1900, 0.7f, sr);
                p1L.set (800, 1.5f, 5, sr); p1R.set (800, 1.5f, 5, sr);
                p2L.set (3000, 1.0f, -6, sr); p2R.set (3000, 1.0f, -6, sr);
                gain = dbToGain (-8); break;
            case tech::M_HARMON:
            {
                const float hz = 1600.0f + 1000.0f * harmonPos;
                hpL.set (650, 0.7f, sr); hpR.set (650, 0.7f, sr);
                p1L.set (hz, 5.0f, 14, sr); p1R.set (hz, 5.0f, 14, sr);
                p2L.set (hz * 2.1f, 3.0f, 5, sr); p2R.set (hz * 2.1f, 3.0f, 5, sr);
                gain = dbToGain (-9); break;
            }
            default:
                p1L.set (2600, 2.0f, 6.0f * cuivre, sr); p1R.set (2600, 2.0f, 6.0f * cuivre, sr);
                gain = 1.0f; break;
        }
    }
    inline void process (float& l, float& r)
    {
        switch (mute)
        {
            case tech::M_STRAIGHT: hpL.tick (l); hpR.tick (r); l = p2L.process (p1L.process (hpL.hp)); r = p2R.process (p1R.process (hpR.hp)); break;
            case tech::M_CUP:      lpL.tick (l); lpR.tick (r); l = p2L.process (p1L.process (lpL.lp)); r = p2R.process (p1R.process (lpR.lp)); break;
            case tech::M_HARMON:   hpL.tick (l); hpR.tick (r); l = p2L.process (p1L.process (hpL.hp)); r = p2R.process (p1R.process (hpR.hp)); break;
            default:               l = p1L.process (l); r = p1R.process (r); break;
        }
        l *= gain; r *= gain;
    }
    void reset() { hpL.reset(); hpR.reset(); lpL.reset(); lpR.reset(); p1L.reset(); p1R.reset(); p2L.reset(); p2R.reset(); }
};
} // namespace sk
