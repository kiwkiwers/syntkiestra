// syntkiestra engine: pure C++, no JUCE. The plugin wrapper feeds it parameters, MIDI and
// transport; the UI reads snapshots of what the orchestra is doing.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include "Params.h"
#include "Modulation.h"
#include "Stage.h"
#include "Tuning.h"

namespace sk
{
struct MidiEvent { int pos = 0; uint8_t status = 0, d1 = 0, d2 = 0; };

struct Settings
{
    int midiChannel = 0;    // 0 = omni, 1..16
    int pbRange = 2;        // semitones, non-MPE
    int dynSource = 0;      // 0 mod wheel, 1 expression (CC11), 2 velocity, 3 pressure
    int velCurve = 1;       // 0 soft, 1 linear, 2 hard
    int mpe = 0;            // 0 auto (configuration message or channel rotation), 1 on, 2 off
    int mpeBend = 48;       // per-note pitch bend range in semitones
    int slideTarget = 0;    // 0 bow position / embouchure, 1 colour, 2 vibrato, 3 off, 4 technique (blends normale into the section's technique)
    int pressTarget = 0;    // 0 dynamics, 1 swell, 2 vibrato, 3 off
    int quality = 1;        // 0 eco, 1 standard, 2 high
    int playerLimit = 64;   // 32, 48, 64
    float a4 = 440.0f;
    bool safeLimiter = true;
    int keyswitchStart = 12; // first keyswitch note (-1 = off); nine technique keys, then six chord-motion keys
    int keyswitchCc = -1;    // controller that picks the keyswitch slot (-1 = off)
    int outputs = 0;         // 0 everything on the main output, 1 each section on its own output, 2 sections dry
};

constexpr int kFamilies = 3;
constexpr int kMaxOutputPairs = 1 + kNumSections;   // main, then one pair per section

// Patterns drawn on the figures page (figure "Custom"): 16 steps, bit i = step i
struct FigurePatterns
{
    uint16_t steps[kNumSections] {};
    uint16_t accents[kNumSections] {};
};

// Preset morph: the other A/B slot's values. Morph glides each parameter from the current value to these.
struct MorphTarget
{
    bool valid = false;
    float v[NUM_PARAMS] {};
};

struct Snapshot
{
    uint32_t frame = 0;
    float secLevel[kNumSections] {};          // smoothed output energy per section, 0..1
    float secPitch[kNumSections][4] {};       // sounding pitch per section line (midi, fractional)
    uint8_t secVoices[kNumSections] {};
    int8_t figStep[kNumSections] {};          // current ostinato step per section (-1 = not playing a figure)
    float chair[64] {};                       // per chair loudness, 0..1
    int8_t chairLine[64] {};                  // which of its section's lines a chair plays (-1 = none)
    int8_t keyTonic = 0, keyScale = 0;        // key in use (detected when Key is Auto)
    float outPeak[2] {};
    float dynLive = 0.0f;          // the dynamics value actually in use (follows the controller)
    float mod[NUM_SRC] {};         // global modulator values for the UI
    uint8_t held[32] {};           // held notes (MIDI note numbers), for the keyboard
    uint8_t heldCount = 0;
    uint8_t mpeActive = 0;
    uint8_t playersSounding = 0;
    int8_t keyswitch = -1;         // last keyswitch slot used
    int8_t motionKeyswitch = -1;   // last chord-motion keyswitch used
    int8_t instrument[kNumSections] {};   // who sits in each seat (world::Id), the main one while morphing
    int8_t overtone = 0, drone = -1;      // throat singing: the harmonic sung above the drone (0: none)
    uint16_t routedSections = 0;   // bit s: section s is on its own output
    float cpu = 0.0f;              // fraction of the block time used
};

// The engine changes a host parameter itself (keyswitches): the wrapper applies these after process().
struct ParamRequest { int index = -1; float value = 0.0f; };

class Engine
{
public:
    Engine();
    ~Engine();

    void prepare (double sampleRate, int maxBlock);
    void reset();

    // audio thread
    void setParam (int index, float value);
    void setTransport (double bpm, double ppq, bool playing);
    // the host is rendering (export, freeze): best quality, and the randomness starts from the
    // same seeds every time, so two exports of the same clip are identical
    void setOffline (bool offline);
    // outputs: [main L, main R, then L and R for each section]; a section pair may be null
    // (output not active), the main pair never is.
    void process (float* const* outputs, int numSamples, const MidiEvent* events, int numEvents);
    void process (float* outL, float* outR, int numSamples, const MidiEvent* events, int numEvents);
    int takeParamRequests (ParamRequest* out, int max);   // after process(), same thread

    // message thread
    void pushStage (const StageLayout& s);
    void pushSettings (const Settings& s);
    void pushRoutes (const Routes& r);
    void pushFigures (const FigurePatterns& f);
    void pushMorph (const MorphTarget& m);
    void pushScale (const tuning::Scale& s);   // the notes of a Scala file
    void uiNote (int note, int velocity);   // on-screen keyboard; velocity 0 = note off
    void panic();
    bool readSnapshot (Snapshot& out) const;
    const char* renderPath() const;          // "avx2", "sse" or "scalar"

    struct Impl;
private:
    std::unique_ptr<Impl> impl;
};
} // namespace sk
