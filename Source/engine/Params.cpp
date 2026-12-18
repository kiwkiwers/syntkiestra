#include "Params.h"
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace sk
{
namespace conv
{
    static float pw (float v, float e) { return std::pow (v < 0 ? 0 : v, e); }
    float glideMs (float v)     { return 20.0f + 580.0f * pw (v, 1.6f); }
    float liftDb (float v)      { return 6.0f * v; }
    float spreadMs (float v)    { return 900.0f * pw (v, 1.3f); }
    float vibDelayMs (float v)  { return 1200.0f * pw (v, 1.2f); }
    float attackMs (float v)    { return 5.0f + 1995.0f * pw (v, 2.2f); }
    float swellTimeS (float v)  { return 0.2f + 7.8f * pw (v, 1.5f); }
    float releaseMs (float v)   { return 30.0f + 3970.0f * pw (v, 2.0f); }
    float rangeDb (float v)     { return 12.0f + 36.0f * v; }
    float decayS (float v)      { return 0.4f + 8.6f * pw (v, 1.4f); }
    float predelayMs (float v)  { return 120.0f * v; }
    float distanceM (float v)   { return 2.0f + 38.0f * pw (v, 1.2f); }
    float levelGain (float v)   { float r = v / 0.8f; return r * r; }
    float volumeDb (float v)
    {
        if (v <= 0.001f) return -200.0f;
        if (v >= 0.75f) return (v - 0.75f) / 0.25f * 6.0f;
        return -(1.0f - v / 0.75f) * 60.0f;
    }
    float lfoHz (float v)       { return 0.02f * std::pow (1000.0f, v); }
    float envMs (float v)       { return 1.0f * std::pow (8000.0f, v); }
    float randHz (float v)      { return 0.05f * std::pow (400.0f, v); }
    float trateHz (float v)     { return 6.0f + 30.0f * v; }
}

static std::vector<ParamDef> build()
{
    std::vector<ParamDef> d;
    auto C = [&] (const char* id, const char* name, float def) { d.push_back ({ id, name, false, def, {} }); };
    auto H = [&] (const char* id, const char* name, int def, std::vector<std::string> ch) { d.push_back ({ id, name, true, (float) def, std::move (ch) }); };
    const std::vector<std::string> offOn { "Off", "On" };

    H ("mode", "Mode", 0, { "Auto", "Tutti", "Melody", "Split" });
    H ("style", "Style", 0, { "Romantic", "Cinematic", "Chamber", "Minimal" });
    H ("voicing", "Voicing", 1, { "Close", "Open", "Wide" });
    C ("double", "Doubling", 0.4f);
    H ("legato", "Legato", 1, { "Off", "Poly" });
    C ("glide", "Glide", 0.3f);
    C ("lift", "Lift", 0.5f);

    H ("shape", "Shape", 1, { "None", "Bloom", "Cascade", "Ripple", "Shimmer", "Swell", "Rise" });
    C ("spread", "Spread", 0.45f);
    H ("sync", "Sync", 0, { "Free", "1/16", "1/8", "1/4" });
    C ("depth", "Depth", 0.6f);
    H ("pedal", "Pedal", 0, offOn);
    H ("suspend", "Suspend", 0, offOn);
    C ("human", "Humanise", 0.35f);

    C ("breath", "Breath", 0.55f);
    C ("drift", "Drift", 0.4f);
    C ("vib", "Vibrato", 0.5f);
    C ("vibdelay", "Vib delay", 0.35f);
    C ("bowing", "Bowing", 0.5f);
    C ("tuning", "Tuning", 0.3f);
    C ("weight", "Weight", 0.4f);

    C ("color", "Colour", 0.5f);
    C ("body", "Body", 0.6f);
    C ("air", "Air", 0.35f);
    C ("bite", "Bite", 0.4f);
    C ("ens", "Detune", 0.5f);
    H ("octave", "Octave", 2, { "-2", "-1", "0", "+1", "+2" });

    C ("attack", "Attack", 0.25f);
    C ("swell", "Swell", 0.4f);
    C ("swelltime", "Swell time", 0.35f);
    C ("release", "Release", 0.4f);
    C ("range", "Range", 0.65f);
    C ("vel", "Velocity", 0.5f);

    H ("room", "Room", 1, { "Studio", "Hall", "Cathedral" });
    C ("decay", "Decay", 0.45f);
    C ("predelay", "Pre-delay", 0.2f);
    C ("distance", "Distance", 0.3f);
    C ("width", "Width", 0.75f);
    C ("bleed", "Bleed", 0.3f);
    C ("mix", "Hall mix", 0.35f);

    const char* secIds[kNumSections]   = { "v1", "v2", "va", "vc", "cb", "ww", "br" };
    const char* secNames[kNumSections] = { "Violins I", "Violins II", "Violas", "Celli", "Basses", "Woodwinds", "Brass" };
    for (int s = 0; s < kNumSections; ++s)
        d.push_back ({ std::string ("lv_") + secIds[s], std::string (secNames[s]) + " level", false, 0.8f, {} });

    C ("size", "Size", 0.62f);
    C ("dyn", "Dynamics", 0.55f);
    C ("motion", "Motion", 0.5f);
    C ("space", "Space", 0.45f);
    C ("volume", "Output", 0.75f);

    const std::vector<std::string> techStrings { "Normale", "Flautando", "Col legno", "Tremolo", "Harmonics", "Pizzicato", "Trill 1/2", "Trill 1", "Rebow" };
    const std::vector<std::string> techWinds   { "Normale", "Flutter", "Breathy", "Growl", "Key clicks", "Trill 1/2", "Trill 1" };
    const std::vector<std::string> techBrass   { "Normale", "Flutter", "Growl", "Fall", "Cuivre", "Trill 1/2", "Trill 1", "Rip" };
    for (int s = 0; s < kNumSections; ++s)
        d.push_back ({ std::string ("t_") + secIds[s], std::string (secNames[s]) + " technique", true, 0.0f,
                       s < 5 ? techStrings : (s == 5 ? techWinds : techBrass) });
    for (int s = 0; s < kNumSections; ++s)
        d.push_back ({ std::string ("ta_") + secIds[s], std::string (secNames[s]) + " amount", false, 1.0f, {} });
    for (int s = 0; s < kNumSections; ++s)
        d.push_back ({ std::string ("tp_") + secIds[s], std::string (secNames[s]) + (s < 5 ? " bow position" : " embouchure"), false, 0.5f, {} });
    for (int s = 0; s < kNumSections; ++s)
        d.push_back ({ std::string ("tr_") + secIds[s], std::string (secNames[s]) + " rate", false, 0.45f, {} });
    for (int s = 0; s < 5; ++s)
        d.push_back ({ std::string ("tm_") + secIds[s], std::string (secNames[s]) + " mute", true, 0.0f, { "Off", "Con sord" } });
    d.push_back ({ "tm_br", "Brass mute", true, 0.0f, { "Open", "Straight", "Cup", "Harmon" } });

    for (int l = 0; l < 3; ++l)
    {
        const std::string p = "lfo" + std::to_string (l + 1);
        const std::string n = "LFO " + std::to_string (l + 1);
        d.push_back ({ p + "_shape", n + " shape", true, 0.0f, { "Sine", "Triangle", "Saw", "Square", "S&H", "Drift" } });
        d.push_back ({ p + "_rate", n + " rate", false, l == 0 ? 0.45f : (l == 1 ? 0.3f : 0.6f), {} });
        d.push_back ({ p + "_sync", n + " sync", true, 0.0f, { "Free", "1/16", "1/8", "1/4", "1/2", "1 bar" } });
        d.push_back ({ p + "_spread", n + " spread", false, 0.5f, {} });
        d.push_back ({ p + "_fade", n + " fade", false, 0.0f, {} });
        d.push_back ({ p + "_retrig", n + " retrigger", true, 0.0f, { "Free", "Note" } });
    }
    for (int e = 0; e < 2; ++e)
    {
        const std::string p = "env" + std::to_string (e + 1);
        const std::string n = "Env " + std::to_string (e + 1);
        d.push_back ({ p + "_a", n + " attack", false, 0.35f, {} });
        d.push_back ({ p + "_d", n + " decay", false, 0.55f, {} });
        d.push_back ({ p + "_s", n + " sustain", false, 0.6f, {} });
        d.push_back ({ p + "_r", n + " release", false, 0.5f, {} });
    }
    C ("rnd_rate", "Random rate", 0.4f);
    C ("rnd_smooth", "Random smooth", 0.7f);
    C ("rnd_spread", "Random spread", 0.8f);
    H ("step_rate", "Steps rate", 1, { "1/16", "1/8", "1/4", "1/2" });
    C ("step_glide", "Steps glide", 0.2f);
    for (int i = 0; i < 16; ++i)
    {
        float v = 0.5f + 0.38f * std::sin (i * 0.95f) * (i % 4 == 0 ? 1.0f : 0.7f);
        d.push_back ({ "step" + std::to_string (i + 1), "Step " + std::to_string (i + 1), false, v, {} });
    }

    // 1.1
    C ("shorts", "Shorts", 0.6f);
    C ("scoop", "Scoop", 0.5f);
    for (int s = 0; s < kNumSections; ++s)
        d.push_back ({ std::string ("fig_") + secIds[s], std::string (secNames[s]) + " figure", true, 0.0f,
                       { "Off", "Pulse", "Offbeat", "Gallop", "Syncopated", "Arp up", "Arp up-down" } });
    for (int s = 0; s < kNumSections; ++s)
        d.push_back ({ std::string ("fdiv_") + secIds[s], std::string (secNames[s]) + " figure rate", true, 1.0f,
                       { "1/4", "1/8", "1/8T", "1/16", "1/16T" } });
    for (int s = 0; s < kNumSections; ++s)
        d.push_back ({ std::string ("flen_") + secIds[s], std::string (secNames[s]) + " figure length", false, 0.5f, {} });
    for (int s = 0; s < kNumSections; ++s)
        d.push_back ({ std::string ("fshift_") + secIds[s], std::string (secNames[s]) + " figure shift", false, 0.0f, {} });
    C ("fswing", "Swing", 0.0f);
    C ("faccent", "Accent", 0.5f);
    return d;
}

const std::vector<ParamDef>& paramDefs()
{
    static const std::vector<ParamDef> defs = build();
    return defs;
}

int paramIndex (const std::string& id)
{
    static const std::unordered_map<std::string, int> map = []
    {
        std::unordered_map<std::string, int> m;
        const auto& d = paramDefs();
        for (int i = 0; i < (int) d.size(); ++i) m[d[(size_t) i].id] = i;
        return m;
    }();
    auto it = map.find (id);
    return it == map.end() ? -1 : it->second;
}

std::string formatParam (int i, float v)
{
    const auto& d = paramDefs()[(size_t) i];
    char b[64];
    if (d.isChoice)
    {
        int c = (int) std::lround (v);
        if (c < 0) c = 0;
        if (c >= (int) d.choices.size()) c = (int) d.choices.size() - 1;
        return d.choices[(size_t) c];
    }
    auto ms = [&] (float x) { if (x >= 1000.0f) std::snprintf (b, sizeof b, "%.2f s", x / 1000.0f); else std::snprintf (b, sizeof b, "%.0f ms", x); return std::string (b); };
    switch (i)
    {
        case GLIDE: return ms (conv::glideMs (v));
        case LIFT: std::snprintf (b, sizeof b, "%.1f dB", conv::liftDb (v)); return b;
        case SPREAD: return ms (conv::spreadMs (v));
        case VIBDELAY: return ms (conv::vibDelayMs (v));
        case ATTACK: return ms (conv::attackMs (v));
        case SWELLTIME: std::snprintf (b, sizeof b, "%.1f s", conv::swellTimeS (v)); return b;
        case RELEASE: return ms (conv::releaseMs (v));
        case RANGE: std::snprintf (b, sizeof b, "%.0f dB", conv::rangeDb (v)); return b;
        case DECAY: std::snprintf (b, sizeof b, "%.1f s", conv::decayS (v)); return b;
        case PREDELAY: std::snprintf (b, sizeof b, "%.0f ms", conv::predelayMs (v)); return b;
        case DISTANCE: std::snprintf (b, sizeof b, "%.0f m", conv::distanceM (v)); return b;
        case COLOR:
            if (v < 0.48f) std::snprintf (b, sizeof b, "Dark %d", (int) std::lround ((0.5f - v) * 200));
            else if (v > 0.52f) std::snprintf (b, sizeof b, "Bright %d", (int) std::lround ((v - 0.5f) * 200));
            else std::snprintf (b, sizeof b, "Neutral");
            return b;
        case VOLUME:
        {
            float db = conv::volumeDb (v);
            if (db < -100) return "-inf dB";
            std::snprintf (b, sizeof b, "%+.1f dB", db); return b;
        }
        default: break;
    }
    if (i >= LV0 && i <= LV6)
    {
        if (v <= 0.001f) return "-inf dB";
        std::snprintf (b, sizeof b, "%+.1f dB", 40.0f * std::log10 (v / 0.8f)); return b;
    }
    if (i >= TRATE0 && i <= TRATE6) { std::snprintf (b, sizeof b, "%.1f Hz", conv::trateHz (v)); return b; }
    if (i >= TPOS0 && i <= TPOS4)
    {
        if (v < 0.47f) std::snprintf (b, sizeof b, "Sul tasto %d", (int) std::lround ((0.5f - v) * 200));
        else if (v > 0.53f) std::snprintf (b, sizeof b, "Sul pont %d", (int) std::lround ((v - 0.5f) * 200));
        else std::snprintf (b, sizeof b, "Normale");
        return b;
    }
    if (i == LFO0_RATE || i == LFO1_RATE || i == LFO2_RATE) { std::snprintf (b, sizeof b, "%.2f Hz", conv::lfoHz (v)); return b; }
    if (i == RND_RATE) { std::snprintf (b, sizeof b, "%.2f Hz", conv::randHz (v)); return b; }
    if ((i >= ENV0_A && i <= ENV1_R) && i != ENV0_S && i != ENV1_S) return ms (conv::envMs (v));
    if (i == LFO0_FADE || i == LFO1_FADE || i == LFO2_FADE) { std::snprintf (b, sizeof b, "%.1f s", v * 5.0f); return b; }
    if (i >= FSHIFT0 && i <= FSHIFT6) { std::snprintf (b, sizeof b, "+%d steps", (int) std::lround (v * 7.0f)); return b; }
    std::snprintf (b, sizeof b, "%d%%", (int) std::lround (v * 100.0f));
    return b;
}
} // namespace sk
