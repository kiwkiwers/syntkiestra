#include "Params.h"
#include "World.h"
#include "Tuning.h"
#include <cmath>
#include <cstdio>
#include <unordered_map>

namespace sk
{
namespace conv
{
    static float pw (float v, float e) { return std::pow (v < 0 ? 0 : v, e); }
    float glideMs (float v)     { return 20.0f + 580.0f * pw (v, 1.6f); }
    float gapMs (float v)       { return 250.0f * v; }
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
    float waitMs (float v)      { return v < 0.005f ? 0.0f : 8000.0f * v * v; }
    float randHz (float v)      { return 0.05f * std::pow (400.0f, v); }
    float trateHz (float v)     { return 6.0f + 30.0f * v; }
}

static std::vector<ParamDef> build()
{
    // every parameter goes into its own slot, so the list always follows the enum's order
    std::vector<ParamDef> d ((size_t) NUM_PARAMS);
    auto C = [&] (int i, const std::string& id, const std::string& name, float def) { d[(size_t) i] = { id, name, false, def, {} }; };
    auto H = [&] (int i, const std::string& id, const std::string& name, int def, std::vector<std::string> ch) { d[(size_t) i] = { id, name, true, (float) def, std::move (ch) }; };
    const std::vector<std::string> offOn { "Off", "On" };

    C (SIZE, "size", "Size", 0.62f);
    C (DYN, "dyn", "Dynamics", 0.55f);
    C (MOTION, "motion", "Motion", 0.5f);
    C (SPACE, "space", "Space", 0.45f);
    C (VOLUME, "volume", "Output", 0.75f);
    C (MORPH, "morph", "Morph", 0.0f);

    H (ARRANGER, "arranger", "Arranger", 0, { "On", "Off" });
    H (MODE, "mode", "Mode", 0, { "Auto", "Tutti", "Melody", "Split" });
    H (ZONES, "zones", "Zones", 0, { "Ranges", "Split", "Unison" });
    H (ORCH, "orch", "Orchestra", 0, { "Full", "Strings", "Woodwinds", "Brass", "Strings + winds", "Strings + horns", "Strings + brass" });
    C (SPLIT, "split", "Split point", 0.5f);
    C (LAYERS, "layers", "Layers", 0.6f);
    H (STYLE, "style", "Style", 0, { "Romantic", "Cinematic", "Chamber", "Minimal" });
    H (VOICING, "voicing", "Voicing", 1, { "Close", "Open", "Wide" });
    C (DOUBLE, "double", "Doubling", 0.4f);
    C (LIFT, "lift", "Lift", 0.5f);
    H (OCTAVE, "octave", "Octave", 2, { "-2", "-1", "0", "+1", "+2" });

    H (LEGATO, "legato", "Legato", 1, { "Off", "Poly" });
    C (GLIDE, "glide", "Transition", 0.3f);
    C (DRAMA, "drama", "Drama", 0.35f);
    C (LGAP, "lgap", "Legato gap", 0.4f);

    H (HARM, "harm", "Harmonize", 0, { "Off", "Thirds", "Triads", "Full", "Tintinnabuli" });
    H (KEY, "key", "Key", 0, { "Auto", "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" });
    H (SCALE, "scale", "Scale", 0, { "Major", "Minor", "Dorian", "Mixolydian", "Harmonic minor", "Lydian" });
    H (CTR, "ctr", "Counter-line", 0, { "Off", "Violins II", "Violas", "Celli", "Woodwinds", "Horns", "Low brass" });
    H (CTRRATE, "ctrrate", "Counter rate", 1, { "1/4", "1/8", "1/8T", "1/16" });
    C (CTRMOVE, "ctrmove", "Counter motion", 0.5f);

    H (SHAPE, "shape", "Shape", 1, { "None", "Bloom", "Cascade", "Ripple", "Shimmer", "Swell", "Rise" });
    C (SPREAD, "spread", "Spread", 0.45f);
    H (SYNC, "sync", "Sync", 0, { "Free", "1/16", "1/8", "1/4" });
    C (DEPTH, "depth", "Depth", 0.6f);
    H (PEDAL, "pedal", "Pedal", 0, offOn);
    H (SUSPEND, "suspend", "Suspend", 0, offOn);
    C (HUMAN, "human", "Humanise", 0.35f);

    C (BREATH, "breath", "Breath", 0.55f);
    C (DRIFT, "drift", "Drift", 0.4f);
    C (VIB, "vib", "Vibrato", 0.5f);
    C (VIBDELAY, "vibdelay", "Vib delay", 0.35f);
    C (BOWING, "bowing", "Bowing", 0.5f);
    C (TUNING, "tuning", "Tuning", 0.3f);
    C (WEIGHT, "weight", "Weight", 0.4f);
    C (INTENSITY, "intensity", "Life intensity", 0.0f);

    C (COLOR, "color", "Colour", 0.5f);
    C (BODY, "body", "Body", 0.6f);
    C (AIR, "air", "Air", 0.2f);
    C (BITE, "bite", "Bite", 0.4f);
    C (ENS, "ens", "Detune", 0.5f);
    C (CHARACTER, "character", "Character", 0.5f);
    const std::vector<std::string> waves { "Saw", "Square", "Pulse", "Triangle", "Organ", "Glass", "Soft", "Hollow", "Thin", "Vox", "Bell", "Fifths", "Octaves", "Primes", "Cluster", "Dust", "Violin", "Cello", "Flute", "Oboe", "Clarinet", "Bassoon", "Horn", "Trumpet", "Drawn" };
    H (WAVE, "wave", "Wave", 0, waves);
    C (CUTOFF, "cutoff", "Cutoff", 1.0f);
    C (RESO, "reso", "Resonance", 0.0f);
    C (FENV, "fenv", "Filter env", 0.0f);
    C (FDECAY, "fdecay", "Filter decay", 0.45f);
    C (CHORUS, "chorus", "Chorus", 0.0f);
    C (DRIVE, "drive", "Drive", 0.0f);

    C (ATTACK, "attack", "Attack", 0.25f);
    C (SWELL, "swell", "Swell", 0.4f);
    C (SWELLTIME, "swelltime", "Swell time", 0.35f);
    C (RELEASE, "release", "Release", 0.4f);
    C (RANGE, "range", "Range", 0.65f);
    C (VEL, "vel", "Velocity", 0.5f);
    C (SHORTS, "shorts", "Shorts", 0.6f);
    C (SCOOP, "scoop", "Scoop", 0.5f);

    const char* secIds[kNumSections]   = { "v1", "v2", "va", "vc", "cb", "ww", "br", "tp", "lb", "so" };
    const char* secNames[kNumSections] = { "Violins I", "Violins II", "Violas", "Celli", "Basses", "Woodwinds", "Horns", "Trumpets", "Low brass", "Soloist" };
    const std::vector<std::string> techStrings { "Normale", "Flautando", "Col legno", "Tremolo", "Harmonics", "Pizzicato", "Trill 1/2", "Trill 1", "Rebow", "Whisper", "Air only", "Ice", "Ricochet", "Patter", "Frost", "Dragged wood", "Behind the bridge" };
    const std::vector<std::string> techWinds   { "Normale", "Flutter", "Breathy", "Growl", "Key clicks", "Trill 1/2", "Trill 1", "Air only", "Colour trill", "Whistle tones" };
    const std::vector<std::string> techBrass   { "Normale", "Flutter", "Growl", "Fall", "Cuivre", "Trill 1/2", "Trill 1", "Rip", "Air only", "Colour trill" };
    for (int s = 0; s < kNumSections; ++s)
    {
        const std::string id = secIds[s], nm = secNames[s];
        const bool strings = kSections[s].family == STRINGS, winds = kSections[s].family == WINDS;
        H (kTechIndex[s], "t_" + id, nm + " technique", 0, strings ? techStrings : (winds ? techWinds : techBrass));
        C (kTamtIndex[s], "ta_" + id, nm + " amount", 1.0f);
        C (kTposIndex[s], "tp_" + id, nm + (strings ? " bow position" : " embouchure"), 0.5f);
        C (kTrateIndex[s], "tr_" + id, nm + " rate", 0.45f);
        if (strings) H (kMuteIndex[s], "tm_" + id, nm + " mute", 0, { "Off", "Con sord", "Practice" });
        else if (! winds) H (kMuteIndex[s], "tm_" + id, nm + " mute", 0, { "Open", "Straight", "Cup", s == HN ? "Stopped" : "Harmon" });
        H (kFigIndex[s], "fig_" + id, nm + " figure", 0, { "Off", "Pulse", "Offbeat", "Gallop", "Syncopated", "Arp up", "Arp up-down", "Custom", "Portato", "Bariolage" });
        H (kFdivIndex[s], "fdiv_" + id, nm + " figure rate", 1, { "1/4", "1/8", "1/8T", "1/16", "1/16T" });
        C (kFlenIndex[s], "flen_" + id, nm + " figure length", 0.5f);
        C (kFshiftIndex[s], "fshift_" + id, nm + " figure shift", 0.0f);
        C (kLevelIndex[s], "lv_" + id, nm + " level", 0.8f);
        H (kCmIndex[s], "cm_" + id, nm + " chord motion", 0, { "Off", "Trill", "Flutter", "Alternate", "Glide", strings ? "Harmonics" : "Overtones" });
        C (kCdIndex[s], "cd_" + id, nm + " density", 0.5f);
        C (kCwIndex[s], "cw_" + id, nm + (strings ? " bow wander" : " colour wander"), 0.0f);
        const std::vector<std::string> longNotes { "Still", "Waves", "Evolve", "Episodes", "Sinking", "Blossom", "Feathered", "Sudden", "Fog", "Glass" };
        H (kLnIndex[s], "ln_" + id, nm + " long notes", 0, longNotes);
        H (kLmIndex[s], "ln2_" + id, nm + " long notes too", 0, longNotes);
        C (kLaIndex[s], "lna_" + id, nm + " long note amount", 0.5f);
        C (kLpIndex[s], "lnp_" + id, nm + " long note pace", 0.5f);
        C (kSyIndex[s], "sy_" + id, nm + " synth", 0.5f);
        C (kWpIndex[s], "wp_" + id, nm + " wave position", 0.5f);
        C (kFcIndex[s], "fc_" + id, nm + " cutoff", 0.5f);
        C (kFeIndex[s], "fe_" + id, nm + " filter env", 0.5f);
    }
    C (CMSPEED, "cmspeed", "Motion speed", 0.5f);
    H (TRILLS, "trills", "Trills", 0, { "Smart", "Fixed" });
    C (LNAMT, "lnamt", "Long note amount", 0.7f);
    C (LNSPEED, "lnspeed", "Long note speed", 0.5f);
    C (LNTOG, "lntogether", "Together", 0.35f);
    C (LNTOUCH, "lntouch", "Touch leads", 0.5f);
    H (LNSYNC, "lnsync", "Long notes follow", 0, { "Own time", "1/2 bar", "1 bar", "2 bars", "4 bars", "8 bars" });
    C (SFORZ, "sforz", "Sforzato", 0.5f);
    H (SYNLAY, "synlay", "Synth layers", 0, { "Blend", "Real start", "Synth start", "Real lows", "Synth lows", "Together" });
    C (SYNPOINT, "synpoint", "Handover", 0.5f);
    H (WAVEB, "waveb", "Second wave", 1, waves);
    C (WPOS, "wpos", "Wave position", 0.0f);
    C (WSPREAD, "wspread", "Wave spread", 0.0f);
    C (STRETCH, "stretch", "Stretch", 0.5f);
    C (SCATTER, "scatter", "Drift apart", 0.0f);
    C (UNFOLD, "unfold", "Unfold", 0.0f);
    H (UNFWAY, "unfway", "Unfold direction", 0, { "Upwards", "Downwards", "Scattered", "Rolling" });
    H (FTYPE, "ftype", "Filter type", 0, { "Lowpass 24", "Lowpass 12", "Highpass", "Bandpass", "Notch", "Vowel", "Comb" });
    C (FATT, "fatt", "Filter attack", 0.0f);
    C (FSUS, "fsus", "Filter sustain", 0.0f);
    C (FREL, "frel", "Filter release", 0.45f);
    C (FKEY, "fkey", "Filter follows key", 0.5f);
    C (AGE, "age", "Circuit age", 0.0f);
    C (FAULTS, "faults", "Faults", 0.0f);
    C (SAG, "sag", "Power sag", 0.0f);
    C (OPEN, "open", "Open", 0.0f);
    H (OPENBY, "openby", "Open moves", 0, { "By itself", "By hand" });
    H (FOGWAY, "fogway", "Fog drifts", 0, { "Both ways", "Up", "Down" });
    H (FOGSTEP, "fogstep", "Fog steps", 0, { "Free", "Quarter tones", "Semitones" });
    for (int i = 0; i < synth::kDrawn; ++i) C (HM0 + i, "hm" + std::to_string (i + 1), "Harmonic " + std::to_string (i + 1), synth::drawnDefault (i));

    // instruments
    std::vector<std::string> worlds;
    for (const char* w : world::kOrchestraNames) worlds.push_back (w);
    H (WORLD, "world", "Instruments", 0, worlds);
    H (WORLD2, "world2", "Morph to", 1, worlds);
    C (WMORPH, "wmorph", "Instrument morph", 0.0f);
    C (IDIOM, "idiom", "Playing style", 0.5f);
    C (HETERO, "hetero", "Loose unison", 0.0f);
    H (OVERTONE, "overtone", "Overtones", 0, { "Played", "Wandering", "Off" });
    std::vector<std::string> instr { "As the orchestra" };
    for (const auto& i : world::defs()) instr.push_back (i.name);
    for (int s = 0; s < kNumSections; ++s)
    {
        const std::string id = kSections[s].id, nm = kSections[s].name;
        H (kInIndex[s], "in_" + id, nm + " instrument", 0, instr);
        H (kImIndex[s], "im_" + id, nm + " morphs to", 0, instr);
    }
    C (VOWEL, "vowel", "Vowel", 0.6f);
    C (RINGING, "ringing", "Ringing strings", 0.5f);
    C (BUZZ, "buzz", "Buzzing bridge", 0.5f);
    H (DRONES, "drones", "Drones", 0, { "Low key", "Key note", "Off" });
    C (LILT, "lilt", "Lilt", 0.0f);
    H (SOLOIST, "soloist", "Soloist", 0, { "Off", "Top note", "Newest note" });
    C (ROOMFOR, "roomfor", "Room for the soloist", 0.5f);
    C (FORESIGHT, "foresight", "Foresight", 0.5f);
    C (WALKIN, "walkin", "Walk-ins", 0.0f);

    std::vector<std::string> scales;
    for (const auto& t : tuning::presets()) scales.push_back (t.name);
    H (TSCALE, "tscale", "Tuning scale", 0, scales);
    H (TROOT, "troot", "Tuning root", 0, { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" });
    C (TUNEMIX, "tunemix", "Tuning amount", 1.0f);
    static const char* noteNames[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    for (int i = 0; i < 12; ++i) C (TU0 + i, "tu_" + std::to_string (i), std::string ("Tune ") + noteNames[i], 0.5f);

    C (FSWING, "fswing", "Swing", 0.0f);
    C (FACCENT, "faccent", "Accent", 0.5f);
    C (FDYN, "fdyn", "Figures follow dynamics", 0.0f);

    H (ROOM, "room", "Room", 1, { "Studio", "Hall", "Cathedral" });
    C (DECAY, "decay", "Decay", 0.45f);
    C (PREDELAY, "predelay", "Pre-delay", 0.2f);
    C (DISTANCE, "distance", "Distance", 0.3f);
    C (WIDTH, "width", "Width", 0.75f);
    C (BLEED, "bleed", "Bleed", 0.3f);
    C (MIX, "mix", "Hall mix", 0.35f);

    for (int l = 0; l < 4; ++l)
    {
        const std::string p = "lfo" + std::to_string (l + 1);
        const std::string n = "LFO " + std::to_string (l + 1);
        const int b = kLfoBase[l];
        H (b, p + "_shape", n + " shape", 0, { "Sine", "Triangle", "Saw", "Square", "S&H", "Drift", "Drawn" });
        C (b + 1, p + "_rate", n + " rate", l == 0 ? 0.45f : (l == 1 ? 0.3f : (l == 2 ? 0.6f : 0.5f)));
        H (b + 2, p + "_sync", n + " sync", 0, { "Free", "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "4 bars", "8 bars", "1/8 T", "1/4 T", "1/2 T", "1/8 D", "1/4 D", "1/2 D" });
        C (b + 3, p + "_spread", n + " spread", 0.5f);
        C (b + 4, p + "_fade", n + " fade", 0.0f);
        H (b + 5, p + "_retrig", n + " retrigger", 0, { "Free", "Note", "Once" });
        C (LPHASE0 + l, p + "_phase", n + " start", 0.0f);
        C (LSMOOTH0 + l, p + "_smooth", n + " smooth", 0.0f);
    }
    for (int e = 0; e < 3; ++e)
    {
        const std::string p = "env" + std::to_string (e + 1);
        const std::string n = "Env " + std::to_string (e + 1);
        const int b = kEnvBase[e];
        C (b, p + "_a", n + " attack", 0.35f);
        C (b + 1, p + "_d", n + " decay", 0.55f);
        C (b + 2, p + "_s", n + " sustain", 0.6f);
        C (b + 3, p + "_r", n + " release", 0.5f);
        C (EWAIT0 + e, p + "_wait", n + " wait", 0.0f);
        C (EBEND0 + e, p + "_bend", n + " bend", 0.5f);
        H (ELOOP0 + e, p + "_loop", n + " repeat", 0, { "Off", "On" });
    }
    H (STEP_LEN, "step_len", "Steps", 14, { "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16" });
    C (STEP_SPREAD, "step_spread", "Steps spread", 0.0f);
    C (DICE_SPREAD, "dice_spread", "Dice spread", 0.5f);
    H (TURNS, "turns_n", "Turns", 0, { "Two", "Three", "Four", "Six", "Eight" });
    for (int i = 0; i < 4; ++i) C (MACRO1 + i, "macro" + std::to_string (i + 1), "Macro " + std::to_string (i + 1), 0.0f);
    C (LOUD_RISE, "loud_rise", "Loudness rise", 0.45f);
    C (LOUD_FALL, "loud_fall", "Loudness fall", 0.65f);
    C (RND_RATE, "rnd_rate", "Random rate", 0.4f);
    C (RND_SMOOTH, "rnd_smooth", "Random smooth", 0.7f);
    C (RND_SPREAD, "rnd_spread", "Random spread", 0.8f);
    H (STEP_RATE, "step_rate", "Steps rate", 1, { "1/16", "1/8", "1/4", "1/2", "1 bar", "2 bars", "1/8 T", "1/4 T", "1/32" });
    C (STEP_GLIDE, "step_glide", "Steps glide", 0.2f);
    for (int i = 0; i < 16; ++i)
    {
        float v = 0.5f + 0.38f * std::sin (i * 0.95f) * (i % 4 == 0 ? 1.0f : 0.7f);
        C (STEP0 + i, "step" + std::to_string (i + 1), "Step " + std::to_string (i + 1), v);
    }
    for (const auto& p : d)
        if (p.id.empty()) std::fprintf (stderr, "syntkiestra: a parameter slot was left empty\n");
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
        case LGAP: return v < 0.004f ? std::string ("Touching only") : ms (conv::gapMs (v));
        case CHARACTER: return v < 0.48f ? "Orchestra " + std::to_string ((int) std::lround ((0.5f - v) * 200.0f)) + "%" : v > 0.52f ? "Synth " + std::to_string ((int) std::lround ((v - 0.5f) * 200.0f)) + "%" : std::string ("Neutral");
        case CUTOFF:
        {
            const float hz = synth::cutoffHz (v);
            if (v > 0.995f) return "Open";
            if (hz < 1000.0f) std::snprintf (b, sizeof b, "%.0f Hz", hz); else std::snprintf (b, sizeof b, "%.1f kHz", hz / 1000.0f);
            return std::string (b);
        }
        case FDECAY: return ms (synth::decayMs (v));
        case FATT: return ms (3.0f * std::pow (2.0f, v * 10.0f));
        case FREL: return ms (15.0f * std::pow (2.0f, v * 8.0f));
        case SYNPOINT: return v < 0.0f ? "" : ms (synth::pointMs (v)) + " / " + std::to_string ((int) std::lround (synth::pointHz (v))) + " Hz";
        case UNFOLD: if (v < 0.005f) return "Off"; std::snprintf (b, sizeof b, "%.1f s", 0.4f * std::pow (40.0f, v)); return b;
        case STRETCH: if (std::fabs (v - 0.5f) < 0.002f) return "In tune"; std::snprintf (b, sizeof b, v > 0.5f ? "Stretched %d" : "Squeezed %d", (int) std::lround (std::fabs (v - 0.5f) * 200.0f)); return b;
        case INTENSITY: std::snprintf (b, sizeof b, "x%.1f", synth::intensity (v)); return std::string (b);
        case SPLIT:
        {   // Ableton names: middle C is C3
            static const char* nn[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            const int n = direct::splitNote (v);
            return std::string (nn[n % 12]) + std::to_string (n / 12 - 2);
        }
        case FDYN: if (v < 0.01f) return "Off"; std::snprintf (b, sizeof b, "Above %d%%", (int) std::lround (v * 100.0f)); return b;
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
        case VOWEL:
        {
            static const char* vw[6] = { "mm", "oo", "oh", "ah", "eh", "ee" };
            const float x = v * 5.0f; const int a = std::min (4, (int) x), pc = (int) std::lround ((x - (float) a) * 100.0f);
            if (pc < 8) return vw[a];
            if (pc > 92) return vw[a + 1];
            return std::string (vw[a]) + " to " + vw[a + 1] + " " + std::to_string (pc) + "%";
        }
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
    if (inList (i, kLevelIndex))
    {
        if (v <= 0.001f) return "-inf dB";
        std::snprintf (b, sizeof b, "%+.1f dB", 40.0f * std::log10 (v / 0.8f)); return b;
    }
    if (inList (i, kFcIndex)) { std::snprintf (b, sizeof b, "%+.1f oct", (v - 0.5f) * 8.0f); return b; }
    if (inList (i, kSyIndex) || inList (i, kWpIndex) || inList (i, kFeIndex)) { std::snprintf (b, sizeof b, "%+d%%", (int) std::lround ((v - 0.5f) * 200.0f)); return b; }
    if (i >= TU0 && i <= TU11) { std::snprintf (b, sizeof b, "%+.0f cents", tuneCents (v)); return b; }
    if (inList (i, kTrateIndex)) { std::snprintf (b, sizeof b, "%.1f Hz", conv::trateHz (v) * (i == TRATE0 || i == TRATE1 || i == TRATE2 || i == TRATE3 || i == TRATE4 || i == TRATE9 ? conv::kTremolo : conv::kFlutter)); return b; }   // as tremolo, or as flutter tongue
    if (i == TPOS0 || i == TPOS1 || i == TPOS2 || i == TPOS3 || i == TPOS4 || i == TPOS9)
    {
        if (v < 0.47f) std::snprintf (b, sizeof b, "Sul tasto %d", (int) std::lround ((0.5f - v) * 200));
        else if (v > 0.53f) std::snprintf (b, sizeof b, "Sul pont %d", (int) std::lround ((v - 0.5f) * 200));
        else std::snprintf (b, sizeof b, "Normale");
        return b;
    }
    if (i == LFO0_RATE || i == LFO1_RATE || i == LFO2_RATE || i == LFO3_RATE) { std::snprintf (b, sizeof b, "%.2f Hz", conv::lfoHz (v)); return b; }
    if (i == RND_RATE) { std::snprintf (b, sizeof b, "%.2f Hz", conv::randHz (v)); return b; }
    if (i == ENV0_A || i == ENV0_D || i == ENV0_R || i == ENV1_A || i == ENV1_D || i == ENV1_R || i == ENV2_A || i == ENV2_D || i == ENV2_R || i == LOUD_RISE || i == LOUD_FALL) return ms (conv::envMs (v));
    if (i >= EWAIT0 && i <= EWAIT2) return v < 0.005f ? std::string ("Off") : ms (conv::waitMs (v));
    if (i == LFO0_FADE || i == LFO1_FADE || i == LFO2_FADE || i == LFO3_FADE) { std::snprintf (b, sizeof b, "%.1f s", v * 5.0f); return b; }
    if (inList (i, kFshiftIndex)) { std::snprintf (b, sizeof b, "+%d steps", (int) std::lround (v * 7.0f)); return b; }
    std::snprintf (b, sizeof b, "%d%%", (int) std::lround (v * 100.0f));
    return b;
}
} // namespace sk
