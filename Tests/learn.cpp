// Teaches the plugin its own instruments: plays single notes on a known one, lets it listen, and checks that it
// heard the right thing. Then lets the taught instrument play the same notes and compares the two.
#include "../Source/engine/Engine.h"
#include "../Source/engine/Learn.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace sk;
static const int kNotes[] = { 57, 60, 64, 67, 71, 74 };

static std::vector<learn::Clip> play (int id, const own::Recipes* own, float dyn = -1.0f, int level = -1)
{
    std::vector<learn::Clip> out;
    for (int note : kNotes)
    {
        Engine e; e.prepare (48000.0, 256);
        auto P = [&] (const char* p, float v) { e.setParam (paramIndex (p), v); };
        for (int k = 0; k < NUM_PARAMS; ++k) e.setParam (k, paramDefs()[(size_t) k].def);
        P ("soloist", 1); P ("in_so", (float) (id + 1)); for (auto p : { "mix", "space", "bleed", "shape", "idiom", "foresight", "drift" }) P (p, 0); P ("distance", 0.05f); P ("vib", 0.5f); P ("dyn", 0.6f); P ("body", 0.5f); P ("air", 0.25f);
        if (dyn >= 0.0f) P ("dyn", dyn);
        if (own != nullptr) e.pushOwn (*own);
        learn::Clip c; c.level = level; float l[256], r[256];
        for (int b = 0; b < 560; ++b)
        {
            const MidiEvent on { 0, 0x90, (uint8_t) note, 95 }, off { 0, 0x80, (uint8_t) note, 0 };
            e.process (l, r, 256, b == 20 ? &on : &off, b == 20 || b == 440 ? 1 : 0);
            for (int i = 0; i < 256; ++i) c.x.push_back (0.5f * (l[i] + r[i]));
        }
        out.push_back (std::move (c));
    }
    return out;
}
// energy in half-octave bands, dB against the whole
static std::vector<float> colour (const std::vector<learn::Clip>& cl)
{
    std::vector<float> o;
    for (int b = 0; b < 12; ++b)
    {
        const float hz = 150.0f * std::exp2 (0.5f * (float) b); double e = 0.0, all = 0.0;
        for (const auto& c : cl)
        {
            Bell dummy; (void) dummy; SVF f[2]; for (auto& q : f) q.set (hz, 3.0f, 48000.0f);
            for (size_t i = 12000; i < 70000 && i < c.x.size(); ++i) { f[0].tick (c.x[i]); f[1].tick (f[0].bandNorm()); const double y = f[1].bandNorm(); e += y * y; all += (double) c.x[i] * c.x[i]; }
        }
        o.push_back ((float) (10.0 * std::log10 (e / all + 1.0e-9)));
    }
    return o;
}

int main()
{
    struct T { int id; bool plucked; float worst; } tests[] = { { world::ERHU, false, 7.0f }, { world::SOLO_OBOE, false, 7.0f }, { world::BANSURI, false, 8.0f }, { world::LUTE, true, 9.0f }, { world::GUZHENG, true, 9.0f } };
    int failed = 0;
    for (const auto& t : tests)
    {
        const auto heard = play (t.id, nullptr); const auto r = learn::learn (heard, learn::A_GUESS);
        bool ok = r.ok && r.notes == 6 && r.inst.plucked == t.plucked && std::fabs (r.lowest - 57.0f) < 0.4f && std::fabs (r.highest - 74.0f) < 0.4f;
        std::printf ("%-12s %s notes %d, %.2f to %.2f, plucked %d, vibrato %.0f cents %.1f Hz, noise %.0f dB, rings %.1f s\n", world::def (t.id).name, r.ok ? "heard" : r.error.c_str(), r.notes, r.lowest, r.highest, (int) r.inst.plucked, r.vibCents, r.vibHz, r.airDb, r.decayS);
        if (r.ok)
        {
            own::Recipes own; auto inst = std::make_shared<own::Taught> (r.inst); own[0].on = true; own[0].source.taught = own[0].body.taught = own[0].habits.taught = inst;
            const auto a = colour (heard), b = colour (play (world::OWN1, &own)); float worst = 0.0f; std::printf ("   ");
            for (size_t i = 0; i < a.size(); ++i) { std::printf (" %+.0f/%+.0f", a[i], b[i] - a[i]); if (a[i] > -22.0f) worst = std::max (worst, std::fabs (b[i] - a[i])); }
            std::printf ("  worst %.1f dB\n", worst); ok = ok && worst < t.worst;
        }
        if (! ok) { std::puts ("    FAIL"); ++failed; }
    }
    {   // softly and loudly: the taught one has to grow as the trumpet does
        auto heard = play (world::SOLO_TRUMPET, nullptr, 0.12f, 0); { auto loud = play (world::SOLO_TRUMPET, nullptr, 0.95f, 2); for (auto& c : loud) heard.push_back (std::move (c)); }
        const auto r = learn::learn (heard, learn::A_BLOWN); bool ok = r.ok && r.soft == 6 && r.loud == 6 && r.inst.grid && r.inst.starts;
        std::printf ("Trumpet, soft and loud: %s soft %d loud %d, starts %.0f and %.0f ms\n", r.ok ? "heard" : r.error.c_str(), r.soft, r.loud, r.inst.model.start.ms[0][0], r.inst.model.start.ms[2][0]);
        if (r.ok)
        {
            own::Recipes own; auto inst = std::make_shared<own::Taught> (r.inst); own[0].on = true; own[0].source.taught = own[0].body.taught = own[0].habits.taught = inst;
            for (float d : { 0.12f, 0.95f })
            {
                const auto a = colour (play (world::SOLO_TRUMPET, nullptr, d)), b = colour (play (world::OWN1, &own, d)); float worst = 0.0f; std::printf ("    %.2f:", d);
                for (size_t i = 0; i < a.size(); ++i) { std::printf (" %+.0f/%+.0f", a[i], b[i] - a[i]); if (a[i] > -24.0f) worst = std::max (worst, std::fabs (b[i] - a[i])); }
                std::printf ("  worst %.1f dB\n", worst); ok = ok && worst < 6.0f;
            }
        }
        if (! ok) { std::puts ("    FAIL"); ++failed; }
    }
    return failed;
}
