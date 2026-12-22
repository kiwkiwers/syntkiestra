// syntkiestra engine.
//
// Signal flow per control block (<= 32 samples):
//   MIDI / MPE / keyswitches -> held notes, with legato links between them -> harmonize ->
//   arranger -> section lines (up to four per section, plus a counter-line) -> chairs -> players.
//   Ostinato figures re-strike players on a tempo grid.
//   players: additive (harmonic series by Chebyshev recurrence, 8 players per SIMD group)
//          -> panned into section buses (+ shaped bow/breath noise, tonguing, scrapes, lift-offs)
//   section bus -> brass mutes (crossfaded) -> body resonances (all sections at once, SIMD)
//   -> level, mute, solo -> stage (direct sound + image-source early reflections per section
//   + bleed) -> width -> outputs: main (with CloudSeed late reverb) and one per section
//   -> output volume -> safety limiter per output
//
// Lines and players are sticky: a held note keeps its players, a line only moves when the note
// it plays is legato-linked to a new one, and players that finish a line rejoin the chord
// softly, never with an attack or a glide.
#include "Engine.h"
#include "Arranger.h"
#include "Harmony.h"
#include "Timbre.h"
#include "Reverb.h"
#include "Render.h"
#include <chrono>
#include <climits>
#include <cstring>
#if defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64)
 #include <xmmintrin.h>
#endif
#ifdef SK_TRACE   // test builds only: what every player does, for Tests/render.cpp
 #include <cstdio>
 #define SKT(...) std::printf (__VA_ARGS__)
#else
 #define SKT(...) ((void) 0)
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
constexpr int kVoiceRec = 8;               // line records per section: up to four playing, the rest just ended
constexpr int kGoneMax = 16;
constexpr float kJust[12] = { 0.0f, 11.7f, 3.9f, 15.6f, -13.7f, -2.0f, -9.8f, 2.0f, 13.7f, -15.6f, 17.6f, -11.7f };
constexpr float kSecGain[kNumSections] = { 1.0f, 0.95f, 0.95f, 1.05f, 1.15f, 0.85f, 1.05f, 0.95f, 1.15f };
constexpr float kSecSpread[kNumSections] = { 0.32f, 0.28f, 0.28f, 0.3f, 0.22f, 0.3f, 0.3f, 0.24f, 0.32f };
constexpr float kNoiseScale[kNumSections] = { 1.0f, 1.0f, 0.85f, 0.62f, 0.45f, 1.0f, 0.7f, 1.1f, 0.55f };
constexpr float kDynBoostDb[3] = { 0.0f, 2.0f, 9.0f };   // per family: how much louder ff gets than mf (brass blares)
constexpr float kPlayerGain = 0.12f;
constexpr float kTechFadeMs = 120.0f;      // technique changes blend over this long
constexpr float kGestureSilenceMs = 250.0f; // a chord counts as a new phrase after this much silence
constexpr double kFreshMs = 80.0;          // a note pressed this recently is new (it articulates)
constexpr double kOverlapConfirmMs = 220.0; // an overlapped note still held after this was a chord, not legato
constexpr float kJoinMs = 380.0f;          // players rejoining a held chord fade in over about this long

enum Entry { ENTRY_ATTACK, ENTRY_JOIN };
enum LegKind { LG_LEGATO, LG_FAST, LG_LINE, LG_SUSPEND };
enum VState { V_FREE, V_ACTIVE, V_GONE };
enum Curve { C_SMOOTH, C_SMOOTHER };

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
inline float smootherstep (float x) { x = clamp01 (x); return x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f); }

// insertion sort for the handful of section lines (std::sort trips GCC's bounds warning on tiny arrays)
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
    float pHost[NUM_PARAMS] {}; // values from the host
    float p[NUM_PARAMS] {};     // after preset morph
    float pe[NUM_PARAMS] {};    // after global modulation
    double nowMs = 0.0;
    uint64_t sampleCount = 0;
    double bpm = 120.0, ppq = 0.0; bool playing = false;
    bool offline = false;
    render::Fn renderFn = nullptr; const char* renderName = "";

    Settings settings; StageLayout layout; Routes routes; RouteTable rt; FigurePatterns figs; MorphTarget morphT;
    TripleBuffer<Settings> settingsIn; TripleBuffer<StageLayout> stageIn; TripleBuffer<Routes> routesIn;
    TripleBuffer<FigurePatterns> figsIn; TripleBuffer<MorphTarget> morphIn;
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
        double pressMs = 0.0;
        // legato: the note this one continues from (its order), and whether it has been taken over
        bool chain = false; uint32_t linkOrder = 0;
        bool takenOver = false; double takenAt = 0.0; uint32_t takenBy = 0;
        double rejoinUntil = -1.0;   // a note that came back (it was a chord note after all): sections may pick it up again
        bool live() const { return on || sustained; }
    };
    struct Gone { int note = -1; uint32_t order = 0; double atMs = -1.0e18, pressMs = -1.0e18; bool used = true, chain = false; uint32_t takenBy = 0; };
    Held held[kHeldMax];
    Gone gone[kGoneMax]; int goneW = 0;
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
    double nextRearrangeMs = 1.0e18;
    // notes pressed together are one hand movement; it waits a moment for the rest of its notes when several lines move
    double groupStart = -1.0e9, lastNoteOnMs = -1.0e9, holdUntil = -1.0e9; uint32_t groupFirst = 0;
    int pedalNote = -1;
    double lastOnsetMs = -1.0e9; float playFast = 0.0f;   // how quickly notes follow each other
    double silentSinceMs = -1.0e9;                         // when the orchestra last fell silent
    int lastKeyswitch = -1, lastMotionKeyswitch = -1;
    float chanBendPending[16] {}, chanPressPending[16] {}, chanSlidePending[16] {};
    bool chanPressPendingValid[16] {}, chanSlidePendingValid[16] {};

    // harmony
    float pcW[12] {};                      // what has been played lately, for key detection
    harmony::Key detected; int harmPrevDeg = -1;
    harmony::CounterLine ctrLine; int ctrSec = -1; unsigned chordMask = 0; int ctrSrc = -1;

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
        int state = V_FREE;
        int target = 60, src = -1; uint32_t srcOrder = 0, id = 0;
        uint32_t prevOrder = 0; double movedMs = -1.0e9;   // the note this line came from, while that can still turn out to be another line's
        int figTarget = -1;   // arpeggio note while a figure is running
        int entry = ENTRY_ATTACK, lgKind = LG_LEGATO;
        float zoneG = 1.0f;     // level of this note in this section (zone crossfades, arranger off)
        bool handover = false;  // a legato note passing into this section's zone: it fades in, no new attack
        float ji = 0.0f;
        float bend = 0.0f, press = 0.0f, slide = 0.5f, lift = 0.0f, vel = 0.8f; bool hasPress = false, hasSlide = false;
        bool top = false, gesture = false; int susTo = -1; double susAt = 0.0;
        uint64_t born = 0; float delayMs = 0.0f;
        double bornMs = 0.0, snapUntil = -1.0;   // a line that only just started takes a new note without a glide
        double onsetMs = 0.0, goneAt = 0.0;
        float pressSlow = 0.0f;
        bool active() const { return state == V_ACTIVE; }
        int sounding() const { return figTarget >= 0 ? figTarget : target; }
        int resolved() const { return susTo >= 0 ? susTo : target; }
    };
    struct Section
    {
        Voice v[kVoiceRec];
        int chairSlot[10];
        int seated = 0;
        double parkUntil = 0.0;   // a line just ended: wait this long for a legato note before rejoining
        bool resting = false;     // its line ended: it rests until you play something new, like a real section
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
        bool pluckMode = false;
        float sordX = 0.0f;
        int muteCur = 0; float muteX = 1.0f;
        // ostinato figure
        int64_t figLastStep = INT64_MIN; int figStep = -1; bool figOn = false; float figGate = 1.0f;
        double gestAt = -1.0e9; float gestDelay = 0.0f;   // the entry gesture this section is part of
    };
    Section sec[kNumSections];
    uint32_t voiceIdCounter = 1;

    struct Slot
    {
        bool active = false, released = false, started = false, pluck = false, legno = false, soft = false;
        int sec = 0, chair = 0, voice = 0; uint32_t voiceId = 0, seed = 0;
        double onsetMs = 0.0, releaseMs = 0.0;
        float delayMs = 0.0f;
        float pitch = 60.0f;
        float detune = 0.0f;
        float env = 0.0f, envAtRelease = 0.0f, attackMs = 100.0f, relMs = 400.0f, pizzTau = 1.0f, relHold = 0.0f;
        float accentDb = 0.0f, velocity = 0.8f;
        SmoothNoise driftP, driftA, vibN, rnd, growlN, raspN;
        double vibPhase = 0.0, tremPhase = 0.0, trillPhase = 0.0;
        float vibRate = 5.5f, growlV = 0.0f, rebowJit = 0.0f;
        float bowNext = 3000.0f, bowT = -1.0f, bowDur = 120.0f;
        float clickT = 1.0e9f;
        float lfoOff[3] {}; double lfoRetrig[3] {};
        ModEnv me[2];
        float gainL = 0.0f, gainR = 0.0f, gainLT = 0.0f, gainRT = 0.0f;
        float frozen[6] {};   // expression captured while live: bend, press, slide, lift, ji, hasPress
        float loud = 0.0f, rndValue = 0.0f;
        float topS = -1.0f;   // how much of the melody lift this player has (eases in and out)
        float zoneS = -1.0f;  // zone level, smoothed
        bool handover = false, snapNext = false;
        double chorusPh[2] {};   // chorus: two slow and fast pitch wobbles, each player at its own phase
        // chord motion: an excursion from the line's note to another note of the chord and back
        bool cmOn = false; double cmNext = -1.0, cmStart = 0.0, cmPhase = 0.0;
        float cmIv = 0.0f, cmMove = 40.0f, cmHold = 500.0f, cmDur = 300.0f, cmRate = 9.0f, cmGate = 0.0f;
        uint32_t cmCount = 0, cmMask = 0; int cmIvNote = -1;
        SmoothNoise wanderN;
        int lastTarget = -1;
        float fall = 0.0f;
        // legato transition: from, to, start, length, and what it does to level and colour on the way
        bool trOn = false; float trFrom = 60.0f, trTo = 60.0f, trDur = 50.0f, trDip = 0.0f, trDark = 0.0f, trDipDur = 50.0f, trOver = 0.0f;
        double trStart = 0.0; int trCurve = C_SMOOTH; uint32_t trCount = 0;
        // caught in its release by a legato note (small gap): the level comes back from where it was
        double catchMs = -1.0; float catchLevel = 0.0f, catchDur = 40.0f;
        // articulation
        float scoop0 = 0.0f, scoopTau = 30.0f, blat = 0.0f, scrape = 0.0f, tongue = 0.0f;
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
    float shaped[kMaxPartials];
    BodySimd bodies;
    SpecOut specTmp, specOld;

    // buses
    float secL[kNumSections][kCtl], secR[kNumSections][kCtl];
    float bleedL[kCtl], bleedR[kCtl];
    float mixL[kCtl], mixR[kCtl], verbL[kCtl], verbR[kCtl], erOutL[kCtl], erOutR[kCtl];
    Stage stage; Reverb reverb;
    DCBlock dc[kMaxOutputPairs][2];
    float widthS = 1.0f, volS = 1.0f, limGain[kMaxOutputPairs] {}, outPeak[2] {};
    float cpuAvg = 0.0f;
    uint16_t routedMask = 0;

    // ------------------------------------------------------------ helpers
    int ch (int i) const { return (int) std::lround (p[i]); }
    int techOf (int s) const { return ch (kTechIndex[s]); }
    bool isPizz (int s) const { return kSections[s].family == STRINGS && techOf (s) == tech::S_PIZZ; }
    bool isLegno (int s) const { return kSections[s].family == STRINGS && techOf (s) == tech::S_COLLEGNO; }
    bool isPluck (int s) const { return isPizz (s) || isLegno (s); }   // struck or plucked: every note sounds anew
    bool mpeOn() const { return settings.mpe == 1 || (settings.mpe == 0 && (mcmSeen || rotationSeen)); }
    bool legatoOn() const { return ch (LEGATO) == 1; }
    bool directOn() const { return ch (ARRANGER) == direct::OFF; }
    // which sections play: chosen by Size and Style with the arranger, by Orchestra without it
    bool secActive (int s) const { return directOn() ? inOrchestra (s, ch (ORCH)) : sectionOn (s, pe[SIZE], ch (STYLE)); }
    float gapMs() const { return conv::gapMs (pe[LGAP]); }
    float velCurve (float v) const { return settings.velCurve == 0 ? std::pow (v, 0.6f) : (settings.velCurve == 2 ? std::pow (v, 1.6f) : v); }
    int kCap() const { return offline ? 64 : settings.quality == 0 ? 24 : (settings.quality == 2 ? 64 : 40); }
    double beatsNow() const { return playing ? ppq : freeBeats; }
    float beatMs() const { return (float) (60000.0 / std::max (20.0, bpm)); }
    static int lane (int idx) { return idx & (kLanes - 1); }
    static int group (int idx) { return idx / kLanes; }
    harmony::Key keyNow() const
    {
        const int k = ch (KEY);
        if (k <= 0) return detected;
        return { k - 1, std::clamp (ch (SCALE), 0, harmony::kScales - 1) };
    }
    // ------------------------------------------------------------ the chord around a player
    bool inChord (int m) const { return ((chordMask >> harmony::pcOf (m)) & 1u) != 0; }
    // semitones to the nearest chord note above (dir 1) or below (dir -1), within maxSemis; 0 if none
    int chordStep (int note, int dir, int maxSemis) const
    {
        if (chordMask == 0) return 0;
        for (int d = 1; d <= maxSemis; ++d) if (inChord (note + dir * d)) return dir * d;
        return 0;
    }
    // the next note of the scale above
    int scaleStepUp (int note) const
    {
        const auto k = keyNow();
        for (int d = 1; d <= 2; ++d) if (harmony::inScale (harmony::pcOf (note + d), k)) return d;
        return 2;
    }
    // Smart trills trill to the chord: up to the nearest chord note a half step to a major third
    // above; with none that close, to the fallback interval.
    int smartTrill (int note, int fallback) const
    {
        const int c = chordStep (note, 1, 4);
        return c != 0 ? c : fallback;
    }

    int heldIndexOfOrder (uint32_t order) const
    {
        for (int i = 0; i < kHeldMax; ++i) if (held[i].live() && held[i].order == order) return i;
        return -1;
    }

    Impl()
    {
        for (int i = 0; i < NUM_PARAMS; ++i) pHost[i] = p[i] = pe[i] = paramDefs()[(size_t) i].def;
        for (int i = 0; i < 16; ++i) rpnMsb[i] = rpnLsb[i] = 127;
        for (float& g : limGain) g = 1.0f;
        reseed();
        std::memset (ampPrev, 0, sizeof (ampPrev)); std::memset (ampDelta, 0, sizeof (ampDelta));
        for (int i = 0; i < kSlots; ++i) { oc[i] = 1.0f; os[i] = 0.0f; rc[i] = 1.0f; rs[i] = 0.0f; }
        renderFn = render::select (true, &renderName);
    }

    // Every source of randomness back to its first value: rendering the same part twice gives the same audio.
    void reseed()
    {
        orderCounter = 1; voiceIdCounter = 1;
        for (int s = 0; s < kNumSections; ++s)
        {
            for (int& c : sec[s].chairSlot) c = -1;
            sec[s].noiseRng.seed (0x51u + (uint32_t) s * 977u);
            sec[s].breathPhase = 0.137 * s;
        }
        rndG.seed (0xA11CEu);
        for (double& ph : lfoPhase) ph = 0.0;
        stepPhase = 0.0; freeBeats = 0.0;
        ctrLine.reset(); harmPrevDeg = -1;
        for (float& w : pcW) w = 0.0f;
        detected = {};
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
        for (auto& g : gone) g = Gone();
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            for (auto& v : S.v) v = Voice();
            for (int& c : S.chairSlot) c = -1;
            S.seated = 0; S.parkUntil = 0.0; S.nGainL = S.nGainR = S.nGainLT = S.nGainRT = 0.0f;
            S.nfL.reset(); S.nfR.reset(); S.nhL.reset(); S.nhR.reset(); S.body.reset(); S.body.key = -1.0f; S.mute.reset(); S.muteOld.reset(); S.drvL.reset(); S.drvR.reset();
            S.energy = 0.0f; S.figLastStep = INT64_MIN; S.figStep = -1;
        }
        for (auto& sl : slots) sl = Slot();
        std::memset (ampPrev, 0, sizeof (ampPrev)); std::memset (ampDelta, 0, sizeof (ampDelta));
        for (int g = 0; g < kGroups; ++g) groupK[g] = 0;
        for (int i = 0; i < kSlots; ++i) laneK[i] = laneUse[i] = 0;
        bodies.reset();
        stage.reset(); reverb.clear();
        sustain = false; pedalNote = -1; nextRearrangeMs = 1.0e18;
        groupStart = lastNoteOnMs = holdUntil = -1.0e9; groupFirst = 0;
        ctrLine.reset();
        for (float& g : limGain) g = 1.0f;
    }

    void setOffline (bool off)
    {
        if (off == offline) return;
        offline = off;
        if (off) restart();
    }

    // An export starts from the same state every time: whatever was played live before doesn't leak in.
    void restart()
    {
        resetVoices(); reseed();
        nowMs = 0.0; sampleCount = 0;
        wheel = wheelS = 0.0f; expr = exprS = 1.0f; breathCC = breathS = 0.0f;
        chPress = chPressS = 0.0f; chSlide = chSlideS = 0.5f; chBend = chBendS = 0.0f; chHasPress = chHasSlide = false;
        for (int c = 0; c < 16; ++c) { chanBendPending[c] = chanPressPending[c] = 0.0f; chanSlidePending[c] = 0.5f; chanPressPendingValid[c] = chanSlidePendingValid[c] = false; }
        lastVel = 0.8f; lastKey = 60.0f; lastLift = 0.0f;
        dynLive = dynTarget = pHost[DYN]; lastDynParam = -1.0f;
        needRearrange = false; lastOnsetMs = -1.0e9; playFast = 0.0f; silentSinceMs = -1.0e9; lastKeyswitch = -1; lastMotionKeyswitch = -1;
        chordMask = 0; ctrSrc = -1; ctrSec = -1;
        rndVal = stepVal = 0.0f; envG[0] = ModEnv(); envG[1] = ModEnv();
        for (float& v : srcG) v = 0.0f;
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            S.level = 0.0f; S.levelT = 0.0f; S.seated = 0; S.activeSlots = 0; S.quietSamples = 1 << 30; S.resting = false;
            S.lastSpecNoiseHz = 3000.0f; S.lastSpecNoiseQ = 0.7f;
            S.techCur = S.techPrev = techOf (s); S.techX = 1.0f; S.pluckMode = isPluck (s);
            S.sordX = kSections[s].family == STRINGS && ch (kMuteIndex[s]) == 1 ? 1.0f : 0.0f;
            S.muteCur = kSections[s].family == BRASS ? ch (kMuteIndex[s]) : 0; S.muteX = 1.0f;
            S.figOn = false; S.figGate = 1.0f;
        }
        for (int i = 0; i < kSlots; ++i) { oc[i] = 1.0f; os[i] = 0.0f; rc[i] = 1.0f; rs[i] = 0.0f; }
        for (auto& o : dc) { o[0] = DCBlock(); o[1] = DCBlock(); o[0].setup (sr); o[1].setup (sr); }
        widthS = 1.0f; volS = 1.0f; for (float& a : lastArr) a = -1.0f; playersSounding = 0;
    }

    void request (int index, float value)
    {
        for (int i = 0; i < numRequests; ++i) if (requests[i].index == index) { requests[i].value = value; return; }
        if (numRequests < 64) requests[numRequests++] = { index, value };
    }

    // ------------------------------------------------------------ MIDI
    int findHeld (int c, int note) const
    {
        for (int i = 0; i < kHeldMax; ++i) if (held[i].on && held[i].ch == c && held[i].note == note) return i;
        return -1;
    }
    int latestOnChannel (int c) const
    {
        int best = -1; uint32_t bo = 0;
        for (int i = 0; i < kHeldMax; ++i) if (held[i].live() && held[i].ch == c && held[i].order >= bo) { best = i; bo = held[i].order; }
        return best;
    }
    bool isMaster (int c) const { return c == (mpeZoneMaster == 0 ? 0 : 15); }
    static constexpr int kMotionKeyswitches = 6;   // after the technique keys: off, trill, flutter, alternate, glide, harmonics
    bool isKeyswitch (int note) const { return settings.keyswitchStart >= 0 && note >= settings.keyswitchStart && note < settings.keyswitchStart + tech::kKeyswitches + kMotionKeyswitches; }

    // A keyswitch sets every section to the closest technique of its family, at once.
    // A chord-motion keyswitch sets every section's chord motion at once.
    void applyMotionKeyswitch (int m)
    {
        m = std::clamp (m, 0, kMotionKeyswitches - 1);
        lastMotionKeyswitch = m;
        for (int s = 0; s < kNumSections; ++s)
        {
            p[kCmIndex[s]] = pHost[kCmIndex[s]] = (float) m;
            request (kCmIndex[s], (float) m);
        }
    }
    void applyKeyswitch (int slot)
    {
        if (slot >= tech::kKeyswitches) { applyMotionKeyswitch (slot - tech::kKeyswitches); return; }
        slot = std::clamp (slot, 0, tech::kKeyswitches - 1);
        lastKeyswitch = slot;
        for (int s = 0; s < kNumSections; ++s)
        {
            const int t = tech::kKeyswitchMap[slot][kSections[s].family];
            p[kTechIndex[s]] = pHost[kTechIndex[s]] = (float) t;
            request (kTechIndex[s], (float) t);
        }
    }

    void noteGone (const Held& h)
    {
        Gone& g = gone[goneW]; goneW = (goneW + 1) % kGoneMax;
        g.note = h.note; g.order = h.order; g.atMs = nowMs; g.used = h.takenOver; g.takenBy = h.takenBy;   // a note already taken over can't be taken again
        g.pressMs = h.pressMs; g.chain = h.chain;
    }

    // Which earlier note does each new note continue? Notes pressed together form one group, and the whole
    // group is matched to the notes before it at once: lines never cross, and each earlier note is
    // continued by one new note at most. Runs again as more notes of the group arrive, and when an
    // earlier note is released (that is the proof of which line moved).
    static constexpr double kGroupGapMs = 45.0, kGroupMaxMs = 70.0, kGroupHoldMs = 26.0, kRelinkMs = 160.0;
    void linkGroup()
    {
        int g[kHeldMax], ng = 0;
        for (int i = 0; i < kHeldMax; ++i) if (held[i].on && held[i].order >= groupFirst) g[ng++] = i;
        if (ng == 0) return;
        auto inGroup = [&] (uint32_t order) { return order >= groupFirst; };
        // forget what this group took before
        for (auto& h : held) if (h.takenOver && inGroup (h.takenBy)) { h.takenOver = false; h.takenBy = 0; }
        for (auto& x : gone) if (x.used && x.takenBy != 0 && inGroup (x.takenBy)) { x.used = false; x.takenBy = 0; }
        struct Src { int note, held, gone; uint32_t order; double pressMs; bool chain; int limit; float cost; };
        Src src[kHeldMax + kGoneMax]; int ns = 0;
        if (legatoOn())
        {
            const double gap = gapMs();
            for (int i = 0; i < kGoneMax; ++i)
            {   // ended within the gap before the group, or since it began
                const Gone& x = gone[i];
                if (x.used || x.note < 0 || inGroup (x.order) || groupStart - x.atMs > gap + 0.5) continue;
                src[ns++] = { x.note, -1, i, x.order, x.pressMs, x.chain, 14, -4.0f };
            }
            for (int i = 0; i < kHeldMax; ++i)
            {   // still held: not a note from the same roll, nor one held under everything for a while
                const Held& h = held[i];
                if (! h.on || h.takenOver || inGroup (h.order)) continue;
                const double age = groupStart - h.pressMs;
                if (age < (h.chain ? 25.0 : 70.0) || (age > 2500.0 && ! h.chain)) continue;
                src[ns++] = { h.note, i, -1, h.order, h.pressMs, h.chain, 12, 0.0f };
            }
        }
        double newest = -1.0e18; bool anyChain = false; int together = 1;
        for (int i = 0; i < ns; ++i) { newest = std::max (newest, src[i].pressMs); anyChain = anyChain || src[i].chain; }
        for (int i = 0; i < ns; ++i)
        {
            Src& q = src[i];
            int mates = 0;
            for (int k = 0; k < ns; ++k) if (std::fabs (src[k].pressMs - q.pressMs) < 70.0) ++mates;
            for (const Held& h : held)   // including notes too new to be continued yet: a slowly rolled chord
                if (h.on && ! inGroup (h.order) && ! h.takenOver && ! h.chain && groupStart - h.pressMs < 70.0 && std::fabs (h.pressMs - q.pressMs) < 70.0) ++mates;
            together = std::max (together, mates);
            // part of a chord while fewer notes move: a step is a moving line, a wider interval is a note added to the chord
            if (q.held >= 0 && ! q.chain && mates > ng) q.limit = mates == 2 ? 5 : 2;
            if (anyChain && ! q.chain) q.cost += 3.0f;
            if (newest - q.pressMs > 400.0) q.cost += 3.0f;
        }
        std::sort (src, src + ns, [] (const Src& a, const Src& b) { return a.note != b.note ? a.note < b.note : a.order < b.order; });
        std::sort (g, g + ng, [&] (int a, int b) { return held[a].note != held[b].note ? held[a].note < held[b].note : held[a].order < held[b].order; });
        // cheapest matching that keeps the lines in order
        static constexpr float kNone = 24.0f;   // a new note that continues nothing
        float f[kHeldMax + kGoneMax + 1][kHeldMax + 1]; uint8_t from[kHeldMax + kGoneMax + 1][kHeldMax + 1];
        for (int a = 0; a <= ns; ++a)
            for (int b = 0; b <= ng; ++b)
            {
                if (a == 0 && b == 0) { f[0][0] = 0.0f; from[0][0] = 0; continue; }
                float best = 1.0e9f; uint8_t w = 0;
                if (a > 0) { best = f[a - 1][b]; w = 1; }
                if (b > 0 && f[a][b - 1] + kNone < best) { best = f[a][b - 1] + kNone; w = 2; }
                if (a > 0 && b > 0)
                {
                    const int d = std::abs (src[a - 1].note - held[g[b - 1]].note);
                    const float c = f[a - 1][b - 1] + (float) d + src[a - 1].cost;
                    if (d <= src[a - 1].limit && c < best) { best = c; w = 3; }
                }
                f[a][b] = best; from[a][b] = w;
            }
        int link[kHeldMax]; for (int& l : link) l = -1;
        for (int a = ns, b = ng; a > 0 || b > 0;)
        {
            const uint8_t w = from[a][b];
            if (w == 3) { link[b - 1] = a - 1; --a; --b; }
            else if (w == 2) --b;
            else --a;
        }
        bool any = false;
        for (int b = 0; b < ng; ++b)
        {
            Held& h = held[g[b]];
            const uint32_t was = h.linkOrder;
            h.chain = link[b] >= 0; h.linkOrder = link[b] >= 0 ? src[link[b]].order : 0;
            SKT ("%8.1f  link %d(%u) <- %d(%u)\n", nowMs, h.note, h.order, link[b] >= 0 ? src[link[b]].note : -1, h.linkOrder);
            if (link[b] < 0) { needRearrange = needRearrange || was != 0; continue; }
            any = true;
            const Src& q = src[link[b]];
            if (q.gone >= 0) { gone[q.gone].used = true; gone[q.gone].takenBy = h.order; }
            else
            {
                held[q.held].takenOver = true; held[q.held].takenAt = nowMs; held[q.held].takenBy = h.order;
                nextRearrangeMs = std::min (nextRearrangeMs, nowMs + kOverlapConfirmMs + 1.0);
            }
            if (was != h.linkOrder) needRearrange = true;
        }
        // several lines are moving and not all their notes are here yet: wait for them a moment.
        // The earlier notes keep sounding meanwhile, so nothing is heard of it.
        holdUntil = any && ng < together && nowMs - groupStart < kGroupHoldMs ? groupStart + kGroupHoldMs : -1.0e9;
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
                noteGone (held[i]);
            }
        }
        Held& h = held[i];
        h = Held();
        h.on = true; h.note = note; h.ch = c; h.order = orderCounter++;
        h.vel = velCurve (vel / 127.0f);
        h.pressMs = nowMs;
        if (nowMs - lastNoteOnMs > kGroupGapMs || nowMs - groupStart > kGroupMaxMs) { groupStart = nowMs; groupFirst = h.order; }
        lastNoteOnMs = nowMs;
        linkGroup();
        if (mpeOn() && ! isMaster (c))
        {   // MPE sends per-note expression on the channel just before the note: keep it
            h.bend = h.bendS = chanBendPending[c];
            if (chanPressPendingValid[c]) { h.press = h.pressS = chanPressPending[c]; h.hasPress = true; }
            if (chanSlidePendingValid[c]) { h.slide = h.slideS = chanSlidePending[c]; h.hasSlide = true; }
        }
        lastVel = h.vel; lastKey = (float) note;
        // key detection
        pcW[harmony::pcOf (note)] += 0.6f + h.vel;
        detected = harmony::detectKey (pcW, detected);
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
        if (! h.sustained)
        {
            noteGone (h);
            if (h.order < groupFirst && ! h.takenOver && nowMs - groupStart < kRelinkMs) linkGroup();   // this is the line that moved
        }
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
                    for (auto& h : held) if (h.sustained) { h.sustained = false; noteGone (h); }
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
        if (! secActive (s)) return 0;
        int n = playersFor (s, size);
        // player limit: scale the seated count when the limit is under the full orchestra
        int total = 0;
        for (int k = 0; k < kNumSections; ++k) if (secActive (k)) total += playersFor (k, size);
        const int lim = std::min (settings.playerLimit, kMaxChairs);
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
        for (int s = 0; s < kNumSections; ++s)
        {
            float f = 0.0f;
            const float rank = kSections[s].rank;
            switch (shape)
            {
                case 1: f = rank / 4.0f; break;
                case 2: f = 1.0f - rank / 4.0f; break;
                case 3: { const float ang = std::acos (clampf (layout.pan[s], -1.0f, 1.0f)) * 57.29578f; f = clamp01 ((180.0f - ang) / 180.0f); break; }
                case 4: f = r.unit(); break;
                case 6: f = 0.25f * rank / 4.0f; break;   // rise: everyone together, the low sections a touch first
                default: break;
            }
            float dd = f * sp * amt;
            if (grid > 0.0f) dd = std::round (dd / grid) * grid;
            dd += (r.unit() - 0.5f) * pe[HUMAN] * 90.0f;
            d[s] = std::max (0.0f, dd);
        }
    }

    int newVoice (int s, const ArrNote& n, int entry, float delayMs, bool gesture)
    {
        auto& S = sec[s];
        int vi = -1;
        for (int i = 0; i < kVoiceRec; ++i) if (S.v[i].state == V_FREE) { vi = i; break; }
        if (vi < 0)
        {   // reuse the line that ended longest ago
            double oldest = 1.0e18;
            for (int i = 0; i < kVoiceRec; ++i) if (S.v[i].state == V_GONE && S.v[i].goneAt < oldest) { oldest = S.v[i].goneAt; vi = i; }
        }
        if (vi < 0) return -1;
        Voice& v = S.v[vi];
        v = Voice();
        v.state = V_ACTIVE; v.target = n.midi; v.src = n.src; v.srcOrder = held[n.src].order; v.id = voiceIdCounter++;
        v.entry = entry; v.born = sampleCount; v.bornMs = nowMs; v.delayMs = delayMs; v.onsetMs = nowMs + delayMs; v.gesture = gesture;
        v.vel = held[n.src].vel;
        pullExpression (v, true);
        return vi;
    }
    void releaseVoice (int s, int vi) { sec[s].v[vi].state = V_GONE; sec[s].v[vi].goneAt = nowMs; sec[s].v[vi].figTarget = -1; }

    bool anyVoice() const
    {
        for (int s = 0; s < kNumSections; ++s) for (auto& v : sec[s].v) if (v.active()) return true;
        return false;
    }

    // A legato note caught a player in its release: the player carries on into the new note.
    void catchSlot (int idx)
    {
        Slot& P = slots[idx];
        SKT ("%8.1f  %-3s chair %d  caught (level %.2f)\n", nowMs, kSections[P.sec].id, P.chair, P.env);
        P.released = false;
        P.catchLevel = P.env; P.catchMs = nowMs;
        P.catchDur = 25.0f + 0.4f * conv::glideMs (pe[GLIDE]);
        P.me[0].resume(); P.me[1].resume();
    }

    // reshuffle: the arrangement itself changed (size, mode, style...), so every section takes its new share
    void rearrange (bool reshuffle = false)
    {
        needRearrange = false;
        const bool legato = legatoOn();
        const double gap = gapMs();
        const int oct = (ch (OCTAVE) - 2) * 12;
        ArrNote notes[kHeldMax + 8]; int k = 0;
        for (int i = 0; i < kHeldMax; ++i) if (held[i].live() && ! held[i].takenOver) notes[k++] = { held[i].note + oct, i };
        auto sortNotes = [&]
        {
            std::sort (notes, notes + k, [&] (const ArrNote& a, const ArrNote& b)
                       { return a.midi != b.midi ? a.midi < b.midi : held[a.src].order < held[b.src].order; });
            int w = 0; for (int i = 0; i < k; ++i) if (w == 0 || notes[w - 1].midi != notes[i].midi) notes[w++] = notes[i]; k = w;
        };
        sortNotes();
        const int melodyMidi = k > 0 ? notes[k - 1].midi : -1;
        const int highestSrc = k > 0 ? notes[k - 1].src : -1;
        const bool dir = directOn();
        // harmonize: one finger becomes a chord in the key
        if (! dir && ch (HARM) != harmony::H_OFF && k == 1)
        {
            int gen[5];
            const int n = harmony::harmonize (notes[0].midi, ch (HARM), keyNow(), harmPrevDeg, gen);
            for (int i = 0; i < n; ++i) notes[k++] = { gen[i], notes[0].src };
            sortNotes();
        }
        chordMask = 0;
        for (int i = 0; i < k; ++i) chordMask |= 1u << harmony::pcOf (notes[i].midi);

        Arrangement arr;
        ArrangeSettings as;
        as.mode = ch (MODE); as.style = ch (STYLE); as.voicing = ch (VOICING); as.dbl = pe[DOUBLE]; as.size = pe[SIZE];
        for (int s = 0; s < kNumSections; ++s) as.seated[s] = sec[s].seated;
        if (dir)
        {   // arranger off: what you play is what sounds, each note by the sections whose zone covers it
            DirectSettings ds;
            ds.zones = ch (ZONES); ds.orch = ch (ORCH); ds.split = direct::splitNote (p[SPLIT]);
            for (int s = 0; s < kNumSections; ++s) ds.seated[s] = sec[s].seated;
            directArrange (notes, k, ds, arr);
        }
        else
        {
            arrange (notes, k, as, arr);
            if (! reshuffle) keepParts (arr);
        }
        if (! dir && k > 0 && ch (PEDAL) == 1)
        {
            if (pedalNote < 0) pedalNote = fitRange (CB, notes[0].midi);
            if (pedalNote >= 0 && sectionOn (CB, as.size, as.style)) { arr.count[CB] = 1; arr.n[CB][0] = { pedalNote, notes[0].src }; }
        }
        if (k == 0) pedalNote = -1;

        // counter-line: its section plays one moving line instead of its share of the chord
        ctrSec = dir ? -1 : harmony::kCounterSection[std::clamp (ch (CTR), 0, harmony::kCounterSections - 1)];
        if (ctrSec >= 0 && ! sectionOn (ctrSec, as.size, as.style)) ctrSec = -1;
        if (ctrSec >= 0 && k > 0)
        {
            const auto& si = kSections[ctrSec];
            ctrLine.step (counterStep(), chordMask, keyNow(), si.lo, si.hi, pe[CTRMOVE]);
            ctrSrc = highestSrc;
            arr.count[ctrSec] = 1; arr.n[ctrSec][0] = { ctrLine.note, ctrSrc };
        }
        if (k == 0) ctrLine.reset();

        // a chord starting after a real silence is a new phrase: it gets the entry gesture
        const bool silent = ! anyVoice();
        const bool gesture = ! dir && silent && k > 0 && nowMs - silentSinceMs >= kGestureSilenceMs;
        float delays[kNumSections] {};
        if (gesture)
        {
            computeDelays (delays);
            for (int s = 0; s < kNumSections; ++s) { sec[s].gestAt = nowMs; sec[s].gestDelay = delays[s]; }
            if (! playing) freeBeats = 0.0;   // figures start with the phrase
            for (auto& S : sec) S.figLastStep = INT64_MIN;
        }

        for (int s = 0; s < kNumSections; ++s)
        {
            if (reshuffle || k == 0) sec[s].resting = false;
            reconcile (s, arr, legato, gap, gesture, delays[s], melodyMidi, highestSrc);
        }

        if (gesture && ch (SUSPEND) == 1 && k >= 2)
        {
            const int bassPc = harmony::pcOf (notes[0].midi);
            for (int s = 0; s < kNumSections; ++s)
                for (auto& v : sec[s].v)
                {
                    if (! v.active() || v.born != sampleCount) continue;
                    const int iv = (((v.target - bassPc) % 12) + 12) % 12;
                    if (iv == 3 || iv == 4)
                    {
                        v.susTo = v.target; v.target += 5 - iv; v.lgKind = LG_SUSPEND;
                        v.susAt = nowMs + v.delayMs + 450.0 + pe[SPREAD] * 500.0;
                    }
                }
        }
        for (int s = 0; s < kNumSections; ++s) assignChairs (s);
        if (anyVoice()) silentSinceMs = 1.0e18; else if (silentSinceMs > nowMs) silentSinceMs = nowMs;
    }

    // A section changes its part only when it gets a note you just played (or one that legato
    // continues). Otherwise it keeps playing what it plays, minus notes that ended: taking a note away
    // or adding one elsewhere never shuffles the other sections around.
    bool freshFor (const ArrNote& n) const
    {
        const Held& h = held[n.src];
        return nowMs - h.pressMs <= kFreshMs || h.rejoinUntil >= nowMs;
    }
    void keepParts (Arrangement& arr)
    {
        for (int s = 0; s < kNumSections; ++s)
        {
            bool fresh = false;
            for (int i = 0; i < arr.count[s]; ++i) fresh = fresh || freshFor (arr.n[s][i]);
            if (fresh) continue;
            const auto& S = sec[s];
            ArrNote keep[kMaxVoices]; int n = 0;
            for (const auto& v : S.v)
            {
                if (! v.active() || n >= kMaxVoices || v.src < 0 || v.src >= kHeldMax) continue;
                const Held& h = held[v.src];
                if (! h.live() || h.order != v.srcOrder || h.takenOver) continue;
                keep[n++] = { v.resolved(), v.src, v.zoneG };
            }
            arr.count[s] = n;
            for (int i = 0; i < n; ++i) arr.n[s][i] = keep[i];
        }
    }

    // One section: keep what still plays, carry lines legato into new notes, end the rest, start new lines.
    void reconcile (int s, const Arrangement& arr, bool legato, double gap, bool gesture, float delay, int melodyMidi, int highestSrc)
    {
        auto& S = sec[s];
        const auto& si = kSections[s];
        const bool pluck = isPluck (s);
        const int m = arr.count[s];
        ArrNote want[kMaxVoices];
        for (int i = 0; i < m; ++i) want[i] = arr.n[s][i];

        const bool dir = directOn();
        // a held note keeps its octave in this section when the arrangement around it changes
        for (int j = 0; j < m && ! dir; ++j)
            for (auto& v : S.v)
            {
                if (! v.active() || v.src != want[j].src || v.srcOrder != held[want[j].src].order) continue;
                const int cur = v.resolved();
                if (cur == want[j].midi || (cur - want[j].midi) % 12 != 0 || cur < si.lo || cur > si.hi) continue;
                bool taken = false; for (int q = 0; q < m; ++q) if (want[q].midi == cur) taken = true;
                if (! taken) want[j].midi = cur;
            }

        bool used[kMaxVoices] {}, kept[kVoiceRec] {}, undone[kVoiceRec] {};
        // 0. a line that has only just moved, to a note that turned out to continue another line, goes back a step
        for (int vi = 0; vi < kVoiceRec; ++vi)
        {
            Voice& v = S.v[vi];
            if (! v.active() || v.prevOrder == 0 || nowMs - v.movedMs > kRelinkMs + 20.0 || v.src < 0 || v.src >= kHeldMax) continue;
            const Held& h = held[v.src];
            if (h.order == v.srcOrder && h.linkOrder != v.prevOrder) { v.srcOrder = v.prevOrder; v.prevOrder = 0; undone[vi] = true; }
        }
        for (int j = 0; j < m; ++j)   // its own note is still held after all
            for (int vi = 0; vi < kVoiceRec && ! used[j]; ++vi)
                if (undone[vi] && ! kept[vi] && S.v[vi].srcOrder == held[want[j].src].order)
                {
                    Voice& v = S.v[vi];
                    v.target = want[j].midi; v.susTo = -1; v.src = want[j].src; v.lgKind = LG_LEGATO; v.zoneG = want[j].g;
                    used[j] = true; kept[vi] = true;
                }
        // 1. the same note is still wanted: the line simply continues
        for (int j = 0; j < m; ++j)
            for (int vi = 0; vi < kVoiceRec && ! used[j]; ++vi)
            {
                Voice& v = S.v[vi];
                if (! v.active() || kept[vi] || undone[vi] || v.resolved() != want[j].midi) continue;
                if (pluck && held[want[j].src].order != v.srcOrder && nowMs - held[want[j].src].pressMs <= kFreshMs) continue;   // a new pluck
                used[j] = true; kept[vi] = true;
                v.src = want[j].src; v.srcOrder = held[want[j].src].order; v.zoneG = want[j].g;
            }
        // 2. a line that only just started takes a note you just played instead, with no second
        //     attack: chords played by hands arrive a few milliseconds apart
        {
            int wj[kMaxVoices], nw = 0, cv[kMaxVoices], nc = 0;
            auto activeLink = [&] (const Held& h)
            {   // a legato note whose previous note this section is still playing moves legato instead (below)
                if (! legato || ! h.chain) return false;
                for (const auto& v : S.v) if (v.active() && v.srcOrder == h.linkOrder) return true;
                return false;
            };
            for (int j = 0; j < m; ++j)
            {
                const Held& h = held[want[j].src];
                if (! used[j] && nowMs - h.pressMs <= kFreshMs && ! activeLink (h) && nw < kMaxVoices) wj[nw++] = j;
            }
            for (int vi = 0; vi < kVoiceRec && nw > 0; ++vi)
            {
                const Voice& v = S.v[vi];
                if (v.active() && ! kept[vi] && v.entry == ENTRY_ATTACK && nowMs - v.bornMs < 120.0 && nc < kMaxVoices) cv[nc++] = vi;
            }
            if (nc > 0 && nw > 0)
            {
                float cur[kMaxVoices]; int tg[kMaxVoices], map[kMaxVoices];
                for (int i = 0; i < nc; ++i) cur[i] = (float) S.v[cv[i]].resolved();
                for (int i = 0; i < nw; ++i) tg[i] = want[wj[i]].midi;
                assignVoices (cur, nc, tg, nw, map);
                for (int i = 0; i < nw; ++i)
                {
                    if (map[i] < 0) continue;
                    const int vi = cv[map[i]];
                    Voice& v = S.v[vi];
                    const ArrNote& w = want[wj[i]];
                    v.target = w.midi; v.susTo = -1; v.src = w.src; v.srcOrder = held[w.src].order; v.vel = held[w.src].vel; v.zoneG = w.g;
                    v.snapUntil = nowMs + 40.0;
                    SKT ("%8.1f  %-3s line %d  retarget -> %d\n", nowMs, kSections[s].id, vi, w.midi);
                    used[wj[i]] = true; kept[vi] = true;
                }
            }
        }
        // 3. legato: lines playing (or that just ended) the note a new one continues from move to it
        if (legato && ! pluck)
        {
            for (int j = 0; j < m; ++j)
            {
                if (used[j]) continue;
                const Held& B = held[want[j].src];
                if (! B.chain) continue;
                // every wanted note continuing from the same note, and every line that played it
                int wj[kMaxVoices], nw = 0, cv[kMaxVoices], nc = 0;
                for (int q = j; q < m; ++q) if (! used[q] && held[want[q].src].chain && held[want[q].src].linkOrder == B.linkOrder && nw < kMaxVoices) wj[nw++] = q;
                for (int vi = 0; vi < kVoiceRec; ++vi)
                {
                    const Voice& v = S.v[vi];
                    if (kept[vi] || v.srcOrder != B.linkOrder) continue;
                    bool catchable = false;
                    if (v.state == V_GONE && nowMs - v.goneAt <= gap + 1.0)
                        for (int c = 0; c < 10; ++c)
                        {
                            const int sl = S.chairSlot[c];
                            catchable = catchable || (sl >= 0 && slots[sl].active && slots[sl].released && slots[sl].voice == vi && slots[sl].voiceId == v.id);
                        }
                    if ((v.active() || catchable) && nc < kMaxVoices) cv[nc++] = vi;
                }
                if (nc == 0) continue;
                float cur[kMaxVoices]; int tg[kMaxVoices], map[kMaxVoices];
                for (int i = 0; i < nc; ++i) cur[i] = (float) S.v[cv[i]].resolved();
                for (int i = 0; i < nw; ++i) tg[i] = want[wj[i]].midi;
                assignVoices (cur, nc, tg, nw, map);
                for (int i = 0; i < nw; ++i)
                {
                    if (map[i] < 0) continue;
                    const int vi = cv[map[i]];
                    Voice& v = S.v[vi];
                    const ArrNote& w = want[wj[i]];
                    if (v.state == V_GONE)
                    {   // caught within the gap: its players come back from their release
                        v.state = V_ACTIVE;
                        for (int c = 0; c < 10; ++c)
                        {
                            const int sl = S.chairSlot[c];
                            if (sl >= 0 && slots[sl].active && slots[sl].released && slots[sl].voice == vi && slots[sl].voiceId == v.id) catchSlot (sl);
                        }
                    }
                    v.prevOrder = v.srcOrder; v.movedMs = nowMs;
                    v.target = w.midi; v.susTo = -1; v.src = w.src; v.srcOrder = held[w.src].order;
                    v.lgKind = LG_LEGATO; v.vel = held[w.src].vel; v.zoneG = w.g;
                    used[wj[i]] = true; kept[vi] = true;
                }
            }
        }
        for (int vi = 0; vi < kVoiceRec; ++vi)   // nothing better for a line that went back: it stays where it is
            for (int j = 0; j < m && undone[vi] && ! kept[vi]; ++j)
                if (! used[j] && S.v[vi].resolved() == want[j].midi)
                {
                    S.v[vi].src = want[j].src; S.v[vi].srcOrder = held[want[j].src].order; S.v[vi].zoneG = want[j].g;
                    used[j] = true; kept[vi] = true;
                }
        // 4. lines this section no longer plays end (and wait out the gap for a legato note)
        bool ended = false;
        for (int vi = 0; vi < kVoiceRec; ++vi)
            if (S.v[vi].active() && ! kept[vi]) { SKT ("%8.1f  %-3s line %d  ends %d (wants %d notes)\n", nowMs, kSections[s].id, vi, S.v[vi].target, m); releaseVoice (s, vi); ended = true; }
        if (ended)
        {
            S.resting = true;
            if (legato && ! pluck && gap > 0.0)
            {
                S.parkUntil = std::max (S.parkUntil, nowMs + gap);
                nextRearrangeMs = std::min (nextRearrangeMs, S.parkUntil + 1.0);
            }
        }
        // 5. new lines: a note you just played articulates. A note that was already sounding joins
        //    softly, but not in a section that just finished its line: that one rests.
        for (int j = 0; j < m; ++j)
        {
            if (used[j]) continue;
            const Held& h = held[want[j].src];
            const bool fresh = nowMs - h.pressMs <= kFreshMs;
            if (fresh && dir && legato && h.chain && ! pluck)
            {   // arranger off: a legato line passing into this section's zone fades in instead of attacking
                const int vi = newVoice (s, want[j], ENTRY_JOIN, 0.0f, false);
                if (vi >= 0) { S.v[vi].handover = true; S.v[vi].zoneG = want[j].g; }
                continue;
            }
            if (fresh)
            {   // notes arriving just after a phrase's first chord join its entry gesture
                const bool inGest = gesture || (! dir && nowMs - S.gestAt < 90.0);
                const float d = gesture ? delay : inGest ? std::max (0.0f, S.gestDelay - (float) (nowMs - S.gestAt)) : 0.0f;
                const int vi = newVoice (s, want[j], ENTRY_ATTACK, d, inGest);
                if (vi >= 0) S.v[vi].zoneG = want[j].g;
                S.resting = false; continue;
            }
            if (pluck) continue;                                 // nothing to re-pluck
            if (legato && S.parkUntil > nowMs) continue;          // waiting for a legato note
            if (! dir && S.resting && h.rejoinUntil < nowMs) continue;   // resting after its line (with the arranger off, every held note in a zone sounds)
            const int vi = newVoice (s, want[j], ENTRY_JOIN, 0.0f, false);
            if (vi >= 0) S.v[vi].zoneG = want[j].g;
        }
        for (auto& v : S.v)
            if (v.active()) v.top = v.src == highestSrc && melodyMidi >= 0 && ((v.target - melodyMidi) % 12) == 0;
    }

    // Players stay with their line. New lines get free players first, then share with the biggest
    // line; players whose line ended rejoin the thinnest line softly once the gap has passed.
    void assignChairs (int s)
    {
        auto& S = sec[s];
        const int N = S.seated;
        int lineOf[10]; int count[kVoiceRec] {};
        for (int j = 0; j < 10; ++j)
        {
            lineOf[j] = -1;
            const int sl = S.chairSlot[j];
            if (j >= N) { if (sl >= 0) { releaseSlot (sl); S.chairSlot[j] = -1; } continue; }
            if (sl < 0) continue;
            Slot& P = slots[sl];
            if (! P.active) { S.chairSlot[j] = -1; continue; }
            const Voice& V = S.v[P.voice];
            if (V.active() && V.id == P.voiceId && ! P.released) { lineOf[j] = P.voice; ++count[P.voice]; }
            else if (! P.released) releaseSlot (sl);
        }
        int lines = 0;
        for (int vi = 0; vi < kVoiceRec; ++vi) lines += S.v[vi].active() ? 1 : 0;
        if (lines == 0 || N == 0) return;
        const int share = std::max (1, N / lines);
        auto place = [&] (int j, int vi, int entry)
        {
            const int old = S.chairSlot[j];
            const bool young = old >= 0 && slots[old].active && ! slots[old].released && entry == ENTRY_ATTACK && ! slots[old].soft
                               && (! slots[old].started || nowMs - slots[old].onsetMs < 120.0);
            if (young)
            {   // a player who has only just started moves to the new line's note without starting again
                Slot& P = slots[old];
                SKT ("%8.1f  %-3s chair %d  switch to line %d\n", nowMs, kSections[s].id, j, vi);
                P.voice = vi; P.voiceId = S.v[vi].id; P.snapNext = true;
            }
            else
            {
                if (old >= 0 && slots[old].active && ! slots[old].released) releaseSlot (old, 70.0f);
                S.chairSlot[j] = startSlot (s, j, vi, entry);
            }
            if (lineOf[j] >= 0) --count[lineOf[j]];
            lineOf[j] = vi; ++count[vi];
        };
        auto biggest = [&] (int exclude)
        {
            int b = -1;
            for (int vi = 0; vi < kVoiceRec; ++vi) if (S.v[vi].active() && vi != exclude && (b < 0 || count[vi] > count[b])) b = vi;
            return b;
        };
        // new lines (no players yet)
        for (int vi = 0; vi < kVoiceRec; ++vi)
        {
            const Voice& V = S.v[vi];
            if (! V.active() || count[vi] > 0) continue;
            for (int j = 0; j < N && count[vi] < share; ++j) if (lineOf[j] < 0) place (j, vi, V.entry);
            while (count[vi] < share)
            {   // share players with the biggest line: they leave it and play the new note
                const int b = biggest (vi);
                if (b < 0 || count[b] <= std::max (1, share)) break;
                int jj = -1; for (int j = N - 1; j >= 0; --j) if (lineOf[j] == b) { jj = j; break; }
                if (jj < 0) break;
                place (jj, vi, V.entry);
            }
            if (count[vi] == 0)
            {   // every line has one player: the newest line takes one anyway
                const int b = biggest (vi);
                if (b >= 0 && count[b] > 1) { for (int j = N - 1; j >= 0; --j) if (lineOf[j] == b) { place (j, vi, V.entry); break; } }
            }
        }
        // free players: with a chord that just started they play its notes; later they rejoin softly
        const bool parked = legatoOn() && S.parkUntil > nowMs;
        for (int j = 0; j < N; ++j)
        {
            if (lineOf[j] >= 0) continue;
            if (parked && S.chairSlot[j] >= 0 && slots[S.chairSlot[j]].active) continue;   // still fading, may be caught
            int t = -1;
            for (int vi = 0; vi < kVoiceRec; ++vi)
                if (S.v[vi].active() && (t < 0 || count[vi] < count[t] || (count[vi] == count[t] && S.v[vi].target > S.v[t].target))) t = vi;
            if (t < 0) break;
            const bool newLine = S.v[t].born == sampleCount;
            place (j, t, newLine ? S.v[t].entry : ENTRY_JOIN);
        }
    }

    // Players switch between plucking (or striking) and bowing on the notes they are holding.
    void reattack (int s)
    {
        auto& S = sec[s];
        for (int j = 0; j < 10; ++j)
        {
            const int sl = S.chairSlot[j];
            if (sl < 0 || slots[sl].released || ! slots[sl].started) continue;
            const int vi = slots[sl].voice;
            if (! S.v[vi].active() || S.v[vi].id != slots[sl].voiceId) continue;
            releaseSlot (sl, 110.0f);
            S.chairSlot[j] = startSlot (s, j, vi, ENTRY_ATTACK);
        }
    }

    // ------------------------------------------------------------ players
    int startSlot (int s, int chair, int vi, int entry)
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
        P.pluck = isPluck (s); P.legno = isLegno (s);
        P.soft = entry == ENTRY_JOIN;
        P.handover = V.handover;
        P.pitch = P.trTo = P.trFrom = (float) V.sounding();
        P.detune = hashUnit (chairSeed + 2) * 2.0f - 1.0f;
        P.driftP.seed (P.seed + 3); P.driftA.seed (P.seed + 4); P.vibN.seed (P.seed + 5); P.rnd.seed (P.seed + 6); P.growlN.seed (P.seed + 7); P.raspN.seed (P.seed + 19); P.wanderN.seed (P.seed + 23);
        P.chorusPh[0] = hashUnit (P.seed + 26); P.chorusPh[1] = hashUnit (P.seed + 27);
        P.vibPhase = hashUnit (P.seed + 8); P.tremPhase = hashUnit (P.seed + 9); P.trillPhase = 0.25 + 0.5 * hashUnit (P.seed + 14);
        P.vibRate = 1.0f + 0.07f * (hashUnit (chairSeed + 10) * 2.0f - 1.0f);
        P.rebowJit = (hashUnit (chairSeed + 15) - 0.5f) * 0.04f;
        P.bowNext = 1500.0f + 4500.0f * hashUnit (P.seed + 11);
        for (int l = 0; l < 3; ++l) P.lfoOff[l] = hashUnit (chairSeed + 20 + (uint32_t) l);
        P.velocity = V.vel;
        if (P.soft)
        {   // joining a chord that is already sounding: no articulation, just a slow fade in
            P.delayMs = V.handover ? 0.0f : hashUnit (P.seed + 12) * 40.0f;
        }
        else
        {
            // timing: gesture delay for a chord that starts from silence, plus humanise and weight
            const bool fresh = V.born == sampleCount;
            const float human = pe[HUMAN];
            int nHeld = 0; for (auto& h : held) nHeld += h.live() ? 1 : 0;
            const float lowness = 1.0f - kSections[s].rank / 4.0f, chordF = clamp01 ((nHeld - 1) / 5.0f);
            const float weight = pe[WEIGHT];
            const float lm = lifeMul() * (1.0f + 0.5f * orchAmt()) * (1.0f - 0.8f * synthAmt());
            P.delayMs = (fresh ? V.delayMs : 0.0f) + hashUnit (P.seed + 12) * human * 45.0f * lm * (1.0f - 0.7f * playFast) + weight * lm * (lowness * 35.0f + chordF * 25.0f);
            // rise gesture: the players glide up into the chord
            if (fresh && V.gesture && ch (SHAPE) == 6)
            {
                const float amt = clamp01 (pe[DEPTH] * (0.4f + pe[MOTION] * 1.2f));
                P.riseSemis = -(2.0f + 5.0f * amt) * (0.85f + 0.3f * hashUnit (P.seed + 16));
                P.riseMs = (140.0f + conv::spreadMs (pe[SPREAD]) * 1.2f) * (0.8f + 0.4f * hashUnit (P.seed + 17));
            }
        }
        // phase: a fresh lane starts at a random phase; a lane still fading out (stolen) keeps going
        if (laneK[idx] == 0)
        {
            const float ph = kTwoPi * hashUnit (P.seed + 13);
            oc[idx] = std::cos (ph); os[idx] = std::sin (ph);
        }
        P.lastTarget = V.sounding();
        SKT ("%8.1f  %-3s chair %d  %s %d\n", nowMs, kSections[s].id, chair, P.soft ? "join  " : "attack", V.sounding());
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
        SKT ("%8.1f  %-3s chair %d  release %.0f\n", nowMs, kSections[P.sec].id, P.chair, P.trTo);
        P.released = true; P.releaseMs = nowMs; P.envAtRelease = P.env; P.gainAtRelease = P.lastGain; P.catchMs = -1.0;
        if (! P.started) { P.active = false; return; }
        // expression was captured every block while the note was live (P.frozen), so the tail keeps it
        float src[NUM_SRC]; playerSources (P, src);
        float rel = conv::releaseMs (rt.value (RELEASE, p[RELEASE], src));
        const Voice& V = sec[P.sec].v[P.voice];
        const int hi = V.id == P.voiceId ? heldIndexOfOrder (V.srcOrder) : -1;
        const float lift = hi >= 0 ? held[hi].lift : (V.id == P.voiceId ? V.lift : 0.0f);
        if (mpeOn() && lift > 0.0f) rel *= 1.0f - 0.6f * clamp01 ((lift - 0.5f) * 2.0f);
        // a short note ends as a short stroke: spiccato, staccato
        const float heldMs = (float) (nowMs - P.onsetMs);
        P.shortness = pe[SHORTS] * clamp01 ((320.0f - heldMs) / 220.0f);
        static const float strokeMs[3] = { 95.0f, 60.0f, 75.0f };
        rel = lerpf (rel, strokeMs[kSections[P.sec].family], P.shortness);
        if (P.pluck) rel = std::min (rel, P.legno ? 60.0f : 160.0f);
        if (overrideMs > 0.0f) rel = std::min (rel, overrideMs);
        P.relMs = std::max (rel, 8.0f);
        // legato: the sound leans on for a moment, so a note played within the gap connects smoothly
        P.relHold = overrideMs <= 0.0f && legatoOn() && ! P.pluck ? std::min (gapMs() * 0.6f, 80.0f) * (1.0f - P.shortness) : 0.0f;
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
        s[SRC_KEY] = clampf ((P.trTo - 60.0f) / 36.0f, -1.0f, 1.0f);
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

    // ------------------------------------------------------------ legato transitions
    // How a player gets from one note to the next, the way its family does it:
    //  strings: small steps are a finger (quick, clean); bigger ones are a shift with an audible
    //           slide that lightens the bow on the way; the section doesn't shift as one.
    //  winds:   a slur: the fingers move and the pitch jumps, with a short dip in the air.
    //  brass:   a lip slur: quick, a dip as the lips move between partials, a touch of overshoot
    //           going up; trombones glide on the slide when Drama is high, horns smear.
    void startTransition (Slot& P, int s, float to, const Voice& V)
    {
        const float from = P.pitch, d = std::fabs (to - from);
        P.trFrom = from; P.trTo = to; P.trOver = 0.0f; ++P.trCount;
        if (d < 1.0e-3f) { P.trOn = false; P.pitch = to; return; }
        P.trOn = true;
        const int fam = kSections[s].family;
        const float jit = hashUnit (P.seed * 7u + P.trCount * 131u);
        const float jit2 = hashUnit (P.seed * 13u + P.trCount * 71u);
        const float velF = 1.25f - 0.5f * V.vel;
        float D = pe[DRAMA], T = conv::glideMs (pe[GLIDE]);
        if (V.lgKind == LG_LINE) { D *= 0.5f; T *= 0.6f; }
        if (V.lgKind == LG_SUSPEND) { D *= 0.6f; }
        float delay = 0.0f, dur, dip, dark, dipDur;
        int curve = C_SMOOTH;
        if (V.lgKind == LG_FAST)
        {   // arpeggio and figure steps: just the next note
            dur = 9.0f; dip = 0.0f; dark = 0.0f; dipDur = 9.0f;
        }
        else if (fam == STRINGS)
        {
            if (d <= 2.5f && D < 0.75f)
            {
                dur = 11.0f + 0.08f * T; dip = 0.05f; dark = 0.05f; dipDur = dur * 2.0f;
            }
            else
            {
                dur = T * (0.55f + 0.45f * std::sqrt (d / 7.0f)) * (0.45f + 1.1f * D) * velF;
                dip = 0.12f + 0.25f * D; dark = 0.18f + 0.22f * D; dipDur = dur; curve = C_SMOOTHER;
            }
            delay = jit * (4.0f + 22.0f * D);
            dur *= 0.85f + 0.3f * jit2;
        }
        else if (fam == WINDS)
        {
            dur = (6.0f + 0.1f * T) * (0.7f + 0.6f * D);
            if (D > 0.6f && d > 4.0f) dur += (D - 0.6f) * 150.0f;
            dip = 0.22f + 0.12f * std::min (1.0f, d / 12.0f); dark = 0.12f; dipDur = std::max (dur, 34.0f);
            delay = jit * 6.0f;
        }
        else
        {
            const bool slide = s == LB && D > 0.62f && d <= 7.5f;   // trombone glissando
            if (slide)
            {
                dur = T * (0.7f + 1.6f * (D - 0.62f)) * (0.5f + 0.5f * std::sqrt (d / 7.0f)) * velF;
                dip = 0.1f; dark = 0.1f; dipDur = dur; curve = C_SMOOTHER;
            }
            else
            {
                dur = (16.0f + 0.22f * T * (0.7f + 0.6f * D) + 3.0f * d) * velF;
                dip = 0.25f + 0.1f * D; dark = 0.35f; dipDur = std::max (dur * 1.4f, 40.0f);
                if (to > from) P.trOver = 0.12f * D * std::min (1.0f, d / 5.0f);
                if (s == HN && to > from && d >= 5.0f && D > 0.55f) dur *= 1.6f;   // horn smear
            }
            delay = jit * 8.0f;
        }
        SKT ("%8.1f  %-3s chair %d  move   %.0f -> %.0f  (%.0f ms)\n", nowMs, kSections[s].id, P.chair, from, to, dur);
        P.trStart = nowMs + delay; P.trDur = std::max (dur, 4.0f); P.trDip = dip; P.trDark = dark;
        P.trDipDur = std::max (dipDur, 4.0f); P.trCurve = curve;
    }

    // ------------------------------------------------------------ control block
    void controlUpdate (int n)
    {
        const float dt = 1000.0f * n / sr;   // ms
        const float dts = dt * 0.001f;
        const float a = 1.0f - std::exp (-dt / 3.0f), a8 = 1.0f - std::exp (-dt / 8.0f), a20 = 1.0f - std::exp (-dt / 20.0f);

        // preset morph: every parameter glides from its own value towards the other A/B slot
        const float morph = clamp01 (pHost[MORPH]);
        if (morphT.valid && morph > 0.001f)
        {
            const auto& defs = paramDefs();
            for (int i = 0; i < NUM_PARAMS; ++i)
            {
                if (i == MORPH || i == VOLUME) { p[i] = pHost[i]; continue; }
                p[i] = defs[(size_t) i].isChoice ? (morph < 0.5f ? pHost[i] : morphT.v[i]) : lerpf (pHost[i], morphT.v[i], morph);
            }
        }
        else std::memcpy (p, pHost, sizeof (p));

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
        { const float k = std::exp (-dt / 25000.0f); for (float& w : pcW) w *= k; }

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

        // an overlapped note still held after a moment was part of a chord, not legato: it comes back
        for (auto& h : held)
            if (h.takenOver && h.live() && nowMs - h.takenAt > kOverlapConfirmMs) { h.takenOver = false; h.takenBy = 0; h.rejoinUntil = nowMs + 30.0; needRearrange = true; }
        if (nowMs >= nextRearrangeMs) { nextRearrangeMs = 1.0e18; needRearrange = true; }

        // arrangement: notes changed or an arranging control moved
        // arrangement controls: any change rearranges (each compared on its own, so none can hide another)
        const float arrNow[kArrKeys] = { p[MODE], p[STYLE], p[VOICING], p[LEGATO], p[OCTAVE], p[PEDAL], p[HARM], p[KEY], p[SCALE], p[CTR],
                                         p[ARRANGER], p[ZONES], p[ORCH], p[SPLIT], pe[DOUBLE], pe[SIZE] };
        bool arrChange = false;
        for (int i = 0; i < kArrKeys; ++i)
            if (std::fabs (arrNow[i] - lastArr[i]) > 1.0e-5f) { lastArr[i] = arrNow[i]; arrChange = true; }
        for (int s = 0; s < kNumSections; ++s) { const int nS = seatedFor (s); if (nS != sec[s].seated) { sec[s].seated = nS; arrChange = true; } }
        if ((needRearrange && nowMs >= holdUntil) || arrChange) rearrange (arrChange);

        updateSectionState (dt);
        updateFigures();
        updateCounter();

        // section lines: suspensions, expression, just intonation
        int bass = 1000;
        const int oct = (ch (OCTAVE) - 2) * 12;
        for (auto& h : held) if (h.live() && ! h.takenOver) bass = std::min (bass, h.note + oct);
        const float tuning = pe[TUNING];
        const float aJi = 1.0f - std::exp (-dt / 700.0f);
        for (int s = 0; s < kNumSections; ++s)
            for (auto& v : sec[s].v)
            {
                if (! v.active()) continue;
                if (v.susTo >= 0 && nowMs >= v.susAt) { v.target = v.susTo; v.susTo = -1; }
                pullExpression (v, false);
                v.pressSlow += (v.press - v.pressSlow) * (1.0f - std::exp (-dt / 300.0f));
                const float jiT = bass < 1000 ? kJust[(((v.sounding() - bass) % 12) + 12) % 12] * tuning : v.ji;
                v.ji += (jiT - v.ji) * aJi;
            }

        updatePlayers (dt);
        updateSectionFilters();
    }
    static constexpr int kArrKeys = 16;
    float lastArr[kArrKeys] = { -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f };

    // technique, mute and pluck/bow changes, before the players read them
    void updateSectionState (float dt)
    {
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            const int fam = kSections[s].family;
            const int t = techOf (s);
            if (t != S.techCur) { if (S.techX >= 0.5f) S.techPrev = S.techCur; S.techCur = t; S.techX = 0.0f; }
            S.techX = std::min (1.0f, S.techX + dt / kTechFadeMs);
            const bool pl = isPluck (s);
            if (pl != S.pluckMode) { S.pluckMode = pl; reattack (s); }
            const float sordT = fam == STRINGS && ch (kMuteIndex[s]) == 1 ? 1.0f : 0.0f;
            S.sordX = approach (S.sordX, sordT, dt / 100.0f);
            if (fam == BRASS)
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
    unsigned figurePattern (int s, int pat) const { return pat == figure::CUSTOM ? figs.steps[s] : figure::kPattern[pat]; }

    void updateFigures()
    {
        const double beats = beatsNow();
        const float swing = pe[FSWING], accent = pe[FACCENT];
        const float thr = pe[FDYN];
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            const int pat = s == ctrSec ? figure::OFF : std::clamp (ch (kFigIndex[s]), 0, figure::kCount - 1);
            bool any = false;
            for (auto& v : S.v) any = any || v.active();
            S.figOn = pat != figure::OFF && any;
            // figures that follow dynamics: the section holds below the threshold and plays its figure above
            S.figGate = thr < 0.01f ? 1.0f : smoothstep ((dynLive - thr + 0.06f) / 0.12f);
            if (! S.figOn)
            {
                for (auto& v : S.v) v.figTarget = -1;
                S.figStep = -1; S.figLastStep = INT64_MIN;
                continue;
            }
            const bool arp = pat == figure::ARP_UP || pat == figure::ARP_UPDOWN;
            if (! arp || S.figGate < 0.5f) for (auto& v : S.v) v.figTarget = -1;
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
            if (arp && S.figGate >= 0.5f) arpeggiate (s, pat, step);
            if (first || ! ((figurePattern (s, pat) >> ps) & 1u)) continue;
            float acc = (ps % 4 == 0 ? accent : 0.0f) + (ps % 8 == 0 ? 0.3f * accent : 0.0f);
            if (pat == figure::CUSTOM) acc = ((figs.accents[s] >> ps) & 1u) ? accent * 1.3f : acc * 0.5f;
            for (int j = 0; j < 10; ++j)
            {
                const int sl = S.chairSlot[j];
                if (sl < 0) continue;
                Slot& P = slots[sl];
                if (! P.started || P.released) continue;
                if (nowMs - P.onsetMs < 40.0) continue;    // the note's own start is the first stroke
                P.strikeAt = nowMs + hashUnit (P.seed + (uint32_t) step) * pe[HUMAN] * 14.0f;
                P.strikeAcc = acc * S.figGate;
            }
        }
    }

    // Arpeggios walk through the held chord inside each section's own range.
    void arpeggiate (int s, int pat, int64_t step)
    {
        auto& S = sec[s];
        int ord[kVoiceRec], nv = 0;
        for (int i = 0; i < kVoiceRec; ++i) if (S.v[i].active()) ord[nv++] = i;
        if (nv == 0) return;
        smallSort (ord, nv, [&] (int a, int b) { return S.v[a].target < S.v[b].target; });
        const int base = S.v[ord[0]].target;
        int notes[24], n = 0;
        for (int k = 0; k < 12; ++k)
        {
            const int m = base + k;
            if (((chordMask >> harmony::pcOf (m)) & 1u) && m <= kSections[s].hi) notes[n++] = m;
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
            S.v[ord[i]].lgKind = LG_FAST;
        }
    }

    // ------------------------------------------------------------ counter-line
    int64_t counterStep() const
    {
        static const double rate[4] = { 1.0, 0.5, 1.0 / 3.0, 0.25 };
        return floorDiv (beatsNow() / rate[std::clamp (ch (CTRRATE), 0, 3)]);
    }
    void updateCounter()
    {
        if (ctrSec < 0) return;
        auto& S = sec[ctrSec];
        int vi = -1;
        for (int i = 0; i < kVoiceRec; ++i) if (S.v[i].active()) { vi = i; break; }
        if (vi < 0) return;
        const auto& si = kSections[ctrSec];
        if (ctrLine.step (counterStep(), chordMask, keyNow(), si.lo, si.hi, pe[CTRMOVE]))
        {
            S.v[vi].target = ctrLine.note; S.v[vi].lgKind = LG_LINE;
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
            m.noise = 1.0f + 0.9f * A * dip;
            m.bite = 0.12f * A * (1.0f - dip);   // each stroke speaks a little
        }
        else if ((fam == WINDS && t == tech::W_FLUTTER) || (fam == BRASS && t == tech::B_FLUTTER))
        {
            const float x = 0.5f + 0.5f * fastSinCycles ((float) (P.tremPhase - std::floor (P.tremPhase)));
            m.am = 1.0f - 0.55f * A * x;
            m.noise = 1.0f + 0.5f * A * x;
            m.cents = 6.0f * A * (x - 0.5f);
        }
        else if ((fam == WINDS && t == tech::W_GROWL) || (fam == BRASS && t == tech::B_GROWL))
        {
            m.am = 1.0f - 0.35f * A * std::fabs (P.growlV);
            m.noise = 1.0f + 0.3f * A * std::fabs (P.growlV);
            m.cents = 9.0f * A * P.growlV;
        }
        else if (const int fixedIv = trillInterval (fam, t))
        {   // each player trills at their own speed: the section shimmers instead of ticking
            const int iv = ch (TRILLS) == texture::SMART ? smartTrill (P.lastTarget, fixedIv) : fixedIv;
            const float sn = fastSinCycles ((float) (P.trillPhase - std::floor (P.trillPhase)));
            const float sq = std::tanh (5.0f * sn);
            const float in = smoothstep ((tOn - 60.0f) / 120.0f);
            m.semis = (float) iv * A * (0.5f + 0.5f * sq) * in;
            m.am = 1.0f - 0.12f * A * (1.0f - std::fabs (sq)) * in;
            m.noise = 1.0f + 0.15f * A * (1.0f - std::fabs (sq)) * in;
        }
        else if (fam == STRINGS && t == tech::S_REBOW)
        {   // measured re-bowing on the tempo grid
            const int di = std::clamp ((int) (rateN * 4.99f), 0, 4);
            const double ph = beats / figure::kStepBeats[di] + P.rebowJit;
            const float f = (float) (ph - std::floor (ph));
            const float edge = std::min (f, 1.0f - f) / 0.05f;
            const float dip = std::exp (-edge * edge);
            m.am = (1.0f - 0.6f * A * dip) * (1.0f + 0.22f * A * std::exp (-f / 0.1f));
            m.noise = 1.0f + 0.6f * A * dip;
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
            m.noise = 1.0f + 0.4f * A * r;
        }
        return m;
    }

    // ------------------------------------------------------------ character: orchestra <-> synth
    // Below the middle the orchestra is more of itself (more body, air, articulation, spread); above
    // it the players turn into synth voices: waveforms instead of instrument spectra, no bow or breath
    // noise, no body, clean starts, and a resonant filter with its own envelope.
    float synthAmt() const { return clamp01 ((pe[CHARACTER] - 0.5f) * 2.0f); }
    float orchAmt() const { return clamp01 ((0.5f - pe[CHARACTER]) * 2.0f); }
    float lifeMul() const { return synth::intensity (pe[INTENSITY]); }

    static float waveAmp (int wave, int k)   // partial k = 1, 2, 3...
    {
        switch (wave)
        {
            case synth::SQUARE: return (k & 1) ? 1.0f / (float) k : 0.0f;
            case synth::PULSE: return std::fabs (std::sin (kPi * (float) k * 0.25f)) * 1.41f / (float) k;
            case synth::TRIANGLE: return (k & 1) ? 1.0f / (float) (k * k) : 0.0f;
            case synth::ORGAN:
            {
                static const float bars[17] = { 0, 1.0f, 0.75f, 0.55f, 0.5f, 0, 0.3f, 0, 0.25f, 0, 0.12f, 0, 0.1f, 0, 0, 0, 0.06f };
                return k < 17 ? bars[k] : 0.0f;
            }
            case synth::GLASS:
            {
                if (k == 1) return 1.0f;
                if (k == 2) return 0.18f;
                if (k == 3) return 0.42f;
                if (k == 5) return 0.28f;
                if (k == 7) return 0.18f;
                if (k >= 9 && k <= 14) return 0.09f / (float) (k - 8);
                return 0.0f;
            }
            default: return 1.0f / (float) k;   // saw
        }
    }

    // Blends the instrument spectrum towards the waveform and runs it through the filter.
    void shapeSynth (SpecOut& sp, float f0, const Slot& P, float tStroke, float sAmt)
    {
        const int K = sp.K;
        if (sAmt > 0.001f)
        {
            const int wave = std::clamp (ch (WAVE), 0, synth::kWaves - 1);
            float pIn = 0.0f, pW = 0.0f, w[kMaxPartials];
            for (int k = 0; k < K; ++k) { w[k] = waveAmp (wave, k + 1); pIn += sp.a[k] * sp.a[k]; pW += w[k] * w[k]; }
            const float norm = pW > 0.0f ? std::sqrt (pIn / pW) : 0.0f;
            for (int k = 0; k < K; ++k) sp.a[k] = lerpf (sp.a[k], w[k] * norm, sAmt);
            sp.noise *= 1.0f - sAmt;
        }
        const float cut = pe[CUTOFF], env = pe[FENV];
        if (cut > 0.995f && env < 0.001f) return;
        // cutoff follows the key and the velocity; the envelope opens it at the start of each note or stroke
        float fc = synth::cutoffHz (cut) * std::sqrt (std::max (0.25f, f0 / 261.6f)) * std::pow (2.0f, 1.5f * (P.velocity - 0.6f));
        if (env > 0.001f)
        {
            const float dec = synth::decayMs (pe[FDECAY]);
            const float e = (tStroke < 3.0f ? tStroke / 3.0f : 1.0f) * fastExp (-std::max (0.0f, tStroke - 3.0f) / dec);
            fc *= std::pow (2.0f, env * 7.0f * e);
        }
        fc = std::min (fc, 0.49f * sr);
        const float q = 0.707f + 9.0f * pe[RESO] * pe[RESO];
        for (int k = 0; k < K; ++k)
        {   // two cascaded 2-pole lowpasses (24 dB per octave), the second one resonant
            const float r = (float) (k + 1) * f0 / fc, r2 = r * r;
            const float h1 = 1.0f / std::sqrt ((1.0f - r2) * (1.0f - r2) + 2.0f * r2);
            const float h2 = 1.0f / std::sqrt ((1.0f - r2) * (1.0f - r2) + r2 / (q * q));
            sp.a[k] *= h1 * h2;
        }
    }

    // ------------------------------------------------------------ layers by dynamics (arranger off)
    // Strings play from pp, woodwinds join around mp, horns at mf, low brass and trumpets at f,
    // fading in as you play harder. The softest section in the chosen orchestra always plays.
    float layerGain (int s, float dyn) const
    {
        static constexpr float kEnter[kNumSections] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.34f, 0.48f, 0.68f, 0.6f };
        const float amt = pe[LAYERS];
        if (amt < 0.001f) return 1.0f;
        float lowest = 1.0f;
        const int orch = ch (ORCH);
        for (int k = 0; k < kNumSections; ++k) if (inOrchestra (k, orch)) lowest = std::min (lowest, kEnter[k]);
        const float thr = (kEnter[s] - lowest) * (0.6f + 0.4f * amt);
        const float g = thr <= 0.0f ? 1.0f : smoothstep ((dyn - thr + 0.12f) / 0.24f);
        return lerpf (1.0f, g, amt);
    }

    // ------------------------------------------------------------ chord motion
    // Players leave their note now and then for another note of the chord you hold, each at their
    // own moment: trills, flutters (short bursts of quick, uneven trills), alternations (a slur over
    // and back), glides (the same with slides) and harmonics (a short glassy ping above the chord).
    struct ChordMove { float semis = 0.0f, am = 1.0f, dark = 0.0f, noise = 1.0f; bool harm = false, moving = false; };

    ChordMove chordMotion (Slot& P, int s, float dt, float tOn, bool allowed)
    {
        ChordMove o;
        const int kind = ch (kCmIndex[s]);
        const float dens = pe[kCdIndex[s]], speed = pe[CMSPEED];
        const bool takesPart = hashUnit (P.seed + 91) < 0.25f + 0.75f * dens;
        const bool on = allowed && kind != texture::OFF && takesPart;
        P.cmGate += ((on ? 1.0f : 0.0f) - P.cmGate) * (1.0f - std::exp (-dt / 40.0f));
        if (! on && P.cmGate < 0.01f)
        {   // nothing is moving: forget the current event, wait a little before the next one
            P.cmGate = 0.0f;
            P.cmNext = -1.0;   // the next one comes at a random moment once motion is allowed again
            P.cmOn = false;
            return o;
        }
        const int note = P.lastTarget;
        auto rnd = [&] (uint32_t k) { return hashUnit (P.seed * 2654435761u + P.cmCount * 977u + k); };
        if (kind == texture::TRILL)
        {
            if (P.cmIvNote != note || P.cmMask != chordMask)
            {
                P.cmIv = (float) smartTrill (note, scaleStepUp (note));
                P.cmIvNote = note; P.cmMask = chordMask;
            }
            const float rate = (3.0f + 7.0f * speed) * (0.86f + 0.28f * hashUnit (P.seed + 93));
            P.cmPhase += rate * dt * 0.001;
            if (P.cmPhase > 1.0e4) P.cmPhase -= 1.0e4;
            const float in = smoothstep ((tOn - (80.0f + 320.0f * hashUnit (P.seed + 92))) / 150.0f) * P.cmGate;
            const float sq = std::tanh (5.0f * fastSinCycles ((float) (P.cmPhase - std::floor (P.cmPhase))));
            o.semis = P.cmIv * (0.5f + 0.5f * sq) * in;
            o.am = 1.0f - 0.1f * (1.0f - std::fabs (sq)) * in;
            o.moving = in > 0.0f;
            return o;
        }
        if (kind == texture::OFF && ! P.cmOn) return o;
        const float rate = kind == texture::FLUTTER ? 0.15f + 1.3f * dens : kind == texture::HARMONICS ? 0.05f + 0.55f * dens : 0.08f + 0.9f * dens;
        const float slow = 1.3f - 0.6f * speed;
        auto scheduleNext = [&]
        {
            const float u = std::max (1.0e-4f, rnd (5));
            P.cmNext = nowMs + std::min (8000.0f, -std::log (u) / rate * 1000.0f);
        };
        if (P.cmNext < 0.0) P.cmNext = nowMs + 250.0 + 900.0 * rnd (1);   // the first one after the note has settled
        if (! P.cmOn)
        {
            if (! on || nowMs < P.cmNext) return o;
            ++P.cmCount;
            const int dir = rnd (2) < 0.55f ? 1 : -1;
            int iv = 0;
            if (kind == texture::FLUTTER)
            {   // to a chord note close by, or a short tremolo on the note when there is none
                iv = chordStep (note, dir, 5); if (iv == 0) iv = chordStep (note, -dir, 5);
                P.cmDur = (180.0f + 520.0f * rnd (3)) * slow;
                P.cmRate = (7.0f + 6.0f * rnd (4)) * (0.7f + 0.6f * speed);
                P.cmPhase = 0.0;
            }
            else if (kind == texture::ALTERNATE || kind == texture::GLIDE)
            {
                iv = chordStep (note, dir, 7); if (iv == 0) iv = chordStep (note, -dir, 7);
                if (iv == 0) { scheduleNext(); return o; }   // a single note: nothing to move to
                P.cmMove = kind == texture::GLIDE ? (120.0f + 330.0f * rnd (3)) * (1.4f - 0.8f * speed) : (35.0f + 40.0f * rnd (3)) * slow;
                P.cmHold = (250.0f + 1150.0f * rnd (4)) * slow;
            }
            else
            {   // a harmonic above: the octave, or the twelfth or double octave when they belong to the chord
                const float r = rnd (3);
                iv = r < 0.55f || ! inChord (note + 19) ? 12 : 19;
                if (r > 0.85f) iv = 24;
                P.cmDur = 250.0f + 450.0f * rnd (4);
            }
            P.cmIv = (float) iv; P.cmStart = nowMs; P.cmOn = true;
            SKT ("%8.1f  %-3s chair %d  motion %d  from %d by %+d\n", nowMs, kSections[s].id, P.chair, kind, note, iv);
        }
        const float t = (float) (nowMs - P.cmStart), g = P.cmGate;
        bool done = false;
        if (kind == texture::FLUTTER)
        {
            if (t >= P.cmDur) done = true;
            else
            {
                const float env = smoothstep (t / 30.0f) * (1.0f - smoothstep ((t - (P.cmDur - 60.0f)) / 60.0f)) * g;
                P.cmPhase += P.cmRate * dt * 0.001;
                const float sn = fastSinCycles ((float) (P.cmPhase - std::floor (P.cmPhase)));
                if (P.cmIv != 0.0f)
                {
                    const float sq = std::tanh (6.0f * sn);
                    o.semis = P.cmIv * (0.5f + 0.5f * sq) * env;
                    o.am = 1.0f - 0.12f * (1.0f - std::fabs (sq)) * env;
                }
                else
                {
                    const float c = 0.5f + 0.5f * sn, c4 = c * c * c * c;
                    o.am = 1.0f - 0.6f * env * c4;
                    o.noise = 1.0f + 0.4f * env * c;
                }
                o.moving = true;
            }
        }
        else if (kind == texture::ALTERNATE || kind == texture::GLIDE)
        {
            const float mv = P.cmMove, total = 2.0f * mv + P.cmHold;
            if (t >= total) done = true;
            else
            {
                const float x = t < mv ? t / mv : (t < mv + P.cmHold ? 1.0f : 1.0f - (t - mv - P.cmHold) / mv);
                o.semis = P.cmIv * (kind == texture::GLIDE ? smootherstep (x) : smoothstep (x)) * g;
                if (t < mv || t > mv + P.cmHold)
                {   // the note changing: a dip in level and brightness
                    const float u = t < mv ? t / mv : (t - mv - P.cmHold) / mv;
                    const float sh = fastSinCycles (0.5f * u), bell = sh * sh * g;
                    o.am = 1.0f - (kind == texture::GLIDE ? 0.12f : 0.25f) * bell;
                    o.dark = (kind == texture::GLIDE ? 0.15f : 0.2f) * bell;
                }
                o.moving = true;
            }
        }
        else if (kind == texture::HARMONICS)
        {   // the note gives way to a short glassy harmonic, then comes back
            const float out = 15.0f, pingEnd = out + P.cmDur, back = 150.0f;
            if (t >= pingEnd + back) done = true;
            else
            {
                if (t < out) o.am = 1.0f - 0.95f * smoothstep (t / out) * g;
                else if (t < pingEnd)
                {
                    const float tp = t - out;
                    const float ping = tp < 8.0f ? tp / 8.0f : fastExp (-(tp - 8.0f) / (P.cmDur * 0.35f));
                    o.semis = P.cmIv; o.harm = true;
                    o.am = lerpf (1.0f, 0.05f + 0.85f * ping, g);
                }
                else o.am = 1.0f - 0.95f * (1.0f - smoothstep ((t - pingEnd) / back)) * g;
                o.moving = true;
            }
        }
        else done = true;
        if (done) { P.cmOn = false; scheduleNext(); }
        return o;
    }

    void updatePlayers (float dt)
    {
        const float motionAmt = 0.4f + 1.2f * pe[MOTION];
        const int cap = kCap();
        const bool mpe = mpeOn();
        float src[NUM_SRC];
        for (int s = 0; s < kNumSections; ++s)
        {
            sec[s].nGainLT = 0.0f; sec[s].nGainRT = 0.0f; sec[s].breathPhase += dt * 0.001 * (0.085 + 0.011 * s);
            sec[s].activeSlots = 0;
            sec[s].seatGain = kPlayerGain * kSecGain[s] * std::pow ((float) std::max (1, sec[s].seated), -0.35f);
        }
        const float swellT = conv::swellTimeS (pe[SWELLTIME]) * 1000.0f;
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
            const bool live = ! P.released && V.active() && V.id == P.voiceId;

            // waiting for its entry
            if (! P.started)
            {
                P.delayMs -= dt;
                if (P.delayMs > 0.0f) { silenceLane (idx); continue; }
                P.started = true; P.onsetMs = nowMs; P.strikeMs = nowMs; P.pizzStart = nowMs;
                for (int q = 0; q < 3; ++q) P.lfoRetrig[q] = lfoPhase[q] + pe[LFO0_SHAPE + q * 6 + 3] * P.lfoOff[q];
                P.me[0].trigger(); P.me[1].trigger(); envG[0].trigger(); envG[1].trigger();
                P.clickT = P.soft ? 1.0e9f : 0.0f;
                playerSources (P, src);
                const float f0 = midiToHz ((float) V.sounding(), settings.a4);
                if (P.soft)
                {
                    P.attackMs = P.handover ? 70.0f + 50.0f * hashUnit (P.seed + 18) : kJoinMs * (0.8f + 0.4f * hashUnit (P.seed + 18));
                }
                else
                {
                    const float lowness = 1.0f - kSections[s].rank / 4.0f;
                    int nHeld = 0; for (auto& h : held) nHeld += h.live() ? 1 : 0;
                    float atk = conv::attackMs (rt.value (ATTACK, p[ATTACK], src));
                    if (ch (SHAPE) == 5 && V.id == P.voiceId && V.gesture) atk += conv::spreadMs (pe[SPREAD]);
                    atk += pe[WEIGHT] * (lowness * 180.0f + clamp01 ((nHeld - 1) / 5.0f) * 120.0f);
                    const float velAcc = pe[VEL] * (P.velocity - 0.6f) * 2.0f;
                    atk *= clampf (1.0f - 0.45f * velAcc, 0.4f, 1.6f);
                    atk *= 1.0f - pe[SHORTS] * playFast * 0.85f;   // fast playing: detached strokes
                    P.attackMs = P.pluck ? (P.legno ? 0.8f : 1.5f) : std::max (2.0f, atk);
                    P.accentDb = pe[VEL] * (P.velocity - 0.6f) * 12.0f + pe[SHORTS] * clamp01 ((P.velocity - 0.75f) / 0.25f) * 4.0f;
                    // how the note speaks: brass and winds lip or tongue up into pitch, strings catch the string
                    static const float scoopBase[3] = { 3.0f, 8.0f, 12.0f }, scoopVel[3] = { 7.0f, 18.0f, 30.0f }, scoopTau[3] = { 22.0f, 28.0f, 32.0f };
                    P.scoop0 = -(scoopBase[fam] + scoopVel[fam] * P.velocity) * scoop * 2.0f;
                    P.scoopTau = scoopTau[fam];
                    P.blat = fam == BRASS ? clamp01 ((P.velocity - 0.55f) / 0.45f) * std::min (1.5f, scoop * 2.0f) : 0.0f;
                    P.scrape = fam == STRINGS && ! P.pluck ? clamp01 ((P.velocity - 0.45f) / 0.55f) : 0.0f;
                    P.tongue = fam != STRINGS ? (0.3f + 0.5f * P.velocity) * (fam == BRASS ? 1.0f : 0.7f) : 0.0f;
                }
                P.pizzTau = P.legno ? clampf (70.0f * std::pow (220.0f / f0, 0.3f), 35.0f, 150.0f)
                                    : clampf (900.0f * std::pow (220.0f / f0, 0.45f), 200.0f, 2600.0f) * (0.6f + 0.4f * P.velocity);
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
                if (P.pluck && S.figGate >= 0.5f) P.pizzStart = P.strikeMs;
            }
            const float tStroke = fig ? (float) (nowMs - P.strikeMs) : tOn;

            // modulated per-player values
            const int tIdx = S.techCur;
            float tAmt = rt.value (kTamtIndex[s], p[kTamtIndex[s]], src);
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
                    case 4: tAmt *= clamp01 (V.slide * 1.15f - 0.05f); break;   // slide blends normale into the technique
                    default: break;
                }
            }

            // wander: the bow drifts between sul tasto and sul ponticello, or the colour of the tone drifts
            if (const float wander = pe[kCwIndex[s]]; wander > 0.001f && ! P.released)
            {
                const float w = P.wanderN.tick (dt * 0.001f * (0.18f + 0.3f * pe[CMSPEED]));
                const float wm = std::min (2.0f, lifeMul());
                if (fam == STRINGS) tPos = clamp01 (tPos + 0.5f * wander * wm * w);
                else colour = clampf (colour + 0.6f * wander * wm * w, -1.0f, 1.0f);
            }

            // figures that follow dynamics: each player plays the figure only when pushed past the threshold
            const float figGate = fig ? (pe[FDYN] < 0.01f ? 1.0f : smoothstep ((dyn - pe[FDYN] + 0.06f) / 0.12f)) : 0.0f;

            // envelope
            float env = P.env;
            float swellDyn = 0.0f;
            if (! P.released)
            {
                if (P.pluck)
                {
                    const float tp = (float) (nowMs - P.pizzStart);
                    env = tp < P.attackMs ? tp / P.attackMs : fastExp (-(tp - P.attackMs) / P.pizzTau);
                }
                else
                {
                    float held1 = 1.0f;
                    if (tOn < P.attackMs)
                    {
                        const float x = tOn / P.attackMs;
                        held1 = P.soft ? smoothstep (x) : 1.0f - (1.0f - x) * (1.0f - x);
                    }
                    env = held1;
                    if (fig && figGate > 0.0f)
                    {   // each stroke of the figure: a quick attack, held for its length, then lifted
                        const float stepMs = (float) figure::kStepBeats[std::clamp (ch (kFdivIndex[s]), 0, 4)] * bm;
                        const float len = pe[kFlenIndex[s]];
                        const float gate = (0.12f + 0.88f * len) * stepMs;
                        const float atk = std::min (P.attackMs, fam == STRINGS ? 7.0f : 10.0f) * (0.6f + 0.6f * len);
                        const float stroke = tStroke < atk ? tStroke / atk : (tStroke < gate ? 1.0f : fastExp (-(tStroke - gate) / (18.0f + 70.0f * len)));
                        env = lerpf (held1, std::min (held1, stroke), figGate);
                    }
                    if (! fig)
                    {
                        const float sw = smoothstep ((tOn - P.attackMs * 0.5f) / std::max (swellT, 1.0f));
                        swellDyn = -swell * 0.32f * (1.0f - sw);
                    }
                    if (P.catchMs >= 0.0)
                    {   // a legato note caught this player in its release: back up from where it was
                        const float x = (float) ((nowMs - P.catchMs) / P.catchDur);
                        if (x >= 1.0f) P.catchMs = -1.0;
                        else env = lerpf (P.catchLevel, env, smoothstep (x));
                    }
                }
            }
            else
            {
                const float tr = (float) (nowMs - P.releaseMs);
                if (P.relHold > 0.0f) env = P.envAtRelease * (1.0f - 0.2f * std::min (1.0f, tr / P.relHold)) * fastExp (-std::max (0.0f, tr - P.relHold) / (P.relMs / 6.9f));
                else env = P.envAtRelease * fastExp (-tr / (P.relMs / 6.9f));
                if (env < 1.0e-4f) { P.active = false; P.gainLT = P.gainRT = 0.0f; silenceLane (idx); continue; }
            }
            P.env = env;
            if (P.pluck && ! P.released && env < 1.0e-4f)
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
            const float LM = lifeMul(), sAmt = synthAmt(), oAmt = orchAmt();
            // above x1 the extra breath only dips (deeper, longer valleys between the swells), so a more
            // intense orchestra breathes harder without simply getting louder
            const float breathShape = breathV + (LM - 1.0f) * 0.5f * (breathV - 1.0f);
            const float breathDb = breath * 2.4f * breathShape;
            dyn = clamp01 (dyn + swellDyn + breath * 0.05f * breathShape);
            const float driftCents = P.driftP.tick (dt * 0.001f * 0.22f) * drift * 7.0f * LM;
            const float driftDb = P.driftA.tick (dt * 0.001f * 0.17f) * drift * 1.3f * LM;
            float bowDip = 1.0f, bowNoise = 1.0f;
            const bool bowChanges = ! P.pluck && ! P.released && ! fig && tOn > P.attackMs && bowing > 0.001f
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
                        const float depth = std::min (0.92f, bowing * (fam == STRINGS ? 0.38f : 0.6f) * LM * (1.0f - sAmt));
                        bowDip = 1.0f - depth * d;
                        bowNoise = 1.0f + (fam == STRINGS ? 1.6f : 0.4f) * depth * d;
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
            if (P.legno && fig && P.strikeMs > P.onsetMs && tStroke < dt * 1.5f) P.clickT = 0.0f;
            if (P.legno) P.clickT += dt;
            // brass fall: the pitch drops away as the note is released
            if (fam == BRASS && tIdx == tech::B_FALL && P.released)
            {
                const float x = clamp01 ((float) (nowMs - P.releaseMs) / std::max (60.0f, P.relMs * 0.6f));
                P.fall = -(1.5f + 5.5f * tAmt) * std::pow (x, 1.6f);
            }

            // pitch: legato transitions, arpeggio steps
            if (live)
            {
                const int want = V.sounding();
                if (want != P.lastTarget || (float) want != P.trTo)
                {
                    if (V.snapUntil > nowMs || tOn < 20.0f || P.snapNext)
                    {   // the note has barely started: it simply becomes the new note
                        P.pitch = P.trFrom = P.trTo = (float) want; P.trOn = false; P.snapNext = false;
                    }
                    else
                    {
                        if (fig && V.figTarget >= 0) V.lgKind = LG_FAST;
                        startTransition (P, s, (float) want, V);
                    }
                    P.lastTarget = want;
                }
            }
            const ChordMove cm = chordMotion (P, s, dt, tOn, live && P.started && ! P.pluck && ! S.figOn && ! P.trOn && tOn > P.attackMs * 0.5f);
            float trAmp = 1.0f, trDark = 0.0f, trVib = 1.0f;
            if (P.trOn)
            {
                const float t = (float) (nowMs - P.trStart);
                if (t <= 0.0f) P.pitch = P.trFrom;
                else
                {
                    const float u = t / P.trDur;
                    const float c = u >= 1.0f ? 1.0f : (P.trCurve == C_SMOOTHER ? smootherstep (u) : smoothstep (u));
                    const float bump = u < 1.0f ? fastSinCycles (0.5f * u) * u : 0.0f;
                    P.pitch = P.trFrom + (P.trTo - P.trFrom) * c + P.trOver * bump * 1.6f;
                    const float ud = t / P.trDipDur;
                    if (ud < 1.0f)
                    {
                        const float sh = fastSinCycles (0.5f * ud); const float bell = sh * sh;
                        trAmp = 1.0f - P.trDip * bell; trDark = P.trDark * bell; trVib = 1.0f - 0.7f * bell;
                    }
                    if (u >= 1.0f && ud >= 1.0f) { P.trOn = false; P.pitch = P.trTo; }
                }
            }
            const float bend = (live ? V.bend : P.frozen[0]) + chBendS;
            const float ji = live ? V.ji : P.frozen[4];
            static const float vibCents[3] = { 24.0f, 14.0f, 9.0f }, vibHz[3] = { 5.5f, 5.0f, 4.7f };
            const float vibFade = smoothstep ((tOn - vibDelay) / 350.0f);
            const float topT = live && V.top ? 1.0f : 0.0f;
            if (P.topS < 0.0f) P.topS = topT;   // a new player starts where its line is
            P.topS += (topT - P.topS) * (1.0f - std::exp (-dt / 450.0f));
            float vibDepth = vibCents[fam] * vibAmt * (0.3f + 0.7f * dyn) * vibFade * (1.0f + 0.6f * lift * P.topS) * trVib;
            vibDepth *= (1.0f + 0.6f * (LM - 1.0f)) * (1.0f + 0.25f * std::min (2.5f, LM) * P.vibN.tick (dt * 0.001f * 0.5f));
            const float vRate = (vibHz[fam] + 0.6f * dyn) * P.vibRate;
            P.vibPhase += vRate * dt * 0.001f;
            if (P.vibPhase > 1.0e4) P.vibPhase -= 1.0e4;
            const float vib = fastSinCycles ((float) (P.vibPhase - std::floor (P.vibPhase)));

            // articulation: scoop into pitch, blat and scrape on hard attacks, rise gesture
            float artCents = 0.0f, artBite = mo.bite, riseSemis = 0.0f;
            const float artK = (1.0f - sAmt) * (1.0f + 0.5f * oAmt);   // how much articulation: none on the synth side
            if (! P.soft && tStroke < 6.0f * P.scoopTau) artCents += P.scoop0 * artK * fastExp (-tStroke / P.scoopTau);
            float blatEnv = 0.0f, scrapeEnv = 0.0f;
            if (! P.released && ! P.soft)
            {
                if (P.blat > 0.0f && tStroke < 300.0f) { blatEnv = P.blat * artK * fastExp (-tStroke / 55.0f); artBite += 0.6f * blatEnv; }
                if (P.scrape > 0.0f && tStroke < 200.0f)
                {
                    scrapeEnv = P.scrape * artK * fastExp (-tStroke / 30.0f);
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
            float chorusC = 0.0f;
            if (const float chorus = pe[CHORUS]; chorus > 0.001f)
            {   // a string-machine ensemble: a slow and a fast wobble, each player at its own phase
                P.chorusPh[0] += 0.55 * dt * 0.001; P.chorusPh[1] += 5.8 * dt * 0.001;
                for (double& ph : P.chorusPh) if (ph > 1.0e4) ph -= 1.0e4;
                chorusC = chorus * (9.0f * fastSinCycles ((float) (P.chorusPh[0] - std::floor (P.chorusPh[0])))
                                    + 3.0f * fastSinCycles ((float) (P.chorusPh[1] - std::floor (P.chorusPh[1]))));
            }
            const float cents = P.detune * ens * 9.0f * LM * (1.0f + 0.5f * oAmt) + driftCents + vib * vibDepth * vibScale + ji + mo.cents + artCents + chorusC;
            const float semis = P.pitch + bend + P.fall + mo.semis + cm.semis + riseSemis + cents * 0.01f;
            const float f0 = fastMidiToHz (semis, settings.a4);
            const float biteEnv = tStroke < 600.0f && ! P.released && ! P.soft ? biteP * (0.6f + 0.8f * P.velocity) * fastExp (-tStroke / 70.0f) : 0.0f;

            // the spectrum moves slowly, so it is refreshed every few blocks unless something fast is happening
            const bool fast = tStroke < 200.0f || techW < 1.0f || (S.sordX > 0.0f && S.sordX < 1.0f) || P.pluck || riseSemis != 0.0f
                              || mo.semis != 0.0f || cm.moving || P.trOn || std::fabs (f0 - P.specF0) > 0.02f * P.specF0
                              || (pe[FENV] > 0.001f && tStroke < 5.0f * synth::decayMs (pe[FDECAY]));
            const int interval = (P.released || env < 0.2f) ? 4 : 2;
            if (fast || ++P.specAge >= interval || P.specK == 0)
            {
                SpecIn in;
                in.family = fam; in.section = s; in.tech = tIdx; in.techAmt = tAmt; in.pos = tPos;
                if (cm.harm)
                {   // a harmonic: glassy and pure, whatever the technique
                    if (fam == STRINGS) { in.tech = tech::S_HARMONICS; in.techAmt = 1.0f; }
                    else { in.tech = 0; colour = -0.8f; }
                }
                in.sordino = S.sordX;
                // fading tails lose their quiet top partials first: cheaper, and real tails darken too
                in.sr = sr; in.kCap = P.released ? std::min (cap, 6 + (int) (env * 2.0f * (float) cap)) : cap; in.dyn = dyn;
                in.colour = clampf (colour - (trDark + cm.dark) * 1.4f + 0.08f * (hashUnit (P.seed + 40) * 2.0f - 1.0f) + 0.15f * driftDb / 1.3f * drift, -1.0f, 1.0f);
                in.bite = clamp01 ((biteEnv + artBite) * (1.0f - sAmt));
                in.pizzT = P.pluck && ! P.legno ? (float) (nowMs - P.pizzStart) * 0.001f : 0.0f;
                in.f0 = f0;
                computeSpectrum (in, specTmp);
                if (techW < 1.0f && S.techPrev != tIdx && ! cm.harm)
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
                shapeSynth (specTmp, f0, P, tStroke, sAmt);
                std::memcpy (P.spec, specTmp.a, sizeof (float) * (size_t) specTmp.K);
                P.specK = specTmp.K; P.specF0 = f0; P.specAge = 0;
                P.specLevelDb = specTmp.levelDb; P.specNoise = specTmp.noise; P.specVibScale = specTmp.vibScale;
                S.lastSpecNoiseHz = specTmp.noiseHz; S.lastSpecNoiseQ = specTmp.noiseQ;
            }

            // loudness
            float db = -rangeDb * fastPow (1.0f - dyn, 1.25f) + P.specLevelDb + breathDb + driftDb + kDynBoostDb[fam] * (dyn - 0.5f);
            if (tOn < 1500.0f && ! P.soft) db += P.accentDb * fastExp (-tOn / 250.0f);
            if (fig && tStroke < 400.0f) db += P.curAcc * 6.0f * fastExp (-tStroke / 80.0f) * figGate;
            db += conv::liftDb (lift) * P.topS;
            // arranger off: zone crossfades, and sections layering in as you play louder
            float zoneLayer = 1.0f;
            if (directOn())
            {
                const float zT = live ? V.zoneG : (P.zoneS < 0.0f ? 1.0f : P.zoneS);
                if (P.zoneS < 0.0f) P.zoneS = zT;
                P.zoneS += (zT - P.zoneS) * (1.0f - std::exp (-dt / 30.0f));
                zoneLayer = P.zoneS * layerGain (s, dyn);
            }
            float gain = S.seatGain * fastDbToGain (db) * env * mo.am * cm.am * bowDip * level * trAmp * zoneLayer;
            gain *= 1.0f + 0.035f * vib * vibDepth / 24.0f;
            gain *= exprS;
            if (! std::isfinite (gain)) gain = 0.0f;
            if (! P.released) P.lastGain = gain / std::max (env, 0.05f);

            // partial amplitudes, with brass rasp and the order partials arrive in at the start of a note
            const int K = P.specK;
            const float* specOut = P.spec;
            float rasp = 0.0f;
            if (fam == BRASS)
            {
                const float brassy = smoothstep ((std::max (dyn, tIdx == tech::B_CUIVRE ? 0.8f * tAmt : 0.0f) - 0.55f) / 0.4f);
                rasp = brassy * 0.45f + (tIdx == tech::B_GROWL ? 0.5f * tAmt : 0.0f) + (tIdx == tech::B_FLUTTER ? 0.3f * tAmt : 0.0f);
            }
            else if (fam == WINDS && (tIdx == tech::W_GROWL || tIdx == tech::W_FLUTTER)) rasp = 0.35f * tAmt;
            rasp *= 1.0f - sAmt;
            const bool shapeAttack = fam != STRINGS && ! P.soft && tStroke < 260.0f && ! P.released && sAmt < 0.5f;
            if (rasp > 0.001f || shapeAttack)
            {
                const float rn = rasp > 0.001f ? P.raspN.tick (85.0f * dt * 0.001f) : 0.0f;
                const float dk = fam == BRASS ? lerpf (5.5f, 1.2f, smoothstep ((dyn - 0.3f) / 0.65f)) : 1.5f;
                for (int k = 0; k < K; ++k)
                {
                    float w = 1.0f;
                    if (rasp > 0.001f) w += rasp * rn * clamp01 ((k - 1.5f) / 5.0f);
                    if (shapeAttack) w *= smoothstep ((tStroke - k * dk) / 22.0f);
                    shaped[k] = P.spec[k] * w;
                }
                specOut = shaped;
            }
            writeLane (idx, specOut, K, gain);
            const float w = kTwoPi * std::min (f0, 0.45f * sr) / sr;
            rc[idx] = std::cos (w); rs[idx] = std::sin (w);

            // stereo position within the section
            const float spread = kSecSpread[s] * (S.seated > 1 ? (float) P.chair / (float) (S.seated - 1) - 0.5f : 0.0f);
            const float pan = clampf (stage.azimuthPan (s) + spread, -1.0f, 1.0f);
            const float ang = (pan + 1.0f) * 0.25f * kPi;
            P.gainLT = std::cos (ang); P.gainRT = std::sin (ang);

            // noise: bow, breath, tonguing, key clicks, the wood of col legno, scrapes, blats and lift-offs
            static const float famNoise[3] = { 0.09f, 0.12f, 0.045f };
            float na = gain * air * famNoise[fam] * P.specNoise * mo.noise * cm.noise * bowNoise * 4.0f;
            if (fam == WINDS && tIdx == tech::W_CLICKS && P.clickT < 40.0f) na += gain * tAmt * 1.0f * std::exp (-P.clickT / 5.0f);
            if (P.legno && P.clickT < 30.0f) na += gain * tAmt * 1.1f * std::exp (-P.clickT / 3.0f);
            if (P.tongue > 0.0f && tStroke < 40.0f) na += gain * P.tongue * 0.6f * artK * fastExp (-tStroke / 5.0f);
            if (fam == STRINGS && ! P.pluck) na += gain * (0.2f * biteEnv + 0.45f * scrapeEnv * (0.5f + biteP));
            if (blatEnv > 0.0f) na += gain * 0.9f * blatEnv * fastExp (-tStroke / 40.0f);
            if (P.released)
            {   // the bow leaving the string, the breath stopping
                static const float liftAmt[3] = { 0.6f, 0.9f, 0.3f };
                const float tr = (float) (nowMs - P.releaseMs);
                if (tr < 160.0f) na += P.gainAtRelease * P.envAtRelease * (0.3f + air) * liftAmt[fam] * (1.0f + 2.0f * P.shortness) * fastExp (-tr / 28.0f) * 0.25f;
            }
            na *= std::sqrt (std::max (1.0f, 440.0f / f0)) * 0.6f + 0.4f;
            na *= (1.0f - sAmt) * (1.0f + 0.3f * oAmt);   // no bow or breath on the synth side
            S.nGainLT += na * na * P.gainLT * P.gainLT;
            S.nGainRT += na * na * P.gainRT * P.gainRT;
            P.loud = env * fastDbToGain (db * 0.5f) * mo.am;
        }
        for (int s = 0; s < kNumSections; ++s) { sec[s].nGainLT = std::sqrt (sec[s].nGainLT); sec[s].nGainRT = std::sqrt (sec[s].nGainRT); }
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
            P.envAtRelease = P.env > 0.0f ? P.env : P.envAtRelease * std::exp (-tr / (P.relMs / 6.9f)); P.releaseMs = nowMs; P.relMs = 12.0f; P.relHold = 0.0f;
            --active;
        }
    }

    void updateSectionFilters()
    {
        bool anySolo = false;
        for (int s = 0; s < kNumSections; ++s) anySolo = anySolo || layout.solo[s];
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            const bool audible = ! layout.mute[s] && (! anySolo || layout.solo[s]);
            S.levelT = audible ? 1.0f : 0.0f;
            const float hz = clampf (S.lastSpecNoiseHz * kNoiseScale[s], 300.0f, 0.4f * sr);
            S.nfL.set (hz, S.lastSpecNoiseQ, sr); S.nfR.set (hz * 1.07f, S.lastSpecNoiseQ, sr);
            S.nhL.set (kSections[s].family == STRINGS ? 180.0f * kNoiseScale[s] : 250.0f, 0.7f, sr);
            S.nhR.set (kSections[s].family == STRINGS ? 180.0f * kNoiseScale[s] : 250.0f, 0.7f, sr);
            if (S.body.configure (s, pe[BODY] * (1.0f - synthAmt()) * (1.0f + 0.4f * orchAmt()), S.sordX, sr)) bodies.load (s, S.body);
            if (kSections[s].family == BRASS)
            {
                const float cuivre = S.techCur == tech::B_CUIVRE ? pe[kTamtIndex[s]] : 0.0f;
                S.mute.configure (S.muteCur, pe[kTposIndex[s]], cuivre, sr);
            }
        }
    }

    // ------------------------------------------------------------ render
    void renderBlock (float* const* outs, int pos, int n)
    {
        for (int s = 0; s < kNumSections; ++s) { std::memset (secL[s], 0, sizeof (float) * (size_t) n); std::memset (secR[s], 0, sizeof (float) * (size_t) n); }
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
        bool active[kNumSections], skip[kNumSections], anyLive = false;
        for (int s = 0; s < kNumSections; ++s)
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
            // drive: warm saturation on the section (brass has its own below)
            if (const float dr = pe[DRIVE]; dr > 0.001f && kSections[s].family != BRASS)
            {
                const float g = 1.0f + 6.0f * dr, makeup = 1.0f / std::pow (g, 0.75f);
                for (int i = 0; i < n; ++i)
                {
                    L[i] = S.drvL.process (L[i] * g * 4.0f) * 0.25f * makeup;
                    R[i] = S.drvR.process (R[i] * g * 4.0f) * 0.25f * makeup;
                }
            }
            // brass: mutes (crossfaded when changed), and a little saturation for cuivre and growl
            if (kSections[s].family == BRASS)
            {
                const int tIdx = S.techCur;
                const float drv = 1.0f + (tIdx == tech::B_CUIVRE ? 2.5f * pe[kTamtIndex[s]] : 0.0f) + (tIdx == tech::B_GROWL ? 0.8f * pe[kTamtIndex[s]] : 0.0f) + 0.15f * dynLive + 5.0f * pe[DRIVE];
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
                for (int s = 0; s < kNumSections; ++s) { x[2 * s] = secL[s][i]; x[2 * s + 1] = secR[s][i]; }
                bodies.process (x);
                for (int s = 0; s < kNumSections; ++s) if (! skip[s]) { secL[s][i] = x[2 * s]; secR[s][i] = x[2 * s + 1]; }
            }
        }
        for (int s = 0; s < kNumSections; ++s)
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
            bool anyV = false; for (auto& v : S.v) anyV = anyV || v.active();
            active[s] = anyV || rms > 1.0e-6f;
        }

        // routing: which sections have their own output, and whether those are dry
        const int mode = settings.outputs;
        bool routed[kNumSections], dryStem[kNumSections];
        routedMask = 0;
        for (int s = 0; s < kNumSections; ++s)
        {
            routed[s] = mode > 0 && outs[2 + 2 * s] != nullptr && outs[3 + 2 * s] != nullptr;
            dryStem[s] = routed[s] && mode == 2;
            if (routed[s]) routedMask = (uint16_t) (routedMask | (1u << s));
        }

        // stage: direct sound and reflections per section, bleed between sections.
        // Dry stems carry only their direct sound; their reflections go to the main output.
        float* bl[kNumSections]; float* br[kNumSections];
        for (int s = 0; s < kNumSections; ++s) { bl[s] = secL[s]; br[s] = secR[s]; }
        const float space = pe[SPACE];
        const float mix = clamp01 (pe[MIX] * (0.6f + space * 0.8f));
        const float erBase = 0.55f * (0.5f + 0.8f * space);
        stage.process (bl, br, active, bleedL, bleedR, n, erBase, pe[BLEED], dryStem, erOutL, erOutR);

        // width on every section bus
        const float w = pe[WIDTH];
        const float sideT = w <= 0.75f ? w / 0.75f : 1.0f + (w - 0.75f) * 2.0f;
        const float s0 = widthS; widthS += (sideT - widthS) * (1.0f - std::exp (-(float) n / (0.03f * sr)));
        for (int s = 0; s < kNumSections; ++s)
            for (int i = 0; i < n; ++i)
            {
                const float side = s0 + (widthS - s0) * (float) (i + 1) * invN;
                const float m = 0.5f * (secL[s][i] + secR[s][i]), d = 0.5f * (secL[s][i] - secR[s][i]) * side;
                secL[s][i] = m + d; secR[s][i] = m - d;
            }

        // the main output gets the sections that aren't routed, the bleed, the reflections of dry stems, and the hall
        const float dryGain = 1.0f - 0.35f * mix;
        for (int i = 0; i < n; ++i)
        {
            float ml = bleedL[i] + erOutL[i], mr = bleedR[i] + erOutR[i], vl = ml, vr = mr;
            for (int s = 0; s < kNumSections; ++s)
            {
                if (! routed[s]) { ml += secL[s][i]; mr += secR[s][i]; }
                vl += secL[s][i]; vr += secR[s][i];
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
            const float* srcL = o == 0 ? mixL : secL[o - 1];
            const float* srcR = o == 0 ? mixR : secR[o - 1];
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
                if (o == 0) { outPeak[0] = std::max (outPeak[0], std::fabs (l)); outPeak[1] = std::max (outPeak[1], std::fabs (r)); }
            }
        }
    }

    void panicNow()
    {
        resetVoices();
        for (int s = 0; s < kNumSections; ++s) sec[s].level = 0.0f;
    }

    // ------------------------------------------------------------ snapshot for the UI
    void publish (float dtMs)
    {
        snapTimer += dtMs;
        if (snapTimer < 16.0) return;
        snapTimer = 0.0;
        Snapshot& o = snapWork;
        ++o.frame;
        for (auto& cl : o.chairLine) cl = -1;
        for (int s = 0; s < kNumSections; ++s)
        {
            const auto& S = sec[s];
            o.secLevel[s] = S.energy;
            // lines from the top down: line 0 is the highest note
            int ord[kVoiceRec], nv = 0;
            for (int i = 0; i < kVoiceRec; ++i) if (S.v[i].active()) ord[nv++] = i;
            smallSort (ord, nv, [&] (int a, int b) { return S.v[a].sounding() > S.v[b].sounding(); });
            int rank[kVoiceRec]; for (int& r : rank) r = -1;
            for (int i = 0; i < nv && i < 4; ++i)
            {
                const auto& v = S.v[ord[i]];
                o.secPitch[s][i] = (float) v.sounding() + (v.bend + chBendS) + v.ji * 0.01f;
                rank[ord[i]] = i;
            }
            o.secVoices[s] = (uint8_t) std::min (nv, 4);
            o.figStep[s] = (int8_t) (S.figOn && S.figGate >= 0.5f ? S.figStep : -1);
            for (int j = 0; j < 10; ++j)
            {
                const int sl = S.chairSlot[j], c = kPlayerBase[s] + j;
                if (sl < 0 || c >= 64) continue;
                const Slot& P = slots[sl];
                if (P.active && ! P.released && S.v[P.voice].active() && S.v[P.voice].id == P.voiceId) o.chairLine[c] = (int8_t) rank[P.voice];
            }
        }
        for (float& c : o.chair) c *= 0.85f;
        for (auto& P : slots)
            if (P.active && P.started)
            {
                const int c = kPlayerBase[P.sec] + P.chair;
                if (c >= 0 && c < 64) o.chair[c] = std::max (o.chair[c], clamp01 (P.loud));
            }
        o.outPeak[0] = outPeak[0]; o.outPeak[1] = outPeak[1]; outPeak[0] = outPeak[1] = 0.0f;
        o.dynLive = dynLive;
        std::memcpy (o.mod, srcG, sizeof (o.mod));
        o.heldCount = 0;
        for (auto& h : held) if (h.live() && o.heldCount < 32) o.held[o.heldCount++] = (uint8_t) h.note;
        o.mpeActive = mpeOn() ? 1 : 0;
        o.playersSounding = (uint8_t) std::min (255, playersSounding);
        o.keyswitch = (int8_t) lastKeyswitch;
        o.motionKeyswitch = (int8_t) lastMotionKeyswitch;
        o.routedSections = routedMask;
        const auto key = keyNow();
        o.keyTonic = (int8_t) key.tonic; o.keyScale = (int8_t) key.scale;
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
        FigurePatterns nf; if (figsIn.read (nf)) figs = nf;
        MorphTarget nm; if (morphIn.read (nm)) morphT = nm;
        if (panicFlag.exchange (false)) panicNow();
        MidiEvent ue; while (uiQueue.pop (ue)) handleMidi (ue);

        Stage::Geometry geo;
        geo.room = std::clamp (ch (ROOM), 0, 2);
        geo.distance = conv::distanceM (pe[DISTANCE]);
        geo.layout = layout;
        stage.setGeometry (geo);
        reverb.setParams (geo.room, conv::decayS (pe[DECAY]), conv::predelayMs (pe[PREDELAY]), offline ? 2 : settings.quality);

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
void Engine::setParam (int i, float v) { if (i >= 0 && i < NUM_PARAMS && std::isfinite (v)) impl->pHost[i] = v; }
void Engine::setTransport (double bpm, double ppq, bool playing) { impl->bpm = bpm > 0.0 ? bpm : 120.0; impl->ppq = ppq; impl->playing = playing; }
void Engine::setOffline (bool offline) { impl->setOffline (offline); }
void Engine::process (float* const* outs, int n, const MidiEvent* ev, int nev) { impl->process (outs, n, ev, nev); }
void Engine::process (float* l, float* r, int n, const MidiEvent* ev, int nev)
{
    float* outs[2 * kMaxOutputPairs] {};
    outs[0] = l; outs[1] = r;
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
void Engine::pushFigures (const FigurePatterns& f) { impl->figsIn.write (f); }
void Engine::pushMorph (const MorphTarget& m) { impl->morphIn.write (m); }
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
