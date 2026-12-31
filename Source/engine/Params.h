// syntkiestra: parameter table shared by the engine, the plugin wrapper and the web UI.
// Every id here matches the id used by ui/index.html. Values are stored normalised (0..1)
// for continuous parameters and as an index for choice parameters.
//
// Hosts find parameters by id (VST3 ids are hashes of these strings), so the order below only
// decides how they are listed in the host. It's grouped the way the pages are, section by section.
#pragma once
#include <cmath>
#include <string>
#include <vector>

namespace sk
{
constexpr int kNumSections = 10;   // the tenth is the soloist

enum P : int
{
    // macros
    SIZE, DYN, MOTION, SPACE, VOLUME, MORPH,
    // arrange
    ARRANGER, MODE, STYLE, VOICING, DOUBLE, LIFT, OCTAVE,
    // playing directly, like a tutti patch: zones, which sections, split point, layers by dynamics
    ZONES, ORCH, SPLIT, LAYERS,
    // legato
    LEGATO, GLIDE, DRAMA, LGAP,
    // harmony: harmonize and counter-lines
    HARM, KEY, SCALE, CTR, CTRRATE, CTRMOVE,
    // gesture
    SHAPE, SPREAD, SYNC, DEPTH, PEDAL, SUSPEND, HUMAN,
    // life
    BREATH, DRIFT, VIB, VIBDELAY, BOWING, TUNING, WEIGHT, INTENSITY,
    // tone
    COLOR, BODY, AIR, BITE, ENS,
    // synth: from more orchestral to a synth, waveform, filter with envelope, chorus, drive
    CHARACTER, WAVE, CUTOFF, RESO, FENV, FDECAY, CHORUS, DRIVE,
    // shape
    ATTACK, SWELL, SWELLTIME, RELEASE, RANGE, VEL, SHORTS, SCOOP,
    // technique, section by section: technique, amount, bow position or embouchure, rate, mute
    TECH0, TAMT0, TPOS0, TRATE0, MUTE0,
    TECH1, TAMT1, TPOS1, TRATE1, MUTE1,
    TECH2, TAMT2, TPOS2, TRATE2, MUTE2,
    TECH3, TAMT3, TPOS3, TRATE3, MUTE3,
    TECH4, TAMT4, TPOS4, TRATE4, MUTE4,
    TECH5, TAMT5, TPOS5, TRATE5,
    TECH6, TAMT6, TPOS6, TRATE6, MUTE6,
    TECH7, TAMT7, TPOS7, TRATE7, MUTE7,
    TECH8, TAMT8, TPOS8, TRATE8, MUTE8,
    // figures, section by section: pattern, step length, stroke length, shift
    FIG0, FDIV0, FLEN0, FSHIFT0,
    FIG1, FDIV1, FLEN1, FSHIFT1,
    FIG2, FDIV2, FLEN2, FSHIFT2,
    FIG3, FDIV3, FLEN3, FSHIFT3,
    FIG4, FDIV4, FLEN4, FSHIFT4,
    FIG5, FDIV5, FLEN5, FSHIFT5,
    FIG6, FDIV6, FLEN6, FSHIFT6,
    FIG7, FDIV7, FLEN7, FSHIFT7,
    FIG8, FDIV8, FLEN8, FSHIFT8,
    FSWING, FACCENT, FDYN,
    // texture, section by section: chord motion, density, wander
    CM0, CD0, CW0,
    CM1, CD1, CW1,
    CM2, CD2, CW2,
    CM3, CD3, CW3,
    CM4, CD4, CW4,
    CM5, CD5, CW5,
    CM6, CD6, CW6,
    CM7, CD7, CW7,
    CM8, CD8, CW8,
    CMSPEED, TRILLS,
    // long notes, section by section, how much and how fast
    LN0, LN1, LN2, LN3, LN4, LN5, LN6, LN7, LN8, LNAMT, LNSPEED,
    // instruments: which orchestra, a second one to morph to, and exceptions for single sections
    WORLD, WORLD2, WMORPH, IDIOM, HETERO, OVERTONE, VOWEL, RINGING, BUZZ, DRONES, LILT,
    IN0, IN1, IN2, IN3, IN4, IN5, IN6, IN7, IN8,
    IM0, IM1, IM2, IM3, IM4, IM5, IM6, IM7, IM8,
    // tuning: a scale, its root, how much of it, and twelve offsets of your own
    TSCALE, TROOT, TUNEMIX,
    TU0, TU1, TU2, TU3, TU4, TU5, TU6, TU7, TU8, TU9, TU10, TU11,
    // hall
    ROOM, DECAY, PREDELAY, DISTANCE, WIDTH, BLEED, MIX,
    // mix: section levels
    LV0, LV1, LV2, LV3, LV4, LV5, LV6, LV7, LV8,
    // modulators
    LFO0_SHAPE, LFO0_RATE, LFO0_SYNC, LFO0_SPREAD, LFO0_FADE, LFO0_RETRIG,
    LFO1_SHAPE, LFO1_RATE, LFO1_SYNC, LFO1_SPREAD, LFO1_FADE, LFO1_RETRIG,
    LFO2_SHAPE, LFO2_RATE, LFO2_SYNC, LFO2_SPREAD, LFO2_FADE, LFO2_RETRIG,
    ENV0_A, ENV0_D, ENV0_S, ENV0_R,
    ENV1_A, ENV1_D, ENV1_S, ENV1_R,
    RND_RATE, RND_SMOOTH, RND_SPREAD,
    STEP_RATE, STEP_GLIDE,
    STEP0, STEP1, STEP2, STEP3, STEP4, STEP5, STEP6, STEP7,
    STEP8, STEP9, STEP10, STEP11, STEP12, STEP13, STEP14, STEP15,
    // the soloist: a seat of its own, with everything the other seats have
    TECH9, TAMT9, TPOS9, TRATE9, MUTE9, FIG9, FDIV9, FLEN9, FSHIFT9, CM9, CD9, CW9, LN9, IN9, IM9, LV9,
    SOLOIST, ROOMFOR,
    // knowing what comes: how far the players shape towards it, and how often inner voices walk into the next chord
    FORESIGHT, WALKIN,
    // textures: a second thing to do with a long note, how much and how fast section by section, and for everyone how much
    // the players listen to each other, how far the finger leads them, and whether they follow the tempo
    LM0, LM1, LM2, LM3, LM4, LM5, LM6, LM7, LM8, LM9,
    LA0, LA1, LA2, LA3, LA4, LA5, LA6, LA7, LA8, LA9,
    LP0, LP1, LP2, LP3, LP4, LP5, LP6, LP7, LP8, LP9,
    LNTOG, LNTOUCH, LNSYNC,
    SFORZ,          // how far a hard strike jumps out of the note that is held after it
    // the synth: how it shares a note with the instrument, a second wave and the way to it, harmonics that misbehave,
    // kinds of filter with a whole envelope, circuits that aren't quite stable, and all that matters section by section
    SYNLAY, SYNPOINT, WAVEB, WPOS, WSPREAD, STRETCH, SCATTER, UNFOLD, UNFWAY, FTYPE, FATT, FSUS, FREL, FKEY, AGE, FAULTS, SAG,
    SY0, SY1, SY2, SY3, SY4, SY5, SY6, SY7, SY8, SY9,
    WP0, WP1, WP2, WP3, WP4, WP5, WP6, WP7, WP8, WP9,
    FC0, FC1, FC2, FC3, FC4, FC5, FC6, FC7, FC8, FC9,
    FE0, FE1, FE2, FE3, FE4, FE5, FE6, FE7, FE8, FE9,
    HM0, HM31 = HM0 + 31,   // the harmonics drawn by hand
    // one fader for everything that unfolds in time, and whether it leads or everything keeps its own clock; where fog drifts, and by what steps
    OPEN, OPENBY, FOGWAY, FOGSTEP,
    // a fourth LFO, where each wave begins and how round its corners are; a third envelope, the wait before each, how its rise bends and whether it repeats
    LFO3_SHAPE, LFO3_RATE, LFO3_SYNC, LFO3_SPREAD, LFO3_FADE, LFO3_RETRIG,
    LPHASE0, LPHASE1, LPHASE2, LPHASE3, LSMOOTH0, LSMOOTH1, LSMOOTH2, LSMOOTH3,
    ENV2_A, ENV2_D, ENV2_S, ENV2_R,
    EWAIT0, EWAIT1, EWAIT2, EBEND0, EBEND1, EBEND2, ELOOP0, ELOOP1, ELOOP2,
    // how many steps, and how far the players are apart in them; dice, turns, knobs of your own, how the loudness is followed
    STEP_LEN, STEP_SPREAD, DICE_SPREAD, TURNS, MACRO1, MACRO2, MACRO3, MACRO4, LOUD_RISE, LOUD_FALL,
    NUM_PARAMS
};

constexpr int kLfoBase[4] = { LFO0_SHAPE, LFO1_SHAPE, LFO2_SHAPE, LFO3_SHAPE };   // shape, rate, sync, spread, fade, retrigger
constexpr int kEnvBase[3] = { ENV0_A, ENV1_A, ENV2_A };

struct ParamDef
{
    std::string id;
    std::string name;
    bool isChoice = false;
    float def = 0.0f;                  // normalised default, or default index for choices
    std::vector<std::string> choices;  // empty for continuous parameters
};

const std::vector<ParamDef>& paramDefs();
int paramIndex (const std::string& id);              // -1 if unknown
std::string formatParam (int index, float value);    // human readable, used for host display

// Unit conversions, identical to the UI's display formulas.
namespace conv
{
    float glideMs (float v);         // legato transition time (for a fifth)
    float gapMs (float v);           // longest silence that still counts as legato
    float liftDb (float v);
    float spreadMs (float v);
    float vibDelayMs (float v);
    float attackMs (float v);
    float swellTimeS (float v);
    float releaseMs (float v);
    float rangeDb (float v);
    float decayS (float v);
    float predelayMs (float v);
    float distanceM (float v);
    float levelGain (float v);       // section level, 0.8 = unity
    float volumeDb (float v);        // -inf below 0.001
    float lfoHz (float v);
    float envMs (float v);
    float waitMs (float v);          // before an envelope rises
    float randHz (float v);
    float trateHz (float v);
    constexpr float kTremolo = 0.64f, kFlutter = 1.46f, kTrill = 0.35f;   // what the rate means for each: 12.5 strokes, 28 rolls of the tongue, 7 trills a second in the middle
}

constexpr int kTechIndex[kNumSections]  = { TECH0, TECH1, TECH2, TECH3, TECH4, TECH5, TECH6, TECH7, TECH8, TECH9 };
constexpr int kTamtIndex[kNumSections]  = { TAMT0, TAMT1, TAMT2, TAMT3, TAMT4, TAMT5, TAMT6, TAMT7, TAMT8, TAMT9 };
constexpr int kTposIndex[kNumSections]  = { TPOS0, TPOS1, TPOS2, TPOS3, TPOS4, TPOS5, TPOS6, TPOS7, TPOS8, TPOS9 };
constexpr int kTrateIndex[kNumSections] = { TRATE0, TRATE1, TRATE2, TRATE3, TRATE4, TRATE5, TRATE6, TRATE7, TRATE8, TRATE9 };
constexpr int kMuteIndex[kNumSections]  = { MUTE0, MUTE1, MUTE2, MUTE3, MUTE4, -1, MUTE6, MUTE7, MUTE8, MUTE9 };
constexpr int kLevelIndex[kNumSections] = { LV0, LV1, LV2, LV3, LV4, LV5, LV6, LV7, LV8, LV9 };
constexpr int kFigIndex[kNumSections]   = { FIG0, FIG1, FIG2, FIG3, FIG4, FIG5, FIG6, FIG7, FIG8, FIG9 };
constexpr int kFdivIndex[kNumSections]  = { FDIV0, FDIV1, FDIV2, FDIV3, FDIV4, FDIV5, FDIV6, FDIV7, FDIV8, FDIV9 };
constexpr int kFlenIndex[kNumSections]  = { FLEN0, FLEN1, FLEN2, FLEN3, FLEN4, FLEN5, FLEN6, FLEN7, FLEN8, FLEN9 };
constexpr int kFshiftIndex[kNumSections] = { FSHIFT0, FSHIFT1, FSHIFT2, FSHIFT3, FSHIFT4, FSHIFT5, FSHIFT6, FSHIFT7, FSHIFT8, FSHIFT9 };
constexpr int kCmIndex[kNumSections]    = { CM0, CM1, CM2, CM3, CM4, CM5, CM6, CM7, CM8, CM9 };
constexpr int kCdIndex[kNumSections]    = { CD0, CD1, CD2, CD3, CD4, CD5, CD6, CD7, CD8, CD9 };
constexpr int kCwIndex[kNumSections]    = { CW0, CW1, CW2, CW3, CW4, CW5, CW6, CW7, CW8, CW9 };
constexpr int kLnIndex[kNumSections]    = { LN0, LN1, LN2, LN3, LN4, LN5, LN6, LN7, LN8, LN9 };
constexpr int kLmIndex[kNumSections]    = { LM0, LM1, LM2, LM3, LM4, LM5, LM6, LM7, LM8, LM9 };
constexpr int kLaIndex[kNumSections]    = { LA0, LA1, LA2, LA3, LA4, LA5, LA6, LA7, LA8, LA9 };
constexpr int kLpIndex[kNumSections]    = { LP0, LP1, LP2, LP3, LP4, LP5, LP6, LP7, LP8, LP9 };
constexpr int kInIndex[kNumSections]    = { IN0, IN1, IN2, IN3, IN4, IN5, IN6, IN7, IN8, IN9 };   // 0: as the orchestra, then world::Id + 1
constexpr int kImIndex[kNumSections]    = { IM0, IM1, IM2, IM3, IM4, IM5, IM6, IM7, IM8, IM9 };

constexpr int kSyIndex[kNumSections]    = { SY0, SY1, SY2, SY3, SY4, SY5, SY6, SY7, SY8, SY9 };
constexpr int kWpIndex[kNumSections]    = { WP0, WP1, WP2, WP3, WP4, WP5, WP6, WP7, WP8, WP9 };
constexpr int kFcIndex[kNumSections]    = { FC0, FC1, FC2, FC3, FC4, FC5, FC6, FC7, FC8, FC9 };
constexpr int kFeIndex[kNumSections]    = { FE0, FE1, FE2, FE3, FE4, FE5, FE6, FE7, FE8, FE9 };

constexpr float tuneCents (float v) { return (v - 0.5f) * 200.0f; }   // own offsets, -100 .. +100

template <size_t N>
constexpr bool inList (int i, const int (&list)[N]) { for (size_t k = 0; k < N; ++k) if (list[k] == i) return true; return false; }

// Technique choice indices per family
namespace tech
{
    enum Strings { S_NORMALE, S_FLAUTANDO, S_COLLEGNO, S_TREMOLO, S_HARMONICS, S_PIZZ, S_TRILL_H, S_TRILL_W, S_REBOW, S_WHISPER, S_AIR, S_ICE, S_RICOCHET, S_PATTER,
                   S_FROST, S_DRAGGED, S_BEHIND };   // harmonics in tremolo; the wood of the bow drawn along the string; behind the bridge
    enum Winds   { W_NORMALE, W_FLUTTER, W_BREATHY, W_GROWL, W_CLICKS, W_TRILL_H, W_TRILL_W, W_AIR, W_COLOUR, W_WHISTLE };
    enum Brass   { B_NORMALE, B_FLUTTER, B_GROWL, B_FALL, B_CUIVRE, B_TRILL_H, B_TRILL_W, B_RIP, B_AIR, B_COLOUR };
    enum BrassMute { M_OPEN, M_STRAIGHT, M_CUP, M_HARMON };

    // Keyswitches: nine slots, mapped to the closest technique of each family
    constexpr int kKeyswitches = 9;
    constexpr int kKeyswitchMap[kKeyswitches][3] = {
        { S_NORMALE,   W_NORMALE,  B_NORMALE },   // normale
        { S_FLAUTANDO, W_BREATHY,  B_NORMALE },   // flautando / breathy
        { S_TREMOLO,   W_FLUTTER,  B_FLUTTER },   // tremolo / flutter tongue
        { S_PIZZ,      W_CLICKS,   B_NORMALE },   // pizzicato / key clicks
        { S_HARMONICS, W_NORMALE,  B_NORMALE },   // harmonics
        { S_COLLEGNO,  W_GROWL,    B_GROWL },     // col legno / growl
        { S_TRILL_H,   W_TRILL_H,  B_TRILL_H },   // trill, half step
        { S_TRILL_W,   W_TRILL_W,  B_TRILL_W },   // trill, whole step
        { S_REBOW,     W_NORMALE,  B_RIP },       // rebow / rip
    };
    // the quiet ones: how an instrument of another family plays them, and what the strip in the interface sets
    constexpr int kTextures = 10;
    constexpr int kTextureMap[kTextures][3] = {
        { S_WHISPER,   W_BREATHY,  B_AIR },       // whisper
        { S_AIR,       W_AIR,      B_AIR },       // air only
        { S_ICE,       W_WHISTLE,  B_NORMALE },   // ice / whistle tones
        { S_RICOCHET,  W_NORMALE,  B_NORMALE },   // ricochet
        { S_PATTER,    W_FLUTTER,  B_NORMALE },   // patter
        { S_NORMALE,   W_COLOUR,   B_COLOUR },    // colour trill
        { S_NORMALE,   W_WHISTLE,  B_NORMALE },   // whistle tones
        { S_FROST,     W_FLUTTER,  B_FLUTTER },   // harmonics in tremolo
        { S_DRAGGED,   W_BREATHY,  B_AIR },       // dragged wood
        { S_BEHIND,    W_WHISTLE,  B_NORMALE },   // behind the bridge
    };
}

// Ostinato figures: 16-step patterns (bit i = step i). CUSTOM uses the pattern drawn for the section.
// Playing with the arranger off: every note goes to the sections whose zone covers it
namespace direct
{
    enum Arranger { ON, OFF };
    enum Zones { RANGES, SPLIT, UNISON };
    enum Orch { FULL, STRINGS_ONLY, WINDS_ONLY, BRASS_ONLY, STRINGS_WINDS, STRINGS_HORNS, STRINGS_BRASS, kOrchCount };
    inline int splitNote (float v) { return 36 + (int) (v * 48.0f + 0.5f); }   // C1..C5 in Ableton naming (MIDI 36..84)
}

// Synth side of the tone
namespace synth
{
    enum Wave { SAW, SQUARE, PULSE, TRIANGLE, ORGAN, GLASS, SOFT, HOLLOW, THIN, VOX, BELL, FIFTHS, OCTAVES, PRIMES, CLUSTER, DUST,
                VIOLIN_TONE, CELLO_TONE, FLUTE_TONE, OBOE_TONE, CLARINET_TONE, BASSOON_TONE, HORN_TONE, TRUMPET_TONE, kWaves, DRAWN = kWaves };
    enum Layers { BLEND, REAL_START, SYNTH_START, REAL_LOWS, SYNTH_LOWS, TOGETHER };   // how an instrument and a synth share a note
    enum Filter { LP24, LP12, HP24, BP, NOTCH, VOWEL, COMB };
    enum Unfold { UPWARDS, DOWNWARDS, SCATTERED, ROLLING };
    constexpr int kDrawn = 32;
    inline float pointMs (float v) { return 25.0f * std::pow (400.0f, v); }              // 25 ms .. 10 s: when one takes over from the other
    inline float pointHz (float v) { return 80.0f * std::pow (100.0f, v); }              // 80 Hz .. 8 kHz: where one ends and the other begins
    inline float drawnDefault (int k) { return std::max (0.0f, 1.0f - 0.13f * std::log2 ((float) (k + 1)) - (k % 2 == 1 ? 0.15f : 0.0f)); }
    inline float cutoffHz (float v) { return 40.0f * std::pow (2.0f, v * 9.0f); }       // 40 Hz .. 20 kHz
    inline float decayMs (float v) { return 15.0f * std::pow (2.0f, v * 8.0f); }        // 15 ms .. 3.8 s
    inline float intensity (float v) { return 1.0f + 3.0f * v * v; }                    // life x1 .. x4
}

// Chord motion: players move between the notes of the chord you hold
namespace texture
{
    enum { OFF, TRILL, FLUTTER, ALTERNATE, GLIDE, HARMONICS };
    enum Trills { SMART, FIXED };
}

// Long notes: what a player does with a note that is simply held
namespace longnote { enum { STILL, WAVES, EVOLVE, EPISODES, SINKING, BLOSSOM, FEATHERED, SUDDEN, FOG, GLASS }; inline float speed (float v) { return std::pow (2.0f, (v - 0.5f) * 4.0f); } }

namespace soloist { enum { OFF, TOP, NEWEST }; }   // which note is the soloist's
namespace drone { enum { LOW, KEY, OFF }; }   // what the drones of pipes and hurdy-gurdies stand on
namespace overtone { enum { PLAYED, WANDER, OFF }; }   // where the throat singers' melody comes from

namespace figure
{
    enum { OFF, PULSE, OFFBEAT, GALLOP, SYNCOPATED, ARP_UP, ARP_UPDOWN, CUSTOM, PORTATO, BARIOLAGE };
    constexpr int kCount = 10;
    constexpr unsigned kPattern[kCount] = { 0x0000u, 0xFFFFu, 0xAAAAu, 0xDDDDu, 0x4949u, 0xFFFFu, 0xFFFFu, 0x0000u, 0xFFFFu, 0xFFFFu };
    constexpr double kStepBeats[5] = { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0 };   // 1/4, 1/8, 1/8T, 1/16, 1/16T
}

// Harmony: scales as semitone sets from the tonic
namespace harmony
{
    enum Harm { H_OFF, H_THIRDS, H_TRIADS, H_FULL, H_TINTINNABULI };
    enum Scale { MAJOR, MINOR, DORIAN, MIXOLYDIAN, HARMONIC_MINOR, LYDIAN };
    constexpr int kScales = 6;
    constexpr int kScale[kScales][7] = {
        { 0, 2, 4, 5, 7, 9, 11 },   // major
        { 0, 2, 3, 5, 7, 8, 10 },   // natural minor
        { 0, 2, 3, 5, 7, 9, 10 },   // dorian
        { 0, 2, 4, 5, 7, 9, 10 },   // mixolydian
        { 0, 2, 3, 5, 7, 8, 11 },   // harmonic minor
        { 0, 2, 4, 6, 7, 9, 11 },   // lydian
    };
    // counter-line section choices (index into the parameter's list) -> section index
    constexpr int kCounterSections = 7;
    constexpr int kCounterSection[kCounterSections] = { -1, 1, 2, 3, 5, 6, 8 };   // off, violins ii, violas, celli, woodwinds, horns, low brass
}
} // namespace sk
