// syntkiestra: parameter table shared by the engine, the plugin wrapper and the web UI.
// Every id here matches the id used by ui/index.html. Values are stored normalised (0..1)
// for continuous parameters and as an index for choice parameters.
#pragma once
#include <string>
#include <vector>

namespace sk
{
enum P : int
{
    // arrange
    MODE, STYLE, VOICING, DOUBLE, LEGATO, GLIDE, LIFT,
    // gesture
    SHAPE, SPREAD, SYNC, DEPTH, PEDAL, SUSPEND, HUMAN,
    // life
    BREATH, DRIFT, VIB, VIBDELAY, BOWING, TUNING, WEIGHT,
    // tone
    COLOR, BODY, AIR, BITE, ENS, OCTAVE,
    // shape
    ATTACK, SWELL, SWELLTIME, RELEASE, RANGE, VEL,
    // hall
    ROOM, DECAY, PREDELAY, DISTANCE, WIDTH, BLEED, MIX,
    // mix: section levels
    LV0, LV1, LV2, LV3, LV4, LV5, LV6,
    // macros and output
    SIZE, DYN, MOTION, SPACE, VOLUME,
    // technique: per section technique, amount, position, rate
    TECH0, TECH1, TECH2, TECH3, TECH4, TECH5, TECH6,
    TAMT0, TAMT1, TAMT2, TAMT3, TAMT4, TAMT5, TAMT6,
    TPOS0, TPOS1, TPOS2, TPOS3, TPOS4, TPOS5, TPOS6,
    TRATE0, TRATE1, TRATE2, TRATE3, TRATE4, TRATE5, TRATE6,
    // mutes (strings and brass; woodwinds have none)
    MUTE0, MUTE1, MUTE2, MUTE3, MUTE4, MUTE6,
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
    // added in 1.1 (appended, so sessions saved with 1.0 keep their values)
    SHORTS, SCOOP,
    FIG0, FIG1, FIG2, FIG3, FIG4, FIG5, FIG6,           // ostinato pattern per section
    FDIV0, FDIV1, FDIV2, FDIV3, FDIV4, FDIV5, FDIV6,    // step length
    FLEN0, FLEN1, FLEN2, FLEN3, FLEN4, FLEN5, FLEN6,    // stroke length
    FSHIFT0, FSHIFT1, FSHIFT2, FSHIFT3, FSHIFT4, FSHIFT5, FSHIFT6,
    FSWING, FACCENT,
    NUM_PARAMS
};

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
    float glideMs (float v);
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
    float randHz (float v);
    float trateHz (float v);
}

constexpr int kNumSections = 7;
constexpr int kTechIndex[kNumSections]  = { TECH0, TECH1, TECH2, TECH3, TECH4, TECH5, TECH6 };
constexpr int kTamtIndex[kNumSections]  = { TAMT0, TAMT1, TAMT2, TAMT3, TAMT4, TAMT5, TAMT6 };
constexpr int kTposIndex[kNumSections]  = { TPOS0, TPOS1, TPOS2, TPOS3, TPOS4, TPOS5, TPOS6 };
constexpr int kTrateIndex[kNumSections] = { TRATE0, TRATE1, TRATE2, TRATE3, TRATE4, TRATE5, TRATE6 };
constexpr int kMuteIndex[kNumSections]  = { MUTE0, MUTE1, MUTE2, MUTE3, MUTE4, -1, MUTE6 };
constexpr int kLevelIndex[kNumSections] = { LV0, LV1, LV2, LV3, LV4, LV5, LV6 };
constexpr int kFigIndex[kNumSections]   = { FIG0, FIG1, FIG2, FIG3, FIG4, FIG5, FIG6 };
constexpr int kFdivIndex[kNumSections]  = { FDIV0, FDIV1, FDIV2, FDIV3, FDIV4, FDIV5, FDIV6 };
constexpr int kFlenIndex[kNumSections]  = { FLEN0, FLEN1, FLEN2, FLEN3, FLEN4, FLEN5, FLEN6 };
constexpr int kFshiftIndex[kNumSections] = { FSHIFT0, FSHIFT1, FSHIFT2, FSHIFT3, FSHIFT4, FSHIFT5, FSHIFT6 };

// Technique choice indices per family
namespace tech
{
    enum Strings { S_NORMALE, S_FLAUTANDO, S_COLLEGNO, S_TREMOLO, S_HARMONICS, S_PIZZ, S_TRILL_H, S_TRILL_W, S_REBOW };
    enum Winds   { W_NORMALE, W_FLUTTER, W_BREATHY, W_GROWL, W_CLICKS, W_TRILL_H, W_TRILL_W };
    enum Brass   { B_NORMALE, B_FLUTTER, B_GROWL, B_FALL, B_CUIVRE, B_TRILL_H, B_TRILL_W, B_RIP };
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
}

// Ostinato figures: 16-step patterns (bit i = step i)
namespace figure
{
    enum { OFF, PULSE, OFFBEAT, GALLOP, SYNCOPATED, ARP_UP, ARP_UPDOWN };
    constexpr unsigned kPattern[7] = { 0x0000u, 0xFFFFu, 0xAAAAu, 0xDDDDu, 0x4949u, 0xFFFFu, 0xFFFFu };
    constexpr double kStepBeats[5] = { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0 };   // 1/4, 1/8, 1/8T, 1/16, 1/16T
}
} // namespace sk
