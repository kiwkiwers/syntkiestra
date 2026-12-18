// syntkiestra engine.
//
// Signal flow per control block (<= 32 samples):
//   MIDI / MPE -> held notes -> arranger -> section voices -> chairs -> players
//   players: additive (harmonic series by Chebyshev recurrence, 4 players per SIMD lane group)
//          -> panned into section buses (+ shaped bow/breath noise)
//   section bus -> brass mute / drive -> body resonances -> level, mute, solo
//   -> stage (direct sound + image-source early reflections + bleed) -> width
//   -> CloudSeed late reverb -> output volume -> safety limiter
#include "Engine.h"
#include "Arranger.h"
#include "Timbre.h"
#include "Reverb.h"
#include <chrono>
#include <cstring>

#if defined(__SSE__) || defined(_M_X64) || defined(_M_AMD64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 1)
 #include <xmmintrin.h>
 #define SK_SSE 1
#endif

namespace sk
{
namespace
{
constexpr int kCtl = 32;
constexpr int kSlots = 96;
constexpr int kGroups = kSlots / 4;
constexpr int kHeldMax = 32;
constexpr float kJust[12] = { 0.0f, 11.7f, 3.9f, 15.6f, -13.7f, -2.0f, -9.8f, 2.0f, 13.7f, -15.6f, 17.6f, -11.7f };
constexpr float kSecGain[7] = { 1.0f, 0.95f, 0.95f, 1.05f, 1.15f, 0.85f, 0.8f };
constexpr float kSecSpread[7] = { 0.32f, 0.28f, 0.28f, 0.3f, 0.22f, 0.3f, 0.36f };
constexpr float kNoiseScale[7] = { 1.0f, 1.0f, 0.85f, 0.62f, 0.45f, 1.0f, 1.0f };
constexpr float kPlayerGain = 0.12f;

#if SK_SSE
using F4 = __m128;
inline F4 ld (const float* p) { return _mm_load_ps (p); }
inline void st (float* p, F4 v) { _mm_store_ps (p, v); }
inline F4 add (F4 a, F4 b) { return _mm_add_ps (a, b); }
inline F4 sub (F4 a, F4 b) { return _mm_sub_ps (a, b); }
inline F4 mul (F4 a, F4 b) { return _mm_mul_ps (a, b); }
inline F4 set1 (float x) { return _mm_set1_ps (x); }
inline F4 zero() { return _mm_setzero_ps(); }
#else
struct F4 { float v[4]; };
inline F4 ld (const float* p) { F4 r; for (int i = 0; i < 4; ++i) r.v[i] = p[i]; return r; }
inline void st (float* p, F4 a) { for (int i = 0; i < 4; ++i) p[i] = a.v[i]; }
inline F4 add (F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.v[i] += b.v[i]; return a; }
inline F4 sub (F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.v[i] -= b.v[i]; return a; }
inline F4 mul (F4 a, F4 b) { for (int i = 0; i < 4; ++i) a.v[i] *= b.v[i]; return a; }
inline F4 set1 (float x) { F4 r; for (int i = 0; i < 4; ++i) r.v[i] = x; return r; }
inline F4 zero() { return set1 (0.0f); }
#endif

// lock-free single producer / single consumer queue (UI keyboard -> audio)
template <typename T, int N>
struct Spsc
{
    T buf[N]; std::atomic<int> w { 0 }, r { 0 };
    bool push (const T& v) { const int i = w.load (std::memory_order_relaxed), n = (i + 1) % N; if (n == r.load (std::memory_order_acquire)) return false; buf[i] = v; w.store (n, std::memory_order_release); return true; }
    bool pop (T& v) { const int i = r.load (std::memory_order_relaxed); if (i == w.load (std::memory_order_acquire)) return false; v = buf[i]; r.store ((i + 1) % N, std::memory_order_release); return true; }
};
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

    Settings settings; StageLayout layout; Routes routes; RouteTable rt;
    TripleBuffer<Settings> settingsIn; TripleBuffer<StageLayout> stageIn; TripleBuffer<Routes> routesIn;
    Spsc<MidiEvent, 512> uiQueue;
    std::atomic<bool> panicFlag { false };
    std::atomic<int> uiChannel { 0 };
    SeqLock<Snapshot> snap; Snapshot snapWork; double snapTimer = 0.0;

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

    // modulators
    double lfoPhase[3] {};
    SmoothNoise rndG; float rndVal = 0.0f;
    float stepVal = 0.0f; double stepPhase = 0.0;
    float srcG[NUM_SRC] {};
    ModEnv envG[2]; // follows the newest player, for global destinations and display

    // orchestra
    struct Voice
    {
        bool active = false;
        int target = 60, src = -1; uint32_t srcOrder = 0, id = 0;
        float ji = 0.0f;
        float bend = 0.0f, press = 0.0f, slide = 0.5f, lift = 0.0f, vel = 0.8f; bool hasPress = false, hasSlide = false;
        bool top = false, gesture = false; int susTo = -1; double susAt = 0.0;
        uint64_t born = 0; float delayMs = 0.0f;
        double onsetMs = 0.0;
        float pressSlow = 0.0f;
    };
    struct Section
    {
        Voice v[3];
        int chairSlot[10];
        int seated = 0;
        Rng noiseRng; SVF nfL, nfR, nhL, nhR;
        float nGainL = 0.0f, nGainR = 0.0f, nGainLT = 0.0f, nGainRT = 0.0f, nHz = 3000.0f, nQ = 0.7f;
        BodyBank body; MuteFilter mute; AdaaTanh drvL, drvR;
        float level = 0.0f, levelT = 0.0f;
        float energy = 0.0f;
        double breathPhase = 0.0;
        float clickEnv = 0.0f;
        float lastSpecNoiseHz = 3000.0f, lastSpecNoiseQ = 0.7f;
        int activeSlots = 0, quietSamples = 1 << 30;
        float seatGain = 0.0f;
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
        double vibPhase = 0.0, tremPhase = 0.0;
        float vibRate = 5.5f;
        float bowNext = 3000.0f, bowT = -1.0f, bowDur = 120.0f;
        float clickT = 1.0e9f;
        float lfoOff[3] {}; double lfoRetrig[3] {};
        ModEnv me[2];
        float gainL = 0.0f, gainR = 0.0f, gainLT = 0.0f, gainRT = 0.0f;
        float noiseAmp = 0.0f;
        float frozen[6] {};   // expression captured at release: bend, press, slide, lift, ji, vel
        int K = 0;
        float loud = 0.0f, rndValue = 0.0f;
        bool needsClear = false, wasCleared = false;
        int lastTarget = -1;
        float fall = 0.0f;
    };
    Slot slots[kSlots];
    alignas (16) float oc[kSlots], os[kSlots], rc[kSlots], rs[kSlots];
    alignas (16) float ampPrev[kGroups][kMaxPartials][4];
    alignas (16) float ampDelta[kGroups][kMaxPartials][4];
    alignas (16) float yG[kGroups][kCtl][4];
    int groupK[kGroups] {};
    SpecOut specTmp;

    // buses
    float secL[7][kCtl], secR[7][kCtl];
    float mixL[kCtl], mixR[kCtl];
    Stage stage; Reverb reverb;
    DCBlock dcL, dcR;
    float widthS = 1.0f, volS = 1.0f, limGain = 1.0f, outPeak[2] {};
    float cpuAvg = 0.0f;

    // ------------------------------------------------------------ helpers
    int ch (int i) const { return (int) std::lround (p[i]); }
    bool isPizz (int s) const { return kSections[s].family == STRINGS && ch (kTechIndex[s]) == tech::S_PIZZ; }
    bool mpeOn() const { return settings.mpe == 1 || (settings.mpe == 0 && (mcmSeen || rotationSeen)); }
    float velCurve (float v) const { return settings.velCurve == 0 ? std::pow (v, 0.6f) : (settings.velCurve == 2 ? std::pow (v, 1.6f) : v); }
    int kCap() const { return settings.quality == 0 ? 24 : (settings.quality == 2 ? 64 : 40); }

    Impl()
    {
        for (int i = 0; i < NUM_PARAMS; ++i) p[i] = pe[i] = paramDefs()[(size_t) i].def;
        for (int i = 0; i < 16; ++i) rpnMsb[i] = rpnLsb[i] = 127;
        for (int s = 0; s < 7; ++s) { for (int& c : sec[s].chairSlot) c = -1; sec[s].noiseRng.seed (0x51u + (uint32_t) s * 977u); sec[s].breathPhase = 0.137 * s; }
        rndG.seed (0xA11CEu);
        std::memset (ampPrev, 0, sizeof (ampPrev)); std::memset (ampDelta, 0, sizeof (ampDelta));
        for (int i = 0; i < kSlots; ++i) { oc[i] = 1.0f; os[i] = 0.0f; rc[i] = 1.0f; rs[i] = 0.0f; }
    }

    // ------------------------------------------------------------ prepare
    void prepare (double sampleRate, int)
    {
        sr = (float) sampleRate;
        stage.prepare (sr);
        reverb.prepare (sr);
        dcL.setup (sr); dcR.setup (sr);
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
            S.nfL.reset(); S.nfR.reset(); S.nhL.reset(); S.nhR.reset(); S.body.reset(); S.mute.reset(); S.drvL.reset(); S.drvR.reset();
            S.energy = 0.0f;
        }
        for (auto& sl : slots) sl = Slot();
        std::memset (ampPrev, 0, sizeof (ampPrev)); std::memset (ampDelta, 0, sizeof (ampDelta));
        for (int g = 0; g < kGroups; ++g) groupK[g] = 0;
        stage.reset(); reverb.clear();
        sustain = false; pedalNote = -1; limGain = 1.0f;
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
    // pending per-channel expression (MPE sends bend / pressure / slide before note-on)
    float chanBendPending[16] {}, chanPressPending[16] {}, chanSlidePending[16] {};
    bool chanPressPendingValid[16] {}, chanSlidePendingValid[16] {};

    void handleMidi (const MidiEvent& e)
    {
        const int type = e.status & 0xF0, c = e.status & 0x0F;
        const bool mpe = mpeOn();
        if (! mpe && settings.midiChannel > 0 && c != settings.midiChannel - 1 && type != 0xF0) return;
        switch (type)
        {
            case 0x90:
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
            case 0x80: noteOff (c, e.d1, e.d2); break;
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
        const float beatMs = (float) (60000.0 / std::max (20.0, bpm));
        const float grid = sync == 1 ? beatMs / 4.0f : sync == 2 ? beatMs / 2.0f : sync == 3 ? beatMs : 0.0f;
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
        for (int i = 0; i < 3; ++i)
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
        arrange (notes, k, as, arr);
        if (k > 0 && ch (PEDAL) == 1)
        {
            if (pedalNote < 0) pedalNote = fitRange (CB, notes[0].midi);
            if (pedalNote >= 0 && familyOn (STRINGS, as.size, as.style)) { arr.count[CB] = 1; arr.n[CB][0] = { pedalNote, notes[0].src }; }
        }
        if (k == 0) pedalNote = -1;

        bool silent = true;
        for (int s = 0; s < 7 && silent; ++s) for (auto& v : sec[s].v) if (v.active) { silent = false; break; }
        const bool gesture = silent && k > 0;
        float delays[7] {};
        if (gesture) computeDelays (delays);
        const int highestSrc = k > 0 ? notes[k - 1].src : -1;
        const bool poly = ch (LEGATO) == 1;

        for (int s = 0; s < 7; ++s)
        {
            auto& S = sec[s];
            const int m = arr.count[s];
            ArrNote want[3];
            for (int i = 0; i < m; ++i) want[i] = arr.n[s][i];
            std::sort (want, want + m, [] (const ArrNote& a, const ArrNote& b) { return a.midi < b.midi; });
            int cur[3], c = 0;
            for (int i = 0; i < 3; ++i) if (S.v[i].active) cur[c++] = i;
            if (m == 0) { for (int i = 0; i < c; ++i) releaseVoice (s, cur[i]); continue; }

            if (! poly || isPizz (s) || c == 0)
            {
                bool used[3] { false, false, false };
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
                float curPitch[3]; int tg[3]; int map[3];
                for (int i = 0; i < c; ++i) curPitch[i] = (float) S.v[cur[i]].target;
                for (int j = 0; j < m; ++j) tg[j] = want[j].midi;
                assignVoices (curPitch, c, tg, m, map);
                bool kept[3] { false, false, false };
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
    }

    // Keeps each player on its line when it can; new or freed players join the thinnest line.
    void assignChairs (int s)
    {
        auto& S = sec[s];
        const int N = S.seated;
        const bool poly = ch (LEGATO) == 1 && ! isPizz (s);
        int count[3] { 0, 0, 0 };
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
            for (int i = 0; i < 3; ++i)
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
            for (int i = 0; i < 3; ++i)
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
            clearLane (idx);
        }
        auto& S = sec[s];
        const Voice& V = S.v[vi];
        Slot& P = slots[idx];
        P = Slot();
        P.active = true; P.sec = s; P.chair = chair; P.voice = vi; P.voiceId = V.id;
        P.seed = hash32 ((uint32_t) (s * 131 + chair * 7919) ^ (uint32_t) orderCounter * 2654435761u ^ (uint32_t) idx);
        const uint32_t chairSeed = hash32 ((uint32_t) (s * 31 + chair) + 0x9E37u);
        P.pizz = isPizz (s);
        P.pitch = P.target = (float) V.target;
        P.glideJ = 0.8f + 0.4f * hashUnit (P.seed + 1);
        P.detune = hashUnit (chairSeed + 2) * 2.0f - 1.0f;
        P.driftP.seed (P.seed + 3); P.driftA.seed (P.seed + 4); P.vibN.seed (P.seed + 5); P.rnd.seed (P.seed + 6); P.growlN.seed (P.seed + 7);
        P.vibPhase = hashUnit (P.seed + 8); P.tremPhase = hashUnit (P.seed + 9);
        P.vibRate = 1.0f + 0.07f * (hashUnit (chairSeed + 10) * 2.0f - 1.0f);
        P.bowNext = 1500.0f + 4500.0f * hashUnit (P.seed + 11);
        for (int l = 0; l < 3; ++l) P.lfoOff[l] = hashUnit (chairSeed + 20 + (uint32_t) l);
        P.velocity = V.vel;
        // timing: gesture delay for a chord that starts from silence, plus humanise and weight
        const bool fresh = V.born == sampleCount;
        const float human = pe[HUMAN];
        int nHeld = 0; for (auto& h : held) nHeld += h.live() ? 1 : 0;
        const float lowness = 1.0f - kSections[s].rank / 4.0f, chordF = clamp01 ((nHeld - 1) / 5.0f);
        const float weight = pe[WEIGHT];
        P.delayMs = (fresh ? V.delayMs : 0.0f) + hashUnit (P.seed + 12) * human * 45.0f + weight * (lowness * 35.0f + chordF * 25.0f);
        // phase
        const float ph = kTwoPi * hashUnit (P.seed + 13);
        oc[idx] = std::cos (ph); os[idx] = std::sin (ph);
        clearLane (idx);
        P.lastTarget = V.target;
        return idx;
    }
    void clearLane (int idx)
    {
        const int g = idx >> 2, l = idx & 3;
        for (int k = 0; k < kMaxPartials; ++k) { ampPrev[g][k][l] = 0.0f; ampDelta[g][k][l] = 0.0f; }
        slots[idx].K = 0; slots[idx].needsClear = false; slots[idx].wasCleared = false;
    }
    void releaseSlot (int idx)
    {
        if (idx < 0) return;
        Slot& P = slots[idx];
        if (! P.active || P.released) return;
        P.released = true; P.releaseMs = nowMs; P.envAtRelease = P.env;
        if (! P.started) { P.active = false; clearLane (idx); return; }
        // expression was captured every block while the note was live (P.frozen), so the tail keeps it
        float src[NUM_SRC]; playerSources (P, src);
        float rel = conv::releaseMs (rt.value (RELEASE, p[RELEASE], src));
        const Voice& V = sec[P.sec].v[P.voice];
        const float lift = V.id == P.voiceId ? (held[V.src].order == V.srcOrder ? held[V.src].lift : V.lift) : 0.0f;
        if (mpeOn() && lift > 0.0f) rel *= 1.0f - 0.6f * clamp01 ((lift - 0.5f) * 2.0f);
        if (P.pizz) rel = std::min (rel, 160.0f);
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

        // modulators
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
        envG[0].tick (conv::envMs (p[ENV0_A]), conv::envMs (p[ENV0_D]), p[ENV0_S], conv::envMs (p[ENV0_R]), dt);
        envG[1].tick (conv::envMs (p[ENV1_A]), conv::envMs (p[ENV1_D]), p[ENV1_S], conv::envMs (p[ENV1_R]), dt);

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
        if (needRearrange) rearrange();
        else if (seatChange) for (int s = 0; s < 7; ++s) assignChairs (s);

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
                const float jiT = bass < 1000 ? kJust[(((v.target - bass) % 12) + 12) % 12] * tuning : v.ji;
                v.ji += (jiT - v.ji) * aJi;
            }

        updatePlayers (dt);
        updateSections (dt);
    }
    float lastArrKey = -1.0f;

    // ------------------------------------------------------------ per player
    void updatePlayers (float dt)
    {
        const float motion = 0.4f + 1.2f * pe[MOTION];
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
        int sounding = 0;
        int newestStarted = -1; double newestOnset = -1.0;

        for (int idx = 0; idx < kSlots; ++idx)
        {
            Slot& P = slots[idx];
            const int g = idx >> 2, l = idx & 3;
            if (! P.active)
            {
                if (P.needsClear) { for (int k = 0; k < kMaxPartials; ++k) ampDelta[g][k][l] = -ampPrev[g][k][l]; P.needsClear = false; }
                else if (P.wasCleared) { for (int k = 0; k < kMaxPartials; ++k) { ampDelta[g][k][l] = 0.0f; ampPrev[g][k][l] = 0.0f; } P.wasCleared = false; }
                P.K = 0; continue;
            }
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
                if (P.delayMs > 0.0f) { for (int k = 0; k < kMaxPartials; ++k) ampDelta[g][k][l] = 0.0f; P.K = 0; continue; }
                P.started = true; P.onsetMs = nowMs;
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
                P.attackMs = P.pizz ? 1.5f : std::max (2.0f, atk);
                P.accentDb = pe[VEL] * (P.velocity - 0.6f) * 12.0f;
                const float f0 = midiToHz ((float) V.target, settings.a4);
                P.pizzTau = clampf (900.0f * std::pow (220.0f / f0, 0.45f), 200.0f, 2600.0f) * (0.6f + 0.4f * P.velocity);
            }
            ++sounding;
            if (P.onsetMs > newestOnset) { newestOnset = P.onsetMs; newestStarted = idx; }
            if (live)
            {
                P.frozen[0] = V.bend; P.frozen[1] = V.press; P.frozen[2] = V.slide; P.frozen[3] = V.lift; P.frozen[4] = V.ji; P.frozen[5] = V.hasPress ? 1.0f : 0.0f;
            }
            {
                const float sm = P.rnd.tick (conv::randHz (p[RND_RATE]) * dt * 0.001f);
                P.rndValue = lerpf (P.rnd.p1, sm, p[RND_SMOOTH]);
            }
            playerSources (P, src);
            const float tOn = (float) (nowMs - P.onsetMs);

            // modulated per-player values
            const int tIdx = ch (kTechIndex[s]);
            const float tAmt = rt.value (kTamtIndex[s], p[kTamtIndex[s]], src);
            float tPos = rt.value (kTposIndex[s], p[kTposIndex[s]], src);
            const float tRate = conv::trateHz (rt.value (kTrateIndex[s], p[kTrateIndex[s]], src));
            float colour = (rt.value (COLOR, p[COLOR], src) - 0.5f) * 2.0f;
            float vibAmt = rt.value (VIB, p[VIB], src);
            const float air = rt.value (AIR, p[AIR], src);
            const float ens = rt.value (ENS, p[ENS], src);
            const float drift = rt.value (DRIFT, p[DRIFT], src) * motion;
            const float breath = rt.value (BREATH, p[BREATH], src) * motion;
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
            const bool hasSlide = live && V.hasSlide;
            if (hasSlide)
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
                    env = tOn < P.attackMs ? tOn / P.attackMs : fastExp (-(tOn - P.attackMs) / P.pizzTau);
                }
                else if (tOn < P.attackMs)
                {
                    const float x = tOn / P.attackMs;
                    env = 1.0f - (1.0f - x) * (1.0f - x);
                }
                else env = 1.0f;
                if (! P.pizz)
                {
                    const float sw = smoothstep ((tOn - P.attackMs * 0.5f) / std::max (swellT, 1.0f));
                    swellDyn = -swell * 0.32f * (1.0f - sw);
                }
            }
            else
            {
                const float tr = (float) (nowMs - P.releaseMs);
                env = P.envAtRelease * fastExp (-tr / (P.relMs / 6.9f));
                if (env < 1.0e-4f) { P.active = false; P.wasCleared = true; P.gainLT = P.gainRT = 0.0f; for (int k = 0; k < kMaxPartials; ++k) ampDelta[g][k][l] = -ampPrev[g][k][l]; P.K = 0; continue; }
            }
            P.env = env;
            if (P.pizz && ! P.released && env < 1.0e-4f)
            {   // a finished pluck keeps its chair but costs nothing
                for (int k = 0; k < kMaxPartials; ++k) ampDelta[g][k][l] = -ampPrev[g][k][l];
                P.K = 0; P.loud = 0.0f; --sounding;
                continue;
            }
            P.me[0].tick (conv::envMs (p[ENV0_A]), conv::envMs (p[ENV0_D]), p[ENV0_S], conv::envMs (p[ENV0_R]), dt);
            P.me[1].tick (conv::envMs (p[ENV1_A]), conv::envMs (p[ENV1_D]), p[ENV1_S], conv::envMs (p[ENV1_R]), dt);

            // life: breath, drift, bow changes
            const double bph = S.breathPhase + kSections[s].rank * 0.13 + 0.08 * hashUnit (P.seed + 30);
            const float breathV = std::sin ((float) (kTwoPi * (bph - std::floor (bph))));
            const float breathDb = breath * 2.4f * breathV;
            dyn = clamp01 (dyn + swellDyn + breath * 0.05f * breathV);
            const float driftCents = P.driftP.tick (dt * 0.001f * 0.22f) * drift * 7.0f;
            const float driftDb = P.driftA.tick (dt * 0.001f * 0.17f) * drift * 1.3f;
            float bowDip = 1.0f, bowNoise = 1.0f;
            if (! P.pizz && ! P.released && tOn > P.attackMs && bowing > 0.001f && tIdx != tech::S_TREMOLO)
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
                        const float sh = std::sin (kPi * x); const float d = sh * sh;
                        const float depth = bowing * (fam == STRINGS ? 0.38f : 0.6f);
                        bowDip = 1.0f - depth * d;
                        bowNoise = 1.0f + (fam == STRINGS ? 2.5f : 0.5f) * depth * d;
                    }
                }
            }

            // techniques that move in time
            float am = 1.0f, noiseMod = 1.0f, pitchJit = 0.0f;
            if (fam == STRINGS && tIdx == tech::S_TREMOLO)
            {
                const float rate = tRate * (1.0f + 0.12f * P.vibN.tick (dt * 0.001f * 0.7f));
                P.tremPhase += rate * dt * 0.001f;
                const float ph = (float) (P.tremPhase - std::floor (P.tremPhase));
                const float c = 0.5f + 0.5f * std::cos (kTwoPi * ph);
                const float dip = c * c * c * c * c * c;
                am = 1.0f - 0.72f * tAmt * dip;
                noiseMod = 1.0f + 3.0f * tAmt * dip;
            }
            else if ((fam == WINDS && tIdx == tech::W_FLUTTER) || (fam == BRASS && tIdx == tech::B_FLUTTER))
            {
                P.tremPhase += tRate * (1.0f + 0.05f * P.vibN.tick (dt * 0.001f)) * dt * 0.001f;
                const float x = 0.5f + 0.5f * std::sin ((float) (kTwoPi * (P.tremPhase - std::floor (P.tremPhase))));
                am = 1.0f - 0.55f * tAmt * x;
                noiseMod = 1.0f + 1.5f * tAmt * x;
                pitchJit = 6.0f * tAmt * (x - 0.5f);
            }
            else if ((fam == WINDS && tIdx == tech::W_GROWL) || (fam == BRASS && tIdx == tech::B_GROWL))
            {
                const float r = P.growlN.tick (tRate * 1.4f * dt * 0.001f);
                am = 1.0f - 0.45f * tAmt * std::fabs (r);
                noiseMod = 1.0f + tAmt * std::fabs (r);
                pitchJit = 10.0f * tAmt * r;
            }
            if (fam == WINDS && tIdx == tech::W_CLICKS)
            {
                if (live && V.target != P.lastTarget) P.clickT = 0.0f;
                P.clickT += dt;
            }
            if (live) P.lastTarget = V.target;
            // brass fall: the pitch drops away as the note is released
            if (fam == BRASS && tIdx == tech::B_FALL && P.released)
            {
                const float x = clamp01 ((float) (nowMs - P.releaseMs) / std::max (60.0f, P.relMs * 0.6f));
                P.fall = -(1.5f + 5.5f * tAmt) * std::pow (x, 1.6f);
            }

            // pitch
            if (live) P.target = (float) V.target;
            const float glideMs = glideBase * P.glideJ;
            if (P.pitch != P.target)
            {
                P.pitch += (P.target - P.pitch) * (1.0f - fastExp (-dt / std::max (8.0f, glideMs / 3.0f)));
                if (std::fabs (P.target - P.pitch) < 1.0e-4f) P.pitch = P.target;
            }
            const float bend = (live ? V.bend : P.frozen[0]) + chBendS;
            const float ji = live ? V.ji : P.frozen[4];
            const int fi = fam == STRINGS ? 0 : (fam == WINDS ? 1 : 2);
            static const float vibCents[3] = { 24.0f, 14.0f, 9.0f }, vibHz[3] = { 5.5f, 5.0f, 4.7f };
            const float vibFade = smoothstep ((tOn - vibDelay) / 350.0f);
            const bool top = live && V.top;
            float vibDepth = vibCents[fi] * vibAmt * (0.3f + 0.7f * dyn) * vibFade * (top ? 1.0f + 0.6f * lift : 1.0f);
            vibDepth *= 1.0f + 0.25f * P.vibN.tick (dt * 0.001f * 0.5f);
            const float vRate = (vibHz[fi] + 0.6f * dyn) * P.vibRate;
            P.vibPhase += vRate * dt * 0.001f;
            if (P.vibPhase > 1.0e4) P.vibPhase -= 1.0e4;
            const float vib = std::sin ((float) (kTwoPi * (P.vibPhase - std::floor (P.vibPhase))));

            SpecIn in;
            in.family = fam; in.tech = tIdx; in.techAmt = tAmt; in.pos = tPos;
            in.sordino = fam == STRINGS && ch (kMuteIndex[s]) == 1;
            in.sr = sr; in.kCap = cap; in.dyn = dyn;
            in.colour = clampf (colour + 0.08f * (hashUnit (P.seed + 40) * 2.0f - 1.0f) + 0.15f * driftDb / 1.3f * drift, -1.0f, 1.0f);
            const float biteEnv = tOn < 600.0f && ! P.released ? biteP * (0.6f + 0.8f * P.velocity) * fastExp (-tOn / 70.0f) : 0.0f;
            in.bite = clamp01 (biteEnv);
            in.pizzT = P.pizz ? tOn * 0.001f : 0.0f;
            const float cents = P.detune * ens * 9.0f + driftCents + vib * vibDepth + ji + pitchJit;
            const float semis = P.pitch + bend + P.fall + cents * 0.01f;
            const float f0 = fastMidiToHz (semis, settings.a4);
            in.f0 = f0;
            computeSpectrum (in, specTmp);

            // loudness
            float db = -rangeDb * fastPow (1.0f - dyn, 1.25f) + specTmp.levelDb + breathDb + driftDb;
            if (tOn < 1500.0f) db += P.accentDb * fastExp (-tOn / 250.0f);
            if (top) db += conv::liftDb (lift);
            float gain = S.seatGain * fastDbToGain (db) * env * am * bowDip * level;
            gain *= 1.0f + 0.035f * vib * vibDepth / 24.0f;
            gain *= exprS;
            if (! std::isfinite (gain)) gain = 0.0f;

            // partial amplitudes
            const int K = specTmp.K;
            const int Kmax = std::max (K, P.K);
            for (int k = 0; k < Kmax; ++k)
            {
                const float t = k < K ? gain * specTmp.a[k] : 0.0f;
                ampDelta[g][k][l] = t - ampPrev[g][k][l];
            }
            for (int k = Kmax; k < kMaxPartials; ++k) ampDelta[g][k][l] = 0.0f;
            P.K = K;
            const float w = kTwoPi * std::min (f0, 0.45f * sr) / sr;
            rc[idx] = std::cos (w); rs[idx] = std::sin (w);

            // stereo position within the section
            const float spread = kSecSpread[s] * (S.seated > 1 ? (float) P.chair / (float) (S.seated - 1) - 0.5f : 0.0f);
            const float pan = clampf (stage.azimuthPan (s) + spread, -1.0f, 1.0f);
            const float ang = (pan + 1.0f) * 0.25f * kPi;
            P.gainLT = std::cos (ang); P.gainRT = std::sin (ang);

            // noise: bow, breath and key clicks, gathered per section
            static const float famNoise[3] = { 0.09f, 0.12f, 0.045f };
            float na = gain * air * famNoise[fi] * specTmp.noise * noiseMod * bowNoise * 4.0f;
            if (fam == WINDS && tIdx == tech::W_CLICKS && P.clickT < 40.0f) na += gain * tAmt * 2.5f * std::exp (-P.clickT / 5.0f);
            if (fam == STRINGS && ! P.pizz) na += gain * 0.25f * biteEnv;    // the scrape of the bow biting
            na *= std::sqrt (std::max (1.0f, 440.0f / f0)) * 0.6f + 0.4f;
            S.nGainLT += na * na * P.gainLT * P.gainLT;
            S.nGainRT += na * na * P.gainRT * P.gainRT;
            S.lastSpecNoiseHz = specTmp.noiseHz; S.lastSpecNoiseQ = specTmp.noiseQ;
            P.loud = env * fastDbToGain (db * 0.5f);
        }
        for (int s = 0; s < 7; ++s) { sec[s].nGainLT = std::sqrt (sec[s].nGainLT); sec[s].nGainRT = std::sqrt (sec[s].nGainRT); }
        for (int g = 0; g < kGroups; ++g)
        {
            int K = 0;
            for (int l = 0; l < 4; ++l)
            {
                const int idx = g * 4 + l;
                int kPrev = 0;
                for (int k = kMaxPartials - 1; k >= 0; --k) if (ampPrev[g][k][l] != 0.0f || ampDelta[g][k][l] != 0.0f) { kPrev = k + 1; break; }
                K = std::max ({ K, kPrev, slots[idx].K });
            }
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

    void updateSections (float dt)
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
            S.body.configure (s, pe[BODY], kSections[s].family == STRINGS && ch (kMuteIndex[s]) == 1, sr);
            if (s == BR)
            {
                const int tIdx = ch (kTechIndex[s]);
                const float cuivre = tIdx == tech::B_CUIVRE ? pe[kTamtIndex[s]] : 0.0f;
                S.mute.configure (ch (kMuteIndex[s]), pe[kTposIndex[s]], cuivre, sr);
            }
        }
        (void) dt;
    }

    // ------------------------------------------------------------ render
    void renderGroup (int g, int n)
    {
        const int K = groupK[g];
        if (K <= 0) return;
        F4 c = ld (oc + g * 4), s = ld (os + g * 4);
        const F4 rcv = ld (rc + g * 4), rsv = ld (rs + g * 4);
        const float* A = &ampPrev[g][0][0];
        const float* D = &ampDelta[g][0][0];
        const float invN = 1.0f / (float) n;
        for (int i = 0; i < n; ++i)
        {
            const F4 nc = sub (mul (c, rcv), mul (s, rsv));
            const F4 ns = add (mul (s, rcv), mul (c, rsv));
            c = nc; s = ns;
            const F4 two = add (c, c);
            F4 s0 = zero(), s1 = s;
            F4 acc0 = mul (ld (A), s1), acc1 = mul (ld (D), s1);
            for (int k = 1; k < K; ++k)
            {
                const F4 s2 = sub (mul (two, s1), s0);
                acc0 = add (acc0, mul (ld (A + k * 4), s2));
                acc1 = add (acc1, mul (ld (D + k * 4), s2));
                s0 = s1; s1 = s2;
            }
            st (yG[g][i], add (acc0, mul (set1 ((float) (i + 1) * invN), acc1)));
        }
        // keep the oscillator on the unit circle
        alignas (16) float cc[4], ss[4];
        st (cc, c); st (ss, s);
        for (int l = 0; l < 4; ++l)
        {
            const float m = 1.5f - 0.5f * (cc[l] * cc[l] + ss[l] * ss[l]);
            oc[g * 4 + l] = cc[l] * m; os[g * 4 + l] = ss[l] * m;
        }
        float* Am = &ampPrev[g][0][0];
        for (int k = 0; k < K * 4; ++k) { Am[k] += D[k]; if (std::fabs (Am[k]) < 1.0e-9f) Am[k] = 0.0f; }
    }

    void renderBlock (float* outL, float* outR, int n)
    {
        for (int s = 0; s < 7; ++s) { std::memset (secL[s], 0, sizeof (float) * (size_t) n); std::memset (secR[s], 0, sizeof (float) * (size_t) n); }
        for (int g = 0; g < kGroups; ++g) renderGroup (g, n);
        const float invN = 1.0f / (float) n;
        for (int idx = 0; idx < kSlots; ++idx)
        {
            Slot& P = slots[idx];
            const int g = idx >> 2, l = idx & 3;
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
        bool active[7];
        for (int s = 0; s < 7; ++s)
        {
            auto& S = sec[s];
            float* L = secL[s]; float* R = secR[s];
            // a section with nobody playing and its resonances rung out costs nothing
            if (S.activeSlots == 0 && S.quietSamples > (int) (0.5f * sr) && S.nGainL + S.nGainR + S.nGainLT + S.nGainRT == 0.0f)
            {
                S.level += (S.levelT - S.level) * (1.0f - std::exp (-(float) n / (0.02f * sr)));
                S.energy *= 0.95f;
                active[s] = false;
                continue;
            }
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
            // brass: mutes, then a little saturation that grows with dynamics and cuivre
            if (s == BR)
            {
                const int tIdx = ch (kTechIndex[s]);
                const float drv = 1.0f + (tIdx == tech::B_CUIVRE ? 3.0f * pe[kTamtIndex[s]] : 0.0f) + (tIdx == tech::B_GROWL ? 1.2f * pe[kTamtIndex[s]] : 0.0f) + 0.6f * dynLive;
                const float makeup = 1.0f / std::pow (drv, 0.75f);
                for (int i = 0; i < n; ++i)
                {
                    float a = L[i], b = R[i];
                    S.mute.process (a, b);
                    L[i] = S.drvL.process (a * drv * 4.0f) * 0.25f * makeup;
                    R[i] = S.drvR.process (b * drv * 4.0f) * 0.25f * makeup;
                }
            }
            // body resonances
            for (int i = 0; i < n; ++i) S.body.process (L[i], R[i]);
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
            bool anyVoice = false; for (auto& v : S.v) anyVoice = anyVoice || v.active;
            active[s] = anyVoice || rms > 1.0e-6f;
        }

        // stage, width, late reverb
        std::memset (mixL, 0, sizeof (float) * (size_t) n); std::memset (mixR, 0, sizeof (float) * (size_t) n);
        float* bl[7]; float* br[7];
        for (int s = 0; s < 7; ++s) { bl[s] = secL[s]; br[s] = secR[s]; }
        const float space = pe[SPACE];
        const float mix = clamp01 (pe[MIX] * (0.6f + space * 0.8f));
        const float erLevel = 0.55f * (0.5f + 0.8f * space);
        stage.process (bl, br, active, mixL, mixR, n, erLevel, pe[BLEED]);
        const float w = pe[WIDTH];
        const float sideT = w <= 0.75f ? w / 0.75f : 1.0f + (w - 0.75f) * 2.0f;
        const float s0 = widthS; widthS += (sideT - widthS) * (1.0f - std::exp (-(float) n / (0.03f * sr)));
        for (int i = 0; i < n; ++i)
        {
            const float side = s0 + (widthS - s0) * (float) (i + 1) * invN;
            const float m = 0.5f * (mixL[i] + mixR[i]), d = 0.5f * (mixL[i] - mixR[i]) * side;
            mixL[i] = m + d; mixR[i] = m - d;
        }
        for (int i = 0; i < n; ++i) { outL[i] = mixL[i] * (1.0f - 0.35f * mix); outR[i] = mixR[i] * (1.0f - 0.35f * mix); }
        reverb.process (mixL, mixR, outL, outR, n, mix * 1.25f);

        // output level and safety limiter (no lookahead, so playing live stays immediate)
        const float volT = pe[VOLUME] <= 0.001f ? 0.0f : dbToGain (conv::volumeDb (pe[VOLUME]));
        const float v0 = volS; volS += (volT - volS) * (1.0f - std::exp (-(float) n / (0.02f * sr)));
        const float rel = std::exp (-1.0f / (0.12f * sr));
        for (int i = 0; i < n; ++i)
        {
            const float v = v0 + (volS - v0) * (float) (i + 1) * invN;
            float l = dcL.process (outL[i]) * v, r = dcR.process (outR[i]) * v;
            if (settings.safeLimiter)
            {
                const float pk = std::max (std::fabs (l), std::fabs (r));
                const float thr = 0.966f;   // -0.3 dBFS
                const float want = pk > thr ? thr / pk : 1.0f;
                limGain = want < limGain ? want : want + (limGain - want) * rel;
                l *= limGain; r *= limGain;
            }
            if (! std::isfinite (l) || ! std::isfinite (r)) { l = r = 0.0f; panicNow(); }
            outL[i] = l; outR[i] = r;
            outPeak[0] = std::max (outPeak[0], std::fabs (l)); outPeak[1] = std::max (outPeak[1], std::fabs (r));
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
                if (v.active && nv < 3) o.secPitch[s][nv++] = (float) v.target + (v.bend + chBendS) + v.ji * 0.01f;
            o.secVoices[s] = (uint8_t) nv;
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
        o.cpu = cpuAvg;
        snap.write (o);
    }

    // ------------------------------------------------------------ process
    void process (float* outL, float* outR, int numSamples, const MidiEvent* ev, int nev)
    {
        const auto t0 = std::chrono::steady_clock::now();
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
            while (e < nev && ev[e].pos <= pos) handleMidi (ev[e++]);
            int n = std::min (kCtl, numSamples - pos);
            if (e < nev && ev[e].pos < pos + n) n = std::max (1, ev[e].pos - pos);
            controlUpdate (n);
            renderBlock (outL + pos, outR + pos, n);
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

// ---------------------------------------------------------------- slot helper that needs Impl
} // namespace sk

namespace sk
{
Engine::Engine() : impl (std::make_unique<Impl>()) {}
Engine::~Engine() = default;
void Engine::prepare (double sr, int maxBlock) { impl->prepare (sr, maxBlock); }
void Engine::reset() { impl->resetVoices(); }
void Engine::setParam (int i, float v) { if (i >= 0 && i < NUM_PARAMS && std::isfinite (v)) impl->p[i] = v; }
void Engine::setTransport (double bpm, double ppq, bool playing) { impl->bpm = bpm > 0.0 ? bpm : 120.0; impl->ppq = ppq; impl->playing = playing; }
void Engine::process (float* l, float* r, int n, const MidiEvent* ev, int nev) { impl->process (l, r, n, ev, nev); }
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
} // namespace sk
