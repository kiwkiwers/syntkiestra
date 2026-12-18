// syntkiestra engine.
//
// Signal flow per control block (<= 32 samples):
//   MIDI / MPE / keyswitches -> held notes -> arranger -> section voices (up to 4 per section)
//   -> chairs -> players. Ostinato figures re-strike players on a tempo grid.
//   players: additive (harmonic series by Chebyshev recurrence, 8 players per SIMD group)
//          -> panned into section buses (+ shaped bow/breath noise, scrapes, blats, lift-offs)
//   section bus -> brass mute (crossfaded) / drive -> body resonances -> level, mute, solo
//   -> stage (direct sound + image-source early reflections per family + bleed) -> width
//   -> outputs: main (with CloudSeed late reverb), and optionally strings / winds / brass
//   -> output volume -> safety limiter per output
#include "Engine.h"
#include "Arranger.h"
#include "Timbre.h"
#include "Reverb.h"
#include "Render.h"
#include <chrono>
#include <climits>
#include <cstring>
#if defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64)
 #include <xmmintrin.h>
#endif

namespace sk
{
namespace
{
constexpr int kCtl = 32;
constexpr int kSlots = 96;
constexpr int kLanes = render::kLanes;
constexpr int kGroups = kSlots / kLanes;
constexpr int kHeldMax = 32;
constexpr float kJust[12] = { 0.0f, 11.7f, 3.9f, 15.6f, -13.7f, -2.0f, -9.8f, 2.0f, 13.7f, -15.6f, 17.6f, -11.7f };
constexpr float kSecGain[7] = { 1.0f, 0.95f, 0.95f, 1.05f, 1.15f, 0.85f, 0.8f };
constexpr float kSecSpread[7] = { 0.32f, 0.28f, 0.28f, 0.3f, 0.22f, 0.3f, 0.36f };
constexpr float kNoiseScale[7] = { 1.0f, 1.0f, 0.85f, 0.62f, 0.45f, 1.0f, 1.0f };
constexpr float kPlayerGain = 0.12f;
constexpr float kTechFadeMs = 120.0f;      // technique changes blend over this long
constexpr float kGestureSilenceMs = 250.0f; // a chord counts as a new phrase after this much silence

// lock-free single producer / single consumer queue (UI keyboard -> audio)
template <typename T, int N>
struct Spsc
{
    T buf[N]; std::atomic<int> w { 0 }, r { 0 };
    bool push (const T& v) { const int i = w.load (std::memory_order_relaxed), n = (i + 1) % N; if (n == r.load (std::memory_order_acquire)) return false; buf[i] = v; w.store (n, std::memory_order_release); return true; }
    bool pop (T& v) { const int i = r.load (std::memory_order_relaxed); if (i == w.load (std::memory_order_acquire)) return false; v = buf[i]; r.store ((i + 1) % N, std::memory_order_release); return true; }
};

inline float approach (float x, float target, float step) { return x < target ? std::min (target, x + step) : std::max (target, x - step); }
inline int64_t floorDiv (double x) { return (int64_t) std::floor (x); }
inline int mod16 (int64_t x) { return (int) (((x % 16) + 16) % 16); }

// insertion sort for the handful of section voices (std::sort trips GCC's bounds warning on tiny arrays)
template <typename T, typename Less>
void smallSort (T* a, int n, Less less)
{
    for (int i = 1; i < n; ++i)
    {
        T x = a[i]; int j = i - 1;
        while (j >= 0 && less (x, a[j])) { a[j + 1] = a[j]; --j; }
        a[j + 1] = x;
    }
}

// Denormals flushed to zero while the engine runs (decaying filters would otherwise crawl)
struct FlushDenormals
{
#if defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64)
    unsigned int old;
    FlushDenormals() : old (_mm_getcsr()) { _mm_setcsr (old | 0x8040u); }
    ~FlushDenormals() { _mm_setcsr (old); }
#endif
};

int trillInterval (int fam, int t)
{
    if (fam == STRINGS) return t == tech::S_TRILL_H ? 1 : (t == tech::S_TRILL_W ? 2 : 0);
    if (fam == WINDS) return t == tech::W_TRILL_H ? 1 : (t == tech::W_TRILL_W ? 2 : 0);
    return t == tech::B_TRILL_H ? 1 : (t == tech::B_TRILL_W ? 2 : 0);
}
} // namespace

struct Engine::Impl
{
    // ------------------------------------------------------------ state
    float sr = 48000.0f;
    float p[NUM_PARAMS] {};     // raw parameter values from the host
    float pe[NUM_PARAMS] {};    // globally modulated values
    double nowMs = 0.0;
    uint64_t sampleCount = 0;
    double bpm = 120.0, ppq = 0.0; bool playing = false;
    render::Fn renderFn = nullptr; const char* renderName = "";

    Settings settings; StageLayout layout; Routes routes; RouteTable rt;
    TripleBuffer<Settings> settingsIn; TripleBuffer<StageLayout> stageIn; TripleBuffer<Routes> routesIn;
    Spsc<MidiEvent, 512> uiQueue;
    std::atomic<bool> panicFlag { false };
    std::atomic<int> uiChannel { 0 };
    SeqLock<Snapshot> snap; Snapshot snapWork; double snapTimer = 0.0;
    ParamRequest requests[64]; int numRequests = 0;

    // MIDI and MPE
    struct Held
    {
        bool on = false, sustained = false;
        int note = 0, ch = 0; uint32_t order = 0;
        float vel = 0.8f, lift = 0.0f;
        float bend = 0.0f, bendS = 0.0f;       // semitones
        float press = 0.0f, pressS = 0.0f, slide = 0.5f, slideS = 0.5f;
        bool hasPress = false, hasSlide = false;
        bool live() const { return on || sustained; }
    };
    Held held[kHeldMax];
    uint32_t orderCounter = 1;
    bool sustain = false;
    bool mcmSeen = false; int mpeZoneMaster = 0; int mpeBendLive = 48, masterBendRange = 2;
    bool rotationSeen = false; int lastNoteChannel = -1;   // MPE controllers give every new note its own channel
    int rpnMsb[16], rpnLsb[16];
    float wheel = 0.0f, wheelS = 0.0f, expr = 1.0f, exprS = 1.0f, breathCC = 0.0f, breathS = 0.0f;
    float chPress = 0.0f, chPressS = 0.0f, chSlide = 0.5f, chSlideS = 0.5f, chBend = 0.0f, chBendS = 0.0f; // chBend in semitones
    bool chHasPress = false, chHasSlide = false;
    float lastVel = 0.8f, lastKey = 60.0f, lastLift = 0.0f;
    float dynLive = 0.55f, dynTarget = 0.55f, lastDynParam = -1.0f;
    bool needRearrange = false;
    int pedalNote = -1;
    double lastOnsetMs = -1.0e9; float playFast = 0.0f;   // how quickly notes follow each other
    double silentSinceMs = -1.0e9;                         // when the orchestra last fell silent
    int lastKeyswitch = -1;
    float chanBendPending[16] {}, chanPressPending[16] {}, chanSlidePending[16] {};
    bool chanPressPendingValid[16] {}, chanSlidePendingValid[16] {};

    // modulators and clocks
    double lfoPhase[3] {};
    SmoothNoise rndG; float rndVal = 0.0f;
    float stepVal = 0.0f; double stepPhase = 0.0;
    float srcG[NUM_SRC] {};
    ModEnv envG[2]; // follows the newest player, for global destinations and display
    double freeBeats = 0.0;   // musical time when the host isn't playing

    // orchestra
    struct Voice
    {
        bool active = false;
        int target = 60, src = -1; uint32_t srcOrder = 0, id = 0;
        int figTarget = -1;   // arpeggio note while a figure is running
        float ji = 0.0f;
        float bend = 0.0f, press = 0.0f, slide = 0.5f, lift = 0.0f, vel = 0.8f; bool hasPress = false, hasSlide = false;
        bool top = false, gesture = false; int susTo = -1; double susAt = 0.0;
        uint64_t born = 0; float delayMs = 0.0f;
        double onsetMs = 0.0;
        float pressSlow = 0.0f;
        int sounding() const { return figTarget >= 0 ? figTarget : target; }
    };
    struct Section
    {
        Voice v[kMaxVoices];
        int chairSlot[10];
        int seated = 0;
        Rng noiseRng; SVF nfL, nfR, nhL, nhR;
        float nGainL = 0.0f, nGainR = 0.0f, nGainLT = 0.0f, nGainRT = 0.0f;
        BodyBank body; MuteFilter mute, muteOld; AdaaTanh drvL, drvR;
        float level = 0.0f, levelT = 0.0f;
        float energy = 0.0f;
        double breathPhase = 0.0;
        float lastSpecNoiseHz = 3000.0f, lastSpecNoiseQ = 0.7f;
        int activeSlots = 0, quietSamples = 1 << 30;
        float seatGain = 0.0f;
        // technique changes blend instead of jumping
        int techCur = 0, techPrev = 0; float techX = 1.0f;
        bool pizzMode = false;
        float sordX = 0.0f;
        int muteCur = 0; float muteX = 1.0f;
        // ostinato figure
        int64_t figLastStep = INT64_MIN; int figStep = -1; bool figOn = false;
    };
    Section sec[7];
    uint32_t voiceIdCounter = 1;

    struct Slot
    {
        bool active = false, released = false, started = false, pizz = false;
        int sec = 0, chair = 0, voice = 0; uint32_t voiceId = 0, seed = 0;
        double onsetMs = 0.0, releaseMs = 0.0;
        float delayMs = 0.0f;
        float pitch = 60.0f, target = 60.0f, glideJ = 1.0f;
        float detune = 0.0f;
        float env = 0.0f, envAtRelease = 0.0f, attackMs = 100.0f, relMs = 400.0f, pizzTau = 1.0f;
        float accentDb = 0.0f, velocity = 0.8f;
        SmoothNoise driftP, driftA, vibN, rnd, growlN;
        double vibPhase = 0.0, tremPhase = 0.0, trillPhase = 0.0;
        float vibRate = 5.5f, growlV = 0.0f, rebowJit = 0.0f;
        float bowNext = 3000.0f, bowT = -1.0f, bowDur = 120.0f;
        float clickT = 1.0e9f;
        float lfoOff[3] {}; double lfoRetrig[3] {};
        ModEnv me[2];
        float gainL = 0.0f, gainR = 0.0f, gainLT = 0.0f, gainRT = 0.0f;
        float frozen[6] {};   // expression captured while live: bend, press, slide, lift, ji, hasPress
        float loud = 0.0f, rndValue = 0.0f;
        int lastTarget = -1;
        float fall = 0.0f;
        // articulation
        float scoop0 = 0.0f, scoopTau = 30.0f, blat = 0.0f, scrape = 0.0f;
        float riseSemis = 0.0f, riseMs = 0.0f;
        float lastGain = 0.0f, gainAtRelease = 0.0f, shortness = 0.0f;
        // figure strokes
        double strikeMs = 0.0, strikeAt = -1.0, pizzStart = 0.0; float strikeAcc = 0.0f, curAcc = 0.0f;
        // cached spectrum (recomputed every few blocks, or every block when it moves fast)
        float spec[kMaxPartials]; int specK = 0, specAge = 1000; float specF0 = 0.0f;
        float specLevelDb = 0.0f, specNoise = 1.0f, specVibScale = 1.0f;
    };
    Slot slots[kSlots];
    alignas (32) float oc[kSlots], os[kSlots], rc[kSlots], rs[kSlots];
    alignas (32) float ampPrev[kGroups][kMaxPartials][kLanes];
    alignas (32) float ampDelta[kGroups][kMaxPartials][kLanes];
    alignas (32) float yG[kGroups][kCtl][kLanes];
    int groupK[kGroups] {};
    int laneK[kSlots] {};     // partials of the last target (ampPrev is zero above this)
    int laneUse[kSlots] {};   // partials written to ampDelta last block (zero above this)
    float envT[2][3] {}; float randHzBlock = 1.0f;
    BodySimd bodies;
    SpecOut specTmp, specOld;

    // buses
    float secL[7][kCtl], secR[7][kCtl];
    float famL[kFamilies][kCtl], famR[kFamilies][kCtl], bleedL[kCtl], bleedR[kCtl];
    float mixL[kCtl], mixR[kCtl], verbL[kCtl], verbR[kCtl], erOutL[kCtl], erOutR[kCtl];
    Stage stage; Reverb reverb;
    DCBlock dc[kMaxOutputPairs][2];
    float widthS = 1.0f, volS = 1.0f, limGain[kMaxOutputPairs] { 1, 1, 1, 1 }, outPeak[2] {};
    float cpuAvg = 0.0f;
    uint8_t routedMask = 0;

    // ------------------------------------------------------------ helpers
    int ch (int i) const { return (int) std::lround (p[i]); }
    bool isPizz (int s) const { return kSections[s].family == STRINGS && ch (kTechIndex[s]) == tech::S_PIZZ; }
    bool mpeOn() const { return settings.mpe == 1 || (settings.mpe == 0 && (mcmSeen || rotationSeen)); }
    float velCurve (float v) const { return settings.velCurve == 0 ? std::pow (v, 0.6f) : (settings.velCurve == 2 ? std::pow (v, 1.6f) : v); }
    int kCap() const { return settings.quality == 0 ? 24 : (settings.quality == 2 ? 64 : 40); }
    double beatsNow() const { return playing ? ppq : freeBeats; }
    float beatMs() const { return (float) (60000.0 / std::max (20.0, bpm)); }
    static int lane (int idx) { return idx & (kLanes - 1); }
    static int group (int idx) { return idx / kLanes; }

    Impl()
    {
        for (int i = 0; i < NUM_PARAMS; ++i) p[i] = pe[i] = paramDefs()[(size_t) i].def;
        for (int i = 0; i < 16; ++i) rpnMsb[i] = rpnLsb[i] = 127;
        for (int s = 0; s < 7; ++s) { for (int& c : sec[s].chairSlot) c = -1; sec[s].noiseRng.seed (0x51u + (uint32_t) s * 977u); sec[s].breathPhase = 0.137 * s; }
        rndG.seed (0xA11CEu);
        std::memset (ampPrev, 0, sizeof (ampPrev)); std::memset (ampDelta, 0, sizeof (ampDelta));
        for (int i = 0; i < kSlots; ++i) { oc[i] = 1.0f; os[i] = 0.0f; rc[i] = 1.0f; rs[i] = 0.0f; }
        renderFn = render::select (true, &renderName);
    }

    // ------------------------------------------------------------ prepare
    void prepare (double sampleRate, int)
    {
        sr = (float) sampleRate;
        stage.prepare (sr);
        reverb.prepare (sr);
        for (auto& o : dc) { o[0].setup (sr); o[1].setup (sr); }
        resetVoices();
    }
    void resetVoices()
    {
        for (auto& h : held) h = Held();
        for (int s = 0; s < 7; ++s)
        {
            auto& S = sec[s];
            for (auto& v : S.v) v = Voice();
            for (int& c : S.chairSlot) c = -1;
            S.seated = 0; S.nGainL = S.nGainR = S.nGainLT = S.nGainRT = 0.0f;
            S.nfL.reset(); S.nfR.reset(); S.nhL.reset(); S.nhR.reset(); S.body.reset(); S.body.key = -1.0f; S.mute.reset(); S.muteOld.reset(); S.drvL.reset(); S.drvR.reset();
            S.energy = 0.0f; S.figLastStep = INT64_MIN; S.figStep = -1;
        }
        for (auto& sl : slots) sl = Slot();
        std::memset (ampPrev, 0, sizeof (ampPrev)); std::memset (ampDelta, 0, sizeof (ampDelta));
        for (int g = 0; g < kGroups; ++g) groupK[g] = 0;
        for (int i = 0; i < kSlots; ++i) laneK[i] = laneUse[i] = 0;
        bodies.reset();
        stage.reset(); reverb.clear();
        sustain = false; pedalNote = -1;
        for (float& g : limGain) g = 1.0f;
    }

    void request (int index, float value)
    {
        for (int i = 0; i < numRequests; ++i) if (requests[i].index == index) { requests[i].value = value; return; }
        if (numRequests < 64) requests[numRequests++] = { index, value };
    }

    // ------------------------------------------------------------ MIDI
    int findHeld (int ch, int note) const
    {
        for (int i = 0; i < kHeldMax; ++i) if (held[i].on && held[i].ch == ch && held[i].note == note) return i;
        return -1;
    }
    int latestOnChannel (int ch) const
    {
        int best = -1; uint32_t bo = 0;
        for (int i = 0; i < kHeldMax; ++i) if (held[i].live() && held[i].ch == ch && held[i].order >= bo) { best = i; bo = held[i].order; }
        return best;
    }
    bool isMaster (int c) const { return c == (mpeZoneMaster == 0 ? 0 : 15); }
    bool isKeyswitch (int note) const { return settings.keyswitchStart >= 0 && note >= settings.keyswitchStart && note < settings.keyswitchStart + tech::kKeyswitches; }

    // A keyswitch sets every section to the closest technique of its family, at once.
    void applyKeyswitch (int slot)
    {
        slot = std::clamp (slot, 0, tech::kKeyswitches - 1);
        lastKeyswitch = slot;
        for (int s = 0; s < 7; ++s)
        {
            const int t = tech::kKeyswitchMap[slot][kSections[s].family];
            p[kTechIndex[s]] = (float) t;
            request (kTechIndex[s], (float) t);
        }
    }

    void noteOn (int c, int note, int vel)
    {
        int i = findHeld (c, note);
        if (i < 0)
        {
            for (int k = 0; k < kHeldMax; ++k) if (! held[k].live()) { i = k; break; }
            if (i < 0)
            {   // all taken: reuse the oldest sustained note, else ignore
                uint32_t bo = 0xffffffffu;
                for (int k = 0; k < kHeldMax; ++k) if (held[k].sustained && held[k].order < bo) { bo = held[k].order; i = k; }
                if (i < 0) return;
            }
        }
        Held& h = held[i];
        h = Held();
        h.on = true; h.note = note; h.ch = c; h.order = orderCounter++;
        h.vel = velCurve (vel / 127.0f);
        if (mpeOn() && ! isMaster (c))
        {   // MPE sends per-note expression on the channel just before the note: keep it
            h.bend = h.bendS = chanBendPending[c];
            if (chanPressPendingValid[c]) { h.press = h.pressS = chanPressPending[c]; h.hasPress = true; }
            if (chanSlidePendingValid[c]) { h.slide = h.slideS = chanSlidePending[c]; h.hasSlide = true; }
        }
        lastVel = h.vel; lastKey = (float) note;
        // playing speed: notes that follow each other quickly are played detached
        const double ioi = nowMs - lastOnsetMs;
        if (ioi > 15.0)   // notes of one chord don't count
        {
            const float fast = clamp01 ((float) ((380.0 - ioi) / 280.0));
            playFast += (fast - playFast) * 0.6f;
            lastOnsetMs = nowMs;
        }
        needRearrange = true;
    }
    void noteOff (int c, int note, int vel)
    {
        const int i = findHeld (c, note);
        if (i < 0) return;
        Held& h = held[i];
        h.on = false;
        h.lift = vel / 127.0f; lastLift = h.lift;
        h.sustained = sustain;
        needRearrange = true;
    }

    void handleMidi (const MidiEvent& e)
    {
        const int type = e.status & 0xF0, c = e.status & 0x0F;
        const bool mpe = mpeOn();
        if (! mpe && settings.midiChannel > 0 && c != settings.midiChannel - 1 && type != 0xF0) return;
        switch (type)
        {
            case 0x90:
                if (isKeyswitch (e.d1)) { if (e.d2 > 0) applyKeyswitch (e.d1 - settings.keyswitchStart); break; }
                if (e.d2 > 0)
                {
                    // auto MPE: notes moving between member channels (2..16) means an MPE controller,
                    // even if the host never sent the configuration message
                    if (settings.mpe == 0 && settings.midiChannel == 0 && c >= 1 && lastNoteChannel >= 1 && c != lastNoteChannel) rotationSeen = true;
                    lastNoteChannel = c;
                    noteOn (c, e.d1, e.d2);
                }
                else noteOff (c, e.d1, 64);
                break;
            case 0x80: if (! isKeyswitch (e.d1)) noteOff (c, e.d1, e.d2); break;
            case 0xE0:
            {
                const float v = (float) (((int) e.d2 << 7 | e.d1) - 8192) / 8192.0f;
                if (mpe && ! isMaster (c))
                {
                    const float semis = v * (float) mpeBendLive;
                    chanBendPending[c] = semis;
                    const int i = latestOnChannel (c);
                    if (i >= 0) held[i].bend = semis;
                }
                else chBend = v * (float) (mpe ? masterBendRange : settings.pbRange);
                break;
            }
            case 0xD0:
            {
                const float v = e.d1 / 127.0f;
                if (mpe && ! isMaster (c))
                {
                    chanPressPending[c] = v; chanPressPendingValid[c] = true;
                    const int i = latestOnChannel (c);
                    if (i >= 0) { held[i].press = v; held[i].hasPress = true; }
                }
                else { chPress = v; chHasPress = true; }
                break;
            }
            case 0xA0:
            {   // polyphonic aftertouch: per-note pressure on ordinary keyboards
                const int i = findHeld (c, e.d1);
                if (i >= 0) { held[i].press = e.d2 / 127.0f; held[i].hasPress = true; }
                break;
            }
            case 0xB0: controlChange (c, e.d1, e.d2); break;
            default: break;
        }
    }
    void controlChange (int c, int cc, int val)
    {
        const float v = val / 127.0f;
        const bool mpe = mpeOn();
        if (settings.keyswitchCc >= 0 && cc == settings.keyswitchCc) { applyKeyswitch (val * tech::kKeyswitches / 128); return; }
        switch (cc)
        {
            case 1: wheel = v; if (settings.dynSource == 0) dynTarget = v; break;
            case 2: breathCC = v; break;
            case 11: expr = v; if (settings.dynSource == 1) dynTarget = v; break;
            case 74:
                if (mpe && ! isMaster (c))
                {
                    chanSlidePending[c] = v; chanSlidePendingValid[c] = true;
                    const int i = latestOnChannel (c);
                    if (i >= 0) { held[i].slide = v; held[i].hasSlide = true; }
                }
                else { chSlide = v; chHasSlide = true; }
                break;
            case 64:
            {
                const bool down = val >= 64;
                if (sustain && ! down)
                {
                    for (auto& h : held) if (h.sustained) h.sustained = false;
                    needRearrange = true;
                }
                sustain = down;
                break;
            }
            case 101: rpnMsb[c] = val; break;
            case 100: rpnLsb[c] = val; break;
            case 6:
                if (rpnMsb[c] == 0 && rpnLsb[c] == 6)
                {   // MPE configuration message
                    if (c == 0 || c == 15) { mcmSeen = val > 0; mpeZoneMaster = c == 0 ? 0 : 1; }
                }
                else if (rpnMsb[c] == 0 && rpnLsb[c] == 0)
                {   // pitch bend sensitivity
                    if (mpeOn() && ! isMaster (c)) mpeBendLive = std::max (1, val);
                    else if (mpeOn()) masterBendRange = std::max (1, val);
                }
                break;
            case 120: case 123:
                for (auto& h : held) { h.on = false; h.sustained = false; }
                needRearrange = true;
                if (cc == 120) panicNow();
                break;
            default: break;
        }
    }

    // ------------------------------------------------------------ arranging
    int seatedFor (int s) const
    {
        const float size = pe[SIZE];
        if (! familyOn (kSections[s].family, size, ch (STYLE))) return 0;
        int n = playersFor (s, size);
        // player limit: scale the seated count when the limit is under the full orchestra
        int total = 0;
        for (int k = 0; k < 7; ++k) if (familyOn (kSections[k].family, size, ch (STYLE))) total += playersFor (k, size);
        const int lim = std::min (settings.playerLimit, 48);
        if (total > lim) n = std::max (1, (int) std::floor (n * (float) lim / (float) total));
        return n;
    }

    void computeDelays (float* d)
    {
        const int shape = ch (SHAPE);
        const float sp = conv::spreadMs (pe[SPREAD]);
        const float amt = clamp01 (pe[DEPTH] * (0.4f + pe[MOTION] * 1.2f));
        const int sync = ch (SYNC);
        const float bm = beatMs();
        const float grid = sync == 1 ? bm / 4.0f : sync == 2 ? bm / 2.0f : sync == 3 ? bm : 0.0f;
        Rng r; r.seed (4821u * 7u + orderCounter);
        for (int s = 0; s < 7; ++s)
        {
            float f = 0.0f;
            const float rank = kSections[s].rank;
            switch (shape)
            {
                case 1: f = rank / 4.0f; break;
                case 2: f = 1.0f - rank / 4.0f; break;
                case 3: { const float ang = std::acos (clampf (layout.pan[s], -1.0f, 1.0f)) * 57.29578f; f = clamp01 ((180.0f - ang) / 180.0f); break; }
                case 4: f = r.unit(); break;
                case 6: f = 0.25f * rank / 4.0f; break;   // rise: everyone together, the low strings a touch first
                default: break;
            }
            float dd = f * sp * amt;
            if (grid > 0.0f) dd = std::round (dd / grid) * grid;
            dd += (r.unit() - 0.5f) * pe[HUMAN] * 90.0f;
            d[s] = std::max (0.0f, dd);
        }
    }

    int newVoice (int s, const ArrNote& n, float delayMs, bool gesture)
    {
        auto& S = sec[s];
        for (int i = 0; i < kMaxVoices; ++i)
            if (! S.v[i].active)
            {
                Voice& v = S.v[i];
                v = Voice();
                v.active = true; v.target = n.midi; v.src = n.src; v.srcOrder = held[n.src].order; v.id = voiceIdCounter++;
                v.born = sampleCount; v.delayMs = delayMs; v.onsetMs = nowMs + delayMs; v.gesture = gesture;
                v.vel = held[n.src].vel;
                pullExpression (v, true);
                return i;
            }
        return -1;
    }
    // The players are moved or released by assignChairs(), which runs after every rearrangement.
    void releaseVoice (int s, int vi) { sec[s].v[vi].active = false; }

    bool anyVoice() const
    {
        for (int s = 0; s < 7; ++s) for (auto& v : sec[s].v) if (v.active) return true;
        return false;
    }

    void rearrange()
    {
        needRearrange = false;
        const int oct = (ch (OCTAVE) - 2) * 12;
        ArrNote notes[kHeldMax]; int k = 0;
        for (int i = 0; i < kHeldMax; ++i) if (held[i].live()) notes[k++] = { held[i].note + oct, i };
        std::sort (notes, notes + k, [&] (const ArrNote& a, const ArrNote& b)
                   { return a.midi != b.midi ? a.midi < b.midi : held[a.src].order < held[b.src].order; });
        // drop exact duplicates (same pitch from two channels)
        int w = 0; for (int i = 0; i < k; ++i) if (w == 0 || notes[w - 1].midi != notes[i].midi) notes[w++] = notes[i]; k = w;

        Arrangement arr;
        ArrangeSettings as;
        as.mode = ch (MODE); as.style = ch (STYLE); as.voicing = ch (VOICING); as.dbl = pe[DOUBLE]; as.size = pe[SIZE];
        for (int s = 0; s < 7; ++s) as.seated[s] = sec[s].seated;
        arrange (notes, k, as, arr);
        if (k > 0 && ch (PEDAL) == 1)
        {
            if (pedalNote < 0) pedalNote = fitRange (CB, notes[0].midi);
            if (pedalNote >= 0 && familyOn (STRINGS, as.size, as.style)) { arr.count[CB] = 1; arr.n[CB][0] = { pedalNote, notes[0].src }; }
        }
        if (k == 0) pedalNote = -1;

        // a chord starting after a real silence is a new phrase: it gets the entry gesture
        const bool silent = ! anyVoice();
        const bool gesture = silent && k > 0 && nowMs - silentSinceMs >= kGestureSilenceMs;
        float delays[7] {};
        if (gesture)
        {
            computeDelays (delays);
            if (! playing) freeBeats = 0.0;   // figures start with the phrase
            for (auto& S : sec) S.figLastStep = INT64_MIN;
        }
        const int highestSrc = k > 0 ? notes[k - 1].src : -1;
        const bool poly = ch (LEGATO) == 1;

        for (int s = 0; s < 7; ++s)
        {
            auto& S = sec[s];
            const int m = arr.count[s];
            ArrNote want[kMaxVoices];
            for (int i = 0; i < m; ++i) want[i] = arr.n[s][i];
            smallSort (want, m, [] (const ArrNote& a, const ArrNote& b) { return a.midi < b.midi; });
            int cur[kMaxVoices], c = 0;
            for (int i = 0; i < kMaxVoices; ++i) if (S.v[i].active) cur[c++] = i;
            if (m == 0) { for (int i = 0; i < c; ++i) releaseVoice (s, cur[i]); continue; }

            if (! poly || isPizz (s) || c == 0)
            {
                bool used[kMaxVoices] {};
                for (int i = 0; i < c; ++i)
                {
                    Voice& v = S.v[cur[i]];
                    const int pitch = v.susTo >= 0 ? v.susTo : v.target;
                    int match = -1;
                    for (int j = 0; j < m; ++j) if (! used[j] && want[j].midi == pitch) { match = j; break; }
                    if (match >= 0 && ! isPizz (s)) { used[match] = true; v.src = want[match].src; v.srcOrder = held[v.src].order; }
                    else releaseVoice (s, cur[i]);
                }
                for (int j = 0; j < m; ++j) if (! used[j]) newVoice (s, want[j], gesture ? delays[s] : 0.0f, gesture);
            }
            else
            {
                float curPitch[kMaxVoices]; int tg[kMaxVoices]; int map[kMaxVoices];
                for (int i = 0; i < c; ++i) curPitch[i] = (float) S.v[cur[i]].target;
                for (int j = 0; j < m; ++j) tg[j] = want[j].midi;
                assignVoices (curPitch, c, tg, m, map);
                bool kept[kMaxVoices] {};
                for (int j = 0; j < m; ++j)
                {
                    if (map[j] >= 0)
                    {
                        Voice& v = S.v[cur[map[j]]];
                        kept[map[j]] = true;
                        if (v.target != tg[j] || v.susTo >= 0) { v.target = tg[j]; v.susTo = -1; }
                        v.src = want[j].src; v.srcOrder = held[v.src].order;
                    }
                }
                for (int i = 0; i < c; ++i) if (! kept[i]) releaseVoice (s, cur[i]);
                for (int j = 0; j < m; ++j) if (map[j] < 0) newVoice (s, want[j], 0.0f, false);
            }
            for (auto& v : S.v) if (v.active) v.top = v.src == highestSrc;
        }

        if (gesture && ch (SUSPEND) == 1 && k >= 2)
        {
            const int bassPc = ((notes[0].midi % 12) + 12) % 12;
            for (int s = 0; s < 7; ++s)
                for (auto& v : sec[s].v)
                {
                    if (! v.active || v.born != sampleCount) continue;
                    const int iv = (((v.target - bassPc) % 12) + 12) % 12;
                    if (iv == 3 || iv == 4)
                    {
                        v.susTo = v.target; v.target += 5 - iv;
                        v.susAt = nowMs + v.delayMs + 450.0 + pe[SPREAD] * 500.0;
                    }
                }
        }
        for (int s = 0; s < 7; ++s) assignChairs (s);
        if (anyVoice()) silentSinceMs = 1.0e18; else if (silentSinceMs > nowMs) silentSinceMs = nowMs;
    }

    // Keeps each player on its line when it can; new or freed players join the thinnest line.
    void assignChairs (int s)
    {
        auto& S = sec[s];
        const int N = S.seated;
        const bool poly = ch (LEGATO) == 1 && ! isPizz (s);
        int count[kMaxVoices] {};
        int chairVoice[10];
        bool any = false;
        for (auto& v : S.v) any = any || v.active;
        for (int j = 0; j < 10; ++j)
        {
            chairVoice[j] = -1;
            const int sl = S.chairSlot[j];
            if (j >= N || ! any)
            {
                if (sl >= 0) { releaseSlot (sl); S.chairSlot[j] = -1; }
                continue;
            }
            if (sl >= 0)
            {
                const Slot& P = slots[sl];
                const Voice& V = S.v[P.voice];
                if (V.active && V.id == P.voiceId) { chairVoice[j] = P.voice; ++count[P.voice]; }
            }
        }
        if (! any) return;
        auto thinnest = [&]()
        {
            int best = -1;
            for (int i = 0; i < kMaxVoices; ++i)
                if (S.v[i].active && (best < 0 || count[i] < count[best] || (count[i] == count[best] && S.v[i].target > S.v[best].target))) best = i;
            return best;
        };
        auto place = [&] (int j, int vi)
        {
            const int sl = S.chairSlot[j];
            if (sl >= 0 && poly && ! slots[sl].released && slots[sl].started)
            {   // the player moves to the other line without re-articulating
                slots[sl].voice = vi; slots[sl].voiceId = S.v[vi].id;
            }
            else
            {
                if (sl >= 0) releaseSlot (sl);
                S.chairSlot[j] = startSlot (s, j, vi);
            }
            chairVoice[j] = vi; ++count[vi];
        };
        for (int j = 0; j < N; ++j) if (chairVoice[j] < 0) place (j, thinnest());
        for (int guard = 0; guard < 10; ++guard)
        {
            int hi = -1, lo = -1;
            for (int i = 0; i < kMaxVoices; ++i)
            {
                if (! S.v[i].active) continue;
                if (hi < 0 || count[i] > count[hi]) hi = i;
                if (lo < 0 || count[i] < count[lo]) lo = i;
            }
            if (hi < 0 || count[hi] - count[lo] <= 1) break;
            for (int j = N - 1; j >= 0; --j)
                if (chairVoice[j] == hi) { --count[hi]; place (j, lo); break; }
        }
    }

    // Players switch between plucking and bowing on the notes they are holding.
    void reattack (int s)
    {
        auto& S = sec[s];
        for (int j = 0; j < 10; ++j)
        {
            const int sl = S.chairSlot[j];
            if (sl < 0 || slots[sl].released || ! slots[sl].started) continue;
            const int vi = slots[sl].voice;
            if (! S.v[vi].active || S.v[vi].id != slots[sl].voiceId) continue;
            releaseSlot (sl, 110.0f);
            S.chairSlot[j] = startSlot (s, j, vi);
        }
    }

    // ------------------------------------------------------------ players
    int startSlot (int s, int chair, int vi)
    {
        int idx = -1;
        for (int i = 0; i < kSlots; ++i) if (! slots[i].active) { idx = i; break; }
        if (idx < 0)
        {   // steal the quietest released player
            float best = 1e9f;
            for (int i = 0; i < kSlots; ++i) if (slots[i].released && slots[i].env < best) { best = slots[i].env; idx = i; }
            if (idx < 0) return -1;
        }
        auto& S = sec[s];
        const Voice& V = S.v[vi];
        Slot& P = slots[idx];
        P = Slot();
        P.active = true; P.sec = s; P.chair = chair; P.voice = vi; P.voiceId = V.id;
        P.seed = hash32 ((uint32_t) (s * 131 + chair * 7919) ^ (uint32_t) orderCounter * 2654435761u ^ (uint32_t) idx);
        const uint32_t chairSeed = hash32 ((uint32_t) (s * 31 + chair) + 0x9E37u);
        P.pizz = isPizz (s);
        P.pitch = P.target = (float) V.sounding();
        P.glideJ = 0.8f + 0.4f * hashUnit (P.seed + 1);
        P.detune = hashUnit (chairSeed + 2) * 2.0f - 1.0f;
        P.driftP.seed (P.seed + 3); P.driftA.seed (P.seed + 4); P.vibN.seed (P.seed + 5); P.rnd.seed (P.seed + 6); P.growlN.seed (P.seed + 7);
        P.vibPhase = hashUnit (P.seed + 8); P.tremPhase = hashUnit (P.seed + 9); P.trillPhase = 0.25 + 0.5 * hashUnit (P.seed + 14);
        P.vibRate = 1.0f + 0.07f * (hashUnit (chairSeed + 10) * 2.0f - 1.0f);
        P.rebowJit = (hashUnit (chairSeed + 15) - 0.5f) * 0.04f;
        P.bowNext = 1500.0f + 4500.0f * hashUnit (P.seed + 11);
        for (int l = 0; l < 3; ++l) P.lfoOff[l] = hashUnit (chairSeed + 20 + (uint32_t) l);
        P.velocity = V.vel;
        // timing: gesture delay for a chord that starts from silence, plus humanise and weight
        const bool fresh = V.born == sampleCount;
        const float human = pe[HUMAN];
        int nHeld = 0; for (auto& h : held) nHeld += h.live() ? 1 : 0;
        const float lowness = 1.0f - kSections[s].rank / 4.0f, chordF = clamp01 ((nHeld - 1) / 5.0f);
        const float weight = pe[WEIGHT];
        P.delayMs = (fresh ? V.delayMs : 0.0f) + hashUnit (P.seed + 12) * human * 45.0f * (1.0f - 0.7f * playFast) + weight * (lowness * 35.0f + chordF * 25.0f);
        // rise gesture: the players glide up into the chord
        if (fresh && V.gesture && ch (SHAPE) == 6)
        {
            const float amt = clamp01 (pe[DEPTH] * (0.4f + pe[MOTION] * 1.2f));
            P.riseSemis = -(2.0f + 5.0f * amt) * (0.85f + 0.3f * hashUnit (P.seed + 16));
            P.riseMs = (140.0f + conv::spreadMs (pe[SPREAD]) * 1.2f) * (0.8f + 0.4f * hashUnit (P.seed + 17));
        }
        // phase: a fresh lane starts at a random phase; a lane still fading out (stolen) keeps going
        if (laneK[idx] == 0)
        {
            const float ph = kTwoPi * hashUnit (P.seed + 13);
            oc[idx] = std::cos (ph); os[idx] = std::sin (ph);
        }
        P.lastTarget = V.sounding();
        return idx;
    }
    // Sets this block's partial amplitudes for one player lane: gain * spec[0..K), and ramps
    // whatever it played before down to silence.
    void writeLane (int idx, const float* spec, int K, float gain)
    {
        const int g = group (idx), l = lane (idx);
        const int use = std::max (laneK[idx], K);
        for (int k = 0; k < K; ++k) ampDelta[g][k][l] = gain * spec[k] - ampPrev[g][k][l];
        for (int k = K; k < use; ++k) ampDelta[g][k][l] = -ampPrev[g][k][l];
        for (int k = use; k < laneUse[idx]; ++k) ampDelta[g][k][l] = 0.0f;
        laneUse[idx] = use; laneK[idx] = K;
    }
    void silenceLane (int idx) { writeLane (idx, nullptr, 0, 0.0f); }
    void releaseSlot (int idx, float overrideMs = -1.0f)
    {
        if (idx < 0) return;
        Slot& P = slots[idx];
        if (! P.active || P.released) return;
        P.released = true; P.releaseMs = nowMs; P.envAtRelease = P.env; P.gainAtRelease = P.lastGain;
        if (! P.started) { P.active = false; return; }
        // expression was captured every block while the note was live (P.frozen), so the tail keeps it
        float src[NUM_SRC]; playerSources (P, src);
        float rel = conv::releaseMs (rt.value (RELEASE, p[RELEASE], src));
        const Voice& V = sec[P.sec].v[P.voice];
        const float lift = V.id == P.voiceId ? (held[V.src].order == V.srcOrder ? held[V.src].lift : V.lift) : 0.0f;
        if (mpeOn() && lift > 0.0f) rel *= 1.0f - 0.6f * clamp01 ((lift - 0.5f) * 2.0f);
        // a short note ends as a short stroke: spiccato, staccato
        const float heldMs = (float) (nowMs - P.onsetMs);
        P.shortness = pe[SHORTS] * clamp01 ((320.0f - heldMs) / 220.0f);
        static const float strokeMs[3] = { 95.0f, 60.0f, 75.0f };
        rel = lerpf (rel, strokeMs[kSections[P.sec].family], P.shortness);
        if (P.pizz) rel = std::min (rel, 160.0f);
        if (overrideMs > 0.0f) rel = std::min (rel, overrideMs);
        P.relMs = std::max (rel, 8.0f);
        P.me[0].release(); P.me[1].release();
    }

    void pullExpression (Voice& v, bool snapNow)
    {
        if (v.src < 0 || v.src >= kHeldMax) return;
        const Held& h = held[v.src];
        if (h.order != v.srcOrder || ! h.live()) return;
        v.bend = h.bendS; v.press = h.pressS; v.slide = h.slideS; v.hasPress = h.hasPress; v.hasSlide = h.hasSlide;
        v.lift = h.on ? 0.0f : h.lift;
        if (snapNow) v.pressSlow = h.pressS;
    }

    // per-player modulation sources
    void playerSources (const Slot& P, float* s) const
    {
        std::memcpy (s, srcG, sizeof (float) * NUM_SRC);
        const Voice& V = sec[P.sec].v[P.voice];
        const bool live = ! P.released && V.id == P.voiceId;
        for (int l = 0; l < 3; ++l)
        {
            const int base = LFO0_SHAPE + l * 6;
            const float spread = pe[base + 3];
            double ph = lfoPhase[l] + spread * P.lfoOff[l];
            if (ch (base + 5) == 1) ph -= P.lfoRetrig[l];
            float v = lfoShape (ch (base), ph, 0x1F0u + (uint32_t) l * 77u + (spread > 0.0f ? (uint32_t) (P.lfoOff[l] * 1000.0f) : 0u));
            const float fadeMs = pe[base + 4] * 5000.0f;
            if (fadeMs > 1.0f) v *= clamp01 ((float) (nowMs - P.onsetMs) / fadeMs);
            s[SRC_LFO1 + l] = v;
        }
        s[SRC_ENV1] = P.me[0].level; s[SRC_ENV2] = P.me[1].level;
        s[SRC_RANDOM] = lerpf (srcG[SRC_RANDOM], P.rndValue, pe[RND_SPREAD]);
        s[SRC_VELOCITY] = P.velocity;
        s[SRC_KEY] = clampf (((float) P.target - 60.0f) / 36.0f, -1.0f, 1.0f);
        if (live)
        {
            s[SRC_LIFT] = V.lift;
            if (V.hasPress) s[SRC_PRESSURE] = V.press;
            if (V.hasSlide) s[SRC_SLIDE] = V.slide;
            if (mpeOn()) s[SRC_BEND] = clampf (V.bend / (float) mpeBendLive, -1.0f, 1.0f);
        }
        else
        {
            s[SRC_LIFT] = P.frozen[3];
            if (P.frozen[5] > 0.5f) s[SRC_PRESSURE] = P.frozen[1];
        }
    }

    // ------------------------------------------------------------ control block
    void controlUpdate (int n)
    {
        const float dt = 1000.0f * n / sr;   // ms
        const float dts = dt * 0.001f;
        const float a = 1.0f - std::exp (-dt / 3.0f), a8 = 1.0f - std::exp (-dt / 8.0f), a20 = 1.0f - std::exp (-dt / 20.0f);

        // controllers
        wheelS += (wheel - wheelS) * a20; exprS += (expr - exprS) * a20; breathS += (breathCC - breathS) * a20;
        chPressS += (chPress - chPressS) * a8; chSlideS += (chSlide - chSlideS) * a8; chBendS += (chBend - chBendS) * a;
        for (auto& h : held)
        {
            if (! h.live()) continue;
            h.bendS += (h.bend - h.bendS) * a; h.pressS += (h.press - h.pressS) * a8; h.slideS += (h.slide - h.slideS) * a8;
        }
        // dynamics follow the last thing touched: the Dynamics control or the chosen controller
        if (std::fabs (p[DYN] - lastDynParam) > 1.0e-4f) { lastDynParam = p[DYN]; dynTarget = p[DYN]; }
        dynLive += (dynTarget - dynLive) * (1.0f - std::exp (-dt / 15.0f));
        if (nowMs - lastOnsetMs > 600.0) playFast *= std::exp (-dt / 400.0f);

        // modulators and clocks
        freeBeats += bpm / 60.0 * dts;
        for (int l = 0; l < 3; ++l)
        {
            const int base = LFO0_SHAPE + l * 6;
            const double beats = syncBeats (ch (base + 2));
            if (beats > 0.0)
            {
                if (playing) lfoPhase[l] = ppq / beats;
                else lfoPhase[l] += bpm / 60.0 / beats * dts;
            }
            else lfoPhase[l] += conv::lfoHz (p[base + 1]) * dts;
            if (lfoPhase[l] > 1.0e6) lfoPhase[l] -= 1.0e6;
        }
        {
            const float hz = conv::randHz (p[RND_RATE]);
            const float sm = rndG.tick (hz * dts);
            rndVal = lerpf (rndG.p1, sm, p[RND_SMOOTH]);
        }
        {
            static const double stepBeats[4] = { 0.25, 0.5, 1.0, 2.0 };
            const double sb = stepBeats[std::clamp (ch (STEP_RATE), 0, 3)];
            if (playing) stepPhase = ppq / sb; else stepPhase += bpm / 60.0 / sb * dts;
            const int idx = ((int) std::floor (stepPhase) % 16 + 16) % 16;
            const float target = p[STEP0 + idx] * 2.0f - 1.0f;
            const float stepMs = (float) (sb * 60000.0 / std::max (20.0, bpm));
            const float tau = 0.5f + p[STEP_GLIDE] * stepMs * 0.5f;
            stepVal += (target - stepVal) * (1.0f - std::exp (-dt / tau));
        }
        envT[0][0] = conv::envMs (p[ENV0_A]); envT[0][1] = conv::envMs (p[ENV0_D]); envT[0][2] = conv::envMs (p[ENV0_R]);
        envT[1][0] = conv::envMs (p[ENV1_A]); envT[1][1] = conv::envMs (p[ENV1_D]); envT[1][2] = conv::envMs (p[ENV1_R]);
        randHzBlock = conv::randHz (p[RND_RATE]);
        envG[0].tick (envT[0][0], envT[0][1], p[ENV0_S], envT[0][2], dt);
        envG[1].tick (envT[1][0], envT[1][1], p[ENV1_S], envT[1][2], dt);

        for (int l = 0; l < 3; ++l) srcG[SRC_LFO1 + l] = lfoShape (ch (LFO0_SHAPE + l * 6), lfoPhase[l], 0x1F0u + (uint32_t) l * 77u);
        srcG[SRC_ENV1] = envG[0].level; srcG[SRC_ENV2] = envG[1].level;
        srcG[SRC_RANDOM] = rndVal; srcG[SRC_STEPS] = stepVal;
        srcG[SRC_VELOCITY] = lastVel; srcG[SRC_LIFT] = lastLift; srcG[SRC_KEY] = clampf ((lastKey - 60.0f) / 36.0f, -1.0f, 1.0f);
        srcG[SRC_MODWHEEL] = wheelS; srcG[SRC_PRESSURE] = chPressS;
        srcG[SRC_BEND] = clampf (chBendS / (float) std::max (1, mpeOn() ? masterBendRange : settings.pbRange), -1.0f, 1.0f);
        srcG[SRC_SLIDE] = chSlideS; srcG[SRC_EXPRESSION] = exprS; srcG[SRC_BREATHCC] = breathS;

        // global parameter values
        for (int i = 0; i < NUM_PARAMS; ++i) pe[i] = p[i];
        if (rt.any)
            for (int i = 0; i < rt.n; ++i)
            {
                const Route& r = rt.r[i];
                pe[r.dest] = clamp01 (pe[r.dest] + r.depth * srcG[r.src]);
            }

        // arrangement: notes changed or an arranging control moved
        const float arrKey = p[MODE] * 1.0f + p[STYLE] * 10.0f + p[VOICING] * 100.0f + p[LEGATO] * 1000.0f + p[OCTAVE] * 10000.0f + p[PEDAL] * 100000.0f
                           + pe[DOUBLE] * 3.17f + pe[SIZE] * 7.31f;
        if (std::fabs (arrKey - lastArrKey) > 1.0e-6f) { lastArrKey = arrKey; needRearrange = true; }
        bool seatChange = false;
        for (int s = 0; s < 7; ++s) { const int nS = seatedFor (s); if (nS != sec[s].seated) { sec[s].seated = nS; seatChange = true; } }
        if (needRearrange || seatChange) rearrange();

        updateSectionState (dt);
        updateFigures();

        // section voices: suspensions, expression, just intonation
        int bass = 1000;
        const int oct = (ch (OCTAVE) - 2) * 12;
        for (auto& h : held) if (h.live()) bass = std::min (bass, h.note + oct);
        const float tuning = pe[TUNING];
        const float aJi = 1.0f - std::exp (-dt / 700.0f);
        for (int s = 0; s < 7; ++s)
            for (auto& v : sec[s].v)
            {
                if (! v.active) continue;
                if (v.susTo >= 0 && nowMs >= v.susAt) { v.target = v.susTo; v.susTo = -1; }
                pullExpression (v, false);
                v.pressSlow += (v.press - v.pressSlow) * (1.0f - std::exp (-dt / 300.0f));
                const float jiT = bass < 1000 ? kJust[(((v.sounding() - bass) % 12) + 12) % 12] * tuning : v.ji;
                v.ji += (jiT - v.ji) * aJi;
            }

        updatePlayers (dt);
        updateSectionFilters();
    }
    float lastArrKey = -1.0f;

    // technique, mute and pluck/bow changes, before the players read them
    void updateSectionState (float dt)
    {
        for (int s = 0; s < 7; ++s)
        {
            auto& S = sec[s];
            const int fam = kSections[s].family;
            const int t = ch (kTechIndex[s]);
            if (t != S.techCur) { if (S.techX >= 0.5f) S.techPrev = S.techCur; S.techCur = t; S.techX = 0.0f; }
            S.techX = std::min (1.0f, S.techX + dt / kTechFadeMs);
            const bool pz = isPizz (s);
            if (pz != S.pizzMode) { S.pizzMode = pz; reattack (s); }
            const float sordT = fam == STRINGS && ch (kMuteIndex[s]) == 1 ? 1.0f : 0.0f;
            S.sordX = approach (S.sordX, sordT, dt / 100.0f);
            if (s == BR)
            {
                const int m = ch (kMuteIndex[s]);
                if (m != S.muteCur)
                {   // the old mute keeps ringing while the new one fades in
                    S.muteOld = S.mute; S.mute.reset(); S.mute.key = -1.0f;
                    S.muteCur = m; S.muteX = 0.0f;
                }
                S.muteX = std::min (1.0f, S.muteX + dt / 100.0f);
            }
        }
    }

    // ------------------------------------------------------------ ostinato figures
    void updateFigures()
    {
        const double beats = beatsNow();
        const float swing = pe[FSWING], accent = pe[FACCENT];
        for (int s = 0; s < 7; ++s)
        {
            auto& S = sec[s];
            const int pat = std::clamp (ch (kFigIndex[s]), 0, 6);
            bool any = false;
            for (auto& v : S.v) any = any || v.active;
            S.figOn = pat != figure::OFF && any;
            if (! S.figOn)
            {
                for (auto& v : S.v) v.figTarget = -1;
                S.figStep = -1; S.figLastStep = INT64_MIN;
                continue;
            }
            if (pat != figure::ARP_UP && pat != figure::ARP_UPDOWN) for (auto& v : S.v) v.figTarget = -1;
            const int div = std::clamp (ch (kFdivIndex[s]), 0, 4);
            const double stepBeats = figure::kStepBeats[div];
            int64_t step;
            if (div == 1 || div == 3)
            {   // swing pushes every second step late
                const double u = beats / (2.0 * stepBeats);
                const int64_t pair = floorDiv (u);
                const double fr = u - (double) pair;
                step = pair * 2 + (fr < 0.5 + 0.25 * swing ? 0 : 1);
            }
            else step = floorDiv (beats / stepBeats);
            if (step == S.figLastStep) continue;
            const bool first = S.figLastStep == INT64_MIN;
            S.figLastStep = step;
            const int shift = (int) std::lround (pe[kFshiftIndex[s]] * 7.0f);
            const int ps = mod16 (step + shift);
            S.figStep = ps;
            if (pat == figure::ARP_UP || pat == figure::ARP_UPDOWN) arpeggiate (s, pat, step);
            if (first || ! ((figure::kPattern[pat] >> ps) & 1u)) continue;
            const float acc = (ps % 4 == 0 ? accent : 0.0f) + (ps % 8 == 0 ? 0.3f * accent : 0.0f);
            for (int j = 0; j < 10; ++j)
            {
                const int sl = S.chairSlot[j];
                if (sl < 0) continue;
                Slot& P = slots[sl];
                if (! P.started || P.released) continue;
                if (nowMs - P.onsetMs < 40.0) continue;    // the note's own start is the first stroke
                P.strikeAt = nowMs + hashUnit (P.seed + (uint32_t) step) * pe[HUMAN] * 14.0f;
                P.strikeAcc = acc;
            }
        }
    }

    // Arpeggios walk through the held chord inside each section's own range.
    void arpeggiate (int s, int pat, int64_t step)
    {
        auto& S = sec[s];
        const int oct = (ch (OCTAVE) - 2) * 12;
        int ord[kMaxVoices], nv = 0;
        for (int i = 0; i < kMaxVoices; ++i) if (S.v[i].active) ord[nv++] = i;
        if (nv == 0) return;
        smallSort (ord, nv, [&] (int a, int b) { return S.v[a].target < S.v[b].target; });
        const int base = S.v[ord[0]].target;
        int notes[24], n = 0;
        bool pcs[12] {};
        for (auto& h : held) if (h.live()) pcs[(((h.note + oct) % 12) + 12) % 12] = true;
        for (int k = 0; k < 12; ++k)
        {
            const int m = base + k;
            if (pcs[((m % 12) + 12) % 12] && m <= kSections[s].hi) notes[n++] = m;
        }
        if (n == 0) return;
        if (n == 1 && base + 12 <= kSections[s].hi) notes[n++] = base + 12;
        int idx;
        if (pat == figure::ARP_UPDOWN && n > 2)
        {
            const int period = 2 * n - 2;
            const int j = (int) (((step % period) + period) % period);
            idx = j < n ? j : period - j;
        }
        else idx = (int) (((step % n) + n) % n);
        for (int i = 0; i < nv; ++i)
        {
            const int k = idx + i;
            int m = notes[k % n] + 12 * (k / n);
            while (m > kSections[s].hi) m -= 12;
            S.v[ord[i]].figTarget = m;
        }
    }

    // ------------------------------------------------------------ per player
    struct Motion { float am = 1.0f, noise = 1.0f, cents = 0.0f, semis = 0.0f, bite = 0.0f; };

    // How a technique moves in time. Reads the player's clocks; doesn't advance them.
    Motion motion (const Slot& P, int fam, int t, float A, float rateN, float tOn, double beats) const
    {
        Motion m;
        if (fam == STRINGS && t == tech::S_TREMOLO)
        {
            const float ph = (float) (P.tremPhase - std::floor (P.tremPhase));
            const float c = 0.5f + 0.5f * fastSinCycles (ph + 0.25f);
            const float dip = c * c * c * c * c * c;
            m.am = 1.0f - 0.72f * A * dip;
            m.noise = 1.0f + 3.0f * A * dip;
        }
        else if ((fam == WINDS && t == tech::W_FLUTTER) || (fam == BRASS && t == tech::B_FLUTTER))
        {
            const float x = 0.5f + 0.5f * fastSinCycles ((float) (P.tremPhase - std::floor (P.tremPhase)));
            m.am = 1.0f - 0.55f * A * x;
            m.noise = 1.0f + 1.5f * A * x;
            m.cents = 6.0f * A * (x - 0.5f);
        }
        else if ((fam == WINDS && t == tech::W_GROWL) || (fam == BRASS && t == tech::B_GROWL))
        {
            m.am = 1.0f - 0.45f * A * std::fabs (P.growlV);
            m.noise = 1.0f + A * std::fabs (P.growlV);
            m.cents = 10.0f * A * P.growlV;
        }
        else if (const int iv = trillInterval (fam, t))
        {   // each player trills at their own speed: the section shimmers instead of ticking
            const float sn = fastSinCycles ((float) (P.trillPhase - std::floor (P.trillPhase)));
            const float sq = std::tanh (5.0f * sn);
            const float in = smoothstep ((tOn - 60.0f) / 120.0f);
            m.semis = (float) iv * A * (0.5f + 0.5f * sq) * in;
            m.am = 1.0f - 0.14f * A * (1.0f - std::fabs (sq)) * in;
            m.noise = 1.0f + 0.4f * A * (1.0f - std::fabs (sq)) * in;
        }
        else if (fam == STRINGS && t == tech::S_REBOW)
        {   // measured re-bowing on the tempo grid
            const int di = std::clamp ((int) (rateN * 4.99f), 0, 4);
            const double ph = beats / figure::kStepBeats[di] + P.rebowJit;
            const float f = (float) (ph - std::floor (ph));
            const float edge = std::min (f, 1.0f - f) / 0.05f;
            const float dip = std::exp (-edge * edge);
            m.am = (1.0f - 0.6f * A * dip) * (1.0f + 0.22f * A * std::exp (-f / 0.1f));
            m.noise = 1.0f + 2.2f * A * dip;
            m.bite = 0.35f * A * std::exp (-f / 0.08f);
        }
        else if (fam == BRASS && t == tech::B_RIP)
        {   // a fast glissando up into the note, growing as it goes
            const float ripMs = 60.0f + 340.0f * (1.0f - rateN);
            const float x = clamp01 (tOn / ripMs);
            const float r = std::pow (1.0f - smoothstep (x), 1.5f);
            m.semis = -(3.0f + 9.0f * A) * r;
            m.am = 0.45f + 0.55f * (1.0f - r);
            m.bite = 0.5f * A * (1.0f - r) * (x < 1.0f ? 1.0f : 0.0f);
            m.noise = 1.0f + 1.5f * A * r;
        }
        return m;
    }

    void updatePlayers (float dt)
    {
        const float motionAmt = 0.4f + 1.2f * pe[MOTION];
        const int cap = kCap();
        const bool mpe = mpeOn();
        float src[NUM_SRC];
        for (int s = 0; s < 7; ++s)
        {
            sec[s].nGainLT = 0.0f; sec[s].nGainRT = 0.0f; sec[s].breathPhase += dt * 0.001 * (0.085 + 0.011 * s);
            sec[s].activeSlots = 0;
            sec[s].seatGain = kPlayerGain * kSecGain[s] * std::pow ((float) std::max (1, sec[s].seated), -0.35f);
        }
        const float swellT = conv::swellTimeS (pe[SWELLTIME]) * 1000.0f;
        const float glideBase = conv::glideMs (pe[GLIDE]);
        const float vibDelay = conv::vibDelayMs (pe[VIBDELAY]);
        const float rangeDb = conv::rangeDb (pe[RANGE]);
        const float scoop = pe[SCOOP];
        const double beats = beatsNow();
        const float bm = beatMs();
        int sounding = 0;
        int newestStarted = -1; double newestOnset = -1.0;

        for (int idx = 0; idx < kSlots; ++idx)
        {
            Slot& P = slots[idx];
            if (! P.active) { silenceLane (idx); continue; }
            auto& S = sec[P.sec];
            ++S.activeSlots;
            const int s = P.sec;
            const int fam = kSections[s].family;
            Voice& V = S.v[P.voice];
            const bool live = ! P.released && V.active && V.id == P.voiceId;

            // waiting for its entry
            if (! P.started)
            {
                P.delayMs -= dt;
                if (P.delayMs > 0.0f) { silenceLane (idx); continue; }
                P.started = true; P.onsetMs = nowMs; P.strikeMs = nowMs; P.pizzStart = nowMs;
                for (int q = 0; q < 3; ++q) P.lfoRetrig[q] = lfoPhase[q] + pe[LFO0_SHAPE + q * 6 + 3] * P.lfoOff[q];
                P.me[0].trigger(); P.me[1].trigger(); envG[0].trigger(); envG[1].trigger();
                P.clickT = 0.0f;
                playerSources (P, src);
                const float lowness = 1.0f - kSections[s].rank / 4.0f;
                int nHeld = 0; for (auto& h : held) nHeld += h.live() ? 1 : 0;
                float atk = conv::attackMs (rt.value (ATTACK, p[ATTACK], src));
                if (ch (SHAPE) == 5 && V.id == P.voiceId && V.gesture) atk += conv::spreadMs (pe[SPREAD]);
                atk += pe[WEIGHT] * (lowness * 180.0f + clamp01 ((nHeld - 1) / 5.0f) * 120.0f);
                const float velAcc = pe[VEL] * (P.velocity - 0.6f) * 2.0f;
                atk *= clampf (1.0f - 0.45f * velAcc, 0.4f, 1.6f);
                atk *= 1.0f - pe[SHORTS] * playFast * 0.85f;   // fast playing: detached strokes
                P.attackMs = P.pizz ? 1.5f : std::max (2.0f, atk);
                P.accentDb = pe[VEL] * (P.velocity - 0.6f) * 12.0f + pe[SHORTS] * clamp01 ((P.velocity - 0.75f) / 0.25f) * 4.0f;
                const float f0 = midiToHz ((float) V.sounding(), settings.a4);
                P.pizzTau = clampf (900.0f * std::pow (220.0f / f0, 0.45f), 200.0f, 2600.0f) * (0.6f + 0.4f * P.velocity);
                // how the note speaks: brass and winds lip or tongue up into pitch, strings scrape
                static const float scoopBase[3] = { 3.0f, 8.0f, 20.0f }, scoopVel[3] = { 7.0f, 22.0f, 55.0f }, scoopTau[3] = { 22.0f, 30.0f, 45.0f };
                P.scoop0 = -(scoopBase[fam] + scoopVel[fam] * P.velocity) * scoop * 2.0f;
                P.scoopTau = scoopTau[fam];
                P.blat = fam == BRASS ? clamp01 ((P.velocity - 0.55f) / 0.45f) * std::min (1.5f, scoop * 2.0f) : 0.0f;
                P.scrape = fam == STRINGS && ! P.pizz ? clamp01 ((P.velocity - 0.45f) / 0.55f) : 0.0f;
            }
            ++sounding;
            if (P.onsetMs > newestOnset) { newestOnset = P.onsetMs; newestStarted = idx; }
            if (live)
            {
                P.frozen[0] = V.bend; P.frozen[1] = V.press; P.frozen[2] = V.slide; P.frozen[3] = V.lift; P.frozen[4] = V.ji; P.frozen[5] = V.hasPress ? 1.0f : 0.0f;
            }
            {
                const float sm = P.rnd.tick (randHzBlock * dt * 0.001f);
                P.rndValue = lerpf (P.rnd.p1, sm, p[RND_SMOOTH]);
            }
            playerSources (P, src);
            const float tOn = (float) (nowMs - P.onsetMs);

            // figure strokes
            const bool fig = S.figOn && ! P.released;
            if (P.strikeAt >= 0.0 && nowMs >= P.strikeAt)
            {
                P.strikeMs = P.strikeAt; P.strikeAt = -1.0; P.curAcc = P.strikeAcc;
                if (P.pizz) P.pizzStart = P.strikeMs;
            }
            const float tStroke = fig ? (float) (nowMs - P.strikeMs) : tOn;

            // modulated per-player values
            const int tIdx = S.techCur;
            const float tAmt = rt.value (kTamtIndex[s], p[kTamtIndex[s]], src);
            float tPos = rt.value (kTposIndex[s], p[kTposIndex[s]], src);
            const float rateN = rt.value (kTrateIndex[s], p[kTrateIndex[s]], src);
            const float tRate = conv::trateHz (rateN);
            float colour = (rt.value (COLOR, p[COLOR], src) - 0.5f) * 2.0f;
            float vibAmt = rt.value (VIB, p[VIB], src);
            const float air = rt.value (AIR, p[AIR], src);
            const float ens = rt.value (ENS, p[ENS], src);
            const float drift = rt.value (DRIFT, p[DRIFT], src) * motionAmt;
            const float breath = rt.value (BREATH, p[BREATH], src) * motionAmt;
            const float bowing = rt.value (BOWING, p[BOWING], src);
            const float lift = rt.value (LIFT, p[LIFT], src);
            const float swell = rt.value (SWELL, p[SWELL], src);
            const float level = conv::levelGain (rt.value (kLevelIndex[s], p[kLevelIndex[s]], src));
            const float biteP = rt.value (BITE, p[BITE], src);
            float dyn = rt.value (DYN, dynLive, src);

            // expression: velocity / pressure as dynamics source, MPE slide and press targets
            const float press = live ? (V.hasPress ? V.press : (chHasPress ? chPressS : -1.0f)) : (P.frozen[5] > 0.5f ? P.frozen[1] : -1.0f);
            if (settings.dynSource == 2) dyn = clamp01 (dyn + (P.velocity - 0.55f));
            const bool pressIsDyn = settings.dynSource == 3 || (mpe && settings.pressTarget == 0);
            if (press >= 0.0f)
            {
                if (pressIsDyn) dyn = clamp01 (dyn + (press - 0.45f));
                else if (mpe && settings.pressTarget == 1) dyn = clamp01 (dyn + ((live ? V.pressSlow : press) - 0.45f));
                else if (mpe && settings.pressTarget == 2) vibAmt = clamp01 (vibAmt * (0.3f + 1.7f * press));
            }
            if (live && V.hasSlide)
            {
                const float sl = V.slide - 0.5f;
                switch (settings.slideTarget)
                {
                    case 0: tPos = clamp01 (tPos + sl); break;
                    case 1: colour = clampf (colour + sl * 1.6f, -1.0f, 1.0f); break;
                    case 2: vibAmt = clamp01 (vibAmt * 2.0f * V.slide); break;
                    default: break;
                }
            }

            // envelope
            float env = P.env;
            float swellDyn = 0.0f;
            if (! P.released)
            {
                if (P.pizz)
                {
                    const float tp = (float) (nowMs - P.pizzStart);
                    env = tp < P.attackMs ? tp / P.attackMs : fastExp (-(tp - P.attackMs) / P.pizzTau);
                }
                else if (fig)
                {   // each stroke of the figure: a quick attack, held for its length, then lifted
                    const float stepMs = (float) figure::kStepBeats[std::clamp (ch (kFdivIndex[s]), 0, 4)] * bm;
                    const float len = pe[kFlenIndex[s]];
                    const float gate = (0.12f + 0.88f * len) * stepMs;
                    const float atk = std::min (P.attackMs, fam == STRINGS ? 7.0f : 10.0f) * (0.6f + 0.6f * len);
                    env = tStroke < atk ? tStroke / atk : (tStroke < gate ? 1.0f : fastExp (-(tStroke - gate) / (18.0f + 70.0f * len)));
                }
                else if (tOn < P.attackMs)
                {
                    const float x = tOn / P.attackMs;
                    env = 1.0f - (1.0f - x) * (1.0f - x);
                }
                else env = 1.0f;
                if (! P.pizz && ! fig)
                {
                    const float sw = smoothstep ((tOn - P.attackMs * 0.5f) / std::max (swellT, 1.0f));
                    swellDyn = -swell * 0.32f * (1.0f - sw);
                }
            }
            else
            {
                const float tr = (float) (nowMs - P.releaseMs);
                env = P.envAtRelease * fastExp (-tr / (P.relMs / 6.9f));
                if (env < 1.0e-4f) { P.active = false; P.gainLT = P.gainRT = 0.0f; silenceLane (idx); continue; }
            }
            P.env = env;
            if (P.pizz && ! P.released && env < 1.0e-4f && ! fig)
            {   // a finished pluck keeps its chair but costs nothing
                silenceLane (idx);
                P.loud = 0.0f; P.lastGain = 0.0f; --sounding;
                continue;
            }
            P.me[0].tick (envT[0][0], envT[0][1], p[ENV0_S], envT[0][2], dt);
            P.me[1].tick (envT[1][0], envT[1][1], p[ENV1_S], envT[1][2], dt);

            // life: breath, drift, bow changes
            const double bph = S.breathPhase + kSections[s].rank * 0.13 + 0.08 * hashUnit (P.seed + 30);
            const float breathV = fastSinCycles ((float) (bph - std::floor (bph)));
            const float breathDb = breath * 2.4f * breathV;
            dyn = clamp01 (dyn + swellDyn + breath * 0.05f * breathV);
            const float driftCents = P.driftP.tick (dt * 0.001f * 0.22f) * drift * 7.0f;
            const float driftDb = P.driftA.tick (dt * 0.001f * 0.17f) * drift * 1.3f;
            float bowDip = 1.0f, bowNoise = 1.0f;
            const bool bowChanges = ! P.pizz && ! P.released && ! fig && tOn > P.attackMs && bowing > 0.001f
                                    && ! (fam == STRINGS && (tIdx == tech::S_TREMOLO || tIdx == tech::S_REBOW));
            if (bowChanges)
            {
                if (P.bowT < 0.0f)
                {
                    P.bowNext -= dt;
                    if (P.bowNext <= 0.0f)
                    {
                        P.bowT = 0.0f;
                        P.bowDur = fam == STRINGS ? 110.0f + 60.0f * hashUnit (P.seed + (uint32_t) nowMs) : 190.0f;
                    }
                }
                else
                {
                    P.bowT += dt;
                    const float x = P.bowT / P.bowDur;
                    if (x >= 1.0f)
                    {
                        P.bowT = -1.0f;
                        const float gap = fam == STRINGS ? 2200.0f + 4800.0f * hashUnit (P.seed + (uint32_t) nowMs * 3u) : 3800.0f + 5200.0f * hashUnit (P.seed + (uint32_t) nowMs * 5u);
                        P.bowNext = gap * (1.5f - 0.7f * bowing);
                    }
                    else
                    {
                        const float sh = fastSinCycles (0.5f * x); const float d = sh * sh;
                        const float depth = bowing * (fam == STRINGS ? 0.38f : 0.6f);
                        bowDip = 1.0f - depth * d;
                        bowNoise = 1.0f + (fam == STRINGS ? 2.5f : 0.5f) * depth * d;
                    }
                }
            }

            // techniques that move in time: advance the clocks once, then blend old and new technique
            {
                const float jit = 1.0f + 0.12f * P.vibN.tick (dt * 0.001f * 0.7f);
                P.tremPhase += tRate * (fam == STRINGS ? jit : 1.0f) * dt * 0.001f;
                P.trillPhase += 0.35f * tRate * (0.92f + 0.16f * hashUnit (P.seed + 18)) * dt * 0.001f;
                P.growlV = P.growlN.tick (tRate * 1.4f * dt * 0.001f);
                if (P.tremPhase > 1.0e4) P.tremPhase -= 1.0e4;
                if (P.trillPhase > 1.0e4) P.trillPhase -= 1.0e4;
            }
            const float techW = smoothstep (S.techX);
            Motion mo = motion (P, fam, tIdx, tAmt, rateN, tOn, beats);
            if (techW < 1.0f)
            {
                const Motion m0 = motion (P, fam, S.techPrev, tAmt, rateN, tOn, beats);
                mo.am = lerpf (m0.am, mo.am, techW); mo.noise = lerpf (m0.noise, mo.noise, techW);
                mo.cents = lerpf (m0.cents, mo.cents, techW); mo.semis = lerpf (m0.semis, mo.semis, techW); mo.bite = lerpf (m0.bite, mo.bite, techW);
            }
            if (fam == WINDS && tIdx == tech::W_CLICKS)
            {
                if (live && V.sounding() != P.lastTarget) P.clickT = 0.0f;
                if (fig && P.strikeMs > P.onsetMs && tStroke < dt * 1.5f) P.clickT = 0.0f;
                P.clickT += dt;
            }
            if (live) P.lastTarget = V.sounding();
            // brass fall: the pitch drops away as the note is released
            if (fam == BRASS && tIdx == tech::B_FALL && P.released)
            {
                const float x = clamp01 ((float) (nowMs - P.releaseMs) / std::max (60.0f, P.relMs * 0.6f));
                P.fall = -(1.5f + 5.5f * tAmt) * std::pow (x, 1.6f);
            }

            // pitch
            if (live) P.target = (float) V.sounding();
            const bool arp = fig && V.figTarget >= 0;
            const float glideMs = arp ? 12.0f : glideBase * P.glideJ;
            if (P.pitch != P.target)
            {
                P.pitch += (P.target - P.pitch) * (1.0f - fastExp (-dt / std::max (arp ? 3.0f : 8.0f, glideMs / 3.0f)));
                if (std::fabs (P.target - P.pitch) < 1.0e-4f) P.pitch = P.target;
            }
            const float bend = (live ? V.bend : P.frozen[0]) + chBendS;
            const float ji = live ? V.ji : P.frozen[4];
            static const float vibCents[3] = { 24.0f, 14.0f, 9.0f }, vibHz[3] = { 5.5f, 5.0f, 4.7f };
            const float vibFade = smoothstep ((tOn - vibDelay) / 350.0f);
            const bool top = live && V.top;
            float vibDepth = vibCents[fam] * vibAmt * (0.3f + 0.7f * dyn) * vibFade * (top ? 1.0f + 0.6f * lift : 1.0f);
            vibDepth *= 1.0f + 0.25f * P.vibN.tick (dt * 0.001f * 0.5f);
            const float vRate = (vibHz[fam] + 0.6f * dyn) * P.vibRate;
            P.vibPhase += vRate * dt * 0.001f;
            if (P.vibPhase > 1.0e4) P.vibPhase -= 1.0e4;
            const float vib = fastSinCycles ((float) (P.vibPhase - std::floor (P.vibPhase)));

            // articulation: scoop into pitch, blat and scrape on hard attacks, rise gesture
            float artCents = 0.0f, artBite = mo.bite, riseSemis = 0.0f;
            if (tStroke < 6.0f * P.scoopTau) artCents += P.scoop0 * fastExp (-tStroke / P.scoopTau);
            float blatEnv = 0.0f, scrapeEnv = 0.0f;
            if (! P.released)
            {
                if (P.blat > 0.0f && tStroke < 300.0f) { blatEnv = P.blat * fastExp (-tStroke / 55.0f); artBite += 0.6f * blatEnv; }
                if (P.scrape > 0.0f && tStroke < 200.0f)
                {
                    scrapeEnv = P.scrape * fastExp (-tStroke / 30.0f);
                    artCents += 8.0f * scrapeEnv * (hashUnit (P.seed + (uint32_t) (nowMs * 0.8)) * 2.0f - 1.0f);   // the string catching
                }
            }
            if (P.riseMs > 0.0f && tOn < P.riseMs)
            {
                const float x = 1.0f - smoothstep (tOn / P.riseMs);
                riseSemis = P.riseSemis * x * x;
                dyn = clamp01 (dyn - 0.25f * x);
            }

            const float vibScale = P.specK > 0 ? P.specVibScale : 1.0f;
            const float cents = P.detune * ens * 9.0f + driftCents + vib * vibDepth * vibScale + ji + mo.cents + artCents;
            const float semis = P.pitch + bend + P.fall + mo.semis + riseSemis + cents * 0.01f;
            const float f0 = fastMidiToHz (semis, settings.a4);
            const float biteEnv = tStroke < 600.0f && ! P.released ? biteP * (0.6f + 0.8f * P.velocity) * fastExp (-tStroke / 70.0f) : 0.0f;

            // the spectrum moves slowly, so it is refreshed every few blocks unless something fast is happening
            const bool fast = tStroke < 200.0f || techW < 1.0f || (S.sordX > 0.0f && S.sordX < 1.0f) || P.pizz || riseSemis != 0.0f
                              || mo.semis != 0.0f || std::fabs (f0 - P.specF0) > 0.02f * P.specF0;
            const int interval = (P.released || env < 0.2f) ? 4 : 2;
            if (fast || ++P.specAge >= interval || P.specK == 0)
            {
                SpecIn in;
                in.family = fam; in.tech = tIdx; in.techAmt = tAmt; in.pos = tPos;
                in.sordino = S.sordX;
                // fading tails lose their quiet top partials first: cheaper, and real tails darken too
                in.sr = sr; in.kCap = P.released ? std::min (cap, 6 + (int) (env * 2.0f * (float) cap)) : cap; in.dyn = dyn;
                in.colour = clampf (colour + 0.08f * (hashUnit (P.seed + 40) * 2.0f - 1.0f) + 0.15f * driftDb / 1.3f * drift, -1.0f, 1.0f);
                in.bite = clamp01 (biteEnv + artBite);
                in.pizzT = P.pizz ? (float) (nowMs - P.pizzStart) * 0.001f : 0.0f;
                in.f0 = f0;
                computeSpectrum (in, specTmp);
                if (techW < 1.0f && S.techPrev != tIdx)
                {
                    SpecIn i0 = in; i0.tech = S.techPrev;
                    computeSpectrum (i0, specOld);
                    const int Kx = std::max (specTmp.K, specOld.K);
                    for (int k = 0; k < Kx; ++k) specTmp.a[k] = lerpf (specOld.a[k], specTmp.a[k], techW);
                    specTmp.K = Kx;
                    specTmp.levelDb = lerpf (specOld.levelDb, specTmp.levelDb, techW);
                    specTmp.noise = lerpf (specOld.noise, specTmp.noise, techW);
                    specTmp.vibScale = lerpf (specOld.vibScale, specTmp.vibScale, techW);
                }
                std::memcpy (P.spec, specTmp.a, sizeof (float) * (size_t) specTmp.K);
                P.specK = specTmp.K; P.specF0 = f0; P.specAge = 0;
                P.specLevelDb = specTmp.levelDb; P.specNoise = specTmp.noise; P.specVibScale = specTmp.vibScale;
                S.lastSpecNoiseHz = specTmp.noiseHz; S.lastSpecNoiseQ = specTmp.noiseQ;
            }

            // loudness
            float db = -rangeDb * fastPow (1.0f - dyn, 1.25f) + P.specLevelDb + breathDb + driftDb;
            if (tOn < 1500.0f) db += P.accentDb * fastExp (-tOn / 250.0f);
            if (fig && tStroke < 400.0f) db += P.curAcc * 6.0f * fastExp (-tStroke / 80.0f);
            if (top) db += conv::liftDb (lift);
            float gain = S.seatGain * fastDbToGain (db) * env * mo.am * bowDip * level;
            gain *= 1.0f + 0.035f * vib * vibDepth / 24.0f;
            gain *= exprS;
            if (! std::isfinite (gain)) gain = 0.0f;
            if (! P.released) P.lastGain = gain / std::max (env, 0.05f);

            // partial amplitudes
            writeLane (idx, P.spec, P.specK, gain);
            const float w = kTwoPi * std::min (f0, 0.45f * sr) / sr;
            rc[idx] = std::cos (w); rs[idx] = std::sin (w);

            // stereo position within the section
            const float spread = kSecSpread[s] * (S.seated > 1 ? (float) P.chair / (float) (S.seated - 1) - 0.5f : 0.0f);
            const float pan = clampf (stage.azimuthPan (s) + spread, -1.0f, 1.0f);
            const float ang = (pan + 1.0f) * 0.25f * kPi;
            P.gainLT = std::cos (ang); P.gainRT = std::sin (ang);

            // noise: bow, breath, key clicks, scrapes, blats and lift-offs, gathered per section
            static const float famNoise[3] = { 0.09f, 0.12f, 0.045f };
            float na = gain * air * famNoise[fam] * P.specNoise * mo.noise * bowNoise * 4.0f;
            if (fam == WINDS && tIdx == tech::W_CLICKS && P.clickT < 40.0f) na += gain * tAmt * 2.5f * std::exp (-P.clickT / 5.0f);
            if (fam == STRINGS && ! P.pizz) na += gain * (0.25f * biteEnv + 0.5f * scrapeEnv * (0.5f + biteP));
            if (blatEnv > 0.0f) na += gain * 1.2f * blatEnv * fastExp (-tStroke / 40.0f);
            if (P.released)
            {   // the bow leaving the string, the breath stopping
                static const float liftAmt[3] = { 0.6f, 0.9f, 0.3f };
                const float tr = (float) (nowMs - P.releaseMs);
                if (tr < 160.0f) na += P.gainAtRelease * P.envAtRelease * (0.3f + air) * liftAmt[fam] * (1.0f + 2.0f * P.shortness) * fastExp (-tr / 28.0f) * 0.25f;
            }
            na *= std::sqrt (std::max (1.0f, 440.0f / f0)) * 0.6f + 0.4f;
            S.nGainLT += na * na * P.gainLT * P.gainLT;
            S.nGainRT += na * na * P.gainRT * P.gainRT;
            P.loud = env * fastDbToGain (db * 0.5f) * mo.am;
        }
        for (int s = 0; s < 7; ++s) { sec[s].nGainLT = std::sqrt (sec[s].nGainLT); sec[s].nGainRT = std::sqrt (sec[s].nGainRT); }
        for (int g = 0; g < kGroups; ++g)
        {
            int K = 0;
            for (int l = 0; l < kLanes; ++l) K = std::max (K, laneUse[g * kLanes + l]);
            groupK[g] = K;
        }
        playersSounding = sounding;
        if (newestStarted >= 0) { envG[0] = slots[newestStarted].me[0]; envG[1] = slots[newestStarted].me[1]; }
        enforceLimit();
    }
    int playersSounding = 0;

    void enforceLimit()
    {
        int active = 0;
        for (auto& sl : slots) active += sl.active && sl.started ? 1 : 0;
        const int lim = std::min (kSlots - 8, std::max (settings.playerLimit, 32) + 24);   // room for release tails
        while (active > lim)
        {
            int victim = -1; double oldest = 1e18;
            for (int i = 0; i < kSlots; ++i)
                if (slots[i].active && slots[i].released && slots[i].relMs > 12.0f && slots[i].releaseMs < oldest) { oldest = slots[i].releaseMs; victim = i; }
            if (victim < 0) break;
            // fast fade: 12 ms from where it is now
            Slot& P = slots[victim];
            const float tr = (float) (nowMs - P.releaseMs);
            P.envAtRelease = P.envAtRelease * std::exp (-tr / (P.relMs / 6.9f)); P.releaseMs = nowMs; P.relMs = 12.0f;
            --active;
        }
    }

    void updateSectionFilters()
    {
        bool anySolo = false;
        for (int s = 0; s < 7; ++s) anySolo = anySolo || layout.solo[s];
        for (int s = 0; s < 7; ++s)
        {
            auto& S = sec[s];
            const bool audible = ! layout.mute[s] && (! anySolo || layout.solo[s]);
            S.levelT = audible ? 1.0f : 0.0f;
            const float hz = clampf (S.lastSpecNoiseHz * kNoiseScale[s], 300.0f, 0.4f * sr);
            S.nfL.set (hz, S.lastSpecNoiseQ, sr); S.nfR.set (hz * 1.07f, S.lastSpecNoiseQ, sr);
            S.nhL.set (kSections[s].family == STRINGS ? 180.0f * kNoiseScale[s] : 250.0f, 0.7f, sr);
            S.nhR.set (kSections[s].family == STRINGS ? 180.0f * kNoiseScale[s] : 250.0f, 0.7f, sr);
            if (S.body.configure (s, pe[BODY], S.sordX, sr)) bodies.load (s, S.body);
            if (s == BR)
            {
                const float cuivre = S.techCur == tech::B_CUIVRE ? pe[kTamtIndex[s]] : 0.0f;
                S.mute.configure (S.muteCur, pe[kTposIndex[s]], cuivre, sr);
            }
        }
    }

    // ------------------------------------------------------------ render
    void renderBlock (float* const* outs, int pos, int n)
    {
        for (int s = 0; s < 7; ++s) { std::memset (secL[s], 0, sizeof (float) * (size_t) n); std::memset (secR[s], 0, sizeof (float) * (size_t) n); }
        for (int g = 0; g < kGroups; ++g)
        {
            const int K = groupK[g];
            if (K <= 0) continue;
            renderFn (&ampPrev[g][0][0], &ampDelta[g][0][0], oc + g * kLanes, os + g * kLanes, rc + g * kLanes, rs + g * kLanes, K, n, &yG[g][0][0]);
            float* Am = &ampPrev[g][0][0];
            const float* D = &ampDelta[g][0][0];
            for (int k = 0; k < K * kLanes; ++k) { Am[k] += D[k]; if (std::fabs (Am[k]) < 1.0e-9f) Am[k] = 0.0f; }
        }
        const float invN = 1.0f / (float) n;
        for (int idx = 0; idx < kSlots; ++idx)
        {
            Slot& P = slots[idx];
            const int g = group (idx), l = lane (idx);
            if (groupK[g] == 0) continue;
            if (! P.active && P.gainL == 0.0f && P.gainR == 0.0f) continue;
            const float l0 = P.gainL, r0 = P.gainR;
            const float dl = (P.gainLT - l0) * invN, dr = (P.gainRT - r0) * invN;
            float* L = secL[P.sec]; float* R = secR[P.sec];
            for (int i = 0; i < n; ++i)
            {
                const float y = yG[g][i][l];
                L[i] += y * (l0 + dl * (float) (i + 1));
                R[i] += y * (r0 + dr * (float) (i + 1));
            }
            P.gainL = P.gainLT; P.gainR = P.gainRT;
        }
        bool active[7], skip[7], anyLive = false;
        for (int s = 0; s < 7; ++s)
        {
            auto& S = sec[s];
            float* L = secL[s]; float* R = secR[s];
            // a section with nobody playing and its resonances rung out costs nothing
            skip[s] = S.activeSlots == 0 && S.quietSamples > (int) (0.5f * sr) && S.nGainL + S.nGainR + S.nGainLT + S.nGainRT == 0.0f;
            if (skip[s])
            {
                S.level += (S.levelT - S.level) * (1.0f - std::exp (-(float) n / (0.02f * sr)));
                S.energy *= 0.95f;
                active[s] = false;
                continue;
            }
            anyLive = true;
            // noise
            const float nl0 = S.nGainL, nr0 = S.nGainR;
            const float dnl = (S.nGainLT - nl0) * invN, dnr = (S.nGainRT - nr0) * invN;
            if (nl0 + nr0 + S.nGainLT + S.nGainRT > 1.0e-7f)
                for (int i = 0; i < n; ++i)
                {
                    S.nhL.tick (S.noiseRng.bipolar()); S.nhR.tick (S.noiseRng.bipolar());
                    S.nfL.tick (S.nhL.hp); S.nfR.tick (S.nhR.hp);
                    L[i] += S.nfL.bandNorm() * (nl0 + dnl * (float) (i + 1));
                    R[i] += S.nfR.bandNorm() * (nr0 + dnr * (float) (i + 1));
                }
            S.nGainL = S.nGainLT; S.nGainR = S.nGainRT;
            // brass: mutes (crossfaded when changed), then a little saturation that grows with dynamics and cuivre
            if (s == BR)
            {
                const int tIdx = S.techCur;
                const float drv = 1.0f + (tIdx == tech::B_CUIVRE ? 3.0f * pe[kTamtIndex[s]] : 0.0f) + (tIdx == tech::B_GROWL ? 1.2f * pe[kTamtIndex[s]] : 0.0f) + 0.6f * dynLive;
                const float makeup = 1.0f / std::pow (drv, 0.75f);
                const float x0 = S.muteX;
                for (int i = 0; i < n; ++i)
                {
                    float a = L[i], b = R[i];
                    if (x0 < 1.0f)
                    {
                        float c = a, d = b;
                        S.muteOld.process (c, d);
                        S.mute.process (a, b);
                        const float w = smoothstep (x0);
                        a = c + (a - c) * w; b = d + (b - d) * w;
                    }
                    else S.mute.process (a, b);
                    L[i] = S.drvL.process (a * drv * 4.0f) * 0.25f * makeup;
                    R[i] = S.drvR.process (b * drv * 4.0f) * 0.25f * makeup;
                }
            }
        }
        // body resonances, all sections at once
        if (anyLive)
        {
            alignas (16) float x[BodySimd::kChains] {};
            for (int i = 0; i < n; ++i)
            {
                for (int s = 0; s < 7; ++s) { x[2 * s] = secL[s][i]; x[2 * s + 1] = secR[s][i]; }
                bodies.process (x);
                for (int s = 0; s < 7; ++s) if (! skip[s]) { secL[s][i] = x[2 * s]; secR[s][i] = x[2 * s + 1]; }
            }
        }
        for (int s = 0; s < 7; ++s)
        {
            if (skip[s]) continue;
            auto& S = sec[s];
            float* L = secL[s]; float* R = secR[s];
            // level, mute and solo
            const float a = 1.0f - std::exp (-(float) n / (0.02f * sr));
            const float lv0 = S.level; S.level += (S.levelT - S.level) * a;
            const float dlv = (S.level - lv0) * invN;
            float e = 0.0f;
            for (int i = 0; i < n; ++i)
            {
                const float gl = lv0 + dlv * (float) (i + 1);
                L[i] *= gl; R[i] *= gl;
                e += L[i] * L[i] + R[i] * R[i];
            }
            const float rms = std::sqrt (e / (2.0f * n));
            S.quietSamples = (S.activeSlots == 0 && rms < 1.0e-6f) ? S.quietSamples + n : 0;
            S.energy += (std::min (1.0f, rms * 6.0f) - S.energy) * 0.05f;
            bool anyV = false; for (auto& v : S.v) anyV = anyV || v.active;
            active[s] = anyV || rms > 1.0e-6f;
        }

        // routing: which families have their own output, and whether those are dry
        const int mode = settings.outputs;
        bool routed[kFamilies], dryStem[kFamilies];
        routedMask = 0;
        for (int f = 0; f < kFamilies; ++f)
        {
            routed[f] = mode > 0 && outs[2 + 2 * f] != nullptr && outs[3 + 2 * f] != nullptr;
            dryStem[f] = routed[f] && mode == 2;
            if (routed[f]) routedMask = (uint8_t) (routedMask | (1u << f));
        }

        // stage: direct sound and reflections per family, bleed between sections
        float* bl[7]; float* br[7];
        for (int s = 0; s < 7; ++s) { bl[s] = secL[s]; br[s] = secR[s]; }
        float* fl[kFamilies]; float* fr[kFamilies];
        for (int f = 0; f < kFamilies; ++f) { fl[f] = famL[f]; fr[f] = famR[f]; }
        const float space = pe[SPACE];
        const float mix = clamp01 (pe[MIX] * (0.6f + space * 0.8f));
        const float erBase = 0.55f * (0.5f + 0.8f * space);
        // dry stems: the family output carries only the direct sound; its reflections, bleed
        // and hall all go to the main output, which becomes a wet return for everything
        float erLevel[kFamilies]; bool bleedFrom[kFamilies];
        for (int f = 0; f < kFamilies; ++f) { erLevel[f] = erBase; bleedFrom[f] = true; }
        stage.process (bl, br, active, fl, fr, bleedL, bleedR, n, erLevel, bleedFrom, pe[BLEED], dryStem, erOutL, erOutR);

        // width on every family bus
        const float w = pe[WIDTH];
        const float sideT = w <= 0.75f ? w / 0.75f : 1.0f + (w - 0.75f) * 2.0f;
        const float s0 = widthS; widthS += (sideT - widthS) * (1.0f - std::exp (-(float) n / (0.03f * sr)));
        for (int f = 0; f < kFamilies; ++f)
            for (int i = 0; i < n; ++i)
            {
                const float side = s0 + (widthS - s0) * (float) (i + 1) * invN;
                const float m = 0.5f * (famL[f][i] + famR[f][i]), d = 0.5f * (famL[f][i] - famR[f][i]) * side;
                famL[f][i] = m + d; famR[f][i] = m - d;
            }

        // the main output gets the families that aren't routed, and the hall
        const float dryGain = 1.0f - 0.35f * mix;
        for (int i = 0; i < n; ++i)
        {
            float ml = bleedL[i] + erOutL[i], mr = bleedR[i] + erOutR[i], vl = bleedL[i] + erOutL[i], vr = bleedR[i] + erOutR[i];
            for (int f = 0; f < kFamilies; ++f)
            {
                if (! routed[f]) { ml += famL[f][i]; mr += famR[f][i]; }
                vl += famL[f][i]; vr += famR[f][i];
            }
            mixL[i] = ml * dryGain; mixR[i] = mr * dryGain; verbL[i] = vl; verbR[i] = vr;
        }
        reverb.process (verbL, verbR, mixL, mixR, n, mix * 1.25f);

        // output level and safety limiter per output (no lookahead, so playing live stays immediate)
        const float volT = pe[VOLUME] <= 0.001f ? 0.0f : dbToGain (conv::volumeDb (pe[VOLUME]));
        const float v0 = volS; volS += (volT - volS) * (1.0f - std::exp (-(float) n / (0.02f * sr)));
        const float rel = std::exp (-1.0f / (0.12f * sr));
        for (int o = 0; o < kMaxOutputPairs; ++o)
        {
            float* OL = outs[2 * o]; float* OR = outs[2 * o + 1];
            if (OL == nullptr || OR == nullptr) continue;
            const float* srcL = o == 0 ? mixL : famL[o - 1];
            const float* srcR = o == 0 ? mixR : famR[o - 1];
            const bool on = o == 0 || routed[o - 1];
            const float stemGain = o == 0 ? 1.0f : (dryStem[o - 1] ? 1.0f : dryGain);
            float& lg = limGain[o];
            for (int i = 0; i < n; ++i)
            {
                const float v = (v0 + (volS - v0) * (float) (i + 1) * invN) * stemGain;
                float l = on ? dc[o][0].process (srcL[i]) * v : 0.0f, r = on ? dc[o][1].process (srcR[i]) * v : 0.0f;
                if (settings.safeLimiter)
                {
                    const float pk = std::max (std::fabs (l), std::fabs (r));
                    const float thr = 0.966f;   // -0.3 dBFS
                    const float want = pk > thr ? thr / pk : 1.0f;
                    lg = want < lg ? want : want + (lg - want) * rel;
                    l *= lg; r *= lg;
                }
                if (! std::isfinite (l) || ! std::isfinite (r)) { l = r = 0.0f; panicFlag = true; }
                OL[pos + i] = l; OR[pos + i] = r;
                outPeak[0] = std::max (outPeak[0], std::fabs (l)); outPeak[1] = std::max (outPeak[1], std::fabs (r));
            }
        }
    }

    void panicNow()
    {
        resetVoices();
        for (int s = 0; s < 7; ++s) sec[s].level = 0.0f;
    }

    // ------------------------------------------------------------ snapshot for the UI
    void publish (float dtMs)
    {
        snapTimer += dtMs;
        if (snapTimer < 16.0) return;
        snapTimer = 0.0;
        Snapshot& o = snapWork;
        ++o.frame;
        for (int s = 0; s < 7; ++s)
        {
            o.secLevel[s] = sec[s].energy;
            int nv = 0;
            for (auto& v : sec[s].v)
                if (v.active && nv < 4) o.secPitch[s][nv++] = (float) v.sounding() + (v.bend + chBendS) + v.ji * 0.01f;
            o.secVoices[s] = (uint8_t) nv;
            o.figStep[s] = (int8_t) (sec[s].figOn ? sec[s].figStep : -1);
        }
        for (float& c : o.chair) c *= 0.85f;
        for (auto& P : slots)
            if (P.active && P.started)
            {
                const int c = kPlayerBase[P.sec] + P.chair;
                if (c >= 0 && c < 48) o.chair[c] = std::max (o.chair[c], clamp01 (P.loud));
            }
        o.outPeak[0] = outPeak[0]; o.outPeak[1] = outPeak[1]; outPeak[0] = outPeak[1] = 0.0f;
        o.dynLive = dynLive;
        std::memcpy (o.mod, srcG, sizeof (o.mod));
        o.heldCount = 0;
        for (auto& h : held) if (h.live() && o.heldCount < 32) o.held[o.heldCount++] = (uint8_t) h.note;
        o.mpeActive = mpeOn() ? 1 : 0;
        o.playersSounding = (uint8_t) std::min (255, playersSounding);
        o.keyswitch = (int8_t) lastKeyswitch;
        o.routedFamilies = routedMask;
        o.cpu = cpuAvg;
        snap.write (o);
    }

    // ------------------------------------------------------------ process
    void process (float* const* outs, int numSamples, const MidiEvent* ev, int nev)
    {
        const auto t0 = std::chrono::steady_clock::now();
        FlushDenormals ftz;
        numRequests = 0;
        Settings ns; if (settingsIn.read (ns)) { const int oldBend = settings.mpeBend; settings = ns; if (ns.mpeBend != oldBend) mpeBendLive = ns.mpeBend; }
        StageLayout nl; if (stageIn.read (nl)) layout = nl;
        Routes nr; if (routesIn.read (nr)) { routes = nr; rt.build (routes); }
        if (panicFlag.exchange (false)) panicNow();
        MidiEvent ue; while (uiQueue.pop (ue)) handleMidi (ue);

        Stage::Geometry geo;
        geo.room = std::clamp (ch (ROOM), 0, 2);
        geo.distance = conv::distanceM (pe[DISTANCE]);
        geo.layout = layout;
        stage.setGeometry (geo);
        reverb.setParams (geo.room, conv::decayS (pe[DECAY]), conv::predelayMs (pe[PREDELAY]));

        int e = 0, pos = 0;
        while (pos < numSamples)
        {
            int n = std::min (kCtl, numSamples - pos);
            // Notes start on their exact sample. Controllers (an MPE controller sends hundreds of
            // bend / pressure / slide messages a second) are smoothed anyway, so they're applied at
            // the start of the control block they fall in instead of splitting it.
            while (e < nev && ev[e].pos < pos + n)
            {
                const int type = ev[e].status & 0xF0;
                if ((type == 0x90 || type == 0x80) && ev[e].pos > pos) { n = ev[e].pos - pos; break; }
                handleMidi (ev[e++]);
            }
            controlUpdate (n);
            renderBlock (outs, pos, n);
            pos += n; sampleCount += (uint64_t) n;
            nowMs += 1000.0 * n / sr;
            publish (1000.0f * n / sr);
        }
        while (e < nev) handleMidi (ev[e++]);
        const double used = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        const double avail = numSamples / (double) sr;
        cpuAvg += ((float) (used / std::max (avail, 1.0e-6)) - cpuAvg) * 0.1f;
    }
};
} // namespace sk

namespace sk
{
Engine::Engine() : impl (std::make_unique<Impl>()) {}
Engine::~Engine() = default;
void Engine::prepare (double sr, int maxBlock) { impl->prepare (sr, maxBlock); }
void Engine::reset() { impl->resetVoices(); }
void Engine::setParam (int i, float v) { if (i >= 0 && i < NUM_PARAMS && std::isfinite (v)) impl->p[i] = v; }
void Engine::setTransport (double bpm, double ppq, bool playing) { impl->bpm = bpm > 0.0 ? bpm : 120.0; impl->ppq = ppq; impl->playing = playing; }
void Engine::process (float* const* outs, int n, const MidiEvent* ev, int nev) { impl->process (outs, n, ev, nev); }
void Engine::process (float* l, float* r, int n, const MidiEvent* ev, int nev)
{
    float* outs[2 * kMaxOutputPairs] = { l, r, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr };
    impl->process (outs, n, ev, nev);
}
int Engine::takeParamRequests (ParamRequest* out, int max)
{
    const int n = std::min (max, impl->numRequests);
    for (int i = 0; i < n; ++i) out[i] = impl->requests[i];
    impl->numRequests = 0;
    return n;
}
void Engine::pushStage (const StageLayout& s) { impl->stageIn.write (s); }
void Engine::pushSettings (const Settings& s) { impl->uiChannel = s.midiChannel; impl->settingsIn.write (s); }
void Engine::pushRoutes (const Routes& r) { impl->routesIn.write (r); }
void Engine::uiNote (int note, int vel)
{
    MidiEvent e; e.status = (uint8_t) (vel > 0 ? 0x90 : 0x80); e.d1 = (uint8_t) std::clamp (note, 0, 127); e.d2 = (uint8_t) std::clamp (vel, 0, 127);
    const int c = impl->uiChannel.load();
    const int chn = c > 0 ? c - 1 : 0;
    e.status = (uint8_t) (e.status | chn);
    impl->uiQueue.push (e);
}
void Engine::panic() { impl->panicFlag = true; }
bool Engine::readSnapshot (Snapshot& out) const { return impl->snap.read (out); }
const char* Engine::renderPath() const { return impl->renderName; }
} // namespace sk
