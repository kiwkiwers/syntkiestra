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
#include "World.h"
#include "Synth.h"
#include "Texture.h"
#include "Pluck.h"
#include "Tuning.h"
#include "Ringing.h"
#include "Ahead.h"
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
constexpr int kVoiceRec = 16;              // line records per section: up to four playing (eight on a harp or a piano), the rest just ended
constexpr int kGoneMax = 16;
constexpr float kJust[12] = { 0.0f, 11.7f, 3.9f, 15.6f, -13.7f, -2.0f, -9.8f, 2.0f, 13.7f, -15.6f, 17.6f, -11.7f };
constexpr float kSecGain[kNumSections] = { 1.0f, 0.95f, 0.95f, 1.05f, 1.15f, 0.85f, 1.05f, 0.95f, 1.15f, 1.35f };
constexpr float kSecSpread[kNumSections] = { 0.32f, 0.28f, 0.28f, 0.3f, 0.22f, 0.3f, 0.3f, 0.24f, 0.32f, 0.0f };
constexpr int kAirClass[kNumSections] = { air::VIOLIN, air::VIOLIN, air::VIOLA, air::CELLO, air::BASS, air::WOODS, air::HORN, air::TRUMPET, air::TROMBONE, air::VIOLIN };
constexpr float kDynBoostDb[3] = { 0.0f, 2.0f, 9.0f };   // per family: how much louder ff gets than mf (brass blares)
constexpr float kPlayerGain = 0.12f;
constexpr float kSeatDb[kNumSections] = { 1.6f, 1.8f, 1.3f, 4.2f, 8.0f, 0.8f, 4.8f, 3.8f, 2.0f, 2.4f };   // the symphony's sections, levelled against each other
constexpr float kTechFadeMs = 120.0f;      // technique changes blend over this long
constexpr float kGestureSilenceMs = 250.0f; // a chord counts as a new phrase after this much silence
constexpr double kFreshMs = 80.0;          // a note pressed this recently is new (it articulates)
constexpr double kOverlapConfirmMs = 220.0; // an overlapped note still held after this was a chord, not legato
constexpr double kSettledMs = 120.0;       // a note held this long is there: what comes later is added to it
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
    TripleBuffer<Settings> settingsIn; TripleBuffer<StageLayout> stageIn; TripleBuffer<Routes> routesIn; TripleBuffer<Curves> curvesIn;
    TripleBuffer<FigurePatterns> figsIn; TripleBuffer<MorphTarget> morphIn; TripleBuffer<tuning::Scale> scaleIn;
    TripleBuffer<pluck::Bank> ownIn; const pluck::Bank* ownBank = nullptr; bool ownNew = false; uint32_t ownSerial = 0; pluck::Bank ownWork;   // your own instruments
    tuning::Table tune; tuning::Scale scaleFile; float tuneKey[16] {}; bool tuneNew = true;
    Spsc<MidiEvent, 512> uiQueue;
    std::atomic<bool> panicFlag { false };
    std::atomic<int> audTo { -1 }; int aud = -1, audSeat = 0; bool audNew = false;   // hearing one instrument by itself: which one, in which seat
    std::atomic<int> uiChannel { 0 };
    SeqLock<Snapshot> snap; Snapshot snapWork; double snapTimer = 0.0;
    ParamRequest requests[64]; int numRequests = 0;

    // MIDI and MPE
    struct Held
    {
        bool on = false, sustained = false;
        int note = 0, ch = 0; uint32_t order = 0;
        int key = 0; float tune = 0.0f;        // the key that was pressed; what its note lacks to the scale, in semitones
        float vel = 0.8f, lift = 0.0f;
        float bend = 0.0f, bendS = 0.0f;       // semitones
        float press = 0.0f, pressS = 0.0f, slide = 0.5f, slideS = 0.5f;
        bool hasPress = false, hasSlide = false;
        float slideFrom = 0.5f, bendAvg = 0.0f, shake = 0.0f; int turn = 0;   // where the finger landed, where it rests, how much it shakes; the how manyth note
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
    double lfoPhase[kLfos] {}, lfoFrom[kLfos] {}; float lfoSm[kLfos] {}; CurveTable drawnLfo[kLfos];   // lfoFrom: where the newest note began
    SmoothNoise rndG; float rndVal = 0.0f;
    float stepVal = 0.0f; double stepPhase = 0.0;
    float srcG[kSrcRoom] {}, srcP[NUM_SRC] {};   // for controls everybody shares, and where the players begin
    float moveG = 0.0f, leanG = 0.0f, shakeG = 0.0f, bendG = 0.0f, slideG = 0.5f, pressG = 0.0f, notesS = 0.0f, paceS = 0.0f, loudS = 0.0f, loudNow = 0.0f, chLeanAvg = 0.0f, chShake = 0.0f, macroS[kMacros] {};
    float restMs = 0.0f, placeLo = 60.0f, placeHi = 60.0f; int turnN2 = -1; uint32_t newestOrder = 0;
    ModEnv envG[kEnvs]; // follows the newest player, for global destinations and display
    double freeBeats = 0.0;   // musical time when the host isn't playing

    // the take: every finished note goes into a ring that the interface may read at any time
    std::vector<TakeNote> takeRing = std::vector<TakeNote> ((size_t) Engine::kTakeMax); std::atomic<uint32_t> takeW { 0 };
    std::atomic<uint32_t> takeNo { 0 }; std::atomic<double> takeOffset { 0.0 }, takeBpm { 120.0 };
    struct Taking { int note = -1; double start = 0.0; float vel = 0.8f; uint32_t strike = 0, id = 0; };
    Taking taking[kNumSections][kVoiceRec]; double takeBeat = 0.0, takeSilent = 1.0e9; bool takeWasPlaying = false; float takeDyn = -1.0f; double takeDynAt = -1.0;
    uint32_t strikeN[kNumSections] {};

    // reading ahead and remembering (Ahead.h)
    int look = 0;                              // samples everything is played later
    ahead::Queue queue; ahead::Memory memory; ahead::View view;
    struct Moment { uint64_t at; double ppq, bpm; bool playing; };
    Moment moments[1024]; int momentN = 0;     // the host's clock, waiting too
    struct Turn { uint64_t due; int i; float v; };
    std::vector<Turn> turns = std::vector<Turn> (1 << 15); int turnHead = 0, turnN = 0; float pSeen[NUM_PARAMS] {}; bool pSeenOk = false;   // and every control
    float aheadDyn = 0.0f, aheadVib = 1.0f; double groupMs = -1.0e9; int viewAge = 0; float inhale = 0.0f; double walkedFor = -1.0;

    // orchestra
    struct InstrumentMix { int n = 1; int id[4] {}; float w[4] { 1.0f, 0.0f, 0.0f, 0.0f }; };
    struct Habits
    {   // how the instruments of a section play, blended by their shares
        float vibCents = 0, vibHz = 5, vibVar = 0, vibAm = 0, vibDelay = 1, attack = 1, glide = 1, scoop = 0, rough = 0, breaths = 1, boost = 0, tongue = 1, spread = 1, ringing = 0, steady = 0, grit = 0, after = 0, tape = 0, hzVar = 0, grow = 0;
    };
    struct Voice
    {
        int state = V_FREE;
        int target = 60, src = -1; uint32_t srcOrder = 0, id = 0;
        uint32_t prevOrder = 0; double movedMs = -1.0e9;   // the note this line came from, while that can still turn out to be another line's
        int figTarget = -1;   // arpeggio note while a figure is running
        int entry = ENTRY_ATTACK, lgKind = LG_LEGATO;
        int role = 0;           // pipes and hurdy-gurdy: melody, drone or chord (world::Role)
        int walkFrom = -1; double walkEnd = 0.0;   // walking into the next chord: the chord note it left, and when to give up
        float zoneG = 1.0f;     // level of this note in this section (zone crossfades, arranger off)
        bool handover = false;  // a legato note passing into this section's zone: it fades in, no new attack
        float ji = 0.0f;
        float bend = 0.0f, press = 0.0f, slide = 0.5f, lift = 0.0f, vel = 0.8f; bool hasPress = false, hasSlide = false;
        float moved = 0.0f, shake = 0.0f; int turn = 0;
        float full = 0.0f, keep = 1.0f;   // how many players this note began with, and what those who are left add to sound like as many
        bool top = false, gesture = false; uint32_t topFor = 0; int susTo = -1; double susAt = 0.0;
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
        int seated = 0, fullOf = 0, perLine = 99;   // perLine: at most this many players to a note
        double parkUntil = 0.0;   // a line just ended: wait this long for a legato note before rejoining
        bool nobody = false; int lo = 28, hi = 100;   // an empty seat; and how far its instrument goes, for an orchestra put together by hand
        bool resting = false;     // its line ended: it rests until you play something new, like a real section
        uint32_t restOrder = 0;   // when the last note it played was struck
        air::Player breathIn; float breathG = 0.0f, breathGT = 0.0f;   // players taking a breath before they come in
        air::Tone airTone; float airTop = 0.0f, airDyn = 0.5f; bool airOn = false; int airTail = 0;
        longnote::Section slow;
        BodyBank body; MuteFilter mute, muteOld; AdaaTanh drvL, drvR; Ringing ringing;
        float level = 0.0f, levelT = 0.0f;
        float energy = 0.0f;
        double breathPhase = 0.0;
        int activeSlots = 0, quietSamples = 1 << 30;
        float seatGain = 0.0f;
        // technique changes blend instead of jumping
        int techCur = 0, techPrev = 0; float techX = 1.0f;
        bool pluckMode = false;
        float sordX = 0.0f, leadX = 0.0f;   // mute, practice mute
        int muteCur = 0, mutePrev = 0; float muteX = 1.0f;
        // ostinato figure
        int64_t figLastStep = INT64_MIN; int figStep = -1; bool figOn = false; float figGate = 1.0f;
        int bariPedal = -1;       // bariolage: the open string some players keep sounding
        double gestAt = -1.0e9; float gestDelay = 0.0f;   // the entry gesture this section is part of
        // who sits here: up to four instruments at once while morphing or changing, with their shares
        InstrumentMix mix; int insA = 0, insB = 0, oldA = 0, oldB = 0; float insX = 1.0f, insM = 0.0f, oldM = 0.0f;
        int dom = 0, fam = 0;                  // the one with the largest share decides how the section behaves
        int src = 0, own = 0;                  // whose string, reed or voice that is, and whose habits (the same instrument, unless it is one of your own)
        float wEth = 0.0f, wPl = 0.0f;         // share of instruments with their own resonances, and of plucked ones
        Habits hab;
        const players::Model* rel = nullptr; const players::Model* kin = nullptr; float attackRef = 1.0f;   // whose beginnings and slurs these are (not the symphony's: its players each have their own), and what its attack is measured against
        // throat singing
        float melDyn = 0.0f, melDynT = 0.0f;   // how hard the tune is being played: it makes the hurdy-gurdy buzz
        int otHeld = -1, otHarm = 0; uint32_t otDrone = 0; float otFocus = 0.0f, otX = 0.0f; double otNext = 0.0, otSeen = -1.0e9; int otStep = 2, otShift = 0;
    };
    Section sec[kNumSections];
    float handX = 0.0f, openSeen = -1.0f, openSum = 0.0f, openShown = 0.0f; int openN = 0; uint32_t openPass = 1; bool openShut = true;   // the open fader: how much it leads, and how often it has been opened
    enum { CUE_CHANGE, CUE_FLARE, CUE_GLINT, kCues }; longnote::Cue cues[kCues]; Rng rngCue; double quietFor = 1.0e9;
    uint32_t voiceIdCounter = 1;

    struct Slot
    {
        bool active = false, released = false, started = false, pluck = false, legno = false, soft = false;
        int sec = 0, chair = 0, voice = 0; uint32_t voiceId = 0, seed = 0;
        double onsetMs = 0.0, releaseMs = 0.0;
        float delayMs = 0.0f;
        float pitch = 60.0f;
        float detune = 0.0f;
        float endMs = 0.0f, endFall = 100.0f; bool endRung = false; float strokeFrom = 0.0f;   // how long the bow has been off the string or the breath gone, ms the fundamental falls 20 dB in; what still rang when this stroke began
        float keep = -1.0f, env = 0.0f, envAtRelease = 0.0f, attackMs = 100.0f, relMs = 400.0f, pizzTau = 1.0f, relHold = 0.0f;
        float accentDb = 0.0f, sfz = 0.0f, velocity = 0.8f;
        SmoothNoise driftP, driftA, vibN, rnd, growlN, raspN;
        double vibPhase = 0.0, tremPhase = 0.0, trillPhase = 0.0; float vibLean = 0.0f;
        float vibRate = 5.5f, growlV = 0.0f, rebowJit = 0.0f;
        float bowNext = 3000.0f, bowT = -1.0f, bowDur = 120.0f;
        float clickT = 1.0e9f;
        float lfoOff[kLfos] {}; double lfoRetrig[kLfos] {}; float lfoSm[kLfos] {}, dice = 0.0f, turn = 0.0f, place = 0.0f; bool fresh = true;
        ModEnv me[kEnvs];
        float gainL = 0.0f, gainR = 0.0f, gainLT = 0.0f, gainRT = 0.0f;
        float frozen[10] {};  // expression captured while live: bend, press, slide, lift, ji, hasPress, hasSlide, moved, shake, bend as a source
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
        bool trSlur = false; float trAt = 0.0f, trMid = 20.0f, trRise = 30.0f, trHigh = 0.0f, trHighRise = 40.0f, trBase = 0.0f, trBaseH = 0.0f, trNow = 0.0f, trNowH = 0.0f;   // a slur as measured: when the pitch moves, the bottom of the dip, how it recovers (dB, ms)
        int ins = players::VIOLIN, ins2 = -1; float insX = 0.0f;   // symphony: the instrument in this player's hands, and one it is changing to
        // caught in its release by a legato note (small gap): the level comes back from where it was
        double catchMs = -1.0; float catchLevel = 0.0f, catchDur = 40.0f;
        // articulation
        float scoop0 = 0.0f, scoopTau = 30.0f, blat = 0.0f, scrape = 0.0f, tongue = 0.0f;
        float riseSemis = 0.0f, riseMs = 0.0f;
        float lastGain = 0.0f, gainAtRelease = 0.0f, shortness = 0.0f;
        // figure strokes
        double strikeMs = 0.0, strikeAt = -1.0, pizzStart = 0.0; float strikeAcc = 0.0f, curAcc = 0.0f;
        // the player's own instrument and habits
        int variant = 0; float size = 0.0f, mix = 0.0f; SmoothNoise jitN, singFast, singSlow;
        uint32_t noteKey = 0; double noteMs = 0.0;           // the note being played now, and since when
        int ornN = 0; float ornSeg[8] {}, ornDur[8] {}, ornTau[8] {}, ornBack = 0.0f, ornS = 0.0f; double ornT0 = 0.0, ornNext = -1.0; uint32_t ornCount = 0;
        double songT0 = -1.0; float songLen = 0.0f;          // a long-song trill
        // plucked string
        int role = 0, roleOld = 0; float roleX = 1.0f;        // pipes and hurdy-gurdy: which part of the instrument, and the change between two
        double reedPh = 0.0;                                  // cycles of the note so far, for reeds and drones that beat
        unsigned ornBow = 0; int ornAt = -1; double bowAt = -1.0e9; int prevNote = -1000;   // new bow strokes inside an ornament; the note before
        int tripN = 0; double tripAt = -1.0;                  // plectrum triplets still to come
        bool droop = false;                                   // Korean players let the pitch sink as they stop
        bool yelp = false;                                    // a Balkan singer throws the end of the note upwards
        bool strNew = false; int strTarget = -1000; double strStrike = -1.0, rollAt = -1.0, extraAt = -1.0; uint32_t rollN = 0; float strDb = 0.0f, strL = 0.0f, strR = 0.0f; bool onString = false; float fingerHz = 0.0f, fingerV = 0.0f;   // (a finger that slides on instead of a new pluck, and how fast it goes)
        // cached spectrum (recomputed every few blocks, or every block when it moves fast)
        float spec[kMaxPartials]; int specK = 0, specAge = 1000; float specF0 = 0.0f;
        float ratio[kMaxPartials] {}; bool bent = false;      // where the harmonics are, when they aren't in their places
        float specLevelDb = 0.0f, specNoise = 1.0f, specVibScale = 1.0f, specRms = 0.0f;
        // bow or breath noise: level now and next, noises that don't pulse, how much it pulses, how long it rings, period
        // long notes: what this player does while the note is held (Texture.h); up to two things at once
        longnote::Player ln[2]; float stageX = 0.5f, prs = 0.0f, lnAir = 1.0f; int mate = 0, mates = 1;
        float hand = -1.0f, rate = 1.0f, slow = 0.0f, ricHand = -1.0f, fallHand = -1.0f;   // the open fader as this player follows it, and what it makes of trills, throws and falls
        int nodeA = 0, nodeB = 0; float nodeX = 1.0f, touchA = 0.0f, touchT = 0.0f;   // a finger lightly on the string: which harmonics it leaves
        // ricochet, patter, ice
        double ricAt = -1.0e9, ricNext = 0.0, ricStrike = -1.0, patAt = -1.0e9, patNext = 0.0, iceAt = -1.0e9; uint32_t ricN = 0, iceN = 0, patN = 0; float patAmp = 0.0f, patFrom = 0.0f, patLen = 40.0f; int iceRung = 0, iceLeft = 0, iceDir = 1; float iceGap = 0.0f, whN = 5.0f, whT = 5.0f, whLeft = 0.0f, pedalS = 0.0f;
        float airOpen = 0.0f, airRingX = 0.0f, airMin = 0.0f;
        float airG = 0.0f, airGT = 0.0f, airN = 0.0f, airNT = 0.0f, airDepth = 0.5f, airRing = 0.4f, airT = 100.0f;
    };
    Slot slots[kSlots];
    alignas (32) float oc[kSlots], os[kSlots], rc[kSlots], rs[kSlots], airC[kSlots] {}, airS[kSlots] {};
    alignas (32) float ampPrev[kGroups][kMaxPartials][kLanes];
    alignas (32) float ampDelta[kGroups][kMaxPartials][kLanes];
    alignas (32) float yG[kGroups][kCtl][kLanes];
    int groupK[kGroups] {};
    // one oscillator for every harmonic, for groups in which they are out of place
    alignas (32) float freeC[kGroups][kMaxPartials][kLanes] {}, freeS[kGroups][kMaxPartials][kLanes] {}, freeRC[kGroups][kMaxPartials][kLanes] {}, freeRS[kGroups][kMaxPartials][kLanes] {};
    bool freeG[kGroups] {}; render::FreeFn freeFn = nullptr; float drawnRoot[kMaxPartials] {}, drawnFrom[synth::kDrawn] {}, mainsS = 0.0f; int synKinds = -1; double synSwitchMs = -1.0e9;
    int laneK[kSlots] {};     // partials of the last target (ampPrev is zero above this)
    int laneUse[kSlots] {};   // partials written to ampDelta last block (zero above this)
    struct EnvSet { float a = 1, d = 1, s = 1, r = 1, wait = 0, bend = 0; bool loop = false; } envSet[kEnvs]; float randHzBlock = 1.0f;
    float shaped[kMaxPartials];
    BodySimd bodies;
    SpecOut specMix, specMix2; Rng rngOt; bool insSnap = true; int blockN = kCtl;
    air::Player airs[kSlots]; float airL[kCtl], airR[kCtl];
    pluck::String strings[kSlots];   // one string per player, for plucked instruments
    SpecOut specTmp, specOld;

    // buses
    float secL[kNumSections][kCtl], secR[kNumSections][kCtl];
    float bleedL[kCtl], bleedR[kCtl];
    float mixL[kCtl], mixR[kCtl], verbL[kCtl], verbR[kCtl], erOutL[kCtl], erOutR[kCtl], hallL[kCtl], hallR[kCtl];
    Stage stage; Reverb reverb;
    DCBlock dc[kMaxOutputPairs][2];
    float soloPres = 0.0f;   // how much the soloist is sounding
    float widthS = 1.0f, volS = 1.0f, limGain[kMaxOutputPairs] {}, outPeak[2] {};
    float cpuAvg = 0.0f;
    uint16_t routedMask = 0;

    // ------------------------------------------------------------ helpers
    int ch (int i) const { return (int) std::lround (p[i]); }
    // The technique control of a seat lists the techniques of its symphonic section. Another kind of
    // instrument in that seat plays the closest one of its own (the same pairs as the keyswitches).
    int techFor (int s, int fam) const
    {
        const int t = ch (kTechIndex[s]), seat = kSections[s].family;
        if (fam == seat) return t;
        for (const auto& slot : tech::kKeyswitchMap) if (slot[seat] == t) return slot[fam];
        for (const auto& slot : tech::kTextureMap) if (slot[seat] == t) return slot[fam];
        return 0;
    }
    int techOf (int s) const { return techFor (s, sec[s].fam); }
    bool hasDrone (int s) const { return world::drones (sec[s].dom) != nullptr; }
    bool anyDrones() const { for (int s = 0; s < kNumSections; ++s) if (hasDrone (s) && secActive (s)) return true; return false; }
    bool isPlucked (int s) const { return world::plucked (sec[s].dom); }
    bool isPizz (int s) const { return sec[s].fam == STRINGS && techOf (s) == tech::S_PIZZ; }
    bool isLegno (int s) const { return sec[s].fam == STRINGS && techOf (s) == tech::S_COLLEGNO; }
    float earlyFor (int s) const
    {   // plucked players and singers sit in from a small orchestra on, not only at the big tuttis
        const int k = world::def (sec[s].dom).kind;
        if (sec[s].dom >= world::FIDDLE) return 0.25f;   // small ensembles: everybody plays from the start
        return k == world::K_PLUCKED ? 0.3f : k == world::K_VOICE ? 0.42f : 0.0f;
    }
    bool seatOn (int s, float size, int style) const { return byHand ? s != SO && ! sec[s].nobody : sectionOn (s, size, style, earlyFor (s)); }
    bool isPluck (int s) const { return isPizz (s) || isLegno (s) || isPlucked (s); }   // struck or plucked: every note sounds anew
    bool mpeOn() const { return settings.mpe == 1 || (settings.mpe == 0 && (mcmSeen || rotationSeen)); }
    bool legatoOn() const { return ch (LEGATO) == 1; }
    bool directOn() const { return ch (ARRANGER) == direct::OFF; }
    // which sections play: chosen by Size and Style with the arranger, by Orchestra without it
    bool soloOn() const { return ch (SOLOIST) != soloist::OFF && ! sec[SO].nobody; }
    // As soon as one seat has been left empty, the orchestra is somebody's own: whoever sits there plays, at any size, as far as the instrument goes
    bool byHand = false;
    int loOf (int s) const { return byHand ? sec[s].lo : kSections[s].lo; }
    int hiOf (int s) const { return byHand ? sec[s].hi : kSections[s].hi; }
    bool secActive (int s) const { if (s == SO) return soloOn(); if (sec[s].nobody) return false; return directOn() ? inOrchestra (s, ch (ORCH)) : seatOn (s, pe[SIZE], ch (STYLE)); }
    float gapMs() const { return conv::gapMs (pe[LGAP]); }
    float velCurve (float v) const { return settings.velCurve == 0 ? std::pow (v, 0.6f) : (settings.velCurve == 2 ? std::pow (v, 1.6f) : v); }
    int kCap() const { return offline ? 64 : settings.quality == 0 ? 24 : (settings.quality == 2 ? 64 : 40); }
    double beatsNow() const { return playing ? ppq : freeBeats; }
    float beatMs() const { return (float) (60000.0 / std::max (20.0, bpm)); }
    // the running eighth of a reel or jig at this tempo, whatever note value it is written in
    float eighthMs() const { float e = 0.5f * beatMs(); while (e > 230.0f) e *= 0.5f; while (e < 95.0f) e *= 2.0f; return e; }
    // time until the next eighth of the song, or until one has passed since the note began
    double nextEighthMs (double noteMs, double least) const
    {
        const double e = eighthMs();
        if (! playing) return std::max (least, e - (nowMs - noteMs));
        const double u = beatsNow() * (double) beatMs() / e; double w = (std::floor (u) + 1.0 - u) * e;
        while (w < least) w += e;
        return w;
    }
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
        renderFn = render::select (true, &renderName); freeFn = render::selectFree (true); synth::waves(); drawnFrom[0] = -1.0f;
    }

    // Every source of randomness back to its first value: rendering the same part twice gives the same audio.
    void reseed()
    {
        orderCounter = 1; voiceIdCounter = 1;
        for (int s = 0; s < kNumSections; ++s)
        {
            for (int& c : sec[s].chairSlot) c = -1;
            sec[s].airTone.reset(); sec[s].breathIn.start (0x51u + (uint32_t) s * 977u);
            sec[s].breathPhase = 0.137 * s;
        }
        rndG.seed (0xA11CEu); rngCue.seed (0xC0Eu); quietFor = 1.0e9; handX = 0.0f; openSeen = -1.0f; openPass = 1; openShut = true; for (auto& c : cues) c = {}; for (auto& S : sec) S.slow = {};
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
        for (int i = 0; i < kSlots; ++i) strings[i].prepare (sr, 0x51A7u + (uint32_t) i * 977u);
        for (auto& S : sec) S.ringing.prepare (sr);
        world::tables(); technique::curves(); players::drift();
        resetVoices(); insSnap = true;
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
            S.seated = 0; S.parkUntil = 0.0;
                S.body.reset(); S.body.key = -1.0f; S.ringing.reset(); S.mute.reset(); S.muteOld.reset(); S.drvL.reset(); S.drvR.reset();
            S.energy = 0.0f; S.figLastStep = INT64_MIN; S.figStep = -1;
        }
        for (auto& sl : slots) sl = Slot();
        for (auto& st : strings) st.reset();
        std::memset (ampPrev, 0, sizeof (ampPrev)); std::memset (ampDelta, 0, sizeof (ampDelta));
        for (int g = 0; g < kGroups; ++g) { groupK[g] = 0; freeG[g] = false; }
        mainsS = 0.0f; synKinds = -1; synSwitchMs = -1.0e9;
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
        resetVoices(); reseed(); insSnap = true; rngOt.seed (0x07u);
        for (int i = 0; i < kSlots; ++i) strings[i].rng.seed (0x51A7u + (uint32_t) i * 977u);
        nowMs = 0.0; sampleCount = 0;
        wheel = wheelS = 0.0f; expr = exprS = 1.0f; breathCC = breathS = 0.0f;
        chPress = chPressS = 0.0f; chSlide = chSlideS = 0.5f; chBend = chBendS = 0.0f; chHasPress = chHasSlide = false;
        for (int c = 0; c < 16; ++c) { chanBendPending[c] = chanPressPending[c] = 0.0f; chanSlidePending[c] = 0.5f; chanPressPendingValid[c] = chanSlidePendingValid[c] = false; }
        lastVel = 0.8f; lastKey = 60.0f; lastLift = 0.0f;
        dynLive = dynTarget = pHost[DYN]; lastDynParam = -1.0f;
        queue.clear(); memory.clear(); view = {}; momentN = turnN = turnHead = 0; pSeenOk = false; aheadDyn = 0.0f; aheadVib = 1.0f; groupMs = -1.0e9; walkedFor = -1.0;
        needRearrange = false; lastOnsetMs = -1.0e9; playFast = 0.0f; silentSinceMs = -1.0e9; lastKeyswitch = -1; lastMotionKeyswitch = -1;
        chordMask = 0; ctrSrc = -1; ctrSec = -1;
        rndVal = stepVal = 0.0f; for (auto& e : envG) e = ModEnv();
        for (float& v : srcG) v = 0.0f; for (float& v : srcP) v = 0.0f; for (float& v : lfoSm) v = 0.0f; for (double& v : lfoFrom) v = 0.0;
        moveG = leanG = shakeG = bendG = pressG = notesS = paceS = loudS = loudNow = chLeanAvg = chShake = 0.0f; slideG = 0.5f; for (int i = 0; i < kMacros; ++i) macroS[i] = pHost[MACRO1 + i];
        restMs = 0.0f; placeLo = placeHi = 60.0f; turnN2 = -1; newestOrder = 0;
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            S.level = 0.0f; S.levelT = 0.0f; S.seated = 0; S.activeSlots = 0; S.quietSamples = 1 << 30; S.resting = false;
            S.airTone.reset(); S.airTop = 0.0f; S.airDyn = 0.5f; S.airOn = false; S.airTail = 0;
            S.techCur = S.techPrev = techOf (s); S.techX = 1.0f; S.pluckMode = isPluck (s);
            S.sordX = kSections[s].family == STRINGS && ch (kMuteIndex[s]) == 1 ? 1.0f : 0.0f; S.leadX = kSections[s].family == STRINGS && ch (kMuteIndex[s]) == 2 ? 1.0f : 0.0f;
            S.muteCur = brassMute (s); S.muteX = 1.0f;
            S.figOn = false; S.figGate = 1.0f;
        }
        for (int i = 0; i < kSlots; ++i) { oc[i] = 1.0f; os[i] = 0.0f; rc[i] = 1.0f; rs[i] = 0.0f; }
        for (auto& o : dc) { o[0] = DCBlock(); o[1] = DCBlock(); o[0].setup (sr); o[1].setup (sr); }
        widthS = 1.0f; volS = 1.0f; for (float& a : lastArr) a = -1.0f; playersSounding = 0; soloPres = 0.0f;
    }

    void request (int index, float value)
    {
        for (int i = 0; i < numRequests; ++i) if (requests[i].index == index) { requests[i].value = value; return; }
        if (numRequests < 64) requests[numRequests++] = { index, value };
    }

    // ------------------------------------------------------------ MIDI
    int findHeld (int c, int note) const
    {
        for (int i = 0; i < kHeldMax; ++i) if (held[i].on && held[i].ch == c && held[i].key == note) return i;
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
        for (int s = 0; s < kSeatedSections; ++s)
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
        for (int s = 0; s < kSeatedSections; ++s)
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
        // a key that holds the drones of pipes or a hurdy-gurdy is nobody's previous note: the tune starts fresh above it
        int droneIdx = -1;
        if (ch (DRONES) == drone::LOW && anyDrones())
        {
            const int oct = (ch (OCTAVE) - 2) * 12; int lowest = -1, newLow = 999;
            for (int i = 0; i < kHeldMax; ++i) if (held[i].live() && ! inGroup (held[i].order) && (lowest < 0 || held[i].note < held[lowest].note)) lowest = i;
            for (int i = 0; i < ng; ++i) newLow = std::min (newLow, held[g[i]].note + oct);
            if (lowest >= 0 && held[lowest].note + oct < 57 && newLow >= 57) droneIdx = lowest;
        }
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
                if (! h.on || h.takenOver || inGroup (h.order) || i == droneIdx) continue;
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

    // Tuning. In a scale that isn't twelve notes to the octave, a key plays the nearest semitone plus a
    // remainder; two keys that would share a semitone get neighbouring ones.
    int noteForKey (int key, float& rest, int self) const
    {
        rest = 0.0f;
        if (! tune.isKeyed()) return key;
        const float pitch = tune.keyPitch (key);
        int n = std::clamp ((int) std::lround (pitch), 0, 127);
        auto free = [&] (int m) { for (int i = 0; i < kHeldMax; ++i) if (i != self && held[i].live() && held[i].note == m) return false; return true; };
        if (! free (n)) { const int d = pitch >= (float) n ? 1 : -1; if (free (n + d)) n += d; else if (free (n - d)) n -= d; }
        rest = pitch - (float) n;
        return n;
    }
    // where a voice's note sits on the pitch axis (before the twelve-note tuning, which bends that axis)
    float notePitch (const Voice& V) const
    {
        const int m = V.sounding();
        if (! tune.isKeyed()) return (float) m;
        if (V.src >= 0 && V.src < kHeldMax && held[V.src].order == V.srcOrder && (m - held[V.src].note) % 12 == 0) return (float) m + held[V.src].tune;
        for (const auto& h : held) if (h.live() && (m - h.note) % 12 == 0) return (float) m + h.tune;
        return (float) m;
    }
    void updateTuning (float dt, bool snapNow)
    {
        float k[15]; k[0] = p[TSCALE]; k[1] = p[TROOT]; k[2] = pe[TUNEMIX];
        for (int i = 0; i < 12; ++i) k[3 + i] = pe[TU0 + i];
        if (tuneNew || std::memcmp (k, tuneKey, sizeof k) != 0)
        {
            std::memcpy (tuneKey, k, sizeof k); tuneNew = false;
            float own[12]; for (int i = 0; i < 12; ++i) own[i] = std::fabs (k[3 + i] - 0.5f) < 1.0e-4f ? 0.0f : tuneCents (k[3 + i]);
            tune.set (ch (TSCALE), ch (TROOT), own, k[2], scaleFile);
            for (auto& h : held) if (h.live()) h.tune = tune.isKeyed() ? tune.keyPitch (h.key) - (float) h.note : 0.0f;
        }
        tune.step (dt, snapNow);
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
        h.on = true; h.key = note; h.ch = c; h.order = orderCounter++;
        note = h.note = noteForKey (note, h.tune, i);
        h.vel = velCurve (vel / 127.0f);
        h.pressMs = nowMs;
        if (restMs > 2000.0f) turnN2 = -1;   // after a pause the first note is the first again
        if (nowMs - lastNoteOnMs > 15.0 || turnN2 < 0) ++turnN2;   // the notes of a chord share a turn
        h.turn = turnN2; newestOrder = h.order;
        if (nowMs - lastNoteOnMs > kGroupGapMs || nowMs - groupStart > kGroupMaxMs) { groupStart = nowMs; groupFirst = h.order; }
        lastNoteOnMs = nowMs;
        linkGroup();
        if (mpeOn() && ! isMaster (c))
        {   // MPE sends per-note expression on the channel just before the note: keep it
            h.bend = h.bendS = chanBendPending[c];
            if (chanPressPendingValid[c]) { h.press = h.pressS = chanPressPending[c]; h.hasPress = true; }
            if (chanSlidePendingValid[c]) { h.slide = h.slideS = chanSlidePending[c]; h.hasSlide = true; }
            h.slideFrom = h.slide; h.bendAvg = h.bend;
        }
        lastVel = h.vel; lastKey = (float) note;
        // key detection
        pcW[harmony::pcOf (note)] += 0.6f + h.vel;
        memory.note (nowMs, note + (ch (OCTAVE) - 2) * 12, h.vel);
        detected = harmony::detectKey (pcW, detected);
        // playing speed: notes that follow each other quickly are played detached
        const double ioi = nowMs - lastOnsetMs;
        if (ioi > 15.0)   // notes of one chord don't count
        {
            const float fast = clamp01 ((float) ((380.0 - ioi) / 280.0));
            playFast += (fast - playFast) * 0.6f;
            lastOnsetMs = nowMs; groupMs = nowMs;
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
                    if (i >= 0) { if (nowMs - held[i].pressMs < 45.0) held[i].slideFrom = v; held[i].slide = v; held[i].hasSlide = true; }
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

    // ------------------------------------------------------------ the take
    void takeOut (const TakeNote& t)
    {
        const uint32_t w = takeW.load (std::memory_order_relaxed);
        takeRing[w & (uint32_t) (Engine::kTakeMax - 1)] = t; takeW.store (w + 1, std::memory_order_release);
    }
    void takeEnd (int s, Taking& k, double beat)
    {
        if (k.note < 0) return;
        double end = beat;
        if (sec[s].figOn && ch (kFigIndex[s]) != figure::PORTATO && ch (kFigIndex[s]) != figure::BARIOLAGE)   // as long as the stroke rang
            end = std::min (end, k.start + figure::kStepBeats[std::clamp (ch (kFdivIndex[s]), 0, 4)] * (0.12 + 0.88 * (double) pe[kFlenIndex[s]]));
        TakeNote t; t.take = takeNo.load (std::memory_order_relaxed); t.section = (uint8_t) s; t.note = (uint8_t) std::clamp (k.note, 0, 127);
        t.vel = (uint8_t) std::clamp ((int) std::lround (20.0f + 100.0f * k.vel), 1, 127); t.start = k.start; t.end = std::max (end, k.start + 0.02);
        takeOut (t); k.note = -1;
    }
    void writeTake (float dt)
    {
        takeBeat += bpm / 60000.0 * (double) dt;
        const bool any = anyVoice();
        takeSilent = any ? 0.0 : takeSilent + dt;
        const bool started = playing && ! takeWasPlaying; takeWasPlaying = playing;
        if (started || (takeSilent >= 6000.0 && ! playing)) takePending = true;
        for (int s = 0; s < kNumSections; ++s)
            for (int i = 0; i < kVoiceRec; ++i)
            {
                const Voice& v = sec[s].v[i]; Taking& k = taking[s][i];
                const int note = v.active() ? v.sounding() : -1;
                if (note == k.note && note >= 0 && k.id == v.id && k.strike != strikeN[s] && takeBeat - k.start < 0.07) k.strike = strikeN[s];   // the note's own start is the first stroke
                if (note == k.note && (note < 0 || (k.strike == strikeN[s] && k.id == v.id))) continue;
                takeEnd (s, k, takeBeat);
                if (note < 0) continue;
                if (takePending)
                {   // what still sounds from before belongs to the last take, and is carried over into this one
                    for (int q = 0; q < kNumSections; ++q) for (int j = 0; j < kVoiceRec; ++j) if (taking[q][j].note >= 0) takeEnd (q, taking[q][j], takeBeat);
                    takePending = false; takeNo.fetch_add (1, std::memory_order_relaxed); takeBeat = 0.0; takeDyn = -1.0f; takeBpm.store (bpm); takeOffset.store (playing ? ppq - 4.0 * std::floor (ppq / 4.0) : 0.0);
                }
                k.note = note; k.start = takeBeat; k.vel = v.vel; k.strike = strikeN[s]; k.id = v.id;
            }
        if (any && ! takePending && (std::fabs (dynLive - takeDyn) > 0.012f || takeDyn < 0.0f) && (takeDyn < 0.0f || takeBeat - takeDynAt > 0.06))
        {
            takeDyn = dynLive; takeDynAt = takeBeat;
            TakeNote t; t.take = takeNo.load (std::memory_order_relaxed); t.cc = 1; t.vel = (uint8_t) std::clamp ((int) std::lround (127.0f * dynLive), 0, 127); t.start = t.end = takeBeat; takeOut (t);
        }
    }
    bool takePending = true;

    // ------------------------------------------------------------ knowing what comes (Ahead.h)
    double msOf (uint64_t due) const { return nowMs + 1000.0 * ((double) due - (double) sampleCount) / (double) sr; }

    // when a held note will be let go, as far as can be seen; -1: not in sight
    double offTime (const Held& h) const
    {
        if (look <= 0 || sustain) return -1.0;
        for (int i = 0; i < queue.count; ++i)
        {
            const auto& q = queue.at (i);
            if (! q.done && ahead::Queue::isOff (q) && q.d1 == (uint8_t) h.key && (q.status & 15) == h.ch) return msOf (q.due);
        }
        return -1.0;
    }

    // Reading means that things can start before their time: a slide lands on the beat instead of leaving on it,
    // and a slow bow is already sounding when the beat comes.
    void playEarly()
    {
        const float f = std::min (1.3f, 2.0f * pe[FORESIGHT]);
        if (f < 0.02f) return;
        for (int s = 0; s < kNumSections; ++s) if (ch (kFigIndex[s]) != figure::OFF && secActive (s)) return;   // figures stay on their grid
        const uint64_t horizon = sampleCount + (uint64_t) (0.16 * sr);
        for (int i = 0; i < queue.count; ++i)
        {
            auto& q = queue.at (i);
            if (q.due >= horizon) break;
            if (q.done || ! ahead::Queue::isOn (q) || q.due <= sampleCount || isKeyswitch (q.d1)) continue;
            const double t = msOf (q.due);
            bool blocked = false; double len = 5000.0;
            for (int j = 0; j < queue.count; ++j)
            {
                const auto& o = queue.at (j);
                if (o.done || ! ahead::Queue::isOff (o) || o.d1 != q.d1 || (o.status & 15) != (q.status & 15)) continue;
                if (j < i) { blocked = true; break; }   // the same key has to come up first
                len = msOf (o.due) - t; break;
            }
            if (blocked) continue;
            bool joined = false;
            if (legatoOn()) for (const auto& h : held) if (h.live()) { const double end = offTime (h); joined = joined || end < 0.0 || end > t - gapMs(); }
            const double since = t - lastOnsetMs;
            const double a = f * (joined ? std::min ({ 0.42 * (double) conv::glideMs (pe[GLIDE]), 120.0, 0.28 * since })
                                         : std::min ({ 0.32 * (double) conv::attackMs (pe[ATTACK]), 110.0, 0.30 * len }));
            if (t - nowMs > a) continue;
            for (int j = 0; j < i; ++j)
            {   // what an MPE controller says about the note just before it starts
                auto& o = queue.at (j);
                if (! o.done && (o.status & 15) == (q.status & 15) && ! ahead::Queue::isOn (o) && ! ahead::Queue::isOff (o) && t - msOf (o.due) < 15.0) { o.done = true; handleMidi ({ 0, o.status, o.d1, o.d2 }); }
            }
            q.done = true; handleMidi ({ 0, q.status, q.d1, q.d2 });
        }
    }

    // The host's clock as it was when the notes now sounding came in
    void clockThen()
    {
        const uint64_t then = sampleCount >= (uint64_t) look ? sampleCount - (uint64_t) look : 0;
        const Moment* m = nullptr;
        for (int i = 1; i <= std::min (momentN, 1024); ++i) { const auto& x = moments[(momentN - i) & 1023]; if (x.at <= then) { m = &x; break; } }
        if (m == nullptr) return;
        bpm = m->bpm; playing = m->playing; ppq = m->ppq + (m->playing ? (double) (then - m->at) / (double) sr * m->bpm / 60.0 : 0.0);
    }
    void delayParams (int numSamples)
    {
        (void) numSamples;
        const int size = (int) turns.size();
        if (! pSeenOk) { std::memcpy (pSeen, pHost, sizeof pSeen); std::memcpy (pNow, pHost, sizeof pNow); pSeenOk = true; }
        for (int i = 0; i < NUM_PARAMS; ++i)
            if (pHost[i] != pSeen[i])
            {
                pSeen[i] = pHost[i];
                if (turnN < size) { turns[(size_t) ((turnHead + turnN) % size)] = { sampleCount + (uint64_t) look, i, pHost[i] }; ++turnN; }
                else pNow[i] = pHost[i];
            }
    }
    void takeTurns()
    {
        const int size = (int) turns.size();
        while (turnN > 0 && turns[(size_t) turnHead].due <= sampleCount) { const auto& x = turns[(size_t) turnHead]; pNow[x.i] = x.v; turnHead = (turnHead + 1) % size; --turnN; }
    }
    float pNow[NUM_PARAMS] {};

    void updateView()
    {
        const bool fresh = memory.update (nowMs);
        if (settings.readAhead == ahead::OFF) { view = {}; return; }
        if (look > 0)
        {
            if (++viewAge < 4) return;
            viewAge = 0; view = {}; view.sure = true;
            float vel = 0.0f; int nv = 0; double first = -1.0;
            for (int i = 0; i < queue.count; ++i)
            {
                const auto& q = queue.at (i);
                if (q.done || ! ahead::Queue::isOn (q) || isKeyswitch (q.d1)) continue;
                const double t = msOf (q.due);
                if (first >= 0.0 && t > first + 45.0) break;
                if (first < 0.0) first = t;
                const int m = q.d1 + (ch (OCTAVE) - 2) * 12;
                view.nextMask |= 1u << harmony::pcOf (m); view.nextTop = std::max (view.nextTop, m); view.nextLow = view.nextLow < 0 ? m : std::min (view.nextLow, m); vel += (float) q.d2 / 127.0f; ++nv;
            }
            if (nv > 0) { view.nextOn = first; view.nextVel = vel / (float) nv; }
            double last = -1.0; bool all = true, any = false;
            for (const auto& h : held) if (h.live()) { any = true; const double end = offTime (h); all = all && end >= 0.0; last = std::max (last, end); }
            if (any && all && (view.nextOn < 0.0 || view.nextOn > last + 260.0)) view.phraseEnd = last;
        }
        else if (fresh) { view = {}; memory.predict (view); }
        else if (view.nextOn >= 0.0 && nowMs > view.nextOn + 160.0) view = {};   // it didn't come
    }

    // What knowing it does: the players lean into a change, let a phrase go at its end, and breathe before they come in.
    void foresee (float dt)
    {
        const float f = 2.0f * pe[FORESIGHT] * (view.sure ? 1.0f : 0.75f);
        float want = 0.0f, vib = 1.0f, in = 0.0f; bool holding = false; int top = -1; float vel = 0.0f;
        for (const auto& h : held) if (h.live()) { holding = true; if (h.note > top) { top = h.note; vel = h.vel; } }
        if (f > 0.01f && view.nextOn > nowMs)
        {
            const double left = view.nextOn - nowMs, span = view.nextOn - groupMs;
            if (holding && span > 420.0)
            {
                const double w = std::clamp (0.55 * span, 250.0, 1100.0);
                if (left < w) { const float x = 1.0f - (float) (left / w), dir = clampf ((float) (view.nextTop - top - (ch (OCTAVE) - 2) * 12) / 9.0f + 1.2f * (view.nextVel - vel), -1.0f, 1.0f); want += x * x * (0.045f + 0.11f * dir); }
                if (span > 900.0) want += 0.045f * (fastSinCycles (0.5f * clampf ((float) (1.0 - left / span), 0.0f, 1.0f)) - 0.45f);
            }
            if (! holding && left < 430.0 && left > 60.0) { const float x = (float) ((430.0 - left) / 370.0), sn = fastSinCycles (0.5f * x); in = sn * sn * (0.45f + 0.75f * view.nextVel); }
        }
        if (f > 0.01f && view.phraseEnd > nowMs)
        {
            const double left = view.phraseEnd - nowMs, w = std::clamp (0.42 * (view.phraseEnd - groupMs), 180.0, 950.0);
            if (left < w) { const float x = 1.0f - (float) (left / w); want -= 0.17f * x * x; vib = 1.0f - 0.45f * x * std::min (1.0f, f); }
        }
        aheadDyn += (want * f - aheadDyn) * (1.0f - std::exp (-dt / 110.0f)); if (std::fabs (aheadDyn) < 1.0e-6f) aheadDyn = 0.0f;
        aheadVib += (vib - aheadVib) * (1.0f - std::exp (-dt / 90.0f)); if (std::fabs (aheadVib - 1.0f) < 1.0e-6f) aheadVib = 1.0f;
        inhale = in * std::min (1.2f, f);
        walkIn();
    }

    // Inner voices take a step on the way to the next chord, just before it comes
    void walkIn()
    {
        for (int s : { (int) V2, (int) VA, (int) VC, (int) HN }) for (auto& v : sec[s].v) if (v.walkFrom >= 0 && nowMs > v.walkEnd) { v.target = v.walkFrom; v.walkFrom = -1; v.lgKind = LG_LINE; }
        const float w = pe[WALKIN];
        if (w < 0.01f || view.nextOn < nowMs || view.nextMask == 0 || walkedFor == view.nextOn || directOn()) return;
        double step = 0.5 * (double) beatMs(); while (step > 420.0) step *= 0.5; while (step < 170.0) step *= 2.0;
        const double left = view.nextOn - nowMs;
        if (left > step || left < 0.5 * step || view.nextOn - groupMs < 2.4 * step) return;
        if (view.sure) walkedFor = view.nextOn; else walkedFor = view.nextOn;
        const auto key = keyNow();
        for (int s : { (int) V2, (int) VA, (int) VC, (int) HN })
        {
            auto& S = sec[s];
            if (S.seated == 0 || isPluck (s) || S.figOn || s == ctrSec || hasDrone (s) || S.src == world::THROAT) continue;
            for (auto& v : S.v)
            {
                if (! v.active() || v.top || v.susTo >= 0 || v.walkFrom >= 0 || v.role != 0) continue;
                if (hashUnit (hash32 (v.srcOrder * 613u + (uint32_t) s * 71u + (uint32_t) v.target)) > w) continue;
                const int T = v.target; int goal = -1000;
                for (int d = 0; d <= 5 && goal < -999; ++d) for (int q : { T - d, T + d }) if (goal < -999 && ((view.nextMask >> harmony::pcOf (q)) & 1u)) goal = q;
                if (goal < -999 || std::abs (goal - T) < 2) continue;
                int p = -1; const int dir = goal > T ? 1 : -1; float best = 99.0f;
                for (int q = T + dir; q != goal; q += dir)
                    if (harmony::inScale (harmony::pcOf (q), key)) { const float x = std::fabs ((float) q - 0.5f * (float) (T + goal)); if (x < best) { best = x; p = q; } }
                if (p < 0 && std::abs (goal - T) == 2 && w > 0.65f) p = T + dir;
                if (p < loOf (s) || p > hiOf (s)) continue;
                SKT ("%8.1f  %-3s walks %d -> %d towards %d (%s)\n", nowMs, kSections[s].id, T, p, goal, view.sure ? "read" : "remembered");
                v.walkFrom = T; v.walkEnd = view.nextOn + 170.0; v.target = p; v.lgKind = LG_LINE;
            }
        }
    }

    // ------------------------------------------------------------ arranging
    int seatedFor (int s) const
    {
        const float size = pe[SIZE];
        if (! secActive (s)) return 0;
        if (s == SO) return hasDrone (s) ? 3 : 1;
        int n = playersFor (s, size);
        if (hasDrone (s)) n = std::max (n, std::min (3, kSections[s].chairs));   // one set of pipes: melody, drones, chords
        // player limit: scale the seated count when the limit is under the full orchestra
        int total = 0;
        for (int k = 0; k < kSeatedSections; ++k) if (secActive (k)) total += playersFor (k, size);
        const int lim = std::min (settings.playerLimit, kMaxChairs);
        if (total > lim) n = std::max (1, (int) std::floor (n * (float) lim / (float) total));
        return n;
    }
    // By hand, one harp or one accordion can play a whole chord: a chair for every note, though only as many players to a note as Size says
    int handsFor (int s) const { if (aud > world::SYMPHONIC && s == audSeat) return std::min (6, kSections[s].chairs); return byHand && s != SO && ! sec[s].nobody && world::chordal (sec[s].insA) ? std::min (kMaxVoices, kSections[s].chairs) : 0; }
    int capOf (int s) const { const int h = handsFor (s); return std::max (1, std::min (h > 0 ? h : kDivisiCap[s], sec[s].seated)); }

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
        v.vel = held[n.src].vel; v.role = n.role;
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
        for (auto& e : P.me) e.resume();
    }

    // reshuffle: the arrangement itself changed (size, mode, style...), so every section takes its new share
    // A section whose line has ended rests. But when you change chords with your fingers overlapping, half of those who played
    // the old chord would sit out the new one, and a note of it might be left to nobody. So a resting section softly takes the
    // part it would have had if nobody plays that note, or if the note belongs to a chord struck after its own last note
    void cover (const Arrangement& plan, bool legato)
    {
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s]; if (s == SO || s == ctrSec || ! S.resting || S.pluckMode || S.src == world::THROAT || hasDrone (s) || (legato && S.parkUntil > nowMs)) continue;
            bool playing = false; for (const auto& v : S.v) playing = playing || v.active(); if (playing) continue;
            bool joined = false;
            for (int j = 0; j < plan.count[s]; ++j)
            {
                const int src = plan.n[s][j].src; if (src < 0 || src >= kHeldMax || ! held[src].live() || held[src].takenOver) continue;
                const Held& h = held[src]; int together = 0; bool sounding = false;
                for (const auto& o : held) together += o.live() && ! o.takenOver && std::fabs (o.pressMs - h.pressMs) < 90.0 ? 1 : 0;
                for (int t = 0; t < kNumSections; ++t) if (t != SO && t != ctrSec) for (const auto& v : sec[t].v) sounding = sounding || (v.active() && v.src == src);
                if (sounding && ! (together >= 3 && h.order > S.restOrder)) continue;
                joined = newVoice (s, plan.n[s][j], ENTRY_JOIN, 0.0f, false) >= 0 || joined;
            }
            if (joined) S.resting = false;
        }
    }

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
        bool harmonized = false;
        if (! dir && ch (HARM) != harmony::H_OFF && k == 1)
        {
            int gen[5];
            const int n = harmony::harmonize (notes[0].midi, ch (HARM), keyNow(), harmPrevDeg, gen, notes[0].src >= 0 && notes[0].src < kHeldMax ? held[notes[0].src].order : 0u);
            for (int i = 0; i < n; ++i) notes[k++] = { gen[i], notes[0].src };
            sortNotes(); harmonized = n > 0;
        }
        chordMask = 0;
        for (int i = 0; i < k; ++i) chordMask |= 1u << harmony::pcOf (notes[i].midi);

        Arrangement arr, plan;
        ArrangeSettings as;
        as.mode = ch (MODE); as.style = ch (STYLE); as.voicing = ch (VOICING); as.dbl = pe[DOUBLE]; as.size = pe[SIZE];
        for (int s = 0; s < kNumSections; ++s) { as.seated[s] = sec[s].seated; as.early[s] = earlyFor (s); as.here[s] = s != SO && ! sec[s].nobody; as.chordal[s] = world::chordal (sec[s].insA); as.most[s] = handsFor (s); as.lo[s] = loOf (s); as.hi[s] = hiOf (s); }
        as.byHand = byHand;
        // the soloist takes one note, and the orchestra plays the rest of what you hold
        // (a low key held for the drones, and nothing above it: the soloist waits)
        bool onlyDrone = k == 1 && ch (DRONES) == 0 && notes[0].midi < 57; if (onlyDrone) { onlyDrone = false; for (int s = 0; s < kSeatedSections; ++s) onlyDrone = onlyDrone || (hasDrone (s) && sec[s].seated > 0); }
        ArrNote solo; const bool hasSolo = soloOn() && k > 0 && ! onlyDrone; int nk = k; ArrNote rest[kHeldMax + 8];
        if (hasSolo)
        {
            int pick = -1;
            if (ch (SOLOIST) == soloist::TOP) pick = k - 1;
            for (int i = 0; i < k; ++i) if (ch (SOLOIST) == soloist::NEWEST && ! (i < k - 1 && harmonized) && (pick < 0 || held[notes[i].src].order > held[notes[pick].src].order)) pick = i;
            if (harmonized) pick = k - 1;
            solo = notes[pick]; nk = 0;
            for (int i = 0; i < k; ++i) if (i != pick) rest[nk++] = notes[i];
        }
        const ArrNote* theirs = hasSolo ? rest : notes;
        if (dir)
        {   // arranger off: what you play is what sounds, each note by the sections whose zone covers it
            DirectSettings ds;
            ds.zones = ch (ZONES); ds.orch = ch (ORCH); ds.split = direct::splitNote (pe[SPLIT]);
            for (int s = 0; s < kNumSections; ++s) { ds.seated[s] = sec[s].seated; ds.most[s] = handsFor (s); }
            for (int s = 0; s < kSeatedSections && byHand; ++s)
            {
                ds.lo[s] = sec[s].lo; ds.hi[s] = sec[s].hi;
                if (sec[s].insA != world::SYMPHONIC) { ds.zone[s][0] = sec[s].lo; ds.zone[s][1] = sec[s].hi; }
            }
            ds.byHand = byHand;
            directArrange (theirs, nk, ds, arr);
        }
        else
        {
            arrange (theirs, nk, as, arr);
            plan = arr; if (! reshuffle) keepParts (arr);
        }
        arr.count[SO] = 0;
        if (hasSolo) if (const int m = fitRange (SO, solo.midi); m >= 0) { arr.count[SO] = 1; arr.n[SO][0] = { m, solo.src }; }
        if (! dir && k > 0 && ch (PEDAL) == 1)
        {
            if (pedalNote < 0) pedalNote = fitRange (notes[0].midi, loOf (CB), hiOf (CB));
            if (pedalNote >= 0 && seatOn (CB, as.size, as.style)) { arr.count[CB] = 1; arr.n[CB][0] = { pedalNote, notes[0].src }; }
        }
        if (k == 0) pedalNote = -1;

        for (int i = 0; i < k; ++i) SKT ("%8.1f  held %d%s\n", nowMs, notes[i].midi, held[notes[i].src].takenOver ? " (taken over)" : "");
        for (int s = 0; s < kNumSections; ++s) for (int j = 0; j < arr.count[s]; ++j) SKT ("%8.1f  plan %s %d\n", nowMs, kSections[s].id, arr.n[s][j].midi);
        // counter-line: its section plays one moving line instead of its share of the chord
        ctrSec = dir ? -1 : harmony::kCounterSection[std::clamp (ch (CTR), 0, harmony::kCounterSections - 1)];
        if (ctrSec >= 0 && ! seatOn (ctrSec, as.size, as.style)) ctrSec = -1;
        if (ctrSec >= 0 && k > 0)
        {
            ctrLine.step (counterStep(), chordMask, keyNow(), loOf (ctrSec), hiOf (ctrSec), pe[CTRMOVE]);
            ctrSrc = highestSrc;
            arr.count[ctrSec] = 1; arr.n[ctrSec][0] = { ctrLine.note, ctrSrc };
        }
        if (k == 0) ctrLine.reset();

        singers (arr, notes, k);
        if (! reshuffle) holdOn (arr, theirs, nk, dir);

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
        if (! dir && ! gesture && ! reshuffle) cover (plan, legato);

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

    // Singers and low horns keep to their range. Throat singers hold the lowest note as their drone while
    // the highest key picks which overtone they sing above it.
    void singers (Arrangement& arr, const ArrNote* notes, int k)
    {
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            const auto& d = world::def (S.dom);
            const int was = S.otHeld;
            S.otHeld = -1;
            if (S.src == world::THROAT && k > 0 && ch (OVERTONE) != overtone::OFF && secActive (s))
            {
                const bool wander = ch (OVERTONE) == overtone::WANDER;
                const Held& low = held[notes[0].src];
                if (k == 1 && ! wander && was >= 0 && low.order != S.otDrone && nowMs - low.pressMs > kFreshMs) { arr.count[s] = 0; S.otHeld = -1; continue; }   // only a melody key is left: they wait for a drone
                if (k >= 2 || wander)
                {
                    int m = notes[0].midi; while (m > 55) m -= 12; while (m < 41) m += 12;
                    arr.count[s] = 1; arr.n[s][0] = { m, notes[0].src };
                    S.otHeld = notes[k - 1].src; S.otDrone = low.order;
                    continue;
                }
            }
            if (hasDrone (s) && k > 0 && secActive (s))
            {   // the top note is the tune, the lowest one the drone, and what lies between goes to the regulators
                const int mode = ch (DRONES);
                auto fold = [] (int m, int lo, int hi) { while (m > hi) m -= 12; while (m < lo) m += 12; return m; };
                const bool low = mode == drone::LOW && notes[0].midi < 57;
                const int tunes = k - (low ? 1 : 0);
                int w = 0;
                if (tunes > 0) arr.n[s][w++] = { fold (notes[k - 1].midi, d.bottom, d.top), notes[k - 1].src, 1.0f, world::R_MELODY };
                if (low || (mode == drone::KEY && k > 0))
                {
                    const int root = low ? notes[0].midi : (tune.isActive() ? ch (TROOT) : keyNow().tonic);
                    arr.n[s][w++] = { world::droneNote (S.dom, root), notes[low ? 0 : k - 1].src, 1.0f, world::R_DRONE };
                }
                for (int i = k - 2; i >= (low ? 1 : 0) && w < 4; --i)
                {
                    const bool reg = S.src == world::PIPES;
                    const int m = reg ? fold (notes[i].midi, 50, 69) : fold (notes[i].midi, d.bottom, d.top);
                    bool dup = false; for (int q = 0; q < w; ++q) dup = dup || arr.n[s][q].midi == m;
                    if (! dup) arr.n[s][w++] = { m, notes[i].src, 1.0f, reg ? world::R_CHORD : world::R_MELODY };
                }
                arr.count[s] = w;
                continue;
            }
            if ((d.top < 127 || d.bottom > 0) && ! directOn())
            {
                int w = 0;
                for (int i = 0; i < arr.count[s]; ++i)
                {
                    ArrNote n = arr.n[s][i]; while (n.midi > d.top) n.midi -= 12;
                    while (n.midi < d.bottom && n.midi + 12 <= d.top) n.midi += 12;
                    bool dup = false; for (int q = 0; q < w; ++q) dup = dup || arr.n[s][q].midi == n.midi;
                    if (! dup) arr.n[s][w++] = n;
                }
                arr.count[s] = w;
            }
        }
    }
    void updateOvertones (float dt)
    {
        const int oct = (ch (OCTAVE) - 2) * 12;
        static const int natural[7] = { 6, 8, 9, 10, 12, 10, 9 };   // the overtones singers like
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            const Voice* V = nullptr;
            for (const auto& v : S.v) if (v.active()) { V = &v; break; }
            const bool on = S.src == world::THROAT && V != nullptr && S.otHeld >= 0;
            if (on)
            {
                int h = S.otHarm;
                if (ch (OVERTONE) == overtone::WANDER)
                {
                    if (nowMs >= S.otNext)
                    {
                        S.otStep = std::clamp (S.otStep + (rngOt.unit() < 0.5f ? -1 : 1) * (rngOt.unit() < 0.25f ? 2 : 1), 0, 4);
                        S.otNext = nowMs + (rngOt.unit() < 0.3f ? 320.0 : 700.0 + 1300.0 * rngOt.unit());
                    }
                    h = natural[S.otStep];
                }
                else if (const Held& key = held[S.otHeld]; key.live())
                    h = world::overtoneFor (midiToHz (tune.warp ((float) V->target), settings.a4), midiToHz (tune.warp ((float) (key.note + oct) + key.tune + key.bendS), settings.a4), S.otShift, S.otHarm == 0 || nowMs - S.otSeen > 1500.0);
                S.otSeen = nowMs;
                S.otHarm = h;
                const float t = (float) h;
                S.otFocus = S.otX < 0.02f ? t : S.otFocus + (t - S.otFocus) * (1.0f - std::exp (-dt / 28.0f));
            }
            S.otX += ((on ? 1.0f : 0.0f) - S.otX) * (1.0f - std::exp (-dt / 110.0f));
            if (! on && S.otX < 0.01f) { S.otX = 0.0f; S.otHarm = 0; }
        }
    }

    // A section changes its part only when it gets a note you just played (or one that legato
    // continues). Otherwise it keeps playing what it plays, minus notes that ended: taking a note away
    // or adding one elsewhere never shuffles the other sections around.
    bool freshFor (const ArrNote& n) const
    {
        const Held& h = held[n.src];
        return nowMs - h.pressMs <= kFreshMs || h.rejoinUntil >= nowMs;
    }
    // Bowed and blown lines move on to the next note; a plucked or struck string sounds for as long as its key is held
    bool movesOn (int s) const { return ! isPluck (s) || (guqin (s) && isPlucked (s)); }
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
                if (! h.live() || h.order != v.srcOrder || (h.takenOver && movesOn (s))) continue;
                keep[n++] = { v.resolved(), v.src, v.zoneG };
            }
            arr.count[s] = n;
            for (int i = 0; i < n; ++i) arr.n[s][i] = keep[i];
        }
    }

    // Notes added to a chord that is already there: whoever plays a held note goes on playing it, and the section takes the new note
    // as well. Where a section has no hands left, the new note goes to somebody who has; only if nobody has is a held one given up:
    // one that is heard elsewhere, then one that only the pedal holds, then the oldest.
    void holdOn (Arrangement& arr, const ArrNote* notes, int k, bool dir)
    {
        auto settled = [&] (int s, int src, uint32_t order) { const Held& h = held[src]; return h.live() && h.order == order && ! (h.takenOver && movesOn (s)) && nowMs - h.pressMs > kSettledMs && h.rejoinUntil < nowMs; };
        bool there = false, fresh = false;
        for (int i = 0; i < k; ++i) { const Held& h = held[notes[i].src]; if (h.takenOver) continue; fresh = fresh || freshFor (notes[i]); }
        for (int s = 0; s < kNumSections; ++s) for (const auto& v : sec[s].v) there = there || (v.active() && v.src >= 0 && v.src < kHeldMax && settled (s, v.src, v.srcOrder));
        if (! there || ! fresh) return;
        auto apart = [&] (int s) { return s == SO || s == ctrSec || sec[s].src == world::THROAT || hasDrone (s) || (s == CB && ! dir && ch (PEDAL) == 1); };   // these have a part of their own
        auto plays = [&] (int s, int src) { for (int j = 0; j < arr.count[s]; ++j) if (arr.n[s][j].src == src) return true; return false; };
        auto heardBeside = [&] (int s, int src) { for (int t = 0; t < kNumSections; ++t) if (t != s && t != ctrSec && plays (t, src)) return true; return false; };
        auto heardNow = [&] (int src) { for (int t = 0; t < kNumSections; ++t) if (t != ctrSec) for (const auto& v : sec[t].v) if (v.active() && v.src == src && v.srcOrder == held[src].order) return true; return false; };
        auto isNew = [&] (int src) { return nowMs - held[src].pressMs <= kFreshMs || held[src].rejoinUntil >= nowMs; };
        // somebody with a hand free, who can reach it and has the fewest notes already
        auto give = [&] (const ArrNote& note, int notTo)
        {
            int best = -1, bm = 0; float bc = 1.0e9f;
            for (int s = 0; s < kSeatedSections; ++s)
            {
                if (s == notTo || apart (s) || ! secActive (s) || arr.count[s] >= capOf (s) || plays (s, note.src) || (isPluck (s) && ! isNew (note.src))) continue;
                int m = note.midi; if (dir) { if (m < loOf (s) || m > hiOf (s)) continue; } else m = fitRange (m, loOf (s), hiOf (s));
                bool dup = m < 0; for (int j = 0; j < arr.count[s]; ++j) dup = dup || arr.n[s][j].midi == m; if (dup) continue;
                const float c = 6.0f * (float) arr.count[s] + 2.0f * (float) std::abs (m - note.midi) + 0.3f * std::fabs ((float) m - 0.5f * (float) (loOf (s) + hiOf (s)));
                if (c < bc) { bc = c; best = s; bm = m; }
            }
            if (best < 0) return false;
            arr.n[best][arr.count[best]++] = { bm, note.src, 1.0f }; return true;
        };
        for (int s = 0; s < kSeatedSections; ++s)
        {
            if (apart (s)) continue;
            const int cap = capOf (s);
            bool busy = false; for (const auto& v : sec[s].v) busy = busy || (v.active() && v.src >= 0 && v.src < kHeldMax && settled (s, v.src, v.srcOrder));
            for (int j = 0; j < arr.count[s] && busy;)
            {   // nobody starts doubling a held note now: it would grow louder
                const int src = arr.n[s][j].src; bool here = false; for (const auto& v : sec[s].v) here = here || (v.active() && v.src == src && v.srcOrder == held[src].order);
                if (here || isNew (src) || ! heardNow (src)) { ++j; continue; }
                for (int q = j; q + 1 < arr.count[s]; ++q) arr.n[s][q] = arr.n[s][q + 1];
                --arr.count[s];
            }
            ArrNote old[kVoiceRec]; int no = 0;
            for (const auto& v : sec[s].v)
                if (v.active() && no < kVoiceRec && v.src >= 0 && v.src < kHeldMax && settled (s, v.src, v.srcOrder) && ! plays (s, v.src)) old[no++] = { v.resolved(), v.src, v.zoneG };
            smallSort (old, no, [&] (const ArrNote& a, const ArrNote& b) { return held[a.src].on != held[b.src].on ? held[a.src].on : held[a.src].order > held[b.src].order; });
            for (int i = 0; i < no; ++i)
            {
                if (arr.count[s] < cap) { arr.n[s][arr.count[s]++] = old[i]; continue; }
                int out = -1;   // no hand free: a new one goes that somebody else has or can take
                for (int j = 0; j < arr.count[s] && out < 0; ++j) if (isNew (arr.n[s][j].src) && heardBeside (s, arr.n[s][j].src)) out = j;
                if (out < 0 && ! heardBeside (s, old[i].src) && held[old[i].src].on) for (int j = 0; j < arr.count[s] && out < 0; ++j) if (isNew (arr.n[s][j].src) && give (arr.n[s][j], s)) out = j;
                if (out >= 0) arr.n[s][out] = old[i];
            }
        }
        for (int i = 0; i < k; ++i)
        {   // nobody left on it: a new note always sounds, and one the soloist has let go of is taken over softly
            Held& h = held[notes[i].src]; if (h.takenOver || heardBeside (-1, notes[i].src)) continue;
            if (give (notes[i], -1)) { if (! isNew (notes[i].src)) h.rejoinUntil = nowMs + 1.0; continue; }
            if (! isNew (notes[i].src)) continue;
            int bs = -1, bj = -1; float bc = 1.0e9f;
            for (int s = 0; s < kSeatedSections; ++s)
            {
                if (apart (s) || ! secActive (s)) continue;
                const int m = dir ? (notes[i].midi >= loOf (s) && notes[i].midi <= hiOf (s) ? notes[i].midi : -1) : fitRange (notes[i].midi, loOf (s), hiOf (s)); if (m < 0) continue;
                for (int j = 0; j < arr.count[s]; ++j)
                {
                    const int o = arr.n[s][j].src; if (isNew (o)) continue;
                    const float c = (heardBeside (s, o) ? 0.0f : 100.0f) + (held[o].on ? 40.0f : 0.0f) + (float) std::abs (m - notes[i].midi) + 1.0e-3f * (float) held[o].order; if (c < bc) { bc = c; bs = s; bj = j; }
                }
            }
            if (bs >= 0) arr.n[bs][bj] = { dir ? notes[i].midi : fitRange (notes[i].midi, loOf (bs), hiOf (bs)), notes[i].src, 1.0f };
        }
    }

    // A step along the same string: the finger slides there and nothing is plucked, as long as there is something left to hear
    bool slidesOn (int s, const Voice& v, int to, const Held& h) const
    {
        const uint32_t who = hash32 (h.order * 193u + (uint32_t) s * 31u); const int from = v.resolved(), d = std::abs (to - from); const double old = nowMs - v.bornMs;
        return d >= 1 && d <= 5 && old > 90.0 && old < 1500.0 && techOf (s) != tech::S_HARMONICS && ! openString (to, who) && ! openString (from, hash32 (v.srcOrder * 193u + (uint32_t) s * 31u))
            && hashUnit (who + 12u) < (0.2f + 0.9f * p[IDIOM] + 0.5f * (p[DRAMA] - 0.5f)) * (d < 4 ? 1.0f : 0.55f) * (h.vel > 0.86f ? 0.4f : 1.0f) * (1.0f - 0.6f * smoothstep ((float) (old - 400.0) / 1000.0f));
    }

    // One section: keep what still plays, carry lines legato into new notes, end the rest, start new lines.
    void reconcile (int s, const Arrangement& arr, bool legato, double gap, bool gesture, float delay, int melodyMidi, int highestSrc)
    {
        auto& S = sec[s];
        const bool pluck = isPluck (s);
        const int m = arr.count[s];
        for (auto& v : S.v) if (v.walkFrom >= 0) { v.target = v.walkFrom; v.walkFrom = -1; }   // a passing note is only on the way
        ArrNote want[kMaxVoices];
        for (int i = 0; i < m; ++i) want[i] = arr.n[s][i];

        const bool dir = directOn();
        // a held note keeps its octave in this section when the arrangement around it changes
        for (int j = 0; j < m && ! dir; ++j)
            for (auto& v : S.v)
            {
                if (S.src == world::THROAT || hasDrone (s) || ! v.active() || v.src != want[j].src || v.srcOrder != held[want[j].src].order) continue;
                const int cur = v.resolved();
                if (cur == want[j].midi || (cur - want[j].midi) % 12 != 0 || cur < loOf (s) || cur > hiOf (s)) continue;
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
        for (int j = 0; j < m && hasDrone (s); ++j)   // the tune stays the tune and the drone the drone, even when one key asks for both
            for (int vi = 0; vi < kVoiceRec && ! used[j]; ++vi)
                if (const Voice& v = S.v[vi]; v.active() && ! kept[vi] && v.role == want[j].role && v.srcOrder == held[want[j].src].order && v.resolved() == want[j].midi)
                { used[j] = true; kept[vi] = true; }
        for (int j = 0; j < m && (S.src == world::THROAT || hasDrone (s)); ++j)   // the note becomes a drone (or stops being one): same key, another octave
            for (int vi = 0; vi < kVoiceRec && ! used[j]; ++vi)
                if (Voice& v = S.v[vi]; v.active() && ! kept[vi] && v.srcOrder == held[want[j].src].order)
                { v.target = want[j].midi; v.susTo = -1; v.lgKind = LG_LEGATO; used[j] = true; kept[vi] = true; }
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
        const bool slides = pluck && guqin (s) && isPlucked (s);   // (on a guqin the finger may go on along the string that still rings)
        if (legato && (! pluck || slides))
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
                    if (slides && ! slidesOn (s, v, want[j].midi, B)) continue;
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
            if (S.v[vi].active() && ! kept[vi]) { SKT ("%8.1f  %-3s line %d  ends %d (wants %d notes)\n", nowMs, kSections[s].id, vi, S.v[vi].target, m); if (! S.resting && ! ended) S.restOrder = 0; S.restOrder = std::max (S.restOrder, (uint32_t) S.v[vi].srcOrder); releaseVoice (s, vi); ended = true; }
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
            if (vi >= 0) { S.v[vi].zoneG = want[j].g; S.v[vi].handover = h.rejoinUntil >= nowMs; }   // (a note of the chord after all: it is back at once)
        }
        if (hasDrone (s))
            for (auto& v : S.v)
                for (int j = 0; j < m && v.active(); ++j) if (want[j].midi == v.target) { v.role = want[j].role; break; }
        for (auto& v : S.v)
            if (v.active())
            {   // a note that has been the tune for a while stays as clear when another one is added above it
                const bool was = v.top && v.topFor == v.srcOrder && v.src >= 0 && v.src < kHeldMax && held[v.src].order == v.srcOrder && nowMs - held[v.src].pressMs > kSettledMs;
                v.top = (v.src == highestSrc && melodyMidi >= 0 && ((v.target - melodyMidi) % 12) == 0) || was; v.topFor = v.srcOrder;
            }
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
        const int share = std::clamp (N / lines, 1, std::max (1, S.perLine));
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
                if (S.v[vi].active() && count[vi] < S.perLine && (t < 0 || count[vi] < count[t] || (count[vi] == count[t] && S.v[vi].target > S.v[t].target))) t = vi;
            if (t < 0) break;
            const bool newLine = S.v[t].born == sampleCount;
            place (j, t, newLine ? S.v[t].entry : ENTRY_JOIN);
        }
        // A note keeps the loudness it began with, however many players leave it for notes that are added later, and an added note
        // is as loud as those that are there. A chord struck together shares the players out as an orchestra does.
        int on[kVoiceRec] {}; float ref = 0.0f; lines = 0;
        for (int j = 0; j < N; ++j) if (lineOf[j] >= 0 && S.chairSlot[j] >= 0 && ! (slots[S.chairSlot[j]].pluck && slots[S.chairSlot[j]].soft)) ++on[lineOf[j]];
        const bool resized = S.fullOf != N; S.fullOf = N;
        for (const auto& v : S.v) if (v.active()) { ++lines; if (nowMs - v.bornMs > kSettledMs) ref = std::max (ref, v.full); }
        ref /= std::pow ((float) std::max (1, lines), 0.12f);   // (a little less, so that a big chord built up note by note doesn't grow without end)
        for (int vi = 0; vi < kVoiceRec; ++vi)
            if (auto& v = S.v[vi]; v.active()) 
            {
                v.full = resized ? (float) on[vi] : std::max ((float) on[vi], nowMs - v.bornMs > kSettledMs ? v.full : ref);
                v.keep = on[vi] > 0 ? std::sqrt (v.full / (float) on[vi]) : 1.0f;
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
    // What a player of the symphony holds. The woodwinds share their notes out by height: neighbours take different
    // instruments where several can play, so a line in unison is a mixture, and a chord a family.
    static int holds (int s, int chair, float note)
    {
        using namespace players;
        switch (s)
        {
            case VA: return VIOLA; case VC: return CELLO; case CB: return DBASS; case HN: return HORN; case TP: return TRUMPET;
            case LB: return note < 40.0f ? TUBA : TROMBONE;
            case WW:
            {
                static const int low[2] = { BASSOON, CLARINET }, mid[3] = { CLARINET, OBOE, FLUTE }, high[3] = { FLUTE, OBOE, CLARINET };
                return note < 49.5f ? BASSOON : note < 58.5f ? low[chair % 2] : note < 71.5f ? mid[chair % 3] : note < 87.5f ? high[chair % 3] : FLUTE;
            }
            default: return VIOLIN;
        }
    }
    // a line can walk out of an instrument's compass: the player then changes over, quickly
    void handOver (Slot& P, float dt)
    {
        if (P.sec == LB)
        {   // from the trombones down to the tuba, gradually
            const float x = smoothstep ((45.0f - P.pitch) / 8.0f); P.ins = x > 0.999f ? players::TUBA : players::TROMBONE; P.ins2 = x > 0.001f && x <= 0.999f ? players::TUBA : -1; P.insX = x; return;
        }
        if (P.sec != WW) return;
        if (P.ins2 < 0)
        {
            const auto& r = players::data::kRange[P.ins]; if (P.trTo >= (float) r[0] - 1.5f && P.trTo <= (float) r[1] + 2.5f) return;
            const int n = holds (WW, P.chair, P.trTo); if (n == P.ins) return;
            P.ins2 = n; P.insX = 0.0f;
        }
        P.insX += dt / 90.0f; if (P.insX >= 1.0f) { P.ins = P.ins2; P.ins2 = -1; P.insX = 0.0f; }
    }
    // who this player takes after when a note begins, moves or is held; nobody for singers and plucked strings
    const players::Model* modelOf (const Slot& P) const { const auto& S = sec[P.sec]; return S.dom == world::SYMPHONIC ? &players::model (P.insX > 0.5f && P.ins2 >= 0 ? P.ins2 : P.ins) : S.rel; }
    float placeOf (const Slot& P, const players::Model& M) const { const auto& S = sec[P.sec]; return S.dom == world::SYMPHONIC ? clamp01 ((P.trTo - M.grid.lo) / (M.grid.hi - M.grid.lo)) : world::placeOf (S.dom, P.trTo); }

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
        P.role = P.roleOld = V.role;
        P.pitch = P.trTo = P.trFrom = notePitch (V);
        P.detune = hashUnit (chairSeed + 2) * 2.0f - 1.0f;
        P.driftP.seed (P.seed + 3); P.driftA.seed (P.seed + 4); P.vibN.seed (P.seed + 5); P.rnd.seed (P.seed + 6); P.growlN.seed (P.seed + 7); P.raspN.seed (P.seed + 19); P.wanderN.seed (P.seed + 23);
        airs[idx].start (hash32 (P.seed + 81)); P.airG = P.airGT = P.airN = P.airNT = 0.0f;
        P.chorusPh[0] = hashUnit (P.seed + 26); P.chorusPh[1] = hashUnit (P.seed + 27);
        P.vibLean = 0.0f; P.vibPhase = hashUnit (P.seed + 8); P.tremPhase = hashUnit (P.seed + 9); P.trillPhase = 0.25 + 0.5 * hashUnit (P.seed + 14);
        P.vibRate = 1.0f + 0.07f * (hashUnit (chairSeed + 10) * 2.0f - 1.0f);
        P.variant = (int) (hashUnit (chairSeed + 40) * (float) world::kVariants); P.size = (hashUnit (chairSeed + 41) * 2.0f - 1.0f) * 2.2f; P.jitN.seed (P.seed + 42); P.singFast.seed (P.seed + 143); P.singSlow.seed (P.seed + 144);
        // two people were measured on every instrument: each chair is somewhere between them, or a little beyond; a soloist near the middle
        P.mix = s == SO ? 0.32f + 0.3f * hashUnit (chairSeed + 43) : clampf (1.16f * std::fmod (hashUnit ((uint32_t) (s * 31) + 0x43u) + 0.618f * (float) chair, 1.0f) - 0.08f, 0.0f, 1.0f);
        P.rebowJit = (hashUnit (chairSeed + 15) - 0.5f) * 0.04f;
        P.bowNext = 1500.0f + 4500.0f * hashUnit (P.seed + 11);
        for (int l = 0; l < kLfos; ++l) P.lfoOff[l] = hashUnit (chairSeed + (l < 3 ? 20u : 58u) + (uint32_t) l);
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
            const float lm = lifeMul() * (1.0f + 0.5f * orchAmt()) * (1.0f - 0.8f * synthManner (s));
            P.delayMs = (fresh ? V.delayMs : 0.0f) + hashUnit (P.seed + 12) * human * 45.0f * lm * (1.0f - 0.7f * playFast) + weight * lm * (lowness * 35.0f + chordF * 25.0f);
            // loose unison: every desk has its own idea of when the note begins
            P.delayMs += pe[HETERO] * 85.0f * hashUnit (hash32 (V.srcOrder * 7919u + (uint32_t) (s * 31 + chair / 3) * 104729u)) * (1.0f - 0.8f * playFast);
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
            oc[idx] = std::cos (ph); os[idx] = std::sin (ph); freeStart (idx);
        }
        P.ins = holds (s, chair, P.pitch); P.ins2 = -1; P.insX = 0.0f;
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

    // Players whose harmonics are out of place need an oscillator for each of them. A group of eight changes over while it sounds, and
    // back once it is silent: by then its harmonics have lost their places for good
    void freeStart (int idx)
    {
        const int g = group (idx), l = lane (idx); if (! freeG[g]) return;
        float s0 = 0.0f, s1 = os[idx], c0 = 1.0f, c1 = oc[idx]; const float two = 2.0f * oc[idx];
        for (int k = 0; k < kMaxPartials; ++k)
        {
            freeC[g][k][l] = c1; freeS[g][k][l] = s1; freeRC[g][k][l] = 1.0f; freeRS[g][k][l] = 0.0f;
            const float c2 = two * c1 - c0, s2 = two * s1 - s0; c0 = c1; c1 = c2; s0 = s1; s1 = s2;
        }
    }
    void freeGroup (int g)
    {
        if (freeG[g]) return;
        freeG[g] = true;
        for (int l = 0; l < kLanes; ++l)
        {
            const int i = g * kLanes + l; freeStart (i);
            float c0 = 1.0f, c1 = rc[i], s0 = 0.0f, s1 = rs[i]; const float two = 2.0f * rc[i];
            for (int k = 0; k < kMaxPartials; ++k) { freeRC[g][k][l] = c1; freeRS[g][k][l] = s1; const float c2 = two * c1 - c0, s2 = two * s1 - s0; c0 = c1; c1 = c2; s0 = s1; s1 = s2; }
        }
    }
    void freeTurns (int idx, const Slot& P, int K, float f0, float apart)
    {
        alignas (32) float a[kMaxPartials]; const int g = group (idx), l = lane (idx), n = std::max (K, laneUse[idx]);
        for (int k = 0; k < n; ++k) a[k] = P.bent ? P.ratio[std::min (k, std::max (0, P.specK - 1))] : (float) (k + 1);
        if (P.bent && n > P.specK) { float r[kMaxPartials]; synth::ratios (synth::stretchPower (pe[STRETCH]), n, r); for (int k = P.specK; k < n; ++k) a[k] = r[k]; }
        if (apart > 0.001f) synth::scatter (apart, nowMs, hash32 ((uint32_t) (P.sec * 31 + P.chair) + 0x5CA7u), n, a);
        const float w = kTwoPi * f0 / sr; for (int k = 0; k < n; ++k) a[k] = std::min (3.0f, a[k] * w);
        render::rotations (a, n, &freeRC[g][0][l], &freeRS[g][0][l]);
    }
    // A plucked seat only gets a wave beside its strings when it is asked for: by the section's own amount, or by sharing the note
    bool pluckedSynth (int s) const { return ch (SYNLAY) != synth::BLEND || pe[kSyIndex[s]] > 0.501f; }

    // the plucked string of a section, between two instruments while morphing
    pluck::Def pluckDef (int s) const
    {
        const auto& mx = sec[s].mix;
        pluck::Def d {}; float* o = &d.t60; float sum = 0.0f; std::fill (o, o + sizeof (pluck::Def) / sizeof (float), 0.0f);
        for (int i = 0; i < mx.n; ++i) if (world::plucked (mx.id[i])) sum += mx.w[i];
        if (sum <= 0.0f) return pluck::def (world::PIPA);
        for (int i = 0; i < mx.n; ++i)
            if (world::plucked (mx.id[i])) { const float* q = &pluck::def (mx.id[i]).t60; for (size_t k = 0; k < sizeof (pluck::Def) / sizeof (float); ++k) o[k] += q[k] * mx.w[i] / sum; }
        return d;
    }

    void releaseSlot (int idx, float overrideMs = -1.0f)
    {
        if (idx < 0) return;
        Slot& P = slots[idx];
        if (! P.active || P.released) return;
        SKT ("%8.1f  %-3s chair %d  release %.0f\n", nowMs, kSections[P.sec].id, P.chair, P.trTo);
        P.released = true; P.releaseMs = nowMs; P.envAtRelease = P.env; P.gainAtRelease = P.lastGain; P.catchMs = -1.0;
        if (! P.started) { P.active = false; return; }
        // expression was captured every block while the note was live (P.frozen), so the tail keeps it
        float src[kSrcRoom]; playerSources (P, src);
        float rel = conv::releaseMs (rt.value (RELEASE, p[RELEASE], src));
        const Voice& V = sec[P.sec].v[P.voice];
        const int hi = V.id == P.voiceId ? heldIndexOfOrder (V.srcOrder) : -1;
        const float lift = hi >= 0 ? held[hi].lift : (V.id == P.voiceId ? V.lift : 0.0f);
        if (mpeOn() && lift > 0.0f) rel *= 1.0f - 0.6f * clamp01 ((lift - 0.5f) * 2.0f);
        // a short note ends as a short stroke: spiccato, staccato
        const float heldMs = (float) (nowMs - P.onsetMs);
        P.shortness = pe[SHORTS] * clamp01 ((320.0f - heldMs) / 220.0f);
        const players::Model* const kin = sec[P.sec].dom == world::SYMPHONIC ? modelOf (P) : sec[P.sec].kin; const float natural = kin != nullptr ? 3.0f * lerpf (kin->end.ms[0], kin->end.ms[1], placeOf (P, *kin)) : 300.0f;
        if (kin != nullptr && ! P.pluck) rel *= std::pow (natural / 480.0f, 0.55f * std::min (1.0f, 665.0f / rel));   // around what this instrument does by itself; a long release stays what was asked for
        const bool bowed = sec[P.sec].fam == STRINGS && kin != nullptr;
        rel = lerpf (rel, bowed ? 2.6f * players::bouncedMs (f0Of (P)) : 0.5f * natural, P.shortness);
        if (sec[P.sec].hab.after > 0.0f && overrideMs <= 0.0f) rel = std::max (rel, sec[P.sec].hab.after * (0.85f + 0.3f * hashUnit (P.seed + 47)) * (0.7f + 0.6f * rt.value (RELEASE, p[RELEASE], src)));   // a blade or a glass sounds on
        if (P.pluck && ! isPlucked (P.sec)) rel = std::min (rel, P.legno ? 60.0f : 160.0f);
        if (sec[P.sec].wPl > 0.0f)
        {   // undamped strings ring on (guzheng, yatga); fretted ones stop with the finger
            const float ring = pluckDef (P.sec).ring;
            if (isPlucked (P.sec)) rel = std::max (rel * (0.35f + 4.5f * ring), 90.0f);
            strings[idx].damp (overrideMs > 0.0f ? overrideMs : lerpf (170.0f, 5200.0f, ring) * (0.5f + rel / 4000.0f));
        }
        if (sec[P.sec].fam == BRASS && sec[P.sec].techCur == tech::B_FALL && handX > 0.5f && overrideMs <= 0.0f && ! P.pluck && P.hand >= 0.0f) { P.fallHand = P.hand; rel = 170.0f + 1500.0f * P.hand; }   // short and small, or long and far
        P.droop = overrideMs <= 0.0f && world::def (sec[P.sec].dom).orn == world::O_KOREAN && nowMs - P.onsetMs > 450.0 && hashUnit (hash32 (P.noteKey + (uint32_t) P.sec * 11u)) < 0.8f * pe[IDIOM];
        if (P.role == world::R_DRONE || sec[P.sec].hab.steady > 0.5f) rel = std::min (rel, 130.0f);   // the bag is let go
        P.yelp = overrideMs <= 0.0f && sec[P.sec].own == world::BALKAN && nowMs - P.onsetMs > 700.0 && hashUnit (hash32 (P.noteKey + (uint32_t) P.sec * 7u)) < 1.2f * pe[IDIOM];
        if (P.yelp) rel = std::min (rel, 170.0f + 60.0f * hashUnit (P.seed + 67));
        if (overrideMs > 0.0f) rel = std::min (rel, overrideMs);
        P.relMs = std::max (rel, 8.0f);
        // legato: the sound leans on for a moment, so a note played within the gap connects smoothly
        P.relHold = overrideMs <= 0.0f && legatoOn() && ! P.pluck ? std::min (gapMs() * 0.6f, 80.0f) * (1.0f - P.shortness) : 0.0f;
        for (auto& e : P.me) e.release();
    }

    void pullExpression (Voice& v, bool snapNow)
    {
        if (v.src < 0 || v.src >= kHeldMax) return;
        const Held& h = held[v.src];
        if (h.order != v.srcOrder || ! h.live()) return;
        v.bend = h.bendS; v.press = h.pressS; v.slide = h.slideS; v.hasPress = h.hasPress; v.hasSlide = h.hasSlide;
        v.lift = h.on ? 0.0f : h.lift; v.moved = clampf (2.0f * (h.slideS - h.slideFrom), -1.0f, 1.0f); v.shake = h.shake; v.turn = h.turn;
        if (snapNow) v.pressSlow = h.pressS;
    }

    // per-player modulation sources
    void playerSources (const Slot& P, float* s) const
    {
        std::memcpy (s, srcP, sizeof (float) * NUM_SRC);
        if (! rt.any) return;
        const Voice& V = sec[P.sec].v[P.voice];
        const bool live = ! P.released && V.id == P.voiceId;
        for (int l = 0; l < kLfos; ++l)
        {
            if (! rt.uses (kLfoSrc[l])) continue;
            const float fadeMs = pe[kLfoBase[l] + 4] * 5000.0f;
            float v = pe[LSMOOTH0 + l] > 0.002f ? P.lfoSm[l] : lfoRaw (P, l);
            if (fadeMs > 1.0f) v *= clamp01 ((float) (nowMs - P.onsetMs) / fadeMs);
            s[kLfoSrc[l]] = v;
        }
        for (int e = 0; e < kEnvs; ++e) s[kEnvSrc[e]] = P.me[e].level;
        if (pe[STEP_SPREAD] > 0.002f && rt.uses (SRC_STEPS)) s[SRC_STEPS] = stepAtPhase (stepPhase - 0.5 * stepCount() * pe[STEP_SPREAD] * chairPlace (P));
        s[SRC_DICE] = P.dice; s[SRC_TURNS] = P.turn; s[SRC_PLACE] = P.place; s[SRC_CHAIR] = chairPlace (P);
        s[SRC_RANDOM] = lerpf (srcG[SRC_RANDOM], P.rndValue, pe[RND_SPREAD]);
        s[SRC_VELOCITY] = P.velocity;
        s[SRC_KEY] = clampf ((P.trTo - 60.0f) / 36.0f, -1.0f, 1.0f);
        if (live)
        {
            s[SRC_LIFT] = V.lift;
            if (V.hasPress) s[SRC_PRESSURE] = V.press;
            if (V.hasSlide) { s[SRC_SLIDE] = V.slide; s[SRC_MOVED] = V.moved; }
            if (mpeOn()) { s[SRC_BEND] = clampf (V.bend / (float) mpeBendLive, -1.0f, 1.0f); s[SRC_LEAN] = clampf (V.bend * 0.5f, -1.0f, 1.0f); s[SRC_SHAKE] = std::max (V.shake, chShake); }
        }
        else
        {
            s[SRC_LIFT] = P.frozen[3];
            if (P.frozen[5] > 0.5f) s[SRC_PRESSURE] = P.frozen[1];
            if (P.frozen[6] > 0.5f) { s[SRC_SLIDE] = P.frozen[2]; s[SRC_MOVED] = P.frozen[7]; }
            if (mpeOn()) { s[SRC_BEND] = P.frozen[9]; s[SRC_LEAN] = clampf (P.frozen[0] * 0.5f, -1.0f, 1.0f); s[SRC_SHAKE] = P.frozen[8]; }
        }
        rt.prepare (s);
    }
    // a wave as one player hears it, before its corners are rounded; and for everybody
    float lfoWave (int l, double ph, uint32_t seed) const { const int sh = ch (kLfoBase[l]); return sh == 6 ? drawnLfo[l].at ((float) (ph - std::floor (ph))) : lfoShape (sh, ph, seed); }
    float lfoRaw (const Slot& P, int l) const
    {
        const int base = kLfoBase[l], mode = ch (base + 5); const float spread = pe[base + 3];
        double ph = lfoPhase[l] + spread * P.lfoOff[l];
        if (mode != 0) ph -= P.lfoRetrig[l];
        if (mode == 2) ph = std::clamp (ph, 0.0, 0.99999);   // one turn, and it stays where it ends
        return lfoWave (l, ph + pe[LPHASE0 + l], 0x1F0u + (uint32_t) l * 77u + (spread > 0.0f ? (uint32_t) (P.lfoOff[l] * 1000.0f) : 0u));
    }
    float lfoRound (int l, float dt) const
    {   // how much of the way to its value the rounded wave goes in this block
        const double beats = syncBeats (ch (kLfoBase[l] + 2)); const float T = beats > 0.0 ? (float) (beats * 60000.0 / std::max (20.0, bpm)) : 1000.0f / conv::lfoHz (mv (kLfoBase[l] + 1));
        const float r = pe[LSMOOTH0 + l]; return 1.0f - std::exp (-dt / std::max (0.5f, 0.3f * r * r * T));
    }
    float mv (int i) const { return rt.value (i, p[i], srcG); }   // a modulator's own control, moved by another modulator
    static float turnAt (int k, int n) { return n < 2 ? 0.0f : -1.0f + 2.0f * (float) (((k % n) + n) % n) / (float) (n - 1); }
    int turnCount() const { static const int n[5] = { 2, 3, 4, 6, 8 }; return n[std::clamp (ch (TURNS), 0, 4)]; }
    int stepCount() const { return ch (STEP_LEN) + 2; }
    float stepAt (int64_t i) const { const int n = stepCount(); return p[STEP0 + (int) (((i % n) + n) % n)] * 2.0f - 1.0f; }
    float stepAtPhase (double ph) const
    {
        const double f = std::floor (ph); const float ms = (float) (stepBeats (ch (STEP_RATE)) * 60000.0 / std::max (20.0, bpm)), tau = 0.5f + mv (STEP_GLIDE) * ms * 0.5f, to = stepAt ((int64_t) f);
        return to + (stepAt ((int64_t) f - 1) - to) * std::exp (-(float) (ph - f) * ms / tau);
    }
    float chairPlace (const Slot& P) const { const int n = sec[P.sec].seated; return n < 2 ? 0.0f : std::min (1.0f, (float) P.chair / (float) (n - 1)); }
    // what follows a player from note to note, once in every control block
    void playerSteps (Slot& P, const Voice& V, bool live, float dt)
    {
        const float a = P.fresh ? 1.0f : 1.0f - std::exp (-dt / 25.0f);
        for (int l = 0; l < kLfos; ++l) if (pe[LSMOOTH0 + l] > 0.002f && rt.uses (kLfoSrc[l])) { const float v = lfoRaw (P, l); P.lfoSm[l] = P.fresh ? v : P.lfoSm[l] + (v - P.lfoSm[l]) * lfoRound (l, dt); }
        if (live)
        {
            const float all = hashUnit (hash32 (V.srcOrder * 7001u + 0xD1CEu)), own = hashUnit (hash32 (V.srcOrder * 7001u + (uint32_t) (P.sec * 31 + P.chair) * 911u + 0xD1Cu));
            P.dice += (2.0f * lerpf (all, own, pe[DICE_SPREAD]) - 1.0f - P.dice) * a; P.turn += (turnAt (V.turn, turnCount()) - P.turn) * a;
            const float w = placeHi - placeLo; P.place += ((w < 0.5f ? 0.0f : clampf (2.0f * ((float) V.sounding() - placeLo) / w - 1.0f, -1.0f, 1.0f)) - P.place) * (P.fresh ? 1.0f : 1.0f - std::exp (-dt / 90.0f));
        }
        P.fresh = false;
    }

    // ------------------------------------------------------------ legato transitions
    // How a player gets from one note to the next, the way its family does it:
    //  strings: small steps are a finger (quick, clean); bigger ones are a shift with an audible
    //           slide that lightens the bow on the way; the section doesn't shift as one.
    //  winds:   a slur: the fingers move and the pitch jumps, with a short dip in the air.
    //  brass:   a lip slur: quick, a dip as the lips move between partials, a touch of overshoot
    //           going up; trombones glide on the slide when Drama is high, horns smear.
    // Where a real player's slurs were measured (Players.h), those decide: the tone dips, the pitch jumps at the bottom,
    // the tone comes back. Drama turns the jump into a slide.
    static bool noFrets (int src) { return src == world::SAW || src == world::THEREMIN; }   // nothing to hold on to: every slur is a slide
    void startSlur (Slot& P, int s, const Voice& V, const players::Model& M, float d, float jit, float jit2)
    {
        const auto& S = sec[s]; const Habits& H = S.hab; const auto& L = M.slur; const bool up = P.trTo > P.trFrom, leap = d > 2.5f, symph = S.dom == world::SYMPHONIC;
        float D = pe[DRAMA], T = conv::glideMs (pe[GLIDE]);
        if (V.lgKind == LG_LINE) { D *= 0.7f; T *= 0.7f; }
        if (V.lgKind == LG_SUSPEND) D *= 0.7f;
        const float pace = std::sqrt (clampf (T / 104.0f, 0.3f, 4.0f)) * (1.0f - 0.45f * playFast), velF = 1.25f - 0.5f * V.vel;
        // the slide: strings when asked for expression, a trombone within its slide's reach, a horn smearing upwards, and whoever slides by habit
        float slide = 0.0f, slideMs = 0.0f;
        const bool strings = S.fam == STRINGS;
        if (strings)
        {
            slide = leap ? smoothstep ((D - 0.3f) / 0.45f) : 0.8f * smoothstep ((D - 0.6f) / 0.35f);
            slideMs = T * (0.55f + 0.45f * std::sqrt (d / 7.0f)) * (0.45f + 1.1f * D) * velF;
        }
        else if (P.ins == players::TROMBONE && ((symph && s == LB) || S.src == world::SOLO_TROMBONE) && d <= 7.5f) { slide = smoothstep ((D - 0.55f) / 0.2f); slideMs = T * (0.7f + 1.6f * std::max (0.0f, D - 0.55f)) * (0.5f + 0.5f * std::sqrt (d / 7.0f)) * velF; }
        else if (((symph && s == HN) || S.src == world::SOLO_HORN) && up && d >= 5.0f) { slide = 0.7f * smoothstep ((D - 0.5f) / 0.3f); slideMs = 70.0f + 6.0f * d; }
        else if (D > 0.6f && d > 4.0f) { slide = 0.6f * smoothstep ((D - 0.6f) / 0.35f); slideMs = 30.0f + (D - 0.6f) * 150.0f; }
        if (! symph)
        {   // the finger slides on the string, the lip bends the reed: often, but not on every note, and the whole section agrees on when
            const uint32_t nk = hash32 (V.srcOrder * 193u + (uint32_t) s * 31u); const float often = noFrets (sec[s].src) ? 1.0f : clamp01 ((H.glide - 1.0f) * 2.2f) * (0.15f + 0.75f * pe[IDIOM]) * (1.0f - 0.7f * playFast) * (huqin (s) ? (d < 2.5f ? 0.8f : 1.3f) : 1.0f);
            if (d <= 12.5f && hashUnit (nk) < often) { slide = std::max (slide, 0.94f); slideMs = std::max (slideMs, huqin (s) ? huSlide (d, up, T, D, hashUnit (nk + 1)) * velF : (45.0f + 0.95f * T) * (0.5f + 0.5f * std::sqrt (d / 7.0f)) * (0.6f + 0.6f * D) * H.glide * velF * (0.75f + 0.6f * hashUnit (nk + 1))); }
        }
        if (H.glide < 0.15f) slide = 0.0f;   // (keys and tapes can't)
        slideMs *= 0.85f + 0.3f * jit2;
        const float show = std::min (1.35f, 0.35f + 1.57f * D) * (1.0f - 0.68f * slide) * (V.lgKind == LG_LINE ? 0.75f : 1.0f) * (1.0f - 0.35f * playFast) * (0.8f + 0.4f * jit);
        const float dip = L.dip[leap ? 1 : 0][up ? 0 : 1] * (leap ? 0.8f + 0.2f * std::min (1.6f, d / 6.0f) : 1.0f) * (1.0f - 0.9f * std::min (1.0f, H.steady));
        const float jump = std::max (6.0f, L.glide[leap ? 1 : 0] * pace);
        P.trSlur = true; P.trBase = P.trNow; P.trBaseH = P.trNowH;
        P.trDur = lerpf (jump, std::max (jump, slideMs), slide);
        P.trMid = clampf (L.fall * 0.72f * pace, 7.0f, 45.0f); P.trAt = std::max (0.0f, P.trMid - 0.5f * jump) * (1.0f - 0.7f * slide);
        if (slide > 0.0f) P.trMid = lerpf (P.trMid, P.trAt + 0.6f * P.trDur, slide);
        P.trDip = dip * show; P.trHigh = (dip * 0.0f + L.high) * show * (0.7f + 0.5f * jit2);
        P.trRise = std::max (6.0f, L.rise * pace); P.trHighRise = std::max (8.0f, L.highRise * pace);
        P.trCurve = slide > 0.3f ? C_SMOOTHER : C_SMOOTH;
        if (! strings && s != WW && up && L.high > 4.0f) P.trOver = 0.12f * D * std::min (1.0f, d / 5.0f);
        // a section never moves as one: that is what softens the dips of the single players
        float delay = S.seated > 2 ? jit * (strings ? 8.0f + 26.0f * std::max (0.3f, D) : 14.0f) * (1.0f - 0.6f * playFast) : jit * 3.0f;
        delay += pe[HETERO] * 120.0f * hashUnit (hash32 (V.srcOrder * 7919u + (uint32_t) (s * 31 + P.chair / 3) * 104729u)) * (1.0f - 0.8f * playFast);
        P.trStart = nowMs + delay;
    }
    void startTransition (Slot& P, int s, float to, const Voice& V)
    {
        const float from = P.pitch, d = std::fabs (to - from);
        P.trFrom = from; P.trTo = to; P.trOver = 0.0f; ++P.trCount;
        if (d < 1.0e-3f) { P.trOn = false; P.pitch = to; return; }
        P.trOn = true;
        const int fam = sec[s].fam;
        const Habits& H = sec[s].hab;
        const float jit = hashUnit (P.seed * 7u + P.trCount * 131u);
        const float jit2 = hashUnit (P.seed * 13u + P.trCount * 71u);
        const float velF = 1.25f - 0.5f * V.vel;
        P.trSlur = false;
        if (const auto* M = modelOf (P); M != nullptr && V.lgKind != LG_FAST && P.role == world::R_MELODY && ! P.pluck)
        {
            startSlur (P, s, V, *M, d, jit, jit2);
            SKT ("%8.1f  %-3s chair %d  move   %.0f -> %.0f  (%.0f ms, dip %.1f dB)\n", nowMs, kSections[s].id, P.chair, from, to, P.trDur, P.trDip);
            return;
        }
        if (guqin (s) && P.pluck)
        {   // the finger slides on (slidesOn), or an arpeggio plucks the next note
            const float r = hashUnit (hash32 (V.srcOrder * 193u + (uint32_t) s * 31u) + 11u); P.onString = V.lgKind != LG_FAST && isPlucked (s);
            P.trStart = nowMs; P.trDur = P.onString ? (105.0f + 28.0f * d + 260.0f * r * r * r) * (0.5f + 0.5f * std::min (2.0f, conv::glideMs (pe[GLIDE]) / 104.0f)) * (1.0f - 0.45f * playFast) : 4.0f; P.trDip = P.trDark = 0.0f; P.trDipDur = 4.0f; P.trCurve = C_SMOOTHER;
            return;
        }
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
        if (sec[s].dom != world::SYMPHONIC && V.lgKind != LG_FAST)
        {   // the finger slides on the string (huqin, horsehead fiddle), the lip bends the reed, the voice glides:
            // often, but not on every note, and the whole section agrees on when
            const uint32_t nk = hash32 (V.srcOrder * 193u + (uint32_t) s * 31u);
            const float often = noFrets (sec[s].src) ? 1.0f : clamp01 ((H.glide - 1.0f) * 2.2f) * (0.15f + 0.75f * pe[IDIOM]) * (1.0f - 0.7f * playFast) * (huqin (s) ? (d < 2.5f ? 0.8f : 1.3f) : 1.0f);
            if (d <= 12.5f && hashUnit (nk) < often)
            {
                const float full = huqin (s) ? huSlide (d, to > from, T, D, hashUnit (nk + 1)) * velF : (45.0f + 0.95f * T) * (0.5f + 0.5f * std::sqrt (d / 7.0f)) * (0.6f + 0.6f * D) * H.glide * velF * (0.75f + 0.6f * hashUnit (nk + 1));
                dur = std::max (dur, full * (0.88f + 0.24f * jit2)); curve = C_SMOOTHER; dip = std::min (dip, 0.12f); dark = 0.08f; dipDur = dur;
            }
            else if (fam != STRINGS) { dur = std::max (4.0f, dur * std::min (1.0f, H.glide)); }
            if (H.glide < 0.15f) { dur = 4.0f; curve = C_SMOOTH; dip = std::min (dip, 0.12f); dark = 0.0f; dipDur = 14.0f; delay = 0.0f; }   // a key goes down and another comes up
        }
        // loose unison: the desks move at different moments
        if (V.lgKind != LG_FAST) delay += pe[HETERO] * 120.0f * hashUnit (hash32 (V.srcOrder * 7919u + (uint32_t) (s * 31 + P.chair / 3) * 104729u)) * (1.0f - 0.8f * playFast);
        SKT ("%8.1f  %-3s chair %d  move   %.0f -> %.0f  (%.0f ms)\n", nowMs, kSections[s].id, P.chair, from, to, dur);
        P.trStart = nowMs + delay; P.trDur = std::max (dur, 4.0f); P.trDip = dip; P.trDark = dark;
        P.trDipDur = std::max (dipDur, 4.0f); P.trCurve = curve;
    }

    // ------------------------------------------------------------ control block
    // One instrument by itself, played plainly: everything that belongs to the orchestra or to the preset's effects steps aside
    void alone()
    {
        for (int s = 0; s < kSeatedSections; ++s) { p[kInIndex[s]] = (float) ((s == audSeat ? aud : (int) world::NOBODY) + 1); p[kImIndex[s]] = 0.0f; }
        const auto& defs = paramDefs(); const int s = audSeat;
        for (int i : { kTechIndex[s], kTamtIndex[s], kTposIndex[s], kMuteIndex[s], kLevelIndex[s], kFigIndex[s], kCmIndex[s], kLnIndex[s], kLmIndex[s], kSyIndex[s], (int) ARRANGER, (int) ORCH, (int) SOLOIST, (int) WMORPH, (int) CHARACTER, (int) HARM, (int) CTR, (int) PEDAL, (int) OPENBY, (int) LAYERS })
            if (i >= 0) p[i] = defs[(size_t) i].def;
        p[ARRANGER] = (float) direct::OFF; p[SIZE] = aud == world::SYMPHONIC ? 0.7f : 0.1f; p[LAYERS] = 0.0f;
    }

    void tickEnv (ModEnv& m, int e, float dt) const { const auto& t = envSet[e]; m.tick (t.a, t.d, t.s, t.r, dt, t.wait, t.bend, t.loop); }
    // how much a finger shakes: what its glide does quickly, around where it rests. Half a semitone each way is all of it
    static void shakeOf (float bend, float& avg, float& shake, float dt)
    {
        avg += (bend - avg) * (1.0f - std::exp (-dt / 140.0f));
        const float x = std::min (1.0f, 2.2f * std::fabs (bend - avg)); shake += (x - shake) * (1.0f - std::exp (-dt / (x > shake ? 70.0f : 320.0f))); if (shake < 1.0e-5f) shake = 0.0f;
    }
    static constexpr float kLoudFrom = 52.0f, kLoudSpan = 40.0f;   // decibels: a soft solo is near the bottom, a loud tutti at the top
    // the hand as a whole, how many notes it holds, how fast it plays, and how loud the orchestra answers
    void handSources (float dt)
    {
        shakeOf (chBendS, chLeanAvg, chShake, dt);
        float press = 0.0f; int n = 0; const Held* last = nullptr;
        for (const auto& h : held) if (h.live()) { if (! h.takenOver) ++n; if (h.hasPress) press = std::max (press, h.pressS); if (last == nullptr || h.order > last->order) last = &h; }
        pressG += (press - pressG) * (1.0f - std::exp (-dt / (press > pressG ? 8.0f : 120.0f))); if (pressG < 1.0e-5f) pressG = 0.0f;
        restMs = n > 0 ? 0.0f : std::min (60000.0f, restMs + dt);
        const float a = 1.0f - std::exp (-dt / 20.0f);
        if (last != nullptr) { bendG += (last->bendS - bendG) * a; slideG += ((last->hasSlide ? last->slideS : chSlideS) - slideG) * a; moveG += ((last->hasSlide ? clampf (2.0f * (last->slideS - last->slideFrom), -1.0f, 1.0f) : 0.0f) - moveG) * a; shakeG += (last->shake - shakeG) * a; }
        else shakeG *= std::exp (-dt / 300.0f);
        if (n > 0) notesS += (std::min (1.0f, (float) (n - 1) / 7.0f) - notesS) * (1.0f - std::exp (-dt / 60.0f));
        paceS += (playFast - paceS) * (1.0f - std::exp (-dt / 120.0f)); if (paceS < 1.0e-5f) paceS = 0.0f;
        loudS += (loudNow - loudS) * (1.0f - std::exp (-dt / std::max (1.0f, 0.4f * conv::envMs (mv (loudNow > loudS ? LOUD_RISE : LOUD_FALL))))); if (loudS < 1.0e-5f) loudS = 0.0f;
        // the lowest and the highest note anybody plays
        float lo = 1.0e9f, hi = -1.0e9f; for (int s = 0; s < kNumSections; ++s) for (const auto& v : sec[s].v) if (v.active()) { lo = std::min (lo, (float) v.sounding()); hi = std::max (hi, (float) v.sounding()); }
        if (hi >= lo) { placeLo = lo; placeHi = hi; }
    }

    void controlUpdate (int n)
    {
        const float dt = 1000.0f * n / sr;   // ms
        const float dts = dt * 0.001f;
        const float a = 1.0f - std::exp (-dt / 3.0f), a8 = 1.0f - std::exp (-dt / 8.0f), a20 = 1.0f - std::exp (-dt / 20.0f);

        // preset morph: every parameter glides from its own value towards the other A/B slot
        if (look > 0) takeTurns();
        const float* host = look > 0 && pSeenOk ? pNow : pHost;
        const float morph = clamp01 (host[MORPH]);
        if (morphT.valid && morph > 0.001f)
        {
            const auto& defs = paramDefs();
            for (int i = 0; i < NUM_PARAMS; ++i)
            {
                if (i == MORPH || i == VOLUME) { p[i] = host[i]; continue; }
                p[i] = defs[(size_t) i].isChoice ? (morph < 0.5f ? host[i] : morphT.v[i]) : lerpf (host[i], morphT.v[i], morph);
            }
        }
        else std::memcpy (p, host, sizeof (p));
        if (aud >= 0) alone();

        // controllers
        wheelS += (wheel - wheelS) * a20; exprS += (expr - exprS) * a20; breathS += (breathCC - breathS) * a20;
        chPressS += (chPress - chPressS) * a8; chSlideS += (chSlide - chSlideS) * a8; chBendS += (chBend - chBendS) * a;
        for (auto& h : held)
        {
            if (! h.live()) continue;
            h.bendS += (h.bend - h.bendS) * a; h.pressS += (h.press - h.pressS) * a8; h.slideS += (h.slide - h.slideS) * a8;
            shakeOf (h.bendS, h.bendAvg, h.shake, dt);
        }
        // dynamics follow the last thing touched: the Dynamics control or the chosen controller
        if (std::fabs (p[DYN] - lastDynParam) > 1.0e-4f) { lastDynParam = p[DYN]; dynTarget = p[DYN]; }
        dynLive += (dynTarget - dynLive) * (1.0f - std::exp (-dt / 15.0f));
        if (nowMs - lastOnsetMs > 600.0) playFast *= std::exp (-dt / 400.0f);
        { const float k = std::exp (-dt / 25000.0f); for (float& w : pcW) w *= k; }

        // modulators and clocks
        freeBeats += bpm / 60.0 * dts;
        for (int l = 0; l < kLfos; ++l)
        {
            const int base = kLfoBase[l];
            const double beats = syncBeats (ch (base + 2));
            if (beats > 0.0)
            {
                if (playing) lfoPhase[l] = ppq / beats;
                else lfoPhase[l] += bpm / 60.0 / beats * dts;
            }
            else lfoPhase[l] += conv::lfoHz (mv (base + 1)) * dts;
            if (lfoPhase[l] > 1.0e6) lfoPhase[l] -= 1.0e6;
        }
        {
            const float hz = conv::randHz (mv (RND_RATE));
            const float sm = rndG.tick (hz * dts);
            rndVal = lerpf (rndG.p1, sm, mv (RND_SMOOTH));
        }
        {
            const double sb = stepBeats (ch (STEP_RATE));
            if (playing) stepPhase = ppq / sb; else stepPhase += bpm / 60.0 / sb * dts;
            const float target = stepAt ((int64_t) std::floor (stepPhase));
            const float stepMs = (float) (sb * 60000.0 / std::max (20.0, bpm));
            const float tau = 0.5f + mv (STEP_GLIDE) * stepMs * 0.5f;
            stepVal += (target - stepVal) * (1.0f - std::exp (-dt / tau));
        }
        for (int e = 0; e < kEnvs; ++e)
        {
            const int b = kEnvBase[e]; auto& t = envSet[e]; const float w = mv (EBEND0 + e);
            t = { conv::envMs (mv (b)), conv::envMs (mv (b + 1)), mv (b + 2), conv::envMs (mv (b + 3)), conv::waitMs (mv (EWAIT0 + e)), std::fabs (w - 0.5f) < 0.004f ? 0.0f : 2.0f * w - 1.0f, ch (ELOOP0 + e) == 1 };
            tickEnv (envG[e], e, dt);
        }
        randHzBlock = conv::randHz (mv (RND_RATE));
        handSources (dt);

        for (int l = 0; l < kLfos; ++l)
        {
            const int mode = ch (kLfoBase[l] + 5); double ph = lfoPhase[l]; if (mode != 0) ph -= lfoFrom[l]; if (mode == 2) ph = std::clamp (ph, 0.0, 0.99999);
            const float v = lfoWave (l, ph + p[LPHASE0 + l], 0x1F0u + (uint32_t) l * 77u);
            lfoSm[l] = pe[LSMOOTH0 + l] > 0.002f ? lfoSm[l] + (v - lfoSm[l]) * lfoRound (l, dt) : v; srcG[kLfoSrc[l]] = lfoSm[l];
        }
        for (int e = 0; e < kEnvs; ++e) srcG[kEnvSrc[e]] = envG[e].level;
        srcG[SRC_RANDOM] = rndVal; srcG[SRC_STEPS] = stepVal;
        srcG[SRC_VELOCITY] = lastVel; srcG[SRC_LIFT] = lastLift; srcG[SRC_KEY] = clampf ((lastKey - 60.0f) / 36.0f, -1.0f, 1.0f);
        srcG[SRC_MODWHEEL] = wheelS; srcG[SRC_PRESSURE] = chPressS;
        srcG[SRC_BEND] = clampf (chBendS / (float) std::max (1, mpeOn() ? masterBendRange : settings.pbRange), -1.0f, 1.0f);
        srcG[SRC_SLIDE] = chSlideS; srcG[SRC_EXPRESSION] = exprS; srcG[SRC_BREATHCC] = breathS;
        for (int i = 0; i < kMacros; ++i) { macroS[i] += (mv (MACRO1 + i) - macroS[i]) * a20; if (std::fabs (macroS[i]) < 1.0e-5f) macroS[i] = 0.0f; srcG[SRC_MACRO1 + i] = macroS[i]; }
        srcG[SRC_DICE] = 2.0f * hashUnit (hash32 (newestOrder * 7001u + 0xD1CEu)) - 1.0f; srcG[SRC_TURNS] = turnAt (std::max (0, turnN2), turnCount());
        srcG[SRC_MOVED] = 0.0f; srcG[SRC_LEAN] = clampf (chBendS * 0.5f, -1.0f, 1.0f); srcG[SRC_SHAKE] = chShake;
        srcG[SRC_NOTES] = notesS; srcG[SRC_PACE] = paceS; srcG[SRC_CHAIR] = 0.0f; srcG[SRC_PLACE] = 0.0f; srcG[SRC_LOUD] = loudS;
        std::memcpy (srcP, srcG, sizeof srcP);
        // what everybody shares follows the hand as a whole: the key pressed hardest, and where the newest finger is
        srcG[SRC_PRESSURE] = std::max (chPressS, pressG);
        if (mpeOn()) { srcG[SRC_BEND] = clampf (srcG[SRC_BEND] + bendG / (float) mpeBendLive, -1.0f, 1.0f); srcG[SRC_LEAN] = clampf (srcG[SRC_LEAN] + 0.5f * bendG, -1.0f, 1.0f); srcG[SRC_SHAKE] = std::max (chShake, shakeG); srcG[SRC_SLIDE] = slideG; srcG[SRC_MOVED] = moveG; }
        rt.prepare (srcG);

        // global parameter values
        for (int i = 0; i < NUM_PARAMS; ++i) pe[i] = p[i];
        if (rt.any)
            for (int i = 0; i < rt.n; ++i)
            {
                const Route& r = rt.r[i];
                pe[r.dest] = clamp01 (pe[r.dest] + srcG[NUM_SRC + i]);
            }

        // an overlapped note still held after a moment was part of a chord, not legato: it comes back
        for (auto& h : held)
            if (h.takenOver && h.live() && nowMs - h.takenAt > kOverlapConfirmMs) { h.takenOver = false; h.takenBy = 0; h.rejoinUntil = nowMs + 30.0; needRearrange = true; }
        if (nowMs >= nextRearrangeMs) { nextRearrangeMs = 1.0e18; needRearrange = true; }

        updateTuning (dt, insSnap);
        updateInstruments (dt, insSnap); audNew = false;
        if (insSnap)
        {   // now it is known who sits there, so also where their sound goes
            Stage::Geometry g = stage.wanted(); for (int s = 0; s < kNumSections; ++s) g.aim[s] = (uint8_t) aimOf (s);
            stage.forget(); stage.setGeometry (g); insSnap = false;
        }

        // arrangement: notes changed or an arranging control moved
        // arrangement controls: any change rearranges (each compared on its own, so none can hide another)
        const float arrNow[kArrKeys] = { p[MODE], p[STYLE], p[VOICING], p[LEGATO], p[OCTAVE], p[PEDAL], p[HARM], p[KEY], p[SCALE], p[CTR],
                                         p[ARRANGER], p[ZONES], p[ORCH], pe[SPLIT], pe[DOUBLE], pe[SIZE] };
        bool arrChange = false;
        for (int i = 0; i < kArrKeys; ++i)
            if (std::fabs (arrNow[i] - lastArr[i]) > 1.0e-5f) { lastArr[i] = arrNow[i]; arrChange = true; }
        for (int s = 0; s < kNumSections; ++s) { const int n1 = seatedFor (s), h = handsFor (s), nS = std::max (n1, h); sec[s].perLine = h > n1 ? n1 : 99; if (nS != sec[s].seated) { sec[s].seated = nS; arrChange = true; } }
        if ((needRearrange && nowMs >= holdUntil) || arrChange) rearrange (arrChange);

        updateView();
        foresee (dt);
        updateSectionState (dt);
        updateOvertones (dt);
        updateFigures();
        updateCounter();
        updateTextures (dt);

        // section lines: suspensions, expression, just intonation
        int bass = 1000;
        const int oct = (ch (OCTAVE) - 2) * 12;
        for (auto& h : held) if (h.live() && ! h.takenOver) bass = std::min (bass, h.note + oct);
        const float pure = tune.isActive() ? 0.0f : pe[TUNING];   // a scale of your own is left as it is
        const float aJi = 1.0f - std::exp (-dt / 700.0f);
        for (int s = 0; s < kNumSections; ++s)
            for (auto& v : sec[s].v)
            {
                if (! v.active()) continue;
                if (v.susTo >= 0 && nowMs >= v.susAt) { v.target = v.susTo; v.susTo = -1; }
                pullExpression (v, false);
                v.pressSlow += (v.press - v.pressSlow) * (1.0f - std::exp (-dt / 300.0f));
                const float jiT = bass < 1000 ? kJust[(((v.sounding() - bass) % 12) + 12) % 12] * pure : v.ji;
                v.ji += (jiT - v.ji) * aJi;
            }

        blockN = n;
        writeTake (dt);
        updatePlayers (dt);
        updateSectionFilters();
    }
    static constexpr int kArrKeys = 16;
    float lastArr[kArrKeys] = { -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f };

    // technique, mute and pluck/bow changes, before the players read them
    int brassMute (int s) const { return kSections[s].family == BRASS && sec[s].dom == world::SYMPHONIC ? ch (kMuteIndex[s]) : 0; }

    // Which instruments sit in each seat now, and in what proportion. Changing one fades over a
    // quarter of a second; the morph control slides between two.
    void updateInstruments (float dt, bool snap)
    {
        const int w1 = std::clamp (ch (WORLD), 0, world::kOrchestras - 1), w2 = std::clamp (ch (WORLD2), 0, world::kOrchestras - 1);
        const float m = pe[WMORPH];
        const bool wasByHand = byHand; byHand = false; for (int s = 0; s < kSeatedSections; ++s) byHand = byHand || ch (kInIndex[s]) - 1 == world::NOBODY;
        if (byHand != wasByHand) needRearrange = true;
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            const bool gone = ch (kInIndex[s]) - 1 == world::NOBODY; if (gone != S.nobody) { S.nobody = gone; needRearrange = true; }
            // (whoever got up is still heard while the last note fades)
            const int a = gone ? (snap ? (int) world::SYMPHONIC : S.insA) : ch (kInIndex[s]) > 0 ? std::clamp (ch (kInIndex[s]) - 1, 0, world::kInstruments - 1) : world::kSeats[w1][s];
            const int b = gone || ch (kImIndex[s]) - 1 == world::NOBODY ? a : ch (kImIndex[s]) > 0 ? std::clamp (ch (kImIndex[s]) - 1, 0, world::kInstruments - 1) : world::kSeats[w2][s];
            {
                const auto r = world::reach (a); const int lo = a == world::SYMPHONIC ? kSections[s].lo : r.lo, hi = a == world::SYMPHONIC ? kSections[s].hi : r.hi;
                if (lo != S.lo || hi != S.hi) { S.lo = lo; S.hi = hi; if (byHand) needRearrange = true; }
            }
            if (snap) { S.insA = S.oldA = a; S.insB = S.oldB = b; S.insX = 1.0f; S.insM = S.oldM = m; S.otX = 0.0f; S.otHeld = -1; S.otHarm = 0; S.otNext = 0.0; S.otStep = 2; }
            if (a != S.insA || (b != S.insB && m > 0.001f))
            {   // fade from what sounds now; a change during a fade starts from its nearer end
                if (S.insX >= 0.5f) { S.oldA = S.insA; S.oldB = S.insB; S.oldM = S.insM; }
                S.insX = 0.0f;
            }
            S.insA = a; S.insB = b; S.insM = m;
            if (audNew && S.activeSlots == 0) S.insX = 1.0f;   // (nothing is sounding there: no need to fade)
            S.insX = std::min (1.0f, S.insX + dt / 250.0f);
            const float x = smoothstep (S.insX);
            InstrumentMix& mx = S.mix; mx.n = 0;
            auto add = [&] (int id, float w)
            {
                if (w < 0.0005f) return;
                for (int i = 0; i < mx.n; ++i) if (mx.id[i] == id) { mx.w[i] += w; return; }
                mx.id[mx.n] = id; mx.w[mx.n++] = w;
            };
            add (a, x * (1.0f - m)); add (b, x * m);
            if (x < 1.0f) { add (S.oldA, (1.0f - x) * (1.0f - S.oldM)); add (S.oldB, (1.0f - x) * S.oldM); }
            float sum = 0.0f, best = -1.0f; int dom = S.dom;
            for (int i = 0; i < mx.n; ++i) sum += mx.w[i];
            S.wEth = S.wPl = 0.0f;
            Habits h; float* hv = &h.vibCents; for (size_t i = 0; i < sizeof (Habits) / sizeof (float); ++i) hv[i] = 0.0f;
            const int seat = kSections[s].family;
            static const float vc[3] = { 24.0f, 14.0f, 9.0f }, vh[3] = { 5.5f, 5.0f, 4.7f }, dbst[3] = { 0.0f, 2.0f, 5.5f };
            for (int i = 0; i < mx.n; ++i)
            {
                mx.w[i] /= sum; const float w = mx.w[i]; const auto& d = world::def (mx.id[i]);
                const bool eth = d.kind != world::K_ORCH;
                if (w > best + (mx.id[i] == S.dom ? -0.02f : 0.0f)) { best = w; dom = mx.id[i]; }   // a little reluctance, so it can't flicker
                if (eth) S.wEth += w;
                if (d.kind == world::K_PLUCKED) S.wPl += w;
                h.vibCents += w * (eth ? d.vibCents : vc[seat]); h.vibHz += w * (eth ? d.vibHz : vh[seat]); h.vibVar += w * d.vibVar; h.vibAm += w * d.vibAm;
                h.vibDelay += w * d.vibDelay; h.attack += w * d.attack; h.glide += w * d.glide; h.scoop += w * d.scoop; h.rough += w * d.rough;
                h.breaths += w * (eth ? d.breaths : 1.0f);
                h.boost += w * (eth ? (d.kind == world::K_REED ? 4.0f : d.kind == world::K_BOWED ? 1.0f : 2.0f) : dbst[seat]);
                h.spread += w * d.spread; h.ringing += w * d.ringing; h.steady += w * d.steady; h.grit += w * d.grit; h.after += w * d.after; h.tape += w * d.tape; h.hzVar += w * d.hzVar; h.grow += w * d.grow;
                h.tongue += w * (d.kind == world::K_VOICE ? 0.0f : d.kind == world::K_FREEREED ? 0.35f : 1.0f);
            }
            S.hab = h;
            const int fam = dom == world::SYMPHONIC ? seat : world::def (dom).family;
            if (dom != S.dom || fam != S.fam)
            {
                S.dom = dom;
                if (fam != S.fam) { S.fam = fam; S.techCur = S.techPrev = techOf (s); S.techX = 1.0f; }
                needRearrange = true;
            }
            S.src = world::sourceOf (dom); S.own = world::habitsOf (dom);
            S.rel = dom == world::SYMPHONIC ? nullptr : world::relative (dom); S.kin = dom == world::SYMPHONIC ? nullptr : world::kin (dom);
            const int kind = world::def (dom).kind;
            S.attackRef = dom == world::SYMPHONIC || S.rel == nullptr ? 1.0f : S.src >= world::SOLO_VIOLIN && S.src <= world::SOLO_TUBA ? world::defs()[(size_t) S.src].attack : kind == world::K_FLUTE || kind == world::K_REED ? 0.6f : 1.0f;
            if (ownNew) { S.body.key = -1.0f; if (world::isOwn (dom)) needRearrange = true; if (s == kNumSections - 1) ownNew = false; }
            if (snap)
            {
                S.techCur = S.techPrev = techOf (s); S.techX = 1.0f; S.pluckMode = isPluck (s);
                S.muteCur = brassMute (s); S.muteX = 1.0f;
            }
        }
    }

    // Mutes in the brass are measured, player by player. Only a cup in a horn, which nobody has recorded, is a filter on the section
    static bool ownMute (int s, int m) { return m > 0 && ! (s == HN && m == tech::M_CUP); }

    // The harmonic series of one player: its instrument, or a blend of several. Blending happens
    // harmonic by harmonic on a decibel scale, so resonances move from one instrument to the other.
    void playerSpectrum (const SpecIn& in, int s, const world::Player& pl, float bodyAmt, SpecOut& o)
    {
        const auto& S = sec[s]; const auto& mx = S.mix;
        auto one = [&] (int id, SpecOut& out)
        {
            SpecIn q = in;
            if (id == world::SYMPHONIC)
            {
                if (S.fam != kSections[s].family) { q.family = kSections[s].family; q.tech = 0; }
                world::orchestraSpectrum (s, q, pl, bodyAmt, out); out.levelDb += kSeatDb[s] + (s == LB ? 4.0f * (pl.ins == players::TUBA ? 1.0f : pl.insX) : 0.0f);
            }
            else { if (world::def (id).family != in.family) q.tech = 0; world::spectrum (id, q, pl, bodyAmt, out); }
        };
        int id[4]; float w[4], sum = 0.0f; int n = 0;
        for (int i = 0; i < mx.n; ++i) if (! world::plucked (mx.id[i])) { id[n] = mx.id[i]; w[n] = mx.w[i]; sum += mx.w[i]; ++n; }
        if (n == 0) { o.plain(); o.K = 1; o.a[0] = 0.0f; o.levelDb = 0.0f; o.noise = 0.0f; o.vibScale = 1.0f; return; }
        one (id[0], o);
        float acc = w[0];
        for (int i = 1; i < n; ++i)
        {
            one (id[i], specMix);
            acc += w[i];
            world::morphSpectra (o, specMix, w[i] / acc, specMix2);
            o = specMix2;
        }
    }

    void updateSectionState (float dt)
    {
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            const int fam = kSections[s].family;   // the seat's own mute control
            const int t = techOf (s);
            if (t != S.techCur) { if (S.techX >= 0.5f) S.techPrev = S.techCur; S.techCur = t; S.techX = 0.0f; }
            S.techX = std::min (1.0f, S.techX + dt / kTechFadeMs);
            const bool pl = isPluck (s);
            if (pl != S.pluckMode) { S.pluckMode = pl; reattack (s); }
            const float sordT = fam == STRINGS && ch (kMuteIndex[s]) == 1 ? 1.0f : 0.0f;
            S.sordX = approach (S.sordX, sordT, dt / 100.0f); S.leadX = approach (S.leadX, fam == STRINGS && ch (kMuteIndex[s]) == 2 ? 1.0f : 0.0f, dt / 100.0f);
            if (fam == BRASS)
            {
                const int m = brassMute (s);
                if (m != S.muteCur)
                {   // the old mute keeps ringing while the new one fades in
                    S.muteOld = S.mute; S.mute.reset(); S.mute.key = -1.0f;
                    S.mutePrev = S.muteCur; S.muteCur = m; S.muteX = 0.0f;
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
        const float swing = std::max (pe[FSWING], 0.66f * pe[LILT]), accent = pe[FACCENT];   // full lilt is about 2 : 1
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
            const bool arp = pat == figure::ARP_UP || pat == figure::ARP_UPDOWN || pat == figure::BARIOLAGE;
            if (pat != figure::BARIOLAGE) S.bariPedal = -1;
            if (! arp || S.figGate < 0.5f) for (auto& v : S.v) v.figTarget = -1;
            const int div = std::clamp (ch (kFdivIndex[s]), 0, 4);
            const double stepBeats = figure::kStepBeats[div];
            int64_t step;
            if (const float l = pe[LILT]; l > 0.001f && (div == 2 || div == 4))
            {   // a jig: long, short, middling
                const double u = beats / (3.0 * stepBeats); const int64_t three = floorDiv (u); const double fr = u - (double) three;
                step = three * 3 + (fr < 1.0 / 3.0 + 0.085 * l ? 0 : fr < 2.0 / 3.0 + 0.02 * l ? 1 : 2);
            }
            else if (div == 1 || div == 3)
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
            ++strikeN[s];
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
        if (pat == figure::BARIOLAGE) { bariolage (s, step, ord, nv); return; }
        const int base = S.v[ord[0]].target;
        int notes[24], n = 0;
        for (int k = 0; k < 12; ++k)
        {
            const int m = base + k;
            if (((chordMask >> harmony::pcOf (m)) & 1u) && m <= hiOf (s)) notes[n++] = m;
        }
        if (n == 0) return;
        if (n == 1 && base + 12 <= hiOf (s)) notes[n++] = base + 12;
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
            while (m > hiOf (s)) m -= 12;
            S.v[ord[i]].figTarget = m;
            S.v[ord[i]].lgKind = LG_FAST;
        }
    }

    // Bariolage: the bow rocks over four strings and back. The lowest is an open string if one belongs to the
    // chord, and a third of the players stay on it.
    void bariolage (int s, int64_t step, const int* ord, int nv)
    {
        auto& S = sec[s];
        static const int open[5][4] = { { 55, 62, 69, 76 }, { 55, 62, 69, 76 }, { 48, 55, 62, 69 }, { 36, 43, 50, 57 }, { 28, 33, 38, 43 } };
        const int t = S.v[ord[0]].target, lo = loOf (s), hi = hiOf (s);
        auto inChord = [&] (int m) { return ((chordMask >> harmony::pcOf (m)) & 1u) != 0; };
        int ped = -1; const int os = s < 5 ? s : 0;   // the soloist is a violin
        if (kSections[s].family == STRINGS) for (int i = 0; i < 4; ++i) if (open[os][i] < t && open[os][i] >= lo && inChord (open[os][i])) ped = open[os][i];
        for (int m = t - 1; ped < 0 && m >= std::max (lo, t - 14); --m) if (inChord (m)) ped = m;
        if (ped < 0) ped = t;
        S.bariPedal = ped;
        int str[4] { ped, t, t, t }, n = 2;
        for (int m = t + 1; m <= std::min (hi, t + 16) && n < 4; ++m) if (inChord (m)) str[n++] = m;
        for (int i = n; i < 4; ++i) str[i] = str[i - 2];
        static const int six[6] = { 0, 1, 2, 3, 2, 1 }, eight[8] = { 0, 1, 2, 3, 2, 3, 2, 1 };
        const int div = std::clamp (ch (kFdivIndex[s]), 0, 4); const bool three = div == 2 || div == 4;
        const int per = three ? 6 : 8, k = (int) (((step % per) + per) % per);
        for (int i = 0; i < nv; ++i)
        {
            const int q = three ? six[(k + 2 * i) % 6] : eight[(k + 3 * i) % 8];
            S.v[ord[i]].figTarget = str[q]; S.v[ord[i]].lgKind = LG_FAST;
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
        if (ctrLine.step (counterStep(), chordMask, keyNow(), loOf (ctrSec), hiOf (ctrSec), pe[CTRMOVE]))
        {
            S.v[vi].target = ctrLine.note; S.v[vi].lgKind = LG_LINE;
        }
    }

    // ------------------------------------------------------------ per player
    struct Motion { float am = 1.0f, noise = 1.0f, cents = 0.0f, semis = 0.0f, bite = 0.0f, off = 0.0f, fall = 0.0f, pos = 0.0f, finger = 0.0f; };   // off, fall: ms the bow has been off the string, ms the fundamental takes to fall 20 dB

    // The violin, viola, cello or bass a player holds, or the one their instrument is nearest to
    int stringKin (const Slot& P, float& size) const { size = 1.0f; if (sec[P.sec].dom == world::SYMPHONIC) return P.ins >= 0 && P.ins <= 3 ? P.ins : 0; return world::bowedKin (sec[P.sec].dom, size); }
    int blownKin (const Slot& P) const { return sec[P.sec].dom == world::SYMPHONIC ? P.ins : world::windKin (sec[P.sec].dom); }
    int stringKin (const Slot& P) const { float size; return stringKin (P, size); }
    const players::Sforzato& sfzOf (const Slot& P) const
    {
        static const players::Sforzato voice { 6.0f, 380, 3.0f, 1.2f, 0.20f, 70 }; if (sec[P.sec].fam == STRINGS) return players::sforzato (stringKin (P));
        const int w = blownKin (P); return w >= 0 ? players::sforzato (w) : voice;
    }
    float f0Of (const Slot& P) const { return P.specF0 > 0.0f ? P.specF0 : midiToHz (P.pitch, settings.a4); }

    // A flute blown almost too softly: one high overtone at a time, thin as a whistle, over a trace of the note
    void whistleTone (Slot& P, SpecOut& o, float A)
    {
        const int K = o.K; if (K < 3) return;
        const float c = std::min ((float) K, P.whN); float sum = 0.0f;
        for (int k = 1; k <= K; ++k)
        {
            const float x = ((float) k - c) / 0.33f, w = 0.95f * fastExp (-0.5f * x * x) + (k == 1 ? 0.30f : 0.0f);
            o.a[k - 1] = lerpf (o.a[k - 1], w, A); sum += o.a[k - 1] * o.a[k - 1];
        }
        const float n = 1.0f / std::sqrt (std::max (sum, 1.0e-12f)); for (int k = 0; k < K; ++k) o.a[k] *= n;
    }

    // ------------------------------------------------------------ long notes (Texture.h)
    // The slow time of every section, and the cues that travel across the stage
    void updateTextures (float dt)
    {
        const bool any = anyVoice(); quietFor = any ? 0.0 : quietFor + dt;
        {   // the open fader takes over smoothly, wherever the players are at that moment; and gives back more slowly still
            const bool led = ch (OPENBY) == 1 || rt.targets (OPEN);
            openSum = 0.0f; openN = 0;
            handX = quietFor > 350.0 ? (led ? 1.0f : 0.0f) : approach (handX, led ? 1.0f : 0.0f, dt / (led ? 550.0f : 1800.0f));
            if (pe[OPEN] < 0.03f) openShut = true; else if (openShut && pe[OPEN] > 0.05f) { openShut = false; ++openPass; }   // opened again: other colours
        }
        const int sync = std::clamp (ch (LNSYNC), 0, 5); const double bars = 4.0 * (double) longnote::kBars[sync]; const float sp = longnote::speed (pe[LNSPEED]);
        for (int s = 0; s < kNumSections; ++s)
            for (int q = 0; q < 2; ++q)
            {
                const int kind = ch (q == 0 ? kLnIndex[s] : kLmIndex[s]); auto& t = sec[s].slow.turn[q];
                if (sync > 0) t = 64.0 + beatsNow() / bars * std::exp2 ((double) std::round ((pe[kLpIndex[s]] - 0.5f) * 4.0f)) + 0.02;   // twice or half as fast, so it still fits the bars
                else if (quietFor > 350.0) t = 64.12;   // a new phrase: the first movement begins with it
                else t += (double) dt * sp * longnote::speed (pe[kLpIndex[s]]) / (double) longnote::period (kind);
            }
        static const float least[kCues] = { 2400.0f, 3800.0f, 1500.0f }, most[kCues] = { 6500.0f, 9500.0f, 4200.0f };
        for (int c = 0; c < kCues; ++c)
        {
            auto& C = cues[c];
            if (quietFor > 350.0) { C.left = c == CUE_FLARE ? 2600.0f : 900.0f; continue; }
            C.left -= dt * sp; if (C.left > 0.0f) continue;
            if (sync > 0) { const double b = beatsNow(), f = b - std::floor (b); if (f > 0.12) continue; }   // on a beat
            C.at = nowMs; ++C.id; const float r = rngCue.unit(); C.from = r < 0.4f ? 0.0f : r < 0.8f ? 1.0f : 0.5f; C.left = lerpf (least[c], most[c], rngCue.unit());
        }
        // who shares a note with whom: they take turns, or spread out from it
        int count[128] {}; int8_t of[kSlots];
        for (int i = 0; i < kSlots; ++i)
        {
            auto& P = slots[i]; of[i] = -1; P.mates = 1; P.mate = 0;
            if (! P.active || ! P.started || P.released || P.pluck || P.lastTarget < 0 || P.lastTarget > 127) continue;
            const int a = ch (kLnIndex[P.sec]), b = ch (kLmIndex[P.sec]); if (a != longnote::FEATHERED && b != longnote::FEATHERED && a != longnote::FOG && b != longnote::FOG) continue;
            of[i] = (int8_t) P.lastTarget; P.mate = count[P.lastTarget]++;
        }
        for (int i = 0; i < kSlots; ++i) if (of[i] >= 0) slots[i].mates = count[(int) of[i]];
    }

    // what a long note asks of a player at this moment
    struct Ask { int tech, prev; float x, amt, pos, dyn, vib, am = 1.0f, semis = 0.0f, noise = 1.0f; };

    void longNotes (Slot& P, Section& S, int s, int fam, float dt, bool allowed, float press, Ask& o)
    {
        const int kinds[2] = { ch (kLnIndex[s]), ch (kLmIndex[s]) };
        P.stageX = clamp01 (0.5f + 0.5f * (stage.azimuthPan (s) + 0.9f * kSecSpread[s] * (S.seated > 1 ? (float) P.chair / (float) (S.seated - 1) - 0.5f : 0.0f)));
        // the finger: heard at once when it presses, let go of slowly
        const bool led = press >= 0.0f; const float t = led ? press : 0.0f; P.prs += (t - P.prs) * (1.0f - std::exp (-dt / (t > P.prs ? 110.0f : 380.0f)));
        const float lead = led ? pe[LNTOUCH] : 0.0f;
        P.touchT = 0.0f;
        for (int q = 0; q < 2; ++q)
        {
            auto& L = P.ln[q]; int kind = kinds[q]; if (q == 1 && kind == kinds[0]) kind = longnote::STILL;   // the same thing twice is once
            const bool on = allowed && kind != longnote::STILL;
            if (kind != L.kind && L.gate <= 0.0f) { L = longnote::Player(); L.kind = kind; L.heard = cues[cueOf (kind)].id; }   // (one fades out before the next begins)
            if (L.kind == longnote::STILL) continue;
            // The first chord of a phrase rises with the first wave. A note that joins later is heard before the wave takes it.
            const bool first = kind == longnote::WAVES && ch (LNSYNC) == 0 && S.slow.turn[q] < 64.3; if (first && on && L.ph < -1.0e8) L.gate = 1.0f;
            L.gate = approach (L.gate, on && kind == L.kind ? 1.0f : 0.0f, dt / (kind == longnote::WAVES && on ? 1100.0f : 250.0f));
            if (on) L.ms += dt;
            if (L.gate <= 0.0f && ! P.released) { const int k = L.kind; L = longnote::Player(); L.kind = kind == k ? k : longnote::STILL; L.heard = cues[cueOf (k)].id; continue; }
            longNote (P, S, s, fam, dt, on, lead, q, L, o);
        }
        P.touchA += (P.touchT - P.touchA) * (1.0f - std::exp (-dt / 5.0f)); if (P.touchA < 0.003f) P.touchA = 0.0f;
    }
    static int cueOf (int kind) { return kind == longnote::SUDDEN ? CUE_FLARE : kind == longnote::GLASS ? CUE_GLINT : CUE_CHANGE; }

    // Another colour for a held note. r chooses it, z varies it
    static void colourFor (int fam, bool voice, float r, float z, int& next, float& pos, float& a)
    {
        if (fam == STRINGS) { if (r < 0.2f) pos = 0.04f; else if (r < 0.38f) pos = 0.94f; else if (r < 0.54f) { next = tech::S_TREMOLO; pos = 0.25f + 0.6f * z; a = 0.75f; } else if (r < 0.7f) next = tech::S_HARMONICS; else if (r < 0.86f) next = tech::S_FLAUTANDO; else next = tech::S_WHISPER; }
        else if (fam == WINDS) { if (r < 0.3f) pos = 0.12f; else if (r < 0.5f) pos = 0.8f; else if (r < 0.75f || voice) next = tech::W_BREATHY; else if (r < 0.92f) next = tech::W_COLOUR; else next = tech::W_WHISTLE; }
        else { if (r < 0.4f) pos = 0.1f; else if (r < 0.7f) pos = 0.85f; else if (r < 0.85f) next = tech::B_COLOUR; else { next = tech::B_AIR; a = 0.6f; } }
    }

    void longNote (Slot& P, Section& S, int s, int fam, float dt, bool on, float lead, int q, longnote::Player& L, Ask& o)
    {
        const int kind = L.kind; if (kind != longnote::GLASS && kind != longnote::EPISODES) lead *= 1.0f - handX;   // (the fader comes before the finger)
        const float g = L.gate, T = pe[LNTOG], sp = longnote::speed (pe[LNSPEED]) * longnote::speed (pe[kLpIndex[s]]), full = clamp01 (2.0f * pe[LNAMT] * pe[kLaIndex[s]]);
        const float amt = full * lerpf (1.0f, clampf (0.10f + 1.5f * P.prs, 0.0f, 1.0f / std::max (full, 0.7f)), kind == longnote::WAVES || kind == longnote::FOG || kind == longnote::FEATHERED ? 0.0f : lead);
        auto rnd = [&] (uint32_t k) { return hashUnit (P.seed + 5003u + k + (uint32_t) q * 811u); };
        const bool sync = ch (LNSYNC) > 0; const double turn = S.slow.turn[q];
        const float X = kind == longnote::GLASS || kind == longnote::EPISODES ? 0.0f : handX, own = (1.0f - 0.75f * smoothstep (T / 0.7f)) * (1.0f - X);   // how much a player still does by themselves
        const float hand = clamp01 (P.hand), deep = lerpf (full, clamp01 (1.45f * full), X);   // by hand: as far as it goes
        auto shows = [&] (float open) { if (on && g > 0.5f) { openSum += open; ++openN; } };
        if (longnote::slow (kind) && kind != longnote::FEATHERED)
        {
            const float u = longnote::advance (L, turn, dt * sp / longnote::period (kind), T, P.stageX, P.seed, sync); const uint32_t n = (uint32_t) (int64_t) std::floor (L.ph) * 37u;
            if (kind == longnote::WAVES)
            {   // out of silence and back. First the bow is on the string, then there is a tone, then it opens up
                const float high = 1.0f - 0.30f * rnd (3 + n) * rnd (3 + n), skew = 0.78f + 0.44f * rnd (4 + n);
                float w = longnote::swell (u, skew), near = std::max (w, std::max (longnote::swell (u + 0.028f, skew), 0.8f * longnote::swell (u - 0.03f, skew)));
                if (lead > 0.0f) { const float f = clamp01 (1.08f * P.prs), up = f * (2.0f - f); w = lerpf (w, up * (0.82f + 0.18f * w), lead); near = std::max (near * (1.0f - lead), w); }   // the finger is the wave
                if (X > 0.0f) { const float up = hand * (1.6f - 0.6f * hand); w = lerpf (w, up, X); near = lerpf (near, std::max (up, 1.5f * up * (1.0f - up)), X); }   // or the hand on the fader
                w *= high; shows (w); const float d = deep * g * (S.seated <= 1 ? lerpf (0.8f, 1.0f, X) : 1.0f), tone = std::pow (w, 1.3f);
                o.am *= lerpf (1.0f, tone, d) * fastDbToGain (3.2f * d); o.dyn = clamp01 (o.dyn * lerpf (1.0f, 0.38f + 0.84f * w, d));
                o.noise *= lerpf (1.0f, clampf (std::pow (near, 0.75f) / std::max (tone, 0.02f), 0.9f, 7.0f), d);
                o.pos = clamp01 (o.pos - 0.24f * d * (1.0f - w) + 0.30f * d * w * (rnd (5 + n) - 0.45f));
                o.vib *= lerpf (1.0f, 0.25f + 0.95f * w, d); o.semis -= 0.05f * d * (1.0f - w) * (1.0f - w);
            }
            else if (kind == longnote::SINKING)
            {   // the pitch gives way, slowly, and finds its way back
                const float sh = u > 0.12f && u < 0.95f ? fastSinCycles (0.5f * (u - 0.12f) / 0.83f) : 0.0f, w = lerpf (sh * sh, smoothstep (clamp01 (1.25f * hand - 0.25f * rnd (71))), X); shows (w);
                o.semis -= lerpf (0.5f, 0.9f, X) * amt * g * w * (0.45f + 0.55f * lerpf (rnd (3 + n), 0.7f, T)); o.dyn = clamp01 (o.dyn - 0.07f * amt * g * w); o.vib *= 1.0f - 0.5f * amt * g * w;
            }
            else
            {   // fog: everyone leaves the note for a place of their own beside it, and comes back
                float open = smoothstep ((0.5f + 0.5f * fastSinCycles (u + 0.75f)) * 1.25f - 0.12f); if (lead > 0.0f) open = lerpf (open, smoothstep (1.15f * P.prs), lead);
                if (X > 0.0f) { const float u1 = clamp01 (1.2f * hand - 0.2f * rnd (72)); open = lerpf (open, 0.5f * (u1 + smoothstep (u1)), X); }   // they don't all leave at the same moment
                shows (open);
                float place = P.mates < 2 ? (rnd (1) < 0.5f ? -0.35f : 0.35f) : P.mate == 0 ? 0.0f : (2.0f * ((float) ((P.mate * 5) % P.mates) + 0.5f) / (float) P.mates - 1.0f);
                const int way = ch (FOGWAY), step = ch (FOGSTEP); if (way > 0 && place != 0.0f) place = (P.mates < 2 ? 0.5f : 0.5f * (1.0f + place) + 0.5f / (float) P.mates) * (way == 1 ? 1.0f : -1.0f);   // only up, or only down
                const float wide = place * full * (step == 2 ? 2.4f : way > 0 ? 1.5f : 1.1f), quarter = 0.5f * std::round (2.0f * wide), want = step == 2 ? std::round (wide) + 0.05f * (rnd (2) - 0.5f) : step == 1 ? quarter + 0.05f * (rnd (2) - 0.5f) : lerpf (wide, quarter, 0.55f) + 0.10f * (rnd (2 + n) - 0.5f);
                L.off += (want - L.off) * (1.0f - std::exp (-dt * sp / 900.0f));
                o.semis += L.off * open * g * (step == 0 && way == 0 ? lerpf (1.0f, 1.3f, X) : 1.0f); const float d = open * g * full;
                o.dyn = clamp01 (o.dyn - 0.10f * d); o.pos = clamp01 (o.pos - 0.22f * d); o.vib *= 1.0f - 0.85f * d; o.noise *= 1.0f + 0.25f * d;
            }
        }
        else if (kind == longnote::FEATHERED)
        {   // half of those on a note play, half rest, and they change places where nobody hears it
            float on1 = 1.0f; const int pair = P.mate / 2; const uint32_t h = (uint32_t) std::max (0, P.lastTarget) * 131u + (uint32_t) pair * 7919u + 17u;
            const double way = turn * (sync ? 1.0 : 1.0 + 0.30 * (2.0 * hashUnit (h) - 1.0) * (1.0 - T)) + lerpf (hashUnit (h + 1), -longnote::travel (T, P.stageX), smoothstep (T / 0.4f)) + 0.5 * (P.mate & 1);
            if (P.mates > 1) on1 = clamp01 (0.5f + 1.7f * fastSinCycles ((float) (way - std::floor (way))));
            if (lead > 0.0f) on1 = std::max (on1, lead * smoothstep (1.6f * P.prs - 0.55f));   // press, and everybody plays
            if (X > 0.0f && P.mates > 1) on1 = lerpf (on1, P.mate == 0 ? 1.0f : clamp01 ((hand * 1.18f - ((float) ((P.mate * 5) % P.mates) + 0.5f) / (float) P.mates) * 5.5f), X);   // by hand: one after the other joins in
            shows (P.mates > 1 && X > 0.5f ? hand : on1);
            L.on += (on1 - L.on) * (1.0f - std::exp (-dt / 90.0f)); const float d = deep * g, x = lerpf (1.0f, L.on, d), part = fastSinCycles (0.25f * x);
            const uint32_t turnN = (uint32_t) (int64_t) std::floor (way) * 53u;
            o.am *= part * fastDbToGain (P.mates > 1 ? 2.2f * d : 0.0f); o.dyn = clamp01 (o.dyn * (0.80f + 0.20f * x)); o.noise *= 1.0f + 1.6f * d * (1.0f - x); o.pos = clamp01 (o.pos + d * (0.36f * (rnd (6 + turnN) - 0.55f) - 0.12f * (1.0f - x))); o.vib *= lerpf (1.0f, 0.4f + 0.7f * x, d);
        }
        else if (kind == longnote::BLOSSOM)
        {   // straight at first; the vibrato opens late, and wide
            const float late = lerpf (1.1f + 0.8f * rnd (1), 1.0f + 1.6f * longnote::travel (T, P.stageX), smoothstep (T / 0.4f));
            const float tn = (float) (nowMs - std::max (P.noteMs, P.onsetMs)) * 0.001f * sp; float b = smoothstep ((tn - late) / 3.2f); if (lead > 0.0f) b = lerpf (b, smoothstep (1.2f * P.prs), lead);
            if (X > 0.0f) b = lerpf (b, smoothstep (clamp01 (1.2f * hand - 0.2f * rnd (73))), X);
            shows (b);
            o.vib = lerpf (o.vib, std::min (1.6f, std::max (o.vib, 0.4f) * 2.1f) * b, deep * g); o.dyn = clamp01 (o.dyn + 0.12f * (b - 0.35f) * deep * g);
        }
        else if (kind == longnote::SUDDEN)
        {   // nothing happens. Then it does, and is over
            const bool other = longnote::cued (L, cues[CUE_FLARE], nowMs, T, P.stageX, P.seed) && on && X < 0.5f;
            if (L.own < 0.0) L.own = (2500.0 + 9000.0 * rnd (1)) * std::max (1.0f, 0.4f * (float) S.seated);
            L.own -= dt * sp * own * (1.0f - lead); const float lean = lerpf (P.prs, hand, X), rose = lean - L.prsWas; const bool push = X > 0.5f && rose > 0.085f, jab = push || (lead > 0.05f && rose > 0.10f && P.prs > 0.42f); L.prsWas += (lean - L.prsWas) * (1.0f - std::exp (-dt / 160.0f));
            if (on && (other || L.own <= 0.0 || jab) && nowMs - L.at > (double) (L.dur + 700.0f))
            {
                L.id = other ? cues[CUE_FLARE].id * 7919u : P.seed + ++L.n * 1009u; const uint32_t h = L.id;
                L.at = nowMs + (jab ? 60.0 * rnd (9 + L.n) : 0.0); L.what = (int) (hashUnit (h) * 3.999f); L.rise = 45.0f + 110.0f * hashUnit (h + 1); L.dur = L.rise + (450.0f + 1100.0f * hashUnit (h + 2)) / std::sqrt (sp); L.strong = 0.75f + 0.35f * hashUnit (h + 3); if (push) L.strong *= 0.75f + 0.55f * hand;
                L.own = (5000.0 + 9000.0 * hashUnit (h + 4)) * std::max (1.0f, 0.4f * (float) S.seated);
            }
            const float d = full * g; o.dyn = clamp01 (o.dyn - 0.10f * d); o.vib *= 1.0f - 0.8f * d; o.pos = clamp01 (o.pos - 0.08f * d);
            const float t = (float) (nowMs - L.at);
            if (t >= 0.0f && t < L.dur + 3500.0f)
            {
                const float in = smoothstep (t / L.rise), u = clamp01 ((t - L.rise) / std::max (1.0f, L.dur - L.rise)); const int shape = (int) (hashUnit (L.id + 5) * 2.999f);   // it grows until it is cut off; it is there at once and sinks; it stays
                const float e = (shape == 0 ? in * (0.28f + 0.80f * u * (2.0f - u) * u + 0.0f) : shape == 1 ? in * (0.30f + 0.80f * sfzOf (P).at (t)) : in * (0.88f + 0.12f * u)) * (t < L.dur ? 1.0f : fastExp (-(t - L.dur) / (shape == 1 ? 180.0f : 55.0f))), after = t < L.dur ? 0.0f : fastExp (-(t - L.dur) / 650.0f), x = e * d * L.strong;
                o.dyn = clamp01 (o.dyn + 0.42f * x); o.am *= (1.0f + 0.25f * x) * (1.0f - 0.62f * after * d) * fastDbToGain (0.8f * pe[SFORZ] * sfzOf (P).db * d * L.strong * in * (t < L.dur ? 1.0f : fastExp (-(t - L.dur) / 120.0f)) * (shape == 1 ? sfzOf (P).at (t) : shape == 0 ? 0.8f * u * u : 0.35f));   // and leaves a hole behind it
                if (L.what == 1) o.vib = std::max (o.vib, 1.35f * x);
                else if (L.what == 2 || L.what == 0) o.pos = lerpf (o.pos, L.what == 2 ? 0.97f : 0.80f, clamp01 (1.2f * x));
                if (L.what == 0 && x > 0.01f) { o.prev = o.tech; o.tech = fam == STRINGS ? (int) tech::S_TREMOLO : fam == WINDS ? (int) tech::W_FLUTTER : (int) tech::B_FLUTTER; o.x = clamp01 (3.0f * x); o.amt = 0.9f; }
            }
        }
        else if (kind == longnote::GLASS)
        {   // a finger lightly on the string: the note flickers between itself and its harmonics, or slides across them
            const bool other = longnote::cued (L, cues[CUE_GLINT], nowMs, T, P.stageX, P.seed) && on; const float d = full * g, f0 = f0Of (P);
            if (L.own < 0.0) L.own = 300.0 + 4200.0 * rnd (1);
            L.own -= dt * sp * own * lerpf (1.0f, 0.3f + 2.4f * P.prs, lead);
            if (on && (other || L.own <= 0.0) && nowMs - L.at > (double) L.dur + 260.0)
            {
                L.id = other ? cues[CUE_GLINT].id * 7919u + (uint32_t) P.chair % 3u : P.seed + ++L.n * 1009u; const uint32_t h = L.id; L.at = nowMs; L.what = hashUnit (h) < 0.42f ? 0 : hashUnit (h + 1) < 0.62f ? 1 : 2;
                L.rise = L.what == 0 ? 95.0f + 60.0f * hashUnit (h + 2) : (52.0f + 62.0f * hashUnit (h + 2)) / std::sqrt (std::sqrt (sp)); L.strong = hashUnit (h + 3); L.dur = (L.what == 0 ? 650.0f + 1500.0f * hashUnit (h + 4) : 1500.0f + 1900.0f * hashUnit (h + 4)) / std::sqrt (sp);
                L.own = 900.0 + 4600.0 * hashUnit (h + 5) + (double) L.dur * sp;
            }
            o.dyn = clamp01 (o.dyn - 0.06f * d); o.pos = clamp01 (o.pos - 0.16f * d); o.vib *= 1.0f - 0.7f * d;
            const float t = (float) (nowMs - L.at); const int top = std::clamp ((int) (4300.0f / f0), 2, 9);
            if (t >= 0.0f && t < L.dur && d > 0.0f)
            {
                int node; float a = d;
                if (L.what == 0)
                {   // the trill: the full note, the harmonic, the full note
                    node = std::min (top, L.strong < 0.6f ? 4 : L.strong < 0.85f ? 3 : 5); const float ph = t / L.rise; const bool up = ((int) ph & 1) != 0; a *= up ? smoothstep (t / 60.0f) * smoothstep ((L.dur - t) / 90.0f) : 0.0f; o.am *= up ? 1.0f - 0.12f * d : 1.0f;
                }
                else
                {   // the slide: across the harmonics, up or down, and the last one rings
                    const int span = 2 + (int) (L.strong * 3.99f), k = std::min ((int) (t / L.rise), span), lo = std::max (2, std::min (top - span, 2 + (int) (rnd (31 + L.id) * 3.0f))); node = std::clamp (L.what == 1 ? lo + k : lo + span - k, 2, top);
                    const float rung = t - (float) span * L.rise, back = smoothstep ((L.dur - t) / 260.0f); a *= smoothstep (t / 35.0f) * back; if (rung > 0.0f) o.am *= lerpf (1.0f, 0.18f + 0.95f * fastExp (-rung / 900.0f), d * back); o.noise *= rung < 0.0f ? 1.0f + 0.8f * d : 1.0f;
                }
                P.touchT = std::max (P.touchT, a);
                if (node != P.nodeB) { P.nodeA = P.nodeB; P.nodeB = node; P.nodeX = 0.0f; }
            }
            P.nodeX = std::min (1.0f, P.nodeX + dt / 7.0f);
        }
        else if (kind == longnote::EVOLVE || kind == longnote::EPISODES)
        {
            const bool eps = kind == longnote::EPISODES, voice = world::def (S.dom).kind == world::K_VOICE, other = longnote::cued (L, cues[CUE_CHANGE], nowMs, T, P.stageX, P.seed);
            L.left -= dt * sp * own * lerpf (1.0f, 0.35f + 2.2f * P.prs, lead);
            if (L.tech < 0) { L.tech = L.prev = S.techCur; L.x = 1.0f; L.pos = L.posT = o.pos; L.a = o.amt; L.left = eps ? 1500.0f + 9000.0f * rnd (9) * std::max (1.0f, 0.35f * (float) S.seated) : 700.0f + 2600.0f * rnd (9); }
            if ((L.left <= 0.0f || (other && (! eps || (L.n & 1u) == 0))) && L.x >= 1.0f && on)
            {
                const uint32_t n = ++L.n; const uint32_t c = other ? cues[CUE_CHANGE].id * 5077u : 0u; const float r = other ? hashUnit (c) : rnd (20 + n * 3u), z = other ? hashUnit (c + 1) : rnd (21 + n * 3u);
                int next = S.techCur; float pos = o.pos, a = 1.0f; L.vib = L.dyn = 0.0f;
                const bool away = eps ? (n & 1u) != 0 : z < 0.25f + 0.75f * amt;
                if (away)
                {
                    if (fam == STRINGS)
                    {
                        if (eps) { if (r < 0.28f) { next = tech::S_TREMOLO; pos = 0.6f; a = 0.8f; } else if (r < 0.5f) pos = 0.97f; else if (r < 0.7f) next = tech::S_HARMONICS; else if (r < 0.88f) L.vib = 1.0f; else L.dyn = 0.22f; }
                        else colourFor (fam, voice, r, z, next, pos, a);
                    }
                    else if (fam == WINDS)
                    {
                        if (eps) { if (r < 0.3f) { next = tech::W_FLUTTER; a = 0.6f; } else if (r < 0.5f) next = voice ? tech::W_BREATHY : tech::W_COLOUR; else if (r < 0.75f) L.vib = 1.0f; else L.dyn = 0.22f; }
                        else colourFor (fam, voice, r, z, next, pos, a);
                    }
                    else { if (eps) { if (r < 0.4f) next = tech::B_COLOUR; else L.dyn = 0.25f; } else colourFor (fam, voice, r, z, next, pos, a); }
                }
                L.prev = L.tech; L.tech = next; L.posT = lerpf (o.pos, pos, 0.35f + 0.65f * amt); if (next != S.techCur) L.a = a; L.x = next == L.prev ? 1.0f : 0.0f;
                L.fade = eps ? 260.0f + 380.0f * z : 1500.0f + 2200.0f * z;
                L.left = eps ? (away ? 700.0f + 1500.0f * r : (2500.0f + 9000.0f * z) * std::max (1.0f, 0.35f * (float) S.seated)) : 1800.0f + 5200.0f * r;
            }
            L.x = std::min (1.0f, L.x + dt * std::sqrt (sp) / L.fade);
            L.pos += (L.posT - L.pos) * (1.0f - std::exp (-dt * sp / (eps ? 160.0f : 1100.0f)));
            if (X > 0.0f)
            {   // by hand: every player has another colour in mind, and the fader is the way there. Opened again, it is a new one
                const float mine = 1.0f - smoothstep (2.0f * X), theirs = smoothstep (2.0f * X - 1.0f), shared = smoothstep ((T - 0.2f) / 0.5f);
                if (mine <= 0.0f) { L.tech = L.prev = S.techCur; L.x = 1.0f; L.pos = o.pos; L.left = 1200.0f; }
                const uint32_t all = hash32 (openPass * 5077u + (uint32_t) s * 17u); const bool same = rnd (61) < shared;
                const float r = same ? hashUnit (all) : rnd (62 + openPass * 3u), z = same ? hashUnit (all + 1u) : rnd (63 + openPass * 3u);
                const float a = clamp01 (1.25f * hand - 0.25f * rnd (64)) * theirs * g; shows (hand);
                int next = S.techCur; float pos = o.pos, much = 1.0f; colourFor (fam, voice, r, z, next, pos, much);
                o.pos = lerpf (lerpf (o.pos, L.pos, g * mine), lerpf (o.pos, pos, 0.35f + 0.65f * amt), a);
                if (a > 0.0f && next != S.techCur) { o.prev = S.techCur; o.tech = next; o.x = a; o.amt = much; }
                else if (L.tech != S.techCur && mine > 0.0f) { o.prev = S.techCur; o.tech = L.tech; o.x = L.x * mine; o.amt = L.a; }
                return;
            }
            if (! eps) shows (L.tech != S.techCur || std::fabs (L.posT - L.pos) > 0.2f ? 0.8f : 0.2f);
            o.pos = lerpf (o.pos, L.pos, g);
            if (L.tech != S.techCur || L.x < 1.0f)
            {   // this player's own technique, on its way in or out
                o.amt = L.a; o.tech = L.tech; o.prev = L.prev; o.x = L.x;
            }
            if (eps && on) { o.vib = lerpf (o.vib * 0.45f, 1.1f, L.vib * smoothstep (L.left / 400.0f)); o.dyn = clamp01 (o.dyn + L.dyn * fastSinCycles (0.5f * clamp01 (L.left / 1800.0f))); }
        }
    }

    // How a technique moves in time. Reads the player's clocks; doesn't advance them.
    Motion motion (const Slot& P, int fam, int t, float A, float rateN, float tOn, double beats) const
    {
        Motion m;
        if (fam == STRINGS && (t == tech::S_TREMOLO || t == tech::S_FROST))
        {
            const float ph = (float) (P.tremPhase - std::floor (P.tremPhase));
            const float c = 0.5f + 0.5f * fastSinCycles (ph + 0.25f);
            static const float deep[4] = { 12.5f, 11.5f, 9.0f, 8.0f };   // violin to bass, dB: the bow stops, the string doesn't
            const float dip = P.slow > 0.0f ? std::pow (c, 2.0f + 7.0f * P.slow) : c * c;   // slow strokes are long ones
            m.am = fastDbToGain (-A * deep[stringKin (P)] * dip);
            m.noise = 1.0f + 0.9f * A * dip;
            m.bite = 0.12f * A * (1.0f - dip);   // each stroke speaks a little
        }
        else if ((fam == WINDS && t == tech::W_FLUTTER) || (fam == BRASS && t == tech::B_FLUTTER))
        {
            const float x = 0.5f + 0.5f * fastSinCycles ((float) (P.tremPhase - std::floor (P.tremPhase)));
            static const float deep[8] = { 0.85f, 0.45f, 0.50f, 0.62f, 0.75f, 0.50f, 0.70f, 0.75f };   // flute to tuba: a jet of air is cut up more than a reed or the lips
            const int w = blownKin (P); const float B = A * (w >= players::FLUTE ? deep[std::min (w - (int) players::FLUTE, 7)] : 0.62f);
            m.am = 1.0f - 0.55f * B * x;
            m.noise = 1.0f + 0.5f * A * x;
            m.cents = 6.0f * A * (x - 0.5f);
        }
        else if ((fam == WINDS && t == tech::W_GROWL) || (fam == BRASS && t == tech::B_GROWL))
        {
            m.am = 1.0f - 0.35f * A * std::fabs (P.growlV);
            m.noise = 1.0f + 0.3f * A * std::fabs (P.growlV);
            m.cents = 9.0f * A * P.growlV;
        }
        else if (fam == STRINGS && t == tech::S_RICOCHET)
        {   // the bow is dropped and bounces: every bounce sooner and softer than the one before, and no two throws alike.
            // Between bounces the string rings by itself
            const uint32_t h = P.seed + P.ricN * 11u; const float at = (float) (nowMs - P.ricAt); float d0 = (huqin (P.sec) ? 0.78f : 1.0f) * (70.0f + 130.0f * (1.0f - rateN)) * (0.72f + 0.62f * hashUnit (h + 1)), closer = huqin (P.sec) ? 0.90f + 0.07f * hashUnit (h + 2) : 0.76f + 0.145f * hashUnit (h + 2), softer = 0.80f + 0.13f * hashUnit (h + 3), first = 0.72f + 0.45f * hashUnit (h + 4);
            const float H = P.ricHand; if (H >= 0.0f) { d0 = (330.0f - 265.0f * std::sqrt (H)) * (0.88f + 0.24f * hashUnit (h + 1)); closer = 0.98f - (0.13f + 0.07f * hashUnit (h + 2)) * H; }   // (by hand: a few, wide apart, or many that close up)
            const int n = H >= 0.0f ? 3 + (int) (H * 8.0f + 0.99f * hashUnit (h)) : 4 + (int) (hashUnit (h) * 6.99f); const float ring = players::bouncedMs (f0Of (P)) / 2.3f;
            float ti = 0.0f, d = d0, a = first, last = 0.0f, la = a, from = 0.0f;
            for (int i = 0; i < n && at >= ti; ++i)
            {
                if (i > 0) from = la * std::exp (-(ti - last) / ring) * 0.35f;
                last = ti; la = std::max (a, from); ti += d * (0.94f + 0.12f * hashUnit (h + 20u + (uint32_t) i)); d *= closer; a *= softer * (0.9f + 0.2f * hashUnit (h + 40u + (uint32_t) i));
            }
            const float x = at - last, tap = lerpf (from, la, smoothstep (x / 4.5f)) * std::exp (-std::max (0.0f, x - 6.0f) / ring);
            m.am = lerpf (1.0f, 1.25f * tap, A); m.noise = 1.0f + 1.4f * A * std::exp (-x / 9.0f); m.bite = 0.30f * A * la * std::exp (-x / 14.0f); m.pos = 0.30f * A * (hashUnit (h + 5) - 0.4f);
            m.off = std::max (0.0f, x - 8.0f) * A; m.fall = 2.3f * ring;
        }
        else if (fam == STRINGS && t == tech::S_PATTER)
        {   // soft, uneven little strokes, nobody together: rain
            const float x = (float) (nowMs - P.patAt), ring = players::bouncedMs (f0Of (P)) / 2.3f, w = lerpf (P.patFrom, P.patAmp, smoothstep (x / 7.0f)) * (x < P.patLen ? 1.0f : std::exp (-(x - P.patLen) / ring));
            m.am = lerpf (1.0f, 1.5f * w, A); m.noise = 1.0f + 1.2f * A * std::exp (-x / 12.0f); m.pos = 0.34f * A * (hashUnit (P.seed + P.patN * 13u) - 0.45f); m.off = std::max (0.0f, x - P.patLen) * A; m.fall = 2.3f * ring;
        }
        else if (fam == STRINGS && t == tech::S_BEHIND)
        {   // the key only chooses the string. With less than half of the technique, the short ends are tuned to it
            float size = 1.0f; const int k = stringKin (P, size); const uint32_t who = hash32 ((uint32_t) (P.sec * 31 + P.chair) + 0xB2u);
            if (A > 0.02f) m.semis = 69.0f + 12.0f * std::log2 (technique::behindHz (k, size, P.trTo, who, smoothstep ((A - 0.42f) / 0.16f)) / 440.0f) - P.pitch;
            m.am = 1.0f + 0.16f * A * P.growlV; m.cents = 9.0f * A * P.growlV; m.noise = 1.0f - 0.35f * A * P.growlV;
        }
        else if (fam == STRINGS && t == tech::S_ICE)
        {   // fingers brushing over the natural harmonics: runs of tiny high notes, then one that hangs and fades
            if (P.chair % 3 != 1)
            {
                static const float rung[7] = { 0.0f, 7.02f, 12.0f, 15.86f, 19.02f, 21.69f, 24.0f };
                const float x = (float) (nowMs - P.iceAt);
                m.semis = rung[std::clamp (P.iceRung, 0, 6)] * A;
                m.am = lerpf (1.0f, std::min (1.0f, x / 14.0f) * clamp01 ((P.iceGap - x) / 12.0f) * std::exp (-std::max (0.0f, x - 60.0f) / 900.0f) * (1.0f - 0.07f * (float) P.iceRung), A);
            }
        }
        else if ((fam == WINDS && t == tech::W_COLOUR) || (fam == BRASS && t == tech::B_COLOUR))
        {   // the same note, two fingerings: one darker and a little flat
            const float sq = std::tanh (4.0f * fastSinCycles ((float) (P.trillPhase - std::floor (P.trillPhase))));
            const float in = smoothstep ((tOn - 80.0f) / 160.0f);
            m.cents = 8.0f * A * sq * in; m.noise = 1.0f + 0.5f * A * (0.5f - 0.5f * sq) * in;
            if (const int w = blownKin (P); w >= players::FLUTE && w <= players::BASSOON) { m.finger = A * (0.5f - 0.5f * sq) * in; m.am = 1.0f - 0.34f * m.finger; }   // (measured)
            else { m.bite = 0.42f * A * (0.5f + 0.5f * sq) * in; m.am = 1.0f - 0.20f * A * (0.5f - 0.5f * sq) * in; }
        }
        else if (fam == WINDS && t == tech::W_WHISTLE)
        {   // barely blown: the note keeps slipping away. Every third player adds the other half of a multiphonic
            const float r = P.growlV;
            if (P.chair % 3 == 2) { static const float iv[4] = { 10.7f, -13.4f, 6.45f, 15.55f }; m.semis = iv[P.seed % 4u] * (A > 0.05f ? 1.0f : 0.0f); m.am = lerpf (1.0f, 0.42f * (1.0f + 0.5f * r), A); }
            else m.am = 1.0f - A * (0.35f + 0.45f * r) * 0.8f;
            m.cents = 7.0f * A * r;
        }
        else if (const int fixedIv = trillInterval (fam, t))
        {   // each player trills at their own speed: the section shimmers instead of ticking
            const int iv = ch (TRILLS) == texture::SMART ? smartTrill (P.lastTarget, fixedIv) : fixedIv;
            const float sn = fastSinCycles ((float) (P.trillPhase - std::floor (P.trillPhase)));
            const float sq = std::tanh (5.0f * (huqin (P.sec) ? sn - 0.28f : sn));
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
            const float ripMs = lerpf (60.0f + 340.0f * (1.0f - rateN), 60.0f + 900.0f * P.hand, handX);
            const float x = clamp01 (tOn / ripMs);
            const float r = std::pow (1.0f - smoothstep (x), 1.5f);
            m.semis = -lerpf (3.0f + 9.0f * A, 1.5f + 13.0f * P.hand, handX) * r;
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
    // How much of a section is synth: Character for everyone, and what the section adds to it or takes away
    float synthAmt (int s) const { return clamp01 ((pe[CHARACTER] - 0.5f) * 2.0f + (pe[kSyIndex[s]] - 0.5f) * 2.0f); }
    // How much of its behaviour is a synth's: no breath, no scrape, no crooked starts. A note that is only partly synth keeps most of the player
    float synthManner (int s) const { return ch (SYNLAY) == synth::BLEND ? synthAmt (s) : 0.35f * synthAmt (s); }
    float orchAmt() const { return clamp01 ((0.5f - pe[CHARACTER]) * 2.0f); }
    float lifeMul() const { return synth::intensity (pe[INTENSITY]); }

    // What the synth does with one note: how much of it there is just now, and where
    struct Voicing
    {
        int layer = synth::BLEND; float amt = 0.0f, now = 0.0f, manner = 0.0f, splitHz = 0.0f;   // now: while one takes over from the other
        float path = 0.0f, cut = 1.0f, cutOct = 0.0f, reso = 0.0f, env = 0.0f, follow = 0.5f, atk = 3.0f, dec = 100.0f, sus = 0.0f, rel = 100.0f;
        float unfoldS = 0.0f, stretch = 0.0f, scatter = 0.0f; synth::Circuit circuit;
    };
    const float* waveRoot (int which) const { return which >= synth::kWaves ? drawnRoot : synth::waves().root[std::max (0, which)]; }

    Voicing voicing (const Slot& P, int s, const float* src, float tBow)
    {
        Voicing Y; const float point = rt.value (SYNPOINT, p[SYNPOINT], src);
        Y.layer = ch (SYNLAY); Y.amt = synthAmt (s);
        if (rt.targets (kSyIndex[s])) Y.amt = clamp01 ((pe[CHARACTER] - 0.5f) * 2.0f + (rt.value (kSyIndex[s], p[kSyIndex[s]], src) - 0.5f) * 2.0f);
        Y.now = Y.amt; Y.manner = Y.layer == synth::BLEND ? Y.amt : 0.35f * Y.amt;
        if (Y.layer == synth::REAL_START || Y.layer == synth::SYNTH_START)
        {   // tBow since the note began; a note joined to the last one is already half way there
            const float T = synth::pointMs (point), x = smoothstep ((tBow + (P.soft ? 0.5f * T : 0.0f) - 0.12f * T) / T);
            Y.now = Y.amt * (Y.layer == synth::REAL_START ? x : 1.0f - x); Y.manner = Y.now;
        }
        else if (Y.layer == synth::REAL_LOWS || Y.layer == synth::SYNTH_LOWS) Y.splitHz = synth::pointHz (point);
        const uint32_t seat = hash32 ((uint32_t) (s * 31 + P.chair) + 0x5EA7u);
        if (pe[AGE] > 0.001f || pe[FAULTS] > 0.001f || pe[SAG] > 0.001f) Y.circuit = synth::circuit (seat, P.pitch, pe[AGE], pe[FAULTS], pe[SAG], mainsS, nowMs);
        const float spread = rt.value (WSPREAD, p[WSPREAD], src);
        Y.path = rt.value (WPOS, p[WPOS], src) + (rt.value (kWpIndex[s], p[kWpIndex[s]], src) - 0.5f) * 2.0f + Y.circuit.path;
        if (spread > 0.001f)   // nobody at quite the same point, and nobody standing still there
            Y.path += spread * (0.8f * (2.0f * hashUnit (seat + 3u) - 1.0f) + 0.25f * fastSinCycles ((float) std::fmod (nowMs / (7000.0 + 6000.0 * hashUnit (seat + 4u)) + hashUnit (seat + 5u), 1.0)));
        Y.path = clamp01 (Y.path);
        Y.cut = rt.value (CUTOFF, p[CUTOFF], src); Y.reso = clamp01 (rt.value (RESO, p[RESO], src) + Y.circuit.reso * (pe[RESO] > 0.0f ? 1.0f : 0.5f));
        Y.env = clamp01 (rt.value (FENV, p[FENV], src) + (rt.value (kFeIndex[s], p[kFeIndex[s]], src) - 0.5f) * 2.0f);
        Y.cutOct = (rt.value (kFcIndex[s], p[kFcIndex[s]], src) - 0.5f) * 8.0f; Y.follow = pe[FKEY];
        Y.atk = synth::attackMs (rt.value (FATT, p[FATT], src)) * Y.circuit.time; Y.dec = synth::decayMs (rt.value (FDECAY, p[FDECAY], src)) * Y.circuit.time;
        Y.sus = rt.value (FSUS, p[FSUS], src); Y.rel = synth::releaseMs (rt.value (FREL, p[FREL], src)) * Y.circuit.time;
        Y.unfoldS = synth::unfoldS (rt.value (UNFOLD, p[UNFOLD], src)); Y.stretch = synth::stretchPower (rt.value (STRETCH, p[STRETCH], src)); Y.scatter = rt.value (SCATTER, p[SCATTER], src);
        return Y;
    }

    // Lays the wave over, under or after the instrument, lets the harmonics arrive in turn, and filters what there is.
    void shapeSynth (SpecOut& sp, float f0, const Slot& P, float tStroke, float tOn, const Voicing& Y, const float* ratio, bool onlyWave)
    {
        const int K = sp.K; alignas (32) float w[kMaxPartials];
        if (Y.amt > 0.001f)
        {
            const float* a = waveRoot (ch (WAVE)); const float* b = waveRoot (ch (WAVEB));
            const float pW = synth::between (a, b, Y.path, K, w);
            float pIn = 0.0f; for (int k = 0; k < K; ++k) pIn += sp.a[k] * sp.a[k];
            const float norm = pW > 0.0f ? std::sqrt (pIn / pW) : 0.0f;
            if (onlyWave) for (int k = 0; k < K; ++k) sp.a[k] = w[k] * norm;   // beside a plucked string, which sounds by itself
            else switch (Y.layer)
            {
                case synth::REAL_LOWS: case synth::SYNTH_LOWS:
                {
                    const float dir = Y.layer == synth::REAL_LOWS ? 1.0f : -1.0f, l0 = fastLog2 (f0 / Y.splitHz); const auto& L = logTable();
                    for (int k = 0; k < K; ++k) sp.a[k] = lerpf (sp.a[k], w[k] * norm, Y.amt * smoothstep (0.5f + dir * (l0 + L.log2k[k + 1]) * 1.1f));
                    break;
                }
                case synth::TOGETHER: { const float g = 1.0f / std::sqrt (1.0f + 0.7f * Y.amt * Y.amt); for (int k = 0; k < K; ++k) sp.a[k] = (sp.a[k] + w[k] * norm * Y.amt) * g; break; }
                default: for (int k = 0; k < K; ++k) sp.a[k] = lerpf (sp.a[k], w[k] * norm, Y.now); break;
            }
            sp.noise *= 1.0f - (Y.layer == synth::BLEND ? Y.now : 0.0f);
        }
        if (Y.unfoldS > 0.0f)
        {
            const uint32_t who = hash32 ((uint32_t) (P.sec * 31 + P.chair) + 0xF01Du);
            synth::unfold (ch (UNFWAY), 0.001f * tOn + (P.soft ? 0.3f * Y.unfoldS : 0.0f), Y.unfoldS * (0.88f + 0.24f * hashUnit (who + 1u)), who, K, sp.a);
        }
        const int type = ch (FTYPE);
        const bool open = Y.cut > 0.995f && Y.env < 0.001f && Y.cutOct > -0.01f && type != synth::VOWEL;
        if (! open)
        {   // the corner follows the key and the velocity; the envelope opens it at the start of each note or stroke
            const float r = f0 / 261.6f, low = Y.follow <= 0.5f ? 0.25f : 0.25f * std::pow (0.2f, 2.0f * Y.follow - 1.0f);
            float oct = 1.5f * (P.velocity - 0.6f) + Y.cutOct + Y.circuit.cut, e = 0.0f;
            if (Y.env > 0.001f) e = Y.env * synth::envelope (tStroke, P.released ? (float) (nowMs - P.releaseMs) : -1.0f, Y.atk, Y.dec, Y.sus, Y.rel);
            oct += (type == synth::HP24 ? -7.0f : 7.0f) * e;
            const float fc = clampf (synth::cutoffHz (Y.cut) * std::pow (std::max (low, r), Y.follow) * std::pow (2.0f, oct), 12.0f, 0.49f * sr);
            synth::filter (type, fc, Y.reso, clamp01 (Y.cut + 0.11f * oct) * 5.0f, ratio, f0, K, sp.a);
        }
        if (Y.stretch <= 0.0f) return;   // what has wandered above the highest pitch there is
        for (int k = K - 1; k >= 0; --k) { const float f = ratio[k] * f0 / sr; if (f < 0.42f) break; sp.a[k] *= 1.0f - smoothstep ((f - 0.42f) / 0.045f); }
        while (sp.K > 1 && ratio[sp.K - 1] * f0 > 0.465f * sr) --sp.K;
    }

    // ------------------------------------------------------------ layers by dynamics (arranger off)
    // Strings play from pp, woodwinds join around mp, horns at mf, low brass and trumpets at f,
    // fading in as you play harder. The softest section in the chosen orchestra always plays.
    float layerGain (int s, float dyn) const
    {
        static constexpr float kEnter[kNumSections] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.34f, 0.48f, 0.68f, 0.6f, 0.0f };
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
            const float rate = (3.0f + 7.0f * speed) * (0.86f + 0.28f * hashUnit (P.seed + 93)) * P.rate;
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

    // The next note of the scale above or below; the ethnic orchestras decorate with their five-note scale.
    int neighbour (int note, int dir, bool five) const
    {
        const auto k = keyNow();
        const bool minor = k.scale == harmony::MINOR || k.scale == harmony::DORIAN || k.scale == harmony::HARMONIC_MINOR;
        for (int i = 1; i <= 4; ++i)
        {
            const int deg = harmony::degreeOf (harmony::pcOf (note + dir * i), k);
            if (deg < 0) continue;
            if (five && (minor ? (deg == 1 || deg == 5) : (deg == 3 || deg == 6))) continue;
            return dir * i;
        }
        return 2 * dir;
    }

    // is this line the tune? (the highest key held) Only the tune gets rolls, a chord under it stays quiet
    bool isTune (const Voice& V) const
    {
        if (V.src < 0 || V.src >= kHeldMax) return true;
        for (const auto& h : held) if (h.live() && ! h.takenOver && h.note > held[V.src].note) return false;
        return true;
    }

    // Ornaments. An instrument's own habits (Playing style) are shared by its whole section; loose unison
    // gives every desk its own version of the melody. Returns the momentary offset in semitones.
    // One of the four voices of the choir
    bool sings (int s) const { const int id = sec[s].dom; return id != world::SYMPHONIC && world::def (id).kind == world::K_VOICE && world::def (id).tract >= 0 && world::def (id).tract < 4; }
    // how long a finger slides over d semitones: 160 ms for a whole tone, 280 for a fifth, a third slower on the way down
    static float huSlide (float d, bool up, float T, float D, float r) { return (112.0f + 24.0f * std::min (d, 12.0f)) * (up ? 1.0f : 1.3f) * (0.55f + 0.45f * std::min (2.0f, T / 104.0f)) * (0.85f + 0.4f * D) * (0.8f + 0.45f * r); }

    // The Chinese fiddles slide, shake and turn the bow in their own ways, measured from the Erhu Playing Technique Dataset
    bool huqin (int s) const { const int id = sec[s].dom; if (id == world::SYMPHONIC) return false; const auto& d = world::def (id); return d.orn == world::O_HUQIN && d.kind == world::K_BOWED; }

    // The guqin: the left hand makes half of the music, on a string that was plucked long before. Its slides and four vibratos are measured (GuqinSonGest)
    bool guqin (int s) const { return sec[s].dom == world::GUQIN; }
    // open strings, C to d: they ring longest, and no finger is there to slide or shake
    static bool openString (int note, uint32_t who) { return note <= 36 || note == 38 || note == 41 || note == 43 || note == 45 || ((note == 48 || note == 50) && hashUnit (who + 3u) < 0.5f); }
    bool openNow (const Slot& P, int s, const Voice& V) const { return guqin (s) && openString (V.target, hash32 (V.srcOrder * 193u + (uint32_t) s * 31u)); }

    float ornament (Slot& P, int s, const Voice& V, float dt, bool allowed, float& db)
    {
        auto& S = sec[s];
        const auto& d = world::def (S.dom);
        const bool eth = S.dom != world::SYMPHONIC;
        const float het = pe[HETERO], idiom = eth ? pe[IDIOM] : 0.0f;
        const int kind = eth ? d.orn : (S.fam == STRINGS ? world::O_HUQIN : S.fam == WINDS ? world::O_FLUTE : world::O_REED);
        // plain, huqin, flute, reed, pluck, voice, steppe, balkan, nordic, indian, maqam
        static const float ownWay[world::kOrns] = { 0.0f, 0.30f, 0.42f, 0.34f, 0.0f, 0.30f, 0.40f, 0.42f, 0.46f, 0.50f, 0.46f, 0.50f, 0.45f, 0.20f, 0.50f };   // how readily each kind decorates by itself
        static const float smooth[world::kOrns] = { 10.0f, 15.0f, 6.0f, 11.0f, 5.0f, 24.0f, 12.0f, 9.0f, 8.0f, 26.0f, 10.0f, 4.5f, 34.0f, 8.0f, 7.0f };
        static const float graceMs[world::kOrns] = { 60.0f, 72.0f, 46.0f, 62.0f, 50.0f, 110.0f, 58.0f, 62.0f, 52.0f, 105.0f, 58.0f, 50.0f, 150.0f, 62.0f, 54.0f };
        const bool five = eth && S.own >= 0 && S.own <= world::LONGSONG;   // the Chinese and Mongolian orchestras think in five notes
        const uint32_t key = hash32 (V.srcOrder * 2654435761u + (uint32_t) V.target * 131u) | 1u;
        const int desk = P.chair / 3;
        const uint32_t kS = hash32 (key + (uint32_t) s * 71u), kD = hash32 (kS + (uint32_t) desk * 977u + 13u);
        const float calm = 1.0f - 0.85f * playFast;
        const int note = V.target;
        const bool hu = eth && huqin (s), qin = guqin (s); const float way = hu ? 0.48f : qin ? 0.62f : ownWay[kind];
        auto step = [&] (float semis, float ms, float tau = 0.0f) { if (P.ornN < 8) { P.ornSeg[P.ornN] = semis; P.ornTau[P.ornN] = tau; P.ornDur[P.ornN++] = ms; } };   // tau: how gradually it goes there, ms
        auto figureOf = [&] (uint32_t k, bool start)
        {   // which decoration, and at what pace
            const float up = (float) neighbour (note, 1, five), dn = (float) neighbour (note, -1, five);
            const float g = graceMs[kind] * (0.8f + 0.5f * hashUnit (k + 3)), r = hashUnit (k + 2);
            P.ornN = 0; P.ornT0 = nowMs; ++P.ornCount; P.ornBow = 0; P.ornAt = -1; P.ornBack = 0.0f;
            if (hu)
            {
                const float u = hashUnit (k + 4), v = hashUnit (k + 5), quick = 1.0f - 0.35f * playFast; const bool third = five && r > 0.5f;
                if (start)
                {
                    if (r < 0.30f) { step (0.0f, (90.0f + 60.0f * v) * quick); step (up, 45.0f, 7.0f); P.ornBack = 8.0f; }                                 // one quick shake just after the start
                    else if (r < 0.56f) { step (third ? dn - 1.0f : dn, 50.0f + 60.0f * v, 1.0f); P.ornBack = 42.0f + 18.0f * u; }                           // up into it, in a sixth of a second
                    else if (r < 0.80f) { step (up + (u > 0.6f ? 1.0f : 0.0f), 70.0f + 60.0f * v, 1.0f); P.ornBack = 62.0f + 34.0f * u; }                      // down into it, slower
                    else { const float w = (110.0f + 50.0f * v) * quick; step (0.0f, w); step (0.0f, w); step (0.0f, 60.0f); P.ornBow = 6u; }                  // the bow turns twice more, quickly
                    return;
                }
                if (r < 0.40f) { step (-1.3f - 1.3f * u * u, 105.0f + 30.0f * v, 38.0f); P.ornBack = 14.0f; }                                              // the finger rolls back and returns at once
                else if (r < 0.62f) { step (-1.35f - 0.3f * u, 330.0f + 90.0f * v, 150.0f); P.ornBack = 22.0f; }                                          // the same, slowly, late in a long note
                else if (r < 0.86f) { step (up, 45.0f, 7.0f); step (0.0f, 48.0f, 7.0f); if (v > 0.55f) { step (up, 45.0f, 7.0f); } P.ornBack = 8.0f; }       // a short shake
                else { const float a = -2.5f - 0.6f * u; step (a, 230.0f + 60.0f * v, 82.0f); step (0.0f, 80.0f, 15.0f); step (a, 210.0f, 60.0f); P.ornBack = 16.0f; }   // sliding down on one finger, caught by another
                return;
            }
            if (qin)
            {
                const float u = hashUnit (k + 4), v = hashUnit (k + 5), quick = 1.0f - 0.4f * playFast;
                if (openNow (P, s, V)) return;
                if (start)
                {
                    if (r < 0.40f) { step (u < 0.3f ? -1.0f : dn, 10.0f, 0.3f); P.ornBack = (v < 0.6f ? 55.0f + 60.0f * v : 60.0f + 330.0f * v * v) * quick; }      // chuo: plucked while the finger is already on its way up
                    else if (r < 0.60f) { step (u < 0.3f ? 1.0f : up, 10.0f, 0.3f); P.ornBack = (60.0f + 120.0f * v) * quick; }                                    // zhu: the same from above
                    else if (r < 0.84f) { step (dn, (150.0f + 190.0f * v) * quick, 0.3f); P.ornBack = 42.0f + 25.0f * u; }                                         // plucked on the note below, then drawn up
                    else { step (0.0f, 170.0f + 90.0f * v); step (up, 95.0f, 24.0f); P.ornBack = 26.0f; }                                                         // zhuang: up and back at once
                    return;
                }
                if (r < 0.50f) { step (up + (u > 0.75f ? 1.0f : 0.0f), 300.0f + 220.0f * v, 62.0f); P.ornBack = 72.0f; }                                          // jin, fu: on to the next note and home again
                else if (r < 0.75f) { step (dn, 260.0f + 160.0f * v, 70.0f); P.ornBack = 80.0f; }
                else { step (up, 95.0f, 24.0f); step (0.0f, 110.0f, 24.0f); if (v > 0.5f) step (up, 95.0f, 24.0f); P.ornBack = 28.0f; }
                return;
            }
            if (S.own == world::DIZI)
            {   // measured on ten players (CBFdataset): grace notes from a third to a sixth above, runs over the open holes, a finger that uncovers its hole slowly
                const float u = hashUnit (k + 4), v = hashUnit (k + 5);
                auto run = [&] (int from, int n, float ms) { int at = note + from; for (int i = 0; i < n; ++i) { step ((float) (at - note), ms, 2.5f); at += neighbour (at, from > 0 ? -1 : 1, five); if ((from > 0) == (at <= note)) break; } P.ornBack = 3.0f; };
                if (start)
                {
                    if (r < 0.46f) { step (u < 0.45f ? 5.0f : u < 0.75f ? (float) neighbour (note, 1, false) + (float) neighbour (note + neighbour (note, 1, false), 1, false) : u < 0.9f ? 7.0f : 9.0f, 42.0f + 24.0f * v, 2.5f); P.ornBack = 3.0f; }
                    else if (r < 0.60f && playFast < 0.4f) run (u < 0.6f ? 14 + (int) (8.9f * v) : 9, 8, 44.0f + 10.0f * v);                        // liyin: down from high above
                    else if (r < 0.67f && playFast < 0.4f) run (-7, 5, 48.0f);                                                                      // and up from below
                    else if (r < 0.90f) { step (-1.1f - 0.9f * u, 30.0f + 40.0f * v, 1.0f); P.ornBack = 70.0f + 40.0f * u; }
                    else { for (int i = 0; i < 3; ++i) { step (up, 72.0f, 4.0f); step (0.0f, 72.0f, 4.0f); } P.ornBack = 4.0f; }
                    return;
                }
                if (r < 0.62f) { for (int i = 0; i < 3 + (u > 0.5f ? 1 : 0); ++i) { step (up, 73.0f, 4.0f); step (0.0f, 73.0f, 4.0f); } P.ornBack = 4.0f; }   // a trill, 6.8 a second
                else if (r < 0.85f) { step (5.0f, 44.0f, 2.5f); P.ornBack = 3.0f; }                                                                  // one stroke of a finger
                else { step (-0.9f - 0.6f * u, 170.0f + 60.0f * v, 70.0f); P.ornBack = 60.0f; }
                return;
            }
            if (kind == world::O_IRISH)
            {   // measured on the flute: a cut takes about 50 ms, a strike about 40; the fingers move at once
                const float e = eighthMs(), cut = std::min (50.0f, 0.38f * e), tap = std::min (40.0f, 0.30f * e);
                const float third = up + (float) neighbour (note + (int) up, 1, false);
                if (start) { if (r < 0.72f) step (third, cut); else step (dn, tap); return; }
                const bool bowed = d.kind == world::K_BOWED, low = note <= 64 && (S.src == world::PIPES || d.kind == world::K_FLUTE);
                if (low && r < 0.7f)
                {   // cran: on the lowest notes there is nothing to strike, so three different cuts instead
                    const float gap = std::max (30.0f, 0.5f * e - cut);
                    step (7.0f, cut); step (0.0f, gap); step (4.0f, cut); step (0.0f, gap); step (5.0f, cut);
                }
                else if (bowed && r < 0.38f) { P.ornBow = 7u; for (int i = 0; i < 3; ++i) step (0.0f, e / 3.0f); }   // treble: three quick bows
                else { step (third, cut); step (0.0f, e - cut); step (dn, tap); }                                      // roll: cut, note, strike
                return;
            }
            if (kind == world::O_KOREAN)
            {
                if (start && (P.prevNote > note || r < 0.4f)) step (1.0f + 0.6f * hashUnit (k + 4), g);               // the breaking tone: from above, sinking in
                else if (start) step (-1.0f - 0.8f * hashUnit (k + 4), g * 0.7f);
                else if (r < 0.5f) { step (0.8f * up, g * 1.7f); }                                                     // pushed up and let go
                else { step (up, g * 0.55f); step (0.0f, g * 0.5f); }                                                  // a quick turn of the string
                return;
            }
            if (kind == world::O_BALKAN)
            {   // a catch in the throat: one or two very quick notes above, never slower
                if (r < 0.55f) { if (! start) step (0.0f, 8.0f); step (up, g); }
                else { step (up, g * 0.85f); step (0.0f, g * 0.9f); step (up, g * 0.8f); }
                return;
            }
            if (kind == world::O_CARPATHIAN)
            {
                if (S.src == world::FUJARA)
                {   // rozfuk: the player blows hard and lets the note fall down through the overtones of the pipe. Prefuk: a short leap up into one of them
                    static const float over[6] = { 28.0f, 24.0f, 19.02f, 15.86f, 12.0f, 7.02f };
                    if (start && r < 0.62f) { for (int i = r < 0.3f ? 0 : 1; i < 6; ++i) step (over[i], g * (0.85f + 0.12f * (float) i)); }
                    else { step (12.0f, g * 1.1f); step (0.0f, g * 0.9f); if (r > 0.7f) { step (19.02f, g * 0.8f); step (12.0f, g * 0.7f); } }
                    return;
                }
                if (start && r < 0.40f) step (up, g * 0.9f);                                               // struck from above
                else if (start && r < 0.55f) { step (dn, g * 0.8f); step (0.0f, g * 0.7f); step (up, g * 0.7f); }
                else if (r < 0.80f) { for (int i = 0; i < 3; ++i) { step (up, g * 0.8f); step (0.0f, g * 0.75f); } }   // a tight shake
                else { step (up, g); step (0.0f, g * 0.9f); step (dn, g * 0.9f); }
                return;
            }
            if (kind == world::O_NORDIC)
            {   // triplet turns with the finger, the drone going on underneath
                if (r < 0.45f) { step (up, g); step (0.0f, g); step (dn, g * 0.9f); }
                else if (r < 0.75f) { step (0.0f, g * 0.8f); step (up, g); }
                else { step (up, g * 0.8f); step (0.0f, g * 0.8f); step (up, g * 0.8f); }
                return;
            }
            if (kind == world::O_INDIAN)
            {
                if (start && r < 0.42f) step (r < 0.21f ? up : dn, g * 1.3f);                              // kan: a touch of the next note
                else if (r < 0.72f) { for (int i = 0; i < 4; ++i) step ((i & 1) ? 0.0f : (r < 0.57f ? dn : up) * 0.9f, g * 0.95f); }   // gamak: a heavy shake
                else { step (up, g); step (0.0f, g); step (dn, g); }                                       // murki
                return;
            }
            if (kind == world::O_MAQAM)
            {
                if (start && r < 0.35f) step (up, g);
                else if (r < 0.75f) { for (int i = 0; i < 3; ++i) { step (up, g * 0.75f); step (0.0f, g * 0.75f); } }   // a short trill
                else { step (up, g); step (0.0f, g * 0.9f); step (dn, g); step (0.0f, g * 0.6f); }
                return;
            }
            if (start && r < 0.36f) step (up, g);
            else if (start && r < 0.62f) step (dn, g);
            else if (r < 0.80f) { if (start) step (0.0f, g * 0.7f); step (up, g * 0.8f); step (0.0f, g * 0.8f); if (kind == world::O_STEPPE || kind == world::O_FLUTE) { step (up, g * 0.8f); step (0.0f, g * 0.6f); } }
            else { step (up, g); step (0.0f, g * 0.9f); step (dn, g); }
        };
        if (allowed && key != P.noteKey)
        {
            const bool first = P.noteKey == 0;
            P.noteKey = key; P.noteMs = first ? P.onsetMs : nowMs; P.ornN = 0; P.ornNext = -1.0; P.songT0 = -1.0;
            if (! (first && P.soft))
            {
                if (kind == world::O_IRISH && P.prevNote == note && idiom > 0.02f) figureOf (kS + 1u, true);   // the same note again is separated by a cut
                else if (hashUnit (kS) < idiom * 1.5f * way * (kind == world::O_IRISH ? (isTune (V) ? 1.0f : 0.3f) * (1.0f - 0.4f * playFast) : calm)) figureOf (kS + 1u, true);
                else if (hashUnit (kD) < 0.8f * het * calm) figureOf (kD + 1u, true);
            }
            P.prevNote = note;
        }
        // on held notes: a turn now and then
        const float tNote = (float) (nowMs - P.noteMs);
        if (allowed && kind == world::O_IRISH && P.ornN == 0 && idiom + het > 0.01f)
        {   // a note held longer than an eighth is broken up into a roll, in time with the music
            if (P.ornNext < 0.0) P.ornNext = nowMs + nextEighthMs (P.noteMs, tNote < 1.0f ? 0.7 * eighthMs() : 1.9 * eighthMs()) + 6.0 * (hashUnit (P.seed + 91) - 0.5);
            else if (nowMs >= P.ornNext)
            {
                P.ornNext = -1.0;
                const uint32_t rk = (hashUnit (kD + 77u) < het ? kD : kS) + P.ornCount * 31u + 40u;
                if (hashUnit (rk + 9u) < (0.25f + 0.75f * std::max (idiom, het)) * (isTune (V) ? 1.0f : 0.1f)) figureOf (rk, false); else ++P.ornCount;
            }
        }
        else if (allowed && P.ornN == 0 && P.songT0 < 0.0 && tNote > 450.0f)
        {
            if (P.ornNext < 0.0)
            {
                const uint32_t c = P.ornCount * 4099u;
                double at = 1.0e18;
                if (idiom > 0.0f && qin) at = P.ornCount < 4u && hashUnit (kS + 6u) < 1.1f * idiom ? 420.0 + 900.0 * hashUnit (kS + c + 5u) : 1.0e18;   // (while the string still rings)
                else if (idiom > 0.0f && way > 0.0f) at = 900.0 + (1.0 - 0.6 * idiom) * 4500.0 * (0.3 + 1.4 * hashUnit (kS + c + 5u)) / (2.5 * way);
                if (het > 0.0f) at = std::min (at, 350.0 + (3400.0 - 2700.0 * het) * (0.25 + 1.5 * hashUnit (kD + c + 9u)));
                P.ornNext = nowMs + (at > 1.0e17 ? 1.0e18 : at - (P.ornCount == 0 ? 450.0 : 0.0));
            }
            if (nowMs >= P.ornNext)
            {
                P.ornNext = -1.0;
                if (S.own == world::LONGSONG && hashUnit (kS + P.ornCount + 21u) < 0.7f) { P.songT0 = nowMs; P.songLen = (4.0f + 5.0f * hashUnit (kS + P.ornCount + 22u)) / 6.1f * 1000.0f; ++P.ornCount; }
                else figureOf ((het > 0.0f ? kD : kS) + P.ornCount * 31u + 40u, false);
            }
        }
        float target = 0.0f, tau = 0.0f;
        if (P.ornN > 0)
        {
            float t = (float) (nowMs - P.ornT0); int i = 0;
            while (i < P.ornN && t >= P.ornDur[i]) t -= P.ornDur[i++];
            if (i >= P.ornN) P.ornN = 0; else { target = P.ornSeg[i]; tau = P.ornTau[i]; }
            if (P.ornN > 0 && i != P.ornAt) { P.ornAt = i; if ((P.ornBow >> i) & 1u) { P.bowAt = nowMs; P.strikeMs = nowMs; } }
        }
        if (const float tb = (float) (nowMs - P.bowAt); tb < 60.0f)
        {   // the bow turns round: a moment of nothing, then it bites
            db -= 16.0f * fastExp (-tb / 9.0f);
        }
        if (P.released) { target = 0.0f; P.ornN = 0; }
        P.ornS += (target - P.ornS) * (1.0f - std::exp (-dt / (tau > 0.0f ? tau : target == 0.0f && P.ornBack > 0.0f ? P.ornBack : smooth[kind])));
        if (std::fabs (P.ornS) < 1.0e-3f && target == 0.0f) P.ornS = 0.0f;
        float o = P.ornS;
        if (P.songT0 >= 0.0)
        {   // the Mongolian trill: 6.1 a second, 3.7 semitones wide, loudest where the pitch is lowest
            const float t = (float) (nowMs - P.songT0);
            if (t > P.songLen || P.released) P.songT0 = -1.0;
            else
            {
                const float w = smoothstep (t / 160.0f) * smoothstep ((P.songLen - t) / 160.0f) * (0.6f + 0.4f * hashUnit (P.seed + 61));
                const float x = 0.5f - 0.5f * fastSinCycles (std::fmod (t * 0.001f * 6.1f * (0.98f + 0.04f * hashUnit (P.seed + 60)) + 0.25f, 1.0f));
                o += 3.7f * x * w; db -= 5.0f * x * w;
            }
        }
        return o;
    }

    // The string of one plucked player: when it is struck, how hard, and how loud it comes out.
    void pluckPlayer (int idx, Slot& P, Section& S, const Voice& V, bool live, bool fig, float tStroke, float f0, float dyn, int tIdx, float tAmt, float tPos, float rateN, float db, float side, int n)
    {
        auto& st = strings[idx];
        const int s = P.sec;
        const bool own = isPlucked (s);
        bool hit = false; float force = 1.0f;
        auto d = pluckDef (s);
        // the buzzing bridge: the instrument's own in the middle of the control, on every string towards the top
        d.jaw = d.jaw * std::min (1.6f, 2.0f * pe[BUZZ]) + (d.jaw > 0.05f ? 0.0f : 0.7f * std::max (0.0f, 2.0f * pe[BUZZ] - 1.0f));
        const bool rain = tIdx == tech::S_PATTER, bounce = tIdx == tech::S_RICOCHET;
        const bool roll = own && live && (tIdx == tech::S_TREMOLO || tIdx == tech::S_REBOW || tIdx == tech::S_FROST || rain || bounce);
        // a tanpura is not played along with the tune: its four strings go round and round, slowly, by themselves
        const bool drone = S.src == world::TANPURA; const int str4 = P.chair % 4;
        if (drone) f0 *= str4 == 0 ? 1.0f : str4 == 1 ? 1.5f : 2.0f;
        if (P.strNew) { hit = ! P.soft; P.strNew = false; P.strTarget = V.sounding(); P.strStrike = P.strikeMs; P.rollN = 0; P.rollAt = nowMs + 90.0; P.fingerHz = P.fingerV = 0.0f; P.onString = false;
                        // loose unison: some players answer with an extra note
                        P.extraAt = own && live && ! roll && hashUnit (P.seed + 71) < pe[HETERO] * 0.75f ? nowMs + 140.0 + 260.0 * hashUnit (P.seed + 72) : -1.0; }
        if (live && V.sounding() != P.strTarget) { hit = ! P.onString; P.strTarget = V.sounding(); if (hit) P.pizzStart = nowMs; }
        P.onString = false;
        if (fig && P.strikeMs != P.strStrike) { hit = tStroke < 60.0f; P.strStrike = P.strikeMs; force = 0.85f + 0.35f * P.curAcc; }
        if (roll && ! hit && nowMs >= P.rollAt)
        {   // the wheel of the fingers: quick, nearly even, the thumb a little stronger
            static const float finger[5] = { 0.95f, 0.72f, 0.80f, 0.70f, 0.76f };
            hit = true; force = finger[P.rollN % 5] * (0.9f + 0.2f * hashUnit (P.seed + P.rollN)) * lerpf (0.6f, 1.0f, tAmt); ++P.rollN;
            P.pizzStart = nowMs;
        }
        if (roll && hit && rain) { force *= 0.35f + 0.4f * hashUnit (P.seed + P.rollN * 5u); P.rollAt = nowMs + (120.0f + 620.0f * hashUnit (P.seed + P.rollN * 3u)) * (1.4f - 0.8f * rateN); }
        else if (roll && hit && bounce)
        {   // a dropped plectrum
            const int k = (int) (P.rollN % 7u); force *= std::pow (0.86f, (float) k);
            P.rollAt = nowMs + (k == 6 ? 900.0f + 1900.0f * hashUnit (P.seed + P.rollN) : (70.0f + 120.0f * (1.0f - rateN)) * std::pow (0.84f, (float) k));
        }
        else if (roll && hit) P.rollAt = nowMs + 1000.0f / (d.rollHz * (0.6f + 0.8f * rateN)) * (0.93f + 0.14f * hashUnit (P.seed * 3u + P.rollN));
        float hz = f0;
        if ((S.src == world::BANJO || S.src == world::BOUZOUKI) && own && live && ! roll)
        {   // plectrum triplets: now and then a note is struck three times in the space of an eighth
            const float way = std::max (pe[IDIOM] * 0.55f, pe[HETERO] * 0.5f);
            const uint32_t who = hash32 (V.srcOrder * 7919u + (uint32_t) s * 97u + (pe[HETERO] > 0.02f ? (uint32_t) P.chair * 31u : 0u));
            if (hit) { P.tripN = hashUnit (who) < way * (1.0f - 0.5f * playFast) ? 2 : 0; P.tripAt = nowMs + (P.tripN > 0 ? eighthMs() / 3.0f : nextEighthMs (nowMs, 0.7 * eighthMs())); P.extraAt = -1.0; }
            else if (P.tripAt >= 0.0 && nowMs >= P.tripAt)
            {
                if (P.tripN > 0) { hit = true; force = P.tripN == 2 ? 0.72f : 0.88f; P.pizzStart = nowMs; P.tripAt = --P.tripN > 0 ? nowMs + eighthMs() / 3.0f : nowMs + nextEighthMs (nowMs, 1.8 * eighthMs()); }
                else { P.tripN = hashUnit (who + (uint32_t) (nowMs * 0.02)) < way * 0.6f ? 3 : 0; P.tripAt = P.tripN > 0 ? nowMs : nowMs + nextEighthMs (nowMs, 0.9 * eighthMs()); }
            }
        }
        if (S.src == world::CIMBALOM && own && live && ! roll && ! fig)
        {   // a long note on a cimbalom is kept alive with both sticks: a tremolo that grows out of it, softer than the stroke
            const uint32_t who = hash32 (V.srcOrder * 7919u + (uint32_t) s * 97u + 5u);
            if (hit) { P.tripN = 0; P.tripAt = hashUnit (who) < 1.5f * pe[IDIOM] ? nowMs + 380.0 + 260.0 * hashUnit (who + 1u) : -1.0; }
            else if (P.tripAt >= 0.0 && nowMs >= P.tripAt)
            {
                const float grown = smoothstep ((float) P.tripN / 14.0f), breath = 0.5f + 0.5f * fastSinCycles ((float) std::fmod (P.tripN / 46.0 + 0.75, 1.0));
                hit = true; force = (0.24f + 0.34f * grown * (0.55f + 0.45f * breath)) * ((P.tripN & 1) ? 0.9f : 1.0f) * (0.92f + 0.16f * hashUnit (who + (uint32_t) P.tripN * 3u)); ++P.tripN; P.pizzStart = nowMs;
                P.tripAt = nowMs + 1000.0 / (11.0 + 2.5 * hashUnit (who + 2u) + 1.5 * grown) * (0.93 + 0.14 * hashUnit (who + (uint32_t) P.tripN * 7u));
            }
        }
        if (drone && live)
        {
            const double every = 4300.0 + 420.0 * (double) (P.chair / 4), at = every * (0.25 * str4 + 0.125 * (P.chair / 4 % 2));
            if (hit) { P.rollAt = nowMs + at; hit = at <= 0.0; if (hit) P.rollAt = nowMs + every; P.extraAt = -1.0; }
            else if (nowMs >= P.rollAt) { hit = true; P.rollAt = nowMs + every * (0.985 + 0.03 * hashUnit (P.seed + ++P.rollN)); }
            force = 0.62f + 0.12f * hashUnit (P.seed + P.rollN * 3u);
        }
        if (P.extraAt >= 0.0 && nowMs >= P.extraAt)
        {
            P.extraAt = live && hashUnit (P.seed + (uint32_t) (nowMs * 0.01)) < pe[HETERO] * 0.6f ? nowMs + 170.0 + 500.0 * hashUnit (P.seed + (uint32_t) nowMs) : -1.0;
            hit = true; force *= 0.7f; P.pizzStart = nowMs;
        }
        if (hit && S.wPl > 0.0f)
        {
            const bool harm = (tIdx == tech::S_HARMONICS || tIdx == tech::S_ICE || tIdx == tech::S_FROST) && own;
            const float muted = own && tIdx == tech::S_PIZZ ? 0.35f + 0.65f * tAmt : own && (tIdx == tech::S_COLLEGNO || tIdx == tech::S_AIR) ? 1.0f : own && (tIdx == tech::S_DRAGGED || tIdx == tech::S_BEHIND) ? 0.5f * tAmt : 0.0f;
            const float soft = own && tIdx == tech::S_FLAUTANDO ? 0.6f * tAmt : own && (tIdx == tech::S_WHISPER || tIdx == tech::S_AIR) ? 0.75f * tAmt : own && rain ? 0.35f : 0.0f;
            const float vel = clamp01 ((0.15f + 0.75f * dyn + 0.5f * (P.velocity - 0.6f)) * force * (1.0f - soft));
            const float point = clamp01 (tPos - 0.4f * soft);
            if (S.src == world::GUQIN)
            {   // open strings ring longer; harmonics are touched lightly and ring like small bells
                if (openNow (P, s, V)) { d.t60 *= 1.15f; d.second *= 1.2f; d.softMs *= 0.5f; d.hardMs *= 0.5f; d.t60Hf *= 1.3f; d.nail *= 1.4f; }
                if (harm) { d.t60 *= 1.7f; d.t60Hf *= 1.6f; d.softMs *= 2.2f; d.hardMs *= 2.4f; d.nail *= 0.35f; }
            }
            if (own && tIdx == tech::S_BEHIND) while (hz < 1200.0f) hz *= 2.0f;
            if (harm) hz *= tIdx == tech::S_ICE ? 2.0f + std::floor (3.0f * hashUnit (P.seed + (uint32_t) nowMs)) : 2.0f;
            st.strike (d, hz, vel, force * (harm ? 0.6f : 1.0f), point, muted);
            P.strDb = db;
        }
        else if (! st.active) return;
        else st.setPitch (st.f0 > f0 * 1.7f ? f0 * 2.0f : f0, n);
        if (guqin (s))
        {   // the finger on the winding: a dry whisper, louder the faster it goes
            const float v = P.fingerHz > 0.0f && ! P.released ? 12.0f * std::fabs (fastLog2 (f0 / P.fingerHz)) * sr / (float) n : 0.0f; P.fingerHz = f0;
            P.fingerV += (std::min (v, 40.0f) - P.fingerV) * 0.35f; st.slides (P.fingerV > 1.6f ? 0.0155f * std::sqrt (P.fingerV - 1.6f) : 0.0f);
        }
        const float rel = P.released ? P.env / std::max (P.envAtRelease, 1.0e-6f) : 1.0f;
        // a struck string can't get louder by itself: the level is the one it was struck with
        const float g = side * 1.7f * fastDbToGain (P.strDb + d.level) * std::sqrt (S.wPl) * rel;
        P.strL = g * P.gainLT; P.strR = g * P.gainRT;
    }

    void updatePlayers (float dt)
    {
        const float motionAmt = 0.4f + 1.2f * pe[MOTION];
        const int cap = kCap();
        const bool mpe = mpeOn();
        float src[kSrcRoom];
        for (int s = 0; s < kNumSections; ++s)
        {
            sec[s].breathPhase += dt * 0.001 * (0.085 + 0.011 * s);
            sec[s].activeSlots = 0;
            sec[s].seatGain = kPlayerGain * kSecGain[s] * std::pow ((float) std::max (1, std::min (sec[s].seated, sec[s].perLine)), -0.35f);
        }
        const float swellT = conv::swellTimeS (pe[SWELLTIME]) * 1000.0f;
        if (std::memcmp (drawnFrom, &p[HM0], sizeof drawnFrom) != 0) { std::memcpy (drawnFrom, &p[HM0], sizeof drawnFrom); synth::drawn (drawnFrom, drawnRoot); }
        const int kinds = ch (SYNLAY) + 8 * ch (FTYPE) + 64 * ch (UNFWAY) + 256 * ch (WAVE) + 8192 * ch (WAVEB);
        if (kinds != synKinds) { if (synKinds >= 0) synSwitchMs = nowMs; synKinds = kinds; }
        const bool synSwitch = nowMs - synSwitchMs < 90.0;   // another wave or filter fades in, it doesn't jump
        {   // how much current everybody draws together
            float load = 0.0f; for (const auto& P : slots) if (P.active && P.started) load += P.loud;
            load = std::min (1.5f, load / 16.0f); mainsS += (load - mainsS) * (1.0f - std::exp (-dt / (load > mainsS ? 45.0f : 420.0f)));
        }
        const float vibDelay = conv::vibDelayMs (pe[VIBDELAY]);
        const float rangeDb = conv::rangeDb (pe[RANGE]);
        const float scoop = pe[SCOOP];
        const double beats = beatsNow();
        const float bm = beatMs();
        {
            bool on = false; for (const auto& v : sec[SO].v) on = on || v.active();
            soloPres += ((on ? 1.0f : 0.0f) - soloPres) * (1.0f - std::exp (-dt / 260.0f)); if (soloPres < 1.0e-4f) soloPres = 0.0f;
        }
        int sounding = 0;
        int newestStarted = -1; double newestOnset = -1.0;

        for (int idx = 0; idx < kSlots; ++idx)
        {
            Slot& P = slots[idx];
            P.airGT = P.airNT = 0.0f;
            if (! P.active) { silenceLane (idx); continue; }
            auto& S = sec[P.sec];
            ++S.activeSlots;
            const int s = P.sec;
            const int fam = S.fam;
            const Habits& H = S.hab;
            const bool str = isPlucked (s);   // a plucked instrument: its strings are modelled in Pluck.h
            Voice& V = S.v[P.voice];
            const bool live = ! P.released && V.active() && V.id == P.voiceId;

            // waiting for its entry
            if (! P.started)
            {
                P.delayMs -= dt;
                if (P.delayMs > 0.0f) { silenceLane (idx); continue; }
                P.started = true; P.onsetMs = nowMs; P.strikeMs = nowMs; P.pizzStart = nowMs; P.strNew = true;
                for (int q = 0; q < kLfos; ++q) { P.lfoRetrig[q] = lfoPhase[q] + pe[kLfoBase[q] + 3] * P.lfoOff[q]; lfoFrom[q] = lfoPhase[q]; }
                for (int e = 0; e < kEnvs; ++e) { P.me[e].trigger(); envG[e].trigger(); }
                P.fresh = true; playerSteps (P, V, live, dt);
                P.clickT = P.soft ? 1.0e9f : 0.0f;
                playerSources (P, src);
                const float f0 = midiToHz (tune.warp (notePitch (V)), settings.a4);
                if (P.soft)
                {
                    P.attackMs = P.handover ? 70.0f + 50.0f * hashUnit (P.seed + 18) : kJoinMs * (0.8f + 0.4f * hashUnit (P.seed + 18));
                }
                else
                {
                    const float lowness = 1.0f - kSections[s].rank / 4.0f;
                    int nHeld = 0; for (auto& h : held) nHeld += h.live() ? 1 : 0;
                    float atk = conv::attackMs (rt.value (ATTACK, p[ATTACK], src));
                    if (pe[AGE] > 0.001f) atk *= synth::circuit (hash32 ((uint32_t) (s * 31 + P.chair) + 0x5EA7u), P.pitch, pe[AGE], 0.0f, 0.0f, 0.0f, nowMs).attack;
                    if (ch (SHAPE) == 5 && V.id == P.voiceId && V.gesture) atk += conv::spreadMs (pe[SPREAD]);
                    atk += pe[WEIGHT] * (lowness * 180.0f + clamp01 ((nHeld - 1) / 5.0f) * 120.0f);
                    const float velAcc = pe[VEL] * (P.velocity - 0.6f) * 2.0f;
                    if (const auto* M = modelOf (P))
                    {   // as long as it takes on this instrument, at this height, this softly or loudly. A long attack stays what was asked for
                        const float hard = clamp01 (dynLive + 0.7f * (P.velocity - 0.6f)), natural = players::startMs (M->start, placeOf (P, *M), hard) / (0.68f * 100.0f);
                        atk *= std::pow (clampf (natural, 0.12f, 6.0f), 0.62f * std::min (1.0f, 130.0f / std::max (atk, 1.0f))) * clampf (1.0f - 0.2f * velAcc, 0.6f, 1.4f) * H.attack / S.attackRef;
                    }
                    else atk *= clampf (1.0f - 0.45f * velAcc, 0.4f, 1.6f) * H.attack * (sings (s) ? 0.62f + 0.9f * hashUnit (P.seed + 148) : 1.0f);
                    atk *= 1.0f - pe[SHORTS] * playFast * 0.85f;   // fast playing: detached strokes
                    if (look > 0 && V.src >= 0 && V.src < kHeldMax)
                    {   // a note known to be short starts like one
                        const double end = offTime (held[V.src]);
                        if (end > nowMs && end - nowMs < 420.0) atk = std::min (atk, 5.0f + 0.22f * (float) (end - nowMs));
                    }
                    if (P.role == world::R_DRONE) atk = 90.0f + 60.0f * hashUnit (P.seed + 69);
                    if (fam == STRINGS && S.techCur == tech::S_RICOCHET) atk = 3.0f;
                    if (S.dom == world::PORTATIVE) { const float u = hashUnit (hash32 ((uint32_t) std::lround (P.pitch) * 7919u + 0x0F9Au) + 2u); atk *= 0.8f + 2.4f * u * u; }   // some pipes speak at once, some take their time
                    P.attackMs = P.pluck ? (P.legno ? 0.8f : 1.5f) : std::max (2.0f, atk);
                    P.sfz = P.pluck || P.role == world::R_DRONE ? 0.0f : 2.0f * pe[SFORZ] * smoothstep ((P.velocity - 0.70f) / 0.30f) * (1.0f - 0.7f * H.steady);
                    if (P.sfz > 0.0f) P.attackMs *= 1.0f - 0.4f * std::min (1.0f, P.sfz);
                    P.accentDb = pe[VEL] * (P.velocity - 0.6f) * 12.0f + pe[SHORTS] * clamp01 ((P.velocity - 0.75f) / 0.25f) * 4.0f;
                    // how the note speaks: brass and winds lip or tongue up into pitch, strings catch the string
                    static const float scoopBase[3] = { 3.0f, 8.0f, 12.0f }, scoopVel[3] = { 7.0f, 18.0f, 30.0f }, scoopTau[3] = { 22.0f, 28.0f, 32.0f };
                    P.scoop0 = -(scoopBase[fam] + scoopVel[fam] * P.velocity) * scoop * 2.0f;
                    P.scoopTau = scoopTau[fam];
                    if (S.dom != world::SYMPHONIC && H.scoop > 0.0f)
                    {   // now and then the whole section comes up into a note from well below
                        const uint32_t nk = hash32 (V.srcOrder * 389u + (uint32_t) s * 57u);
                        if (hashUnit (nk) < H.scoop * pe[IDIOM] * (1.0f - 0.8f * playFast))
                        {
                            P.scoop0 = -(60.0f + 190.0f * hashUnit (nk + 1)) * (0.85f + 0.3f * hashUnit (P.seed + 44)) * (0.5f + H.scoop * 0.6f);
                            P.scoopTau = (38.0f + 50.0f * hashUnit (nk + 2)) * (0.9f + 0.2f * hashUnit (P.seed + 45));
                        }
                    }
                    if (sings (s))
                    {   // everyone lands a little beside the note, from below or from above, and finds it within a tenth of a second
                        const float u = hashUnit (P.seed + 145) + hashUnit (P.seed + 146) - 1.0f;
                        P.scoop0 = 0.45f * P.scoop0 + (100.0f * u + 2.0f) * std::min (1.8f, 0.3f + 2.0f * pe[HUMAN]); P.scoopTau = 38.0f + 45.0f * hashUnit (P.seed + 147);
                    }
                    if (P.role != world::R_MELODY) P.scoop0 = 0.0f;
                    P.blat = fam == BRASS ? clamp01 ((P.velocity - 0.55f) / 0.45f) * std::min (1.5f, scoop * 2.0f) : 0.0f;
                    P.scrape = fam == STRINGS && ! P.pluck ? clamp01 ((P.velocity - 0.45f) / 0.55f) : 0.0f;
                    P.tongue = fam != STRINGS ? (0.3f + 0.5f * P.velocity) * (fam == BRASS ? 1.0f : 0.7f) * H.tongue : 0.0f;
                }
                P.pizzTau = P.legno ? players::struckMs (f0, stringKin (P)) / 2.3f * 1.15f : players::pluckedMs (f0, stringKin (P)) / 2.3f * (0.85f + 0.65f * P.velocity);   // (a little longer than the dry recordings)
                if (str) { const auto d = pluckDef (s); P.pizzTau = 1.3f * 1000.0f / 6.9f * clampf (d.t60 * std::exp2 (-d.t60Pitch * std::log2 (f0 / 220.0f)), 0.25f, 12.0f); }
            }
            ++sounding;
            if (P.onsetMs > newestOnset) { newestOnset = P.onsetMs; newestStarted = idx; }
            if (live)
            {
                P.frozen[0] = V.bend; P.frozen[1] = V.press; P.frozen[2] = V.slide; P.frozen[3] = V.lift; P.frozen[4] = V.ji; P.frozen[5] = V.hasPress ? 1.0f : 0.0f;
                P.frozen[6] = V.hasSlide ? 1.0f : 0.0f; P.frozen[7] = V.moved; P.frozen[8] = V.shake; P.frozen[9] = clampf (V.bend / (float) mpeBendLive, -1.0f, 1.0f);
            }
            {
                const float sm = P.rnd.tick (randHzBlock * dt * 0.001f);
                P.rndValue = lerpf (P.rnd.p1, sm, mv (RND_SMOOTH));
            }
            if (rt.any) playerSteps (P, V, live, dt);
            playerSources (P, src);
            const float tOn = (float) (nowMs - P.onsetMs);

            // figure strokes
            const bool fig = S.figOn && ! P.released;
            if (P.strikeAt >= 0.0 && nowMs >= P.strikeAt)
            {
                P.strikeMs = P.strikeAt; P.strikeAt = -1.0; P.curAcc = P.strikeAcc; P.strokeFrom = P.env;
                if (P.pluck && S.figGate >= 0.5f) P.pizzStart = P.strikeMs;
            }
            const float tStroke = fig ? (float) (nowMs - P.strikeMs) : tOn;
            const int figPat = fig ? ch (kFigIndex[s]) : 0; const bool flows = figPat == figure::PORTATO || figPat == figure::BARIOLAGE;
            const float tBow = flows ? tOn : tStroke;   // since the bow last caught the string, or the breath began
            const float pedalT = figPat == figure::BARIOLAGE && S.seated >= 3 && P.chair % 3 == 1 && S.bariPedal >= 0 ? 1.0f : 0.0f;
            P.pedalS = pedalT;

            // modulated per-player values
            int tIdx = S.techCur, tPrev = S.techPrev; float tX = S.techX;
            float tAmt = rt.value (kTamtIndex[s], p[kTamtIndex[s]], src);
            float tPos = rt.value (kTposIndex[s], p[kTposIndex[s]], src);
            const float rateN = rt.value (kTrateIndex[s], p[kTrateIndex[s]], src);
            float tRate = conv::trateHz (rateN);
            {   // everybody follows the fader a little in their own way
                const float to = rt.value (OPEN, p[OPEN], src); P.hand = P.hand < 0.0f ? to : P.hand + (to - P.hand) * (1.0f - std::exp (-dt / (45.0f + 130.0f * hashUnit (P.seed + 211u))));
                const float oct = handX * (2.6f * std::sqrt (P.hand) - 2.4f + 0.1f * P.hand); P.rate = handX > 0.0f ? std::exp2 (oct) : 1.0f; P.slow = handX > 0.0f ? clamp01 (-oct / 2.4f) : 0.0f;
                if (fam == STRINGS) tRate *= P.rate;
            }
            float colour = (rt.value (COLOR, p[COLOR], src) - 0.5f) * 2.0f;
            float vibAmt = rt.value (VIB, p[VIB], src);
            const float air = rt.value (AIR, p[AIR], src);
            const float ens = rt.value (ENS, p[ENS], src);
            const float drift = rt.value (DRIFT, p[DRIFT], src) * motionAmt;
            const float breath = rt.value (BREATH, p[BREATH], src) * motionAmt;
            const float bowing = rt.value (BOWING, p[BOWING], src) * H.breaths;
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

            // long notes: what each player does while the note is simply held
            float lnAm = 1.0f, lnSemis = 0.0f; P.lnAir = 1.0f;
            if (ch (kLnIndex[s]) != longnote::STILL || ch (kLmIndex[s]) != longnote::STILL || P.ln[0].kind != longnote::STILL || P.ln[1].kind != longnote::STILL)
            {
                Ask ask { tIdx, tPrev, tX, tAmt, tPos, dyn, vibAmt };
                longNotes (P, S, s, fam, dt, live && ! fig && ! P.pluck && P.role == world::R_MELODY, press, ask);
                tIdx = ask.tech; tPrev = ask.prev; tX = ask.x; tAmt = ask.amt; tPos = ask.pos; dyn = ask.dyn; vibAmt = ask.vib; lnAm = ask.am; lnSemis = ask.semis; P.lnAir = ask.noise;
            }

            // figures that follow dynamics: each player plays the figure only when pushed past the threshold
            const float figGate = fig ? (pe[FDYN] < 0.01f ? 1.0f : smoothstep ((dyn - pe[FDYN] + 0.06f) / 0.12f)) : 0.0f;

            // envelope
            float env = P.env, strokeOff = 0.0f, strokeFall = 100.0f;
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
                    if (fig && flows && figGate > 0.0f)
                    {   // the bow stays on the string. Portato: it leans into every step. Bariolage: it rolls from string to string
                        const float stepMs = (float) figure::kStepBeats[std::clamp (ch (kFdivIndex[s]), 0, 4)] * bm, len = pe[kFlenIndex[s]], x = tStroke / stepMs;
                        float stroke;
                        if (figPat == figure::PORTATO) { const float fl = 0.16f + 0.5f * len; stroke = fl + (1.0f - fl) * smoothstep (x / 0.28f) * (1.0f - smoothstep ((x - 0.45f - 0.25f * len) / (0.55f - 0.25f * len))); }
                        else { const float fl = 0.35f + 0.45f * len; stroke = fl + (1.0f - fl) * std::min (1.0f, tStroke / 9.0f) * (0.45f + 0.55f * fastExp (-tStroke / (60.0f + 300.0f * len))); }
                        env = lerpf (held1, held1 * lerpf (stroke, 0.55f, P.pedalS), figGate);
                    }
                    else if (fig && figGate > 0.0f)
                    {   // each stroke of the figure: a quick attack, held for its length, then lifted
                        const float stepMs = (float) figure::kStepBeats[std::clamp (ch (kFdivIndex[s]), 0, 4)] * bm;
                        const float len = pe[kFlenIndex[s]];
                        const float gate = (0.12f + 0.88f * len) * stepMs;
                        const float atk = std::min (P.attackMs, fam == STRINGS ? 11.0f * std::min (2.0f, std::sqrt (std::sqrt (294.0f / f0Of (P)))) : 10.0f) * (0.6f + 0.6f * len);
                        float tail = 18.0f + 70.0f * len; if (fam == STRINGS) tail = std::max (tail, players::bouncedMs (f0Of (P)) / 2.3f * (0.75f + 0.35f * len));   // the string rings on when the bow is off it
                        float stroke = tStroke < atk ? tStroke / atk : (tStroke < gate ? 1.0f : fastExp (-(tStroke - gate) / tail));
                        if (tStroke < 60.0f) stroke = std::max (stroke, P.strokeFrom * fastExp (-tStroke / 9.0f));
                        strokeOff = std::max (0.0f, tStroke - gate) * figGate; strokeFall = 2.3f * tail;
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
                if (env < 1.0e-4f) { P.active = false; P.gainLT = P.gainRT = 0.0f; P.strL = P.strR = 0.0f; silenceLane (idx); continue; }
            }
            P.env = env;
            {   // the high harmonics are gone before the low ones
                P.endRung = false;
                if (P.pluck && ! str) { P.endMs = (float) (nowMs - P.pizzStart); P.endFall = 2.3f * P.pizzTau; P.endRung = true; }
                else if (P.released) { P.endMs = std::max (0.0f, (float) (nowMs - P.releaseMs) - 0.6f * P.relHold); P.endFall = P.relMs / 3.0f; }
                else if (strokeOff > 0.0f) { P.endMs = strokeOff; P.endFall = strokeFall; }
                else if (P.endMs > 0.0f) { P.endMs *= std::exp (-dt / 7.0f); if (P.endMs < 0.3f) P.endMs = 0.0f; }   // caught again, or the next stroke: it opens up
            }
            if (P.pluck && ! P.released && env < 1.0e-4f && ! strings[idx].active)
            {   // a finished pluck keeps its chair but costs nothing
                silenceLane (idx);
                P.loud = 0.0f; P.lastGain = 0.0f; --sounding;
                continue;
            }
            for (int e = 0; e < kEnvs; ++e) tickEnv (P.me[e], e, dt);

            // life: breath, drift, bow changes
            const double bph = S.breathPhase + kSections[s].rank * 0.13 + 0.08 * hashUnit (P.seed + 30);
            const float breathV = fastSinCycles ((float) (bph - std::floor (bph)));
            const Voicing Y = voicing (P, s, src, tBow);
            const float LM = lifeMul(), sAmt = Y.manner, oAmt = orchAmt();   // sAmt: how much of the player's manner is a synth's
            // above x1 the extra breath only dips (deeper, longer valleys between the swells), so a more
            // intense orchestra breathes harder without simply getting louder
            const float breathShape = breathV + (LM - 1.0f) * 0.5f * (breathV - 1.0f);
            const float breathDb = breath * 2.4f * breathShape;
            dyn = clamp01 (dyn + swellDyn + breath * 0.05f * breathShape - (s != SO ? 0.10f * pe[ROOMFOR] * soloPres : 0.0f) + aheadDyn);
            const float driftCents = P.driftP.tick (dt * 0.001f * 0.22f) * drift * 7.0f * LM;
            const float driftDb = P.driftA.tick (dt * 0.001f * 0.17f) * drift * 1.3f * LM;
            float bowDip = 1.0f, bowNoise = 1.0f;
            const bool bowChanges = ! P.pluck && ! P.released && ! fig && tOn > P.attackMs && bowing > 0.001f
                                    && ! (fam == STRINGS && (tIdx == tech::S_TREMOLO || tIdx == tech::S_REBOW || tIdx == tech::S_RICOCHET || tIdx == tech::S_PATTER || tIdx == tech::S_ICE || tIdx == tech::S_FROST));
            if (bowChanges)
            {
                if (P.bowT < 0.0f)
                {
                    P.bowNext -= dt;
                    if (P.bowNext <= 0.0f && pe[FORESIGHT] > 0.01f && ! P.released)
                    {   // not just before a change: whoever knows it is coming turns the bow there, or after it
                        const double ev = view.nextOn > nowMs ? view.nextOn : view.phraseEnd;
                        if (ev > nowMs && ev - nowMs < 550.0) P.bowNext = (float) (ev - nowMs) + 120.0f + 380.0f * hashUnit (P.seed + (uint32_t) nowMs);
                    }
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
                P.tremPhase += tRate * (fam == STRINGS ? conv::kTremolo * jit * (0.95f + 0.10f * hashUnit (P.seed + 17)) : conv::kFlutter * (blownKin (P) == players::OBOE || blownKin (P) == players::HORN || blownKin (P) >= players::TROMBONE ? 1.14f : S.dom == world::DIZI ? 1.31f : 1.0f)) * dt * 0.001f;
                P.trillPhase += (huqin (s) ? 0.29f : 0.35f) * tRate * (fam == STRINGS ? 1.0f : P.rate) * (0.92f + 0.16f * hashUnit (P.seed + 18)) * dt * 0.001f;
                P.growlV = P.growlN.tick ((fam == WINDS && tIdx == tech::W_WHISTLE ? 3.2f : tRate * 1.4f) * dt * 0.001f);
                if (P.tremPhase > 1.0e4) P.tremPhase -= 1.0e4;
                if (P.trillPhase > 1.0e4) P.trillPhase -= 1.0e4;
            }
            if (fam == STRINGS && (tIdx == tech::S_RICOCHET || (tX < 1.0f && tPrev == tech::S_RICOCHET)))
            {
                const bool drop = P.ricStrike != P.strikeMs || (! fig && nowMs >= P.ricNext);
                if (drop && ! P.released) { P.ricAt = nowMs; P.ricStrike = P.strikeMs; ++P.ricN; P.ricHand = handX > 0.5f ? P.hand : -1.0f; P.ricNext = nowMs + 700.0 + 2600.0 * hashUnit (P.seed + P.ricN * 7u) + (P.ricHand >= 0.0f ? 600.0 : 0.0); }
            }
            if (fam == WINDS && (tIdx == tech::W_WHISTLE || (tX < 1.0f && tPrev == tech::W_WHISTLE)))
            {   // the whistle slips from one overtone to the next
                P.whLeft -= dt;
                if (P.whLeft <= 0.0f) { const uint32_t h = P.seed + (uint32_t) nowMs * 7u; const int top = std::clamp ((int) (3600.0f / f0Of (P)), 3, 11); P.whT = (float) std::clamp ((int) P.whT + (hashUnit (h) < 0.5f ? -1 : 1) * (1 + (int) (1.6f * hashUnit (h + 1))), 3, top); P.whLeft = 500.0f + 2400.0f * hashUnit (h + 2); }
                P.whN += (P.whT - P.whN) * (1.0f - std::exp (-dt / 26.0f));
            }
            if (fam == STRINGS && (tIdx == tech::S_PATTER || (tX < 1.0f && tPrev == tech::S_PATTER)) && nowMs >= P.patNext)
            {   // drops: mostly light, now and then a heavier one, sometimes two in quick succession
                const uint32_t h = P.seed + ++P.patN * 811u; const float ring = players::bouncedMs (f0Of (P)) / 2.3f, mean = 1000.0f / (2.6f + 8.0f * rateN), r = hashUnit (h), z = hashUnit (h + 1);
                const float x = (float) (nowMs - P.patAt); P.patFrom = 0.4f * P.patAmp * (x < P.patLen ? 1.0f : std::exp (-(x - P.patLen) / ring));
                P.patAt = nowMs; P.patAmp = 0.22f + 0.95f * z * z; P.patLen = 14.0f + 46.0f * hashUnit (h + 2);
                P.patNext = nowMs + (r < 0.12f ? 70.0f + 40.0f * hashUnit (h + 3) : mean * (0.32f - 0.68f * std::log (1.0f - 0.97f * hashUnit (h + 3))));
            }
            if (fam == STRINGS && (tIdx == tech::S_ICE || (tX < 1.0f && tPrev == tech::S_ICE)) && nowMs - P.iceAt >= P.iceGap)
            {
                const uint32_t h = P.seed + ++P.iceN * 1009u;
                const int top = f0Of (P) * 6.0f > 4600.0f ? 3 : f0Of (P) * 8.0f > 5200.0f ? 5 : 6;
                if (P.iceLeft <= 0) { P.iceLeft = 2 + (int) (hashUnit (h) * 4.0f); P.iceDir = P.iceRung >= top - 1 ? -1 : P.iceRung <= 1 ? 1 : hashUnit (h + 1) < 0.5f ? 1 : -1; }
                P.iceRung = std::clamp (P.iceRung + P.iceDir, 0, top); --P.iceLeft; P.iceAt = nowMs;
                P.iceGap = (P.iceLeft > 0 ? (P.iceDir > 0 ? 62.0f + 13.0f * (float) P.iceRung : 125.0f - 11.0f * (float) P.iceRung) * (0.8f + 0.4f * hashUnit (h + 2)) : 500.0f + 2300.0f * hashUnit (h + 3)) * (1.45f - 0.9f * rateN);
            }
            const float techW = smoothstep (tX);
            const int mIdx = str && (tIdx == tech::S_TREMOLO || tIdx >= tech::S_REBOW) ? 0 : tIdx;   // plucked instruments roll instead
            Motion mo = motion (P, fam, mIdx, tAmt, rateN, tOn, beats);
            if (techW < 1.0f)
            {
                const Motion m0 = motion (P, fam, str ? 0 : tPrev, tAmt, rateN, tOn, beats);
                mo.am = lerpf (m0.am, mo.am, techW); mo.noise = lerpf (m0.noise, mo.noise, techW);
                mo.cents = lerpf (m0.cents, mo.cents, techW);
                if (fam == STRINGS && ! str && (tIdx == tech::S_BEHIND || tPrev == tech::S_BEHIND)) { mo.am *= smoothstep (1.6f * std::fabs (2.0f * techW - 1.0f)); mo.semis = techW < 0.5f ? m0.semis : mo.semis; }   // the bow is lifted across the bridge
                else mo.semis = lerpf (m0.semis, mo.semis, techW);
                mo.bite = lerpf (m0.bite, mo.bite, techW); mo.pos = lerpf (m0.pos, mo.pos, techW); mo.finger = lerpf (m0.finger, mo.finger, techW);
                if (m0.off > 0.0f && mo.off <= 0.0f) { mo.off = m0.off * (1.0f - techW); mo.fall = m0.fall; } else mo.off *= techW;
            }
            if (mo.pos != 0.0f) tPos = clamp01 (tPos + mo.pos);
            if (mo.off > 0.0f && ! P.released) { P.endMs = mo.off; P.endFall = mo.fall; strokeOff = mo.off; }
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
                const float x = clamp01 ((float) (nowMs - P.releaseMs) / std::max (60.0f, P.relMs * (P.fallHand >= 0.0f ? 0.8f : 0.6f)));
                P.fall = -(P.fallHand >= 0.0f ? 1.0f + 13.0f * P.fallHand : 1.5f + 5.5f * tAmt) * std::pow (x, 1.6f);
            }

            if (! P.released && P.fall != 0.0f) { P.fall *= std::exp (-dt / 14.0f); if (std::fabs (P.fall) < 1.0e-3f) P.fall = 0.0f; }   // caught again by a legato note
            if (P.released && P.droop)
            {
                const float x = std::min (1.0f, (float) (nowMs - P.releaseMs) / 260.0f);
                P.fall = -(0.8f + 1.4f * hashUnit (P.seed + 68)) * x * x;
            }
            if (P.released && P.yelp)
            {   // the end of a phrase is thrown upwards
                const float x = (float) (nowMs - P.releaseMs) / 95.0f;
                P.fall = (4.0f + 3.0f * hashUnit (P.seed + 66)) * std::min (1.5f, x * x);
            }

            // pitch: legato transitions, arpeggio steps
            if (live)
            {
                const bool pedal = P.pedalS > 0.0f;
                const int want = pedal ? S.bariPedal : V.sounding();
                const float wantP = pedal ? (float) S.bariPedal : notePitch (V);
                if (figPat == figure::BARIOLAGE && (want != P.lastTarget || wantP != P.trTo) && P.lastTarget >= 0) P.snapNext = true;
                if (want != P.lastTarget || wantP != P.trTo)
                {
                    if (V.snapUntil > nowMs || tOn < 20.0f || P.snapNext)
                    {   // the note has barely started: it simply becomes the new note
                        P.pitch = P.trFrom = P.trTo = wantP; P.trOn = false; P.snapNext = false;
                    }
                    else
                    {
                        if (fig && V.figTarget >= 0) V.lgKind = LG_FAST;
                        startTransition (P, s, wantP, V);
                    }
                    P.lastTarget = want;
                }
            }
            const ChordMove cm = chordMotion (P, s, dt, tOn, live && P.started && ! P.pluck && ! S.figOn && ! P.trOn && tOn > P.attackMs * 0.5f && P.role == world::R_MELODY);
            float trAmp = 1.0f, trDark = 0.0f, trVib = 1.0f; bool trMoves = false;
            if (P.trOn && P.trSlur)
            {
                const float t = (float) (nowMs - P.trStart);
                if (t <= 0.0f) { P.pitch = P.trFrom; P.trNow = P.trBase; P.trNowH = P.trBaseH; }
                else
                {
                    const float u = clamp01 ((t - P.trAt) / P.trDur);
                    P.pitch = P.trFrom + (P.trTo - P.trFrom) * (P.trCurve == C_SMOOTHER ? smootherstep (u) : smoothstep (u)) + (u > 0.0f && u < 1.0f ? P.trOver * 1.6f * u * fastSinCycles (0.5f * u) : 0.0f);
                    if (t < P.trMid) { const float x = t / P.trMid; P.trNow = lerpf (P.trBase, -P.trDip, x * x * (1.6f - 0.6f * x)); P.trNowH = lerpf (P.trBaseH, -P.trHigh, x * x); }
                    else
                    {
                        const float r = t - P.trMid; const float e = fastExp (-r / (3.0f * P.trRise));
                        P.trNow = -P.trDip * (0.74f * e * e * e + 0.26f * e); P.trNowH = -P.trHigh * fastExp (-r / P.trHighRise);
                        if (r > 8.0f * P.trRise && r > 4.0f * P.trHighRise && u >= 1.0f) { P.trOn = false; P.pitch = P.trTo; P.trNow = P.trNowH = 0.0f; }
                    }
                    trVib = 1.0f - 0.75f * clamp01 (-P.trNow / 6.0f); trMoves = u < 1.0f;
                }
                trAmp = fastDbToGain (P.trNow);
            }
            else if (P.trOn)
            {
                trMoves = true; P.trNow = P.trNowH = 0.0f;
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
            handOver (P, dt);
            const players::Model* const model = modelOf (P);
            const float bend = (live ? V.bend : P.frozen[0]) + chBendS;
            const float ji = live ? V.ji : P.frozen[4];
            if (live && V.role != P.role) { P.roleOld = P.role; P.role = V.role; P.roleX = 0.0f; }
            P.roleX = std::min (1.0f, P.roleX + dt / 60.0f);
            const bool korean = world::def (S.dom).orn == world::O_KOREAN, qinHere = guqin (s) && S.wPl > 0.5f;
            // ornaments; and on these instruments the vibrato starts afresh on every note, after a moment
            float ornDb = 0.0f;
            const float orn = ornament (P, s, V, dt, live && P.started && ! fig && (! P.pluck || korean || qinHere) && S.otX < 0.05f && P.role == world::R_MELODY, ornDb);
            const float tNote = (float) (nowMs - P.noteMs);
            const float noteR = hashUnit (P.noteKey + (uint32_t) s * 17u) * 1.4f - 0.7f + 0.3f * (hashUnit (P.noteKey + P.seed) * 2.0f - 1.0f);
            // the four vibratos of the huqin: rolled, begun late, pressed and slid along the string
            const float huR = huqin (s) ? hashUnit (P.noteKey * 5u + 77u) * lerpf (0.55f, 1.0f, std::min (1.0f, 2.0f * pe[IDIOM])) : 0.0f; const int huVib = huR < 0.52f ? 0 : huR < 0.72f ? 1 : huR < 0.90f ? 2 : 3;
            const float vibFade = lerpf (smoothstep ((tOn - vibDelay) / 350.0f), smoothstep ((tNote - vibDelay * H.vibDelay - (huVib == 1 ? 600.0f : 0.0f)) / 420.0f), S.wEth);
            const float topT = live && V.top ? 1.0f : 0.0f;
            if (P.topS < 0.0f) P.topS = topT;   // a new player starts where its line is
            P.topS += (topT - P.topS) * (1.0f - std::exp (-dt / 450.0f));
            const float vibIn = S.wEth > 0.0f ? lerpf (vibAmt, fastPow (vibAmt, 0.6f), S.wEth) : vibAmt;   // these players use vibrato readily, and wide
            const players::Vibrato* const measured = S.dom == world::SYMPHONIC ? &model->vib : S.src >= world::SOLO_VIOLIN && S.src <= world::SOLO_TUBA && S.own == S.src && S.kin != nullptr ? &S.kin->vib : nullptr;
            float vibCents = H.vibCents * (0.3f + 0.7f * dyn), vibHz = H.vibHz + 0.6f * dyn, vibTone = H.vibAm;
            if (measured != nullptr)
            {   // as wide and as quick as at this height and loudness; past the middle of the control, more than anyone was heard to do
                const float g = placeOf (P, *model), x = clampf ((dyn - 0.12f) / 0.415f, 0.0f, 2.0f); const int d0 = x < 1.0f ? 0 : 1;
                auto at = [&] (int h) { return lerpf (measured->cents[h][d0], measured->cents[h][d0 + 1], x - (float) d0); };
                vibCents = 2.0f * lerpf (at (0), at (1), g) * (s == SO ? 1.0f : 0.8f) + 14.0f * std::max (0.0f, vibIn - 0.5f); vibHz = lerpf (measured->hz[0], measured->hz[1], g) + 0.5f * (dyn - 0.5f) + 0.8f * std::max (0.0f, vibIn - 0.5f); vibTone = 2.0f * measured->am;
            }
            float vibDepth = vibCents * vibIn * vibFade * (1.0f + 0.6f * lift * P.topS) * trVib * (1.0f + H.vibVar * noteR) * (P.songT0 >= 0.0 ? 0.0f : 1.0f);
            vibDepth *= (1.0f + 0.6f * (LM - 1.0f)) * (1.0f + 0.25f * std::min (2.5f, LM) * P.vibN.tick (dt * 0.001f * 0.5f));
            float vRate = vibHz * P.vibRate * (1.0f + 0.08f * H.vibVar * noteR);
            if (huVib > 1) { vibDepth *= huVib == 2 ? 1.7f : 2.4f; vRate *= huVib == 2 ? 1.1f : 0.94f; }
            if (H.hzVar > 0.0f) vRate *= 1.0f + H.hzVar * (hashUnit (P.noteKey * 7u + P.seed + 5u) * 2.0f - 1.0f);   // no two notes shaken equally fast
            if (H.grow > 0.0f)
            {   // it begins narrow and slow, and opens
                vibDepth *= lerpf (1.0f, 0.3f + 0.85f * smoothstep (tNote / 1600.0f), H.grow);
                if (! korean) vRate *= lerpf (1.0f, 0.7f + 0.34f * smoothstep (tNote / 1300.0f), H.grow);
            }
            if (korean)
            {   // nonghyeon: slow at first, then quicker; widest on the fifth, almost still on the tonic
                vRate *= lerpf (0.76f, 1.2f, smoothstep (tNote / 2400.0f));
                const int deg = harmony::pcOf (V.target - keyNow().tonic);
                vibDepth *= lerpf (1.0f, deg == 7 ? 1.45f : deg == 0 ? 0.55f : 0.95f, std::min (1.0f, 2.0f * pe[IDIOM]));
            }
            float qinCents = 0.0f;
            if (qinHere)
            {   // the string goes sharp as it is plucked and settles; then none, a narrow one that begins late, a quick one below the note, or a slow one above it
                const float v = hashUnit (P.noteKey * 5u + 77u), at = v < 0.62f ? 500.0f : v < 0.82f ? 40.0f : 700.0f, w = v < 0.30f || openNow (P, s, V) || ! live ? 0.0f : smoothstep ((tNote - at) / 260.0f) * trVib * std::min (1.8f, 1.55f * vibIn);
                const float a = v < 0.62f ? 12.5f : v < 0.82f ? 44.0f : 48.0f; vibDepth = a * w * (0.8f + 0.4f * hashUnit (P.noteKey + 9u)); if (P.ornN > 0 || std::fabs (P.ornS) > 0.4f) vibDepth *= 0.35f;
                vRate = (v < 0.62f ? 1.75f : v < 0.82f ? 2.5f : 1.8f) * (0.88f + 0.24f * hashUnit (P.noteKey + 5u));
                P.vibLean += ((v < 0.62f ? 0.0f : v < 0.82f ? -0.95f : 1.0f) * vibDepth - P.vibLean) * (1.0f - std::exp (-dt / 90.0f));
                qinCents = P.vibLean + 13.0f * (0.4f + 0.8f * P.velocity) * fastExp (-(float) (nowMs - P.pizzStart) / 95.0f);
            }
            const float vibAm = vibTone;
            vibDepth *= aheadVib;
            if (P.role == world::R_DRONE) vibDepth = 0.0f; else if (P.role == world::R_CHORD) vibDepth *= 0.2f;
            P.vibPhase += vRate * dt * 0.001f;
            if (P.vibPhase > 1.0e4) P.vibPhase -= 1.0e4;
            const float vib = fastSinCycles ((float) (P.vibPhase - std::floor (P.vibPhase)));

            // articulation: scoop into pitch, blat and scrape on hard attacks, rise gesture
            float artCents = qinCents, artBite = mo.bite, riseSemis = 0.0f;
            const float artK = (1.0f - sAmt) * (1.0f + 0.5f * oAmt);   // how much articulation: none on the synth side
            if (! P.soft && tBow < 6.0f * P.scoopTau) artCents += P.scoop0 * artK * fastExp (-tBow / P.scoopTau);
            float blatEnv = 0.0f, scrapeEnv = 0.0f;
            if (! P.released && ! P.soft)
            {
                if (P.blat > 0.0f && tBow < 300.0f) { blatEnv = P.blat * artK * fastExp (-tBow / 55.0f); artBite += (model != nullptr ? 0.12f : 0.6f) * blatEnv; }
                if (P.scrape > 0.0f && tBow < 200.0f)
                {
                    scrapeEnv = P.scrape * artK * fastExp (-tBow / 30.0f);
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
            // the hand, the breath and the reed are never quite still
            const float jitN = H.rough > 0.0f ? P.jitN.tick (dt * 0.001f * 11.0f) * std::min (2.0f, 0.4f + 0.6f * LM) * (1.0f - sAmt) : 0.0f;
            const float still = (0.45f + 1.4f * drift) * std::min (1.8f, 0.4f + 0.6f * LM) * (1.0f - sAmt) * (1.0f - 0.8f * H.steady);
            float loudWaver = 0.0f; const float waver = model != nullptr && ! P.pluck && still > 0.0f ? still * (measured != nullptr ? 1.0f : 0.5f) * players::waver (model->life, nowMs, P.seed, loudWaver) : 0.0f;
            // a plucked string can only be pressed, so its vibrato goes up from the note
            const float vibP = S.wPl > 0.5f ? (vib + 1.0f) * vibDepth * vibScale : vib * vibDepth * vibScale;
            float tapeC = 0.0f;
            if (H.tape > 0.0f)
            {   // one motor for all the tapes, never quite even, a tape that runs a little crooked, and the moment in which it is caught (as measured: 1.5, 3 and 2 cents)
                const double t = nowMs * 0.001; auto turn = [&] (double hz, double at) { const double x = t * hz + at; return fastSinCycles ((float) (x - std::floor (x))); };
                tapeC = H.tape * (0.5f + 1.2f * pe[IDIOM]) * (2.2f * turn (0.53, 0.0) + 1.5f * turn (1.27, 0.3) + 2.4f * turn (3.1 + 0.5 * hashUnit (P.seed + 48), hashUnit (P.seed + 49)) + 2.2f * turn (9.7, 0.1) + 1.2f * turn (17.3, 0.6));
                if (! P.soft && tBow < 220.0f) tapeC -= H.tape * (16.0f + 70.0f * pe[IDIOM] * hashUnit (P.seed + 50)) * fastExp (-tBow / 32.0f);
            }
            // nobody holds a note perfectly still: a slow search for the pitch and a quick tremor, as measured on twenty singers
            const float sungC = sings (s) ? (12.0f * P.singSlow.tick (dt * 0.001f * 1.1f) + 5.0f * P.singFast.tick (dt * 0.001f * 28.0f)) * (0.85f + drift) * LM * (1.0f - sAmt) : 0.0f;
            // an organ is as many instruments as it has pipes: each a little beside its note, louder or softer than its neighbours
            const bool pipes = S.dom == world::PORTATIVE; const uint32_t pipe = pipes ? hash32 ((uint32_t) std::lround (P.pitch) * 7919u + 0x0F9Au) : 0u;
            const float pipeC = pipes ? 9.0f * (hashUnit (pipe) - 0.5f) : 0.0f;
            const float cents = sungC + pipeC + tapeC + P.detune * ens * 9.0f * LM * (1.0f + 0.5f * oAmt) * H.spread + driftCents + vibP + ji + mo.cents + artCents + chorusC + Y.circuit.cents + jitN * H.rough * (measured != nullptr ? 0.0f : 1.0f) + waver;
            const float semis = tune.warp (P.pitch + bend + P.fall + mo.semis + cm.semis + riseSemis + orn + lnSemis) + cents * 0.01f;
            const float f0 = fastMidiToHz (semis, settings.a4);
            P.reedPh += (double) f0 * dt * 0.001; if (P.reedPh > 1.0e7) P.reedPh -= 1.0e7;
            const float biteEnv = (tBow < 600.0f && ! P.released && ! P.soft ? biteP * (0.6f + 0.8f * P.velocity) * fastExp (-tBow / 70.0f) : 0.0f)
                                + (figPat == figure::BARIOLAGE && P.pedalS == 0.0f ? 0.16f * biteP * fastExp (-tStroke / 60.0f) : 0.0f);

            // hurdy-gurdy: the loose foot of the trompette's bridge rattles when the wheel is pushed. Every new note of
            // the tune comes with a push of the wrist, playing hard keeps it going, and Lilt adds the pushes of a dance
            float buzz = 0.0f;
            if (S.src == world::HURDY)
            {
                if (P.role == world::R_MELODY) S.melDynT = std::max (S.melDynT, dyn);
                else if (P.role == world::R_DRONE && ! P.released)
                {
                    const float tc = (float) (nowMs - lastNoteOnMs);
                    buzz = 1.1f * fastPow (std::max (lastVel, 0.01f), 1.6f) * fastExp (-tc / 95.0f) + 0.85f * smoothstep ((S.melDyn - 0.62f) / 0.28f);
                    if (const float l = pe[LILT]; l > 0.001f)
                    {
                        const double u = beatsNow() * (double) beatMs() / eighthMs(); const float fr = (float) (u - std::floor (u));
                        buzz += l * (((int64_t) std::floor (u) & 1) == 0 ? 1.0f : 0.55f) * fastExp (-fr * eighthMs() / 70.0f);
                    }
                    buzz = std::min (1.0f, buzz * std::min (1.5f, 2.0f * pe[BUZZ]));
                    if (buzz < 0.01f) buzz = 0.0f;
                }
            }
            // the spectrum moves slowly, so it is refreshed every few blocks unless something fast is happening
            const bool fast = tStroke < 200.0f || techW < 1.0f || (fam == STRINGS && (tIdx == tech::S_RICOCHET || tIdx == tech::S_ICE)) || (fam == BRASS && tIdx == tech::B_COLOUR) || (fam == WINDS && tIdx == tech::W_COLOUR) || (S.sordX > 0.0f && S.sordX < 1.0f) || (S.leadX > 0.0f && S.leadX < 1.0f) || (S.muteX < 1.0f && fam == BRASS) || P.pluck || riseSemis != 0.0f || P.touchA > 0.0f
                              || mo.semis != 0.0f || cm.moving || trMoves || P.ins2 >= 0 || std::fabs (orn) > 0.01f || (S.otX > 0.0f && std::fabs (S.otFocus - (float) S.otHarm) > 0.02f) || S.insX < 1.0f || P.roleX < 1.0f || buzz > 0.0f || std::fabs (f0 - P.specF0) > 0.02f * P.specF0
                              || (Y.env > 0.001f && tStroke < Y.atk + 5.0f * Y.dec) || synSwitch;
            const int interval = (P.released || env < 0.2f) ? 4 : offline || settings.quality == 2 ? 2 : 3;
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
                in.bite = clampf ((biteEnv * (model != nullptr && biteP > 0.01f ? 1.0f - 0.4f / biteP : 1.0f) + artBite - (model != nullptr && biteP <= 0.01f && tBow < 600.0f && ! P.released && ! P.soft ? 0.4f * (0.6f + 0.8f * P.velocity) * fastExp (-tBow / 70.0f) : 0.0f)) * (1.0f - sAmt), model != nullptr ? -0.6f : 0.0f, 1.0f);
                in.practice = S.leadX; in.finger = mo.finger; if (fam == BRASS && S.dom == world::SYMPHONIC) { in.muteKind[0] = S.muteCur; in.mute[0] = S.muteX; in.muteKind[1] = S.mutePrev; in.mute[1] = 1.0f - S.muteX; }
                in.grain = hash32 ((uint32_t) (s * 31 + P.chair) * 7919u + (uint32_t) (P.trTo * 4.0f) * 104729u);
                in.f0 = f0;
                world::Player pl;
                pl.mix = P.mix; pl.notes = hash32 (pipes ? 0x0F9Bu : (uint32_t) (s * 31 + P.chair) + 0xD1u) | 1u; pl.stroke = hash32 (P.seed + 0xD3u);
                pl.variant = P.variant; pl.shift = P.size; pl.jitter = jitN * H.rough * 0.3f;
                if (P.sfz > 0.0f && ! P.soft && tOn < 3000.0f) { const auto& Z = sfzOf (P); pl.jitter += Z.bright * P.sfz * Z.at (tOn); }
                pl.focus = S.otX; pl.focusHz = f0 * S.otFocus;
                pl.vowel = clampf (pe[VOWEL] * 5.0f + (tPos - 0.5f) * 4.0f, 0.0f, 5.0f); pl.who = hash32 ((uint32_t) (s * 31 + P.chair) + 0x51u);
                if (world::def (S.dom).kind == world::K_VOICE || world::def (S.dom).tract >= 0)   // the vowel is never quite the same: it opens and closes slowly
                    pl.shift += 3.6f * fastSinCycles ((float) std::fmod (nowMs / (4300.0 + 1900.0 * hashUnit (P.seed + 63)) + hashUnit (P.seed + 64), 1.0));
                pl.ins = P.ins; pl.ins2 = P.ins2; pl.insX = P.insX;
                pl.role = P.role; pl.beat = (float) std::fmod (P.reedPh, 1.7307e6); pl.buzz = buzz;
                if (S.src == world::STRINGMACHINE)
                {   // three delays round one another, slowly and fast at once
                    pl.ensemble = true; const double t = nowMs * 0.001 + 40.0 * hashUnit (P.seed + 0x5Eu);
                    for (int j = 0; j < 3; ++j) pl.ens[j] = f0 * (1.6e-3f * fastSinCycles ((float) std::fmod (0.61 * t + j / 3.0, 1.0)) + 1.5e-4f * fastSinCycles ((float) std::fmod (6.1 * t + j / 3.0, 1.0)));
                }
                if (P.role == world::R_CHORD) pl.shift -= 7.0f;   // the regulators are bigger pipes than the chanter
                const float bodyAmt = pe[BODY] * (1.0f - (Y.layer == synth::BLEND ? sAmt : 0.0f)) * (1.0f + 0.4f * oAmt);
                playerSpectrum (in, s, pl, bodyAmt, specTmp);
                if (P.roleX < 1.0f)
                {
                    pl.role = P.roleOld; playerSpectrum (in, s, pl, bodyAmt, specOld); pl.role = P.role;
                    world::morphSpectra (specOld, specTmp, P.roleX, specMix2); specTmp = specMix2;
                }
                if (tIdx == tech::W_WHISTLE && fam == WINDS) whistleTone (P, specTmp, tAmt);
                if (P.touchA > 0.0f) 
                {
                    float size = 1.0f, A[16], B[16]; const int k = stringKin (P, size);
                    technique::touched (k, f0 * (float) std::max (2, P.nodeA), size, A); technique::touched (k, f0 * (float) std::max (2, P.nodeB), size, B);
                    longnote::touch (specTmp.a, specTmp.K, P.nodeA, P.nodeB, P.nodeX, P.touchA, in.grain, A, B);
                }
                if (techW < 1.0f && tPrev != tIdx && ! cm.harm)
                {
                    SpecIn i0 = in; i0.tech = tPrev;
                    playerSpectrum (i0, s, pl, bodyAmt, specOld);
                    if (tPrev == tech::W_WHISTLE && fam == WINDS) whistleTone (P, specOld, tAmt);
                    const int Kx = std::max (specTmp.K, specOld.K);
                    for (int k = 0; k < Kx; ++k) specTmp.a[k] = lerpf (specOld.a[k], specTmp.a[k], techW);
                    specTmp.K = Kx;
                    specTmp.levelDb = lerpf (specOld.levelDb, specTmp.levelDb, techW);
                    specTmp.noise = lerpf (specOld.noise, specTmp.noise, techW);
                    specTmp.vibScale = lerpf (specOld.vibScale, specTmp.vibScale, techW);
                    specTmp.airTop = lerpf (specOld.airTop, specTmp.airTop, techW); specTmp.toneDb = lerpf (specOld.toneDb, specTmp.toneDb, techW); specTmp.airMin = lerpf (specOld.airMin, specTmp.airMin, techW);
                    specTmp.airRing = lerpf (specOld.airRing, specTmp.airRing, techW); specTmp.airOpen = lerpf (specOld.airOpen, specTmp.airOpen, techW);
                }
                if (model != nullptr && ! P.pluck)
                {   // no harmonic of a held note ever quite holds still, and each goes its own way
                    alignas (32) float wd[kMaxPartials] {}; const int n = specTmp.K;
                    players::wander (model->life, nowMs, P.seed, (fam == STRINGS ? 1.0f + 0.9f * clamp01 ((tPos - 0.55f) * 2.5f) : 1.0f) * (fam == STRINGS ? 1.0f : clampf (1.5f - 0.92f * dyn, 0.6f, 1.5f)) * (0.45f + 1.4f * drift) * std::min (1.8f, 0.4f + 0.6f * LM) * (1.0f - sAmt) * (1.0f - 0.6f * H.steady), n, wd);
                    dbToGains (wd, wd, n); for (int k = 0; k < n; ++k) specTmp.a[k] *= wd[k];
                }
                synth::ratios (Y.stretch, specTmp.K, P.ratio); P.bent = Y.stretch != 0.0f;
                shapeSynth (specTmp, f0, P, tStroke, tOn, Y, P.ratio, S.wPl > 0.5f && pluckedSynth (s));
                if (synSwitch && P.specK > 0) { const float x = 1.0f - fastExp (-dt / 18.0f); for (int k = 0; k < specTmp.K; ++k) { const float was = k < P.specK ? P.spec[k] : 0.0f; specTmp.a[k] = was + (specTmp.a[k] - was) * x; } }
                std::memcpy (P.spec, specTmp.a, sizeof (float) * (size_t) specTmp.K);
                P.specK = specTmp.K; P.specF0 = f0; P.specAge = 0;
                float pw = 0.0f; for (int k = 0; k < P.specK; ++k) pw += P.spec[k] * P.spec[k];
                P.specRms = std::sqrt (0.5f * pw);   // (the noise is measured against the full tone, even where only air is left of it)
                if (specTmp.toneDb < -0.05f) { const float q = fastDbToGain (specTmp.toneDb); for (int k = 0; k < P.specK; ++k) P.spec[k] *= q; }
                P.airMin = specTmp.airMin; P.airRingX = specTmp.airRing; P.airOpen = specTmp.airOpen;
                P.specLevelDb = specTmp.levelDb; P.specNoise = specTmp.noise; P.specVibScale = specTmp.vibScale;
                S.airTop = specTmp.airTop;
            }

            // loudness
            float db = -rangeDb * fastPow (1.0f - dyn, 1.25f) + P.specLevelDb + breathDb + driftDb + H.boost * (dyn - 0.5f) + ornDb;
            if (H.steady > 0.0f)   // a bag or a bellows keeps the pressure where it is
                db += H.steady * 0.88f * (rangeDb * (fastPow (1.0f - dyn, 1.25f) - 0.32f) - breathDb - driftDb - H.boost * (dyn - 0.5f));
            db += Y.circuit.db;
            db += loudWaver * still * (fam == STRINGS ? 0.42f : 0.14f);
            if (P.role == world::R_CHORD) db -= 3.5f;
            if (s != SO) db -= 7.0f * pe[ROOMFOR] * soloPres;   // the orchestra makes room
            if (const float l = pe[LILT]; l > 0.001f && S.wEth > 0.0f && ! P.pluck && H.steady < 0.5f)
            {   // the pulse of the dance: a push of bow or breath after every beat
                const double u = beatsNow() - 0.5 - 0.07 * l; const float fr = (float) (u - std::floor (u));
                db += l * S.wEth * (2.8f * fastExp (-fr / 0.2f) - 0.7f);
            }
            {   // a hard strike: the players dig in, then let the note down to where it stays
                const float plain = tOn < 1500.0f && ! P.soft ? P.accentDb * (1.0f - 0.9f * H.steady) * fastExp (-tOn / 250.0f) : 0.0f;
                if (P.sfz > 0.0f && ! P.soft) { const auto& Z = sfzOf (P); db += std::max (plain, P.sfz * Z.db * (tOn < 6000.0f ? Z.at (tOn) : 0.0f)) - 0.22f * P.sfz * Z.db; } else db += plain;
            }
            if (fig && tStroke < 400.0f) db += P.curAcc * (flows ? 2.5f : 6.0f) * fastExp (-tStroke / 80.0f) * figGate;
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
            if (live) P.keep = P.keep < 0.0f ? V.keep : P.keep + (V.keep - P.keep) * (1.0f - std::exp (-dt / 18.0f));
            const float seatGain = S.seatGain * std::fabs (P.keep);
            float gain = seatGain * fastDbToGain (db) * env * mo.am * cm.am * bowDip * level * trAmp * zoneLayer * lnAm;
            gain *= 1.0f + 0.035f * vib * vibDepth / 24.0f;
            if (pipes) gain *= fastDbToGain (4.4f * (hashUnit (pipe + 1u) - 0.5f));
            if (vibAm != 0.0f && vibAmt > 0.0f) gain *= fastDbToGain (0.5f * vibAm * vib * std::min (1.6f, vibDepth / std::max (4.0f, (measured != nullptr ? vibCents : H.vibCents) * 0.6f)));
            gain *= exprS;
            if (! std::isfinite (gain)) gain = 0.0f;
            if (! P.released) P.lastGain = gain / std::max (env, 0.05f);
            if (S.wPl > 0.0f || strings[idx].active)
            {
                const float side = seatGain * level * zoneLayer * exprS * cm.am * trAmp;
                // a plucked string sounds by itself; the wave goes beside it
                const float x = ! pluckedSynth (s) ? 0.0f : Y.layer == synth::BLEND || Y.layer == synth::REAL_START || Y.layer == synth::SYNTH_START ? Y.now : 0.5f * Y.amt;
                pluckPlayer (idx, P, S, V, live, fig, tStroke, f0, dyn, tIdx, tAmt, tPos, rateN, db, side * std::sqrt (1.0f - x), blockN);
                gain *= std::sqrt (std::max (0.0f, 1.0f - S.wPl * (1.0f - x)));   // the part that isn't plucked
                if (S.wPl > 0.999f && x < 0.001f) gain = 0.0f;
            }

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
            if (H.grit > 0.0f) rasp += H.grit * (0.5f + 0.7f * dyn);
            if (buzz > 0.0f) rasp += 0.55f * buzz;
            rasp *= 1.0f - sAmt;
            const bool ownStart = model != nullptr && ! P.soft && ! P.pluck && ! P.released && sAmt < 0.5f && P.role != world::R_DRONE;
            const float startT = 0.68f * (fig && ! flows ? std::min (P.attackMs, 45.0f) : P.attackMs);   // when the whole is there
            const bool begins = ownStart && tBow < 4.2f * startT;
            const bool shapeAttack = model == nullptr && fam != STRINGS && ! P.soft && tBow < 260.0f && ! P.released && sAmt < 0.5f;
            const bool dips = P.trNowH < -0.05f;
            const players::Model* const kin = S.dom == world::SYMPHONIC ? model : S.kin;
            const bool ends = P.endMs > 0.0f && kin != nullptr && sAmt < 0.98f;
            if (begins || dips || ends)
            {   // the order the harmonics arrive in, and how the high ones give way in a slur
                alignas (32) float w[kMaxPartials]; float a0 = 1.0e-20f, a1 = 1.0e-20f;
                if (begins) { players::startGains (model->start, placeOf (P, *model), dyn, tBow / std::max (startT, 1.0f), K, w); const float x = 2.0f * sAmt; if (x > 0.0f) for (int k = 0; k < K; ++k) w[k] = lerpf (w[k], 1.0f, x); }
                else for (int k = 0; k < K; ++k) w[k] = 1.0f;
                for (int k = 0; k < K; ++k) { a0 += P.spec[k] * P.spec[k]; shaped[k] = P.spec[k] * w[k]; a1 += shaped[k] * shaped[k]; }
                const float g = begins ? std::min (12.0f, std::sqrt (a0 / a1)) : 1.0f;   // how loud it is, the envelope says
                if (dips) { const auto& T = players::tables(); static const float share[players::kParts] = { 0.0f, 0.35f, 0.7f, 1.0f, 1.15f, 1.25f }; const float hd = 0.1660964f * P.trNowH; for (int k = 0; k < K; ++k) shaped[k] *= g * fastExp2 (hd * lerpf (share[T.partLo[k]], share[T.partLo[k] + 1], T.partX[k])); }
                else for (int k = 0; k < K; ++k) shaped[k] *= g;
                if (ends)
                {
                    const float ms = P.endMs * (1.0f - sAmt);
                    if (P.endRung) players::endGains (P.legno ? players::kStruckParts : stringKin (P) >= 2 ? players::kPluckedLow : players::kPluckedParts, nullptr, ms, P.endFall, 100.0f, K, shaped);
                    else if (fam == STRINGS && (strokeOff > 0.0f || P.shortness > 0.5f)) players::endGains (players::kBouncedParts, nullptr, ms, P.endFall, 100.0f, K, shaped);
                    else players::endGains (kin->end.part, kin->end.lead, ms, P.endFall, lerpf (kin->end.ms[0], kin->end.ms[1], placeOf (P, *kin)), K, shaped);
                }
                specOut = shaped;
            }
            if (rasp > 0.001f || shapeAttack)
            {
                const float rn = rasp > 0.001f ? P.raspN.tick (85.0f * dt * 0.001f) : 0.0f;
                const float dk = fam == BRASS ? lerpf (5.5f, 1.2f, smoothstep ((dyn - 0.3f) / 0.65f)) : 1.5f;
                for (int k = 0; k < K; ++k)
                {
                    float w = 1.0f;
                    if (rasp > 0.001f) w += rasp * rn * clamp01 ((k - 1.5f) / 5.0f);
                    if (shapeAttack) w *= smoothstep ((tBow - k * dk) / 22.0f);
                    shaped[k] = specOut[k] * w;
                }
                specOut = shaped;
            }
            writeLane (idx, specOut, K, gain);
            const float w = kTwoPi * std::min (f0, 0.45f * sr) / sr;
            rc[idx] = std::cos (w); rs[idx] = std::sin (w);
            if (Y.stretch != 0.0f || Y.scatter > 0.001f) freeGroup (group (idx));
            if (freeG[group (idx)]) freeTurns (idx, P, K, f0, Y.scatter);

            // stereo position within the section
            const float spread = kSecSpread[s] * (S.seated > 1 ? (float) P.chair / (float) (S.seated - 1) - 0.5f : 0.0f);
            const float pan = clampf (stage.azimuthPan (s) + spread, -1.0f, 1.0f);
            const float ang = (pan + 1.0f) * 0.25f * kPi;
            P.gainLT = std::cos (ang); P.gainRT = std::sin (ang);

            // noise: bow, breath, tonguing, key clicks, the wood of col legno, scrapes, blats and lift-offs
            // (Air.h: each player's own, in step with their vibration, as loud as recordings say at a quarter of Air)
            const auto& ad = world::def (S.dom); const int ac = S.dom == world::SYMPHONIC ? airClassOf (P.ins, s) : ad.airClass; const auto& ac0 = air::colour (ac);
            const float adDb = lerpf (ac0.soft, ac0.loud, dyn) + (S.dom == world::SYMPHONIC ? 0.0f : ad.airDb) + ac0.drift * airs[idx].slow.tick (dt * 0.001f * ac0.driftHz);
            float steady = gain * P.specRms * fastDbToGain (adDb) * std::max (air::amount (air), P.airMin) * P.specNoise * mo.noise * cm.noise * bowNoise * P.lnAir;
            // the bow is heard where it sets out: once the string sings, a little less of it than a microphone right in front would pick up
            if (fam == STRINGS) steady *= lerpf (0.68f + 0.32f * fastExp (-std::max (0.0f, tBow - 160.0f) / 300.0f), 1.0f, std::min (1.0f, 4.0f * P.airMin));
            float na = 0.0f;
            if (fam == WINDS && tIdx == tech::W_CLICKS && P.clickT < 40.0f) na += gain * tAmt * 1.0f * std::exp (-P.clickT / 5.0f);
            if (P.legno && P.clickT < 30.0f) na += gain * tAmt * 1.1f * std::exp (-P.clickT / 3.0f);
            if (P.tongue > 0.0f && tBow < 40.0f) na += gain * P.tongue * 0.6f * artK * fastExp (-tBow / 5.0f);
            if (fam == STRINGS && ! P.pluck) na += gain * (model != nullptr ? 0.5f : 1.0f) * (0.2f * biteEnv + 0.45f * scrapeEnv * (0.5f + biteP));
            if (blatEnv > 0.0f) na += gain * 0.9f * blatEnv * fastExp (-tStroke / 40.0f);
            if (P.released)
            {   // the bow leaving the string, the breath stopping
                static const float liftAmt[3] = { 0.6f, 0.9f, 0.3f };
                const float tr = (float) (nowMs - P.releaseMs);
                if (tr < 160.0f) na += P.gainAtRelease * P.envAtRelease * (0.15f + air) * liftAmt[fam] * (1.0f + 2.0f * P.shortness) * fastExp (-tr / 28.0f) * 0.25f;
            }
            if (S.wPl > 0.999f) na = steady = 0.0f;
            const float sAir = (1.0f - sAmt) * (1.0f + 0.3f * oAmt);   // no bow or breath on the synth side
            P.airGT = steady * sAir; P.airNT = na * 0.22f * sAir * (std::sqrt (std::max (1.0f, 440.0f / f0)) * 0.6f + 0.4f);
            if (model != nullptr && ! P.pluck && ! P.released && ! P.soft && tBow < 100.0f)
            {   // before there is a tone there is noise: the big strings scrape until they catch, and lips blow before they buzz
                static const float burst[players::kIns] = { 0.0f, 0.0f, 0.3f, 1.4f, 0.5f, 0.4f, 0.4f, 0.5f, 3.6f, 1.2f, 4.2f, 3.4f };
                const int who = fam == STRINGS ? stringKin (P) : blownKin (P);
                if (who >= 0 && who < players::kIns) P.airNT += steady / std::max (env, 1.0e-3f) * burst[who] * sAir * fastExp (-tBow / (fam == STRINGS ? 24.0f : 10.0f));
            }
            P.airDepth = lerpf (ac0.pulseSoft, ac0.pulseLoud, dyn) * (1.0f - P.airOpen); P.airRing = std::min (0.92f, ac0.ring + P.airRingX); P.airT = sr / std::max (20.0f, f0);
            S.airDyn += (dyn - S.airDyn) * 0.1f;
            P.loud = env * fastDbToGain (db * 0.5f) * mo.am * std::min (1.3f, lnAm);
        }
        for (auto& S : sec) { S.melDyn += (S.melDynT - S.melDyn) * 0.3f; S.melDynT = 0.0f; }
        for (int s = 0; s < kNumSections; ++s)
        {   // winds, brass and singers breathe in before a phrase they have seen coming
            auto& S = sec[s]; const int k = world::def (S.dom).kind;
            const bool lungs = S.seated > 0 && S.fam != STRINGS && k != world::K_FREEREED && k != world::K_PLUCKED && S.hab.breaths > 0.3f && S.hab.steady < 0.5f;
            S.breathGT = lungs && inhale > 0.001f ? inhale * 0.015f * S.seatGain * std::sqrt ((float) S.seated) * conv::levelGain (pe[kLevelIndex[s]]) * std::min (1.6f, std::sqrt (air::amount (pe[AIR]))) * (1.0f - synthManner (s)) * exprS : 0.0f;
        }
        for (int g = 0; g < kGroups; ++g)
        {
            int K = 0;
            for (int l = 0; l < kLanes; ++l) K = std::max (K, laneUse[g * kLanes + l]);
            groupK[g] = K;
        }
        playersSounding = sounding;
        if (newestStarted >= 0) for (int e = 0; e < kEnvs; ++e) envG[e] = slots[newestStarted].me[e];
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

    // Resonances on the section bus: plucked instruments have their bodies there. All the others carry their resonances in every player's own spectrum.
    void sectionBody (int s)
    {
        auto& S = sec[s];
        const float amount = pe[BODY] * (1.0f - (ch (SYNLAY) == synth::BLEND ? synthAmt (s) : 0.0f)) * (1.0f + 0.4f * orchAmt());
        float key = amount * 10.0f + s * 1000.0f + sr * 0.001f;
        const auto& mx = S.mix;
        for (int i = 0; i < mx.n; ++i) key += std::round (mx.w[i] * 200.0f) * 0.37f * (float) (mx.id[i] * mx.id[i] + 1);
        if (key == S.body.key) return;
        S.body.key = key;
        Mode out[kBodyModes], m[kBodyModes]; float lg[kBodyModes] {}, q[kBodyModes] {}, db[kBodyModes] {}, sum = 0.0f;
        for (int i = 0; i < mx.n; ++i)
        {
            const float w = mx.w[i];
            if (world::plucked (mx.id[i])) { const Mode* b = pluck::body (mx.id[i]); for (int k = 0; k < kBodyModes; ++k) m[k] = { b[k].hz, b[k].db * (0.4f + 1.2f * amount), b[k].q }; }
            else continue;
            for (int k = 0; k < kBodyModes; ++k) { lg[k] += w * std::log (m[k].hz); q[k] += w * m[k].q; db[k] += w * m[k].db; }
            sum += w;
        }
        for (int k = 0; k < kBodyModes; ++k) out[k] = sum > 0.0f ? Mode { std::exp (lg[k] / sum), db[k], q[k] / sum } : Mode { 1000.0f, 0.0f, 1.0f };
        S.body.set (out, sr);
        bodies.load (s, S.body);
    }

    void updateSectionFilters()
    {
        bool anySolo = false;
        for (int s = 0; s < kNumSections; ++s) anySolo = anySolo || layout.solo[s];
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            const bool audible = aud >= 0 || (! layout.mute[s] && (! anySolo || layout.solo[s]));
            S.levelT = audible ? 1.0f : 0.0f;
            const auto& ad = world::def (S.dom); const auto& ac = air::colour (S.dom == world::SYMPHONIC ? kAirClass[s] : ad.airClass);
            S.airTone.set (ac, S.dom == world::SYMPHONIC ? 1.0f : ad.airSize, S.airTop + ac.shift * (S.airDyn - 0.5f), sr);
            sectionBody (s);
            if (kSections[s].family == BRASS)
            {
                const float cuivre = S.fam == BRASS && S.techCur == tech::B_CUIVRE ? pe[kTamtIndex[s]] : 0.0f;
                S.mute.configure (S.dom == world::SYMPHONIC && ownMute (s, S.muteCur) ? (int) tech::M_OPEN : S.muteCur, pe[kTposIndex[s]], S.dom == world::SYMPHONIC ? 0.0f : cuivre, sr);
            }
        }
    }

    // whose noise it is: the section shares the colour, but a clarinet makes less of it than a flute
    static int airClassOf (int ins, int s)
    {
        static const int of[players::kIns] = { air::VIOLIN, air::VIOLA, air::CELLO, air::BASS, air::FLUTE, air::OBOE, air::CLARINET, air::BASSOON, air::HORN, air::TRUMPET, air::TROMBONE, air::TUBA };
        return ins >= 0 && ins < players::kIns ? of[ins] : kAirClass[s];
    }
    // where the instruments of a section send the upper part of their tone
    int aimOf (int s) const
    {
        const int dom = sec[s].dom;
        if (dom == world::SYMPHONIC) { static const int t[kNumSections] = { AIM_VIOLIN, AIM_VIOLIN, AIM_VIOLIN, AIM_CELLO, AIM_BASS, AIM_WIND, AIM_HORN, AIM_TRUMPET, AIM_TROMBONE, AIM_VIOLIN }; return t[s]; }
        const int src = std::max (0, sec[s].src); const auto c = world::compass (src);
        switch (world::def (dom).kind)
        {   // fiddles under the chin; everything played on the knee or the floor looks forward
            case world::K_BOWED: return src == world::HARDANGER || src == world::NYCKELHARPA || src == world::FIDDLE || src == world::VIELLE || src == world::REBEC || src == world::SOLO_VIOLIN || src == world::SOLO_VIOLA ? AIM_VIOLIN : c.hi < 66 ? AIM_BASS : src == world::HURDY ? AIM_LAP : AIM_CELLO;
            case world::K_FLUTE: return AIM_FLUTE;
            case world::K_REED: return src == world::EVER || src == world::GOATHORN || src == world::SOLO_HORN ? AIM_HORN : src == world::SOLO_TRUMPET || src == world::LUR ? AIM_TRUMPET : src == world::SOLO_TROMBONE || src == world::SOLO_TUBA ? AIM_TROMBONE : AIM_WIND;
            case world::K_VOICE: return AIM_VOICE;
            default: return AIM_LAP;
        }
    }

    // ------------------------------------------------------------ render
    void renderBlock (float* const* outs, int pos, int n)
    {
        for (int s = 0; s < kNumSections; ++s) { std::memset (secL[s], 0, sizeof (float) * (size_t) n); std::memset (secR[s], 0, sizeof (float) * (size_t) n); }
        std::memcpy (airC, oc, sizeof airC); std::memcpy (airS, os, sizeof airS);   // where every string and reed is in its swing
        for (auto& S : sec) { S.airOn = S.breathG + S.breathGT > 1.0e-8f; if (S.airOn) S.airTail = std::max (S.airTail, 1); }
        for (const auto& P : slots) if (P.airG + P.airGT + P.airN + P.airNT > 1.0e-8f) sec[P.sec].airOn = true;
        for (int g = 0; g < kGroups; ++g)
        {
            const int K = groupK[g];
            if (K <= 0) { freeG[g] = false; continue; }
            if (freeG[g])
            {
                freeFn (&ampPrev[g][0][0], &ampDelta[g][0][0], &freeC[g][0][0], &freeS[g][0][0], &freeRC[g][0][0], &freeRS[g][0][0], K, n, &yG[g][0][0]);
                for (int l = g * kLanes; l < (g + 1) * kLanes; ++l)
                {   // the notes themselves go on turning, for the noise that beats with them
                    float c = oc[l], t = os[l]; for (int i = 0; i < n; ++i) { const float nc = c * rc[l] - t * rs[l]; t = t * rc[l] + c * rs[l]; c = nc; }
                    const float m = 1.5f - 0.5f * (c * c + t * t); oc[l] = c * m; os[l] = t * m;
                }
            }
            else renderFn (&ampPrev[g][0][0], &ampDelta[g][0][0], oc + g * kLanes, os + g * kLanes, rc + g * kLanes, rs + g * kLanes, K, n, &yG[g][0][0]);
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
        for (int idx = 0; idx < kSlots; ++idx)
        {
            auto& st = strings[idx];
            if (! st.active) continue;
            Slot& P = slots[idx];
            const bool on = P.active;
            st.process (secL[P.sec], secR[P.sec], n, on ? P.strL : 0.0f, on ? P.strR : 0.0f);
            if (! on && st.active) st.reset();   // the player has left
        }
        bool active[kNumSections], skip[kNumSections], anyLive = false;
        for (int s = 0; s < kNumSections; ++s)
        {
            auto& S = sec[s];
            float* L = secL[s]; float* R = secR[s];
            // a section with nobody playing and its resonances rung out costs nothing
            skip[s] = S.activeSlots == 0 && S.quietSamples > (int) (0.5f * sr) && S.ringing.idle() && S.airTail <= 0;
            if (skip[s])
            {
                S.level += (S.levelT - S.level) * (1.0f - std::exp (-(float) n / (0.02f * sr)));
                S.energy *= 0.95f;
                active[s] = false;
                continue;
            }
            anyLive = true;
            // noise: every player's own, coloured by the instrument they share
            if (S.airOn || S.airTail > 0)
            {
                float* aL = airL; float* aR = airR;
                std::memset (aL, 0, sizeof (float) * (size_t) n); std::memset (aR, 0, sizeof (float) * (size_t) n);
                bool any = false;
                for (int idx = 0; idx < kSlots; ++idx)
                {
                    Slot& P = slots[idx];
                    if (P.sec != s || P.airG + P.airGT + P.airN + P.airNT < 1.0e-8f) continue;
                    airs[idx].add (aL, aR, n, P.airG, P.airGT, P.airN, P.airNT, P.gainL, P.gainR, airC[idx], airS[idx], rc[idx], rs[idx], P.airDepth, P.airRing, P.airT);
                    P.airG = P.airGT; P.airN = P.airNT; any = true;
                }
                if (S.breathG + S.breathGT > 1.0e-8f)
                {
                    const float ang = (stage.azimuthPan (s) + 1.0f) * 0.25f * kPi;
                    S.breathIn.add (aL, aR, n, 0.0f, 0.0f, S.breathG, S.breathGT, std::cos (ang), std::sin (ang), 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 100.0f);
                    S.breathG = S.breathGT; any = true;
                }
                S.airTail = any ? (int) (0.02f * sr) : S.airTail - n;
                for (int i = 0; i < n; ++i) { L[i] += S.airTone.process (0, aL[i]); R[i] += S.airTone.process (1, aR[i]); }
            }
            // strings that ring along
            {
                const float amt = std::max (2.0f * pe[RINGING], S.bariPedal >= 0 && S.figOn ? 1.35f : 0.0f), ring = S.hab.ringing * amt + (S.hab.ringing > 0.01f ? 0.0f : 0.8f * std::max (0.0f, amt - 1.0f));
                if (ring > 0.0f)
                {
                    float tk = settings.a4; for (int i = 0; i < 12; ++i) tk += tune.offset (i) * (3.0f + (float) (i * i));
                    S.ringing.tune (Ringing::setFor (S.dom, s), tk, [&] (int m) { return midiToHz (tune.warp ((float) m), settings.a4); });
                }
                S.ringing.process (L, R, n, ring);
            }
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
                const bool br = S.fam == BRASS;
                const float drv = 1.0f + (br && tIdx == tech::B_CUIVRE ? (S.dom == world::SYMPHONIC ? 0.5f : 2.5f) * pe[kTamtIndex[s]] : 0.0f) + (br && tIdx == tech::B_GROWL ? 0.8f * pe[kTamtIndex[s]] : 0.0f) + 0.15f * dynLive + 5.0f * pe[DRIVE];
                const float makeup = 1.0f / std::pow (drv, 0.75f), hot = S.dom == world::SYMPHONIC ? (s == 6 ? 2.4f : 1.3f) : 4.0f, cool = 1.0f / hot;   // (the measured players have most of their blare already)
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
                    L[i] = S.drvL.process (a * drv * hot) * cool * makeup;
                    R[i] = S.drvR.process (b * drv * hot) * cool * makeup;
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
        float allE = 0.0f;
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
            const float rms = std::sqrt (e / (2.0f * n)); allE += rms * rms;
            S.quietSamples = (S.activeSlots == 0 && rms < 1.0e-6f) ? S.quietSamples + n : 0;
            S.energy += (std::min (1.0f, rms * 6.0f) - S.energy) * 0.05f;
            bool anyV = false; for (auto& v : S.v) anyV = anyV || v.active();
            active[s] = anyV || rms > 1.0e-6f;
        }
        loudNow = allE > 1.0e-6f ? clamp01 ((10.0f * std::log10 (allE) + kLoudFrom) / kLoudSpan) : 0.0f;   // the players without the hall, from barely there to everybody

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
        stage.process (bl, br, active, bleedL, bleedR, n, erBase, pe[BLEED], dryStem, erOutL, erOutR, hallL, hallR);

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
            float ml = bleedL[i] + erOutL[i], mr = bleedR[i] + erOutR[i], vl = ml + hallL[i], vr = mr + hallR[i];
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
                o.secPitch[s][i] = tune.warp (notePitch (v) + (v.bend + chBendS)) + v.ji * 0.01f;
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
        for (auto& h : held) if (h.live() && o.heldCount < 32) o.held[o.heldCount++] = (uint8_t) h.key;
        o.mpeActive = mpeOn() ? 1 : 0;
        o.playersSounding = (uint8_t) std::min (255, playersSounding);
        o.keyswitch = (int8_t) lastKeyswitch;
        o.motionKeyswitch = (int8_t) lastMotionKeyswitch;
        o.routedSections = routedMask;
        {   // what the open fader has to lead here, and how far open that is
            unsigned what = 0;
            for (int s = 0; s < kNumSections; ++s)
            {
                if (! secActive (s) || sec[s].nobody) continue;
                const int t = sec[s].techCur, f = sec[s].fam;
                if (! isPluck (s)) for (int k : { ch (kLnIndex[s]), ch (kLmIndex[s]) }) if (k != longnote::STILL && k != longnote::GLASS && k != longnote::EPISODES) what |= 1u << k;
                if (! isPluck (s) && (trillInterval (f, t) != 0 || (f == STRINGS && (t == tech::S_TREMOLO || t == tech::S_FROST)) || (f == WINDS && t == tech::W_COLOUR) || (f == BRASS && t == tech::B_COLOUR) || ch (kCmIndex[s]) == texture::TRILL)) what |= 1u << 10;
                if (f == BRASS && (t == tech::B_FALL || t == tech::B_RIP)) what |= 1u << 11;
                if (f == STRINGS && t == tech::S_RICOCHET && ! isPluck (s)) what |= 1u << 12;
            }
            o.openKinds = (uint16_t) what;
            const float to = handX > 0.5f ? pe[OPEN] : openN > 0 ? openSum / (float) openN : 0.0f; openShown += (to - openShown) * 0.25f;
            o.open = what == 0 ? -1.0f : openShown;
        }
        o.foresees = (int8_t) (view.nextOn > nowMs || view.phraseEnd > nowMs ? (view.sure ? 2 : 1) : 0); o.nextNotes = (uint16_t) (view.nextOn > nowMs ? view.nextMask & 0xFFFu : 0u);
        const auto key = keyNow();
        for (int s = 0; s < kNumSections; ++s) o.instrument[s] = (int8_t) sec[s].dom;
        o.overtone = 0; o.drone = -1;
        for (const auto& S : sec)
            if (S.src == world::THROAT && S.otHarm > 0)
            {
                o.overtone = (int8_t) S.otHarm;
                for (const auto& v : S.v) if (v.active()) { o.drone = (int8_t) v.target; break; }
                break;
            }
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
        if (pHost[OPEN] != openSeen)
        {   // whoever moves the open fader takes over from the players' own clocks
            if (openSeen >= 0.0f && pHost[OPEN] > 5.0e-4f && pHost[OPENBY] < 0.5f) { pHost[OPENBY] = 1.0f; request (OPENBY, 1.0f); }
            openSeen = pHost[OPEN];
        }
        Settings ns; if (settingsIn.read (ns)) { const int oldBend = settings.mpeBend; settings = ns; if (ns.mpeBend != oldBend) mpeBendLive = ns.mpeBend; }
        StageLayout nl; if (stageIn.read (nl)) layout = nl;
        Routes nr; if (routesIn.read (nr)) { routes = nr; rt.build (routes); rt.prepare (srcG); }
        Curves cv; if (curvesIn.read (cv)) for (int l = 0; l < kLfos; ++l) drawnLfo[l].build (cv.c[l]);
        FigurePatterns nf; if (figsIn.read (nf)) figs = nf;
        MorphTarget nm; if (morphIn.read (nm)) morphT = nm;
        tuning::Scale sc; if (scaleIn.read (sc)) { scaleFile = sc; tuneNew = true; }
        if (const auto* b = ownIn.flip()) { ownBank = b; ownNew = true; }
        const world::BankScope ownScope (ownBank);
        if (panicFlag.exchange (false)) panicNow();
        {   // by itself, or with the others
            const int to = offline ? -1 : audTo.load(), id = to < 0 ? -1 : to & 0xFFFF, seat = to < 0 ? audSeat : (to >> 16) & 0xFF;
            if (to >= 0 && ((to >> 24) & 1) != 0) for (int i = 0; i < nev; ++i) if ((ev[i].status & 0xF0) == 0x90 && ev[i].d2 > 0) { int was = to; audTo.compare_exchange_strong (was, -1); break; }   // somebody plays: that comes first
            const int now = offline ? -1 : audTo.load(); const bool off = now < 0;
            if ((off ? -1 : id) != aud || (! off && seat != audSeat))
            {
                for (auto& h : held) if (h.live()) { h.on = h.sustained = false; noteGone (h); }
                aud = off ? -1 : id; audSeat = off ? audSeat : seat; audNew = true; needRearrange = true;
            }
        }
        MidiEvent ue; while (uiQueue.pop (ue)) handleMidi (ue);

        Stage::Geometry geo;
        geo.room = std::clamp (ch (ROOM), 0, 2);
        geo.distance = conv::distanceM (pe[DISTANCE]);
        geo.layout = layout;
        for (int s = 0; s < kNumSections; ++s) geo.aim[s] = (uint8_t) aimOf (s);
        stage.setGeometry (geo);
        reverb.setParams (geo.room, conv::decayS (pe[DECAY]), conv::predelayMs (pe[PREDELAY]), offline ? 2 : settings.quality);

        const int wantLook = ahead::lookSamples (settings.readAhead, sr);
        if (wantLook != look) { panicNow(); queue.clear(); view = {}; momentN = turnN = turnHead = 0; pSeenOk = false; look = wantLook; }
        if (look > 0)
        {   // notes, controllers, automation and the host's clock all wait the same time
            for (int i = 0; i < nev; ++i) if (! queue.push (sampleCount + (uint64_t) (std::max (0, ev[i].pos) + look), ev[i].status, ev[i].d1, ev[i].d2)) handleMidi (ev[i]);
            nev = 0;
            moments[momentN++ & 1023] = { sampleCount, ppq, bpm, playing };
            delayParams (numSamples);
        }

        int e = 0, pos = 0;
        while (pos < numSamples)
        {
            int n = std::min (kCtl, numSamples - pos);
            if (look > 0)
            {
                clockThen();
                playEarly();
                queue.trim();
                for (int i = 0; i < queue.count; ++i)
                {
                    auto& q = queue.at (i);
                    if (q.done) continue;
                    if (q.due >= sampleCount + (uint64_t) n) break;
                    const int type = q.status & 0xF0;
                    if ((type == 0x90 || type == 0x80) && q.due > sampleCount) { n = (int) (q.due - sampleCount); break; }
                    q.done = true; handleMidi ({ 0, q.status, q.d1, q.d2 });
                }
            }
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
int Engine::readTake (TakeNote* out, int max, TakeInfo& info) const
{
    const uint32_t w = impl->takeW.load (std::memory_order_acquire), size = (uint32_t) kTakeMax;
    info.take = impl->takeNo.load(); info.barOffset = impl->takeOffset.load(); info.bpm = impl->takeBpm.load();
    const uint32_t from = w > size - 512u ? w - (size - 512u) : 0u;   // keep clear of what may be overwritten meanwhile
    int n = 0;
    for (uint32_t i = from; i != w && n < max; ++i) { const TakeNote t = impl->takeRing[i & (size - 1u)]; if (t.take == info.take) out[n++] = t; }
    return n;
}
int Engine::latencyFor (int readAhead, double sr) { return ahead::lookSamples (readAhead, sr); }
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
void Engine::pushCurves (const Curves& c) { impl->curvesIn.write (c); }
void Engine::pushFigures (const FigurePatterns& f) { impl->figsIn.write (f); }
void Engine::pushMorph (const MorphTarget& m) { impl->morphIn.write (m); }
void Engine::pushScale (const tuning::Scale& s) { impl->scaleIn.write (s); }
void Engine::pushOwn (const own::Recipes& r) { own::compose (r, impl->ownWork, ++impl->ownSerial); impl->ownIn.write (impl->ownWork); }
void Engine::uiNote (int note, int vel)
{
    MidiEvent e; e.status = (uint8_t) (vel > 0 ? 0x90 : 0x80); e.d1 = (uint8_t) std::clamp (note, 0, 127); e.d2 = (uint8_t) std::clamp (vel, 0, 127);
    const int c = impl->uiChannel.load();
    const int chn = c > 0 ? c - 1 : 0;
    e.status = (uint8_t) (e.status | chn);
    impl->uiQueue.push (e);
}
void Engine::panic() { impl->panicFlag = true; }
void Engine::audition (int id, int seat, bool passing) { impl->audTo.store (id < 0 ? -1 : std::min (id, world::kInstruments - 1) | (std::clamp (seat, 0, kSeatedSections - 1) << 16) | (passing ? 1 << 24 : 0)); }
bool Engine::readSnapshot (Snapshot& out) const { return impl->snap.read (out); }
const char* Engine::renderPath() const { return impl->renderName; }
} // namespace sk
