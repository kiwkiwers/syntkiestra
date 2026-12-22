// syntkiestra: tuning.
//
// Two kinds of scale:
//  - twelve notes to the octave: every key keeps its place and is moved by some cents. The engine
//    bends its pitch axis so that all twelve notes land where they should; whatever lies between them
//    (slides, trills, ornaments, chord motion, the bends of an MPE keyboard) is stretched along, so a
//    glide from one key to another arrives exactly on the tuned note.
//  - any other scale (equal steps, Scala files): neighbouring keys play neighbouring notes of the scale.
//    A key becomes the closest semitone plus a remainder, which is what the arranger works with.
// The root keeps its usual pitch, so the plugin stays in tune with the rest of a set.
#pragma once
#include "Dsp.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace sk::tuning
{
constexpr int kScaleMax = 128;
// A scale from a Scala file: cents of every note above the root, the last one is the period
struct Scale { int n = 0; float cents[kScaleMax] {}; };

struct Preset
{
    const char* name;
    int steps;        // 0: twelve notes, given in cents below; otherwise this many equal steps to the octave
    float c[12];
};

// Where the numbers come from: the European temperaments are computed from their definitions. Persian scales
// are Farhat's measured intervals (semitone 90, neutral tones 135 and 160, whole tone 205, plus tone 270 cents).
// Arab and Turkish scales take the usual middle of what singers and players do (neutral second near 145, neutral
// third near 355); every region and every player has their own, so the twelve sliders are there to adjust them.
// The Irish one is pure over a D drone, with the F and C that sit between natural and sharp. The Korean one follows
// measurements of old gayageum recordings (Byun and Ahn 2021): re about 50 cents low, la 30 low, mi a little high.
// Arnaut de Zwolle (about 1440) is a chain of pure fifths that hides nearly pure thirds on D, E, A and B.
// Indian scales follow the pure intervals over the drone, with the low ga, re and dha of Todi and Darbari.
inline const std::vector<Preset>& presets()
{
    static const std::vector<Preset> p = {
        { "Equal", 0, { 0, 100, 200, 300, 400, 500, 600, 700, 800, 900, 1000, 1100 } },
        { "Just major", 0, { 0, 111.73f, 203.91f, 315.64f, 386.31f, 498.04f, 590.22f, 701.96f, 813.69f, 884.36f, 996.09f, 1088.27f } },
        { "Just minor", 0, { 0, 111.73f, 203.91f, 315.64f, 386.31f, 498.04f, 609.78f, 701.96f, 813.69f, 884.36f, 1017.60f, 1088.27f } },
        { "Overtones", 0, { 0, 104.96f, 203.91f, 297.51f, 386.31f, 470.78f, 551.32f, 701.96f, 840.53f, 905.87f, 968.83f, 1088.27f } },
        { "Pythagorean", 0, { 0, 90.22f, 203.91f, 294.13f, 407.82f, 498.04f, 611.73f, 701.96f, 792.18f, 905.87f, 996.09f, 1109.78f } },
        { "Meantone", 0, { 0, 76.05f, 193.16f, 310.26f, 386.31f, 503.42f, 579.47f, 696.58f, 772.63f, 889.74f, 1006.84f, 1082.89f } },
        { "Werckmeister III", 0, { 0, 90.22f, 192.18f, 294.13f, 390.22f, 498.04f, 588.27f, 696.09f, 792.18f, 888.27f, 996.09f, 1092.18f } },
        { "Kirnberger III", 0, { 0, 90.22f, 193.16f, 294.13f, 386.31f, 498.04f, 590.22f, 696.58f, 792.18f, 889.74f, 996.09f, 1088.27f } },
        { "Vallotti", 0, { 0, 94.13f, 196.09f, 298.04f, 392.18f, 501.96f, 592.18f, 698.04f, 796.09f, 894.13f, 1000.0f, 1090.22f } },
        { "Old Norwegian", 0, { 0, 90, 195, 300, 350, 530, 610, 702, 795, 865, 996, 1050 } },
        { "Chinese lu", 0, { 0, 113.69f, 203.91f, 317.60f, 407.82f, 521.51f, 611.73f, 701.96f, 815.64f, 905.87f, 1019.55f, 1109.78f } },
        { "Maqam rast", 0, { 0, 90, 204, 294, 355, 498, 590, 702, 792, 906, 996, 1055 } },
        { "Maqam bayati", 0, { 0, 90, 145, 294, 408, 498, 590, 702, 792, 850, 996, 1090 } },
        { "Maqam sikah", 0, { 0, 146, 204, 350, 400, 550, 600, 700, 846, 904, 1050, 1100 } },
        { "Maqam huzam", 0, { 0, 146, 204, 350, 450, 550, 600, 735, 846, 904, 1050, 1100 } },
        { "Maqam hijaz", 0, { 0, 118, 204, 294, 380, 498, 590, 702, 792, 850, 996, 1090 } },
        { "Maqam saba", 0, { 0, 90, 145, 294, 408, 498, 590, 702, 792, 906, 996, 1090 } },
        { "Turkish rast", 0, { 0, 90, 204, 294, 372, 498, 590, 702, 792, 906, 996, 1074 } },
        { "Turkish ushshak", 0, { 0, 90, 135, 294, 408, 498, 590, 702, 792, 882, 996, 1086 } },
        { "Persian shur", 0, { 0, 90, 135, 295, 410, 495, 630, 700, 790, 865, 995, 1110 } },
        { "Persian segah", 0, { 0, 90, 205, 295, 340, 500, 590, 700, 790, 840, 995, 1040 } },
        { "Persian chahargah", 0, { 0, 90, 135, 295, 410, 500, 590, 700, 790, 835, 995, 1110 } },
        { "Persian esfahan", 0, { 0, 90, 205, 295, 410, 500, 590, 700, 790, 840, 995, 1110 } },
        { "Indian", 0, { 0, 111.73f, 203.91f, 315.64f, 386.31f, 498.04f, 590.22f, 701.96f, 813.69f, 905.87f, 996.09f, 1088.27f } },
        { "Raga todi", 0, { 0, 90, 204, 280, 386, 498, 610, 702, 792, 906, 996, 1092 } },
        { "Raga darbari", 0, { 0, 112, 204, 275, 386, 498, 590, 702, 780, 906, 975, 1088 } },
        { "5 equal steps", 5, {} }, { "7 equal steps", 7, {} }, { "17 equal steps", 17, {} }, { "19 equal steps", 19, {} }, { "22 equal steps", 22, {} },
        { "24 equal steps", 24, {} }, { "31 equal steps", 31, {} }, { "53 equal steps", 53, {} },
        { "Scala file", -1, {} },
        { "Irish pipes", 0, { 0, 112, 204, 345, 386, 498, 590, 702, 800, 884, 1040, 1088 } },
        { "Korean folk", 0, { 0, 100, 150, 300, 415, 500, 600, 702, 800, 868, 1000, 1100 } },
        { "Arnaut de Zwolle", 0, { 0, 90.22f, 180.45f, 294.13f, 384.36f, 498.04f, 588.27f, 701.96f, 792.18f, 882.40f, 996.09f, 1086.31f } },
    };
    return p;
}

// What the engine asks: how far each of the twelve notes is moved, or the pitch of every key
class Table
{
public:
    // preset, root (0 = C), own offsets of the twelve notes in cents, how much of the preset to apply
    void set (int preset, int root, const float* own, float amount, const Scale& file)
    {
        const auto& P = presets()[(size_t) std::clamp (preset, 0, (int) presets().size() - 1)];
        root = ((root % 12) + 12) % 12;
        const bool fromFile = P.steps < 0;
        const bool twelve = fromFile ? file.n == 0 || (file.n == 12 && std::fabs (file.cents[11] - 1200.0f) < 1.0f) : P.steps == 0;
        keyed = ! twelve;
        for (int d = 0; d < 12; ++d)
        {
            const float c = keyed ? 100.0f * d : fromFile ? (file.n == 0 ? 100.0f * d : d == 0 ? 0.0f : file.cents[d - 1]) : P.c[d];
            const int pc = (root + d) % 12;
            target[pc] = clampf ((c - 100.0f * d) * amount + own[pc], -300.0f, 300.0f) * 0.01f;
        }
        if (keyed)
        {
            const int n = fromFile ? file.n : P.steps, base = 60 + root;
            const float period = fromFile ? std::max (1.0f, file.cents[file.n - 1]) : 1200.0f;
            for (int k = 0; k < 128; ++k)
            {
                const int d = k - base, oct = d >= 0 ? d / n : -((n - 1 - d) / n), deg = d - oct * n;
                const float c = (float) oct * period + (deg == 0 ? 0.0f : fromFile ? file.cents[deg - 1] : 1200.0f * (float) deg / (float) n);
                key[k] = (float) base + c * 0.01f;
            }
        }
        active = keyed;
        for (float t : target) active = active || t != 0.0f;
    }
    // glide to a new tuning instead of jumping
    void step (float dtMs, bool snap)
    {
        const float a = snap ? 1.0f : 1.0f - std::exp (-dtMs / 45.0f);
        bend = false;
        for (int i = 0; i < 12; ++i)
        {
            off[i] += (target[i] - off[i]) * a;
            if (std::fabs (off[i] - target[i]) < 2.0e-5f) off[i] = target[i];
            bend = bend || off[i] != 0.0f;
        }
    }
    // the pitch axis, bent so that all twelve notes are in tune
    float warp (float p) const
    {
        if (! bend) return p;
        const float fl = std::floor (p), f = p - fl;
        const int i = (((int) fl % 12) + 12) % 12;
        const float a = off[i], b = off[i == 11 ? 0 : i + 1];
        return p + a + (b - a) * f;
    }
    bool isKeyed() const { return keyed; }
    bool isActive() const { return active; }
    float keyPitch (int k) const { return key[std::clamp (k, 0, 127)]; }
    float offset (int pc) const { return off[pc]; }

private:
    bool keyed = false, active = false, bend = false;
    float target[12] {}, off[12] {}, key[128] {};
};
} // namespace sk::tuning
