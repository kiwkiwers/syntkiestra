// syntkiestra engine: pure C++, no JUCE. The plugin wrapper feeds it parameters, MIDI and
// transport; the UI reads snapshots of what the orchestra is doing.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include "Params.h"
#include "Modulation.h"
#include "Stage.h"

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
    int slideTarget = 0;    // 0 bow position / embouchure, 1 colour, 2 vibrato, 3 off
    int pressTarget = 0;    // 0 dynamics, 1 swell, 2 vibrato, 3 off
    int quality = 1;        // 0 eco, 1 standard, 2 high
    int playerLimit = 48;   // 32, 48, 64
    float a4 = 440.0f;
    bool safeLimiter = true;
    int keyswitchStart = 12; // first keyswitch note (-1 = off); nine keys from there
    int keyswitchCc = -1;    // controller that picks the keyswitch slot (-1 = off)
    int outputs = 0;         // 0 everything on the main output, 1 families on their own outputs, 2 families dry
};

constexpr int kFamilies = 3;
constexpr int kMaxOutputPairs = 1 + kFamilies;   // main, strings, winds, brass

struct Snapshot
{
    uint32_t frame = 0;
    float secLevel[7] {};          // smoothed output energy per section, 0..1
    float secPitch[7][4] {};       // sounding pitch per section voice (midi, fractional)
    uint8_t secVoices[7] {};
    int8_t figStep[7] {};          // current ostinato step per section (-1 = not playing a figure)
    float chair[48] {};            // per chair loudness, 0..1
    float outPeak[2] {};
    float dynLive = 0.0f;          // the dynamics value actually in use (follows the controller)
    float mod[NUM_SRC] {};         // global modulator values for the UI
    uint8_t held[32] {};           // held notes (MIDI note numbers), for the keyboard
    uint8_t heldCount = 0;
    uint8_t mpeActive = 0;
    uint8_t playersSounding = 0;
    int8_t keyswitch = -1;         // last keyswitch slot used
    uint8_t routedFamilies = 0;    // bit f: family f is on its own output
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
    // outputs: [main L, main R, strings L, strings R, winds L, winds R, brass L, brass R]; a family
    // pair may be null (output not active), the main pair never is.
    void process (float* const* outputs, int numSamples, const MidiEvent* events, int numEvents);
    void process (float* outL, float* outR, int numSamples, const MidiEvent* events, int numEvents);
    int takeParamRequests (ParamRequest* out, int max);   // after process(), same thread

    // message thread
    void pushStage (const StageLayout& s);
    void pushSettings (const Settings& s);
    void pushRoutes (const Routes& r);
    void uiNote (int note, int velocity);   // on-screen keyboard; velocity 0 = note off
    void panic();
    bool readSnapshot (Snapshot& out) const;
    const char* renderPath() const;          // "avx2", "sse" or "scalar"

    struct Impl;
private:
    std::unique_ptr<Impl> impl;
};
} // namespace sk
