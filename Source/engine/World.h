// syntkiestra: instruments beyond the symphony orchestra.
//
// Every seat of the orchestra can be taken by another instrument. Bowed, blown and sung ones are
// spectral players like the rest of the orchestra (Timbre.h), with their own
//  - source: how the harmonics fall away, odd or even, and how that changes with dynamics;
//  - response: the resonance curve of the body, bore or vocal tract, plus a fine structure of narrow
//    resonances that differs from player to player. The curve is read at the frequency of every
//    partial, so vibrato and slides move the partials across the resonances and each one shimmers
//    in its own way, as on a real instrument;
//  - habits: vibrato, slides, ornaments, breath and bow (struct Def).
// Plucked ones are physical models of the string (Pluck.h).
//
// Where the numbers come from:
//  - erhu: the resonance curve, noise and pitch unsteadiness were measured from the CC0 recordings
//    of sfzinstruments/aliexpress-erhu (its box is a 13 cm tube closed by a skin at one end);
//  - guzheng: decay times, stiffness and partial levels were measured from a CC0 recording
//    (freesound 396868), checked against the dan tranh of VCSL (CC0);
//  - horsehead fiddle: strongest near 250, 500, 800 and 1400 Hz (published measurements);
//  - dizi: the reed membrane adds a band at 4 to 7 kHz and favours odd harmonics (Tsai);
//  - throat singing: two merged formants lift one harmonic 15 to 35 dB above its neighbours at
//    1 to 2 kHz (Bergevin et al., eLife 2020);
//  - long song: vibrato 5.1 Hz, trill 6.1 Hz and 3.7 semitones wide with pitch and loudness in
//    opposite phase (Pillot-Loiseau et al.);
//  - suona, guan, sheng, xiao, limbe, ever buree: from descriptions and related instruments.
// No recordings are included or played back.
#pragma once
#include "Timbre.h"
#include <array>
#include <vector>

namespace sk::world
{
enum Id { SYMPHONIC, GAOHU, ERHU, ZHONGHU, GEHU, PIPA, GUZHENG, RUAN, DIZI, XIAO, SHENG, SUONA, GUAN,
          MORIN, IKH, YATGA, LIMBE, EVER, THROAT, LONGSONG, kInstruments };
enum Orchestra { W_SYMPHONY, W_CHINESE, W_MONGOLIAN, kOrchestras };
enum Kind { K_ORCH, K_BOWED, K_PLUCKED, K_FLUTE, K_REED, K_FREEREED, K_VOICE };
enum Orn { O_PLAIN, O_HUQIN, O_FLUTE, O_REED, O_PLUCK, O_VOICE, O_STEPPE };   // which decorations it likes

// Which instrument sits where, for each orchestra: V1 V2 VA VC CB WW HN TP LB
constexpr int kSeats[kOrchestras][kNumSections] = {
    { SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC },
    { ERHU, ERHU, ZHONGHU, GEHU, GEHU, DIZI, SHENG, SUONA, PIPA },
    { MORIN, MORIN, MORIN, IKH, IKH, LIMBE, THROAT, LONGSONG, YATGA },
};

struct Pt { float hz, db; };

struct Def
{
    const char* name;
    int kind, family, orn;
    int top;               // singers and low horns: notes above this are taken an octave lower
    float levelDb;
    // source
    float tilt;            // dB per octave at mf
    float soft;            // extra dB per octave at pp
    float even;            // dB on the even harmonics (below the 10th)
    float beta;            // bow point (0: none)
    float ripple;          // depth of the fine resonances, dB
    // noise
    float noise, noiseHz, noiseQ;
    // habits
    float vibCents, vibHz, vibVar;   // depth, speed, and how much the depth varies between notes
    float vibAm;           // loudness moving with the vibrato (breath), dB; negative: in opposite phase
    float vibDelay;        // scales the vibrato delay
    float attack;          // scales the attack time
    float glide;           // scales the time of legato transitions
    float scoop;           // how often and how far notes start from below, 0..1
    float rough;           // fast unsteadiness of pitch and colour, in cents
    float breaths;         // how often the bow turns or the player breathes (0: circular breathing)
    std::vector<Pt> curve; // response, dB
    std::vector<Pt> loud;  // what ff adds, dB
};

inline const std::array<Def, kInstruments>& defs()
{
    // Measured erhu, relative to a 1/k source; good instruments speak a little more between 2.5 and 5 kHz.
    static const std::vector<Pt> hu = { { 60, -26 }, { 150, -16 }, { 230, -9 }, { 300, -5.5f }, { 400, -2.5f }, { 520, 0 }, { 655, -0.5f }, { 825, 0 }, { 1040, 0.3f }, { 1167, -4.6f },
        { 1310, -4.2f }, { 1471, 0.2f }, { 1651, -11.5f }, { 1853, -8.8f }, { 2080, -9.5f }, { 2335, -9.0f }, { 2621, -4.8f }, { 2942, -4.6f }, { 3302, -3.8f }, { 3706, -5.5f }, { 4160, -2.5f },
        { 4669, -3.0f }, { 5241, -10.5f }, { 5883, -10 }, { 6604, -12 }, { 7412, -14 }, { 8320, -15.5f }, { 10483, -16.5f }, { 13207, -26 }, { 18000, -42 } };
    static const std::vector<Pt> huLoud = { { 200, 0 }, { 900, 0 }, { 1800, 3 }, { 3200, 7 }, { 5000, 9 }, { 9000, 12 } };
    static const std::vector<Pt> geh = { { 40, -10 }, { 70, -4 }, { 110, -1 }, { 180, 1 }, { 260, 1 }, { 330, -2 }, { 420, 0 }, { 600, -2 }, { 760, -5 }, { 950, -3 }, { 1300, -6 }, { 1700, -11 }, { 2300, -10 },
        { 3000, -11 }, { 4200, -17 }, { 6000, -24 }, { 9000, -34 }, { 16000, -50 } };
    static const std::vector<Pt> mor = { { 50, -14 }, { 100, -7 }, { 150, -3 }, { 200, 0 }, { 250, 3 }, { 310, 0 }, { 390, -3 }, { 500, 2 }, { 620, -3 }, { 800, 2 }, { 1000, -4 }, { 1400, 0 }, { 1750, -7 },
        { 2300, -9 }, { 2900, -8 }, { 3600, -13 }, { 5000, -19 }, { 7000, -26 }, { 10000, -34 }, { 16000, -46 } };
    static const std::vector<Pt> ikh = { { 30, -8 }, { 50, -3 }, { 85, 1 }, { 125, 2 }, { 170, -1 }, { 230, 1 }, { 330, -2 }, { 480, 0 }, { 700, -5 }, { 1000, -5 }, { 1500, -11 }, { 2200, -14 }, { 3500, -21 }, { 6000, -32 }, { 12000, -48 } };
    static const std::vector<Pt> bowLoud = { { 100, 0 }, { 500, 0 }, { 1200, 3 }, { 2500, 7 }, { 5000, 10 } };
    static const std::vector<Pt> diz = { { 150, -3 }, { 400, 0 }, { 1500, 0 }, { 2400, 2 }, { 3200, 8 }, { 4000, 17 }, { 4800, 22 }, { 5600, 23 }, { 6500, 19 }, { 7600, 11 }, { 9000, 6 }, { 11000, 9 }, { 13000, 6 }, { 16000, -8 } };
    static const std::vector<Pt> dizLoud = { { 1000, 0 }, { 2500, 3 }, { 4500, 9 }, { 7000, 10 }, { 12000, 12 } };
    static const std::vector<Pt> xia = { { 150, 0 }, { 350, 1 }, { 700, 0 }, { 1200, 0 }, { 2000, -1 }, { 3500, -4 }, { 6000, -10 }, { 12000, -22 } };
    static const std::vector<Pt> xiaLoud = { { 500, 0 }, { 1200, 5 }, { 3000, 8 } };
    static const std::vector<Pt> she = { { 100, -8 }, { 200, -2 }, { 400, 1 }, { 700, 2 }, { 1000, 0 }, { 1400, -4 }, { 1900, 0 }, { 2500, 3 }, { 3200, 2 }, { 4200, -4 }, { 5500, -8 }, { 7500, -16 }, { 11000, -26 }, { 16000, -40 } };
    static const std::vector<Pt> sheLoud = { { 400, 0 }, { 1500, 3 }, { 4000, 7 } };
    static const std::vector<Pt> suo = { { 150, -22 }, { 300, -15 }, { 500, -9 }, { 700, -4 }, { 900, 1 }, { 1150, 5 }, { 1400, 4 }, { 1750, -1 }, { 2100, 0 }, { 2600, 6 }, { 3100, 8 }, { 3600, 6 }, { 4300, 1 }, { 5200, -8 },
        { 6500, -18 }, { 9000, -30 }, { 15000, -48 } };
    static const std::vector<Pt> suoLoud = { { 600, 0 }, { 1500, 3 }, { 3000, 7 }, { 6000, 10 } };
    static const std::vector<Pt> gua = { { 100, -4 }, { 200, 0 }, { 400, 2 }, { 650, 3 }, { 900, 0 }, { 1300, -3 }, { 1700, 1 }, { 2200, 3 }, { 2800, 0 }, { 3600, -5 }, { 5000, -13 }, { 8000, -26 }, { 14000, -44 } };
    static const std::vector<Pt> guaLoud = { { 500, 0 }, { 1500, 4 }, { 4000, 9 } };
    static const std::vector<Pt> lim = { { 150, -2 }, { 400, 0 }, { 1200, 1 }, { 2000, 0 }, { 3000, 1 }, { 4500, 5 }, { 6000, 5 }, { 8000, -2 }, { 12000, -12 } };
    static const std::vector<Pt> eve = { { 60, -6 }, { 120, 0 }, { 250, 3 }, { 420, 4 }, { 650, 1 }, { 900, -3 }, { 1300, -5 }, { 1900, -9 }, { 3000, -16 }, { 5000, -26 }, { 10000, -44 } };
    static const std::vector<Pt> eveLoud = { { 300, 0 }, { 900, 5 }, { 2500, 11 } };
    // throat singer, dark vowel: first formant near 450 Hz, a pressed voice with energy around 3 kHz
    static const std::vector<Pt> thr = { { 60, -6 }, { 110, 0 }, { 200, 2 }, { 330, 6 }, { 450, 9 }, { 600, 5 }, { 780, 0 }, { 950, 1 }, { 1150, -3 }, { 1600, -10 }, { 2100, -9 }, { 2600, -3 }, { 3000, 0 }, { 3500, -3 }, { 4300, -11 }, { 6000, -20 }, { 12000, -40 } };
    static const std::vector<Pt> thrLoud = { { 300, 0 }, { 1000, 3 }, { 3000, 8 } };
    // long song, open "a" moving to "o": 700, 1150 Hz and a strong singer's band near 3 kHz
    static const std::vector<Pt> lon = { { 100, -5 }, { 250, 0 }, { 420, 3 }, { 600, 7 }, { 760, 8 }, { 930, 4 }, { 1130, 7 }, { 1350, 1 }, { 1700, -7 }, { 2200, -4 }, { 2700, 5 }, { 3100, 8 }, { 3500, 5 }, { 4200, -5 }, { 5500, -12 }, { 8000, -22 }, { 14000, -40 } };

    static const std::array<Def, kInstruments> d = { {
        // name, kind, family, ornaments, top | level | tilt soft even beta ripple | noise hz q | vib: cents hz var am delay | attack glide scoop rough breaths | curves
        { "Symphonic", K_ORCH, STRINGS, O_PLAIN, 127, 0, -6, 3, 0, 0, 0, 1, 3500, 0.7f, 24, 5.5f, 0, 0, 1, 1, 1, 0, 0, 1, {}, {} },
        { "Gaohu", K_BOWED, STRINGS, O_HUQIN, 127, -0.5f, -5.6f, 3.0f, 0, 0.085f, 7.5f, 3.2f, 3600, 0.9f, 72, 6.1f, 0.5f, 0.6f, 0.75f, 0.8f, 1.35f, 0.75f, 2.4f, 1, hu, huLoud },
        { "Erhu", K_BOWED, STRINGS, O_HUQIN, 127, 0.0f, -6.0f, 3.2f, 0, 0.09f, 7.5f, 3.4f, 2900, 0.8f, 80, 5.8f, 0.5f, 0.6f, 0.8f, 0.9f, 1.5f, 0.85f, 2.4f, 1, hu, huLoud },
        { "Zhonghu", K_BOWED, STRINGS, O_HUQIN, 127, 0.5f, -6.2f, 3.2f, 0, 0.095f, 7.0f, 3.2f, 2200, 0.8f, 64, 5.4f, 0.45f, 0.5f, 0.9f, 1.05f, 1.45f, 0.7f, 2.4f, 1, hu, huLoud },
        { "Gehu", K_BOWED, STRINGS, O_HUQIN, 127, 3.0f, -6.2f, 3.0f, 0, 0.11f, 5.5f, 2.2f, 1500, 0.7f, 42, 5.2f, 0.3f, 0.4f, 1.0f, 1.1f, 1.15f, 0.4f, 1.8f, 1, geh, bowLoud },
        { "Pipa", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, 0, 3500, 0.7f, 26, 5.8f, 0.4f, 0, 1.0f, 1, 1, 0.3f, 0, 0, {}, {} },
        { "Guzheng", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, 0, 3500, 0.7f, 50, 5.4f, 0.6f, 0, 1.2f, 1, 1, 0.5f, 0, 0, {}, {} },
        { "Ruan", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, 0, 3500, 0.7f, 20, 5.4f, 0.4f, 0, 1.0f, 1, 1, 0.2f, 0, 0, {}, {} },
        { "Dizi", K_FLUTE, WINDS, O_FLUTE, 127, 2.0f, -11.5f, 3.6f, -6.5f, 0, 3.0f, 1.3f, 5200, 0.7f, 18, 5.4f, 0.4f, 3.0f, 0.8f, 0.5f, 0.8f, 0.4f, 2.0f, 1, diz, dizLoud },
        { "Xiao", K_FLUTE, WINDS, O_FLUTE, 127, 2.0f, -13.0f, 4.0f, -4.0f, 0, 2.5f, 2.1f, 3000, 0.5f, 20, 4.7f, 0.4f, 4.5f, 0.9f, 1.2f, 1.6f, 0.55f, 2.6f, 1, xia, xiaLoud },
        { "Sheng", K_FREEREED, WINDS, O_PLAIN, 127, 2.5f, -5.4f, 2.4f, 0, 0, 4.5f, 0.28f, 4500, 0.7f, 1.5f, 5.0f, 0.2f, 0.8f, 1.5f, 0.9f, 0.35f, 0, 0.7f, 0.9f, she, sheLoud },
        { "Suona", K_REED, WINDS, O_REED, 127, 2.5f, -4.0f, 3.4f, 0, 0, 3.0f, 0.4f, 3200, 0.8f, 62, 5.6f, 0.5f, 1.5f, 0.7f, 0.35f, 1.3f, 0.8f, 2.2f, 0.4f, suo, suoLoud },
        { "Guan", K_REED, WINDS, O_REED, 127, 5.0f, -5.6f, 3.0f, -9.0f, 0, 3.0f, 0.6f, 2300, 0.7f, 60, 5.2f, 0.5f, 1.5f, 0.8f, 0.7f, 1.7f, 0.85f, 2.6f, 0.8f, gua, guaLoud },
        { "Morin khuur", K_BOWED, STRINGS, O_STEPPE, 127, 0.5f, -6.4f, 2.8f, 0, 0.12f, 7.0f, 4.6f, 1900, 0.5f, 42, 5.3f, 0.5f, 0.8f, 1.0f, 0.95f, 1.35f, 0.6f, 4.6f, 1.2f, mor, bowLoud },
        { "Ikh khuur", K_BOWED, STRINGS, O_STEPPE, 127, 3.0f, -6.4f, 2.6f, 0, 0.13f, 5.5f, 3.6f, 900, 0.5f, 26, 4.8f, 0.3f, 0.6f, 1.2f, 1.15f, 1.1f, 0.3f, 3.6f, 1.2f, ikh, bowLoud },
        { "Yatga", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, 0, 3500, 0.7f, 46, 5.2f, 0.6f, 0, 1.2f, 1, 1, 0.5f, 0, 0, {}, {} },
        { "Limbe", K_FLUTE, WINDS, O_STEPPE, 127, 1.0f, -10.5f, 3.6f, -2.5f, 0, 2.5f, 1.6f, 4600, 0.6f, 36, 5.0f, 0.5f, 4.0f, 0.7f, 0.7f, 1.4f, 0.6f, 2.6f, 0, lim, dizLoud },
        { "Ever buree", K_REED, WINDS, O_REED, 76, 5.0f, -6.5f, 3.4f, -3.0f, 0, 2.5f, 0.5f, 1500, 0.7f, 28, 5.0f, 0.4f, 1.5f, 1.0f, 0.9f, 1.4f, 0.5f, 2.0f, 0.8f, eve, eveLoud },
        { "Throat singers", K_VOICE, WINDS, O_VOICE, 64, 6.5f, -7.5f, 1.6f, 0, 0, 2.5f, 0.55f, 1700, 0.5f, 12, 5.0f, 0.4f, 0.8f, 1.5f, 1.3f, 1.8f, 0.5f, 5.5f, 0.8f, thr, thrLoud },
        { "Long song", K_VOICE, WINDS, O_VOICE, 84, 5.0f, -7.8f, 2.6f, 0, 0, 2.0f, 0.5f, 2600, 0.5f, 140, 5.1f, 0.4f, 3.2f, 1.0f, 1.1f, 2.0f, 0.8f, 5.0f, 0.8f, lon, thrLoud },
    } };
    return d;
}

inline const Def& def (int id) { return defs()[(size_t) id]; }
inline bool plucked (int id) { return def (id).kind == K_PLUCKED; }

// ---------------------------------------------------------------- response tables
constexpr int kBinsPerOct = 48, kBins = 10 * kBinsPerOct, kVariants = 6;   // from 20 Hz
struct Tables
{
    float resp[kInstruments][kVariants][kBins + 2], loud[kInstruments][kBins + 2];
    static float at (const std::vector<Pt>& c, float hz)
    {
        if (c.empty()) return 0.0f;
        if (hz <= c.front().hz) return c.front().db;
        for (size_t i = 1; i < c.size(); ++i)
            if (hz <= c[i].hz)
            {
                const float u = std::log (hz / c[i - 1].hz) / std::log (c[i].hz / c[i - 1].hz);
                return lerpf (c[i - 1].db, c[i].db, smoothstep (u) * 0.5f + u * 0.5f);
            }
        return c.back().db;
    }
    Tables()
    {
        for (int id = 0; id < kInstruments; ++id)
        {
            const Def& d = def (id);
            for (int b = 0; b < kBins + 2; ++b) loud[id][b] = d.loud.empty() ? 0.0f : at (d.loud, 20.0f * std::pow (2.0f, (float) b / kBinsPerOct));
            for (int v = 0; v < kVariants; ++v)
            {
                // narrow resonances, about seven to the octave, each player's a little different
                float hz[80], g[80], q[80]; int n = 0;
                for (float f = 90.0f; f < 13000.0f && n < 80; ++n)
                {
                    const uint32_t common = hash32 ((uint32_t) (id * 977 + n * 131)), own = hash32 ((uint32_t) (id * 977 + n * 131 + v * 7717) + 0xA5u);
                    hz[n] = f * (1.0f + 0.05f * (hashUnit (common) - 0.5f) + 0.06f * (hashUnit (own + 1) - 0.5f));
                    g[n] = d.ripple * (0.9f * (hashUnit (common + 2) * 2.0f - 1.0f) + 0.8f * (hashUnit (own + 3) * 2.0f - 1.0f));
                    q[n] = 9.0f + 16.0f * hashUnit (common + 4);
                    f *= 1.105f;
                }
                for (int b = 0; b < kBins + 2; ++b)
                {
                    const float f = 20.0f * std::pow (2.0f, (float) b / kBinsPerOct);
                    float db = at (d.curve, f);
                    if (d.ripple > 0.0f)
                        for (int i = 0; i < n; ++i) { const float x = q[i] * (f / hz[i] - hz[i] / f); if (std::fabs (x) < 12.0f) db += g[i] / (1.0f + x * x); }
                    resp[id][v][b] = db;
                }
            }
        }
    }
};
inline const Tables& tables() { static const Tables t; return t; }
inline float look (const float* t, float pos)
{
    const float x = clampf (pos, 0.0f, (float) kBins);
    const int i = (int) x;
    return t[i] + (x - (float) i) * (t[i + 1] - t[i]);
}

// What a player's spectrum depends on besides SpecIn
struct Player
{
    int variant = 0;        // which instrument of its kind
    float shift = 0.0f;     // its size, in table bins
    float jitter = 0.0f;    // momentary change of colour, dB per octave
    float focusHz = 0.0f, focus = 0.0f;   // throat singing: the lifted overtone and how far it is lifted, 0..1
};

// The size of the body follows the register within a family: a low erhu note is played on a zhonghu.
inline float bodyShift (int id, float f0)
{
    float oct = 0.0f;
    if (id == GAOHU) oct = 0.27f;
    else if (id == ZHONGHU) oct = -0.38f;
    if (id == GAOHU || id == ERHU) oct += clampf (std::log2 (f0 / 293.7f), -1.0f, 0.0f) * 0.38f;
    if (id == GEHU || id == IKH) oct += clampf (std::log2 (f0 / 65.4f), -1.0f, 0.0f) * 0.4f;
    if (id == MORIN) oct += clampf (std::log2 (f0 / 174.6f), -1.0f, 0.0f) * 0.35f + clampf (std::log2 (f0 / 700.0f), 0.0f, 1.0f) * 0.25f;
    if (id == DIZI) oct += clampf (std::log2 (f0 / 1200.0f), 0.0f, 1.0f) * 0.12f;
    return oct * kBinsPerOct;
}

// Spectrum of one player, normalised to unit power. bodyAmt scales the response (0.5: as measured).
inline void spectrum (int id, const SpecIn& in, const Player& pl, float bodyAmt, SpecOut& o)
{
    const auto& L = logTable();
    const auto& T = tables();
    const Def& d = def (id);
    const float nyq = 0.45f * in.sr;
    int K = (int) std::floor (nyq / std::max (in.f0, 1.0f));
    K = std::max (1, std::min (K, std::min (in.kCap >= 40 ? kMaxPartials : in.kCap, kMaxPartials)));
    const float A = in.techAmt;
    o.K = K; o.levelDb = d.levelDb; o.noise = d.noise; o.vibScale = 1.0f; o.noiseHz = d.noiseHz; o.noiseQ = d.noiseQ;

    float tilt = d.tilt - d.soft * (1.0f - in.dyn) + 2.4f * in.colour + 3.0f * in.bite + pl.jitter;   // dB per octave
    float even = d.even, beta = d.beta, combDepth = 0.55f, tasto = 0.0f, pont = 0.0f, lp = 1000.0f;
    bool pure = false, pizz = false, wood = false;
    if (d.kind == K_BOWED)
    {
        tasto = clamp01 ((0.5f - in.pos) * 2.0f); pont = clamp01 ((in.pos - 0.5f) * 2.0f);
        o.noise *= 1.0f + 1.4f * pont;
        switch (in.tech)
        {
            case tech::S_FLAUTANDO: tasto = std::max (tasto, 0.85f * A); tilt -= 3.0f * A; o.noise *= 1.0f + 0.7f * A; o.levelDb -= 5.0f * A; o.vibScale = 1.0f - 0.4f * A; break;
            case tech::S_COLLEGNO:  wood = true; o.noise *= 1.0f - 0.7f * A; o.levelDb -= 3.0f * A; o.vibScale = 1.0f - 0.9f * A; break;
            case tech::S_TREMOLO:   o.noise *= 1.0f + 0.25f * A; break;
            case tech::S_HARMONICS: pure = true; o.noise *= 1.0f - 0.5f * A; o.levelDb -= 4.0f * A; o.vibScale = 1.0f - 0.75f * A; break;
            case tech::S_PIZZ:      pizz = true; o.noise *= 1.0f - 0.9f * A; o.vibScale = 1.0f - 0.6f * A; break;
            default: break;
        }
        if (in.sordino > 0.0f) { tilt -= 2.6f * in.sordino; o.levelDb -= 3.5f * in.sordino; o.noise *= 1.0f - 0.3f * in.sordino; }
        if (tasto > 0.0f) lp = lerpf (60.0f, 3.2f, std::pow (tasto, 0.7f));
        beta = lerpf (beta, 0.045f, pont);
        combDepth += 0.25f * pont;
    }
    else
    {
        tilt += (in.pos - 0.5f) * 5.0f;
        switch (in.tech)
        {
            case tech::W_FLUTTER: o.noise *= 1.0f + 0.35f * A; break;
            case tech::W_BREATHY: tilt -= 4.0f * A; o.noise *= 1.0f + 2.2f * A; o.levelDb -= 4.0f * A; o.vibScale = 1.0f - 0.4f * A; break;
            case tech::W_GROWL:   tilt += 1.5f * A; o.noise *= 1.0f + 0.3f * A; break;
            default: break;
        }
    }
    const float respScale = 0.6f + 0.8f * bodyAmt;
    const float base = std::log2 (std::max (in.f0, 1.0f) / 20.0f) * kBinsPerOct - pl.shift - bodyShift (id, in.f0);
    const float* resp = T.resp[id][pl.variant % kVariants]; const float* loud = T.loud[id];
    const float loudAmt = in.dyn - 0.5f + 0.5f * in.bite;
    const float cb = 2.0f * std::cos (kPi * beta);
    float sm2 = 0.0f, sm1 = std::sin (kPi * beta);
    const float lpInv = tasto > 0.0f ? 1.0f / lp : 0.0f;
    const float tau0 = clampf (0.7f * std::pow (220.0f / in.f0, 0.4f), 0.12f, 1.6f);
    const float focusW = clamp01 (pl.focus);
    float sumsq = 0.0f;
    for (int k = 1; k <= K; ++k)
    {
        const float pos = base + L.log2k[k] * kBinsPerOct;
        float db = tilt * L.log2k[k] + look (resp, pos) * respScale + look (loud, pos) * loudAmt;
        if ((k & 1) == 0 && k <= 12) db += even * (1.0f - k / 14.0f);
        if (focusW > 0.0f)
        {   // the merged formants: one harmonic stands out, everything above and beside it is held back
            const float x = (k * in.f0 - pl.focusHz) / in.f0;
            db += focusW * (37.0f * fastExp (-x * x * 2.3f) - (k * in.f0 > 700.0f ? 9.0f : 5.0f));
        }
        if (pizz) db -= in.pizzT * 8.7f * 0.25f * A * (float) k / tau0;
        float a = fastExp2 (db * 0.1660964f);
        if (beta > 0.0f)
        {
            const float sv = k == 1 ? sm1 : cb * sm1 - sm2;
            if (k > 1) { sm2 = sm1; sm1 = sv; }
            a *= (1.0f - combDepth) + combDepth * std::sqrt (std::fabs (sv));
        }
        if (tasto > 0.0f) { const float r = k * lpInv; a /= 1.0f + r * r; }
        if (pont > 0.0f) a *= (1.0f + 2.2f * pont * L.pontRise[k]) * (k == 1 ? 1.0f - 0.7f * pont : k == 2 ? 1.0f - 0.3f * pont : 1.0f);
        if (wood) a *= (1.0f - 0.55f * A) + 0.55f * A * (k == 1 ? 0.5f : k <= 6 ? 1.3f : 0.7f);
        if (pure && k > 1) a *= (1.0f - 0.97f * A) + A * (k == 2 ? 0.12f : k == 3 ? 0.05f : 0.01f);
        const float edge = (nyq - k * in.f0) / (0.06f * in.sr);
        if (edge < 1.0f) a *= clamp01 (edge);
        o.a[k - 1] = a; sumsq += a * a;
    }
    const float norm = 1.0f / std::sqrt (std::max (sumsq, 1.0e-12f));
    for (int k = 0; k < K; ++k) o.a[k] *= norm;
    for (int k = K; k < kMaxPartials; ++k) o.a[k] = 0.0f;
}

// Between two instruments: every harmonic moves on a straight line in decibels, so the resonances of
// one turn into those of the other instead of the two sounds overlapping.
inline void morphSpectra (const SpecOut& a, const SpecOut& b, float x, SpecOut& o)
{
    const int K = std::max (a.K, b.K);
    float sumsq = 0.0f;
    for (int k = 0; k < K; ++k)
    {
        const float la = fastLog2 (std::max (k < a.K ? a.a[k] : 0.0f, 3.0e-5f)), lb = fastLog2 (std::max (k < b.K ? b.a[k] : 0.0f, 3.0e-5f));
        const float v = fastExp2 (lerpf (la, lb, x));
        o.a[k] = v; sumsq += v * v;
    }
    const float norm = 1.0f / std::sqrt (std::max (sumsq, 1.0e-12f));
    for (int k = 0; k < K; ++k) o.a[k] *= norm;
    for (int k = K; k < kMaxPartials; ++k) o.a[k] = 0.0f;
    o.K = K;
    o.levelDb = lerpf (a.levelDb, b.levelDb, x); o.noise = lerpf (a.noise, b.noise, x); o.vibScale = lerpf (a.vibScale, b.vibScale, x);
    o.noiseHz = a.noiseHz * std::pow (b.noiseHz / a.noiseHz, x); o.noiseQ = lerpf (a.noiseQ, b.noiseQ, x);
}

// ---------------------------------------------------------------- throat singing: which overtone a key picks
// The harmonic of the drone (5th to 16th) closest to the key. The tune keeps its shape: the distance in
// octaves between the keys and the overtones stays what it was (shift), as long as the range allows.
inline int overtoneFor (float droneHz, float keyHz, int& shift, bool fresh)
{
    int best = 8, bestOct = 0; float bestD = 1.0e9f;
    for (int h = 5; h <= 16; ++h)
    {
        const float c = std::log2 (droneHz * (float) h / keyHz);
        const int oct = (int) std::round (c);
        float d = std::fabs (c - (float) oct) + (h > 13 || h < 6 ? 0.03f : 0.0f);
        // the first note of a tune starts in the middle of the range, so it can go both ways
        d += fresh ? 0.03f * std::fabs (std::log2 ((float) h / 8.5f)) : 0.3f * (float) std::abs (oct - shift);
        if (d < bestD) { bestD = d; best = h; bestOct = oct; }
    }
    if (! fresh && bestD > 0.2f) return overtoneFor (droneHz, keyHz, shift, true);   // out of reach that way: start over
    if (fresh) shift = bestOct;
    return best;
}
} // namespace sk::world
