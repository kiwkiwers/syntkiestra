// Taught instruments are saved as text with the project and on disk. This one goes out and comes back, and has to be
// the same instrument afterwards; one saved before 2.1 has to load as well.
#include "../Source/Workshop.h"
#include "engine/Engine.h"
#include <cstdio>

using namespace sk;

int main()
{
    juce::ScopedJuceInitialiser_GUI init; int failed = 0;
    auto check = [&failed] (bool ok, const char* what) { std::printf ("%s %s\n", ok ? "ok  " : "FAIL", what); if (! ok) ++failed; };

    std::vector<learn::Clip> clips;
    for (int k = 0; k < 8; ++k)
    {
        Engine e; e.prepare (48000.0, 256); for (int i = 0; i < NUM_PARAMS; ++i) e.setParam (i, paramDefs()[(size_t) i].def);
        auto P = [&] (const char* p, float v) { e.setParam (paramIndex (p), v); };
        P ("soloist", 1); P ("in_so", world::SOLO_HORN + 1); for (auto p : { "mix", "space", "bleed", "shape", "idiom", "swell", "breath" }) P (p, 0); P ("dyn", k & 1 ? 0.95f : 0.15f);
        learn::Clip c; c.level = k & 1 ? 2 : 0; float l[256], r[256]; const int note = 45 + 8 * (k / 2);
        for (int b = 0; b < 480; ++b) { const MidiEvent on { 0, 0x90, (uint8_t) note, 95 }, off { 0, 0x80, (uint8_t) note, 0 }; e.process (l, r, 256, b == 10 ? &on : &off, b == 10 || b == 400 ? 1 : 0); for (int i = 0; i < 256; ++i) c.x.push_back (l[i] + r[i]); }
        clips.push_back (std::move (c));
    }
    const auto R = learn::learn (clips, learn::A_BLOWN); check (R.ok && R.inst.grid && R.inst.starts && R.soft == 4 && R.loud == 4, "a horn is learned from soft and loud notes");
    const auto text = juce::JSON::toString (workshop::toVar (R.inst), true); std::printf ("     saved as %d characters\n", text.length());
    own::Taught back; check (workshop::fromVar (juce::JSON::parse (text), back) && back.grid && back.starts, "it comes back");
    float worst = 0.0f; const auto &a = R.inst.model, &b = back.model; check (a.grid.regs == b.grid.regs, "with as many heights");
    for (int note = 40; note < 75; note += 5) for (float dyn : { 0.1f, 0.4f, 0.8f }) { float x[40], y[40]; const float hz = 440.0f * std::exp2 ((note - 69) / 12.0f); players::source (a.grid, hz, dyn, 40, x); players::source (b.grid, hz, dyn, 40, y); for (int k = 0; k < 40; ++k) worst = std::max (worst, std::fabs (x[k] - y[k])); }
    std::printf ("     harmonics differ by at most %.2f dB\n", worst); check (worst < 0.5f, "the same harmonics");
    worst = 0.0f; for (int d = 0; d < 3; ++d) for (int g = 0; g < 2; ++g) worst = std::max (worst, std::fabs (a.start.ms[d][g] / b.start.ms[d][g] - 1.0f)); check (worst < 0.02f, "the same beginnings");

    auto old = juce::JSON::parse (text); for (auto* p : { "grid", "gridLo", "gridHi", "gridRegs", "startMs", "start", "life" }) old.getDynamicObject()->removeProperty (p);
    own::Taught was; check (workshop::fromVar (old, was) && ! was.grid && ! was.starts, "one from 2.0 still loads");
    for (auto* bad : { "{}", "{\"grid\":[1,2],\"gridRegs\":3,\"curve\":[100,0,200,1]}", "{\"gridRegs\":99999,\"grid\":\"x\",\"curve\":[100,0,200,1],\"start\":[],\"startMs\":5}" }) { own::Taught t; workshop::fromVar (juce::JSON::parse (bad), t); check (! t.grid && ! t.starts, "damaged numbers are left out"); }

    // and it plays, in a recipe of its own
    juce::var slot (new juce::DynamicObject()), all (new juce::DynamicObject()); for (auto* k : { "src", "body", "hab" }) slot.getDynamicObject()->setProperty (k, "t0");
    juce::Array<juce::var> slots { slot }, taught { juce::JSON::parse (text) }; all.getDynamicObject()->setProperty ("slots", slots); all.getDynamicObject()->setProperty ("taught", taught);
    Engine e; e.prepare (48000.0, 256); for (int i = 0; i < NUM_PARAMS; ++i) e.setParam (i, paramDefs()[(size_t) i].def); e.setParam (paramIndex ("soloist"), 1); e.setParam (paramIndex ("in_so"), world::OWN1 + 1); e.pushOwn (workshop::toRecipes (all));
    float l[256], r[256], peak = 0.0f; bool sane = true; for (int k = 0; k < 300; ++k) { const MidiEvent on { 0, 0x90, 60, 100 }; e.process (l, r, 256, &on, k == 5 ? 1 : 0); for (float x : l) { peak = std::max (peak, std::fabs (x)); sane = sane && std::isfinite (x); } }
    check (sane && peak > 0.01f && peak < 1.5f, "and plays");
    return failed;
}
