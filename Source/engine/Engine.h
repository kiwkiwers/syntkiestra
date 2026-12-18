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
    int mpe = 0;            // 0 auto (follows the host's MPE configuration message), 1 on, 2 off
    int mpeBend = 48;       // per-note pitch bend range in semitones
    int slideTarget = 0;    // 0 bow position / embouchure, 1 colour, 2 vibrato, 3 off
    int pressTarget = 0;    // 0 dynamics, 1 swell, 2 vibrato, 3 off
    int quality = 1;        // 0 eco, 1 standard, 2 high
    int playerLimit = 48;   // 32, 48, 64
    float a4 = 440.0f;
    bool safeLimiter = true;
};

struct Snapshot
{
    uint32_t frame = 0;
    float secLevel[7] {};          // smoothed output energy per section, 0..1
    float secPitch[7][3] {};       // sounding pitch per section voice (midi, fractional)
    uint8_t secVoices[7] {};
    float chair[48] {};            // per chair loudness, 0..1
    float outPeak[2] {};
    float dynLive = 0.0f;          // the dynamics value actually in use (follows the controller)
    float mod[NUM_SRC] {};         // global modulator values for the UI
    uint8_t held[32] {};           // held notes (MIDI note numbers), for the keyboard
    uint8_t heldCount = 0;
    uint8_t mpeActive = 0;
    uint8_t playersSounding = 0;
    float cpu = 0.0f;              // fraction of the block time used
};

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
    void process (float* outL, float* outR, int numSamples, const MidiEvent* events, int numEvents);

    // message thread
    void pushStage (const StageLayout& s);
    void pushSettings (const Settings& s);
    void pushRoutes (const Routes& r);
    void uiNote (int note, int velocity);   // on-screen keyboard; velocity 0 = note off
    void panic();
    bool readSnapshot (Snapshot& out) const;

    struct Impl;
private:
    std::unique_ptr<Impl> impl;
};
} // namespace sk
