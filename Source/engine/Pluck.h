// syntkiestra: plucked strings, as a physical model (digital waveguide).
//
// One string is two loops, for its two directions of vibration: the one that drives the body fades
// fast, the other slowly and a hair out of tune, which gives the quick bloom and long, slightly
// moving tail of a real pluck. Each loop has
//  - a delay line for the travelling wave, read with third-order interpolation so bends stay smooth;
//  - a loss filter fitted to two measured decay times, one at the fundamental and one at 4 kHz;
//  - four allpass filters that stretch the upper partials the way a stiff string does.
// Sitar and tanpura have a wide, gently curved bridge. The string lies down on it a little further with
// every swing, so its length changes with its own motion. That is modelled as a delay that depends on
// the string's displacement: it keeps moving energy from the low harmonics up into the high ones, which
// is the buzzing, slowly opening sound called jawari.
//
// The nail lifts the string and lets go: the force on the bridge is then a pulse as wide as the
// distance from the plucking point to the bridge, which is what is written into the loops, together
// with a short scrape of the nail. The body is on the section bus (modes below).
#pragma once
#include "World.h"
#include "HarpData.h"
#include "PianoData.h"
#include <cstring>

namespace sk::pluck
{
struct Def
{
    float t60, t60Pitch;     // decay at 220 Hz in seconds, and how much shorter it gets per octave up
    float t60Hf;             // decay near 4 kHz
    float stiff;             // inharmonicity at 220 Hz
    float beta;              // plucking point, as a part of the string
    float softMs, hardMs;    // how round the pluck is, pp and ff
    float nail;              // scrape of the nail
    float bloom;             // how much faster the first direction fades
    float second;            // level of the slow one
    float moveCents;         // detuning between the two
    float level;             // dB
    float ring;              // how long it keeps ringing after the key is released (1: until it fades)
    float rollHz;            // speed of the roll
    float jaw;               // how far the string buzzes along its bridge
    float softPitch;         // how much rounder the pluck gets per octave up (fingertips on short strings)
    float measured = 0.0f;   // 1: a measured harp's strings, with its ringing times. Then softMs and hardMs only say how much brighter or darker than the real one
    // struck strings (nobody's own, so not saved with a taught one)
    float piano = 0.0f;      // 1: a measured upright piano's strings
    float struck = 0.0f;     // 1: a light hammer near the end of the string. softMs and hardMs are how long it touches
    float felt = 0.0f;       // a strip of felt between hammer and string: dB per octave it takes away above 450 Hz
    float thump = 1.0f, thumpHz = 320.0f, thumpMs = 7.0f;   // the knock on the wood
    float action = 0.0f;     // the sound of the key coming back
};
constexpr int kOwnFields = 16;   // how many of these a taught string has

// measured strings, harp and piano: strength of the first partials just after the pluck or the stroke, and how long they ring
constexpr int kPlucked = 96;
static_assert (harpdata::kReg == 10 && harpdata::kDyn == 3 && harpdata::kKnots == 16 && harpdata::kBody == 100);
struct Measured
{
    float db[harpdata::kReg][harpdata::kDyn][kPlucked]; const int16_t* board; const float *ring, *ringTop, *bloom, *stiff; float t60;
    Measured (const int16_t (&grid)[harpdata::kReg][harpdata::kDyn][harpdata::kKnots], const int16_t* b, const float* r, const float* top, const float* bl, const float* st, float t) : board (b), ring (r), ringTop (top), bloom (bl), stiff (st), t60 (t)
    {
        static const float knot[harpdata::kKnots] = { 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 16, 20, 26, 34, 44, 64 };
        for (int g = 0; g < harpdata::kReg; ++g) for (int d = 0; d < harpdata::kDyn; ++d) for (int k = 0; k < kPlucked; ++k)
        {
            const float h = (float) (k + 1); int j = 0; while (j < harpdata::kKnots - 2 && h > knot[j + 1]) ++j;
            db[g][d][k] = 0.1f * lerpf ((float) grid[g][d][j], (float) grid[g][d][j + 1], std::log2 (h / knot[j]) / std::log2 (knot[j + 1] / knot[j]));   // (goes on falling above the last)
        }
    }
    static float place (float hz) { return clampf ((69.0f + 12.0f * std::log2 (hz / 440.0f) - harpdata::kLo) / (harpdata::kHi - harpdata::kLo), 0.0f, 1.0f) * (float) (harpdata::kReg - 1); }
    static float along (const float* t, float hz) { const float x = place (hz); const int i = std::min (harpdata::kReg - 2, (int) x); return t[i] * std::pow (t[i + 1] / t[i], x - (float) i); }
};
inline const Measured& harp()  { static const Measured h (harpdata::kGrid, harpdata::kBoard, harpdata::kRing, harpdata::kRingTop, nullptr, nullptr, 6.4f); return h; }
inline const Measured& piano() { static const Measured h (pianodata::kGrid, pianodata::kBoard, pianodata::kRing, pianodata::kRingTop, pianodata::kBloom, pianodata::kStiff, 6.0f); return h; }
// your own instruments, with their strings and bodies (world::Bank holds the rest)
struct Bank : world::Bank { Def string[world::kOwn]; Mode body[world::kOwn][kBodyModes]; uint64_t key[world::kOwn] {}; };
inline const Bank* ownBank() { return static_cast<const Bank*> (world::bank); }

inline const Def& def (int id)
{
    if (world::ownOf (id) != nullptr) return ownBank()->string[id - world::OWN1];
    static const Def d[] = {
        // pipa: wood, frets, plucked with nails close to the bridge
        { 3.0f, 0.55f, 0.50f, 1.3e-4f, 0.11f, 0.30f, 0.055f, 0.60f, 3.2f, 0.30f, 0.9f, 0.0f, 0.12f, 12.5f, 0 },
        // guzheng: long steel strings over a big box, measured 5 s at 150 Hz, 1 s at 2 kHz
        { 5.2f, 0.62f, 0.75f, 9.0e-5f, 0.145f, 0.32f, 0.06f, 0.46f, 4.4f, 0.38f, 0.7f, -1.0f, 0.85f, 11.0f, 0 },
        // ruan: round body, steel strings and a plectrum. Learned from 30 notes out of recorded music
        { 5.2f, 0.35f, 0.80f, 2.4e-5f, 0.16f, 0.12f, 0.04f, 0.28f, 1.9f, 0.40f, 0.8f, -4.2f, 0.25f, 12.5f, 0 },
        // yatga: gut and nylon as well as steel, played with the fingertips as well as nails
        { 4.2f, 0.6f, 0.44f, 7.0e-5f, 0.17f, 0.55f, 0.13f, 0.26f, 2.8f, 0.34f, 0.8f, -1.0f, 0.75f, 9.5f, 0 },
        // kantele: long, thin strings straight on the soundboard, plucked with the fingertips. Measured on a
        // concert kantele: it rings for more than ten seconds, and nearly only the first partials last
        { 18.0f, 0.42f, 3.2f, 7.5e-5f, 0.23f, 0.75f, 0.26f, 0.12f, 2.0f, 0.45f, 0.5f, -3.0f, 1.0f, 9.0f, 0 },
        // sitar: thin steel, a wire plectrum near a wide bridge
        { 6.5f, 0.45f, 6.5f, 1.5e-5f, 0.09f, 0.22f, 0.05f, 0.36f, 1.25f, 0.40f, 0.6f, 0.0f, 0.55f, 10.0f, 0.6f },
        // sarod: steel over a metal fingerboard and a skin, struck with a piece of coconut shell
        { 2.6f, 0.5f, 0.95f, 3.0e-5f, 0.10f, 0.19f, 0.045f, 0.55f, 3.0f, 0.34f, 0.7f, 0.0f, 0.3f, 11.0f, 0.06f },
        // tanpura: open strings plucked in the middle with the flesh of the finger, a thread under each on the bridge
        { 11.0f, 0.35f, 8.0f, 1.0e-5f, 0.38f, 1.2f, 0.5f, 0.03f, 1.2f, 0.5f, 0.4f, 5.0f, 1.0f, 2.0f, 1.2f },
        // oud: pairs of gut and wound strings, no frets. Measured: 2.7 s at 130 Hz, 0.8 s at 4 kHz
        { 2.7f, 0.5f, 1.0f, 6.0e-5f, 0.135f, 0.32f, 0.08f, 0.30f, 2.1f, 0.62f, 2.6f, 2.5f, 0.2f, 12.0f, 0 },
        // qanun: three strings to every note over a skin, picks on both index fingers
        { 3.2f, 0.62f, 0.95f, 7.0e-5f, 0.10f, 0.30f, 0.07f, 0.50f, 2.2f, 0.72f, 2.0f, -2.5f, 0.5f, 12.5f, 0 },
        // wire-strung harp: brass wire and fingernails, rings until it is stopped
        { 9.0f, 0.5f, 3.2f, 4.0e-5f, 0.28f, 0.32f, 0.08f, 0.26f, 1.8f, 0.45f, 0.6f, -2.0f, 1.0f, 9.0f, 0 },
        // harp: gut and nylon, wire in the bass, plucked near the middle with the fingertips. Tone and ringing measured on a concert harp, note by note
        { 6.4f, 0.8f, 0.90f, 1.6e-4f, 0.30f, 0.90f, 0.32f, 0.05f, 1.9f, 0.42f, 0.6f, 0.0f, 0.9f, 9.0f, 0, 0, 1.0f },
        // bouzouki: four pairs of steel strings and a plectrum
        { 5.0f, 0.55f, 2.0f, 3.0e-5f, 0.15f, 0.26f, 0.07f, 0.34f, 2.2f, 0.75f, 3.0f, -1.0f, 0.22f, 12.0f, 0 },
        // tenor banjo: steel over a tight skin. Measured on a five-string: 2.2 s, and as long at 2 kHz as at 200 Hz
        { 3.3f, 0.65f, 1.9f, 3.5e-5f, 0.10f, 0.20f, 0.055f, 0.50f, 2.0f, 0.36f, 0.7f, 0.0f, 0.15f, 13.0f, 0 },
        // gayageum: twisted silk, plucked and flicked with the flesh of the fingers. Measured: 4 s at 120 Hz, under half a second at 4 kHz
        { 3.2f, 0.6f, 0.42f, 6.0e-5f, 0.16f, 0.95f, 0.26f, 0.10f, 2.6f, 0.38f, 0.7f, 3.0f, 0.7f, 8.5f, 0, 1.1f },
        // geomungo: heavy silk struck downwards with a bamboo rod, half string and half knock
        { 2.4f, 0.5f, 0.34f, 8.0e-5f, 0.09f, 0.55f, 0.14f, 0.95f, 2.8f, 0.36f, 0.8f, 3.5f, 0.35f, 8.0f, 0.04f },
        // psaltery: thin metal strings straight on a box. Measured: 6 s at 470 Hz, 3 s at 4 kHz
        { 8.0f, 0.35f, 3.3f, 2.5e-5f, 0.075f, 0.10f, 0.03f, 0.45f, 2.0f, 0.42f, 0.7f, -2.0f, 1.0f, 10.0f, 0 },
        // lute: pairs of gut strings over tied frets, fingertips
        { 2.9f, 0.5f, 0.85f, 5.0e-5f, 0.17f, 0.52f, 0.16f, 0.14f, 2.2f, 0.62f, 1.8f, 1.0f, 0.22f, 11.0f, 0 },
        // bray harp: a gothic harp whose wooden pins touch the strings and make them buzz
        { 4.2f, 0.6f, 2.4f, 6.0e-5f, 0.32f, 0.62f, 0.20f, 0.05f, 1.8f, 0.42f, 0.6f, 1.0f, 0.75f, 9.0f, 0.75f },
        // upright piano: two of them measured, soft to loud. The knock of the hammer lies between 180 and 800 Hz
        { 6.0f, 0.2f, 0.80f, 3.0e-4f, 0.12f, 0.48f, 0.30f, 0.0f, 2.4f, 0.30f, 0.7f, 4.5f, 0.02f, 9.0f, 0, 0, 0, 1.0f, 0, 0.0f, 1.9f, 700.0f, 55.0f, 0.03f },
        // the same piano with a strip of felt in front of the strings, listened to from inside
        { 5.4f, 0.2f, 0.70f, 3.0e-4f, 0.12f, 1.25f, 0.45f, 0.0f, 2.4f, 0.34f, 1.0f, 6.0f, 0.05f, 8.0f, 0, 0, 0, 1.0f, 0, 5.0f, 3.0f, 520.0f, 60.0f, 0.13f },
        // cimbalom: three to five strings to a note, struck an eighth from the end by a light stick wound with cotton
        { 7.0f, 0.55f, 2.2f, 5.0e-5f, 0.115f, 1.50f, 0.42f, 0.045f, 1.9f, 0.70f, 2.2f, -3.5f, 0.30f, 11.5f, 0, 0, 0, 0, 1.0f, 0, 0.9f, 900.0f, 14.0f, 0 },
        // guqin: seven long wound strings over a lacquered board, plucked near the bridge with nail and flesh. Learned from 40 single notes (GuqinSonGest)
        { 6.6f, 0.75f, 0.34f, 5.0e-5f, 0.12f, 0.20f, 0.055f, 0.8f, 4.0f, 0.27f, 0.6f, 1.0f, 0.85f, 8.0f, 0, 0, 0, 0, 0, 0, 1.7f, 190.0f, 9.0f, 0 } };
    switch (id)
    {
        case world::PIPA: return d[0];    case world::GUZHENG: return d[1]; case world::RUAN: return d[2];
        case world::KANTELE: return d[4]; case world::SITAR: return d[5];   case world::SAROD: return d[6];
        case world::TANPURA: return d[7]; case world::OUD: return d[8];     case world::QANUN: return d[9];
        case world::WIREHARP: return d[10]; case world::HARP: return d[11];     case world::BOUZOUKI: return d[12];
        case world::BANJO: return d[13];    case world::GAYAGEUM: return d[14]; case world::GEOMUNGO: return d[15];
        case world::PSALTERY: return d[16]; case world::LUTE: return d[17];     case world::BRAYHARP: return d[18];
        case world::UPRIGHT: return d[19];  case world::FELTPIANO: return d[20]; case world::CIMBALOM: return d[21];
        case world::GUQIN: return d[22];
        default: return d[3];
    }
}
// Bodies, for the section bus
inline const Mode* body (int id)
{
    if (world::ownOf (id) != nullptr) return ownBank()->body[id - world::OWN1];
    static const Mode pipa[kBodyModes] = { { 170, -5, 1.5f }, { 440, 5, 5 }, { 590, 4, 7 }, { 660, 5, 7 }, { 880, 6, 6 }, { 1250, -6, 3 }, { 1700, 2, 5 }, { 2400, -2, 3 }, { 3400, 3, 2.5f }, { 8000, 3, 0.7f } };
    static const Mode zheng[kBodyModes] = { { 95, -7, 1.3f }, { 185, 3, 4 }, { 300, 2, 6 }, { 440, 3, 6 }, { 620, 1, 5 }, { 800, 2, 6 }, { 1500, -6, 1.0f }, { 2500, 2, 1.6f }, { 5200, 3, 1.0f }, { 9500, 8, 0.7f } };
    static const Mode ruan[kBodyModes] = { { 95, -12, 2 }, { 165, -2, 3 }, { 270, -2, 4 }, { 538, 3, 2.5f }, { 753, -6, 3.1f }, { 1086, 6, 3.5f }, { 1643, -4, 3.1f }, { 2427, 9, 4 }, { 3500, 6, 1.6f }, { 9110, -8, 1.5f } };
    static const Mode yat[kBodyModes] = { { 90, -5, 1.4f }, { 170, 4, 4 }, { 270, 4, 6 }, { 410, 4, 6 }, { 640, 2, 5 }, { 860, 1, 6 }, { 1500, -8, 1.0f }, { 2600, -6, 1.5f }, { 5000, -1, 1.0f }, { 9000, 3, 0.7f } };
    static const Mode kan[kBodyModes] = { { 95, 0, 2 }, { 165, 4, 4 }, { 260, 3, 5 }, { 390, 3, 6 }, { 540, 1, 6 }, { 820, 0, 5 }, { 1250, -4, 3 }, { 2100, -5, 1.5f }, { 4200, -4, 1.0f }, { 9000, -2, 0.7f } };
    static const Mode sit[kBodyModes] = { { 95, -4, 1.4f }, { 180, 2, 4 }, { 270, 3, 5 }, { 410, 2, 6 }, { 620, 3, 6 }, { 950, 3, 4 }, { 1500, 3, 2.5f }, { 2300, 3, 2 }, { 3700, 2, 1.4f }, { 9000, -2, 0.7f } };
    static const Mode sar[kBodyModes] = { { 90, -8, 1.3f }, { 185, 2, 3 }, { 300, 6, 5 }, { 430, 5, 5 }, { 640, 4, 5 }, { 920, 2, 5 }, { 1350, 2, 3 }, { 2200, -1, 2 }, { 3800, 0, 1.3f }, { 9000, -2, 0.7f } };
    static const Mode tan[kBodyModes] = { { 90, -11, 0.6f }, { 190, -7, 0.9f }, { 300, -4, 2 }, { 420, 2, 5 }, { 560, 2, 5 }, { 790, 8, 1.8f }, { 1250, 3, 1.6f }, { 2000, 0, 1.6f }, { 3400, -2, 1.2f }, { 8000, -6, 0.7f } };
    static const Mode oud[kBodyModes] = { { 98, 2, 4 }, { 180, 5, 6 }, { 255, 3, 6 }, { 370, 4, 6 }, { 510, 2, 6 }, { 760, 3, 4 }, { 1150, -2, 3 }, { 1900, -5, 1.8f }, { 3400, -5, 1.3f }, { 8000, -5, 0.7f } };
    static const Mode qan[kBodyModes] = { { 110, -6, 1.4f }, { 235, 3, 4 }, { 360, 4, 5 }, { 520, 5, 6 }, { 720, 4, 5 }, { 1050, 3, 5 }, { 1600, 1, 3 }, { 2600, 1, 2 }, { 4300, 2, 1.2f }, { 9000, 1, 0.7f } };
    static const Mode wih[kBodyModes] = { { 90, -3, 1.6f }, { 170, 2, 4 }, { 250, 3, 5 }, { 380, 3, 6 }, { 560, 2, 6 }, { 850, 2, 5 }, { 1300, 0, 3 }, { 2200, 0, 1.8f }, { 4200, 1, 1.0f }, { 9000, 1, 0.7f } };
    static const Mode hrp[kBodyModes] = { { 85, -2, 1.8f }, { 160, 3, 4 }, { 245, 4, 5 }, { 360, 2, 6 }, { 520, 3, 5 }, { 800, 1, 5 }, { 1200, 0, 3 }, { 2000, -3, 1.6f }, { 4000, -4, 1.0f }, { 9000, -4, 0.7f } };
    static const Mode bou[kBodyModes] = { { 105, -1, 2.5f }, { 195, 5, 6 }, { 300, 2, 5 }, { 420, 4, 6 }, { 600, 2, 6 }, { 900, 1, 5 }, { 1500, -1, 2.5f }, { 2600, 1, 1.6f }, { 4500, 1, 1.0f }, { 9000, 0, 0.7f } };
    static const Mode ban[kBodyModes] = { { 110, -9, 1.2f }, { 230, -2, 3 }, { 330, 4, 3 }, { 520, 5, 3 }, { 760, 5, 3 }, { 1100, 4, 2.5f }, { 1700, 3, 2 }, { 2700, 3, 1.6f }, { 3700, 4, 2 }, { 9000, -4, 0.7f } };
    static const Mode gay[kBodyModes] = { { 95, 0, 2 }, { 165, 4, 4 }, { 250, 3, 5 }, { 370, 4, 6 }, { 540, 3, 5 }, { 820, 4, 4 }, { 1200, 5, 2.5f }, { 2000, 0, 1.6f }, { 3600, -4, 1.2f }, { 8000, -7, 0.7f } };
    static const Mode geo[kBodyModes] = { { 80, 1, 2 }, { 140, 4, 4 }, { 215, 4, 4 }, { 320, 3, 5 }, { 480, 4, 4 }, { 720, 2, 4 }, { 1100, 2, 2.5f }, { 1900, 1, 1.6f }, { 3400, -2, 1.2f }, { 8000, -6, 0.7f } };
    static const Mode psa[kBodyModes] = { { 130, -7, 1.3f }, { 260, 0, 4 }, { 410, 3, 6 }, { 580, 3, 6 }, { 800, 3, 5 }, { 1150, 4, 4 }, { 1700, 3, 3 }, { 2800, 2, 1.6f }, { 5000, 2, 1.0f }, { 9500, 1, 0.7f } };
    static const Mode lut[kBodyModes] = { { 120, 1, 3 }, { 205, 4, 6 }, { 290, 3, 6 }, { 400, 4, 6 }, { 560, 3, 6 }, { 820, 1, 5 }, { 1300, -1, 3 }, { 2100, -3, 1.8f }, { 3700, -3, 1.2f }, { 8000, -5, 0.7f } };
    static const Mode bry[kBodyModes] = { { 100, -3, 1.6f }, { 190, 2, 4 }, { 290, 3, 5 }, { 430, 3, 6 }, { 640, 3, 5 }, { 980, 3, 4 }, { 1600, 3, 2.5f }, { 2700, 2, 1.8f }, { 4300, 0, 1.2f }, { 9000, -4, 0.7f } };
    static const Mode upr[kBodyModes] = { { 82, -1, 2.0f }, { 140, 3, 4 }, { 215, 3, 5 }, { 330, 2, 6 }, { 480, 2, 5 }, { 760, 1, 4 }, { 1200, 0, 2.5f }, { 2100, -1, 1.6f }, { 3800, -3, 1.0f }, { 9000, -6, 0.7f } };   // (the rest is in PianoData.h)
    static const Mode cim[kBodyModes] = { { 90, -8, 1.2f }, { 189, 3, 4 }, { 270, 5, 4 }, { 380, 3, 5 }, { 488, 4, 5 }, { 700, 3, 4 }, { 1037, 4, 3 }, { 1800, 3, 2 }, { 3000, 1, 1.4f }, { 9000, -4, 0.7f } };   // modes of a hammered dulcimer (BYU, 2011)
    static const Mode qin[kBodyModes] = { { 90, -6, 1.4f }, { 185, -2, 2 }, { 270, 1, 3 }, { 390, 3, 2.5f }, { 540, 2, 4 }, { 820, -1, 3 }, { 1300, 0, 3 }, { 2200, 0, 1.6f }, { 4500, 3, 1.0f }, { 9000, 4, 0.7f } };
    switch (id)
    {
        case world::PIPA: return pipa;   case world::GUZHENG: return zheng; case world::RUAN: return ruan;
        case world::KANTELE: return kan; case world::SITAR: return sit;     case world::SAROD: return sar;
        case world::TANPURA: return tan; case world::OUD: return oud;       case world::QANUN: return qan;
        case world::WIREHARP: return wih; case world::HARP: return hrp;     case world::BOUZOUKI: return bou;
        case world::BANJO: return ban;    case world::GAYAGEUM: return gay; case world::GEOMUNGO: return geo;
        case world::PSALTERY: return psa; case world::LUTE: return lut;     case world::BRAYHARP: return bry;
        case world::UPRIGHT: case world::FELTPIANO: return upr; case world::CIMBALOM: return cim; case world::GUQIN: return qin;
        default: return yat;
    }
}

constexpr int kStages = 4;

struct Loop
{
    std::vector<float> buf; int mask = 0, w = 0;
    float g = 0.0f, a = 0.0f, lp = 0.0f, c = 0.0f, apx[kStages] {}, apy[kStages] {};
    float D = 100.0f, dD = 0.0f, fixed = 0.0f;   // delay length, its change per sample, delay of the filters
    void prepare (int size) { int n = 1; while (n < size) n <<= 1; buf.assign ((size_t) n, 0.0f); mask = n - 1; w = 0; }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); lp = contact = contactMean = 0.0f; for (int i = 0; i < kStages; ++i) apx[i] = apy[i] = 0.0f; }

    static float apDelay (float c, float w0) { return 1.0f - 2.0f / w0 * std::atan2 (c * std::sin (w0), 1.0f + c * std::cos (w0)); }
    static float lpDelay (float a, float w0) { return std::atan2 (a * std::sin (w0), 1.0f - a * std::cos (w0)) / w0; }

    float lossDb (float w) const { return std::min (12.0f, -20.0f * std::log10 (std::max (1.0e-4f, g * (1.0f - a) / std::sqrt (std::max (1.0e-9f, 1.0f - 2.0f * a * std::cos (w) + a * a))))); }   // each time round
    // decay times at the fundamental and at fh, stiffness B
    void design (float f0, float t0, float th, float fh, float B, float sr)
    {
        const float w0 = kTwoPi * f0 / sr;
        fh = std::min (std::max (fh, 3.0f * f0), 0.4f * sr);
        const float wh = kTwoPi * fh / sr;
        const float G0 = std::pow (10.0f, -3.0f / (std::max (t0, 0.02f) * f0));
        const float Gh = std::min (G0 * 0.9995f, std::pow (10.0f, -3.0f / (std::max (std::min (th, t0 * 0.95f), 0.01f) * f0)));
        const float r2 = (Gh / G0) * (Gh / G0), c0 = std::cos (w0), ch = std::cos (wh);
        const float q = c0 - r2 * ch, e = 1.0f - r2;
        a = clampf (e > 1.0e-7f ? (q - std::sqrt (std::max (q * q - e * e, 0.0f))) / e : 0.0f, 0.0f, 0.97f);
        g = std::min (0.99995f, G0 * std::sqrt (1.0f - 2.0f * a * c0 + a * a) / (1.0f - a));
        // stiffness: the K-th partial has to come out sharp by sqrt (1 + B K^2)
        const float N = sr / f0;
        const int K = std::max (4, std::min (18, (int) (0.3f * N)));
        const float wk = std::min (3.0f, w0 * (float) K * std::sqrt ((1.0f + B * (float) (K * K)) / (1.0f + B)));
        const float want = N * (1.0f - std::sqrt ((1.0f + B) / (1.0f + B * (float) (K * K)))) - (lpDelay (a, w0) - lpDelay (a, wk));
        c = 0.0f;
        if (want > 0.0f)
        {
            float lo = -0.93f, hi = 0.0f;
            for (int i = 0; i < 18; ++i)
            {
                const float m = 0.5f * (lo + hi);
                const float got = kStages * (apDelay (m, w0) - apDelay (m, wk));
                if (got > want || kStages * apDelay (m, w0) + lpDelay (a, w0) > N - 6.0f) lo = m; else hi = m;
            }
            c = hi;
        }
        if (kStages * apDelay (c, w0) + lpDelay (a, w0) > N - 4.0f) c = 0.0f;
        fixed = lpDelay (a, w0) + kStages * apDelay (c, w0);
    }
    // the curved bridge: how far the string lies on it (0..1, eased), its running mean, and how much that shortens it
    float contact = 0.0f, contactMean = 0.0f, jawDepth = 0.0f, jawScale = 1.0f, jawEase = 0.5f, jawMean = 0.001f;
    void buzz (float amount, float amp, float sr, float f0)
    {
        jawDepth = amount * std::min (0.034f * sr / f0, 0.00026f * sr);   // samples
        jawScale = 1.0f / std::max (amp, 1.0e-4f);
        jawEase = 1.0f - std::exp (-kTwoPi * std::min (6500.0f, 0.3f * sr) / sr); jawMean = 1.0f - std::exp (-1.0f / (0.012f * sr));
    }
    inline float tickBuzz (float x, float loss)
    {
        const float u = lp * jawScale, on = u > 0.0f ? u / (0.25f + u) : 0.0f;   // it lies down quickly, then has nowhere to go
        contact += (on - contact) * jawEase; contactMean += (contact - contactMean) * jawMean;
        const float keep = D; D = std::max (2.0f, D - jawDepth * (contact - contactMean));
        const float y = tick (x, loss);
        D = keep + dD;
        return y;
    }
    inline float tick (float x, float loss)
    {
        const float d = std::max (2.0f, D);
        const int i = (int) d; const float f = d - (float) i;
        // third-order Lagrange around the read point
        const float ym1 = buf[(size_t) ((w - i + 1) & mask)], y0 = buf[(size_t) ((w - i) & mask)], y1 = buf[(size_t) ((w - i - 1) & mask)], y2 = buf[(size_t) ((w - i - 2) & mask)];
        const float c0 = y0, c1 = y1 - ym1 * (1.0f / 3.0f) - y0 * 0.5f - y2 * (1.0f / 6.0f), c2 = 0.5f * (ym1 + y1) - y0, c3 = (y2 - ym1) * (1.0f / 6.0f) + 0.5f * (y0 - y1);
        float y = ((c3 * f + c2) * f + c1) * f + c0;
        lp = g * (1.0f - a) * y + a * lp; y = lp;
        for (int s = 0; s < kStages; ++s) { const float o = c * (y - apy[s]) + apx[s]; apx[s] = y; apy[s] = o; y = o; }
        y *= loss;
        buf[(size_t) (w & mask)] = y + x;
        w = (w + 1) & mask;
        D += dD;
        return y + x;
    }
};

struct String
{
    Loop v, h;
    bool active = false;
    float sr = 48000.0f, f0 = 0.0f;
    int excN = 0, excPos = 1 << 30, excW = 0; float excEdge = 8.0f, excAmp = 0.0f, excMean = 0.0f;
    float relight = 1.0f; int relightN = 0;             // what is left of the old vibration when the nail lands on it
    float nailAmp = 0.0f, nailDecay = 0.0f; SVF nailF; Rng rng;
    float rub = 0.0f, rubTo = 0.0f; OnePoleLP rubLow, rubGrain;   // a finger sliding along a wound string
    float knock = 0.0f, knockDecay = 0.0f, back = 0.0f; OnePoleLP knockLp, wood1, wood2; bool wood = false;
    float loss = 1.0f, second = 0.3f, detune = 1.0f, jaw = 0.0f;
    float gL = 0.0f, gR = 0.0f;                         // output gain at the end of the last block
    float peak = 0.0f; int quiet = 0;
    float hpX = 0.0f, hpY = 0.0f;

    void prepare (float rate, uint32_t seed) { sr = rate; v.prepare ((int) (rate / 24.0f) + 8); h.prepare ((int) (rate / 24.0f) + 8); rng.seed (seed); reset(); }
    void reset() { if (active || peak > 0.0f) { v.clear(); h.clear(); } active = false; excPos = 1 << 30; exK = 0; nailAmp = knock = rub = rubTo = 0.0f; gL = gR = peak = hpX = hpY = 0.0f; relightN = 0; f0 = 0.0f; nailF.reset(); knockLp.reset(); wood1.reset(); wood2.reset(); quiet = 0; }

    float rubEase = 0.002f;
    void slides (float amp) { if (amp > 0.0f && rub + rubTo <= 1.0e-6f) { rubLow.setCutoff (850.0f, sr); rubGrain.setCutoff (60.0f, sr); rubEase = 1.0f - std::exp (-1.0f / (0.012f * sr)); } rubTo = amp; }
    void setPitch (float hz, int n)
    {   // glide the delay lines to the new length over the block
        hz = clampf (hz, 26.0f, 0.08f * sr);
        const float Dv = std::max (2.0f, sr / hz - v.fixed), Dh = std::max (2.0f, sr / (hz * detune) - h.fixed);
        v.dD = (Dv - v.D) / (float) n; h.dD = (Dh - h.D) / (float) n;
        f0 = hz;
    }
    void strike (const Def& d, float hz, float vel, float amp, float point, float muted)
    {
        hz = clampf (hz, 26.0f, 0.08f * sr);
        const bool sameNote = active && f0 > 0.0f && std::fabs (hz / f0 - 1.0f) < 0.02f;
        const float oct = std::log2 (hz / 220.0f);
        float t0 = d.t60 * std::exp2 (-d.t60Pitch * oct); t0 = clampf (t0, 0.25f, std::max (12.0f, d.t60));
        float th = d.t60Hf * (hz > 1000.0f ? 0.8f : 1.0f);
        const bool keys = d.piano > d.measured; const Measured& M = keys ? piano() : harp(); const float known = std::min (1.0f, keys ? d.piano : d.measured);
        if (known > 0.0f) { const float longer = std::exp2 (std::log2 (d.t60 / M.t60) * (keys ? d.piano : d.measured)); t0 = lerpf (t0, Measured::along (M.ring, hz) * longer, known); th = lerpf (th, Measured::along (M.ringTop, hz) * longer, known); }
        if (muted > 0.0f) { t0 = lerpf (t0, 0.16f, muted); th = lerpf (th, 0.05f, muted); }
        float B = d.stiff * std::exp2 (0.9f * oct);   // short strings are stiffer
        if (keys) B = lerpf (B, Measured::along (M.stiff, hz) * lerpf (0.55f, 1.0f, smoothstep ((hz - 300.0f) / 400.0f)), known);   // (four allpasses bend the middle partials a little more than a string does)
        detune = std::exp2 (d.moveCents * (0.6f + 0.8f * rng.unit()) / 1200.0f);
        v.design (hz, t0 / (known > 0.5f ? (keys ? Measured::along (M.bloom, hz) : lerpf (1.0f, d.bloom, smoothstep (0.25f * Measured::place (hz)))) : d.bloom), th * 0.75f, 4000.0f, B, sr);
        h.design (hz * detune, t0, th * 1.25f, 4000.0f, B, sr);
        second = d.second;
        if (! active) { v.clear(); h.clear(); }
        v.D = std::max (2.0f, sr / hz - v.fixed); h.D = std::max (2.0f, sr / (hz * detune) - h.fixed); v.dD = h.dD = 0.0f;
        relight = sameNote ? 0.3f : 0.06f; relightN = (int) (sr / hz) + 1;
        // the pulse: as wide as the plucked part of the string, its edges rounded by the finger or nail
        const float N = sr / hz, beta = clampf (d.beta * (0.92f + 0.16f * rng.unit()) + (point - 0.5f) * -0.16f, 0.03f, 0.48f);
        excN = (int) N; excW = std::max (2, (int) (beta * N));
        const float ms = d.softMs * std::pow (d.hardMs / d.softMs, clamp01 (vel));
        excEdge = std::max (1.5f, ms * 0.001f * sr * (d.softPitch != 0.0f ? std::exp2 (d.softPitch * oct) : 1.0f));
        excAmp = amp * 0.707f / std::sqrt (std::max (beta * (1.0f - beta), 0.02f)); excMean = (float) excW / (float) std::max (1, excN);
        excPos = 0; exK = 0; exEnd = 0.0f;
        if (known > 0.5f || d.struck > 0.5f) pluckTone (d, known > 0.5f ? &M : nullptr, hz, clamp01 (vel), amp, (point - 0.5f) * 6.0f);
        nailAmp = amp * d.nail * (0.15f + 0.85f * vel * vel); nailDecay = std::exp (-1.0f / ((0.0014f + 0.0012f * rng.unit()) * sr));
        nailF.set (3600.0f + 1500.0f * vel, 0.8f, sr);
        jaw = muted > 0.5f ? 0.0f : d.jaw;
        if (jaw > 0.0f) { v.buzz (jaw, amp, sr, hz); h.buzz (jaw * 0.8f, amp, sr, hz); }
        knock = amp * 0.5f * d.thump * (keys ? (1.25f - 0.75f * vel) * std::exp2 (0.75f * std::max (0.0f, oct - 1.8f)) : 0.3f + 0.7f * vel); knockDecay = std::exp (-1.0f / (0.001f * d.thumpMs * sr)); knockLp.setCutoff (d.thumpHz, sr); wood = d.thumpMs > 10.0f; if (wood) { wood1.setCutoff (1.4f * d.thumpHz, sr); wood2.setCutoff (2.0f * d.thumpHz, sr); } back = amp * d.action;   // (a soft stroke on a piano is mostly knock)
        loss = 1.0f; active = true; quiet = 0; f0 = hz;
    }
    // one period of the string as it is just after the pluck, built from its measured partials
    int exK = 0; alignas (32) float exC[kPlucked] {}, exS[kPlucked] {}, exRc[kPlucked] {}, exRs[kPlucked] {};
    void pluckTone (const Def& d, const Measured* M, float hz, float vel, float amp, float tilt)
    {
        const float x = Measured::place (hz); const int r = std::min (harpdata::kReg - 2, (int) x); const float u = x - (float) r;
        static const float atH[3] = { 0.16f, 0.60f, 1.0f }, atP[3] = { 0.12f, 0.55f, 0.95f }; const bool keys = M == &piano(); const float* at = keys ? atP : atH;
        const int q = vel < at[1] ? 0 : 1; const float loud = clampf ((vel - at[q]) / (at[q + 1] - at[q]), q == 0 ? -0.4f : 0.0f, q == 0 ? 1.0f : 1.2f);
        if (M != nullptr) tilt += 1.6f * std::log2 (0.90f / std::max (d.softMs, 0.01f));
        const int K = std::min (kPlucked, (int) (0.42f * sr / hz)); const uint32_t who = hash32 ((uint32_t) std::lround (69.0f + 12.0f * std::log2 (hz / 440.0f)) * 7919u + 0x4A4Bu);
        const float w = kTwoPi * hz / sr, b = 0.3f, touch = 0.55f / (0.001f * d.softMs * std::pow (d.hardMs / d.softMs, vel)) * std::exp2 (0.3f * std::log2 (hz / 220.0f)), at0 = clampf (d.beta * (0.95f + 0.1f * hashUnit (who + 9u)), 0.03f, 0.48f); float sum = 0.0f;
        for (int k = 0; k < K; ++k)
        {
            const float n = (float) (k + 1), f = hz * n; float db = tilt * std::log2 (n);
            if (M != nullptr)
            {
                db += lerpf (lerpf (M->db[r][q][k], M->db[r][q + 1][k], loud), lerpf (M->db[r + 1][q][k], M->db[r + 1][q + 1][k], loud), u);
                const float y = clampf (12.0f * std::log2 (f / 50.0f), 0.0f, (float) harpdata::kBody - 1.01f); const int j = (int) y; db += 0.1f * lerpf ((float) M->board[j], (float) M->board[j + 1], y - (float) j);
            }
            else
            {   // a hammer near the end: no harmonic with a still point there, and nothing much quicker than its touch
                const float z = f / touch; db += 6.0206f * std::log2 (0.05f + std::fabs (std::sin (kPi * n * at0))) - 3.0103f * std::log2 (1.0f + z * z * z * z);
            }
            if (d.felt > 0.0f) db -= d.felt * std::max (0.0f, std::log2 (f / 450.0f));
            db += (keys ? 4.0f : 6.5f) * (2.0f * hashUnit (who + (uint32_t) k * 31u) - 1.0f) + (keys ? 1.0f : 2.0f) * rng.bipolar();   // no two strings are alike, and no two strokes
            db += std::min (11.0f, 0.04f * hz * (this->v.lossDb (w * n) * 0.5f + this->h.lossDb (w * n) * 0.5f));   // (measured over the first tenth of a second, while it was already fading)
            const float a = std::exp2 (0.16609640f * db), ph = kPi * n * b; const float s = std::sin (ph) < 0.0f ? -a : a;
            exC[k] = s * std::cos (ph); exS[k] = -s * std::sin (ph); exRc[k] = std::cos (w * n); exRs[k] = std::sin (w * n); sum += a * a;
        }
        const float n = amp / std::sqrt (std::max (sum, 1.0e-12f)); for (int k = 0; k < K; ++k) { exC[k] *= n; exS[k] *= n; }
        exK = K; excEdge = clampf (0.0009f * sr, 2.0f, 0.4f * sr / hz); exEnd = sr / hz;
    }
    float exEnd = 0.0f;
    inline float nextTone()
    {
        float y = 0.0f; const int K = exK;
        for (int k = 0; k < K; ++k) { const float c = exC[k], s = exS[k]; y += c; exC[k] = c * exRc[k] - s * exRs[k]; exS[k] = c * exRs[k] + s * exRc[k]; }
        const float t = (float) excPos; if (t >= exEnd + excEdge) exK = 0;
        return y * std::min (smoothstep (t / excEdge), 1.0f - smoothstep ((t - exEnd) / excEdge));
    }

    // the key is up: the hand (or the lack of one) stops the string within about ms
    void damp (float ms) { knock = std::max (knock, back); back = 0.0f; loss = std::pow (10.0f, -3.0f / std::max (1.0f, ms * 0.001f * std::max (f0, 30.0f))); }

    void process (float* L, float* R, int n, float gl, float gr)
    {
        const float inv = 1.0f / (float) n, dl = (gl - gL) * inv, dr = (gr - gR) * inv;
        float pk = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            float x = 0.0f;
            if (exK > 0) { x = nextTone(); ++excPos; }
            else if (excPos < excN + (int) excEdge && exEnd == 0.0f)
            {
                const float t = (float) excPos;
                const float up = smoothstep (t / excEdge), down = 1.0f - smoothstep ((t - (float) excW) / excEdge);
                x = excAmp * (std::min (up, down) - (excPos < excN ? excMean : 0.0f));
                ++excPos;
            }
            float keep = loss;
            if (relightN > 0) { keep *= relight; --relightN; }
            float extra = 0.0f;
            if (nailAmp > 1.0e-6f) { nailF.tick (rng.bipolar() * nailAmp); extra = nailF.bandNorm(); nailAmp *= nailDecay; }
            if (knock > 1.0e-6f) { float z = 2.0f * knockLp.process (rng.bipolar() * knock); if (wood) z = 1.3f * wood2.process (wood1.process (z)); extra += z; knock *= knockDecay; }   // (wood gives nothing high)
            float slide = 0.0f;
            if (rub + rubTo > 1.0e-6f) { rub += (rubTo - rub) * rubEase; const float w = rng.bipolar(), g = 1.0f + 2.2f * rubGrain.process (rng.bipolar()); slide = rub * g * (rubLow.process (w) + 0.045f * w); }
            const float a = jaw > 0.0f ? v.tickBuzz (x + 0.25f * extra, keep) : v.tick (x + 0.25f * extra, keep), b = jaw > 0.0f ? h.tickBuzz (x * 0.8f, keep) : h.tick (x * 0.8f, keep);
            float y = a * (1.0f - 0.35f * second) + b * second + extra + slide;
            const float hp = y - hpX + 0.9985f * hpY; hpX = y; hpY = hp; y = hp;
            pk = std::max (pk, std::fabs (y));
            gL += dl; gR += dr;
            L[i] += y * gL; R[i] += y * gR;
        }
        gL = gl; gR = gr;
        peak = pk;
        if (! std::isfinite (pk) || pk > 1.0e3f) { peak = 1.0f; reset(); return; }
        quiet = pk < 2.0e-5f && excPos >= excN && exK == 0 ? quiet + n : 0;
        if (quiet > (int) (0.05f * sr)) { peak = 1.0f; reset(); }
    }
};
} // namespace sk::pluck
